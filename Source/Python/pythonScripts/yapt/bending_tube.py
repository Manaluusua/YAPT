"""
A tube with a ball on top that bends along a chain of joints, the test mesh for pose slots.

The tube (two submeshes: side and caps) and the ball are two skinned meshes that share their joints, so they go into one
pose slot. skin() does the same as the renderer's skinning pass, for static copies to compare with.
Shared by examples/load_pose_slot_scene.py and the tests in Tests/Animation.
"""

import math

import numpy as np

from py_yapt import (vec3, ResourceUsageBits, VertexBufferLayout, MeshAttribute, ResourceFormat, AttributeSemanticName)

JOINT_COUNT = 8
HEIGHT = 3.0
RADIUS = 0.35
BALL_RADIUS = 0.6
RINGS = 48
SEGMENTS = 32

BONE_LENGTH = HEIGHT / JOINT_COUNT


class Geometry:
    """submeshes is a list of (index offset, index count, vertex offset), the indices are relative to the vertex offset.
    tangents can be None."""

    def __init__(self, positions, normals, tangents, uvs, indices, submeshes):
        self.positions = np.asarray(positions, dtype=np.float32)
        self.normals = np.asarray(normals, dtype=np.float32)
        self.tangents = None if tangents is None else np.asarray(tangents, dtype=np.float32)
        self.uvs = np.asarray(uvs, dtype=np.float32)
        self.indices = np.asarray(indices, dtype=np.uint32)
        self.submeshes = submeshes
        self.joints, self.weights = _get_influences(self.positions[:, 1])

    def get_bounds(self):
        return self.positions.min(axis=0), self.positions.max(axis=0)


def _get_influences(heights):
    """The two nearest joints of every vertex. Joint i moves the piece of the tube that starts at i * BONE_LENGTH."""
    along = np.clip(heights / BONE_LENGTH - 0.5, 0.0, JOINT_COUNT - 1.0)
    first = np.minimum(along.astype(np.uint32), JOINT_COUNT - 2)
    second_weight = np.rint((along - first) * 65535.0).astype(np.uint32)

    joints = np.zeros((len(heights), 4), dtype=np.uint16)
    weights = np.zeros((len(heights), 4), dtype=np.uint16)
    joints[:, 0] = first
    joints[:, 1] = first + 1
    weights[:, 0] = 65535 - second_weight
    weights[:, 1] = second_weight
    return joints, weights


def _grid_indices(rows, columns):
    row, column = np.meshgrid(np.arange(rows - 1), np.arange(columns), indexing="ij")
    next_column = (column + 1) % columns
    a, b = row * columns + column, (row + 1) * columns + column
    c, d = (row + 1) * columns + next_column, row * columns + next_column
    return np.stack([a, b, c, a, c, d], axis=-1).reshape(-1)


def create_tube(rings=RINGS, segments=SEGMENTS):
    angles = 2.0 * np.pi * np.arange(segments) / segments
    circle = np.stack([np.cos(angles), np.zeros(segments), np.sin(angles)], axis=1)
    along = np.stack([-np.sin(angles), np.zeros(segments), np.cos(angles), np.ones(segments)], axis=1)

    side = np.concatenate([circle * RADIUS + [0.0, HEIGHT * i / (rings - 1), 0.0] for i in range(rings)])
    positions, normals, tangents = [side], [np.tile(circle, (rings, 1))], [np.tile(along, (rings, 1))]
    side_indices = _grid_indices(rings, segments)

    cap_indices = []
    for cap, (height, up) in enumerate([(0.0, -1.0), (HEIGHT, 1.0)]):
        center = cap * (segments + 1)
        positions.append(np.concatenate([[[0.0, height, 0.0]], circle * RADIUS + [0.0, height, 0.0]]))
        normals.append(np.tile([0.0, up, 0.0], (segments + 1, 1)))
        tangents.append(np.tile([1.0, 0.0, 0.0, 1.0], (segments + 1, 1)))
        for i in range(segments):
            edge = [center + 1 + i, center + 1 + (i + 1) % segments]
            cap_indices += [center] + (edge if up < 0.0 else edge[::-1])

    submeshes = [(0, len(side_indices), 0), (len(side_indices), len(cap_indices), len(side))]
    positions = np.concatenate(positions)
    around = np.arctan2(positions[:, 2], positions[:, 0]) / (2.0 * np.pi) + 0.5
    uvs = np.stack([around, positions[:, 1] / HEIGHT], axis=1)
    return Geometry(positions, np.concatenate(normals), np.concatenate(tangents), uvs,
                    np.concatenate([side_indices, np.array(cap_indices)]), submeshes)


def create_ball(segments=SEGMENTS):
    rows = segments // 2 + 1
    polar = np.pi * np.arange(rows) / (rows - 1)
    angles = 2.0 * np.pi * np.arange(segments) / segments
    polar, angles = [grid.reshape(-1) for grid in np.meshgrid(polar, angles, indexing="ij")]
    normals = np.stack([np.sin(polar) * np.cos(angles), -np.cos(polar), np.sin(polar) * np.sin(angles)], axis=1)
    tangents = np.stack([-np.sin(angles), np.zeros(len(angles)), np.cos(angles), np.ones(len(angles))], axis=1)
    uvs = np.stack([angles, polar], axis=1) / [2.0 * np.pi, np.pi]
    positions = normals * BALL_RADIUS + [0.0, HEIGHT + 0.7 * BALL_RADIUS, 0.0]

    #the triangles at the poles that have no area
    triangles = _grid_indices(rows, segments).reshape(-1, 3)
    corners = positions[triangles]
    area = np.linalg.norm(np.cross(corners[:, 1] - corners[:, 0], corners[:, 2] - corners[:, 0]), axis=1)
    indices = triangles[area > 1e-6 * area.max()].reshape(-1)
    return Geometry(positions, normals, tangents, uvs, indices, [(0, len(indices), 0)])


def bend(angle, direction=0.0):
    """Joint matrices (JOINT_COUNT, 3, 4) that spread the angle over the joints. The tube bends towards direction, an angle around y."""
    axis = np.array([math.sin(direction), 0.0, -math.cos(direction)])
    cross = np.array([[0.0, -axis[2], axis[1]], [axis[2], 0.0, -axis[0]], [-axis[1], axis[0], 0.0]])
    step = angle / JOINT_COUNT
    rotation = np.eye(3) + math.sin(step) * cross + (1.0 - math.cos(step)) * (cross @ cross)

    matrices = np.empty((JOINT_COUNT, 3, 4))
    world = np.eye(4)
    for joint in range(JOINT_COUNT):
        pivot = np.array([0.0, joint * BONE_LENGTH, 0.0])
        local = np.eye(4)
        local[:3, :3] = rotation
        local[:3, 3] = pivot - rotation @ pivot
        world = world @ local
        matrices[joint] = world[:3]
    return matrices.astype(np.float32)


def skin(geometry, matrices):
    """The geometry in the pose of the matrices. Only for rotations and translations."""
    weights = geometry.weights.astype(np.float64) / 65535.0
    blended = np.einsum("vi,vijk->vjk", weights, np.asarray(matrices, dtype=np.float64)[geometry.joints])
    linear = blended[:, :, :3]

    def transform(vectors):
        return np.einsum("vjk,vk->vj", linear, vectors.astype(np.float64))

    def normalize(vectors):
        return vectors / np.linalg.norm(vectors, axis=1, keepdims=True)

    #the cofactor matrix, like skinVertices.comp
    cofactor = np.stack([np.cross(linear[:, 1], linear[:, 2]), np.cross(linear[:, 2], linear[:, 0]),
                         np.cross(linear[:, 0], linear[:, 1])], axis=1)
    normals = normalize(np.einsum("vjk,vk->vj", cofactor, geometry.normals.astype(np.float64)))
    tangents = transform(geometry.tangents[:, :3])
    tangents = normalize(tangents - normals * np.sum(normals * tangents, axis=1, keepdims=True))
    return Geometry(transform(geometry.positions) + blended[:, :, 3], normals,
                    np.concatenate([tangents, geometry.tangents[:, 3:]], axis=1), geometry.uvs, geometry.indices,
                    geometry.submeshes)


def get_posed_bounds(geometries, matrices, margin=0.001):
    """Box around the deformed geometries for PoseSlot.setPose."""
    bounds = [skin(geometry, matrices).get_bounds() for geometry in geometries]
    return (vec3((np.min([b[0] for b in bounds], axis=0) - margin).tolist()),
            vec3((np.max([b[1] for b in bounds], axis=0) + margin).tolist()))


def _create_buffer(renderer, name, data):
    usage = (ResourceUsageBits.COPY_DESTINATION | ResourceUsageBits.VERTEX_BUFFER | ResourceUsageBits.INDEX_BUFFER |
             ResourceUsageBits.ACCELERATION_STRUCTURE_BUILD_INPUT)
    buffer = renderer.createBuffer(name, usage, data.nbytes)
    buffer.upload(0, data.nbytes, data.ctypes.data, 0)
    return buffer


def _get_attributes(geometry):
    attributes = [
        (geometry.positions, ResourceFormat.RGB32_SFLOAT, AttributeSemanticName.POSITION),
        (geometry.normals, ResourceFormat.RGB32_SFLOAT, AttributeSemanticName.NORMAL),
        (geometry.tangents, ResourceFormat.RGBA32_SFLOAT, AttributeSemanticName.TANGENT),
        (geometry.uvs, ResourceFormat.RG32_SFLOAT, AttributeSemanticName.TEXCOORD),
    ]
    return [attribute for attribute in attributes if attribute[0] is not None]


def create_mesh(renderer, name, geometry, skinned):
    """A mesh with meshlets. A skinned one also gets the joints and weights, which it needs to be in a pose slot."""
    attributes = _get_attributes(geometry)
    stride = sum(data.shape[1] for data, _, _ in attributes) * np.dtype(np.float32).itemsize
    layouts = [VertexBufferLayout([MeshAttribute(fmt, semantic, 0) for _, fmt, semantic in attributes], stride)]
    if skinned:
        layouts.append(VertexBufferLayout([
            MeshAttribute(ResourceFormat.RGBA16_UINT, AttributeSemanticName.JOINTS, 0),
            MeshAttribute(ResourceFormat.RGBA16_UNORM, AttributeSemanticName.WEIGHTS, 0),
        ], 16))

    mesh = renderer.createMesh(name, layouts, len(geometry.positions), len(geometry.submeshes), False)
    set_vertices(renderer, mesh, name, geometry)
    if skinned:
        influences = np.concatenate([geometry.joints, geometry.weights], axis=1)
        mesh.setVertexBuffer(1, _create_buffer(renderer, f"{name}_influences", influences), 0)
    set_triangles(renderer, mesh, name, geometry)
    return mesh


def set_vertices(renderer, mesh, name, geometry):
    """Also for a mesh that is shown already, with the same number of vertices. Its triangles have to be set again for the new bounds."""
    vertices = np.concatenate([data for data, _, _ in _get_attributes(geometry)], axis=1).astype(np.float32)
    mesh.setVertexBuffer(0, _create_buffer(renderer, f"{name}_vertices", vertices), 0)


def set_triangles(renderer, mesh, name, geometry):
    """Also for a mesh that is shown already, when only the indices of its geometry have changed."""
    positions = geometry.positions
    indices = geometry.indices.copy()
    for submesh, (index_offset, index_count, vertex_offset) in enumerate(geometry.submeshes):
        submesh_indices = indices[index_offset:index_offset + index_count]
        meshlets = renderer.buildMeshlets(submesh_indices.ctypes.data, index_count, False,
                                          positions[vertex_offset:].ctypes.data, positions.strides[0], len(positions) - vertex_offset,
                                          ResourceFormat.RGB32_SFLOAT)
        submesh_indices[:] = np.frombuffer(meshlets.getIndices(), dtype=np.uint32)
        mesh.setSubmeshWithMeshlets(submesh, index_offset, index_count, vertex_offset, meshlets)
    mesh.setIndexBuffer(_create_buffer(renderer, f"{name}_indices", indices), 0)
