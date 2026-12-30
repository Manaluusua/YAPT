"""
Objects that move in different ways, to look at with Realtime.DebugView Motion and Reprojection: a sphere that turns on the
spot, a cube on a circle that gets faster and slower, and a mirrored and stretched head that turns around a tilted axis.
The floor and the wall stand still.
Everything is placed by the number of the frame, so the motion per frame does not depend on the frame rate.
SPEED = 0 stops the objects. Tests/Motion/motion_test.py uses this scene.
"""

import math

import numpy as np

from py_yapt import Material, Light, vec2, vec3, vec4
from yapt import bending_tube
from yapt.random_shapes import PLANKS_ALBEDO, Q_IDENTITY, q_axis_angle

SPEED = 1
CIRCLE_RADIUS = 2.0

renderer = yapt_instance.get_renderer()
resources = yapt_instance.get_resources()
scene = yapt_instance.get_scene()


def create_material(name, albedo, roughness):
    material = renderer.createMaterial(name)
    material.setFromMaterialPreset(Material.MaterialPreset.PLASTIC)
    material.setAlbedo(vec3(albedo))
    material.setRoughness(roughness)
    return material


def create_object(name, mesh, material):
    obj = scene.create_render_object(name)
    obj.setMesh(mesh)
    for submesh in range(mesh.getSubmeshCount()):
        obj.setMaterial(material, submesh)
    return obj


def load_mesh(path):
    return resources.load_meshes_from_path(path)[0][0][0]


def create_cube_mesh():
    """2 x 2 x 2 around the origin, every side has the whole texture."""
    positions, normals, tangents, uvs, indices = [], [], [], [], []
    for axis in range(3):
        for side in (-1.0, 1.0):
            normal, tangent = np.zeros(3), np.zeros(3)
            normal[axis], tangent[(axis + 1) % 3] = side, 1.0
            bitangent = np.cross(normal, tangent)
            first = len(positions)
            for u, v in [(0, 0), (1, 0), (1, 1), (0, 1)]:
                positions.append(normal + (2 * u - 1) * tangent + (2 * v - 1) * bitangent)
                normals.append(normal)
                tangents.append([*tangent, 1.0])
                uvs.append([u, 1 - v])
            indices += [first, first + 1, first + 2, first, first + 2, first + 3]
    geometry = bending_tube.Geometry(positions, normals, tangents, uvs, indices, [(0, len(indices), 0)])
    return bending_tube.create_mesh(renderer, "motion_cube", geometry, False)


def create_light():
    light = scene.create_light("motion_sun", Light.LightType.DIRECTIONAL)
    light.getTransform().lookAt(vec3([4.0, 10.0, 8.0]), vec3([0.0, 0.0, 0.0]), vec3([0.0, 1.0, 0.0]))
    light.setColor(vec3([1.0, 0.95, 0.9]))
    light.setIntensity(3.0)


#each returns translation, orientation and scale in a frame
def place_floor(frame):
    return [0.0, 0.0, 0.0], Q_IDENTITY, [12.0] * 3


def place_wall(frame):
    return [0.0, 0.0, -5.0], q_axis_angle([1, 0, 0], 90.0), [12.0] * 3


def place_sphere(frame):
    return [-3.4, 1.3, 0.0], q_axis_angle([0, 1, 0], 2.5 * frame), [1.2] * 3


def place_cube(frame):
    angle = 0.04 * frame + 0.5 * math.sin(0.15 * frame)
    return [CIRCLE_RADIUS * math.cos(angle), 0.7, CIRCLE_RADIUS * math.sin(angle)], q_axis_angle([0, 1, 0], 30.0), [0.6] * 3


def place_head(frame):
    return [4.0, 1.7, 0.0], q_axis_angle([0.3, 1.0, 0.2], 3.0 * frame), [-1.4, 0.8, 1.0]


class MotionScene:
    def __init__(self):
        self.origin = np.zeros(3)
        self.frame = 0
        self.still = {"floor": place_floor, "wall": place_wall}
        self.moving = {"sphere": place_sphere, "cube": place_cube, "head": place_head}
        self.objects = {}

    def place(self, frame, hidden=()):
        self.frame = frame
        for name, get_placement in {**self.still, **self.moving}.items():
            translation, orientation, scale = get_placement(frame)
            if name in hidden:
                translation = [0.0, -1000.0, 0.0]
            transform = self.objects[name].getTransform()
            transform.setTranslation(vec3((self.origin + translation).tolist()))
            transform.setOrientation(vec4(orientation))
            transform.setScale(vec3(scale))

    def tick(self, dt):
        self.place(self.frame + SPEED)


create_light()
gray = create_material("motion_gray", [0.5, 0.5, 0.5], 0.7)
orange = create_material("motion_orange", [0.8, 0.35, 0.1], 0.4)
planks = create_material("motion_planks", [1.0, 1.0, 1.0], 0.6)
planks.setAlbedoTexture(resources.load_texture_2D(PLANKS_ALBEDO, "R8G8B8A8_SRGB", True), vec2([1.0, 1.0]))
plane = load_mesh("models/plane.glb")

motion_scene = MotionScene()
motion_scene.objects = {
    "floor": create_object("motion_floor", plane, gray),
    "wall": create_object("motion_wall", plane, gray),
    "sphere": create_object("motion_sphere", load_mesh("models/Sphere.glb"), planks),
    "cube": create_object("motion_cube", create_cube_mesh(), planks),
    "head": create_object("motion_head", load_mesh("models/suzanne.glb"), orange),
}
motion_scene.place(0)
yapt_instance.add_tick_listener(motion_scene.tick)

env_map = resources.load_texture_2D("textures/envmaps/photo_studio_loft_hall_4k.exr", "R16G16B16A16_SFLOAT")
if env_map is not None:
    renderer.getRendererVariable("World.Skycube").setTexture(env_map)
renderer.getRendererVariable("World.EnvIntensityScale").setFromFloatArray([0.3])

scene.get_main_camera().getTransform().lookAt(vec3([0.0, 3.2, 8.0]), vec3([0.3, 1.1, 0.0]), vec3([0.0, 1.0, 0.0]))
