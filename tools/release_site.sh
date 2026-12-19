#!/usr/bin/env bash
# CI stages a production deployment without assigning any domains. Treat the
# alias we observed at that point as a lease, including during failure cleanup.
set +x
set -euo pipefail

fail() { echo "::error::$*" >&2; exit 1; }
case ${1:-} in
    stage|promote|revert) ;;
    *) fail "usage: $0 stage|promote|revert" ;;
esac
: "${VERCEL_TOKEN:?missing Vercel token}" "${VERCEL_PROJECT_ID:?missing project ID}"
: "${VERCEL_ORG_ID:?missing organization ID}" "${FPS_PREVIOUS?missing planned client-live}"
[[ $VERCEL_PROJECT_ID =~ ^prj_[a-zA-Z0-9_-]+$ ]] || fail "invalid project ID"
[[ -z $FPS_PREVIOUS || $FPS_PREVIOUS =~ ^[a-f0-9]{40}$ ]] || fail "bad planned client-live"
url=${FPS_CLIENT_URL:-https://fps.yanzhenchen.ca}
[[ $url =~ ^https://([a-zA-Z0-9.-]+)/?$ ]] || fail "invalid production URL"
domain=${BASH_REMATCH[1]}
team=""
if [[ $VERCEL_ORG_ID == team_* ]]; then
    [[ $VERCEL_ORG_ID =~ ^team_[a-zA-Z0-9_-]+$ ]] || fail "invalid team ID"
    team="?teamId=$VERCEL_ORG_ID"
fi

valid_id() { [[ $1 =~ ^dpl_[a-zA-Z0-9_-]+$ ]]; }

# Never print raw CLI output or API errors. Both run with deploy credentials.
# The only missing deployment we can accept is an unassigned bootstrap domain.
get() {
    local response attempt
    # Retry only reads. A transient lookup failure after a successful write
    # must not immediately undo a release that is still propagating.
    for attempt in 1 2 3; do
        if response=$(curl --silent --max-time 15 -w '\n%{http_code}' \
            -H "Authorization: Bearer $VERCEL_TOKEN" -H "Cache-Control: no-cache" \
            "https://api.vercel.com/$1$team" 2>/dev/null); then
            case ${response##*$'\n'} in
                429|5??) ;;
                *) printf '%s' "$response"; return 0 ;;
            esac
        fi
        if (( attempt < 3 )); then sleep 2; fi
    done
    return 1
}

# Prove access to the production project before authorizing a server restart.
# Its target and the public domain must identify the same prior deployment.
project_target() {
    local response
    response=$(get "v9/projects/$VERCEL_PROJECT_ID") || return 1
    [[ ${response##*$'\n'} == 200 ]] || return 1
    jq -ers '
        select(length == 1) | .[0] | select(.id == env.VERCEL_PROJECT_ID) |
        if .targets.production == null and env.FPS_PREVIOUS == "" then ""
        else .targets.production.id | select(test("^dpl_[a-zA-Z0-9_-]+\\z")) end
    ' <<< "${response%$'\n'*}" 2>/dev/null
}

lookup() {
    local response status body id
    response=$(get "v13/deployments/$1") || return 1
    status=${response##*$'\n'}
    body=${response%$'\n'*}
    if [[ $status == 404 && $1 == "$domain" && -z $FPS_PREVIOUS ]]; then
        return 0
    fi
    [[ $status == 200 ]] || return 1
    id=$(jq -ers '
        select(length == 1) | .[0] |
        select(.target == "production" and .readyState == "READY") |
        select((.projectId // .project.id) == env.VERCEL_PROJECT_ID) |
        .id | select(test("^dpl_[a-zA-Z0-9_-]+\\z"))
    ' <<< "$body" 2>/dev/null) || return 1
    valid_id "$id" && [[ $1 == "$domain" || $1 == "$id" ]] || return 1
    echo "$id"
}

live_id() {
    lookup "$domain" || fail "cannot establish the current production deployment"
}

require_target() {
    local current
    current=$(project_target) || fail "cannot verify the Vercel production project"
    [[ $current == "$1" ]] || fail "production target and domain disagree"
}

# POST once to the verified project. Both a queued response and an accepted
# request can precede the actual alias switch. Never log a raw API response.
switch_site() {
    local action=$1 before=$2 after=$3 endpoint status actual current attempt
    case $action in
        promote) endpoint="v10/projects/$VERCEL_PROJECT_ID/promote/$after" ;;
        rollback) endpoint="v1/projects/$VERCEL_PROJECT_ID/rollback/$after" ;;
        *) fail "unknown release action" ;;
    esac
    require_target "$before"
    status=$(curl --silent --max-time 25 --request POST --output /dev/null -w '%{http_code}' \
        -H "Authorization: Bearer $VERCEL_TOKEN" "https://api.vercel.com/$endpoint$team" 2>/dev/null) ||
        fail "Vercel $action request failed in transit"
    [[ $status =~ ^[0-9]{3}$ ]] || fail "invalid Vercel response"
    [[ $status == 201 || ( $action == promote && $status == 202 ) ]] ||
        fail "Vercel $action failed with HTTP $status"
    for ((attempt=0; attempt<45; ++attempt)); do
        actual=$(live_id)
        if [[ $actual == "$after" ]]; then
            current=$(project_target) || fail "cannot verify the Vercel production project"
            if [[ $current == "$after" ]]; then return 0; fi
            [[ $current == "$before" ]] || fail "another deployment changed the project target"
        elif [[ $actual != "$before" ]]; then
            fail "another deployment changed the production domain"
        fi
        sleep 2
    done
    fail "Vercel $action did not update both the project and the domain"
}

if [[ $1 == stage ]]; then
    : "${GITHUB_OUTPUT:?missing stage output file}"
    prior=$(live_id)
    require_target "$prior"
    staged=$(vercel deploy dist --prod --skip-domain --yes --json --token "$VERCEL_TOKEN" 2>/dev/null |
        jq -ers 'select(length == 1) | .[0] | (.deployment // .) | .id |
                 select(test("^dpl_[a-zA-Z0-9_-]+\\z"))' 2>/dev/null) ||
        fail "could not stage a production deployment"
    valid_id "$staged" && [[ $staged != "$prior" ]] || fail "invalid staged deployment"
    lookup "$staged" >/dev/null || fail "staged deployment is not ready for this project"
    current=$(live_id)
    [[ $current == "$prior" ]] || fail "production domain changed during staging"
    require_target "$prior"
    printf 'staged=%s\nprior=%s\n' "$staged" "$prior" >> "$GITHUB_OUTPUT"
    exit 0
fi

staged=${FPS_STAGED_ID:?missing staged deployment}
prior=${FPS_PRIOR_ID?missing prior deployment}
valid_id "$staged" && [[ $staged != "$prior" ]] || fail "invalid staged deployment"
if [[ -n $prior || -n $FPS_PREVIOUS ]]; then
    valid_id "$prior" || fail "invalid prior deployment"
fi

if [[ $1 == promote ]]; then
    lookup "$staged" >/dev/null || fail "staged deployment is no longer ready"
    current=$(live_id)
    [[ $current == "$prior" ]] || fail "production domain changed since staging"
    switch_site promote "$prior" "$staged"
elif [[ -z $prior ]]; then
    echo "::warning::no prior deployment to restore on bootstrap"
else
    # Compensation is safe only while both the staged deployment and the
    # planned tag are still ours. A failed git read cannot stand for no tag.
    lookup "$prior" >/dev/null || fail "previous deployment is no longer ready"
    current=$(live_id)
    [[ $current != "$prior" ]] || exit 0
    [[ $current == "$staged" ]] || fail "production domain moved, refusing to revert"
    expected=""
    if [[ -n $FPS_PREVIOUS ]]; then
        expected=$FPS_PREVIOUS$'\trefs/tags/client-live'
    fi
    refs=$(GIT_TERMINAL_PROMPT=0 git ls-remote --refs origin refs/tags/client-live 2>/dev/null) ||
        fail "cannot check client-live before reverting"
    [[ $refs == "$expected" ]] || fail "client-live changed, refusing to revert"
    switch_site rollback "$staged" "$prior"
    echo "::warning::restored the previous production deployment"
fi
