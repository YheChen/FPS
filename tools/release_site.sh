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
lookup() {
    local response status body id
    response=$(curl --silent --max-time 25 -w '\n%{http_code}' \
        -H "Authorization: Bearer $VERCEL_TOKEN" -H "Cache-Control: no-cache" \
        "https://api.vercel.com/v13/deployments/$1$team" 2>/dev/null) || return 1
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

promote() {
    local deployment=$1
    set -- promote "$deployment" --yes --timeout 3m
    if [[ -n $team ]]; then set -- "$@" --scope "$VERCEL_ORG_ID"; fi
    vercel "$@" --token "$VERCEL_TOKEN" >/dev/null 2>&1 ||
        fail "Vercel promotion failed or timed out"
    local actual
    actual=$(live_id)
    [[ $actual == "$deployment" ]] || fail "production domain does not serve the promoted deployment"
}

if [[ $1 == stage ]]; then
    : "${GITHUB_OUTPUT:?missing stage output file}"
    prior=$(live_id)
    staged=$(vercel deploy dist --prod --skip-domain --yes --json --token "$VERCEL_TOKEN" 2>/dev/null |
        jq -ers 'select(length == 1) | .[0] | (.deployment // .) | .id |
                 select(test("^dpl_[a-zA-Z0-9_-]+\\z"))' 2>/dev/null) ||
        fail "could not stage a production deployment"
    valid_id "$staged" && [[ $staged != "$prior" ]] || fail "invalid staged deployment"
    lookup "$staged" >/dev/null || fail "staged deployment is not ready for this project"
    current=$(live_id)
    [[ $current == "$prior" ]] || fail "production domain changed during staging"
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
    promote "$staged"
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
    promote "$prior"
    echo "::warning::restored the previous production deployment"
fi
