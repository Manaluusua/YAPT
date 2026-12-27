"""
Prepares the meshes of a glTF file that move for characters, whose parts are always skinned.

A mesh without a skin that a bone or an animated node carries gets a skin with this node as its only joint.
"""

import copy

import numpy as np
from pygltflib import Skin

from yapt.gltf_utils import GltfReader, get_animated_nodes, get_matrix_above, get_parents, get_scene_nodes, is_skinned


def is_rigid(skin):
    """True for the skins that prepare_moving_meshes added."""
    return getattr(skin, "is_rigid", False)


def prepare_moving_meshes(gltf):
    """Changes the file in memory. Has to be called before its meshes are loaded."""
    joints = {joint for node in gltf.nodes if node.skin is not None for joint in gltf.skins[node.skin].joints}
    moving_nodes = joints.union(*[get_animated_nodes(animation) for animation in gltf.animations])
    if not moving_nodes:
        return
    nodes = [index for index in get_scene_nodes(gltf) if _has_mesh(gltf, gltf.nodes[index])]
    reader = GltfReader(gltf)
    parents = get_parents(gltf)
    _add_rigid_skins(gltf, reader, parents, nodes, moving_nodes)
    _mark_mirrored_meshes(gltf, reader, parents, nodes)


def _has_mesh(gltf, node):
    return node.mesh is not None and all(primitive.attributes.POSITION is not None for primitive in gltf.meshes[node.mesh].primitives)


def _add_rigid_skins(gltf, reader, parents, nodes, moving_nodes):
    influences = {} #vertex count -> accessors of the joints and weights
    rigid_meshes = set()
    for index in nodes:
        node = gltf.nodes[index]
        if node.skin is not None and all(is_skinned(primitive) for primitive in gltf.meshes[node.mesh].primitives):
            continue
        bone, matrix = get_matrix_above(gltf, parents, index, moving_nodes)
        if bone is None:
            continue

        if node.mesh not in rigid_meshes:
            #joints and weights only count for nodes with a skin
            if any(is_skinned(primitive) for primitive in gltf.meshes[node.mesh].primitives):
                _get_own_mesh(gltf, node)
            for primitive in gltf.meshes[node.mesh].primitives:
                for name in vars(primitive.attributes):
                    if name.startswith(("JOINTS_", "WEIGHTS_")):
                        setattr(primitive.attributes, name, None)
                count = gltf.accessors[primitive.attributes.POSITION].count
                if count not in influences:
                    influences[count] = (reader.add(np.zeros((count, 4), dtype=np.uint8), "VEC4"),
                                         reader.add(np.tile(np.array([255, 0, 0, 0], dtype=np.uint8), (count, 1)), "VEC4", normalized=True))
                primitive.attributes.JOINTS_0, primitive.attributes.WEIGHTS_0 = influences[count]
            rigid_meshes.add(node.mesh)

        skin = Skin(joints=[bone], inverseBindMatrices=reader.add(matrix.T.astype(np.float32).reshape(1, 16), "MAT4"))
        skin.is_rigid = True
        gltf.skins.append(skin)
        node.skin = len(gltf.skins) - 1


def _mark_mirrored_meshes(gltf, reader, parents, nodes):
    """Mirroring joints turn the triangles around, so the mesh loader has to do it too."""
    for index in nodes:
        node = gltf.nodes[index]
        if node.skin is None:
            continue
        skin = gltf.skins[node.skin]
        _, matrix = get_matrix_above(gltf, parents, skin.joints[0])
        if skin.inverseBindMatrices is not None:
            matrix = matrix @ reader.read_floats(skin.inverseBindMatrices)[0].reshape(4, 4).T
        if np.linalg.det(matrix[:3, :3]) < 0.0:
            for primitive in _get_own_mesh(gltf, node).primitives:
                primitive.is_mirrored = True


def _get_own_mesh(gltf, node):
    """The mesh of the node, as a copy when other nodes have the same one."""
    if sum(other.mesh == node.mesh for other in gltf.nodes) > 1:
        gltf.meshes.append(copy.deepcopy(gltf.meshes[node.mesh]))
        node.mesh = len(gltf.meshes) - 1
    return gltf.meshes[node.mesh]
