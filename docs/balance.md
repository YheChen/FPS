# Match balance reports

[View the 34-minute bot sample and its eight heatmaps](balance-m103/report.md).

## Collect public matches

Add `--balance-dir PATH` to a dedicated server. Logging is off by default.
Use a local directory with one writer and hard-link support. Keep the
directory outside any served web root. For example, run this from the
repository root after building the debug server.

```sh
./build/debug/game/fps_server --balance-dir build/match-logs --bots 6
python3 tools/balance_report.py build/match-logs --out build/balance
python3 tools/balance_report.py build/match-logs --exclude-bots --out build/human-balance
```

Open `report.md` in the output directory. Keep the PNGs beside it. The
report accepts one or more directories or individual JSONL files and uses
only the Python standard library. A directory contributes its immediate
`*.jsonl` files. Heatmaps use the matching `assets/maps/ARENA.json` box
layout when present. For Breakwater, Twinspan, Drydock, Dust II,
Nuketown, Mirage and Pool, the tool can also read collision geometry from the
generated GLB. It projects all floors onto one plane and skips decorations,
player clips and ceilings.
Supply `--maps DIR` to use another set of matching map files. If a layout
is missing, the report still includes weapon and mode statistics.

Only public play generates events. Warmup, private rooms, spectators,
local practice and replay playback produce no logs. The header records
peak simultaneous humans and bots separately, so a late bot joining also
marks the match. With `--exclude-bots`, both participants in a kill must
be human if present. Only matches without bots enter the mode table.
Unfinished matches contribute events but have no result.

## What is on disk

A public room buffers one match and publishes a `balance-<id>.jsonl`
file at match end. A clean shutdown, admin map change or idle-room
closure saves a partial match. A crash can lose buffered events. A
16 MiB event limit per live room protects against unbounded matches.
The server keeps the prefix and marks the header truncated if that limit
is reached. It omits the end record.

At startup, before each write and once a minute while running, the server
removes its files older than 30 days by modification time. It evicts the
oldest whole logs to keep at most 128 MiB, including space for a new
write. A read-only or unsupported directory can prevent collection.
The archive ignores unrelated filenames and symlinks.

A profile uses its existing SHA-1 digest of the recovery code. This
identifier can link events across matches. Treat the raw logs as private.
Guests and bots use anonymous hashes scoped to a match, which should
never be used to correlate players across files. No name, recovery code,
chat, voice, peer ID or address is written. The report contains only
aggregates and locations.

## Read a version 1 log

Each line is one JSON object. Ticks are relative to the start of active
play. Coordinates use world metres in `[x,y,z]` order. The maps show X
and Z, with negative Z up. Multiple floors can share a cell.

| Record | Interpretation |
|---|---|
| `header` | Version, map path, mode, peak humans and bots, tick rate and truncation flag. |
| `damage` | Attacker, victim, bot flags, both positions, weapon, distance, headshot, health lost and armour absorbed. Health lost excludes overkill. |
| `kill` | Killer, victim, bot flags, both positions, weapon, distance, headshot and `ttk_ticks`. A world death can have a null killer, location for that killer and distance. |
| `objective` | Kind, player hash or null, bot flag, team and index. The index identifies a flag, point, tag side, hill, rung, round or wave. For a points event it is the updated team score. |
| `end` | Elapsed ticks, team scores, winner and margin. A draw uses 255. Individual wins use 0 and the winner hash in `winner_profile`. |

Time to kill starts with the killer's first hit on that victim in the
same life, even across a weapon switch or a reserved reconnect. A
one-shot kill takes zero ticks. Assists do not start this clock. Distance
is the separation between players when the damage or death occurs. A
sentry kill therefore measures from its owner. Death maps include suicide
and world events. Only kills against another player count toward weapon
shares and killer maps.

Team margins use the final score difference. Free-for-all uses the lead
in kills, Gun Game the lead in completed rungs and One in the Chamber
the remaining lives. Infected uses the winning team's surviving count.
Survival has no opposing score and reports a null margin.

## Reproduce the bot sample

Start with an empty log directory. The optional target runs the same
server tick loop without wall-clock pacing, matchmaking or warmup. Six
bots play distinct matches on the four original arenas until completed games
total at least 108,000 ticks. The simulator prints each map, mode, skill
and tick count.

```sh
cmake --preset debug -DFPS_BUILD_CLIENT=OFF
cmake --build --preset debug --target fps_balance_sim --parallel
./build/debug/game/fps_balance_sim build/sample-matches
python3 tools/balance_report.py build/sample-matches --out build/sample-report
python3 tools/test_balance_report.py
```

The checked-in sample uses Normal and Hard bots. It measures bot tactics
and weapon selection on these maps. Human matches are needed before
drawing conclusions about player balance.
