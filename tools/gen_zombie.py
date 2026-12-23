#!/usr/bin/env python3
"""Pack Quaternius's CC0 Zombie into one skinned draw and six game clips.

python3 tools/gen_zombie.py [output.glb]
See tools/kits/quaternius-zombie for the exact offline input and provenance.
"""

import json
import math
from pathlib import Path
import struct
import sys

from gen_character import GlbBuilder, quat_mul, quat_x


TOOLS = Path(__file__).resolve().parent
SOURCE = TOOLS / "kits/quaternius-zombie/Zombie.glb"
OUTPUT = TOOLS.parent / "assets/models/zombie/zombie.glb"
SCALE = 132.0    # Walking stance is about 1.8 metres tall.
LIFT = 0.009     # Sole at the origin.
AXES = (0.0, math.sqrt(0.5), math.sqrt(0.5), 0.0)


def direction(v):
    # The exported mesh faces -Y with Z up. Rotate by 180 around (0,1,1).
    return (-v[0], v[2], v[1])


def point(v):
    x, y, z = direction(v)
    return (x * SCALE, y * SCALE + LIFT, z * SCALE)


def inverse_bind(m):
    # glTF is column-major. This maps the reoriented vertices into the
    # original joint frames, whose local translations are now in metres.
    x, y, z, t = m[:3], m[4:7], m[8:11], m[12:15]
    offset = [SCALE * a - LIFT * b for a, b in zip(t, z)]
    return (-x[0], -x[1], -x[2], 0, *z, 0, *y, 0, *offset, 1)


class Kit:
    """Read only the packed accessor layouts in the pinned kit file."""

    def __init__(self, source=SOURCE):
        raw = source.read_bytes()
        end = 20 + struct.unpack_from("<I", raw, 12)[0]
        self.gltf = json.loads(raw[20:end])
        self.binary = raw[end + 8:]

    def view(self, index):
        view = self.gltf["bufferViews"][index]
        start = view.get("byteOffset", 0)
        return self.binary[start:start + view["byteLength"]]

    def rows(self, index):
        a = self.gltf["accessors"][index]
        count = {"VEC2": 2, "VEC3": 3, "VEC4": 4, "SCALAR": 1, "MAT4": 16}[a["type"]]
        component = {5121: "B", 5122: "h", 5123: "H", 5126: "f"}[a["componentType"]]
        row = struct.Struct(f"<{count}{component}")
        data = self.view(a["bufferView"])
        start = a.get("byteOffset", 0)
        return list(row.iter_unpack(data[start:start + row.size * a["count"]]))


class Model(GlbBuilder):
    def add(self, rows, kind, component=5126, target=None, bounds=False, normalized=False):
        item = {5121: "B", 5123: "H", 5126: "f"}[component]
        row = struct.Struct(f"<{len(rows[0])}{item}")
        view = self.add_view(b"".join(row.pack(*v) for v in rows), target)
        limits = ([min(v) for v in zip(*rows)], [max(v) for v in zip(*rows)]) if bounds else None
        return self.add_accessor(view, component, len(rows), kind, limits, normalized)

    def save(self, path, scene):
        scene.update(accessors=self.accessors, bufferViews=self.views,
                     buffers=[{"byteLength": len(self.binary)}])
        doc = json.dumps(scene, separators=(",", ":")).encode()
        doc += b" " * (-len(doc) % 4)
        self.binary.extend(b"\0" * (-len(self.binary) % 4))
        path.parent.mkdir(parents=True, exist_ok=True)
        with path.open("wb") as out:
            out.write(struct.pack("<4sII", b"glTF", 2, 28 + len(doc) + len(self.binary)))
            out.write(struct.pack("<I4s", len(doc), b"JSON") + doc)
            out.write(struct.pack("<I4s", len(self.binary), b"BIN\0") + self.binary)


def rig(kit):
    # The source has two meshes bound to identical palettes. Keep major
    # joints and knuckles. Fold facial detail, fingertips and IK helpers
    # into the nearest retained parent, preserving the parent-first order.
    a, b = kit.gltf["skins"]
    assert a["joints"] == b["joints"]
    matrices = kit.rows(a["inverseBindMatrices"])
    assert matrices == kit.rows(b["inverseBindMatrices"])
    nodes = kit.gltf["nodes"]
    parents = {c: i for i, n in enumerate(nodes) for c in n.get("children", [])}
    remap, joints, binds = {}, [], []
    for node, matrix in zip(a["joints"], matrices):
        source = nodes[node]
        name = source["name"]
        if name.startswith(("PoleTarget", "Eyelid", "Tongue")) or name.partition(".")[0].endswith(("2", "3")):
            remap[node] = remap[parents[node]]
            continue
        remap[node] = len(joints)
        t, q = source["translation"], source["rotation"]
        if node == a["skeleton"]:
            t, q = point(t), quat_mul(AXES, q)
        else:
            joints[remap[parents[node]]].setdefault("children", []).append(len(joints))
            t = [v * SCALE for v in t]
        joints.append(dict(name=name, rotation=q, translation=t))
        binds.append(inverse_bind(matrix))
    return joints, binds, [remap[n] for n in a["joints"]]


def mesh(kit, model, remap):
    positions, normals, uvs, joints, weights, indices = [], [], [], [], [], []
    for part in kit.gltf["meshes"]:
        primitive, = part["primitives"]
        attrs = {k: kit.rows(i) for k, i in primitive["attributes"].items()}
        indices.extend((len(positions) + i,) for i, in kit.rows(primitive["indices"]))
        positions.extend(map(point, attrs["POSITION"]))
        normals.extend(map(direction, attrs["NORMAL"]))
        uvs.extend(attrs["TEXCOORD_0"])
        for ids, amounts in zip(attrs["JOINTS_0"], attrs["WEIGHTS_0"]):
            merged = {}
            for i, amount in zip(ids, amounts):
                j = remap[i]
                if amount:
                    merged[j] = merged.get(j, 0) + amount
            assert sum(merged.values()) == 255
            pairs = sorted(merged.items(), key=lambda pair: -pair[1])
            ids, amounts = zip(*(pairs + [(0, 0)] * (4 - len(pairs))))
            joints.append(ids)
            weights.append(amounts)
    attrs = {
        "POSITION": model.add(positions, "VEC3", target=34962, bounds=True),
        "NORMAL": model.add(normals, "VEC3", target=34962),
        "TEXCOORD_0": model.add(uvs, "VEC2", target=34962),
        "JOINTS_0": model.add(joints, "VEC4", 5121, 34962),
        "WEIGHTS_0": model.add(weights, "VEC4", 5121, 34962, normalized=True),
    }
    return {"attributes": attrs, "indices": model.add(indices, "SCALAR", 5123, 34963), "material": 0}


def tracks(kit, name, by_name):
    clip = next(a for a in kit.gltf["animations"] if a["name"] == name)
    result = {}
    for channel in clip["channels"]:
        target = channel["target"]
        bone = kit.gltf["nodes"][target["node"]]["name"]
        if bone not in by_name:
            continue
        assert bone != "Root"  # static basis conversion in rig()
        sampler = clip["samplers"][channel["sampler"]]
        keys = kit.rows(sampler["output"])
        if target["path"] == "rotation":
            keys = [tuple(v / math.hypot(*q) for v in q) for q in keys]
        else:
            assert target["path"] == "translation"
            keys = [tuple(x * SCALE for x in t) for t in keys]
        result[bone, target["path"]] = keys
    return result


def climb(kit, by_name, walk):
    # Jump and land with one leg leading. Both hands reach for the sill
    # using the walk's shoulder and arm poses. Bow through the opening.
    jump = tracks(kit, "Jump", by_name)
    air = tracks(kit, "Jump_Idle", by_name)
    land = tracks(kit, "Jump_Land", by_name)
    # Leave out the stretched take-off and landing frames. The game's
    # 36 ticks put these keys six ticks apart, with the tuck at tick 18.
    frames = [(jump, 0), (jump, 2), (air, 0), (air, 6), (air, 12), (land, 6), (land, 8)]
    result = {}
    for key in jump:
        bone, path = key
        if bone.startswith(("Shoulder", "UpperArm", "LowerArm")):
            values = walk[key]
            result[key] = [values[min(3 * i, len(values) - 1)] for i in range(len(frames))]
        else:
            result[key] = [clip[key][min(i, len(clip[key]) - 1)] for clip, i in frames]
    # ServerGame already moves the root over a one-metre arc. Subtract
    # the source jump's lift from all three root children together.
    left = result["Foot.L", "translation"]
    right = result["Foot.R", "translation"]
    for i in range(len(frames)):
        lift = min(left[i][1], right[i][1]) - left[0][1]
        for bone in ("Body", "Foot.L", "Foot.R"):
            positions = result[bone, "translation"]
            x, y, z = positions[i]
            positions[i] = (x, y - lift, z)
        bow = 32 * math.sin(math.pi * i / (len(frames) - 1))
        spine = result["Abdomen", "rotation"]
        spine[i] = quat_mul(quat_x(bow), spine[i])
    return result


def animation(model, by_name, name, motion):
    samplers, channels, times = [], [], {}
    for (bone, path), keys in motion.items():
        # The pack is keyed at 24 Hz, with one sample for constant tracks.
        if len(keys) not in times:
            times[len(keys)] = model.add([(i / 24,) for i in range(len(keys))],
                                         "SCALAR", bounds=True)
        output = model.add(keys, "VEC4" if path == "rotation" else "VEC3")
        channels.append(dict(sampler=len(samplers), target=dict(node=by_name[bone], path=path)))
        samplers.append(dict(input=times[len(keys)], output=output))
    return dict(name=name, channels=channels, samplers=samplers)


def main(path):
    kit, model = Kit(), Model()
    joints, binds, remap = rig(kit)
    primitive = mesh(kit, model, remap)
    by_name = {node["name"]: i for i, node in enumerate(joints)}
    names = {"walk": "Walk", "run": "Run_Arms", "attack": "Punch",
             "hit": "HitReact", "death": "Death"}
    motions = {name: tracks(kit, source, by_name) for name, source in names.items()}
    motions["climb"] = climb(kit, by_name, motions["walk"])
    image = kit.gltf["images"][0]
    image["bufferView"] = model.add_view(kit.view(image["bufferView"]))
    model.save(path, {
        "asset": {"version": "2.0", "generator": "tools/gen_zombie.py",
                  "copyright": "Quaternius, CC0 1.0"},
        "scene": 0, "scenes": [{"nodes": [0, len(joints)]}],
        "nodes": joints + [{"name": "Zombie", "mesh": 0, "skin": 0}],
        "skins": [{"joints": list(range(len(joints))), "skeleton": 0,
                   "inverseBindMatrices": model.add(binds, "MAT4")}],
        "meshes": [{"primitives": [primitive]}],
        "materials": [{"name": "Atlas", "pbrMetallicRoughness": {
            "baseColorTexture": {"index": 0}, "metallicFactor": 0.0, "roughnessFactor": 0.85}}],
        "images": [image], "textures": [{"source": 0}],
        "animations": [animation(model, by_name, name, keys) for name, keys in motions.items()],
    })
    print(f"wrote {path} ({path.stat().st_size} bytes), {len(joints)} joints, {len(motions)} clips")


if __name__ == "__main__":
    main(Path(sys.argv[1]) if len(sys.argv) > 1 else OUTPUT)
