#!/usr/bin/env python3
"""Adapt Kenney's CC0 Blaster Kit to the FPS arsenal.

Regenerate with python3 tools/gen_weapons.py or select --weapon smg
and optionally --out /tmp/smg.glb. No third-party Python dependencies.

The player holds every model at (0,0,0), +Y up and -Z downrange. The
grip, muzzle flash and aimed camera share the same coordinates in the
first person and on the remote rig. The original generated knife is the
one melee weapon, so neither marker belongs on it.
"""

import argparse
import json
import math
import struct
import sys
from dataclasses import dataclass
from pathlib import Path

from gen_arena import GlbBuilder

KIT = Path(__file__).resolve().parent / "kits/kenney-blaster-kit"
BORE = 0.105

# Keep the named finish channels used by the skin picker and the procedural knife.
MATERIALS = [
    ("mat_gun_body", [0.20, 0.21, 0.24, 1.0], 0.60),
    ("mat_gun_steel", [0.13, 0.14, 0.16, 1.0], 0.40),
    ("mat_gun_grip", [0.17, 0.175, 0.19, 1.0], 0.85),
    ("mat_gun_mag", [0.33, 0.38, 0.34, 1.0], 0.75),
    ("mat_gun_wood", [0.30, 0.22, 0.16, 1.0], 0.85),
    ("mat_gun_bright", [0.30, 0.31, 0.33, 1.0], 0.45),
]
MATERIAL_INDEX = {name: i for i, (name, _, _) in enumerate(MATERIALS)}

# The kit has no knife. Keep its hold and five procedural parts unchanged.
KNIFE = [
    ("handle", "mat_gun_grip", (0.000, 0.000, 0.045), (0.030, 0.036, 0.110), 0.0),
    ("pommel", "mat_gun_steel", (0.000, 0.000, 0.106), (0.036, 0.042, 0.016), 0.0),
    ("guard", "mat_gun_steel", (0.000, 0.000, -0.017), (0.070, 0.020, 0.016), 0.0),
    ("blade", "mat_gun_bright", (0.000, 0.004, -0.098), (0.010, 0.038, 0.150), 0.0),
    # Narrower, and dropped 5 mm, so the point tapers toward the edge instead
    # of ending in a square stub. Cheapest possible "this end goes in first".
    ("tip", "mat_gun_bright", (0.000, -0.005, -0.190), (0.010, 0.020, 0.044), 0.0),
]


@dataclass(frozen=True)
class Fit:
    letter: str
    grip: tuple  # y,z at the middle of the grasp, in the author's coordinates
    bore: float  # y through the centre of the barrel(s)
    width: float  # lateral scale
    length: float  # final length, metres
    irons: tuple = ()  # front and rear mount positions (source z), then eye distance


# D has an open stock, L has side-by-side barrels, P has stacked barrels
# and a feed box. Use the midpoint for guns with a pair of bores. F comes
# with a separate scope and uses the client's zoom instead of irons.
GUNS = {
    "rifle":   Fit("d", (-.078, .161), .05665, .58, .93, (-.301, .104, .33)),
    "smg":     Fit("n", (-.091, .087), .06795, .46, .54, (-.211, .036, .26)),
    "shotgun": Fit("l", (-.093, .192), .03895, .55, .79, (-.115, .148, .26)),
    "sniper":  Fit("f", (-.083, .349), .05250, .69, 1.30),
    "pistol":  Fit("c", (-.116, .155), .01700, .42, .27, (-.118, .083, .32)),
    "lmg":     Fit("p", (-.100, .241), .03176, .75, 1.06, (-.121, .115, .31)),
    "rocket":  Fit("h", (-.095, .247), .02375, 1.04, .85, (-.193, .150, .33)),
}
WEAPONS = (*GUNS, "knife")

# The first five configs predate this generator and stay hand-authored.
# For new guns the model name also determines the config name and sound.
CONFIGS = {
    "pistol": dict(damage=17, rounds_per_minute=360, magazine_size=12,
                   reload_seconds=1.3, range=50, spread_degrees=1.35, automatic="false",
                   switch_seconds=0.18, head_multiplier=2.5, falloff_start_meters=12,
                   falloff_end_meters=36, falloff_min_fraction=0.5, ads_fov_scale=0.9,
                   ads_spread_scale=0.4, ads_seconds=0.12),
    "lmg": dict(damage=21, rounds_per_minute=600, magazine_size=100,
                reload_seconds=4.2, range=100, spread_degrees=1.4, automatic="true",
                switch_seconds=0.6, falloff_start_meters=30, falloff_end_meters=75,
                falloff_min_fraction=0.6, ads_fov_scale=0.8, ads_spread_scale=0.4,
                ads_seconds=0.34),
    "rocket": dict(rocket="true", damage=100, rounds_per_minute=60, magazine_size=1,
                   reload_seconds=3, range=120, spread_degrees=0, automatic="false",
                   switch_seconds=0.65, ads_fov_scale=0.85, ads_seconds=0.3),
}

# Equipped finishes use different channels on the stock, action,
# controls and painted receiver. Preserve the original UVs and colormap
# for the default finish. Every triangle belongs to a single atlas cell.
CHANNEL = {
    (0, 1): "body", (2, 2): "body", (5, 2): "body",
    (1, 3): "grip", (2, 3): "steel", (4, 3): "bright", (5, 3): "bright",
}


def kit_parts(letter):
    """Read just the kit's static root and its translated magazine and scope."""
    data = (KIT / f"blaster-{letter}.glb").read_bytes()
    magic, version, size, length, kind = struct.unpack_from("<4sIII4s", data)
    if (magic, version, size, kind) != (b"glTF", 2, len(data), b"JSON"):
        raise ValueError("Expected a Blaster Kit GLB")
    doc = json.loads(data[20:20 + length])
    binary = data[28 + length:]

    def values(index):
        a = doc["accessors"][index]
        view = doc["bufferViews"][a["bufferView"]]
        offset = view.get("byteOffset", 0) + a.get("byteOffset", 0)
        count = {"SCALAR": 1, "VEC2": 2, "VEC3": 3}[a["type"]]
        fmt = struct.Struct("<" + str(count) + {5121: "B", 5123: "H", 5126: "f"}[a["componentType"]])
        step = view.get("byteStride", fmt.size)
        return [fmt.unpack_from(binary, offset + i * step) for i in range(a["count"])]

    root = doc["nodes"][0]
    if root.keys() - {"mesh", "name", "children"}:
        raise ValueError("Expected an identity root")
    for index in [0, *root.get("children", [])]:
        node = doc["nodes"][index]
        if index and node.keys() - {"mesh", "name", "translation"}:
            raise ValueError("Unexpected child transform")
        primitive, = doc["meshes"][node["mesh"]]["primitives"]
        attrs = primitive["attributes"]
        positions = values(attrs["POSITION"])
        offset = node.get("translation", (0, 0, 0))
        vertices = [(tuple(a + b for a, b in zip(p, offset)), n, uv)
                    for p, n, uv in zip(positions, values(attrs["NORMAL"]), values(attrs["TEXCOORD_0"]))]
        indices = [i for i, in values(primitive["indices"])]
        for first in range(0, len(indices), 3):
            triangle = [vertices[i] for i in indices[first:first + 3]]
            cell, = {(int(u * 8), int(v * 4)) for _, _, (u, v) in triangle}
            channel = "mag" if node["name"] == "magazine" else CHANNEL[cell]
            yield "mat_gun_" + channel, triangle


def unit_cube():
    h = 0.5
    # normal, then 4 corners wound CCW seen from outside the cube.
    faces = [
        ((1, 0, 0), [(h, -h, h), (h, -h, -h), (h, h, -h), (h, h, h)]),
        ((-1, 0, 0), [(-h, -h, -h), (-h, -h, h), (-h, h, h), (-h, h, -h)]),
        ((0, 1, 0), [(-h, h, h), (h, h, h), (h, h, -h), (-h, h, -h)]),
        ((0, -1, 0), [(-h, -h, -h), (h, -h, -h), (h, -h, h), (-h, -h, h)]),
        ((0, 0, 1), [(-h, -h, h), (h, -h, h), (h, h, h), (-h, h, h)]),
        ((0, 0, -1), [(h, -h, -h), (-h, -h, -h), (-h, h, -h), (h, h, -h)]),
    ]
    corner_uv = [(0.0, 0.0), (1.0, 0.0), (1.0, 1.0), (0.0, 1.0)]

    positions, normals, uvs, indices = [], [], [], []
    for normal, corners in faces:
        base = len(positions)
        for i, corner in enumerate(corners):
            positions.append(corner)
            normals.append(normal)
            uvs.append(corner_uv[i])
        for offset in (0, 1, 2, 0, 2, 3):
            indices.append(base + offset)
    return positions, normals, uvs, indices


def xrot_quat(degrees):
    a = math.radians(degrees) * 0.5
    return [math.sin(a), 0.0, 0.0, math.cos(a)]  # glTF order: x, y, z, w


def zrot_quat(degrees):
    a = math.radians(degrees) * 0.5
    return [0.0, 0.0, math.sin(a), math.cos(a)]


def quat_mul(a, b):
    """a * b, glTF order (x, y, z, w). Applies b first, then a."""
    ax, ay, az, aw = a
    bx, by, bz, bw = b
    return [
        aw * bx + ax * bw + ay * bz - az * by,
        aw * by - ax * bz + ay * bw + az * bx,
        aw * bz + ax * by - ay * bx + az * bw,
        aw * bw - ax * bx - ay * by - az * bz,
    ]


def quat_rotate(q, v):
    """Rotates a vector by a glTF-order quaternion."""
    x, y, z, w = q
    # t = 2 * (q.xyz x v); v' = v + w*t + q.xyz x t
    tx = 2.0 * (y * v[2] - z * v[1])
    ty = 2.0 * (z * v[0] - x * v[2])
    tz = 2.0 * (x * v[1] - y * v[0])
    return (v[0] + w * tx + y * tz - z * ty,
            v[1] + w * ty + z * tx - x * tz,
            v[2] + w * tz + x * ty - y * tx)


def knife_parts():
    hold = quat_mul(xrot_quat(35.0), zrot_quat(62.0))
    return [(name, material, quat_rotate(hold, center), size, quat_mul(hold, xrot_quat(angle)))
            for name, material, center, size, angle in KNIFE]


def bounds(parts):
    """Axis-aligned bounds of the canted knife, in grip-local meters.

    A rotated box is bounded by all eight corners, so the
    rotation is applied here to the knife handle and blade.
    """
    lo = [float("inf")] * 3
    hi = [float("-inf")] * 3
    for _, _, center, size, rotation in parts:
        for sx in (-0.5, 0.5):
            for sy in (-0.5, 0.5):
                for sz in (-0.5, 0.5):
                    corner = quat_rotate(rotation, (sx * size[0], sy * size[1], sz * size[2]))
                    for i in range(3):
                        lo[i] = min(lo[i], center[i] + corner[i])
                        hi[i] = max(hi[i], center[i] + corner[i])
    return lo, hi


def limits(points):
    return ([min(axis) for axis in zip(*points)], [max(axis) for axis in zip(*points)])


def section(triangles, a, b):
    """Coordinates where the line through (a, b) parallel to axis 3 meets the mesh."""
    for tri in triangles:
        p, q, r = tri
        u, v = q[0] - p[0], q[1] - p[1]
        w, t = r[0] - p[0], r[1] - p[1]
        det = u*t - v*w
        if abs(det) < 1e-9:
            continue
        h = ((a - p[0])*t - (b - p[1])*w) / det
        k = ((b - p[1])*u - (a - p[0])*v) / det
        if min(h, k, 1 - h - k) >= -1e-7:
            yield p[2] + h*(q[2] - p[2]) + k*(r[2] - p[2])


def fit_gun(fit):
    parts = list(kit_parts(fit.letter))
    lo, hi = limits([p for _, tri in parts for p, _, _ in tri])
    sy = BORE / (fit.bore - fit.grip[0])
    sz = fit.length / (hi[2] - lo[2])
    scale = fit.width, sy, sz
    grip = (0, *fit.grip)

    def transform(p):
        return tuple((v - g)*s for v, g, s in zip(p, grip, scale))

    def normal(n):
        # The inverse transpose of our nonuniform scale.
        n = tuple(v/s for v, s in zip(n, scale))
        length = math.hypot(*n)
        return tuple(v / length for v in n)

    tris = [(channel, [(transform(p), normal(n), uv) for p, n, uv in tri])
            for channel, tri in parts]
    muzzle = (0, transform((0, fit.bore, 0))[1], transform(lo)[2] - .018)
    sight = None
    if fit.irons:
        # A slim amber post level with a split rear notch gives the kit's
        # broad top rails an unambiguous aim point. Seat each foot on the
        # actual top surface under it, including the sloped rocket tube.
        front, rear, eye = fit.irons
        height = transform(hi)[1] + .015
        sight = (0, height, eye)
        surfaces = [[(p[0], p[2], p[1]) for p, _, _ in tri] for _, tri in tris]
        corners, normals, _, indices = unit_cube()
        for x, source_z in [(0, front), (-.0105, rear), (.0105, rear)]:
            z = (source_z - grip[2])*sz
            bottom = max(section(surfaces, x, z)) - .004
            position = [(x + a*.008, bottom + (b+.5)*(height-bottom), z + c*.016)
                        for a, b, c in corners]
            channel, uv = ("steel", (.219, .825)) if x else ("bright", (.44, .60))
            for i in range(0, len(indices), 3):
                tris.append(("mat_gun_" + channel, [(position[k], normals[k], uv)
                              for k in indices[i:i+3]]))
    return tris, muzzle, sight


def check_family(name, gun=None):
    """Verify dimensions independently of the renderer and HUD."""
    if name == "knife":
        parts = knife_parts()
        lo, hi = bounds(parts)
        a, b = bounds(parts[:1])  # handle
        assert all(x < 0 < y for x, y in zip(a, b))
    else:
        fit = GUNS[name]
        tris, muzzle, sight = gun or fit_gun(fit)
        lo, hi = limits([p for _, tri in tris for p, _, _ in tri])
        surfaces = [[(y, z, x) for (x, y, z), _, _ in tri] for _, tri in tris]
        handle = list(section(surfaces, 0, 0))
        assert handle and min(handle) < -.008 and max(handle) > .008, f"{name}: grip misses hand"
        assert math.isclose(hi[2] - lo[2], fit.length)
        assert muzzle[0] == 0 and math.isclose(muzzle[1], BORE)
        assert lo[2] - .05 < muzzle[2] < lo[2], f"{name}: flash must clear the muzzle"
        if sight:
            assert sight[0] == 0 and math.isclose(sight[1], hi[1]) and sight[2] > 0
            assert sight[2] > hi[2], f"{name}: camera inside gun"
    return lo, hi, hi[2] - lo[2]


def geometry(b, positions, normals, uvs, indices):
    pos_view = b.add_view(b"".join(struct.pack("<3f", *p) for p in positions), 34962)
    nrm_view = b.add_view(b"".join(struct.pack("<3f", *n) for n in normals), 34962)
    uv_view = b.add_view(b"".join(struct.pack("<2f", *t) for t in uvs), 34962)
    idx_view = b.add_view(b"".join(struct.pack("<H", i) for i in indices), 34963)

    pos_acc = b.add_accessor(pos_view, 5126, len(positions), "VEC3", limits(positions))
    nrm_acc = b.add_accessor(nrm_view, 5126, len(normals), "VEC3")
    uv_acc = b.add_accessor(uv_view, 5126, len(uvs), "VEC2")
    idx_acc = b.add_accessor(idx_view, 5123, len(indices), "SCALAR")
    return {"attributes": {"POSITION": pos_acc, "NORMAL": nrm_acc, "TEXCOORD_0": uv_acc},
            "indices": idx_acc}


def build_glb(weapon_name, gun=None):
    b = GlbBuilder()
    meshes, nodes = [], []
    materials = [
        {"name": name, "pbrMetallicRoughness": {"baseColorFactor": color,
         "metallicFactor": 0.0, "roughnessFactor": roughness}}
        for name, color, roughness in MATERIALS
    ]
    if weapon_name == "knife":
        cube = geometry(b, *unit_cube())
        by_material = {}
        for name, material, center, size, rotation in knife_parts():
            if material not in by_material:
                by_material[material] = len(meshes)
                meshes.append({"name": "mesh_" + material, "primitives": [
                    {**cube, "material": MATERIAL_INDEX[material]}]})
            nodes.append({"name": name, "mesh": by_material[material], "translation": list(center),
                          "scale": list(size), "rotation": rotation})
    else:
        tris, muzzle, sight = gun or fit_gun(GUNS[weapon_name])
        # Weld only identical position/normal/UV triples. Never smooth a hard edge.
        batches = {}
        for channel, tri in tris:
            vertices, indices = batches.setdefault(channel, ({}, []))
            for vertex in tri:
                indices.append(vertices.setdefault(vertex, len(vertices)))
        for channel, (vertices, indices) in batches.items():
            primitive = geometry(b, *zip(*vertices), indices)
            primitive["material"] = MATERIAL_INDEX[channel]
            nodes.append({"name": channel, "mesh": len(meshes)})
            meshes.append({"name": channel, "primitives": [primitive]})
        nodes.append({"name": "muzzle", "translation": muzzle})
        if sight:
            nodes.append({"name": "sight", "translation": sight})
        for material in materials:
            pbr = material["pbrMetallicRoughness"]
            pbr["baseColorFactor"] = [.68, .68, .68, 1]
            pbr["baseColorTexture"] = {"index": 0}

    gltf = {
        "asset": {"version": "2.0", "generator": "fps-engine gen_weapons.py"},
        "scene": 0,
        "scenes": [{"name": weapon_name, "nodes": list(range(len(nodes)))}],
        "nodes": nodes,
        "meshes": meshes,
        "materials": materials,
        "accessors": b.accessors,
        "bufferViews": b.views,
        "buffers": [{"byteLength": len(b.binary)}],
    }
    if weapon_name != "knife":
        atlas = b.add_view((KIT / "Textures/colormap.png").read_bytes())
        gltf["images"] = [{"bufferView": atlas, "mimeType": "image/png"}]
        gltf["textures"] = [{"source": 0}]
        gltf["buffers"][0]["byteLength"] = len(b.binary)

    json_bytes = bytearray(json.dumps(gltf, allow_nan=False, separators=(",", ":")).encode())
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


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--weapon", choices=sorted(WEAPONS), help="one weapon (default: all)")
    parser.add_argument("--out", type=Path, help="output path; requires --weapon")
    args = parser.parse_args()
    if args.out and not args.weapon:
        parser.error("--out names a single file, so it needs --weapon")

    root = Path(__file__).resolve().parent.parent
    for name in ([args.weapon] if args.weapon else sorted(WEAPONS)):
        gun = fit_gun(GUNS[name]) if name != "knife" else None
        lo, hi, length = check_family(name, gun)
        out_path = args.out or root / "assets" / "weapons" / f"{name}.glb"
        out_path.parent.mkdir(parents=True, exist_ok=True)
        out_path.write_bytes(build_glb(name, gun))
        print(f"wrote {out_path} ({out_path.stat().st_size} bytes), "
              f"{length:.3f} m long, "
              f"x {lo[0]:+.3f}..{hi[0]:+.3f}, y {lo[1]:+.3f}..{hi[1]:+.3f}")
        if name in CONFIGS and not args.out:
            fields = {"name": name, **CONFIGS[name], "fire_sound": f"fire_{name}.wav"}
            config = "# Generated by tools/gen_weapons.py\n"
            config += "".join(f"{key}={value}\n" for key, value in fields.items())
            config_path = out_path.with_suffix(".cfg")
            config_path.write_text(config, encoding="utf-8")
            print(f"wrote {config_path}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
