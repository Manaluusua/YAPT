from py_yapt import Renderer, ResourceUsageBits, ResourceDimension, VertexBufferLayout, MeshAttribute, ResourceFormat, AttributeSemanticName, Mesh, generateVertexAttributes
from yapt.conversions import ConvUtility
from pathlib import Path
from yapt.settings import MESHLET_MODES
from yapt.gltf_utils import WEIGHT_SUM, GltfReader, is_skinned, read_influences

from pygltflib import GLTF2
import numpy as np

TRIANGLES = 4 #glTF primitive mode
UINT8, FLOAT = 5121, 5126 #glTF component types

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

    def add_missing_data(self, gltf, cache):
        """Prepares all meshes of the file for create_and_upload_from_gltf. Changes the file in memory: missing normals (flat
        ones), tangents (if there are uvs) and indices are generated, sparse accessors and 8 bit indices are unpacked."""
        reader = self._get_reader(gltf, cache)
        meshes = [gltf_mesh.primitives for gltf_mesh in gltf.meshes if all(self._is_supported(primitive) for primitive in gltf_mesh.primitives)]
        for primitives in meshes:
            for primitive in primitives:
                self._unpack(gltf, reader, primitive)
        self._generate_vertices(gltf, reader, meshes)

        for primitive in (primitive for primitives in meshes for primitive in primitives):
            if primitive.indices is None:
                count = gltf.accessors[primitive.attributes.POSITION].count // 3 * 3
                primitive.indices = reader.add(np.arange(count, dtype=self._get_index_type(count)), "SCALAR")
            #see yapt/rigid_parts.py
            if getattr(primitive, "is_mirrored", False):
                triangles = reader.read(primitive.indices)[:gltf.accessors[primitive.indices].count // 3 * 3].reshape(-1, 3)
                primitive.indices = reader.add(triangles[:, [0, 2, 1]].reshape(-1), "SCALAR")

    def _is_supported(self, primitive):
        return primitive.attributes.POSITION is not None and primitive.mode in (None, TRIANGLES)

    def _get_index_type(self, vertex_count):
        return np.uint16 if vertex_count <= 0xFFFF else np.uint32

    def _unpack(self, gltf, reader, primitive):
        if primitive.attributes.NORMAL is None:
            primitive.attributes.TANGENT = None #tangents don't count without normals
        for name, index in vars(primitive.attributes).items():
            if index is not None:
                setattr(primitive.attributes, name, reader.get_plain_accessor(index))
        if primitive.indices is not None:
            primitive.indices = reader.get_plain_accessor(primitive.indices)
            if gltf.accessors[primitive.indices].componentType == UINT8:
                primitive.indices = reader.add(reader.read(primitive.indices).astype(np.uint16), "SCALAR")

    def _generate_vertices(self, gltf, reader, meshes):
        incomplete = {} #accessors -> the primitives of every mesh that has them
        for primitives in meshes:
            primitives = [primitive for primitive in primitives if primitive.attributes.NORMAL is None
                          or (primitive.attributes.TANGENT is None and primitive.attributes.TEXCOORD_0 is not None)]
            if primitives:
                accessors = tuple((primitive.indices, *vars(primitive.attributes).items()) for primitive in primitives)
                incomplete.setdefault(accessors, []).append(primitives)

        def read(index):
            return None if index is None else reader.read_floats(index)

        inputs = []
        for primitives, *_ in incomplete.values():
            for primitive in primitives:
                attributes = primitive.attributes
                indices = None if primitive.indices is None else reader.read(primitive.indices)
                inputs.append((read(attributes.POSITION), read(attributes.NORMAL), read(attributes.TEXCOORD_0), indices))
        results = iter(generateVertexAttributes(inputs))

        for primitives, *copies in incomplete.values():
            self._store_vertices(gltf, reader, primitives, [next(results) for _ in primitives])
            for primitive, other in ((primitive, other) for others in copies for primitive, other in zip(primitives, others)):
                other.attributes, other.indices = primitive.attributes, primitive.indices

    def _store_vertices(self, gltf, reader, primitives, results):
        #every attribute gets one buffer for all primitives of a mesh, so that they can stay submeshes of one mesh
        joined = {}
        for primitive, (sources, _, normals, tangents) in zip(primitives, results):
            attributes = primitive.attributes
            for name, index in vars(attributes).items():
                if index is not None:
                    accessor = gltf.accessors[index]
                    key = (name, accessor.type, accessor.componentType, accessor.normalized)
                    joined.setdefault(key, []).append((attributes, reader.read(index)[sources]))
            for name, accessor_type, data in (("NORMAL", "VEC3", normals), ("TANGENT", "VEC4", tangents)):
                if data is not None:
                    joined.setdefault((name, accessor_type, FLOAT, False), []).append((attributes, data))
        for (name, accessor_type, _, normalized), entries in joined.items():
            for (attributes, _), index in zip(entries, reader.add_joined([data for _, data in entries], accessor_type, normalized)):
                setattr(attributes, name, index)

        index_type = self._get_index_type(max(len(sources) for sources, *_ in results))
        for primitive, index in zip(primitives, reader.add_joined([indices.astype(index_type) for _, indices, *_ in results], "SCALAR")):
            primitive.indices = index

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