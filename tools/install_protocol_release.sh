#!/usr/bin/env bash
# Run as the deployment user on the T14. Re-run after updating the scripts.
# --uninstall removes only the managed schedule, leaving files and state intact.
set -euo pipefail
umask 077

usage() { echo "Usage: $0 [--uninstall]"; }
remove=0
case "${1:-}" in
    --uninstall) remove=1 ;;
    --help|-h) usage; exit 0 ;;
    "") ;;
    *) usage >&2; exit 1 ;;
esac
[[ $# -le 1 && ${HOME:-} == /* && $HOME != / ]] || { usage >&2; exit 1; }

here=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
dest="$HOME/.local/share/fps-rollout"
work=$(mktemp -d)
stage=""
cleanup() {
    rm -rf "$work"
    if [[ -n $stage ]]; then rm -rf "$stage"; fi
}
trap cleanup EXIT
user=$(id -un)

read_cron() {
    local rc=0
    LC_ALL=C crontab -l > "$1" 2> "$work/errors" || rc=$?
    if [[ $rc == 0 && ! -s $work/errors ]]; then return; fi
    # A permission error or partial listing must never replace a real crontab.
    if [[ $rc == 1 && ! -s $1 && $(cat "$work/errors") == "no crontab for $user" ]]; then
        return
    fi
    echo "Cannot safely read $user's crontab" >&2
    cat "$work/errors" >&2
    exit 1
}

read_cron "$work/current"
# HOME is expanded by cron's shell. This also keeps percent signs in an
# actual home path out of the crontab format, where they mean newlines.
# shellcheck disable=SC2016
entry='* * * * * export PATH=/usr/local/bin:/usr/bin:/bin; /usr/bin/python3 -EsB "$HOME/.local/share/fps-rollout/protocol_release.py" 2>&1 | logger -t fps-rollout'
awk -v entry="$entry" -v remove="$remove" '
    $0 == entry { if (!seen++ && !remove) print entry; next }
    { print }
    END { if (!seen && !remove) print entry }
' "$work/current" > "$work/next"

if (( !remove )); then
    [[ ! -L $dest ]] || { echo "Refusing a symlink at $dest" >&2; exit 1; }
    mkdir -p "$dest"
    chmod 700 "$dest"
    stage=$(mktemp -d "$dest/.install.XXXXXX")
    for file in release_request.py protocol_release.py; do
        install -m 600 "$here/$file" "$stage/$file"
        [[ ! -d $dest/$file ]] || { echo "Unexpected directory at $dest/$file" >&2; exit 1; }
    done
    # Replace each script atomically, with the entrypoint last.
    for file in release_request.py protocol_release.py; do
        mv -f "$stage/$file" "$dest/$file"
    done
fi

if ! cmp -s "$work/current" "$work/next"; then
    read_cron "$work/again"
    cmp -s "$work/current" "$work/again" || {
        echo "Crontab changed during installation. Retry after edits finish." >&2
        exit 1
    }
    crontab - < "$work/next"
fi
if (( remove )); then
    echo "Removed the fps-rollout schedule. Files and state were retained."
else
    echo "Installed fps-rollout for $user. Check journalctl -t fps-rollout."
fi
