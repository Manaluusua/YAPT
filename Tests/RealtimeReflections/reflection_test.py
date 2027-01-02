"""Checks the reflections of the realtime pipeline.

  - off: switching Realtime.Reflections.ScreenTrace on changes the image, and switching it off again gives the same one as before, with and without
    global illumination
  - reflectance: how much light a sphere in an even white environment reflects, by roughness and viewing angle. Dielectrics are compared with
    BPT_WITH_NEE, metals with the integral of the realtime pipeline's own material, because the path tracer's metals get brighter in another way
    towards the rim. Only in the middle of the sphere both are the same. With global illumination the same share is taken from its light

    python Tests/RealtimeReflections/reflection_test.py --bin-dir Build/SmokeTest/All/Bin/Debug --backend Vulkan
"""

import gc
import math
import sys
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "Animation"))

from image_checks import REALTIME, ImageChecks, parse_args

CASES = ("off", "reflectance")
WINDOW_SIZE = (640, 640)
PATH_TRACER = "BPT_WITH_NEE"
PATH_TRACER_FRAMES = 256
REFERENCE_FRAMES = 64

SKY_BRIGHTNESS = 0.8
CAMERA_DISTANCE = 5.0
ROUGHNESSES = (0.0, 0.1, 0.25, 0.5, 0.75, 1.0)
#realtimeLighting.frag
MIN_ROUGHNESS = 0.0448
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


def to_linear(image):
    values = image.astype(np.float64) / 255.0
    return np.where(values <= 0.04045, values / 12.92, ((values + 0.055) / 1.055) ** 2.4)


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

    def check_off():
        clear_scene()
        harness.load_scene(SCRIPTS_DIR / "examples" / "load_interior_gi_scene.py", {"EXTRAS = False": "EXTRAS = True"})
        harness.set_float("Realtime.Lighting.Ambient", OFF_AMBIENT)
        for mode in ("OFF", "REFERENCE"):
            harness.set_option("Realtime.GI.Mode", mode)
            images = []
            for name, option in (("before", "OFF"), ("on", "ON"), ("after", "OFF")):
                harness.set_option("Realtime.Reflections.ScreenTrace", option)
                images.append(capture(f"off_gi_{mode.lower()}_{name}").astype(int))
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

    steps = [(set_defaults, 0.0)]
    steps += [(check, 0.0) for case, check in (("off", check_off), ("reflectance", check_reflectance)) if case in cases]
    return checks.run(steps + [(state.clear, 0.0)])


if __name__ == "__main__":
    sys.exit(main())
