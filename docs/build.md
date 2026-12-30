# Building

## Prerequisites

- CMake ≥ 3.25
- A C++23 compiler: AppleClang 15+, Clang 17+, GCC 13+, or MSVC 2022 (17.8+)
- Git (dependencies are fetched at configure time via `FetchContent`)
- Internet access on first configure (Catch2 download)

- Native client builds use OpenSSL 3 on Linux (`libssl-dev` on Ubuntu)
  and macOS (`brew install openssl@3`), or Windows Schannel. CMake
  verifies a pinned libcurl download. Browser and server-only builds skip it.

## Standard workflow (presets)

```sh
cmake --preset debug            # configure into build/debug
cmake --build --preset debug --parallel
ctest --preset debug            # run unit tests
```

Other presets:

| Preset    | Purpose                              |
|-----------|--------------------------------------|
| `debug`   | Debug build, assertions enabled      |
| `release` | Optimized build, assertions disabled |
| `asan`    | Debug + AddressSanitizer + UBSan     |
| `web`     | WebAssembly client (Emscripten)      |

## Desktop packages

Run `scripts/package.sh` locally to build the Release preset with
`FPS_PACKAGE_CLIENT=ON` and write an archive under `dist/`. Leave this
option off for the usual debug executable. The desktop build embeds
a version tag or Git description at configure time. Reconfigure when
changing revisions. Source archives without Git use the project version.

For a clean checkout of a release tag use
`-DFPS_RELEASE_VERSION=vX.Y.Z -DFPS_PACKAGE_CLIENT=ON`. Build
`fps_client` and `fps_server` in Release mode and run
`python3 scripts/package.py --build build/release --out dist`.
Verify with `python3 scripts/check_package.py --out dist --version vX.Y.Z`
using Python 3.13. On headless Linux prefix that command with
`xvfb-run -a`. The check uses an isolated profile and an unrelated working
directory. It extracts to a path containing spaces and non-ASCII characters,
checks both executables, verifies where settings were saved and captures
an offline bot match.

A version tag `vX.Y.Z` or a test tag `vX.Y.Z-test.N` builds all three
platforms on GitHub Actions. An ordinary packaging PR runs the same
checks without creating a release. The tag workflow collects the
archives, verifies SHA-256 sums and attaches both to a draft release with
the wire protocol in its notes. The maintainer reviews and publishes a
real release once the matching server is available. The workflow neither
deploys the game nor moves the live client tag.

The desktop icons come from `python3 tools/gen_desktop_icons.py`. They
reuse the installed web app drawing. The macOS app contains a private
asset copy so it can be moved independently. Windows uses a GUI launcher.
The server stays a console program on all platforms.

## Parser regression tests

Install LLVM Clang with compiler-rt including libFuzzer. The standard
macOS command line tools can lack this runtime. On Ubuntu install
`clang libclang-rt-dev`. Use a separate build folder and run from the
repository root.

```sh
CC=clang CXX=clang++ cmake -S . -B build/fuzz -DCMAKE_BUILD_TYPE=Release \
  -DFPS_BUILD_CLIENT=OFF -DFPS_BUILD_TESTS=OFF -DFPS_BUILD_FUZZERS=ON
cmake --build build/fuzz --parallel 4 --target fuzzers
python3 tools/run_fuzzers.py build/fuzz --seconds 600 --jobs 2
```

The option enables AddressSanitizer, UndefinedBehaviorSanitizer and
coverage for first-party parsers. The ten executables share the same
entry points as the native corpus test. Each receives bytes in memory.
The WebSocket reader needs no sockets. The glTF reader accepts embedded
resources only in memory. The path overload can still open adjacent
assets. Both enforce bounded buffer layouts and image dimensions.
Headless parser builds include Opus but skip graphics and desktop TLS.

The seed generator uses the current writers for all 54 wire types, a
replay, an editor layout, its share code, settings, stats and an encoded
voice frame. It adds a match listing and checked-in WebSocket, server
volume and triangle fixtures. The runner mutates only copies inside
`build/fuzz/corpus`. CI uses two workers and 15 seconds per family.

For every failure, keep the smallest reproducible input under
`tests/fuzz/regressions/<family>/` alongside the fix. Preserve its bytes
exactly. The CI failure artifact includes the sample and log. Reproduce
locally with `build/fuzz/tests/fuzz/fps_fuzz_<family> <sample>` and run
`ctest --preset debug -R 'Saved parser inputs'` after rebuilding. That
ordinary Catch2 test needs no LLVM runtime. Update the dispatch and
message seed test together whenever the protocol gains a wire type.

## Desktop transport checks

On macOS and Linux install Python 3 and the OpenSSL command line tool for
the local certificate test. Run `ctest --preset debug -R 'WebSocket|tls_loopback'`.
For an end-to-end test install Caddy and run
`python3 tests/net/caddy_smoke.py --build build/debug`. The fixture
uses temporary keys and a synthetic profile. It checks both sides of
the proxy in memory. No system trust settings change. On Linux use
`xvfb-run -a python3 tests/net/caddy_smoke.py --build build/debug --desktop`
to launch the game too. On macOS the dedicated smoke workflow sets
`-DCURL_CA_FALLBACK=ON` in a separate build so that OpenSSL can read a
temporary `SSL_CERT_FILE` for this test. The packaged Mac client uses
SecTrust. All tests require valid hostnames and certificate chains.
The separate `--live` option sends a guest
spectator hello to the public service. An explicit version rejection
proves reachability only. A welcome requires a matching server protocol.
With `--live --desktop`, a successful guest handshake also launches the
desktop client as an anonymous spectator in public room 1.

## Web (WebAssembly) client

The client compiles to WebAssembly + WebGL 2 with Emscripten (the server is
native-only). Install the SDK once:

```sh
git clone https://github.com/emscripten-core/emsdk.git ~/emsdk
cd ~/emsdk && ./emsdk install latest && ./emsdk activate latest
```

Then build and serve it:

```sh
source ~/emsdk/emsdk_env.sh
emcmake cmake --preset web           # configure into build/web
cmake --build build/web --target fps_client --parallel
python3 -m http.server -d build/web/game 8099    # serve
# open http://localhost:8099/fps_client.html
```

The build writes the client, common `.data` package, one GLB package per
arena under `maps/`, the manifest and icons, and the worker scripts.
Serve the whole directory. The browser downloads the requested arena into
the virtual filesystem before simulating the match. The lobby uses a
small generated courtyard. Arena textures already travel inside each GLB.

CMake hashes each map into the client and runs
`python3 tools/web_build_id.py build/web/game` after linking. This hashes
the shipped files into `build.json`. Regenerate the launcher icons with
`python3 tools/gen_app_icons.py`. Run `python3 tools/test_web_build_id.py`
to check the manifest generator.

A browser tab cannot open the ENet/UDP transport,
so the web client joins over WebSockets: point it at a `ws://` or `wss://` URL
(the menu defaults to `ws://localhost:7778`) and run the server with
`--ws-port`. Deploying it publicly is covered in [deploy.md](deploy.md).

CI builds this and runs it in a browser on every PR; see
[the browser smoke test](#the-browser-smoke-test).

## Maps

`maps/arena01.glb` has a raised centre. Arena02 moves the high ground to
opposite ends. Arena03 connects two flag rooms with three lanes. Arena04
puts Search defenders on a connector between two sites. The rooftop
showcase demonstrates lighting and materials in practice.

[Breakwater](screenshots/breakwater-plan.png) is a 68 × 52 m kit map for
all modes. Flank through the four service buildings, take the open
perimeter or climb either stair to the centre roof.

[Twinspan](maps.md#twinspan) and [Drydock](maps.md#drydock) are 76 × 60 m.
On Twinspan, try CTF or Domination across twin bridges. On Drydock, play
Search across the elevated dock and ground-floor warehouse. Both maps
also support TDM and FFA. Drydock's flag bases allow CTF.

[Mirage](maps.md#mirage) connects two bomb sites through Mid. Try a local
Search & Destroy match from Play vs Bots or with the client command below.

```sh
./build/debug/game/fps_server --map maps/twinspan.glb --mode domination --bots 6
./build/debug/game/fps_server --map maps/drydock.glb --mode search --bots 6
./build/debug/game/fps_client --map maps/mirage.glb --mode search --bots 5
```

For [Nuketown](maps.md#nuketown), regenerate the GLB and plan together,
then start a local match with five bots.

```sh
python3 tools/gen_kit_map.py nuketown
./build/debug/game/fps_client --map maps/nuketown.glb --mode hardpoint --bots 5
```

To regenerate the arenas and join a local Breakwater match, run

```sh
python3 tools/gen_arena.py                 # four box arenas and showcase
python3 tools/gen_kit_map.py               # all kit maps and plans
python3 tools/gen_kit_map.py breakwater    # one kit map
./build/debug/game/fps_server --map maps/breakwater.glb --mode ctf --bots 6
./build/debug/game/fps_client --map maps/breakwater.glb --connect 127.0.0.1
```

Both generators use only Python's standard library. Keep source pieces,
their atlas and licence in [tools/kits](../tools/kits/). The web build
packages each finished GLB separately. The browser caches Arena01 for
offline play and downloads other arenas as needed. Rebuild and publish
the client before adding a GLB to the server rotation. A missing file
prevents joining that map.

For a native view from a spawn or objective, use a validated empty node name.
Yaw and pitch are radians. Yaw zero looks north (−Z). This offline camera
omits the HUD, weapon and practice targets.

```sh
./build/debug/game/fps_client --map maps/breakwater.glb --no-vsync \
  --screenshot-marker point_1 --fixed-yaw 1.98 --fixed-pitch -0.23 \
  --screenshot build/roof.png --run-seconds 5
```

See [map authoring](maps.md) for the layout legend, collision and lights.

## Killcam

On death the victim is shown the couple of seconds before it, from the
killer's viewpoint, with "killed by NAME" under the death overlay. It plays
once and holds on the final frame rather than looping — a killcam that
restarts reads as a bug, and the last frame is the moment of the shot.

The server keeps a small per-player `ViewTrail` (`game/shared/kill_cam.h`) for
the killcam. It sends the killer's last 40 samples at 20 Hz (about two seconds)
to the victim when they die. Full match replays use a separate recording.

It is not the lag-compensation buffer either. `PositionHistory` is 32 ticks
(~0.5 s) because rewind never goes past 15, and it stores position only.
Widening a hot, correctness-critical path to carry view angles it has no use
for would be the wrong trade.

Partial trails are normal, not an error: a killer who spawned a second ago has
a one-second story. The trail is cleared on respawn, so a later death can
never replay footage from a previous life.

## Replay theater

The server automatically saves the last 20 completed public matches across
all rooms, up to 32 MiB each. Private matches stay out of the archive.
With `--ws-port` enabled, the browser's **Recent Matches** screen reads
`/replays.json` and downloads the selected match from `/replays/<id>`.
Incompatible and damaged files appear as unplayable.

The default directory is `./replays/`. With `--stats PATH`, the server puts
`replays/` beside the stats file, so the Compose setup uses the existing
writable volume at `/var/lib/fps/replays/`. Set `--replay-dir PATH` to
override either default. The server needs write access to create and retire
files. For the sample systemd service, create `/opt/fps/replays/` owned by
the service user and enable `ReadWritePaths=/opt/fps/replays` in the unit.
An unwritable archive logs a warning and the game continues.

The native client lists local `./replays/<id>.replay` files, where the ID is
a 13-digit timestamp in milliseconds. Use `--replay PATH` to open any saved
file directly. For a short local check, `--record PATH` saves the first
public room's current recording even when shutdown interrupts the match.

```sh
./build/debug/game/fps_server --bots 6 --run-seconds 10 --record build/example.replay
./build/debug/game/fps_server --replay build/example.replay
./build/debug/game/fps_client --replay build/example.replay
```

The headless check runs the simulation to the end, reports elapsed time and
the final scoreboard, and exits with an error if the checksum differs.

## Career stats

Off unless asked for. A server given `--stats` keeps per-player kills, deaths
and matches across restarts, and pushes the top ten to each client on join and
at match end — shown under the live scores on the Tab scoreboard.

```sh
./build/release/game/fps_server --bots 3 --stats ./stats.bin
```

**These are claims, not achievements, and the UI says so on screen.** There are
no accounts; a row is keyed by the name someone typed, and nothing stops anyone
typing yours. Building identity first would be a different milestone; showing
an unqualified leaderboard would have implied one existed.

Consequences of that, which are design decisions rather than oversights:

- **Bots are excluded.** They exist so the server is never empty, and a career
  table topped by `bot3` says nothing about anyone.
- **The store is bounded** at 500 records, evicting the least active. Without a
  cap, anyone can grow the file forever by joining under fresh names.

The file is a small binary blob written through the same `ByteWriter`/
`ByteReader` as the network protocol, so a corrupt one is rejected by the same
discipline as a hostile packet. Two properties worth knowing:

- Saves go to a temp file and are **renamed** over the target, which is atomic.
  A crash mid-save leaves the previous file intact, not half of a new one. In
  the container both live in the same volume — a rename across a mount
  boundary is a copy, which would reintroduce exactly the torn write this
  avoids.
- A file that exists but does not parse leaves the store **unhealthy**, and an
  unhealthy store **refuses to save**. The server keeps playing and says
  loudly what happened. Silently starting over would turn one bad read into
  permanent loss on the next write.

Flushed at match end, when a player leaves, and on clean shutdown. That last
one was missing at first and cost a whole test match — a five-minute match
means most sessions end at a restart, not at a match boundary.

## Bot difficulty

```sh
./build/release/game/fps_server --bots 4 --bot-skill easy
```

`easy | normal | hard | deadly`, default `normal`.

A bot is a player whose `InputCommand`s are synthesized, so it goes through
the same movement, hit detection and scoring as a human. What used to make
them unfair was not that they cheated — it was that three human limits were
simply absent:

| Limit | Why it matters |
|---|---|
| **Reaction time** | Bots acted on the same tick a target appeared. This is the difference between rounding a corner and dying, and rounding a corner and getting to act first. |
| **Aim error** | Aim converged on the target and then stayed there *exactly*, forever, however the target moved. `turn_speed` bounded how fast a bot got on target; nothing bounded how well it held. |
| **Trigger discipline** | The trigger was held from first sight until someone died. |

The third one dominates, and it is worth knowing why: the rifle is 600 rpm for
25 damage against 100 health, so a held trigger kills in **0.4 s of hits**. At
that rate aim error only changes how long "a moment" lasts, not the outcome —
the first attempt at this tuned aim error alone and moved bot-vs-bot lethality
by barely a tenth.

Measured over 60 s with four bots on arena01, deterministically:

| Skill | Kills | Average life |
|---|---|---|
| `easy` | 11 | ~22 s |
| `normal` | 24 | ~10 s |
| `hard` | 42 | ~6 s |
| `deadly` | 48 | ~5 s |

`deadly` is the pre-M31 behaviour exactly — zero reaction, zero aim error,
trigger never released. It is kept as the control case for measuring whether a
change to movement or hit detection made bots better or worse, not as a
difficulty anyone should have to play against.

Bot decisions stay a pure function of `(state, senses, config, seed)` with the
gameplay RNG, so all of this is deterministic and a recorded match containing
bots still replays exactly.

## Options

| CMake option              | Default | Effect                                  |
|---------------------------|---------|-----------------------------------------|
| `FPS_BUILD_TESTS`         | ON      | Build the Catch2 unit test target       |
| `FPS_ENABLE_SANITIZERS`   | OFF     | ASan + UBSan on all project targets     |
| `FPS_WARNINGS_AS_ERRORS`  | OFF     | `-Werror` / `/WX` (always ON in CI)     |
| `FPS_ENABLE_WEBRTC`       | OFF     | Native WebRTC DataChannel transport     |
| `FPS_BUILD_FUZZERS` | OFF | Clang parser checks with ASan and UBSan |
| `FPS_BUILD_CLIENT`        | ON      | Client + SDL/GL/audio deps (OFF = server only) |

## Running

```sh
./build/debug/game/fps_client
./build/debug/game/fps_server
./build/debug/tests/engine_tests   # or via ctest
```

## Formatting and static analysis

```sh
# Format everything in place
find engine game tests -name '*.cpp' -o -name '*.h' | xargs clang-format -i

# clang-tidy (uses build/debug/compile_commands.json)
clang-tidy -p build/debug engine/core/log.cpp
```

## Before opening a PR

A clean local build is **not** enough to predict CI. Local development is
AppleClang + libc++; CI also runs GCC (Ubuntu) and MSVC (Windows), both of
which reject code that AppleClang accepts. Two checks close most of that
gap, and both are fast:

```sh
python3 tools/check_includes.py   # std:: symbols used without their header
python3 tools/gcc_check.py        # every TU through real GCC, CI's warning set
```

`check_includes.py` catches the libc++ trap: libc++ pulls `<algorithm>` in
transitively, so `std::clamp` without the include builds on macOS and fails
on MSVC. It also runs in CI's format-check job.

`gcc_check.py` needs `brew install gcc`. It compiles each translation unit
with `-fsyntax-only` using that file's own flags from
`build/debug/compile_commands.json`, so nothing links and SDL's
Objective-C is never involved. It catches the GCC-only diagnostics that
AppleClang stays quiet about — `-Wsign-conversion` on `int` → `size_t`,
`-Wrange-loop-construct` on structured-binding copies. Note it reports on
*diagnostics*, not exit status: without `-Werror` a warning still exits 0,
and warnings are exactly what CI promotes to errors.

Neither covers the browser. CI does (see below), but if a change touches
rendering or the platform layer it is worth running locally first, because the
turnaround is minutes rather than a CI round trip:

```sh
source ~/emsdk/emsdk_env.sh
emcmake cmake --preset web -DFPS_WARNINGS_AS_ERRORS=ON
cmake --build --preset web --parallel
node tools/web_smoke.mjs                  # loads it in headless Chrome
node tools/web_smoke.mjs --zero-canvas     # ...and again, canvas starved
node tools/web_smoke.mjs --ui --screenshots build/ui-preview
node tools/web_smoke.mjs --surf --course skyline --quality off --screenshots build/surf-preview
node tools/web_smoke.mjs --map maps/showcase.glb  # measure practice at yaw 0
```

### Tutorial walkthrough

Run `./build/debug/game/fps_client --tutorial-capture build/tutorial --no-vsync --run-seconds 60`
from the project root. The native driver sends practice commands, captures
each of the 13 lessons, the plant progress and the completion screen,
then starts the easy bot match. Check for `14-complete.png` and
`5 bots, skill easy` in the log. If a lesson stalls, the last screenshot
identifies it. Allow extra time on slower machines for PNG encoding.

## The browser smoke test

For a live match, `node tools/web_smoke.mjs --connect 127.0.0.1:7778`
uses the same reserved name as `tools/ws_smoke.py`. Use `smoketest` for
automated clients that join as players. The server keeps this name off
all public rankings, including when a test creates a temporary profile.
The pull request check `probe-joins` connects both tools to one temporary
server and checks their assigned names. It uses the Linux server and
browser client built by the same workflow.

Use `--map maps/NAME.glb` for a repeatable practice view. The smoke server
passes the map and yaw to the local copy of the page and instruments WebGL 2
draw calls before the application starts. The reported averages include
shadows, the HUD and post-processing. Compare the same view on the same
machine with other builds stopped. Headless Chrome uses software rendering.

`tools/web_smoke.mjs` builds nothing; it loads an already-built
`build/web/game/fps_client.html` in headless Chrome and checks that the client
is really running. It needs Node 22+ (for the built-in `WebSocket` it uses to
drive the DevTools protocol) and a system Chrome or Chromium. No `npm install`.

Use `--measure` for a first and repeat lobby visit in one fresh profile.
The server counts uncompressed HTTP response bodies through the offline
cache fill. The menu timer stops at the first offer or lobby frame. Add
`--delay-ms 100` to delay every HTTP response by 100 ms. Use
`--dir PATH` to compare an older build. Run `--pwa` separately to verify
Chrome installability, offline play, two simulated updates, a protocol
reload and an on-demand map that remains playable offline.

Add `--ui` to start, skip and reopen the tutorial, click through the lobby,
settings and controls, enter offline
practice, pause, resume, and confirm the return to the lobby. The optional
`--screenshots DIR` saves a PNG for each step, including a failed transition.

It exists because **a green Emscripten build predicts almost nothing.** Every
web-only defect this project has shipped compiled cleanly and broke at runtime:

| Defect | What the compiler saw | What the browser did |
|---|---|---|
| `sampler2DShadow` with no precision qualifier | fine (desktop GLSL has defaults) | every shader using it failed to compile |
| 0×0 canvas at startup | fine | `PostFx::create` failed, client exited before drawing |
| dynamically indexed uniform array in the skinning shader | fine | ~1000× slower; one draw call at 1.5 s |
| `web` preset with no toolchain file | fine | built a **native** binary; "web build is clean" was vacuous |

So it checks, in order: the artifacts are a real wasm module (not a native
binary); the client reaches its frame loop; the framebuffer contains more than
one colour; and the frame rate is not pathological.

Those thresholds are deliberately loose, and calibrated against the **slowest**
environment rather than a developer machine. Measured healthy values, both on
SwiftShader:

| | frame rate | distinct colours |
|---|---|---|
| M4 Mac, local | ~40 fps | ~375 |
| GitHub `ubuntu-latest` | 5.5–7 fps | ~300 |
| *floor* | **1 fps** | **32** |

A shared runner is 6–7× slower than a laptop and varies run to run, so a floor
set from local numbers would fail on a noisy neighbour rather than on a
regression. For reference, the uniform-array cliff ran at 0.67 fps on a
developer machine — and anything more severe than about 10× never reaches the
fingerprint at all, so the startup check catches it before the frame-rate one
does. **Do not tighten these into a performance benchmark**; it buys flakiness,
not sensitivity.

`--zero-canvas` holds the canvas at zero height until the client has been seen
running, then restores it. A plain headless load lays the canvas out before the
module boots, so it never reproduces the startup race — the 0×0 bug passes the
ordinary run and only fails this one.

Useful flags: `--verbose` echoes the page console and Chrome's own log,
`--keep-open` leaves the browser up, `--dir` points at another build tree.

## CI

GitHub Actions (`.github/workflows/ci.yml`) runs on every push and PR:

1. Debug build + tests on Ubuntu, macOS, and Windows, warnings-as-errors.
2. Ubuntu build + tests under ASan/UBSan.
3. Ubuntu build + tests with `FPS_ENABLE_WEBRTC=ON`.
4. Emscripten build (warnings-as-errors) + the browser smoke test, both modes.
5. clang-format check + the standard-header check.

Warnings-as-errors on the web build earns its keep separately from the native
jobs: `size_t` is 32 bits on wasm32, so a `uint64_t` → `size_t` conversion that
is lossless on every other target is real truncation there. Enabling it found
three such conversions in the WebSocket frame parser.

**Check the run on `main` after merging, not just the PR run.** A PR can be
green and still leave `main` red if the merge combines with another change
— that happened once already (M11).
