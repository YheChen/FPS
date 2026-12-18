#!/usr/bin/env bash
# Decides whether deploy-web may publish this commit's web client, and when
# the protocol moved, releases the server first instead of waiting for
# somebody to do it by hand.
#
# THE HOLD. A client and a server on different protocols cannot talk, and
# there is no in-protocol compatibility. So a protocol bump holds both halves:
# tools/server_autodeploy.sh on the host will not deploy a server the
# published client cannot talk to (it compares main's protocol with the
# `client-live` tag's), and this job will not publish a client the live
# server cannot talk to (it asks the server).
#
# Until December 2026 the hold was released by hand: `--force` on the host,
# then re-run this job. Then merges started landing many times a day and
# nobody released it. main went red on ~50 pushes in a row, every one of them
# this hold, while the game stayed on protocol 19 and main reached 42.
#
# THE RELEASE. When the protocol moved and the live server answers with a
# different one, this job is the one party that knows everything a release
# needs: its client is built and smoke-tested, the step before this one
# proved the Vercel credentials work, and it can see whether its commit is
# still the head of main. So it releases the hold itself, server first,
# through the one input the host reads:
#
#   1. Move `client-live` to this commit. The host's next timer run (every
#      ten minutes) sees main and the tag agree, and deploys the server.
#   2. Ask the server every POLL seconds, for up to WINDOW, whether it speaks
#      this client's protocol. The moment it does, publish (the job's next
#      steps). Players get ServerReject(VersionMismatch) from the server swap
#      until that publish lands, about a minute, and the client waits it out.
#   3. If the server never moves, put the tag back, then keep asking for
#      GRACE, which is longer than a server deploy takes: the host may have
#      read the tag just before it went back and be building. Then give up,
#      loudly, with the hold back in place.
#
# So `client-live` means "the client the live server must speak to": the
# published one, or for the minutes of a release, the one about to be.
#
# A newer push SUPERSEDES this one when main's head is a different commit
# with a different protocol: the host will deploy that, so this client can
# never go live. Stand down, putting the tag back if this job moved it. A
# newer head with the SAME protocol does not supersede: the host deploys it,
# it speaks this protocol, and this client is safe to publish until the newer
# run publishes its own.
#
# Usage:
#   tools/publish_gate.sh            decide; writes publish=true|false to
#                                    $GITHUB_OUTPUT. Exit 1 means held.
#   tools/publish_gate.sh restore    put `client-live` back if this job moved
#                                    it and never published (run if: always())
#
# Every input has an environment override, so tests/deploy/publish_gate_test.sh
# runs against a temp repository and a fake server with no network.
set -uo pipefail

REMOTE="${FPS_REMOTE:-origin}"
TAG="${FPS_CLIENT_TAG:-client-live}"
SHA="${FPS_SHA:-$(git rev-parse HEAD)}"
read -r -a PROBE <<< "${FPS_PROBE:-python3 tools/ws_smoke.py}"
SLEEP="${FPS_SLEEP:-sleep}"
POLL_SECONDS="${FPS_POLL_SECONDS:-20}"
WINDOW_SECONDS="${FPS_RELEASE_WINDOW_SECONDS:-1500}"
GRACE_SECONDS="${FPS_RELEASE_GRACE_SECONDS:-900}"
RESTORE_FILE="${FPS_RESTORE_FILE:-${RUNNER_TEMP:-/tmp}/client-live-restore}"
OUTPUT="${GITHUB_OUTPUT:-/dev/null}"
SUMMARY="${GITHUB_STEP_SUMMARY:-/dev/null}"

say() { echo "[publish-gate] $*"; }
short() { printf '%s' "${1:0:7}"; }
summary() { printf '%s\n' "$@" >> "$SUMMARY"; }
decide() { echo "publish=$1" >> "$OUTPUT"; }

protocol_at() {  # protocol_at <commit>
    git show "$1:game/shared/protocol.h" 2>/dev/null |
        grep -oE 'kProtocolVersion = [0-9]+' | grep -oE '[0-9]+'
}

# main's head, fetched so its protocol can be read. A checkout is shallow and
# knows nothing of commits pushed after it.
main_head() {
    git fetch --quiet --depth=1 "$REMOTE" "+refs/heads/main:refs/remotes/$REMOTE/main" ||
        return 1
    git rev-parse "refs/remotes/$REMOTE/main"
}

move_tag() {  # move_tag <commit>
    git tag -f "$TAG" "$1" >/dev/null && git push --quiet -f "$REMOTE" "refs/tags/$TAG"
}

# Puts the tag back on the client that was published before this job moved
# it. That commit is local: the decide pass fetched the tag before moving it.
# (A release only ever happens when some client was published -- with none,
# the protocol counts as unchanged -- so there is always one to go back to.)
restore_tag() {
    [ -f "$RESTORE_FILE" ] || return 0
    local previous
    previous=$(cat "$RESTORE_FILE")
    [ -n "$previous" ] || return 1
    move_tag "$previous" || return 1
    say "$TAG is back at $(short "$previous")"
    rm -f "$RESTORE_FILE"
}

if [ "${1:-}" = "restore" ]; then
    [ -f "$RESTORE_FILE" ] || exit 0
    say "this job moved $TAG for a release and did not publish; putting it back"
    restore_tag || { echo "::error::could not put $TAG back; the host may deploy a server no published client can reach"; exit 1; }
    echo "::error::released the server for protocol $(protocol_at "$SHA") but did not publish its client. If the live server already speaks it, players are locked out until this job is re-run."
    exit 0
fi

BUILT=$(protocol_at "$SHA")
[ -n "$BUILT" ] || { echo "::error::could not read kProtocolVersion at $(short "$SHA")"; exit 1; }

# Not fetched by a default checkout, and its absence means something -- no
# client has ever been published -- so failing to get it is not an error.
git fetch --quiet --depth=1 "$REMOTE" "+refs/tags/$TAG:refs/tags/$TAG" 2>/dev/null || true
PUBLISHED_SHA=$(git rev-parse -q --verify "refs/tags/$TAG^{commit}" 2>/dev/null || true)
PUBLISHED=""
[ -n "$PUBLISHED_SHA" ] && PUBLISHED=$(protocol_at "$PUBLISHED_SHA")
say "built protocol: $BUILT | published: ${PUBLISHED:-<none>}"

# wss://host[:port] -> host, port, and whether to wrap in TLS.
URL="${FPS_WEB_SERVER_URL:?set FPS_WEB_SERVER_URL}"
SCHEME=${URL%%://*}
HOSTPORT=${URL#*://}
HOSTPORT=${HOSTPORT%%/*}
HOST=${HOSTPORT%%:*}
PORT=${HOSTPORT##*:}
if [ "$PORT" = "$HOST" ]; then
    if [ "$SCHEME" = "wss" ]; then PORT=443; else PORT=80; fi
fi
if [ "$SCHEME" = "wss" ]; then TLS=--tls; else TLS=--no-tls; fi

probe() { "${PROBE[@]}" "$HOST" "$PORT" "$TLS" --protocol "$BUILT"; }
probe_quietly() { probe >/dev/null 2>&1; }

say "probing $SCHEME://$HOST:$PORT with protocol $BUILT"
RC=0
probe || RC=$?
if [ "$RC" -eq 0 ]; then
    say "the live server speaks protocol $BUILT"
    decide true
    exit 0
fi

# ws_smoke exits 3 when the server answered and speaks something else, and
# anything else when nothing answered. Only the first is evidence.
if [ "$RC" -eq 3 ]; then
    DETAIL="the live server is up and does NOT speak protocol $BUILT"
else
    DETAIL="the live server could not be reached (ws_smoke exit $RC)"
fi

if [ "$BUILT" = "${PUBLISHED:-$BUILT}" ]; then
    echo "::warning::$DETAIL, but this client's protocol ($BUILT) is unchanged since the published one, so publishing it cannot make anything worse."
    decide true
    exit 0
fi

if [ "$RC" -ne 3 ]; then
    # Nothing to release TO: a host that does not answer will not be running
    # its timer either. Keep the hold, and keep it visible.
    summary "### Client deploy held" "" \
        "This client speaks protocol \`$BUILT\`, the published one speaks \`$PUBLISHED\`, and $DETAIL." "" \
        "A protocol bump releases itself by letting the server go first, and that needs a server that answers. Check the host (docs/deploy.md section 6), then re-run this job."
    echo "::error::$DETAIL; cannot release a server that does not answer"
    exit 1
fi

if ! HEAD=$(main_head); then
    echo "::error::could not read main from $REMOTE"
    exit 1
fi
if [ "$HEAD" != "$SHA" ] && [ "$(protocol_at "$HEAD")" != "$BUILT" ]; then
    say "superseded: main is at $(short "$HEAD") with protocol $(protocol_at "$HEAD"); that run releases instead"
    summary "### Superseded" "" \
        "main moved to \`$(short "$HEAD")\`, which speaks a different protocol. Its run releases and publishes; this client would never have gone live."
    decide false
    exit 0
fi

# A release locks players out until this job publishes, so it must be able
# to. On 2026-12-16 VERCEL_TOKEN had expired with the server already on the
# new protocol, and the client had to be published by hand. The workflow
# checks the credentials in an earlier step; anything but a clear yes holds.
if [ "${FPS_CAN_RELEASE:-false}" != "true" ]; then
    summary "### Client deploy held" "" \
        "This client speaks protocol \`$BUILT\` and the live server does not. Releasing the server first would lock players out until this job publishes, and the Vercel credentials check did not pass, so it might not. Fix VERCEL_TOKEN (docs/deploy.md section 5), then re-run this job."
    echo "::error::not releasing the server: this job could not prove it can publish the client afterwards"
    exit 1
fi

printf '%s\n' "$PUBLISHED_SHA" > "$RESTORE_FILE"
if ! move_tag "$SHA"; then
    rm -f "$RESTORE_FILE"
    echo "::error::could not move $TAG to release the server"
    exit 1
fi
say "released: $TAG -> $(short "$SHA") (protocol $BUILT); the host deploys the server on its next timer run"
summary "### Protocol $PUBLISHED -> $BUILT: server first" "" \
    "Moved \`$TAG\` to \`$(short "$SHA")\` so the host deploys the protocol $BUILT server, and waited for it to answer before publishing. Players were refused (VersionMismatch) only between the server swap and the publish."

POLLS=$(( (WINDOW_SECONDS + POLL_SECONDS - 1) / POLL_SECONDS ))
for ((i = 1; i <= POLLS; i++)); do
    "$SLEEP" "$POLL_SECONDS"
    if probe_quietly; then
        say "the server speaks protocol $BUILT after ~$((i * POLL_SECONDS)) s; publishing"
        decide true
        exit 0
    fi
    # A failed fetch is not news; try again next poll.
    if HEAD=$(main_head) && [ "$HEAD" != "$SHA" ] && [ "$(protocol_at "$HEAD")" != "$BUILT" ]; then
        say "superseded while waiting: main is at $(short "$HEAD") with protocol $(protocol_at "$HEAD")"
        restore_tag || { echo "::error::could not put $TAG back"; exit 1; }
        summary "" "Superseded while waiting by \`$(short "$HEAD")\`; \`$TAG\` put back. That run releases instead."
        decide false
        exit 0
    fi
done

say "the server did not move in $WINDOW_SECONDS s; putting $TAG back"
restore_tag || { echo "::error::could not put $TAG back"; exit 1; }
GRACE_POLLS=$(( (GRACE_SECONDS + POLL_SECONDS - 1) / POLL_SECONDS ))
for ((i = 1; i <= GRACE_POLLS; i++)); do
    "$SLEEP" "$POLL_SECONDS"
    if probe_quietly; then
        # The host read the tag before it went back. The server has moved, so
        # this client is now the only one that can reach it: publish it.
        say "the server moved late (after the tag went back); publishing"
        decide true
        exit 0
    fi
done

summary "" "**The server never moved.** \`$TAG\` is back where it was and the hold is in place. Look at the host's timer (\`journalctl -u fps-autodeploy\`), then re-run this job."
echo "::error::the server did not deploy protocol $BUILT within $((WINDOW_SECONDS + GRACE_SECONDS)) s; $TAG is back and the hold is in place"
exit 1
