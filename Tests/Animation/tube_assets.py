"""Writes tube.glb, the bending tube and its ball (yapt/bending_tube.py), and the same thing stored in other ways.

The two primitives of the tube share their vertex data, so they become submeshes of one mesh. The clip "bend" goes from
BEND_ANGLES[0] to BEND_ANGLES[1] in one second. All variants have to look like tube.glb at every sixtieth of a second,
which the samples of clips are taken at, except for no_normals, which has flat shading."""

import math

import numpy as np

from glb_writer import GlbWriter, around, compose, conjugate, multiply, rotate

BEND_ANGLES = (-1.0, 2.0)
BEND_DIRECTION = 0.6

VARIANTS = {
    "float_weights": "8 bit joints and weights as floats",
    "byte_weights": "weights as normalized 8 bit integers",
    "eight_influences": "two sets of joints and weights",
    "step_keys": "a key per sample without interpolation",
    "cubic_keys": "cubic splines",
    "integer_rotations": "rotations as normalized 16 bit integers",
    "placed": "static nodes above the skeleton, one of them with a matrix, and transforms of the meshes that don't count",
    "extra_nodes": "nodes between the joints that are no joints",
    "mirrored": "a joint with a negative scale and meshes that make up for it",
    "no_inverse_bind": "no inverse bind matrices, and joints without a common root",
    "two_skins": "a skin for the tube and one for the ball",
    "shared_vertices": "primitives with the same vertices, but other joints and weights",
    "interleaved": "all vertex data in one buffer view",
    "sparse": "sparse accessors",
    "no_indices": "no indices",
    "rigid_ball": "the ball is a mesh without a skin below the last joint",
    "rigid_ball_mirrored": "the same with a mirroring node",
    "no_normals": "no normals and tangents",
    "no_tangents": "no tangents. The last strip around the tube has a mirrored mapping, so its vertices are split",
    "lights": "a light below a joint and one on a static node above the skeleton",
}

#of the variant with lights
STAND_POSITION = [1.0, 0.0, 0.5]
LAMP_JOINT = 3
LAMP_POSITION = [0.5, 0.1, 0.0] #relative to the joint


def write_tube(path, variant=""):
    from yapt import bending_tube

    writer = GlbWriter()
    joints, inverse_bind = _add_joints(writer, variant, bending_tube.JOINT_COUNT, bending_tube.BONE_LENGTH)
    mesh_parent = {"name": "tube_parent", "translation": [4.0, 5.0, 6.0], "rotation": [0.6, 0.0, 0.0, 0.8]}
    mesh_parent = writer.add_node(mesh_parent) if variant == "placed" else None

    def add_skin(joint_indices):
        skin = {"joints": [joints[joint] for joint in joint_indices]}
        if inverse_bind is not None:
            skin["inverseBindMatrices"] = writer.add(inverse_bind[joint_indices])
        return writer.add_to("skins", skin)

    last = len(joints) - 1
    skin = add_skin(list(range(len(joints))))
    materials = [writer.add_material("tube", [0.15, 0.3, 0.6]), writer.add_material("ball", [0.8, 0.35, 0.1])]
    for part, (name, geometry) in enumerate([("tube", bending_tube.create_tube()), ("ball", bending_tube.create_ball())]):
        attributes = {"POSITION": geometry.positions, "NORMAL": geometry.normals, "TANGENT": geometry.tangents, "TEXCOORD_0": geometry.uvs}
        indices = geometry.indices.astype(np.uint16)
        for index_offset, index_count, vertex_offset in geometry.submeshes:
            indices[index_offset:index_offset + index_count] += vertex_offset
        node = {"name": name, "skin": skin}
        parent = mesh_parent

        joint_indices = geometry.joints
        if name == "ball" and variant == "two_skins":
            #all of its vertices follow the last joint
            node["skin"] = add_skin([last, last - 1])
            joint_indices = np.where(geometry.weights > 0, last - joint_indices.astype(int), 0).astype(np.uint16)
        is_rigid = name == "ball" and variant.startswith("rigid_ball")
        if is_rigid:
            holder = {"translation": [0.0, 0.2, 0.1], "rotation": around([1.0, 0.0, 0.4], 0.8).tolist(), "scale": [0.5] * 3}
            matrix = compose([0.3, -0.1, 0.2], around([0.2, 1.0, 0.0], -1.9), [-1.5 if variant == "rigid_ball_mirrored" else 1.5, 1.5, 1.5])
            parent = writer.add_node({"name": "holder", **holder}, joints[last])
            node = {"name": name, "matrix": matrix.T.reshape(-1).tolist()}
            bind = compose([0.0, last * bending_tube.BONE_LENGTH, 0.0], [0.0, 0.0, 0.0, 1.0], [1.0] * 3)
            _transform(attributes, indices, np.linalg.inv(bind @ compose(**holder) @ matrix))
        else:
            attributes.update(_get_influences(joint_indices, geometry.weights, variant))
        if variant == "mirrored":
            _transform(attributes, indices, np.diag([-1.0, 1.0, 1.0, 1.0]))
        if variant == "no_normals":
            del attributes["NORMAL"], attributes["TANGENT"]
        if variant == "no_tangents":
            del attributes["TANGENT"]

        ranges = [(index_offset, index_count) for index_offset, index_count, _ in geometry.submeshes]
        primitives = _add_primitives(writer, variant, attributes, indices, ranges)
        for submesh, primitive in enumerate(primitives):
            primitive["material"] = materials[(part + submesh) % 2]
        writer.add_node({**node, "mesh": writer.add_to("meshes", {"name": name, "primitives": primitives})}, parent)
    writer.save(path)


def get_step_rotation(time, joint_count):
    """The rotation of every joint at a time of the clip."""
    axis = [math.sin(BEND_DIRECTION), 0.0, -math.cos(BEND_DIRECTION)]
    return around(axis, (BEND_ANGLES[0] + time * (BEND_ANGLES[1] - BEND_ANGLES[0])) / joint_count)


# ---------------------------------------------------------------- joints and their animation

def _add_joints(writer, variant, count, bone_length):
    """Returns the nodes and the inverse bind matrices, stored by column."""
    writer.add_to("animations", {"name": "bend", "samplers": [], "channels": []})
    if variant == "no_inverse_bind":
        return _add_independent_joints(writer, count, bone_length), None

    joints = []
    parent = None
    for i in range(count):
        translation = [0.0, bone_length if i else 0.0, 0.0]
        node = {"name": f"joint_{i}", "translation": translation}
        get_rotation = lambda time: get_step_rotation(time, count)
        if i == 0 and variant == "placed":
            #the first joint undoes what the nodes above it do
            position, rotation, scale = [0.4, 0.0, -0.3], around([1.0, 0.3, 0.0], 0.8), 0.01
            matrix = compose([30.0, 50.0, -20.0], around([0.0, 1.0, 1.0], -1.1), [2.0] * 3)
            parent = writer.add_node({"name": "armature", "translation": position, "rotation": rotation.tolist(), "scale": [scale] * 3})
            parent = writer.add_node({"name": "matrix", "matrix": matrix.T.reshape(-1).tolist()}, parent)
            undo = conjugate(multiply(rotation, around([0.0, 1.0, 1.0], -1.1)))
            origin = np.linalg.inv(compose(position, rotation, [scale] * 3) @ matrix)[:3, 3]
            node.update(translation=origin.tolist(), scale=[1.0 / (2.0 * scale)] * 3)
            get_rotation = lambda time: multiply(undo, get_step_rotation(time, count))
        elif i > 0 and variant == "extra_nodes":
            turn = around([1.0, 0.5, 0.0], 0.7)
            half = [0.0, 0.5 * bone_length, 0.0]
            parent = writer.add_node({"name": f"between_{i}", "translation": half, "rotation": turn.tolist()}, parent)
            node["translation"] = rotate(conjugate(turn), half).tolist()
            get_rotation = lambda time: multiply(conjugate(turn), get_step_rotation(time, count))
        elif variant == "mirrored":
            if i == 0:
                node["scale"] = [-1.0, 1.0, 1.0]
            else:
                get_rotation = lambda time: get_step_rotation(time, count) * [1.0, -1.0, -1.0, 1.0]
        elif i == 0 and variant == "lights":
            parent = writer.add_node({"name": "stand", "translation": STAND_POSITION, "extensions": _add_light(writer, "stand_light", [1.0, 0.2, 0.2])})
        joints.append(writer.add_node(node, parent))
        parent = joints[-1]
        _add_channel(writer, variant, joints[-1], "rotation", get_rotation)
    if variant == "lights":
        writer.add_node({"name": "lamp", "translation": LAMP_POSITION, "extensions": _add_light(writer, "lamp_light", [0.2, 1.0, 0.2])}, joints[LAMP_JOINT])

    inverse_bind = np.tile(np.eye(4, dtype=np.float32), (count, 1, 1))
    inverse_bind[:, 3, 1] = -np.arange(count) * bone_length
    return joints, inverse_bind


def _add_independent_joints(writer, count, bone_length):
    """Every joint is a root node and has the matrix that its vertices need, with a key per sample."""
    joints = [writer.add_node({"name": f"joint_{i}"}) for i in range(count)]
    for i, joint in enumerate(joints):
        def get_matrix(time):
            matrix = np.eye(4)
            for k in range(i + 1):
                pivot = np.array([0.0, k * bone_length, 0.0])
                step = get_step_rotation(time, count)
                matrix = matrix @ compose(pivot - rotate(step, pivot), step, [1.0] * 3)
            return matrix

        _add_channel(writer, "sampled", joint, "translation", lambda time: get_matrix(time)[:3, 3])
        _add_channel(writer, "sampled", joint, "rotation", lambda time: _power(get_step_rotation(time, count), i + 1))
    return joints


def _power(rotation, exponent):
    result = np.array([0.0, 0.0, 0.0, 1.0])
    for _ in range(exponent):
        result = multiply(result, rotation)
    return result


def _add_channel(writer, variant, node, path, get_value):
    interpolation = "LINEAR"
    if variant == "step_keys":
        #the values change between the samples, so rounded times don't matter
        interpolation = "STEP"
        times = np.array([0.0, *((np.arange(60) + 0.5) / 60.0), 1.0])
        values = np.array([get_value(min(round(time * 60.0 + 0.01), 60) / 60.0) for time in times])
    elif variant == "cubic_keys":
        interpolation = "CUBICSPLINE"
        times = np.linspace(0.0, 1.0, 4)
        slopes = [(get_value(time + 1e-4) - get_value(time - 1e-4)) / 2e-4 for time in times]
        values = np.array([row for time, slope in zip(times, slopes) for row in (slope, get_value(time), slope)])
    else:
        times = np.linspace(0.0, 1.0, 61 if variant == "sampled" else 2)
        values = np.array([get_value(time) for time in times])

    if variant == "integer_rotations":
        output = writer.add(np.rint(values * 32767.0).astype(np.int16), normalized=True)
    elif variant == "sparse":
        output = writer.add_sparse(values.astype(np.float32), np.arange(len(values)))
    else:
        output = writer.add(values.astype(np.float32))
    animation = writer.content["animations"][0]
    animation["samplers"].append({"input": writer.add(times.astype(np.float32)), "output": output, "interpolation": interpolation})
    animation["channels"].append({"sampler": len(animation["samplers"]) - 1, "target": {"node": node, "path": path}})


def _add_light(writer, name, color):
    extension = "KHR_lights_punctual"
    if "extensions" not in writer.content:
        writer.content.update(extensionsUsed=[extension], extensions={extension: {"lights": []}})
    lights = writer.content["extensions"][extension]["lights"]
    lights.append({"name": name, "type": "point", "color": color, "intensity": 1000.0})
    return {extension: {"light": len(lights) - 1}}


# ---------------------------------------------------------------- vertices

def _transform(attributes, indices, matrix):
    """Moves the vertices. The triangles are turned around when the matrix mirrors, so that they face outwards again."""
    linear = matrix[:3, :3]
    mirrored = np.linalg.det(linear) < 0.0

    def normalize(vectors):
        return vectors / np.linalg.norm(vectors, axis=1, keepdims=True)

    attributes["POSITION"] = (attributes["POSITION"] @ linear.T + matrix[:3, 3]).astype(np.float32)
    attributes["NORMAL"] = normalize(attributes["NORMAL"] @ np.linalg.inv(linear)).astype(np.float32)
    tangents = attributes["TANGENT"].copy()
    tangents[:, :3] = normalize(tangents[:, :3] @ linear.T)
    if mirrored:
        tangents[:, 3] *= -1.0
        indices[:] = indices.reshape(-1, 3)[:, [0, 2, 1]].reshape(-1)
    attributes["TANGENT"] = tangents


def _get_influences(joints, weights, variant):
    if variant == "float_weights":
        return {"JOINTS_0": joints.astype(np.uint8), "WEIGHTS_0": (weights / 65535.0).astype(np.float32)}
    if variant == "byte_weights":
        rounded = np.rint(weights / 257.0).astype(np.uint8)
        rounded[:, 0] = 255 - rounded[:, 1]
        return {"JOINTS_0": joints.astype(np.uint8), "WEIGHTS_0": rounded}
    if variant == "eight_influences":
        shares = (weights[:, None, :2] / 65535.0 * np.array([0.4, 0.3, 0.2, 0.1])[:, None]).reshape(-1, 8).astype(np.float32)
        pairs = np.tile(joints[:, :2], (1, 2))
        return {"JOINTS_0": pairs, "WEIGHTS_0": shares[:, :4], "JOINTS_1": pairs, "WEIGHTS_1": shares[:, 4:]}
    return {"JOINTS_0": joints, "WEIGHTS_0": weights}


def _add_primitives(writer, variant, attributes, indices, ranges):
    def add(name, data):
        return writer.add(data, normalized=name.startswith("WEIGHTS") and data.dtype != np.float32)

    if variant == "no_indices":
        return [{"attributes": {name: add(name, data[indices[offset:offset + count]]) for name, data in attributes.items()}} for offset, count in ranges]

    if variant == "interleaved":
        accessors = writer.add_interleaved(attributes)
    elif variant == "sparse":
        some = np.arange(0, len(attributes["POSITION"]), 3)
        accessors = {name: writer.add_sparse(data, some, data, normalized=name.startswith("WEIGHTS")) for name, data in attributes.items()}
    else:
        accessors = {name: add(name, data) for name, data in attributes.items()}

    all_indices = writer.add(indices)
    primitives = []
    for offset, count in ranges:
        accessor = {**writer.content["accessors"][all_indices], "byteOffset": 2 * offset, "count": count}
        primitive = {"indices": writer.add_to("accessors", accessor), "attributes": dict(accessors)}
        if variant == "shared_vertices":
            #the vertices of the other primitive follow the wrong joint
            others = np.setdiff1d(np.arange(len(attributes["POSITION"])), indices[offset:offset + count])
            for name, wrong in (("JOINTS_0", 0), ("WEIGHTS_0", [65535, 0, 0, 0])):
                data = attributes[name].copy()
                data[others] = wrong
                primitive["attributes"][name] = add(name, data)
        elif variant == "sparse":
            triangles = indices[offset:offset + count]
            primitive["indices"] = writer.add_sparse(triangles, np.arange(1, count, 2), triangles)
        primitives.append(primitive)
    return primitives
