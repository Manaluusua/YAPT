"""
Clips on characters that they are not made for. The files are written by Tests/Animation/generate_test_assets.py.
In each row the left figure is the one that the clips are made for. The others have other names of bones, rest poses and
proportions, the right one has long legs and short arms. The first time a pair plays, the console shows which bones match.
Front row: walk, which moves the figures further the longer their legs are. Each loop starts at the same place again.
Middle row: crouch, the feet stay on the ground. Back row: wave.
"Stop animations" (Ctrl+P) in the Options menu holds the poses, then the path tracer accumulates.
"""

import math
import sys

from py_yapt import Light, Material, vec3, vec4
from yapt.settings import PROJECT_ROOT

if str(PROJECT_ROOT / "Tests" / "Animation") not in sys.path:
    sys.path.insert(0, str(PROJECT_ROOT / "Tests" / "Animation"))
from generate_test_assets import get_asset

SPACING = 1.6
ROWS = [("walk_forward", 0.0), ("crouch", -2.0), ("wave", -4.0)]

renderer = yapt_instance.get_renderer()
resources = yapt_instance.get_resources()
scene = yapt_instance.get_scene()


def create_ground():
    material = renderer.createMaterial("retargeting_ground_mat")
    material.setFromMaterialPreset(Material.MaterialPreset.PLASTIC)
    material.setAlbedo(vec3([0.5, 0.5, 0.5]))
    material.setRoughness(0.7)
    ground = scene.create_render_object("retargeting_ground")
    ground.setMesh(resources.load_meshes_from_path("models/plane.glb")[0][0][0])
    ground.setMaterial(material, 0)
    ground.getTransform().setScale(vec3(100.0))


def create_light():
    light = scene.create_light("retargeting_sun", Light.LightType.DIRECTIONAL)
    light.getTransform().lookAt(vec3([4.0, 10.0, 8.0]), vec3([0.0, 0.0, 0.0]), vec3([0.0, 1.0, 0.0]))
    light.setColor(vec3([1.0, 0.95, 0.9]))
    light.setIntensity(3.0)


def create_characters():
    clips = resources.load_animations(get_asset("humanoid_clips.glb"))
    for index, name in enumerate(("humanoid_source", "humanoid", "humanoid_tall")):
        asset = resources.load_character(get_asset(f"{name}.glb"))
        for clip, z in ROWS:
            character = scene.create_character(f"{name}_{clip}", asset)
            character.getTransform().setTranslation(vec3([(index - 1) * SPACING, 0.0, z]))
            if name == "humanoid_source":
                #its file looks along x
                character.getTransform().setOrientation(vec4([0.0, -math.sqrt(0.5), 0.0, math.sqrt(0.5)]))
            character.play(clips[clip])


create_ground()
create_light()
create_characters()

env_map = resources.load_texture_2D("textures/envmaps/photo_studio_loft_hall_4k.exr", "R16G16B16A16_SFLOAT")
if env_map is not None:
    renderer.getRendererVariable("World.Skycube").setTexture(env_map)
renderer.getRendererVariable("World.EnvIntensityScale").setFromFloatArray([0.3])

scene.get_main_camera().getTransform().lookAt(vec3([2.6, 2.9, 4.6]), vec3([0.0, 0.8, -1.2]), vec3([0.0, 1.0, 0.0]))
