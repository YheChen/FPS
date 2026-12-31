# Authoring arenas

A map is a self-contained GLB in metres, with +Y up. Use
`python3 tools/gen_arena.py` to regenerate arena01–04. The server, replay,
practice mode and client use flattened world transforms. Keep the play
area enclosed, including the paths a player can reach by jumping.

| Mesh node name | Drawn | Stops a player | Stops a ray | Can support a nav floor |
| --- | --- | --- | --- | --- |
| `vis_` prefix | yes | no | no | no |
| `col_` prefix | no | yes | yes | yes |
| `clip_` prefix | no | yes | no | no |
| anything else | yes | yes | yes | yes |

Pair a detailed `vis_` model with a simpler `col_` hull. Put the surface on
the **hull material**. Use `clip_` to close a boundary or smooth a snag,
keeping the barrier thin enough that its walls cover the blocked nav cells.
An empty `kill_height` node sets the height in world metres below which
players die and dropped flags return. Omit it for −20 m.

On a material, set `"extras": {"surface": "wood"}`. Unknown names and
duplicate or non-string values fail loading. Materials without the property
use `default`. Multiply distance inside the solid by the cost before
subtracting it from the weapon's penetration budget.

| Surface | Cost per metre |
| --- | ---: |
| glass | 0.2 |
| wood | 0.6 |
| default or metal | 1 |
| dirt | 2 |
| brick | 8 |
| concrete | 12 |

Footsteps read the same surface. Metal and wood have their own sounds.
Other surfaces play the concrete samples. Set `extras.tread` on a material
to override just the footstep sound, such as wood on a structural deck.
The structural surface still controls impacts and penetration.

Metal leaves a metal impact mark. Other materials currently share the
concrete mark. Weapon-specific damage retention and exit limits still apply.

## Materials and lighting

Try `--map maps/showcase.glb --run-seconds 30 --fixed-yaw 0` on the client.
The enclosed rooftop is a practice scene outside the server rotation.

Share one glTF mesh across repeated nodes. On load the client places
opaque and masked pieces into 20 m cells by their world-space centre and
merges each material separately. Culling tests their actual bounds against
each view so a large wall extending beyond its cell remains visible.
`MASK` tests texture alpha times the base factor against `alphaCutoff`
(default 0.5) in both passes. Give `BLEND` panes separate nodes for sorting.
They draw after the sky, back to front, with depth writes disabled, and cast
no shadows. `emissiveFactor` adds light to the material before bloom.

Set `metallicFactor` and `roughnessFactor` in `pbrMetallicRoughness` from
0 to 1. A lower roughness gives sharper highlights and sky reflections.
The kit generator gives pipes a roughness of 0.25, plating 0.38 and
painted metal 0.48. The separate `extras.surface` tag determines impact
marks and bullet penetration.

The active scene can supply any subset of these defaults in `extras`.
Colours are linear RGB in [0, 1]. Sun rays travel along `sun_direction`.
The direction must be nonzero. The sun intensity scales the direct light.

```json
{
  "lighting": {
    "sun_direction": [-0.4, -1.0, -0.3],
    "sun_color": [1.0, 0.97, 0.9],
    "sun_intensity": 1.0,
    "ambient": [0.20, 0.22, 0.26],
    "horizon_color": [0.38, 0.44, 0.54],
    "zenith_color": [0.09, 0.18, 0.40],
    "ground_color": [0.13, 0.13, 0.14],
    "sky_sun_color": [1.0, 0.94, 0.82],
    "fog_density": 0.011,
    "fog_start": 6.0,
    "fog_falloff": 0.17
  }
}
```

Fog takes its colour from the horizon. `fog_start` keeps the first few
metres clear. `fog_density` sets ground-level extinction per metre and
`fog_falloff` controls how fast that density drops with height, also per
metre. Set density to zero for a clear sky. All three values must be
numbers in [0, 65504]. See [rendering](rendering.md#distance-and-height-fog-m88).

Use `KHR_lights_punctual` point and spot lights for fixtures. Spots point
along local −Z. Each frame uses the eight nearest lamps, breaking ties in
node order. Lamp light falls off with squared distance, fades to zero at
the optional range and passes through walls. Only the sun casts shadows.

## Kit layouts

Run `python3 tools/gen_kit_map.py` to write the maps and plans together.
[Dust II](#dust-ii), [Nuketown](#nuketown) and [Mirage](#mirage)
use measured footprints. For Breakwater, Twinspan and Drydock, edit
the text blocks and marker coordinates in `tools/gen_kit_map.py`.
Rows run from north to south and columns from west to east. Each cell is
4 m across. The centre of the grid is (0, 0) in XZ. Add another block of
the same size for each storey, spaced 4.2 m vertically. Leave both cells
over a stair empty. A floor above a room replaces its roof and clips.
Use `signs` to label the walls around a marker on the same floor.

| Cell | Geometry |
| --- | --- |
| `.` | Pavement or an upper deck |
| `_`, space | Empty cell |
| `s` | Support column under a deck |
| `h` | Room with solid exposed walls |
| `d`, `e`, `a` | Room with doors on exposed north/south, east/west or all sides |
| `n`, `w` | Room with windows on exposed north/south or east/west sides |
| `r` | Foundation with a walkable roof |
| `>`, `<`, `^`, `v` | Stairs ascending east, west, north or south into the adjacent `+` |
| `p` | Service unit with collision taken from the kit post's bounds |
| `-`, `&#124;` | East/west or north/south low cover |

The GLB contains one mesh per piece and one palette image. The stair treads
are visual. A closed wedge handles movement and shots. A wall measures
0.24 m through the solid panel, which costs a rifle 2.88 m of penetration.
The perimeter has both physical walls and continuous clips. Kill height
is −6 m. Register any new map in the marker, nav and bot suites.

## Doors, ladders and lifts

Use empty nodes with world-space centres. Set each box's scale to its full
dimensions in metres, with positive values and no rotation or shear. Number
each type consecutively from 0. Leave the space clear of static collision and
visual meshes. The game supplies the door leaf, ladder and platform.

| Node | Optional `extras` | Placement |
| --- | --- | --- |
| `door_0` | `{"metal":true}` for metal, wood by default | Fit the closed leaf inside a doorway. Keep its nearest face at least 4 m from each bomb site. Up to 32 doors fit in a map. |
| `ladder_0` | `{"outward":"+z"}` by default, also `-z`, `+x` or `-x` | Span the space a climber occupies from the lower floor to the upper lip. The direction points from the wall towards the climber. Leave headroom at the top. |
| `lift_0` | Omit | Centre of the platform at the lower stop. Its upper face should be flush with the floor. |
| `lift_0_top` | Omit | Centre of the same platform directly above the lower stop, at the same X and Z. Use a point here. The platform takes its size from `lift_0`. |

Grid layouts in `tools/gen_kit_map.py` take `doors` entries of
`(center, size, metal)`, `ladders` of `(center, size, outward)`
and `lifts` of `(center, size, top)`. See [Twinspan](#twinspan) for a
working example. Its 0.24 m thick lifts have centre heights of −0.12 m
and 4.08 m to match the ground and the 4.2 m deck.

## Zombies markers

Zombies needs player starts, at least one window and at least one horde
spawn in area 0. Use empty glTF nodes in the kit builder. Each group has
its own consecutive indices from 0, shared by all guns in the wall weapon
group. These are the complete `extras` objects for example nodes.

| Node | Example `extras` | Placement | Limit |
| --- | --- | --- | ---: |
| `wallgun_smg_0` | `{"price":400,"ammo_price":200}` | Centre of the outline, slightly in front of the wall, local −Z facing the room | 32 |
| `barrier_0` | `{"price":500}` | Box centre with positive axis-aligned scale in metres, no permanent mesh | 16 |
| `window_0` | `{"area":0}` | Floor below the opening, local −Z facing the room | 16 |
| `zombie_spawn_0` | `{"area":0,"window":0}` | Feet outside a window in the same area | 64 |
| `power` | Omit | Switch face | 1 |
| `perk_hull` | Omit | Centre of the machine controls | 1 per perk |
| `bench` | Omit | Centre of the press | 1 |
| `randomcrate_0` | `{"room":"Dispatch"}` | Centre of the crate, long axis along X | 16 |
| `trap_0` | Omit | Centre and full dimensions of an axis-aligned damage box | 4 |
| `lever_0` | Omit | Handle within reach from safe ground, paired with the same trap index | 4 |
| `beacon` | Omit | Face of the radio that calls the lift | 1 |
| `exfil` | Omit | Centre and full dimensions of the axis-aligned pickup box | 1 |

Use the weapon name from `kWeaponNames` except for the knife. Prices are
whole points from 1 through 9,999,999. Ammo must cost less than the gun.
Area 0 is active from the start. Opening `barrier_N` activates the spawns
in area N + 1. The `window` field always refers to the window's own index.

Leave 1.8 m of width and an opening 0.8–2.4 m above the floor for the
boards. Cover it with a player clip so players can shoot through but stay
inside. Screen each spawn from players and leave a clear approach to
0.55 m outside the window. Keep the landing 1.25 m inside on a walkable
floor. Use `arena.wallgun`, `arena.barrier`, `arena.window` and
`arena.zombie_spawn` as in [Depot](../tools/depot.py).

Use `arena.machine` for chest-height controls, just in front of the solid
cabinet so the player can see and use them. The five perk markers are
`perk_hull`, `perk_ratchet`, `perk_relay`, `perk_pulse` and `perk_hush`.
Include a `power` switch if you place any perks or a bench. Place at
least two docks for a moving crate, starting at `randomcrate_0`. The
optional `room` label takes 1–20 printable ASCII characters. Omit the
entire `extras` object to show the dock number on the HUD.

Use `arena.trap(index, center, size, lever)` for each powered grate.
Start at index zero and include a `power` switch. For an optional way out
use `arena.escape(beacon, center, size)`. Both the beacon and the pickup
box must be present together. Use positive scales in metres for both
kinds of box and keep the lower face 20 cm below the floor so feet on
the seam count. Keep meshes for the painted outlines decorative so they
leave navigation and shots clear. Prices are shared across all maps.

## Cold Store

Run `fps_server --mode zombies --map maps/coldstore.glb` or choose
Cold Store under Zombies. The team starts in Dispatch with two windows
and an SMG on the north wall for 400 points. The first 500 points can
instead open Sorter. Circle its conveyor bank to bring the horde into
a line. A second, longer loop runs around the insulated bins in Freight.

![Cold Store ground floor and loft with gate prices, traps, the beacon and pickup zone](screenshots/coldstore-plan.png)

| Area | Open from | Points | Windows | Wall weapon |
| --- | --- | ---: | ---: | --- |
| Dispatch | Start | 0 | 2 | SMG |
| Sorter | Dispatch | 500 | 1 | Shotgun |
| Freight | Sorter | 850 | 2 | LMG |
| Brine | Sorter | 1,250 | 1 | Sniper rifle |
| Plant and loft | Brine | 1,750 | 2 | Rifle |

Freight and Brine branch off Sorter independently. The Brine pumps split
the approach to Plant. Take the stairs north to reach the loft 4.2 m above
the plant floor. Watch the west wall on both levels. A separate exterior
lane feeds each window, including the one on the upper walkway.

Use the switch on the east wall of the loft to turn on power for the
whole team. The lamp below each control changes from red to green.
Each player can own four perks. Going down costs the newest one.

| Machine | Room | Points | Effect |
| --- | --- | ---: | --- |
| Hull | Sorter | 1,000 | 50 extra health |
| Ratchet | Brine | 750 | 30% shorter reloads |
| Relay | Freight | 600 | Revive an ally in 1.5 seconds |
| Pulse | Plant | 1,250 | 25% higher fire rate |
| Hush | Loft | 900 | Zombies wait half a second longer before attacking |
| Bench | Loft | 2,500 | Double the held gun's damage and add 50% magazine capacity, rounded up |

A violet finish marks an upgraded gun. Each gun can be upgraded once.
The crate works even with the power off. Spend 650 points for a random
gun, including a chance at the rocket launcher, which no wall sells.
It starts in Dispatch (C1). After four draws across the team, the crate
moves to another dock. Check the HUD for the room and remaining draws.
The other docks are in Sorter (C2), Freight (C3) and Plant (C4).

These native views use `--screenshot-marker` with yaw and pitch both set to
zero radians. Each camera faces north.

| Area | Marker | Native view |
| --- | --- | --- |
| Dispatch | `preview_0` | [Shutters and wall weapon](screenshots/coldstore/0.webp) |
| Sorter | `preview_1` | [Conveyor bank](screenshots/coldstore/1.webp) |
| Freight | `preview_2` | [Insulated bins](screenshots/coldstore/2.webp) |
| Brine | `preview_3` | [Pumps](screenshots/coldstore/3.webp) |
| Plant | `preview_4` | [Stairs](screenshots/coldstore/4.webp) |
| Loft | `preview_5` | [Upper landing](screenshots/coldstore/5.webp) |

For close views use `--fixed-pitch -0.1` and `--fixed-yaw 0` with
`preview_hull`, `preview_ratchet`, `preview_relay`, `preview_pulse`,
`preview_hush` or `preview_crate`. Use `--fixed-yaw 1.57079633` for
`preview_power` and `preview_bench` on the east wall of the loft.

The two electric grates cover the south side of Sorter and the west
aisle of Freight. Once the power is on, use the coral handle beside a
grate to spend 500 points. Keep clear of the marked floor for six
seconds. Each grate then needs 30 seconds to recharge.

From round 15, call the freight lift for 3,000 points at the mint radio
to the right of the Dispatch SMG. Survive for 90 seconds. Stand inside
the 6 × 6 m square beneath the hatch at (−14, 0, 10) when the cables
arrive. Dispatch stays accessible with every gate closed, so any team
can reach the pickup. Guard both windows and the Sorter entrance.

The native preview views use yaw zero and pitch −0.31 for
`preview_trap` and −0.27 for `preview_exfil`.

Run `python3 tools/gen_kit_map.py coldstore` to rebuild both files from
[the layout](../tools/coldstore.py). Cold Store uses the existing
[CC0 Kenney Building Kit](../tools/kits/kenney-building-kit/README.md).
The generator pairs its stair mesh with a closed wedge, and uses cool
point lights under fluorescent strips and amber lights over the gates.

## Depot

Use `--mode zombies --map maps/depot.glb` to try the two loading bays.
Dispatch has an SMG for 400 and a shotgun for 500. Open the gate for 500
to reach the LMG in Storage for 1,200. Each wall refills that weapon for
half its purchase price. The gate also brings a second window into play.

![Depot with its eight starts, wall weapons and two loading bays](screenshots/depot-plan.png)

Run `python3 tools/gen_kit_map.py depot` to regenerate the GLB and plan.
The walls, lamps, floors and service units use the
[CC0 Kenney Building Kit](../tools/kits/kenney-building-kit/README.md).

## Breakwater

The east and west stairs rise 4.2 m to the central platform. The amber
door frames mark routes through buildings. A and B mark the north and
south lanes, with Search sites outside the eastern buildings. On this
single-layer layout, a sealed warehouse ceiling faces down and clips keep
players off it. The central roof sits over a solid foundation.
The Hardpoint rotation follows Domination points B, A and C.

![Plan of Breakwater](screenshots/breakwater-plan.png)

These native views use `--screenshot-marker` and `--fixed-yaw`. Angles are in radians.

| Marker | Yaw | Pitch | Native view |
| --- | ---: | ---: | --- |
| `spawn_0` | 0.92 | -0.045 | [Open](screenshots/breakwater/spawn_0.webp) |
| `spawn_1` | 2.11 | -0.045 | [Open](screenshots/breakwater/spawn_1.webp) |
| `spawn_2` | 0.97 | -0.045 | [Open](screenshots/breakwater/spawn_2.webp) |
| `spawn_3` | 2.18 | -0.045 | [Open](screenshots/breakwater/spawn_3.webp) |
| `spawn_4` | -0.95 | -0.045 | [Open](screenshots/breakwater/spawn_4.webp) |
| `spawn_5` | -2.16 | -0.045 | [Open](screenshots/breakwater/spawn_5.webp) |
| `spawn_6` | -0.98 | -0.045 | [Open](screenshots/breakwater/spawn_6.webp) |
| `spawn_7` | -2.13 | -0.045 | [Open](screenshots/breakwater/spawn_7.webp) |
| `flag_a` | 1.57 | -0.045 | [Open](screenshots/breakwater/flag_a.webp) |
| `flag_b` | -1.57 | -0.045 | [Open](screenshots/breakwater/flag_b.webp) |
| `point_0` | 2.9 | -0.045 | [Open](screenshots/breakwater/point_0.webp) |
| `point_1` | 1.98 | -0.23 | [Open](screenshots/breakwater/point_1.webp) |
| `point_2` | -0.24 | -0.045 | [Open](screenshots/breakwater/point_2.webp) |
| `site_a` | -1.89 | -0.045 | [Open](screenshots/breakwater/site_a.webp) |
| `site_b` | -1.25 | -0.045 | [Open](screenshots/breakwater/site_b.webp) |

## Layered navigation

Put markers at foot height on the intended floor. The server samples
collision triangles at 0.5 m intervals, keeps each surface with standing
clearance and checks the space a capsule needs. Neighbours must be within
0.4 m of rise or fall. For an upper walkway, provide stairs or a smooth
collision ramp, including a landing at both ends. A marker directly above a
bot still needs a route to its own floor.

Run `build/debug/tests/engine_tests '[nav][regression]'` for grid build
times and retained bytes. The fixture compares representative spawn, pickup
and objective paths against the single-floor builder. Grid budgets on the
local release build are 20 ms elapsed, 8 MiB peak heap and 4 MiB retained
per arena. Measure the builder alone, after loading the GLB.

## Twinspan

The bases and four staircases mirror across the middle of the yard.
Two bridges link the control rooms above the warehouses. Take the stairs
to reach A or C, or run the flags under the bridges past B. The outer
lanes offer long sightlines. Health sits on the bridges, armour below.

Each warehouse has a wooden south door and a metal north door. Face a
door within 2 m and tap **Use** to open or close it. The east and west
entrances remain open. Face the ladder on the south wall and move forward
to climb, back to descend or jump to let go. The north lift waits two
seconds at each stop and takes three seconds to travel between floors.

Twinspan has no bomb sites. The hills rotate B, A, C.

![Plan of Twinspan](screenshots/twinspan-plan.png)

For a close view, use `--screenshot-marker`, `--fixed-yaw` and
`--fixed-pitch` with these angles in radians.

| View | Marker | Yaw | Pitch |
| --- | --- | ---: | ---: |
| West wooden door | `preview_0` | 0 | 0.03 |
| East lift | `preview_1` | 3.14159265 | 0.09 |
| West ladder | `preview_2` | 0 | 0.09 |

These native views use `--screenshot-marker` and `--fixed-yaw`. Angles are in radians.

| Marker | Yaw | Pitch | Native view |
| --- | ---: | ---: | --- |
| `spawn_0` | 0.93 | -0.045 | [Open](screenshots/twinspan/spawn_0.webp) |
| `spawn_1` | 2.18 | -0.045 | [Open](screenshots/twinspan/spawn_1.webp) |
| `spawn_2` | 1.47 | -0.045 | [Open](screenshots/twinspan/spawn_2.webp) |
| `spawn_3` | 1.68 | -0.045 | [Open](screenshots/twinspan/spawn_3.webp) |
| `spawn_4` | -0.93 | -0.045 | [Open](screenshots/twinspan/spawn_4.webp) |
| `spawn_5` | -2.18 | -0.045 | [Open](screenshots/twinspan/spawn_5.webp) |
| `spawn_6` | -1.47 | -0.045 | [Open](screenshots/twinspan/spawn_6.webp) |
| `spawn_7` | -1.68 | -0.045 | [Open](screenshots/twinspan/spawn_7.webp) |
| `flag_a` | 1.3 | -0.045 | [Open](screenshots/twinspan/flag_a.webp) |
| `flag_b` | -1.83 | -0.045 | [Open](screenshots/twinspan/flag_b.webp) |
| `point_0` | 1.32 | -0.045 | [Open](screenshots/twinspan/point_0.webp) |
| `point_1` | 1.14 | -0.045 | [Open](screenshots/twinspan/point_1.webp) |
| `point_2` | -1.74 | -0.045 | [Open](screenshots/twinspan/point_2.webp) |

## Drydock

Site A is on the north loading platform, 4.2 m above a through route.
Reach it by the west catwalk, the east stairs or the stairs from mid.
Site B is inside the southeast warehouse on the ground floor. Attackers
start west of the sites in both halves. Drydock supports every mode except Domination. The hills rotate from
mid to A and then B. Its flags define the Search spawn sides. It has no pickups.

To check the opening race, run
`build/debug/tests/engine_tests "every Drydock defender*"`. It measures
the horizontal distance along a route from all 16 starts to each site and
divides by sustained sprint speed (9.3 m/s). The test compares the
slowest defender with the fastest attacker. These estimates exclude
acceleration, player interference and gunfights.

![Plan of Drydock](screenshots/drydock-plan.png)

These native views use `--screenshot-marker` and `--fixed-yaw`. Angles are in radians.

| Marker | Yaw | Pitch | Native view |
| --- | ---: | ---: | --- |
| `spawn_0` | 1.22 | -0.045 | [Open](screenshots/drydock/spawn_0.webp) |
| `spawn_1` | 1.16 | -0.045 | [Open](screenshots/drydock/spawn_1.webp) |
| `spawn_2` | 2.19 | -0.045 | [Open](screenshots/drydock/spawn_2.webp) |
| `spawn_3` | 1.82 | -0.045 | [Open](screenshots/drydock/spawn_3.webp) |
| `spawn_4` | -2.14 | -0.045 | [Open](screenshots/drydock/spawn_4.webp) |
| `spawn_5` | -0.85 | -0.045 | [Open](screenshots/drydock/spawn_5.webp) |
| `spawn_6` | -1.39 | -0.045 | [Open](screenshots/drydock/spawn_6.webp) |
| `spawn_7` | -1.05 | -0.045 | [Open](screenshots/drydock/spawn_7.webp) |
| `flag_a` | 1.05 | -0.045 | [Open](screenshots/drydock/flag_a.webp) |
| `flag_b` | -2.37 | -0.045 | [Open](screenshots/drydock/flag_b.webp) |
| `site_a` | -1.43 | -0.045 | [Open](screenshots/drydock/site_a.webp) |
| `site_b` | 0.78 | -0.045 | [Open](screenshots/drydock/site_b.webp) |

## Dust II

Try `--map maps/dust2.glb --mode search --bots 5` on the native client.
Take Long Doors and turn north for the open approach to A, or climb
Catwalk and the Short stairs. From Outside Tunnels, go through Upper
Tunnels to B or take Lower Tunnels to Mid. Defenders can cross beneath
Short on their way between A and B. The two teams exchange starting
areas after round six. The Hardpoint order is Mid, A, B. There are no
pickup or Domination markers.

![Dust II with the two sites, all 16 starts, tunnel roofs and elevated routes](screenshots/dust2-plan.png)

### From the callout plan to the map

The reference was the supplied 225 × 225 **Dust 2 Callouts** PNG
(SHA-256 `ec89651967cc91eef01a6979548323dfe3227fa3bd9223ec52ae19583013bcb9`).
North is up. One source pixel represents 0.42 m on either axis. Pixel
(112, 124) is the world origin. East adds X and south adds Z. The outer
clip spans 84 × 80.64 m. The [layout](../tools/dust2.py) stores the
coordinates so `python3 tools/gen_kit_map.py dust2` regenerates both the
GLB and this plan without the source image.

The image gives relative positions. We chose the scale and heights for
the game's sprint speed and standing clearance. Walls follow rectangular
footprints, with gaps 2.52–2.94 m wide at B, Mid and Long Doors. The
doors stay open. Catwalk rises to 2.1 m. Short stairs lead to the 4.2 m
deck and A Ramp descends to Long. Hatching marks the covered passages,
including CT Spawn under the deck. The Pit and Car labels mark recesses.
Crates provide cover in place of vehicles. The palette, buildings and
props come from the project's procedural materials and CC0 kits.

Run `build/debug/tests/engine_tests "*Dust II*"` to check the routes,
the 40.74 m sightline up Long, the [opening race](#drydock), a six-bot
plant, the side swap and full FFA and TDM lobbies. Times use route length
and a constant 9.3 m/s sprint.

| Site | Attackers | Defenders | Minimum defender lead |
| --- | ---: | ---: | ---: |
| A | 8.22–9.46 s | 3.88–4.89 s | 3.33 s |
| B | 8.37–9.13 s | 3.33–4.33 s | 4.04 s |

### Native views

Use `--screenshot-marker`, `--fixed-yaw` and `--fixed-pitch` with these
angles in radians. The camera angles show the approaches from each start.
Player input controls the view during play.

| Marker | Yaw | Pitch | Native view |
| --- | ---: | ---: | --- |
| `spawn_0` | -1.92 | 0.13 | [Open](screenshots/dust2/spawn_0.webp) |
| `spawn_1` | 1.64 | 0.015 | [Open](screenshots/dust2/spawn_1.webp) |
| `spawn_2` | 0.89 | 0.025 | [Open](screenshots/dust2/spawn_2.webp) |
| `spawn_3` | -0.23 | -0.045 | [Open](screenshots/dust2/spawn_3.webp) |
| `spawn_4` | -1.72 | -0.045 | [Open](screenshots/dust2/spawn_4.webp) |
| `spawn_5` | 1.76 | -0.045 | [Open](screenshots/dust2/spawn_5.webp) |
| `spawn_6` | -1.34 | -0.045 | [Open](screenshots/dust2/spawn_6.webp) |
| `spawn_7` | 1.72 | 0.01 | [Open](screenshots/dust2/spawn_7.webp) |
| `spawn_8` | -1.12 | -0.045 | [Open](screenshots/dust2/spawn_8.webp) |
| `spawn_9` | 1.15 | -0.045 | [Open](screenshots/dust2/spawn_9.webp) |
| `spawn_10` | -1.49 | -0.045 | [Open](screenshots/dust2/spawn_10.webp) |
| `spawn_11` | 0.84 | -0.045 | [Open](screenshots/dust2/spawn_11.webp) |
| `spawn_12` | -1.5 | -0.045 | [Open](screenshots/dust2/spawn_12.webp) |
| `spawn_13` | -1.23 | -0.045 | [Open](screenshots/dust2/spawn_13.webp) |
| `spawn_14` | 2.35 | -0.015 | [Open](screenshots/dust2/spawn_14.webp) |
| `spawn_15` | -1.89 | -0.045 | [Open](screenshots/dust2/spawn_15.webp) |
| `site_a` | -0.3 | 0.095 | [Open](screenshots/dust2/site_a.webp) |
| `site_b` | -0.35 | 0.085 | [Open](screenshots/dust2/site_b.webp) |

## Nuketown

Start a five-bot match with
`./build/debug/game/fps_client --map maps/nuketown.glb --bots 5`.
The yellow house faces east and the aqua house faces west. To get upstairs,
enter from the kitchen and take the inside stairs, or climb from the yard
to the back deck. The upstairs windows look across the vehicles at each
other. Downstairs, take the garages to flank or cross the truck bed through
the side openings. The bus blocks fire across the southern lane.

![Street, starts, objectives and upper floors of Nuketown](screenshots/nuketown-plan.png)

**How the layout was measured.** The supplied 2048 × 2048 overhead image
has no scale or floor heights. With north up, each source pixel represents
6 cm. Pixel (1024, 1068) is the world origin, with +X right and +Z down.
The 23 fence segments enclose a 97.68 × 42.18 m footprint. The plan sets
the house angles, opposite garage wings, open yards and vehicle positions.
The room divisions, 3.6 m storeys, 3.2 m truck passage, cover heights,
starts and objectives are gameplay choices. The generator uses the CC0
Kenney stairs over smooth ramps and builds the other pieces procedurally.

**Routes.** Each yard has eight starts and a flag. Domination runs from
the yellow garage through the street to the aqua garage. Hardpoint starts
at point 1 and moves to yellow upstairs, then aqua upstairs. In Search,
attackers take the west starts. A is by the northeast shed and B is at
the bend by the truck. Run
`build/debug/tests/engine_tests "every Nuketown defender*"` to measure
the opening sprint from each start, using the same method as Drydock.

| Search site | Attacker sprint | Defender sprint | Minimum defender lead |
| --- | ---: | ---: | ---: |
| A | 7.07–7.69 s | 1.17–2.09 s | 4.99 s |
| B | 4.99–5.73 s | 2.82–3.60 s | 1.39 s |

**Regeneration.** Edit the survey points in [nuketown.py](../tools/nuketown.py).
The [houses](../tools/nuketown_houses.py) and [vehicles](../tools/nuketown_vehicles.py)
are in local metres. Run `python3 tools/gen_kit_map.py nuketown` to rebuild
the 603,116-byte GLB and its plan. The web client fetches the map on demand.

![The yellow house, open garage and Nuketown sign from the street](screenshots/nuketown/point_1.webp)

To reproduce these views, pass the marker to `--screenshot-marker` and
the angles in radians to `--fixed-yaw` and `--fixed-pitch`.

| Native view | Marker | Yaw | Pitch |
| --- | --- | ---: | ---: |
| [Yellow yard](screenshots/nuketown/spawn_2.webp) | `spawn_2` | 1.36 | 0.15 |
| [Aqua yard](screenshots/nuketown/spawn_5.webp) | `spawn_5` | -1.61 | 0.14 |
| [Yellow garage](screenshots/nuketown/point_0.webp) | `point_0` | 1.39 | 0.02 |
| [Yellow front door](screenshots/nuketown/point_1.webp) | `point_1` | -1.12 | 0.15 |
| [North sign and tower](screenshots/nuketown/north.webp) | `point_1` | -0.48 | 0.04 |
| [Aqua garage](screenshots/nuketown/point_2.webp) | `point_2` | -1.72 | 0.10 |
| [Yellow upstairs](screenshots/nuketown/hill_1.webp) | `hill_1` | 1.63 | -0.05 |
| [Aqua upstairs](screenshots/nuketown/hill_2.webp) | `hill_2` | -1.72 | -0.08 |
| [Northeast shed](screenshots/nuketown/site_a.webp) | `site_a` | -2.36 | 0.08 |
| [Bus and truck](screenshots/nuketown/site_b.webp) | `site_b` | -1.22 | 0.08 |

## Mirage

Select **Play vs Bots**, choose **Mirage** and start Search & Destroy.
The native client accepts `--map maps/mirage.glb --mode search --bots 5`.
A server can use `--map maps/mirage.glb --mode search --bots 6`.

![Mirage with its 16 starts, plant sites and overlapping passages](screenshots/mirage-plan.png)

- **A** — turn south from T Spawn. A Ramp enters beside Tetris. Palace
  gives a view over the site and a drop from the balcony.
  Defenders have the shorter approach through Ticket.
- **B** — head north past Side Alley. Follow the upper route through
  Apartments and drop from its windows or descend by the van. Look for
  the green canopy. Defenders can take Market directly from CT Spawn.
- **Mid** — face the blue Window building. Connector on the left climbs
  to Jungle and A Stairs. The catwalk on the right leads to Short and B.
  Underpass runs beneath Short to the stairs into Apartments.

The Hardpoint order is Mid, A, B. Team bases also support CTF and keep
attackers and defenders on their own sides at the Search halftime swap.
Use the buy phase for supplies. The map has no pickups or Domination points.

### Regenerating Mirage

Run `python3 tools/gen_kit_map.py mirage` to regenerate both files.
The [layout](../tools/mirage.py) stores the routes from the supplied
1024 × 714 overview. Each pixel corresponds to 0.11 m. Pixel (520, 360)
maps to world XZ (0, 0), with east along +X and south along +Z.
The outside clips enclose 92.4 × 80.08 m. Rectangular street sections
approximate the diagonal edges. Heights and ramp lengths suit this game's
movement. The main upper floor is 3.6 m high, with a 1.65 m turn at A Ramp.

The generator combines adjoining sections into floors and walls. Where two
paths overlap it leaves standing room below the upper slab. Stairs use
sloped collision so bots and players can take the same route. The arches,
plaster, paving and wood textures are procedural. Props come from the
[Building Kit](../tools/kits/kenney-building-kit/) and
[Pirate Kit](../tools/kits/kenney-pirate-kit/).

### Opening routes

`build/debug/tests/engine_tests "*Mirage*"` measures the horizontal length
of the bot route from each start to each plant marker. At a sustained
9.3 m/s sprint, the last defender can reach either site before the first
attacker. These estimates exclude combat, acceleration and jumps.

| Site | Attackers | Defenders | Smallest defender lead |
| --- | ---: | ---: | ---: |
| A | 6.55–7.57 s | 2.86–3.71 s | 2.85 s |
| B | 10.46–11.39 s | 5.19–5.61 s | 4.84 s |

### Views from the map

Use `--screenshot-marker`, `--fixed-yaw` and `--fixed-pitch` to reproduce
the following native views. Angles are in radians.

| View | Marker | Yaw | Pitch |
| --- | --- | ---: | ---: |
| [T Spawn toward Side Alley](screenshots/mirage/spawn_6.webp) | `spawn_6` | 0 | 0 |
| [CT Spawn toward Market](screenshots/mirage/flag_b.webp) | `flag_b` | 0.04 | 0.05 |
| [Mid toward Window](screenshots/mirage/hill_0.webp) | `hill_0` | −1.31 | 0.10 |
| [A toward Stairs and Ramp](screenshots/mirage/site_a.webp) | `site_a` | 0.26 | 0.08 |
| [B toward Apartments and Short](screenshots/mirage/site_b.webp) | `site_b` | 0.64 | 0.08 |

## Pool

![Looking north over the main pool from the south deck](screenshots/pool/deck.webp)

Pool follows the supplied top-down layout. The red locker room is west,
the blue one east. Both open onto the white deck and the long passage
behind the diving board. The smaller pool holds a large health pickup.
The other large health pickup sits halfway down the south passage.

The 8 × 12 m main pool drops 1.2 m below the deck. Either end has six
20 cm rises, with exits on both sides of the board. Players and bots
walk on the same submerged tiles. The translucent water has no collision
and does not affect shots. The northern plunge pool is one step deep.

- **CTF** puts each flag behind the long bank of lockers.
- **Domination** puts A and C by the lockers and B in the main pool.
  **Hardpoint** visits B, A and C in that order.
- **Search** puts A beside the plunge pool and B on the south deck.

![Map of Pool with starts, pickups and objectives](screenshots/pool-plan.png)

Run `python3 tools/gen_arena.py --map pool` to regenerate the GLB and the
plan together. The layout and procedural textures live in
[`tools/pool.py`](../tools/pool.py). The plan uses the collision boxes
and markers, omitting overhead and decorative meshes. The deck screenshot
uses `--screenshot-marker site_b --fixed-yaw -0.46 --fixed-pitch -0.18`.

Try a local match with
`./build/debug/game/fps_client --map maps/pool.glb --mode domination --bots 7`.
For online rooms include `maps/pool.glb:domination` in the server's
`--maps` list.

## Surf Lab

![Top view and bank cross section](screenshots/surf-lab-plan.png)

Run `python3 tools/gen_surf.py` to regenerate the practice space and its
plan together. Two mirrored 60° banks face the central channel. A flat
deck at 20.5 m gives you a run-up. The green stripes on the lower deck
mark the landing. The walls and ceiling continue above the parapets to
contain fast launches. Passing below 1 m triggers a retry.

Start on the right. Sprint to the line, let go of Forward as you leave the
deck, and hold Right toward the bank. Ease back toward the middle at the
end. Mirror the inputs for the left bank. Use resets your run.

## Skyline

![Skyline launch decks, banks and transfer](screenshots/surf-skyline-plan.png)

Choose **Surf → Skyline** in the lobby or open [Skyline in the
browser](https://fps.yanzhenchen.ca/?surf=skyline). On desktop, use
`fps_client --surf --map maps/surf_skyline.glb`. The course starts 74 m
above the basin. Sprint off the first roof, release Forward and hold
Right toward the blue bank. Coast off its end onto the next roof.
Sprint through the landing and repeat on the left with the orange bank.
For the last stretch, change from Right to Left as you leave the blue
bank. Catch the orange face and coast down to the finish.

Run `python3 tools/gen_surf.py` to rebuild the courses and their plans.
Keep each numbered landing on a flat deck with space to run up to the
next drop. Place empty nodes named `surf_gate_0`, `surf_gate_1` and so on
at foot height, in route order. The last is the finish. There can be up
to 32 gates. Each target extends 5 m from its centre horizontally, with
1 m of vertical tolerance and a ground contact requirement. The city
outside the enclosure is scenery. Falling below 5 m resets the rider.

### Timing a run

The first move or jump starts the clock. Touch each green pad in order
and stay on the deck until the next stage appears. Pausing stops the
clock. A fall returns you to the last pad you reached. Use **R** to retry
that stage, including the final transfer after a finish. Either recovery
marks the run **assisted** and restores the time at the previous gate.
Use **E** to start a fresh clean attempt. The equivalent controller inputs
are tap and hold on Interact. Touch has separate stage and restart buttons.
Surf Lab is untimed.

### Racing a personal best

Finish a timed course without falling or retrying a stage. On the next
run a ghost follows your fastest clean line. Use the grenade control to
hide or show it. A negative split difference means you reached that gate
sooner. Toggle the ghost off if you want just the timing comparison.

The browser keeps each best in local storage. Desktop saves one
`fps_surf_*.ghost` file per course revision and movement version in the
client's user data folder. Changing a course's path or contents starts a
new record. For a Surf physics or timing change, increment
`kSurfMovementVersion` in `game/shared/surf_ghost.h`. The ghost records
positions and headings ten times a second for up to ten minutes. Times
still use simulation ticks. A rider can pass through the ghost, which
has no controller and never sends network messages.
