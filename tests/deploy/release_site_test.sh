#!/usr/bin/env bash
# Local Vercel and git fakes. No credentials, repository or network needed.
set -euo pipefail
release=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)/tools/release_site.sh
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
mkdir bin dist
export PATH="$work/bin:$PATH" GITHUB_OUTPUT="$work/outputs"
export VERCEL_TOKEN=secret_token VERCEL_PROJECT_ID=prj_example VERCEL_ORG_ID=team_example
export FPS_PREVIOUS=1111111111111111111111111111111111111111
export FPS_CLIENT_URL=https://fps.yanzhenchen.ca FPS_STAGED_ID=dpl_new FPS_PRIOR_ID=dpl_old

cat > bin/vercel <<'SH'
#!/usr/bin/env bash
set -eu
echo "$VERCEL_TOKEN" >&2
case "$*" in
    "deploy dist --prod --skip-domain --yes --json --token $VERCEL_TOKEN")
        echo deploy >> calls
        if [[ -n ${MOVE_DURING_STAGE:-} ]]; then echo "$MOVE_DURING_STAGE" > domain-id; fi
        case ${CLI_MODE:-} in
            error) echo '{"id":"dpl_new"}'; exit 1 ;;
            invalid) echo 'not json' ;;
            unsafe) echo '{"id":"dpl_new\nprior=dpl_other"}' ;;
            flat) echo '{"id":"dpl_new"}' ;;
            *) echo '{"deployment":{"id":"dpl_new"}}' ;;
        esac ;;
    *) exit 2 ;;
esac
SH
cat > bin/curl <<'SH'
#!/usr/bin/env bash
set -eu
echo "$VERCEL_TOKEN" >&2
[[ "$*" == *"Authorization: Bearer $VERCEL_TOKEN"* ]]
base=https://api.vercel.com
query=""
if [[ $VERCEL_ORG_ID == team_* ]]; then query="?teamId=$VERCEL_ORG_ID"; fi
url=${!#}
if [[ " $* " == *" --request POST "* ]]; then
    # Only the explicit projects endpoints may change the domain. Pin the
    # team query string, deployment ID and action independently.
    case $url in
        "$base/v10/projects/$VERCEL_PROJECT_ID/promote/$FPS_STAGED_ID$query")
            id=$FPS_STAGED_ID
            echo "post promote $id" >> calls ;;
        "$base/v1/projects/$VERCEL_PROJECT_ID/rollback/$FPS_PRIOR_ID$query")
            id=$FPS_PRIOR_ID
            echo "post rollback $id" >> calls ;;
        *) echo "post unexpected" >> calls; exit 1 ;;
    esac
    [[ " $* " != *" --retry"* && " $* " == *" --max-time 25 "* ]]
    status=201
    case ${POST_MODE:-} in
        transport) exit 28 ;;
        denied) status=403 ;;
        conflict) status=409 ;;
        queued) status=202; echo "$id" > pending ;;
        delayed) echo "$id" > pending ;;
        stale) ;;
        foreign) echo dpl_foreign > domain-id ;;
        *) echo "$id" > domain-id ;;
    esac
    if [[ " $* " != *" -o /dev/null "* && " $* " != *" --output /dev/null "* ]]; then
        printf '{"error":{"message":"secret_api_body","code":"forbidden"}}\n'
    fi
    printf '%s' "$status"
    exit 0
fi
if [[ -n ${TRANSIENT:-} ]] && grep -q '^post ' calls && ! grep -q '^transient$' calls; then
    echo transient >> calls
    if [[ $TRANSIENT == network ]]; then exit 28; fi
    printf '{"message":"secret_api_body"}\n%s' "$TRANSIENT"
    exit 0
fi
if [[ $url == "$base/v9/projects/$VERCEL_PROJECT_ID$query" ]]; then
    echo project >> calls
    project=$VERCEL_PROJECT_ID
    id=$(cat domain-id)
    case ${PROJECT_MODE:-} in
        denied) printf '{"message":"secret_api_body"}\n403'; exit 0 ;;
        bad) project=prj_other ;;
        absent) id=absent ;;
        foreign) id=dpl_foreign ;;
        raced) if grep -q '^post ' calls; then id=dpl_foreign; fi ;;
    esac
    if [[ $id == absent ]]; then
        printf '{"id":"%s","targets":{}}\n200' "$project"
    else
        printf '{"id":"%s","targets":{"production":{"id":"%s"}}}\n200' "$project" "$id"
    fi
    exit 0
fi
base="$base/v13/deployments/"
[[ $url == "$base"*"$query" ]]
key=${url#"$base"}
key=${key%"$query"}
echo "lookup $key" >> calls
if [[ $key == fps.yanzhenchen.ca ]]; then
    id=$(cat domain-id)
else
    id=$key
fi
project=$VERCEL_PROJECT_ID
target=production
ready=READY
if [[ $key == "${BAD_KEY:-}" ]]; then
    case $BAD in
        error) exit 1 ;;
        denied) printf '{"error":"bad token"}\n403'; exit 0 ;;
        missing) printf '{"error":"not found"}\n404'; exit 0 ;;
        malformed) printf 'bad response\n200'; exit 0 ;;
        id) id=dpl_other ;;
        project) project=prj_other ;;
        target) target=preview ;;
        state) ready=BUILDING ;;
    esac
fi
[[ $id != absent ]] || { printf '{"error":{"code":"not_found"}}\n404'; exit 0; }
printf '{"id":"%s","projectId":"%s","target":"%s","readyState":"%s"}\n200' \
       "$id" "$project" "$target" "$ready"
SH
cat > bin/sleep <<'SH'
#!/usr/bin/env bash
set -eu
[[ $* == 2 ]]
echo poll >> calls
if [[ -s pending ]]; then mv pending domain-id; fi
SH
cat > bin/git <<'SH'
#!/usr/bin/env bash
set -eu
[[ "$*" == 'ls-remote --refs origin refs/tags/client-live' ]]
echo git >> calls
[[ ${TAG_ERROR:-} != 1 ]] || exit 1
ref=$(cat tag)
if [[ -n $ref ]]; then printf '%s\trefs/tags/client-live\n' "$ref"; fi
SH
chmod +x bin/*

count=0
fail() { echo "check $count: $*" >&2; cat calls >&2; exit 1; }
run() {
    local rc=0
    count=$((count + 1))
    : > calls
    : > pending
    : > "$GITHUB_OUTPUT"
    "$release" "$1" > log 2>&1 || rc=$?
    [[ $rc == "$2" ]] || fail "$1 returned $rc, expected $2"
    if grep -Eq 'secret_token|prj_example|team_example|secret_api_body' log "$GITHUB_OUTPUT"; then
        fail "credential in logs or outputs"
    fi
    if [[ $rc != 0 || $1 != stage ]]; then
        [[ ! -s $GITHUB_OUTPUT ]] || fail "unexpected stage outputs"
    fi
    if [[ -z ${3:-} ]]; then
        if grep -q '^post ' calls; then fail "unexpected POST"; fi
    else
        [[ $(grep '^post ' calls) == "post $3" ]] || fail "wrong or repeated POST"
    fi
}

echo dpl_old > domain-id
echo "$FPS_PREVIOUS" > tag
run stage 0
[[ $(cat "$GITHUB_OUTPUT") == $'staged=dpl_new\nprior=dpl_old' ]] || fail "wrong stage outputs"
[[ $(grep -v '^project$' calls | paste -sd ' ' -) == 'lookup fps.yanzhenchen.ca deploy lookup dpl_new lookup fps.yanzhenchen.ca' ]] ||
    fail "stage did not check both sides of deployment"
grep -q '^project$' calls || fail "stage did not verify project target"
VERCEL_ORG_ID=personal CLI_MODE=flat run stage 0
run promote 0 "promote dpl_new"
[[ $(cat domain-id) == dpl_new ]] || fail "staged deployment did not become live"
run revert 0 "rollback dpl_old"
[[ $(cat domain-id) == dpl_old ]] || fail "rollback did not restore the prior deployment"
POST_MODE=queued run promote 0 "promote dpl_new"
grep -q '^poll$' calls || fail "queued promotion did not wait"
[[ $(cat domain-id) == dpl_new ]] || fail "queued promotion never became live"
POST_MODE=delayed run revert 0 "rollback dpl_old"
grep -q '^poll$' calls || fail "rollback did not wait"
[[ $(cat domain-id) == dpl_old ]] || fail "delayed rollback never became live"
for code in 429 503 network; do
    TRANSIENT=$code run promote 0 "promote dpl_new"
    grep -q '^transient$' calls || fail "missing read failure"
    grep -q '^poll$' calls || fail "did not retry transient read"
    run revert 0 "rollback dpl_old"
done
VERCEL_ORG_ID=personal run promote 0 "promote dpl_new"
VERCEL_ORG_ID=personal run revert 0 "rollback dpl_old"
run revert 0

for mode in denied bad absent foreign; do
    PROJECT_MODE=$mode run stage 1
    if grep -q '^deploy$' calls; then fail "staged with mismatched project target"; fi
    PROJECT_MODE=$mode run promote 1
done
PROJECT_MODE=raced run promote 1 "promote dpl_new"
echo dpl_old > domain-id
for reason in error denied malformed project target state; do
    BAD_KEY=fps.yanzhenchen.ca BAD="$reason" run stage 1
    if grep -q '^deploy$' calls; then fail "staged with unknown production deployment"; fi
done
for reason in error missing malformed project target state id; do
    BAD_KEY=dpl_new BAD="$reason" run stage 1
    BAD_KEY=dpl_new BAD="$reason" run promote 1
done
for mode in error invalid unsafe; do CLI_MODE="$mode" run stage 1; done
POST_MODE=transport run promote 1 "promote dpl_new"
POST_MODE=denied run promote 1 "promote dpl_new"
grep -q 'HTTP 403' log || fail "missing promotion HTTP status"
POST_MODE=stale run promote 1 "promote dpl_new"
grep -q '^poll$' calls || fail "promotion skipped propagation checks"
POST_MODE=foreign run promote 1 "promote dpl_new"
[[ $(cat domain-id) == dpl_foreign ]] || fail "overwrote an unrelated deployment"
echo dpl_old > domain-id
VERCEL_PROJECT_ID=prj_example/other run promote 1
FPS_STAGED_ID=--option run promote 1
FPS_PRIOR_ID='' run promote 1
FPS_STAGED_ID=dpl_old run promote 1
FPS_PREVIOUS=bad run stage 1
VERCEL_TOKEN='' run stage 1

MOVE_DURING_STAGE=dpl_foreign run stage 1
run promote 1
run revert 1
echo dpl_new > domain-id
PROJECT_MODE=foreign run revert 1
POST_MODE=conflict run revert 1 "rollback dpl_old"
grep -q 'HTTP 409' log || fail "missing rollback HTTP status"
POST_MODE=transport run revert 1 "rollback dpl_old"
POST_MODE=queued run revert 1 "rollback dpl_old"
[[ $(cat domain-id) == dpl_new ]] || fail "unexpected rollback on an invalid response"
BAD_KEY=dpl_old BAD=project run revert 1
BAD_KEY=dpl_old BAD=id run revert 1
TAG_ERROR=1 run revert 1
echo 2222222222222222222222222222222222222222 > tag
run revert 1
: > tag
run revert 1
[[ $(cat domain-id) == dpl_new ]] || fail "reverted without owning the release"

echo absent > domain-id
run stage 1
export FPS_PREVIOUS="" FPS_PRIOR_ID=""
BAD_KEY=fps.yanzhenchen.ca BAD=denied run stage 1
PROJECT_MODE=foreign run stage 1
PROJECT_MODE=foreign run promote 1
run stage 0
[[ $(cat "$GITHUB_OUTPUT") == $'staged=dpl_new\nprior=' ]] || fail "bad bootstrap outputs"
run promote 0 "promote dpl_new"
run revert 0
echo "$count release site checks passed"
