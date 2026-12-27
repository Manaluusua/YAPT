"""Writes glb files, and the rotations that the test files need."""

import json
import math
import struct

import numpy as np


class GlbWriter:
    COMPONENT_TYPES = {"uint8": 5121, "int16": 5122, "uint16": 5123, "uint32": 5125, "float32": 5126}
    TYPES = {1: "SCALAR", 2: "VEC2", 3: "VEC3", 4: "VEC4", 16: "MAT4"}

    def __init__(self):
        self.content = {"asset": {"version": "2.0"}, "scene": 0, "scenes": [{"nodes": []}], "nodes": [], "bufferViews": [], "accessors": []}
        self._data = bytearray()

    def add(self, data, normalized=False):
        """Returns the index of the accessor. One row per element."""
        data = np.ascontiguousarray(data)
        return self._add_accessor(data, normalized, bufferView=self.add_view(data.tobytes()))

    def add_sparse(self, data, changed, base=None, normalized=False):
        """The rows in changed are stored on their own. The base has wrong values there, without one all others are 0."""
        data = np.ascontiguousarray(data)
        sparse = {"count": len(changed), "indices": {"bufferView": self.add_view(changed.astype(np.uint16).tobytes()), "componentType": self.COMPONENT_TYPES["uint16"]},
                  "values": {"bufferView": self.add_view(data[changed].tobytes())}}
        if base is None:
            return self._add_accessor(data, normalized, sparse=sparse)
        base = np.ascontiguousarray(base).copy()
        base[changed] = 0
        return self._add_accessor(data, normalized, sparse=sparse, bufferView=self.add_view(base.tobytes()))

    def add_interleaved(self, attributes):
        """name -> accessor, in one buffer view. Integer weights are normalized."""
        vertices = np.concatenate([data.reshape(len(data), -1).copy().view(np.uint8) for data in attributes.values()], axis=1)
        view = self.add_view(np.ascontiguousarray(vertices).tobytes())
        self.content["bufferViews"][view]["byteStride"] = vertices.shape[1]
        accessors, offset = {}, 0
        for name, data in attributes.items():
            normalized = name.startswith("WEIGHTS") and data.dtype != np.float32
            accessors[name] = self._add_accessor(data, normalized, bufferView=view, byteOffset=offset)
            offset += data.nbytes // len(data)
        return accessors

    def _add_accessor(self, data, normalized, **source):
        rows = data.reshape(len(data), -1)
        self.content["accessors"].append({
            **source, "componentType": self.COMPONENT_TYPES[data.dtype.name], "count": len(rows), "type": self.TYPES[rows.shape[1]],
            "normalized": normalized, "min": rows.min(axis=0).tolist(), "max": rows.max(axis=0).tolist()})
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


def rotate(q, v):
    return to_matrix(q) @ v


def compose(translation, rotation, scale):
    matrix = np.eye(4)
    matrix[:3, :3] = to_matrix(rotation) * scale
    matrix[:3, 3] = translation
    return matrix


def from_y_to(direction):
    direction = np.array(direction) / np.linalg.norm(direction)
    if direction[1] < -0.9999:
        return np.array([1.0, 0.0, 0.0, 0.0])
    q = np.array([direction[2], 0.0, -direction[0], 1.0 + direction[1]])
    return q / np.linalg.norm(q)
