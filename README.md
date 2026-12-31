# FPS

An online multiplayer first-person shooter and the C++23 engine underneath it:
an authoritative dedicated server on a fixed 60 Hz tick, client-side
prediction with server reconciliation, snapshot interpolation, and server-side
lag compensation — playable as a native binary or in a browser over
WebAssembly.

[![CI](https://github.com/YheChen/FPS/actions/workflows/ci.yml/badge.svg)](https://github.com/YheChen/FPS/actions/workflows/ci.yml)

Everything below is implemented in this repository. Third-party code is
limited to libraries (SDL3, Jolt, ENet, GLM, cgltf, stb, miniaudio, Opus, ImGui,
libcurl, OpenSSL and libdatachannel). The engine, the netcode, the wire protocol, the WebSocket
server, the build and the deployment pipeline are the project.

## Download and play

Choose your operating system and CPU on [GitHub Releases](https://github.com/YheChen/FPS/releases)
when a maintainer has published a version. Download the archive and
`SHA256SUMS.txt`. Check the SHA-256 digest, then extract the whole archive.
Keep the assets folder next to the server.

- **Windows** — open `fps_client.exe`.
- **macOS** — open `FPS.app` or copy it to Applications. The app is
  unsigned. If macOS blocks it, verify the source and checksum first.
  For a trusted download use **System Settings → Privacy & Security →
  Open Anyway** for FPS.
- **Linux** — extract the tarball and run `./fps_client` from a desktop
  session with OpenSSL 3 installed.

Choose **Play vs Bots** to start offline or **Quick Play** for a verified
WSS connection. For a trusted LAN, run `fps_server --port 7777` and join
`HOST:7777`. Both binaries print the build identifier and protocol with
`--version`. The lobby shows the build. Online play requires a server
speaking the same protocol.

**What is here**

- **Custom C++23 engine** — [`engine/`](engine): Jolt-backed physics and a
  kinematic FPS character controller, an OpenGL 4.1 core / WebGL 2 renderer
  (directional shadow map, HDR bloom + tonemap + FXAA chain, GPU skinning,
  particles, normal mapping, procedural sky), glTF asset loading, miniaudio
  spatial audio, SDL3 platform layer, and the networking stack. Split into a
  headless-safe `engine` target and a client-only `engine_platform` target, so
  the dedicated server never links SDL, GL, or audio.
- **Authoritative dedicated server** — [`game/server/`](game/server): owns all
  state (positions, health, weapons, hits, deaths, scores, team assignment,
  match timer), consumes one validated input per player per tick, broadcasts
  20 Hz snapshots. Clients never send positions or hit claims.
- **Map surfaces** — walk past trim, shoot through invisible player barriers
  and punch through glass more easily than concrete. Metal gets metal decals.
- **Detailed arenas** — static batches and view culling, cutout fences,
  transparent glass, glowing signs and up to eight nearby lamps.
- **[Breakwater](docs/maps.md#breakwater)** — cross the rooftop or flank
  through four service buildings. All modes support bots.
- **Multi-floor bot routes** — bots follow stairways, distinguish a bridge
  from the corridor below it and remember the floor of a last sighting.
- **Moving routes** — tap Use (E, controller X or touch USE) within 2 m
  of a door on Twinspan to swing it open or shut. Face a ladder and move
  forward to climb or back to descend. Jump to let go. Step aboard either
  lift to ride to the deck. Bots can use all three routes.
- **[Twinspan](docs/maps.md#twinspan) and [Drydock](docs/maps.md#drydock)**
  — carry the flag under two bridges, fight over upstairs control rooms
  or plant on a loading platform above the defenders' route.
- **[Dust II](docs/maps.md#dust-ii)** — approach A up Long or the Short
  stairs, or take B through Upper Tunnels or Mid. Cross under the raised
  approach to A when rotating between sites.
- **[Nuketown](docs/maps.md#nuketown)** — cut through the moving truck,
  fight between a pair of upstairs windows or flank through the garages.
  The school bus shields the crossing at the south end of the street.
- **[Mirage](docs/maps.md#mirage)** — drop from Palace onto A, push B
  through Apartments or take Mid and split at Connector and Short.
- **[Cold Store](docs/maps.md#cold-store)** — lead the horde around the
  sorting line, buy your way through four areas and climb to the plant loft.
- **[Pool](docs/maps.md#pool)** — drop into the water to fight for B,
  flank through the red and blue locker rooms or slip across the back hall.
- **Play vs Bots** — choose the arena, mode, bot count and skill without
  connecting to a server. The practice range remains available separately.
- **Rooms** — Quick Play fills public games. Create a private match and
  share its four-letter code or send friends an invite link.
- **House rules** — customize private games and Play vs Bots. Try low gravity,
  hardcore, snipers only or one shot, one kill, then fine-tune the settings.
- **Server updates** — finish the current match, then return to Quick Play
  automatically. A server message warns everyone before the restart.
- **Moderation** — mute another player's chat, voice and pings, start a kick vote
  or remove a guest from your own private room. Operators have a local
  console, persistent bans and a configurable word filter. Report a player
  from the scoreboard. Trusted admins can review reports in the game.
- **Profiles** — take your recovery code to another device, earn XP in
  public matches and unlock name-card colours up to level 50. Rejoin a
  running match within 60 seconds to reclaim your slot, team and equipment.
  Choose a custom name in the lobby to appear on public leaderboards.
  Server health checks and browser tests stay off the boards.
- **Eight weapons** — draw a semi-automatic pistol, sustain fire with a
  100-round LMG or launch a rocket. Shoot the ground to trade health for
  height. Bots choose by distance and hold rocket fire within 5 m.
- **Inventory hotbar** — see only the weapons you carry, with their
  silhouettes, bindings and remaining rounds. The equipped weapon lights
  up. Separate frag and tactical indicators show what you can still throw.
- **Player and weapon models** — read team colours on a runner’s clothing,
  see where their gun is pointing and watch them fall on impact. The seven
  firearms have textured models in first person and in other players’ hands.
- **Quickscopes and knife stabs** — shoot through the crosshair as soon as
  you start zooming. Choose a quick slash or a slower, double-damage thrust.
  Both knife attacks leave the view clear of bullet tracers.
- **Cosmetics** — earn three weapon finishes, three emblems and three wall
  sprays at levels 2, 5 and 10. Preview every item beside Classes.
- **Surf** — open Surf in the lobby, [play in a
  browser](https://fps.yanzhenchen.ca/?surf=1) or run `fps_client --surf`. Sprint off
  a coloured lane in the [Lab](docs/maps.md#surf-lab), release Forward and strafe
  toward the rising bank. Use (E by default) returns you to the deck.
- **Skyline** — choose the beginner course in Surf or [play
  Skyline](https://fps.yanzhenchen.ca/?surf=skyline). Follow the blue and orange
  banks, land on green and switch sides in midair for the final transfer.
- **Surf times** — see your speed, total time and stage splits. Retry a stage with R
  or start fresh with E. Only a clean run counts as a personal time.
- **Surf ghosts** — race your fastest clean line, compare times at each gate and
  toggle the ghost with G. Personal bests stay on this device.
- **Lobby** — preview maps and use Play Again for the last bot setup.
  Find recent players and rooms, invite friends to a party, mark yourself
  ready and return to the lobby together.
- **Classes** — name, duplicate and reset three combinations of primary, secondary, tactical
  grenade and perk. Each class also gets a knife and a frag. Select a
  class in the menu, during warmup or while waiting to respawn. Rotate the
  fitted weapon, compare stats and try the build in the Firing Range.
- **Weapon attachments** — equip a sight, muzzle device, foregrip and
  extended magazine on compatible class guns. A suppressor limits gunshot
  notifications and bot hearing to 25 m at the cost of 20% range.
- **Gun Game** — climb the eight-weapon ladder in free-for-all. Start
  with a pistol and finish with a knife kill that demotes the victim.
  The server locks the current weapon and disables classes and streaks.
- **Kill Confirmed** — pick up an enemy tag to score or a friendly tag
  to deny a point. The oldest of 24 tags expires first, after 30 seconds
  or when another tag needs its place. First team to 30 wins.
- **Hardpoint** — control the hill alone for one point per second.
  The next hill appears ten seconds before each one-minute rotation.
  The first team to 150 points wins.
- **Bot tactics** — bots investigate shots within 40 m and footsteps
  within earshot. They take cover to reload, fall back to health pickups,
  and use different lanes. A teammate escorts the flag carrier. Search
  defenders split up and regroup on sightings of the bomb.
- **Team pings** — point at a location, enemy, pickup or objective.
  Teammates get a marker with distance, an arrow for off-screen pings,
  a short sound and a feed entry. Bots investigate the latest location
  for up to 15 seconds.
- **Sixteen-player rooms** — every arena has sixteen separate starts.
  The scoreboard shows all sixteen rows and the free-for-all palette
  gives every slot a distinct colour.
- **Arena lighting** — corners pick up soft contact shadows. Each map has
  a distinct sky and matching haze that thins with height. Set ambient
  occlusion, shadows and fog separately under Graphics.
- **Cascaded shadows and reflections** — nearby shadows sharpen as you
  approach. Sunlight and lamps catch pipes and plating, with the map's
  sky reflected in polished surfaces.
- **Music and captioned announcements** — hear a looping menu theme,
  cues for the start, final minute, rounds and results, and short calls
  for matches and rounds. Voice chat and the announcer lower the music.
- **Directional audio** — walls soften distant shots and footsteps. Listen
  for wood, metal and concrete underfoot or turn on visual sound cues.
- **Arena03 shortcuts** — amber pads launch you over the lane walls onto
  point B. The magenta portal connects the south lane to the north lane.
- **Survival** — defend as a squad or go solo. Watch the enemy count,
  revive teammates, spend rewards between waves and face an armored
  rocket boss every fifth wave. Public profiles rank by best wave.
- **Zombies** — hold out with up to eight players against a horde that
  grows every round. Headshots do double damage. Step back when a zombie
  raises its arm and the swing misses. Revive teammates. Anyone who bleeds
  out returns next round. Earn points to buy weapons and ammo, open
  barriers and rebuild boarded windows. Dodge charges and ground slams
  every fifth round. Power the machines in Cold Store, tune your gun
  and try the random crate. Play solo or bring up to three bot allies.
  Read an attacker's wind-up and listen for
  boards breaking at the next window. Run powered traps, call for pickup
  from round 15 and defend the landing pad. Public profiles rank separately
  by highest round and earliest escape.
- **Map editor** — fly around a draft, snap boxes and markers to the
  grid, undo and redo edits, check routes and try a match against bots.
  Share a compressed code, send the map to a private room or publish
  a slot to the server's map library. Browse previews and play with bots.
- **Live spectating** — choose WATCH on a room. See every player,
  switch cameras or fly around, and chat with other viewers. The
  broadcast runs 30 seconds behind the match.
- **Aim review** — the server records repeated aim and trigger patterns
  for the operator to review. Reports include tick ranges and a replay.
  A flag never kicks, mutes or bans anyone.
- **Competitive private rooms** — require ready-up, take turns
  banning and picking maps, and run a best of one, three or five.
  Search & Destroy can extend a 6–6 tie in two-round sets.
- **Ranked profiles** — earn a Bronze through Diamond tier after ten
  rated matches. Quick Play balances humans using private ratings and
  sends spare bots to the weaker team.
- **Installable browser client** — launch fullscreen and return to the
  practice range or a bot match offline. Arenas download separately.
  Get an update prompt in the lobby when a new build is ready.
- **Breakable cover** — one bullet shatters a pane. Crates have 100 HP.
  Blast damage can open a lane too. Try Arena04 or place your own pieces
  in the editor. Cover returns each match and each Search round.
- **Infected** — a player turns at the start. Each survivor who dies
  joins the hunt with a knife, 150 HP and 15% faster movement. The last
  survivor shows on radar every ten seconds. Hold out for three minutes.
- **One in the Chamber** — three lives, a knife and a one-shot pistol.
  Get a kill to refill the chamber. The last player with lives wins.
- **1v1 Duel** — create a private match, pick *1v1 Duel* and send the
  invite link. One life a round, a three second freeze, and the same gun
  for both players: pistol, rifle, sniper, SMG, shotgun, LMG, then around
  again. Sides swap every round. First to seven. Offline, duel one bot.
- **Tutorial** — start from the first-run offer or the lobby. Practice
  movement, sliding, mantling, shooting, throwing a frag and planting
  at site B. Finish with an optional match against five Easy bots.
- **Challenges** — three daily and three weekly goals, 46 permanent
  achievements and four scoreboard titles. Finish a goal for XP and a
  notice. Check the date of each achievement from the pause menu.
- **[Balance reports](docs/balance.md)** — opt-in public match logs
  feed a standard-library Python report. Compare kill share, distance,
  headshots, time to kill, match duration and winning margins. Inspect
  [kill and death heatmaps](docs/balance-m103/report.md) for each arena.
- **Match flow** — practice during warmup, compare the final scoreboard
  and awards, then vote for the next map and mode during a 20-second break.
- **Tactical grenades** — smoke screens block vision for players, sentries
  and bots. Face away from a flash to reduce the whiteout and muffled audio.
- **Fog of war** — each client receives enemies in view, within hearing
  range, briefly after contact or revealed by a team UAV. Smoke blocks sight.
- **Match results** — see the MVP, your performance, XP and challenge
  progress. Replay the highlight, vote, rematch or take the party back
  to its private lobby.
- **Play of the Game** — watch the highest-scoring sequence from its
  player's perspective before voting. Press Space to skip.
- **Impact decals** — bullets chip concrete or metal on either side of thin
  cover. Blasts scorch the ground and nearby walls catch blood behind hits.
- **Ragdolls** — the last animated pose falls with the player’s momentum and
  the direction of the lethal shot or blast. Bodies collide with the map.
- **Saved settings** — adjust aim, sound, reticle, team colours, shadows,
  bloom, FXAA, and render scale in the lobby or pause menu. Rebind 24 actions.
- **Gamepad** — play on desktop or in the browser, swap sticks, tune
  deadzones and look response, and remap buttons. Aim assist checks the
  current map and smoke before slowing or pulling the view.
- **Browser lobby** — see the arena, mode, time left, human and bot counts,
  and ten leading career records before joining.
- **Phone controls** — drag to move or look and keep firing as you turn.
  The browser offers fullscreen and starts touch devices on low graphics.
- **Push-to-talk voice** — talk to your team across the map and to anyone
  within 20 m. See who is talking, mute players and adjust voice volume.
- **Match modes** — team deathmatch (default), free-for-all, Capture the Flag
  (three captures), Domination (200 points) and Search & Destroy (seven
  rounds won), Gun Game, Kill Confirmed, Hardpoint, Survival, Zombies,
  Infected and One in the Chamber.
  Bots use arena routes to attack, defend and escort. Markers
  and the event feed track objectives.
- **Objective arenas** — arena03 has twin flag rooms, two flanking routes
  and a raised Domination point B. Arena04 has two bomb sites 80 m apart
  and a shared connector for defenders.
- **Map markers** — each arena defines its own spawns, flag bases, control
  points, bomb sites and up to 16 pickups. The server checks every map and
  mode in the rotation at startup and names any missing markers.
- **Search & Destroy** — buy guns with `1`–`4`, `6` or `7`, armor with `5` and use `G` for
  a grenade during the ten-second freeze. Hold `E` at A or B to plant for
  three seconds or defuse for seven. Stay still and avoid damage. Survive to
  keep gear, or watch a teammate until the next round.
- **Interaction prompts** — see the active target, your bound control,
  hold progress and why a purchase or action is unavailable.
- **Custom HUD** — adjust size and opacity, reposition individual panels
  or choose Minimal. Set team and hitmarker colours independently. Display
  frame rate, ping and estimated snapshot loss.
- **Control preferences** — choose hold or toggle for aim and crouch,
  adjust scope sensitivity and turn on automatic sprint or weapon switching.
  HUD prompts follow your bindings.
- **Movement** — press crouch during a sprint to slide, or jump facing a
  ledge up to 1.3 m high to mantle. Strafe in the air to gain speed up to
  12 m/s. Reconciliation and replay share the same collision queries.
- **Weapon feedback** — learn each gun's recoil pattern, steady it with
  crouch and aim, and shoot through thin cover at reduced damage. The server
  confirms body hits, headshots and kills with distinct markers and sounds.
  Watch for incoming damage arcs and nearby frag warnings. Low ammo shows
  the reload binding. After death, see the weapon, damage exchanged with
  the killer and their health when the exchange ended.
- **Armor and supplies** — arena01 through arena03 have health kits, armor and ammo
  boxes. Walk over a spinning item to take it. A timer shows when it returns.
  Armor absorbs half of incoming damage and a quarter of headshot damage.
- **Minimap** — follow teammates, pings, flags, control points, the hill
  and bomb sites on your floor. Spot enemies in clear view or with a UAV.
  A ring briefly marks enemy gunfire heard within 60 metres.
- **Killstreaks** — earn a UAV at three kills, an airstrike at five and a
  sentry at seven in one life. Press `K` to use the oldest reward. Aim at the
  ground to mark a strike or face clear ground to place a sentry.
- **Client-side prediction and reconciliation** —
  [`game/shared/prediction.cpp`](game/shared/prediction.cpp): the client
  simulates locally with the *same* `advance_player` the server runs, then
  rewinds to each authoritative state and replays every unacknowledged input.
- **Snapshot interpolation** —
  [`game/shared/interpolation.cpp`](game/shared/interpolation.cpp): remote
  players are rendered ~108 ms in the past from a bracketed sample pair, with
  wrap-aware angle interpolation.
- **Server-side lag compensation** —
  [`game/shared/lag_comp.h`](game/shared/lag_comp.h): per-player position
  history, hitscan resolved against victims where the *shooter* saw them, with
  the client-declared view tick clamped to a 15-tick (~250 ms) rewind window.
- **Parser regression tests** — ten Clang targets exercise game messages,
  WebSocket input, voice, maps, replays, settings, stats, listings, glTF
  and server records. Native unit tests replay saved inputs on every OS.
- **Match rules and feedback** — [server mode hooks](game/server/server_modes.cpp)
  apply the rules for each tick, death, kill and spawn. The client
  [reconciles predictions](game/client/snapshot_reconciliation.cpp),
  [processes match events](game/client/match_events.cpp) and
  [draws the HUD](game/client/frame_hud.cpp) in separate files.
- **Custom binary protocol** —
  [`game/shared/protocol.cpp`](game/shared/protocol.cpp): 54 message types,
  explicit little-endian encoding, no struct memcpy, validation on every read
  (bounds, enum ranges, string caps, NaN/Inf rejection), versioned handshake.
  Currently protocol 59.
- **Rendering performance** — fewer redundant depth draws, early visibility
  checks and direct post-processing samples at matching resolutions. Web
  shadows and midtones now use the desktop display curve. Compare
  [Cold Store and 48 zombies](docs/rendering.md#frame-study) on desktop and web.
- **Connection recovery** — retry a temporary drop with the same profile
  and room, cancel while waiting and get a specific next step for a full,
  unreachable or incompatible server. [Uptime checks](docs/uptime.md)
  cover the public web client and game server.
- **Three network transports** — ENet/UDP for trusted LANs, a
  hand-written RFC 6455 WebSocket server for browsers and desktop clients
  ([`engine/net/websocket_host.cpp`](engine/net/websocket_host.cpp)), and
  WebRTC DataChannels configured unordered with no retransmits
  ([`engine/net/webrtc_host.cpp`](engine/net/webrtc_host.cpp), with a
  hand-written browser half behind a C boundary), multiplexed by a
  `CompositeTransport` the game logic cannot tell apart. WebRTC is a build-time
  opt-in (`FPS_ENABLE_WEBRTC`) because libdatachannel needs a TLS backend, so
  the default online connection for both clients is `wss://`.
- **Latency, jitter and packet-loss simulation** — built into the transport
  layer, driven either by CLI flags or by live ImGui sliders, alongside a
  prediction-error plot.
- **Replay theater** — watch a recent public match from any player's
  perspective. The viewer runs the same server simulation for shots,
  deaths, bot decisions and scoring. Jump to a kill or an objective
  on the timeline or fly around the map.
- **Bots** — [`game/shared/bot.cpp`](game/shared/bot.cpp): a pure
  `decide(state, senses, config, seed)` function producing ordinary
  `InputCommand`s, so bots exercise the real movement, hit detection, scoring
  and replay paths. Four difficulty levels. They find their way with
  [`game/shared/nav.cpp`](game/shared/nav.cpp): a walkability grid rasterized
  from the map's own collision triangles (an agent-sized box tested against
  every triangle, cells joined within the controller's step height) and A*
  over it with string-pulled routes, so a bot goes round a pillar, up a ramp
  and through the lane behind a gallery instead of into them.
- **WebAssembly client + deployment pipeline** — Emscripten/WebGL 2 build,
  published to a CDN by CI only after a headless-Chrome smoke test loads it;
  the server ships as a Docker image behind a TLS reverse proxy and redeploys
  itself. [Protocol releases](docs/deploy.md#a-protocol-bump-releases-itself-server-first)
  stage the client, let the server finish matches, then verify the new
  server and public client before recording a successful deployment.

The server filters each view before encoding changes to it. Visibility
filtering limits what a modified client can see through walls.
It still receives nearby footsteps, UAV contacts, recent sightings, gunfire
and killcams. The server cannot determine whether a human aimed a shot.

## Demo

A live build is deployed: **[fps.yanzhenchen.ca](https://fps.yanzhenchen.ca)**.
The client is a static WebAssembly bundle on Vercel; the dedicated server is
self-hosted on a home machine, so it can be offline. The page loads either way
and reports the connection state.

<!--
No gameplay media is committed yet. The clips worth capturing, in order of how
much they explain:

1. A 10-15 s GIF of a normal firefight (two clients, one machine) for the top
   of this README.
2. Prediction under load: one client running with
   `--fake-latency 150 --fake-jitter 40 --fake-loss 5`, with the ImGui debug
   panel open so the prediction-error plot and RTT are visible. This is the
   single most convincing clip in the project — local movement stays crisp
   while the error graph shows corrections being absorbed.
3. Lag compensation: shooter at high simulated latency landing hits on a
   moving target, with the server's `lag comp: shot resolved N ticks in the
   past` debug line in frame.
4. The replay viewer scrubbing a recorded match with the camera following a
   player.
5. The browser client at fps.yanzhenchen.ca, to show the same code running
   over WebSockets in a tab.

Screenshots are already possible headlessly:
`fps_client --screenshot out.png --run-seconds 5 --fixed-yaw 0 --auto-walk`.
-->

## Architecture

Three layers with a strict dependency direction — `game` → `engine` → third
party — and one rule that shapes everything else: the simulation code the
client predicts with and the code the server rules with are the same
translation units, compiled into both binaries.

```mermaid
flowchart LR
    subgraph client["fps_client — native or WASM"]
        input["input sampling<br/>SDL3 / browser events"]
        pred["prediction<br/>local sim + replay of<br/>unacked inputs"]
        interp["snapshot buffer<br/>~108 ms behind"]
        render["renderer<br/>GL 4.1 / WebGL 2, audio, HUD"]
        input --> pred --> render
        interp --> render
    end

    subgraph shared["game/shared — linked into BOTH"]
        move["advance_player<br/>fixed 60 Hz movement"]
        weapon["weapon state machine<br/>+ deterministic spread"]
        codec["protocol codec<br/>little-endian, validated"]
    end

    subgraph server["fps_server — headless, authoritative"]
        sim["simulation<br/>1 input per player per tick"]
        hist["position history<br/>bounded rewind"]
        snap["snapshot broadcast<br/>every 3rd tick"]
        rules["match rules, scores,<br/>respawns, persistence"]
    end

    transport{{"transport<br/>ENet UDP · WebSocket · WebRTC<br/>(CompositeTransport)"}}

    pred -- "60/s, last 3 commands" --> codec
    codec --> transport --> sim
    sim --> hist
    hist -- "rewind to shooter's view tick" --> sim
    sim --> snap
    sim --> rules
    snap -- "20/s full state + reliable events" --> transport
    transport --> interp
    transport -- "ack: last_processed_input" --> pred
    pred -. same code .-> move
    sim -. same code .-> move
    sim -. same code .-> weapon
    pred -. same code .-> weapon
```

One tick of the loop, from the client's point of view:

```
client tick N
  sample input ──▶ InputCommand{seq=N, yaw, pitch, buttons, weapon, view_tick}
       │
       ├─▶ advance_player(local state)          # prediction: no waiting
       ├─▶ push to pending ring buffer
       └─▶ send (with commands N-1, N-2 for loss redundancy)

server tick M
  consume exactly one queued command per player (reuse last if starved)
  advance_player(authoritative state) ──▶ position history[M]
  resolve fire against victims rewound to clamp(view_tick, M-15, M)
  every 3rd tick: send each peer Snapshot{tick=M, last_processed_input, visible_players[]}

client, on snapshot
  remote players ──▶ SnapshotBuffer, rendered at (newest_tick - 6.5)
  local player   ──▶ drop acked inputs, restore server state,
                     replay the rest through advance_player,
                     carry the visual delta as a decaying offset
```

The engine module graph (and its dependency rules) is in
[docs/architecture.md](docs/architecture.md).

## Networking model

Authoritative client-server. Detail and rationale live in
[docs/networking.md](docs/networking.md) and
[docs/packet-format.md](docs/packet-format.md); the summary:

| | |
|---|---|
| Server simulation | 60 Hz fixed timestep, decoupled from render rate |
| Client simulation | 60 Hz fixed timestep, same tick length and same code |
| Input rate | 60 packets/s, each carrying the newest command plus the previous 2 |
| Snapshot rate | 20 Hz (every 3rd tick), per-viewer player list and shared match state |
| Interpolation delay | 6.5 ticks (~108 ms): 2 snapshot intervals plus jitter margin |
| Rewind window | 15 ticks (~250 ms), hard-clamped server-side |
| Max players | 16 |

**Server authority.** A client sends buttons and view angles. Movement is
simulated from those inputs server-side, so speed and teleport cheats are
structurally impossible rather than heuristically detected. Firing is a button
bit: rate of fire, ammo, reload timing, range, spread cone and hit resolution
are all decided by the server, which runs the same weapon state machine the
client uses for its own prediction and offline play.

**Channels.** Handshakes, game events and mute requests use the reliable
ordered channel. Inputs, snapshots and voice frames use the unreliable
sequenced channel. WebRTC uses a reliable DataChannel and an unordered
one with `maxRetransmits: 0`. WebSockets use TCP, which delivers both
channels reliably and in order.

**Prediction and reconciliation.** Each `InputCommand` carries a sequence
number; every snapshot carries `last_processed_input` for its recipient. The
client discards acknowledged commands, resets to the authoritative
position/velocity/ground state, replays what is left, and compares. A residual
error is added to a smoothing offset that decays exponentially
(`exp(-15·dt)`, so ~100 ms) instead of snapping the camera; anything over 2 m
is treated as a teleport and snapped outright.

**Interpolation.** Remote players are never predicted. Samples land in a
per-player ring buffer keyed by server tick, and the client renders them at a
fractional tick that trails the newest snapshot, advanced at tick rate and
slewed toward the target so jitter does not cause visible time warps.

**Lag compensation.** Every input packet carries the tick the client was
*rendering* remote players at. The server keeps 32 ticks of per-player
positions, clamps that claimed tick into `[now - 15, now]`, and tests hitscan
rays against capsules at those historical positions — crouch height included.
Damage is then per-pellet distance falloff times a per-weapon hit-zone
multiplier, accumulated per victim so a shotgun blast is one damage event.

**Loss, dup and reordering.** Inputs are sent redundantly, so a single lost
packet costs nothing. Each snapshot stands alone. The client interpolates
over a single missing packet and resets a track after a longer gap. Stale snapshots are dropped by tick number, duplicate and
out-of-order inputs by sequence number. When a player's queue starves, the
server reuses their last command for a few ticks and then fast-forwards, rather
than freezing them.

**Hostile input.** Every deserializer returns `nullopt` on a bad read.
The server limits input packets (200/s), malformed messages, chat rate,
voice bytes and simultaneous speakers per listener. The WebSocket host
caps frames at 64 KiB, reassembled messages at 256 KiB and pre-upgrade
buffers at 16 KiB. A 10-second deadline keeps idle connections from
occupying player slots indefinitely.

**Testing hooks.** `--fake-latency`, `--fake-jitter` and `--fake-loss` apply
one-way delay and drop packets inside the transport (loss only on the
unreliable channel, since ENet would retransmit anyway), and the same knobs are
live sliders in the debug overlay next to a prediction-error plot.

## Interesting engineering problems

**1. Making prediction and authority agree.** Prediction is only cheap if
replaying an input on the client produces the same result as the server got.
That forced `advance_player` to be a pure function of `(state, command, dt)`
plus collision queries: the character controller is used as scratch state, with
position and velocity written *into* it before each step, so any historical
state can be re-simulated. The same requirement rules out convenient
non-determinism everywhere else — weapon spread is a hash of
`(tick, shooter, pellet)` rather than a PRNG with state
([`rng.h`](game/shared/rng.h)), and bot decisions are a pure function of
senses plus a seed. Replays store the starting roster and the events the server processed.
If movement lands somewhere different, the determinism test fails.

**2. Rewinding time without trusting the client.** Lag compensation means
letting the shooter's stale view of the world decide who got hit, which is a
client-supplied number driving server-side damage. The design keeps that
bounded: the view tick is range-checked at deserialization, forced monotonic
per player, and clamped into a 15-tick window at fire time, and the history
buffer is only 32 ticks deep so there is nothing older to reach. The rewound
capsule is captured at the moment the ray wins, not recomputed afterwards —
otherwise the hit zone gets classified against the player's *current* position
while the ray was tested against their old one.

**3. Giving a browser UDP semantics.** Browsers cannot open UDP sockets, so
the web client first spoke WebSockets — TCP, therefore head-of-line blocking,
so one lost packet stalls every snapshot queued behind it. The fix was a
WebRTC DataChannel configured unordered with `maxRetransmits: 0`. Getting
there took a hand-written RFC 6455 server (SHA-1 + base64 handshake, masking,
fragment reassembly, non-blocking sockets on both Winsock and POSIX) because a
dependency for one upgrade handshake was not worth it, an `IServerTransport`
seam so `ServerGame` cannot tell an ENet peer from a DataChannel peer, and a
signalling router in front of the game: SDP and ICE ride the existing
WebSocket connection as ordinary protocol messages, so no second listening
port exists and the negotiation is testable in-process. A signalling socket is
deliberately *not* a game session — the browser sends its `ClientHello` over
the DataChannel once it opens, so the two peer spaces have to be mapped in
both directions.

**4. Third-party callback threads in a single-threaded engine.** libdatachannel
fires callbacks on its own threads. Everything they touch sits behind one mutex
and is drained on the main thread in `poll()`, so no other engine code ever
sees a second thread. The trap: destroying an `rtc::PeerConnection` joins its
callback threads, and those callbacks take that same mutex — reaping a closed
peer while holding the lock deadlocks. Doomed peers are moved out under the
lock and destroyed after releasing it. The failure was rare per run, so CI
builds the WebRTC path under ASan/UBSan and repeats the live loopback test
`--repeat until-fail:20`; "it passed once" is not evidence for a shutdown race.

**5. Server-first releases.** The web client and dedicated server must speak
the same protocol. CI stages the tested client without moving the public
domain. The home server checks the exact main commit and the active deployment
before switching images. CI waits for repeated WebSocket handshakes, promotes
the client and checks that the Vercel project and public domain agree.
It verifies the live build before moving `client-live`. The host keeps
the previous image and a recovery record across restarts. New joins pause
during a protocol upgrade.

## Project structure

```
engine/           Reusable engine library (~8.3k lines). No game concepts.
  core/           Logging, fixed timestep, clock, assertions
  platform/       SDL3 window + GL context, platform-free input state
  rendering/      Shaders, meshes, camera, shadow map, post FX, particles,
                  GPU skinning (joint texture), procedural sky, screenshots
  physics/        Jolt wrapper (pimpl) + kinematic character controller
  assets/         glTF (cgltf) loading, texture decode, asset cache, paths
  animation/      Skeleton sampling and pose evaluation
  audio/          miniaudio playback + spatial listener
  net/            ENet wrapper, RFC 6455 WebSocket server, WebRTC host and
                  browser client, transport composition, byte serialization
  debug/          ImGui overlay layer

game/             The FPS itself (~10.5k lines)
  shared/         Compiled into BOTH client and server: movement, weapons,
                  hitscan, prediction, interpolation, lag compensation,
                  protocol, replay, bots, navigation grid + A*, footsteps,
                  deterministic RNG
  client/         Render loop, snapshot reconciliation, session and combat events,
                  HUD, menus, killcam, chat, replay viewer, browser WebRTC glue
  server/         Authoritative ServerGame library, mode rules, spawns and rewards,
                  signalling router, persistent stats store, main loop

tests/            1,482 Catch2 test cases (1,467 with client off) + a shell test suite
                  for the deploy script's decision table
tools/            Asset generators (maps, character, weapons, textures,
                  sounds, icon), browser smoke test, protocol probe,
                  self-deploy script, GCC/include lint helpers
deploy/           Dockerfile, compose stack, Caddyfile, systemd units
web/              Browser shell, install manifest, icons, service worker, CDN config
docs/             Architecture, networking, packet format, build, deploy,
                  rendering, physics, milestones, decision records
```

To add an arena, define its boxes, spawns and markers in
[`tools/gen_arena.py`](tools/gen_arena.py) and run `python3 tools/gen_arena.py`.
The generator writes named empty nodes into the GLB. Number `spawn_N` and
`pickup_<kind>_<n>` separately from zero without gaps. All four pickup kinds
share one sequence, so `pickup_armor_0` and `pickup_ammo_1` occupy the first
two timer slots. The client and server must ship the same built-in maps.

Run `python3 tools/gen_kit_character.py` to rebuild the player and
`python3 tools/gen_weapons.py` to rebuild the arsenal. Both read the
licensed source files under [tools/kits](tools/kits/) with Python's
standard library. Only the generated models ship with the game.

The eight kit maps use [a separate generator](tools/gen_kit_map.py).
Run `python3 tools/gen_kit_map.py coldstore` to rebuild Cold Store and its plan
from [its layout](tools/coldstore.py). Use `depot` for the smaller Zombies map.
Run `python3 tools/gen_kit_map.py dust2` to rebuild Dust II and its plan
from [its layout](tools/dust2.py). Use `python3 tools/gen_kit_map.py nuketown`
for [Nuketown](tools/nuketown.py). Use `python3 tools/gen_kit_map.py mirage`
for [Mirage](tools/mirage.py).

Run `python3 tools/gen_arena.py --map pool` to rebuild Pool and its plan
from [the tile layout](tools/pool.py).

For an editable copy, run `python3 tools/gen_arena.py --json`. The four
examples under `assets/maps` use the same coordinates as the GLBs. Each
document contains `name`, `author`, a list of `modes`, `boxes` and `markers`.
A box has a name, a material from the built-in palette, a center and full
size in metres and three rotation angles in degrees (Z, then X, then Y
applied to local coordinates). Each marker has a name, position and yaw
in degrees around −Y. For glass_N and crate_N use zero yaw and include a
three-component `size` in metres. Number both kinds together from 0 without
gaps, up to 63. In GLB maps use an empty node scaled to the full box size.
See [arena04.json](assets/maps/arena04.json).
The editor uses yyjson 0.12.0, pinned in the dependency build.

## Building and running

Requires CMake ≥ 3.25 and a C++23 compiler (AppleClang 15+, Clang 17+,
GCC 13+, MSVC 2022 17.8+). Dependencies are fetched at configure time by
`FetchContent` at pinned revisions, so the first configure needs network access.
For the desktop client install OpenSSL development files on Linux
(`libssl-dev` on Ubuntu) or `brew install openssl@3` on macOS. Windows
uses Schannel. A dedicated server needs none of these for WebSockets.

```sh
cmake --preset debug
cmake --build --preset debug --parallel
ctest --preset debug
```

Binaries land in `build/debug/game/`. Presets: `debug`, `release`, `asan`
(ASan + UBSan), `web` (Emscripten).

```sh
./build/debug/game/fps_server --port 7777 --ws-port 7778 --bots 3
./build/debug/game/fps_client                    # Lobby, local matches and the practice range
./build/debug/game/fps_client --connect 127.0.0.1:7777
./build/debug/game/fps_client --connect wss://fps-server.yanzhenchen.ca
```

Select a ruleset with `--mode tdm|ffa|ctf|domination|search|gungame|killconfirmed|hardpoint|survival|zombies|infected|oitc|duel`. A rotation entry can
override it, for example `--maps maps/arena01.glb:ctf,maps/arena02.glb:domination`.
The client starts on the first map and follows subsequent map changes.
For an objective rotation use
`--maps maps/arena03.glb:ctf,maps/arena04.glb:search,maps/arena03.glb:domination`.

To play Mirage locally, select **Play vs Bots → Mirage → Search & Destroy**
or run the client directly. Hold `E` at a site to plant or at the bomb to defuse.

```sh
./build/debug/game/fps_client --map maps/mirage.glb --mode search --bots 5
```

Each `--map` or `--maps` entry needs at least `spawn_0`. CTF also requires
`flag_a` and `flag_b`, Domination requires `point_0` through `point_2`, and
Search & Destroy requires `site_a` and `site_b`. Hardpoint needs 2–16
consecutive markers from `hill_0`. Zombies needs a boarded window and
a screened spawn lane in the starting area.

`--map` reads `vis_` (decoration), `col_` (invisible solids), `clip_` (player
barriers), material `extras.surface` and the optional `kill_height` marker.
No controls changed. See [map authoring](docs/maps.md).

Preview the rooftop with `fps_client --map maps/showcase.glb --run-seconds 30`.
Use `node tools/web_smoke.mjs --map maps/showcase.glb` to measure the web
build. The controls and protocol remain unchanged.

Use `--map maps/breakwater.glb` on both binaries. For offline native
screenshots, `--screenshot-marker spawn_0` selects a spawn or objective by
name. Combine it with `--screenshot`, `--fixed-yaw` and `--run-seconds`.
On Twinspan, pair `--screenshot-marker preview_0` with `--preview-doors 1`
to open the first wooden door. Use `preview_1` with `--fixed-yaw 3.14159`
and `--preview-tick 0` or `--preview-tick 300` for the lift stops.
For a network test, `--auto-door` taps Use at input 120 and logs corrections.
To compare both team colours in a screenshot, use `--map maps/coldstore.glb`
with `--screenshot-marker preview_0 --screenshot-players standing`. Replace
`standing` with `crouched` or `running` for the other poses. Playing uses
the existing controls.

The existing `--bots N` flag uses layered routes automatically. No new
controls or map metadata are required.

To play Dust II locally with five bots, run
`./build/debug/game/fps_client --map maps/dust2.glb --mode search --bots 5`.
A dedicated server takes the same map and mode flags. Hold Use (`E`)
at the site to plant or defuse. The map uses the existing Search controls.

To play Pool, select **Play vs Bots → pool** or run
`./build/debug/game/fps_client --map maps/pool.glb --mode domination --bots 7`.
Walk up either set of pool steps with the usual movement keys. To host it,
use the same map and mode flags on the dedicated server.

For a local objective rotation, start the server with
`--maps maps/twinspan.glb:ctf,maps/drydock.glb:search,maps/twinspan.glb:domination`.
Use `--map maps/twinspan.glb` to start the client on the first map.
Movement, flag pickup, planting and defusing use the existing controls.

For Nuketown, choose **Play vs Bots** and cycle the map to **nuketown**.
Start directly with `fps_client --map maps/nuketown.glb --bots 5` for
team deathmatch. Add `--mode hardpoint` to contest the street and then
each upstairs room. Both stairways in each house use normal movement.

Choose **Play vs Bots** in the lobby, including during a failed connection.
For a local team deathmatch use `fps_client --bots 5` or append `?bots=5`
to the web address. Use `Escape` to pause the whole local match.

Use **Quick Play**, **Create Private Match** or **Join With Code**.
On desktop a new profile defaults to `wss://fps-server.yanzhenchen.ca`.
Set `-DFPS_WEB_SERVER_URL=wss://your-server.example` at configure time
to choose a different secure default. Previously saved custom addresses
are preserved. The old bare `127.0.0.1` default moves to WSS. Use
`127.0.0.1:7777` to keep a local ENet server. A URL carries its own
port. With a plain hostname, use `HOST:PORT` or `HOST --port PORT`.

With `--connect HOST`, add `--create-private` or `--room CODE`.
A browser link ending in `?room=CODE` joins that room. For a self-hosted
native build, set `-DFPS_CLIENT_URL=https://your-client.example/`.
Choose **Party → Copy Party Link** to invite friends with
`?room=CODE&party=1`. On desktop use `--room CODE --party`. The host
joins on creation. Guests with an ordinary code can join through Party.
**Ready** shows your plans to the group. Competitive ready-up still
controls the start of organized matches. When a match ends, the host can
choose **Rematch** for another game or **Lobby with Party** to keep
the room code and roster. Mark yourselves ready again. The host can
choose **Start Match** from the party screen. **Leave Party** opts out without leaving the match.
**Leave Together** returns the remaining party members to their lobbies.

In the offline lobby, **Play Again** loads the last successful bot match’s
map, mode, count and difficulty. Select a recent room to fill its code,
then check the server address and join. Expired codes require a new invite.

The host can change the map, mode, bot count and skill between matches.
Choose from the server's configured maps. Use `--max-rooms N` to limit
simultaneous matches (default 4, range 1–64).

Use `/votekick <name>` in chat, then `/yes` or `/no`. A vote lasts 30 seconds
and needs three humans and a majority of the other players. The caller
votes yes and must wait five minutes to start another vote. A private
room creator can remove a guest immediately. Both block rejoining for
ten minutes. Use the [server console](docs/deploy.md#server-console) for
`status`, `kick`, `ban`, `unban`, `mute`, `say`, `map`, `bots` and `drain`.
Edit `assets/moderation.txt` and restart to change the filtered words.
Chat masks whole words. Display names also get checked for common
substitutions, separators, repeated letters and reversed spellings.
Players with a filtered name or the default `player` get a numbered
guest label in the match.

Hold the scoreboard open and press `R`, or open **Esc → Players**.
Pick another human and a reason, then select **Send Report**. Reports
are limited to one every 30 seconds. Up to three recent filtered chat
lines from the reported player and a public replay reference, when
available, accompany the report. An operator can see open reports with
`reports` and grant or revoke access with `admin add <id>` or
`admin remove <id>`. Use the server-wide ID from `status`.

Admins can open **Players → Admin** to review and resolve reports, warn,
kick, mute, issue timed bans, lift a ban or change the first public room's
map. A profile-only ban leaves other players at the same address alone.
Kicked and banned players see a reason. Use a trusted WSS server for
remote administration on desktop or in the browser.

**Settings → Profile** lets you reveal or copy your private 32-digit hex
recovery code. In the lobby, enter that code on another device to replace
the current profile. Back up the current code first. If the settings file
or browser storage is unavailable, the code may only last for the session.
An interrupted match retries automatically for up to 55 seconds. The server
holds a profile's seat for 60 seconds during play. A private host rejoins
using the original room code. Choose **Cancel** to stop. A full room or an
unreachable first connection offers other options. For incompatible versions
choose **Reload** in the browser or install the latest desktop build. Saved
preferences stay on the device. If the browser refuses to capture the mouse,
check site permissions and choose **Retry mouse capture**.

During a planned update, stay in the game. The client retries
Quick Play for about 14 minutes. Private rooms close when the server exits,
so the host needs to create a new room and share the new code.
A second active sign-in is rejected.

Public matches award 100 XP per kill, 50 per assist, 150 per objective
action, 200 for winning and 100 for finishing. Each 1,000 XP adds a level
up to 50. The highest unlocked colour in `assets/name_cards.txt` applies
automatically. It has no effect on combat.

Press `1` for your primary, `2` for your secondary and `3` for your knife.
Missing weapons leave their keys free. Extra guns use `4`–`8` in the order
shown. Press `F` to swap back to the last weapon you held. The mouse wheel,
gamepad Y and touch cycle button follow the same visible order. Carrying the LMG
reduces movement speed by 10%. Search sells the pistol for $200 and the
LMG for $2,800. The launcher stays out of Search.

Open **Cosmetics** beside Classes to preview gear. While connected with
a profile, select an unlocked item and choose **Equip**. Choose Stock or
None to reset that category. Press `X` while looking at a wall within
four metres to use a spray. The default key can be changed in Controls.
Sprays last 30 seconds and have a five-second cooldown.

Open **Classes** to edit any of the three presets. Press `C`, D-pad Right
or the touch lightning button in warmup or after death to cycle through
them. Changes take effect at the next spawn. Quickdraw raises weapons and
aims 30% faster. Light Step silences footsteps beyond 4 m. Flak Jacket
halves damage from frags, rockets and airstrikes. Hardline lowers each
streak threshold by one kill. `--weapon N` temporarily selects a class
with that weapon, leaving your saved presets intact. Both `--weapon` and
`--bot-weapon` keep their original IDs from 1 to 8 in this order — rifle,
SMG, shotgun, sniper, knife, pistol, LMG and rocket launcher.

In **Classes**, choose **Primary** or **Sidearm** to change parts. Drag
the gun to rotate it. Compare the saved and proposed stats, then apply
or discard the changes. **Firing Range** applies the changes and starts
practice with the selected primary, sidearm and knife. In a match, changes
take effect at the next spawn.
Changing a gun resets the parts on that gun. Choose **Stock** for the
original handling. The knife and launcher take no parts.

| Part | Benefit | Cost |
| --- | --- | --- |
| Red dot | 15% shorter aim time | Less zoom, 95% of normal field of view |
| 2× or 4× scope | 50% or 25% of normal field of view | 20% or 40% longer aim time |
| Suppressor | Muffled shot, audible to 25 m | 20% less range and earlier damage falloff |
| Compensator | 25% less recoil | 20% wider hip spread |
| Foregrip | 15% less recoil | 10% longer aim time |
| Extended magazine | 50% more rounds, rounded up | 25% longer reload |

For a temporary rifle build use `--weapon 1 --optic dot --suppressor
--foregrip --extended`. Choose `--optic 2x` or `--optic 4x` with `--aim`
to preview a scope. The server's `--verbose` log lists the human and bot
recipients of each shot as bit masks indexed by player slot.

Try `fps_client --bots 6 --mode gungame` or `?bots=6&mode=hardpoint`.
The server also accepts `kc` for `killconfirmed` and `hp` for `hardpoint`.
Press Tab for standings. A tag pickup or ten scoring seconds in Hardpoint
earns one objective award. Gun Game pays ordinary kill XP.

Try `--bots 6 --bot-skill normal --mode ctf --map maps/arena03.glb`.
Leave `--bot-weapon` unset to let bots choose among their guns by range.
Crouching and Light Step reduce how far away a bot hears footsteps.

Tap middle mouse or `Z` to ping. Hold for a quarter of a second, drag up
for **Enemy here**, right for **Defend here**, down for **Need help** or
left for **On my way**, then release. Release at the centre to cancel.
Both bindings can be changed in Controls. Muting a player also hides
their pings.

Use `--bots 15` for a full local match. Hold Tab and press 1–8 for mute
slots 1–8 or Shift+1–8 for slots 9–16. Native `--scoreboard` keeps
standings visible when capturing screenshots.

Use `--quality off|low|high` or `?quality=low` to try all three effects
together without overwriting your saved graphics settings. Low uses two
shadow regions and High uses four. Off skips shadow and occlusion passes.
Metallic surfaces use the same lighting model at all three settings.

Open **Settings → Audio** for Master, Effects, Voice chat, Music and
Announcer. Music starts at 25% and the announcer at 60%. Muting speech
leaves captions visible. Browser playback starts after a user gesture.
A bot match such as `--bots 3 --mode search` logs each selected announcement
and whether its speech and music started. Rebuild the clips with
`python3 tools/gen_music.py` and compare them with `--check`.

Enable **Settings → Display → Visual sound cues** or launch with
`--sound-cues`. The top of the screen means ahead. Gold strokes mark
gunfire, paired cyan strokes mark footsteps and landings, and three
lime strokes point to sounds from the horde. Use
`--audio-trace` to inspect the wall test, cutoff and gain.

Try `--map maps/arena03.glb`. Step onto an amber plate to launch. Release
movement to follow its arc or steer in the air. Enter the magenta ring
with inward arrows to cross the map at your current speed.

Choose Play vs Bots → Survival or run `--bots 1 --mode survival` locally.
Use `--mode survival` on a server. The wave sets the enemies and skill.
Hold Use (`E`, controller X or touch USE) within 2.5 m for three seconds.
Keep still and avoid damage. After 15 seconds a fallen player must wait
for the wave to end. During the 20-second break, use the Search shop
keys, D-pad and A, or tap an item.

Choose Play vs Bots → Zombies. Play alone with `--mode zombies` or
`?mode=zombies`. For three teammates use `--mode zombies --bots 3`
or `?mode=zombies&bots=3`. The private room host can also add up to
three allies. They follow you, fight, help you up when the area is clear,
restock and repair windows. You decide when to open each barrier.
Use `--mode zombies` on a server and
`--zombie-round N` to start runs at a later round. The default Zombies
map is Cold Store (`--map maps/coldstore.glb`). Use `--map maps/depot.glb`
to practise on a smaller map. Zombies tear boards off the windows
before climbing through. A raised arm and a growl come before each swing,
which misses if you are out of reach when it lands. Revive works as in
Survival. Round breaks last ten seconds.

Alone without bots, you automatically get back up once per run after
three seconds with half health. Join a run already underway to watch
until the next round, then start with the lowest points balance on the team.
Public achievements reward reaching rounds 10, 20 and 30 and reviving
five teammates. Two more reward your first escape and getting out
with every teammate. Achievements require two active human players.

Start with 500 points. A hit earns 10, a killing hit earns 60, a headshot
kill earns 100 and a knife kill earns 130. Face a wall weapon or barrier
within 2.5 m and tap **E** to pay the displayed price. A gun you own offers
a cheaper refill. Opening a barrier gives the team access to the next room
and wakes its spawns. Hold **E** at a damaged window to replace up to six
boards. Each of your first ten repairs per round earns 10 points. Hold
**Tab** to compare points on the scoreboard. On a controller, hold **X**
to buy. A short tap reloads.

In Cold Store, switch on power and use **E** at a lever in Sorter or
Freight. Spend 500 points to electrify the marked floor for six seconds.
Step clear first. Every half-second the trap hurts everyone inside, even
the buyer. Zombie kills pay the buyer. The lever recharges in 30 seconds.

From round 15, face the **Dispatch beacon** and use **E** to spend
3,000 points. You can call without power. The horde surges for 90 seconds.
Follow the HUD back to the mint landing pad. Everyone still alive or
waiting for a revive inside the markings when the clock expires escapes.
Anyone outside loses. A successful pickup adds 200 win XP on a public
profile. The escape board keeps your earliest winning round.

In Cold Store climb to the Plant loft and press **E** at the switch to
power the machines. Carry four perks. Going down removes the newest.

| Machine | Points | Effect |
| --- | ---: | --- |
| Hull | 1,000 | 50 extra health |
| Ratchet | 750 | 30% shorter reload |
| Relay | 600 | Revive teammates twice as fast |
| Pulse | 1,250 | 25% faster fire rate |
| Hush | 900 | Half a second longer before zombies commit to attacking |

Spend 2,500 points at the loft bench to double the held gun's damage
and increase its magazine by half. Each gun can be upgraded once. The
crate works before power and costs 650 per draw. It favours stronger
guns, including the rocket launcher, and moves after four draws. Follow
the HUD to its next dock.

Runners arrive in round 2. From round 3 flank brutes to bypass their
frontal armour. Back away from bloaters in round 4 before they burst.
From round 5 move out of the acid pools spitters leave behind. Every fifth
round brings a boss. Sidestep the charge, clear the ground slam and attack
while the boss is exposed for 1.5 seconds. The team shares a boss bar.

| [Walker](docs/screenshots/m129/walker.webp) | [Runner](docs/screenshots/m129/runner.webp) | [Brute](docs/screenshots/m129/brute.webp) | [Bloater](docs/screenshots/m129/bloater.webp) | [Spitter](docs/screenshots/m129/spitter.webp) | [Boss](docs/screenshots/m129/boss.webp) |
| --- | --- | --- | --- | --- | --- |
| Step back | Make space | Flank | Keep away | Leave the pool | Dodge then fire |

To capture a wind-up pose offline run
`fps_client --map maps/coldstore.glb --screenshot-marker preview_0 --screenshot-zombie runner --fixed-yaw 0 --fixed-pitch -0.15 --screenshot runner.png --run-seconds 3`.
Use the lowercase name of any kind above. The PR checks capture each
kind and compare frame times at all three quality levels. The benchmark
uses `--horde-benchmark baseline` or `--horde-benchmark instanced` with
`--run-seconds` to show 48 actors from one camera in an empty courtyard.
The browser smoke test takes `--horde baseline` or `--horde instanced`.

Open MAP EDITOR from the lobby, run `fps_client --editor`, or add
`--map maps/arena01.json` to start with an exported layout. Right-drag
to look around and fly with WASD and Space/Shift. Click to select or
place, drag on the grid and use the inspector for rotation and size.
Undo with Ctrl/Cmd+Z and redo with Ctrl/Cmd+Shift+Z. Choose VALIDATE
or PLAY. The match menu returns to the same draft.

FILES & SHARE has eight slots in `fps_map_1.json` through `fps_map_8.json`
in the desktop user data folder, or browser localStorage. Copy a code to share
a draft. In a private match, the host can choose SEND EDITOR MAP during
warmup or between matches. Choose a mode enabled on that draft.

To publish, save a slot, choose **Files & Share → Publish Slot**, and
confirm **Publish** on the selected server. Choose **Map Library** from
the lobby to open a private room and browse by **Newest** or **Most Votes**.
Select a map for an overhead preview, pick a supported mode and choose
**Leave & Play Offline** or **Play in This Room**. In a private room
choose **Ready** on the team screen. Share the room code to invite friends.

Press `U` on the results screen or choose **Upvote** on the map after
finishing an online match. A profile can vote once per map. Use **Report**
to flag a map. Admins can feature, unfeature and remove maps.

Choose RECENT MATCHES in the lobby. The browser loads the selected
server's archive. Native clients look in `./replays` or open a file
with `--replay PATH`. Space pauses. Use Q/E to change players, 1/2/3
for eyes, third person or free flight, and right-drag to look around
in flight. Up/down change speed from 0.25× to 4×. Left/right jump
five seconds. Click the timeline to seek or STEP to advance one tick.

The server keeps replays beside the stats file or in `./replays`.
Override with `--replay-dir PATH`. Run `fps_server --replay PATH` to
check a recording against its original checksum.

Choose WATCH by a public room, open `?watch=CODE` with a private
invitation, or pass `--watch ID` or `--watch CODE` to the native client.
Private hosts can use WATCHING ON/OFF and COPY WATCH LINK in the match
menu. Reopening starts a fresh 30-second buffer.

While watching, pick slots 1–8 with the number keys and 9–16 with
Shift+1–8. Q/E cycle players, V switches perspective and F toggles
flight. Fly with mouse, WASD, Space and Left Shift. Hold Tab for the
scoreboard or use Enter for spectator chat.

Type `suspects` in the server console for the current and previous
match in each room. Check `evidence.txt` and `match.replay` under
`<replay-dir>/reviews/<id>/`. Keep the directory private. See the
[console guide](docs/deploy.md#server-console) for playback.

As host, open **Session → HOUSE** during warmup or between games. In
**Play vs Bots**, choose **HOUSE** before starting. Set the clock and goal,
adjust gravity, speed, jump height, health and damage, or choose the allowed
weapons. A single weapon gives everyone the same gun. Headshots only,
grenades, killstreaks and a reduced hardcore HUD have separate switches.
Zombies disables headshots only so the horde can still hurt you in melee.
Applying new rules rebuilds the private game for everyone.

In a private match, open Session with Esc. On the host's RULES tab,
choose ready-up, series length, Search overtime and team pauses, then
APPLY SETTINGS. Open TEAM to ban or pick a map and to READY UP.
Team A starts. The turn changes after each choice, including the last
ban. Bots choose the first legal option for an unrepresented side.

Each team gets two 60-second pauses per map. Use CALL PAUSE in Session.
In Search the pause begins at round end. Other team modes stop at once.
A disconnect during play triggers an immediate technical pause when
pauses are enabled. The host can choose UNPAUSE MATCH before time runs
out. Choose NEW SERIES after the final map.

Check your rank under Settings → Profile. With the scoreboard open,
press L or drag away from the held Scores button on touch to switch
between career and rating order. Choose Rating on the web lobby to
see the ten highest placed profiles. `GET /ratings.json` returns names
and tiers only.

Use Install in the browser menu or Add to Home Screen where supported.
Choose Practice or Play with Bots offline. Choose **Update ready — reload**
in the lobby to switch versions. A protocol mismatch offers a fresh reload
that fetches the full client again.

In the editor choose **+ MARKER**, then glass or crate. Adjust its center
and size, or swap X/Z to turn a pane. Try `--map maps/arena04.glb` and
use `--auto-walk --auto-fire` to log prediction corrections at breaks.

Select a party mode in **Play vs Bots** or run `--bots 6 --mode infected`
or `--bots 6 --mode oitc`. In One in the Chamber use `3` for the knife
and `2` for the pistol. A miss leaves you with the knife until a kill or
respawn. Reloading cannot refill the chamber.

Press `Esc`, the controller menu button or the touch menu icon to skip
the tutorial. Prompts follow your bindings. Use the rifle through the
sights lesson. At site B, stand still and hold Use for three seconds.
For a scripted run, see [Tutorial walkthrough](docs/build.md#tutorial-walkthrough).

In a public match, open **Esc → Challenges** for progress and rewards.
Select **Achievements** and page through the list to see earned dates in
UTC. Three dailies reset at 00:00 UTC, three weeklies on Monday at
00:00 UTC. Scout, Ranger, Elite and Legend appear automatically on the
scoreboard at 1, 5, 15 and 30 achievements. Use `--stats PATH` to keep
progress across server restarts.

Collect public games with `--balance-dir PATH` on the dedicated server.
Run `python3 tools/balance_report.py PATH --out build/balance` and open
`build/balance/report.md`. Heatmaps cover all eleven arenas, using the
generated GLBs for Pool and the kit maps. Add `--exclude-bots` for human play. The
[operator guide](docs/balance.md) explains retention, metrics and the
optional `fps_balance_sim` target.

Useful server flags: `--map`/`--maps a.glb,b.glb` (rotation), `--bots N`,
`--bot-skill easy|normal|hard|deadly`, `--bot-weapon 1..8`, `--stats PATH` (career records),
`--record PATH` / `--replay PATH`, `--no-enet` (WebSocket only), `--webrtc`,
`--zombie-round N`, `--zombie-crowd N` (keeps N zombies alive, for
measurement), `--run-seconds N`, `--verbose`.

Useful client flags: `--connect HOST --port N --name X`, `--map`,
`--fake-latency MS --fake-jitter MS --fake-loss PCT`, `--no-vsync`,
`--replay PATH`, plus headless verification hooks `--screenshot PATH`,
`--run-seconds N`, `--fixed-yaw R`, `--fixed-pitch R`, `--auto-fire`,
`--auto-walk`, `--aim`, `--weapon N`.

In game: `WASD` + mouse, space to jump, shift to sprint, ctrl to crouch,
left mouse to fire, right mouse to aim or stab, `1`–`3` for primary,
secondary and knife, `4`–`8` for extras, `F` for last weapon, `R` to reload,
`Tab` for the scoreboard, and `T` or `Enter` for chat.
Press `Escape` to close chat or open the session menu. Local matches, practice and replays pause in the menu. Online
matches continue. In Search & Destroy, hold `E` to plant or defuse at a
marked site. Use `F1` for the fly camera outside Search & Destroy, `F2` for
diagnostics and `F3` for physics debug drawing.

With the sniper ready, right-click and fire together or shoot during
the zoom. With the knife (`3`), left-click to slash for 55 base damage or
right-click to stab for 110. Hold either button to repeat. To see the
stab in practice, run `fps_client --run-seconds 5 --weapon 5 --aim`.

During results, click or tap a ballot or press `1`, `2` or `3` to choose a map and mode. Press a
different number to change your vote. A tie keeps the scheduled rotation.

Throw a tactical with `Q`. Hold `G` to cook a frag and release to throw it.
The HUD shows the frag count, warns while cooking and identifies your smoke
or flash. In Search, use `9` for smoke ($300) or `0` for a flash ($200) in
the buy phase. Survive to keep an unused tactical. Gun Game, Duel, One in
the Chamber and infected players have no grenades. Other modes grant the
tactical selected in your class each life when grenades are enabled. For an online
test, `--tactical` requests a throw on command 60.

To check corner visibility, use `--fake-latency 150` on the native client.
It adds 150 ms each way. The server logs enemy counts every five seconds.

Press `Space` during Play of the Game to go straight to the summary.
**Replay Highlight** revisits it until the next match. On a controller,
use X to replay, Y for a rematch and B for the lobby or party room.
A local rematch restarts immediately. In public matches **Vote Rematch**
casts one vote for the same map and mode when eligible. Series keep
their own schedule.

For a native results screenshot, use `--results-capture --bots 7 --mode ffa`
with `--run-seconds 45 --screenshot results.png`. This uses a ten-second
bot match and captures the summary after the highlight.

Use **Settings** for aim, display, audio and graphics. In **Controls**, pick
an action and press a key or mouse button. `Esc` cancels and duplicate
bindings show the other action. The controls listed here are defaults.
Use the reset control beside a changed setting or binding to restore it alone.
In **Settings → General**, choose hold or toggle for aim and crouch separately.
Scoped sensitivity applies to 2× and 4× sights. Automatic sprint yields to
crouch and aim. Auto switch chooses a loaded weapon in hotbar order when
you fire the last round, falling back to an owned knife.
Look at a door or a machine to see the **Use** binding. Hold it to
plant, defuse, revive or repair. Walk over a highlighted supply to collect
it. Shops show what you equip or refill and how many points you lack.

Open **Settings → HUD** to change scale (75–150%) or opacity (30–100%).
Position moves vitals, equipment, hotbar, objectives and map within their
available space. Colours offers four team palettes and independent body,
headshot and elimination colours. Turn on performance to see FPS, round-trip
time and estimated loss. Offline practice shows only FPS.

Open **Settings → Map** to hide the minimap, change its size (75–150%),
zoom (0.5–2×) or switch between a rotating and north-up view. The gold
arrow shows your heading and the N marker points north. A UAV adds a
green sweep. On phones the three menu buttons sit below the map in landscape.
For native captures add `--screenshot-phone` to `--screenshot` to preview
844×390 with touch controls. Add `--screenshot-minimap` to include the plan
in a static `--screenshot-marker` preview. `--minimap-trace` reports the
first replicated enemy hidden by a wall, without logging their position.

Desktop settings and editor slots live in the per-user folder returned by
`SDL_GetPrefPath("FPS", "FPS")`. On first launch, start in the old game
directory to migrate an existing `fps_settings.cfg`. An existing user
profile wins. If another session updates the profile, reopen the client
to load the newer settings before saving. Legacy map slots are copied on first access and the
originals remain. For an isolated profile, set `FPS_USER_DATA_DIR` to
a directory. This bypasses migration. The browser uses `fps.settings.v1`
in local storage when available.

**Gamepad defaults** use the left stick to move and its click to sprint.
Look with the right stick, fire with RT and aim or stab with LT. A jumps, B crouches
or slides, X reloads on tap or uses on hold, and Y cycles owned weapons.
RB throws a frag, LB throws a tactical, D-pad up spends a streak, and Start
opens the menu. Adjust the sticks in **Settings → Gamepad** and rebind
buttons in **Controls → Gamepad**.

`--ws-port 7778` also serves `GET /status.json` and `GET /leaderboard.json`.
The status response includes a `rooms` array of public matches and keeps
the first room's fields at the top level. Private names and codes stay hidden.
Use `--stats PATH` for persistent career rankings. The leaderboard returns
an empty array when no names qualify. Without a file, public profiles
last until the server stops. Profiles with the same name stay separate.
The same name rules apply to legacy rows, which new profiles cannot inherit.
Back up v1–v8 files before upgrading. The next save writes v9 with ratings, challenge
progress, achievement dates, cosmetic unlocks, equipment, the highest
Zombies round and the earliest escape. The in-game Zombies scoreboard
shows both rankings.
The browser polls every ten seconds while the lobby is visible.

**Touch** turns on automatically with a coarse primary pointer. Append
`?touch=1` to force it. Rotate to landscape, then drag anywhere on the left
to move. Push beyond 90% to sprint and press crouch to slide. Drag on the
right or from the fire button to turn. Tap the sight to toggle aim by default. With
the knife it becomes **STAB**. Tap it once or hold to repeat. Hold
**USE** to plant or defuse and hold the chart to see scores. The Controls
page explains the icons. Adjust touch sensitivity under Settings. The first
touch session uses 70% render scale with ambient occlusion, shadows and fog
on Low. Bloom and FXAA start off. Later changes are saved.

**Voice chat** works during online play. Hold `V` to speak. The first
press in a browser requests microphone permission on HTTPS or localhost.
Release to stop recording. Your team and **nearby opponents within 20 m**
can hear you. Free-for-all uses distance alone. Hold the scoreboard
(default `Tab`) and press the number in a player's **MUTE** column to mute
or unmute chat, voice and pings. Mutes last until either player disconnects. Rebind push to
talk under **Controls → Combat**. If another action already uses that key,
choose an unused one to enable the microphone. Adjust playback under
**Settings → Audio → Voice chat volume**.

**Browser client** (Emscripten + WebGL 2):

```sh
source ~/emsdk/emsdk_env.sh
emcmake cmake --preset web
cmake --build --preset web --parallel
python3 -m http.server -d build/web/game 8099   # open /fps_client.html
```

**Dedicated server on a headless host** — skips SDL3, ImGui, glad, Opus
and miniaudio entirely (SDL3's CMake hard-errors when no X11/Wayland development
libraries are present, whether or not the target is built):

```sh
cmake --preset release -DFPS_BUILD_CLIENT=OFF -DFPS_BUILD_TESTS=OFF
cmake --build --preset release --target fps_server --parallel
```

CMake options: `FPS_BUILD_TESTS` (ON), `FPS_BUILD_CLIENT` (ON),
`FPS_ENABLE_SANITIZERS` (OFF), `FPS_WARNINGS_AS_ERRORS` (OFF locally, always
ON in CI), `FPS_ENABLE_WEBRTC` (OFF; needs a TLS backend).

More detail, including the pre-PR GCC/header checks and the browser smoke
test, is in [docs/build.md](docs/build.md); deployment is
[docs/deploy.md](docs/deploy.md).

## Testing

For [in-process parser tests](docs/build.md#parser-regression-tests)
configure with `-DFPS_BUILD_FUZZERS=ON` under Clang and build the
`fuzzers` target. The **Parser checks** workflow saves failing samples
and logs for conversion into permanent regression tests.

**1,482 Catch2 test cases** in [`tests/`](tests) run under `ctest`. A headless
build runs 1,467, omitting the Opus and desktop transport tests.
On Unix, CTest also runs a local certificate check with Python and OpenSSL. Coverage includes
voice routing, jitter and packet loss, protocol round-trips, malformed
packets, `ByteReader` error handling, prediction and reconciliation,
the interpolation buffer,
rewind clamping, hitscan intersection math and hit zones, the weapon state
machine, `ServerGame` combat/scoring/match rules, the WebSocket framing and
DoS limits, the signalling router, replay encode/decode plus a determinism
regression, bot decisions, and the persistence store.

Beyond unit tests, [CI](.github/workflows/ci.yml) runs:

- Debug build + tests on Ubuntu, macOS and Windows, warnings as errors.
- The same under ASan + UBSan with WebRTC enabled, plus the DataChannel
  loopback test repeated 20× to catch the shutdown race.
- The Emscripten build, loaded in headless Chrome by
  [`tools/web_smoke.mjs`](tools/web_smoke.mjs), which checks the artifact is
  real wasm, that the client reaches its frame loop, that the framebuffer
  contains more than one colour, and that the frame rate is not pathological —
  once normally and once against a 0-height canvas, to reproduce a startup race
  that shipped before.
- A server-only build inside bare Fedora and Ubuntu containers, asserting no
  client dependency was even fetched, then starting the server with bots to
  prove it loads assets and serves. This exists because the documented deploy
  build could not work; the job is what keeps the instructions honest.
- The container image built and *run* until its healthcheck — which speaks the
  real WebSocket upgrade and `ClientHello`/`ServerWelcome` — reports healthy,
  plus `shellcheck` and offline shell and Python tests for releases and recovery.
- clang-format and a standard-header check (libc++ pulls in `<algorithm>`
  transitively, so a missing include builds on macOS and fails on MSVC).

Measured numbers that exist today, all reproducible from the repo:

- Snapshot payloads on arena02 at 20 Hz averaged 2,735 B/s per client
  for eight TDM bots and 4,598 B/s for sixteen. With the previous format
  eight bots used 7,121 B/s per client. These are 30-second averages
  after five seconds of play with prompt acknowledgements. Transport
  overhead and other events are separate. See [the wire layout](docs/packet-format.md).
- Bot lethality per difficulty over a deterministic 60 s four-bot match
  (kills and average life per skill level) is tabulated in
  [docs/build.md](docs/build.md#bot-difficulty).
- Browser smoke-test baselines on SwiftShader: ~40 fps locally versus 5.5–7 fps
  on a GitHub runner, which is why its floors are set at 1 fps and 32 distinct
  colours rather than at local numbers.
- The client's debug overlay reports live RTT, acked input sequence, pending
  prediction depth, per-connection byte counters and reconciliation error in
  metres, with a rolling plot of the last few hundred corrections.

**Potential measurements** — worth producing, not currently claimed anywhere:
mean and p99 prediction error at 0/50/150/300 ms simulated latency; server
tick-time distribution at 8 players versus 8 bots; time-to-hit-registration
with and without lag compensation. Browser download sizes and lobby times
appear under M98 in [the measurements](docs/milestones.md).

## Technical decisions

Recorded as ADRs in [docs/decisions/](docs/decisions); the ones that shaped
the code most:

- **Authoritative server over peer-to-peer or lockstep.** A shooter needs
  someone to arbitrate hits, and lockstep would put every player's input
  latency on everyone's screen. The cost is that the server is a single point
  of failure and clients must be corrected constantly, which is what
  prediction and reconciliation are for.
- **Fixed 60 Hz simulation on both sides, rendering decoupled.** Matching tick
  lengths make reconciliation a 1:1 replay rather than a resampling problem.
  The server has 16.67 ms per tick at this rate.
- **Snapshot deltas.** Each receiver acknowledges the newest snapshot it
  decoded. The server keeps 32 filtered frames for that player. If the
  baseline has expired, the next snapshot contains all visible players.
  Remote positions and velocities use steps of 1/256. The local pose
  retains full precision for prediction and reconciliation.
- **Interpolate remote players, predict only yourself.** Predicting other
  players means guessing their inputs; interpolating them means rendering them
  slightly late. Lag compensation is what pays that ~108 ms back at the moment
  it matters, which is the shot.
- **Replay version 19 uses the same input catch-up rules as the live server.** A fresh server consumes the
  recorded inputs at their original ticks. The command-line player checks
  a rolling checksum of movement, combat and match results. Older files
  and files for a different protocol require their original viewer.
- **`ServerGame` as a library, not just an executable.** Combat, scoring and
  match rules were the least-tested code in the project while they lived in
  `main.cpp` — nothing in `tests/` could construct one. The executable now
  holds only argument parsing, asset loading and the run loop.
- **A transport interface instead of a transport.** ENet, WebSocket and
  WebRTC differ enough to matter (UDP vs TCP vs SCTP, and who can even open
  them), and the game layer knows about none of them.
- **Generated maps.** Layouts live in Python. The kit generator reads a
  small, versioned set of CC0 source meshes under `tools/kits/`. The web build
  publishes each finished GLB as a separate download.

## Credits

The player uses Kay Lousberg’s [KayKit Adventurers 1.0](tools/kits/kaykit-adventurers/)
under [CC0](tools/kits/kaykit-adventurers/LICENSE.txt). The seven firearms
use Kenney’s [Blaster Kit 2.1](tools/kits/kenney-blaster-kit/) under
[CC0](tools/kits/kenney-blaster-kit/License.txt).

Zombies uses [Quaternius’s animated zombie](https://poly.pizza/m/VlXjG0N8Eg)
from the [Zombie Apocalypse Kit](https://quaternius.com/packs/zombieapocalypsekit.html).
The [model notes](assets/models/zombie/) include the CC0 licence and
conversion details.

Breakwater, Twinspan, Drydock, Dust II, Nuketown and Mirage use
[Kenney's Building Kit 1.0](https://kenney.nl/assets/building-kit)
by Kenney, released under [CC0](tools/kits/kenney-building-kit/License.txt).
The [kit notes](tools/kits/kenney-building-kit/) list the source and version.
Dust II and Mirage adapt supplied top-down plans. Their crates, barrels
and palms come from [Kenney's Pirate Kit 2.1](tools/kits/kenney-pirate-kit/)
under [CC0](tools/kits/kenney-pirate-kit/License.txt).

Pool adapts a supplied overhead layout. Its geometry and textures are
generated in this repository.

## Scope

### Surf

The Surf Lab is an offline, unarmed practice space. Aim down the lane and hold D on
the right bank or A on the left. Stick users steer toward the high edge. Use, a held
controller interaction or a fall resets the rider. Surf caps speed at 48 m/s. Other
modes retain their original movement rules.

Skyline adds three roof-to-roof stages. Start it with `fps_client --surf --map
maps/surf_skyline.glb`. Use the [course plan](docs/maps.md#skyline) to practice the
drop, reverse bank and transfer. The Surf menu offers both Skyline and the Lab.

On a timed course, move or jump to start the clock. Land on the pads in order. A fall
or stage retry returns you to the last earned pad and marks your time assisted. Press
Reload to retry or Use to restart. Tap Interact on a controller for a stage and hold
it for a restart. Touch has Stage and Restart buttons. [Timing
details](docs/maps.md#timing-a-run).

Timed Surf courses save clean runs up to ten minutes. The grenade control (G or RB by
default) or the Ghost touch button hides the rider while leaving split comparisons
visible. A negative difference means you are ahead. [Record
storage](docs/maps.md#racing-a-personal-best) depends on the course file and movement
version.

### Other modes and systems

The server resolves damage before it scores objectives. The client applies
weapon updates before predicting input and reconciles movement after combat
events. A predicted shot plays once. Its server confirmation can still add
blood and a hit marker. The mode split keeps protocol 59, replay version 19,
controls and command-line options unchanged.

Frame timings are specific to the renderer, hardware and resolution.
The paired runs use the same executable and input path, isolated profiles,
and dedicated software rendering on hosted Linux. Use `--frame-study before`
or `--frame-study after` with `--map maps/coldstore.glb` or
`--horde-benchmark instanced` and `--run-seconds 300` to reproduce the path.
Use `--screenshot-burst PREFIX --screenshot-at 24.5 --run-seconds 34` in a
separate desktop match to compare eight consecutive frames of an effect.

Reconnects use elapsed time, including time spent in a suspended tab.
An attempt can wait 12 seconds for a welcome. A profile change cancels
a pending retry. Leaving a match explicitly never starts one. The
[uptime workflow](docs/uptime.md) checks availability every 15 minutes,
alerts via GitHub Actions after three failed samples and reports recovery
in the next successful check.

Match results display the server's progress totals once per match. Replay
and menu visits never grant XP. Only players in the match see their own
breakdown. Party lobbies retain connected members until launch. When
others share the room, the lobby wait is capped at one minute.

Interaction progress comes from the server. Releasing the button clears
the meter immediately. A closed line of sight hides the supply highlight.
The door check can only see occupants present in your snapshot.

HUD positions use percentages of the travel available on the current
screen. The highest requested scale can shrink to keep controls clear.
Opacity leaves the scope, flash, touch controls and menus intact. Loss
estimates the missing updates in the last 100 scheduled snapshots. Late
or undecodable snapshots can also contribute to the estimate.

Control preferences produce ordinary movement and weapon commands. Aim
and crouch reset on death, focus loss and menu entry. Switching to the
knife clears a latched sight. Heavy stabs still use the secondary control.

The device keeps the last six human names and four room codes. Party
membership lasts for the connection. Only a server countdown provides an
estimated wait. A lobby without enough players shows a waiting message.
Map plans come from shipped collision geometry via `tools/gen_lobby_plans.py`.

Damage arcs use only the attacker's last visible position in the current
snapshot. A ring signals damage with no visible source. The warning for a
live frag checks team, cover and blast range. Hardcore hides these cues.
Death recaps count health lost between the two players in their current
lives, excluding armor absorption, overkill and third parties. The server
sends the victim a single reading of the killer's HP at death.

The [menu music and six cues](tools/music/) are edited from an original
instrumental recording. The [seven CC0 lines](tools/kits/kenney-voiceover-fighter/)
cover match and round starts, wins, losses and ties. The pack has no bomb,
flag, point, hill or last-minute line. Objective notifications keep their
existing HUD text. The one-minute warning uses music alone.

Reflections show the sky and direct highlights. They omit nearby buildings
and players. The shadow atlas spends more resolution close to the camera
and less on distant objects. Phones still default to Low.

Twinspan has four doors, two ladders and two automatic lifts. Doors block
sight and muffle sound when shut. Their wood or metal determines penetration.
A player standing in a doorway prevents it closing. Lifts pause for two
seconds at each stop and take three seconds to travel between floors.

Each life uses a fresh copy of the match weapon stats with the active
class applied once. Movement speed stays the same. Fixed weapons in
Duel, Gun Game, One in the Chamber and the infected team stay stock.
Suppressed shots can deal damage beyond 25 m. Distant players receive
damage reports without a muzzle position, gunfire mark or audible shot.
The public spectator feed omits suppressed shots. CTF bots keep stock
weapons. Human players can use their saved builds in CTF. Class names and
presets stay local. The firing range uses the class weapons and Quickdraw.
Ordinary practice keeps the full arsenal.

The minimap builds floor bands from the loaded collision geometry.
Footsteps and recent sightings never grant tracking. A dropped bomb is
visible to attackers, and a carried objective follows the same visibility
rules as its carrier. Following a player uses their eyes, including in the
third-person view. Public spectators receive no private pings or UAV state.
Free cameras, killcams and hardcore matches omit the map.

Character poses and ragdolls are visual. The server still checks hits
against the standing or crouched capsule and its existing zones. Only
clothing takes team or free-for-all colours. The knife keeps its generated
model and the first-person view keeps its procedural weapon movement.

Desktop packages are distributed manually through GitHub Releases.
There is no automatic updater. Builds are unsigned and the release
workflow leaves publication to a maintainer. See [packaging](docs/build.md#desktop-packages).

Parser checks exercise byte and file readers in memory. They do not
simulate gameplay or contact running servers. Normal builds replay
the saved corpus without libFuzzer. The headless build checks voice
framing and the codec-enabled build also checks Opus decoding.

Reports and admin roles stay on this server. Reports never trigger an
automatic penalty. The operator is responsible for reviewing the evidence.

Cosmetic items belong to the server profile. They change no attributes
and never replace team colours. Replays omit cosmetics. Offline players
can preview items. Unlocks come from public XP, with no payments or uploads.

Public games always use the original rules. Private and offline games award
no ratings or challenge progress. Gun Game, Infected and One in the Chamber
keep the weapons that define those modes. Search and Duel use round targets.
Only modes with a standard five-minute clock offer a different match length.

Sniper zoom still takes 0.35 seconds. An aimed shot hits before recoil
moves the camera. Switching, sprinting, reloading and the bolt cycle
keep their usual restrictions. Both knife attacks reach 2.2 m and work
from any angle. The hit resolves immediately. Recovery takes 0.4 seconds
after a slash and 0.8 seconds after a stab, even if you alternate buttons.
Hit zones and armor still affect damage.

The server console command `drain`, SIGTERM or SIGINT stops new joins. Empty
rooms, warmups and intermissions close immediately. Players in a live match
finish the current map, including in a series. After ten minutes or a second
signal the server saves and exits even if a match is still running.
[Deployment instructions](docs/deploy.md) cover the stop timeout and the
first upgrade from a server without drain support. Only the deployment
that authorized a drain can complete that protocol switch.

Balance reporting is an operator tool. Only public matches on an enabled
server contribute. Raw logs contain profile hashes and stay on disk.
Reports show aggregate statistics and positions.

Challenge progress belongs to a profile. Public games need two playing
humans. Guests count toward that minimum. Bot kills and assists against
bots never advance combat goals. Private rooms, offline practice, warmup,
spectators and replay playback award nothing.

The tutorial runs offline on Arena01. Settings remember the first offer,
including a skip. Reopen **Tutorial** in the lobby to start over.

Party modes need at least two players including bots. Neither has pickups,
killstreaks or ranked play. Late arrivals join the infected or wait for
the next One in the Chamber match. A reserved profile can resume its life.

Breakable glass and crates are removable axis-aligned boxes. Each map can
have up to 64 pieces. Permanent walls stay intact.

Installation and offline caching require HTTPS or localhost and browser
storage. The first visit must finish caching. Arena01 is the offline
default. Play another arena online once to save it for that release.
Online matches and the public replay archive still require a connection.

Public competitive games count when at least four humans play together.
Guests occupy a seat at the default skill. Only profiles keep a rating.
A player still absent when the 60-second reservation expires or when
the match ends takes a loss. Survival, party modes and private games are unrated.

Private hosts can enable rules independently. Series use up to 16
compatible maps from the server rotation in one team mode. Teams
exhaust the map pool before repeating a pick. A draw replays the same
map. Search overtime continues until one team leads after a full pair.

Aim review covers authoritative hitscan inputs during play. A score
of 60 prompts review. The latest 100 flagged recordings stay local to
the server, including private rooms. They share the replay format and
size limits. Operators decide what to do with the evidence.

Up to 16 spectators can watch each room without taking any of its 16
player slots. They can see both teams, including players behind cover.
They cannot vote, join a team or send messages to players. Spectators
alone cannot keep a temporary room open.

The archive keeps the 20 most recent completed public matches across
rooms. Recordings stop at 32 MiB, two hours or one million events.
Player names are visible. Voice, text chat and profile secrets stay out
of the recording. Reconnects use aliases local to that match.

Editor maps can contain up to 400 boxes and 128 markers within a
200 × 200 m footprint and 64 KiB file. Validation checks enclosure and
reachability on every layer of the bot grid. Each server stores at most
128 published maps, eight per profile, with up to 4,096 voters per map.
Admins can add up to three featured entries to public rotation and the
map vote. Removal stops new selections. Matches already in play can
finish. Public replay downloads exclude library games because a removed
layout would leave the recording unplayable.

Survival supports 1–15 allies. A room keeps at least one enemy slot.
Regroup on small maps if enemies cannot spawn unseen at least 15 m away.
Local play and private rooms do not update the public leaderboard.
Public matches still save progress under a guest label. Default, generated
and blocked names stay off every public board. The server reserves
`smoketest` for automated checks, including older saved entries. A profile
becomes eligible when it next records progress under an allowed custom name.

Zombies seats one team of up to eight players, including up to three bot allies. The horde
shares 64 slots across six kinds. Ordinary rounds allow 20 zombies at
once for one player, plus six per extra player. The pickup surge adds up
to eight more, capped at 64. Each client receives up to 48, prioritising zombies within 30 m,
then the nearest within 90 m in front. A living boss always gets a slot.
The horde shares one rig and one instanced draw per pass. Beyond 26 m
zombies cast no shadow and pose updates run at up to 12 Hz.
Up to 16 acid projectiles and pools can be active. Zombies has no pickups, killstreaks
or rating. Choose Cold Store or Depot. Both maps have boarded windows
and dedicated exterior spawns. Power, perks, the bench and the crate
are available in Cold Store. Purchases last for the run.
Points belong to the current run and cap at 9,999,999 per player.
Bots count toward the eight seats and are unavailable in public Zombies
rooms. Cold Store also has two traps and an optional escape. A run ends
at pickup, at round 999 or when nobody can get back up.

Jump pads and teleporters are map features. Both the local and remote
servers simulate them, and bots can route through them in one direction.

Sound cues show the direction and relative strength of audible gunfire,
steps, landings and nearby zombies. Up to four creature sounds play
at once, with the nearest taking priority. The client discards cues as soon as
playback ends and never draws a marker for voice chat.

Graphics quality is local to each player. Desktop defaults to High.
Phones start at Low and keep existing shadow choices.

Rooms now hold sixteen players, including bots. Each recipient gets
a private snapshot history with exact local movement and compressed
remote poses. Aim and interpolation use separate clocks from snapshot
acknowledgements.

Pings work in team games, including offline matches with bots. The server
resolves targets within 80 m from the sender's current view. Enemy
sightings mark a fixed position for three seconds. Other markers last
eight seconds. Each player can have three active markers and make three
requests in any five seconds.

Bots share player movement, gear limits and weapon rules. Their decision
memory tracks heard and last-seen locations for a few seconds. Seats get
a repeatable aggressive or careful style, independent of difficulty.

Gun Game runs until a knife kill. Kill Confirmed and Hardpoint also
end at the five-minute time limit. Their scoreboards show collected
tags (including denials) and seconds on a scoring hill, respectively.

Multiplayer and local bot matches enforce class ownership. Search &
Destroy uses only your perk during rounds and sells equipment separately.
The practice range keeps every weapon available for testing. The hotbar
uses the current class and owned gear. Shop purchases, voting, spectator
controls and replay shortcuts keep their contextual keys. The HUD follows
remapped bindings and stays hidden under hardcore rules.

The server resolves rocket contact, splash and knockback at 60 Hz. The
client draws a launch from the fire event and corrects flight from snapshots.
Movement after a blast arrives with the authoritative update.

Career records belong to a profile on one server. The recovery code is a
**bearer token**. Anyone who reads it can use your profile. ENet sends it
unencrypted, as does plain WebSocket. The desktop menu labels both as
unencrypted. WSS verifies the certificate and hostname before the profile,
room code or any administrative command is sent. The encrypted connection
ends at Caddy. Failed verification never falls back to a plaintext address. The server stores a hash. Local games and bots earn nothing.

The dedicated server uses addresses for bans. Players behind the same NAT
can share a ban. Only loopback proxies can forward an address. Protect the
console logs and ban file because they can contain IP addresses.

Quick Play favours the busiest public room with a free slot. Every public
room shares one replay archive. Private rooms have no career stats.

Twinspan mirrors the two bases and splits Domination across two levels.
Drydock gives Search defenders a shorter opening route to both sites.
Dust II puts the attackers south of Mid and the defenders between the two
sites. All three arenas support FFA, TDM and CTF.

Nuketown supports every mode. Its angled lots and road follow a supplied
overhead drawing. The rooms, vehicles and landmarks were built for this
engine.

Mirage adapts a supplied overhead plan for Search & Destroy. Short crosses
above Underpass and Window overlooks Mid. Its three Hardpoints are Mid, A
and B. It also supports FFA, TDM and CTF. There are no Domination points.

Pool has two walkable basins. Water is visual and leaves movement,
weapons and bot navigation unchanged.

Bot navigation supports stacked floors with standing clearance. Stair
links obey the controller's step limit. Bots still need a walking route.

Breakwater is the first kit-built arena. Its enclosed warehouses and
open roof keep a single navigable surface at each position.

Maps choose the sun, sky and ambient light. The rooftop showcase stays
outside the match rotation. Local lamps do not cast shadows.

Static map collision, penetration and fall deaths come from the arena GLB.
All four original arenas retain their dimensions and penetration distances.

Local games run the authoritative match code in the client and keep their
scores off the public leaderboard.

This project supports sixteen players per room and twelve match modes
across eleven arenas. The first three arenas, Twinspan and Pool have eight
pickups each. Breakwater and Nuketown each have six. Arena04, Drydock,
Dust II and Mirage rely on the Search buy phase for supplies. New maps
can define objectives and up to 16 pickups without a C++ change.
The server owns warmup, voting, tactical equipment and visibility.
Public lobby data excludes positions and network addresses.
The server relays voice without recording or decoding it.

Settings stay on the device. The browser supports landscape touch controls
and saves settings separately for each origin. Controller assistance affects
only stick input. Impact marks fade after 30 seconds and ragdolls stay
local to live matches. Highlights play once after a match ends.

Accounts, skill-based matchmaking and production anti-cheat are outside the scope
of the game. See [docs/milestones.md](docs/milestones.md) for what shipped
and [docs/roadmap.md](docs/roadmap.md) for planned work. The gameplay
plan covers movement, combat and objectives in M150–M165 and a separate
[Surf progression](docs/roadmap.md#m166--surf-physics-and-practice-ramps) in M166–M174.
