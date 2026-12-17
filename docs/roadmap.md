# Roadmap: the next wave (M65–M77)

Each milestone below is one task for a coding agent and one pull request.
[AGENTS.md](../AGENTS.md) has the rules every task follows: branching, the
checks CI runs, protocol and determinism rules, and the docs to update.

## How to run one

1. Start a fresh agent task in a checkout of the latest main and send:

   ```
   Implement M65 from docs/roadmap.md. Follow AGENTS.md.
   ```

2. When the pull request's CI is green on every job, review and merge it.
3. If it bumped the protocol, deploy the server first, then re-run the web
   deploy ([docs/deploy.md](deploy.md#a-protocol-bump-is-a-deliberate-two-step)).
4. Move to the next one. The table says what each milestone needs, so you can
   skip or reorder.

Sizes are relative. A task marked L or XL names a split point: if the agent
runs out of room, it stops there and opens the first half as its own pull
request.

| Done | Milestone | Size | Needs |
|---|---|---|---|
| [x] | [M65 — Maps carry their own objectives](#m65--maps-carry-their-own-objectives) | M | — |
| [x] | [M66 — Two maps built for the objective modes](#m66--two-maps-built-for-the-objective-modes) | L | M65 |
| [x] | [M67 — Warmup, a match summary and a map vote](#m67--warmup-a-match-summary-and-a-map-vote) | L | M65 |
| [x] | [M68 — Smoke and flash grenades](#m68--smoke-and-flash-grenades) | M | — |
| [x] | [M69 — Fog of war](#m69--fog-of-war-stop-sending-enemies-a-player-cannot-see) | L | M68 helps |
| [x] | [M70 — Play of the Game](#m70--play-of-the-game) | L | M67 |
| [x] | [M71 — Bullet holes, scorch marks and blood](#m71--bullet-holes-scorch-marks-and-blood-on-the-walls) | M | — |
| [x] | [M72 — Ragdolls](#m72--ragdolls) | L | — |
| [x] | [M73 — Settings that persist, in the browser too](#m73--settings-that-persist-in-the-browser-too) | M | — |
| [ ] | [M74 — Gamepad with aim assist](#m74--gamepad-with-aim-assist) | M | M73 |
| [ ] | [M75 — Live server status and a leaderboard](#m75--live-server-status-and-a-leaderboard-on-the-landing-page) | M | — |
| [ ] | [M76 — Touch controls for phones](#m76--touch-controls-for-phones) | L | M73 |
| [ ] | [M77 — Proximity voice chat](#m77--proximity-voice-chat-stretch) | XL | — |
| — | [R — Split ServerGame and the client by mode](#r--split-servergame-and-the-client-by-mode-on-demand) | M | on demand |

---

## M65 — Maps carry their own objectives

**Goal.** A map file says where its flags, control points, bomb sites and
pickups are. A new map then needs no C++ change, and can never quietly
inherit another map's objectives.

**Today.** `objective_layout()` in `game/shared/objectives.cpp`,
`bomb_sites()` in `game/shared/search.h` and `pickup_layout()` in
`game/shared/pickups.h` hard-code coordinates behind
`map.ends_with("arena02.glb")`. Every other map falls through to arena01's
numbers. Spawns already come from the map file: nodes named `spawn_N`,
parsed twice in `game/server/main.cpp` and once in `game/client/main.cpp`.

**Build.**

- In `tools/gen_arena.py`, give each layout a marker list written as named
  empty nodes, the way `spawn_N` is: `flag_a`, `flag_b`, `point_0` to
  `point_2`, `site_a`, `site_b`, and `pickup_<kind>_<n>`, where the kind is
  `small_health`, `large_health`, `armor` or `ammo`. Document the names in
  the module docstring.
- Regenerate arena01 and arena02 with markers at exactly today's coordinates.
- Write one pure parser in `game/shared` that turns a map's nodes into its
  spawns and markers.
  - Use it in place of all three `spawn_` loops, and carry the result in
    `MapGeometry`.
  - Hand it to `Objectives::reset`, Search & Destroy and the pickups in place
    of the map name.
- Let the pickup count vary by map, up to 16. The snapshot's fixed
  `pickup_ticks` array becomes a counted list, which is a protocol bump.
- **Fail closed.** At startup, the server refuses a `--mode` or `--maps`
  entry whose map lacks a marker that mode needs, and names what is missing.
  CTF needs both flags, Domination three points, and Search & Destroy both
  sites. Remove every fallback coordinate.

**Tests.**

- **Parser:** names, counts, duplicates, missing and malformed markers.
- **The old tables:** the shipped arena01 and arena02 files parse to exactly
  the coordinates those tables hold. Write this test before deleting them,
  and keep it afterwards.
- **Fail closed:** the server refuses a CTF entry on a box map with no flags.
- Existing objective, pickup and Search & Destroy tests pass unchanged.

**Done when** no file under `game/` names `arena01` or `arena02` outside
comments and the `--map` defaults, and both arenas play exactly as before.

**Not this milestone.** New maps (M66).

---

## M66 — Two maps built for the objective modes

**Goal.** Capture the Flag, Domination and Search & Destroy get maps designed
for them, instead of borrowing the two deathmatch arenas.

**Build.**

- **arena03, for CTF and Domination.** Mirror-symmetric across x = 0, about
  60 × 36 m.
  - Each base has a flag room with two entrances, and that team's spawns
    behind it.
  - Three lanes connect the bases: an open middle with 1.2 m cover boxes (low
    enough to mantle since M60), and two side corridors.
  - Domination point B sits on a raised centre reached by ramps. A and C sit
    where each side lane opens out.
- **arena04, for Search & Destroy.**
  - Attackers spawn at one end and defenders between the two sites.
  - Sites A and B are at least 30 m apart, each with two entrances and cover,
    and a middle connector joins them.
  - Aim for attackers to reach either site in 12–16 s, and defenders to rotate
    between sites in 8–10 s, at sprint speed. Work it out from path lengths
    and report the numbers.
- Build every ramp from arena01's, which is known to be climbable: size
  (4.2, 0.3, 3), rotated 16°. Enclose both maps fully.
- Place markers (M65) and spawns, and regenerate. Document an example
  rotation in the README:
  `--maps maps/arena03.glb:ctf,maps/arena04.glb:search,maps/arena03.glb:domination`.
- The web build preloads all of `assets/`, so the new maps should ship
  automatically. Check that they do.

**Tests.**

- Extend the shipped-map navigation test in `tests/game/nav_tests.cpp` to
  both maps:
  - every spawn reaches every other
  - every flag, point and site is reachable from both teams' spawns
- For each map and mode, run a Harness match with 6 bots for three simulated
  minutes. Require a capture in CTF, a change of ownership in Domination, and
  a plant in Search & Destroy.

**Verify.** Attach a screenshot of each map from a spawn to the pull request
(`fps_client --map maps/arena03.glb --screenshot shot.png --run-seconds 5`).

**Split point.** arena03 first, arena04 second.

---

## M67 — Warmup, a match summary and a map vote

**Goal.** Matches start when there are people to play, end with a results
screen worth reading, and let the players choose what comes next.

**Build.**

- **Warmup.** Add a `Warmup` match phase before `Playing`.
  - It counts down 10 s once each team has a human (bots fill the rest), and
    ends no later than 60 s after the first human joins.
  - During warmup, respawns are instant and nothing is written to the stats
    store. Objectives are inactive, and the Search & Destroy economy does not
    run.
- **Match stats.** The server keeps these per player:
  - kills, deaths and assists (an assist is 30+ damage to a victim in the 5 s
    before someone else kills them)
  - damage dealt, and shots fired and hit
  - objective score: captures, returns, point captures, plants and defuses
  - longest life
- **Summary.** At match end, send one reliable `MatchSummary` message:
  - the winner and a row per player
  - three accolades: most damage, best accuracy with at least 20 shots, and
    most objective score. Ties go to the lower player id.
  - The client shows it as a full-screen panel beside the existing ones in
    `game/client/match_panels.cpp`.
- **Vote.** Lengthen the end phase to 20 s.
  - Offer three map-and-mode pairs: the rotation's next entry, plus two others
    chosen deterministically from the rotation. Players vote with 1, 2 or 3.
  - Add a `VoteCast` message from client to server:
    - the index must be below 3, and it is accepted only during the end phase
    - one live vote per player, which they can change
    - rate-limited like chat
  - Show the running tally. Most votes wins. Ties, and a vote nobody joined,
    go to the rotation's next entry. Bots do not vote.

**Tests.**

- warmup start and end rules, and warmup kills never reaching the stats store
- the assist rule, the accolades and their ties
- vote validation (index out of range, outside the end phase, repeats), and
  the tally and tie rules
- protocol round trips and malformed messages

**Done when** a live server with `--bots 4` logs Warmup, then Playing, then
the summary and the vote, then the map and mode that won.

**Split point.** Warmup and the summary first, the vote second.

**Leave room** at the start of the end phase for Play of the Game (M70).

---

## M68 — Smoke and flash grenades

**Goal.** Search & Destroy gets its core tactical tools: smoke to cross a
sightline, and a flash to clear a corner.

**Build.**

- Add two grenade kinds beside the frag in `game/shared/grenade.h`:
  - **Smoke:** a 1.5 s fuse, then a sphere that grows to a 5 m radius over
    1.5 s, holds for 12 s and fades over 2 s.
  - **Flash:** a 1.2 s fuse.
- **Throwing.** Q throws your tactical grenade. Add Q to `eng::Key` in
  `engine/platform/input.h`, and add `Button::Tactical` on bit 13.
- **Getting one.** In Search & Destroy you buy one tactical: `BuyItem::Smoke`
  at $300 or `BuyItem::Flash` at $200, on keys that don't collide with 1–5
  and G. It carries over to the next round like an unused frag. Every other
  mode gives one smoke per life.
- **Smoke blocks sight.**
  - Write one pure check in `game/shared`: does smoke block this segment at
    this tick.
  - Use it for bot vision in `ServerGame::sense_for_bot`, for the sentry's
    targeting, and later for fog of war (M69).
  - Clients get the burst position and tick, and compute the growth
    themselves, so nothing goes on the wire per tick.
  - Render it dense and slow. It must be opaque from inside and outside;
    prove it with a screenshot of a player standing behind smoke.
- **Flash.**
  - The server works out each player's intensity from distance, line of sight
    through the map and smoke, and the angle between their view and the
    flash: 1.0 facing it, 0.5 side-on, 0.15 behind. It lasts up to 3 s.
  - Humans get a reliable `Flashed` message: the screen whites out and the
    sound muffles.
  - Bots get blind ticks in their senses, and cannot acquire a target while
    blind.

**Tests.**

- the smoke growth curve, and segment blocking while it grows, holds and
  fades
- flash intensity falls with angle and distance, and is zero through a wall
- the buy rules: price, one tactical, carry-over
- in the Harness, a flashed bot does not fire, and a bot cannot see through
  smoke

**Not this milestone.** Incendiaries and gas, and bots throwing tacticals.

---

## M69 — Fog of war: stop sending enemies a player cannot see

**Goal.** A modified client can no longer draw enemies through walls, because
the server never tells it where unseen enemies are.

**Today.** `send_snapshots` sends every player's position, health and armor
to everyone, and the README names wallhacks as the open hole.

**Build.**

- Write a pure `should_replicate` check in `game/shared`. Teammates are
  always sent. An enemy is sent when any of these is true:
  - **Line of sight.** A ray clear of the map and of smoke (M68) runs from
    one of the viewer's possible eyes to a point on the enemy's capsule.
    - The eyes: the real one, one 0.6 m to each side, and one moved by the
      viewer's velocity over the lead time.
    - The points: head, chest, hips and feet, with the enemy moved by their
      velocity over the lead time.
    - The lead time is half the viewer's round trip, plus the interpolation
      delay, plus 50 ms.
  - **Hearing.** The enemy is moving loudly within hearing range. Take the
    range from the footstep rules in `game/shared/footsteps.h`; crouch-walkers
    are already inaudible past about 10 m.
  - **Recently seen.** The check was true within the last 0.5 s.
  - **Radar.** The viewer's team has an active UAV. The radar in
    `game/client/streak_hud.h` draws from snapshot positions.
- **Watching players.** Dead players and late joiners watching a teammate get
  what that teammate gets. Spectators get everyone.
- **Health and armor** go only with enemies who are sent.
- **Client.**
  - It already tracks players missing from a snapshot (`seen_in_snapshot` in
    `game/client/net_client.cpp`). Don't draw, or play footsteps for, players
    absent from the latest snapshot.
  - When an enemy returns after more than two snapshot intervals, reset their
    interpolation, so they don't slide across the map from a stale position.
- **Unchanged:** lag compensation, the killcam, fire events and the kill
  feed.
- **Measure** server tick time and raycasts per snapshot, with 8 bots on
  arena02, before and after. Record both in the milestone doc. The budget is
  2 ms per snapshot tick on the development Mac.

**Tests.**

- `should_replicate` for each case:
  - an enemy behind a wall box: hidden
  - round a corner, with lead: sent
  - behind smoke: hidden
  - a teammate: sent
  - an active UAV: sent
  - within hearing: sent
  - the 0.5 s hold
- In the Harness, an enemy behind a wall is missing from one player's
  snapshot, and appears once they step out.

**Done when** a live run logs how many enemies each player was sent. Play at
`--fake-latency 150` must show enemies appearing at corners in time; say how
you checked.

**Split point.** The pure check and its tests first, with no change in
behaviour; then the server and client wiring.

---

## M70 — Play of the Game

**Goal.** Every match ends with its best few seconds, replayed through the
eyes of the player who earned them.

**Build.**

- **Server.** Keep the last 10 s of every player's view at 20 Hz: position,
  yaw, pitch, stance and weapon. It works like `ViewTrail` in
  `game/shared/kill_cam.h`, but for everyone. Also keep the fire events and
  kills in that window.
- **Scoring.** Whenever a kill lands, score the killer's last 8 s:

  | Event in the window | Points |
  |---|---|
  | Each kill | 100 |
  | Each kill within 3 s of the one before | 50 more |
  | Each headshot | 25 |
  | A flag capture, plant or defuse | 150 |

  If that beats the match's best, copy the 8 s window for every player as the
  new best. Ties keep the earlier one.
- **At match end,** send one reliable `Highlight` message before the
  summary. Bound it at 8 players × 160 samples plus 64 events, well under
  60 KB, so the WebRTC and WebSocket paths carry it.
- **Client.**
  - Play it in first person from the hero: their viewmodel, tracers from the
    fire events, and everyone else animated from their samples.
  - Show a name card. Space skips it, then the summary and vote (M67) follow.
  - Cap the length of the whole end phase.

**Tests.**

- scoring and the tie rule
- copying a window across the buffer's wrap
- the message: its bound, a round trip, and malformed input

**Split point.** Server recording, scoring and the message first; client
playback second.

**Not this milestone.** Saving highlights to disk, and more than one
highlight.

---

## M71 — Bullet holes, scorch marks and blood on the walls

**Goal.** Fights leave marks.

**Build.**

- Add a decal renderer to `engine/rendering`. It must run on WebGL 2.
  - Pooled quads aligned to the surface: at most 256, the oldest recycled.
  - A depth offset against z-fighting.
  - A 30 s life, fading over the last 5 s.
  - One atlas texture from `tools/gen_textures.py`: a bullet hole in
    concrete, a bullet hole in metal, a scorch and blood.
- **Bullet holes** go where each fire-event ray ends on the map. The client
  raycasts its own physics world at the end point for the normal and the
  surface material. When a shot crosses thin cover (M61), mark the exit side
  too.
- **Scorch marks** go under grenade and airstrike blasts.
- **Blood** splats on the wall within 2 m behind a hit player.
- Decals are cosmetic: render-clock randomness only, and nothing in the
  simulation or replays.

**Verify.** Take `--auto-fire` screenshots at a wall with each weapon. Then
run the web build and its smoke test.

---

## M72 — Ragdolls

**Goal.** Players fall like bodies, pushed by whatever killed them.

**Build.**

- **Engine.** Add dynamic bodies and constraints behind the existing
  `PhysicsWorld` wrapper, using Jolt's ragdoll support. Use a capsule per
  major bone (pelvis, spine, head, upper and lower arms, upper and lower legs)
  with swing-twist limits.
- **Client.**
  - On a death, build a ragdoll from the current animated pose and the
    player's velocity. Add an impulse along the killing shot, or away from the
    blast.
  - Drive the skinning from the ragdoll.
  - Remove it at respawn or after 10 s, and keep at most 8.
  - If building one fails, fall back to the death animation.
- Ragdolls collide with the map only, not with the local player or each
  other. The server never creates them.

**Tests (engine).**

- A ragdoll dropped from 2 m comes to rest above the floor within 3 s,
  without passing through it.
- The bone map covers every skinned joint in `assets/models/character.glb`.

**Verify.** Take a screenshot sequence after a kill, then run the web build
smoke test.

**Split point.** The engine ragdoll and its tests first; client wiring
second.

---

## M73 — Settings that persist, in the browser too

**Goal.** Players set things up once.

**Today.** `Settings` in `game/client/menu.h` holds sensitivity, FOV, volume,
name and last address, saved to `fps_settings.cfg`. The browser build saves
nothing (see the comment in `game/client/main.cpp`), so browser players lose
their name and sensitivity on every reload.

**Build.**

- Persist settings in the browser with `localStorage`, under one versioned
  key.
- Add a settings screen in the existing menu style:
  - mouse sensitivity, an aim-down-sights multiplier, and invert Y
  - FOV, and master and effects volume
  - crosshair style, colour and size, and colourblind-safe team colours
  - graphics: shadows off, low or high; bloom; FXAA; render scale
  - key bindings: click an action, then press a key. Escape cancels, and
    conflicts are shown.
- Put the parsing and saving code, with clamping and tolerance of unknown
  keys, in a new `game_client_core` library with no SDL, GL, ImGui or audio.
  Link it into both `fps_client` and `engine_tests` so it is unit-tested.

**Tests.**

- a round trip
- clamping, unknown keys ignored, and bad values falling back to defaults
- today's `fps_settings.cfg` files still load

---

## M74 — Gamepad with aim assist

**Goal.** Play with a controller, on the desktop or in the browser.

**Build.**

- Read gamepads with SDL3 in `engine/platform`, and add axes and buttons to
  the platform-free input state. On the web, SDL reads the browser's Gamepad
  API.
- **Default layout,** rebindable in settings (M73):

  | Control | Action |
  |---|---|
  | Left stick | Move; click to sprint |
  | Right stick | Look, with a response curve, inner and outer deadzones, and its own sensitivity |
  | RT / LT | Fire / aim |
  | A | Jump |
  | B | Crouch and slide |
  | X | Reload; hold to use |
  | Y | Cycle weapons |
  | RB / LB | Frag / tactical (M68) |
  | D-pad up | Spend a streak reward |
  | Start | Menu |

- **Aim assist,** for controllers only, never the mouse:
  - Look speed drops to 0.4× while the crosshair is near a visible enemy.
  - While aiming down sights, the view pulls gently toward the enemy's chest,
    capped in degrees per second.
  - Neither works through walls or smoke.
  - It is client-side input shaping: the server still sees ordinary yaw and
    pitch.
- The curve and assist functions go in `game_client_core` (M73), with tests.

**Tests.**

- deadzones and the response curve
- no assist outside the cone, with a mouse, or through a wall

---

## M75 — Live server status and a leaderboard on the landing page

**Goal.** The landing page answers "is anyone playing?" before you press
Play.

**Build.**

- `engine/net/websocket_host.cpp` already parses HTTP for the WebSocket
  upgrade. Add a game-agnostic GET hook (path in, JSON body out), and wire it
  up in `game/server/main.cpp`:
  - `GET /status.json` gives the map, mode, phase, time left, team scores,
    the players (name, team, kills, deaths, whether a bot) and the protocol.
  - `GET /leaderboard.json` gives the stats store's top 10.
  - Anything else gets a 404.
- **Responses** send `Access-Control-Allow-Origin: *` and
  `Cache-Control: max-age=2`, then close. Keep the pre-upgrade limits (16 KiB
  and 10 s), and add a per-address rate limit.
- **Escaping.** Players type their own names, so JSON-escape everything:
  quotes, backslashes, control characters and invalid UTF-8.
- **Deploy.** `deploy/Caddyfile` already proxies every path on the server's
  hostname to the WebSocket port, so nothing changes there.
- **Landing page.** `web/shell.html` fetches the status every 10 s and shows
  something like "3 playing CTF on arena03, 2:14 left" or "Server offline",
  plus the leaderboard. It never holds up loading the game.

**Tests.** In `tests/net/websocket_host_tests.cpp`:

- GET routing and the 404
- the upgrade still works
- escaping hostile names
- the rate limit

---

## M76 — Touch controls for phones

**Goal.** Someone who opens the link on a phone can play.

**Build.**

- **When it's on.** Web build only. Turn it on for touch-first devices
  (`matchMedia('(pointer: coarse)')`), or with a `?touch=1` query parameter;
  the client already reads query parameters.
- **Moving and looking.** The left half of the screen is a floating stick;
  past 90 % it sprints. The right half is drag-to-look, with its own
  sensitivity.
- **Buttons:** fire (hold it, and drag from it to look), aim toggle, jump,
  crouch and slide, reload, use (hold, for plant and defuse), frag, weapon
  cycle, streak, scoreboard and menu. Handle several fingers at once through
  SDL3's finger events.
- **Phone handling.** There is no pointer lock on phones. Ask for fullscreen
  and landscape on the first tap, and show a rotate-your-phone hint in
  portrait.
- Touch devices start on the low graphics preset from M73.
- Stick and drag mapping are pure functions in `game_client_core`, with
  tests.

**Verify.** Use Chrome DevTools device mode with touch emulation, and take
screenshots. The desktop web smoke test must still pass.

**Split point.** Input mapping and the controls first; fullscreen,
orientation and the preset second.

---

## M77 — Proximity voice chat (stretch)

**Goal.** Talk to your team, and to anyone standing nearby, without leaving
the game.

**Build.**

- **Push to talk** on V, rebindable. Capture through SDL3's recording
  devices; in the browser, the first press asks for the microphone.
- **Encoding.** Use Opus (libopus through `FetchContent` at a pinned tag):
  20 ms frames at 16–24 kbit/s, in a new unreliable `VoiceFrame` message.
- **Server.** It relays frames without decoding them, to teammates and to
  enemies within 20 m.
  - Give each player a byte budget, and cap how many talkers one client
    receives.
  - The server-only build needs no Opus.
- **Client.**
  - A jitter buffer per talker, decoding, and positional playback through the
    existing audio engine.
  - Show who is talking on the scoreboard and above their head.
  - Add a per-player mute and a voice volume setting.

**Tests.**

- relay routing: team, proximity and muted
- byte budgets
- malformed frames
- jitter buffer ordering and loss

**Split point.** Server relay, protocol and tests first; client capture and
playback second.

This is the riskiest item here, so do it last.

---

## R — Split ServerGame and the client by mode (on demand)

Use this when agents start breaking modes they were not working on.
`game/server/server_game.cpp` holds every mode in one class, and
`game/client/main.cpp` is over 4,000 lines.

- **Server.** Move these out of `server_game.cpp` into their own files:
  - CTF and Domination stepping
  - Search & Destroy rounds and economy
  - pickups and streak rewards

  Put them behind a small interface that `ServerGame` calls each tick, and on
  kills, deaths and spawns.
- **Client.** Move snapshot and event handling, and HUD drawing, out of
  `game/client/main.cpp` into their own files.
- **No behaviour change.** Every test passes unchanged, there is no protocol
  change, and the screenshots match.

Branch name: `refactor-split-modes`.
