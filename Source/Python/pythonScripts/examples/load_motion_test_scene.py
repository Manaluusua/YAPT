"""
Objects that move in different ways, to look at with Realtime.DebugView Motion and Reprojection: a sphere that turns on the
spot, a cube on a circle that gets faster and slower, and a mirrored and stretched head that turns around a tilted axis.
Behind them are tubes that bend with pose slots. From left to right: one that stands on its place with a ball on top, a
mirrored one that moves and shows the same slot, one that switches between two slots and the undeformed mesh while it moves in
two of three frames, and one that gets a new pose only in every fourth frame.
The floor and the wall stand still.
Everything is placed and posed by the number of the frame, so the motion per frame does not depend on the frame rate.
SPEED = 0 stops the objects. Tests/Motion/motion_test.py uses this scene.
"""

import math

import numpy as np

from py_yapt import Material, Light, vec2, vec3, vec4
from yapt import bending_tube
from yapt.random_shapes import PLANKS_ALBEDO, Q_IDENTITY, q_axis_angle

SPEED = 1
CIRCLE_RADIUS = 2.0
TUBE_ROW = -2.4
#coarse, the Reprojection view can't compare tiny triangles
TUBE_RINGS, TUBE_SEGMENTS, BALL_SEGMENTS = 14, 10, 12
#what the switching tube shows, None is the undeformed mesh. Every switch between two of them is in here
SWITCHING_ORDER = ["fast", "other", "fast", None, None, "other", "other", None]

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


def place_tube(frame):
    return [-2.6, 0.01, TUBE_ROW], Q_IDENTITY, [0.8] * 3


def place_twin(frame):
    return [-0.8 + 0.4 * math.sin(0.11 * frame), 0.01, TUBE_ROW], q_axis_angle([0, 1, 0], 4.0 * frame), [-0.8, 0.8, 0.8]


def place_switching(frame):
    moves = frame - frame // 3
    return [1.2 + 0.5 * math.sin(0.2 * moves), 0.01, TUBE_ROW], q_axis_angle([0, 1, 0], 3.0 * moves), [0.8] * 3


def place_stepping(frame):
    return [3.1, 0.01, TUBE_ROW], Q_IDENTITY, [0.8] * 3


#each returns the angle and the direction of bending_tube.bend in a frame
def pose_fast(frame):
    return 1.7 * math.sin(0.12 * frame), 0.05 * frame


def pose_other(frame):
    return 1.5 * math.cos(0.1 * frame), 1.5


def pose_slow(frame):
    return 1.6 * math.sin(0.06 * (frame - frame % 4)), 0.4


class MotionScene:
    def __init__(self):
        self.origin = np.zeros(3)
        self.frame = 0
        self.still = {"floor": place_floor, "wall": place_wall}
        self.moving = {"sphere": place_sphere, "cube": place_cube, "head": place_head, "tube": place_tube, "ball": place_tube,
                       "twin": place_twin, "switching": place_switching, "stepping": place_stepping}
        self.poses = {"fast": pose_fast, "other": pose_other, "slow": pose_slow}
        self.shown_slots = {"tube": lambda frame: "fast", "ball": lambda frame: "fast", "twin": lambda frame: "fast",
                            "switching": lambda frame: SWITCHING_ORDER[frame % len(SWITCHING_ORDER)], "stepping": lambda frame: "slow"}
        self.objects = {}
        self.geometries = []
        self.slots = {}
        self._shown_poses = {}

    def is_moving(self, name, frame):
        """Whether anything about a moving object is different from the frame before."""
        def get_state(at):
            slot = self.shown_slots[name](at) if name in self.shown_slots else None
            return self.moving[name](at), slot, slot and self.poses[slot](at)
        return get_state(frame) != get_state(frame - 1)

    def set_poses(self, frame):
        """Only the poses, all objects stay where they are and show the same slots."""
        for name, get_pose in self.poses.items():
            pose = get_pose(frame)
            if self._shown_poses.get(name) != pose:
                matrices = bending_tube.bend(*pose)
                self.slots[name].setPose(matrices, *bending_tube.get_posed_bounds(self.geometries, matrices))
                self._shown_poses[name] = pose

    def place(self, frame, hidden=()):
        self.frame = frame
        self.set_poses(frame)
        for name, get_slot in self.shown_slots.items():
            self.objects[name].setPoseSlot(self.slots.get(get_slot(frame)))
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
motion_scene.geometries = [bending_tube.create_ball(BALL_SEGMENTS), bending_tube.create_tube(TUBE_RINGS, TUBE_SEGMENTS)]
ball_mesh, tube_mesh = [bending_tube.create_mesh(renderer, f"motion_skinned_{i}", geometry, True) for i, geometry in enumerate(motion_scene.geometries)]
motion_scene.slots = {name: renderer.createPoseSlot([ball_mesh, tube_mesh], bending_tube.JOINT_COUNT) for name in motion_scene.poses}
motion_scene.objects = {
    "floor": create_object("motion_floor", plane, gray),
    "wall": create_object("motion_wall", plane, gray),
    "sphere": create_object("motion_sphere", load_mesh("models/Sphere.glb"), planks),
    "cube": create_object("motion_cube", create_cube_mesh(), planks),
    "head": create_object("motion_head", load_mesh("models/suzanne.glb"), orange),
    "ball": create_object("motion_ball", ball_mesh, orange),
    **{name: create_object(f"motion_{name}", tube_mesh, planks) for name in ("tube", "twin", "switching", "stepping")},
}
motion_scene.place(0)
yapt_instance.add_tick_listener(motion_scene.tick)

env_map = resources.load_texture_2D("textures/envmaps/photo_studio_loft_hall_4k.exr", "R16G16B16A16_SFLOAT")
if env_map is not None:
    renderer.getRendererVariable("World.Skycube").setTexture(env_map)
renderer.getRendererVariable("World.EnvIntensityScale").setFromFloatArray([0.3])

scene.get_main_camera().getTransform().lookAt(vec3([0.0, 3.2, 8.0]), vec3([0.3, 1.1, 0.0]), vec3([0.0, 1.0, 0.0]))
