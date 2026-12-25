"""
The same mesh (a ring standing on a plate) three times, the test scene for index ranges that start at an odd 16-bit index.
From left to right: 32-bit indices (the reference), 16-bit indices, 16-bit indices behind an offset given to setIndexBuffer.
The plate is the first submesh and has an odd number of triangles, so the range of the ring starts at an odd index in the
second copy, and the range of the plate in the third. All three have to look the same in every pipeline.
"""

import math

import numpy as np

from py_yapt import (Material, Light, vec3, ResourceUsageBits, VertexBufferLayout, MeshAttribute, ResourceFormat,
                     AttributeSemanticName)

PLATE_SEGMENTS = 33
RING_SEGMENTS = 48
TUBE_SEGMENTS = 24
SPACING = 5.0
LEADING_INDICES = 5

renderer = yapt_instance.get_renderer()
resources = yapt_instance.get_resources()
scene = yapt_instance.get_scene()


def create_plate(radius):
    vertices = [[0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 1.0, 0.0, 0.0, 1.0]]
    indices = []
    for i in range(PLATE_SEGMENTS):
        angle = 2.0 * math.pi * i / PLATE_SEGMENTS
        vertices.append([radius * math.cos(angle), 0.0, -radius * math.sin(angle), 0.0, 1.0, 0.0, 1.0, 0.0, 0.0, 1.0])
        indices += [0, 1 + i, 1 + (i + 1) % PLATE_SEGMENTS]
    return vertices, indices


def create_ring(radius, tube_radius, height):
    vertices = []
    indices = []
    for i in range(RING_SEGMENTS):
        u = 2.0 * math.pi * i / RING_SEGMENTS
        for j in range(TUBE_SEGMENTS):
            v = 2.0 * math.pi * j / TUBE_SEGMENTS
            normal = [math.cos(v) * math.cos(u), math.cos(v) * math.sin(u), math.sin(v)]
            distance = radius + tube_radius * math.cos(v)
            position = [distance * math.cos(u), height + distance * math.sin(u), tube_radius * math.sin(v)]
            vertices.append(position + normal + [-math.sin(u), math.cos(u), 0.0, 1.0])

            next_i = (i + 1) % RING_SEGMENTS
            next_j = (j + 1) % TUBE_SEGMENTS
            a, b = i * TUBE_SEGMENTS + j, next_i * TUBE_SEGMENTS + j
            c, d = next_i * TUBE_SEGMENTS + next_j, i * TUBE_SEGMENTS + next_j
            indices += [a, b, c, a, c, d]
    return vertices, indices


def create_buffer(name, data):
    usage = (ResourceUsageBits.COPY_DESTINATION | ResourceUsageBits.VERTEX_BUFFER | ResourceUsageBits.INDEX_BUFFER |
             ResourceUsageBits.ACCELERATION_STRUCTURE_BUILD_INPUT)
    buffer = renderer.createBuffer(name, usage, data.nbytes)
    buffer.upload(0, data.nbytes, data.ctypes.data, 0)
    return buffer


def create_mesh(name, submeshes, use_16_bit_indices, leading_indices):
    vertex_data = np.array([v for vertices, _ in submeshes for v in vertices], dtype=np.float32)
    index_type = np.uint16 if use_16_bit_indices else np.uint32
    index_data = np.array([0] * leading_indices + [i for _, indices in submeshes for i in indices], dtype=index_type)

    layout = VertexBufferLayout([
        MeshAttribute(ResourceFormat.RGB32_SFLOAT, AttributeSemanticName.POSITION, 0),
        MeshAttribute(ResourceFormat.RGB32_SFLOAT, AttributeSemanticName.NORMAL, 0),
        MeshAttribute(ResourceFormat.RGBA32_SFLOAT, AttributeSemanticName.TANGENT, 0),
    ], vertex_data.strides[0])

    mesh = renderer.createMesh(name, [layout], len(vertex_data), len(submeshes), use_16_bit_indices)
    mesh.setVertexBuffer(0, create_buffer(f"{name}_vertices", vertex_data), 0)
    mesh.setIndexBuffer(create_buffer(f"{name}_indices", index_data), leading_indices * index_data.itemsize)

    index_offset = 0
    vertex_offset = 0
    for submesh_index, (vertices, indices) in enumerate(submeshes):
        positions = np.array(vertices, dtype=np.float32)[:, :3]
        mesh.setSubmesh(submesh_index, index_offset, len(indices), vertex_offset,
                        vec3(positions.min(axis=0).tolist()), vec3(positions.max(axis=0).tolist()))
        index_offset += len(indices)
        vertex_offset += len(vertices)
    return mesh


def create_material(name, albedo, roughness):
    material = renderer.createMaterial(name)
    material.setFromMaterialPreset(Material.MaterialPreset.PLASTIC)
    material.setAlbedo(vec3(albedo))
    material.setRoughness(roughness)
    return material


def create_ground():
    ground = scene.create_render_object("index_offset_ground")
    ground.setMesh(resources.load_meshes_from_path("models/plane.glb")[0][0][0])
    ground.setMaterial(create_material("index_offset_ground_mat", [0.5, 0.5, 0.5], 0.7), 0)
    ground.getTransform().setScale(vec3(100.0))


def create_light():
    light = scene.create_light("index_offset_sun", Light.LightType.DIRECTIONAL)
    light.getTransform().lookAt(vec3([4.0, 10.0, 8.0]), vec3([0.0, 0.0, 0.0]), vec3([0.0, 1.0, 0.0]))
    light.setColor(vec3([1.0, 0.95, 0.9]))
    light.setIntensity(3.0)


create_ground()
create_light()

plate_material = create_material("index_offset_plate_mat", [0.15, 0.3, 0.6], 0.4)
ring_material = create_material("index_offset_ring_mat", [0.8, 0.35, 0.1], 0.3)
submeshes = [create_plate(2.0), create_ring(1.2, 0.4, 1.7)]

variants = [("32bit", False, 0), ("16bit", True, 0), ("16bit_buffer_offset", True, LEADING_INDICES)]
objects = []
for variant_index, (variant_name, use_16_bit_indices, leading_indices) in enumerate(variants):
    obj = scene.create_render_object(f"index_offset_{variant_name}")
    obj.setMesh(create_mesh(f"index_offset_{variant_name}_mesh", submeshes, use_16_bit_indices, leading_indices))
    obj.setMaterial(plate_material, 0)
    obj.setMaterial(ring_material, 1)
    obj.getTransform().setTranslation(vec3([(variant_index - 1) * SPACING, 0.05, 0.0]))
    objects.append(obj)

env_map = resources.load_texture_2D("textures/envmaps/photo_studio_loft_hall_4k.exr", "R16G16B16A16_SFLOAT")
if env_map is not None:
    renderer.getRendererVariable("World.Skycube").setTexture(env_map)
renderer.getRendererVariable("World.EnvIntensityScale").setFromFloatArray([0.3])

scene.get_main_camera().getTransform().lookAt(vec3([0.0, 3.5, 8.0]), vec3([0.0, 1.2, 0.0]), vec3([0.0, 1.0, 0.0]))
