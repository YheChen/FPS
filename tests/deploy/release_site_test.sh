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
scope=""
if [[ $VERCEL_ORG_ID == team_* ]]; then scope=" --scope $VERCEL_ORG_ID"; fi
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
    "promote $2 --yes --timeout 3m$scope --token $VERCEL_TOKEN")
        echo "promote $2" >> calls
        echo "$VERCEL_TOKEN"
        case ${CLI_MODE:-} in
            error) exit 1 ;;
            stale) exit 0 ;;
            *) echo "$2" > domain-id ;;
        esac ;;
    *) exit 2 ;;
esac
SH
cat > bin/curl <<'SH'
#!/usr/bin/env bash
set -eu
echo "$VERCEL_TOKEN" >&2
[[ "$*" == *"Authorization: Bearer $VERCEL_TOKEN"* ]]
base=https://api.vercel.com/v13/deployments/
query=""
if [[ $VERCEL_ORG_ID == team_* ]]; then query="?teamId=$VERCEL_ORG_ID"; fi
url=${!#}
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
    : > "$GITHUB_OUTPUT"
    "$release" "$1" > log 2>&1 || rc=$?
    [[ $rc == "$2" ]] || fail "$1 returned $rc, expected $2"
    if grep -Eq 'secret_token|prj_example|team_example' log "$GITHUB_OUTPUT"; then
        fail "credential in logs or outputs"
    fi
    if [[ $rc != 0 || $1 != stage ]]; then
        [[ ! -s $GITHUB_OUTPUT ]] || fail "unexpected stage outputs"
    fi
    if [[ -z ${3:-} ]]; then
        if grep -q '^promote ' calls; then fail "unexpected promotion"; fi
    else
        [[ $(grep '^promote ' calls) == "promote $3" ]] || fail "wrong promotion"
    fi
}

echo dpl_old > domain-id
echo "$FPS_PREVIOUS" > tag
run stage 0
[[ $(cat "$GITHUB_OUTPUT") == $'staged=dpl_new\nprior=dpl_old' ]] || fail "wrong stage outputs"
[[ $(paste -sd ' ' calls) == 'lookup fps.yanzhenchen.ca deploy lookup dpl_new lookup fps.yanzhenchen.ca' ]] ||
    fail "stage did not check both sides of deployment"
VERCEL_ORG_ID=personal CLI_MODE=flat run stage 0
run promote 0 dpl_new
[[ $(cat domain-id) == dpl_new ]] || fail "staged deployment did not become live"
run revert 0 dpl_old
VERCEL_ORG_ID=personal run promote 0 dpl_new
VERCEL_ORG_ID=personal run revert 0 dpl_old
run revert 0

for reason in error denied malformed project target state; do
    BAD_KEY=fps.yanzhenchen.ca BAD="$reason" run stage 1
    if grep -q '^deploy$' calls; then fail "staged with unknown production deployment"; fi
done
for reason in error missing malformed project target state id; do
    BAD_KEY=dpl_new BAD="$reason" run stage 1
    BAD_KEY=dpl_new BAD="$reason" run promote 1
done
for mode in error invalid unsafe; do CLI_MODE="$mode" run stage 1; done
CLI_MODE=error run promote 1 dpl_new
CLI_MODE=stale run promote 1 dpl_new
FPS_STAGED_ID=--option run promote 1
FPS_PRIOR_ID='' run promote 1
FPS_STAGED_ID=dpl_old run promote 1
FPS_PREVIOUS=bad run stage 1
VERCEL_TOKEN='' run stage 1

MOVE_DURING_STAGE=dpl_foreign run stage 1
run promote 1
run revert 1
echo dpl_new > domain-id
BAD_KEY=dpl_old BAD=project run revert 1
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
run stage 0
[[ $(cat "$GITHUB_OUTPUT") == $'staged=dpl_new\nprior=' ]] || fail "bad bootstrap outputs"
run promote 0 dpl_new
run revert 0
echo "$count release site checks passed"
