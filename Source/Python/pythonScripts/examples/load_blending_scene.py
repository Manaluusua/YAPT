"""
Mixes and layers next to the clips they are made of. The files are written by Tests/Animation/generate_test_assets.py.
Front row: walk, a mix of walk and run, run. The feet of the mix stay in step with its own loop.
Back row: wave, walk with the wave on the right arm (and a bit of it on the rest of the upper body), walk with breathing
added to it, breathe.
"Stop animations" (Ctrl+P) in the Options menu holds the poses, then the path tracer accumulates.
"""

import sys

from py_yapt import LayerMode, Light, Material, vec3
from yapt.settings import PROJECT_ROOT

if str(PROJECT_ROOT / "Tests" / "Animation") not in sys.path:
    sys.path.insert(0, str(PROJECT_ROOT / "Tests" / "Animation"))
from generate_test_assets import get_asset

SPACING = 1.8
BACK_ROW = -2.0

renderer = yapt_instance.get_renderer()
resources = yapt_instance.get_resources()
scene = yapt_instance.get_scene()


def create_ground():
    material = renderer.createMaterial("blending_ground_mat")
    material.setFromMaterialPreset(Material.MaterialPreset.PLASTIC)
    material.setAlbedo(vec3([0.5, 0.5, 0.5]))
    material.setRoughness(0.7)
    ground = scene.create_render_object("blending_ground")
    ground.setMesh(resources.load_meshes_from_path("models/plane.glb")[0][0][0])
    ground.setMaterial(material, 0)
    ground.getTransform().setScale(vec3(100.0))


def create_light():
    light = scene.create_light("blending_sun", Light.LightType.DIRECTIONAL)
    light.getTransform().lookAt(vec3([4.0, 10.0, 8.0]), vec3([0.0, 0.0, 0.0]), vec3([0.0, 1.0, 0.0]))
    light.setColor(vec3([1.0, 0.95, 0.9]))
    light.setIntensity(3.0)


def create_characters():
    asset = resources.load_character(get_asset("humanoid.glb"))
    clips = {**resources.load_animations(get_asset("humanoid_walk.glb")), **resources.load_animations(get_asset("humanoid_moves.glb"))}

    def create(name, x, z):
        character = scene.create_character(name, asset)
        character.getTransform().setTranslation(vec3([x * SPACING, 0.0, z]))
        return character

    create("walk", -1.0, 0.0).play(clips["walk"])
    create("walk_and_run", 0.0, 0.0).playMix([clips["walk"], clips["run"]], weights=[0.5, 0.5])
    create("run", 1.0, 0.0).play(clips["run"])

    create("wave", -1.5, BACK_ROW).play(clips["wave"])

    waving = create("walk_and_wave", -0.5, BACK_ROW)
    waving.play(clips["walk"])
    arm = scene.create_bone_mask(asset, ["mixamorig:Spine1", "mixamorig:RightArm"], weights=[0.3, 1.0])
    waving.play(clips["wave"], layer=waving.addLayer(mask=arm))

    breathing = create("walk_and_breathe", 0.5, BACK_ROW)
    breathing.play(clips["walk"])
    breathing.play(clips["breathe"], layer=breathing.addLayer(LayerMode.ADDITIVE))

    create("breathe", 1.5, BACK_ROW).play(clips["breathe"])


create_ground()
create_light()
create_characters()

env_map = resources.load_texture_2D("textures/envmaps/photo_studio_loft_hall_4k.exr", "R16G16B16A16_SFLOAT")
if env_map is not None:
    renderer.getRendererVariable("World.Skycube").setTexture(env_map)
renderer.getRendererVariable("World.EnvIntensityScale").setFromFloatArray([0.3])

scene.get_main_camera().getTransform().lookAt(vec3([0.0, 2.9, 3.6]), vec3([0.0, 0.8, -0.7]), vec3([0.0, 1.0, 0.0]))
