#!/usr/bin/env bash
# Exercise only a fake per-user crontab and temporary HOME.
set -euo pipefail
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
tools=$(cd "$(dirname "${BASH_SOURCE[0]}")/../../tools" && pwd)
mkdir -p "$work/bin" "$work/source" "$work/home with spaces"
export HOME="$work/home with spaces"
dest="$HOME/.local/share/fps-rollout"
script="$work/source/install_protocol_release.sh"
cp "$tools/install_protocol_release.sh" "$script"
for file in release_request.py protocol_release.py; do
    echo "# fixture $file" > "$work/source/$file"
done
export CRON="$work/cron"
cat > "$work/bin/crontab" <<'SH'
#!/usr/bin/env bash
set -eu
case "$1" in
    -l)
        [[ $LC_ALL == C ]] || exit 42
        case "${FAULT:-}" in
            denied) echo "access denied" >&2; exit 1 ;;
            partial) echo "MAILTO=test"; echo "no crontab for $(id -un)" >&2; exit 1 ;;
            wrong-user) echo "no crontab for somebody-else" >&2; exit 1 ;;
            wrong-code) echo "no crontab for $(id -un)" >&2; exit 2 ;;
            changed)
                if [[ -e $CRON.read ]]; then echo '# edit' >> "$CRON"; fi
                touch "$CRON.read" ;;
        esac
        if [[ ! -e $CRON ]]; then echo "no crontab for $(id -un)" >&2; exit 1; fi
        cat "$CRON" ;;
    -)
        [[ ${FAULT:-} != write ]] || exit 1
        echo "write" >> "$CRON.writes"
        cat > "$CRON" ;;
    *) exit 42 ;;
esac
SH
chmod +x "$work/bin/crontab"
export PATH="$work/bin:$PATH"
[[ $(command -v crontab) == "$work/bin/crontab" ]]
unset FAULT

must_fail() {
    if "$script" "$@" > "$work/log" 2>&1; then
        echo "Unexpected success: ${FAULT:-$*}" >&2
        exit 1
    fi
}

echo 'No crontab yet, then repeat install'
"$script"
[[ $(wc -l < "$CRON") -eq 1 ]]
grep -Fq '* * * * * export PATH=/usr/local/bin:/usr/bin:/bin;' "$CRON"
# shellcheck disable=SC2016
grep -Fq '/usr/bin/python3 -EsB "$HOME/.local/share/fps-rollout/protocol_release.py" 2>&1 | logger -t fps-rollout' "$CRON"
cp "$CRON" "$work/entry"
echo '# upgrade' >> "$work/source/protocol_release.py"
"$script"
cmp "$CRON" "$work/entry"
[[ $(wc -l < "$CRON.writes") -eq 1 ]]
for file in release_request.py protocol_release.py; do
    cmp "$work/source/$file" "$dest/$file"
done
python3 - "$dest" <<'PY'
from pathlib import Path
from stat import S_IMODE
import sys

dest = Path(sys.argv[1])
assert S_IMODE(dest.stat().st_mode) == 0o700
for script in dest.glob("*.py"):
    assert S_IMODE(script.stat().st_mode) == 0o600
PY

echo 'Preserve unrelated entries and comments, collapse duplicate managed jobs'
printf '# comment\nMAILTO=""\n\n15 0 * * * echo example\n' > "$work/others"
cat "$work/others" "$work/entry" "$work/entry" > "$CRON"
cat "$work/others" "$work/entry" > "$work/expected"
"$script"
cmp "$CRON" "$work/expected"
"$script" --uninstall
cmp "$CRON" "$work/others"
"$script" --uninstall
[[ $(wc -l < "$CRON.writes") -eq 3 ]]
[[ -f $dest/protocol_release.py ]]

echo 'Read failures, concurrent edits and write failures do not replace the crontab'
for fault in denied partial wrong-user wrong-code write; do
    FAULT=$fault must_fail
    cmp "$CRON" "$work/others"
done
FAULT=changed must_fail
{ cat "$work/others"; echo '# edit'; } > "$work/edited"
cmp "$CRON" "$work/edited"
must_fail --unknown
must_fail --uninstall extra
mv "$work/source/protocol_release.py" "$work/missing"
must_fail
cmp "$work/missing" "$dest/protocol_release.py"
cmp "$CRON" "$work/edited"
[[ $(wc -l < "$CRON.writes") -eq 3 ]]
echo 'Protocol rollout installer tests passed'
