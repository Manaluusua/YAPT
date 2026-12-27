"""
Skeletons, skins, characters and animation clips from glTF files, used by SceneLoader and Resources.

All bones are nodes of the file: the joints of the skins, and the nodes between and above them. Skins that share bones
become one character with one skeleton. Meshes without a skin that move get one from yapt/rigid_parts.py. Clips are made
for a skeleton, so only what moves its bones is loaded.
"""

import numpy as np

from py_yapt import AnimationClip, ChannelInterpolation, ChannelPath, CharacterDefinition, Skeleton, Skin
from yapt.gltf_utils import (GltfReader, compose_transform, get_animated_nodes, get_node_transform, get_nodes_above, get_parents,
                             get_scene_nodes, is_skinned, read_influences)
from yapt.rigid_parts import is_rigid, prepare_moving_meshes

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
        animated_nodes = _get_all_animated_nodes(gltf)
        nodes = get_nodes_above(parents, moving_nodes)
        self.moving_nodes = nodes & (moving_nodes | animated_nodes)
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
        while len(level) == 1 and level[0] not in self.moving_nodes:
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
        if channels:
            clips[name] = AnimationClip(name, bones.skeleton, channels, duration)
    return clips


def load_animations(gltf):
    """The clips of a file for the skeleton of its first character. Without meshes the animated nodes are the skeleton."""
    prepare_moving_meshes(gltf)
    groups = _group_skins(gltf, range(len(gltf.skins)))
    moving_nodes = _get_moving_nodes(gltf, groups[0]) if groups else _get_all_animated_nodes(gltf)
    if not moving_nodes:
        return {}
    name = gltf.nodes[min(moving_nodes)].name or "skeleton"
    bones = Bones(gltf, name, moving_nodes)
    _report_ignored_channels(gltf, set(bones.nodes))
    return load_clips(gltf, GltfReader(gltf), bones)


def is_character_part(gltf, node):
    return node.mesh is not None and node.skin is not None and all(is_skinned(primitive) for primitive in gltf.meshes[node.mesh].primitives)


def load_characters(gltf, mesh_groups, materials_of_mesh):
    """The characters of the default scene as (CharacterAsset, Bones). Those with skinned meshes come first.

    mesh_groups is the result of Resources.load_meshes_from_gltf. materials_of_mesh(mesh index) returns the materials of
    every mesh in the group, in the order of the submeshes."""
    part_nodes = [index for index in get_scene_nodes(gltf) if is_character_part(gltf, gltf.nodes[index]) and mesh_groups[gltf.nodes[index].mesh][0]]
    if not part_nodes:
        return []

    reader = GltfReader(gltf)
    characters = []
    for group in _group_skins(gltf, sorted({gltf.nodes[index].skin for index in part_nodes})):
        nodes = [gltf.nodes[index] for index in part_nodes if gltf.nodes[index].skin in group]
        nodes.sort(key=lambda node: is_rigid(gltf.skins[node.skin]))
        name = nodes[0].name or "character"
        bones = Bones(gltf, name, _get_moving_nodes(gltf, group))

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
        characters.append((asset, bones))
    _report_ignored_channels(gltf, {node for _, bones in characters for node in bones.nodes})
    return characters


def _get_all_animated_nodes(gltf):
    return set().union(*[get_animated_nodes(animation) for animation in gltf.animations])


def _get_moving_nodes(gltf, group):
    """The nodes that get bones for a group of skins."""
    nodes = {joint for skin in group for joint in gltf.skins[skin].joints}
    if all(is_rigid(skin) for skin in gltf.skins): #none of them is in the file
        #the same bones as in a file that only has the clips
        nodes = nodes.union(*[get_animated_nodes(gltf.animations[clip]) for clip in _get_clips_that_move(gltf, nodes)])
    return nodes


def _get_clips_that_move(gltf, nodes):
    nodes = get_nodes_above(get_parents(gltf), nodes)
    return {index for index, animation in enumerate(gltf.animations) if get_animated_nodes(animation) & nodes}


def _report_ignored_channels(gltf, bone_nodes):
    channels = [channel for animation in gltf.animations for channel in animation.channels]
    ignored = [channel for channel in channels if channel.target.node not in bone_nodes or channel.target.path not in CHANNEL_PATHS]
    if ignored:
        print(f"ignored {len(ignored)} of {len(channels)} animation channels, only bones and nodes with meshes can move")


def _group_skins(gltf, skins):
    """Lists of skins that make one character: they share a top joint. Without a skinned mesh among them it is enough that
    one clip moves them."""
    parents = get_parents(gltf)
    joints = {joint for skin in skins for joint in gltf.skins[skin].joints}

    def get_top_joint(node):
        top = node
        while node in parents:
            node = parents[node]
            top = node if node in joints else top
        return top

    groups = _merge(([skin], {get_top_joint(joint) for joint in gltf.skins[skin].joints}) for skin in skins)
    rigid_groups = [group for group in groups if all(is_rigid(gltf.skins[skin]) for skin in group)]
    skinned_groups = [group for group in groups if group not in rigid_groups]
    return skinned_groups + _merge((group, _get_clips_that_move(gltf, {joint for skin in group for joint in gltf.skins[skin].joints})) for group in rigid_groups)


def _merge(lists_with_keys):
    """Joins lists that share a key."""
    merged = []
    for elements, keys in lists_with_keys:
        connected = [other for other in merged if other[1] & keys]
        merged = [other for other in merged if not other[1] & keys]
        merged.append((sum([other[0] for other in connected], []) + elements, keys.union(*[other[1] for other in connected])))
    return [sorted(elements) for elements, _ in merged]
