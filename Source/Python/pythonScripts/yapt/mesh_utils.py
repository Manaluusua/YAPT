from py_yapt import Renderer, ResourceUsageBits, ResourceDimension, VertexBufferLayout, MeshAttribute, ResourceFormat, AttributeSemanticName, Mesh
from yapt.conversions import ConvUtility
from pathlib import Path
from yapt.settings import MESHLET_MODES
from yapt.gltf_utils import WEIGHT_SUM, GltfReader, is_skinned, read_influences

from pygltflib import GLTF2
import numpy as np

TRIANGLES = 4 #glTF primitive mode
UINT8 = 5121 #glTF component type

class MeshUtility:
    def __init__(self):
        pass

    def calculate_tangents(positions, indices, uvs, normals):
        num_vertices = len(positions)
        tangents = np.zeros((num_vertices, 4))
        bitangents = np.zeros((num_vertices, 3))

        for i in range(0, len(indices), 3):
            i0, i1, i2 = indices[i:i+3]
            print("a")
            v0, v1, v2 = positions[i0], positions[i1], positions[i2]
            print("c")
            uv0, uv1, uv2 = uvs[i0], uvs[i1], uvs[i2]
            print("b")
            E1, E2 = v1 - v0, v2 - v0
            dUV1, dUV2 = uv1 - uv0, uv2 - uv0

            det = 1.0 / (dUV1[0] * dUV2[1] - dUV2[0] * dUV1[1])
            
            tangent = det * (dUV2[1] * E1 - dUV1[1] * E2)
            bitangent = det * (-dUV2[0] * E1 + dUV1[0] * E2)

            tangents[i0][:3] += tangent
            tangents[i1][:3] += tangent
            tangents[i2][:3] += tangent

            bitangents[i0] += bitangent
            bitangents[i1] += bitangent
            bitangents[i2] += bitangent
        
        print("s")
        for i in range(num_vertices):
            
            N = normals[i]
            T = tangents[i][:3]
            T = T - np.dot(N, T) * N
            T = T / np.linalg.norm(T)
            
            B = np.cross(N, T)
            w = 1.0 if np.dot(B, bitangents[i]) > 0 else -1.0

            tangents[i][:3] = T
            tangents[i][3] = w
        
        return tangents

    def generate_spherical_uvs(positions):
        x, y, z = positions[:, 0], positions[:, 1], positions[:, 2]

        r = np.linalg.norm(positions, axis=1)  
 
        theta = np.arccos(z / r)
        phi = np.arctan2(y, x)

        u = (phi + np.pi) / (2 * np.pi)
        v = theta / np.pi

        return np.column_stack((u, v))

    def calculate_arbitrary_tangents(normals):
        count = len(normals)
        tangents = np.zeros((count, 4))
        for i in range(count):
            normal = normals[i]
            x, y, z = MeshUtility.get_orthogonal_vec(*normal)
            tangents[i] = [x, y, z, 1]
        return tangents

    def get_orthogonal_vec(x, y, z):
        if x < y and x < z:
            return 0, -z, y
        elif y < z:
            return -z, 0, x
        else:
            return -y, x, 0
    


class MeshLoader:
    def __init__(self, renderer):
        self._renderer = renderer

    def create_and_upload_from_gltf(self, gltf, mesh_name, gltf_mesh, cache, verbose, **kwargs):
        print(f"loading {mesh_name}")

        results = self._create_and_upload_from_gltf_impl(gltf, mesh_name, gltf_mesh, cache, verbose, **kwargs)
        if results == None:
            results = ([], ())
        return results
    
    def _get_component_count(self, accessor):
        if(accessor.type == 'SCALAR'):
            return 1;
        elif(accessor.type == 'VEC2'):
            return 2;
        elif(accessor.type == 'VEC3'):
            return 3;
        elif(accessor.type == 'VEC4'):
            return 4;
        elif(accessor.type == 'MAT2'):
            return 4;
        elif(accessor.type == 'MAT3'):
            return 9;
        elif(accessor.type == 'MAT4'):
            return 16;

    def _get_component_size_in_bytes(self, accessor):
        if(accessor.componentType == 5120):
            return 1;
        elif(accessor.componentType == 5121):
            return 1;
        elif(accessor.componentType == 5122):
            return 2;
        elif(accessor.componentType == 5123):
            return 2;
        elif(accessor.componentType == 5125):
            return 4;
        elif(accessor.componentType == 5126):
            return 4;

    def _get_component_numpy_dtype(self, accessor):
        if(accessor.componentType == 5120):
            return np.int8
        elif(accessor.componentType == 5121):
            return np.uint8
        elif(accessor.componentType == 5122):
            return np.int16
        elif(accessor.componentType == 5123):
            return np.uint16
        elif(accessor.componentType == 5125):
            return np.uint32;
        elif(accessor.componentType == 5126):
            return np.float32

    def _validate_mesh(self, mesh_name, gltf_mesh):
        for primitive in gltf_mesh.primitives:
            if primitive.attributes.POSITION is None:
                print(f"could not load mesh {mesh_name}, no positions present")
                return False
            if primitive.mode is not None and primitive.mode != TRIANGLES:
                print(f"could not load mesh {mesh_name}, only triangle lists are supported")
                return False

        return True

    def _add_missing_data(self, gltf, cache, primitive):
        #flat normals, which need a vertex per triangle corner, and indices. Sparse accessors and 8 bit indices are unpacked
        reader = self._get_reader(gltf, cache)
        attributes = primitive.attributes
        for name, index in vars(attributes).items():
            if index is not None:
                setattr(attributes, name, reader.get_plain_accessor(index))
        if primitive.indices is not None:
            primitive.indices = reader.get_plain_accessor(primitive.indices)
            if gltf.accessors[primitive.indices].componentType == UINT8:
                primitive.indices = reader.add(reader.read(primitive.indices).astype(np.uint16), "SCALAR")

        if attributes.NORMAL is None:
            attributes.TANGENT = None
            if primitive.indices is not None:
                corners = reader.read(primitive.indices).reshape(-1)
                for name, index in vars(attributes).items():
                    if index is not None:
                        accessor = gltf.accessors[index]
                        setattr(attributes, name, reader.add(reader.read(index)[corners], accessor.type, accessor.normalized))
                primitive.indices = None

            positions = reader.read_floats(attributes.POSITION)
            triangles = positions[:len(positions) // 3 * 3].reshape(-1, 3, 3)
            normals = np.cross(triangles[:, 1] - triangles[:, 0], triangles[:, 2] - triangles[:, 0])
            lengths = np.linalg.norm(normals, axis=1, keepdims=True)
            normals = np.where(lengths > 0.0, normals / np.where(lengths > 0.0, lengths, 1.0), [0.0, 1.0, 0.0])
            corner_normals = np.zeros_like(positions)
            corner_normals[:len(triangles) * 3] = np.repeat(normals, 3, axis=0)
            attributes.NORMAL = reader.add(corner_normals, "VEC3")

        if primitive.indices is None:
            count = gltf.accessors[attributes.POSITION].count // 3 * 3
            primitive.indices = reader.add(np.arange(count, dtype=np.uint16 if count <= 0xFFFF else np.uint32), "SCALAR")

        #see yapt/rigid_parts.py
        if getattr(primitive, "is_mirrored", False):
            triangles = reader.read(primitive.indices)[:gltf.accessors[primitive.indices].count // 3 * 3].reshape(-1, 3)
            primitive.indices = reader.add(triangles[:, [0, 2, 1]].reshape(-1), "SCALAR")

    def _collect_indexed_attribute_names(self, attributes, prefix):
        names = [
            k for k in vars(attributes)
            if k.startswith(prefix) and getattr(attributes, k) is not None
        ]
        return sorted(names, key=lambda s: int(s.split("_")[1]))

    #(componentCount, accessor.componentType, normalized) -> ResourceFormat
    _ACCESSOR_FORMAT_MAP = {
        (1, 5121, True):  ResourceFormat.R8_UNORM,
        (1, 5121, False): ResourceFormat.R8_UINT,
        (1, 5120, True):  ResourceFormat.R8_SNORM,
        (1, 5120, False): ResourceFormat.R8_SINT,
        (1, 5123, True):  ResourceFormat.R16_UNORM,
        (1, 5123, False): ResourceFormat.R16_UINT,
        (1, 5122, True):  ResourceFormat.R16_SNORM,
        (1, 5122, False): ResourceFormat.R16_SINT,
        (1, 5125, False): ResourceFormat.R32_UINT,
        (1, 5126, False): ResourceFormat.R32_SFLOAT,

        (2, 5121, True):  ResourceFormat.RG8_UNORM,
        (2, 5121, False): ResourceFormat.RG8_UINT,
        (2, 5120, True):  ResourceFormat.RG8_SNORM,
        (2, 5120, False): ResourceFormat.RG8_SINT,
        (2, 5123, True):  ResourceFormat.RG16_UNORM,
        (2, 5123, False): ResourceFormat.RG16_UINT,
        (2, 5122, True):  ResourceFormat.RG16_SNORM,
        (2, 5122, False): ResourceFormat.RG16_SINT,
        (2, 5125, False): ResourceFormat.RG32_UINT,
        (2, 5126, False): ResourceFormat.RG32_SFLOAT,

        (3, 5121, True):  ResourceFormat.RGB8_UNORM,
        (3, 5121, False): ResourceFormat.RGB8_UINT,
        (3, 5120, True):  ResourceFormat.RGB8_SNORM,
        (3, 5120, False): ResourceFormat.RGB8_SINT,
        (3, 5125, False): ResourceFormat.RGB32_UINT,
        (3, 5126, False): ResourceFormat.RGB32_SFLOAT,

        (4, 5121, True):  ResourceFormat.RGBA8_UNORM,
        (4, 5121, False): ResourceFormat.RGBA8_UINT,
        (4, 5120, True):  ResourceFormat.RGBA8_SNORM,
        (4, 5120, False): ResourceFormat.RGBA8_SINT,
        (4, 5123, True):  ResourceFormat.RGBA16_UNORM,
        (4, 5123, False): ResourceFormat.RGBA16_UINT,
        (4, 5122, True):  ResourceFormat.RGBA16_SNORM,
        (4, 5122, False): ResourceFormat.RGBA16_SINT,
        (4, 5125, False): ResourceFormat.RGBA32_UINT,
        (4, 5126, False): ResourceFormat.RGBA32_SFLOAT,
    }

    def _get_resource_format(self, accessor):
        component_count = self._get_component_count(accessor)
        normalized = bool(getattr(accessor, "normalized", False))
        return self._ACCESSOR_FORMAT_MAP.get((component_count, accessor.componentType, normalized))

    def _get_reader(self, gltf, cache):
        if "reader" not in cache:
            cache["reader"] = GltfReader(gltf)
        return cache["reader"]

    def _get_raw_buffer_data(self, gltf, cache, buffer_index):
        return self._get_reader(gltf, cache).get_buffer(buffer_index)

    def _get_accessor_data_ptr(self, gltf, cache, accessor):
        buffer_view = gltf.bufferViews[accessor.bufferView]
        raw = self._get_raw_buffer_data(gltf, cache, buffer_view.buffer)
        offset = (buffer_view.byteOffset or 0) + (accessor.byteOffset or 0)
        return raw.ctypes.data + offset

    def _get_or_upload_buffer_view(self, gltf, cache, buffer_view_index, usage):
        cached = cache.get(buffer_view_index)
        if cached is not None:
            return cached

        buffer_view = gltf.bufferViews[buffer_view_index]
        raw = self._get_raw_buffer_data(gltf, cache, buffer_view.buffer)

        start = buffer_view.byteOffset or 0
        length = buffer_view.byteLength
        view_bytes = raw[start:start + length]

        gpu_buffer = self._create_and_upload_buffer(f"bufferview_{buffer_view_index}", usage, view_bytes, None)
        cache[buffer_view_index] = gpu_buffer
        return gpu_buffer

    def _collect_primitive_attribute_entries(self, attrs):
        texcoord_names = self._collect_indexed_attribute_names(attrs, "TEXCOORD_")
        color_names = self._collect_indexed_attribute_names(attrs, "COLOR_")

        entries = [
            (AttributeSemanticName.POSITION, 0, attrs.POSITION),
            (AttributeSemanticName.NORMAL, 0, attrs.NORMAL),
        ]
        if attrs.TANGENT is not None:
            entries.append((AttributeSemanticName.TANGENT, 0, attrs.TANGENT))
        for n in texcoord_names:
            entries.append((AttributeSemanticName.TEXCOORD, int(n.split("_")[1]), getattr(attrs, n)))
        for n in color_names:
            entries.append((AttributeSemanticName.COLOR, int(n.split("_")[1]), getattr(attrs, n)))
        return entries

    def _try_match_group(self, gltf, group, entries, indices_accessor, index_comp_size):
        if index_comp_size != group["ref_index_comp_size"]:
            return False, None
        if indices_accessor.bufferView != group["ref_index_bufferview"]:
            return False, None

        ref_info_map = group["attr_ref_info"]
        if set(ref_info_map.keys()) != {(semantic, sem_index) for semantic, sem_index, _ in entries}:
            return False, None

        vertex_offset = None
        for semantic, sem_index, accessor_index in entries:
            accessor = gltf.accessors[accessor_index]
            ref_info = ref_info_map[(semantic, sem_index)]

            if accessor.bufferView != ref_info["bufferView"]:
                return False, None
            if self._get_resource_format(accessor) != ref_info["format"]:
                return False, None

            stride = group["group_stride"][ref_info["bufferView"]]
            delta = (accessor.byteOffset or 0) - ref_info["base_offset"]
            if stride == 0 or delta % stride != 0:
                return False, None

            candidate_offset = delta // stride
            if candidate_offset < 0:
                return False, None
            if vertex_offset is None:
                vertex_offset = candidate_offset
            elif vertex_offset != candidate_offset:
                return False, None

        return True, vertex_offset

    def _build_new_group(self, gltf, cache, usage, entries, indices_accessor, index_comp_size):
        buffer_view_groups = {}
        group_order = []
        for semantic, sem_index, accessor_index in entries:
            accessor = gltf.accessors[accessor_index]
            if accessor.bufferView not in buffer_view_groups:
                buffer_view_groups[accessor.bufferView] = []
                group_order.append(accessor.bufferView)
            buffer_view_groups[accessor.bufferView].append((semantic, sem_index, accessor))

        layout = []
        buffers = []
        group_stride = {}
        attr_ref_info = {}
        for buffer_view_index in group_order:
            view_entries = buffer_view_groups[buffer_view_index]
            buffer_view = gltf.bufferViews[buffer_view_index]

            mesh_attrs = []
            for semantic, sem_index, accessor in view_entries:
                fmt = self._get_resource_format(accessor)
                if fmt is None:
                    print(f"unsupported accessor format (componentType={accessor.componentType}, type={accessor.type}, normalized={getattr(accessor, 'normalized', False)})")
                    return None
                mesh_attrs.append(MeshAttribute(fmt, semantic, sem_index, accessor.byteOffset or 0))
                attr_ref_info[(semantic, sem_index)] = {
                    "bufferView": buffer_view_index,
                    "base_offset": accessor.byteOffset or 0,
                    "format": fmt,
                }

            stride = buffer_view.byteStride if getattr(buffer_view, "byteStride", None) else sum(
                self._get_component_count(a) * self._get_component_size_in_bytes(a) for (_, _, a) in view_entries)
            group_stride[buffer_view_index] = stride

            layout.append(VertexBufferLayout(mesh_attrs, stride))
            buffers.append(self._get_or_upload_buffer_view(gltf, cache, buffer_view_index, usage))

        index_buffer = self._get_or_upload_buffer_view(gltf, cache, indices_accessor.bufferView, usage)

        return {
            "attr_ref_info": attr_ref_info,
            "group_stride": group_stride,
            "layout": layout,
            "buffers": buffers,
            "ref_index_bufferview": indices_accessor.bufferView,
            "ref_index_comp_size": index_comp_size,
            "use16BitIndices": index_comp_size == 2,
            "index_buffer": index_buffer,
            "submeshes": [],
            "influences": [], #per skinned primitive: first vertex, vertex count, accessors, joints and weights
            "prim_indices": [],
            "max_vertex_extent": 0,
        }

    def _can_share_influences(self, group, influence_accessors, first_vertex, vertex_count):
        #the joints and weights are in one buffer for the whole mesh, so a vertex can't have different ones per primitive
        if bool(group["influences"]) != bool(influence_accessors):
            return False
        return all(accessors == influence_accessors or first_vertex + vertex_count <= first or first + count <= first_vertex
                   for first, count, accessors, _ in group["influences"])

    def _add_influence_buffer(self, mesh_name, usage, group):
        #layout: see Renderer::createPoseSlot. Vertices that no primitive uses follow the first joint
        components = max(influences.shape[1] for _, _, _, influences in group["influences"])
        data = np.zeros((group["max_vertex_extent"], components), dtype=np.uint16)
        data[:, 4] = WEIGHT_SUM
        for first, count, _, influences in group["influences"]:
            data[first:first + count, :influences.shape[1]] = influences

        attributes = []
        for index in range(components // 8):
            attributes += [MeshAttribute(ResourceFormat.RGBA16_UINT, AttributeSemanticName.JOINTS, index),
                           MeshAttribute(ResourceFormat.RGBA16_UNORM, AttributeSemanticName.WEIGHTS, index)]
        group["layout"].append(VertexBufferLayout(attributes, data.strides[0]))
        group["buffers"].append(self._create_and_upload_buffer(f"{mesh_name}_influences", usage, data, None))

    def _claim_index_range(self, cache, indices_accessor, pos_accessor_index):
        #meshlets reorder the triangles of an index range in place: only the first position accessor using a range may do it
        key = ("meshlet_index_range", indices_accessor.bufferView, indices_accessor.byteOffset or 0, indices_accessor.count)
        owner = cache.setdefault(key, pos_accessor_index)
        return owner == pos_accessor_index

    def _build_meshlets_sync(self, submesh, index_buffer):
        index_offset, index_count, vertex_offset, _, _, src = submesh
        result = self._renderer.buildMeshlets(src["index_ptr"], index_count, src["use16BitIndices"],
                                              src["position_ptr"], src["position_stride"], src["vertex_count"], ResourceFormat.RGB32_SFLOAT)
        if result is None:
            return None
        reordered = np.frombuffer(result.getIndices(), dtype=np.uint8)
        index_size = 2 if src["use16BitIndices"] else 4
        index_buffer.upload(index_offset * index_size, reordered.size, reordered.ctypes.data, 0)
        return result

    def _create_and_upload_as_is(self, gltf, mesh_name, gltf_mesh, cache, verbose, meshlet_mode):
        #primitives that share the same underlying bufferViews (vertex + index, same formats/strides)
        #become submeshes of one Mesh, addressed via setSubmesh's vertexOffset/indexOffset, without
        #repacking any data. Primitives with an incompatible layout (different buffers, formats,
        #or attribute set) start a new Mesh/group instead.
        usage = (ResourceUsageBits.COPY_DESTINATION | ResourceUsageBits.VERTEX_BUFFER |
                  ResourceUsageBits.INDEX_BUFFER | ResourceUsageBits.ACCELERATION_STRUCTURE_BUILD_INPUT)

        groups = []

        for prim_index, primitive in enumerate(gltf_mesh.primitives):
            self._add_missing_data(gltf, cache, primitive)
            attrs = primitive.attributes
            entries = self._collect_primitive_attribute_entries(attrs)

            indices_accessor = gltf.accessors[primitive.indices]
            index_comp_size = self._get_component_size_in_bytes(indices_accessor)
            if index_comp_size not in (2, 4):
                print(f"could not load mesh {mesh_name}, unsupported index component size {index_comp_size}")
                return None

            pos_accessor = gltf.accessors[attrs.POSITION]
            influence_accessors = None
            if is_skinned(primitive):
                influence_accessors = [index for name, index in sorted(vars(attrs).items()) if name.startswith(("JOINTS_", "WEIGHTS_"))]

            matched_group = None
            vertex_offset = 0
            for group in groups:
                matched, candidate_offset = self._try_match_group(gltf, group, entries, indices_accessor, index_comp_size)
                if matched and self._can_share_influences(group, influence_accessors, candidate_offset, pos_accessor.count):
                    matched_group = group
                    vertex_offset = candidate_offset
                    break

            if matched_group is None:
                matched_group = self._build_new_group(gltf, cache, usage, entries, indices_accessor, index_comp_size)
                if matched_group is None:
                    print(f"could not load mesh {mesh_name}, primitive {prim_index} has an unsupported layout")
                    return None
                groups.append(matched_group)
                vertex_offset = 0

            index_offset = (indices_accessor.byteOffset or 0) // index_comp_size
            index_count = indices_accessor.count

            if influence_accessors:
                influences = read_influences(self._get_reader(gltf, cache), primitive)
                matched_group["influences"].append((vertex_offset, len(influences), influence_accessors, influences))

            matched_group["max_vertex_extent"] = max(matched_group["max_vertex_extent"], vertex_offset + pos_accessor.count)

            pos_ref_info = matched_group["attr_ref_info"][(AttributeSemanticName.POSITION, 0)]
            position_stride = matched_group["group_stride"][pos_ref_info["bufferView"]]

            position_ptr = self._get_accessor_data_ptr(gltf, cache, pos_accessor)
            index_ptr = self._get_accessor_data_ptr(gltf, cache, indices_accessor)

            use_meshlets = (meshlet_mode != "off"
                            and pos_accessor.componentType == 5126 and pos_accessor.type == "VEC3"
                            and self._claim_index_range(cache, indices_accessor, attrs.POSITION))

            boundsMin, boundsMax = None, None
            meshlet_source = None
            if use_meshlets:
                meshlet_source = {
                    "index_ptr": index_ptr,
                    "position_ptr": position_ptr,
                    "position_stride": position_stride,
                    "vertex_count": pos_accessor.count,
                    "use16BitIndices": matched_group["use16BitIndices"],
                    "keep_alive": (self._get_raw_buffer_data(gltf, cache, gltf.bufferViews[pos_accessor.bufferView].buffer),
                                   self._get_raw_buffer_data(gltf, cache, gltf.bufferViews[indices_accessor.bufferView].buffer)),
                }
            else:
                boundsMin, boundsMax = Mesh.calculateBoundsFromVertexBuffer(
                    position_ptr, index_ptr, 0, index_count, 0, position_stride, matched_group["use16BitIndices"])

            matched_group["submeshes"].append((index_offset, index_count, vertex_offset, boundsMin, boundsMax, meshlet_source))
            matched_group["prim_indices"].append(prim_index)

        meshes = []
        prim_map = [None] * len(gltf_mesh.primitives)
        single_group = len(groups) == 1
        for mesh_index, group in enumerate(groups):
            submesh_count = len(group["submeshes"])
            name = mesh_name if single_group else f"{mesh_name}_layout{mesh_index}"
            if group["influences"]:
                self._add_influence_buffer(name, usage, group)
            mesh = self._renderer.createMesh(name, group["layout"], group["max_vertex_extent"], submesh_count, group["use16BitIndices"])

            for i, buf in enumerate(group["buffers"]):
                mesh.setVertexBuffer(i, buf, 0)
            mesh.setIndexBuffer(group["index_buffer"], 0)

            index_buffer = group["index_buffer"]
            for submesh_index, submesh in enumerate(group["submeshes"]):
                index_offset, index_count, vertex_offset, boundsMin, boundsMax, src = submesh
                prim_map[group["prim_indices"][submesh_index]] = (mesh_index, submesh_index)

                if src is None:
                    mesh.setSubmesh(submesh_index, index_offset, index_count, vertex_offset, boundsMin, boundsMax)
                elif meshlet_mode == "async":
                    index_size = 2 if src["use16BitIndices"] else 4
                    self._renderer.buildMeshletsAsync(mesh, submesh_index, index_offset, vertex_offset,
                                                      index_buffer, index_offset * index_size,
                                                      src["index_ptr"], index_count, src["use16BitIndices"],
                                                      src["position_ptr"], src["position_stride"], src["vertex_count"], ResourceFormat.RGB32_SFLOAT,
                                                      keep_alive=src["keep_alive"])
                else:
                    result = self._build_meshlets_sync(submesh, index_buffer)
                    if result is not None:
                        mesh.setSubmeshWithMeshlets(submesh_index, index_offset, index_count, vertex_offset, result)
                    else:
                        boundsMin, boundsMax = Mesh.calculateBoundsFromVertexBuffer(
                            src["position_ptr"], src["index_ptr"], 0, index_count, 0, src["position_stride"], src["use16BitIndices"])
                        mesh.setSubmesh(submesh_index, index_offset, index_count, vertex_offset, boundsMin, boundsMax)

            meshes.append(mesh)

        return (meshes, tuple(prim_map))

    def _create_and_upload_from_gltf_impl(self, gltf, mesh_name, gltf_mesh, cache, verbose, **kwargs):

        meshlet_mode = kwargs.get("meshlet_mode") or "off"
        if meshlet_mode not in MESHLET_MODES:
            print(f"unknown meshlet mode {meshlet_mode}, not building meshlets")
            meshlet_mode = "off"

        if not self._validate_mesh(mesh_name, gltf_mesh):
            return None

        return self._create_and_upload_as_is(gltf, mesh_name, gltf_mesh, cache, verbose, meshlet_mode)

    def _create_and_upload_buffer(self, name, usage, data, forceType):

        if forceType != None:
            data = np.array(data, dtype=forceType)

        size = data.size * data.itemsize
        ptr = data.ctypes.data

        buff = self._renderer.createBuffer(name, usage, size)
        buff.upload(0, size, ptr, 0)
        return buff