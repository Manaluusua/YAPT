"""Checks the reflections of the realtime pipeline.

  - off: switching Realtime.Reflections.ScreenTrace on changes the image, and switching it off again gives the same one as before, with and without
    global illumination
  - reflectance: how much light a sphere in an even white environment reflects, by roughness and viewing angle. Dielectrics are compared with
    BPT_WITH_NEE, metals with the integral of the realtime pipeline's own material, because the path tracer's metals get brighter in another way
    towards the rim. Only in the middle of the sphere both are the same. With global illumination the same share is taken from its light
  - mirror: what the rays through the screen find. With only a mirror and a polished floor the view ReflectionRays is compared with the result for
    every pixel calculated in numpy, which would also find a surface that reflects itself. So does a sphere that is alone in the sky. With objects in
    front of the mirror the image is compared with BPT_WITH_NEE wherever the view says that it comes from the screen and
    isn't a guess
  - glossy: a floor that reflects glowing tiles, by its roughness, compared with BPT_WITH_NEE. Every frame is noisy, so many are averaged. The rays of
    a pixel count by how well they fit to it, as they will in the average over time. Without the rays of the neighbours the result is nearly exact,
    and the other ones have to agree with it
  - resolution: with Half every pixel of a mirror gets its own ray in one of four frames, and that one brings the same light as with Full. With an odd
    number of pixels the last ones get more

    python Tests/RealtimeReflections/reflection_test.py --bin-dir Build/SmokeTest/All/Bin/Debug --backend Vulkan
"""

import gc
import math
import sys
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "Animation"))

from image_checks import REALTIME, ImageChecks, parse_args, record

CASES = ("off", "reflectance", "mirror", "glossy", "resolution")
WINDOW_SIZE = (640, 640)
PATH_TRACER = "BPT_WITH_NEE"
PATH_TRACER_FRAMES = 256
REFERENCE_FRAMES = 64

SKY_BRIGHTNESS = 0.8
CAMERA_DISTANCE = 5.0
ROUGHNESSES = (0.0, 0.1, 0.25, 0.5, 0.75, 1.0)
#realtimeLighting.frag
MIN_ROUGHNESS = 0.0448
#the defaults of Realtime.Reflections
MAX_ROUGHNESS, THICKNESS = 0.6, 0.01
METAL_ALBEDO, METAL_TINT = (0.9, 0.5, 0.1), (1.0, 0.9, 0.6)
#averages over rings of the sphere, by the cosine between normal and view
RING_EDGES = np.linspace(0.1, 1.0, 19)
MIDDLE_COSINE = 0.9
#a rough metal shows a large part of its range of angles in the middle too
MAX_MIDDLE_ROUGHNESS = 0.25
#share of the light: average and worst ring. The worst ones are at the rim
MAX_DIELECTRIC_ERRORS = (0.01, 0.035)
MAX_METAL_ERRORS = (0.006, 0.025)
#with the constant ambient light the interior scene is too dark to see a difference
OFF_AMBIENT = 0.5
#a step of the image's 8 bits is 1 % there
MAX_GI_RATIO_ERROR = 0.03
INTEGRAL_SAMPLES = 1 << 14
#the coarse Sphere.glb has normals that don't fit to its triangles at the rim
SPHERE_SEGMENTS = 512

#the path tracer is this much darker for the same lights
PATH_TRACER_BRIGHTNESS, MIRROR_EXPOSURE = 3.0, 1.0
#reflectScreen.comp, as a share of the screen's height
BORDER_FADE = 0.05
#of the camera
FAR_PLANE = 1000.0
#about 3 pixels
MIRROR_BORDER = 0.05
#share of the pixels whose ray ends in another way than calculated. They are at the edges of the surfaces
MAX_SOURCE_ERROR, MAX_WRONG_SOURCES = 0.1, 0.003
#Share of the pixels with another color than in the path tracer, which smooths edges. Realtime has other indirect light next to the mirror, so the
#floor is dark
MAX_MIRROR_ERROR, MAX_WRONG_MIRROR_PIXELS = 0.03, 0.01
MIN_MIRROR_PIXELS = 3000
MIRROR_FLOOR = "[0.2, 0.2, 0.2]"

#color, center and size. All of them are on the screen with some distance to its borders, so no ray misses anything
GLOWING_TILES = (((0.8, 0.1, 0.05), (-1.2, 0.5), 1.0), ((0.1, 0.7, 0.1), (0.0, 0.5), 1.0), ((0.8, 0.8, 0.8), (1.2, 0.25), 0.5),
                 ((0.1, 0.2, 0.9), (-0.6, 1.3), 0.4), ((0.9, 0.7, 0.2), (1.2, 1.0), 0.3))
GLOWING_TILES_Z, GLOSSY_FLOOR_SIZE = -1.5, 14.0
GLOSSY_CAMERA, GLOSSY_TARGET = (0.3, 1.5, 3.0), (0.0, 0.3, -1.0)
#Name, metalness, exposure, size of the blocks for the path tracer, largest error of the average, roughnesses. The metal reflects everything. The path
#tracer is noisy for the dielectric, and realtime only approximates its Fresnel term
GLOSSY_FLOORS = (("metal", 1.0, 1.0, 8, 0.03, (0.1, 0.2, 0.3, 0.5)), ("dielectric", 0.0, 5.0, 32, 0.06, (0.3,)))
#Resolution and ReuseRays
GLOSSY_MODES = (("own", "Full", "OFF"), ("full", "Full", "ON"), ("half", "Half", "ON"))
GLOSSY_FRAMES, FRAMES_PER_READBACK, REUSE_BLOCK_SIZE = 128, 64, 8
#Average of the floor, compared with the image without the neighbours' rays. Then the worst block of pixels, as a share of the brightest one
MAX_REUSE_ERROR, MAX_BLOCK_ERROR = 0.02, 0.08
MAX_NOISE_RATIO = 0.6

ODD_SIZE = (641, 433)


SRGB_VALUES = np.arange(256) / 255.0
LINEAR_VALUES = np.where(SRGB_VALUES <= 0.04045, SRGB_VALUES / 12.92, ((SRGB_VALUES + 0.055) / 1.055) ** 2.4)
#the view Reflections shows x / (1 + x), also in its alpha channel, which is linear
REFLECTION_LIGHT, REFLECTION_RAYS = ((values / np.maximum(1.0 - values, 1.0 / 255.0)).astype(np.float32) for values in (LINEAR_VALUES, SRGB_VALUES))


def to_linear(image):
    return LINEAR_VALUES[image]


def calculate_ray_sources(scene, shape, fov_y):
    """The view ReflectionRays in linear values, for a scene with nothing but the mirror and the floor, and the pixels of both that can be compared.
    scene: the constants of load_reflection_test_scene.py"""
    height, width = shape[:2]
    camera, half_width, mirror_height = np.array(scene["CAMERA_POSITION"]), 0.5 * scene["MIRROR_SIZE"][0], scene["MIRROR_SIZE"][1]
    mirror_z, half_floor, floor_end = scene["MIRROR_Z"], 0.5 * scene["FLOOR_SIZE"], scene["MIRROR_Z"] + scene["FLOOR_SIZE"]
    forward = np.array(scene["CAMERA_TARGET"]) - camera
    forward /= np.linalg.norm(forward)
    right = np.cross(forward, (0.0, 1.0, 0.0))
    right /= np.linalg.norm(right)
    up = np.cross(right, forward)
    pixels_per_unit = 0.5 * height / math.tan(0.5 * fov_y)
    y, x = np.mgrid[0:height, 0:width] + 0.5
    view = forward + ((x - 0.5 * width) / pixels_per_unit)[..., None] * right - ((y - 0.5 * height) / pixels_per_unit)[..., None] * up

    def find_mirror(start, direction, border=0.0):
        distance = (mirror_z - start[..., 2]) / direction[..., 2]
        point = start + distance[..., None] * direction
        return np.where((direction[..., 2] < 0.0) & (np.abs(point[..., 0]) < half_width + border) & (point[..., 1] > 0.0) & (point[..., 1] < mirror_height + border), distance, np.inf)

    def find_floor(start, direction):
        distance = -start[..., 1] / direction[..., 1]
        point = start + distance[..., None] * direction
        return np.where((direction[..., 1] < 0.0) & (np.abs(point[..., 0]) < half_floor) & (point[..., 2] > mirror_z) & (point[..., 2] < floor_end), distance, np.inf)

    def project(vectors):
        """Distance to the nearest border in pixels, negative outside of the screen."""
        distance = vectors @ forward
        px, py = 0.5 * width + pixels_per_unit * (vectors @ right) / distance, 0.5 * height - pixels_per_unit * (vectors @ up) / distance
        return np.where(distance > 0.0, np.minimum(np.minimum(px, width - px), np.minimum(py, height - py)), -1.0)

    with np.errstate(divide="ignore", invalid="ignore"):
        mirror, floor = find_mirror(camera, view), find_floor(camera, view)
        on_mirror = mirror < floor
        on_floor = ~on_mirror & np.isfinite(floor)
        points = camera + np.where(on_mirror, mirror, np.where(on_floor, floor, 0.0))[..., None] * view
        mirrored = view * np.where(on_mirror[..., None], (1.0, 1.0, -1.0), (1.0, -1.0, 1.0))
        hit = np.where(on_mirror, find_floor(points, mirrored), find_mirror(points, mirrored))
        share = np.clip(project(points + np.where(np.isfinite(hit), hit, 0.0)[..., None] * mirrored - camera) / (BORDER_FADE * height), 0.0, 1.0)
        #to where the ray reaches the far plane
        starts = points - camera
        ways = ((FAR_PLANE - starts @ forward) / (mirrored @ forward))[..., None] * mirrored
        sky = ~np.isfinite(hit) & (mirrored @ forward > 0.0) & (project(starts + ways) > 0.0)
        #rays that pass behind the mirror, or right next to its edge, are followed for a limited number of steps
        passes_behind = np.zeros_like(sky)
        behind_plane = (points[..., 2] - mirror_z) / (ways[..., 2] * -1.0)
        for part in np.geomspace(1e-4, 1.0, 64):
            position = starts + part * ways
            passes_behind |= (part > behind_plane) & np.isfinite(find_mirror(camera, position, MIRROR_BORDER))
        passes_behind &= sky & on_floor
    share = np.where(np.isfinite(hit), share, 0.0)
    colors = np.stack([1.0 - share, share, np.zeros_like(share)], axis=-1)
    colors = np.where(sky[..., None], (0.0, 0.0, 1.0), colors)
    return np.where((on_mirror | on_floor)[..., None], colors, 0.05), on_mirror, on_floor & ~passes_behind


def integrate_metal(cosine, roughness, albedo, tint):
    """Light that a metal reflects when it comes from everywhere: GGX with visible normals, Schlick's Fresnel term and Turquin's compensation. z is up."""
    alpha = max(roughness, MIN_ROUGHNESS) ** 2
    i = np.arange(INTEGRAL_SAMPLES)
    radius, angle = np.sqrt((i + 0.5) / INTEGRAL_SAMPLES), 2.0 * math.pi * (i * 0.6180339887498949 % 1.0)
    view = np.array([math.sqrt(1.0 - cosine * cosine), 0.0, cosine])
    stretched = view * (alpha, alpha, 1.0)
    stretched /= np.linalg.norm(stretched)
    side = np.array([0.0, 1.0, 0.0])
    up = np.cross(stretched, side)
    x, y = radius * np.cos(angle), radius * np.sin(angle)
    share = 0.5 * (1.0 + stretched[2])
    y = (1.0 - share) * np.sqrt(np.maximum(1.0 - x * x, 0.0)) + share * y
    normals = np.outer(x, side) + np.outer(y, up) + np.outer(np.sqrt(np.maximum(1.0 - x * x - y * y, 0.0)), stretched)
    normals = np.maximum(normals, (-np.inf, -np.inf, 0.0)) * (alpha, alpha, 1.0)
    normals /= np.linalg.norm(normals, axis=1)[:, None]
    cosines = normals @ view
    light_z = np.maximum(2.0 * cosines * normals[:, 2] - view[2], 0.0)

    def masking(z):
        return 0.5 * np.sqrt(1.0 + alpha * alpha * (1.0 - z * z) / np.maximum(z * z, 1e-12)) - 0.5

    weights = np.where(light_z > 0.0, (1.0 + masking(cosine)) / (1.0 + masking(cosine) + masking(light_z)), 0.0)
    fresnel = np.array(albedo) + (np.array(tint) - albedo) * np.clip(1.0 - cosines, 0.0, 1.0)[:, None] ** 5
    single = weights.mean()
    return (weights[:, None] * fresnel * (1.0 + fresnel * (1.0 - single) / single)).mean(axis=0)


def main():
    output_dir, cases = parse_args(__doc__, CASES)
    from yapt_harness import SCRIPTS_DIR, TestHarness
    from py_yapt import Material, vec3
    from yapt import bending_tube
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
        harness.set_output(denoise=False, tonemap=False, exposure=1.0)
        harness.set_float("Firefly.FireflyClampScale", 0.0)
        #never makes surfaces rougher
        harness.set_int("Firefly.RegularizeAfterVertices", 64)
        harness.set_int("_DEBUG.Accumulation.MaxFrames", PATH_TRACER_FRAMES)
        harness.set_int("Realtime.GI.SettleFrames", REFERENCE_FRAMES)
        harness.set_int("_DEBUG.GI.ReferencePaths", 8)

    def capture(name, pipeline=REALTIME):
        checks.capture_held(name, pipeline)
        image = checks.get_capture(name, pipeline)
        state["size"] = image.shape
        return image

    def capture_frame(name):
        harness.set_option("RenderPipeline", REALTIME)
        harness.process_events(0.5)
        image = harness.grab_frame()
        checks.save(name, REALTIME, image)
        return image

    def check_off():
        clear_scene()
        harness.load_scene(SCRIPTS_DIR / "examples" / "load_interior_gi_scene.py", {"EXTRAS = False": "EXTRAS = True"})
        harness.set_float("Realtime.Lighting.Ambient", OFF_AMBIENT)
        for mode in ("OFF", "REFERENCE"):
            harness.set_option("Realtime.GI.Mode", mode)
            images = []
            for name, option in (("before", "OFF"), ("on", "ON"), ("after", "OFF")):
                harness.set_option("Realtime.Reflections.ScreenTrace", option)
                #the rays are different ones in every frame
                get_image = capture_frame if option == "ON" else capture
                images.append(get_image(f"off_gi_{mode.lower()}_{name}").astype(int))
            on, after = (int((np.abs(image - images[0]).max(axis=2) > 1).sum()) for image in images[1:])
            checks.check(on > 1000 and after == 0, f"GI {mode}: {on} pixels change with ScreenTrace ON, {after} are different after it", f"off, GI {mode}")
        harness.set_option("Realtime.GI.Mode", "OFF")

    def load_white_sky():
        from PySide6.QtCore import QBuffer, QIODevice
        from PySide6.QtGui import QColor, QImage
        image = QImage(8, 8, QImage.Format.Format_RGBA8888)
        image.fill(QColor(255, 255, 255))
        buffer = QBuffer()
        buffer.open(QIODevice.OpenModeFlag.WriteOnly)
        image.save(buffer, "PNG")
        renderer.getRendererVariable("World.Skycube").setTexture(resources.load_texture_2D(resources.store_embedded_image(bytes(buffer.data())), "R8G8B8A8_UNORM"))
        harness.set_float("World.EnvIntensityScale", SKY_BRIGHTNESS)
        harness.set_float("Realtime.Lighting.Ambient", SKY_BRIGHTNESS)

    def load_sphere():
        clear_scene()
        load_white_sky()
        scene = harness._app.get_scene()
        state["material"] = renderer.createMaterial("reflection_test_sphere")
        geometry = bending_tube.create_ball(SPHERE_SEGMENTS)
        geometry.positions = geometry.normals
        sphere = scene.create_render_object("reflection_test_sphere")
        sphere.setMesh(bending_tube.create_mesh(renderer, "reflection_test_sphere", geometry, False))
        sphere.setMaterial(state["material"], 0)
        camera = scene.get_main_camera()
        camera.getTransform().lookAt(vec3([0.0, 0.0, CAMERA_DISTANCE]), vec3([0.0, 0.0, 0.0]), vec3([0.0, 1.0, 0.0]))
        harness.wait_for_meshlet_builds()

    def set_material(roughness, albedo=(0.0, 0.0, 0.0), tint=(1.0, 1.0, 1.0), metalness=0.0):
        material = state["material"]
        material.setFromMaterialPreset(Material.MaterialPreset.PLASTIC)
        material.setAlbedo(vec3(list(albedo)))
        material.setSpecularTint(vec3(list(tint)))
        material.setMetalness(metalness)
        material.setSpecularAmount(1.0)
        material.setRoughness(roughness)

    def average_rings(image):
        cosine = get_cosines(image.shape)
        rings = np.digitize(cosine, RING_EDGES) - 1
        return np.array([image[rings == ring].mean(axis=0) for ring in range(len(RING_EDGES) - 1)])

    def get_cosines(shape):
        """Between normal and view, 0 outside of the sphere."""
        height, width = shape[:2]
        y, x = np.mgrid[0:height, 0:width] + 0.5
        pixels_per_unit = 0.5 * height / math.tan(0.5 * harness._app.get_scene().get_main_camera().getFOVY())
        sine = np.sin(np.arctan(np.hypot(x - 0.5 * width, y - 0.5 * height) / pixels_per_unit)) * CAMERA_DISTANCE
        return np.sqrt(np.maximum(1.0 - sine * sine, 0.0))

    def capture_rings(name, pipeline=REALTIME):
        """Share of the sky's brightness. Realtime colors its sky, only the blue channel has the full brightness."""
        light = to_linear(capture(name, pipeline))
        return average_rings(light / light[2, 2, 2])

    def integrate_rings(roughness):
        cosines = np.linspace(RING_EDGES[0], 1.0, 2 * len(RING_EDGES))
        table = np.array([integrate_metal(cosine, roughness, METAL_ALBEDO, METAL_TINT) for cosine in cosines])
        pixels = get_cosines(state["size"])
        return average_rings(np.stack([np.interp(pixels, cosines, table[:, channel]) for channel in range(3)], axis=-1))

    def check_errors(name, values, expected, text, limits=MAX_DIELECTRIC_ERRORS):
        errors = np.abs(values - expected)
        ring = errors.max(axis=1).argmax()
        checks.check(errors.mean() < limits[0] and errors.max() < limits[1],
                     f"{name} {text}: {100 * expected.mean():5.1f} % / {100 * values.mean():5.1f} %, error {100 * errors.mean():.2f} %, the worst {100 * errors.max():.2f} % "
                     f"in ring {ring} of {len(errors)}", f"{name} {text}")

    def check_reflectance():
        load_sphere()
        #no rays, they have a case of their own
        harness.set_float("Realtime.Reflections.MaxRoughness", 0.0)
        harness.set_option("Realtime.GI.Mode", "OFF")
        harness.set_option("Realtime.Reflections.ScreenTrace", "ON")
        middle = RING_EDGES[:-1] >= MIDDLE_COSINE - 1e-6
        for roughness in ROUGHNESSES:
            set_material(roughness)
            name = f"dielectric_{roughness:g}"
            check_errors(f"{name:16s}", capture_rings(name), capture_rings(name, PATH_TRACER), "like the path tracer")
        for roughness in ROUGHNESSES:
            set_material(roughness, METAL_ALBEDO, METAL_TINT, 1.0)
            name = f"metal_{roughness:g}"
            values = capture_rings(name)
            check_errors(f"{name:16s}", values, integrate_rings(roughness), "like the integral", MAX_METAL_ERRORS)
            if roughness <= MAX_MIDDLE_ROUGHNESS:
                check_errors(f"{name:16s}", values[middle], capture_rings(name, PATH_TRACER)[middle], "middle like the path tracer", MAX_METAL_ERRORS)
        for roughness in (0.1, 0.5, 1.0):
            set_material(roughness, (1.0, 1.0, 1.0))
            name = f"white_{roughness:g}"
            check_errors(f"{name:16s}", capture_rings(name), capture_rings(name, PATH_TRACER), "like the path tracer")
        check_gi_ratio()

    def check_gi_ratio():
        """The view Specular with the new reflectance divided by the one with the constant reflectance, which is the albedo."""
        set_material(0.25, (0.5, 0.5, 0.5), METAL_TINT, 1.0)
        harness.set_option("Realtime.DebugView", "Specular")
        ratios = []
        for mode in ("OFF", "REFERENCE"):
            harness.set_option("Realtime.GI.Mode", mode)
            on, off = None, None
            for option in ("ON", "OFF"):
                harness.set_option("Realtime.Reflections.ScreenTrace", option)
                rings = capture_rings(f"specular_gi_{mode.lower()}_{option.lower()}")
                on, off = (rings, off) if option == "ON" else (on, rings)
            ratios.append(on / off)
        errors = np.abs(ratios[1] / ratios[0] - 1.0)
        checks.check(errors.max() < MAX_GI_RATIO_ERROR and ratios[0].max() > 1.2, f"with GI the reflection is {ratios[1].min():.2f} to {ratios[1].max():.2f} times the one without ScreenTrace, "
                     f"{100 * errors.max():.1f} % different from GI OFF at most", "reflectance with GI")
        harness.set_option("Realtime.DebugView", "Lit")
        harness.set_option("Realtime.GI.Mode", "OFF")
        harness.set_float("Realtime.Reflections.MaxRoughness", MAX_ROUGHNESS)

    def load_mirror(replacements):
        clear_scene()
        scene = harness.load_scene(SCRIPTS_DIR / "examples" / "load_reflection_test_scene.py", {"SPHERES = True": "SPHERES = False", "ENVIRONMENT = True": "ENVIRONMENT = False", **replacements})
        constants = {name: scene[name] for name in ("CAMERA_POSITION", "CAMERA_TARGET", "MIRROR_SIZE", "MIRROR_Z", "FLOOR_SIZE")}
        scene.clear()
        harness.set_option("Realtime.Reflections.ScreenTrace", "ON")
        harness.set_option("Realtime.Reflections.Resolution", "Full")
        return constants

    def capture_sources(name):
        harness.set_option("Realtime.DebugView", "ReflectionRays")
        sources = to_linear(capture(name))
        harness.set_option("Realtime.DebugView", "Lit")
        return sources

    def check_sources():
        constants = load_mirror({"\nadd_objects()\n": "\n", "FLOOR_ROUGHNESS = 0.05": "FLOOR_ROUGHNESS = 0.0"})
        harness.set_option("Realtime.GI.Mode", "OFF")
        sources = capture_sources("mirror_and_floor")
        expected, on_mirror, on_floor = calculate_ray_sources(constants, sources.shape, harness._app.get_scene().get_main_camera().getFOVY())
        wrong = np.abs(sources - expected).max(axis=2) > MAX_SOURCE_ERROR
        for name, pixels in (("mirror", on_mirror), ("floor", on_floor)):
            hits = expected[..., 1][pixels].astype(bool).mean()
            checks.check(wrong[pixels].mean() < MAX_WRONG_SOURCES and 0.1 < hits < 0.9,
                         f"{name}: {100 * hits:.0f} % of its {pixels.sum()} pixels should show the screen, {100 * wrong[pixels].mean():.2f} % of all are wrong", f"rays of the {name}")
        load_sphere()
        set_material(0.0)
        sources = capture_sources("mirror_sphere")
        sphere = get_cosines(sources.shape) > 0.0
        reflected = int((sources[..., 1] > 0.1)[sphere].sum())
        checks.check(reflected == 0, f"a sphere on its own: {reflected} of its {sphere.sum()} pixels reflect the sphere", "a sphere reflects itself")

    def check_mirror_image():
        load_mirror({"POLISHED_FLOOR = True": "POLISHED_FLOOR = False", "WHITE = [0.7, 0.7, 0.7]": f"WHITE = {MIRROR_FLOOR}"})
        harness.set_option("Realtime.GI.Mode", "REFERENCE")
        sources = capture_sources("mirror")
        from_screen = (sources[..., 1] > 0.99) & (sources[..., 0] < 0.01)
        harness.set_output(denoise=False, tonemap=False, exposure=MIRROR_EXPOSURE)
        image = to_linear(capture("mirror_image"))
        harness.set_output(denoise=False, tonemap=False, exposure=MIRROR_EXPOSURE * PATH_TRACER_BRIGHTNESS)
        expected = to_linear(capture("mirror_image", PATH_TRACER))
        harness.set_output(denoise=False, tonemap=False, exposure=1.0)
        harness.set_option("Realtime.GI.Mode", "OFF")
        lowest, highest = expected, expected
        for axis in (0, 1):
            lowest = np.minimum(lowest, np.minimum(np.roll(lowest, 1, axis), np.roll(lowest, -1, axis)))
            highest = np.maximum(highest, np.maximum(np.roll(highest, 1, axis), np.roll(highest, -1, axis)))
        errors = np.maximum(image - highest, lowest - image).clip(0.0).max(axis=2)[from_screen]
        wrong = (errors > MAX_MIRROR_ERROR).mean()
        checks.check(from_screen.sum() > MIN_MIRROR_PIXELS and wrong < MAX_WRONG_MIRROR_PIXELS,
                     f"{from_screen.sum()} pixels of the mirror show the screen, mean {expected[from_screen].mean():.3f} / {image[from_screen].mean():.3f}, {100 * wrong:.2f} % are wrong, "
                     f"error {errors.mean():.4f} on average", "mirror image")

    def check_mirror():
        check_sources()
        check_mirror_image()

    def load_glowing_tiles():
        clear_scene()
        nothing = {f"\nadd_{name}()\n": "\n" for name in ("mirror", "floor", "objects", "sun")}
        scene = harness.load_scene(SCRIPTS_DIR / "examples" / "load_reflection_test_scene.py", {"SPHERES = True": "SPHERES = False", "ENVIRONMENT = True": "ENVIRONMENT = False", **nothing})
        state["material"] = scene["create_material"]("glossy_mat", [0.0, 0.0, 0.0])
        scene["add_tile"]("glossy_floor", "+y", state["material"], [0.0, 0.0, 0.0], GLOSSY_FLOOR_SIZE)
        for i, (color, center, size) in enumerate(GLOWING_TILES):
            material = scene["create_material"](f"glowing_{i}_mat", [0.0, 0.0, 0.0])
            material.setEmission(vec3(list(color)))
            scene["add_tile"](f"glowing_{i}", "+z", material, [*center, GLOWING_TILES_Z], size)
        scene.clear()
        harness._app.get_scene().get_main_camera().getTransform().lookAt(vec3(list(GLOSSY_CAMERA)), vec3(list(GLOSSY_TARGET)), vec3([0.0, 1.0, 0.0]))
        harness.wait_for_meshlet_builds()
        harness.set_option("Realtime.GI.Mode", "OFF")
        harness.set_option("Realtime.Reflections.ScreenTrace", "ON")
        #the tiles are infinitely thin
        harness.set_float("Realtime.Reflections.Thickness", 0.0)

    def capture_floor_reflectance(name, exposure):
        """Every channel the same. What the floor shows in even light without rays."""
        harness.set_float("Realtime.Reflections.MaxRoughness", 0.0)
        harness.set_float("Realtime.Lighting.Ambient", 0.9 / exposure)
        harness.set_output(denoise=False, tonemap=False, exposure=exposure)
        reflectance = to_linear(capture(name)) / 0.9
        harness.set_float("Realtime.Reflections.MaxRoughness", 1.0)
        harness.set_float("Realtime.Lighting.Ambient", 0.0)
        return reflectance

    def read_reflections(frame_count):
        """The view Reflections in consecutive frames: the light, and how many rays each pixel took it from."""
        for start in range(0, frame_count, FRAMES_PER_READBACK):
            for frame in record(harness, [None] * min(FRAMES_PER_READBACK, frame_count - start), channels="RGBA"):
                yield REFLECTION_LIGHT[frame[..., :3]], REFLECTION_RAYS[frame[..., 3:]]

    def average_reflections(name):
        """Also returns the noise of a frame and the pixels that had a ray in every frame."""
        light_sum, ray_sum, traced = 0.0, 0.0, True
        for light, rays in read_reflections(GLOSSY_FRAMES):
            light_sum, ray_sum, traced = light_sum + rays * light, ray_sum + rays, traced & (rays[..., 0] > 0.0)
        average = light_sum / np.maximum(ray_sum, 1e-6)
        checks.save(name, REALTIME, (255.0 * np.clip(average, 0.0, 1.0) ** (1.0 / 2.2)).astype(np.uint8))
        return average, math.sqrt(((light - average)[traced] ** 2).mean()), traced

    def average_blocks(image, block_size):
        height, width = (size // block_size for size in image.shape[:2])
        return image[:height * block_size, :width * block_size].reshape(height, block_size, width, block_size, -1).mean(axis=(1, 3))

    def compare_floors(image, expected, traced, block_size):
        """Errors of the average and of the worst block, and where that is."""
        blocks, expected_blocks = average_blocks(image, block_size), average_blocks(expected, block_size)
        on_floor = average_blocks(traced[..., None].astype(float), block_size)[..., 0] == 1.0
        errors = np.where(on_floor[..., None], np.abs(blocks - expected_blocks), 0.0).max(axis=2) / expected_blocks[on_floor].max()
        y, x = np.unravel_index(errors.argmax(), errors.shape)
        return image[traced].mean() / expected[traced].mean() - 1.0, errors.max(), f"{100 * errors.max():.1f} % at {x * block_size}, {y * block_size}"

    def check_glossy():
        load_glowing_tiles()
        for floor, metalness, exposure, block_size, max_error, roughnesses in GLOSSY_FLOORS:
            for roughness in roughnesses:
                set_material(roughness, (metalness,) * 3, (1.0, 1.0, 1.0), metalness)
                name = f"{floor}_{roughness:g}"
                harness.set_output(denoise=False, tonemap=False, exposure=exposure * PATH_TRACER_BRIGHTNESS)
                expected = to_linear(capture(name, PATH_TRACER)) / exposure
                reflectance = capture_floor_reflectance(f"{name}_reflectance", exposure)
                harness.set_option("Realtime.DebugView", "Reflections")
                own, own_noise = None, 0.0
                for mode, resolution, reuse in GLOSSY_MODES:
                    harness.set_option("Realtime.Reflections.Resolution", resolution)
                    harness.set_option("_DEBUG.Reflections.ReuseRays", reuse)
                    harness.process_events(0.3)
                    average, noise, traced = average_reflections(f"{name}_{mode}")
                    error, worst, worst_text = compare_floors(average * reflectance, expected, traced, block_size)
                    text = f"{name} {mode}"
                    checks.check(abs(error) < max_error and worst < MAX_BLOCK_ERROR,
                                 f"{text:20s} like the path tracer: {100 * error:+.1f} %, worst block {worst_text}", f"{text} like the path tracer")
                    if own is None:
                        own, own_noise, own_traced = average, noise, traced
                        continue
                    error, worst, worst_text = compare_floors(average, own, traced & own_traced, REUSE_BLOCK_SIZE)
                    checks.check(abs(error) < MAX_REUSE_ERROR and worst < MAX_BLOCK_ERROR and noise < MAX_NOISE_RATIO * own_noise,
                                 f"{text:20s} like its own rays:    {100 * error:+.1f} %, worst block {worst_text}, {noise / own_noise:.2f} times the noise", f"{text} like its own rays")
                harness.set_option("Realtime.DebugView", "Lit")
        harness.set_output(denoise=False, tonemap=False, exposure=1.0)
        harness.set_float("Realtime.Reflections.MaxRoughness", MAX_ROUGHNESS)
        harness.set_float("Realtime.Reflections.Thickness", THICKNESS)
        harness.set_option("Realtime.Reflections.Resolution", "Half")

    def check_resolution():
        load_mirror({"FLOOR_ROUGHNESS = 0.05": "FLOOR_ROUGHNESS = 0.0"})
        harness.set_option("Realtime.GI.Mode", "OFF")
        harness.set_option("RenderPipeline", REALTIME)
        harness.set_option("Realtime.DebugView", "Reflections")
        for size in (WINDOW_SIZE, ODD_SIZE):
            harness.resize(*size)
            harness.set_option("Realtime.Reflections.Resolution", "Full")
            harness.process_events(1.0)
            expected, rays = next(read_reflections(1))
            traced = rays[..., 0] > 0.5
            harness.set_option("Realtime.Reflections.Resolution", "Half")
            harness.process_events(0.5)
            own_rays, errors = 0, []
            for light, rays in read_reflections(4):
                is_own = (rays[..., 0] > 0.5) & traced
                own_rays = own_rays + is_own.astype(int)
                errors.append(np.abs(light - expected)[is_own].max())
            height, width = traced.shape
            own_rays = own_rays[:height // 2 * 2, :width // 2 * 2][traced[:height // 2 * 2, :width // 2 * 2]]
            wrong = int((own_rays != 1).sum())
            checks.check(traced.sum() > 0.2 * traced.size and wrong == 0 and max(errors) < 1e-6,
                         f"Half at {width} x {height}: {wrong} of {own_rays.size} pixels don't get one ray of their own in 4 frames, light {max(errors):.4f} different from Full at most", f"Half at {width} x {height}")
        harness.resize(*WINDOW_SIZE)
        harness.set_option("Realtime.DebugView", "Lit")

    steps = [(set_defaults, 0.0)]
    steps += [(check, 0.0) for case, check in (("off", check_off), ("reflectance", check_reflectance), ("mirror", check_mirror), ("glossy", check_glossy), ("resolution", check_resolution)) if case in cases]
    return checks.run(steps + [(state.clear, 0.0)])


if __name__ == "__main__":
    sys.exit(main())
