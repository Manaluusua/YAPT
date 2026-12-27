"""Figures made of boxes whose skeletons differ from the one of humanoid.glb, for retargeting.

  - SOURCE: bones with names like those of Unreal that point along their x axis, in an A-pose, facing x, in meters
  - TALL: names like in Blender, with long legs, short arms that hang down a bit, and a short spine

The clips are made for SOURCE. "walk_forward" and "crouch" keep the feet that stand on the ground flat and where they are, "wave"
only moves the upper body.
"""

import math

import numpy as np

from glb_writer import GlbWriter, around, compose, conjugate, from_y_to, multiply, to_matrix

SKIN, SHIRT, TROUSERS = range(3)
MATERIALS = [("skin", [0.75, 0.45, 0.3]), ("shirt", [0.1, 0.35, 0.6]), ("trousers", [0.15, 0.15, 0.18])]
SIDES = (("left", 1.0), ("right", -1.0))
UP = [0.0, 1.0, 0.0]

WALK_DURATION = 1.2
#how far a foot moves on the ground, relative to the hips
STEP_LENGTH = 0.62
CROUCH_DURATION = 2.4
WAVE_DURATION = 1.6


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


def add_skinned_boxes(writer, name, boxes, joints, inverse_bind, parent):
    """boxes: per joint the material and the box (see create_box). A primitive per material."""
    primitives = []
    for material, (material_name, color) in enumerate(MATERIALS):
        parts = [(joint, *box) for joint, (box_material, box) in enumerate(boxes) if box_material == material]
        vertex_joints = np.zeros((24 * len(parts), 4), dtype=np.uint8)
        vertex_joints[:, 0] = np.repeat([part[0] for part in parts], 24)
        weights = np.zeros((len(vertex_joints), 4), dtype=np.float32)
        weights[:, 0] = 1.0
        primitives.append({
            "indices": writer.add(np.concatenate([part[4] + 24 * i for i, part in enumerate(parts)]).astype(np.uint16)),
            "material": writer.add_material(material_name, color),
            "attributes": {
                "POSITION": writer.add(np.concatenate([part[1] for part in parts]).astype(np.float32)),
                "NORMAL": writer.add(np.concatenate([part[2] for part in parts]).astype(np.float32)),
                "TEXCOORD_0": writer.add(np.concatenate([part[3] for part in parts]).astype(np.float32)),
                "JOINTS_0": writer.add(vertex_joints), "WEIGHTS_0": writer.add(weights)}})

    matrices = np.array([matrix.T for matrix in inverse_bind], dtype=np.float32)
    skin = writer.add_to("skins", {"joints": joints, "inverseBindMatrices": writer.add(matrices), "skeleton": joints[0]})
    writer.add_node({"name": name, "mesh": writer.add_to("meshes", {"name": name, "primitives": primitives}), "skin": skin}, parent)


class Figure:
    """In meters, y up and facing z. The root node turns it.

    names: by the part of the body, "{}" stands for the side. arm_angle: of the arms below the horizontal in the rest pose."""

    def __init__(self, name, root, names, sides, spine_count, upper_leg, lower_leg, ankle, arm, forearm, torso, arm_angle, facing, points_along_x):
        self.name = name
        self.root = root
        self.upper_leg = upper_leg
        self.lower_leg = lower_leg
        self.arm_angle = arm_angle
        self.facing = facing
        self.parts = []
        self.nodes = []
        self._names = names
        self._sides = sides
        self._points_along_x = points_along_x

        self.hips = ankle + lower_leg + upper_leg + 0.02
        chest = f"spine{spine_count - 1}"
        spine = [self.hips + 0.1 + (torso - 0.1) * i / spine_count for i in range(spine_count + 1)]
        self._add("hips", None, [0.0, self.hips, 0.0], [0.0, spine[0], 0.0], 0.30, 0.18, TROUSERS)
        for i in range(spine_count):
            self._add(f"spine{i}", f"spine{i - 1}" if i > 0 else "hips", [0.0, spine[i], 0.0], [0.0, spine[i + 1], 0.0], 0.28 + 0.08 * i / spine_count, 0.18, SHIRT)
        top = spine[-1]
        self._add("neck", chest, [0.0, top, 0.0], [0.0, top + 0.08, 0.0], 0.10, 0.10, SKIN)
        self._add("head", "neck", [0.0, top + 0.08, 0.0], [0.0, top + 0.32, 0.0], 0.18, 0.21, SKIN)
        for side, sign in SIDES:
            down = np.array([sign * math.cos(arm_angle), -math.sin(arm_angle), 0.0])
            shoulder = np.array([0.19 * sign, top - 0.06, 0.0])
            elbow = shoulder + arm * down
            wrist = elbow + forearm * down
            self._add(f"shoulder_{side}", chest, [0.05 * sign, top - 0.06, 0.0], shoulder, 0.10, 0.10, SHIRT)
            self._add(f"upper_arm_{side}", f"shoulder_{side}", shoulder, elbow, 0.10, 0.10, SHIRT)
            self._add(f"forearm_{side}", f"upper_arm_{side}", elbow, wrist, 0.08, 0.08, SKIN)
            self._add(f"hand_{side}", f"forearm_{side}", wrist, wrist + 0.15 * down, 0.05, 0.10, SKIN)
            x = 0.1 * sign
            hip, knee = [x, ankle + lower_leg + upper_leg, 0.0], [x, ankle + lower_leg, 0.0]
            self._add(f"upper_leg_{side}", "hips", hip, knee, 0.15, 0.16, TROUSERS)
            self._add(f"lower_leg_{side}", f"upper_leg_{side}", knee, [x, ankle, 0.0], 0.12, 0.13, TROUSERS)
            self._add(f"foot_{side}", f"lower_leg_{side}", [x, ankle, 0.0], [x, 0.03, 0.13], 0.11, None, SKIN, box=([x - 0.055, 0.0, -0.07], [x + 0.055, ankle, 0.13]))
            self._add(f"toes_{side}", f"foot_{side}", [x, 0.03, 0.13], [x, 0.03, 0.21], 0.11, None, SKIN, box=([x - 0.055, 0.0, 0.13], [x + 0.055, 0.05, 0.21]))

    def _add(self, part, parent, start, end, width, depth, material, box=None):
        self.parts.append((part, parent, np.array(start), np.array(end), width, depth, material, box))

    def get_name(self, part):
        """Of the node for a part."""
        base, _, side = part.rpartition("_")
        return self._names[base].format(self._sides[side]) if side in self._sides else self._names[part]

    def _get_rest(self):
        """Per part: the index of the parent, the position and the rotation."""
        index_of = {part[0]: i for i, part in enumerate(self.parts)}
        rest = []
        for _, parent, start, end, *_ in self.parts:
            rotation = from_y_to(end - start)
            if self._points_along_x:
                rotation = multiply(rotation, multiply(around([0.0, 0.0, 1.0], 0.5 * math.pi), around([1.0, 0.0, 0.0], 0.7)))
            rest.append((index_of.get(parent), start, rotation))
        return rest

    def add_bones(self, writer):
        """Returns the root node and the nodes of the parts."""
        root = writer.add_node({"name": self.root, "rotation": around(UP, self.facing).tolist()})
        rest = self._get_rest()
        nodes = []
        for (part, *_), (parent, position, rotation) in zip(self.parts, rest):
            if parent is not None:
                _, parent_position, parent_rotation = rest[parent]
                position = to_matrix(parent_rotation).T @ (position - parent_position)
                rotation = multiply(conjugate(parent_rotation), rotation)
            nodes.append(writer.add_node({"name": self.get_name(part), "translation": position.tolist(), "rotation": rotation.tolist()}, root if parent is None else nodes[parent]))
        return root, nodes

    def write(self, path):
        writer = GlbWriter()
        root, nodes = self.add_bones(writer)
        boxes, inverse_bind = [], []
        for (_, _, start, end, width, depth, material, box), (_, position, rotation) in zip(self.parts, self._get_rest()):
            if box is None:
                #along the bone
                positions, normals, uvs, indices = create_box(np.array([-0.5 * width, 0.0, -0.5 * depth]), np.array([0.5 * width, np.linalg.norm(end - start), 0.5 * depth]))
                turn = to_matrix(from_y_to(end - start))
                boxes.append((material, (positions @ turn.T + start, normals @ turn.T, uvs, indices)))
            else:
                boxes.append((material, create_box(*[np.array(corner) for corner in box])))
            inverse_bind.append(np.linalg.inv(compose(position, rotation, [1.0] * 3)))
        add_skinned_boxes(writer, self.name, boxes, nodes, inverse_bind, root)
        writer.save(path)

    def add_clip(self, writer, nodes, name, duration, key_count, get_pose):
        """get_pose(phase from 0 to 1) returns part -> turn on top of the rest pose, in the space of the figure, and how far the hips move."""
        rest = self._get_rest()
        times = np.linspace(0.0, duration, key_count)
        rotations = np.zeros((len(self.parts), key_count, 4))
        hips = np.zeros((key_count, 3))
        for key, time in enumerate(times):
            turns, movement = get_pose(time / duration)
            hips[key] = rest[0][1] + movement
            for i, ((part, *_), (parent, _, rotation)) in enumerate(zip(self.parts, rest)):
                parent_rotation = np.array([0.0, 0.0, 0.0, 1.0]) if parent is None else rest[parent][2]
                rotations[i, key] = multiply(conjugate(parent_rotation), multiply(turns.get(part, np.array([0.0, 0.0, 0.0, 1.0])), rotation))

        samplers, channels = [], []

        def add_channel(node, path, key_times, values):
            samplers.append({"input": key_times, "output": writer.add(np.asarray(values, dtype=np.float32)), "interpolation": "LINEAR"})
            channels.append({"sampler": len(samplers) - 1, "target": {"node": node, "path": path}})

        all_keys = writer.add(times.astype(np.float32))
        ends = writer.add(times[[0, -1]].astype(np.float32))
        for i, node in enumerate(nodes):
            #like most exporters, also with keys for the bones that don't move
            add_channel(node, "translation", all_keys if i == 0 else ends, hips if i == 0 else [writer.content["nodes"][node]["translation"]] * 2)
            add_channel(node, "rotation", all_keys, rotations[i])
        writer.add_to("animations", {"name": name, "samplers": samplers, "channels": channels})


SOURCE = Figure(
    "Source", "root", {"hips": "pelvis", "spine0": "spine_01", "spine1": "spine_02", "spine2": "spine_03", "neck": "neck_01", "head": "head",
                       "shoulder": "clavicle_{}", "upper_arm": "upperarm_{}", "forearm": "lowerarm_{}", "hand": "hand_{}",
                       "upper_leg": "thigh_{}", "lower_leg": "calf_{}", "foot": "foot_{}", "toes": "ball_{}"}, {"left": "l", "right": "r"},
    spine_count=3, upper_leg=0.42, lower_leg=0.40, ankle=0.08, arm=0.28, forearm=0.26, torso=0.55, arm_angle=math.radians(50.0), facing=0.5 * math.pi, points_along_x=True)
TALL = Figure(
    "Tall", "Armature", {"hips": "Hips", "spine0": "Spine", "spine1": "Chest", "neck": "Neck", "head": "Head",
                         "shoulder": "Shoulder.{}", "upper_arm": "UpperArm.{}", "forearm": "LowerArm.{}", "hand": "Hand.{}",
                         "upper_leg": "UpperLeg.{}", "lower_leg": "LowerLeg.{}", "foot": "Foot.{}", "toes": "Toe.{}"}, {"left": "L", "right": "R"},
    spine_count=2, upper_leg=0.63, lower_leg=0.60, ankle=0.11, arm=0.22, forearm=0.2, torso=0.42, arm_angle=math.radians(15.0), facing=0.0, points_along_x=False)


# ---------------------------------------------------------------- clips

def _get_arms(figure, swings, bends):
    """Arms that hang down. The angles by side: forwards from there, and of the elbows."""
    turns = {}
    for side, sign in SIDES:
        hang = around([0.0, 0.0, 1.0], -sign * (math.radians(82.0) - figure.arm_angle))
        turns[f"upper_arm_{side}"] = multiply(around([1.0, 0.0, 0.0], -swings[side]), hang)
        turns[f"forearm_{side}"] = multiply(conjugate(hang), multiply(around([1.0, 0.0, 0.0], -bends[side]), hang))
    return turns


def _get_leg(side, lean, bend):
    """lean: of the thigh forwards, bend: of the knee. The foot stays flat."""
    x = [1.0, 0.0, 0.0]
    return {f"upper_leg_{side}": around(x, -lean), f"lower_leg_{side}": around(x, bend), f"foot_{side}": around(x, lean - bend)}


def get_walk_pose(figure, phase):
    length = figure.upper_leg + figure.lower_leg
    reach = 0.5 * STEP_LENGTH
    turns, heights, leans = {}, [], {}
    for side, offset in (("left", 0.0), ("right", 0.5)):
        t = 2.0 * ((phase + offset) % 1.0)
        if t < 1.0:
            #stands still while the body passes over it
            lean, bend = math.asin(reach * (1.0 - 2.0 * t) / length), 0.0
        else:
            lean, bend = -math.asin(reach / length) * math.cos(math.pi * (t - 1.0)), 0.9 * math.sin(math.pi * (t - 1.0))
            lean += 0.4 * bend
        turns.update(_get_leg(side, lean, bend))
        heights.append(figure.upper_leg * math.cos(lean) + figure.lower_leg * math.cos(lean - bend) if t < 1.0 else 0.0)
        leans[side] = lean
    swing = leans["left"] - leans["right"]
    turns.update(_get_arms(figure, {"left": -0.6 * swing, "right": 0.6 * swing}, {"left": 0.35, "right": 0.35}))
    turns["spine1"] = around(UP, 0.15 * swing)
    turns["head"] = around(UP, -0.1 * swing)
    return turns, np.array([0.0, max(heights) - length, 2.0 * STEP_LENGTH * phase])


def get_crouch_pose(figure, phase):
    depth = 0.5 - 0.5 * math.cos(2.0 * math.pi * phase)
    lean = 1.0 * depth
    shin = math.asin(figure.upper_leg * math.sin(lean) / figure.lower_leg)
    turns = {**_get_leg("left", lean, lean + shin), **_get_leg("right", lean, lean + shin)}
    turns["spine0"] = around([1.0, 0.0, 0.0], 0.45 * depth)
    turns["head"] = around([1.0, 0.0, 0.0], -0.35 * depth)
    turns.update(_get_arms(figure, {"left": 1.6 * depth, "right": 1.6 * depth}, {"left": 0.2, "right": 0.2}))
    height = figure.upper_leg * math.cos(lean) + figure.lower_leg * math.cos(shin) - figure.upper_leg - figure.lower_leg
    return turns, np.array([0.0, height, 0.0])


def get_wave_pose(figure, phase):
    turns = _get_arms(figure, {"left": 0.0, "right": 0.0}, {"left": 0.15, "right": 0.0})
    z = [0.0, 0.0, 1.0]
    turns["upper_arm_right"] = around(z, -figure.arm_angle - 0.2)
    turns["forearm_right"] = around(z, -1.0 - 0.5 * math.sin(4.0 * math.pi * phase))
    turns["head"] = around(z, -0.15 * math.sin(2.0 * math.pi * phase))
    return turns, np.zeros(3)


def write_clips(path):
    writer = GlbWriter()
    _, nodes = SOURCE.add_bones(writer)
    SOURCE.add_clip(writer, nodes, "walk_forward", WALK_DURATION, 49, lambda phase: get_walk_pose(SOURCE, min(phase, 1.0 - 1e-9)))
    SOURCE.add_clip(writer, nodes, "crouch", CROUCH_DURATION, 49, lambda phase: get_crouch_pose(SOURCE, phase))
    SOURCE.add_clip(writer, nodes, "wave", WAVE_DURATION, 33, lambda phase: get_wave_pose(SOURCE, phase))
    writer.save(path)
