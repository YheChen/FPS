#!/usr/bin/env python3
"""Retarget KayKit's hooded Rogue to the FPS capsule and gun grip.

Run python3 tools/gen_kit_character.py [output.glb]. Uses only the standard
library and the pinned CC0 kit under tools/kits/kaykit-adventurers.
"""

import math
from pathlib import Path
import re
import sys

from gen_character import quat_matrix, quat_mul, quat_slerp, quat_x, quat_z
from gen_zombie import Kit, Model


ROOT = Path(__file__).resolve().parent.parent
SOURCE = ROOT / "tools/kits/kaykit-adventurers/Rogue_Hooded.glb"
OUTPUT = ROOT / "assets/models/character.glb"
IDENTITY = (0, 0, 0, 1)
TURN = (0, 1, 0, 0)  # KayKit faces +Z, the game faces -Z.

# Source joint name -> game joint name. The six skinned pieces use no IK
# controls. Fold the animated scene root into hips and retain the gun socket.
BONES = {"hips": "hips", "spine": "spine", "chest": "chest", "head": "head"}
for side in ("l", "r"):
    BONES.update({
        f"upperarm.{side}": f"arm_{side}_upper", f"lowerarm.{side}": f"arm_{side}_lower",
        f"wrist.{side}": f"wrist_{side}", f"hand.{side}": f"palm_{side}",
        f"upperleg.{side}": f"leg_{side}_upper", f"lowerleg.{side}": f"leg_{side}_lower",
        f"foot.{side}": f"foot_{side}", f"toes.{side}": f"toes_{side}",
    })
BONES["handslot.r"] = "hand_r"
CLIPS = {
    "idle": "Idle", "run": "Running_B", "sprint": "Running_A",
    "strafe_left": "Running_Strafe_Left", "strafe_right": "Running_Strafe_Right",
    "crouch_idle": "Idle", "crouch_move": "Walking_A",
    "jump": "Jump_Idle", "land": "Jump_Land", "death": "Death_A",
}


def stable(values):
    # Keep tiny libm differences out of both JSON bounds and float payloads.
    return tuple(round(v, 7) or 0.0 for v in values)


def unit(v):
    length = math.hypot(*v)
    return tuple(x / length for x in v)


def inverse(q):
    x, y, z, w = q
    return -x, -y, -z, w


def add(a, b):
    return tuple(x + y for x, y in zip(a, b))


def sub(a, b):
    return tuple(x - y for x, y in zip(a, b))


def rotate(q, v):
    x, y, z = v
    return tuple(a*x + b*y + c*z for a, b, c in quat_matrix(q))


def fit(piece, p, normal=None):
    """Resize separate pieces about their seams, applying inverse scale to normals.

    The source has short legs and a head nearly half its height. Keep the
    belt at the game's leg boundary and the centre of the hood above 1.55 m.
    Turn the outstretched arms down for the game's relaxed bind pose.
    """
    origin = target = (0, 0, 0)
    basis = TURN
    if piece == "Body":
        origin, target = (0, 0.519, 0), (0, 0.862, 0)
        scale = (0.70, 0.83, 0.63)
    elif piece == "Head_Hooded":
        origin, target = (0, 1.241, 0), (0, 1.461, 0)
        scale = (0.32, 0.31, 0.31)
    elif piece.startswith("Arm"):
        sign = 1 if piece == "ArmRight" else -1
        origin, target = (-sign * 0.212, 1.107, 0), (sign * 0.192, 1.35, 0)
        scale = (0.90, 0.65, 0.65)
        basis = quat_mul(quat_z(-90 * sign), TURN)
    else:
        assert piece.startswith("Leg")
        # Stretch thigh and shin without stretching the boots.
        if p[1] < 0.145:
            scale = (0.74, 0.86, 0.75)
        else:
            origin, target = (0, 0.145, 0), (0, 0.1247, 0)
            scale = (0.74, 1.97, 0.75)
    if normal is not None:
        return unit(rotate(basis, tuple(v / s for v, s in zip(normal, scale))))
    local = tuple(v * s for v, s in zip(sub(p, origin), scale))
    return add(target, rotate(basis, local))


class Rig:
    def __init__(self, kit):
        header = (ROOT / "game/client/character_animation.h").read_text()
        limit = int(re.search(r"kMaxCharacterJoints\s*=\s*(\d+)", header)[1])
        if len(BONES) > limit:
            raise ValueError(f"{len(BONES)} joints exceed the player's {limit}-joint palette")

        nodes = kit.gltf["nodes"]
        skin, = kit.gltf["skins"]
        self.names = [nodes[i]["name"] for i in skin["joints"]]
        self.parents = {nodes[child]["name"]: node["name"] for node in nodes
                        for child in node.get("children", [])}
        self.local = {n["name"]: unit(n.get("rotation", IDENTITY)) for n in nodes}
        self.nodes, self.index, self.bind, self.correction = [], {}, {}, {}
        matrices = kit.rows(skin["inverseBindMatrices"])
        world = self.orientations(self.local)
        for name in BONES:
            # Inverse bind is a rigid transform in column-major order.
            m = matrices[self.names.index(name)]
            p = [-sum(m[i*4+j] * m[12+j] for j in range(3)) for i in range(3)]
            piece = "Body"
            correction = inverse(TURN)
            if name == "head":
                piece = "Head_Hooded"
            elif "." in name:
                right = name.endswith(".r")
                if name.startswith(("upperleg", "lowerleg", "foot", "toes")):
                    piece = "LegRight" if right else "LegLeft"
                else:
                    piece = "ArmRight" if right else "ArmLeft"
                    correction = quat_mul(correction, quat_z(90 if right else -90))
            self.correction[name] = quat_mul(inverse(world[name]), correction)
            self.bind[name] = stable(fit(piece, p))
            parent = self.parents[name]
            t = self.bind[name]
            if parent != "root":
                t = sub(t, self.bind[parent])
                self.nodes[self.index[parent]].setdefault("children", []).append(len(self.nodes))
            self.index[name] = len(self.nodes)
            self.nodes.append(dict(name=BONES[name], translation=stable(t)))

    def orientations(self, local):
        world = {"root": local["root"]}
        for name in BONES:
            world[name] = unit(quat_mul(world[self.parents[name]], local[name]))
        return world

    def source_pose(self, local):
        # New bind rotations are identity. Preserve the source's animated
        # rotation *relative* to bind in the new axes, including its root.
        world = self.orientations(local)
        return {name: quat_mul(TURN, quat_mul(world[name], self.correction[name]))
                for name in BONES}

    def inverse_binds(self):
        return [(1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, -x, -y, -z, 1)
                for x, y, z in self.bind.values()]


def mesh(kit, rig, model):
    # The green tunic, sleeves and hood occupy the two atlas columns
    # above the skin tones. Split by triangle UVs so even the hood's
    # face, eyebrows and hair retain their original colour.
    parts = [{}, {}]
    indices = [[], []]
    vertices = []
    for node in kit.gltf["nodes"]:
        if "skin" not in node:
            continue
        piece = node["name"].removeprefix("Rogue_")
        prim, = kit.gltf["meshes"][node["mesh"]]["primitives"]
        attrs = {k: kit.rows(i) for k, i in prim["attributes"].items()}
        points = attrs["POSITION"]
        start = len(vertices)
        for i, p in enumerate(points):
            pos = stable(fit(piece, p))
            normal = stable(fit(piece, p, attrs["NORMAL"][i]))
            uv = attrs["TEXCOORD_0"][i]
            weights = attrs["WEIGHTS_0"][i]
            joints = tuple(rig.index[rig.names[j]] if weight else 0
                           for j, weight in zip(attrs["JOINTS_0"][i], weights))
            vertices.append((pos, normal, uv, joints, weights))
        faces = [i for i, in kit.rows(prim["indices"])]
        for offset in range(0, len(faces), 3):
            tri = faces[offset:offset+3]
            u, v = (sum(axis)/3 for axis in zip(*(attrs["TEXCOORD_0"][i] for i in tri)))
            part = 0 if u < 0.25 and 0.25 < v < 0.5 else 1
            for i in tri:
                indices[part].append((parts[part].setdefault(start+i, len(parts[part])),))
    primitives = []
    for part, lookup in enumerate(parts):
        pos, normals, uvs, joints, weights = zip(*(vertices[i] for i in lookup))
        attributes = {
            "POSITION": model.add(pos, "VEC3", target=34962, bounds=True),
            "NORMAL": model.add(normals, "VEC3", target=34962),
            "TEXCOORD_0": model.add(uvs, "VEC2", target=34962),
            "JOINTS_0": model.add(joints, "VEC4", 5121, 34962),
            "WEIGHTS_0": model.add(weights, "VEC4", target=34962),
        }
        primitives.append(dict(material=part, attributes=attributes,
                               indices=model.add(indices[part], "SCALAR", 5123, 34963)))
    return primitives, vertices


def source_keys(kit, rig, name):
    """Pinned Blender export has LINEAR 30 Hz keys, with constant tracks collapsed."""
    anim = next(a for a in kit.gltf["animations"] if a["name"] == name)
    tracks = {}
    for channel in anim["channels"]:
        target = channel["target"]
        joint = kit.gltf["nodes"][target["node"]]["name"]
        if joint not in BONES and joint != "root":
            continue
        path = target["path"]
        sampler = anim["samplers"][channel["sampler"]]
        if sampler.get("interpolation", "LINEAR") != "LINEAR":
            raise ValueError(f"unexpected interpolation in pinned kit: {name}/{joint}")
        values = kit.rows(sampler["output"])
        if path == "rotation":
            tracks[joint] = [unit(q) for q in values]
        elif path == "translation" and joint == "hips":
            tracks["offset"] = values
    count = max(len(row) for row in tracks.values())
    assert all(len(row) in (2, count) for row in tracks.values())
    for i in range(count):
        keys = {k: row[i if len(row) == count else 0] for k, row in tracks.items()}
        yield rig.source_pose(rig.local | keys), keys["offset"]


def point_down_axis(direction):
    """Quaternion taking a hanging arm's -Y to the requested direction."""
    x, y, z = unit(direction)
    return unit((-z, 0, x, 1 - y))


def stance(rot, aim, name, phase):
    """Keep the lower-body motion and layer a two-handed sight picture over it."""
    if name == "death":
        # The source lands on a much larger hood. Finish the last quarter
        # flat on the back so the smaller head and longer legs can settle.
        settle = min(1, max(0, (phase / math.tau - 0.50) * 4))
        for bone in BONES:
            angle = 90
            if bone.startswith(("lowerleg", "foot", "toes")):
                angle = 77
            elif bone.startswith("upperleg"):
                angle = 95
            pose = quat_x(angle)
            if bone.startswith(("upperarm", "lowerarm", "wrist", "hand")):
                pose = quat_mul(pose, quat_z(40 if bone.endswith(".r") else -40))
            rot[bone] = quat_slerp(rot[bone], pose, settle)
        return
    crouch = name.startswith("crouch")
    if crouch:
        # The pack has no crouch. Fold both knees and shuffle on the
        # alternating steps of the walk, keeping the head facing forwards.
        rot["hips"] = IDENTITY
        rot["spine"] = quat_x(-33 + 1.5 * math.cos(phase))
        for side, sign in (("l", -1), ("r", 1)):
            swing = sign * math.sin(phase) if name == "crouch_move" else 0
            rot[f"upperleg.{side}"] = quat_x(82 + 6 * max(0, swing))
            rot[f"lowerleg.{side}"] = quat_x(-56 + 8 * swing)
            rot[f"foot.{side}"] = rot[f"toes.{side}"] = IDENTITY
    else:
        # Let the shoulders follow the stride without rolling the sight
        # through the full unarmed running motion.
        rot["spine"] = quat_slerp(IDENTITY, rot["spine"], 0.55)

    lean = {"strafe_left": 6, "strafe_right": -6}.get(name, 0)
    bow = -32 if crouch else -12 if name == "sprint" else 0
    rot["chest"] = quat_mul(quat_z(lean), quat_mul(quat_x(bow), aim["chest"]))
    rot["head"] = IDENTITY
    for joint in ("wrist.l", "hand.l"):
        rot[joint] = aim[joint]
    # The kit's rear hand pulls a crossbow string away from the weapon.
    # Tuck that elbow in and bring the palm under the game's upright grip.
    rot["upperarm.l"] = point_down_axis((-0.05, -0.21, 0.01))
    rot["lowerarm.l"] = point_down_axis((0.18, 0.155, -0.175))
    rot["upperarm.r"] = point_down_axis((0.04, -0.20, 0.012))
    rot["lowerarm.r"] = point_down_axis((-0.06, 0.13, -0.23))
    rot["wrist.r"] = rot["hand.r"] = aim["hand.r"]
    rot["handslot.r"] = IDENTITY


def floor_probes(vertices, bind):
    # Evaluate a skinned vertex's Y directly. UV seams and hard normals
    # often duplicate the same weighted point on several triangles.
    probes = set()
    for point, _, _, joints, weights in vertices:
        probes.add(tuple((j, w, *sub(point, bind[j]))
                         for j, w in zip(joints, weights) if w))
    return probes


def animation(rig, model, name, samples, aim, probes):
    roots, tracks = [], {bone: [] for bone in BONES}
    for i, (rot, hip) in enumerate(samples):
        stance(rot, aim, name, 2 * math.pi * i / (len(samples) - 1))
        world = {"hips": (0, 0, 0)}
        for bone in BONES:
            parent = rig.parents[bone]
            local = rot[bone]
            if parent != "root":
                local = quat_mul(inverse(rot[parent]), local)
                offset = rig.nodes[rig.index[bone]]["translation"]
                world[bone] = add(world[parent], rotate(rot[parent], offset))
            tracks[bone].append(stable(unit(local)))

        # The controller supplies the jump's world translation. The retargeted
        # foot lengths change every other root height as well, so solve for
        # ground contact on the actual weighted geometry at every sample.
        rows = [(*quat_matrix(rot[bone])[1], world[bone][1]) for bone in BONES]
        low = min(sum(w * (a*x+b*y+c*z+t)
                      for j, w, x, y, z in probe for a, b, c, t in (rows[j],))
                  for probe in probes)
        z = -hip[2] if name == "death" else 0.17 if name.startswith("crouch") else 0.0
        # Running has a flight phase. When both legs tuck, leave the
        # soles airborne rather than dragging the head below its hit zone.
        stride = name in ("run", "sprint", "strafe_left", "strafe_right")
        lift = max(-low, 0.73) if stride else -low
        roots.append(stable((-hip[0], lift, z)))

    channels, samplers = [], []
    times = model.add([(i/30,) for i in range(len(samples))], "SCALAR", bounds=True)

    def track(bone, path, values):
        output = model.add(values, "VEC4" if path == "rotation" else "VEC3")
        channels.append(dict(sampler=len(samplers), target=dict(node=rig.index[bone], path=path)))
        samplers.append(dict(input=times, output=output, interpolation="LINEAR"))

    track("hips", "translation", roots)
    for bone, values in tracks.items():
        track(bone, "rotation", values)
    return dict(name=name, samplers=samplers, channels=channels)


def main(path):
    kit, model = Kit(SOURCE), Model()
    rig = Rig(kit)
    primitives, vertices = mesh(kit, rig, model)
    probes = floor_probes(vertices, list(rig.bind.values()))
    aim = list(source_keys(kit, rig, "2H_Ranged_Aiming"))[-1][0]
    motions = [animation(rig, model, name, list(source_keys(kit, rig, source)), aim, probes)
               for name, source in CLIPS.items()]
    image, = kit.gltf["images"]
    image["bufferView"] = model.add_view(kit.view(image["bufferView"]))
    model.save(path, {
        "asset": {"version": "2.0", "generator": "tools/gen_kit_character.py",
                  "copyright": "Kay Lousberg, CC0 1.0"},
        "scene": 0, "scenes": [{"nodes": [0, len(rig.nodes)]}],
        "nodes": rig.nodes + [{"name": "Rogue", "mesh": 0, "skin": 0}],
        "skins": [{"joints": list(range(len(rig.nodes))), "skeleton": 0,
                   "inverseBindMatrices": model.add(rig.inverse_binds(), "MAT4")}],
        "meshes": [{"primitives": primitives}],
        "materials": [
            {"name": "team", "pbrMetallicRoughness": {
                "baseColorFactor": [1, 1, 1, 1], "metallicFactor": 0, "roughnessFactor": 0.9}},
            {"name": "rogue", "pbrMetallicRoughness": {
                "baseColorTexture": {"index": 0}, "metallicFactor": 0, "roughnessFactor": 0.8}}],
        "images": [image], "textures": [{"source": 0}],
        "animations": motions,
    })
    print(f"wrote {path} ({path.stat().st_size} bytes), {len(rig.nodes)} joints, {len(motions)} clips")


if __name__ == "__main__":
    main(Path(sys.argv[1]) if len(sys.argv) > 1 else OUTPUT)
