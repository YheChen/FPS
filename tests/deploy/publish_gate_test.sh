#!/usr/bin/env bash
# Decision-table tests for tools/publish_gate.sh: when deploy-web may publish
# the web client, and how it releases a protocol bump server first.
#
# The release exists because the hand-released version of it was never
# released: in December 2026 main went red on ~50 pushes in a row, every one
# of them this gate holding a protocol bump nobody deployed. Cases 4-10 are
# the release and the ways it has to back out of one.
#
# No network and no server. The probe is a stub that answers from a scripted
# list of exit codes, "GitHub" is a bare repository in a temp directory, and
# sleeping is `true`, so a 25-minute release window runs in milliseconds.
#
# Usage: tests/deploy/publish_gate_test.sh
set -uo pipefail

SCRIPT_DIR=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
GATE="$SCRIPT_DIR/../../tools/publish_gate.sh"
[ -x "$GATE" ] || GATE="bash $GATE"

WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT

PASSED=0
FAILED=0

fail() { echo "  FAIL: $*"; FAILED=$((FAILED + 1)); }
pass() { PASSED=$((PASSED + 1)); }

check() {  # check <description> <expected> <actual>
    if [ "$2" = "$3" ]; then pass; else fail "$1: expected '$2', got '$3'"; fi
}

check_contains() {  # check_contains <description> <needle> <haystack>
    case "$3" in
        *"$2"*) pass ;;
        *) fail "$1: expected output to mention '$2'"; echo "--- output ---"; echo "$3" ;;
    esac
}

# --- the server stub ---------------------------------------------------------
# Stands in for tools/ws_smoke.py: 0 speaks the protocol, 3 answered with a
# different one, 1 did not answer. FAKE_PROBE_EXITS is consumed one per call
# and its last entry repeats. FAKE_PROBE_HOOK runs on call FAKE_PROBE_HOOK_AT,
# which is how a test pushes to main while the gate is waiting.
cat > "$WORK/probe" <<'STUB'
#!/usr/bin/env bash
n=0
[ -r "$FAKE_PROBE_COUNT" ] && n=$(cat "$FAKE_PROBE_COUNT")
n=$((n + 1))
echo "$n" > "$FAKE_PROBE_COUNT"
if [ "${FAKE_PROBE_HOOK_AT:-0}" = "$n" ]; then
    bash -c "$FAKE_PROBE_HOOK"
fi
read -r -a exits <<< "${FAKE_PROBE_EXITS:-0}"
exit "${exits[$((n - 1))]:-${exits[${#exits[@]} - 1]}}"
STUB
chmod +x "$WORK/probe"

export FPS_PROBE="$WORK/probe"
export FPS_SLEEP=true
export FPS_POLL_SECONDS=1 FPS_RELEASE_WINDOW_SECONDS=5 FPS_RELEASE_GRACE_SECONDS=3
export FPS_WEB_SERVER_URL=wss://game.example
WINDOW_POLLS=5
GRACE_POLLS=3

# --- a repository that looks like GitHub -------------------------------------
export GIT_AUTHOR_NAME=test GIT_AUTHOR_EMAIL=test@example.com
export GIT_COMMITTER_NAME=test GIT_COMMITTER_EMAIL=test@example.com

ORIGIN="$WORK/origin.git"
SRC="$WORK/src"
git init --quiet --bare -b main "$ORIGIN"
git init --quiet -b main "$SRC"
git -C "$SRC" remote add origin "file://$ORIGIN"

commit_with_protocol() {  # commit_with_protocol <version> <message> -> sha
    mkdir -p "$SRC/game/shared"
    printf 'inline constexpr std::uint16_t kProtocolVersion = %s;\n' "$1" \
        > "$SRC/game/shared/protocol.h"
    git -C "$SRC" add -A
    git -C "$SRC" commit --quiet --allow-empty -m "$2"
    git -C "$SRC" push --quiet origin main
    git -C "$SRC" rev-parse HEAD
}

# What a successful deploy-web leaves behind.
published_is() {
    git -C "$SRC" tag -f client-live "$1" >/dev/null 2>&1
    git -C "$SRC" push --quiet -f origin refs/tags/client-live
}
remote_tag() { git ls-remote "$ORIGIN" refs/tags/client-live | cut -f1; }

# A job's checkout, made while its commit is main's head, as CI's is. Each
# case gets its own, plus its own output files, so nothing leaks between them.
JOB_N=0
new_job() {  # new_job <sha>
    JOB_N=$((JOB_N + 1))
    JOB="$WORK/job$JOB_N"
    git clone --quiet --depth=1 "file://$ORIGIN" "$JOB"
    check "job checkout is at its commit" "$1" "$(git -C "$JOB" rev-parse HEAD)"
    export FPS_SHA="$1"
    export FAKE_PROBE_COUNT="$WORK/probes$JOB_N"
    export FPS_RESTORE_FILE="$WORK/restore$JOB_N"
    export GITHUB_OUTPUT="$WORK/output$JOB_N"
    export GITHUB_STEP_SUMMARY="$WORK/summary$JOB_N"
    export FPS_CAN_RELEASE=true
    unset FAKE_PROBE_HOOK_AT FAKE_PROBE_HOOK FPS_CLIENT_TAG
    rm -f "$FAKE_PROBE_COUNT" "$FPS_RESTORE_FILE" "$GITHUB_OUTPUT" "$GITHUB_STEP_SUMMARY"
}
run_gate() { (cd "$JOB" && $GATE "$@") 2>&1; }
decision() { cat "$GITHUB_OUTPUT" 2>/dev/null; }
probes() { cat "$FAKE_PROBE_COUNT" 2>/dev/null || echo 0; }
restore_pending() { if [ -f "$FPS_RESTORE_FILE" ]; then echo yes; else echo no; fi; }

BASE=$(commit_with_protocol 7 "base")
published_is "$BASE"

# =============================================================================
echo "1. the server already speaks this client's protocol: publish, touch nothing"
C1=$(commit_with_protocol 8 "bump to 8, server already deployed by hand")
new_job "$C1"
export FAKE_PROBE_EXITS="0"
OUT=$(run_gate); RC=$?
check "exit code" 0 "$RC"
check "decision" "publish=true" "$(decision)"
check "tag untouched" "$BASE" "$(remote_tag)"
check "asked once" 1 "$(probes)"
check "nothing to restore" no "$(restore_pending)"
published_is "$C1"   # the job's later steps would do this

# =============================================================================
echo "2. protocol unchanged and the server does not answer: publish, with a warning"
C2=$(commit_with_protocol 8 "a client change at the same protocol")
new_job "$C2"
export FAKE_PROBE_EXITS="1"
OUT=$(run_gate); RC=$?
check "exit code" 0 "$RC"
check "decision" "publish=true" "$(decision)"
check_contains "warns" "cannot make anything worse" "$OUT"
check "tag untouched" "$C1" "$(remote_tag)"

# =============================================================================
echo "3. protocol moved and the server does not answer: hold, touch nothing"
C3=$(commit_with_protocol 9 "bump to 9")
new_job "$C3"
export FAKE_PROBE_EXITS="1"
OUT=$(run_gate); RC=$?
check "exit code" 1 "$RC"
check "no decision" "" "$(decision)"
check_contains "says why" "cannot release a server that does not answer" "$OUT"
check "tag untouched" "$C1" "$(remote_tag)"

# =============================================================================
echo "4. THE RELEASE: the server is on the old protocol, so it goes first"
new_job "$C3"
export FAKE_PROBE_EXITS="3 3 3 0"   # the host deploys between polls 2 and 3
OUT=$(run_gate); RC=$?
check "exit code" 0 "$RC"
check "decision" "publish=true" "$(decision)"
check "tag moved to this commit, so the host deploys the server" "$C3" "$(remote_tag)"
check "asked until it answered" 4 "$(probes)"
check "remembers what to put back" "$C1" "$(cat "$FPS_RESTORE_FILE" 2>/dev/null)"
check_contains "says so" "released: client-live" "$OUT"

echo "4b. ...and if the publish after it fails, the tag goes back"
OUT=$(run_gate restore); RC=$?
check "restore exit code" 0 "$RC"
check "tag back on the published client" "$C1" "$(remote_tag)"
check "restore done" no "$(restore_pending)"
check_contains "warns players may be locked out" "did not publish its client" "$OUT"

# =============================================================================
echo "5. the server never moves: tag back, grace period, then hold"
new_job "$C3"
export FAKE_PROBE_EXITS="3"
OUT=$(run_gate); RC=$?
check "exit code" 1 "$RC"
check "no decision" "" "$(decision)"
check "tag back on the published client" "$C1" "$(remote_tag)"
check "asked through the window and the grace" $((1 + WINDOW_POLLS + GRACE_POLLS)) "$(probes)"
check "restore done" no "$(restore_pending)"
check_contains "says the hold is back" "the hold is in place" "$OUT"

# =============================================================================
echo "6. the server moves late, after the tag went back: publish anyway"
# The host read the tag just before it was put back, and was still building.
new_job "$C3"
export FAKE_PROBE_EXITS="3 3 3 3 3 3 3 0"   # 1 + 5 window polls + the 2nd grace poll
OUT=$(run_gate); RC=$?
check "exit code" 0 "$RC"
check "decision" "publish=true" "$(decision)"
check_contains "says so" "moved late" "$OUT"
check "restore done" no "$(restore_pending)"

# =============================================================================
echo "7. the credentials check did not pass: hold without releasing"
published_is "$C1"
new_job "$C3"
export FPS_CAN_RELEASE=false
export FAKE_PROBE_EXITS="3"
OUT=$(run_gate); RC=$?
check "exit code" 1 "$RC"
check "tag untouched" "$C1" "$(remote_tag)"
check "asked once" 1 "$(probes)"
check_contains "says why" "could not prove it can publish" "$OUT"

# =============================================================================
echo "8. superseded before releasing: main already speaks a newer protocol"
new_job "$C3"
C4=$(commit_with_protocol 10 "bump to 10, pushed while 9's CI ran")
export FAKE_PROBE_EXITS="3"
OUT=$(run_gate); RC=$?
check "exit code" 0 "$RC"
check "decision" "publish=false" "$(decision)"
check "tag untouched" "$C1" "$(remote_tag)"
check "asked once" 1 "$(probes)"
check_contains "says so" "superseded" "$OUT"

# =============================================================================
echo "9. superseded while waiting: tag back, stand down"
new_job "$C4"
export FAKE_PROBE_HOOK_AT=3
export FAKE_PROBE_HOOK="cd '$SRC' && printf 'inline constexpr std::uint16_t kProtocolVersion = 11;\n' > game/shared/protocol.h && git commit --quiet -am 'bump to 11' && git push --quiet origin main"
export FAKE_PROBE_EXITS="3"
OUT=$(run_gate); RC=$?
check "exit code" 0 "$RC"
check "decision" "publish=false" "$(decision)"
check "tag back on the published client" "$C1" "$(remote_tag)"
check "stopped as soon as main moved" 3 "$(probes)"
check "restore done" no "$(restore_pending)"
C5=$(git -C "$SRC" rev-parse HEAD)

# =============================================================================
echo "10. a newer head at the SAME protocol does not supersede"
new_job "$C5"
export FAKE_PROBE_HOOK_AT=2
export FAKE_PROBE_HOOK="cd '$SRC' && git commit --quiet --allow-empty -m 'same protocol' && git push --quiet origin main"
export FAKE_PROBE_EXITS="3 3 3 0"
OUT=$(run_gate); RC=$?
check "exit code" 0 "$RC"
check "decision" "publish=true" "$(decision)"
check "tag on this commit" "$C5" "$(remote_tag)"
check "kept waiting" 4 "$(probes)"

# =============================================================================
echo "11. no client was ever published: nothing to break, publish"
new_job "$(git -C "$SRC" rev-parse HEAD)"
export FPS_CLIENT_TAG=client-never
export FAKE_PROBE_EXITS="3"
OUT=$(run_gate); RC=$?
check "exit code" 0 "$RC"
check "decision" "publish=true" "$(decision)"
check "no tag created" "" "$(git ls-remote "$ORIGIN" refs/tags/client-never | cut -f1)"

# =============================================================================
echo "12. restore with nothing to put back does nothing"
new_job "$(git -C "$SRC" rev-parse HEAD)"
TAG_BEFORE=$(remote_tag)
OUT=$(run_gate restore); RC=$?
check "exit code" 0 "$RC"
check "tag untouched" "$TAG_BEFORE" "$(remote_tag)"

echo
echo "publish gate: $PASSED passed, $FAILED failed"
[ "$FAILED" -eq 0 ]
