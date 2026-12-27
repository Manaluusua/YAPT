"""A second implementation of glTF animation and skinning to compare the renderer with, in numpy and double precision.

Written from the glTF 2.0 specification. It must not use code of the loader in yapt/, otherwise both have the same mistakes.
Only for glb files whose data is all inside, without sparse accessors and morph targets. The first scene is used."""

import json
import struct

import numpy as np

COMPONENT_TYPES = {5120: "i1", 5121: "u1", 5122: "<i2", 5123: "<u2", 5125: "<u4", 5126: "<f4"}
COMPONENT_COUNTS = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}


def blend_poses(poses, weights):
    """The weighted average of poses from GlbFile.get_pose."""
    blended = []
    for transforms in zip(*poses):
        average = {}
        for path in transforms[0]:
            values = [np.array(transform[path], dtype=np.float64) for transform in transforms]
            if path == "rotation":
                #both signs are the same rotation, the first one decides
                values = [value if np.dot(value, values[0]) >= 0.0 else -value for value in values]
            average[path] = sum(weight * value for weight, value in zip(weights, values)) / sum(weights)
        blended.append(average)
    return blended


def add_difference(pose, clip_pose, reference_pose, weight):
    """What an additive layer does: the difference between two poses on top of another one."""
    result = []
    for below, clip, reference in zip(pose, clip_pose, reference_pose):
        if "matrix" in below:
            result.append(below)
            continue
        added = {path: np.asarray(below[path]) + weight * (np.asarray(clip[path]) - np.asarray(reference[path])) for path in ("translation", "scale")}
        x, y, z, w = reference["rotation"]
        difference = multiply_rotations([-x, -y, -z, w], clip["rotation"])
        if difference[3] < 0.0:
            difference = -difference
        added["rotation"] = multiply_rotations(below["rotation"], weight * difference + (1.0 - weight) * np.array([0.0, 0.0, 0.0, 1.0]))
        result.append(added)
    return result


def multiply_rotations(a, b):
    a, b = np.array(a, dtype=np.float64), np.array(b, dtype=np.float64)
    return np.append(a[3] * b[:3] + b[3] * a[:3] + np.cross(a[:3], b[:3]), a[3] * b[3] - np.dot(a[:3], b[:3]))


class SkinnedPrimitive:
    """The vertices in the space of the scene. normals are per vertex, uvs None when the file has none."""

    def __init__(self, positions, normals, uvs, indices, material):
        self.positions = positions
        self.normals = normals
        self.uvs = uvs
        self.indices = indices
        self.material = material


class GlbFile:
    def __init__(self, path):
        data = path.read_bytes()
        json_length = struct.unpack_from("<I", data, 12)[0]
        self.json = json.loads(data[20:20 + json_length])
        self._binary = data[28 + json_length:]
        self._nodes = self.json["nodes"]

    def get_clips(self):
        """The number of clips and their lengths in seconds."""
        return [max(self._read(sampler["input"]).max() for sampler in clip["samplers"]) for clip in self.json.get("animations", [])]

    def evaluate(self, clip, time, clip_file=None):
        """The primitives at a time of a clip, in the order of their nodes. The clip can be from a file with nodes of the same names."""
        return self.get_primitives(self.get_pose(clip, time, clip_file))

    def get_clip_index(self, name):
        return [clip["name"] for clip in self.json["animations"]].index(name)

    def get_nodes_below(self, name):
        """The indices of a node and of all below it."""
        found = [[node.get("name") for node in self._nodes].index(name)]
        for index in found:
            found += self._nodes[index].get("children", [])
        return found

    def get_pose(self, clip, time, clip_file=None):
        """Per node: translation, rotation and scale (or the matrix) relative to its parent."""
        transforms = [self._get_transform(node) for node in self._nodes]
        clip_file = clip_file or self
        nodes_by_name = {node.get("name"): i for i, node in enumerate(self._nodes)}
        animation = clip_file.json["animations"][clip]
        for channel in animation["channels"]:
            target = channel["target"]
            if "node" in target and target["path"] != "weights":
                node = target["node"] if clip_file is self else nodes_by_name[clip_file._nodes[target["node"]]["name"]]
                transforms[node][target["path"]] = clip_file._sample(animation["samplers"][channel["sampler"]], target["path"], time)
        return transforms

    def get_primitives(self, transforms):
        """The primitives in a pose."""
        world = [None] * len(self._nodes)

        def visit(index, parent):
            world[index] = parent @ self._compose(transforms[index])
            for child in self._nodes[index].get("children", []):
                visit(child, world[index])

        for root in self.json["scenes"][self.json.get("scene", 0)]["nodes"]:
            visit(root, np.eye(4))

        primitives = []
        for index, node in enumerate(self._nodes):
            if world[index] is None or "mesh" not in node:
                continue
            matrices = None
            if "skin" in node:
                skin = self.json["skins"][node["skin"]]
                matrices = np.array([world[joint] for joint in skin["joints"]])
                if "inverseBindMatrices" in skin:
                    matrices = matrices @ self._read(skin["inverseBindMatrices"]).reshape(-1, 4, 4).transpose(0, 2, 1)
            primitives += [self._transform(primitive, matrices, world[index]) for primitive in self.json["meshes"][node["mesh"]]["primitives"]]
        return primitives

    def _read(self, accessor_index):
        accessor = self.json["accessors"][accessor_index]
        view = self.json["bufferViews"][accessor["bufferView"]]
        dtype = np.dtype(COMPONENT_TYPES[accessor["componentType"]])
        components = COMPONENT_COUNTS[accessor["type"]]
        start = view.get("byteOffset", 0) + accessor.get("byteOffset", 0)
        stride = view.get("byteStride", components * dtype.itemsize)
        rows = [np.frombuffer(self._binary, dtype, components, start + i * stride) for i in range(accessor["count"])]
        data = np.array(rows).astype(np.float64)
        if accessor.get("normalized"):
            data = np.maximum(data / np.iinfo(dtype).max, -1.0)
        return data

    @staticmethod
    def _get_transform(node):
        if "matrix" in node:
            return {"matrix": np.array(node["matrix"], dtype=np.float64).reshape(4, 4).T}
        return {"translation": node.get("translation", [0, 0, 0]), "rotation": node.get("rotation", [0, 0, 0, 1]), "scale": node.get("scale", [1, 1, 1])}

    @staticmethod
    def _compose(transform):
        if "matrix" in transform:
            return transform["matrix"]
        x, y, z, w = np.array(transform["rotation"], dtype=np.float64) / np.linalg.norm(transform["rotation"])
        #columns: the images of the axes, v + 2w(q x v) + 2q x (q x v)
        q = np.array([x, y, z])
        matrix = np.eye(4)
        for axis in range(3):
            unit = np.eye(3)[axis]
            matrix[:3, axis] = (unit + 2.0 * w * np.cross(q, unit) + 2.0 * np.cross(q, np.cross(q, unit))) * transform["scale"][axis]
        matrix[:3, 3] = transform["translation"]
        return matrix

    def _sample(self, sampler, path, time):
        times = self._read(sampler["input"])[:, 0]
        values = self._read(sampler["output"])
        interpolation = sampler.get("interpolation", "LINEAR")
        if interpolation == "CUBICSPLINE":
            in_tangents, values, out_tangents = values[0::3], values[1::3], values[2::3]
        if time <= times[0]:
            return values[0]
        if time >= times[-1]:
            return values[-1]

        key = np.searchsorted(times, time, side="right") - 1
        length = times[key + 1] - times[key]
        t = (time - times[key]) / length
        a, b = values[key], values[key + 1]
        if interpolation == "STEP":
            return a
        if interpolation == "CUBICSPLINE":
            return ((2 * t**3 - 3 * t**2 + 1) * a + length * (t**3 - 2 * t**2 + t) * out_tangents[key] +
                    (-2 * t**3 + 3 * t**2) * b + length * (t**3 - t**2) * in_tangents[key + 1])
        if path != "rotation":
            return (1.0 - t) * a + t * b
        cosine = np.dot(a, b)
        if cosine < 0.0:
            b, cosine = -b, -cosine
        angle = np.arccos(min(cosine, 1.0))
        if angle < 1e-6:
            return (1.0 - t) * a + t * b
        return (np.sin((1.0 - t) * angle) * a + np.sin(t * angle) * b) / np.sin(angle)

    def _blend(self, attributes, matrices, count):
        blended = np.zeros((count, 4, 4))
        weight_sum = np.zeros(count)
        level = 0
        while f"JOINTS_{level}" in attributes:
            joints = self._read(attributes[f"JOINTS_{level}"]).astype(int)
            weights = self._read(attributes[f"WEIGHTS_{level}"])
            for influence in range(4):
                blended += weights[:, influence, None, None] * matrices[joints[:, influence]]
                weight_sum += weights[:, influence]
            level += 1
        return blended / weight_sum[:, None, None]

    def _transform(self, primitive, matrices, node_matrix):
        """matrices are those of the joints, None without a skin."""
        attributes = primitive["attributes"]
        positions = self._read(attributes["POSITION"])
        uvs = self._read(attributes["TEXCOORD_0"]) if "TEXCOORD_0" in attributes else None
        blended = np.tile(node_matrix, (len(positions), 1, 1)) if matrices is None else self._blend(attributes, matrices, len(positions))

        indices = self._read(primitive["indices"])[:, 0].astype(np.uint32) if "indices" in primitive else np.arange(len(positions), dtype=np.uint32)
        if "NORMAL" in attributes:
            normals = self._read(attributes["NORMAL"])
        else:
            #flat ones of the undeformed mesh, every corner of a triangle becomes a vertex
            positions, blended = positions[indices], blended[indices]
            uvs = None if uvs is None else uvs[indices]
            indices = np.arange(len(indices), dtype=np.uint32)
            corners = positions.reshape(-1, 3, 3)
            normals = np.repeat(np.cross(corners[:, 1] - corners[:, 0], corners[:, 2] - corners[:, 0]), 3, axis=0)

        positions = np.einsum("vij,vj->vi", blended[:, :3, :3], positions) + blended[:, :3, 3]
        normals = np.einsum("vji,vj->vi", np.linalg.inv(blended[:, :3, :3]), normals)
        normals /= np.linalg.norm(normals, axis=1, keepdims=True)
        if np.linalg.det(blended[0, :3, :3]) < 0.0:
            indices = indices.reshape(-1, 3)[:, ::-1].reshape(-1)
        return SkinnedPrimitive(positions, normals, uvs, indices, primitive.get("material"))
