# AGENTS.md

Rules for coding agents working in this repository. People should start with
[README.md](README.md) and [docs/](docs).

The project is an online multiplayer FPS and the C++23 engine under it: an
authoritative 60 Hz server, client prediction and reconciliation, snapshot
interpolation, lag compensation, ENet/WebSocket/WebRTC transports and a
WebAssembly client. Planned work, one milestone per task, is in
[docs/roadmap.md](docs/roadmap.md).

## Workflow

- One milestone per branch and per pull request. Start from the latest main:
  `git fetch origin && git switch -c mNN-short-topic origin/main`
- Never commit to `main`, never push `main`, and never merge your own pull
  request. Merging to main deploys the game (see Deploy below), so the
  maintainer merges once CI is green.
- Commit subjects read `MNN: what the player can now do` (see `git log`). The
  body gives what you decided and why, how you verified it, the test count,
  and the new protocol number or "No protocol change".
- Stay inside the milestone. Unrelated fixes get their own pull request.
- If you run out of room, push the branch, open the pull request as a draft
  and list what is left.

## Before you open a pull request

Run all of these. A clean build on a Mac does not predict CI.

```sh
cmake --preset debug -DFPS_BUILD_CLIENT=OFF
cmake --build --preset debug --parallel
ctest --preset debug -j 8 --output-on-failure
python3 tools/gcc_check.py         # real GCC diagnostics; uses /opt/homebrew/bin/g++-*
python3 tools/check_includes.py    # every std:: symbol has its header
find engine game tests -name '*.cpp' -o -name '*.h' | xargs uvx clang-format@22.1.8 --dry-run --Werror
```

- **Client or engine rendering, platform or audio changes:** configure with the
  client on (`cmake --preset debug`), build `fps_client`, and run
  `gcc_check.py` again. It reads `build/debug/compile_commands.json`, so
  client files are checked only when the client is configured. Then take a
  headless screenshot:
  `./build/debug/game/fps_client --screenshot shot.png --run-seconds 5 --fixed-yaw 0`.
- **Rendering, shaders, the platform layer or `web/`:** build the web client
  and run the browser smoke test
  ([docs/build.md](docs/build.md#the-browser-smoke-test)).
- **Gameplay changes:** run a live server with bots and read its log, for
  example
  `./build/debug/game/fps_server --no-enet --ws-port 7791 --bots 6 --mode ctf --map maps/arena01.glb --run-seconds 60`.
- **clang-format:** use exactly 22.1.8 (`uvx clang-format@22.1.8`, or
  `pip install clang-format==22.1.8`). Other versions format differently and
  CI rejects the result.

## CI is stricter than a Mac

CI builds with `-DFPS_WARNINGS_AS_ERRORS=ON` and fails on a warning in any of
these:

- GCC on Ubuntu, AppleClang on macOS and MSVC on Windows
- ASan + UBSan, and the WebRTC build
- Emscripten, with a headless-Chrome smoke test
- server-only builds on Ubuntu and Fedora, and the Docker image

Each of these has broken main before:

- **GCC `-Wshadow`:** a lambda parameter named like a local, such as
  `[&](const auto& map)` inside a function that has a `map`. AppleClang does
  not warn.
- **MSVC:** mixing int and float, such as `const float y = stacked ? 15 : -15;`.
  Write `15.0f`.
- **GCC `-Wsign-conversion` / `-Wshorten-64-to-32`:** index containers with
  `std::size_t`, not `int`.
- **Missing standard headers:** libc++ includes `<algorithm>` transitively and
  MSVC does not. Include what you use.

## Architecture rules

- **Server-only build.** `game/shared` is compiled into both the client and
  the server. Neither it nor `game/server` may include SDL, GL, ImGui or audio
  headers, and `-DFPS_BUILD_CLIENT=OFF` must keep building.
- **Server authority.** Clients send buttons and view angles
  (`InputCommand`). `ServerGame` decides damage, pickups, objectives,
  purchases, votes and visibility. Never trust a client's claim.
- **Determinism.** Code the server simulates or the client predicts must not
  use `std::rand`, seeded `<random>` engines, wall-clock time or the
  iteration order of unordered containers. Take randomness from
  `game/shared/rng.h` (`hash_combine`, `hash_u32`, `hash_float01`), seeded
  from the tick and the player id. Cosmetics (particles, decals, ragdolls)
  use their own render-clock RNG and stay out of the simulation.
- **Prediction.** The client replays its own inputs through the server's
  code: `advance_player` in `game/shared/player_movement.cpp` for movement,
  and `game/shared/weapon.cpp` for weapons. A new field that changes how a
  player moves or fires must reach the owning client in the snapshot and be
  restored by reconciliation. Otherwise every use of it mispredicts.
- **Replays store inputs only** (`game/shared/replay.h`). Record anything
  that changes a player other than their own commands in the replay and bump
  `kReplayVersion`. Otherwise the replay determinism test fails, and it
  should.
- **Wire protocol:** `game/shared/protocol.h`, `protocol.cpp` and
  `docs/packet-format.md`.
  - Any change to any message bumps `kProtocolVersion`. Keep the README's
    protocol number in step.
  - A new message type takes the number after `kLastMessageType` and
    updates it. It gets a round-trip test and malformed-input tests
    in `tests/net/protocol_tests.cpp`.
  - Deserializers check every field (ranges, enums, string caps, finite
    floats) and return `nullopt` on anything wrong.
  - `Button` in `game/shared/input_command.h` is 16 bits and nearly full.
    Spend a free bit only on an action held per tick. Anything else gets a
    message.
- **Generated assets.** Edit `tools/gen_arena.py` and the other
  `tools/gen_*.py` scripts, then regenerate. Never hand-edit a `.glb`, `.wav`
  or `.png`. Regenerating should leave untouched assets byte-identical; if it
  does not, say why in the pull request. Every map must be fully enclosed.
  Kit maps come from `tools/gen_kit_map.py` and `tools/kits/`. Regenerate
  the GLB and plan together. Regenerate players with
  `tools/gen_kit_character.py` and weapons with `tools/gen_weapons.py`.
  Only use CC0 kits for maps, characters, weapons, animations and sounds.
  Keep the original pieces, licence and source URL, version and checksum in
  `tools/kits/<kit>/`. Ship only generated game assets in `assets/`.
  Run each changed generator twice and check for byte-identical output.
- **Tests:**
  - Pure rules go in a free function in `game/shared`, tested in
    `tests/game/`.
  - `ServerGame` behaviour is tested through the `Harness` in
    `tests/server/server_game_tests.cpp`, which drives the server with
    `FakeTransport`, bots and fixed ticks. A second constructor takes box maps
    from `tests/game/boxes.h`.
  - Client code is not linked into `engine_tests`. Keep client logic you want
    tested free of SDL, GL and ImGui, in a library the tests link.
- **Client code.** `game/client/main.cpp` is over 4,000 lines. Put new client
  code in new files beside `match_hud.cpp`, `menu.cpp` and `ui.cpp`, and wire
  it in from there.

## Docs every pull request updates

- `docs/milestones.md`: append `## MNN — title ✅` with what shipped, the
  design, what went wrong on the way, measured results, and a
  **Not done, deliberately** list.
- `README.md`: the feature bullets, the Scope paragraph, flags and controls,
  the protocol number, and the test count (it appears twice).
- `docs/packet-format.md` for any wire change.
- Tick the milestone in `docs/roadmap.md`.

## Deploy: know it, don't touch it

- Merging to main deploys. CI publishes the web client to Vercel, and the
  home server redeploys itself from main.
- A protocol bump requires all checks, a staged client and a verified
  server-first switch. The T14 checks the waiting main deployment. CI moves
  `client-live` only after it verifies the public site
  ([docs/deploy.md](docs/deploy.md#a-protocol-bump-releases-itself-server-first)).
- Never bypass the deploy guards to get a deploy through. Put
  "Protocol NN → MM" in the pull request description so the maintainer
  knows the release will interrupt matches.
