#!/usr/bin/env bash
# CI side of the server-first rollout. plan and wait write step outputs.
# check runs immediately before promotion, mark only after live verification.
# The host observes the waiting job. Only mark can change client-live.
set -euo pipefail

fail() { echo "::error::$*" >&2; exit 1; }
say() { echo "[publish-gate] $*"; }
stage=${1:-}
case "$stage" in
    plan|wait|check|mark) ;;
    *) fail "usage: $0 plan|wait|check|mark" ;;
esac
sha=${GITHUB_SHA:?missing GITHUB_SHA}
tag=refs/tags/client-live
[[ $sha =~ ^[a-f0-9]{40}$ && $(git rev-parse HEAD) = "$sha" ]] ||
    fail "checkout does not match GITHUB_SHA"
export GIT_TERMINAL_PROMPT=0

# Include transport time in the deadline. ws_smoke has per-socket timeouts,
# but a slow connection or a stalled git fetch can take longer than a poll.
deadline=$((SECONDS + 240))
bounded() {
    local left=$((deadline - SECONDS))
    (( left > 0 )) || fail "publish gate timed out"
    if (( left > 45 )); then left=45; fi
    python3 -c 'import os, signal, sys
signal.alarm(int(sys.argv[1]))
os.execvp(sys.argv[2], sys.argv[2:])' "$left" "$@"
}

protocol_at() {
    local version
    version=$(git show "$1:game/shared/protocol.h" |
        sed -nE 's/^[[:space:]]*inline constexpr std::uint16_t kProtocolVersion = ([0-9]+);.*/\1/p') ||
        return 1
    [[ $version =~ ^[1-9][0-9]{0,4}$ ]] || return 1
    (( version <= 65535 )) || return 1
    echo "$version"
}

built=$(protocol_at "$sha") || fail "invalid protocol in checkout"
python3 - "$sha" "$built" <<'PY' || fail "dist/version.json must identify this commit and protocol"
import json
import sys

with open("dist/version.json", encoding="utf-8") as f:
    data = json.load(f, object_pairs_hook=tuple)
# Reject duplicate keys and JSON booleans (True == 1 in Python).
if (not isinstance(data, tuple) or len(data) != 2 or
        dict(data) != {"commit": sys.argv[1], "protocol": int(sys.argv[2])} or
        type(dict(data)["protocol"]) is not int):
    sys.exit(1)
PY

read_refs() {
    local refs id ref
    refs=$(bounded git ls-remote --refs origin refs/heads/main "$tag") ||
        fail "cannot read remote release refs"
    main=""
    live=""
    while IFS=$'\t' read -r id ref; do
        [[ $id =~ ^[a-f0-9]{40}$ ]] || fail "invalid remote object ID"
        case "$ref" in
            refs/heads/main) main=$id ;;
            "$tag") live=$id ;;
            *) fail "unexpected release ref" ;;
        esac
    done <<< "$refs"
    [[ -n $main ]] || fail "remote main is missing"
}

read_refs
if [[ $stage == plan ]]; then
    previous=$live
    # deploy-web checks out main history and tags. A vanished remote tag
    # after checkout is not proof this is a new deployment.
    if [[ -z $live ]] && git show-ref --quiet --verify "$tag"; then
        fail "client-live disappeared since checkout"
    fi
else
    previous=${FPS_PREVIOUS?missing FPS_PREVIOUS from plan}
    [[ -z $previous || $previous =~ ^[a-f0-9]{40}$ ]] || fail "invalid planned client-live"
fi

upgrade=false
result() {
    say "$stage: publish=$1, protocol=$built, upgrade=$upgrade"
    {
        echo "publish=$1"
        echo "upgrade=$upgrade"
        echo "previous=$previous"
        echo "protocol=$built"
    } >> "${GITHUB_OUTPUT:?missing GITHUB_OUTPUT}"
}

require_current() {
    # Once production is verified, its tag must reflect what users receive
    # even if a new commit landed during promotion. The tag lease still applies.
    if [[ $live != "$previous" || ( $stage != mark && $main != "$sha" ) ]]; then
        case "$stage" in
            plan|wait)
                say "superseded: main or client-live moved"
                result false
                exit 0 ;;
            *) fail "main or client-live moved since plan" ;;
        esac
    fi
}
require_current

published=""
if [[ -n $previous ]]; then
    if [[ $(git cat-file -t "$previous") != commit ]] ||
       ! git merge-base --is-ancestor "$previous" "$sha"; then
        fail "client-live must point directly to a commit on main"
    fi
    published=$(protocol_at "$previous") || fail "invalid protocol at client-live"
    if [[ $published != "$built" ]]; then upgrade=true; fi
fi

if [[ $stage == mark ]]; then
    # An empty lease creates the first tag only if it is still absent.
    bounded git push --quiet "--force-with-lease=$tag:$previous" origin "$sha:$tag" ||
        fail "client-live update rejected"
    say "verified client-live at $sha"
    exit 0
fi

# The smoke test issues GET /, so reject endpoints it cannot actually test.
url=${FPS_WEB_SERVER_URL:?missing FPS_WEB_SERVER_URL}
[[ $url =~ ^(wss?)://([a-zA-Z0-9.-]+)(:([1-9][0-9]{0,4}))?/?$ ]] ||
    fail "invalid server WebSocket URL"
host=${BASH_REMATCH[2]}
port=${BASH_REMATCH[4]:-}
if [[ ${BASH_REMATCH[1]} == wss ]]; then
    tls=--tls; port=${port:-443}
else
    tls=--no-tls; port=${port:-80}
fi
(( port <= 65535 )) || fail "invalid server port"
handshake() { bounded python3 tools/ws_smoke.py "$host" "$port" "$tls" --protocol "$1"; }

if [[ $stage == wait ]]; then
    [[ $upgrade == true ]] || fail "no protocol upgrade to wait for"
    window=${FPS_RELEASE_WINDOW_SECONDS:-1200}
    poll=${FPS_POLL_SECONDS:-20}
    [[ $window =~ ^[1-9][0-9]{0,3}$ && $poll =~ ^[1-9][0-9]{0,3}$ ]] || fail "invalid wait settings"
    (( window <= 1200 && poll < window )) || fail "invalid wait settings"
    deadline=$((SECONDS + window))
    stable=0
    while (( SECONDS < deadline )); do
        if handshake "$built"; then
            stable=$((stable + 1))
        else
            stable=0
        fi
        read_refs
        require_current
        if (( stable == 2 && SECONDS < deadline )); then
            result true
            exit 0
        fi
        remaining=$((deadline - SECONDS))
        (( remaining > poll )) || break
        sleep "$poll"
    done
    fail "server did not stably accept protocol $built within ${window}s"
fi

rc=0
handshake "$built" || rc=$?
case "$rc" in
    0) ;;
    3)
        [[ $stage == plan && $upgrade == true ]] ||
            fail "server rejected protocol $built"
        # A mismatch alone says nothing about what version the host runs.
        handshake "$published" || fail "server does not accept client-live either"
        ;;
    1)
        [[ $published == "$built" ]] || fail "cannot verify server for a protocol change or bootstrap"
        echo "::warning::server unreachable, retaining published protocol $built"
        ;;
    *) fail "server probe failed with status $rc" ;;
esac
read_refs
require_current
if [[ $stage == plan ]]; then result true; fi
