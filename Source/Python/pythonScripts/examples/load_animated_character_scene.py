"""
Figures made of boxes that walk, with the clip from another file than the character. The files are written by
Tests/Animation/generate_test_assets.py. The front row shares one pose, the back row has other start times and speeds.
Behind them one walks in a circle, moved by the root motion of its clip.
"Stop animations" (Ctrl+P) in the Options menu holds the poses, then the path tracer accumulates.
"""

import sys

from py_yapt import Material, Light, RootMotionMode, vec3
from yapt.settings import PROJECT_ROOT

if str(PROJECT_ROOT / "Tests" / "Animation") not in sys.path:
    sys.path.insert(0, str(PROJECT_ROOT / "Tests" / "Animation"))
from generate_test_assets import CURVE_ANGLE, CURVE_LENGTH, get_asset

COLUMNS = 5
SPACING = 1.6
CIRCLE_RADIUS = CURVE_LENGTH / CURVE_ANGLE

renderer = yapt_instance.get_renderer()
resources = yapt_instance.get_resources()
scene = yapt_instance.get_scene()


def create_ground():
    material = renderer.createMaterial("character_ground_mat")
    material.setFromMaterialPreset(Material.MaterialPreset.PLASTIC)
    material.setAlbedo(vec3([0.5, 0.5, 0.5]))
    material.setRoughness(0.7)
    ground = scene.create_render_object("character_ground")
    ground.setMesh(resources.load_meshes_from_path("models/plane.glb")[0][0][0])
    ground.setMaterial(material, 0)
    ground.getTransform().setScale(vec3(100.0))


def create_light():
    light = scene.create_light("character_sun", Light.LightType.DIRECTIONAL)
    light.getTransform().lookAt(vec3([4.0, 10.0, 8.0]), vec3([0.0, 0.0, 0.0]), vec3([0.0, 1.0, 0.0]))
    light.setColor(vec3([1.0, 0.95, 0.9]))
    light.setIntensity(3.0)


def create_characters():
    asset = resources.load_character(get_asset("humanoid.glb"))
    clips = resources.load_animations(get_asset("humanoid_walk.glb"))
    walk = clips["walk"]
    for row in range(2):
        for column in range(COLUMNS):
            character = scene.create_character(f"walker_{row}_{column}", asset)
            character.getTransform().setTranslation(vec3([(column - 0.5 * (COLUMNS - 1)) * SPACING, 0.0, -2.0 * row]))
            if row == 0:
                character.play(walk)
            else:
                character.play(walk, speed=0.6 + 0.3 * column, startTime=0.2 * column)

    character = scene.create_character("circle_walker", asset)
    character.getTransform().setTranslation(vec3([-CIRCLE_RADIUS, 0.0, -5.0]))
    character.setRootMotion(RootMotionMode.EXTRACT, turning=True)
    character.play(clips["walk_curve"])


create_ground()
create_light()
create_characters()

env_map = resources.load_texture_2D("textures/envmaps/photo_studio_loft_hall_4k.exr", "R16G16B16A16_SFLOAT")
if env_map is not None:
    renderer.getRendererVariable("World.Skycube").setTexture(env_map)
renderer.getRendererVariable("World.EnvIntensityScale").setFromFloatArray([0.3])

scene.get_main_camera().getTransform().lookAt(vec3([0.0, 2.6, 6.0]), vec3([0.0, 0.9, -0.5]), vec3([0.0, 1.0, 0.0]))
