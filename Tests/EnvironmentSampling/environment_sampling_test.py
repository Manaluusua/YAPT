"""Checks how the path tracers sample the environment map. BPT never samples it directly, so it is the reference for the other two.

  - agree: BPT, BPT_WITH_NEE and BDPT show the same image below every kind of sky: an environment map, a longlat map and a cube map with a small
    bright spot, and the sky without a texture
  - lights: the same with point, spot, directional and emissive lights next to the environment, and with lights and a black environment
  - smooth: BPT_WITH_NEE also agrees with BPT on perfectly smooth glass, metal and plastic, where only some of the rays can use explicit samples
  - sun: a spot as large as the sun looks like a directional light with the same irradiance
  - change: new contents of the texture and another texture give the image of a fresh start, with as little noise
  - noise: how far every pipeline is off after a few frames

    python Tests/EnvironmentSampling/environment_sampling_test.py --bin-dir Build/SmokeTest/All/Bin/Release --backend Vulkan
"""

import gc
import math
import sys
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "Animation"))

from image_checks import ImageChecks, parse_args

CASES = ("agree", "lights", "smooth", "sun", "change", "noise")
REFERENCE = "BPT"
PIPELINES = ("BPT_WITH_NEE", "BDPT")
WINDOW_SIZE = (480, 320)
EXPOSURE = 1.0
#a covered window only renders about 30 per second with DirectX 12, and captures time out after 20 seconds
FRAMES = 256
FEW_FRAMES = 16

BLOCK_SIZE = 32
MAX_MEAN_DIFFERENCE = 0.01
MAX_BLOCK_DIFFERENCE = 0.03
#blocks with more pixels at the limit of FinalColor are left out
MAX_CLIPPED_IN_BLOCK = 0.02
MAX_LEFT_OUT = 0.15

#not on an axis, and different in every octant
SPOT_DIRECTION = (0.45, 0.75, 0.35)
OTHER_SPOT_DIRECTION = (-0.6, 0.6, 0.3)
SPOT_IRRADIANCE = 3.0
SPOT_DEGREES = 10.0
SUN_DEGREES = 0.53
SKY_RADIANCE = 0.05
LONGLAT_SIZE = (2048, 1024)
CUBE_SIZE = 512

#of the average brightness after FEW_FRAMES: the limit, and what it was before there was an importance map
NOISE_LIMITS = {("studio", "BPT_WITH_NEE"): (0.4, 1.444), ("studio", "BDPT"): (0.4, 1.213), ("spot", "BPT_WITH_NEE"): (0.25, 1.596), ("spot", "BDPT"): (0.25, 1.727)}
DEFAULT_REGULARIZE_AFTER_VERTICES = 8
#a light so large and dim that its reflections are below the limit of FinalColor
SMOOTH_SPOT_DEGREES = 60.0
SMOOTH_EXPOSURE = 0.2
#its reflections are small, so they only show in the block that differs the most
MAX_WORST_BLOCK_DIFFERENCE = 0.1
MAX_CHANGE_ERROR_RATIO = 1.1


def to_linear(image):
    values = image.astype(np.float64) / 255.0
    return np.where(values <= 0.04045, values / 12.92, ((values + 0.055) / 1.055) ** 2.4)


def normalize(v):
    return np.asarray(v, dtype=np.float64) / np.linalg.norm(v)


def to_blocks(image):
    height, width = (size // BLOCK_SIZE for size in image.shape[:2])
    return image[:height * BLOCK_SIZE, :width * BLOCK_SIZE].reshape(height, BLOCK_SIZE, width, BLOCK_SIZE, -1)


def get_longlat_directions(width, height):
    """The directions of the texels and their solid angles, see getSkyBoxColor."""
    theta = ((np.arange(width) + 0.5) / width - 0.5) * 2.0 * np.pi
    phi = (np.arange(height) + 0.5) / height * np.pi
    sin_phi = np.sin(phi)[:, None]
    directions = np.stack([sin_phi * np.cos(theta), np.repeat(np.cos(phi)[:, None], width, axis=1), sin_phi * np.sin(theta)], axis=-1)
    solid_angles = np.repeat(np.sin(phi)[:, None] * (2.0 * np.pi / width) * (np.pi / height), width, axis=1)
    return [directions], [solid_angles]


def get_cube_directions(size):
    s, t = np.meshgrid((np.arange(size) + 0.5) / size * 2.0 - 1.0, (np.arange(size) + 0.5) / size * 2.0 - 1.0)
    one = np.ones_like(s)
    faces = [(one, -t, -s), (-one, -t, s), (s, one, t), (s, -one, -t), (s, -t, one), (-s, -t, -one)]
    length = np.sqrt(1.0 + s * s + t * t)
    return [np.stack(face, axis=-1) / length[..., None] for face in faces], [(2.0 / size) ** 2 / length ** 3] * 6


def make_spot_sky(directions, solid_angles, spot_direction, degrees, sky_radiance):
    """RGBA16 images with an even sky and a bright spot that brings SPOT_IRRADIANCE to a surface that faces it."""
    spot_direction = normalize(spot_direction)
    masks = [(d * spot_direction).sum(axis=-1) > math.cos(math.radians(degrees / 2.0)) for d in directions]
    solid_angle = sum(a[mask].sum() for a, mask in zip(solid_angles, masks))
    radiance = SPOT_IRRADIANCE / solid_angle
    assert radiance < 65000.0
    images = []
    for mask in masks:
        image = np.empty(mask.shape + (4,), dtype=np.float16)
        image[...] = (sky_radiance, sky_radiance, 1.5 * sky_radiance, 1.0)
        image[mask] = (radiance, radiance, radiance, 1.0)
        images.append(image)
    return images


def main():
    output_dir, cases = parse_args(__doc__, CASES)
    from yapt_harness import TestHarness
    from py_yapt import Light, Material, ResourceDimension, ResourceFormat, ResourceUsageBits, vec3
    harness = TestHarness(output_dir, *WINDOW_SIZE)
    checks = ImageChecks(harness)
    renderer, resources = harness.renderer, harness._app.get_resources()
    state = {}

    def clear_scene():
        state.clear()
        scene = harness._app.get_scene()
        for obj in list(scene.get_all_objects_list()):
            scene.destroy_object(obj)
        obj = None
        gc.collect()

    def set_defaults():
        harness._app._timer.setInterval(0)
        harness.set_output(denoise=False, tonemap=False, exposure=EXPOSURE)
        harness.set_float("Firefly.FireflyClampScale", 0.0)
        #it makes surfaces rougher depending on the path up to them, so paths from the light and from the camera would see other materials. 0: always rougher
        harness.set_int("Firefly.RegularizeAfterVertices", 0)
        harness.set_int("_DEBUG.Accumulation.MaxFrames", FRAMES)

    def create_material(name, preset="PLASTIC", albedo=(0.7, 0.7, 0.7), roughness=1.0, specular=0.0):
        material = renderer.createMaterial(name)
        material.setFromMaterialPreset(getattr(Material.MaterialPreset, preset))
        if preset == "PLASTIC":
            material.setAlbedo(vec3(list(albedo)))
            material.setSpecularAmount(specular)
        material.setRoughness(roughness)
        return material

    def add_object(name, path, material, position, scale):
        obj = harness._app.get_scene().create_render_object(name)
        obj.setMesh(resources.load_meshes_from_path(path)[0][0][0])
        obj.setMaterial(material, 0)
        obj.getTransform().setTranslation(vec3([float(v) for v in position]))
        obj.getTransform().setScale(vec3(float(scale)))
        return obj

    def load_scene(only_rough=False, roughness=0.5):
        clear_scene()
        diffuse = create_material("env_test_diffuse")
        add_object("env_test_floor", "models/plane.glb", diffuse, (0, 0, 0), 20)
        materials = [diffuse, create_material("env_test_plastic", albedo=(0.2, 0.4, 0.8), roughness=roughness, specular=1.0), create_material("env_test_copper", "METAL_COPPER", roughness=roughness)]
        if not only_rough:
            subsurface = create_material("env_test_subsurface", albedo=(0.8, 0.35, 0.25), roughness=0.4, specular=1.0)
            subsurface.setSubsurfaceAmount(1.0)
            subsurface.setSubsurfaceRadius(vec3([1.0, 0.2, 0.1]))
            subsurface.setSubsurfaceRadiusScale(0.2)
            materials += [create_material("env_test_glass", "GLASS", roughness=0.0), subsurface]
        for i, material in enumerate(materials):
            add_object(f"env_test_sphere_{i}", "models/Sphere.glb", material, (2.3 * (i - 0.5 * (len(materials) - 1)), 1, 0), 1)
        harness._app.get_scene().get_main_camera().getTransform().lookAt(vec3([0.0, 6.0, 8.0]), vec3([0.0, 0.3, 0.0]), vec3([0.0, 1.0, 0.0]))
        harness.wait_for_meshlet_builds()

    def upload_sky(texture, images):
        for layer, image in enumerate(images):
            texture.upload(0, layer, 1, 1, image.shape[1] * 8, image.ctypes.data, 0)

    def create_sky(images):
        is_cube = len(images) == 6
        height, width = images[0].shape[:2]
        texture = renderer.createTexture("env_test_sky", ResourceDimension.TEXTURE_CUBEMAP if is_cube else ResourceDimension.TEXTURE_2D, ResourceFormat.RGBA16_SFLOAT,
                                         ResourceUsageBits.COPY_DESTINATION | ResourceUsageBits.SAMPLED_TEXTURE, width, height, 1, len(images))
        upload_sky(texture, images)
        return texture

    def set_sky(texture, intensity=1.0):
        state["sky"] = texture
        renderer.getRendererVariable("World.Skycube").setTexture(texture)
        harness.set_float("World.EnvIntensityScale", intensity)

    def make_longlat(direction=SPOT_DIRECTION, degrees=SPOT_DEGREES, sky_radiance=SKY_RADIANCE):
        return make_spot_sky(*get_longlat_directions(*LONGLAT_SIZE), direction, degrees, sky_radiance)

    def load_sky(name):
        if name == "studio":
            set_sky(resources.load_texture_2D("textures/envmaps/photo_studio_loft_hall_4k.exr", "R16G16B16A16_SFLOAT"))
        elif name == "spot":
            set_sky(create_sky(make_longlat()))
        elif name == "cube":
            set_sky(create_sky(make_spot_sky(*get_cube_directions(CUBE_SIZE), SPOT_DIRECTION, SPOT_DEGREES, SKY_RADIANCE)))
        elif name == "no_texture":
            #only before the first one is set, a texture can't be removed again
            harness.set_float("World.EnvIntensityScale", 1.0)
        elif name == "black":
            set_sky(create_sky(make_longlat()), 0.0)

    def capture(name, pipeline):
        checks.capture_held(name, pipeline)
        return to_linear(checks.get_capture(name, pipeline))

    def compare(name, image, expected, text, max_worst_block=None):
        """Averages of blocks, without those that are at the limit of FinalColor."""
        clipped = np.maximum(*((to_blocks(i) >= 1.0).any(axis=4).mean(axis=(1, 3)) for i in (image, expected)))
        used = clipped <= MAX_CLIPPED_IN_BLOCK
        a, b = (to_blocks(i).mean(axis=(1, 3))[used] for i in (image, expected))
        mean, difference = a.mean() / b.mean() - 1.0, np.abs(a - b).mean() / b.mean()
        worst = np.abs(a.mean(axis=1) / b.mean(axis=1) - 1.0).max()
        checks.check(abs(mean) < MAX_MEAN_DIFFERENCE and difference < MAX_BLOCK_DIFFERENCE and 1.0 - used.mean() < MAX_LEFT_OUT and (max_worst_block is None or worst < max_worst_block),
                     f"{name:22s} {text}: {b.mean():.4f} / {a.mean():.4f}, {100 * mean:+.2f} %, blocks {100 * difference:.2f} %, the worst {100 * worst:.0f} %, {100 * (1.0 - used.mean()):.0f} % left out", f"{name}, {text}")

    def get_error(image, expected):
        """Of pixels that are not at the limit of FinalColor in the expected image."""
        used = (expected < 0.9).all(axis=2)
        return math.sqrt(((image - expected)[used] ** 2).mean()) / expected[used].mean()

    def compare_pipelines(name):
        expected = capture(name, REFERENCE)
        for pipeline in PIPELINES:
            compare(name, capture(name, pipeline), expected, f"{pipeline} like {REFERENCE}")

    def check_agree(sky):
        def action():
            load_scene()
            load_sky(sky)
            compare_pipelines(f"agree_{sky}")
        return action

    def add_light(name, light_type, position, target, intensity):
        light = harness._app.get_scene().create_light(name, light_type)
        light.getTransform().lookAt(vec3(list(position)), vec3(list(target)), vec3([0.0, 1.0, 0.0]))
        light.setIntensity(intensity)
        return light

    def check_lights(sky):
        def action():
            load_scene()
            load_sky(sky)
            state["lights"] = [
                add_light("env_test_point", Light.LightType.POINT, (-4.0, 4.0, 3.0), (0.0, 0.0, 0.0), 10.0),
                add_light("env_test_spot", Light.LightType.SPOT, (4.0, 6.0, 4.0), (2.0, 0.0, 0.0), 30.0),
                add_light("env_test_directional", Light.LightType.DIRECTIONAL, (-3.0, 6.0, -2.0), (0.0, 0.0, 0.0), 0.7)]
            emitter = create_material("env_test_emitter")
            emitter.setEmission(vec3([8.0, 5.0, 3.0]))
            add_object("env_test_emitter", "models/Sphere.glb", emitter, (0.0, 4.0, -3.0), 0.4)
            harness.wait_for_meshlet_builds()
            compare_pipelines(f"lights_{sky}")
        return action

    def check_smooth():
        load_scene(roughness=0.0)
        set_sky(create_sky(make_longlat(degrees=SMOOTH_SPOT_DEGREES)))
        harness.set_output(denoise=False, tonemap=False, exposure=SMOOTH_EXPOSURE)
        #both make the same surfaces rougher, unlike BDPT
        harness.set_int("Firefly.RegularizeAfterVertices", DEFAULT_REGULARIZE_AFTER_VERTICES)
        expected = capture("smooth", REFERENCE)
        compare("smooth", capture("smooth", "BPT_WITH_NEE"), expected, f"BPT_WITH_NEE like {REFERENCE}", MAX_WORST_BLOCK_DIFFERENCE)
        set_defaults()

    def check_sun():
        load_scene(only_rough=True)
        set_sky(create_sky(make_longlat(degrees=SUN_DEGREES, sky_radiance=0.0)), 0.0)
        direction = 10.0 * normalize(SPOT_DIRECTION)
        sun = add_light("env_test_sun", Light.LightType.DIRECTIONAL, [float(v) for v in direction], (0.0, 0.0, 0.0), SPOT_IRRADIANCE)
        expected = capture("sun_light", REFERENCE)
        sun.setIntensity(0.0)
        harness._app.get_scene().destroy_object(sun)
        sun = None
        harness.set_float("World.EnvIntensityScale", 1.0)
        for pipeline in PIPELINES:
            compare("sun", capture("sun", pipeline), expected, f"{pipeline} like a directional light")

    def check_change():
        before, after = make_longlat(), make_longlat(OTHER_SPOT_DIRECTION)
        for pipeline in PIPELINES:
            load_scene()
            set_sky(create_sky(after))
            harness.set_int("_DEBUG.Accumulation.MaxFrames", FRAMES)
            expected = capture("change_expected", pipeline)
            harness.set_int("_DEBUG.Accumulation.MaxFrames", FEW_FRAMES)
            harness.set_option("RenderPipeline", REFERENCE)
            harness.process_events(0.3)
            errors = {"fresh start": get_error(capture("change_fresh", pipeline), expected)}

            set_sky(create_sky(before))
            other = capture("change_before", pipeline)
            upload_sky(state["sky"], after)
            errors["new contents"] = get_error(capture("change_contents", pipeline), expected)
            set_sky(create_sky(before))
            capture("change_before", pipeline)
            set_sky(create_sky(after))
            errors["another texture"] = get_error(capture("change_texture", pipeline), expected)
            limit = errors["fresh start"] * MAX_CHANGE_ERROR_RATIO
            checks.check(max(errors.values()) <= limit and get_error(other, expected) > 1.5 * limit,
                         f"change, {pipeline}: " + ", ".join(f"{name} {error:.3f}" for name, error in errors.items()) + f", without the change {get_error(other, expected):.3f} off", f"change, {pipeline}")
        set_defaults()

    def check_noise(sky):
        def action():
            load_scene()
            load_sky(sky)
            harness.set_int("_DEBUG.Accumulation.MaxFrames", FRAMES)
            #BDPT has the least noise in all of these scenes
            expected = capture(f"noise_{sky}_expected", "BDPT")
            harness.set_int("_DEBUG.Accumulation.MaxFrames", FEW_FRAMES)
            for pipeline in (REFERENCE,) + PIPELINES:
                error = get_error(capture(f"noise_{sky}", pipeline), expected)
                limit = NOISE_LIMITS.get((sky, pipeline))
                checks.check(limit is None or error < limit[0], f"noise_{sky}, {pipeline}: {error:.3f} off after {FEW_FRAMES} frames" + (f" ({limit[1]:.3f} before)" if limit else ""), f"noise_{sky}, {pipeline}")
            set_defaults()
        return action

    steps = [(set_defaults, 0.5)]
    if "agree" in cases:
        steps += [(check_agree(sky), 0.2) for sky in ("no_texture", "studio", "spot", "cube")]
    if "lights" in cases:
        steps += [(check_lights(sky), 0.2) for sky in ("spot", "black")]
    if "smooth" in cases:
        steps.append((check_smooth, 0.2))
    if "sun" in cases:
        steps.append((check_sun, 0.2))
    if "change" in cases:
        steps.append((check_change, 0.2))
    if "noise" in cases:
        steps += [(check_noise(sky), 0.2) for sky in ("studio", "spot")]
    steps.append((clear_scene, 0.2))
    result = checks.run(steps)
    return result


if __name__ == "__main__":
    sys.exit(main())
