"""Writes the glb files that the animation tests and examples use into Tests/Animation/assets (not in git).

  - tube.glb: the bending tube and its ball (yapt/bending_tube.py), two meshes with one skin. The two primitives of the
    tube share their vertex data, so they become submeshes of one mesh. The clip "bend" goes from BEND_ANGLES[0] to
    BEND_ANGLES[1] in one second
  - humanoid.glb: a figure made of boxes in a T-pose, with bones named and oriented like those of Mixamo, in centimeters
    and z up below an armature node that turns and scales them. A mesh per material, no tangents, no clips
  - humanoid_walk.glb: only the bones of the figure, with the clip "walk"
  - node_matrices.glb and node_transforms.glb: the same static objects, placed with matrices and with translation, rotation
    and scale
  - textures_embedded.glb, textures_external.glb and textures_none.glb: the same two boxes with textures inside of the
    file (in a buffer and as a data URI), in image files next to it, and without them

Tests and examples call get_asset(name), which writes the files again when this script is newer. To write them by hand
(YAPT_BIN_DIR picks the build, like for the tests):

    python Tests/Animation/generate_test_assets.py
"""

import base64
import io
import json
import math
import struct
import sys
from pathlib import Path

import numpy as np
from PIL import Image

ASSET_DIR = Path(__file__).resolve().parent / "assets"

BEND_ANGLES = (-1.0, 2.0)
BEND_DIRECTION = 0.6

ARMATURE_POSITION = [0.3, 0.0, 0.0]
#z up -> y up
ARMATURE_ROTATION = [-math.sqrt(0.5), 0.0, 0.0, math.sqrt(0.5)]
ARMATURE_SCALE = 0.01

#name, parent, joint and end of the bone in meters (y up, facing z), box width and depth, material
SKIN, SHIRT, TROUSERS = range(3)
BONES = [
    ("Hips", None, (0.0, 0.95, 0.0), (0.0, 1.07, 0.0), 0.30, 0.18, TROUSERS),
    ("Spine", "Hips", (0.0, 1.07, 0.0), (0.0, 1.27, 0.0), 0.28, 0.17, SHIRT),
    ("Spine1", "Spine", (0.0, 1.27, 0.0), (0.0, 1.50, 0.0), 0.36, 0.20, SHIRT),
    ("Neck", "Spine1", (0.0, 1.50, 0.0), (0.0, 1.58, 0.0), 0.10, 0.10, SKIN),
    ("Head", "Neck", (0.0, 1.58, 0.0), (0.0, 1.82, 0.0), 0.18, 0.21, SKIN),
]
for side, x in (("Left", 1.0), ("Right", -1.0)):
    BONES += [
        (f"{side}Arm", "Spine1", (0.20 * x, 1.44, 0.0), (0.48 * x, 1.44, 0.0), 0.11, 0.11, SHIRT),
        (f"{side}ForeArm", f"{side}Arm", (0.48 * x, 1.44, 0.0), (0.74 * x, 1.44, 0.0), 0.09, 0.09, SKIN),
        (f"{side}Hand", f"{side}ForeArm", (0.74 * x, 1.44, 0.0), (0.90 * x, 1.44, 0.0), 0.05, 0.10, SKIN),
        (f"{side}UpLeg", "Hips", (0.09 * x, 0.93, 0.0), (0.09 * x, 0.50, 0.0), 0.15, 0.16, TROUSERS),
        (f"{side}Leg", f"{side}UpLeg", (0.09 * x, 0.50, 0.0), (0.09 * x, 0.08, 0.0), 0.12, 0.13, TROUSERS),
        (f"{side}Foot", f"{side}Leg", (0.09 * x, 0.08, 0.0), (0.09 * x, 0.04, 0.19), 0.11, 0.08, SKIN),
    ]
MATERIALS = [("skin", [0.75, 0.45, 0.3]), ("shirt", [0.1, 0.35, 0.6]), ("trousers", [0.15, 0.15, 0.18])]

WALK_DURATION = 1.1
WALK_KEYS = 23


class GlbWriter:
    COMPONENT_TYPES = {"uint8": 5121, "uint16": 5123, "uint32": 5125, "float32": 5126}
    TYPES = {1: "SCALAR", 2: "VEC2", 3: "VEC3", 4: "VEC4", 16: "MAT4"}

    def __init__(self):
        self.content = {"asset": {"version": "2.0"}, "scene": 0, "scenes": [{"nodes": []}], "nodes": [], "bufferViews": [], "accessors": []}
        self._data = bytearray()

    def add(self, data, normalized=False):
        """Returns the index of the accessor. One row per element."""
        data = np.ascontiguousarray(data)
        rows = data.reshape(len(data), -1)
        self.content["accessors"].append({
            "bufferView": self.add_view(data.tobytes()), "componentType": self.COMPONENT_TYPES[data.dtype.name],
            "count": len(rows), "type": self.TYPES[rows.shape[1]], "normalized": normalized,
            "min": rows.min(axis=0).tolist(), "max": rows.max(axis=0).tolist()})
        return len(self.content["accessors"]) - 1

    def add_view(self, data):
        self.content["bufferViews"].append({"buffer": 0, "byteOffset": len(self._data), "byteLength": len(data)})
        self._data += data
        self._data += bytes(-len(self._data) % 4)
        return len(self.content["bufferViews"]) - 1

    def add_node(self, node, parent=None):
        self.content["nodes"].append(node)
        index = len(self.content["nodes"]) - 1
        siblings = self.content["scenes"][0]["nodes"] if parent is None else self.content["nodes"][parent].setdefault("children", [])
        siblings.append(index)
        return index

    def add_to(self, collection, element):
        self.content.setdefault(collection, []).append(element)
        return len(self.content[collection]) - 1

    def add_material(self, name, color):
        return self.add_to("materials", {"name": name, "pbrMetallicRoughness": {
            "baseColorFactor": [*color, 1.0], "metallicFactor": 0.0, "roughnessFactor": 0.6}})

    def save(self, path):
        self.content["buffers"] = [{"byteLength": len(self._data)}]
        text = json.dumps(self.content).encode()
        text += b" " * (-len(text) % 4)
        chunks = struct.pack("<II", len(text), 0x4E4F534A) + text + struct.pack("<II", len(self._data), 0x004E4942) + bytes(self._data)
        path.write_bytes(struct.pack("<4sII", b"glTF", 2, 12 + len(chunks)) + chunks)


# ---------------------------------------------------------------- rotations, as (x, y, z, w)

def multiply(a, b):
    ax, ay, az, aw = a
    bx, by, bz, bw = b
    return np.array([aw * bx + ax * bw + ay * bz - az * by, aw * by - ax * bz + ay * bw + az * bx,
                     aw * bz + ax * by - ay * bx + az * bw, aw * bw - ax * bx - ay * by - az * bz])


def conjugate(q):
    return np.array([-q[0], -q[1], -q[2], q[3]])


def around(axis, angle):
    return np.array([*(np.array(axis) / np.linalg.norm(axis) * math.sin(0.5 * angle)), math.cos(0.5 * angle)])


def to_matrix(q):
    x, y, z, w = q
    return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                     [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                     [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])


def from_y_to(direction):
    direction = np.array(direction) / np.linalg.norm(direction)
    if direction[1] < -0.9999:
        return np.array([1.0, 0.0, 0.0, 0.0])
    q = np.array([direction[2], 0.0, -direction[0], 1.0 + direction[1]])
    return q / np.linalg.norm(q)


# ---------------------------------------------------------------- tube

def write_tube(path):
    from yapt import bending_tube

    writer = GlbWriter()
    joints = []
    for i in range(bending_tube.JOINT_COUNT):
        node = {"name": f"joint_{i}", "translation": [0.0, bending_tube.BONE_LENGTH if i else 0.0, 0.0]}
        joints.append(writer.add_node(node, joints[-1] if joints else None))

    inverse_bind = np.tile(np.eye(4, dtype=np.float32), (len(joints), 1, 1))
    inverse_bind[:, 3, 1] = -np.arange(len(joints)) * bending_tube.BONE_LENGTH #stored by column
    skin = writer.add_to("skins", {"joints": joints, "inverseBindMatrices": writer.add(inverse_bind)})

    materials = [writer.add_material("tube", [0.15, 0.3, 0.6]), writer.add_material("ball", [0.8, 0.35, 0.1])]
    for part, (name, geometry) in enumerate([("tube", bending_tube.create_tube()), ("ball", bending_tube.create_ball())]):
        attributes = {"POSITION": writer.add(geometry.positions), "NORMAL": writer.add(geometry.normals), "TANGENT": writer.add(geometry.tangents),
                      "TEXCOORD_0": writer.add(geometry.uvs), "JOINTS_0": writer.add(geometry.joints), "WEIGHTS_0": writer.add(geometry.weights, normalized=True)}
        indices = geometry.indices.astype(np.uint16)
        for index_offset, index_count, vertex_offset in geometry.submeshes:
            indices[index_offset:index_offset + index_count] += vertex_offset
        all_indices = writer.add(indices)
        primitives = []
        for submesh, (index_offset, index_count, _) in enumerate(geometry.submeshes):
            accessor = {**writer.content["accessors"][all_indices], "byteOffset": 2 * index_offset, "count": index_count}
            primitives.append({"indices": writer.add_to("accessors", accessor), "material": materials[(part + submesh) % 2], "attributes": attributes})
        writer.add_node({"name": name, "mesh": writer.add_to("meshes", {"name": name, "primitives": primitives}), "skin": skin})

    axis = [math.sin(BEND_DIRECTION), 0.0, -math.cos(BEND_DIRECTION)]
    rotations = np.array([around(axis, angle / len(joints)) for angle in BEND_ANGLES], dtype=np.float32)
    sampler = {"input": writer.add(np.array([0.0, 1.0], dtype=np.float32)), "output": writer.add(rotations), "interpolation": "LINEAR"}
    writer.add_to("animations", {"name": "bend", "samplers": [sampler], "channels": [
        {"sampler": 0, "target": {"node": joint, "path": "rotation"}} for joint in joints]})
    writer.save(path)


# ---------------------------------------------------------------- humanoid

def to_armature(position):
    x, y, z = position
    return np.array([x, -z, y]) / ARMATURE_SCALE


def get_rest_pose():
    """Per bone: parent index, joint position and rotation in the space of the armature."""
    index_of = {bone[0]: i for i, bone in enumerate(BONES)}
    return [(index_of.get(parent), to_armature(start), from_y_to(to_armature(end) - to_armature(start))) for _, parent, start, end, _, _, _ in BONES]


def add_armature(writer):
    """Returns the nodes of the bones."""
    armature = writer.add_node({"name": "Armature", "translation": ARMATURE_POSITION, "rotation": ARMATURE_ROTATION, "scale": [ARMATURE_SCALE] * 3})
    rest = get_rest_pose()
    nodes = []
    for bone, (parent, _, _) in zip(BONES, rest):
        translation, rotation = get_local(rest, len(nodes))
        nodes.append(writer.add_node({"name": f"mixamorig:{bone[0]}", "translation": translation.tolist(), "rotation": rotation.tolist()},
                                     armature if parent is None else nodes[parent]))
    return armature, nodes


def get_local(rest, bone):
    parent, position, rotation = rest[bone]
    if parent is None:
        return position, rotation
    _, parent_position, parent_rotation = rest[parent]
    return to_matrix(parent_rotation).T @ (position - parent_position), multiply(conjugate(parent_rotation), rotation)


def create_box(low, high):
    """24 positions, normals and uvs, 36 indices."""
    positions, normals, indices = [], [], []
    for axis in range(3):
        for sign in (-1.0, 1.0):
            normal = np.zeros(3)
            normal[axis] = sign
            u, v = np.roll([1.0, 0.0, 0.0], axis + 1), np.roll([1.0, 0.0, 0.0], axis + 2)
            corners = [normal - u - v, normal + u - v, normal + u + v, normal - u + v]
            base = len(positions)
            positions += [np.where(corner < 0.0, low, high) for corner in corners]
            normals += [normal] * 4
            triangles = [0, 1, 2, 0, 2, 3] if sign > 0.0 else [0, 2, 1, 0, 3, 2]
            indices += [base + corner for corner in triangles]
    uvs = np.tile([[0.0, 0.0], [1.0, 0.0], [1.0, 1.0], [0.0, 1.0]], (6, 1))
    return np.array(positions), np.array(normals), uvs, np.array(indices)


def write_humanoid(path):
    writer = GlbWriter()
    armature, nodes = add_armature(writer)
    rest = get_rest_pose()

    inverse_bind = []
    parts = [[] for _ in MATERIALS]
    for bone, (_, start, end, width, depth, material) in enumerate([bone[1:] for bone in BONES]):
        _, position, rotation = rest[bone]
        matrix = np.eye(4)
        matrix[:3, :3] = to_matrix(rotation)
        matrix[:3, 3] = position
        inverse_bind.append(np.linalg.inv(matrix).T)

        low, high = np.minimum(start, end), np.maximum(start, end)
        size = np.where(high - low > 0.05, 0.0, [width, width, depth])
        corners = np.array([to_armature(low - 0.5 * size), to_armature(high + 0.5 * size)])
        parts[material].append((bone, *create_box(corners.min(axis=0), corners.max(axis=0))))

    primitives = []
    for (name, color), boxes in zip(MATERIALS, parts):
        joints = np.zeros((24 * len(boxes), 4), dtype=np.uint8)
        joints[:, 0] = np.repeat([box[0] for box in boxes], 24)
        weights = np.zeros((len(joints), 4), dtype=np.float32)
        weights[:, 0] = 1.0
        primitives.append({
            "indices": writer.add(np.concatenate([box[4] + 24 * i for i, box in enumerate(boxes)]).astype(np.uint16)),
            "material": writer.add_material(name, color),
            "attributes": {
                "POSITION": writer.add(np.concatenate([box[1] for box in boxes]).astype(np.float32)),
                "NORMAL": writer.add(np.concatenate([box[2] for box in boxes]).astype(np.float32)),
                "TEXCOORD_0": writer.add(np.concatenate([box[3] for box in boxes]).astype(np.float32)),
                "JOINTS_0": writer.add(joints), "WEIGHTS_0": writer.add(weights)}})

    skin = writer.add_to("skins", {"joints": nodes, "inverseBindMatrices": writer.add(np.array(inverse_bind, dtype=np.float32)), "skeleton": nodes[0]})
    writer.add_node({"name": "Humanoid", "mesh": writer.add_to("meshes", {"name": "Humanoid", "primitives": primitives}), "skin": skin}, armature)
    writer.save(path)


def get_walk_turns(phase):
    """Bone -> turn around an axis of the armature, on top of the rest pose. x points to the figure's left, -y forward, z up."""
    swing = math.sin(phase)
    turns = {
        "Hips": around([0.0, 0.0, 1.0], 0.10 * swing),
        "Spine1": around([0.0, 0.0, 1.0], -0.22 * swing),
        "Head": around([0.0, 0.0, 1.0], 0.12 * swing),
    }
    for side, sign in (("Left", 1.0), ("Right", -1.0)):
        step = sign * swing
        turns[f"{side}UpLeg"] = around([1.0, 0.0, 0.0], -0.5 * step)
        turns[f"{side}Leg"] = around([1.0, 0.0, 0.0], 0.15 + 0.45 * (1.0 + sign * math.cos(phase)))
        turns[f"{side}Foot"] = around([1.0, 0.0, 0.0], -0.15 * step)
        turns[f"{side}Arm"] = multiply(around([1.0, 0.0, 0.0], 0.45 * step), around([0.0, 1.0, 0.0], 1.35 * sign))
        turns[f"{side}ForeArm"] = around([0.0, 0.0, 1.0], -0.4 * sign)
    return turns


def write_walk(path):
    writer = GlbWriter()
    _, nodes = add_armature(writer)
    rest = get_rest_pose()

    times = np.linspace(0.0, WALK_DURATION, WALK_KEYS)
    rotations = np.zeros((len(BONES), WALK_KEYS, 4))
    hips = np.tile(rest[0][1], (WALK_KEYS, 1))
    for key, time in enumerate(times):
        phase = 2.0 * math.pi * time / WALK_DURATION
        turns = get_walk_turns(phase)
        hips[key, 2] += 2.0 * math.cos(2.0 * phase) - 2.0
        for bone, (name, *_) in enumerate(BONES):
            parent_rotation = np.array([0.0, 0.0, 0.0, 1.0]) if rest[bone][0] is None else rest[rest[bone][0]][2]
            turn = multiply(conjugate(parent_rotation), multiply(turns.get(name, np.array([0.0, 0.0, 0.0, 1.0])), parent_rotation))
            rotations[bone, key] = multiply(turn, get_local(rest, bone)[1])

    samplers, channels = [], []

    def add_channel(node, path_name, key_times, values):
        samplers.append({"input": key_times, "output": writer.add(np.asarray(values, dtype=np.float32)), "interpolation": "LINEAR"})
        channels.append({"sampler": len(samplers) - 1, "target": {"node": node, "path": path_name}})

    all_keys = writer.add(times.astype(np.float32))
    ends = writer.add(times[[0, -1]].astype(np.float32))
    for bone, node in enumerate(nodes):
        add_channel(node, "translation", all_keys if bone == 0 else ends, hips if bone == 0 else [get_local(rest, bone)[0]] * 2)
        add_channel(node, "rotation", all_keys, rotations[bone])
        add_channel(node, "scale", ends, np.ones((2, 3)))
    writer.add_to("animations", {"name": "walk", "samplers": samplers, "channels": channels})
    writer.save(path)


# ---------------------------------------------------------------- node matrices

def write_nodes(path, use_matrices):
    writer = GlbWriter()
    boxes = [create_box(np.array([-0.3, 0.0, -0.3]), np.array([0.3, 1.4, 0.3])), create_box(np.array([0.3, 0.0, -0.2]), np.array([1.1, 0.4, 0.2])),
             create_box(np.array([-0.2, 1.0, 0.3]), np.array([0.2, 1.3, 0.9]))]
    mesh = writer.add_to("meshes", {"name": "marker", "primitives": [{
        "indices": writer.add(np.concatenate([box[3] + 24 * i for i, box in enumerate(boxes)]).astype(np.uint16)),
        "material": writer.add_material("marker", [0.7, 0.4, 0.1]),
        "attributes": {"POSITION": writer.add(np.concatenate([box[0] for box in boxes]).astype(np.float32)),
                       "NORMAL": writer.add(np.concatenate([box[1] for box in boxes]).astype(np.float32)),
                       "TEXCOORD_0": writer.add(np.concatenate([box[2] for box in boxes]).astype(np.float32))}}]})

    def add(name, translation, rotation, scale, parent=None, with_mesh=True):
        node = {"name": name, "mesh": mesh} if with_mesh else {"name": name}
        if use_matrices:
            matrix = np.eye(4)
            matrix[:3, :3] = to_matrix(rotation) * scale
            matrix[:3, 3] = translation
            node["matrix"] = matrix.T.reshape(-1).tolist()
        else:
            node.update(translation=translation, rotation=np.asarray(rotation).tolist(), scale=scale)
        return writer.add_node(node, parent)

    group = add("group", [0.0, 0.2, -0.5], around([0.0, 1.0, 0.0], 0.4), [1.2, 1.2, 1.2], with_mesh=False)
    turned = add("turned", [-2.4, 0.0, 0.0], around([0.2, 1.0, 0.4], 2.6), [0.8, 1.1, 0.9], group)
    add("child", [0.3, 1.6, 0.2], around([1.0, 0.3, 0.0], -0.7), [0.5, 0.5, 0.5], turned)
    add("mirrored", [0.0, 0.0, 0.0], around([0.0, 1.0, 0.0], 0.5), [1.0, 1.0, -1.0], group)
    add("half_turn", [2.4, 0.0, 0.0], around([0.0, 1.0, 0.0], math.pi), [1.0, 0.7, 1.0], group)
    writer.save(path)


# ---------------------------------------------------------------- textures

def create_images():
    """Name -> content of the file. The first two are the same file, one is used for colors and the other one for data."""
    def encode(pixels, file_type, **options):
        file = io.BytesIO()
        Image.fromarray(np.uint8(pixels)).save(file, file_type, **options)
        return file.getvalue()

    y, x = np.mgrid[0:128, 0:128]
    checker = np.where(((x // 16 + y // 16) % 2 == 0)[..., None], [230, 90, 40], [40, 150, 220])
    checker[:32, :32] = [250, 230, 60] #shows which way is up
    gradient = np.stack([2 * x, 2 * y, np.full_like(x, 60)], axis=-1)
    png = encode(checker, "PNG")
    return {"textures_colors.png": png, "textures_data.png": png, "textures_gradient.jpg": encode(gradient, "JPEG", quality=95)}


def write_textures(path, storage):
    writer = GlbWriter()
    box = create_box(np.array([-0.8, 0.0, -0.8]), np.array([0.8, 1.6, 0.8]))
    attributes = {"POSITION": writer.add(box[0].astype(np.float32)), "NORMAL": writer.add(box[1].astype(np.float32)),
                  "TEXCOORD_0": writer.add(box[2].astype(np.float32))}
    indices = writer.add(box[3].astype(np.uint16))

    if storage is not None:
        for name, data in create_images().items():
            mime_type = "image/png" if name.endswith(".png") else "image/jpeg"
            if storage == "external":
                (path.parent / name).write_bytes(data)
                image = {"uri": name}
            elif name.endswith(".png"):
                image = {"mimeType": mime_type, "bufferView": writer.add_view(data)}
            else:
                image = {"uri": f"data:{mime_type};base64,{base64.b64encode(data).decode()}"}
            writer.add_to("textures", {"source": writer.add_to("images", image)})

    for name, x, textures in (("checker", -1.2, {"baseColorTexture": 0, "metallicRoughnessTexture": 1}), ("gradient", 1.2, {"baseColorTexture": 2})):
        material = writer.add_material(name, [1.0, 1.0, 1.0])
        if storage is not None:
            pbr = writer.content["materials"][material]["pbrMetallicRoughness"]
            pbr.update({key: {"index": index} for key, index in textures.items()})
            if "metallicRoughnessTexture" in textures:
                pbr.update(metallicFactor=1.0, roughnessFactor=1.0)
        mesh = writer.add_to("meshes", {"name": name, "primitives": [{"indices": indices, "material": material, "attributes": attributes}]})
        writer.add_node({"name": name, "mesh": mesh, "translation": [x, 0.01, 0.0], "rotation": around([0.0, 1.0, 0.0], 0.5).tolist()})
    writer.save(path)


WRITERS = {
    "tube.glb": write_tube,
    "humanoid.glb": write_humanoid,
    "humanoid_walk.glb": write_walk,
    "node_matrices.glb": lambda path: write_nodes(path, True),
    "node_transforms.glb": lambda path: write_nodes(path, False),
    "textures_embedded.glb": lambda path: write_textures(path, "embedded"),
    "textures_external.glb": lambda path: write_textures(path, "external"),
    "textures_none.glb": lambda path: write_textures(path, None),
}


def get_asset(name):
    path = ASSET_DIR / name
    if not path.is_file() or path.stat().st_mtime < Path(__file__).stat().st_mtime:
        ASSET_DIR.mkdir(exist_ok=True)
        WRITERS[name](path)
    return path


if __name__ == "__main__":
    sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "IntegratorCompare"))
    import yapt_harness
    for asset in WRITERS:
        print(get_asset(asset))
