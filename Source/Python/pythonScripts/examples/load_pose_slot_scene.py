"""
A tube with a ball on top that bends all the time, driven from Python through a pose slot (yapt/bending_tube.py).
From left to right: two copies that show the same slot, so they always have the same pose, and a static copy that keeps
the pose the slot started with. Realtime.DebugView PoseSlots shows which objects have a slot.
SPEED = 0 holds the pose, then the path tracer accumulates.
"""

import math

from py_yapt import Material, Light, vec3
from yapt import bending_tube

SPACING = 3.0
MAX_ANGLE = 2.2
SPEED = 1.0

renderer = yapt_instance.get_renderer()
resources = yapt_instance.get_resources()
scene = yapt_instance.get_scene()


def create_material(name, albedo, roughness):
    material = renderer.createMaterial(name)
    material.setFromMaterialPreset(Material.MaterialPreset.PLASTIC)
    material.setAlbedo(vec3(albedo))
    material.setRoughness(roughness)
    return material


def create_ground():
    ground = scene.create_render_object("pose_slot_ground")
    ground.setMesh(resources.load_meshes_from_path("models/plane.glb")[0][0][0])
    ground.setMaterial(create_material("pose_slot_ground_mat", [0.5, 0.5, 0.5], 0.7), 0)
    ground.getTransform().setScale(vec3(100.0))


def create_light():
    light = scene.create_light("pose_slot_sun", Light.LightType.DIRECTIONAL)
    light.getTransform().lookAt(vec3([4.0, 10.0, 8.0]), vec3([0.0, 0.0, 0.0]), vec3([0.0, 1.0, 0.0]))
    light.setColor(vec3([1.0, 0.95, 0.9]))
    light.setIntensity(3.0)


def create_copy(name, meshes, slot, x):
    for part, mesh in enumerate(meshes):
        obj = scene.create_render_object(f"{name}_{part}")
        obj.setMesh(mesh)
        obj.setPoseSlot(slot)
        for submesh in range(mesh.getSubmeshCount()):
            obj.setMaterial(materials[(part + submesh) % len(materials)], submesh)
        obj.getTransform().setTranslation(vec3([x, 0.01, 0.0]))


class Bending:
    def __init__(self, slot, geometries):
        self._slot = slot
        self._geometries = geometries
        self._time = 0.7
        self.tick(0.0)

    def get_matrices(self):
        return bending_tube.bend(MAX_ANGLE * math.sin(self._time), 0.4 * self._time)

    def tick(self, dt):
        self._time += dt * SPEED
        if dt == 0.0 or SPEED != 0.0:
            matrices = self.get_matrices()
            self._slot.setPose(matrices, *bending_tube.get_posed_bounds(self._geometries, matrices))


create_ground()
create_light()
materials = [create_material("pose_slot_tube_mat", [0.15, 0.3, 0.6], 0.4), create_material("pose_slot_ball_mat", [0.8, 0.35, 0.1], 0.3)]

geometries = [bending_tube.create_tube(), bending_tube.create_ball()]
skinned_meshes = [bending_tube.create_mesh(renderer, f"pose_slot_mesh_{i}", geometry, True) for i, geometry in enumerate(geometries)]
slot = renderer.createPoseSlot(skinned_meshes, bending_tube.JOINT_COUNT)
bending = Bending(slot, geometries)
static_meshes = [bending_tube.create_mesh(renderer, f"pose_slot_static_mesh_{i}", bending_tube.skin(geometry, bending.get_matrices()), False)
                 for i, geometry in enumerate(geometries)]

create_copy("pose_slot_left", skinned_meshes, slot, -SPACING)
create_copy("pose_slot_middle", skinned_meshes, slot, 0.0)
create_copy("pose_slot_static", static_meshes, None, SPACING)
yapt_instance.add_tick_listener(bending.tick)

env_map = resources.load_texture_2D("textures/envmaps/photo_studio_loft_hall_4k.exr", "R16G16B16A16_SFLOAT")
if env_map is not None:
    renderer.getRendererVariable("World.Skycube").setTexture(env_map)
renderer.getRendererVariable("World.EnvIntensityScale").setFromFloatArray([0.3])

scene.get_main_camera().getTransform().lookAt(vec3([0.0, 3.5, 9.0]), vec3([0.0, 1.6, 0.0]), vec3([0.0, 1.0, 0.0]))
