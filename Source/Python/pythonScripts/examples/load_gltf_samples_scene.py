"""
The animated glTF sample files in ASSET_PATH/Local/models/AnimTests, one copy per clip. Other glb files with a skinned
mesh show up too when they are put there. "Stop animations" (Ctrl+P) in the Options menu holds the poses.
"""

from pathlib import Path

from py_yapt import Material, Light, vec3
from yapt.settings import resolve_asset_path

SAMPLE_FOLDER = "Local/models/AnimTests"
SPACING = 2.2
SCALES = {"Fox": 0.02} #by file name, the others are in meters

renderer = yapt_instance.get_renderer()
resources = yapt_instance.get_resources()
scene = yapt_instance.get_scene()


def create_ground():
    material = renderer.createMaterial("samples_ground_mat")
    material.setFromMaterialPreset(Material.MaterialPreset.PLASTIC)
    material.setAlbedo(vec3([0.5, 0.5, 0.5]))
    material.setRoughness(0.7)
    ground = scene.create_render_object("samples_ground")
    ground.setMesh(resources.load_meshes_from_path("models/plane.glb")[0][0][0])
    ground.setMaterial(material, 0)
    ground.getTransform().setScale(vec3(100.0))


def create_light():
    light = scene.create_light("samples_sun", Light.LightType.DIRECTIONAL)
    light.getTransform().lookAt(vec3([4.0, 10.0, 8.0]), vec3([0.0, 0.0, 0.0]), vec3([0.0, 1.0, 0.0]))
    light.setColor(vec3([1.0, 0.95, 0.9]))
    light.setIntensity(3.0)


def create_characters():
    files = sorted(Path(resolve_asset_path(SAMPLE_FOLDER)).glob("*.glb"))
    if not files:
        print(f"no glb files in {resolve_asset_path(SAMPLE_FOLDER)}")
    copies = [(file.stem, resources.load_character(file), clip) for file in files for clip in resources.load_character(file).clips.values()]
    for i, (name, asset, clip) in enumerate(copies):
        character = scene.create_character(f"{name}_{clip.getName()}", asset)
        character.getTransform().setScale(vec3(SCALES.get(name, 1.0)))
        character.getTransform().setTranslation(vec3([(i - 0.5 * (len(copies) - 1)) * SPACING, 0.0, 0.0]))
        character.play(clip)


create_ground()
create_light()
create_characters()

env_map = resources.load_texture_2D("textures/envmaps/photo_studio_loft_hall_4k.exr", "R16G16B16A16_SFLOAT")
if env_map is not None:
    renderer.getRendererVariable("World.Skycube").setTexture(env_map)
renderer.getRendererVariable("World.EnvIntensityScale").setFromFloatArray([0.3])

scene.get_main_camera().getTransform().lookAt(vec3([0.0, 2.2, 6.0]), vec3([0.0, 0.8, 0.0]), vec3([0.0, 1.0, 0.0]))
