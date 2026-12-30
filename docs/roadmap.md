# Roadmap (M65–M174)

Each milestone below is one task for a coding agent and one pull request.
[AGENTS.md](../AGENTS.md) has the rules every task follows: branching, the
checks CI runs, protocol and determinism rules, and the docs to update.

## How to run one

1. Start a fresh agent task in a checkout of the latest main and send:

   ```
   Implement M65 from docs/roadmap.md. Follow AGENTS.md.
   ```

2. When the pull request's CI is green on every job, review and merge it.
3. Protocol bumps restart the server after CI stages the new client.
   Follow [the release and recovery guide](deploy.md#a-protocol-bump-releases-itself-server-first)
   if the deployment stalls.
4. Move to the next one, in table order. That isn't number order: M104–M108
   come right after M77. The table says what each milestone needs, so you can
   skip or reorder. For the gameplay wave, start with Surf (M166–M174)
   before M150–M165. Surf has its own movement rules and can ship independently.

- [x] M32d — Automate server-first protocol releases with verified publication and recovery.
- [x] M32e — Verify Vercel promotion and honor graceful shutdown during protocol upgrades.

Sizes are relative. A task marked L or XL names a split point: if the agent
runs out of room, it stops there and opens the first half as its own pull
request.

M65–M77 come first: they finish what today's modes are missing. M104–M108
come next, although they were added last: they make maps that look like
places instead of boxes, built from a free modular art kit. After them,
M78–M90 add playing without a server, playing with friends, progression,
more weapons and modes, and polish. M91–M103 go further: co-op against bots,
maps that players make, replays and spectating, fair play, competitive rules,
and goals that keep players coming back. M109–M115 come next: players and
guns from an art kit, a minimap, weapon attachments, doors, lifts and
ladders, sharper shadows and reflections, music and an announcer, and
the Dust II layout for Search & Destroy.

M118–M125 follow: updates that don't end matches, custom games with house
rules, weapon skins, emblems and sprays, reports and admin tools, map
sharing, encrypted connections for the desktop game, fuzz testing, and
downloadable releases. M126–M133 then build a co-op zombies mode step by
step: the horde, points and buying, an original map, special zombies,
perks, models and sounds, bot teammates, and a way to win. M116 and M117,
a 1v1 duel from an invite link and duelists spawning face to face, were
built outside this list.

M134–M137 add Nuketown, Mirage, quickscoping, a heavy knife stab and Pool.
M138–M147 focus on quality of life, from switching weapons to getting the
party into the next match. The high priorities, in suggested order, are
M138, M142, M139, M140, M146 and M141. M143–M145 and M147 are medium
priority. The earlier engine milestones can proceed independently.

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
| [x] | [M74 — Gamepad with aim assist](#m74--gamepad-with-aim-assist) | M | M73 |
| [x] | [M75 — Live server status and a leaderboard](#m75--live-server-status-and-a-leaderboard-on-the-landing-page) | M | — |
| [x] | [M76 — Touch controls for phones](#m76--touch-controls-for-phones) | L | M73 |
| [x] | [M77 — Proximity voice chat](#m77--proximity-voice-chat-stretch) | XL | do last |
| [x] | [M104 — Maps say what is solid](#m104--maps-say-what-is-solid) | L | — |
| [x] | [M105 — Detailed maps draw fast and set their own light](#m105--detailed-maps-draw-fast-and-set-their-own-light) | L | — |
| [x] | [M106 — The first real map, built from a CC0 kit](#m106--the-first-real-map-built-from-a-cc0-kit) | XL | M104, M105 |
| [x] | [M107 — Bots on every floor](#m107--bots-on-every-floor) | L | — |
| [x] | [M108 — Real maps for every mode](#m108--real-maps-for-every-mode) | L | M106, M107 |
| [x] | [M78 — Play against bots, with no server](#m78--play-against-bots-with-no-server) | L | M65 |
| [x] | [M79 — Rooms: quick play and private matches](#m79--rooms-quick-play-and-private-matches) | L | M75 helps |
| [x] | [M80 — Moderation](#m80--moderation-admin-console-vote-kick-mute-and-a-name-filter) | L | — |
| [x] | [M81 — Player profiles, levels and reconnecting](#m81--player-profiles-a-saved-identity-levels-and-reconnecting) | L | M67, M73 |
| [x] | [M82 — Pistol, machine gun and rocket launcher](#m82--new-weapons-a-pistol-a-light-machine-gun-and-a-rocket-launcher) | L | — |
| [x] | [M83 — Loadouts and perks](#m83--loadouts-and-perks) | L | M68, M82 |
| [x] | [M84 — Gun Game, Kill Confirmed and Hardpoint](#m84--three-new-modes-gun-game-kill-confirmed-and-hardpoint) | L | M65 |
| [x] | [M85 — Bots that fight like people](#m85--bots-that-fight-like-people) | L | — |
| [x] | [M86 — Pings and quick callouts](#m86--pings-and-quick-callouts) | M | — |
| [x] | [M87 — 16-player matches](#m87--16-player-matches-with-compact-snapshots) | L | M66 |
| [x] | [M88 — Ambient occlusion, soft shadows and fog](#m88--graphics-ambient-occlusion-soft-shadows-and-fog) | L | M73 |
| [x] | [M89 — Sound you can read](#m89--sound-you-can-read-occlusion-surfaces-and-on-screen-cues) | M | M73 |
| [x] | [M90 — Jump pads and teleporters](#m90--jump-pads-and-teleporters) | M | M65 |
| [x] | [M91 — Co-op survival against waves of bots](#m91--co-op-survival-hold-out-against-waves-of-bots) | L | M87 helps |
| [x] | [M92 — A map editor](#m92--a-map-editor-build-test-and-share-maps) | XL | M65, M78 |
| [x] | [M93 — Replay theater](#m93--replay-theater-rewatch-recent-matches-from-anyones-view) | L | M75, M78 |
| [x] | [M94 — Watch live matches without joining](#m94--watch-live-matches-without-joining) | M | M79 |
| [x] | [M95 — Catch aimbots and triggerbots](#m95--catch-aimbots-and-triggerbots) | L | M69, M80 |
| [x] | [M96 — Competitive rules for private matches](#m96--competitive-rules-for-private-matches) | M | M67, M79 |
| [x] | [M97 — Skill rating and balanced teams](#m97--skill-rating-and-balanced-teams) | M | M81 |
| [x] | [M98 — An installable web app](#m98--an-installable-web-app-that-loads-instantly) | M | M78 helps |
| [x] | [M99 — Breakable glass and crates](#m99--breakable-glass-and-crates) | L | M65 |
| [x] | [M100 — Infected and One in the Chamber](#m100--infected-and-one-in-the-chamber) | M | M82 |
| [x] | [M101 — A first-run tutorial](#m101--a-first-run-tutorial) | M | M73 |
| [x] | [M102 — Challenges and achievements](#m102--challenges-and-achievements) | M | M81 |
| [x] | [M103 — Heatmaps and balance reports](#m103--heatmaps-and-weapon-balance-reports) | M | — |
| [x] | [R — Split ServerGame and the client by mode](#r--split-servergame-and-the-client-by-mode-on-demand) | M | on demand |
| [x] | [M109 — Real players and guns, from a CC0 kit](#m109--real-players-and-guns-from-a-cc0-kit) | XL | — |
| [x] | [M110 — A minimap](#m110--a-minimap) | M | M86 |
| [x] | [M111 — Weapon attachments](#m111--weapon-attachments) | L | M83, M109 helps |
| [x] | [M112 — Doors, lifts and ladders](#m112--doors-lifts-and-ladders) | XL | M99, M107 |
| [x] | [M113 — Cascaded shadows and reflections](#m113--cascaded-shadows-and-reflections) | L | M88 |
| [x] | [M114 — Music and an announcer](#m114--music-and-an-announcer) | L | — |
| [x] | [M115 — Dust II layout for Search & Destroy](#m115--dust-ii-layout-for-search--destroy) | L | Supplied layout, M112 helps |
| [x] | [M118 — Updates that don't end matches](#m118--updates-that-dont-end-matches) | L | — |
| [x] | [M119 — Custom games with house rules](#m119--custom-games-with-house-rules) | L | M96 |
| [x] | [M120 — Weapon skins, emblems and sprays](#m120--weapon-skins-emblems-and-sprays) | L | M102 |
| [x] | [M121 — Reports and remote admin](#m121--reports-and-remote-admin) | L | — |
| [x] | [M122 — Share maps with everyone](#m122--share-maps-with-everyone) | L | M92, M121 |
| [x] | [M123 — Encrypted connections for the desktop game](#m123--encrypted-connections-for-the-desktop-game) | L | — |
| [x] | [M124 — Fuzz testing every parser in CI](#m124--fuzz-testing-every-parser-in-ci) | M | — |
| [x] | [M125 — Downloadable releases](#m125--downloadable-releases) | M | M123 helps |
| [x] | [M126 — Zombies: a co-op horde mode](#m126--zombies-a-co-op-horde-mode) | XL | — |
| [x] | [M127 — Points, wall weapons and boarded windows](#m127--points-wall-weapons-and-boarded-windows) | L | M126 |
| [x] | [M128 — An original zombies map](#m128--an-original-zombies-map) | L | M127 |
| [x] | [M129 — Special zombies and boss rounds](#m129--special-zombies-and-boss-rounds) | L | M126 |
| [x] | [M130 — Perks, an upgrade bench and a random weapon crate](#m130--perks-an-upgrade-bench-and-a-random-weapon-crate) | L | M127, M128 |
| [x] | [M131 — Zombie models, animations and sounds](#m131--zombie-models-animations-and-sounds) | L | M109, M126, M114 helps |
| [x] | [M132 — Bot teammates and solo zombies](#m132--bot-teammates-and-solo-zombies) | L | M127 |
| [x] | [M133 — Power, traps and a way out](#m133--power-traps-and-a-way-out) | L | M128, M130 |
| [x] | [M134 — Nuketown](#m134--nuketown) | L | M107, M108 |
| [x] | [M135 — Mirage](#m135--mirage) | L | M107, supplied plan |
| [x] | [M136 — Quickscoping and a heavy knife stab](milestones.md#m136--quickscoping-and-a-heavy-knife-stab-) | S | M49, M57 |
| [x] | [M137 — Pool](maps.md#pool) | M | Supplied plan, M65, M104 |
| [x] | [M138 — Inventory hotbar and weapon switching](#m138--inventory-hotbar-and-weapon-switching) | S | M83, M127 |
| [x] | [M139 — Classes and attachment previews](#m139--classes-and-attachment-previews) | M | M83, M111 |
| [x] | [M140 — Damage feedback and death recap](#m140--damage-feedback-and-death-recap) | M | M69, M138 |
| [x] | [M141 — Lobby and matchmaking](#m141--lobby-and-matchmaking) | M | M75, M79 |
| [x] | [M142 — Movement and control preferences](#m142--movement-and-control-preferences) | S | M73, M138 |
| [x] | [M143 — HUD customization and accessibility](#m143--hud-customization-and-accessibility) | M | M73, M76, M138 |
| [x] | [M144 — Interaction and pickup prompts](#m144--interaction-and-pickup-prompts) | S | M127, M133, M142 helps |
| [x] | [M145 — Match results and replay highlights](#m145--match-results-and-replay-highlights) | M | M70, M93, M102, M141 |
| [x] | [M146 — Connection reliability and error messages](#m146--connection-reliability-and-error-messages) | M | M81, M118 |
| [x] | [M147 — Performance and visual polish](#m147--performance-and-visual-polish) | L | M105, M131 |
| [x] | [M148 — Public leaderboard names](#m148--public-leaderboard-names) | S | M80, M81 |
| [x] | [M149 — Keep automated checks off leaderboards](#m149--keep-automated-checks-off-leaderboards) | S | M148 |
| [ ] | [M150 — Turn a landing into a slide](#m150--turn-a-landing-into-a-slide) | M | M60 |
| [ ] | [M151 — Run and shoot a timed course on Pool](#m151--run-and-shoot-a-timed-course-on-pool) | M | M137 |
| [ ] | [M152 — Race your best clean run](#m152--race-your-best-clean-run) | M | M151 |
| [ ] | [M153 — Kick off a wall once per jump](#m153--kick-off-a-wall-once-per-jump) | L | M150 |
| [ ] | [M154 — Prefer respawns behind cover](#m154--prefer-respawns-behind-cover) | M | R |
| [ ] | [M155 — Switchyard, a compact original arena](#m155--switchyard-a-compact-original-arena) | L | M153, M154 |
| [ ] | [M156 — Break a Duel stalemate with a capture](#m156--break-a-duel-stalemate-with-a-capture) | M | M117 |
| [ ] | [M157 — Two against two with mirrored weapons](#m157--two-against-two-with-mirrored-weapons) | L | M156 |
| [ ] | [M158 — Fire after loading one shotgun shell](#m158--fire-after-loading-one-shotgun-shell) | M | M57 |
| [ ] | [M159 — Choose a three-round burst rifle](#m159--choose-a-three-round-burst-rifle) | M | M83 |
| [ ] | [M160 — Kick back a live frag](#m160--kick-back-a-live-frag) | M | M55 |
| [ ] | [M161 — Fight over a single rocket](#m161--fight-over-a-single-rocket) | M | M155 |
| [ ] | [M162 — Bank the tags you carry](#m162--bank-the-tags-you-carry) | L | M84 |
| [ ] | [M163 — Relay, a neutral flag with passing](#m163--relay-a-neutral-flag-with-passing) | L | M65 |
| [ ] | [M164 — Canal Works, an original Relay arena](#m164--canal-works-an-original-relay-arena) | L | M153, M163 |
| [ ] | [M165 — Race the course head to head](#m165--race-the-course-head-to-head) | L | M151, M152 |
| [x] | [M166 — Surf physics and practice ramps](#m166--surf-physics-and-practice-ramps) | L | M60 |
| [x] | [M167 — Skyline beginner Surf course](#m167--skyline-beginner-surf-course) | L | M166 |
| [ ] | [M168 — Surf checkpoints and stage times](#m168--surf-checkpoints-and-stage-times) | M | M167 |
| [ ] | [M169 — Race your Surf ghost](#m169--race-your-surf-ghost) | M | M168 |
| [ ] | [M170 — Overdrive intermediate Surf course](#m170--overdrive-intermediate-surf-course) | L | M168 |
| [ ] | [M171 — Multiplayer Surf races](#m171--multiplayer-surf-races) | XL | M168, M170 |
| [ ] | [M172 — Freefall expert Surf course](#m172--freefall-expert-surf-course) | L | M171 |
| [ ] | [M173 — Combat Surf](#m173--combat-surf) | XL | M171, M172 |
| [ ] | [M174 — Build Surf courses in the map editor](#m174--build-surf-courses-in-the-map-editor) | XL | M168, M171 |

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

This is the riskiest item on the roadmap. Do it after every other milestone
here.

---

## M104 — Maps say what is solid

**Goal.** A map can have detail that players don't snag on, invisible walls
that keep players in bounds, and surfaces that look, sound and resist
bullets like what they are.

**Today.**

- **Everything drawn is solid.** Every mesh in a map file is drawn and is
  also collision. Each place that loads a map walks its nodes and collects
  every mesh as collision, with its own loop:
  - the server (`game/server/main.cpp`), which hands the list to `ServerGame`
    and the replay re-simulator
  - the client (`game/client/main.cpp`)
  - the tests (`tests/game/replay_tests.cpp` and `tests/game/arena_markers.h`)
- **One kind of collision.** `PhysicsWorld` (`engine/physics/physics_world.h`)
  has no layers. Anything that stops a player also stops bullets, sight
  lines and every other ray.
- **A fixed kill height.** A player who falls below y = −20 m dies
  (`ServerGame`, in `game/server/server_game.cpp`), wherever the map's floor
  is. Dropped flags (`game/shared/objectives.cpp`) and the practice range in
  the client use the same −20.
- **Guessed surfaces.**
  - The client guesses a surface from the material's name or metallic factor
    (`impact_material` in `game/client/impact_decals.cpp`).
  - The server tags its collision with no surface at all.
  - Wall penetration (`game/shared/penetration.cpp`) counts only thickness.

**Build.**

- **Node prefixes in the map file.** One shared function in `game/shared`
  reads them, and every caller above uses it instead of its own loop.
  - `col_` nodes are collision only, and never drawn.
  - `vis_` nodes are drawn only, with no collision: trim, cables, debris,
    grass.
  - `clip_` nodes stop players and bots only: invisible walls at the map's
    edge, and over geometry players would snag on. Bullets, sight lines,
    grenades and decals pass through them.
  - Any other node is both, as today, so arena01–04 load unchanged.
- **A player-clip layer in `PhysicsWorld`.** The character controller
  collides with it, and `raycast` and `crossings` ignore it. The nav grid
  treats clips as walls.
- **A kill height per map.** An empty `kill_height` node's Y replaces the
  fixed −20 m everywhere it is used today. Without the node, −20 m still
  applies. M65's marker parser reads it.
- **Surface types per material,** from the material's glTF `extras` (for
  example `{"surface": "metal"}`), read by the loader.
  - Use a fixed list: default, concrete, brick, metal, wood, glass and dirt.
    An unknown name is an error.
  - The server and the client tag their collision with the surface, through
    the material tag `add_static_mesh` already takes. Both sides then agree.
  - Impacts use the tag instead of the name guess. M89 will read the same
    tags for footsteps.
  - Each surface has a penetration cost, which multiplies thickness in
    `game/shared/penetration.cpp`. Default costs 1, so today's maps play
    exactly as before.
  - `tools/gen_arena.py` tags its materials to match today's guess:
    `mat_pillar` is metal, and the rest are default.

**Tests.**

- **Each prefix**, on a box map with one node of each kind: whether it is
  drawn, whether a character controller collides with it, and whether rays
  stop on it.
- **Bots** route around a clip.
- **The kill height**: a player below it dies, and a map without one still
  uses −20 m.
- **Surfaces**: the shared loader tags collision with the right surface,
  and penetration cost multiplies thickness.
- **No change on today's maps**: a fixed set of shots on arena01–04 gives the
  same penetration results as before.

**Split point.** Prefixes, the clip layer and the kill height first;
surfaces second.

**Not this milestone.** Doors that open, and moving platforms.

---

## M105 — Detailed maps draw fast and set their own light

**Goal.** A map built from thousands of pieces runs smoothly in the browser.
It can use see-through materials, and it has its own sun, sky and lamps.

**Today.**

- **No culling.** The client draws every node of the map every frame, one
  draw call per primitive, in both the main pass and the shadow pass
  (`game/client/main.cpp`). That is fine for 32 boxes, but not for a map
  built from a kit.
- **No transparency.** The loader reads positions, normals, one set of UVs
  and skinning data, and ignores alpha (`engine/assets/gltf_loader.h`), so
  fences, foliage and glass draw solid.
- **The same light on every map.** The sun direction is a constant
  (`kSunDirection` in `game/client/main.cpp`), the ambient colour is set in
  the draw code, and the sky uses the defaults in `engine/rendering/sky.h`.
  There are no lamps.

**Build.**

- **Static batching.** At load, merge the map's drawn geometry into chunks,
  by material and by grid cell of about 16–32 m. The file keeps one mesh per
  piece, placed by many nodes, so the download stays small; merging happens
  only in memory.
- **Culling.** Skip chunks outside the camera's view, and in the shadow pass,
  chunks outside the light's.
- **Alpha.**
  - Read `alphaMode` and `alphaCutoff`.
  - MASK draws with a cutout, in the main pass and the shadow pass.
  - BLEND draws after opaque geometry, sorted back to front, and casts no
    shadow.
- **Per-map light,** from the glTF scene's `extras`, with today's values as
  defaults: the sun's direction, colour and intensity, the ambient colour,
  and the sky's colours (`Sky::Params`). M88's fog will add its settings to
  the same block.
- **Lamps.**
  - Read point and spot lights from `KHR_lights_punctual`.
  - Each frame, up to 8 lamps nearest the camera light the scene, without
    shadows.
  - Draw the emissive colour, which the loader reads but nothing uses yet,
    so bulbs and screens glow through the bloom.
- **A small showcase map**, generated by `tools/gen_arena.py` and kept out of
  the rotation, with a cutout fence, a pane of glass, two lamps and its own
  light settings.
- Keep WebGL 2 and the headless `--screenshot` path working.

**Tests.** These cover the parts that need no GPU:

- chunking puts every triangle in exactly one chunk, with its own material
- the view test against boxes on either side of each plane
- alpha settings parsed from a small glTF
- the light settings block: defaults when absent, and bad values rejected
- lamp picking

**Verify.**

- draw calls and frame time on the web build, on arena04 and on the
  showcase map, before and after
- screenshots of the showcase map
- the browser smoke test

**Split point.** Batching, culling and alpha first; per-map light and lamps
second.

**Not this milestone.** Baked lighting and lightmaps, shadows from lamps,
and levels of detail.

---

## M106 — The first real map, built from a CC0 kit

**Goal.** A map that looks like a place instead of a box: buildings,
doorways, stairs and props from a free modular art kit. It plays every mode,
with bots.

**Today.**

- **All 3-D art is generated.** Every map, model and surface texture comes
  from a Python script in `tools/`. The fonts are third-party, with their
  licence beside them (`assets/ui/OFL.txt`): the kit follows that pattern.
- **The engine is ready.** The loader takes any glTF file, and M104 and M105
  add what a detailed map needs.
- **Everything under `assets/` ships.** The web build preloads all of it
  (`--preload-file` in `game/CMakeLists.txt`), so every visitor downloads
  anything placed there.

**Build.**

- **Pick one kit**, and use only that one, so the map has a single style.
  - It must be CC0 and ship glTF or GLB. It must be modular on a grid, with
    walls, floors, doorways, windows, stairs or ramps, roofs and props.
  - Its colours should come from material colours or one small texture
    atlas. If they come from vertex colours instead, add `COLOR_0` to the
    loader and the lit shader.
  - Two candidates:
    - Kenney's [Building Kit](https://kenney-assets.itch.io/building-kit):
      walls, floors, doors, windows and roofs, in glTF.
    - Quaternius's
      [Modular Sci-Fi MegaKit](https://quaternius.com/packs/modularscifimegakit.html):
      over 270 pieces, in glTF.
  - Check the licence file in the download, and that the free version has
    every piece the map needs. Say in the PR why you chose it.
  - If you can't download it, stop. Say which file to fetch and where to put
    it.
- **Keep the kit out of `assets/`.**
  - Put the pieces you use, and the kit's licence, under `tools/kits/<kit>/`,
    with a README giving the source URL and version.
  - Credit the kit in a credits section of the README.
- **`tools/gen_kit_map.py`**, standard library only, like the other
  generators.
  - It reads kit pieces and writes one map GLB. Each piece's mesh is stored
    once, and placed by as many nodes as use it.
  - Write the layout as text: one character per grid cell, one block per
    storey, and a legend mapping each character to a piece and rotation.
  - **Collision** follows M104:
    - walls and floors collide as they are
    - props get a `col_` box from their bounds, and are drawn as `vis_`
    - stairs get a `col_` ramp, so players and bots walk up them smoothly
    - `clip_` walls close the map's edge, and the map sets its kill height
  - **Surfaces.** Tag every material (M104), then check penetration. Kit walls
    are thin, and a rifle goes through 1.3 m of default material
    (`game/shared/penetration.cpp`). Give walls that look solid a surface
    that stops what it should.
  - **Light.** Set the sun, sky and ambient (M105), and place lamps where
    interiors need them.
  - Regenerating must leave the file byte-identical.
- **The layout.**
  - An original map, with an original name, about 60–90 m across.
  - Three routes between the halves, with long sightlines and close
    quarters both.
  - Players can go into buildings, and up onto at least one roof. Until M107
    lands, keep one walkable floor at each spot: no walkable floor above
    another.
  - Include the markers for every mode M65 defines. If a mode doesn't fit the
    layout, leave it out and say why.
  - Keep the map file under 4 MB, and say what it adds to the web download.
- **The rotation.** Suggest a live rotation in the PR, and the maintainer
  sets it. A new map has to ship in the client before the server rotates to
  it (the comment in `deploy/compose.yaml` explains why).
- **The rules for agents.** Update the generated-assets rule in AGENTS.md:
  - kit maps come from `tools/gen_kit_map.py` and `tools/kits/`
  - never hand-edit the output
  - only CC0 assets, each with its licence
- Update the maps section of `docs/build.md`.

**Tests.** Run the checks M66 ran on its maps:

- Add the map to `kArenas` in `tests/game/nav_tests.cpp`, so every spawn has
  to reach every other spawn and every objective.
- Add a `play_objective_arena` case (`tests/server/server_game_tests.cpp`) for
  each objective mode the map supports.
- Its markers pass `marker_error` for each supported mode.
- No spawn sits inside geometry or under a low ceiling.
- No walkable cell reaches the map's edge past its walls and clips.

**Verify.**

- screenshots from each spawn and objective, with `--screenshot` and
  `--fixed-yaw`
- a top-down picture of the layout, which the generator can write as a PNG,
  as `tools/gen_textures.py` does
- a live server with bots in every supported mode
- frame time on the web build, and the browser smoke test

**Split point.** The kit, the generator and a small test layout first; the
full map second.

**Not this milestone.** Bots on upper floors (M107), more maps (M108), kit
pieces in M92's editor, and doors that open.

---

## M107 — Bots on every floor

**Goal.** Bots fight on every storey of a building, and take the stairs
between them.

**Today.** M58's nav grid keeps one floor per cell: the highest
upward-facing surface under the cell's centre (`game/shared/nav.h`). Bots
can't see a floor under another floor, so no map can have a walkable floor
above another.

**Build.**

- **Layers.** Each cell keeps every walkable surface under it that has room
  above for a standing player (`agent_height`), not only the highest one.
- **Links.** Join surfaces in neighbouring cells when the rise between them
  is within `step_height`, as today, so stairs and ramps join floors.
- **Routes.**
  - Plan over cells and layers.
  - A bot's layer is the surface just under its feet.
  - Objective goals, pickups and last-seen positions all name a layer.
- **Budget.** Building the grid for the largest map stays within a time and
  memory budget. Measure both, and give the numbers in the PR.

**Tests.**

- **Stairs**: on a two-storey box building with stairs (`tests/game/boxes.h`),
  a bot on the ground floor reaches a goal upstairs and comes back. No route
  passes through a floor.
- **Bridges**: a walkway over a corridor. Both are walkable, and they join
  only at their ends.
- **No change on today's maps**: they give the same routes as before.

**Split point.** Layers and links first; routes and bots second.

**Not this milestone.** Ladders, jumping across gaps, and dropping down
ledges higher than `step_height`.

---

## M108 — Real maps for every mode

**Goal.** Every mode has a map that looks like a place, with interiors and
fights on more than one floor.

**Today.** After M106 there is one kit map. CTF and Domination are tuned on
arena03, and Search & Destroy on arena04 (M66).

**Build.** Two more maps, from the same kit and `tools/gen_kit_map.py`, each
with an original name:

- **One for CTF and Domination.** Mirror it, so neither side has an
  advantage, and give it fights on more than one floor (M107).
- **One for Search & Destroy.** It needs two bomb sites, and defenders must
  reach each site before attackers can. Measure both with the nav grid, and
  give the times in the PR.
- **Keep the box maps.** Suggest a live rotation in the PR, and the
  maintainer sets it.

**Tests.** The same as M106, for each map. Also show that bots in a Harness
match spend time on the upper floors.

**Verify.** The same as M106.

**Split point.** The CTF and Domination map first; the Search & Destroy map
second.

**Not this milestone.** Removing the box maps.

---

## M78 — Play against bots, with no server

**Goal.** Anyone can play a real match against bots straight away, on the
desktop or in the browser, even when the server is down, empty or held back
by a protocol bump.

**Today.** OFFLINE PRACTICE in the menu is a target range with a mannequin
(`Mode::Offline` in `game/client/main.cpp`): no bots and no match.
`game_server` is built only for native targets (`if(NOT EMSCRIPTEN)` in
`game/CMakeLists.txt`), and `fps_client` does not link it.

**Build.**

- **An in-process transport.** Add a loopback pair to `engine/net`: one end
  implements `IServerTransport`, the other `IClientTransport`, over in-memory
  queues. Honour `set_simulation`, so the client's fake latency, jitter and
  loss flags work offline too.
- **The server inside the client.** Build `game_server` for every target,
  the browser included, and link it into `fps_client`. The `fps_server`
  executable stays native-only.
- **A local match.** A new menu entry, PLAY VS BOTS, picks the map, mode, bot
  count and skill. It:
  - builds a `ServerGame` from the map the client has already loaded, the
    arsenal, and M65's spawns and markers
  - adds bots with `add_bot`
  - hands `NetClient` the client end of the loopback, so the online path runs
    unchanged: prediction, reconciliation, interpolation and the HUD
- **The tick.** Step the server at `kTickRate` with `eng::FixedTimestep`
  (`engine/core/time.h`) inside the client's frame, as `game/server/main.cpp`
  does. Pause it while the session menu is open, as the practice range
  already does.
- **No stats.** Never call `set_stats_path` for a local match, so nothing
  reaches a leaderboard.
- **A fallback.** When the web client cannot reach the server, or the server
  speaks another protocol, offer PLAY VS BOTS beside the error.
- Keep the practice range as it is.

**Tests.**

- the loopback pair: ordering on both channels, disconnect from either end,
  simulated loss and latency
- a `ServerGame` driven over the loopback for 30 simulated seconds by a
  scripted client: it is welcomed, receives snapshots at 20 Hz, and bots move
  and fire

**Done when** the desktop client and the web build each play a full TDM match
against 5 bots with no server running. Record the browser's frame time with 7
bots in the milestone doc.

**Split point.** The loopback and desktop play first; the browser build
second.

**Not this milestone.** Hosting a match for other people from the client,
and saving offline stats.

---

## M79 — Rooms: quick play and private matches

**Goal.** Friends can play on their own. One server runs several matches at
once: Quick Play fills public rooms, and a four-letter code or an invite link
joins a private one.

**Today.** `game/server/main.cpp` runs a single `ServerGame`. `ServerGame`
already takes the transport on every call (`handle_event(event, net)` and
`tick(net)`) instead of owning the connections. `ClientHello` carries only
the player's name.

**Build.**

- **A room router** in `game/server`, between the transport and the games.
  - Each room is a `ServerGame` and the peers in it.
  - Each game sees the network through a small `IServerTransport` view that
    polls, sends and broadcasts only to its own peers, so `ServerGame` itself
    needs no change for rooms.
  - The router reads each new peer's `ClientHello`, picks the room, and
    passes the hello on.
- **Joining.** `ClientHello` gains an optional room code, which is a protocol
  bump.
  - No code is Quick Play: join the public room with the most humans that
    has space, or open a new public room when they are all full.
  - A code joins that room, or gets a clear rejection when it does not exist
    or is full.
  - CREATE PRIVATE MATCH asks the server for a new room and gets its code
    back. Codes are four letters, without I or O, drawn from the operating
    system's random source. They are not simulation state, so they must
    never come from the simulation's RNG.
- **Room settings.** The player who created a private room sets its map,
  mode, bot count and bot skill, between matches only. This is a new client
  message, validated like every other.
- **Limits.** `--max-rooms` (default 4) caps the load on the home server. An
  empty room closes after 60 s; the first public room never closes.
- **One stats writer.** `ServerGame` owns its `StatsStore` (`stats_` in
  `game/server/server_game.h`) and saves it to one path, so two rooms would
  overwrite each other's file. Move the store out of `ServerGame` to a single
  owner. Private rooms record no stats, so friends can't farm the
  leaderboard.
- **Replays.** `--record` records the first public room.
- **Client.** The menu gets QUICK PLAY, CREATE PRIVATE MATCH and JOIN WITH
  CODE. A private lobby shows its code and an invite link (the web client's
  address with `?room=CODE`), and the web client joins the room named in its
  URL. If M75 has landed, `/status.json` lists the public rooms.

**Tests.**

- the router: Quick Play fills the fullest room and opens a new one when all
  are full; a bad or full code is rejected; an empty room closes after 60 s;
  the cap holds
- isolation: two rooms in one test; a kill, chat line or snapshot in one
  never reaches the other
- the hello's new field: a round trip, and malformed codes (length,
  alphabet)

**Done when** a live server started with `--max-rooms 3` runs a public bot
match and a private room side by side, and its log shows the players in each.

**Split point.** The router, public rooms and the isolation tests first;
private rooms, settings and the menu second.

---

## M80 — Moderation: admin console, vote-kick, mute and a name filter

**Goal.** Whoever runs the server can remove a griefer, and players can
protect themselves without waiting for an admin.

**Today.** Nothing moderates. Chat has a cooldown (`kChatCooldownTicks` in
`game/server/server_game.cpp`), and names are capped at `kMaxNameLength`
bytes. There is no kick, ban or mute. Transport events carry no address, and
every browser player reaches the server through Caddy, so all WebSocket peers
appear to come from localhost.

**Build.**

- **An admin console** on the server's standard input, one command per line:
  `status`, `kick <id>`, `ban <id> [minutes]`, `unban <address>`,
  `mute <id>`, `say <text>`, `map <map> [mode]` and `bots <n>`. Log every
  command.
  - Nothing reaches it over the network in this milestone. Using it needs a
    shell on the host.
  - Set `stdin_open: true` on the server in `deploy/compose.yaml`, so
    `docker attach` reaches the console, and document the detach keys in
    `docs/deploy.md` (Ctrl-C would stop the server). Call out this
    deploy-file change in the pull request.
- **Addresses.** Report each peer's remote address through the transport.
  - ENet: the UDP address.
  - WebSocket: the TCP peer's address. When that is the loopback address,
    use the last entry of `X-Forwarded-For`, which Caddy's `reverse_proxy`
    adds by default. Ignore the header from any other peer, or anyone could
    forge it.
  - WebRTC: the address of the connection that carried its signalling.
- **Bans** persist in a file beside the stats file, by address (and by
  profile once M81 lands), with an expiry. The server checks them at hello.
- **Vote-kick.** `/votekick <name>` in chat starts a 30 s vote.
  - It passes with a strict majority of the other humans, and needs at least
    three humans in the match.
  - A kicked player can't rejoin for 10 minutes.
  - One vote runs at a time, and each player may start one every 5 minutes.
    Bots don't vote.
  - If M79 has landed, a private room's creator can kick without a vote.
- **Mute.** Any player can mute another's chat (and voice, once M77 lands)
  from the scoreboard. It is client-side and lasts the session.
- **A name filter.** A short deny list in a text file the server loads,
  matched as whole words, case-insensitively, after folding common
  substitutions (0→o, 1→i, 3→e, @→a, $→s).
  - A matching name becomes `Player <id>`, and matching words in chat are
    masked.
  - The code must not depend on any word in the list.

**Tests.**

- console parsing, including malformed lines
- `X-Forwarded-For` is honoured only from loopback, and a forged header from
  anywhere else is ignored (`tests/net/websocket_host_tests.cpp`)
- ban expiry and persistence
- the vote-kick rules: threshold, minimum players, one vote at a time, the
  cooldown, the rejoin block
- the filter: folding, and whole-word matching, so a harmless word that
  contains a listed one passes

**Split point.** The console, addresses and bans first; vote-kick, mute and
the filter second.

**Not this milestone.** Player reports, chat logs for review, and cheat
detection.

---

## M81 — Player profiles: a saved identity, levels and reconnecting

**Goal.** Progress follows a player between sessions, nobody can play under
someone else's record by typing their name, and a dropped connection doesn't
cost the match.

**Today.** The stats store keys its rows by name, and its own header warns
that a row is only a claim: anyone who types your name adds to it
(`game/server/stats_store.h`). A player who disconnects, even by accident,
loses their slot at once.

**Build.**

- **An identity.** On first run the client creates a random 128-bit secret
  and keeps it in its settings (M73 persists them, in `localStorage` in the
  browser). It sends the secret in `ClientHello`, which is a protocol bump.
  - The server stores only a hash of it. The engine already has SHA-1 for the
    WebSocket handshake (`engine/net/websocket_host.cpp`); move it somewhere
    shared instead of adding a second hash.
  - Never log the secret.
  - It is a bearer token, not a password: anyone who reads it is you, and
    over ENet it crosses the network unencrypted. Say so in the README.
  - The settings screen shows it as a recovery code the player can copy to
    another device.
- **Profiles.** The stats store keys rows by profile, and names are for
  display only. Old name-keyed rows stay on the leaderboard as they are, and
  no profile inherits them.
- **Levels.** XP comes from M67's match stats: 100 per kill, 50 per assist,
  150 per objective action, 200 for a win and 100 for finishing a match.
  Levels run to 50. Show the level on the scoreboard and on nameplates, with
  a level-up notice at match end.
- **Unlocks** are cosmetic and never change stats: name-card colours to start
  with, listed in a data file with the level that unlocks each.
- **Reconnecting.** When a player with a profile drops mid-match, hold their
  slot for 60 s, keeping their team, score, streak, money and owned weapons.
  Rejoining with the same identity in that time resumes it; after that the
  slot frees.
- **Bots** have no profiles and earn nothing. Local matches (M78) record
  nothing.

**Tests.**

- the store holds the hash and never the secret; two identities with the
  same name stay separate
- XP awards and the level curve
- rejoining within 60 s restores team, score and money; after 60 s it
  doesn't; a different identity can't take the held slot
- the hello's new field: a round trip and malformed input

**Split point.** Identity and reconnecting first; XP, levels and unlocks
second.

**Not this milestone.** Passwords, email or third-party sign-in; seasons;
ranked play.

---

## M82 — New weapons: a pistol, a light machine gun and a rocket launcher

**Goal.** More ways to fight, including the first weapon whose shots travel
instead of hitting at once.

**Today.** Weapons are data: one `.cfg` per weapon in `assets/weapons`,
generated with its model by `tools/gen_weapons.py`. The server and the
client each hard-code the same list, `{"rifle", "smg", "shotgun", "sniper",
"knife"}`, in `game/server/main.cpp` and `game/client/main.cpp`. Slots follow
that order, and keys 1–5 select them. Nothing in the game pushes a player
around.

**Build.**

- **One weapon list** in `game/shared`, used by both, so they can't disagree.
- **Append** the new weapons after the knife, so existing slots keep their
  numbers. Search & Destroy hard-codes the knife's bit (`owned = 1u << 4` in
  `game/shared/search.h`), and the snapshot's `owned` field is 8 bits, which
  these three fill.
- **Pistol.** A semi-automatic sidearm: 12 rounds, a fast switch, and low
  damage with a headshot bonus. It finishes a fight; it doesn't win one. $200
  in Search & Destroy.
- **Light machine gun.** 100 rounds, a long reload, slow sights and a steady
  spray. With it in hand you move 10 % slower. That changes how a player
  moves, so it goes through `advance_player` and is predicted like
  everything else there (AGENTS.md). Price it against the rifle.
- **Rocket launcher.** One rocket per load and a slow reload. Rockets fly at
  about 30 m/s and explode on contact: 100 damage at the centre, falling to
  30 at 4 m. You take half damage from your own, and every blast pushes
  players away, hard enough to rocket-jump.
  - Reuse the frag's projectile code in `game/shared/grenade.h` for flight
    and contact.
  - The server simulates rockets. Clients draw them from fire events and
    snapshots.
  - Knockback is new: it changes a player other than through their own
    commands. It reaches the owning client through the velocity the snapshot
    already carries, and it must be recorded in the replay, with a
    `kReplayVersion` bump (AGENTS.md).
  - Reconciliation corrects your own rocket jump, so it arrives one round
    trip late. Measure how that feels at `--fake-latency 150` and report it.
    Predicting your own rockets is a later milestone.
  - It is not for sale in Search & Destroy.
- **Selecting them.** Add `Num6` to `Num8` to `eng::Key`, and mouse-wheel
  weapon cycling to the engine's input (`MouseButton` has only Left and Right
  today).
- **Bots** choose weapons by range, and never fire a rocket at a target
  within 5 m.
- Generate the models and configs with `tools/gen_weapons.py`, and the sounds
  with `tools/gen_sounds.py`.

**Tests.**

- every config parses and validates, and the shared list matches the files
- rocket flight, contact, splash falloff, self-damage and knockback; a rocket
  at your own feet launches you higher than a jump
- the replay determinism test passes with rockets and knockback in the
  recording
- Search & Destroy prices, and the rocket launcher can't be bought

**Split point.** The shared list, input, pistol and machine gun first; the
rocket launcher second.

---

## M83 — Loadouts and perks

**Goal.** Players build a class around how they like to play, instead of
everyone carrying every gun.

**Today.** Outside Search & Destroy every life starts with every weapon:
`reset_loadout` in `game/shared/weapon.h` fills them all. Search & Destroy
already limits what a player holds with its `owned` mask, and the server
ignores a switch to a weapon outside it.

**Build.**

- **A class** is a primary (rifle, SMG, shotgun, sniper or machine gun), a
  secondary (pistol or rocket launcher), the knife, a frag, a tactical (M68)
  and one perk. Use the `owned` mask in every mode, so a player holds exactly
  their class.
- **Four perks**, each with an obvious counter:
  - **Quickdraw:** switching and aiming 30 % faster. This changes firing, so
    the perk reaches the owning client in the snapshot and its prediction
    uses it.
  - **Light step:** your footsteps are silent beyond 4 m
    (`game/shared/footsteps.h`), including for M69's hearing rule.
  - **Flak jacket:** half damage from frags, rockets and airstrikes.
  - **Hardline:** streak rewards come one kill sooner
    (`game/shared/streaks.h`).
- **Choosing.** Players keep three classes, edited in the menu and saved in
  settings (M73). They pick one on the death screen or in warmup, and it
  applies at their next spawn. A new client message carries the choice; the
  server validates every field and rate-limits it.
- **Modes.** Search & Destroy keeps its buy menu and takes only the perk from
  the class. Gun Game (M84) ignores classes.
- **Bots** pick one of a few preset classes from a hash of their id
  (`hash_u32`).

**Tests.**

- class validation (slots, perk, tactical), and a forged choice is rejected
- spawning with a class holds exactly its weapons
- each perk's effect, and Quickdraw's prediction: inputs replayed on the
  client with the perk match the server
- a choice made mid-life applies at the next spawn, not before

**Split point.** Classes and choosing first; perks second.

**Not this milestone.** Attachments, and unlocking classes by level.

---

## M84 — Three new modes: Gun Game, Kill Confirmed and Hardpoint

**Goal.** Three proven modes, built mostly from systems the game already has.

**Today.** `MatchMode` has `Ffa`, `Tdm`, `Ctf`, `Domination` and `Search`,
and `match_mode_from_name` in `game/shared/objectives.cpp` reads `--mode`.

**Build.**

- **Gun Game** (`--mode gungame`). Free-for-all. Everyone climbs the same
  ladder through every weapon in the arsenal, ending with the knife.
  - A kill moves you up a rung; a knife kill moves the victim down one.
  - The first knife kill on the last rung wins.
  - Streak rewards are off.
- **Kill Confirmed** (`--mode killconfirmed`, or `kc`). Team deathmatch in
  which a kill scores nothing until someone collects the victim's tag.
  - Every death drops a tag where the victim fell. An enemy who touches it
    confirms the kill for their team; a teammate who touches it denies it.
  - Tags expire after 30 s. They are a new, capped list in the snapshot.
- **Hardpoint** (`--mode hardpoint`, or `hp`). One zone is live at a time.
  - It rotates every 60 s, with a 10 s warning, through the map's `hill_N`
    markers (M65's format). Add hills to the maps that should run it, and
    regenerate them.
  - A team scores a point for each second it alone holds the zone; a
    contested zone scores for nobody.
  - Reuse Domination's zone code.
- Each mode gets its HUD, scoreboard, kill-feed text and README entry, and
  bots that play it through `objective_goal`: they collect nearby tags and
  head for the live hill.
- If `game/server/server_game.cpp` has become hard to change safely by now,
  do R first.

**Tests.**

- Gun Game: promotion, the knife demotion, the win, and that a player always
  holds their rung's weapon
- Kill Confirmed: confirm, deny, expiry, the tag cap, and no score without a
  confirm
- Hardpoint: rotation timing and order, sole-holder scoring, contested zones
- a Harness match of each mode with 6 bots ends with a winner

**Split point.** Gun Game and Kill Confirmed first; Hardpoint second.

---

## M85 — Bots that fight like people

**Goal.** Bots are the opponents most players meet. They should take cover,
listen, and play the objective as a team.

**Today.** Bots have reaction time, aim error and drift, burst fire, grenades
they cook, routes on M58's nav grid, and objective goals with some bots told
to defend (`game/shared/bot.h`). They fetch pickups when they need them
(`pickup_goal` in `game/shared/pickups.h`), and when a target breaks sight
they head for where they last saw it. Nothing makes them listen, take cover
or fall back when hurt.

**Build.**

- **Hearing.** Gunfire within 40 m, and footsteps within the ranges in
  `game/shared/footsteps.h`, give a bot a heard position. Without a target,
  it turns toward the sound and investigates.
- **Cover.** When reloading, hurt, or facing more than one enemy, a bot moves
  to a nearby nav cell out of the threat's sight, then peeks back out when
  ready.
- **Falling back.** Below 35 health with no target in sight, a bot heads for
  the nearest available health pickup, or else toward its team.
- **Weapons by range**, in modes where a bot holds several: the shotgun
  close, the sniper far.
- **Teamwork.**
  - Teammates take different routes: add a cost to cells near the paths
    teammates already follow.
  - In CTF, one bot escorts its own carrier, and the nearest bots chase the
    enemy carrier.
  - In Search & Destroy, defenders split between the sites and rotate when
    the bomb is seen.
- **Personalities.** Aggressive or careful, from a hash of the bot's id,
  nudging the existing `BotConfig` ranges.
- All randomness comes from `game/shared/rng.h`, as AGENTS.md requires.

**Tests.**

- a bot that hears gunfire behind it turns toward it within its reaction
  time
- a bot reloading in an enemy's sight moves out of it
- a hurt bot with no target walks to a health pickup
- in a Harness CTF match, the carrier has an escort most of the time

**Verify.** Play Deadly bots against Normal ones over 10 seeded TDM matches,
before and after, and report both win counts.

**Split point.** Hearing, cover and falling back first; weapons, teamwork and
personalities second.

---

## M86 — Pings and quick callouts

**Goal.** A team can coordinate without voice: point at something, and your
team sees it.

**Build.**

- **Input.** Add a middle mouse button and the Z key to the engine's input
  (`engine/platform/input.h`), and bind ping to both. A tap pings; holding
  opens a wheel of four callouts: Enemy here, Defend here, Need help and On
  my way.
- **The server decides what was pinged.** The ping message carries no
  position.
  - The server casts from the pinger's eye along their latest view, against
    the map and the players.
  - An enemy the pinger can actually see makes an enemy ping. Anything else
    makes a location, pickup or objective ping.
  - Only the pinger's team receives it.
  - Each player gets at most 3 pings in any 5 s, and 3 live at once. Pings
    last 8 s. Enemy pings last 3 s and mark where the enemy was; they don't
    follow them.
- **Client.** A marker in the world with its distance, an arrow at the screen
  edge when it is off-screen, a short sound, and a line in the kill feed such
  as "Sam: Enemy here".
- **Bots.** A human teammate's location ping becomes a goal for their team's
  bots for 15 s, which makes offline play (M78) feel like a team.

**Tests.**

- what the server resolves: an enemy in sight, an enemy behind a wall (a
  location ping, not an enemy ping), a pickup, an objective, nothing in range
- the rate limit and live cap, and team-only delivery
- round trips and malformed input for the new messages

**Not this milestone.** Pinging through walls, and a minimap.

---

## M87 — 16-player matches with compact snapshots

**Goal.** Eight-a-side matches that cost no more bandwidth than four-a-side
does today.

**Today.** `kMaxPlayers` is 8 (`game/shared/protocol.h`), and arrays across
the code are sized by it, including `kPlayerColors` in
`game/shared/player_color.h`. Every snapshot sends each player's position
and velocity as three 32-bit floats each, and their view as two more, in full
every time. Each shipped map has 8 spawns, and `InputCommand` does not
acknowledge snapshots.

**Build.**

- **Measure first:** bytes per client per second with 8 bots on arena02.
  Record it in the milestone doc.
- **Quantize what interpolation uses.** Other players' positions and
  velocities become 16-bit fixed point in 1/256 steps (±128 m, ±128 m/s), and
  view angles 16 bits each. The recipient's own player stays exact:
  reconciliation restores from it, and rounding there would mispredict every
  tick.
- **Delta encoding.**
  - The input message carries the newest snapshot tick the client has
    received.
  - The server keeps each client's last 32 snapshots, and encodes only what
    changed since the one that client acknowledged.
  - With no usable baseline, it sends a full snapshot.
  - Players can enter and leave a snapshot between baselines (M69).
- **16 players.**
  - Raise `kMaxPlayers` and widen everything sized by it.
  - Add 8 colours that stay distinct under M73's colourblind option.
  - Give every shipped map 16 spawns in `tools/gen_arena.py`.
  - Make the scoreboard fit 16 rows.
- **Measure again** with 8 and with 16 bots, and report server tick time with
  15 bots. The target: 16 players cost no more bytes than 8 do today.

**Tests.**

- quantization round trips within tolerance, and the recipient's own player
  is exact
- delta encoding: a round trip against a baseline, the fallback when it is
  missing, a stale acknowledgement, and malformed deltas
- a 16-player Harness match: everyone spawns apart, and snapshots carry them
  all

**Split point.** Quantization and delta encoding at 8 players first; 16
players second.

---

## M88 — Graphics: ambient occlusion, soft shadows and fog

**Goal.** The arenas look grounded and read clearly, in the browser as well
as on the desktop.

**Today.** `engine/rendering/postfx.h` runs HDR, bloom, tonemapping and FXAA.
There is one shadow map, with no cascades, fitted to a ~40 m arena
(`engine/rendering/shadow_map.h`). The scene target's depth is a renderbuffer
(`engine/rendering/render_target.h`), so no later pass can read it.

**Build.**

- **Depth as a texture** for the scene target, on WebGL 2 as well.
- **Screen-space ambient occlusion** at half resolution, from depth, with a
  depth-aware blur. It darkens ambient light only.
- **Softer shadows:** filtered edges, and a shadow map fitted to each map's
  bounds, so M66's larger maps stay sharp.
- **Fog** by distance and height, set per map and tinted to its sky
  (`engine/rendering/sky.h`). If M105 has landed, put the fog settings in
  its per-map light block.
- **Quality presets** in M73's settings: each effect can be off, low or high,
  and phones (M76) start on low.
- Keep the headless `--screenshot` path working.

**Verify.** Before-and-after screenshots from the same spot on each map (with
`--fixed-yaw`), frame times on the web build at each preset, and the browser
smoke test.

**Split point.** The depth texture and ambient occlusion first; shadows, fog
and presets second.

---

## M89 — Sound you can read: occlusion, surfaces and on-screen cues

**Goal.** Players can tell where a sound came from and whether a wall is in
the way, and players who can't hear well can see it.

**Today.** `engine/audio/audio_engine.cpp` drives miniaudio's `ma_engine`,
which pans and attenuates positioned sounds. Nothing muffles a sound behind a
wall, and every floor sounds the same underfoot.

**Build.**

- **Occlusion.** Raycast from the listener to each positioned sound through
  the client's physics world. A blocked sound is low-passed and quieter,
  smoothed over a few frames, through miniaudio's node graph
  (`ma_lpf_node`). Refresh each sound's ray at about 10 Hz, not every frame.
- **Surfaces.** Tag map boxes with a material (concrete, metal, wood) in
  `tools/gen_arena.py`, carried in the GLB's node names or extras. Footsteps
  and landings play the sound for the surface underfoot; generate the new
  sounds with `tools/gen_sounds.py`. If M104 has landed, use its surface
  tags instead.
- **On-screen cues**, an accessibility setting (M73). Arcs at the screen edge
  point toward footsteps and gunfire, sized by loudness. They show only
  sounds the audio engine is actually playing, so they reveal nothing the
  sound doesn't.
- `game/shared/footsteps.h` stays the authority on what can be heard.

**Tests.**

- occlusion's pure parts: the blocked test and the smoothing
- surface lookup on a box map with tagged materials
- the cue list holds only sounds within hearing range

**Verify.** Screenshots with cues on, and a live run listening to bots behind
a wall.

---

## M90 — Jump pads and teleporters

**Goal.** Maps get vertical routes and shortcuts.

**Build.**

- **Markers** in M65's format: `jumppad_<n>`, with a `jumppad_<n>_target`
  node where the jump should land, and `teleport_<n>_in` with
  `teleport_<n>_out`.
- **Movement.** Pads and teleporters act inside `advance_player` in
  `game/shared/player_movement.cpp`, so prediction and the server agree.
  - Solve each pad's launch velocity from its target and gravity once, when
    the map loads.
  - A teleporter keeps your speed and turns you to the exit's facing.
  - A short teleport cooldown lives in the player's state, so it reaches the
    owning client in the snapshot and reconciliation restores it.
  - These are map features triggered by your own movement, so replays need
    nothing new.
- **Bots.** Add pads and teleporters to M58's nav grid as one-way links, so
  bots use them.
- Place two pads and one teleporter pair where they open a route (on arena03
  if M66 has landed), with a visible pad, particles and a sound.

**Tests.**

- the launch solve lands within 0.5 m of the target
- a teleport keeps speed and sets facing, and the cooldown stops a player
  bouncing between two teleporters
- reconciliation across a pad: a client replaying its inputs from a snapshot
  taken mid-flight ends where the server does
- a bot routes through a teleporter when that is shorter

---

## M91 — Co-op survival: hold out against waves of bots

**Goal.** Friends, or one player alone, fight side by side against waves of
bots that keep getting harder. It is fun with two people online, or none.

**Today.** Bots join with `add_bot` and come in four skills (`BotSkill` in
`game/shared/bot.h`). Search & Destroy already has money, prices and a buy
menu (`price` in `game/shared/search.h`, `ServerGame::purchase`), and a hold
rule for planting: Use held, not moving, not damaged (`Interaction` in the
same file).

**Build.**

- **The mode** (`--mode survival`). Humans are one team; every enemy is a bot
  on the other.
- **Waves.**
  - Wave *n* sends 4 + 2*n* enemies. Their skill climbs from Easy to Deadly.
    Every fifth wave adds a boss with heavy armour (and the rocket launcher,
    once M82 has landed).
  - Enemies beyond the free player slots join as earlier ones die.
  - Enemies spawn at least 15 m from every human and out of their sight.
  - A wave's makeup comes from a hash of its number (`game/shared/rng.h`).
- **Between waves**, a 20 s break. Money comes from kills, assists and
  finished waves, and is spent through the existing buy menu and prices.
- **Down, not dead.** A human at 0 health is downed for 15 s. A teammate
  holding Use beside them for 3 s revives them, under the same hold rule as
  planting. A player who bleeds out sits out until the next wave. The run
  ends when every human is down or out.
- **Score** is the wave reached. Once M81 has landed, a profile keeps its
  best, and M75's leaderboard can show the best runs.

**Tests.**

- wave makeup and the difficulty curve
- downed, revive, interrupted revive and bleed-out timings
- spawns stay out of sight and away from humans
- the run ends when the last human goes down
- a Harness run with bots on the human side reaches wave 3 on Normal

**Split point.** The mode, waves and spawning first; downs, revives, money
and the breaks second.

**Not this milestone.** Special enemy types, upgrades that persist between
runs.

---

## M92 — A map editor: build, test and share maps

**Goal.** Players build maps, play them straight away, and share them with
friends.

**Today.** Maps are generated: `tools/gen_arena.py` turns a list of boxes,
each with a name, material, centre, size and rotation, into a GLB, and the
server and client load the GLB. Tests build box maps in code
(`tests/game/boxes.h`). Every map must be enclosed, but that is a rule
written in AGENTS.md and the generator's docstring, not a check.

**Build.**

- **A box-map format**: JSON with the same five fields per box, M65's
  markers, and a header (name, author's display name, supported modes).
  - One loader in `game/shared` builds collision with
    `PhysicsWorld::add_static_box`, and the markers. The client builds its
    render meshes from the same boxes and materials.
  - `tools/gen_arena.py` can export its layouts in this format.
- **Validation**, pure and shared, so the client and server agree:
  - caps: at most 400 boxes, 200 × 200 m, and 64 KB
  - every marker the chosen modes need (M65's rules)
  - enclosure: flood-fill M58's nav grid from every spawn, and reject a map
    where a player could reach its edge
  - every spawn and objective reachable
- **The editor**, in the client. Place, move, resize and rotate boxes on a
  grid; pick materials; place markers; undo and redo. It uses the existing
  fly camera (`game/client/fly_camera.h`).
  - VALIDATE lists the problems and where they are.
  - PLAY starts a match against bots on the map (M78).
  - Maps save to a file on the desktop and to `localStorage` in the
    browser, and export as a share code: the compressed file, base64.
- **Online.** A private room's creator (M79) can send a custom map to the
  room. The server validates it again before anyone spawns, and passes it to
  every client. Public rooms never run custom maps.

**Tests.**

- the format round-trips, and malformed files are rejected
- each validation rule, including a map with one gap in its wall
- arena01 loaded from the exported JSON collides exactly as the GLB does,
  checked with a grid of raycasts
- the server rejects an oversized or invalid upload

**Split point.** The format, loader and validation first; the editor second;
sending maps to a room third.

---

## M93 — Replay theater: rewatch recent matches from anyone's view

**Goal.** Any recent match can be watched again in the browser, from any
player's eyes, with every shot, kill and capture exactly as it happened.

**Today.** A replay records each player's spawn and inputs
(`game/shared/replay.h`). Both re-simulators run only movement: `run_replay`
in `game/server/main.cpp` (behind `fps_server --replay`) and the client's
`ReplayPlayback` in `game/client/main.cpp` each step `advance_player` from
the inputs. Nobody fires, takes damage, dies or scores. The client has pause
and step, and a fly camera. Recording is one file per server run, with
`--record`.

**Build.**

- **Record what the server saw.** Record the match setup (map, mode, bots and
  their skill, the arsenal) and every event `ServerGame::handle_event`
  receives, with its tick. Playing it back feeds a fresh `ServerGame` the same
  events at the same ticks. The simulation is deterministic, so everything
  happens again: shots, kills, objectives, streaks and bot decisions.
  - This replaces the movement-only format. Bump `kReplayVersion`, and keep
    `fps_server --replay` as the determinism check, now over the whole game.
  - A replay records its protocol version. An old replay shows as
    unplayable; it never crashes the client.
- **Keep recent matches.** The server records every public match into a
  bounded directory (the last 20) and serves `/replays.json` and
  `/replays/<id>` through M75's GET hook, with a size cap and the same rate
  limit.
- **Watch in the client.** A RECENT MATCHES screen lists them. Playback runs
  the real `ServerGame` inside the client (linked since M78) over the
  loopback, so the client shows it exactly as a live match.
  - Follow any player in first or third person, or fly freely.
  - Speeds from 0.25× to 4×.
  - A timeline marked with kills and objectives. Seeking backwards
    re-simulates from the start as fast as the machine allows, behind a
    progress bar. Measure and report the time to seek to the end of a
    10-minute match.

**Tests.**

- retention keeps exactly the last 20 matches, and the listing is correct
- a Harness match recorded and replayed into a fresh `ServerGame` ends with
  the same kills, scores and positions
- an old or truncated replay is refused cleanly

**Split point.** Full-game recording and the determinism check first;
serving and the theater second.

---

## M94 — Watch live matches without joining

**Goal.** Anyone can watch a match in progress from the landing page, without
taking a player's slot.

**Today.** Every connection takes a player slot, and `ClientHello` carries
only a name. Watching exists only for players inside a Search & Destroy
match, who watch a teammate while dead or after joining mid-round
(`spectate_teammate` in `game/client/search_hud.h`).

**Build.**

- **Spectators.** A spectator flag in `ClientHello` (a protocol bump). A
  spectator takes no slot and never counts for teams, votes or balance. Allow
  up to 16 per room (M79).
- **A 30-second delay.** Spectators see everything, ignoring fog of war, but
  30 s late: the server buffers their snapshots and events. That stops a
  spectator calling out enemy positions to a friend in the match.
- **Chat.** Spectators chat among themselves. Players never see spectator
  chat, for the same reason.
- **Watching.** Follow any player in first or third person, fly freely, and
  see the scoreboard and kill feed. Number keys pick players.
- **Landing page.** A WATCH button beside each room in M75's status. A
  private room's link takes `?watch=CODE`, and its creator can turn
  spectators off.

**Tests.**

- spectators take no slot and are ignored by team balance and votes
- a spectator never receives a snapshot newer than 30 s before the live tick
- spectator chat never reaches a player
- the spectator cap

**Not this milestone.** Caster overlays, and recording from the spectator's
view.

---

## M95 — Catch aimbots and triggerbots

**Goal.** Cheaters who let software aim for them get noticed, with evidence
an admin can check.

**Today.** Server authority already blocks most cheating. Speed hacks gain
nothing, because the server takes exactly one input per tick
(`game/server/server_game.cpp`). M69 keeps hidden enemies out of
snapshots, which stops wallhacks. Aim is the open hole: a client can send
perfect view angles, and nothing checks them.

**Build.**

- **Aim statistics** per player, on the server, from inputs and M69's
  visibility:
  - snaps: view speed in the ticks before a hit, against the player's own
    normal
  - reaction: ticks from an enemy becoming visible to the crosshair reaching
    them
  - trigger timing: firing begins on the very tick the crosshair enters a
    hitbox, again and again
  - accuracy and headshot rate by distance, against what other players
    manage
  - recoil control that cancels M61's patterns too perfectly
- **A suspicion score** per player per match, with the evidence as tick
  ranges.
- **Report, don't punish.** Log it, list it with a `suspects` command in M80's
  console, and keep that match's replay (M93) for review. Ban nothing
  automatically: a false positive costs a real player.
- **Calibrate on bots.** Set every threshold so that no legitimate bot at any
  skill is ever flagged.

**Tests.**

- Normal, Hard and Deadly bots over many seeded matches are never flagged
- a bot with zero reaction time and zero aim error is flagged within two
  minutes
- a scripted triggerbot is flagged

**Split point.** The statistics, the score and the calibration on bots
first; the console command and keeping replays second.

**Not this milestone.** Anti-tamper on the client, and automatic bans.

---

## M96 — Competitive rules for private matches

**Goal.** Organised matches between teams can be played properly: everyone
ready, series of maps, overtime, and pauses.

**Today.** Search & Destroy swaps sides after round 6 (`start_round` in
`game/shared/search.h`). M67 adds warmup and a map vote. Nothing pauses a
match, and a match is never part of a series.

**Build.** These are settings for private rooms (M79), chosen by the room's
creator:

- **Ready-up.** In warmup, the match starts once every human has readied.
- **Series.** Best of 1, 3 or 5. Teams take turns banning maps from the
  rotation, then picking. The series score shows between maps.
- **Overtime.** A tied Search & Destroy match plays overtime in pairs of
  rounds, one on each side, until a team leads after a pair.
- **Pauses.** Each team has two 60-second pauses per map.
  - In Search & Destroy a pause starts at the end of the round; elsewhere at
    once.
  - While paused, nobody moves, timers hold, and inputs are ignored.
    Snapshots keep flowing.
  - The room's creator can unpause early. A player who drops mid-match
    pauses it automatically (reconnecting is M81).
  - A pause changes every player other than through their own commands:
    record it in the replay and bump `kReplayVersion` (AGENTS.md).

**Tests.**

- ready-up starts the match only when everyone has readied
- ban and pick order, and invalid picks are refused
- overtime ends only on a lead after a pair
- a pause advances no gameplay time, and its limits hold

---

## M97 — Skill rating and balanced teams

**Goal.** Teams are fair, and players can see how good they are getting.

**Today.** Nothing rates players. M81 gives each player a lasting profile.

**Build.**

- **A rating per profile**, from a team rating system such as Glicko-2 or a
  TrueSkill-style model, updated after each public match from its result,
  and from placement in free-for-all. Keep the maths in pure functions.
- **What counts.** Only public matches with at least 4 humans. Bots have no
  rating. Leaving early counts as a loss, unless the player reconnects in
  time (M81).
- **Balanced teams.** At the start of a match, and when Quick Play (M79)
  places players, split the humans to make the teams' ratings as even as
  possible. Brute force is fine at 16 players: there are 12,870 ways to
  split them. Bots fill the weaker side.
- **Ranks.** The rating itself stays hidden. After 10 rated matches a
  profile shows a tier, from Bronze to Diamond, on its profile and on the
  scoreboard. M75's leaderboard can sort by rating.

**Tests.**

- rating updates for a win, a loss and a draw, with uncertainty shrinking
  over matches
- the split is optimal on small cases, and fast at 16
- bots, leavers and the 4-human rule

---

## M98 — An installable web app that loads instantly

**Goal.** The browser version installs like an app, opens instantly on a
repeat visit, and plays offline against bots.

**Today.** The web build preloads all of `assets/` as a single bundle
(`--preload-file` in `game/CMakeLists.txt`). `web/vercel.json` serves the
`.wasm`, `.data` and `.js` files with `max-age=0, must-revalidate`, because
their names never change (`docs/deploy.md`). Every visit revalidates them,
and every deploy downloads everything again.

**Build.**

- **Installable.** A web app manifest, with icons from a generator script,
  so browsers offer to install it, and it opens full-screen.
- **A service worker** that caches the client under a build id fixed at
  build time (the wasm's hash will do).
  - It serves the cached build at once, and checks for a newer one in the
    background. When there is one, it shows "Update ready — reload".
  - The protocol-bump flow must still work: the client's "Reload for the
    updated client" button has to bypass the cache and fetch the new build.
- **Smaller downloads.** Split the assets into a core package and one per
  map, and fetch a map's package only when a match needs it.
- **Offline.** An installed app with no network can still play against bots
  (M78) and use the practice range.
- **Measure** first-visit bytes and time to the menu, and the repeat-visit
  time to the menu, before and after.

**Verify.** The browser smoke test, Chrome's installability check, and the
deploy job's check that the live site serves the new build.

---

## M99 — Breakable glass and crates

**Goal.** Cover that can be shot away, so fights change shape as a match goes
on.

**Today.** Map collision only grows: `PhysicsWorld` offers `add_static_mesh`
and `add_static_box`, and nothing removes a body
(`engine/physics/physics_world.h`).

**Build.**

- **Breakables** are map pieces marked in M65's format. Glass panes break from
  any bullet. Wooden crates have 100 health and also take blast damage.
- **The server** tracks each one's health. Broken ones travel in the snapshot
  as a bitset, at most 64 per map. They are restored at the start of each
  match, and each round in Search & Destroy.
- **Collision.** Add bodies the engine can remove and restore. The server and
  every client remove a breakable's collision when it breaks.
- **Prediction.** A client that moves through a pane as it breaks can
  mispredict for one round trip. Measure it at `--fake-latency 150` and
  report.
- **Replays.** Breaking changes how players move other than through their own
  commands. Record each break and restore with its tick, apply them in both
  re-simulators, and bump `kReplayVersion` (AGENTS.md). If M93 has landed,
  its full-game replays reproduce breaks with nothing extra.
- **Bots** treat intact breakables as walls, and re-plan when one breaks
  (M58's grid).
- **Effects.** Shards, splinters and a sound, from cosmetic randomness only,
  never the simulation's RNG.

**Tests.**

- break rules: glass on one hit, crate health, blast damage
- the bitset round-trips, and the cap holds
- collision goes when a piece breaks and returns on restore (raycasts)
- restore each round, and bots re-plan

**Split point.** Removable bodies and glass first; crates, bots and effects
second.

---

## M100 — Infected and One in the Chamber

**Goal.** Two party modes that work with a few players and some bots.

**Today.** A mode is a `MatchMode` value, named for `--mode` by
`match_mode_from_name` in `game/shared/objectives.cpp`.

**Build.**

- **Infected** (`--mode infected`).
  - One survivor, picked by a hash of the match's first tick, starts
    infected.
  - The infected carry only the knife, have 50 % more health and move 15 %
    faster. Speed changes movement, so the owning client predicts it and it
    reaches them in the snapshot.
  - A survivor who is killed joins the infected. Survivors win if any are
    alive after 3 minutes.
  - When one survivor is left, the infected see where they are every 10 s.
- **One in the Chamber** (`--mode oitc`).
  - Free-for-all with the pistol (M82) and the knife. The pistol holds a
    single bullet that kills in one hit, and each kill earns another.
  - Everyone has 3 lives, and the last player with lives left wins.
  - No pickups, and no streak rewards.
- **Bots** play both: infected bots hunt survivors along the nav grid, and
  survivor bots stay together.

**Tests.**

- infection spreads on a kill, survivors win at time, and the last survivor
  is revealed
- One in the Chamber: one-hit kills, a bullet per kill, lives and
  elimination, and the win
- a Harness match of each with 6 bots ends with a winner

---

## M101 — A first-run tutorial

**Goal.** A new player learns the controls and the movement in two minutes,
then goes straight into a match.

**Today.** OFFLINE PRACTICE is a target range (`Mode::Offline` in
`game/client/main.cpp`). Nothing teaches the slide or the mantle (M60),
grenades or planting.

**Build.**

- **When.** On first launch, the client offers the tutorial; a flag in
  settings (M73) remembers that it did. It is also in the menu.
- **Steps**, in the practice range, each with a prompt and a check that
  advances on the real action: look, move, sprint, jump, crouch, slide,
  mantle a ledge, shoot targets, reload, aim down sights, switch weapons,
  throw a frag, and hold E to plant at a marked spot.
  - Add whatever the steps need, such as a ledge or a plant spot, to the
    range through its generator.
- **The step machine** is a pure function of input and player state in
  `game_client_core` (M73), so it can be unit-tested.
- **Finish** by offering a match against easy bots (M78). The player can skip
  at any point. Prompts show controller and touch buttons when those are in
  use (M74, M76).

**Tests.**

- each step advances on its action and not on anything else
- skipping, and the first-run flag

**Verify.** A screenshot of each step, and the browser smoke test.

---

## M102 — Challenges and achievements

**Goal.** Players have something to aim for in every session, beyond the
next level.

**Today.** Profiles and levels arrive with M81; nothing else rewards play.

**Build.**

- **Challenges.** Three daily and three weekly, the same for everyone, drawn
  from a pool of about 30 (for example: 10 SMG kills, capture 2 flags, plant
  3 bombs, reach wave 10 in survival).
  - They rotate at 00:00 UTC, chosen by a hash of the date. Using the clock
    is fine here: AGENTS.md's determinism rule covers simulated code, and
    this isn't.
- **Achievements.** About 40 that are permanent, such as winning without
  dying, a triple kill, or a five-kill streak.
- **Counting.** The server counts progress from match events. Only public
  matches with at least 2 humans count, so nobody can farm bots; private
  rooms and local matches count nothing. Each one pays out once.
- **Rewards.** XP (M81) and cosmetic unlocks.
- **Client.** A screen of challenges with progress bars, a notice when one
  completes, and the list of achievements with the date each was earned.
- The pool, the achievements and their text live in one data file.

**Tests.**

- events advance the right challenges and achievements
- the rotation is stable for a given date
- the counting rules: bots, private rooms, the 2-human minimum
- a completion pays out only once

---

## M103 — Heatmaps and weapon balance reports

**Goal.** Balance changes rest on data from real matches instead of
guesses.

**Today.** The only record the server keeps is kills, deaths and matches per
name (`game/server/stats_store.h`).

**Build.**

- **An event log** per match, as JSON lines: every kill (both positions,
  weapon, distance, headshot, time from first hit to death), all damage,
  objective events, and a header (map, mode, humans and bots).
  - Identify players by profile hash (M81), never by name or address.
  - Mark bots, so reports can include or exclude them.
  - Bound it, to 30 days or a size cap, whichever is reached first.
- **`tools/balance_report.py`**, using only the standard library, as the
  `tools/gen_*.py` scripts do:
  - per weapon: share of kills, median engagement distance, time-to-kill
    distribution and headshot rate
  - per map: kill and death heatmaps as PNGs over a top-down drawing of its
    boxes
  - per mode: match length and the winning margin

**Tests.** The log's format, fields and bounds.

**Verify.** Run 30 minutes of bot matches, and attach the report and
heatmaps to the pull request.

---

## R — Split ServerGame and the client by mode (on demand)

Completed after M149. See the [implementation notes](milestones.md#r--split-servergame-and-the-client-by-mode-)
for the server hooks, client frame order and checks.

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

---

## M109 — Real players and guns, from a CC0 kit

**Goal.** Players and guns that look like they belong on the kit maps:
animated characters and modelled guns from free CC0 kits. Team colours still
read at a glance, and shots still land where the body is.

**Today.**

- **The player is a placeholder.** `tools/gen_character.py` builds a figure
  from 10 boxes (144 triangles) on a 12-joint rig, with nine linear clips:
  idle, run, both strafes, crouch idle and move, jump, land and death. It is
  blocky on purpose: M16 wanted skinning bugs to be easy to see.
- **The client is built around that figure.** The generator's docstring says
  a real character "only changes this asset". That stopped being true:
  - The client loads only the first skin's first primitive, and exits if any
    of the nine clip names is missing (`find_clip` in
    `engine/animation/skeleton.cpp`, called from `game/client/main.cpp`).
  - `kMaxJoints` is 32, and the joint matrices travel in a float texture
    (`engine/rendering/joint_texture.cpp`).
  - M72's ragdolls need exactly these 12 joints, with `hand_r` under
    `arm_r_lower` (`engine/animation/ragdoll_rig.cpp`). Any other rig falls
    back to the death clip without a word (`game/client/ragdolls.cpp`).
  - The whole body takes one tint, `u_tint`, over a white texture. There is
    no texture or mask path for characters.
  - Remote players turn by yaw only. Snapshots carry pitch, but nothing shows
    it. There is no sprint clip, a slide holds one crouch frame, and a mantle
    mixes jump with crouch.
- **The loader fails quietly on some rigs.** It ignores the sampler mode, so
  every clip plays linear. It drops cubic-spline channels and morph targets,
  and loses any transform on a non-joint parent of the rig.
- **Hits don't use the model.** Each player is one capsule: radius 0.4 m,
  1.8 m tall, 1.15 m crouched (`engine/physics/character_controller.h`).
  Head, body, arm and leg zones are fractions of it (`classify_hit_zone` in
  `game/shared/hitscan.h`), on purpose, and lag compensation stores only
  position and crouch.
- **The guns are boxes.** `tools/gen_weapons.py` builds eight guns from 5–20
  boxes each, in flat colours: rifle, SMG, shotgun, sniper, pistol, knife,
  LMG and launcher. Each has `muzzle` and `sight` nodes, and `check_family`
  enforces the family rules: the grip is the origin, the bore sits 0.105 m
  above it, and nothing stands above the sight line. The first-person view
  has no arms, and its recoil, bob and reload motion are procedural.
- **The kit pattern exists.** M106 keeps its kit under
  `tools/kits/kenney-building-kit/`, with the licence and a README.
  `tools/gen_kit_map.py` reads it with the standard library, but that reader
  takes static meshes only: no skins and no animation.

**Build.**

- **Pick one character kit and one gun kit.** Each must be CC0, with the
  licence in the download. Prefer a style that sits well with the map kit.
  - Characters must be rigged and animated, in glTF or GLB. Two candidates,
    both by Kay Lousberg:
    - [Kenney Character Assets](https://kenney.itch.io/kenney-character-assets):
      4 models and 17 animations, including crouch and shoot.
    - [KayKit Character Animations](https://kaylousberg.itch.io/kaykit-character-animations):
      glTF since version 1.2, with one- and two-handed shooting and climbing,
      for the KayKit characters.
  - Guns can be static meshes. OBJ is fine: a standard-library reader for it
    is short. Two candidates:
    - Quaternius's [Ultimate Gun Pack](https://quaternius.itch.io/50-lowpoly-guns):
      rifles, shotguns, snipers and pistols, in FBX, OBJ and Blend.
    - Kenney's [Blaster Kit](https://kenney-assets.itch.io/blaster-kit), for a
      science-fiction look.
  - Check that the free version has everything you need, and say in the PR
    why you chose each. If you can't download one, stop, and say which file
    to fetch and where to put it.
- **Keep the kits out of `assets/`,** as M106 does: under
  `tools/kits/<kit>/`, each with its licence and a README giving the source
  URL, version and checksum. Credit both in the README's credits section, and
  widen AGENTS.md's kit rule beyond maps.
- **Generators**, standard library only:
  - `tools/gen_kit_character.py` writes `assets/models/character.glb` from the
    kit: one rig, its skinned meshes, and clips under the names the client
    asks for. Bake out what the loader ignores, such as a transformed
    armature root or cubic and step keys. Fail the script if the rig needs
    more joints than the client allows.
  - Teach `tools/gen_weapons.py` to read the gun kit. Put each grip at the
    origin, keep the 0.105 m bore, place `muzzle` and `sight`, and keep
    `check_family` passing. If a kit optic stands above the sight line,
    change the rule for that gun and say why.
  - Make one model for each weapon in the arsenal. Where the kit has no match,
    such as the knife, keep the generated one.
  - Running a generator twice must give byte-identical files.
- **The client.**
  - Drop the one-primitive, nine-clip and 12-joint assumptions. Load every
    primitive of the skin, raise `kMaxJoints` if the rig needs it, and map
    ragdoll bodies to the new joints by name. Ragdolls must keep working, and
    a rig they can't use must log why.
  - Team colours come from a mask or a team texture, so faces and hands keep
    their colour. Colourblind and free-for-all colours keep working.
  - Show aim pitch on the upper body. Add a sprint clip if the kit has one.
    Keep the current fallbacks for clips the kit lacks, such as slide, mantle
    and reload, and list them in the PR.
  - Draw the kits' textures, if they use them: probably one small atlas, like
    the map kit's `colormap.png`.
- **Hits stay the same.** Keep the capsule and its zones. Scale the model so
  the head sits in the head zone, at 1.55 m or higher when standing, and the
  body fills the capsule.
- **Budget.** Keep characters and guns under 3 MB together, and say what they
  add to the web download.

**Tests.**

- Update `tests/animation/skeleton_tests.cpp` and
  `tests/physics/ragdoll_tests.cpp` for the new rig. Check that every clip the
  client uses exists, the joint count is within the limit, the rest pose
  stands on the floor, and every ragdoll body maps to a joint.
- `tests/assets/gltf_loader_tests.cpp` still checks every gun's weapon
  contract: `muzzle` on the bore, and `sight` on top.
- `tests/game/player_color_tests.cpp` still separates the team colours. It
  assumes a white albedo today, so make it check the masked colour.
- A new test checks that the standing model's head is inside the head zone,
  and its body inside the capsule.

**Verify.**

- screenshots with `--screenshot`, `--weapon`, `--aim` and `--fixed-pitch`:
  each gun from first person, from the hip and aimed, and players in each
  team colour, standing, crouched and running
- a live server with bots, watching ragdolls
- the web build's frame time and download size, and the browser smoke test

**Split point.** Characters first; guns second.

**Not this milestone.** Choosing skins or cosmetics, first-person arms if the
kit has none, attachments (M111), and hitboxes that follow the animation.

---

## M110 — A minimap

**Goal.** A minimap that is always on: the layout around you, your team,
pings and objectives. It shows an enemy only when you could already see
them, or while your team's UAV is up.

**Today.**

- **The only map on screen is the UAV radar.** `streak_ui::radar`
  (`game/client/streak_hud.h`) draws enemy dots on a blank circle with a
  36 m range, turning with the camera. It sits top-left, and appears only
  while you are alive and your team's UAV is up, and never in Gun Game.
- **Markers exist elsewhere.** Objectives (`draw_flags`, `draw_points`,
  `draw_tags` and `draw_hardpoint` in `game/client/match_hud.cpp`), bomb
  sites (`game/client/search_hud.h`), pings (`draw_ping_markers`) and the
  sound-cue ring (`game/client/sound_cues.h`). There is no compass.
- **The client receives more enemies than it should draw.** Fog of war
  (`should_replicate` in `game/shared/visibility.cpp`) sends an enemy you
  can see, one whose footsteps you can hear, and every enemy while your
  team's UAV is up, then keeps each for 30 ticks. The snapshot doesn't say
  which reason applied. Nameplates check a ray and smoke before they draw
  (`match_hud.cpp`). A minimap that drew every enemy it received would turn
  footsteps into a radar.
- **Teammates are always sent** in team modes.
- **Gunfire is already heard map-wide.** Every `FireEventMsg` reaches every
  human player with the shooter's position. The client plays it within 60 m
  and puts it on the sound-cue ring.
- **The client has the map but no plan of it.** `load_arena` keeps the
  glTF, the markers and the collision world. The nav grid is built only on
  the server and in offline matches. Kit maps stack storeys 4.2 m apart, but
  the client doesn't know which floor anyone is on. Top-down plans exist
  only as PNGs that `tools/gen_kit_map.py` writes for the docs.
- **Room on screen.** The phone layout (`game/client/touch.cpp`) puts its
  Menu, Scoreboard and Streak buttons top-left, where the radar is. The only
  HUD settings are the crosshair, colourblind colours and sound cues.

**Build.**

- **A plan of each map**, made when it loads, by a function the tests can
  call, with no GL in it (AGENTS.md says where such client code goes):
  - Rasterise the collision triangles from above: floors from triangles
    that face up, walls from steep ones.
  - Keep a few height bands, so a two-storey map shows the floor under your
    feet, not the roof above it.
  - Upload the result with `Texture2D::from_pixels`, which ImGui can draw.
- **Draw it** where it overlaps nothing: not the touch buttons, the kill
  feed or the objective strip, on desktop or phones. It replaces the UAV
  radar: while the UAV is up, the minimap shows its sweep and dots.
- **What it shows:**
  - you, and your teammates in team modes
  - objectives: flags, points, the hill, bomb sites, and the bomb or a flag
    carrier when the snapshot shows them
  - your team's pings
  - enemies only while your team's UAV is up, or while the nameplate test
    says you can see them
  - enemy gunfire within the 60 m you can hear it, as a brief mark, since
    the sound-cue ring already shows it
  - when you are dead or spectating, what the watched player's minimap
    shows
- **Settings:** on or off, size, zoom, and whether it turns with you or
  keeps north up.
- **No protocol change.** It draws only what the client already has.

**Tests.**

- The plan: a box map from `tests/game/boxes.h` puts walls where the boxes
  are, and a two-storey map shows the right floor for a player's height.
- The world-to-minimap transform, both turning and north-up.
- The enemy filter: an enemy who was sent but fails the visibility test,
  with no UAV up, is not drawn.
- `tests/client/touch_tests.cpp` still finds no overlaps with the minimap
  in place.

**Verify.** Screenshots on every map, including both floors of a two-storey
kit map, at desktop and phone sizes. A live server with bots: no enemy marks
behind walls, except during a UAV.

**Split point.** The plan, you and your team first; enemies, the UAV and
settings second.

**Not this milestone.** A full-screen map, waypoints, and anything the client
doesn't already know.

---

## M111 — Weapon attachments

**Goal.** Fit each gun in a class with attachments: an optic, a muzzle
device, a grip and a magazine. Each one gives something up for what it adds.

**Today.**

- **Stats are global, not per player.** One `Arsenal` holds a
  `WeaponConfig` for each weapon (`game/shared/weapon.h`): damage, fire
  rate, magazine, reload, range, spread, pellets, zone multipliers, falloff,
  aim-down-sights FOV, spread and time, switch time and sound. The server
  fires from it, and the client predicts with it. There is no move-speed
  stat.
- **Recoil and penetration are keyed by weapon name:** the `Kick` tables in
  `game/shared/weapon.cpp`, and the budgets in
  `game/shared/penetration.cpp`.
- **Classes (M83)** are `PlayerClass{primary, secondary, tactical, perk}`
  (`game/shared/player_class.h`). They travel as a fixed 4 bytes in
  `ClientHello` and `ClassChoice`, take effect at the next spawn, and are
  saved only in the client's settings, not the M81 profile. The owning
  client learns its loadout from the snapshot's inventory section.
- **Prediction switches itself off** when the server's magazine size
  differs from the client's config (the "Server magazine for slot" warning
  in `game/client/main.cpp`). An extended magazine would trip it.
- **Every shot is heard map-wide.** `FireEventMsg` goes reliably to every
  human player, with the shooter's position. The client plays it within
  60 m, and bots hear shots within 40 m (`kGunshotRange`).
- **Guns are built from named parts.** `tools/gen_weapons.py` names each
  one (`magazine`, `muzzle_brake`, `front_sight`, the sniper's `scope_*`),
  but the client keeps only the `muzzle` and `sight` markers. A gun whose
  ADS FOV scale is 0.5 or less shows the scope overlay and hides its model.
- **Replays** record each player's class (`game/shared/replay.h`).

**Build.**

- **Attachments are data,** in a new header in `game/shared`: four slots
  (optic, muzzle, grip, magazine), a short list for each, which weapons take
  which, and modifiers on existing stats. For example:
  - optics: a red dot (faster to aim), and 2× and 4× scopes (tighter FOV,
    slower to aim)
  - muzzle: a suppressor (see below, at some cost in range) and a
    compensator (less recoil, more hip-fire spread)
  - grip: less recoil, slower to aim
  - magazine: more rounds, slower reload

  Every gun's default stays as it is, so a class with no attachments plays
  exactly as today.
- **Stats per player.** Build each player's effective weapon from the
  arsenal and their attachments, in one function that the server and
  prediction both call. Give recoil a scale, instead of keying it by name
  alone. Teach the magazine check that an extended magazine is legal, so
  prediction stays on. Leave movement speed alone: it would need new
  predicted state.
- **Classes carry attachments.** Extend `PlayerClass` and its wire format,
  which bumps the protocol. The server checks every attachment against its
  weapon. Save classes where they are saved today, and record attachments
  wherever replays record the class (bump `kReplayVersion`).
- **Suppressors are quiet.** The server sends a suppressed shot's
  `FireEventMsg` only to players within a short range, say 25 m, and bots
  hear it only that close. Play a muffled sound. Keep it off the sound-cue
  ring and the minimap (M110) beyond that range. This changes who receives
  fire events, so test it as thoroughly as fog of war.
- **The class menu** (`game/client/class_ui.h`) shows the slots and each
  attachment's trade-offs as numbers.
- **On the gun.** Show attachments in first and third person, as parts from
  `tools/gen_weapons.py`, or from M109's gun kit if it has them. An optic
  moves the `sight` marker and sets the scope overlay.
- **Bots** choose from a few sensible builds.

**Tests.**

- The stat builder: each modifier, how they stack, and that the defaults
  leave every gun unchanged.
- The server refuses an attachment its weapon can't take.
- `tests/net/protocol_tests.cpp`: the new class format round-trips, and an
  unknown attachment, a wrong slot or a short message is rejected.
- Prediction: a client firing with an extended magazine and a grip matches
  the server shot for shot.
- A suppressed shot's fire event reaches a player 20 m away but not one
  50 m away, and bots react the same way.
- A replay with attachments still plays back identically.

**Verify.** Screenshots of each optic, aimed (`--weapon`, `--aim`). A live
server with bots, and its log of who received each fire event.

**Split point.** Data, stats, classes and the protocol first; suppressor
networking and the models second.

**Not this milestone.** Unlocking attachments with levels or challenges,
cosmetic attachments, and attachments that change movement speed.

---

## M112 — Doors, lifts and ladders

**Goal.** Maps that move: doors that players and bots open and close, lifts
that carry players between floors, and ladders. Your own movement on all
three is predicted, so it feels instant.

**Today.**

- **Nothing in a map moves.** The physics world holds static meshes and
  boxes (`engine/physics/physics_world.h`). The only moving bodies are
  client-side ragdolls. M99 added boxes that can be switched off
  (`add_static_box` returns a `StaticBoxId`, and `set_static_box_enabled`
  toggles it), for glass and crates.
- **The player can't ride anything.** The player is a Jolt
  `CharacterVirtual` (`engine/physics/character_controller.cpp`) that only
  queries static geometry, and nothing reads a ground velocity.
  `advance_player` (`game/shared/player_movement.cpp`) takes no tick, and
  prediction replays pending inputs against the current world.
- **M90 is the precedent for movement the map drives.** Jump pads and
  teleporters are static data solved when the map loads
  (`game/shared/traversal.h`). They are passed into `advance_player`, and
  replayed by `Prediction::reconcile` and by replays. They added no input
  and no replay field.
- **M99 is the precedent for map state that changes.** Breakables
  replicate as a bit mask in the snapshot. `ServerGame::sync_cover` switches
  their collision, updates the nav grid (`NavGrid::block_breakables`) and
  clears bot routes, and replays record each break. A pane breaking under
  150 ms of fake latency cost a 1.28 m correction.
- **Use is taken.** `Use` (E) plants, defuses and revives, and a bot can't
  move while it holds Use. Bits 14 and 15 of `Button` are free, but
  `kButtonMask` rejects them.
- **Fog of war, bot sight and sound occlusion** all use `world.raycast`, so
  a closed door built as solid static geometry blocks all three.
- **Navigation.** Links (`add_traversal_links` in `game/shared/nav.cpp`)
  replace ordinary steps on their footprint. M107 added layers, but left
  ladders out.
- **Static batching** bakes every drawn node into world-space chunks
  (`game/shared/map_chunks.h`), so moving parts need their own draw path.
- **The kit has doorways but no door leaves, and no ladders.**

**Build.**

- **Markers.** `door_N`, `ladder_N` and `lift_N` are empty nodes whose
  scale gives the box, as M99's `glass_N` are, and `lift_N_top` marks where
  a lift stops. `parse_map_markers` reads them, and `tools/gen_kit_map.py`
  can place them.
- **Doors.**
  - For collision a door is closed or open, nothing in between: a box that
    switches, as M99's do. The client swings the leaf for show.
  - A press of Use toggles the door you face within 2 m. Holding Use still
    plants, defuses and revives, and doors stay at least 4 m from bomb
    sites.
  - Door state goes in the snapshot. Each toggle updates collision, the nav
    grid and bot routes, as `sync_cover` does, and replays record it (bump
    `kReplayVersion`).
  - A closed door blocks sight and sound. Bullets go through as its surface
    allows: every penetrating gun goes through a 0.1 m wooden door, so make
    some doors metal.
  - Bots treat a closed door as passable at a cost, and press Use for one
    tick when it blocks them.
  - Measure the correction a toggled door causes under
    `--fake-latency 150`, as M99 did.
- **Ladders.**
  - Inside a ladder's box, facing it, forward climbs and back descends.
    Jump lets go, and at the top M60's mantle takes over.
  - Ladders are static data, like M90's pads, passed into `advance_player`,
    so prediction and replays need nothing new.
  - Bots get a nav link from the bottom layer to the top (M107). Don't let
    the link swallow the ground route past the ladder's foot.
- **Lifts.**
  - A platform moves between two stops on a fixed cycle, so its position
    depends on the server tick alone.
  - Put moving bodies in a layer the player's controller sees, and move a
    rider by the platform's movement each tick.
  - `advance_player` and prediction then need the tick each input runs on.
    The server runs one command per tick, so count pending inputs on from
    the last acknowledged one, and measure the correction when that guess
    is wrong.
  - Bots get a timed link: wait at the stop, ride, and step off.
- **Draw** doors and lifts outside the static batches.
- **Kit maps.** Put doors and a ladder on at least one kit map, and a lift
  where it fits. Door leaves and ladders can come from the full Building
  Kit download, with its licence, or be built from boxes in the kit's
  palette.

**Tests.**

- `tests/game/player_movement_tests.cpp`: climbing, letting go and
  mantling off a ladder; riding a lift both ways; a closed door blocks you
  and an open one doesn't.
- `tests/game/prediction_tests.cpp`: reconciling mid-climb and mid-ride, as
  the mantle and jump-pad tests do.
- Visibility: a closed door hides an enemy, and an open one doesn't.
- Nav: routes go up a ladder, through a door and onto a lift, and a route
  past a ladder's foot still walks.
- A replay with doors and lifts plays back identically.
- `tests/net/protocol_tests.cpp`: door state round-trips, and malformed
  state is rejected.

**Verify.** A live server with bots on the kit map that has them, and
screenshots of a door open and shut and a lift at each stop.

**Split point.** Doors first, then ladders. Lifts come last, in their own
pull request if needed.

**Not this milestone.** Doors that break or lock, lifts with call buttons,
and vehicles.

---

## M113 — Cascaded shadows and reflections

**Goal.** Shadows stay sharp near you on the biggest maps, and metal and
glossy surfaces reflect the sky and the sun.

**Today.**

- **One shadow map covers the whole map.** `eng::ShadowMap` is one depth
  texture, 2048² on High and 1024² on Low. Its header says "One map, no
  cascades" (`engine/rendering/shadow_map.h`). It is fitted once per map to
  every batch's bounds (`MapRenderer::load` in
  `game/client/map_renderer.cpp`), and never follows the camera. On
  arena04's 96 × 128 m floor that is about 6 cm a texel on High and 13 cm on
  Low.
- **M88 softened it.** `sun_visibility` (`game/client/shadow_filter.h`)
  takes 4 filtered taps on Low and 9 on High. M88 also added
  half-resolution ambient occlusion and fog.
- **Nothing reads metallic or roughness.** The lit shader, embedded in
  `game/client/main.cpp`, is Blinn-Phong with a fixed exponent, for the sun
  only. Lamps are diffuse, and ambient light is a flat `u_ambient` times
  ambient occlusion. The loader parses metallic and roughness, but every
  generator writes metallic 0, and "metal" exists only as an M104 surface
  tag.
- **The sky is a formula**, evaluated per pixel from `Sky::Params`. Its
  header says "No cubemap and no texture" (`engine/rendering/sky.h`).
- **The GL wrapper has no cubemaps, texture arrays, multiple render targets
  or uniform buffers,** and `Texture2D` is RGBA8 only. Half-float render
  targets exist, with an RGBA8 fallback. A new sampler type needs a
  precision line in `engine/rendering/gl.h`: a missing one broke every web
  client in M13.
- **Cost.** On SwiftShader a frame takes 20.5, 31.1 and 36.1 ms with
  shadows Off, Low and High (M88), and arena04 draws 109 calls.

**Build.**

- **Cascades.**
  - Three or four cascades, fitted to the camera's view every frame. Split
    them by a blend of linear and logarithmic distance, and snap them to
    texels so shadows don't shimmer as you turn.
  - Keep them as tiles of one depth atlas. The shader then keeps its one
    `sampler2DShadow`, and needs no texture array.
  - Cull each cascade's draws with M105's `in_view`. If the cost needs it,
    redraw the farthest cascade less often.
  - Blend across cascade edges, and keep M88's soft filter.
  - High uses four cascades and Low uses two. Phones keep Low.
- **Reflections.**
  - A specular term that uses metallic and roughness (GGX), for the sun and
    lamps.
  - Light from the sky. When a map loads, bake its `Sky::Params` into a
    small environment texture, one level per roughness step, and into
    spherical harmonics for diffuse light in place of the flat ambient. A
    2-D layout (octahedral or equirectangular) avoids new cubemap code.
  - Keep ambient occlusion, and darken reflections where it does, so
    interiors don't reflect a bright sky.
  - Give the kit maps metal to show it: set metallic and roughness for
    metal pieces (pipes, plating) in `tools/gen_kit_map.py`, and regenerate.
- **Keep WebGL 2 working,** and every map's light block (M105).

**Tests.**

- Cascade splits, and texel snapping: a cascade doesn't move while the
  camera turns in place.
- The sky bake: a constant sky gives constant harmonics and a flat
  environment.
- `tests/rendering/light_tests.cpp` gains a fit test per cascade.

**Verify.** Before-and-after screenshots on arena04 and the largest kit
map, at the same `--fixed-yaw` and `--quality`, as M88 did. Frame times on
SwiftShader, and the browser smoke test.

**Split point.** Cascades first; reflections second.

**Not this milestone.** Probes that capture the map itself, screen-space
reflections, and baked lighting.

---

## M114 — Music and an announcer

**Goal.** Music in the menus and at the big moments of a match, and an
announcer who calls out objectives, rounds and the result. Each has its own
volume.

**Today.**

- **Audio plays one-shots only.** `engine/audio` wraps miniaudio's
  `ma_engine`. Every file is decoded whole when it loads and kept for the
  session. `play` and `play_at` return no handle, so nothing can loop, fade
  or stop a sound.
- **There are no buses.** Master volume is the engine's, effects volume is
  multiplied into each sound in `game/client/main.cpp`, and voice volume is
  set per stream.
- **Formats:** WAV, MP3 and FLAC. There is no Ogg decoder.
- **M77's `VoiceStream`** is a custom data source over a ring buffer: a
  pattern for streamed music.
- **No limiter.** M89 found the mix already peaks above full scale when
  shots overlap.
- **All sound is generated.** `tools/gen_sounds.py` synthesises 44.1 kHz
  mono WAVs with the standard library, about 0.5 MB of them. AGENTS.md
  forbids hand-edited `.wav` files.
- **The web build** preloads all of `assets/`, and keeps sound paused until
  the first click.
- **Settings** have Master, Effects and Voice sliders, on a General tab
  that is already full (`game/client/menu.cpp`).
- **The client already knows when things happen:**
  - match phases (`MatchStateMsg`, with a phase-change hook in `main.cpp`)
    and the winner (`MatchSummaryMsg`)
  - flags, points, hills, kills confirmed and Gun Game promotions
    (`ObjectiveEventMsg`), which today only become kill-feed text
  - rounds and the bomb, but only as `RoundView` in the snapshot
  - Survival waves (`SurvivalView`), kills (`PlayerDiedMsg`) and streaks
  - nothing for time warnings, multi-kills or the last player alive; these
    would be worked out on the client

**Build.**

- **The audio engine.**
  - Handles for sounds that loop, fade and stop. Stream music instead of
    decoding it whole.
  - Music and Announcer volume groups beside Effects and Voice. Duck the
    music under the announcer and voice chat.
  - A limiter on the final mix.
  - If the files you choose are Ogg, add `stb_vorbis` (public domain), which
    miniaudio uses to decode Ogg.
- **Music.** A menu loop, and short stingers for the match start, the last
  minute, round wins and losses, and the result.
  - Either generate it with a new `tools/gen_music.py`, standard library
    only, like `gen_sounds.py`, or take CC0 tracks. Keep a pack under
    `tools/kits/<pack>/` with its licence, as M106 does, and copy the files
    into `assets/` with a script.
  - Juhani Junkala's CC0 music on OpenGameArt is one source, such as
    [JRPG Pack 5: Action](https://opengameart.org/content/jrpg-pack-5-action).
    Check that the style suits a shooter.
- **The announcer.**
  - Lines from Kenney's CC0
    [Voiceover Pack](https://kenney.nl/assets/voiceover-pack) or
    [Voiceover Pack: Fighter](https://kenney.nl/assets/voiceover-pack-fighter),
    which ship as Ogg files.
  - A table from events to lines, with lines for your team and the enemy's:
    the match start, round start, round won and lost, bomb planted and
    defused, flag taken, dropped, returned and captured, point captured, hill
    moved, last minute, victory and defeat. An event with no fitting line
    stays silent; list those in the PR.
  - One line at a time, by priority, with a cooldown, so a busy moment
    doesn't stack them.
  - Work out the events the client doesn't receive, such as round and bomb
    changes from `RoundView` and time warnings from the clock, in a pure
    function the tests can call.
  - Show each line as a caption too, since the on-screen sound cues skip
    sounds that have no position.
- **Settings.** Music and Announcer sliders on a new Audio tab. Move
  Master, Effects and Voice there too, and save them like the rest.
- **Budget.** Music and voice together add at most 3 MB to the web download.
  Say what they add.

**Tests.**

- The event table, the priority queue and the cooldown.
- Events worked out from `RoundView` and the clock.
- `tests/client/settings_tests.cpp`: the new volumes save and load.
- If the music is generated, running the generator twice gives identical
  files.

**Verify.** Play a match against bots in each mode, native and in the
browser, and list which lines fired. Headless Chrome has no audio device,
so the smoke test can't check this.

**Split point.** The audio engine and music first; the announcer second.

**Not this milestone.** Voice lines for players' own callouts, music that
follows the action, and translated lines.

---

## M115 — Dust II layout for Search & Destroy

**Goal.** Play Search & Destroy on the Dust II layout supplied by the
maintainer. Use the project's CC0 kit for the desert town and the existing
server rules for planting, defusing and swapping sides.

**Input.** Start from the supplied top-down plan or map file. Record its
version, orientation and scale in `docs/maps.md` so the generated plan can
be compared with the same reference.

**Today.**

- **Drydock is the kit map built for Search & Destroy** (76 × 60 m, two
  storeys). `tests/game/nav_tests.cpp` checks that "every Drydock defender
  can beat the fastest attacker to either bomb site".
- **`tools/gen_kit_map.py` describes a map as text:** one character per
  4 m cell, one block per storey, storeys 4.2 m apart, and a legend of
  rooms, walls, stairs and props. Each map is a `MAPS` entry with its
  storeys, signs, spawns, markers, light and tints. A map's `tints` override
  each kit piece's colour, so the same pieces can become sandstone.
- **The generator assumes the maps it already makes.** It adds an
  industrial skyline, puts lane markers at z = 0 and ±20 m, makes signs for
  A, B and C only, can't rotate markers, places a hill at the origin, and
  expects the teams at the west and east ends.
- **The kit has walls, doorways, windows, flat roofs, stairs, columns and
  pipes.** It has no arches, crates, door leaves or ladders.
- **Maps are registered in several places:**
  - `kArenas`, and the enclosure and two-storey lists, in
    `tests/game/nav_tests.cpp`
  - per-map cases in `tests/game/map_markers_tests.cpp`
  - `play_objective_arena` cases in `tests/server/server_game_tests.cpp`,
    where Search & Destroy needs the flags and sites at least 30 m apart
  - `docs/maps.md`

  The client lists every `assets/maps/*.glb` except the showcase map.

**Build.**

- Keep two approaches to each site, cover for plants and retakes, and a
  sightline longer than 40 m on Long A. Fit the map within 70–90 m across.
- **Layout.** Match the supplied plan's spawn areas, bomb sites, connected
  routes, elevation changes, cover and sightlines. Use one scale throughout.
  Document any adjustments needed for player clearance or movement speed.
- **The look.** Sandstone and plaster through the map's `tints`, flat
  roofs, awnings, crates and market stalls. A warm, low sun, a pale sky and
  a little haze, through the map's light block (M105) and fog (M88).
  Replace the industrial skyline with a backdrop that fits.
- **Playability.** Place 16 distinct starts across the two spawn areas.
  Check both teams after the Search side swap, plus team deathmatch and
  free-for-all. Use M107 for overlapping floors and M112 for moving doors
  if available. Keep the map fully enclosed.
- **Generalise the generator** as far as the map needs: a backdrop per map,
  signs for two sites, rotated markers, and spawns at any ends.
  Regenerating the other kit maps must leave them byte-identical.
- **New pieces.** If you need crates or arches, take them from a CC0 kit in
  the same style, with its licence and README under `tools/kits/`, as
  AGENTS.md requires.
- **Size.** Under 4 MB, which the generator enforces. Say what the map adds
  to the web download.
- **The rotation.** Suggest one in the PR, and the maintainer sets it.

**Tests.** The same as M108's Search & Destroy map:

- Add it to `kArenas` and the enclosure list.
- Add marker cases to `map_markers_tests.cpp`, and a Search & Destroy case
  to `play_objective_arena`.
- Generalise the Drydock race test, so every defender beats the fastest
  attacker to either site on this map too. Give the times in the PR.

**Verify.** Compare the generated plan PNG with the supplied layout. Check
both spawn areas, routes, floor connections and site positions. Include
screenshots from each spawn and site, a live server with bots
(`--map maps/<name>.glb --mode search --bots 6`), frame time on the web
build, and the browser smoke test. Add the map to `docs/maps.md`, with its
plan and views.

**Split point.** The layout, markers and timing tests first; the dressing,
light and new pieces second.

**Not this milestone.** Desert versions of other maps, weather, and night
lighting.

---

## M118 — Updates that don't end matches

**Goal.** A merge to main no longer cuts a match short. The server warns
players that an update is coming, finishes the match it is playing, saves
everything and restarts between matches, and players come back without
pressing anything.

**Today.**

- **The deploy replaces the server mid-match.** `deploy/fps-autodeploy.timer`
  fires every 10 minutes and runs `tools/server_autodeploy.sh`. When
  `origin/main` has moved, the script fast-forwards and runs
  `docker compose ... up -d --build --wait`, and Compose recreates the
  container. The script never looks at players, the match phase or
  `/status.json`.
- **The server has no signal handler.** No `signal` or `sigaction` call
  exists in `engine/` or `game/`. In the container the server is PID 1
  (`ENTRYPOINT` in `deploy/Dockerfile`), and a PID 1 without a handler
  ignores SIGTERM, so `docker stop` waits out its 10 seconds and kills it.
  `deploy/compose.yaml` sets no `stop_grace_period`.
- **Nothing is saved on the way down.** The cleanup at the end of `main` in
  `game/server/main.cpp` saves stats, flushes aim reviews and balance logs
  and writes replays, but it runs only when `--run-seconds` ends the loop.
- **Players see a plain disconnect.** During a match the menu says
  "Disconnected. Choose Quick Play within 60s to rejoin." The client
  retries by itself only after a version-mismatch reject, under a "Server
  updating" footer (`game/client/menu.cpp`). The 60-second rejoin hold
  lives in memory (`held_` in `game/server/server_game.h`), so a restart
  loses it.
- **There is no warning,** except typing `say` in the server console.
- **The server already reports its state.** `GET /status.json`
  (`game/server/status.cpp`) gives the map, mode, `phase` ("warmup",
  "playing" or "ended"), `seconds_remaining`, players and public rooms. A
  match lasts 300 seconds and the Ended phase 20 (`server_game.h`). A
  private series can run to five maps.
- **The protocol guard is separate and stays.** The script won't deploy a
  server ahead of the published client (the `client-live` tag,
  `tools/ws_smoke.py`, and the CI job "Can the live server talk to this
  client?").

**Build.**

- **A drain.** SIGTERM, SIGINT and a new console command, `drain`, put the
  server into a draining state:
  - Rooms in warmup, between matches or empty close at once. A room that is
    playing finishes its match, and a series finishes the map it is on.
  - No new match or room starts. Quick Play during a drain gets a clear
    reject: the server is updating.
  - The drain has a deadline, about 10 minutes, after which the server ends
    every match and exits anyway. A second signal skips the wait.
  - Then the server saves stats, flushes reviews, balance logs and replays,
    and exits with status 0.
- **Players are told.** When the drain starts, every player sees that an
  update will follow this match, and the warning repeats near the end. The
  existing system chat notice needs no protocol change. A new message for a
  HUD banner is fine too, but it bumps the protocol, and the deploy then
  holds as described in `docs/deploy.md`.
- **The deploy waits for the drain.** `tools/server_autodeploy.sh` builds the
  new image first, stops the old server (which drains), then starts the new
  one. Give the container a stop grace period that covers the deadline, and
  the systemd unit a matching `TimeoutStopSec`.
- **Players come back by themselves.** After a drain, the client retries
  with the backoff it already uses after a version mismatch, then rejoins
  Quick Play. A private room closes with a message that says why, since
  rooms live in memory.
- **Deploy files.** This milestone changes deploy files, which AGENTS.md
  otherwise leaves alone. Change only how the server stops and when the
  script restarts it. Never touch the protocol guard. List every deploy
  change in the PR so the maintainer can check it before merging.

**Tests.**

- Through the `Harness`: a drain closes an idle room at once, lets a live
  match finish, refuses new matches, and exits by the deadline with stats
  saved.
- `tests/deploy/autodeploy_test.sh` covers the new order: build, stop,
  start.
- The client's reconnect decision as a pure function: which notice, when to
  retry, when to give up.

**Verify.** Run a server with bots and send SIGTERM mid-match: the log shows
the match finishing, stats written and exit status 0. Run the Docker image
and time `docker stop`. A browser client stays in its match until it ends,
then reconnects to the restarted server.

**Split point.** The drain and the signal handling first; the deploy script
and the client's reconnect second.

**Not this milestone.** Handing a live match to a new process without a
break, keeping private rooms across restarts, and running two servers side
by side.

---

## M119 — Custom games with house rules

**Goal.** The host of a private room changes the rules: time and score
limits, gravity, speed and jump height, health and damage, which weapons are
allowed, and headshots only, with a few presets. Movement stays predicted
under every rule.

**Today.**

- **Hosts choose little.** `RoomSettingsMsg` (`game/shared/protocol.h`)
  carries the map, mode, bots, bot skill, spectators, ready-up, best-of,
  overtime and pauses. Its reader insists the message ends where expected,
  so a new field bumps the protocol. The host menu has Setup and Rules tabs
  (`game/client/menu.cpp`).
- **Bot difficulty is already a setting.** `BotSkill` (`game/shared/bot.h`)
  has Easy, Normal, Hard and Deadly, chosen per private room, offline, and
  for public rooms by `--bot-skill`.
- **Limits are constants:** the 300-second clock
  (`game/server/server_game.h`), CTF 3 and Domination 200
  (`game/shared/objectives.cpp`), Kill Confirmed 30 and Hardpoint 150
  (`game/shared/objectives.h`), and Search and Duel 7 (`game/shared/search.h`,
  `game/shared/duel.h`). Team Deathmatch and Free for All end only on time.
- **Movement is compiled in.** `inline constexpr MoveConfig kMove{}`
  (`game/shared/player_movement.h`) sets run speed 6, gravity 20, jump 7
  and sprint ×1.55. `advance_player` takes a config, but every caller passes
  `kMove`, and traversal, visibility and bots read `kMove` directly. The
  only rule that changes movement per mode is Infected's ×1.15, which the
  client reads from a snapshot flag.
- **Health and damage are fixed.** Players have 100 health and armour
  absorbs part of each hit (`game/shared/health.h`). Damage comes from
  per-weapon `.cfg` files that server and client each load.
- **The client is never told the rules.** `MatchStateMsg` and the snapshot
  carry none. Replays (version 9) store the map, mode, arsenal and bot
  settings, but not movement. Private rooms keep no replays or stats.
- **Settings rebuild the game.** `replace_game` (`game/server/room_router.cpp`)
  builds a new `ServerGame` when the host changes settings, and refuses
  while a match is playing.

**Build.**

- **House rules are data:** a struct in `game/shared` with the time limit, a
  score limit per mode, scales for gravity, run speed and jump height
  (within bounds), scales for health and damage, headshots only, the allowed
  weapons (or one weapon for everyone), grenades and killstreaks on or off,
  and a hardcore switch that hides most of the HUD. The defaults reproduce
  today's game exactly.
- **Carried and checked.** Add the rules to `RoomSettingsMsg` (a protocol
  bump). The server checks every field's range and refuses changes while a
  match is playing, as it does now.
- **Movement stays predicted.** Build each match's `MoveConfig` from its
  rules and pass it everywhere `kMove` is read today: the server, prediction,
  traversal and bots. Send the rules to every player, spectator and late
  joiner before the match starts. A client that predicts with the wrong
  config mispredicts every tick, so test that it can't.
- **Replays record the rules,** so bump `kReplayVersion`.
- **Presets** in the host menu, such as low gravity, hardcore, snipers only
  and one shot, one kill, plus custom.
- **Offline matches** (`game/client/local_match.cpp`) offer the same rules.
- **Public rooms keep the default rules.** Ratings and challenges never count
  a house-rules match; private rooms have no stats store already.

**Tests.**

- The rules' validation, and defaults equal to today's constants.
- `tests/net/protocol_tests.cpp`: settings with rules round-trip, and
  out-of-range values are rejected.
- `tests/game/prediction_tests.cpp`: prediction matches the server under low
  gravity and 1.5× speed.
- Through the `Harness`: limits end the match, headshots only ignores body
  hits, and a weapon rule refuses other classes.
- A replay with house rules plays back identically.

**Verify.** A private room with low gravity and two clients, one at
`--fake-latency 150`: no more corrections than with the default rules.
Screenshots of the host menu.

**Split point.** Limits, damage and weapon rules, which only the server
needs, first; movement rules, which touch prediction and replays, second.

**Not this milestone.** House rules in public rooms, scripted modes, and
saving or sharing presets between players.

---

## M120 — Weapon skins, emblems and sprays

**Goal.** Players earn weapon skins, an emblem shown beside their name, and
sprays to paint on walls, then choose which to show. All three are earned by
playing, and none changes how the game plays.

**Today.**

- **The only cosmetic is a title.** M102's achievements raise a title from
  "SCOUT" to "LEGEND" at 1, 5, 15 and 30 achievements
  (`game/shared/challenges.h`, `game/client/challenge_feed.cpp`). The highest
  applies automatically; there is no picker.
- **The server decides progress.** `counts_for_challenges`
  (`game/server/server_challenges.cpp`) needs a public room, a live match, a
  profile and at least two humans. The catalogue is compiled in
  (`game/shared/challenge_catalog.inc`), and its indices are saved in
  profiles and sent on the wire.
- **Profiles** are `PlayerRecord` rows (`game/server/stats_store.h`) in a
  binary file, version 5, keyed by a hash of the client's secret. A level is
  1 + XP / 1000, capped at 50 (`game/shared/profile.h`), and name cards take
  their colours per level from `assets/name_cards.txt`.
- **Other players see your title** through `ProfileProgressMsg`, sent on join
  and on awards. Snapshots carry no cosmetics, and `ClientHello` carries no
  cosmetic choice.
- **Guns are flat colours.** `tools/gen_weapons.py` builds eight guns from
  boxes with one six-material palette. The client draws each material's
  colour as `u_tint` over a white texture: no textures and no per-weapon
  override. M109 replaces the guns with kit models.
- **Decals exist but aren't sent.** `DecalPool`
  (`engine/rendering/decal_pool.h`) holds up to 256 decals that fade after
  30 seconds, drawn from a 2 × 2 atlas (`assets/textures/decals.png`). Each
  client stamps its own from shot rays (`game/client/impact_decals.cpp`).
- **Names appear** on the scoreboard and kill feed
  (`game/client/match_panels.cpp`) and on nameplates
  (`game/client/match_hud.cpp`).

**Build.**

- **A catalogue** in `game/shared`: skins, emblems and sprays, each unlocked
  by a level, an achievement or a challenge. Generate the art with a
  `tools/gen_*.py` script, as AGENTS.md requires.
  - A skin recolours a gun's palette, in first and third person. Keep the
    palette rules `tools/gen_weapons.py` checks, and make skins work on
    M109's guns if that milestone has landed.
  - Emblems are small icons; sprays are images for a new decal atlas.
- **Owned and equipped on the server.** Store both in `PlayerRecord`, bump
  the stats file's version and read version 5 files. The server checks
  ownership whenever a player equips something.
- **A Cosmetics screen** to preview and equip, beside the class menu.
- **Everyone sees them.** Send each player's equipped cosmetics with their
  profile, which bumps the protocol. Draw the emblem on name cards, the
  scoreboard and the kill feed.
- **Sprays** are a message, not a `Button` bit. The server checks a cooldown
  and casts a ray against the world, then sends the spray to players nearby.
  Clients stamp it with the decal system. A spray never blocks sight,
  shots or sound.
- **Readability.** Skins never change team colours, and the colourblind
  palette still applies.

**Tests.**

- Unlock rules as a pure function, and the server refusing something not
  owned.
- Reading a version 5 stats file.
- `tests/net/protocol_tests.cpp`: the new messages round-trip, and malformed
  ones are rejected.
- Through the `Harness`: the spray cooldown, and a spray aimed at the sky is
  refused.

**Verify.** Screenshots of a skinned gun in first and third person
(`--weapon`), an emblem on the scoreboard and kill feed, and a spray on a
wall. A live server with two clients.

**Split point.** Skins and emblems first; sprays second.

**Not this milestone.** Buying anything, uploading your own images, trading,
and character skins (M109 brings the models).

---

## M121 — Reports and remote admin

**Goal.** Players report cheating or abuse from the scoreboard, with
evidence kept for them, and trusted admins deal with reports from inside the
game, without a shell on the server.

**Today.**

- **Moderation needs the server's console.** It reads stdin
  (`game/server/moderation.cpp`), reached with `docker attach fps-server`,
  and offers `status`, `suspects`, `kick`, `mute`, `ban <id> [minutes]`,
  `unban <address>`, `say`, `map` and `bots`, each logged as `[console]`.
  The HTTP endpoints are read-only (`/status.json`, `/leaderboard.json`,
  `/ratings.json`, `/replays.json`).
- **Bans** are keyed by IP address with profile hashes attached, and saved in
  `fps_bans.txt` on the stats volume. `unban` takes an address only.
  Players' `/votekick` bans an address and profile for 10 minutes.
- **A kicked player gets no reason;** the connection just closes.
- **Mutes:** an admin mute lasts for the connection and isn't saved. A
  player's own mute hides chat and stops voice locally.
- **Chat** exists, with a 120-byte limit, a cooldown and a word filter from
  `assets/moderation.txt`.
- **No reports exist.** M80's notes say there is "No remote administration,
  player reports, chat archive or cheat detection."
- **Evidence already kept:** M95's aim reviews (a replay and evidence for
  each flagged match, under the replay directory's `reviews/`), public
  replays, and log lines for joins, kills, chat and votes, which Docker
  rotates (3 files of 10 MB).
- **Identity** is a profile: the server keys it by a hash of the 16-byte
  secret each client sends in `ClientHello`.

**Build.**

- **Reporting.** From the scoreboard, pick a player and a reason: cheating,
  abuse, offensive name or other. A new message carries it (a protocol bump).
  The server limits how often each player can report, and saves each report
  with the room, map, time, both profiles, the reported player's recent
  chat, and a pointer to the match's replay. Reports go in a capped file on
  the stats volume, next to the bans.
- **Admins** are a list of profile hashes in a file on the server, changed
  from the console (`admin add <id>`, `admin remove <id>`). The server alone
  decides who is an admin.
- **An admin panel** in the game, for admins only: players online, open
  reports with their evidence, and actions (warn, kick with a reason, mute,
  ban for a time, unban, change the map). Each action is a message that the
  server checks against the list, rate-limits and logs.
- **Kicked and banned players see why,** through a reason code the client
  shows in its own words.
- **Bans by profile.** Ban and unban by profile as well as by address, and
  keep reading the old bans file.
- **The console** gains `reports` and `admin`.
- **Note the gap.** Until M123, the desktop client's traffic, admin actions
  included, is unencrypted.

**Tests.**

- Through the `Harness`: report rate limits and the storage cap, admin
  actions refused from other players and accepted from admins, and a ban by
  profile that holds after the server reloads its files.
- `tests/net/protocol_tests.cpp`: the new messages round-trip, and malformed
  ones are rejected.

**Verify.** A live server with three clients: one reports another, and an
admin reviews the report and bans the player, who sees the reason. Restart
the server and check the ban still holds.

**Split point.** Reports and the console's `reports` command first; admins
and the panel second.

**Not this milestone.** Automatic cheat detection or bans, a web dashboard,
appeals, and sharing bans between servers.

---

## M122 — Share maps with everyone

**Goal.** Players publish maps made in the editor to a library on the
server. Anyone can browse it, play a map with friends or bots, and vote on
it, and the best maps can be featured in public rooms.

**Today.**

- **Editor maps are small JSON files.** The M92 format has a name, author,
  modes, boxes and markers, up to 65,536 bytes, 400 boxes and 128 markers
  (`game/shared/box_map.h`). `validate_box_map`
  (`game/shared/box_geometry.cpp`) checks materials, the markers each mode
  needs, and that the map is enclosed and every route reachable.
- **Maps live only on the player's device,** in eight slots: localStorage in
  the browser, `fps_map_N.json` on the desktop (`game/client/map_editor.cpp`).
  Share codes are compressed text to copy and paste (`game/shared/map_share.h`).
- **Playing a custom map** works offline against bots, or in a private room:
  the owner uploads it before the match in 8,192-byte chunks, the server
  checks it, keeps it in memory and sends it to everyone in the room. Public
  rooms refuse with "custom maps require a private room"
  (`game/server/room_router.cpp`).
- **M92 left this out on purpose:** "No public uploads, external textures or
  arbitrary meshes." Map names and authors aren't run through the word
  filter.
- **The server's own maps** come from `assets/` (`--map`, `--maps`), and
  `deploy/compose.yaml` notes that adding a new map is a client change.
- **No moderation exists for maps.** M121 adds reports and admins.

**Build.**

- **Publishing.** From the editor, publish a slot. The upload reuses the
  existing chunked transfer. The server validates the map, runs its name and
  author through the word filter, and stores it under its hash on the stats
  volume. Cap the library's size and each profile's number of maps.
- **Browsing.** A library screen lists published maps by newest and by
  votes, with the author, modes, play count and a top-down preview drawn from
  the boxes.
- **Playing.** Start a private room or an offline match on any published map.
  It downloads through the same chunked transfer, and the client validates
  it again, as it does today.
- **Votes.** After a match on a shared map, players can vote it up, once per
  profile.
- **Moderation.** Report a map (M121). Admins can remove a map, which
  removes it for everyone.
- **Featured maps.** Admins can feature a map. Featured maps may join the
  public rotation and the end-of-match map vote, the one case where a public
  room runs a custom map.
- **The browser needs nothing new.** Shared maps arrive over the game
  connection, not as files, so the service worker's rules stay as they are.

**Tests.**

- The library's caps, the per-profile limit, and refusing a broken,
  oversized or badly named map.
- Through the `Harness`: publish, list, download and play, one vote per
  profile, and an admin removal.
- `tests/net/protocol_tests.cpp` for any new messages.

**Verify.** Two clients on a live server: one publishes a map, the other
finds it, plays it with bots and votes. An admin features it and it appears
in the public map vote.

**Split point.** Publishing, browsing and playing first; votes, removal and
featured maps second.

**Not this milestone.** Meshes or textures in player maps, comments, and
sharing libraries between servers.

---

## M123 — Encrypted connections for the desktop game

**Goal.** The desktop game plays on the live server over an encrypted
connection, the same way the browser does.

**Today.**

- **The desktop client speaks ENet only** (`EnetClientTransport`,
  `engine/net/client_transport.cpp`). Addresses that start with `ws://`,
  `wss://`, `rtc://` or `rtcs://` work only in the browser build
  (`game/client/net_client.cpp`).
- **The live server doesn't listen for ENet.** The Docker server runs with
  `--no-enet` (`deploy/compose.yaml`, `deploy/Dockerfile`); only the systemd
  unit keeps ENet on port 7777. So the desktop game can't reach the live
  server at all.
- **ENet is unencrypted.** `docs/decisions/0001-technology-stack.md` says
  "No encryption on the wire until/unless the transport is swapped." Over
  ENet, the 16-byte profile secret in `ClientHello` and the private room
  code would cross in the clear (`docs/packet-format.md`).
- **The browser connects over TLS** to the `wss://` address in
  `FPS_WEB_SERVER_URL`. Caddy ends TLS and passes plain WebSocket traffic to
  the server (`deploy/Caddyfile.docker`). The server's WebSocket code is
  written by hand and speaks plain `ws://` only.
- **No TLS library is in the build.** Dependencies are fetched when CMake
  configures. Only libdatachannel brings TLS, through the system's OpenSSL,
  and only with `FPS_ENABLE_WEBRTC=ON`, which is off by default.
- **The security notes are partly stale.** "Security posture" in
  `docs/deploy.md` says there is "no authentication and no rate limiting",
  but HTTP requests are now rate-limited per address.

**Build.**

- **A native WebSocket client over TLS,** so the desktop game connects to the
  same `wss://` address as the browser, through Caddy. The server doesn't
  change.
- **Pick the TLS library deliberately** and explain the choice in a new
  decision record under `docs/decisions/`. It must build on all three CI
  platforms with warnings as errors. Options include mbedTLS fetched like the
  other dependencies, or each platform's own TLS (Schannel, Apple's
  Network framework, OpenSSL on Linux).
- **Verify certificates** against the system's trust store and check the host
  name. Never accept an unverified certificate, not even behind a flag in
  release builds.
- **Defaults.** The desktop menu's online play uses the live server's
  `wss://` address. ENet stays for LAN play and `--connect host:port`.
- **Docs.** Update the security notes in `README.md` and `docs/deploy.md`,
  and `docs/packet-format.md` if framing changes.

**Tests.**

- The native WebSocket client against the server's WebSocket host, in the
  style of `tests/net/websocket_host_tests.cpp`.
- A TLS handshake against a local test server whose self-signed certificate
  the test trusts explicitly, and a refused handshake when it doesn't.

**Verify.** The desktop client on macOS and Linux connects through a local
Caddy with TLS, then to the live server. CI covers the Windows build. A
packet capture shows no profile secret in clear.

**Split point.** The native WebSocket client over plain `ws://`, against a
local server, first; TLS second.

**Not this milestone.** Encrypting ENet itself, encryption past Caddy, and
accounts or passwords.

---

## M124 — Fuzz testing every parser in CI

**Goal.** Every function that reads bytes from the network or from disk runs
under a fuzzer in CI, and each crash it finds becomes a regression test.

**Today.**

- **There are many parsers of untrusted bytes.**
  - Messages: 62 `read_*` functions in `game/shared/protocol.cpp` (47 public)
    for 44 message types, plus `MapTransfer::receive` for map chunks. No
    single function decodes any message: the client
    (`NetClient::handle_message`) and the server (`RoomRouter::handle_event`,
    then `ServerGame::handle_event`) each dispatch on their own.
  - The WebSocket handshake and frame parser sit inline in
    `WebSocketHost::poll` (`engine/net/websocket_host.cpp`), reachable only
    through a socket.
  - Files and codes: `decode_replay`, `read_box_map`, `decode_map_code`,
    `parse_settings`, `StatsStore::deserialize` and `parse_recent_matches`.
  - Voice: `read_voice_frame`, then Opus decoding.
  - glTF: `load_gltf` takes a path only, and calls cgltf, stb_image and
    yyjson.
- **Inputs are already treated as hostile.** `ByteReader` is documented as
  safe for hostile input, and `tests/net/protocol_tests.cpp` and
  `tests/game/replay_tests.cpp` cut valid messages short at every offset.
- **No randomized test exists.**
- **CI has no LLVM Clang,** so `-fsanitize=fuzzer` isn't available. Jobs use
  GCC, AppleClang and MSVC, and the sanitizer job builds with
  `-fsanitize=address,undefined` (`cmake/Sanitizers.cmake`). Every test is
  in one Catch2 binary, `engine_tests`.

**Build.**

- **Fuzz targets,** built only with a new `FPS_BUILD_FUZZERS` option and
  Clang, one per parser family. For messages, add a function that decodes
  any message by its type, so one target covers all 44.
- **Make the hard ones reachable.** Pull the WebSocket handshake and frame
  parsing out of `WebSocketHost::poll` into functions the fuzzer can call,
  without changing what the host does. Give `load_gltf` an overload that
  reads from memory.
- **Seed corpora** from the tests: valid messages, replays, maps, settings and
  share codes.
- **A CI job** on Ubuntu with LLVM Clang runs each target for a fixed time,
  with AddressSanitizer and UndefinedBehaviorSanitizer, inside a few minutes
  in total. It uploads any crashing input as an artifact.
- **Every crash becomes a test.** Check in the input and add an
  `engine_tests` case that runs every saved input through its parser without
  libFuzzer, so GCC, AppleClang and MSVC builds replay them too.
- **Fix what it finds,** each fix with its input.

**Tests.** The corpus replay case, and one saved input per fix.

**Verify.** Run each target locally for ten minutes. In the PR, list what it
found and fixed, and how long the CI job takes.

**Split point.** Targets, the corpus replay and the CI job first; fixes for
what they find second, if there are many.

**Not this milestone.** Fuzzing third-party libraries for their own sake,
OSS-Fuzz, and fuzzing gameplay.

---

## M125 — Downloadable releases

**Goal.** Players download the desktop game for Windows, macOS or Linux from
GitHub Releases, unzip it and play: offline against bots, on a LAN, or
online once M123 has landed.

**Today.**

- **CI publishes only the web client.** The three desktop builds are Debug,
  for tests. No job builds a Release client, the only uploaded artifact is
  `web-client`, and there are no GitHub Releases. The only tag is
  `client-live`.
- **`scripts/package.sh` exists but nothing runs it.** It builds a release
  locally and zips the client, the server, `assets/` and a README.
- **There is no packaging.** CMake has no `install()`, CPack,
  `MACOSX_BUNDLE` or `WIN32_EXECUTABLE`, so macOS gets a bare executable and
  Windows a console program.
- **Assets are found from the working directory.** `find_assets_root`
  (`engine/assets/paths.cpp`) walks up from the current directory, not from
  the executable. Settings and editor maps are written to the working
  directory too. A game started by double-clicking may not find its assets.
- **The version is 0.1.0 everywhere.** CMake's project version becomes
  `ENG_VERSION_STRING`, shown in the menu. There is no `--version` and no
  commit in desktop builds. The web build has `version.json`.
- **README.md tells players to build from source.**
- **The desktop game can't reach the live server** until M123.

**Build.**

- **A release workflow,** `.github/workflows/release.yml`, runs when the
  maintainer pushes a version tag (`vX.Y.Z`). It builds Release clients and
  servers for Windows, macOS and Linux, packages each with its assets and a
  README, and attaches the zips and their checksums to a GitHub Release.
- **Find assets beside the executable** first, then from the working
  directory, so development builds still work. Save settings and editor maps
  in the user's data folder (`SDL_GetPrefPath`), and move an existing
  `fps_settings.cfg` there.
- **Proper apps:** a macOS `.app` with an icon, a Windows build without a
  console window and with an icon, and a Linux tarball. The macOS app is
  unsigned, so document how to open it the first time.
- **Versions:** `--version` on both binaries, with the tag or `git describe`
  built in. The menu shows it.
- **Releases follow the deploy rules.** A release never moves `client-live`
  and deploys nothing. Its notes give the protocol number.
- **README.md** explains downloading and the first launch.

**Tests.** The asset search and the settings path as pure functions. In CI,
unpack each package and run `fps_client --version` and a headless
`--screenshot` from a different working directory.

**Verify.** Run the workflow on a test tag into a draft release, download
each package, and play offline against bots on each OS you can. The
maintainer publishes the first real release.

**Split point.** Asset paths, versions and packaging first; the release
workflow second.

**Not this milestone.** Code signing and notarisation, which need paid
certificates, automatic updates, store pages, and Linux distribution
packages.

---

## M126 — Zombies: a co-op horde mode

**Goal.** A new co-op mode, Zombies. Up to eight players hold out against
rounds of zombies that grow in number, speed and health. Teammates revive
anyone who goes down, and when everyone is down the run ends and the round
reached goes on a leaderboard. Hordes are far bigger than the 16 player
slots allow.

**Today.**

- **Survival (M91) is the nearest mode.** Waves of `4 + 2 × wave` armed bots
  attack (`game/shared/survival.h`, `game/server/server_survival.cpp`).
  Difficulty only raises bot skill, and after that only the count grows:
  health and damage never scale. Every fifth wave adds a boss, a bot with
  the rocket launcher and full armour. M91 left out "special enemy classes
  or permanent upgrades".
- **Survival's enemies are players.** Each one takes a player slot, and
  `kMaxPlayers` is 16 (`game/shared/protocol.h`): ids are a byte and the
  snapshot's player masks are 16 bits. With one human, at most 15 enemies
  fight at once; from wave 6 the rest wait their turn.
- **Each bot is costly.** Every tick it updates a Jolt `CharacterVirtual`,
  casts a forward ray and sight rays, and runs `navigate`
  (`game/server/server_bots.cpp`). `teammate_paths` is rebuilt for every bot
  every tick, so cost grows with the square of the bots. M87 measured 16
  bots at 2.65 ms a tick in a Debug build, and 4.6 KB/s to each client.
- **A few things that aren't players exist.** Sentries (at most 16, hit as a
  0.45 m sphere), grenades and rockets (at most 32 each, with byte ids) each
  have their own snapshot section or message (`game/server/server_game.cpp`,
  `game/server/server_rockets.cpp`).
- **Lag compensation covers players only.** `PositionHistory`
  (`game/shared/lag_comp.h`) rewinds up to 15 ticks; sentries and rockets
  are tested where they are now.
- **Melee is a ray.** The knife (`assets/weapons/knife.cfg`) is one
  lag-compensated ray: 55 damage, 2.2 m reach, a swing every 0.4 seconds.
- **Down and out.** In Survival a downed player is dead on a 15-second
  timer. A teammate holds Use for 3 seconds within 2.5 m to bring them back
  with 50 health. Bleeding out means waiting for the next break, and the
  match ends when no one on the players' team is alive.
- **Survival keeps score.** `best_wave` in `PlayerRecord`, a top-ten
  leaderboard (`top_waves`), and challenges for waves 5, 10 and 20.
- **Replays re-run the AI.** They store no seeds or bot commands; bots run
  again during playback, seeded from the tick and their id, and a per-tick
  checksum covers every slot. Whatever zombies do must be just as
  deterministic.

**Build.**

- **Zombies are a new kind of entity,** not players: a compact server-side
  record (position, heading, state, health, kind) in a fixed pool. Start
  with 64 and set the real limit from measurements.
- **Cheap movement.** Steer zombies along flow fields built from the nav grid
  toward the nearest player, refreshed a few times a second, rather than an
  A* search each. Add separation so they don't stack, and collide them with
  the static world using a simple capsule sweep instead of a
  `CharacterVirtual` each. Measure the cost per zombie.
- **Deterministic.** Take randomness from `game/shared/rng.h`, seeded from the
  tick and the zombie's id. Add zombies to the replay checksum, and bump
  `kReplayVersion` if the replay format changes.
- **Sent compactly** in a new snapshot section: quantised position and
  heading, an animation state and a hit flash. Send only zombies near each
  player or in their view, with a cap per snapshot. Measure the bytes per
  client with 24 and with 48 zombies. This bumps the protocol.
- **Shot like players.** Hitscan, the knife, grenades and rockets all hurt
  zombies, with head, body and limb zones from a zombie capsule. Rewind
  zombies for lag compensation as players are, so a shot at a running zombie
  under 150 ms of latency lands.
- **Zombies attack in melee:** a short wind-up the player can see and hear,
  then damage only if the player is still in reach. Zombies can't hurt each
  other.
- **Rounds.** Round N sets how many zombies come, how fast and how tough,
  scaled by the number of players, in pure functions in `game/shared`. They
  spawn a few at a time at spawn markers, out of sight and at least 15 m
  away, as Survival's do. A short break separates rounds.
- **Down, revive, out.** Reuse Survival's revive. A player who bleeds out
  returns at the next round. When everyone is down, the run ends and shows
  the round reached.
- **The mode.** Register Zombies everywhere a mode is registered; M100 and
  M116 list the places (protocol, rules, HUD, menu, offline matches,
  replays, tests). It is co-op only, with one team of up to eight players.
- **A placeholder look:** the generated character, hunched and tinted, until
  M131 brings models.
- **Scores.** Best round per profile, a leaderboard like `top_waves`, and XP
  for kills and rounds.

**Tests.**

- Round sizes and scaling as pure functions.
- On a box map from `tests/game/boxes.h`, zombies reach a player around
  obstacles, keep apart, and never leave the nav grid.
- A shot rewound to where a zombie was 150 ms ago hits it, and a head hit
  counts double.
- A player who steps out of reach during the wind-up takes no damage.
- A replay of a zombies run plays back with the same checksum.
- `tests/net/protocol_tests.cpp`: the zombie section round-trips, and
  malformed sections are rejected.

**Verify.** A live server with two clients, one at `--fake-latency 150`. Give
the tick time and the bytes per client at 24 and 48 zombies, screenshots of
a horde, and the browser build's frame time with 48 zombies on screen.

**Split point.** The zombie entity, its movement, snapshot section and hits
first; rounds, going down and reviving, the HUD and the leaderboard second.

**Not this milestone.** Points and buying (M127), the zombies map (M128),
special zombies (M129), perks (M130), models and sounds (M131), bots
(M132), and a way to win (M133).

---

## M127 — Points, wall weapons and boarded windows

**Goal.** Zombies gets its economy. Players earn points for every hit and
kill, buy guns and ammo from the walls, hold zombies back at boarded windows
they can rebuild, and pay to open new parts of the map.

**Today.**

- **Money exists in two modes.** Search & Destroy and Survival keep a wallet
  that starts at $3,000 and is clamped to $0–16,000 (`game/shared/search.h`).
  Survival pays $300 a kill, $150 an assist and $1,000 a wave.
- **Buying is a shop between rounds.** A `purchase` byte rides every
  `InputCommand` (`game/shared/input_command.h`), and the server buys only
  while `shopping` is true: Search's buy phase or Survival's break, which
  also freezes players. There are ten items (six guns, armour and three
  grenades). Ammo, perks and map unlocks can't be bought. The "BUY PHASE"
  panel is in `game/client/search_hud.h`.
- **Money reaches only its owner,** as a 16-bit field in the snapshot's round
  and Survival sections, capped at 16,000 (`game/shared/protocol.h`).
- **Use (E) means hold.** Plant, defuse and revive each need Use held without
  moving or taking damage (`game/shared/search.h`). The server picks the
  target by distance and slot order, and nothing checks which way the player
  faces.
- **Map state that changes:** M99's breakables (`glass_N`, `crate_N`, up to
  64) are switched collision boxes, sent as a 64-bit `broken` mask, and each
  change rebuilds the nav grid's blocking (`block_breakables`). M112 plans
  doors.
- **Markers the parser knows** are `spawn_`, `flag_`, `point_`, `site_`,
  `pickup_`, `hill_`, `jumppad_`, `teleport_`, `glass_`, `crate_` and
  `kill_height` (`game/shared/map_markers.cpp`). Others are ignored.
  `marker_error` decides which markers each mode needs.
- **Pickups are off in Survival** (`game/server/server_game.cpp`).

**Build.**

- **Points.** Zombies pay points for each hit and more for a kill, more still
  for a head or knife kill (pure functions in `game/shared`). Points can be
  spent at any time, with no frozen shop. They need a wider field than
  Survival's 16-bit money. Each player's total shows on the scoreboard.
- **Buying in the world.** A short press of Use at a buyable thing in reach
  and in front of the player buys it. The server picks the target, checks
  the price, the reach and the facing, and never trusts the client. The HUD
  prompts "E: buy … for …" when one is in reach.
- **Wall weapons:** markers `wallgun_<weapon>_N` with a price for the gun and
  a cheaper one for its ammo. Draw the gun's outline on the wall.
- **Barriers:** markers `barrier_N`, each a box with a price. Opening one
  removes it for everyone: switch its collision as M99's boxes do, update the
  nav grid, and send the open barriers as a mask. Zombie spawn markers name
  the area they belong to, and an area's spawns wake when its barrier opens.
- **Boarded windows:** markers `window_N`, each with up to six boards.
  Zombies spawn outside and tear the boards off one at a time before they
  climb in. A player holding Use at a window rebuilds a board at a time, for
  a few points, capped each round.
- **Map rules.** `marker_error` requires at least one window and zombie spawns
  for Zombies. Teach `tools/gen_kit_map.py` the new markers.
- **Replays** rebuild every purchase and repair from players' inputs; add the
  new state to the checksum. The new snapshot fields bump the protocol.

**Tests.**

- Point awards, and purchases refused without the points, out of reach or
  facing away.
- On a box map: a barrier opens for everyone, its collision goes, and zombies
  route through it; a window loses boards to zombies and regains them from a
  player.
- `tests/net/protocol_tests.cpp`: the new fields round-trip and malformed
  values are rejected.
- A replay with purchases and repairs plays back with the same checksum.

**Verify.** Two clients on a test map with a window, a barrier and a wall
weapon. Screenshots of the prompts and the points on the scoreboard.

**Split point.** Points, wall weapons and barriers first; windows second.

**Not this milestone.** Power, perks, the upgrade bench and the random
weapon crate (M130), and traps (M133).

---

## M128 — An original zombies map

**Goal.** The first map made for Zombies. Players start in a small room and
pay their way out through a larger place, with windows on every side for
zombies to climb through, loops to lead a horde around, and two floors. The
layout, name and landmarks are original.

**Today.**

- **`tools/gen_kit_map.py` describes maps as text:** 4 m cells, storeys
  4.2 m apart, and room tokens that put a wall, doorway or window on each
  edge. Stairs need a landing, roofs can be walkable, and there are a few
  props. Windows have no glass and doorways are open. Nothing moves.
- **The kit has 13 pieces** (`tools/kits/kenney-building-kit`): wall,
  window, doorway, low wall, floor, two roofs, stairs, plating, two columns,
  a gutter and a pipe.
- **Markers come from each map's entry** in the script, which adds 16 spawns,
  `kill_height` and hills. A map must stay under 4 MB.
- **Kit maps so far:** Breakwater, Twinspan and Drydock (M106–M108). None
  was made for co-op.
- M127 adds window, barrier and wall weapon markers. M112 plans doors.

**Build.**

- **Original, not a copy.** Design the map from scratch. Don't trace, adapt
  or rename any map from another game's zombies mode: no borrowed layouts,
  landmarks or names. Give it an original name.
- **The layout:**
  - a start room with two or three windows and a cheap wall weapon;
  - four to six paid areas opening outward, each with its own windows and
    zombie spawns, and dearer the further out;
  - at least two loops where players can lead a horde in a circle;
  - a second floor up stairs, and choke points that are tempting but can't
    be held forever.
- **Room for what comes later:** space for M130's perk machines, upgrade
  bench, random weapon crate and power switch, with the switch far from
  the start, and for M133's traps and landing zone. Those milestones add
  their markers.
- **The look:** low, cold light and fog through the map's light block (M105)
  and fog (M88). Boards on the windows and debris on the barriers. New pieces
  come from a CC0 kit in the same style, with its licence and README under
  `tools/kits/`, as AGENTS.md requires.
- **Generalise the generator** as far as the map needs. Regenerating the
  other kit maps must leave them byte-identical.
- **Register it:** `kArenas` and the enclosure and two-storey lists in
  `tests/game/nav_tests.cpp`, `tests/game/map_markers_tests.cpp`, a Zombies
  case in the `Harness`, and `docs/maps.md`.

**Tests.**

- Nav: every area is reachable once its barrier is open and not before, and
  every window has a route to the start room.
- Zombie spawns sit outside, unseen from the rooms they serve.
- The markers pass `marker_error` for Zombies.

**Verify.** The plan PNG the generator writes, screenshots from the start
room and each area, a run to round 10 with two clients, and the frame time
in the browser.

**Split point.** The layout, markers and tests first; the look and any new
pieces second.

**Not this milestone.** A second zombies map, story quests, and the markers
M130 and M133 add.

---

## M129 — Special zombies and boss rounds

**Goal.** Later rounds mix in zombies that change how players fight: fast
ones, armoured ones, ones that explode and ones that spit from range. Every
few rounds a boss arrives that needs the whole team.

**Today.**

- **M126's zombies are all alike,** and M91 deliberately left Survival with
  "No special enemy classes".
- **Survival's boss is a bot with a rocket launcher,** full armour and the
  FlakJacket perk on every fifth wave (`game/shared/survival.cpp`). Its
  health is normal. Clients show "BOSS" with its health and armour
  (`game/client/match_hud.cpp`).
- **Explosions and projectiles already exist.** `detonate`
  (`game/server/server_game.cpp`) applies blast damage with falloff for
  grenades and airstrikes, and rockets have their own blast
  (`game/server/server_rockets.cpp`). Breakables take blast damage by
  distance to the box (`game/shared/breakables.h`). Grenades and rockets
  are simulated on the server and replicated (`GrenadeStateMsg`, the
  snapshot's rocket section).
- **Damage zones** come from `classify_hit_zone` (`game/shared/hitscan.h`):
  head ×2, limbs ×0.75.

**Build.**

- **Kinds of zombie,** as data in `game/shared`, each with health, speed,
  attack and hit zones:
  - a **runner**: fast and fragile, from early rounds;
  - a **brute**: slow, armoured at the front, weak at the back;
  - a **bloater**: explodes when killed or when it reaches a player, hurting
    players and zombies nearby with a grenade's falloff (`detonate` takes a
    grenade today, so give blasts a common path);
  - a **spitter**: lobs a projectile that leaves a patch of acid for a few
    seconds, so players must move.
- **The mix** for each round is a pure function of the round and the number
  of players, seeded as M126's rounds are.
- **Every attack is readable.** Each special has a distinct silhouette or
  tint and sound, and every attack starts with a visible wind-up. The acid
  patch is drawn and shows on the minimap (M110) if it has landed.
- **Boss rounds,** every fifth round or so: one large boss whose health scales
  with the number of players. It has a charge and a ground slam, each with a
  clear warning, and a short window when it is open to damage. A health bar
  shows for everyone.
- **Sent compactly.** Kind and state fit in M126's zombie section; acid
  patches and boss warnings need small additions. Bump the protocol once
  for all of them.
- **Deterministic and replayed,** as M126 requires.

**Tests.**

- The round mix as a pure function, and boss rounds on schedule.
- Through the `Harness`: a bloater's blast hurts nearby players and
  zombies; an acid patch hurts only players inside it, for as long as it
  lasts; a brute takes less damage from the front.
- A boss's charge misses a player who sidesteps during the warning.
- A replay with every kind plays back with the same checksum.

**Verify.** Play to the first boss round with two clients and screenshot each
kind. Measure tick time in a boss round with a full horde.

**Split point.** The four specials first; boss rounds second.

**Not this milestone.** Zombies that climb or jump gaps, flying enemies, and
story bosses with scripted phases.

---

## M130 — Perks, an upgrade bench and a random weapon crate

**Goal.** Points buy more than guns. Perk machines give lasting edges, an
upgrade bench turns a gun into a stronger version of itself, and a crate
hands out a random weapon for a gamble. Most of it waits until someone turns
the power on.

**Today.**

- **Perks belong to classes.** `Perk` in `game/shared/player_class.h` has
  four, picked in the loadout: Quickdraw raises weapons and sights faster,
  LightStep quietens footsteps, FlakJacket halves blast damage, and
  Hardline makes streaks cheaper. A player has one at a time.
- **Weapons are data.** Each gun's `.cfg` in `assets/weapons/` sets its
  damage, fire rate, magazine, spread and switch time, and `Arsenal` holds
  them. Ownership is one byte, one bit per weapon (`game/shared/weapon.h`),
  and there are eight: knife, pistol, rifle, SMG, shotgun, sniper rifle, LMG
  and rocket launcher.
- **The client predicts firing** by replaying its inputs through
  `game/shared/weapon.cpp`. A field that changes how a player fires must
  reach the owning client in the snapshot and be restored by
  reconciliation, or every shot mispredicts (AGENTS.md).
- **M127 adds points and buying in the world.** M128's map leaves room for
  the machines, the bench, the crate and a power switch.

**Build.**

- **Power.** A `power` marker is a switch far from the start. Any player turns
  it on with Use, for everyone, once a run. Perk machines and the bench work
  only after that.
- **Perks for Zombies,** bought at `perk_<name>` machines, up to four at once.
  Give each an original name and look. Don't reuse perk names, jingles or
  machine designs from other games' zombies modes. Effects to start from:
  more health, faster reloads, faster revives, a quicker fire rate, and
  zombies taking longer to notice you. A player who goes down loses the
  perk bought most recently.
- **The upgrade bench** (`bench`) upgrades the gun in hand once, at a high
  price: more damage, a bigger magazine and a new tint. Derive the upgraded
  stats from the gun's `.cfg` with fixed multipliers in `game/shared`, so the
  client predicts them. Send each owned gun's upgrade in the owner's
  snapshot and restore it on reconciliation.
- **The random weapon crate** (`randomcrate_N`). Pay for a random gun, drawn
  with `game/shared/rng.h` from the tick and the player's id and weighted
  toward the strong ones. It includes guns no wall sells, such as the rocket
  launcher. After a few uses the crate moves to another `randomcrate_N`,
  chosen the same way, and the HUD says where.
- **The server decides everything:** price, power, reach, facing and the
  draw. The prompts show the price before anyone pays.
- **Replays and the protocol.** Perks and upgrades enter the replay checksum.
  The new snapshot fields bump the protocol.

**Tests.**

- Upgraded stats as a pure function, and prediction: a client that fires an
  upgraded gun predicts the same ammo and cadence as the server.
- Through the `Harness`: machines and the bench refuse before the power is
  on; the perk limit holds; going down loses the newest perk; the crate's
  draw is the same for the same tick and player, and it moves after its
  uses.
- A replay with perks, upgrades and crate draws plays back with the same
  checksum.

**Verify.** A run to round 15 on M128's map with two clients, one at
`--fake-latency 150`, with no misprediction corrections when firing upgraded
guns. Screenshots of each machine, the bench and the crate.

**Split point.** Power and perks first; the bench and the crate second.

**Not this milestone.** Weapons found only in Zombies, attachments on
upgraded guns, and perks that carry over between runs.

---

## M131 — Zombie models, animations and sounds

**Goal.** Zombies look and sound like zombies: animated models from a CC0
kit in several variants, readable attacks, and a soundscape that tells
players where the horde is. Drawing a horde costs little enough for the
browser.

**Today.**

- **Every character is one generated mesh:** 10 boxes on a 12-joint rig with
  nine clips (`tools/gen_character.py`). M109 plans real players and guns
  from a CC0 kit: rigged glTF, its own clips, and the loader and ragdoll
  changes that needs. Until then M126's zombies are that character,
  hunched and tinted.
- **Characters are drawn one at a time.** Every character's joints are
  uploaded to one shared float texture before its draw, in every pass:
  shadow, ambient-occlusion depth and lit (`game/client/main.cpp`,
  `engine/rendering/joint_texture.cpp`). There is no instancing for
  characters (only particles), no culling by frustum or distance, and no
  cheaper animation far away. No frame time with even 16 characters on
  screen has been recorded.
- **Ragdolls** take one slot per player and last 10 seconds
  (`game/client/ragdolls.h`).
- **Sounds are synthesised** by `tools/gen_sounds.py`: 34 WAVs of guns,
  steps, explosions and interface beeps. There are no creature sounds.
  Nothing limits how many sounds play at once. `SoundKind` (Other,
  Footstep, Gunfire) drives the on-screen sound cues. M114 plans handles
  that loop and fade, volume groups and a limiter on the final mix.
- **Candidate kits,** to check before use: the
  [Quaternius Zombie Apocalypse Kit](https://quaternius.com/packs/zombieapocalypsekit.html)
  (glTF, with zombies and animations; confirm its licence is CC0) and
  [Kenney Animated Characters 3](https://kenney-assets.itch.io/animated-characters-3)
  (CC0, with zombie skins).

**Build.**

- **Models.** Pick a CC0 kit with zombie models and animations, and keep its
  licence and source beside the files under `assets/`, as AGENTS.md requires.
  Load them through M109's path. Give each kind from M129 its own model or
  skin and scale, and a few variants of the common zombie.
- **Animations:** walk, run, attack wind-up and strike, hit reactions, death,
  and climbing through a window. Pick each zombie's animation from the state
  M126 sends, so nothing new crosses the wire for it.
- **Draw a horde cheaply.**
  - Put every zombie's joints in one texture, and draw each kind once per
    pass with instancing.
  - Skip zombies outside the view, and leave far ones out of the shadow
    pass.
  - Update far zombies' animation less often.
  - Measure the frame time with 48 zombies on screen, natively and in the
    browser, before and after.
- **Deaths:** death animations, or a small pool of ragdolls that reuses the
  oldest. Bodies fade within a few seconds.
- **Sounds.** Groans that change with a zombie's state, attack swipes, hits,
  deaths, boards torn from windows, the specials' cues and round-change
  stingers. Synthesise them in `tools/gen_sounds.py`, or take them from a
  CC0 pack with its licence. Play only the nearest few zombies' sounds at
  once, and add a zombie kind to `SoundKind` so the sound cues show the
  horde. Use M114's handles and limiter if it has landed.
- **Budget.** Models, animations and sounds together add at most 4 MB to
  the web download. State the real figure in the PR.

**Tests.**

- Animation state from the snapshot state, as a pure function.
- The sound limit keeps the nearest zombies and drops the rest.
- Packing many zombies' joints into the texture, and its limit.
- Headless screenshots with zombies in view, from `--screenshot`.

**Verify.** The browser smoke test, screenshots of each kind, and frame times
with 48 zombies on screen at each quality level.

**Split point.** Models, animations and instanced drawing first; sounds
second.

**Not this milestone.** Gore and dismemberment, facial animation, and
voiced characters.

---

## M132 — Bot teammates and solo zombies

**Goal.** Zombies is fun alone or with too few friends. Bots join as
teammates who fight, revive, buy and repair, a player can run a solo match
offline, and friends can join a run already in progress.

**Today.**

- **Bots sense only players.** Their targets and line-of-sight checks cover
  player slots (`game/server/server_bots.cpp`), so they can't see M126's
  zombies.
- **Bots never revive,** in Survival or anywhere. They use Use only to plant
  and defuse, and stand still while they hold it (`game/shared/bot.cpp`).
- **Bots buy only in Search & Destroy.** Survival's allies never shop.
- **Survival refuses to change bot counts:** `set_bot_count` returns false
  there because "wave composition belongs to the simulation"
  (`game/server/server_game.cpp`).
- **Offline matches** run the server's code in the client through
  `LocalMatch` (`game/client/local_match.cpp`), with a mode, a bot count and
  a bot skill.
- **Challenges** are listed in `game/shared/challenge_catalog.inc`, and
  include Survival's waves 5, 10 and 20.

**Build.**

- **Bot teammates.** In private rooms and offline, the host adds up to three
  bot teammates, which count toward the eight seats. Public rooms keep them
  out.
- **What bots do:**
  - target zombies by threat and distance, and keep moving rather than
    stand and be surrounded;
  - revive a downed player when no zombie is close, and leave it if one
    comes;
  - spend their own points on ammo and better wall weapons, and rebuild
    windows between fights;
  - stay near the nearest human, and never open barriers or buy perks on
    their own.
- **Solo.** Zombies is in the offline menu, alone or with bots. A solo player
  gets one self-revive per run, so a single mistake doesn't end it.
- **Joining in progress.** A player who joins mid-run comes in at the next
  round, with the points of the poorest player on the team.
- **Challenges** for rounds 10, 20 and 30, and for reviving teammates.
- **Determinism.** Bot decisions use `game/shared/rng.h` like every other bot
  decision, so replays still play back.

**Tests.**

- Through the `Harness`: a bot revives a downed human and abandons the
  revive when a zombie closes in; a bot buys ammo when low and has the
  points; a bot rebuilds a window; the seat limit counts bots.
- A late joiner starts at the next round with the right points.
- A replay of a run with bots plays back with the same checksum.

**Verify.** A solo offline run in the browser to round 10 with three bots,
and a live server where a second client joins a run in progress.

**Split point.** Fighting and reviving first; buying, repairing, solo and
joining in progress second.

**Not this milestone.** Ordering bots around, bots that use perks or the
crate, and matchmaking for Zombies.

---

## M133 — Power, traps and a way out

**Goal.** A run can end in a win. Paid traps let players turn the map
against the horde, and from round 15 players can call for an escape and hold
out until it arrives.

**Today.**

- **A run ends only in defeat.** In Survival the winner is always the enemy
  team, so the win bonus in XP is never paid (`game/shared/profile.cpp`).
  M126's Zombies is the same: the run ends when everyone is down.
- **M130's power switch** turns machines on. Nothing else uses it.
- **Hazards today** are `kill_height` and M129's acid patches. Breakables
  (M99) show how map state changes for everyone.
- **M128's map** leaves room for traps and a landing zone.

**Build.**

- **Traps** at `trap_N` box markers, each with a lever. Once the power is on,
  a player pays to run a trap for a few seconds. It hurts every zombie in
  its box, and players too, then cools down. Give each trap a clear look
  and sound, and show when it is ready. Points for zombies it kills go to
  whoever paid.
- **The way out.** From round 15, a `beacon` marker lets players pay a large
  sum to call for an escape. The horde surges until it arrives, about 90
  seconds later, at an `exfil` box marker. Everyone inside the zone then
  wins; anyone outside is left behind and loses. Announce the call to
  everyone, and count down on the HUD.
- **Scores.** An escape is a win: it pays the XP win bonus and enters its own
  leaderboard, ranked by the earliest round. Add challenges for a first
  escape and an escape with every teammate.
- **Map.** Add traps, the beacon and the landing zone to M128's map, and
  teach `marker_error` and `tools/gen_kit_map.py` the new markers.
- **Replays and the protocol.** Traps and the escape enter the replay
  checksum. The new state bumps the protocol.

**Tests.**

- Through the `Harness`: a trap refuses before the power is on and while
  cooling down, and hurts what's in its box and nothing outside it; the
  beacon refuses before round 15; at the landing, players inside the zone
  win and the rest lose.
- XP pays the win bonus for an escape.
- A replay of an escape plays back with the same checksum.

**Verify.** A run with two clients and two bots that escapes at round 15 on
M128's map, with screenshots of a trap and the landing.

**Split point.** Traps first; the escape second.

**Not this milestone.** Story quests with many steps, cutscenes, and a
second zombies map.

---

## M134 — Nuketown

Build a playable arena from the supplied overhead plan. Keep the angled
yards, facing houses, split vehicle cover and southern street. Provide a
second floor in each house and test both floors, all starts, the objective
routes and the perimeter. See [Nuketown](maps.md#nuketown) for the plan.

---

## M135 — Mirage

Play Search & Destroy on the supplied Mirage layout. Keep A and B on
opposite sides of Mid and make the crossing at Short and Underpass
playable on both levels. Generate the GLB and [tactical plan](maps.md#mirage)
together. Check the routes from all sixteen starts, the opening race to
each site and a bot plant.

---

## M138 — Inventory hotbar and weapon switching

- Reserve `1` for the primary, `2` for the secondary and `3` for the knife.
  Hide unowned weapons without shifting those keys. Put extra owned guns
  such as Zombies wall purchases on `4`–`8`. Highlight the equipped weapon
  and show each weapon's silhouette and binding, plus ammo for each gun.
- Cycle in the same visible order with the wheel, gamepad and touch.
  Quick swap (`F` by default) returns to the previous weapon only if it
  is still owned. Let the player rebind it.
- Show frag availability, count and cooking state alongside the tactical
  grenade type. Label each with its actual control (`G` and `Q` by default).
  Respect house rules and the equipment the server grants.
- Keep the Search shop, voting, spectating and replay shortcuts separate.
  Respect Gun Game's ladder and the weapons allowed in Duel, One in the
  Chamber and Infected. Keep the existing weapon IDs on the wire.

**Verify.** Try a non-rifle class, a knife-only Search start, a purchase,
a respawn and a grenade throw with remapped controls. Check that switching
and the hotbar agree throughout.

---

## M139 — Classes and attachment previews

Let players rename, duplicate and reset each of the three saved classes.
List the equipped parts on the class screen. Rotate the actual 3D weapon
with its attachments and compare current and proposed stats side by side
using the same calculations as the game. Add a **Firing Range** button
that starts practice with the selected class.

**Verify.** Change one attachment, compare the preview to its effect at
the range and confirm that resetting the copy leaves the original intact
after restarting on desktop and in the browser.

---

## M140 — Damage feedback and death recap

Show the direction of incoming damage and warn about nearby dangerous
grenades. Make headshots and eliminations easy to distinguish, even in a
burst. Add the bound reload key to the low-ammo warning. Beside the
killcam, show the attacker, weapon, damage dealt and received in that
exchange and the attacker's health at the time of death.

**Verify.** Compare the recap to server damage events for a duel, crossfire
and a self-inflicted blast. Respect fog of war and avoid tracking a killer's
live health after death.

---

## M141 — Lobby and matchmaking

Add one-click **Play Again** and remember the last mode, map and bot
difficulty. Offer map previews before joining. Show connection progress
and an estimated wait when the server has enough information to give one.
Extend room invite links so friends can join a party, see who's ready and
leave together. List recent players and recently joined rooms.

**Verify.** Join from an invite on a second device, play again together,
then try an expired room link. Confirm saved local match choices survive
a restart.

---

## M142 — Movement and control preferences

Offer hold or toggle independently for aiming down sights and crouching.
Add automatic sprint, separate scoped sensitivity and an option to switch
to another owned weapon when a gun runs dry. Use current bindings for
hints throughout the HUD. Let players restore one setting or binding at a
time and keep existing preferences when loading an older save.

**Verify.** Test remaps and toggles across death, menu entry and loss of
focus. Check that changing aim behavior preserves the knife's heavy stab
and that automatic switching respects locked weapons.

---

## M143 — HUD customization and accessibility

Let players scale and fade the HUD, move individual elements and choose a
minimal preset. Add customizable hitmarker colours and colourblind-friendly
team palettes to the existing colour options. Offer an optional readout for
FPS, ping and packet loss. Keep important cues clear of the edges on
ultrawide displays and clear of touch controls on phones.

**Verify.** Save and reload a layout, change resolution and rotate a phone.
Check legibility and overlaps with the minimap, equipment and objectives
visible, including at the largest scale.

---

## M144 — Interaction and pickup prompts

Use consistent prompts in every mode. Highlight the usable object in view,
show its action and binding, and fill a progress indicator while the player
holds the control. Explain unavailable actions, such as insufficient funds
or missing power. Name the weapon a purchase would replace and distinguish
a refill from a new gun.

**Verify.** Check pickups, bomb sites, revives, repairs and purchases with
overlapping targets. Confirm that the highlighted action matches what the
server accepts and that interrupted actions clear their progress.

---

## M145 — Match results and replay highlights

Build on the scoreboard and awards with a match MVP, a personal performance
breakdown and animated XP and challenge progress. Let players revisit replay
highlights after Play of the Game. Offer a **Rematch** button and a way to
return to the lobby with the party intact.

**Verify.** Skip a highlight, cast a vote and try both exits with friends.
Confirm that replaying a highlight or reopening results never awards XP twice.

---

## M146 — Connection reliability and error messages

- Distinguish a full server, an offline server and an incompatible version.
  Offer a next step for each. Extend the update retry countdown to temporary
  disconnects with automatic reconnect, a time limit and a cancel button.
  Preserve settings across updates.
- Reproduce persistent input delay after a client stutter. Measure how
  quickly commands catch up and verify that recovery keeps prediction in
  sync. Give browser players a clear retry when pointer lock fails.
- Monitor uptime for the production client and game server. Alert on
  sustained failures and report recovery.

**Verify.** Simulate each failure, a stalled frame and a version upgrade.
Check reconnect against the existing slot reservation and test outage and
recovery alerts without taking production offline.

---

## M147 — Performance and visual polish

Measure frame times on desktop and in the browser on a detailed map and
in the existing 48-zombie benchmark. Identify the biggest source of slow
frames, address it and publish comparable before-and-after timings.
Review matching screenshots at each quality level for flicker, clipping,
abrupt transitions and hard-to-read effects in busy fights.

**Verify.** Repeat the same camera path and benchmark on the same hardware.
Record median and 95th-percentile frame times alongside the screenshots
and run the browser smoke test.

**Split point.** Measure and improve frame times first, then address the
visual defects found in the comparison.

---

## M148 — Public leaderboard names

Give guests distinct numbered labels in a match. Screen names on join and
apply the same rules to saved leaderboard records before selecting the top
ten. Keep each profile's progress and tell players how to appear on the board.

**Verify.** Reload old scores, check both lobby tabs and the in-game boards,
then earn progress under a custom name on a previously hidden profile.

---

## M149 — Keep automated checks off leaderboards

Reserve one name for automated player connections. Apply the rule to
existing scores as well as future health checks and browser matches.

**Verify.** Load a saved probe score, join with and without a profile,
finish a match and check that a player named Smoke still ranks.

---

## M150 — Turn a landing into a slide

Tap crouch just before landing at speed to slide through a corner. Holding a
direction steers the slide slightly. Jump to leave the slide with the speed you
carried in. An ordinary grounded sprint slide keeps its existing boost.

**Verify.** — Start with a six-tick input window at 60 Hz. Compare a clean
landing, an early press and a held crouch on flat ground, stairs and a slope. The
clean slide should carry more speed through the turn than landing, braking and
accelerating again. It cannot stack the sprint boost, exceed the movement caps or
reset the existing slide cooldown. Holding jump still works.

---

## M151 — Run and shoot a timed course on Pool

Start on the south deck, pass through the west lockers, drop into the main basin
and finish beyond the diving board. Clear three targets along the way. A longer
route gives easy shots. The short route makes you shoot while turning. Start the
clock on crossing the first gate. Restart immediately with the same equipment.

**Verify.** — Use the [existing Pool
layout](https://github.com/YheChen/FPS/blob/1a7864c/docs/maps.md#pool). Verify an
ordinary route is possible without advanced movement. Require every gate and
target. A missed shot costs time through the need to reacquire it. Restart clears
projectiles, reloads, broken cover and target state. Keep the course in practice.

---

## M152 — Race your best clean run

Race a translucent recording of your fastest valid M151 run. At each gate, show
the time gained or lost. Let the player turn the ghost off and keep the timer.

**Verify.** — A faster complete run replaces the old ghost. A shortcut that skips
a gate never does. Ghosts cannot block a shot, interact with the world or affect
movement. Ignore recordings made with incompatible course layouts or movement
rules.

---

## M153 — Kick off a wall once per jump

On a fresh jump press beside a solid vertical wall, push away from it while
retaining some sideways speed. Let players turn a missed landing into a recovery
or cut across an exposed lane. Start on marked practice surfaces so existing
objective maps keep their boundaries.

**Verify.** — Allow one kick before landing, including at corners. Holding jump,
brushing a ladder, clipping a doorway or facing an invisible map boundary never
creates a kick. Verify both the ordinary and shortcut routes on the course. Old
ghosts remain isolated by rules version.

---

## M154 — Prefer respawns behind cover

In FFA and TDM, prefer a clear spawn outside a living opponent's line of fire when
one exists. Within equally safe options, keep the existing distance preference and
use deterministic tie breaking. Keep the separate objective and Duel starts.

**Verify.** — Build a box arena with one far exposed start and one closer
sheltered start. Reverse the cover and repeat. If all starts are visible or
occupied, the player still returns promptly. Compare deaths within two seconds of
spawning against the [current distance
rule](https://github.com/YheChen/FPS/blob/1a7864c/game/server/server_spawns.cpp#L47-L75)
in paired bot runs.

---

## M155 — Switchyard, a compact original arena

Fight around a raised crossing over two intersecting freight lanes. The center
gives a fast route and a long sightline. A low tunnel offers a protected slide. A
marked wall kick reaches a side balcony that also has stairs. Both ends have two
sheltered exits.

**Verify.** — Support Duel, FFA and TDM. Target first sight of an opponent in
roughly four to seven seconds on direct routes. Neither start can shoot into the
other. Verify every route on foot, with bots and with advanced movement. Keep the
arena enclosed, preserve required spawn capacity and generate the map and plan
together.

---

## M156 — Break a Duel stalemate with a capture

In the last part of a tied or unresolved Duel round, activate a small central
capture zone. Win by eliminating the opponent or holding the zone alone for three
consecutive seconds. Contesting stops the capture. Start as an optional Duel rule.

**Verify.** — Verify one player can flush out a hiding opponent. Leaving resets
progress. A simultaneous elimination and capture resolves once, with elimination
first. Preserve ordinary Duel when the option is disabled. Bots must approach or
contest the zone.

---

## M157 — Two against two with mirrored weapons

Both teams get the same weapons for a round and one life per player. Rotate kits
between rounds, swap ends halfway through and use the M156 capture finish. First
team to five rounds wins. A surviving teammate can still win a one-against-two.

**Verify.** — Finish matches with four people or a mixture of people and bots.
Test the last surviving player, simultaneous deaths, spectating a teammate and
reconnecting after elimination. Nobody receives an extra life on rejoin.

---

## M158 — Fire after loading one shotgun shell

Reload one shell at a time. Fire as soon as a shell is available, or keep loading
behind cover. Calibrate the full reload against the [existing six-shell
shotgun](https://github.com/YheChen/FPS/blob/1a7864c/assets/weapons/shotgun.cfg).

**Verify.** — Interrupt before, on and after a shell completes. A weapon switch
keeps inserted shells and cancels unfinished work. Check empty reloads, extended
magazines, faster reloads and delayed confirmations. Other guns keep their current
reload rules.

---

## M159 — Choose a three-round burst rifle

Offer a rifle firing option that trades automatic fire for a compact three-shot
burst followed by a recovery pause. One trigger press commits the burst. Use the
current rifle slot. Let players compare it with the automatic rifle on the range.

**Verify.** — One or two remaining rounds produce a shortened burst. Holding fire
never starts a second burst until release. A swap or death ends it. Every bullet
has its own recoil, ammunition cost, predicted shot and confirmation. Compare
close and midrange effectiveness against the standard rifle before tuning.

---

## M160 — Kick back a live frag

Tap Use beside a loose frag to kick it in the direction you face. The original
fuse keeps running. A cooked grenade gives the defender much less time. Give
higher priority to planting, defusing, reviving and other existing interactions.

**Verify.** — The server checks reach, visibility and timing. Allow one kick per
grenade. Two simultaneous attempts produce a single result. Decide credit
consistently for a returned frag, a self-kill and a teammate caught in the blast.
Smoke and flash grenades keep their current behavior.

---

## M161 — Fight over a single rocket

Place an exposed launcher pickup in the middle of Switchyard for an optional FFA
or TDM ruleset. Each pickup grants exactly one rocket. Spend it on a shot or a
rocket jump to the balcony. After use, return to the previous weapon.

**Verify.** — Both sides can reach it at comparable times. The pickup resolves
once even if two players arrive together. Ammo boxes cannot refill the temporary
launcher. Death clears it. Preserve the original class and leave standard launcher
loadouts unchanged outside this ruleset.

---

## M162 — Bank the tags you carry

In a Kill Confirmed variant, collect up to five enemy tags and carry them to a
marked deposit zone. Only deposited tags score. Death drops carried tags. The
player must choose between a safe deposit now and taking another fight with more
at stake.

**Verify.** — Depositing requires uncontested time in the zone. Verify ownership
after drops, disconnects, simultaneous pickups and a carrier dying on the last
deposit tick. Bots should bank valuable loads and intercept carriers. Ordinary
Kill Confirmed stays available.

---

## M163 — Relay, a neutral flag with passing

Both teams contest a single core in the middle. Carry it into the opposing goal or
pass it along a lane with Use. The carrier can use a sidearm. A teammate can catch
a pass and an opponent can intercept it. Begin on one arena with two bases and a
central marker.

**Verify.** — At all times the core is held, in flight, loose or resetting. Score
only when a living carrier reaches the goal. Verify contested catches,
disconnected carriers, unreachable drops, bot passes and resets after a goal. A
pass cannot go through solid cover.

---

## M164 — Canal Works, an original Relay arena

Put the core on a bridge above a dry channel. A high walk gives long passing
lanes. The low channel gives cover and two ramps back to the goals. A short
wall-kick route offers an intercept. A slower stair route reaches the same
position.

**Verify.** — Run both directions as carrier and defender. Both sides must reach
the opening contest at similar times. No spawn sees the opposing goal. Check bot
navigation, dropped-core recovery and that neither advanced movement nor passing
can escape the map.

---

## M165 — Race the course head to head

Turn M151 into short simultaneous races for two to four players. Players share a
starting signal, run without body blocking and shoot independent copies of the
targets. The first valid finish wins. The server records gate times and determines
the result.

**Verify.** — Test early starts, missed targets, an exact tie, a disconnect and
different network delays. A competitor cannot consume another player's target or
knock them off course. A solo player can still race their M152 ghost.

---

## M166 — Surf physics and practice ramps

Ride a steep bank by strafing toward it. Carry speed along the face, steer through
the air and launch from the lip. Give Surf its own movement rules and a small
enclosed practice space with an easy restart. Keep ordinary movement and modes
unchanged.

**Verify.** Exercise mirrored ramps, entry, seams, a clean exit, landing, speed
limits and repeated runs with the same inputs. Check a normal map and the practice
space on desktop and web.

---

## M167 — Skyline beginner Surf course

Build an original enclosed course above a skyline with a gentle drop, wide banks
and generous landing platforms. Teach both directions and finish with a transfer.
Make it selectable on desktop and web.

**Verify.** Prove the start, both directions, a missed landing and the finish are
playable. Regenerate the course and plan together. Check enclosure and course
loading.

---

## M168 — Surf checkpoints and stage times

Show horizontal speed, elapsed time and stage splits. Activate checkpoints in
order, recover quickly from falls and support explicit stage retry and full
restart. Separate assisted practice from clean times.

**Verify.** Test skipped gates, crossing between ticks, pauses, falls, repeated
triggers and a clean finish. Reset all state on a new run.

---

## M169 — Race your Surf ghost

Save the fastest clean run per course and movement version. Replay it as a
toggleable noninteractive ghost with timing differences at each stage.

**Verify.** Check faster, slower and interrupted runs, a restart, a corrupt save
and a changed course. The ghost cannot change collision or timing.

---

## M170 — Overdrive intermediate Surf course

Build an original enclosed course through sweeping banks, tunnels and precision
transfers. Include stage recovery points and an opportunity to trade safety for a
faster line.

**Verify.** Validate bends and seams at speed, traversal of every stage, misses,
retry and finish. Confirm per-course times and ghosts stay separate.

---

## M171 — Multiplayer Surf races

Race together on Surf courses under a shared start countdown. The server validates
movement, checkpoint order and finish times. Racers cannot block or damage one
another. Offer rematches and keep racing separate from combat stats.

**Verify.** Test two simultaneous racers, early starts, a missed gate, resets,
ties, disconnects, late joins, lag, prediction and replay. Check native and
browser joins.

---

## M172 — Freefall expert Surf course

Build an original enclosed course with vertical drops, long transfers and
difficult shortcuts. Preserve ordered gates on both the standard and faster lines.

**Verify.** Complete both routes, test high-speed collisions and failed landings,
then race on the course with two clients. Verify stage recovery, timings and
ghosts.

---

## M173 — Combat Surf

Add a separate armed Surf ruleset with airborne fights and continuous respawns.
Use a loop of banks, launches, protected starts and places to land. Keep peaceful
racing untouched.

**Verify.** Verify shooting, damage, credit, falling, respawns, end conditions and
rematches with moving players. Compare prediction and replay. Check that race
records never include combat.

---

## M174 — Build Surf courses in the map editor

Place angled Surf ramps, starts, ordered checkpoints, recovery positions and a
finish in the editor. Rotate and resize ramps, test a course, save and reopen it,
then share it through the existing map workflow.

**Verify.** Round-trip a playable course, undo and redo edits, reject unsafe
geometry and invalid gate sequences, load legacy drafts and complete a shared
course with two players.
