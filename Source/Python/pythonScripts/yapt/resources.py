from py_yapt import Renderer, ResourceUsageBits, ResourceDimension, VertexBufferLayout, MeshAttribute, ResourceFormat, AttributeSemanticName, Mesh
from yapt.conversions import ConvUtility
from yapt.mesh_utils import MeshLoader
from pathlib import Path
from yapt.texture_loader_ktx import TextureLoader, KtxToolInvocationError
from yapt.settings import resolve_asset_path, MESHLET_MODE
from yapt.animation_loader import load_animations
from yapt.rigid_parts import prepare_moving_meshes
from yapt.scene_loader import SceneLoader
from cffi import FFI
ffi = FFI()


from pygltflib import GLTF2
import numpy as np

class Resources:
    def __init__(self, renderer):
        self._tex_loader = TextureLoader()
        self._mesh_loader = MeshLoader(renderer)
        self._renderer = renderer
        self._textures = {}
        self._texture_min_alpha = {}
        self._meshes = {}
        self._characters = {}
        self._animations = {}
        self._meshlet_mode = MESHLET_MODE

    def clear(self):
        self._textures = None
        self._meshes = None
        self._characters = None
        self._animations = None

    #relative paths are resolved against ASSET_PATH (see yapt/settings.py), absolute ones are used as is
    #normal_map renormalizes the generated mips of a tangent space normal map
    def load_texture_2D(self, tex_path, fmt, verbose = False, normal_map = False):
        tex_path = resolve_asset_path(tex_path)
        return self._load_texture_internal(tex_path, verbose, self._tex_loader.load_texture_2d, source=tex_path, vk_format=fmt, normal_map=normal_map)

    #writes an image that was inside of a scene file to the texture cache and returns its path, None if the type isn't supported
    def store_embedded_image(self, data):
        path = self._tex_loader.store_embedded_image(data)
        return None if path is None else str(path)

    #smallest alpha (0..1) in the top mip of a loaded RGBA8 2D texture, None if unknown (other formats / not loaded)
    def get_texture_min_alpha(self, tex_path):
        return self._texture_min_alpha.get(str(Path(resolve_asset_path(tex_path))))
 
    def load_texture_cube(self, tex_path, fmt, faces, verbose = False):
        tex_path = resolve_asset_path(tex_path)
        faces = [resolve_asset_path(face) for face in faces]
        return self._load_texture_internal(tex_path, verbose, self._tex_loader.load_texture_cube,faces=faces, vk_format=fmt)
 
    def load_texture_3d(self, tex_path, fmt, slices, verbose = False):
        tex_path = resolve_asset_path(tex_path)
        slices = [resolve_asset_path(slice_path) for slice_path in slices]
        return self._load_texture_internal(tex_path, verbose, self._tex_loader.load_texture_3d, slices=slices, vk_format=fmt)

    def load_meshes_from_path(self, mesh_path, verbose = False):
        path = Path(resolve_asset_path(mesh_path))
        path_str = str(path)
        file_name = path.stem
        gltf = GLTF2().load(path_str)
        return self.load_meshes_from_gltf(gltf, path_str, verbose)

    #"async": meshlets are built in the background and meshes appear once done, "sync": built while loading, "off": no meshlets
    def get_meshlet_mode(self):
        return self._meshlet_mode

    def set_meshlet_mode(self, mode):
        self._meshlet_mode = mode

    def load_meshes_from_gltf(self, gltf, cache_name, verbose = False):
        prepare_moving_meshes(gltf)

        #meshes loaded with another meshlet mode are not reused, so toggling the mode and reloading takes effect
        meshlet_mode = self._meshlet_mode
        cache_key = (cache_name, meshlet_mode)
        if cache_key in self._meshes:
            print(f"found mesh {cache_name} from cache, reusing")
            return self._meshes[cache_key]

        # One entry per gltf mesh: (meshes, primitive_map) where primitive_map[i]
        # is (mesh_index, submesh_index) for gltf_mesh.primitives[i] or None.
        results = []
        cache = {}
        self._mesh_loader.add_missing_data(gltf, cache)
        for gltf_mesh in gltf.meshes:
            name = gltf_mesh.name
            meshes, prim_map = self._mesh_loader.create_and_upload_from_gltf(gltf, name, gltf_mesh, cache, verbose, meshlet_mode = meshlet_mode)
            results.append((meshes, prim_map))

        self._meshes[cache_key] = results

        return results

    #the first character of a file, for SceneWrapper.create_character
    def load_character(self, path, verbose = False):
        cache_key = (str(Path(resolve_asset_path(path))), self._meshlet_mode)
        if cache_key not in self._characters:
            characters = SceneLoader(self, None, self._renderer).load_character_assets(path, verbose)
            if not characters:
                raise ValueError(f"{path} has no skinned meshes")
            self._characters[cache_key] = characters[0]
        return self._characters[cache_key]

    #name -> clip, made for the skeleton of the file. Characters with another one can play them too, see SceneWrapper.set_retarget_settings
    def load_animations(self, path):
        path_str = str(Path(resolve_asset_path(path)))
        if path_str not in self._animations:
            self._animations[path_str] = load_animations(GLTF2().load(path_str), Path(path_str).stem)
        return self._animations[path_str]

    ###TEXTURES INTERNAL###
    def _load_texture_internal(self, tex_path, verbose, load_ktx_fn, **load_ktx_params):
        path = Path(tex_path)
        path_str = str(path)
        
        #the same image can hold colors in one material and data in another
        cache_key = (path_str, load_ktx_params["vk_format"], load_ktx_params.get("normal_map", False))
        if cache_key in self._textures:
            print(f"found texture {path_str} from cache, reusing")
            return self._textures[cache_key]
        
        img_name = path.stem
        if(verbose):
            print(f"loading {path_str} as {img_name}")
        
        ktx_tex = None
        
        try:
            ktx_tex = load_ktx_fn(**load_ktx_params)
        except KtxToolInvocationError as e:
                print(f"retCode: {e.returncode}\nstderr: {e.stderr}cmd: {e.command}, ")
        
        if(ktx_tex == None):
            return None
        
        tex = self._create_and_upload_texture_ktx(path.name, ktx_tex, verbose)
        
        if(tex):
            self._textures[cache_key] = tex
            self._store_min_alpha(path_str, ktx_tex)
        
        return tex
 
 
    def _store_min_alpha(self, path_str, ktx_tex):
        #lets alpha testing be skipped for textures that are opaque anyway
        if ktx_tex.vk_format.name not in ("VK_FORMAT_R8G8B8A8_SRGB", "VK_FORMAT_R8G8B8A8_UNORM") or ktx_tex.num_layers * ktx_tex.num_faces * ktx_tex.base_depth != 1:
            return
        texel_count = ktx_tex.base_width * ktx_tex.base_height
        data = np.frombuffer(ktx_tex.data(), dtype=np.uint8, count=texel_count * 4, offset=ktx_tex.image_offset(0, 0, 0))
        self._texture_min_alpha[path_str] = float(data[3::4].min()) / 255.0

    def _create_and_upload_texture_ktx(self, name, ktx_tex, verbose):
        width, height = ktx_tex.base_width, ktx_tex.base_height
        depth, layers, faces = ktx_tex.base_depth, ktx_tex.num_layers, ktx_tex.num_faces
        levels = ktx_tex.num_levels

        dim = ConvUtility.ktx_to_yapt_dimension(ktx_tex, verbose)
        form = ConvUtility.vk_to_yapt_format(ktx_tex.vk_format, verbose)
        
        if verbose:
            print(f"texture dimension: w: {width}, h: {height}, depth: {depth}, layers: {layers}, faces: {faces}, levels: {levels}, format: {ktx_tex.vk_format.name}, dim: {dim.name}")
        
        
        
        tex =  self._renderer.createTexture(name, dim, form, ResourceUsageBits.COPY_DESTINATION | ResourceUsageBits.SAMPLED_TEXTURE, width, height, levels, depth * layers * faces)
        uint_ptr = int(ffi.cast("uintptr_t", ffi.from_buffer(ktx_tex.data()))) #should maybe just accept the cffi buffer?
        
        for level in range(0, levels):
            for layer in range(0, layers):
                for face in range(0, faces):
                    #all depth slices of a 3D texture are uploaded at once
                    row_pitch = ktx_tex.row_pitch(level)
                    offset = ktx_tex.image_offset(level, layer, face)
                    tex.upload(level, layer * faces + face, 1, 1, row_pitch, uint_ptr, int(offset))
        
        return tex

