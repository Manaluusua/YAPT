"""
Several hundred small point and spot lights over a field of objects, plus a dim sun: the test scene for the realtime
renderer's light culling (Realtime.DebugView LightCount and FroxelLights, Realtime.Lights.FroxelCulling).
Every SHADOW_LIGHT_STEP-th light casts shadows.
"""

import math
import random

from py_yapt import Material, Light, vec3

SEED = 1234
LIGHT_COUNT = 600
SPOT_SHARE = 0.4
SHADOW_LIGHT_STEP = 30
HALF_SIZE = 60.0

resources = yapt_instance.get_resources()
renderer = yapt_instance.get_renderer()
scene = yapt_instance.get_scene()
rng = random.Random(SEED)

plane_mesh = resources.load_meshes_from_path("models/plane.glb")[0][0][0]
object_meshes = [
    resources.load_meshes_from_path("models/Sphere.glb")[0][0][0],
    resources.load_meshes_from_path("models/bunny.glb")[0][0][0],
]


def create_material(name, preset, roughness, albedo=None):
    material = renderer.createMaterial(name)
    material.setFromMaterialPreset(preset)
    material.setRoughness(roughness)
    if albedo is not None:
        material.setAlbedo(vec3(albedo))
    return material


floor_mat = create_material("floor_mat", Material.MaterialPreset.PLASTIC, 0.6, [0.6, 0.6, 0.6])
object_mats = [
    create_material("gold_mat", Material.MaterialPreset.METAL_GOLD, 0.3),
    create_material("red_mat", Material.MaterialPreset.PLASTIC, 0.25, [0.8, 0.2, 0.15]),
    create_material("white_mat", Material.MaterialPreset.PLASTIC, 0.5, [0.8, 0.8, 0.8]),
]


def add_object(name, mesh, material, position, scale):
    obj = scene.create_render_object(name)
    obj.setMesh(mesh)
    obj.setMaterial(material, 0)
    obj.getTransform().setTranslation(vec3(position))
    obj.getTransform().setScale(vec3(scale))


add_object("floor", plane_mesh, floor_mat, [0, 0, 0], HALF_SIZE * 2.0)
for i in range(120):
    mesh_index = rng.randrange(len(object_meshes))
    scale = rng.uniform(0.6, 2.0)
    height = scale if mesh_index == 0 else 0.0
    position = [rng.uniform(-HALF_SIZE, HALF_SIZE), height, rng.uniform(-HALF_SIZE, HALF_SIZE)]
    add_object(f"object_{i}", object_meshes[mesh_index], rng.choice(object_mats), position, scale)


def add_light(name, light_type, position, target, color, intensity, cast_shadow):
    light = scene.create_light(name, light_type)
    light.getTransform().lookAt(vec3(position), vec3(target), vec3([0, 1, 0]))
    light.setColor(vec3(color))
    light.setIntensity(intensity)
    light.setCastShadow(cast_shadow)
    return light


for i in range(LIGHT_COUNT):
    position = [rng.uniform(-HALF_SIZE, HALF_SIZE), rng.uniform(0.5, 5.0), rng.uniform(-HALF_SIZE, HALF_SIZE)]
    hue = rng.uniform(0.0, 2.0 * math.pi)
    color = [0.6 + 0.4 * math.cos(hue + offset) for offset in (0.0, 2.1, 4.2)]
    cast_shadow = i % SHADOW_LIGHT_STEP == 0
    if rng.random() < SPOT_SHARE:
        target = [position[0] + rng.uniform(-3.0, 3.0), 0.0, position[2] + rng.uniform(-3.0, 3.0) + 0.01]
        outer_angle = rng.uniform(0.2, 0.9)
        light = add_light(f"spot_{i}", Light.LightType.SPOT, position, target, color, rng.uniform(0.5, 3.0), cast_shadow)
        light.setSpotConeAngles(outer_angle * 0.6, outer_angle)
    else:
        target = [position[0], position[1], position[2] + 1.0]
        add_light(f"point_{i}", Light.LightType.POINT, position, target, color, rng.uniform(0.1, 0.8), cast_shadow)

add_light("sun_light", Light.LightType.DIRECTIONAL, [-10, 12, -6], [0, 0, 0], [1.0, 0.95, 0.9], 0.02, True)

renderer.getRendererVariable("World.EnvIntensityScale").setFromFloatArray([0.02])

scene.get_main_camera().getTransform().lookAt(vec3([0, 14, 62]), vec3([0, 0, 20]), vec3([0, 1, 0]))
