"""
Cornell box: a white room with a red and a green wall, open towards the camera, with two boxes and a lamp in the ceiling.
A small scene for color bleeding, soft shadows and light from an emissive surface. load_interior_gi_scene.py is the larger one
with two rooms and a door.
All surfaces are purely diffuse. The lamp is the only light, so Realtime (WIP) needs Realtime.GI.Mode REFERENCE or CACHE to show
more than the lamp. The path tracer is about 3 times darker.
"""

import math

from py_yapt import Material, vec3, vec4
from yapt.random_shapes import q_axis_angle, q_mul

#edge of the room, which stands on y = 0 with its center at x = z = 0
ROOM_SIZE = 2.0
LAMP_SIZE = 0.5
LAMP_EMISSION = [17.0, 13.0, 8.0]
#below the ceiling
LAMP_DISTANCE = 0.01
#center in x and z, edge, height in edges, turn around y in degrees
BOXES = {
    "tall": ((-0.35, -0.3), 0.6, 2, 18.0),
    "short": ((0.35, 0.35), 0.6, 1, -17.0),
}
CAMERA_POSITION = (0.0, 1.0, 3.6)
CAMERA_TARGET = (0.0, 1.0, 0.0)

WHITE = [0.73, 0.73, 0.73]
RED = [0.65, 0.05, 0.05]
GREEN = [0.12, 0.45, 0.15]

#rotations of plane.glb, which faces up
FACING = {
    "+y": ([1, 0, 0], 0),
    "-y": ([1, 0, 0], 180),
    "+x": ([0, 0, 1], -90),
    "-x": ([0, 0, 1], 90),
    "+z": ([1, 0, 0], 90),
    "-z": ([1, 0, 0], -90),
}

resources = yapt_instance.get_resources()
renderer = yapt_instance.get_renderer()
scene = yapt_instance.get_scene()

tile_mesh = resources.load_meshes_from_path("models/plane.glb")[0][0][0]


def create_diffuse_material(name, albedo):
    material = renderer.createMaterial(name)
    material.setFromMaterialPreset(Material.MaterialPreset.PLASTIC)
    material.setAlbedo(vec3(albedo))
    material.setSpecularAmount(0.0)
    material.setRoughness(1.0)
    return material


def add_tile(name, facing, material, center, size, turn=0.0):
    """turn: around y, in degrees. The scale of objects has to be uniform for the path tracer, so all tiles are squares."""
    tile = scene.create_render_object(f"cornell_{name}")
    tile.setMesh(tile_mesh)
    tile.setMaterial(material, 0)
    transform = tile.getTransform()
    transform.setTranslation(vec3(center))
    transform.setScale(vec3(0.5 * size))
    transform.setOrientation(vec4(list(q_mul(q_axis_angle([0, 1, 0], turn), q_axis_angle(*FACING[facing])))))


def add_room(white, red, green):
    half = 0.5 * ROOM_SIZE
    add_tile("floor", "+y", white, [0.0, 0.0, 0.0], ROOM_SIZE)
    add_tile("ceiling", "-y", white, [0.0, ROOM_SIZE, 0.0], ROOM_SIZE)
    add_tile("back", "+z", white, [0.0, half, -half], ROOM_SIZE)
    add_tile("left", "+x", red, [-half, half, 0.0], ROOM_SIZE)
    add_tile("right", "-x", green, [half, half, 0.0], ROOM_SIZE)


def add_box(name, material, center, size, height, turn):
    """Without a bottom, which nobody can see."""
    x, z = center
    for side_turn in (0, 90, 180, 270):
        angle = math.radians(turn + side_turn)
        for level in range(height):
            position = [x + 0.5 * size * math.sin(angle), (level + 0.5) * size, z + 0.5 * size * math.cos(angle)]
            add_tile(f"{name}_side_{side_turn}_{level}", "+z", material, position, size, turn + side_turn)
    add_tile(f"{name}_top", "+y", material, [x, height * size, z], size, turn)


def add_lamp():
    #the path tracer leaves out what an emissive surface reflects, so it reflects nothing
    material = create_diffuse_material("cornell_lamp_mat", [0.0, 0.0, 0.0])
    material.setEmission(vec3(LAMP_EMISSION))
    add_tile("lamp", "-y", material, [0.0, ROOM_SIZE - LAMP_DISTANCE, 0.0], LAMP_SIZE)


renderer.getRendererVariable("World.EnvIntensityScale").setFromFloatArray([0.0])
renderer.getRendererVariable("Realtime.Lighting.Ambient").setFromFloatArray([0.0])

white = create_diffuse_material("cornell_white_mat", WHITE)
add_room(white, create_diffuse_material("cornell_red_mat", RED), create_diffuse_material("cornell_green_mat", GREEN))
for name, box in BOXES.items():
    add_box(name, white, *box)
add_lamp()

scene.get_main_camera().getTransform().lookAt(vec3(CAMERA_POSITION), vec3(CAMERA_TARGET), vec3([0.0, 1.0, 0.0]))
