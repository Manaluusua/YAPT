"""Checks the indirect light of the realtime pipeline.

  - reference: Realtime.GI.Mode REFERENCE shows the same image as BPT_WITH_NEE in the interior scene, with every type of light
  - environment: the same for a white sphere on a white floor below an environment map, which is also what pixels without a surface show
  - environment_average: the small averaged environment map lights the floor like the full one, apart from what its size explains
  - few_rays: how far REFERENCE is off after 16 frames with one path, with a small emissive sphere and with 600 lights
  - normals: the floor is as bright as in BPT_WITH_NEE with normal maps that tilt it to four sides, which needs the direction of the light
  - large_floor: a floor of a kilometer below an even sky gets the same light everywhere, so no ray hits the triangle that it starts from
  - grooves: no probe in a narrow groove stays black because its rays start inside the object
  - view: the debug view GIIndirect shows the light that the image is made of
  - settle: GI stops after Realtime.GI.SettleFrames in every mode, and the image stays the same until a light changes. Two starts settle to the
    same image, and OFF shows the same one as before
  - restart: the log tells for every kind of change that GI runs again, and nothing else makes it run. Nothing of the light is lost while GI is
    stopped, and the light follows new contents of the environment texture
  - cache: the world cache (CACHE) shows the light of REFERENCE after many frames, and every pixel has a cell
  - probes: the same for the screen probes (PROBES), with every type of light, below an environment map and after few frames
  - probe_spacing: every tile has a probe at every Realtime.GI.Probes.Spacing, which doesn't change the light
  - cut: after the camera jumped, every area has one probe in the first frame, four in the second, and then as many as the budget allows. The error
    of the first frames is printed and falls
  - probe_budget: no frame updates more probes than Realtime.GI.Probes.UpdateBudget, also when the camera jumps in every frame
  - small_budget: with the smallest budgets for probes and cells, every pixel has light after ten seconds
  - walk: with PROBES the light stays while the camera walks through the door: frames in between are like settled ones, and few probes are new.
    Nothing of the old light is left when GI was off while the camera jumped
  - moving_objects: the same for objects that turn, move and bend in every frame
  - turn: the light is still there when the camera turns away for a second and back, without new cells
  - leak: no light gets through walls and a closed door, and what was in the room before fades within two seconds
  - light_off: how much of the light is left some frames after a light was turned off, and after an emissive sphere was deleted
  - door: the same in the dark room after the door was closed slowly, which nothing tells the probes
  - calm: the light hardly changes between frames while a small object moves in a corner
  - changes: the log tells which changes restart averages: lights, emissive objects, new and deleted objects, but no small or repeated ones
  - random: the camera, the door, objects, pose slots, lights and settings change at random in every frame (random_interior.py). No frame is above the
    budgets, and the image settles to the one of a fresh start
  - cache_budget: no frame updates more cells than Realtime.GI.Cache.UpdateBudget, and with a small one every cell gets its turn

    python Tests/RealtimeGI/gi_test.py --bin-dir Build/SmokeTest/All/Bin/Debug --backend Vulkan
"""

import gc
import math
import re
import sys
import time
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "Animation"))

from image_checks import REALTIME, DebugLog, ImageChecks, parse_args, record

CASES = ("reference", "environment", "environment_average", "few_rays", "normals", "large_floor", "grooves", "view", "settle", "restart", "cache", "probes", "probe_spacing", "cut", "probe_budget", "small_budget", "walk", "moving_objects", "turn", "leak", "light_off", "door", "calm", "changes", "random", "cache_budget")
WINDOW_SIZE = (960, 640)
PATH_TRACER = "BPT_WITH_NEE"
#the path tracer is darker for the same lights
PATH_TRACER_EXPOSURE = 3.0
PATH_TRACER_FRAMES = 256
REFERENCE_FRAMES = 256
REFERENCE_PATHS = 8

BLOCK_SIZE = 16
MAX_BLOCK_DIFFERENCE = 0.03
MAX_MEAN_DIFFERENCE = 0.02
#in degrees, along the two axes of the normal map
NORMAL_TILTS = ((20.0, 0.0), (-20.0, 0.0), (0.0, 20.0), (0.0, -20.0))
#of the average brightness. The stored direction of the light is an average, so the side that faces away from the windows gets too bright.
#A wrong axis or sign is off by more than 0.6
MAX_NORMALS_DIFFERENCE = 0.25
NORMALS_FRAMES = 32
#Other random numbers change most pixels. With other programs on the GPU, up to 0.05 % changed for an unknown reason
MAX_CHANGED_SHARE = 0.001
#of the pixels, at the limit of FinalColor. The emissive sphere itself covers 4 %
MAX_CLIPPED_SHARE = 0.05

#how much brighter the floor gets with 16x16 averages of the map, calculated from its pixels. 32x32 would be 0.9 % off, but bring more noise
ENVIRONMENT_AVERAGE_ERROR = 0.0235
MAX_ENVIRONMENT_AVERAGE_DIFFERENCE = 0.01

FEW_FRAMES = 16
#what the few frames are compared with. It has 64 times as many paths
MANY_FRAMES = 128
#average error divided by the average brightness: the limit, and what it was when lights were picked without a tree and emissive surfaces only found by chance
FEW_RAYS_ERRORS = {"emissive": (0.3, 1.92), "many_lights": (0.85, 1.56)}
#the lights of the scene are too weak for the view
MANY_LIGHTS_SCALE = 200.0

#a kilometer, and the height where the offset of spawnRayOrigin is the smallest
LARGE_FLOOR_SCALE = 500.0
MAX_LARGE_FLOOR_DIFFERENCE = 0.01
GROOVE_COUNT, GROOVE_WIDTH, GROOVES_X = 150, 0.02, 200.0
GROOVES_VIEW_SHARE = 0.4
MIN_GROOVES_BRIGHTNESS = 0.8

WHITE_ALBEDO = 0.7

#between two starts, and what the first frame after a pause may be off compared with one without any light to begin with
MAX_STARTS_DIFFERENCE = 0.01
MAX_RESTART_ERROR_RATIO = 0.5
#the view has 8 bits, and the whole floor the same value
MAX_DOUBLED_SKY_DIFFERENCE = 0.04
RESTART_FRAMES = 30

CACHE_FRAMES = 1000
MAX_CACHE_BLOCK_DIFFERENCE = 0.05
MAX_CACHE_MEAN_DIFFERENCE = 0.02
CACHE_CASES = (("POINT", "BRIGHT"), ("POINT", "DARK"), ("SPOT", "BRIGHT"), ("SUN", "BRIGHT"), ("EMISSIVE", "BRIGHT"), ("ENVIRONMENT", "BRIGHT"))
#only on the image, the printed errors after fewer frames have no limit
MAX_PROBES_BLOCK_DIFFERENCE = 0.02
MAX_PROBES_MEAN_DIFFERENCE = 0.01
PROBES_FRAMES = (1, 4, 16, 64, 1000)
PROBES_CASES = CACHE_CASES + (("OUTDOORS", ""),)
#options and pixels
PROBE_SPACINGS = (("AUTO", 8), ("4", 4), ("8", 8), ("16", 16), ("32", 32))
AREA_SIZE = 32
#less than a third of the tiles
CUT_BUDGET = 2048
CUT_FRAMES = (1, 2, 4, 8, 16, 64)
#difference from the expected number of probes, of the tiles: some borrow the probe of a neighbour
MAX_CUT_PROBES_DIFFERENCE = 0.02
#average error of blocks divided by the average brightness, after the first and the last of CUT_FRAMES
MAX_CUT_ERRORS = (0.15, 0.03)
#the error of a frame can be this much larger than the one before in CUT_FRAMES
MAX_CUT_ERROR_RISE = 1.05
PROBE_BUDGETS = (64, 1024, 8192)
JUMP_FRAMES = 60
SMALL_BUDGET = 64
SMALL_BUDGET_SECONDS = 10.0
#at 60 frames per second it moves 1.5 units per second, and turns by up to 108 degrees
WALK_FRAMES = 140
WALK_STEP = 0.025
WALK_TURN = 0.7
#every so many frames are compared
WALK_INTERVAL = 20
#average error of blocks divided by the average brightness: the limit, and what it was when all probes started again in every frame
WALK_ERRORS = (0.025, 0.0506)
MOVING_OBJECTS_ERRORS = (0.04, 0.0806)
MOVING_OBJECTS_FRAMES = (60, 75, 90)
#of the tiles, per frame
MAX_NEW_PROBES_SHARE = 0.1
#compared with a first frame without any history
MAX_GAP_ERROR_RATIO = 1.2
#less than GI_CACHE_RETENTION_FRAMES
TURN_FRAMES = 60
MAX_TURN_MEAN_DIFFERENCE = 0.03
MAX_NEW_CELLS_SHARE = 0.01
#of the light in the bright room, after the door was closed for FADE_FRAMES
MAX_LEAK = 0.005
FADE_FRAMES = 120
#share of the light that may be left, by the number of frames
LIGHT_OFF_LIMITS = {40: 0.1, 80: 0.02}
LIGHT_OFF_FRAMES = (1, 4, 8, 12, 16, 20, 30, 40, 60, 80)
DOOR_LIMITS = {120: 0.1}
DOOR_FRAMES = (1, 10, 20, 40, 60, 80, 120)
DOOR_STEPS = 60
CALM_FRAMES = 40
#of the average brightness, between two frames
MAX_CALM_DIFFERENCE = 0.003
#so that the smallest value of the view is far below MAX_LEAK
LEAK_LIGHT_SCALE = 20.0
RANDOM_SEED = 1
#after each of these parts the image is compared with a fresh start
RANDOM_PARTS, RANDOM_FRAMES = 5, 80
RANDOM_PROBE_BUDGET, RANDOM_CACHE_BUDGET = 6400, 10240
MAX_RANDOM_DIFFERENCE = 0.02
#requests in all frames. With 100000 cells a few of the 16384 buckets are full
MAX_RANDOM_WITHOUT_ROOM = 200
#budget and Realtime.GI.Cache.CellScale. The last ones need more updates than the budget has
CACHE_BUDGETS = ((64, 0.04), (1024, 0.04), (16384, 0.02))
CACHE_STATS = re.compile(r"Realtime GI: (\d+) cells, in the last (\d+) frames (\d+) new, (\d+) removed, at most (\d+) requests and (\d+) updates per frame, light up to (\d+) frames old, (\d+) without room, (\d+) duplicates")
PROBE_STATS = re.compile(r"Realtime GI: in the last (\d+) frames (\d+) new probes, at most (\d+) new ones, (\d+) requests and (\d+) updates per frame")
CHANGE_STATS = re.compile(r"Realtime GI: light changed in frame \d+, (\d+) new changes, (\d+) spheres")
STOPPED = re.compile(r"Realtime GI: stopped after (\d+) frames without a change")
RESTARTED = re.compile(r"Realtime GI: runs again from frame \d+ on \((.+)\)")
PROBE_STATS_NAMES = ("frames", "new", "most_new", "requests", "updates")
CACHE_STATS_NAMES = ("cells", "frames", "new", "removed", "requests", "updates", "age", "no_room", "duplicates")


def to_linear(image):
    values = image.astype(np.float64) / 255.0
    return np.where(values <= 0.04045, values / 12.92, ((values + 0.055) / 1.055) ** 2.4)


def average_blocks(image):
    height, width = (size // BLOCK_SIZE for size in image.shape[:2])
    return image[:height * BLOCK_SIZE, :width * BLOCK_SIZE].reshape(height, BLOCK_SIZE, width, BLOCK_SIZE, -1).mean(axis=(1, 3))


def main():
    output_dir, cases = parse_args(__doc__, CASES)
    from yapt_harness import SCRIPTS_DIR, HarnessError, TestHarness
    harness = TestHarness(output_dir, *WINDOW_SIZE)
    checks = ImageChecks(harness)
    state = {}

    def clear_scene():
        state.clear()
        scene = harness._app.get_scene()
        for obj in list(scene.get_all_objects_list()):
            scene.destroy_object(obj)
        obj = None
        gc.collect()

    def load_interior(**constants):
        clear_scene()
        defaults = {"LIGHT": "POINT", "CAMERA": "BRIGHT", "LIGHT_RADIUS": 0.1, "DOOR_OPENING": 1.0, "MOVING_OBJECT": False}
        replacements = {f"{name} = {defaults[name]!r}".replace("'", '"'): f"{name} = {value!r}" for name, value in constants.items()}
        state["interior"] = harness.load_scene(SCRIPTS_DIR / "examples" / "load_interior_gi_scene.py", replacements)["interior"]

    def load_color(color):
        from PySide6.QtCore import QBuffer, QIODevice
        from PySide6.QtGui import QColor, QImage
        image = QImage(8, 8, QImage.Format.Format_RGBA8888)
        image.fill(QColor(*(round(255.0 * v) for v in color)))
        buffer = QBuffer()
        buffer.open(QIODevice.OpenModeFlag.WriteOnly)
        image.save(buffer, "PNG")
        resources = harness._app.get_resources()
        return resources.load_texture_2D(resources.store_embedded_image(bytes(buffer.data())), "R8G8B8A8_UNORM")

    def load_normal_map(tilts):
        x, y = (math.sin(math.radians(tilt)) for tilt in tilts)
        return load_color(0.5 + 0.5 * v for v in (x, y, math.sqrt(1.0 - x * x - y * y)))

    def load_environment(sky_color=None, floor_scale=20.0):
        clear_scene()
        from py_yapt import Material, vec3
        renderer, scene, resources = harness.renderer, harness._app.get_scene(), harness._app.get_resources()
        material = renderer.createMaterial("gi_test_white")
        material.setFromMaterialPreset(Material.MaterialPreset.PLASTIC)
        material.setAlbedo(vec3(WHITE_ALBEDO))
        material.setSpecularAmount(0.0)
        material.setRoughness(1.0)
        state["material"] = material
        for name, path, position, scale in (("floor", "models/plane.glb", (0, 0, 0), floor_scale), ("sphere", "models/Sphere.glb", (0, 1, 0), 1.0)):
            if name == "sphere" and sky_color:
                continue
            obj = scene.create_render_object(f"gi_test_{name}")
            obj.setMesh(resources.load_meshes_from_path(path)[0][0][0])
            obj.setMaterial(material, 0)
            obj.getTransform().setTranslation(vec3([float(v) for v in position]))
            obj.getTransform().setScale(vec3(scale))
        renderer.getRendererVariable("World.Skycube").setTexture(resources.load_texture_2D("textures/envmaps/photo_studio_loft_hall_4k.exr", "R16G16B16A16_SFLOAT") if sky_color is None else load_color(sky_color))
        harness.set_float("World.EnvIntensityScale", 0.5)
        scene.get_main_camera().getTransform().lookAt(vec3([0.0, 2.0, 5.0]), vec3([0.0, 1.0, 0.0]), vec3([0.0, 1.0, 0.0]))
        harness.wait_for_meshlet_builds()

    def capture(name, pipeline):
        harness.set_output(denoise=False, tonemap=False, exposure=PATH_TRACER_EXPOSURE if pipeline == PATH_TRACER else 1.0)
        checks.capture_held(name, pipeline)
        return checks.get_capture(name, pipeline)

    def capture_indirect(name):
        harness.set_option("Realtime.DebugView", "GIIndirect")
        view = to_linear(capture(name, REALTIME))
        harness.set_option("Realtime.DebugView", "Lit")
        return view / np.maximum(1.0 - view, 0.005)

    def set_defaults():
        harness.set_int("_DEBUG.Accumulation.MaxFrames", PATH_TRACER_FRAMES)
        harness.set_int("Realtime.GI.SettleFrames", REFERENCE_FRAMES)
        harness.set_int("_DEBUG.GI.ReferencePaths", REFERENCE_PATHS)
        #neither limits how far light reaches nor how bright a sample is
        harness.set_float("Realtime.Lights.LuminanceCutoff", 1e-5)
        harness.set_float("Firefly.FireflyClampScale", 0.0)
        harness.set_option("Realtime.GI.Mode", "REFERENCE")
        harness.set_option("Realtime.DebugView", "Lit")
        harness.set_option("_DEBUG.GI.ReferenceEnvironment", "FULL")
        harness.set_float("Realtime.GI.Cache.CellScale", 0.04)
        harness.set_int("Realtime.GI.Cache.UpdateBudget", 16384)
        harness.set_option("Realtime.GI.Probes.Spacing", "8")
        harness.set_int("Realtime.GI.Probes.AreaSize", AREA_SIZE)
        harness.set_int("Realtime.GI.Probes.UpdateBudget", 8192)

    def get_block_difference(image, expected):
        return float(np.abs(average_blocks(image) - average_blocks(expected)).mean() / expected.mean())

    def compare_with_path_tracer(name):
        expected, image = capture(name, PATH_TRACER), capture(name, REALTIME)
        clipped = max(float((frame == 255).any(axis=2).mean()) for frame in (expected, image))
        expected, image = to_linear(expected), to_linear(image)
        mean = image.mean() / expected.mean() - 1.0
        difference = get_block_difference(image, expected)
        checks.check(abs(mean) < MAX_MEAN_DIFFERENCE and difference < MAX_BLOCK_DIFFERENCE and clipped < MAX_CLIPPED_SHARE,
                     f"{name}: mean {expected.mean():.4f} / {image.mean():.4f}, {100 * mean:+.2f} %, blocks {100 * difference:.2f} %, {100 * clipped:.2f} % clipped", name)

    def check_light(light):
        def action():
            load_interior(LIGHT=light)
            compare_with_path_tracer(f"reference_{light.lower()}")
        return action

    def check_environment():
        load_environment()
        compare_with_path_tracer("environment")

    def check_environment_average():
        load_environment()
        images = []
        for option in ("FULL", "AVERAGED"):
            harness.set_option("_DEBUG.GI.ReferenceEnvironment", option)
            images.append(to_linear(capture(f"environment_{option.lower()}", REALTIME)))
        harness.set_option("_DEBUG.GI.ReferenceEnvironment", "FULL")
        #only floor
        expected, image = (image[image.shape[0] * 3 // 4:] for image in images)
        mean, difference = image.mean() / expected.mean() - 1.0, get_block_difference(image, expected)
        checks.check(abs(mean - ENVIRONMENT_AVERAGE_ERROR) < MAX_ENVIRONMENT_AVERAGE_DIFFERENCE,
                     f"averaged environment: mean {expected.mean():.4f} / {image.mean():.4f}, {100 * mean:+.2f} % (calculated {100 * ENVIRONMENT_AVERAGE_ERROR:+.2f} %), blocks {100 * difference:.2f} %", "averaged environment")

    def check_few_rays(name):
        def action():
            if name == "many_lights":
                clear_scene()
                intensity = "light.setIntensity(intensity)"
                harness.load_scene(SCRIPTS_DIR / "examples" / "load_many_lights_scene.py", {intensity: intensity.replace(")", f" * {MANY_LIGHTS_SCALE})")})
                harness.set_float("Realtime.Lights.LuminanceCutoff", 0.01 * MANY_LIGHTS_SCALE)
            else:
                load_interior(LIGHT="EMISSIVE")
            images = []
            for run, frames, paths in (("few", FEW_FRAMES, 1), ("many", MANY_FRAMES, REFERENCE_PATHS)):
                harness.set_int("Realtime.GI.SettleFrames", frames)
                harness.set_int("_DEBUG.GI.ReferencePaths", paths)
                images.append(capture_indirect(f"{name}_{run}"))
            few, many = images
            error = np.abs(few - many).mean() / many.mean()
            limit, before = FEW_RAYS_ERRORS[name]
            checks.check(error < limit, f"{name}: {error:.3f} off after {FEW_FRAMES} frames ({before:.3f} without light trees)", f"few rays, {name}")
            set_defaults()
        return action

    def check_normals():
        from py_yapt import vec2, vec3
        load_environment()
        #straight down, because the path tracer shows surfaces black when their normal map turns them away from the camera
        harness._app.get_scene().get_main_camera().getTransform().lookAt(vec3([4.0, 3.0, 0.01]), vec3([4.0, 0.0, 0.0]), vec3([0.0, 1.0, 0.0]))
        harness.set_int("_DEBUG.Accumulation.MaxFrames", NORMALS_FRAMES)
        harness.set_int("Realtime.GI.SettleFrames", NORMALS_FRAMES)
        brightness = []
        for i, tilts in enumerate(NORMAL_TILTS):
            state["material"].setNormalTexture(load_normal_map(tilts), vec2([1.0, 1.0]))
            images = [capture(f"normals_{i}", PATH_TRACER)]
            for mode in ("REFERENCE", "PROBES"):
                harness.set_option("Realtime.GI.Mode", mode)
                images.append(capture(f"normals_{i}_{mode.lower()}", REALTIME))
            brightness.append([to_linear(image).mean() for image in images])
        expected, *images = np.array(brightness).T
        for mode, image in zip(("REFERENCE", "PROBES"), images):
            difference = float(np.abs(image - expected).max() / expected.mean())
            checks.check(difference < MAX_NORMALS_DIFFERENCE, f"normals, {mode}: brightness {np.round(expected, 3)} / {np.round(image, 3)}, {100 * difference:.1f} % off", f"normals, {mode}")
        set_defaults()

    def check_large_floor():
        from py_yapt import vec3
        load_environment(sky_color=(0.5, 0.5, 0.5), floor_scale=LARGE_FLOOR_SCALE)
        harness._app.get_scene().get_main_camera().getTransform().lookAt(vec3([3.0, 2.0, 5.0]), vec3([0.0, 0.0, 0.0]), vec3([0.0, 1.0, 0.0]))
        for mode in ("REFERENCE", "CACHE", "PROBES"):
            harness.set_option("Realtime.GI.Mode", mode)
            view = capture_indirect(f"large_floor_{mode.lower()}")[-WINDOW_SIZE[1] // 3:]
            difference = float(np.abs(view / view.mean(axis=(0, 1)) - 1.0).max())
            checks.check(view.mean() > 0.01 and difference < MAX_LARGE_FLOOR_DIFFERENCE, f"large floor, {mode}: brightness {view.mean():.4f}, pixels at most {100 * difference:.2f} % off", f"large floor, {mode}")

    def check_grooves():
        #a solid block with sharp grooves, one next to the other. Far from the origin, rays start further away from their surface
        from py_yapt import vec3
        from yapt import bending_tube
        load_environment(sky_color=(0.5, 0.5, 0.5))
        edges = np.arange(-GROOVE_COUNT, GROOVE_COUNT + 1)
        x, height, end = edges * GROOVE_WIDTH / 2, (edges % 2) * GROOVE_WIDTH * math.cos(math.radians(30.0)), GROOVE_COUNT * GROOVE_WIDTH / 2
        quads = [[(x0, y0, -end), (x0, y0, end), (x1, y1, end), (x1, y1, -end)] for x0, x1, y0, y1 in zip(x, x[1:], height, height[1:])]
        quads.append([(-end, -GROOVE_WIDTH, -end), (end, -GROOVE_WIDTH, -end), (end, -GROOVE_WIDTH, end), (-end, -GROOVE_WIDTH, end)])
        quads = np.array(quads, dtype=np.float32)
        normals = np.cross(quads[:, 1] - quads[:, 0], quads[:, 2] - quads[:, 0])
        normals /= np.linalg.norm(normals, axis=1, keepdims=True)
        indices = (np.arange(len(quads))[:, None] * 4 + [0, 1, 2, 0, 2, 3]).astype(np.uint32).reshape(-1)
        count = len(quads) * 4
        geometry = bending_tube.Geometry(quads.reshape(-1, 3), np.repeat(normals, 4, axis=0), None, np.zeros((count, 2)), indices, [(0, len(indices), 0)])
        scene = harness._app.get_scene()
        block = scene.create_render_object("gi_test_grooves")
        block.setMesh(bending_tube.create_mesh(harness.renderer, "gi_test_grooves", geometry, False))
        block.setMaterial(state["material"], 0)
        block.getTransform().setTranslation(vec3([GROOVES_X, 1.0, 0.0]))
        scene.get_main_camera().getTransform().lookAt(vec3([GROOVES_X, 2.0, 0.01]), vec3([GROOVES_X, 1.0, 0.0]), vec3([0.0, 1.0, 0.0]))
        harness.wait_for_meshlet_builds()
        harness.set_option("Realtime.GI.Mode", "PROBES")
        view = capture_indirect("grooves")
        #further out, pixels show sides almost edge on. Those have no probe and take the light of a cell, whose rays can still start inside the block
        margin = int(view.shape[1] * (1.0 - GROOVES_VIEW_SHARE) / 2)
        blocks = average_blocks(view[:, margin:-margin])
        darkest = float(blocks.min() / np.median(blocks))
        checks.check(np.median(blocks) > 0.01 and darkest > MIN_GROOVES_BRIGHTNESS, f"grooves: brightness {np.median(blocks):.4f}, darkest block {100 * darkest:.1f} % of it", "grooves")

    def check_view():
        #only white walls without direct light, apart from what is behind the door
        load_interior(LIGHT="ENVIRONMENT", CAMERA="DARK")
        harness.set_float("World.EnvIntensityScale", 40.0)
        lit = capture("view_lit", REALTIME)
        harness.set_option("Realtime.DebugView", "GIIndirect")
        view = to_linear(capture("view_indirect", REALTIME))
        harness.set_option("Realtime.DebugView", "Lit")
        part = np.s_[lit.shape[0] * 2 // 3:, :lit.shape[1] // 3]
        indirect, expected = (view / (1.0 - view))[part].mean(), to_linear(lit)[part].mean() / WHITE_ALBEDO
        checks.check(expected > 0.02 and abs(indirect / expected - 1.0) < 0.01, f"GIIndirect: {indirect:.4f}, the image has {expected:.4f}", "GIIndirect view")

    def check_settle():
        load_interior()
        harness.set_int("_DEBUG.GI.ReferencePaths", 1)
        harness.set_option("Realtime.GI.Mode", "OFF")
        off = capture("settle_off", REALTIME)
        harness.set_option("Realtime.GI.Mode", "REFERENCE")
        settled = capture("settle", REALTIME)
        harness.process_events(1.0)
        checks.check(np.array_equal(settled, harness.grab_frame()), f"the image stays the same after {REFERENCE_FRAMES} frames", "settling")

        harness.set_int("Realtime.GI.SettleFrames", 100000)
        checks.frames_differ("more frames to average")
        harness.set_int("Realtime.GI.SettleFrames", 1)
        singles = []
        for i in range(2):
            state["interior"].set_light_position((-3.0, 2.25, 0.5))
            moved = capture("settle_moved", REALTIME)
            state["interior"].set_light_position((-3.5, 2.25, 0.5))
            singles.append(capture(f"settle_moved_back_{i}", REALTIME))
        noise, change = (get_block_difference(to_linear(image), to_linear(settled)) for image in (singles[0], moved))
        checks.check(change > 2.0 * noise and noise < 0.1, f"one frame is enough to follow a light: {100 * change:.1f} % different, {100 * noise:.1f} % after it moved back", "following a light")
        changed = float((singles[0] != singles[1]).any(axis=2).mean())
        checks.check(changed < MAX_CHANGED_SHARE, f"the first frame after a change is always the same: {100 * changed:.3f} % of the pixels changed", "first frame")

        harness.set_option("Realtime.GI.Mode", "OFF")
        checks.check(np.array_equal(off, capture("settle_off_again", REALTIME)), "OFF shows the same image as before", "OFF after REFERENCE")
        for mode in ("CACHE", "PROBES"):
            start_mode(mode, REFERENCE_FRAMES)
            harness.process_events(0.5)
            harness.set_option("Realtime.GI.Mode", "OFF")
            checks.check(np.array_equal(off, capture(f"settle_off_after_{mode.lower()}", REALTIME)), f"OFF shows the same image as before {mode}", f"OFF after {mode}")
        for mode in ("REFERENCE", "CACHE", "PROBES"):
            check_stop(mode)
        set_defaults()

    def wait_for_line(log, pattern, first_line, timeout_s=15.0):
        """The first group of the first line that matches, None without one."""
        end = time.monotonic() + timeout_s
        while time.monotonic() < end:
            harness.process_events(0.1)
            for line in log.get_lines(first_line):
                match = pattern.search(line)
                if match:
                    return match.group(1)
        return None

    def open_gi_log(name):
        harness.set_option("RenderPipeline", REALTIME)
        harness.set_option("_DEBUG.GI.LogStats", "ON")
        return DebugLog(output_dir / f"{name}_log.txt")

    def close_gi_log(log):
        log.close()
        harness.set_option("_DEBUG.GI.LogStats", "OFF")

    def check_stop(mode):
        from py_yapt import vec3
        log = open_gi_log(f"settle_{mode.lower()}")
        try:
            images = []
            for _ in range(2):
                load_interior()
                first_line = log.count_lines()
                start_mode(mode, REFERENCE_FRAMES)
                stopped = wait_for_line(log, STOPPED, first_line)
                images.append(capture(f"settle_{mode.lower()}_{len(images)}", REALTIME))
            if stopped is None and not any("Realtime GI:" in line for line in log.get_lines()):
                print(f"  SKIPPED the stop of {mode}: no log lines, is another debug output listener or a debugger running?", flush=True)
                return
            harness.process_events(1.0)
            changes = np.abs(harness.grab_frame().astype(int) - images[1].astype(int)).max(axis=2)
            checks.check(stopped == str(REFERENCE_FRAMES) and changes.max() == 0, f"{mode} stops after {stopped} frames, then {np.count_nonzero(changes)} pixels change, by at most {changes.max()}", f"stop of {mode}")
            difference = get_block_difference(*(to_linear(image) for image in images))
            checks.check(difference < MAX_STARTS_DIFFERENCE, f"two starts of {mode}: blocks {100 * difference:.3f} %", f"two starts of {mode}")

            first_line = log.count_lines()
            state["interior"].light.setColor(vec3([0.4, 0.6, 1.0]))
            restarted, stopped = (wait_for_line(log, pattern, first_line) for pattern in (RESTARTED, STOPPED))
            difference = get_block_difference(to_linear(capture(f"settle_{mode.lower()}_color", REALTIME)), to_linear(images[1]))
            checks.check(restarted == "lights" and stopped == str(REFERENCE_FRAMES) and difference > 0.1, f"{mode} runs again after a light changed ({restarted}), for {stopped} frames: blocks {100 * difference:.1f} % different", f"{mode} after a changed light")
        finally:
            close_gi_log(log)

    def check_restart():
        from py_yapt import vec3
        load_interior()
        scene, resources, interior = harness._app.get_scene(), harness._app.get_resources(), state["interior"]
        transform = scene.get_main_camera().getTransform()
        position = transform.getTranslation()
        material = harness.renderer.createMaterial("gi_test_restart")
        width, height = WINDOW_SIZE
        log = open_gi_log("restart")

        def switch_pipelines():
            harness.set_option("RenderPipeline", PATH_TRACER)
            harness.process_events(0.3)
            harness.set_option("RenderPipeline", REALTIME)

        changes = (
            ("nothing", None, lambda: None),
            ("the same camera position", None, lambda: transform.setTranslation(position)),
            ("a budget", None, lambda: harness.set_int("Realtime.GI.Probes.UpdateBudget", 4096)),
            ("the camera", "the camera", lambda: transform.setTranslation(vec3([position.x + 0.01, position.y, position.z]))),
            ("the door", "render objects", lambda: interior.set_door(0.9)),
            ("the light", "lights", lambda: interior.set_light_position((-3.0, 2.25, 0.5))),
            ("a new mesh", "meshes", lambda: resources.load_meshes_from_path("models/bunny.glb")),
            ("a material", "materials", lambda: material.setRoughness(0.25)),
            ("a new texture", "textures", lambda: state.update(texture=load_color((0.123, 0.456, 0.789)))),
            ("the sky", "the environment", lambda: harness.set_float("World.EnvIntensityScale", 0.25)),
            ("the size of the cells", "settings", lambda: harness.set_float("Realtime.GI.Cache.CellScale", 0.05)),
            ("the mode", "the mode", lambda: harness.set_option("Realtime.GI.Mode", "CACHE")),
            ("the window", "the render resolution changed", lambda: harness.resize(width - 64, height)),
            ("another pipeline", "first frame of the pipeline", switch_pipelines),
            ("more frames", "more frames to average", lambda: harness.set_int("Realtime.GI.SettleFrames", RESTART_FRAMES + 10)))
        try:
            first_line = log.count_lines()
            start_mode("PROBES", RESTART_FRAMES)
            if wait_for_line(log, STOPPED, first_line) is None:
                lines = any("Realtime GI:" in line for line in log.get_lines())
                checks.check(not lines, "GI never stops" if lines else "SKIPPED the restarts: no log lines, is another debug output listener or a debugger running?", "stop before the restarts")
                return
            for name, expected, action in changes:
                harness.process_events(0.3)
                first_line = log.count_lines()
                action()
                restarted = wait_for_line(log, RESTARTED, first_line, 15.0 if expected else 1.0)
                stopped = wait_for_line(log, STOPPED, first_line) if expected else None
                checks.check(restarted == expected and (stopped is not None) == (expected is not None), f"{name}: {f'runs again ({restarted})' if restarted else 'stays stopped'}", f"restart, {name}")
        finally:
            close_gi_log(log)
            harness.resize(width, height)
        set_defaults()

        #the camera moves a little after a pause
        load_interior()
        place_camera(WALK_INTERVAL)
        start_mode("PROBES", REFERENCE_FRAMES)
        expected = capture_indirect("restart_settled")
        place_camera(0)
        capture_indirect("restart_before")
        errors = []
        for name in ("pause", "fresh"):
            if name == "fresh":
                harness.set_option("Realtime.GI.Mode", "OFF")
                record(harness, [None] * 2)
            frame = record_indirect([lambda: (place_camera(WALK_INTERVAL), harness.set_option("Realtime.GI.Mode", "PROBES"))])[0]
            checks.save(f"restart_{name}", REALTIME, frame)
            errors.append(get_block_difference(to_light(frame), expected))
        checks.check(errors[0] < MAX_RESTART_ERROR_RATIO * errors[1], f"the first frame after a pause: blocks {100 * errors[0]:.2f} %, {100 * errors[1]:.2f} % without a history", "light after a pause")
        check_environment_contents()
        set_defaults()

    def check_environment_contents():
        from py_yapt import ResourceDimension, ResourceFormat, ResourceUsageBits
        load_environment(sky_color=(0.5, 0.5, 0.5))
        size = (8, 4)
        sky = harness.renderer.createTexture("gi_test_sky", ResourceDimension.TEXTURE_2D, ResourceFormat.RGBA16_SFLOAT,
                                             ResourceUsageBits.COPY_DESTINATION | ResourceUsageBits.SAMPLED_TEXTURE, *size, 1, 1)

        def fill(brightness):
            pixels = np.full((size[1], size[0], 4), brightness, dtype=np.float16)
            sky.upload(0, 0, 1, 1, size[0] * 8, pixels.ctypes.data, 0)

        fill(0.2)
        harness.renderer.getRendererVariable("World.Skycube").setTexture(sky)
        start_mode("PROBES", REFERENCE_FRAMES)
        before = capture_indirect("restart_sky_before")[-WINDOW_SIZE[1] // 3:].mean()
        fill(0.4)
        harness.process_events(0.5)
        after = capture_indirect("restart_sky_after")[-WINDOW_SIZE[1] // 3:].mean()
        checks.check(before > 0.01 and abs(after / before - 2.0) < MAX_DOUBLED_SKY_DIFFERENCE, f"new contents of the environment texture, twice as bright: the floor gets {after / before:.3f} times the light", "new contents of the environment texture")

    def start_mode(mode, settle_frames=CACHE_FRAMES):
        """With an empty cache."""
        harness.set_option("Realtime.GI.Mode", "OFF")
        record(harness, [None] * 2)
        harness.set_int("Realtime.GI.SettleFrames", settle_frames)
        harness.set_option("Realtime.GI.Mode", mode)

    def read_cache_stats(log, first_line):
        matches = [CACHE_STATS.search(line) for line in log.get_lines(first_line)]
        return [dict(zip(CACHE_STATS_NAMES, map(int, match.groups()))) for match in matches if match]

    def read_probe_stats(log, first_line):
        matches = [PROBE_STATS.search(line) for line in log.get_lines(first_line)]
        return [dict(zip(PROBE_STATS_NAMES, map(int, match.groups()))) for match in matches if match]

    def check_no_cell_twice(name, stats, max_without_room=0):
        duplicates, without_room = (sum(line[key] for line in stats) for key in ("duplicates", "no_room"))
        checks.check(duplicates == 0 and without_room <= max_without_room, f"{name}: {duplicates} cells exist twice, {without_room} requests found their bucket full", f"{name}, table")

    def compare_cache_with_reference(name):
        expected = to_linear(capture(f"{name}_reference", REALTIME))
        start_mode("CACHE")
        image = to_linear(capture(name, REALTIME))
        mean, difference = image.mean() / expected.mean() - 1.0, get_block_difference(image, expected)
        checks.check(abs(mean) < MAX_CACHE_MEAN_DIFFERENCE and difference < MAX_CACHE_BLOCK_DIFFERENCE,
                     f"{name}: mean {expected.mean():.4f} / {image.mean():.4f}, {100 * mean:+.2f} %, blocks {100 * difference:.2f} %", name)

    def check_cache(light, camera):
        def action():
            load_interior(LIGHT=light, CAMERA=camera)
            #the cells only see the small map
            harness.set_option("_DEBUG.GI.ReferenceEnvironment", "AVERAGED")
            name = f"cache_{light.lower()}_{camera.lower()}"
            compare_cache_with_reference(name)
            harness.set_option("Realtime.DebugView", "GICells")
            cells = capture(f"{name}_cells", REALTIME)
            missing = float((cells == (255, 0, 0)).all(axis=2).mean())
            checks.check(missing == 0.0 and len(np.unique(cells.reshape(-1, 3), axis=0)) > 1000, f"{name}: {100 * missing:.3f} % of the pixels have no cell", f"{name}, cells")
            set_defaults()
        return action

    def check_probes(light, camera):
        def action():
            if light == "OUTDOORS":
                load_environment()
            else:
                load_interior(LIGHT=light, CAMERA=camera)
            harness.set_option("_DEBUG.GI.ReferenceEnvironment", "AVERAGED")
            name = "_".join(filter(None, ("probes", light.lower(), camera.lower())))
            expected = to_linear(capture(f"{name}_reference", REALTIME))
            start_mode("PROBES", PROBES_FRAMES[0])
            errors = []
            for frames in PROBES_FRAMES:
                #the averages go on
                harness.set_int("Realtime.GI.SettleFrames", frames)
                image = to_linear(capture(f"{name}_{frames}", REALTIME))
                errors.append((image.mean() / expected.mean() - 1.0, get_block_difference(image, expected)))
            mean, difference = errors[-1]
            text = ", ".join(f"{100 * m:+.2f} % / {100 * d:.2f} %" for m, d in errors)
            checks.check(abs(mean) < MAX_PROBES_MEAN_DIFFERENCE and difference < MAX_PROBES_BLOCK_DIFFERENCE, f"{name}: mean / blocks after {', '.join(map(str, PROBES_FRAMES))} frames: {text}", name)
            set_defaults()
        return action

    def check_probe_spacing():
        load_interior()
        expected = to_linear(capture("spacing_reference", REALTIME))
        for option, spacing in PROBE_SPACINGS:
            harness.set_option("Realtime.GI.Probes.Spacing", option)
            start_mode("PROBES", REFERENCE_FRAMES)
            difference = get_block_difference(to_linear(capture(f"spacing_{option}", REALTIME)), expected)
            harness.set_option("Realtime.DebugView", "GIProbes")
            view = capture(f"spacing_{option}_probes", REALTIME)
            harness.set_option("Realtime.DebugView", "Lit")
            red, green, blue = (view[..., i] for i in range(3))
            missing = float(((red == 255) & (green == 0) & (blue == 0)).mean())
            probes, tiles = int(find_probes(view).sum()), math.prod(-(-size // spacing) for size in view.shape[:2])
            checks.check(missing == 0.0 and probes == tiles and difference < MAX_PROBES_BLOCK_DIFFERENCE,
                         f"spacing {option}: {probes} probes in {tiles} tiles, {100 * missing:.2f} % without one, blocks {100 * difference:.2f} %", f"spacing {option}")
        set_defaults()

    def find_probes(view):
        """The pixels of the probes in the GIProbes view."""
        return (view[..., 0] == 255) & (view[..., 1] > 0) & (view[..., 2] == 0)

    def count_probes(view, size):
        """Per block of size x size pixels, those at the right and bottom edge can be smaller."""
        probes = find_probes(view)
        padded = np.pad(probes, [(0, -length % size) for length in probes.shape])
        return padded.reshape(padded.shape[0] // size, size, padded.shape[1] // size, size).sum(axis=(1, 3))

    def place_camera_in(room):
        from py_yapt import vec3
        position, target = {"BRIGHT": ((-5.75, 1.75, 0.0), (0.0, 1.0, 0.0)), "DARK": ((5.5, 1.75, 1.75), (0.0, 1.0, -0.5))}[room]
        harness._app.get_scene().get_main_camera().getTransform().lookAt(vec3(list(position)), vec3(list(target)), vec3([0.0, 1.0, 0.0]))

    def check_cut():
        #with a closed door the cameras see no common surfaces, whose probes would stay
        load_interior(DOOR_OPENING=0.0)
        jump = [lambda: place_camera_in("DARK")] + [None] * (CUT_FRAMES[-1] - 1)
        harness.set_int("Realtime.GI.Probes.UpdateBudget", CUT_BUDGET)
        start_mode("PROBES", REFERENCE_FRAMES)
        capture("cut_before", REALTIME)
        harness.set_option("Realtime.DebugView", "GIProbes")
        views = record(harness, jump[:CUT_FRAMES[3]])
        areas, quarters, tiles = (count_probes(views[0], size).size for size in (AREA_SIZE, AREA_SIZE // 2, 8))
        tolerance = MAX_CUT_PROBES_DIFFERENCE * tiles
        expected = areas
        for i, view in enumerate(views):
            checks.save(f"cut_probes_{i + 1}", REALTIME, view)
            probes = int(find_probes(view).sum())
            #smallest number of probes in the areas, in their quarters from the second frame on
            fewest = int(count_probes(view, AREA_SIZE if i == 0 else AREA_SIZE // 2).min())
            checks.check(fewest >= 1 and expected - tolerance <= probes <= expected + tolerance, f"cut, frame {i + 1}: {probes} probes, expected {expected}, at least {fewest} per {'area' if i == 0 else 'quarter of an area'}", f"probes in frame {i + 1} after a cut")
            expected = quarters if i == 0 else min(expected + CUT_BUDGET, tiles)

        set_defaults()
        state["interior"].set_door(1.0)
        place_camera_in("BRIGHT")
        start_mode("PROBES", REFERENCE_FRAMES)
        capture_indirect("cut_before_errors")
        frames = record_indirect(jump)
        settled = capture_indirect("cut_settled")
        errors = []
        for frame in CUT_FRAMES:
            checks.save(f"cut_{frame}", REALTIME, frames[frame - 1])
            errors.append(get_block_difference(to_light(frames[frame - 1]), settled))
        falls = all(after < MAX_CUT_ERROR_RISE * before for before, after in zip(errors, errors[1:]))
        checks.check(falls and errors[0] < MAX_CUT_ERRORS[0] and errors[-1] < MAX_CUT_ERRORS[1],
                     f"cut: blocks after {', '.join(map(str, CUT_FRAMES))} frames: {', '.join(f'{100 * error:.2f}' for error in errors)} %", "error after a cut")
        set_defaults()

    def check_probe_budget():
        load_interior()
        harness.set_option("RenderPipeline", REALTIME)
        harness.set_option("_DEBUG.GI.LogStats", "ON")
        log = DebugLog(output_dir / "probe_budget_log.txt")
        rooms = [lambda room=room: place_camera_in(room) for room in ("DARK", "BRIGHT")]
        try:
            for budget in PROBE_BUDGETS:
                harness.set_int("Realtime.GI.Probes.UpdateBudget", budget)
                #the requests of a still image are more than the largest budget
                start_mode("PROBES", 100000)
                harness.process_events(1.0)
                first_line = log.count_lines()
                record(harness, rooms * (JUMP_FRAMES // 2))
                harness.process_events(1.0)
                stats = read_probe_stats(log, first_line)
                if not stats:
                    print("  SKIPPED probe budget: no log lines, is another debug output listener or a debugger running?", flush=True)
                    continue
                updates, requests = (max(line[key] for line in stats) for key in ("updates", "requests"))
                checks.check(updates == budget and requests > budget, f"probe budget {budget}: at most {updates} updates and {requests} requests in {sum(line['frames'] for line in stats)} frames", f"probe budget {budget}")
        finally:
            log.close()
            harness.set_option("_DEBUG.GI.LogStats", "OFF")
            set_defaults()

    def check_small_budget():
        load_interior()
        harness.set_int("Realtime.GI.Probes.UpdateBudget", SMALL_BUDGET)
        harness.set_int("Realtime.GI.Cache.UpdateBudget", SMALL_BUDGET)
        harness.set_output(denoise=False, tonemap=False, exposure=1.0)
        harness.set_option("RenderPipeline", REALTIME)
        harness.set_option("Realtime.DebugView", "GIIndirect")
        start_mode("PROBES", 100000)
        harness.process_events(SMALL_BUDGET_SECONDS)
        view = harness.grab_frame()
        checks.save("small_budget", REALTIME, view)
        black = float((view == 0).all(axis=2).mean())
        checks.check(black == 0.0, f"budgets of {SMALL_BUDGET}: {100 * black:.3f} % of the pixels are black after {SMALL_BUDGET_SECONDS:g} seconds", "smallest budgets")
        set_defaults()

    def place_camera(frame):
        from py_yapt import vec3
        x, yaw = -2.0 + WALK_STEP * frame, WALK_TURN * math.sin(2.0 * math.pi * frame / WALK_FRAMES)
        harness._app.get_scene().get_main_camera().getTransform().lookAt(vec3([x, 1.6, 0.1]), vec3([x + math.cos(yaw), 1.45, 0.1 + math.sin(yaw)]), vec3([0.0, 1.0, 0.0]))

    def record_indirect(actions, shown=None):
        harness.set_output(denoise=False, tonemap=False, exposure=1.0)
        harness.set_option("Realtime.DebugView", "GIIndirect")
        frames = record(harness, actions, shown)
        harness.set_option("Realtime.DebugView", "Lit")
        return frames

    def to_light(view):
        view = to_linear(view)
        return view / np.maximum(1.0 - view, 0.005)

    def check_walk():
        load_interior()
        place_camera(0)
        start_mode("PROBES", REFERENCE_FRAMES)
        shown = range(WALK_INTERVAL - 1, WALK_FRAMES, WALK_INTERVAL)
        settled = {}
        for frame in (*shown, 0):
            place_camera(frame)
            settled[frame] = capture_indirect(f"walk_{frame}_settled")

        harness.set_option("_DEBUG.GI.LogStats", "ON")
        log = DebugLog(output_dir / "walk_log.txt")
        try:
            harness.process_events(1.0)
            first_line = log.count_lines()
            frames = record_indirect([lambda frame=frame: place_camera(frame) for frame in range(WALK_FRAMES)])
            harness.process_events(1.0)
            stats = read_probe_stats(log, first_line)
        finally:
            log.close()
            harness.set_option("_DEBUG.GI.LogStats", "OFF")
        for frame in shown:
            checks.save(f"walk_{frame}", REALTIME, frames[frame])
        errors = [get_block_difference(to_light(frames[frame]), settled[frame]) for frame in shown]
        limit, before = WALK_ERRORS
        checks.check(np.mean(errors) < limit, f"walk: blocks {100 * np.mean(errors):.2f} % ({100 * before:.2f} % without history), {', '.join(f'{100 * error:.2f}' for error in errors)}", "walk")
        if stats:
            tiles = math.prod(-(-size // 8) for size in harness.render_size())
            new, most = sum(line["new"] for line in stats), max(line["most_new"] for line in stats)
            checks.check(0 < new < MAX_NEW_PROBES_SHARE * tiles * WALK_FRAMES, f"walk: {new / WALK_FRAMES:.0f} new probes per frame, at most {most}, for {tiles} tiles", "new probes during the walk")
        else:
            print("  SKIPPED new probes: no log lines, is another debug output listener or a debugger running?", flush=True)

        #GI is off in the frame of a jump
        last = shown[-1]
        errors = []
        for name, first in (("gap", 0), ("fresh", last)):
            place_camera(first)
            harness.set_option("Realtime.GI.Mode", "PROBES")
            capture_indirect(f"walk_{name}_before")
            actions = [lambda: harness.set_option("Realtime.GI.Mode", "OFF"), lambda: place_camera(last), None, lambda: harness.set_option("Realtime.GI.Mode", "PROBES")]
            frame = record_indirect(actions)[-1]
            checks.save(f"walk_{name}", REALTIME, frame)
            errors.append(get_block_difference(to_light(frame), settled[last]))
        checks.check(errors[0] < MAX_GAP_ERROR_RATIO * errors[1], f"the first frame after GI was off: blocks {100 * errors[0]:.2f} % after a jump, {100 * errors[1]:.2f} % without one", "jump while GI is off")
        set_defaults()

    def check_moving_objects():
        clear_scene()
        motion = harness.load_scene(SCRIPTS_DIR / "examples" / "load_motion_test_scene.py", {"SPEED = 1": "SPEED = 0"})["motion_scene"]
        start_mode("PROBES", REFERENCE_FRAMES)
        capture_indirect("moving_objects_start")
        frames = record_indirect([lambda frame=frame: motion.place(frame) for frame in range(MOVING_OBJECTS_FRAMES[-1] + 1)])
        errors = []
        for frame in MOVING_OBJECTS_FRAMES:
            checks.save(f"moving_objects_{frame}", REALTIME, frames[frame])
            motion.place(frame)
            errors.append(get_block_difference(to_light(frames[frame]), capture_indirect(f"moving_objects_{frame}_settled")))
        limit, before = MOVING_OBJECTS_ERRORS
        checks.check(np.mean(errors) < limit, f"moving objects: blocks {100 * np.mean(errors):.2f} % ({100 * before:.2f} % without history), {', '.join(f'{100 * error:.2f}' for error in errors)}", "moving objects")
        harness._app.remove_tick_listener(motion.tick)
        set_defaults()

    def check_turn():
        load_interior()
        start_mode("CACHE")
        before = to_linear(capture("turn_before", REALTIME))
        transform = harness._app.get_scene().get_main_camera().getTransform()
        orientation = transform.getOrientation()

        def turn_away():
            from py_yapt import vec3
            transform.lookAt(vec3([-5.75, 1.75, 0.0]), vec3([-10.0, 1.75, 0.0]), vec3([0.0, 1.0, 0.0]))

        #no stop while the camera is away
        harness.set_int("Realtime.GI.SettleFrames", 100000)
        harness.set_option("_DEBUG.GI.LogStats", "ON")
        log = DebugLog(output_dir / "turn_log.txt")
        try:
            frames = record(harness, [turn_away] + [None] * (TURN_FRAMES - 1) + [lambda: transform.setOrientation(orientation)])
            first_line = log.count_lines()
            harness.process_events(1.5)
            stats = read_cache_stats(log, first_line)
        finally:
            log.close()
            harness.set_option("_DEBUG.GI.LogStats", "OFF")
        checks.save("turn_away", REALTIME, frames[-2])
        checks.save("turn_after", REALTIME, frames[-1])
        after = to_linear(frames[-1])
        away, mean = (to_linear(frame).mean() / before.mean() - 1.0 for frame in frames[-2:])
        checks.check(abs(mean) < MAX_TURN_MEAN_DIFFERENCE and get_block_difference(to_linear(frames[-2]), before) > 0.1,
                     f"turning back after {TURN_FRAMES} frames: mean {before.mean():.4f} / {after.mean():.4f}, {100 * mean:+.2f} %, blocks {100 * get_block_difference(after, before):.2f} %", "turning back")
        if stats:
            new, cells = sum(line["new"] for line in stats), stats[-1]["cells"]
            checks.check(new < MAX_NEW_CELLS_SHARE * cells, f"turning back: {new} new cells, {cells} in total", "new cells after turning back")
            check_no_cell_twice("turning back", stats)
        else:
            print("  SKIPPED new cells: no log lines, is another debug output listener or a debugger running?", flush=True)
        set_defaults()

    def check_leak(mode):
        def load(camera, door):
            load_interior(CAMERA=camera, DOOR_OPENING=door)
            light = state["interior"].light
            light.setIntensity(light.getIntensity() * LEAK_LIGHT_SCALE)
            start_mode(mode, REFERENCE_FRAMES)

        def action():
            name = f"leak_{mode.lower()}"
            load("BRIGHT", 1.0)
            bright = capture_indirect(f"{name}_bright").mean()
            load("DARK", 0.0)
            sealed = capture_indirect(f"{name}_sealed").max()
            checks.check(sealed == 0.0, f"{mode} behind a closed door: at most {sealed:.5f}, in the bright room {bright:.4f}", f"leak, {mode}")
            load("DARK", 1.0)
            open_door = capture_indirect(f"{name}_open").mean()
            harness.set_int("Realtime.GI.SettleFrames", FADE_FRAMES)
            state["interior"].set_door(0.0)
            faded = capture_indirect(f"{name}_faded").mean()
            checks.check(open_door > 5.0 * MAX_LEAK * bright and faded < MAX_LEAK * bright,
                         f"{mode} in the dark room {open_door:.4f}, {faded:.5f} when the door was closed for {FADE_FRAMES} frames", f"fading light, {mode}")
            set_defaults()
        return action

    def check_fading(name, actions, shown, limits):
        """How much of the light that the last of the actions changes is left, by the frames since then."""
        start_mode("PROBES", REFERENCE_FRAMES)
        before = average_blocks(capture_indirect(f"{name}_before"))
        frames = record_indirect(actions + [None] * (shown[-1] - 1), [len(actions) + frame - 2 for frame in shown])
        after = average_blocks(capture_indirect(f"{name}_after"))
        left = {}
        for frame, image in zip(shown, frames):
            checks.save(f"{name}_{frame}", REALTIME, image)
            left[frame] = float(np.abs(average_blocks(to_light(image)) - after).mean() / np.abs(before - after).mean())
        checks.check(all(left[frame] < limit for frame, limit in limits.items()), f"{name}: left after some frames: {', '.join(f'{frame}: {100 * share:.1f} %' for frame, share in left.items())}", name)

    def check_light_off():
        load_interior()
        check_fading("light_off", [lambda: state["interior"].light.setIntensity(0.0)], LIGHT_OFF_FRAMES, LIGHT_OFF_LIMITS)
        load_interior(LIGHT="EMISSIVE")

        def delete_light():
            harness._app.get_scene().destroy_object(state["interior"].light)
            state["interior"].light = None
        check_fading("emitter_deleted", [delete_light], LIGHT_OFF_FRAMES, LIGHT_OFF_LIMITS)
        set_defaults()

    def check_door():
        load_interior(CAMERA="DARK")
        steps = [lambda step=step: state["interior"].set_door(1.0 - step / DOOR_STEPS) for step in range(1, DOOR_STEPS + 1)]
        check_fading("door", steps, DOOR_FRAMES, DOOR_LIMITS)
        set_defaults()

    def check_calm():
        load_interior(MOVING_OBJECT=True)
        start_mode("PROBES", REFERENCE_FRAMES)
        harness.set_option("RenderPipeline", REALTIME)
        harness.process_events(4.0)
        frames = record_indirect([None] * CALM_FRAMES)
        harness._app.remove_tick_listener(state["interior"].tick)
        checks.save("calm", REALTIME, frames[-1])
        images = [to_light(frame) for frame in frames]
        differences = np.array([np.abs(a - b) for a, b in zip(images, images[1:])]) / np.mean(images)
        blocks = average_blocks(differences.mean(axis=0))
        checks.check(0.0 < differences.mean() < MAX_CALM_DIFFERENCE, f"calm: pixels change by {100 * differences.mean():.3f} % between frames, {100 * blocks.max():.3f} % in the worst block", "calm")
        set_defaults()

    def check_changes():
        from py_yapt import vec3
        scene, resources = harness._app.get_scene(), harness._app.get_resources()
        material = harness.renderer.createMaterial("gi_test_change")
        harness.set_option("RenderPipeline", REALTIME)
        harness.set_option("_DEBUG.GI.LogStats", "ON")
        log = DebugLog(output_dir / "changes_log.txt")

        def count(name, expected, *actions):
            harness.process_events(0.3)
            first_line = log.count_lines()
            record(harness, [*actions, None, None])
            harness.process_events(0.6)
            lines = log.get_lines(first_line)
            new = [int(match.group(1)) for match in map(CHANGE_STATS.search, lines) if match]
            if not any("Realtime GI:" in line for line in lines):
                print(f"  SKIPPED {name}: no log lines, is another debug output listener or a debugger running?", flush=True)
                return
            checks.check(sum(new) == expected, f"changes, {name}: {sum(new)} announced, expected {expected}", f"changes, {name}")

        def start():
            harness.set_float("Realtime.Lights.LuminanceCutoff", 0.01)
            start_mode("PROBES", 100000)
            harness.process_events(1.0)

        try:
            load_interior()
            start()
            light = state["interior"].light
            intensity, position = light.getIntensity(), [-3.5, 2.25, 0.5]
            count("nothing", 0)
            count("one percent brighter", 0, lambda: light.setIntensity(1.01 * intensity))
            count("another two percent brighter", 2, lambda: light.setIntensity(1.03 * intensity))
            count("light moves a little", 0, lambda: state["interior"].set_light_position([position[0] + 0.05, *position[1:]]))
            count("light moves", 2, lambda: state["interior"].set_light_position([position[0] + 0.5, *position[1:]]))
            count("the same position again", 0, lambda: state["interior"].set_light_position([position[0] + 0.5, *position[1:]]))

            def create_object():
                sphere = scene.create_render_object("gi_test_change")
                sphere.setMesh(resources.load_meshes_from_path("models/Sphere.glb")[0][0][0])
                sphere.setMaterial(material, 0)
                sphere.getTransform().setTranslation(vec3([-2.0, 1.5, 0.0]))
                sphere.getTransform().setScale(vec3(0.3))
                state["sphere"] = sphere
            count("object created", 1, create_object)
            count("object moves", 0, lambda: state["sphere"].getTransform().setTranslation(vec3([-2.5, 1.5, 0.0])))
            count("object deleted", 1, lambda: scene.destroy_object(state.pop("sphere")))

            load_interior(LIGHT="EMISSIVE")
            start()
            count("emissive object moves", 2, lambda: state["interior"].set_light_position([-3.0, 2.0, 0.0]))

            load_interior(LIGHT="ENVIRONMENT")
            start()
            count("environment", 2, lambda: harness.set_float("World.EnvIntensityScale", 0.5))

            clear_scene()
            harness.load_scene(SCRIPTS_DIR / "examples" / "load_many_lights_scene.py", {})
            start()
            lights = [obj for obj in scene.get_all_objects_list() if hasattr(obj, "setIntensity")]
            middle = len(lights) // 2
            count(f"one of {len(lights)} lights deleted", 1, lambda: scene.destroy_object(lights.pop(middle)))
            lights.clear()
        finally:
            log.close()
            harness.set_option("_DEBUG.GI.LogStats", "OFF")
            set_defaults()

    def check_random():
        from random_interior import RandomInterior
        load_interior()
        harness.set_option("RenderPipeline", REALTIME)
        harness.process_events(0.3)
        harness.set_int("Realtime.GI.Probes.UpdateBudget", RANDOM_PROBE_BUDGET)
        harness.set_int("Realtime.GI.Cache.UpdateBudget", RANDOM_CACHE_BUDGET)
        changes = state["random"] = RandomInterior(harness, state["interior"], RANDOM_SEED, RANDOM_PARTS * RANDOM_FRAMES)
        log = open_gi_log("random")
        errors = []
        try:
            first_line = log.count_lines()
            start_mode("PROBES", REFERENCE_FRAMES)
            for part in range(RANDOM_PARTS):
                record(harness, [changes.change] * (RANDOM_FRAMES - 1) + [changes.finish])
                images = [capture_indirect(f"random_{part}")]
                start_mode("PROBES", REFERENCE_FRAMES)
                images.append(capture_indirect(f"random_{part}_fresh"))
                errors.append(get_block_difference(*images))
            probes, cells = read_probe_stats(log, first_line), read_cache_stats(log, first_line)
        finally:
            close_gi_log(log)
        print(f"         {RANDOM_PARTS * RANDOM_FRAMES} random frames: {', '.join(f'{count} {name}' for name, count in changes.changes.items())}", flush=True)
        checks.check(max(errors) < MAX_RANDOM_DIFFERENCE, f"random changes, settled and a fresh start: blocks {', '.join(f'{100 * error:.2f}' for error in errors)} %", "random changes")
        if probes and cells:
            updates, requests, cell_updates, cell_requests = (max(line[key] for line in stats) for stats in (probes, cells) for key in ("updates", "requests"))
            checks.check(updates == RANDOM_PROBE_BUDGET and cell_updates == RANDOM_CACHE_BUDGET, f"random changes: at most {updates} of {requests} probes and {cell_updates} of {cell_requests} cells updated per frame", "budgets with random changes")
            check_no_cell_twice("random changes", cells, MAX_RANDOM_WITHOUT_ROOM)
        else:
            print("  SKIPPED budgets with random changes: no log lines, is another debug output listener or a debugger running?", flush=True)
        changes.clear()
        set_defaults()

    def check_cache_budget():
        load_interior()
        expected = to_linear(capture("budget_reference", REALTIME))
        harness.set_option("_DEBUG.GI.LogStats", "ON")
        log = DebugLog(output_dir / "budget_log.txt")
        try:
            for budget, cell_scale in CACHE_BUDGETS:
                harness.set_option("Realtime.GI.Mode", "OFF")
                load_interior()
                harness.set_float("Realtime.GI.Cache.CellScale", cell_scale)
                harness.set_int("Realtime.GI.Cache.UpdateBudget", budget)
                harness.process_events(0.5)
                first_line = log.count_lines()
                start_mode("CACHE")
                image = to_linear(capture(f"budget_{budget}", REALTIME))
                harness.process_events(0.5)
                stats = read_cache_stats(log, first_line)
                if not stats:
                    print("  SKIPPED budget: no log lines, is another debug output listener or a debugger running?", flush=True)
                    continue
                updates, requests = (max(line[key] for line in stats) for key in ("updates", "requests"))
                checks.check(updates == budget and requests > budget, f"budget {budget}: at most {updates} updates and {requests} requests in {sum(line['frames'] for line in stats)} frames", f"budget {budget}")
                check_no_cell_twice(f"budget {budget}", stats)
                if budget > 64:
                    difference = get_block_difference(image, expected)
                    checks.check(difference < MAX_CACHE_BLOCK_DIFFERENCE, f"budget {budget}: blocks {100 * difference:.2f} %", f"image with budget {budget}")
        finally:
            log.close()
            harness.set_option("_DEBUG.GI.LogStats", "OFF")
            set_defaults()

    steps = [(set_defaults, 0.0)]
    if "reference" in cases:
        steps += [(check_light(light), 0.0) for light in ("POINT", "SPOT", "SUN", "EMISSIVE")]
    if "few_rays" in cases:
        steps += [(check_few_rays(name), 0.0) for name in FEW_RAYS_ERRORS]
    if "cache" in cases:
        steps += [(check_cache(light, camera), 0.0) for light, camera in CACHE_CASES]
    if "probes" in cases:
        steps += [(check_probes(light, camera), 0.0) for light, camera in PROBES_CASES]
    if "leak" in cases:
        steps += [(check_leak(mode), 0.0) for mode in ("CACHE", "PROBES")]
    steps += [(check, 0.0) for case, check in (("environment", check_environment), ("environment_average", check_environment_average), ("normals", check_normals), ("large_floor", check_large_floor), ("grooves", check_grooves), ("view", check_view), ("settle", check_settle), ("restart", check_restart),
                                                    ("probe_spacing", check_probe_spacing), ("cut", check_cut), ("probe_budget", check_probe_budget), ("small_budget", check_small_budget), ("walk", check_walk), ("moving_objects", check_moving_objects), ("turn", check_turn), ("light_off", check_light_off), ("door", check_door), ("calm", check_calm), ("changes", check_changes), ("random", check_random), ("cache_budget", check_cache_budget)) if case in cases]
    return checks.run(steps + [(state.clear, 0.0)])


if __name__ == "__main__":
    sys.exit(main())
