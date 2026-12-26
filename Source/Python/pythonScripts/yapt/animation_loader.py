"""
Skeletons, skins, characters and animation clips from glTF files, used by SceneLoader and Resources.

All bones are nodes of the file: the joints of the skins, and the nodes between and above them. Skins that share bones
become one character with one skeleton. Clips are made for a skeleton, so only what moves its bones is loaded.
"""

import numpy as np

from py_yapt import AnimationClip, ChannelInterpolation, ChannelPath, CharacterDefinition, Skeleton, Skin
from yapt.gltf_utils import (GltfReader, compose_transform, get_node_transform, get_parents, get_scene_nodes, is_skinned,
                             read_influences)

CHANNEL_PATHS = {"translation": ChannelPath.TRANSLATION, "rotation": ChannelPath.ROTATION, "scale": ChannelPath.SCALE}
INTERPOLATIONS = {"STEP": ChannelInterpolation.STEP, "LINEAR": ChannelInterpolation.LINEAR, "CUBICSPLINE": ChannelInterpolation.CUBIC_SPLINE}


class CharacterAsset:
    """What all copies of a character share, for SceneWrapper.create_character.

    clips: name -> AnimationClip, the clips of the character's own file. part_materials: for every part of the definition
    its materials in the order of the submeshes. position: where the file places the character."""

    def __init__(self, name, definition, part_materials, clips, position):
        self.name = name
        self.definition = definition
        self.part_materials = part_materials
        self.clips = clips
        self.position = position


class Bones:
    """The skeleton around some nodes, which gets bones for them and for all nodes above them."""

    def __init__(self, gltf, name, moving_nodes):
        parents = get_parents(gltf)
        animated_nodes = {channel.target.node for animation in gltf.animations for channel in animation.channels}
        nodes = set(moving_nodes)
        for node in moving_nodes:
            while node in parents:
                node = parents[node]
                nodes.add(node)
        roots = [node for node in sorted(nodes) if node not in parents]

        self.nodes = [] #parents first
        stack = list(reversed(roots))
        while stack:
            self.nodes.append(stack.pop())
            stack += [child for child in reversed(gltf.nodes[self.nodes[-1]].children or []) if child in nodes]
        self.bone_of_node = {node: bone for bone, node in enumerate(self.nodes)}

        #nodes above the skeleton that never move place the character. Their translation goes to the character, so that its origin is there
        transforms = [get_node_transform(gltf.nodes[node]) for node in self.nodes]
        placement = np.eye(4)
        placing_bones = []
        level = roots
        while len(level) == 1 and level[0] not in moving_nodes and level[0] not in animated_nodes:
            placing_bones.append(self.bone_of_node[level[0]])
            placement = placement @ compose_transform(*transforms[placing_bones[-1]])
            level = [child for child in gltf.nodes[level[0]].children or [] if child in nodes]
        self.position = placement[:3, 3].tolist()

        bones = []
        for bone, node in enumerate(self.nodes):
            translation, rotation, scale = transforms[bone]
            if bone in placing_bones:
                translation = [0.0, 0.0, 0.0]
            parent = self.bone_of_node[parents[node]] if node in parents else -1
            bones.append((gltf.nodes[node].name or f"node_{node}", parent, translation, rotation, scale))
        self.skeleton = Skeleton(name, bones)


def load_clips(gltf, reader, bones):
    """name -> AnimationClip with the channels that move the bones."""
    clips = {}
    for index, animation in enumerate(gltf.animations):
        name = animation.name or f"clip_{index}"
        if name in clips:
            name = f"{name}_{index}"

        channels = []
        duration = 0.0
        for channel in animation.channels:
            sampler = animation.samplers[channel.sampler]
            times = reader.read_floats(sampler.input).reshape(-1)
            duration = max(duration, float(times[-1]))
            path = CHANNEL_PATHS.get(channel.target.path)
            bone = bones.bone_of_node.get(channel.target.node)
            if path is not None and bone is not None:
                channels.append((bone, path, INTERPOLATIONS[sampler.interpolation or "LINEAR"], times, reader.read_floats(sampler.output)))
        if len(channels) < len(animation.channels):
            print(f"clip {name}: ignored {len(animation.channels) - len(channels)} of {len(animation.channels)} channels, only bones can be animated")
        if channels:
            clips[name] = AnimationClip(name, bones.skeleton, channels, duration)
    return clips


def load_animations(gltf):
    """The clips of a file for the skeleton of its first character. Without skins the animated nodes are the skeleton."""
    groups = _group_skins(gltf, range(len(gltf.skins)))
    if groups:
        moving_nodes = {joint for skin in groups[0] for joint in gltf.skins[skin].joints}
    else:
        moving_nodes = {channel.target.node for animation in gltf.animations for channel in animation.channels if channel.target.node is not None}
    if not moving_nodes:
        return {}
    name = gltf.nodes[min(moving_nodes)].name or "skeleton"
    return load_clips(gltf, GltfReader(gltf), Bones(gltf, name, moving_nodes))


def is_character_part(gltf, node):
    return node.mesh is not None and node.skin is not None and all(is_skinned(primitive) for primitive in gltf.meshes[node.mesh].primitives)


def load_characters(gltf, mesh_groups, materials_of_mesh):
    """The characters of the default scene as (CharacterAsset, nodes that are bones, nodes with the skinned meshes).

    mesh_groups is the result of Resources.load_meshes_from_gltf. materials_of_mesh(mesh index) returns the materials of
    every mesh in the group, in the order of the submeshes."""
    part_nodes = [index for index in get_scene_nodes(gltf) if is_character_part(gltf, gltf.nodes[index]) and mesh_groups[gltf.nodes[index].mesh][0]]
    if not part_nodes:
        return []

    reader = GltfReader(gltf)
    characters = []
    for group in _group_skins(gltf, sorted({gltf.nodes[index].skin for index in part_nodes})):
        node_indices = [index for index in part_nodes if gltf.nodes[index].skin in group]
        nodes = [gltf.nodes[index] for index in node_indices]
        name = nodes[0].name or "character"
        bones = Bones(gltf, name, {joint for skin in group for joint in gltf.skins[skin].joints})

        skins = []
        for skin_index in group:
            skin = gltf.skins[skin_index]
            matrices = None if skin.inverseBindMatrices is None else reader.read_floats(skin.inverseBindMatrices)
            skins.append(Skin(bones.skeleton, [bones.bone_of_node[joint] for joint in skin.joints], matrices))

        parts, part_materials = [], []
        for node in nodes:
            skin = group.index(node.skin)
            for primitive in gltf.meshes[node.mesh].primitives:
                skins[skin].addGeometry(reader.read_floats(primitive.attributes.POSITION), read_influences(reader, primitive))
            parts += [(mesh, skin) for mesh in mesh_groups[node.mesh][0]]
            part_materials += materials_of_mesh(node.mesh)

        definition = CharacterDefinition(bones.skeleton, skins, parts)
        asset = CharacterAsset(name, definition, part_materials, load_clips(gltf, reader, bones), bones.position)
        characters.append((asset, bones.nodes, node_indices))
    return characters


def _group_skins(gltf, skins):
    """Lists of skins that share a top joint."""
    parents = get_parents(gltf)
    joints = {joint for skin in skins for joint in gltf.skins[skin].joints}

    def get_top_joint(node):
        top = node
        while node in parents:
            node = parents[node]
            top = node if node in joints else top
        return top

    groups = [] #(top joints, skins)
    for skin in skins:
        tops = {get_top_joint(joint) for joint in gltf.skins[skin].joints}
        connected = [group for group in groups if group[0] & tops]
        groups = [group for group in groups if not group[0] & tops]
        groups.append((tops.union(*[group[0] for group in connected]), [other for group in connected for other in group[1]] + [skin]))
    return [sorted(group[1]) for group in groups]
