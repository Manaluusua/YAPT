"""Writes the glb files that the animation tests and examples use into Tests/Animation/assets (not in git).

  - tube.glb and tube_<variant>.glb: see tube_assets.py
  - humanoid.glb: a figure made of boxes in a T-pose, with bones named and oriented like those of Mixamo, in centimeters
    and z up below an armature node that turns and scales them. A mesh per material, no tangents, no clips. It holds a
    stick in one hand, which is a mesh without a skin
  - humanoid_walk.glb: only the bones of the figure, with the clips "walk", which stays in place, and "walk_curve", which
    moves the hips along a part of a circle
  - humanoid_moves.glb: more clips for these bones: "run", whose loop is in step with the one of "walk", "wave" with the
    right arm and "breathe", which are made for a figure that stands
  - humanoid_nodes.glb: the figure and its walk without a skin, every bone has a mesh of its own
  - humanoid_source.glb and humanoid_tall.glb: figures with other bones, proportions and rest poses, see figure_assets.py
  - humanoid_clips.glb: only the bones of humanoid_source.glb, with the clips "walk_forward", "crouch" and "wave"
  - node_matrices.glb and node_transforms.glb: the same static objects, placed with matrices and with translation, rotation
    and scale
  - moving_nodes.glb: a static object, two that the clip "drive" turns and that have the same mesh, one of them mirrored,
    and one that the clip "wave" turns. There are no skins
  - textures_embedded.glb, textures_external.glb and textures_none.glb: the same two boxes with textures inside of the
    file (in a buffer and as a data URI), in image files next to it, and without them
  - bumps_file.glb, bumps_generated.glb and bumps_flipped.glb: a sphere with a normal map and a mapping that is mirrored on
    one half. With tangents, without them, and with bitangents that point the wrong way
  - bumps_normals.glb: the same sphere with the bumps in its vertex normals, without a normal map
  - bumps_open.glb and bumps_open_normals.glb: only the lower half of the two spheres, with a double sided material
  - box_file.glb, box_generated.glb and box_no_uvs.glb: a box with tangents, without them, and without uvs too

Tests and examples call get_asset(name), which writes a file again when the scripts are newer. To write them by hand
(YAPT_BIN_DIR picks the build, like for the tests):

    python Tests/Animation/generate_test_assets.py
"""

import base64
import io
import math
import sys
from pathlib import Path

import numpy as np
from PIL import Image

import figure_assets
import glb_writer
import tube_assets
from figure_assets import MATERIALS, SHIRT, SKIN, TROUSERS, add_skinned_boxes, create_box
from glb_writer import GlbWriter, around, compose, conjugate, from_y_to, multiply, to_matrix

ASSET_DIR = Path(__file__).resolve().parent / "assets"
SCRIPTS = [__file__, figure_assets.__file__, glb_writer.__file__, tube_assets.__file__]

ARMATURE_POSITION = [0.3, 0.0, 0.0]
#z up -> y up
ARMATURE_ROTATION = [-math.sqrt(0.5), 0.0, 0.0, math.sqrt(0.5)]
ARMATURE_SCALE = 0.01

#name, parent, joint and end of the bone in meters (y up, facing z), box width and depth, material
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

WALK_DURATION = 1.1
WALK_KEYS = 23
RUN_DURATION = 0.7
WAVE_DURATION = 1.6
BREATHE_DURATION = 3.0
#of walk_curve, per loop
CURVE_LENGTH = 1.3
CURVE_ANGLE = math.radians(40.0)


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


def create_body():
    """Per bone: the material, the box (see create_box) and the inverse bind matrix, in the space of the armature."""
    body = []
    for (_, position, rotation), (_, _, start, end, width, depth, material) in zip(get_rest_pose(), BONES):
        low, high = np.minimum(start, end), np.maximum(start, end)
        size = np.where(high - low > 0.05, 0.0, [width, width, depth])
        corners = np.array([to_armature(low - 0.5 * size), to_armature(high + 0.5 * size)])
        body.append((material, create_box(corners.min(axis=0), corners.max(axis=0)), np.linalg.inv(compose(position, rotation, [1.0] * 3))))
    return body


def add_stick(writer, nodes):
    """A mesh in meters below the right hand, with 8 bit indices."""
    positions, normals, uvs, indices = create_box(np.array([-0.025, -0.15, -0.025]), np.array([0.025, 0.75, 0.025]))
    primitive = {"indices": writer.add(indices.astype(np.uint8)), "material": writer.add_material("stick", [0.6, 0.55, 0.1]),
                 "attributes": {"POSITION": writer.add(positions.astype(np.float32)), "NORMAL": writer.add(normals.astype(np.float32)),
                                "TEXCOORD_0": writer.add(uvs.astype(np.float32))}}
    hand = nodes[[bone[0] for bone in BONES].index("RightHand")]
    writer.add_node({"name": "stick", "mesh": writer.add_to("meshes", {"name": "stick", "primitives": [primitive]}), "translation": [0.0, 9.0, 0.0],
                     "rotation": around([1.0, 0.0, 0.2], 1.2).tolist(), "scale": [1.0 / ARMATURE_SCALE] * 3}, hand)


def write_humanoid_nodes(path):
    writer = GlbWriter()
    _, nodes = add_armature(writer)
    materials = [writer.add_material(name, color) for name, color in MATERIALS]
    for node, (material, (positions, normals, uvs, indices), matrix) in zip(nodes, create_body()):
        name = writer.content["nodes"][node]["name"]
        writer.content["nodes"][node]["mesh"] = writer.add_to("meshes", {"name": name, "primitives": [{
            "indices": writer.add(indices.astype(np.uint16)), "material": materials[material],
            "attributes": {"POSITION": writer.add((positions @ matrix[:3, :3].T + matrix[:3, 3]).astype(np.float32)),
                           "NORMAL": writer.add((normals @ matrix[:3, :3].T).astype(np.float32)), "TEXCOORD_0": writer.add(uvs.astype(np.float32))}}]})
    add_stick(writer, nodes)
    add_walk(writer, nodes)
    writer.save(path)


def write_humanoid(path):
    writer = GlbWriter()
    armature, nodes = add_armature(writer)
    body = create_body()
    add_skinned_boxes(writer, "Humanoid", [(material, box) for material, box, _ in body], nodes, [matrix for _, _, matrix in body], armature)
    add_stick(writer, nodes)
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


def get_run_turns(phase):
    swing = math.sin(phase)
    turns = {
        "Hips": around([0.0, 0.0, 1.0], 0.16 * swing),
        "Spine": around([1.0, 0.0, 0.0], 0.2),
        "Spine1": around([0.0, 0.0, 1.0], -0.35 * swing),
        "Head": around([1.0, 0.0, 0.0], -0.15),
    }
    for side, sign in (("Left", 1.0), ("Right", -1.0)):
        step = sign * swing
        turns[f"{side}UpLeg"] = around([1.0, 0.0, 0.0], -0.2 - 0.85 * step)
        turns[f"{side}Leg"] = around([1.0, 0.0, 0.0], 0.3 + 0.8 * (1.0 + sign * math.cos(phase)))
        turns[f"{side}Foot"] = around([1.0, 0.0, 0.0], -0.25 * step)
        turns[f"{side}Arm"] = multiply(around([1.0, 0.0, 0.0], 0.8 * step), around([0.0, 1.0, 0.0], 1.25 * sign))
        turns[f"{side}ForeArm"] = around([0.0, 0.0, 1.0], -1.5 * sign)
    return turns


def get_wave_turns(phase):
    return {
        "Spine1": around([0.0, 1.0, 0.0], 0.06),
        "Head": around([0.0, 1.0, 0.0], 0.15 * math.sin(phase)),
        "LeftArm": around([0.0, 1.0, 0.0], 1.35),
        "RightArm": around([0.0, 1.0, 0.0], 0.35),
        "RightForeArm": around([0.0, 1.0, 0.0], 1.1 + 0.5 * math.sin(2.0 * phase)),
    }


def get_breathe_turns(phase):
    breath = 0.5 - 0.5 * math.cos(phase)
    turns = {"Spine1": around([1.0, 0.0, 0.0], -0.12 * breath), "Head": around([1.0, 0.0, 0.0], 0.1 * breath)}
    for side, sign in (("Left", 1.0), ("Right", -1.0)):
        turns[f"{side}Arm"] = around([0.0, 1.0, 0.0], (1.35 - 0.25 * breath) * sign)
    return turns


def write_walk(path):
    writer = GlbWriter()
    _, nodes = add_armature(writer)
    add_walk(writer, nodes)
    add_walk(writer, nodes, "walk_curve", CURVE_LENGTH, CURVE_ANGLE)
    writer.save(path)


def write_moves(path):
    writer = GlbWriter()
    _, nodes = add_armature(writer)
    add_clip(writer, nodes, "run", RUN_DURATION, 15, get_run_turns, lambda phase: 4.0 * math.cos(2.0 * phase) - 5.0)
    add_clip(writer, nodes, "wave", WAVE_DURATION, 25, get_wave_turns)
    add_clip(writer, nodes, "breathe", BREATHE_DURATION, 13, get_breathe_turns, lambda phase: 0.5 - 0.5 * math.cos(phase),
             get_scales=lambda phase: {"Spine1": 1.06 - 0.06 * math.cos(phase)})
    writer.save(path)


def add_walk(writer, nodes, clip_name="walk", length=0.0, angle=0.0):
    add_clip(writer, nodes, clip_name, WALK_DURATION, WALK_KEYS, get_walk_turns, lambda phase: 2.0 * math.cos(2.0 * phase) - 2.0, length=length, angle=angle)


def add_clip(writer, nodes, clip_name, duration, key_count, get_turns, get_height=lambda phase: 0.0, get_scales=lambda phase: {}, length=0.0, angle=0.0):
    """One loop. get_height: how far the hips are above the rest pose, in centimeters. length and angle: how far they move and turn on the ground."""
    rest = get_rest_pose()
    times = np.linspace(0.0, duration, key_count)
    rotations = np.zeros((len(BONES), key_count, 4))
    scales = np.ones((len(BONES), key_count, 3))
    hips = np.tile(rest[0][1], (key_count, 1))
    for key, time in enumerate(times):
        phase = 2.0 * math.pi * time / duration
        turns = get_turns(phase)
        for name, scale in get_scales(phase).items():
            scales[[bone[0] for bone in BONES].index(name), key] = scale
        hips[key, 2] += get_height(phase)
        for bone, (name, *_) in enumerate(BONES):
            parent_rotation = np.array([0.0, 0.0, 0.0, 1.0]) if rest[bone][0] is None else rest[rest[bone][0]][2]
            turn = multiply(conjugate(parent_rotation), multiply(turns.get(name, np.array([0.0, 0.0, 0.0, 1.0])), parent_rotation))
            rotations[bone, key] = multiply(turn, get_local(rest, bone)[1])

        #the up axis of the armature is z, and the figure looks along -y
        turned = angle * time / duration
        chord = length * time / duration * np.sinc(0.5 * turned / math.pi)
        hips[key, :2] += chord / ARMATURE_SCALE * np.array([math.sin(0.5 * turned), -math.cos(0.5 * turned)])
        rotations[0, key] = multiply(around([0.0, 0.0, 1.0], turned), rotations[0, key])

    samplers, channels = [], []

    def add_channel(node, path_name, key_times, values):
        samplers.append({"input": key_times, "output": writer.add(np.asarray(values, dtype=np.float32)), "interpolation": "LINEAR"})
        channels.append({"sampler": len(samplers) - 1, "target": {"node": node, "path": path_name}})

    all_keys = writer.add(times.astype(np.float32))
    ends = writer.add(times[[0, -1]].astype(np.float32))
    for bone, node in enumerate(nodes):
        add_channel(node, "translation", all_keys if bone == 0 else ends, hips if bone == 0 else [get_local(rest, bone)[0]] * 2)
        add_channel(node, "rotation", all_keys, rotations[bone])
        is_scaled = np.any(scales[bone] != 1.0)
        add_channel(node, "scale", all_keys if is_scaled else ends, scales[bone] if is_scaled else np.ones((2, 3)))
    writer.add_to("animations", {"name": clip_name, "samplers": samplers, "channels": channels})


# ---------------------------------------------------------------- node matrices

def add_marker(writer):
    """A mesh without symmetries."""
    boxes = [create_box(np.array([-0.3, 0.0, -0.3]), np.array([0.3, 1.4, 0.3])), create_box(np.array([0.3, 0.0, -0.2]), np.array([1.1, 0.4, 0.2])),
             create_box(np.array([-0.2, 1.0, 0.3]), np.array([0.2, 1.3, 0.9]))]
    return writer.add_to("meshes", {"name": "marker", "primitives": [{
        "indices": writer.add(np.concatenate([box[3] + 24 * i for i, box in enumerate(boxes)]).astype(np.uint16)),
        "material": writer.add_material("marker", [0.7, 0.4, 0.1]),
        "attributes": {"POSITION": writer.add(np.concatenate([box[0] for box in boxes]).astype(np.float32)),
                       "NORMAL": writer.add(np.concatenate([box[1] for box in boxes]).astype(np.float32)),
                       "TEXCOORD_0": writer.add(np.concatenate([box[2] for box in boxes]).astype(np.float32))}}]})


def write_nodes(path, use_matrices):
    writer = GlbWriter()
    mesh = add_marker(writer)

    def add(name, translation, rotation, scale, parent=None, with_mesh=True):
        node = {"name": name, "mesh": mesh} if with_mesh else {"name": name}
        if use_matrices:
            node["matrix"] = compose(translation, rotation, scale).T.reshape(-1).tolist()
        else:
            node.update(translation=translation, rotation=np.asarray(rotation).tolist(), scale=scale)
        return writer.add_node(node, parent)

    group = add("group", [0.0, 0.2, -0.5], around([0.0, 1.0, 0.0], 0.4), [1.2, 1.2, 1.2], with_mesh=False)
    turned = add("turned", [-2.4, 0.0, 0.0], around([0.2, 1.0, 0.4], 2.6), [0.8, 1.1, 0.9], group)
    add("child", [0.3, 1.6, 0.2], around([1.0, 0.3, 0.0], -0.7), [0.5, 0.5, 0.5], turned)
    add("mirrored", [0.0, 0.0, 0.0], around([0.0, 1.0, 0.0], 0.5), [1.0, 1.0, -1.0], group)
    add("half_turn", [2.4, 0.0, 0.0], around([0.0, 1.0, 0.0], math.pi), [1.0, 0.7, 1.0], group)
    writer.save(path)


def write_moving_nodes(path):
    writer = GlbWriter()
    mesh = add_marker(writer)
    body = writer.add_node({"name": "body", "mesh": mesh, "translation": [0.0, 0.1, 0.0], "rotation": around([0.0, 1.0, 0.0], 0.3).tolist()})
    left = writer.add_node({"name": "left", "mesh": mesh, "translation": [-1.5, 0.6, 0.0], "scale": [0.6] * 3}, body)
    right = writer.add_node({"name": "right", "mesh": mesh, "translation": [1.7, 0.6, 0.0], "scale": [-0.6, 0.6, 0.6]}, body)
    mast = writer.add_node({"name": "mast", "translation": [0.0, 1.5, 0.0]}, body)
    flag = writer.add_node({"name": "flag", "mesh": mesh, "scale": [0.5] * 3}, mast)

    times = writer.add(np.array([0.0, 0.5, 1.0], dtype=np.float32))
    for name, targets in (("drive", [(left, [1.0, 0.0, 0.0]), (right, [1.0, 0.0, 0.2])]), ("wave", [(flag, [0.0, 1.0, 0.0])])):
        samplers = [{"input": times, "output": writer.add(np.array([around(axis, angle) for angle in (0.0, 1.5, 3.0)], dtype=np.float32))} for _, axis in targets]
        writer.add_to("animations", {"name": name, "samplers": samplers, "channels": [
            {"sampler": i, "target": {"node": node, "path": "rotation"}} for i, (node, _) in enumerate(targets)]})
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


# ---------------------------------------------------------------- tangents

BUMP_SEGMENTS = 320


def get_bumps(u, v):
    """Normals whose x points to the right in the image and y up."""
    x, y = 2.0 * math.pi * u, 2.0 * math.pi * v
    normals = np.stack([0.5 * np.cos(2.0 * x + np.sin(y)), 0.5 * np.sin(3.0 * y), np.full_like(x, 0.8)], axis=-1)
    return normals / np.linalg.norm(normals, axis=-1, keepdims=True)


def create_normal_map():
    v, u = (np.mgrid[0:256, 0:256] + 0.5) / 256.0
    normals = get_bumps(u, v)
    file = io.BytesIO()
    Image.fromarray(np.uint8(np.rint((normals * 0.5 + 0.5) * 255.0))).save(file, "PNG")
    return file.getvalue()


def write_bumps(path, tangents, is_open=False):
    """tangents: "file", "flipped" or None. Without them both halves share their vertices, like in a file of a modelling tool.
    With "normals" there is no normal map, the bumps are in the vertex normals."""
    rows = BUMP_SEGMENTS // 2 + 1
    vertices, indices = [], []
    for half, side in enumerate((1.0, -1.0)):
        turns, polar = np.meshgrid(np.arange(BUMP_SEGMENTS // 2 + 1) / BUMP_SEGMENTS + 0.5 * half, np.arange(rows) / (rows - 1))
        angles = turns.reshape(-1) * 2.0 * np.pi
        v = polar.reshape(-1)
        #rounded, so that the vertices at a pole are in one place
        normals = np.round(np.stack([np.sin(np.pi * v) * np.cos(angles), np.cos(np.pi * v), -np.sin(np.pi * v) * np.sin(angles)], axis=1), 6) + 0.0
        u = 2.0 * turns.reshape(-1) if half == 0 else 2.0 - 2.0 * turns.reshape(-1)
        along = side * np.stack([-np.sin(angles), np.zeros_like(angles), -np.cos(angles)], axis=1)
        w = np.full((len(u), 1), side if tangents != "flipped" else -side)
        up = np.stack([-np.cos(np.pi * v) * np.cos(angles), np.sin(np.pi * v), np.cos(np.pi * v) * np.sin(angles)], axis=1)
        first = len(vertices) and len(vertices[0])
        vertices.append(np.concatenate([normals, u[:, None], v[:, None], along, w, up], axis=1))
        row, column = [grid.reshape(-1) for grid in np.meshgrid(np.arange(rows // 2 if is_open else 0, rows - 1), np.arange(BUMP_SEGMENTS // 2), indexing="ij")]
        a = first + row * (BUMP_SEGMENTS // 2 + 1) + column
        b = a + BUMP_SEGMENTS // 2 + 1
        indices += [np.stack([a, b, b + 1], axis=1), np.stack([a, b + 1, a + 1], axis=1)]
    vertices = np.concatenate(vertices).astype(np.float32)
    indices = np.concatenate(indices).reshape(-1)
    if tangents is None:
        _, kept, new_indices = np.unique(np.rint(vertices[:, :5] * 1e4), axis=0, return_index=True, return_inverse=True)
        vertices, indices = vertices[kept], new_indices.reshape(-1)[indices]

    writer = GlbWriter()
    normals, coordinates = vertices[:, :3], vertices[:, 3:5]
    attributes = {"POSITION": normals + np.float32([0.0, 1.0, 0.0])}
    material = writer.add_material("bumps", [0.6, 0.6, 0.6])
    writer.content["materials"][material]["doubleSided"] = is_open
    if tangents == "normals":
        bumps = get_bumps(*coordinates.T)
        attributes["NORMAL"] = bumps[:, :1] * vertices[:, 5:8] + bumps[:, 1:2] * vertices[:, 9:] + bumps[:, 2:] * normals
    else:
        attributes |= {"NORMAL": normals, "TEXCOORD_0": coordinates}
        if tangents is not None:
            attributes["TANGENT"] = vertices[:, 5:9]
        writer.add_to("textures", {"source": writer.add_to("images", {"mimeType": "image/png", "bufferView": writer.add_view(create_normal_map())})})
        writer.content["materials"][material]["normalTexture"] = {"index": 0}
    _add_static_mesh(writer, "bumps", material, attributes, indices)
    writer.save(path)


def write_box(path, tangents, uvs=True):
    positions, normals, coordinates, indices = create_box(np.array([-0.8, 0.0, -0.8]), np.array([0.8, 1.6, 0.8]))
    attributes = {"POSITION": positions, "NORMAL": normals}
    if uvs:
        attributes["TEXCOORD_0"] = coordinates
    if tangents:
        corners = positions.reshape(-1, 4, 3)
        along = (corners[:, 1] - corners[:, 0]) / 1.6
        bitangents = (corners[:, 0] - corners[:, 3]) / 1.6
        w = np.sign(np.sum(np.cross(normals[::4], along) * bitangents, axis=1, keepdims=True))
        attributes["TANGENT"] = np.repeat(np.concatenate([along, w], axis=1), 4, axis=0)
    writer = GlbWriter()
    _add_static_mesh(writer, "box", writer.add_material("box", [0.6, 0.6, 0.6]), attributes, indices)
    writer.save(path)


def _add_static_mesh(writer, name, material, attributes, indices):
    accessors = {key: writer.add(np.ascontiguousarray(value, dtype=np.float32)) for key, value in attributes.items()}
    primitive = {"indices": writer.add(indices.astype(np.uint16)), "material": material, "attributes": accessors}
    writer.add_node({"name": name, "mesh": writer.add_to("meshes", {"name": name, "primitives": [primitive]})})


WRITERS = {
    "tube.glb": tube_assets.write_tube,
    **{f"tube_{variant}.glb": lambda path, variant=variant: tube_assets.write_tube(path, variant) for variant in tube_assets.VARIANTS},
    "humanoid.glb": write_humanoid,
    "humanoid_walk.glb": write_walk,
    "humanoid_moves.glb": write_moves,
    "humanoid_nodes.glb": write_humanoid_nodes,
    "humanoid_source.glb": figure_assets.SOURCE.write,
    "humanoid_tall.glb": figure_assets.TALL.write,
    "humanoid_clips.glb": figure_assets.write_clips,
    "node_matrices.glb": lambda path: write_nodes(path, True),
    "node_transforms.glb": lambda path: write_nodes(path, False),
    "moving_nodes.glb": write_moving_nodes,
    "textures_embedded.glb": lambda path: write_textures(path, "embedded"),
    "textures_external.glb": lambda path: write_textures(path, "external"),
    "textures_none.glb": lambda path: write_textures(path, None),
    "bumps_file.glb": lambda path: write_bumps(path, "file"),
    "bumps_generated.glb": lambda path: write_bumps(path, None),
    "bumps_flipped.glb": lambda path: write_bumps(path, "flipped"),
    "bumps_normals.glb": lambda path: write_bumps(path, "normals"),
    "bumps_open.glb": lambda path: write_bumps(path, "file", is_open=True),
    "bumps_open_normals.glb": lambda path: write_bumps(path, "normals", is_open=True),
    "box_file.glb": lambda path: write_box(path, True),
    "box_generated.glb": lambda path: write_box(path, False),
    "box_no_uvs.glb": lambda path: write_box(path, False, uvs=False),
}


def get_asset(name):
    path = ASSET_DIR / name
    if not path.is_file() or path.stat().st_mtime < max(Path(script).stat().st_mtime for script in SCRIPTS):
        ASSET_DIR.mkdir(exist_ok=True)
        WRITERS[name](path)
    return path


if __name__ == "__main__":
    sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "IntegratorCompare"))
    import yapt_harness
    for asset in WRITERS:
        print(get_asset(asset))
