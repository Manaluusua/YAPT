"""
A mirror wall, a polished floor and a row of metal spheres that get rougher from left to right, the test scene for reflections.
Colored boxes, a pole and a ball stand in front of the mirror, which shows their back sides. The columns behind the camera are
only visible in reflections, if the rays are ray traced. Turn on Realtime.Reflections.ScreenTrace and RayTracing.
The sun shines along the mirror, because Realtime (WIP) doesn't show light that a mirror throws on other surfaces. The path
tracer is about 3 times darker.
Tests change the constants with the replacements of TestHarness.load_scene.
"""

import math

from py_yapt import Light, Material, vec3, vec4
from yapt.random_shapes import q_axis_angle, q_mul

#a polished floor shows other light in the mirror than to the camera, which the screen can't know
POLISHED_FLOOR = True
SPHERES = True
ENVIRONMENT = True

MIRROR_Z = -3.0
MIRROR_SIZE = (6, 3)
#of the mirror. 1 shows the exact colors
MIRROR_ALBEDO = [0.95, 0.95, 0.95]
FLOOR_SIZE = 14
FLOOR_ROUGHNESS = 0.05
SPHERE_RADIUS = 0.35
SPHERE_ROUGHNESSES = (0.0, 0.1, 0.2, 0.3, 0.45, 0.6, 0.8)
#x and z of the center, edge, turn around y in degrees, albedo
BOXES = {
    "red": ((-1.9, -1.6), 0.9, 20.0, [0.65, 0.06, 0.05]),
    "green": ((0.1, -2.0), 0.7, -35.0, [0.12, 0.45, 0.09]),
    "blue": ((1.9, -1.4), 0.8, 10.0, [0.1, 0.2, 0.6]),
}
POLE_X_Z, POLE_WIDTH, POLE_HEIGHT = (-0.75, -1.2), 0.1, 2.0
BALL_POSITION, BALL_RADIUS = (1.0, 1.7, -1.8), 0.3
COLUMNS = {"yellow": (-2.5, [0.7, 0.55, 0.08]), "cyan": (0.0, [0.08, 0.5, 0.55]), "pink": (2.5, [0.65, 0.2, 0.45])}
COLUMN_Z, COLUMN_WIDTH, COLUMN_HEIGHT = 6.5, 1.0, 3.0
CAMERA_POSITION, CAMERA_TARGET = (0.4, 1.7, 4.5), (0.0, 0.9, -3.0)
WHITE = [0.7, 0.7, 0.7]

#rotations of plane.glb, which faces up
FACING = {
    "+y": ([1, 0, 0], 0),
    "+z": ([1, 0, 0], 90),
}

resources = yapt_instance.get_resources()
renderer = yapt_instance.get_renderer()
scene = yapt_instance.get_scene()

tile_mesh = resources.load_meshes_from_path("models/plane.glb")[0][0][0]
sphere_mesh = resources.load_meshes_from_path("models/Sphere.glb")[0][0][0]


def create_material(name, albedo, roughness=1.0, specular=0.0, metalness=0.0):
    material = renderer.createMaterial(f"reflection_{name}")
    material.setFromMaterialPreset(Material.MaterialPreset.PLASTIC)
    material.setAlbedo(vec3(albedo))
    material.setSpecularAmount(specular)
    material.setRoughness(roughness)
    material.setMetalness(metalness)
    return material


def add_object(name, mesh, material, position, scale):
    obj = scene.create_render_object(f"reflection_{name}")
    obj.setMesh(mesh)
    obj.setMaterial(material, 0)
    obj.getTransform().setTranslation(vec3(list(position)))
    obj.getTransform().setScale(vec3(scale))
    return obj


def add_tile(name, facing, material, center, size, turn=0.0):
    """turn: around y, in degrees. The scale of objects has to be uniform for the path tracer, so all tiles are squares."""
    tile = add_object(name, tile_mesh, material, center, 0.5 * size)
    tile.getTransform().setOrientation(vec4(list(q_mul(q_axis_angle([0, 1, 0], turn), q_axis_angle(*FACING[facing])))))


def add_box(name, material, center, size, height=None, turn=0.0):
    """Without a bottom, which nobody can see. height: a multiple of size"""
    x, z = center
    levels = round((height or size) / size)
    for side_turn in (0, 90, 180, 270):
        angle = math.radians(turn + side_turn)
        for level in range(levels):
            position = [x + 0.5 * size * math.sin(angle), (level + 0.5) * size, z + 0.5 * size * math.cos(angle)]
            add_tile(f"{name}_side_{side_turn}_{level}", "+z", material, position, size, turn + side_turn)
    add_tile(f"{name}_top", "+y", material, [x, levels * size, z], size, turn)


def add_mirror():
    mirror = create_material("mirror_mat", MIRROR_ALBEDO, 0.0, 1.0, 1.0)
    width, height = MIRROR_SIZE
    for i in range(width):
        for k in range(height):
            add_tile(f"mirror_{i}_{k}", "+z", mirror, [i + 0.5 - 0.5 * width, k + 0.5, MIRROR_Z], 1.0)


def add_floor():
    floor = create_material("floor_mat", WHITE, FLOOR_ROUGHNESS, 1.0) if POLISHED_FLOOR else create_material("floor_mat", WHITE)
    add_tile("floor", "+y", floor, [0.0, 0.0, MIRROR_Z + 0.5 * FLOOR_SIZE], FLOOR_SIZE)


def add_objects():
    for name, (center, size, turn, albedo) in BOXES.items():
        add_box(name, create_material(f"{name}_mat", albedo), center, size, turn=turn)
    white = create_material("white_mat", WHITE)
    add_box("pole", white, POLE_X_Z, POLE_WIDTH, POLE_HEIGHT)
    add_object("ball", sphere_mesh, white, BALL_POSITION, BALL_RADIUS)
    for name, (x, albedo) in COLUMNS.items():
        add_box(f"column_{name}", create_material(f"{name}_mat", albedo), (x, COLUMN_Z), COLUMN_WIDTH, COLUMN_HEIGHT)


def add_spheres():
    for i, roughness in enumerate(SPHERE_ROUGHNESSES):
        x = (i - 0.5 * (len(SPHERE_ROUGHNESSES) - 1)) * 2.3 * SPHERE_RADIUS
        add_object(f"sphere_{i}", sphere_mesh, create_material(f"sphere_{i}_mat", MIRROR_ALBEDO, roughness, 1.0, 1.0), (x, SPHERE_RADIUS, 0.6), SPHERE_RADIUS)


def add_sun():
    sun = scene.create_light("reflection_sun", Light.LightType.DIRECTIONAL)
    sun.getTransform().lookAt(vec3([-3.0, 4.0, 0.0]), vec3([0.0, 0.0, 0.0]), vec3([0.0, 0.0, 1.0]))
    sun.setColor(vec3([1.0, 0.95, 0.85]))
    sun.setIntensity(2.5)


if ENVIRONMENT:
    renderer.getRendererVariable("World.Skycube").setTexture(resources.load_texture_2D("textures/envmaps/photo_studio_loft_hall_4k.exr", "R16G16B16A16_SFLOAT"))
renderer.getRendererVariable("World.EnvIntensityScale").setFromFloatArray([0.5 if ENVIRONMENT else 0.0])
renderer.getRendererVariable("Realtime.Lighting.Ambient").setFromFloatArray([0.2 if ENVIRONMENT else 0.0])

add_mirror()
add_floor()
add_objects()
add_sun()
if SPHERES:
    add_spheres()

scene.get_main_camera().getTransform().lookAt(vec3(list(CAMERA_POSITION)), vec3(list(CAMERA_TARGET)), vec3([0.0, 1.0, 0.0]))
