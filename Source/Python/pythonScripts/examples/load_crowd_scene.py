"""
A crowd that walks and runs on the spot. All characters are in one skinning group, so the ones with the same clip share poses.
The files are written by Tests/Animation/generate_test_assets.py.
The debug view "PoseSlots" (Realtime.DebugView) shows one color per pose: with the group the colors repeat, with USE_GROUP = False
every character has its own. _DEBUG.Animation.DisableSharing also gives every character its own pose, without changing the image.
Poses that were not skinned in the last frame are darker in this view, which happens with an update rate or with
Animation.MaxSkinnedVerticesPerFrame. _DEBUG.Animation.LogStats logs the numbers of characters and poses, and the time.
"""

import random
import sys

from py_yapt import Light, Material, vec3
from yapt.settings import PROJECT_ROOT

if str(PROJECT_ROOT / "Tests" / "Animation") not in sys.path:
    sys.path.insert(0, str(PROJECT_ROOT / "Tests" / "Animation"))
from generate_test_assets import RUN_DURATION, WALK_DURATION, get_asset

CHARACTER_COUNT = 200
COLUMNS = 20
SPACING = 1.3

USE_GROUP = True
#for the walking and the running ones each
MAX_UNIQUE_POSES = 32
SPEED_TOLERANCE = 0.1
#poses per second, 0: every frame. MIN_UPDATE_RATE is the one of characters that can't be seen, 0: the size on screen makes no difference
UPDATE_RATE = 0.0
MIN_UPDATE_RATE = 0.0
FULL_RATE_SCREEN_SIZE = 0.25
#characters whose speeds are further apart than the tolerance don't share
SPEED_VARIATION = 0.04

renderer = yapt_instance.get_renderer()
resources = yapt_instance.get_resources()
scene = yapt_instance.get_scene()


def create_ground():
    material = renderer.createMaterial("crowd_ground_mat")
    material.setFromMaterialPreset(Material.MaterialPreset.PLASTIC)
    material.setAlbedo(vec3([0.5, 0.5, 0.5]))
    material.setRoughness(0.7)
    ground = scene.create_render_object("crowd_ground")
    ground.setMesh(resources.load_meshes_from_path("models/plane.glb")[0][0][0])
    ground.setMaterial(material, 0)
    ground.getTransform().setScale(vec3(100.0))


def create_light():
    light = scene.create_light("crowd_sun", Light.LightType.DIRECTIONAL)
    light.getTransform().lookAt(vec3([4.0, 10.0, 8.0]), vec3([0.0, 0.0, 0.0]), vec3([0.0, 1.0, 0.0]))
    light.setColor(vec3([1.0, 0.95, 0.9]))
    light.setIntensity(3.0)


def create_characters():
    asset = resources.load_character(get_asset("humanoid.glb"))
    walk = resources.load_animations(get_asset("humanoid_walk.glb"))["walk"]
    run = resources.load_animations(get_asset("humanoid_moves.glb"))["run"]
    group = scene.create_skinning_group(max_unique_poses=MAX_UNIQUE_POSES, update_rate=UPDATE_RATE, min_update_rate=MIN_UPDATE_RATE,
                                        full_rate_screen_size=FULL_RATE_SCREEN_SIZE, speed_tolerance=SPEED_TOLERANCE) if USE_GROUP else None

    rng = random.Random(1)
    for i in range(CHARACTER_COUNT):
        row, column = divmod(i, COLUMNS)
        character = scene.create_character(f"crowd_{i}", asset)
        x, z = [offset + rng.uniform(-0.2, 0.2) for offset in ((column - 0.5 * (COLUMNS - 1)) * SPACING, -row * SPACING)]
        character.getTransform().setTranslation(vec3([x, 0.0, z]))
        character.setSkinningGroup(group)
        clip, duration = (run, RUN_DURATION) if rng.random() < 0.4 else (walk, WALK_DURATION)
        character.play(clip, speed=1.0 + rng.uniform(-SPEED_VARIATION, SPEED_VARIATION), startTime=rng.uniform(0.0, duration))


create_ground()
create_light()
create_characters()

env_map = resources.load_texture_2D("textures/envmaps/photo_studio_loft_hall_4k.exr", "R16G16B16A16_SFLOAT")
if env_map is not None:
    renderer.getRendererVariable("World.Skycube").setTexture(env_map)
renderer.getRendererVariable("World.EnvIntensityScale").setFromFloatArray([0.3])

scene.get_main_camera().getTransform().lookAt(vec3([0.0, 7.0, 9.0]), vec3([0.0, 0.5, -4.0]), vec3([0.0, 1.0, 0.0]))
