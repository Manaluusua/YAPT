"""Typed access to the accessors and node transforms of a glTF file that pygltflib has loaded."""

import base64
from urllib.parse import unquote_to_bytes

import numpy as np
from pygltflib import Accessor, Buffer, BufferView

COMPONENT_TYPES = {5120: np.int8, 5121: np.uint8, 5122: np.int16, 5123: np.uint16, 5125: np.uint32, 5126: np.float32}
COMPONENT_COUNTS = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT2": 4, "MAT3": 9, "MAT4": 16}

#the animation channels that move nodes
TRANSFORM_PATHS = ("translation", "rotation", "scale")

MAX_INFLUENCES = 8
WEIGHT_SUM = 65535


class GltfReader:
    def __init__(self, gltf):
        self._gltf = gltf
        self._buffers = {}
        self._plain_accessors = {}

    def get_buffer(self, buffer_index):
        """The bytes of a buffer. They stay valid as long as the returned array."""
        if buffer_index not in self._buffers:
            buffer = self._gltf.buffers[buffer_index]
            data = getattr(buffer, "added_data", None)
            if data is None:
                data = self._gltf.binary_blob() if buffer.uri is None else self._gltf.get_data_from_buffer_uri(buffer.uri)
                data = np.frombuffer(data, dtype=np.uint8)
            self._buffers[buffer_index] = data
        return self._buffers[buffer_index]

    def get_image_file(self, image):
        """The bytes of an image file that is stored inside of the file, in a buffer or as a data URI."""
        if image.bufferView is not None:
            view = self._gltf.bufferViews[image.bufferView]
            start = view.byteOffset or 0
            return self.get_buffer(view.buffer)[start:start + view.byteLength].tobytes()
        header, data = image.uri.split(",", 1)
        return base64.b64decode(data) if header.endswith(";base64") else unquote_to_bytes(data)

    def read(self, accessor_index):
        """(element count, component count) in the type that the file has."""
        accessor = self._gltf.accessors[accessor_index]
        components = COMPONENT_COUNTS[accessor.type]
        data = self._read_view(accessor, accessor.componentType, accessor.count, components)
        sparse = accessor.sparse
        if sparse is not None:
            data = data.copy()
            changed = self._read_view(sparse.indices, sparse.indices.componentType, sparse.count, 1).reshape(-1)
            data[changed] = self._read_view(sparse.values, accessor.componentType, sparse.count, components)
        return data

    def _read_view(self, source, component_type, count, components):
        dtype = np.dtype(COMPONENT_TYPES[component_type])
        if source.bufferView is None:
            return np.zeros((count, components), dtype)
        view = self._gltf.bufferViews[source.bufferView]
        return np.ndarray((count, components), dtype, self.get_buffer(view.buffer), (view.byteOffset or 0) + (source.byteOffset or 0),
                          (view.byteStride or components * dtype.itemsize, dtype.itemsize))

    def read_floats(self, accessor_index):
        """read() as float32. Normalized integers are converted to -1..1 or 0..1."""
        data = self.read(accessor_index)
        if data.dtype == np.float32 or not self._gltf.accessors[accessor_index].normalized:
            return data.astype(np.float32)
        return np.maximum(data.astype(np.float32) / np.iinfo(data.dtype).max, -1.0)

    def get_plain_accessor(self, accessor_index):
        """The accessor itself when a buffer has all of its elements. Otherwise (sparse) the index of a copy for which that is true."""
        accessor = self._gltf.accessors[accessor_index]
        if accessor.sparse is None and accessor.bufferView is not None:
            return accessor_index
        if accessor_index not in self._plain_accessors:
            self._plain_accessors[accessor_index] = self.add(self.read(accessor_index), accessor.type, accessor.normalized)
        return self._plain_accessors[accessor_index]

    def add(self, data, accessor_type, normalized=False):
        """Adds an array to the file in memory, with a buffer of its own. Returns the index of the new accessor."""
        return self.add_joined([data], accessor_type, normalized)[0]

    def add_joined(self, arrays, accessor_type, normalized=False):
        """Adds arrays of the same type, one after the other in one buffer view. Returns the indices of their accessors."""
        data = np.ascontiguousarray(arrays[0] if len(arrays) == 1 else np.concatenate(arrays))
        buffer = Buffer(byteLength=data.nbytes)
        buffer.added_data = data.reshape(-1).view(np.uint8)
        self._gltf.buffers.append(buffer)
        self._gltf.bufferViews.append(BufferView(buffer=len(self._gltf.buffers) - 1, byteOffset=0, byteLength=data.nbytes))
        component_type = next(key for key, value in COMPONENT_TYPES.items() if value == data.dtype)
        indices = []
        offset = 0
        for array in arrays:
            indices.append(len(self._gltf.accessors))
            self._gltf.accessors.append(Accessor(bufferView=len(self._gltf.bufferViews) - 1, byteOffset=offset, componentType=component_type,
                                                 count=len(array), type=accessor_type, normalized=normalized))
            offset += array.nbytes
        return indices


def is_skinned(primitive):
    return primitive.attributes.JOINTS_0 is not None and primitive.attributes.WEIGHTS_0 is not None


def read_influences(reader, primitive):
    """The joints and weights of a primitive in the layout of the renderer's extra vertex buffer, see Renderer::createPoseSlot.

    (vertex count, 8) uint16 for up to four influences: four joints and four weights. (vertex count, 16) for up to eight."""
    attributes = vars(primitive.attributes)
    joints, weights = [], []
    while attributes.get(f"JOINTS_{len(joints)}") is not None and attributes.get(f"WEIGHTS_{len(joints)}") is not None:
        weights.append(reader.read_floats(attributes[f"WEIGHTS_{len(joints)}"]))
        joints.append(reader.read(attributes[f"JOINTS_{len(joints)}"]))
    joints = np.concatenate(joints, axis=1).astype(np.uint16)
    weights = np.maximum(np.concatenate(weights, axis=1), 0.0).astype(np.float64)

    order = np.argsort(-weights, axis=1, kind="stable")[:, :MAX_INFLUENCES]
    joints = np.take_along_axis(joints, order, axis=1)
    weights = np.take_along_axis(weights, order, axis=1)
    sums = weights.sum(axis=1, keepdims=True)
    #vertices without weights follow the first joint
    weights = np.divide(weights, sums, out=np.zeros_like(weights), where=sums > 0.0)
    rounded = np.rint(weights * WEIGHT_SUM).astype(np.int64)
    rounded[:, 0] += WEIGHT_SUM - rounded.sum(axis=1)
    joints[rounded == 0] = 0

    if not rounded[:, 4:].any():
        return np.concatenate([joints[:, :4], rounded[:, :4].astype(np.uint16)], axis=1)
    return np.concatenate([joints[:, :4], rounded[:, :4].astype(np.uint16), joints[:, 4:], rounded[:, 4:].astype(np.uint16)], axis=1)


def get_node_transform(node):
    """Translation, rotation (x, y, z, w) and scale as lists. Matrices are split."""
    if node.matrix is not None:
        return split_matrix(get_node_matrix(node), node.name)
    return node.translation or [0.0, 0.0, 0.0], node.rotation or [0.0, 0.0, 0.0, 1.0], node.scale or [1.0, 1.0, 1.0]


def get_node_matrix(node):
    """(4, 4), for column vectors."""
    if node.matrix is not None:
        return np.array(node.matrix, dtype=np.float64).reshape(4, 4).T
    return compose_transform(*get_node_transform(node))


def get_matrix_above(gltf, parents, node, stop_nodes=()):
    """The nearest of stop_nodes that is the node itself or above it, and the node's matrix relative to that one. Without
    any the result is None and the matrix relative to the scene."""
    matrix = np.eye(4)
    while node is not None and node not in stop_nodes:
        matrix = get_node_matrix(gltf.nodes[node]) @ matrix
        node = parents.get(node)
    return node, matrix


def split_matrix(matrix, name):
    """Translation, rotation (x, y, z, w) and scale as lists."""
    linear = matrix[:3, :3]
    translation = matrix[:3, 3].tolist()
    scale = np.linalg.norm(linear, axis=0)
    if scale.min() == 0.0:
        return translation, [0.0, 0.0, 0.0, 1.0], scale.tolist()
    if np.linalg.det(linear) < 0.0:
        scale[0] = -scale[0]
    axes = linear / scale
    if np.abs(axes.T @ axes - np.eye(3)).max() > 1e-3:
        print(f"the matrix of node {name} has shear, which is dropped")

    #the eigenvector of the largest eigenvalue is the rotation closest to the axes
    (xx, xy, xz), (yx, yy, yz), (zx, zy, zz) = axes
    values, vectors = np.linalg.eigh([[xx - yy - zz, xy + yx, xz + zx, zy - yz],
                                      [xy + yx, yy - xx - zz, yz + zy, xz - zx],
                                      [xz + zx, yz + zy, zz - xx - yy, yx - xy],
                                      [zy - yz, xz - zx, yx - xy, xx + yy + zz]])
    return translation, vectors[:, np.argmax(values)].tolist(), scale.tolist()


def compose_transform(translation, rotation, scale):
    x, y, z, w = np.array(rotation, dtype=np.float64) / np.linalg.norm(rotation)
    matrix = np.eye(4)
    matrix[:3, :3] = np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                               [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                               [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]]) * scale
    matrix[:3, 3] = translation
    return matrix


def get_animated_nodes(animation):
    return {channel.target.node for channel in animation.channels if channel.target.node is not None and channel.target.path in TRANSFORM_PATHS}


def get_parents(gltf):
    """Node index -> index of the parent, without the root nodes."""
    return {child: index for index, node in enumerate(gltf.nodes) for child in node.children or []}


def get_nodes_above(parents, nodes):
    """The nodes and everything above them."""
    result = set()
    for node in nodes:
        while node is not None and node not in result:
            result.add(node)
            node = parents.get(node)
    return result


def get_scene_nodes(gltf):
    """Indices of all nodes of the default scene, parents first."""
    nodes = []
    stack = list(reversed(gltf.scenes[gltf.scene or 0].nodes))
    while stack:
        nodes.append(stack.pop())
        stack += reversed(gltf.nodes[nodes[-1]].children or [])
    return nodes
