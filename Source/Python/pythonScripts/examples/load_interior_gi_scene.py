"""
Two rooms next to each other with a door between them, the test scene for indirect light. The left one is lit and has a red and
a green wall and a blue box, the right one is white and has no light of its own.
All surfaces are purely diffuse, so that the realtime renderer and the path tracer can show the same image. The path tracer is
about 3 times darker for the same lights.
Only the narrow sides of the door opening and the EXTRAS look different in the two.
Tests change the constants with the replacements of TestHarness.load_scene. "interior" in the returned context moves door and light.
"""

import math

from PySide6.QtCore import QBuffer, QIODevice
from PySide6.QtGui import QColor, QImage
from py_yapt import Light, Material, vec2, vec3, vec4
from yapt.random_shapes import q_axis_angle

#POINT, SPOT, EMISSIVE (a small sphere), SUN or ENVIRONMENT. The last two come in through a hole in the ceiling
LIGHT = "POINT"
#BRIGHT, DARK or DOORWAY
CAMERA = "BRIGHT"
#0: closed, 1: open. The door slides into the wall
DOOR_OPENING = 1.0
#a gold sphere, a subsurface bunny, a two-sided and an alpha tested tile
EXTRAS = False
#a small white sphere that moves back and forth in a corner of the lit room, in every frame
MOVING_OBJECT = False

ROOM_SIZE = (6, 3, 5)
WALL_THICKNESS = 0.05
DOOR_THICKNESS = 0.02
DOOR_OVERLAP = 0.1
#of the middle column of tiles in the wall
DOOR_HEIGHT = 2
#tiles without a ceiling above them, in x and z
CEILING_HOLE = ((-4, -2), (-1.5, 0.5))
BOX_CENTER = (-2.5, 0.375, -1.0) #its bottom is below the floor, two tiles must not lie in the same plane
LIGHT_POSITION = (-3.5, 2.25, 0.5)
#of the emissive sphere, which always gives the same amount of light
LIGHT_RADIUS = 0.1
#of the moving sphere, and how far it gets along z
SPHERE_POSITION = (-0.5, 0.15, 2.2)
SPHERE_RADIUS = 0.1
SPHERE_PATH = -0.2
CAMERAS = {
    "BRIGHT": ((-5.75, 1.75, 0.0), (0.0, 1.0, 0.0)),
    "DARK": ((5.5, 1.75, 1.75), (0.0, 1.0, -0.5)),
    "DOORWAY": ((-2.0, 1.5, 1.25), (1.5, 0.75, -0.75)),
}

WHITE = [0.7, 0.7, 0.7]
RED = [0.65, 0.06, 0.05]
GREEN = [0.12, 0.45, 0.09]
BLUE = [0.1, 0.2, 0.6]

#rotations of a tile of plane.glb, which faces up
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
sphere_mesh = resources.load_meshes_from_path("models/Sphere.glb")[0][0][0]


def create_diffuse_material(name, albedo):
    material = renderer.createMaterial(name)
    material.setFromMaterialPreset(Material.MaterialPreset.PLASTIC)
    material.setAlbedo(vec3(albedo))
    material.setSpecularAmount(0.0)
    material.setRoughness(1.0)
    return material


def add_object(name, mesh, material, position, scale):
    obj = scene.create_render_object(name)
    obj.setMesh(mesh)
    obj.setMaterial(material, 0)
    obj.getTransform().setTranslation(vec3(position))
    obj.getTransform().setScale(vec3(scale))
    return obj


def add_tile(name, facing, material, center):
    """1 x 1 units. The scale of objects has to be uniform for the path tracer, so larger walls need several tiles."""
    tile = add_object(name, tile_mesh, material, center, 0.5)
    tile.getTransform().setOrientation(vec4(q_axis_angle(*FACING[facing])))
    return tile


def add_room(name, x_begin, left, right, white):
    """left, right: the materials of the walls at -z and +z."""
    width, height, depth = ROOM_SIZE
    outer_x, outer_facing = (x_begin, "+x") if x_begin < 0 else (x_begin + width, "-x")
    for i in range(depth):
        z = i + 0.5 - 0.5 * depth
        for k in range(width):
            x = x_begin + k + 0.5
            add_tile(f"{name}_floor_{k}_{i}", "+y", white, [x, 0.0, z])
        for k in range(height):
            add_tile(f"{name}_end_{i}_{k}", outer_facing, white, [outer_x, k + 0.5, z])
    for i in range(width):
        for k in range(height):
            x = x_begin + i + 0.5
            add_tile(f"{name}_left_{i}_{k}", "+z", left, [x, k + 0.5, -0.5 * depth])
            add_tile(f"{name}_right_{i}_{k}", "-z", right, [x, k + 0.5, 0.5 * depth])


def add_ceiling(material):
    """The roof above it is one tile wider. Without it the sun leaks in along the walls, because their shadows need a bias."""
    width, height, depth = ROOM_SIZE
    (hole_x, hole_x_end), (hole_z, hole_z_end) = CEILING_HOLE
    has_hole = LIGHT in ("SUN", "ENVIRONMENT")
    for name, facing, y, border in (("ceiling", "-y", height, 0), ("roof", "+y", height + WALL_THICKNESS, 1)):
        for i in range(-border, depth + border):
            z = i + 0.5 - 0.5 * depth
            for k in range(-width - border, width + border):
                x = k + 0.5
                if not has_hole or not (hole_x < x < hole_x_end and hole_z < z < hole_z_end):
                    add_tile(f"{name}_{k}_{i}", facing, material, [x, y, z])


def add_wall_between_rooms(material):
    """The narrow sides of the opening are missing. The path tracer shows them black, the realtime renderer what is behind them."""
    for side, facing in ((-1, "-x"), (1, "+x")):
        for i in range(ROOM_SIZE[2]):
            for k in range(ROOM_SIZE[1]):
                if i != ROOM_SIZE[2] // 2 or k >= DOOR_HEIGHT:
                    add_tile(f"wall_{facing}_{i}_{k}", facing, material, [0.5 * WALL_THICKNESS * side, k + 0.5, i + 0.5 - 0.5 * ROOM_SIZE[2]])


def add_box(material):
    for facing, (axis, sign) in {"+x": (0, 1), "-x": (0, -1), "+y": (1, 1), "-y": (1, -1), "+z": (2, 1), "-z": (2, -1)}.items():
        center = list(BOX_CENTER)
        center[axis] += 0.5 * sign
        add_tile(f"box_{facing}", facing, material, center)


class Interior:
    """What tests move."""

    def __init__(self, door_material):
        #between the two layers of the wall, and larger than the opening, so that nothing shines through at its edges
        self._door = [(add_tile(f"door_{facing}", facing, door_material, [0.0, 0.0, 0.0]), 0.5 * DOOR_THICKNESS * side)
                      for side, facing in ((-1, "-x"), (1, "+x"))]
        for tile, _ in self._door:
            tile.getTransform().setScale(vec3(0.5 * DOOR_HEIGHT + DOOR_OVERLAP))
        self.light = None #the light, or the emissive sphere. None with an environment
        self.sphere = None
        self._frame = 0
        self.set_door(DOOR_OPENING)

    def set_door(self, opening):
        z = 0.5 * DOOR_HEIGHT - 0.5 + opening * (1.0 + 2.0 * DOOR_OVERLAP)
        for tile, x in self._door:
            tile.getTransform().setTranslation(vec3([x, 0.5 * DOOR_HEIGHT, z]))

    def set_light_position(self, position):
        self.light.getTransform().setTranslation(vec3(position))

    def tick(self, dt):
        x, y, z = SPHERE_POSITION
        self.sphere.getTransform().setTranslation(vec3([x, y, z + SPHERE_PATH * abs(math.sin(self._frame / 20.0))]))
        self._frame += 1


def add_light():
    if LIGHT == "ENVIRONMENT":
        renderer.getRendererVariable("World.Skycube").setTexture(resources.load_texture_2D("textures/envmaps/photo_studio_loft_hall_4k.exr", "R16G16B16A16_SFLOAT"))
        renderer.getRendererVariable("World.EnvIntensityScale").setFromFloatArray([1.0])
        return None
    if LIGHT == "EMISSIVE":
        #the path tracer leaves out what an emissive surface reflects, so it reflects nothing
        material = create_diffuse_material("interior_light_mat", [0.0, 0.0, 0.0])
        material.setEmission(vec3([value / LIGHT_RADIUS ** 2 for value in (0.75, 0.7, 0.62)]))
        return add_object("interior_light", sphere_mesh, material, LIGHT_POSITION, LIGHT_RADIUS)

    light_type, position, target, intensity = {
        "POINT": (Light.LightType.POINT, LIGHT_POSITION, (LIGHT_POSITION[0], 0.0, LIGHT_POSITION[2] - 0.01), 2.5),
        "SPOT": (Light.LightType.SPOT, LIGHT_POSITION, (-3.5, 0.75, -2.5), 8.0),
        "SUN": (Light.LightType.DIRECTIONAL, (-4.5, 6.0, 1.0), (-3.0, 0.0, 0.0), 2.0),
    }[LIGHT]
    light = scene.create_light("interior_light", light_type)
    light.getTransform().lookAt(vec3(position), vec3(target), vec3([0.0, 1.0, 0.0]))
    light.setColor(vec3([1.0, 0.95, 0.85]))
    light.setIntensity(intensity)
    if LIGHT == "SPOT":
        light.setSpotConeAngles(0.4, 0.6)
    return light


def load_grid_texture():
    """Bars with holes between them. No texture of the asset folder has any."""
    image = QImage(256, 256, QImage.Format.Format_RGBA8888)
    for y in range(image.height()):
        for x in range(image.width()):
            image.setPixelColor(x, y, QColor(200, 170, 60, 255 if min(x % 64, y % 64) < 20 else 0))
    buffer = QBuffer()
    buffer.open(QIODevice.OpenModeFlag.WriteOnly)
    image.save(buffer, "PNG")
    return resources.load_texture_2D(resources.store_embedded_image(bytes(buffer.data())), "R8G8B8A8_SRGB")


def add_extras():
    gold = renderer.createMaterial("interior_gold_mat")
    gold.setFromMaterialPreset(Material.MaterialPreset.METAL_GOLD)
    gold.setRoughness(0.3)
    add_object("interior_gold_sphere", sphere_mesh, gold, [-1.25, 0.4, 1.75], 0.4)

    skin = create_diffuse_material("interior_subsurface_mat", [0.8, 0.45, 0.35])
    skin.setSubsurfaceAmount(1.0)
    skin.setSubsurfaceRadius(vec3([1.0, 0.35, 0.2]))
    skin.setSubsurfaceRadiusScale(0.05)
    add_object("interior_bunny", resources.load_meshes_from_path("models/bunny.glb")[0][0][0], skin, [-2.0, 0.0, 0.75], 4.5)

    two_sided = create_diffuse_material("interior_two_sided_mat", [0.6, 0.3, 0.6])
    two_sided.setTwoSided(True)
    add_tile("interior_two_sided", "+x", two_sided, [-0.75, 1.75, -1.5])

    grid = create_diffuse_material("interior_alpha_mat", [1.0, 1.0, 1.0])
    grid.setAlbedoTexture(load_grid_texture(), vec2([1.0, 1.0]))
    grid.setAlphaCutoff(0.5)
    grid.setTwoSided(True)
    add_tile("interior_alpha_tested", "-x", grid, [-0.5, 1.5, 1.5])


white = create_diffuse_material("interior_white_mat", WHITE)
renderer.getRendererVariable("World.EnvIntensityScale").setFromFloatArray([0.0])
renderer.getRendererVariable("Realtime.Lighting.Ambient").setFromFloatArray([0.0])

add_room("bright", -ROOM_SIZE[0], create_diffuse_material("interior_red_mat", RED), create_diffuse_material("interior_green_mat", GREEN), white)
add_room("dark", 0, white, white, white)
add_ceiling(white)
add_wall_between_rooms(white)
add_box(create_diffuse_material("interior_blue_mat", BLUE))
interior = Interior(create_diffuse_material("interior_door_mat", [0.55, 0.4, 0.25]))
interior.light = add_light()
if EXTRAS:
    add_extras()
if MOVING_OBJECT:
    interior.sphere = add_object("interior_sphere", sphere_mesh, white, SPHERE_POSITION, SPHERE_RADIUS)
    yapt_instance.add_tick_listener(interior.tick)

scene.get_main_camera().getTransform().lookAt(*[vec3(v) for v in CAMERAS[CAMERA]], vec3([0.0, 1.0, 0.0]))
