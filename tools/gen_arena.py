#!/usr/bin/env python3
"""Generates the multiplayer maps in assets/maps/.

Pure-python GLB (glTF 2.0 binary) writer: no external dependencies, so the
maps can be regenerated anywhere. Each map is built from boxes, with the
UVs of textured faces scaled to WORLD size - that keeps texel density
constant, instead of stretching one 0..1 UV square across a 40 m floor.

Textures are embedded in the .glb as PNG buffer views, so each map is a
single self-contained file. Albedo and normal maps from tools/gen_textures.py
cost once per map that uses them, plus once loose under assets/textures/.
The showcase adds a procedural chain-link tile directly to its .glb.
Traversal signs are generated only where used.

Conventions: meters, +Y up, -Z forward (glTF standard). Floor top at y = 0.
Every layout must be fully enclosed by walls.

Each layout supplies boxes for collision and named, empty nodes for gameplay.
Marker translations are world positions at the player's feet except for
breakables, whose translations give the centre of the piece.

* `spawn_N` gives a player spawn, numbered from zero. Keep the first eight
  starts in order and space all sixteen at least two metres apart.
* `flag_a` and `flag_b` are the two flag bases.
* `point_0`, `point_1` and `point_2` are Domination points A, B and C.
* `hill_N` gives a Hardpoint zone. Number 2 to 16 hills from zero without
  gaps, in the order they go live.
* `site_a` and `site_b` are the two bomb sites.
* `pickup_<kind>_<n>` places a `small_health`, `large_health`, `armor` or
  `ammo` pickup. Number all pickups together from zero without gaps, up to
  16 per map. The number identifies its timer in the network snapshot.
* `jumppad_N` launches toward `jumppad_N_target`. The pair
  `teleport_N_in` and `teleport_N_out` defines a one-way shortcut. The exit
  looks down local -Z. Number each kind from zero without gaps.
* `glass_N` and `crate_N` share indices 0 to 63 without gaps. Scale gives
  the full dimensions of an axis-aligned box. Never emit a static mesh for it.

Usage:
    python3 tools/gen_arena.py                    # regenerate every map
    python3 tools/gen_arena.py --map arena02      # just one
    python3 tools/gen_arena.py --map pool         # arena and tactical plan
    python3 tools/gen_arena.py --map showcase     # rooftop practice range
    python3 tools/gen_arena.py --map arena01 --out /tmp/a.glb
"""

import argparse
import json
import math
import struct
import sys
import zlib
from pathlib import Path

import pool
from gen_textures import png_bytes

# Texels per meter: how densely textures tile across surfaces.
TEXTURE_SCALE = 0.5

# name -> (albedo file, normal map file, base color factor)
MATERIALS = [
    ("mat_floor", "concrete.png", "concrete_normal.png", [0.85, 0.85, 0.88, 1.0]),
    ("mat_wall", "wall.png", "wall_normal.png", [0.9, 0.88, 0.85, 1.0]),
    ("mat_pillar", "metal.png", "metal_normal.png", [0.85, 0.9, 1.0, 1.0]),
    ("mat_platform", "platform.png", "platform_normal.png", [0.9, 1.0, 0.9, 1.0]),
]

# arena01 - a symmetric 40x40 box around a raised centre platform. Fights
# converge on the middle, which is the highest ground and the most exposed.
#
# (name, material, translation, scale, rotation_z_degrees|None)
ARENA01_BOXES = [
    ("floor", "mat_floor", (0, -0.5, 0), (40, 1, 40), None),
    ("wall_north", "mat_wall", (0, 2, -20.5), (42, 4, 1), None),
    ("wall_south", "mat_wall", (0, 2, 20.5), (42, 4, 1), None),
    ("wall_east", "mat_wall", (20.5, 2, 0), (1, 4, 42), None),
    ("wall_west", "mat_wall", (-20.5, 2, 0), (1, 4, 42), None),
    ("pillar_ne", "mat_pillar", (8, 1.5, -8), (2, 3, 2), None),
    ("pillar_nw", "mat_pillar", (-8, 1.5, -8), (2, 3, 2), None),
    ("pillar_se", "mat_pillar", (8, 1.5, 8), (2, 3, 2), None),
    ("pillar_sw", "mat_pillar", (-8, 1.5, 8), (2, 3, 2), None),
    ("platform_center", "mat_platform", (0, 0.75, 0), (6, 1.5, 6), None),
    ("ramp_east", "mat_ramp", (4.8, 0.65, 0), (4.2, 0.3, 3), -16),
    ("ramp_west", "mat_ramp", (-4.8, 0.65, 0), (4.2, 0.3, 3), 16),
    ("cover_n", "mat_pillar", (0, 0.6, -13), (5, 1.2, 1.2), None),
    ("cover_s", "mat_pillar", (0, 0.6, 13), (5, 1.2, 1.2), None),
]

ARENA01_SPAWNS = [
    (15, 0.1, 15), (-15, 0.1, 15), (15, 0.1, -15), (-15, 0.1, -15),
    (0, 0.1, 16), (0, 0.1, -16), (16, 0.1, 0), (-16, 0.1, 0),
    (17, 0.1, 7), (-17, 0.1, 7), (17, 0.1, -7), (-17, 0.1, -7),
    (7, 0.1, 17), (-7, 0.1, 17), (7, 0.1, -17), (-7, 0.1, -17),
]

ARENA01_MARKERS = [
    ("flag_a", (-18, 0, 0)),
    ("flag_b", (18, 0, 0)),
    ("point_0", (-12, 0, -10)),
    ("point_1", (0, 1.5, 0)),
    ("point_2", (12, 0, 10)),
    ("hill_0", (0, 1.5, 0)),
    ("hill_1", (-12, 0, -10)),
    ("hill_2", (12, 0, 10)),
    ("site_a", (10, 0, -10)),
    ("site_b", (10, 0, 10)),
    ("pickup_armor_0", (-12, 0, -6)),
    ("pickup_armor_1", (12, 0, 6)),
    ("pickup_small_health_2", (-14, 0, 8)),
    ("pickup_small_health_3", (14, 0, -8)),
    ("pickup_large_health_4", (-5, 0, -12)),
    ("pickup_large_health_5", (5, 0, 12)),
    ("pickup_ammo_6", (-7, 0, 4)),
    ("pickup_ammo_7", (7, 0, -4)),
]

# arena02 - a 48x32 hall with the high ground pushed to opposite ENDS instead
# of the middle. That inverts arena01's shape of fight: holding height means
# giving up the centre rather than owning it, and the long axis gives the
# sniper sightlines arena01 never has.
#
# Each platform is reached by two ramps, so a defender cannot cover the only
# way up; the staggered cover down the middle is what makes crossing the open
# span survivable.
ARENA02_BOXES = [
    ("floor", "mat_floor", (0, -0.5, 0), (48, 1, 32), None),
    ("wall_north", "mat_wall", (0, 2, -16.5), (50, 4, 1), None),
    ("wall_south", "mat_wall", (0, 2, 16.5), (50, 4, 1), None),
    ("wall_east", "mat_wall", (24.5, 2, 0), (1, 4, 34), None),
    ("wall_west", "mat_wall", (-24.5, 2, 0), (1, 4, 34), None),
    # The two galleries. They stop short of the north/south walls, leaving a
    # ground-level lane behind each one to flank along.
    ("platform_east", "mat_platform", (19, 0.75, 0), (10, 1.5, 20), None),
    ("platform_west", "mat_platform", (-19, 0.75, 0), (10, 1.5, 20), None),
    # Same geometry as arena01's ramps, which are known to be climbable: the
    # top surface lands ~0.13 m under the platform lip, well inside step
    # height. Sign of the rotation is what decides which end is the high one.
    ("ramp_east_n", "mat_ramp", (12, 0.65, -6), (4.2, 0.3, 3), 16),
    ("ramp_east_s", "mat_ramp", (12, 0.65, 6), (4.2, 0.3, 3), 16),
    ("ramp_west_n", "mat_ramp", (-12, 0.65, -6), (4.2, 0.3, 3), -16),
    ("ramp_west_s", "mat_ramp", (-12, 0.65, 6), (4.2, 0.3, 3), -16),
    ("pillar_n", "mat_pillar", (0, 1.5, -12), (2, 3, 2), None),
    ("pillar_s", "mat_pillar", (0, 1.5, 12), (2, 3, 2), None),
    ("cover_centre", "mat_pillar", (0, 0.6, 0), (3, 1.2, 3), None),
    ("cover_nw", "mat_pillar", (-6, 0.6, -8), (4, 1.2, 1.2), None),
    ("cover_ne", "mat_pillar", (6, 0.6, -8), (4, 1.2, 1.2), None),
    ("cover_sw", "mat_pillar", (-6, 0.6, 8), (4, 1.2, 1.2), None),
    ("cover_se", "mat_pillar", (6, 0.6, 8), (4, 1.2, 1.2), None),
]

# Four on the galleries, four near the middle and eight in the ground-level
# lanes between the gallery edges at z = +-10 and the walls at +-16.
ARENA02_SPAWNS = [
    (20, 1.6, -7), (20, 1.6, 7), (-20, 1.6, -7), (-20, 1.6, 7),
    (0, 0.1, -14), (0, 0.1, 14), (10, 0.1, 0), (-10, 0.1, 0),
    (21, 0.1, -13), (21, 0.1, 13), (-21, 0.1, -13), (-21, 0.1, 13),
    (11, 0.1, -13), (11, 0.1, 13), (-11, 0.1, -13), (-11, 0.1, 13),
]

ARENA02_MARKERS = [
    ("flag_a", (-20, 1.5, 0)),
    ("flag_b", (20, 1.5, 0)),
    ("point_0", (-16, 1.5, -6)),
    ("point_1", (0, 0, 5)),
    ("point_2", (16, 1.5, 6)),
    ("hill_0", (0, 0, 5)),
    ("hill_1", (-18, 1.5, 0)),
    ("hill_2", (18, 1.5, 0)),
    ("site_a", (7, 0, -5)),
    ("site_b", (7, 0, 5)),
    ("pickup_armor_0", (-17, 1.5, 6)),
    ("pickup_armor_1", (17, 1.5, -6)),
    ("pickup_small_health_2", (-16, 0, -12)),
    ("pickup_small_health_3", (16, 0, 12)),
    ("pickup_large_health_4", (-6, 0, 11)),
    ("pickup_large_health_5", (6, 0, -11)),
    ("pickup_ammo_6", (-7, 0, -4)),
    ("pickup_ammo_7", (7, 0, 4)),
]

# arena03 - the switchyard. Both teams have the same routes out of their flag room.

ARENA03_BOXES = [
    ("floor", "mat_floor", (0, -0.5, 0), (60, 1, 36), None),
    ("platform_b", "mat_platform", (0, 0.75, 0), (6, 1.5, 6), None),
]
for side, x in (("west", -1), ("east", 1)):
    ARENA03_BOXES.extend([
        (f"wall_{side}", "mat_wall", (30.5*x, 3, 0), (1, 6, 38), None),
        (f"ramp_{side}", "mat_ramp", (4.8*x, 0.65, 0), (4.2, 0.3, 3), -16*x),
        # Two doorways flank a screen. A runner can break sight with the
        # middle lane before committing to the last stretch back to base.
        (f"screen_{side}", "mat_pillar", (20*x, 2, 0), (1, 4, 4), None),
    ])
    for end, z in (("north", -1), ("south", 1)):
        suffix = f"{side}_{end}"
        ARENA03_BOXES.extend([
            (f"base_{suffix}", "mat_wall", (25*x, 2, 6*z), (10, 4, 1), None),
            (f"lane_{suffix}", "mat_wall", (7*x, 2, 10*z), (14, 4, 1), None),
            (f"cover_{suffix}", "mat_pillar", (10*x, 0.6, 4*z), (2, 1.2, 3), None),
            (f"crate_{suffix}", "mat_pillar", (17*x, 0.6, 8*z), (3, 1.2, 2), None),
            (f"alcove_{suffix}", "mat_platform", (7*x, 1.5, 16*z), (3, 3, 4), None),
        ])
for end, z in (("north", -1), ("south", 1)):
    ARENA03_BOXES.append((f"wall_{end}", "mat_wall", (0, 3, 18.5*z), (60, 6, 1), None))

ARENA03_SPAWNS = [(28*x, 0.1, z) for x in (-1, 1) for z in (-4, -1, 1, 4)]
# Line up the extra players with the two doors, leaving the flags clear.
ARENA03_SPAWNS.extend((x, 0.1, z) for x in (-25, -22, 22, 25) for z in (-4, 4))
ARENA03_MARKERS = [
    ("flag_a", (-24, 0, 0)),
    ("flag_b", (24, 0, 0)),
    ("point_0", (-16, 0, -12)),
    ("point_1", (0, 1.5, 0)),
    ("point_2", (16, 0, 12)),
    ("hill_0", (0, 1.5, 0)),
    ("hill_1", (-16, 0, -12)),
    ("hill_2", (16, 0, 12)),
    ("pickup_armor_0", (-12, 0, 0)),
    ("pickup_armor_1", (12, 0, 0)),
    ("pickup_small_health_2", (-19, 0, 13)),
    ("pickup_small_health_3", (19, 0, 13)),
    ("pickup_large_health_4", (0, 0, -14)),
    ("pickup_large_health_5", (0, 0, 14)),
    ("pickup_ammo_6", (-19, 0, -13)),
    ("pickup_ammo_7", (19, 0, -13)),
]

# Cross the four-metre lane partitions to land on B. Each sign is a two-metre
# square of metal inset in the floor. The top sits just above the concrete.
PLATE_TOP = 0.025
ARENA03_YAWS = {"teleport_0_out": 180}  # +Z into the north lane
for i, sign in enumerate((-1, 1)):
    x, z = 2.5 * sign, 16.5 * sign
    ARENA03_MARKERS.extend([
        (f"jumppad_{i}", (x, PLATE_TOP, z)),
        (f"jumppad_{i}_target", (sign, 1.5, 1.5 * sign)),
    ])
    ARENA03_BOXES.append((f"launch_{i}", "mat_launch", (x, 0, z),
                          (2, PLATE_TOP * 2, 2), None))
    ARENA03_YAWS[f"launch_{i}"] = math.degrees(math.atan2(sign - x, z - 1.5 * sign))

# The teleporter connects the south and north lanes. Matching wall signs
# make its direction readable even at a grazing angle to the floor.
for suffix, sign, material in (("in", 1, "mat_entry"), ("out", -1, "mat_exit")):
    z = 16.5 * sign
    ARENA03_MARKERS.append((f"teleport_0_{suffix}", (0, PLATE_TOP, z)))
    ARENA03_BOXES.extend([
        (f"portal_{suffix}", material, (0, 0, z), (2, PLATE_TOP * 2, 2), None),
        (f"sign_{suffix}", material, (0, 1.35, 18 * sign), (2, 2, 0.1), None),
    ])

# arena04 - a freight yard. Attackers split around two warehouses, or
# gamble on the narrower alley between them to flank via the connector.
# Each site has a gate from its yard and a door onto the connector.
ARENA04_BOXES = [
    ("floor", "mat_floor", (0, -0.5, 0), (96, 1, 128), None),
    ("wall_north", "mat_wall", (0, 3, -64.5), (98, 6, 1), None),
    ("wall_south", "mat_wall", (0, 3, 64.5), (98, 6, 1), None),
    ("wall_east", "mat_wall", (48.5, 3, 0), (1, 6, 128), None),
    ("wall_west", "mat_wall", (-48.5, 3, 0), (1, 6, 128), None),
    ("divider", "mat_platform", (0, 1.5, 39), (8, 3, 3), None),
    ("alley_south", "mat_pillar", (-2, 1.5, 10), (6, 3, 3), None),
    ("alley_north", "mat_pillar", (2, 1.5, -19), (6, 3, 3), None),
]
for side, sign in (("a", -1), ("b", 1)):
    # The two offset rows of freight break the sightline from the site
    # all the way down its approach. Leave sprinting room between rows.
    ARENA04_BOXES.extend([
        (f"warehouse_{side}", "mat_wall", (15*sign, 4, -12), (20, 8, 64), None),
        (f"loading_{side}", "mat_platform", (12*sign, 0.6, 25), (8, 1.2, 3), None),
        (f"stack_{side}", "mat_pillar", (43.5*sign, 1.5, 10), (9, 3, 4), None),
        (f"freight_{side}", "mat_platform", (32.5*sign, 1.5, -15), (15, 3, 4), None),
        (f"truck_{side}", "mat_pillar", (42*sign, 1.5, -34), (12, 3, 4), None),
        (f"gate_inner_{side}", "mat_wall", (32*sign, 2, -43.5), (14, 4, 1), None),
        (f"gate_outer_{side}", "mat_wall", (46.5*sign, 2, -43.5), (3, 4, 1), None),
        (f"door_north_{side}", "mat_wall", (30*sign, 2, -60.5), (1, 4, 7), None),
        (f"door_south_{side}", "mat_wall", (30*sign, 2, -47.5), (1, 4, 7), None),
        (f"backstop_{side}", "mat_platform", (35*sign, 1.5, -59), (3, 3, 4), None),
        (f"crate_{side}", "mat_pillar", (45*sign, 0.6, -51), (3, 1.2, 3), None),
        (f"connector_{side}", "mat_pillar", (14*sign, 2, -54), (4, 4, 4), None),
    ])

# Search switches the attacking team at halftime. Flag markers identify
# the spawn groups for each role, even though no flags appear in Search.
ARENA04_SPAWNS = [(x, 0.1, z) for z in (60, -54) for x in (-1, 1, -3, 3)]
ARENA04_SPAWNS.extend((x, 0.1, z) for z in (60, -54) for x in (-5, 5, -7, 7))
ARENA04_MARKERS = [
    ("flag_a", (0, 0, 62)),
    ("flag_b", (0, 0, -56)),
    ("site_a", (-40, 0, -54)),
    ("site_b", (40, 0, -54)),
    ("hill_0", (0, 0, -5)),
    ("hill_1", (-34, 0, -4)),
    ("hill_2", (34, 0, -4)),
]

# Glass extends the divider at the end of the attackers' approach. Each
# outer route has a crate in the gap between the warehouse and the stack.
BREAKABLES = {
    "arena04": [
        ("glass_0", (-5.5, 1.5, 39), (3, 3, 0.1)),
        ("glass_1", (5.5, 1.5, 39), (3, 3, 0.1)),
        ("crate_2", (-32, 1, 10), (2, 2, 2)),
        ("crate_3", (32, 1, 10), (2, 2, 2)),
    ],
}


def showcase():
    """A rooftop practice range. The two lit screens frame the centre target."""
    boxes = [
        ("deck", "mat_floor", (0, -0.5, 0), (32, 1, 36), None),
        ("target_base", "mat_wall", (0, 0.75, 0), (5, 1.5, 4), None),
    ]

    def trim(material, pos, scale, rotation=None):
        boxes.append((f"vis_{material}_{len(boxes)}", material, pos, scale, rotation))

    # Construction joints in the concrete, a marked firing lane and a ribbed
    # plinth at the height of practice mode's centre target.
    for x in range(-14, 15, 4):
        trim("steel", (x, 0, 0), (0.025, 0.006, 36))
    for z in range(-16, 17, 4):
        trim("steel", (0, 0, z), (32, 0.008, 0.025))
    trim("steel", (0, 1.36, 0), (5.08, 0.28, 4.08))
    trim("amber", (0, 1.35, 2.05), (4.5, 0.04, 0.03))
    for i in range(-11, 12):
        trim("steel", (i * 0.21, 0.6, 2.03), (0.13, 1.2, 0.07))

    for side, sign, paint, glow in (("west", -1, "orange", "amber"),
                                    ("east", 1, "blue", "ice")):
        # Keep the roofline low towards the city. Clip above the parapet so
        # jumping off the raised parts can never put a player over the edge.
        boxes.extend([
            (f"wall_{side}", "mat_wall", (16.5*sign, 2, 0), (1, 4, 36), None),
            (f"parapet_{sign}", "mat_wall", (0, 1, 18.5*sign), (34, 2, 1), None),
            (f"clip_edge_{sign}", "steel", (0, 5, 18.5*sign), (34, 6, 1), None),
        ])
        trim("steel", (0, 2.06, 18.5*sign), (34, 0.12, 1.05))
        trim("steel", (16.5*sign, 4.1, 0), (1.1, 0.2, 36))
        for z in range(-16, 17, 4):
            trim("steel", (16*sign, 2, z), (0.24, 4, 0.25))
            trim(paint, (15.94*sign, 2.55, z+2), (0.14, 0.42, 3.7))
        trim("ivory", (1.46*sign, 0, 10), (0.07, 0.012, 16))
        for i in range(15):
            trim(paint, (1.7*sign, 0, 2.5+i), (0.18, 0.012, 0.55))

        # Left: shoot through the chain link. Right: penetrate real glass.
        # Both are closed thin boxes, so the screens work from either side.
        x = 4 * sign
        boxes.extend([
            (f"sill_{side}", "mat_wall", (x, 0.2, 8), (4.2, 0.4, 0.48), None),
            (f"lintel_{side}", "steel", (x, 2.8, 8), (4.4, 0.4, 0.82), None),
        ])
        if sign < 0:
            boxes.append(("vis_mesh", "wire", (x, 1.5, 8), (4, 2.2, 0.015), None))
            boxes.append(("clip_mesh", "steel", (x, 1.5, 8), (4, 2.2, 0.1), None))
        else:
            boxes.append(("pane", "glass", (x, 1.5, 8), (4, 2.2, 0.025), None))
            for i in range(-9, 10):
                trim("ivory", (x+i*0.2, 1.1, 8), (0.11, 0.034, 0.032))
        for end in (-1, 1):
            post = x + 2*end
            boxes.append((f"post_{side}_{end}", "steel", (post, 1.5, 8), (0.18, 3, 0.28), None))
            trim(paint, (post, 1.5, 8.15), (0.095, 2.12, 0.04))
            trim("steel", (post, 0.32, 8), (0.27, 0.64, 0.54))
            trim(glow, (post, 2.35, 8.18), (0.09, 0.28, 0.04))
        trim("steel", (x, 0.42, 8), (4, 0.07, 0.5))
        trim(paint, (x, 2.97, 8), (4.45, 0.13, 0.86))
        trim("steel", (x, 2.74, 8.55), (1.92, 0.19, 0.52))
        trim(glow, (x, 2.59, 8.58), (1.74, 0.13, 0.42))
        for i in range(-5, 6):
            trim("steel", (x+i*0.32, 2.9, 8.56), (0.062, 0.14, 0.52))
            trim(paint, (x+i*0.31, 0.2, 8.25), (0.15, 0.27, 0.03), -32)

        # Ventilation shafts and louvres behind the screens make a useful
        # contrast target for checking both the cutout and the glass tint.
        x = 7 * sign
        boxes.append((f"shaft_{side}", "mat_wall", (x, 2.7, -1), (4, 5.4, 4), None))
        trim("steel", (x, 5.45, -1), (4.4, 0.22, 4.4))
        trim(paint, (x, 4.8, 1), (4.02, 0.8, 0.12))
        trim("steel", (x, 2.4, 1.04), (3.28, 3.4, 0.12))
        for i in range(14):
            trim("slate", (x, 0.9+0.23*i, 1.14), (3.1, 0.12, 0.16))
        for end in (-1, 1):
            trim(glow, (x+end*1.76, 2.4, 1.04), (0.05, 3.34, 0.09))
            trim("steel", (x+end*1.4, 5.86, -1), (0.8, 0.6, 3.5))

    # Stepped skyline. Each lit or dark window is an instance of the same
    # box for that finish. No extra collisions or copies of its vertex data.
    windows = ("amber", "steel", "steel", "ice", "steel")
    for i, height in enumerate((11, 8, 14, 6, 9, 5, 4, 7, 5, 10, 13, 8, 12)):
        x, z = (i-6)*4, -23-i%3*2
        trim("slate" if i%2 else "steel", (x, height/2, z), (3.8, height, 4))
        trim("steel", (x, height+0.35, z), (2.9, 0.7, 3))
        if i%3 == 1:
            trim("steel", (x, height+2, z), (0.09, 3, 0.09))
            trim("amber", (x, height+3.5, z), (0.15, 0.18, 0.15))
        for y in range(2, height):
            for col in range(-2, 3):
                window = windows[(i+y*y+col*col) % len(windows)]
                trim(window, (x+col*0.64, y+0.3, z+2), (0.45, 0.23, 0.06))

    return boxes, [(0, 0.1, 13.8), (0, 0.1, -14)], []


LAYOUTS = {
    "arena01": (ARENA01_BOXES, ARENA01_SPAWNS, ARENA01_MARKERS, {}),
    "arena02": (ARENA02_BOXES, ARENA02_SPAWNS, ARENA02_MARKERS, {}),
    "arena03": (ARENA03_BOXES, ARENA03_SPAWNS, ARENA03_MARKERS, ARENA03_YAWS),
    "arena04": (ARENA04_BOXES, ARENA04_SPAWNS, ARENA04_MARKERS, {}),
    "showcase": (*showcase(), {}),
    "pool": pool.layout(),
}


def zrot_quat(degrees):
    a = math.radians(degrees) * 0.5
    return [0.0, 0.0, math.sin(a), math.cos(a)]  # glTF order: x, y, z, w


def sign_pixel(material, x, y):
    """One pixel in metres from the plate centre. The trigger radius is 0.9 m."""
    launch = material == "mat_launch"
    accent = (255, 178, 16) if launch else (245, 64, 255)
    white = (252, 248, 225)
    ax, ay = abs(x), abs(y)
    r = math.hypot(x, y)
    edge = max(ax, ay)
    # Recessed steel rim, corner bolts and a striped safety band.
    if edge >= 0.96:
        return (77, 87, 103)
    if math.hypot(ax - 0.85, ay - 0.85) < 0.04:
        return (163, 186, 203)
    if 1.25 < ax + ay < 1.48 and int((ax - ay + 1) * 6) % 2:
        return accent
    if 0.82 < r < 0.90 or 0.755 < r < 0.77:
        return accent
    if launch:
        # Stacked chevrons point along the launch, with -Z up the texture.
        level = y + 0.72 * ax
        if ax < 0.54:
            if 0.34 < level < 0.60:
                return white
            if -0.06 < level < 0.20:
                return accent
    else:
        # Inward arrows at the entrance and outward arrows at the exit.
        offset = edge - 0.48
        if material == "mat_exit":
            offset = -offset
        if min(ax, ay) < 0.22 and abs(offset - min(ax, ay) + 0.11) < 0.095:
            return white
        if 0.12 < r < 0.20:
            return accent
    return (22, 28, 41)


def box_geometry(scale):
    """Unit cube scaled to `scale`, with UVs in world units.

    Vertices stay in unit-cube space (the node still applies `scale`), but
    each face's UVs span its real-world size, so a 40 m floor tiles the
    texture ~20 times instead of stretching it once.
    """
    sx, sy, sz = scale
    h = 0.5
    # normal, 4 CCW corners (from outside), and the two world dimensions the
    # face's U and V axes correspond to.
    faces = [
        ((1, 0, 0), [(h, -h, h), (h, -h, -h), (h, h, -h), (h, h, h)], (sz, sy)),
        ((-1, 0, 0), [(-h, -h, -h), (-h, -h, h), (-h, h, h), (-h, h, -h)], (sz, sy)),
        ((0, 1, 0), [(-h, h, h), (h, h, h), (h, h, -h), (-h, h, -h)], (sx, sz)),
        ((0, -1, 0), [(-h, -h, -h), (h, -h, -h), (h, -h, h), (-h, -h, h)], (sx, sz)),
        ((0, 0, 1), [(-h, -h, h), (h, -h, h), (h, h, h), (-h, h, h)], (sx, sy)),
        ((0, 0, -1), [(h, -h, -h), (-h, -h, -h), (-h, h, -h), (h, h, -h)], (sx, sy)),
    ]
    corner_uv = [(0, 0), (1, 0), (1, 1), (0, 1)]

    positions, normals, uvs, indices = [], [], [], []
    for normal, corners, (du, dv) in faces:
        base = len(positions)
        for i, c in enumerate(corners):
            positions.append(c)
            normals.append(normal)
            u, v = corner_uv[i]
            uvs.append((u * du * TEXTURE_SCALE, v * dv * TEXTURE_SCALE))
        for off in (0, 1, 2, 0, 2, 3):
            indices.append(base + off)
    return positions, normals, uvs, indices


class GlbBuilder:
    def __init__(self):
        self.binary = bytearray()
        self.views = []
        self.accessors = []

    def add_view(self, data, target=None):
        while len(self.binary) % 4 != 0:
            self.binary.append(0)
        offset = len(self.binary)
        self.binary.extend(data)
        view = {"buffer": 0, "byteOffset": offset, "byteLength": len(data)}
        if target is not None:
            view["target"] = target
        self.views.append(view)
        return len(self.views) - 1

    def add_accessor(self, view, component_type, count, type_name, minmax=None):
        accessor = {
            "bufferView": view,
            "componentType": component_type,
            "count": count,
            "type": type_name,
        }
        if minmax:
            accessor["min"], accessor["max"] = minmax
        self.accessors.append(accessor)
        return len(self.accessors) - 1


def wire_png():
    """A 2 m tile of galvanised diamond mesh, including true alpha holes."""
    size = 256
    pixels = bytearray()
    for y in range(size):
        pixels.append(0)  # unfiltered row
        for x in range(size):
            d = min(abs((x+y)%32 - 16), abs((x-y)%32 - 16))
            value = 230 if d < 2 else 115
            pixels.extend((value, value, value, 255 if d <= 2 else 0))

    def chunk(tag, data):
        return (struct.pack(">I", len(data)) + tag + data +
                struct.pack(">I", zlib.crc32(tag + data)))

    header = struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) +
            chunk(b"IDAT", zlib.compress(pixels, 9)) + chunk(b"IEND", b""))


def showcase_materials(builder, images, textures, materials):
    def finish(name, color, **fields):
        pbr = {"baseColorFactor": color, "metallicFactor": 0.0}
        materials.append({"name": name, "pbrMetallicRoughness": pbr,
                          "extras": {"surface": "glass" if name == "glass" else "metal"},
                          **fields})
        return pbr

    finish("steel", [0.045, 0.055, 0.09, 1])
    finish("slate", [0.16, 0.19, 0.27, 1])
    finish("ivory", [0.94, 0.95, 0.9, 1])
    finish("orange", [1, 0.23, 0.04, 1])
    finish("blue", [0.04, 0.54, 0.84, 1])
    finish("amber", [1, 0.39, 0.06, 1], emissiveFactor=[1, 0.3, 0.035])
    finish("ice", [0.13, 0.87, 1, 1], emissiveFactor=[0.06, 0.78, 1])
    finish("glass", [0.08, 0.58, 0.85, 0.22], alphaMode="BLEND")
    wire = finish("wire", [1, 1, 1, 1], alphaMode="MASK", alphaCutoff=0.43)
    wire["baseColorTexture"] = {"index": len(textures)}
    textures.append({"source": len(images), "sampler": 0})
    images.append({"name": "wire.png", "mimeType": "image/png",
                   "bufferView": builder.add_view(wire_png())})


# Keep the near field clear and reduce haze as sightlines get longer.
# Colours are linear RGB, distance is in metres and rates are per metre.
ARENA_LIGHTING = {
    "pool": pool.LIGHTING,
    "arena01": {"fog_density": .011, "fog_start": 6, "fog_falloff": .17,
                "horizon_color": [.38, .44, .54], "zenith_color": [.09, .18, .40]},
    "arena02": {"fog_density": .009, "fog_start": 7, "fog_falloff": .14,
                "horizon_color": [.50, .41, .34], "zenith_color": [.16, .21, .36]},
    "arena03": {"fog_density": .007, "fog_start": 9, "fog_falloff": .12,
                "horizon_color": [.35, .44, .48], "zenith_color": [.07, .21, .34]},
    "arena04": {"fog_density": .0045, "fog_start": 12, "fog_falloff": .10,
                "horizon_color": [.46, .44, .51], "zenith_color": [.17, .17, .39]},
}


def showcase_lights(gltf):
    scene = gltf["scenes"][0]
    scene["extras"] = {"lighting": {
        "sun_direction": [0.21, -0.39, 1],
        "sun_color": [1, 0.53, 0.24],
        "sun_intensity": 2.1,
        "ambient": [0.21, 0.23, 0.38],
        "horizon_color": [1, 0.34, 0.17],
        "zenith_color": [0.055, 0.055, 0.39],
        "ground_color": [0.10, 0.055, 0.14],
        "sky_sun_color": [1, 0.6, 0.19],
    }}
    extension = "KHR_lights_punctual"
    lights = [
        {"type": "point", "color": [1, 0.24, 0.045], "intensity": 12, "range": 6},
        {"type": "spot", "color": [0.04, 0.68, 1], "intensity": 22, "range": 7,
         "spot": {"innerConeAngle": 0.42, "outerConeAngle": 0.83}},
    ]
    gltf["extensionsUsed"] = [extension]
    gltf["extensions"] = {extension: {"lights": lights}}
    for i, x in enumerate((-4, 4)):
        scene["nodes"].append(len(gltf["nodes"]))
        gltf["nodes"].append({
            "name": "lamp_" + lights[i]["type"],
            "translation": [x, 2.43, 8.58],
            "rotation": [-math.sqrt(0.5), 0, 0, math.sqrt(0.5)],  # -Z to -Y
            "extensions": {extension: {"light": i}},
        })


def build_glb(texture_dir: Path, map_name: str, *, layout=None, palette=None, lighting=None):
    # Not `name`: the box loop below binds that per box, and shadowing this
    # silently named the scene after the last box.
    boxes, spawns, markers, yaws = layout if layout is not None else LAYOUTS[map_name]
    b = GlbBuilder()

    # --- textures (embedded PNG bytes) ---
    # For each textured arena surface, image i*2 is the albedo and i*2+1
    # the normal. The range adds its chain-link tile after these pairs.
    images, textures = [], []
    # The range only needs the two concrete finishes.
    surfaces = MATERIALS[:2] if map_name == "showcase" else MATERIALS
    if map_name == "pool" or palette is not None:
        surfaces = []
    for _, albedo_file, normal_file, _ in surfaces:
        for texture_file in (albedo_file, normal_file):
            view = b.add_view((texture_dir / texture_file).read_bytes())
            images.append({"name": texture_file, "mimeType": "image/png", "bufferView": view})
            textures.append({"source": len(images) - 1, "sampler": 0})

    materials = [
        {
            "name": name,
            "extras": {"surface": "metal" if name == "mat_pillar" else "default"},
            "pbrMetallicRoughness": {
                "baseColorFactor": color,
                "baseColorTexture": {"index": i * 2},
                "metallicFactor": 0.0,
                "roughnessFactor": 0.9,
            },
            "normalTexture": {"index": i * 2 + 1},
        }
        for i, (name, _, _, color) in enumerate(surfaces)
    ]
    if palette is not None:
        palette(b, images, textures, materials)
    elif map_name == "pool":
        pool.materials(b, images, textures, materials)
    elif map_name == "showcase":
        showcase_materials(b, images, textures, materials)
    else:
        # Wooden decking over unit-cost cover keeps the original shot distances.
        # Metal ramps share the deck textures but have their own surface tag.
        deck = next(m for m in materials if m["name"] == "mat_platform")
        deck["extras"]["tread"] = "wood"
        if any(material == "mat_ramp" for _, material, *_ in boxes):
            materials.append({**deck, "name": "mat_ramp", "extras": {"surface": "metal"}})
    for sign in ("mat_launch", "mat_entry", "mat_exit"):
        if not any(box[1] == sign for box in boxes):
            continue
        size = 256
        coords = [(i + 0.5) * 2 / size - 1 for i in range(size)]
        pixels = [sign_pixel(sign, x, y) for y in coords for x in coords]
        view = b.add_view(png_bytes(pixels, size))
        images.append({"name": f"{sign}.png", "mimeType": "image/png", "bufferView": view})
        textures.append({"source": len(images) - 1, "sampler": 0})
        materials.append({"name": sign, "extras": {"surface": "metal"}, "pbrMetallicRoughness": {
            "baseColorTexture": {"index": len(textures) - 1}, "metallicFactor": 0.0,
        }})
    material_index = {material["name"]: i for i, material in enumerate(materials)}

    def add_box(name, material, scale):
        positions, normals, uvs, indices = box_geometry(scale)

        pos_view = b.add_view(b"".join(struct.pack("<3f", *p) for p in positions), 34962)
        nrm_view = b.add_view(b"".join(struct.pack("<3f", *n) for n in normals), 34962)
        uv_view = b.add_view(b"".join(struct.pack("<2f", *t) for t in uvs), 34962)
        idx_view = b.add_view(b"".join(struct.pack("<H", i) for i in indices), 34963)

        mins = [min(p[i] for p in positions) for i in range(3)]
        maxs = [max(p[i] for p in positions) for i in range(3)]
        pos_acc = b.add_accessor(pos_view, 5126, len(positions), "VEC3", (mins, maxs))
        nrm_acc = b.add_accessor(nrm_view, 5126, len(normals), "VEC3")
        uv_acc = b.add_accessor(uv_view, 5126, len(uvs), "VEC2")
        idx_acc = b.add_accessor(idx_view, 5123, len(indices), "SCALAR")

        meshes.append({
            "name": f"mesh_{name}",
            "primitives": [{
                "attributes": {"POSITION": pos_acc, "NORMAL": nrm_acc, "TEXCOORD_0": uv_acc},
                "indices": idx_acc,
                "material": material_index[material],
            }],
        })
        return len(meshes) - 1

    # Keep the existing arena files byte-identical. On detailed maps reuse a
    # mesh wherever the finish and UV layout match, regardless of position.
    meshes, nodes, shared = [], [], {}
    for name, material, translation, scale, rotation in boxes:
        pbr = materials[material_index[material]]["pbrMetallicRoughness"]
        uv_scale = scale if "baseColorTexture" in pbr else (1, 1, 1)
        key = (material, uv_scale) if palette is not None or map_name in ("showcase", "pool") else name
        if key not in shared:
            shared[key] = add_box(name, material, uv_scale)
        node = {
            "name": name,
            "mesh": shared[key],
            "translation": list(translation),
            "scale": list(scale),
        }
        if rotation is not None:
            node["rotation"] = zrot_quat(rotation)
        nodes.append(node)

    for i, position in enumerate(spawns):
        nodes.append({"name": f"spawn_{i}", "translation": list(position)})
    for name, position in markers:
        nodes.append({"name": name, "translation": list(position)})
    for name, center, size in BREAKABLES.get(map_name, ()):
        nodes.append({"name": name, "translation": center, "scale": size})
    for node in nodes:
        name = node["name"]
        if name in yaws:
            # Positive yaw in the game turns -Z toward +X, i.e. around -Y.
            a = math.radians(yaws[name]) * 0.5
            node["rotation"] = [0, -math.sin(a), 0, math.cos(a)]

    gltf = {
        "asset": {"version": "2.0", "generator": "fps-engine gen_arena.py"},
        "scene": 0,
        "scenes": [{"name": map_name, "nodes": list(range(len(nodes)))}],
        "nodes": nodes,
        "meshes": meshes,
        "materials": materials,
        "images": images,
        "textures": textures,
        # Repeat wrapping is what makes the world-scaled UVs tile.
        "samplers": [{"magFilter": 9729, "minFilter": 9987, "wrapS": 10497, "wrapT": 10497}],
        "accessors": b.accessors,
        "bufferViews": b.views,
        "buffers": [{"byteLength": len(b.binary)}],
    }

    if map_name == "showcase":
        showcase_lights(gltf)
    elif lighting is not None:
        gltf["scenes"][0]["extras"] = {"lighting": lighting}
    elif map_name in ARENA_LIGHTING:
        gltf["scenes"][0]["extras"] = {"lighting": ARENA_LIGHTING[map_name]}
    json_bytes = bytearray(json.dumps(gltf, separators=(",", ":")).encode())
    while len(json_bytes) % 4 != 0:
        json_bytes += b" "
    bin_bytes = bytearray(b.binary)
    while len(bin_bytes) % 4 != 0:
        bin_bytes += b"\x00"

    total = 12 + 8 + len(json_bytes) + 8 + len(bin_bytes)
    out = bytearray()
    out += struct.pack("<4sII", b"glTF", 2, total)
    out += struct.pack("<I4s", len(json_bytes), b"JSON") + json_bytes
    out += struct.pack("<I4s", len(bin_bytes), b"BIN\x00") + bin_bytes
    return bytes(out)


def export_json(map_name: str):
    """The same authoring coordinates as the GLB, including ramp angles."""
    boxes, spawns, markers, yaws = LAYOUTS[map_name]
    positions = [(f"spawn_{i}", p) for i, p in enumerate(spawns)] + markers
    names = {name for name, _ in positions}
    modes = ["tdm", "ffa", "gungame", "killconfirmed", "survival", "infected", "oitc"]
    for mode, required in (("ctf", {"flag_a", "flag_b"}),
                           ("domination", {"point_0", "point_1", "point_2"}),
                           ("search", {"site_a", "site_b"}),
                           ("hardpoint", {"hill_0", "hill_1"})):
        if required <= names:
            modes.append(mode)
    layout = {
        "name": map_name, "author": "FPS", "modes": modes,
        "boxes": [{"name": name, "material": material, "center": center, "size": size,
                   "rotation": [0, -yaws.get(name, 0), angle or 0]}
                  for name, material, center, size, angle in boxes],
        "markers": [{"name": name, "position": p, "yaw": yaws.get(name, 0)}
                    for name, p in positions],
    }
    for name, center, size in BREAKABLES.get(map_name, ()):
        layout["markers"].append({"name": name, "position": center, "yaw": 0, "size": size})
    return (json.dumps(layout, allow_nan=False, separators=(",", ":")) + "\n").encode()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--map", choices=sorted(LAYOUTS), help="one layout (default: all)")
    parser.add_argument("--out", type=Path, help="output path; requires --map")
    parser.add_argument("--json", action="store_true", help="export editor JSON for box arenas")
    args = parser.parse_args()
    if args.json and args.map in ("showcase", "pool"):
        parser.error(f"{args.map} uses non-editor materials and collision roles")
    if args.out and not args.map:
        parser.error("--out names a single file, so it needs --map")

    root = Path(__file__).resolve().parent.parent
    texture_dir = root / "assets" / "textures"
    missing = [f for m in MATERIALS for f in m[1:3] if not (texture_dir / f).exists()]
    if missing and not args.json and args.map != "pool":
        print(f"textures missing ({', '.join(missing)}); run tools/gen_textures.py first",
              file=sys.stderr)
        return 1

    for name in ([args.map] if args.map else sorted(LAYOUTS)):
        if args.json and name in ("showcase", "pool"):
            continue
        extension = "json" if args.json else "glb"
        out_path = args.out or root / "assets" / "maps" / f"{name}.{extension}"
        out_path.parent.mkdir(parents=True, exist_ok=True)
        out_path.write_bytes(export_json(name) if args.json else build_glb(texture_dir, name))
        print(f"wrote {out_path} ({out_path.stat().st_size} bytes)")
        if name == "pool" and not args.out:
            from pool_plan import write_plan
            write_plan(root / "docs/screenshots/pool-plan.png", *LAYOUTS[name][:3])
    return 0


if __name__ == "__main__":
    sys.exit(main())
