#!/usr/bin/env bash
# Exercise the same plan -> wait -> check -> mark calls as deploy-web, using
# a local bare repository, a real checkout and scripted WebSocket responses.
set -euo pipefail
gate=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)/tools/publish_gate.sh
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
export GIT_AUTHOR_NAME=test GIT_AUTHOR_EMAIL=test@example.com
export GIT_COMMITTER_NAME=test GIT_COMMITTER_EMAIL=test@example.com
export GITHUB_OUTPUT="$work/out"
export FPS_WEB_SERVER_URL=wss://game.example
export FPS_POLL_SECONDS=1 FPS_RELEASE_WINDOW_SECONDS=10
export REMOTE_DIR="$work/origin.git"
export PROBES="$work/probes"
tag=refs/tags/client-live

git init --quiet --bare -b main "$REMOTE_DIR"
git init --quiet -b main "$work/src"
cd "$work/src"
git remote add origin "$REMOTE_DIR"
mkdir -p game/shared
commit() {
    echo "inline constexpr std::uint16_t kProtocolVersion = $1;" > game/shared/protocol.h
    git add game/shared/protocol.h
    git commit --quiet --allow-empty -m "version $1"
    git rev-parse HEAD
}
bad=$(commit unknown)
base=$(commit 7)
next=$(commit 7)
target=$(commit 8)
git push --quiet origin main
# Simulate same-protocol supersession and a tag outside main's history.
later=$(commit 8)
git push --quiet origin "$later:refs/heads/later"
git --git-dir="$REMOTE_DIR" update-ref "$tag" "$base"
git clone --quiet --no-hardlinks "$REMOTE_DIR" "$work/job"
cd "$work/job"
mkdir -p dist tools "$work/bin"
export GITHUB_SHA="$target" FPS_PREVIOUS="$base"

cat > tools/ws_smoke.py <<'PY'
import os
from pathlib import Path
import subprocess
import sys

log = Path(os.environ["PROBES"])
calls = len(log.read_text().splitlines())
with log.open("a") as f:
    f.write(" ".join(sys.argv[1:]) + "\n")
if calls + 1 == int(os.getenv("MOVE_AT", "0")):
    subprocess.run(["git", "--git-dir", os.environ["REMOTE_DIR"], "update-ref",
                    os.environ["MOVE_REF"], os.environ["MOVE_TO"]], check=True)
codes = os.environ["REPLIES"].split()
sys.exit(int(codes[min(calls, len(codes) - 1)]))
PY

# Move the remote tag AFTER the final ls-remote. A preliminary freshness
# check by itself must not be able to pass this test.
real_git=$(command -v git)
export REAL_GIT="$real_git"
cat > "$work/bin/git" <<'SH'
#!/usr/bin/env bash
set -eu
if [[ $1 == push && -n ${RACE_TO:-} ]]; then
    "$REAL_GIT" --git-dir="$REMOTE_DIR" update-ref refs/tags/client-live "$RACE_TO"
fi
exec "$REAL_GIT" "$@"
SH
chmod +x "$work/bin/git"
export PATH="$work/bin:$PATH"

count=0
assert_equal() {
    if [[ $1 != "$2" ]]; then
        echo "expected '$1', got '$2' at line ${BASH_LINENO[0]}" >&2
        cat "$work/log" >&2
        exit 1
    fi
    count=$((count + 1))
}
metadata() { printf '{"protocol":%s,"commit":"%s"}\n' "$1" "$2" > dist/version.json; }
remote_tag() { git --git-dir="$REMOTE_DIR" rev-parse -q --verify "$tag" || true; }
set_tag() { git --git-dir="$REMOTE_DIR" update-ref "$tag" "$1"; }
run() {  # stage, scripted responses, expected exit code
    local rc=0
    : > "$PROBES"
    : > "$GITHUB_OUTPUT"
    REPLIES="$2" "$gate" "$1" > "$work/log" 2>&1 || rc=$?
    assert_equal "$3" "$rc"
    if [[ $rc != 0 ]]; then assert_equal "" "$(cat "$GITHUB_OUTPUT")"; fi
}
field() { sed -n "s/^$1=//p" "$GITHUB_OUTPUT"; }
probes() { awk '{print $NF}' "$PROBES" | paste -sd ' ' -; }

echo 'A protocol change requires positive evidence of the current server'
metadata 8 "$target"
run plan '3 0' 0
assert_equal true "$(field publish)"
assert_equal true "$(field upgrade)"
assert_equal "$base" "$(field previous)"
assert_equal 8 "$(field protocol)"
assert_equal '8 7' "$(probes)"
assert_equal 'game.example 443 --tls --protocol 8' "$(head -1 "$PROBES")"
assert_equal "$base" "$(remote_tag)"
run plan '3 3' 1
run plan '3 1' 1
run plan 1 1
run plan 0 0
assert_equal true "$(field upgrade)"
assert_equal 8 "$(probes)"
assert_equal "$base" "$(remote_tag)"

echo 'Wait requires two consecutive successes and leaves the tag alone'
run wait '0 3 0 0' 0
assert_equal '8 8 8 8' "$(probes)"
assert_equal true "$(field publish)"
FPS_RELEASE_WINDOW_SECONDS=2 run wait 3 1
run check 3 1
run check 1 1
run check 0 0
assert_equal "$base" "$(remote_tag)"
assert_equal "$base" "$(git rev-parse "$tag")"

echo 'A successful mark uses the planned lease, even in an initially empty repository'
RACE_TO="$next" run mark 0 1
assert_equal "$next" "$(remote_tag)"
run mark 0 1
run check 0 1
set_tag "$base"
run mark 0 0
assert_equal "$target" "$(remote_tag)"
assert_equal '' "$(probes)"

echo 'An unchanged protocol tolerates an outage but never a known mismatch'
export FPS_PREVIOUS="$target"
run plan 1 0
assert_equal false "$(field upgrade)"
grep -q '::warning::' "$work/log"
run check 1 0
run plan 3 1
run check 3 1
run wait 0 1
FPS_WEB_SERVER_URL=ws://game.example:7778 run check 0 0
assert_equal 'game.example 7778 --no-tls --protocol 8' "$(cat "$PROBES")"
FPS_WEB_SERVER_URL=https://game.example run check 0 1

echo 'Malformed artifacts, stale tags and failed reads never trigger a release'
metadata 7 "$target"
run plan 0 1
metadata 8 "$next"
run plan 0 1
run check 0 1
run mark 0 1
metadata '"8"' "$target"
run plan 0 1
printf '{"commit":"%s","protocol":7,"protocol":8}' "$target" > dist/version.json
run plan 0 1
echo '{' > dist/version.json
run plan 0 1
rm dist/version.json
run plan 0 1
metadata 8 "$target"
GITHUB_SHA="$next" run plan 0 1
git remote set-url origin "$work/nonexistent"
run plan 0 1
assert_equal '' "$(probes)"
git remote set-url origin "$REMOTE_DIR"
set_tag "$bad"
run plan 0 1
set_tag "$later"
run plan 0 1
assert_equal '' "$(probes)"
set_tag "$base"
export FPS_PREVIOUS="$base"
unset FPS_PREVIOUS
run mark 0 1
export FPS_PREVIOUS="$base"
git --git-dir="$REMOTE_DIR" update-ref -d "$tag"
run plan 0 1
run wait 0 0
assert_equal false "$(field publish)"
run check 0 1
run mark 0 1

echo 'Bootstrap requires a successful live handshake and an empty lease'
git tag -d client-live >/dev/null
export FPS_PREVIOUS=""
run plan 1 1
run plan 3 1
run plan 0 0
assert_equal false "$(field upgrade)"
assert_equal 'previous=' "$(grep ^previous= "$GITHUB_OUTPUT")"
run check 1 1
run check 0 0
RACE_TO="$base" run mark 0 1
assert_equal "$base" "$(remote_tag)"
git --git-dir="$REMOTE_DIR" update-ref -d "$tag"
run mark 0 0
assert_equal "$target" "$(remote_tag)"

echo 'A moved head or tag invalidates a pending run even if the protocol still matches'
set_tag "$base"
export FPS_PREVIOUS="$base"
MOVE_AT=2 MOVE_REF="$tag" MOVE_TO="$next" run wait 0 0
assert_equal false "$(field publish)"
assert_equal "$next" "$(remote_tag)"
set_tag "$base"
MOVE_AT=1 MOVE_REF=refs/heads/main MOVE_TO="$later" run check 0 1
run plan 0 0
assert_equal false "$(field publish)"
assert_equal '' "$(probes)"
echo 'After verified promotion, record the actual client even if main has advanced'
run mark 0 0
assert_equal "$target" "$(remote_tag)"
set_tag "$base"
RACE_TO="$next" run mark 0 1
assert_equal "$next" "$(remote_tag)"
set_tag "$base"
git --git-dir="$REMOTE_DIR" update-ref refs/heads/main "$target"
MOVE_AT=2 MOVE_REF=refs/heads/main MOVE_TO="$later" run wait 0 0
assert_equal false "$(field publish)"
assert_equal "$base" "$(remote_tag)"

echo "publish gate: $count assertions passed"
