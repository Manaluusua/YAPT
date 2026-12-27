from py_yapt import Material, Light, vec4, vec3, vec2
from yapt.animation_loader import is_character_part, load_characters
from yapt.gltf_utils import GltfReader, get_matrix_above, get_node_transform, get_nodes_above, get_parents, get_scene_nodes, split_matrix
from yapt.utility import *
from yapt.settings import resolve_asset_path
from PySide6.QtGui import QQuaternion, QVector3D
from pathlib import Path
from pygltflib import GLTF2
import math

#KHR_lights_punctual intensities are photometric (candela for point/spot, lux for directional). Dividing by the luminous
#efficacy of 555nm light gives radiant intensity / irradiance, which is what the renderer expects
GLTF_LUMENS_PER_WATT = 683.0

GLTF_LIGHT_TYPES = {
    "point": Light.LightType.POINT,
    "spot": Light.LightType.SPOT,
    "directional": Light.LightType.DIRECTIONAL,
}

class SceneLoader:
    def __init__(self, resources, scene, renderer):
        self._resources = resources
        self._scene = scene
        self._renderer = renderer
        self._res_paths = []
        self._objects = {}
        self._default_mat = None
        self._bone_nodes = set()
        self._moving_nodes = set()

    #relative paths are resolved against ASSET_PATH (see yapt/settings.py), absolute ones are used as is
    #returns the objects of the root nodes in gltf_scene.nodes order, with their child nodes parented under them, and then
    #the characters (CharacterObject), which play their first clip
    def load_scene_gltf(self, scene_path, verbose = False):
        assets = self._load_file(scene_path, verbose)

        gltf_scene = self._gltf.scenes[self._gltf.scene or 0]
        objects = [self._create_node_tree(node_index) for node_index in gltf_scene.nodes if self._needs_object(node_index)]
        characters = []
        for asset, _ in assets:
            character = self._scene.create_character(asset.name, asset)
            if asset.clips:
                character.play(next(iter(asset.clips.values())))
            characters.append(character)
        self._create_character_lights(list(zip(characters, [bones for _, bones in assets])))
        return objects + characters

    #CharacterAssets of a file, without creating objects
    def load_character_assets(self, scene_path, verbose = False):
        return [asset for asset, _ in self._load_file(scene_path, verbose)]

    #returns the characters, see load_characters
    def _load_file(self, scene_path, verbose):
        path = Path(resolve_asset_path(scene_path))
        path_str = str(path)
        gltf = GLTF2().load(path_str)
       
        self._gltf = gltf

        #meshes
        self._mesh_groups = self._resources.load_meshes_from_gltf(gltf, path_str, verbose)

        #textures
        linear_images = self._find_linear_images(gltf)
        normal_images = self._find_normal_images(gltf)
        self._textures = []
        self._image_paths = []
        reader = GltfReader(gltf)
        for image_index, image in enumerate(gltf.images):
            if image.uri is not None and not image.uri.startswith("data:"):
                image_path = str(path.parent) + "/" + image.uri
            else:
                image_path = self._resources.store_embedded_image(reader.get_image_file(image))
            self._image_paths.append(image_path)
            if image_path is None:
                print(f"couldn't load texture image {image.name or image_index}, embedded images have to be PNG or JPEG files")
                self._textures.append(None)
                continue

            image_name = image.name
            tex = self._load_texture(image_path, image_name, image_index in linear_images, image_index in normal_images)
            self._textures.append(tex)

        #materials
        self._materials = []
        for mat in gltf.materials:
            self._materials.append(self._load_material_gltf(mat))

        for mesh in gltf.meshes:
            if any(prim.attributes.TANGENT is None and prim.material is not None and gltf.materials[prim.material].normalTexture is not None for prim in mesh.primitives):
                print(f"mesh {mesh.name} has a normal map but no tangents, the normal map will look wrong")

        #characters
        characters = load_characters(gltf, self._mesh_groups, self._get_mesh_materials)
        self._bone_nodes = {node for _, bones in characters for node in bones.nodes}
        self._moving_nodes = {node for _, bones in characters for node in bones.moving_nodes}
        return characters

    def get_gltf(self):
        return self._gltf

    #by their index in the file
    def get_materials(self):
        return self._materials

    def get_material(self, gltf_material_name):
        for index, mat in enumerate(self._gltf.materials):
            if mat.name == gltf_material_name:
                return self._materials[index]
        return None

    def _get_default_material(self):
        if self._default_mat == None:
            yapt_mat = self._renderer.createMaterial(f"default_mat") 
            yapt_mat.setFromMaterialPreset(Material.MaterialPreset.PLASTIC)
            yapt_mat.setSpecularAmount(0)
            self._default_mat = yapt_mat
        return self._default_mat

    def _set_texture(self, tex_def, setter_fn):
        tex_entry = self._gltf.textures[tex_def.index]
        if tex_entry.source is None:
            print(f"couldn't set texture {tex_def}, it only has an image in a format that is not supported: {list(tex_entry.extensions or [])}")
            return None
        if len(self._textures) <= tex_entry.source:
            print(f"couldn't set texture {tex_def}, texture array doesn't have that index. index {tex_entry.source}, array size {len(self._textures)}")
            return None
        tex = self._textures[tex_entry.source]
        if tex == None:
            print(f"couldn't set texture {tex_def}, texture was not succesfully loaded")
            return None

        setter_fn(tex, v2(1, 1))
        return tex

    def _warn_unsupported_textures(self, mat, ext_name, ext, tex_keys):
        unsupported = [key for key in tex_keys if key in ext]
        if unsupported:
            print(f"material {mat.name}: {ext_name} textures {unsupported} are not supported, using factors only")

    def _load_material_gltf(self, mat):
        yapt_mat = self._renderer.createMaterial(f"{mat.name}_mat")
        extensions = getattr(mat, "extensions", None) or {}

        #emission
        emissive_strength = 1.0
        if "KHR_materials_emissive_strength" in extensions:
            emissive_strength = extensions["KHR_materials_emissive_strength"].get("emissiveStrength", 1.0)

        if getattr(mat, "emissiveFactor"):
            yapt_mat.setEmission(vec3([c * emissive_strength for c in mat.emissiveFactor]))

        if getattr(mat, "emissiveTexture"):
            self._set_texture(mat.emissiveTexture, yapt_mat.setEmissiveTexture)

        if getattr(mat, "normalTexture"):
            self._set_texture(mat.normalTexture, yapt_mat.setNormalTexture)

        orm_tex = None
        alpha_blended = False #glTF BLEND turned into transparency
        coverage = 1.0 #the base color factor alpha part of it, the texture alpha is applied per texel
        transmission_factor = 0.0

        if getattr(mat, "occlusionTexture"):
            orm_tex = self._set_texture(mat.occlusionTexture, yapt_mat.setORMTexture)

        if getattr(mat, "doubleSided"):
            yapt_mat.setTwoSided(mat.doubleSided)

        if getattr(mat, "pbrMetallicRoughness"):
            pbr_config = mat.pbrMetallicRoughness
            
            color = [1, 1, 1, 1]
            if getattr(pbr_config, "baseColorFactor"):
                color = pbr_config.baseColorFactor
            yapt_mat.setAlbedo(v3(color[0], color[1], color[2]))
            # yapt "transparency" is the dielectric transmission weight (KHR_materials_transmission below),
            # glTF base color alpha is coverage, which is mapped to alpha testing or transparency below
            yapt_mat.setTransparency(0)

            has_base_color_tex = bool(getattr(pbr_config, "baseColorTexture"))
            if has_base_color_tex:
                self._set_texture(pbr_config.baseColorTexture, yapt_mat.setAlbedoTexture)

            # MASK, and BLEND with (nearly) fully transparent texels (cutouts, foliage, decals), become alpha testing
            # against the base color texture alpha. Alpha tested geometry is slower to trace, so it is only enabled if
            # the texture has texels below the cutoff.
            # Other BLEND (tinted / dirty glass) becomes thin transparency: yapt's alpha blend mode turns the texture alpha
            # into per texel coverage, the base color factor alpha is folded into the material transparency below
            alpha_mode = getattr(mat, "alphaMode", None) or "OPAQUE"
            factor_alpha = color[3] if len(color) > 3 else 1.0
            blend_cutout_max_alpha = 0.02
            if alpha_mode == "MASK" and has_base_color_tex:
                cutoff = mat.alphaCutoff if mat.alphaCutoff is not None else 0.5
                if self._texture_min_alpha(pbr_config.baseColorTexture) < cutoff:
                    yapt_mat.setAlphaCutoff(cutoff)
            elif alpha_mode == "BLEND":
                tex_min_alpha = self._texture_min_alpha(pbr_config.baseColorTexture) if has_base_color_tex else 1.0
                if tex_min_alpha < blend_cutout_max_alpha:
                    yapt_mat.setAlphaCutoff(0.5)
                elif tex_min_alpha < 1.0 or factor_alpha < 1.0:
                    coverage = factor_alpha
                    yapt_mat.setAlphaBlend(tex_min_alpha < 1.0)
                    alpha_blended = True

            metallicFactor = 1
            if pbr_config.metallicFactor is not None:
                metallicFactor = pbr_config.metallicFactor
            yapt_mat.setMetalness(metallicFactor)

            roughnessFactor = 1
            if pbr_config.roughnessFactor is not None:
                roughnessFactor = pbr_config.roughnessFactor
            yapt_mat.setRoughness(roughnessFactor)

            if getattr(pbr_config, "metallicRoughnessTexture"):
                tex = self._set_texture(pbr_config.metallicRoughnessTexture, yapt_mat.setORMTexture)
                if(orm_tex != None and tex != orm_tex):
                    print(f"loading material {mat.name} which has separate occlusion and roughness and metalness textures. Yapt assumes ORM to be in one tex, using the RM texture for everything! ")
        
        #material extensions
        if extensions:

            #transmission
            if "KHR_materials_transmission" in extensions:
                transmission = extensions["KHR_materials_transmission"]
                self._warn_unsupported_textures(mat, "KHR_materials_transmission", transmission, ["transmissionTexture"])
                transmission_factor = transmission.get("transmissionFactor", 0.0)
                yapt_mat.setTransparency(transmission_factor)
                # yapt treats two sided transparent surfaces as thin. In glTF, doubleSided is only about backface culling,
                # KHR_materials_volume decides thin walled vs volume: no volume or zero thickness is thin
                volume = extensions.get("KHR_materials_volume")
                yapt_mat.setTwoSided(volume is None or volume.get("thicknessFactor", 0.0) == 0)

            #specular (specularColorFactor is dielectric F0 tint, yapt's specular tint is only the conductor edge tint)
            if "KHR_materials_specular" in extensions:
                specular = extensions["KHR_materials_specular"]
                self._warn_unsupported_textures(mat, "KHR_materials_specular", specular, ["specularTexture"])
                yapt_mat.setSpecularAmount(specular.get("specularFactor", 1.0))

            #clearcoat (glTF clearcoat has fixed IOR 1.5)
            if "KHR_materials_clearcoat" in extensions:
                clearcoat = extensions["KHR_materials_clearcoat"]
                self._warn_unsupported_textures(mat, "KHR_materials_clearcoat", clearcoat,
                                                ["clearcoatTexture", "clearcoatRoughnessTexture", "clearcoatNormalTexture"])
                yapt_mat.setClearCoatAmount(clearcoat.get("clearcoatFactor", 0.0))
                yapt_mat.setClearCoatRoughness(clearcoat.get("clearcoatRoughnessFactor", 0.0))
                yapt_mat.setClearCoatIOR(1.5)

            #sheen: glTF sheen color = yapt sheen amount * tint, glTF roughness is perceptual while yapt's sheen distribution takes alpha directly
            if "KHR_materials_sheen" in extensions:
                sheen = extensions["KHR_materials_sheen"]
                self._warn_unsupported_textures(mat, "KHR_materials_sheen", sheen, ["sheenColorTexture", "sheenRoughnessTexture"])
                sheen_color = sheen.get("sheenColorFactor", [0.0, 0.0, 0.0])
                sheen_amount = max(sheen_color)
                if sheen_amount > 0:
                    yapt_mat.setSheenAmount(sheen_amount)
                    yapt_mat.setSheenTint(vec3([c / sheen_amount for c in sheen_color]))
                    sheen_roughness = sheen.get("sheenRoughnessFactor", 0.0)
                    yapt_mat.setSheenRoughness(sheen_roughness * sheen_roughness)

            #volume
            if "KHR_materials_volume" in extensions:
                volume = extensions["KHR_materials_volume"]

                if("thicknessFactor" in volume):
                    if(volume["thicknessFactor"] == 0):
                        yapt_mat.setTwoSided(True)
                att_dist = -1
                att_col = [1, 1, 1]
                
                    
                if("attenuationDistance" in volume):
                    att_dist = volume["attenuationDistance"]
                if("attenuationColor" in volume):
                    att_col = volume["attenuationColor"]

                if(att_dist > 0 and (att_col[0] != 1 or att_col[1] != 1 or att_col[2] != 1)):
                    absorb = v3(-math.log(att_col[0]) / att_dist, -math.log(att_col[1]) / att_dist, -math.log(att_col[2]) / att_dist)
                    yapt_mat.setAbsorption(absorb)

            #iridiscence (assumed coating)
            if "KHR_materials_iridescence" in extensions:
                iridiscence = extensions["KHR_materials_iridescence"]
                coating_str = 0
                coating_ior = 1.3
                thickness_nm = 400
                if "iridescenceIor" in iridiscence:
                    coating_ior = iridiscence["iridescenceIor"]
                if "iridescenceFactor" in iridiscence:
                    coating_str = iridiscence["iridescenceFactor"]
                if "iridescenceThicknessMaximum" in iridiscence:
                    thickness_nm = iridiscence["iridescenceThicknessMaximum"]

                yapt_mat.setClearCoatIOR(coating_ior)
                yapt_mat.setClearCoatAmount(coating_str)
                yapt_mat.setThinFilmThicknessNM(thickness_nm)
            #ior
            if "KHR_materials_ior" in extensions:
                khr_ior = extensions["KHR_materials_ior"]
                ior = 1.5
                if "ior" in khr_ior:
                    ior = khr_ior["ior"]

                yapt_mat.setDielectricIOR(ior)

        if alpha_blended:
            # the uncovered part passes straight through, the covered part keeps its own transmission
            yapt_mat.setTransparency(1.0 - coverage * (1.0 - transmission_factor))
            if transmission_factor == 0.0:
                yapt_mat.setTwoSided(True) #coverage has no volume, thin

        return yapt_mat
    
    def _texture_min_alpha(self, tex_def):
        #smallest alpha of the texture's image, 0 if unknown so alpha testing stays on
        source = self._gltf.textures[tex_def.index].source
        path = None if source is None else self._image_paths[source]
        min_alpha = self._resources.get_texture_min_alpha(path) if path else None
        return 0.0 if min_alpha is None else min_alpha

    def _find_linear_images(self, gltf):
        # images holding data rather than color (normal, occlusion, metallic-roughness / ORM) must not be sRGB decoded
        linear_images = set()
        for mat in gltf.materials:
            tex_defs = [getattr(mat, "normalTexture", None), getattr(mat, "occlusionTexture", None)]
            pbr_config = getattr(mat, "pbrMetallicRoughness", None)
            if pbr_config:
                tex_defs.append(getattr(pbr_config, "metallicRoughnessTexture", None))
            for tex_def in tex_defs:
                if tex_def is None or tex_def.index is None or tex_def.index >= len(gltf.textures):
                    continue
                source = gltf.textures[tex_def.index].source
                if source is not None:
                    linear_images.add(source)
        return linear_images

    def _find_normal_images(self, gltf):
        normal_images = set()
        for mat in gltf.materials:
            tex_def = getattr(mat, "normalTexture", None)
            if tex_def is not None and tex_def.index is not None and tex_def.index < len(gltf.textures):
                normal_images.add(gltf.textures[tex_def.index].source)
        return normal_images

    def _load_texture(self, path, name, linear = False, normal_map = False):
        #TODO: do properly: how to infer dimensions?

        assumed_format = "R8G8B8A8_SRGB"
        if linear or normal_map or (name and "normal" in name.casefold()):
            assumed_format = "R8G8B8A8_UNORM"

        return self._resources.load_texture_2D(path, assumed_format, normal_map=normal_map)

    def _create_render_object(self, node):

        parent = self._create_scene_object(node)

        created_objects = []
        mesh_array, _ = self._mesh_groups[node.mesh]

        for index, mesh in enumerate(mesh_array):
            obj = self._scene.create_render_object(f"{node.name}_{index}")
            obj.setMesh(mesh)
            created_objects.append(obj)
            obj.getTransform().setParent(parent.getTransform())

        for obj, materials in zip(created_objects, self._get_mesh_materials(node.mesh)):
            for submesh_index, mat in enumerate(materials):
                obj.setMaterial(mat, submesh_index)

        return parent

    #for every mesh in the group of a gltf mesh, the materials of its submeshes
    def _get_mesh_materials(self, gltf_mesh_index):
        mesh_array, primitive_mapping = self._mesh_groups[gltf_mesh_index]
        materials = [{} for _ in mesh_array]
        for prim, (mesh_index, submesh_index) in zip(self._gltf.meshes[gltf_mesh_index].primitives, primitive_mapping):
            materials[mesh_index][submesh_index] = self._materials[prim.material] if prim.material is not None else self._get_default_material()
        return [[mats[submesh_index] for submesh_index in sorted(mats)] for mats in materials]

    #characters have their bones, their meshes and everything below a moving bone. The other nodes of bones only get objects if
    #something else needs their transforms
    def _needs_object(self, node_index):
        if node_index in self._moving_nodes:
            return False
        node = self._gltf.nodes[node_index]
        is_part = is_character_part(self._gltf, node)
        if not is_part and (node_index not in self._bone_nodes or node.mesh is not None):
            return True
        return self._has_light(node) or any(self._needs_object(child_index) for child_index in node.children or [])

    def _has_light(self, node):
        return "KHR_lights_punctual" in (getattr(node, "extensions", None) or {})

    #lights below a bone move with the character, but not with the bone
    def _create_character_lights(self, characters_with_bones):
        parents = get_parents(self._gltf)
        for node_index in get_scene_nodes(self._gltf):
            node = self._gltf.nodes[node_index]
            if not self._has_light(node):
                continue
            above = get_nodes_above(parents, [node_index])
            for character, bones in characters_with_bones:
                if above & bones.moving_nodes:
                    _, matrix = get_matrix_above(self._gltf, parents, node_index)
                    matrix[:3, 3] -= bones.position
                    obj = self._create_scene_object(node)
                    self._set_transform_parts(obj, *split_matrix(matrix, node.name))
                    obj.getTransform().setParent(character.getTransform())
                    self._create_light_for_node(node, obj)
                    break

    def _create_node_tree(self, node_index):
        node = self._gltf.nodes[node_index]
        obj = self._create_object(node, is_character_part(self._gltf, node))
        for child_index in node.children or []:
            if not self._needs_object(child_index):
                continue
            child = self._create_node_tree(child_index)
            child.getTransform().setParent(obj.getTransform())
        return obj

    def _create_scene_object(self, node):
        obj = self._scene.create_scene_object(node.name)
        return obj

    def _create_object(self, node, is_character_part):
        obj = self._create_object_for_node(node, is_character_part)
        self._create_light_for_node(node, obj)
        return obj

    def _get_gltf_light_definitions(self):
        extensions = getattr(self._gltf, "extensions", None) or {}
        return extensions.get("KHR_lights_punctual", {}).get("lights", [])

    #lights are created as children of the node so that a node with both a mesh and a light gets both
    def _create_light_for_node(self, node, node_obj):
        node_extensions = getattr(node, "extensions", None) or {}
        light_ref = node_extensions.get("KHR_lights_punctual")
        if light_ref is None or light_ref.get("light") is None:
            return None

        light_defs = self._get_gltf_light_definitions()
        light_index = light_ref["light"]
        if light_index >= len(light_defs):
            print(f"node {node.name} references missing light {light_index}")
            return None

        light_def = light_defs[light_index]
        light_type = GLTF_LIGHT_TYPES.get(light_def.get("type"))
        if light_type is None:
            print(f"unsupported light type {light_def.get('type')} on node {node.name}")
            return None

        name = light_def.get("name") or f"{node.name}_light"
        light = self._scene.create_light(name, light_type)
        light.setColor(vec3(light_def.get("color", [1.0, 1.0, 1.0])))
        light.setIntensity(light_def.get("intensity", 1.0) / GLTF_LUMENS_PER_WATT)
        if light_type == Light.LightType.SPOT:
            spot = light_def.get("spot", {})
            light.setSpotConeAngles(spot.get("innerConeAngle", 0.0), spot.get("outerConeAngle", math.pi / 4.0))
        light.getTransform().setParent(node_obj.getTransform())
        return light

    def _create_object_for_node(self, node, is_character_part):
        obj = None
        if self._has_transform(node):
            #if node has mesh and its succesfully loaded, create renderobject
            if(node.mesh is not None and not is_character_part):
                mesh_group = self._mesh_groups[node.mesh]
                if mesh_group != None and len(mesh_group[0]) > 0:
                    obj = self._create_render_object(node)
                else:
                    print(f"no mesh for node {node.name}, likely mesh failed to load")

            #otherwise just a scene node for transform parenting
            if(obj == None):
                obj = self._create_scene_object(node)
            self._setTransform(obj, node)
            return obj
        else:
            return self._create_scene_object(node)

    def _setTransform(self, obj, node):
        if(node.matrix):
            self._set_transform_parts(obj, *get_node_transform(node))
        else:
            if(node.translation):
                obj.getTransform().setTranslation(vec3(node.translation))
            if(node.scale):
                obj.getTransform().setScale(vec3(node.scale))
            if(node.rotation):
                obj.getTransform().setOrientation(vec4(node.rotation))

    def _set_transform_parts(self, obj, translation, rotation, scale):
        obj.getTransform().setTranslation(vec3(translation))
        obj.getTransform().setScale(vec3(scale))
        obj.getTransform().setOrientation(vec4(rotation))

    def _has_transform(self, node):
        return True