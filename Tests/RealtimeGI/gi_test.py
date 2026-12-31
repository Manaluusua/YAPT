"""Checks the indirect light of the realtime pipeline.

  - reference: Realtime.GI.Mode REFERENCE shows the same image as BPT_WITH_NEE in the interior scene, with every type of light
  - environment: the same for a white sphere on a white floor below an environment map, which is also what pixels without a surface show
  - environment_average: the small averaged environment map lights the floor like the full one, apart from what its size explains
  - few_rays: how far REFERENCE is off after 16 frames with one path, with a small emissive sphere and with 600 lights
  - normals: the floor is as bright as in BPT_WITH_NEE with normal maps that tilt it to four sides, which needs the direction of the light
  - view: the debug view GIIndirect shows the light that the image is made of
  - settle: the image stops changing after Realtime.GI.SettleFrames, starts again when something changes, and is the same again after OFF
  - cache: the world cache (CACHE) shows the light of REFERENCE after many frames, and every pixel has a cell
  - turn: the light is still there when the camera turns away for a second and back, without new cells
  - leak: no light gets through walls and a closed door, and what was in the room before fades within two seconds
  - cache_budget: no frame updates more cells than Realtime.GI.Cache.UpdateBudget, and with a small one every cell gets its turn

    python Tests/RealtimeGI/gi_test.py --bin-dir Build/SmokeTest/All/Bin/Debug --backend Vulkan
"""

import gc
import math
import re
import sys
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "Animation"))

from image_checks import REALTIME, DebugLog, ImageChecks, parse_args, record

CASES = ("reference", "environment", "environment_average", "few_rays", "normals", "view", "settle", "cache", "turn", "leak", "cache_budget")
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

WHITE_ALBEDO = 0.7

CACHE_FRAMES = 1000
MAX_CACHE_BLOCK_DIFFERENCE = 0.05
MAX_CACHE_MEAN_DIFFERENCE = 0.02
CACHE_CASES = (("POINT", "BRIGHT"), ("POINT", "DARK"), ("SPOT", "BRIGHT"), ("SUN", "BRIGHT"), ("EMISSIVE", "BRIGHT"), ("ENVIRONMENT", "BRIGHT"))
#less than GI_CACHE_RETENTION_FRAMES
TURN_FRAMES = 60
MAX_TURN_MEAN_DIFFERENCE = 0.03
MAX_NEW_CELLS_SHARE = 0.01
#of the light in the bright room, after the door was closed for FADE_FRAMES
MAX_LEAK = 0.005
FADE_FRAMES = 120
#so that the smallest value of the view is far below MAX_LEAK
LEAK_LIGHT_SCALE = 20.0
#budget and Realtime.GI.Cache.CellScale. The last ones need more updates than the budget has
CACHE_BUDGETS = ((64, 0.04), (1024, 0.04), (16384, 0.02))
CACHE_STATS = re.compile(r"Realtime GI: (\d+) cells, in the last (\d+) frames (\d+) new, (\d+) removed, at most (\d+) requests and (\d+) updates per frame, light up to (\d+) frames old, (\d+) without room, (\d+) duplicates")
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
        defaults = {"LIGHT": "POINT", "CAMERA": "BRIGHT", "LIGHT_RADIUS": 0.1, "DOOR_OPENING": 1.0}
        replacements = {f"{name} = {defaults[name]!r}".replace("'", '"'): f"{name} = {value!r}" for name, value in constants.items()}
        state["interior"] = harness.load_scene(SCRIPTS_DIR / "examples" / "load_interior_gi_scene.py", replacements)["interior"]

    def load_normal_map(tilts):
        from PySide6.QtCore import QBuffer, QIODevice
        from PySide6.QtGui import QColor, QImage
        image = QImage(8, 8, QImage.Format.Format_RGBA8888)
        x, y = (math.sin(math.radians(tilt)) for tilt in tilts)
        image.fill(QColor(*(round(127.5 + 127.5 * v) for v in (x, y, math.sqrt(1.0 - x * x - y * y)))))
        buffer = QBuffer()
        buffer.open(QIODevice.OpenModeFlag.WriteOnly)
        image.save(buffer, "PNG")
        resources = harness._app.get_resources()
        return resources.load_texture_2D(resources.store_embedded_image(bytes(buffer.data())), "R8G8B8A8_UNORM")

    def load_environment():
        clear_scene()
        from py_yapt import Material, vec3
        renderer, scene, resources = harness.renderer, harness._app.get_scene(), harness._app.get_resources()
        material = renderer.createMaterial("gi_test_white")
        material.setFromMaterialPreset(Material.MaterialPreset.PLASTIC)
        material.setAlbedo(vec3(WHITE_ALBEDO))
        material.setSpecularAmount(0.0)
        material.setRoughness(1.0)
        state["material"] = material
        for name, path, position, scale in (("floor", "models/plane.glb", (0, 0, 0), 20.0), ("sphere", "models/Sphere.glb", (0, 1, 0), 1.0)):
            obj = scene.create_render_object(f"gi_test_{name}")
            obj.setMesh(resources.load_meshes_from_path(path)[0][0][0])
            obj.setMaterial(material, 0)
            obj.getTransform().setTranslation(vec3([float(v) for v in position]))
            obj.getTransform().setScale(vec3(scale))
        renderer.getRendererVariable("World.Skycube").setTexture(resources.load_texture_2D("textures/envmaps/photo_studio_loft_hall_4k.exr", "R16G16B16A16_SFLOAT"))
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
            brightness.append([to_linear(capture(f"normals_{i}", pipeline)).mean() for pipeline in (PATH_TRACER, REALTIME)])
        expected, image = np.array(brightness).T
        difference = float(np.abs(image - expected).max() / expected.mean())
        checks.check(difference < MAX_NORMALS_DIFFERENCE, f"normals: brightness {np.round(expected, 3)} / {np.round(image, 3)}, {100 * difference:.1f} % off", "normals")
        set_defaults()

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
        start_cache(REFERENCE_FRAMES)
        settled = capture("settle_cache", REALTIME)
        harness.process_events(1.0)
        checks.check(np.array_equal(settled, harness.grab_frame()), f"with CACHE the image stays the same after {REFERENCE_FRAMES} frames", "settling of CACHE")
        harness.set_option("Realtime.GI.Mode", "OFF")
        checks.check(np.array_equal(off, capture("settle_off_after_cache", REALTIME)), "OFF shows the same image as before CACHE", "OFF after CACHE")
        set_defaults()

    def start_cache(settle_frames=CACHE_FRAMES):
        """With an empty cache."""
        harness.set_option("Realtime.GI.Mode", "OFF")
        record(harness, [None] * 2)
        harness.set_int("Realtime.GI.SettleFrames", settle_frames)
        harness.set_option("Realtime.GI.Mode", "CACHE")

    def read_cache_stats(log, first_line):
        matches = [CACHE_STATS.search(line) for line in log.get_lines(first_line)]
        return [dict(zip(CACHE_STATS_NAMES, map(int, match.groups()))) for match in matches if match]

    def check_no_cell_twice(name, stats):
        checks.check(sum(line["duplicates"] for line in stats) == 0 and sum(line["no_room"] for line in stats) == 0, f"{name}: no cell exists twice, no bucket was full", f"{name}, table")

    def compare_cache_with_reference(name):
        expected = to_linear(capture(f"{name}_reference", REALTIME))
        start_cache()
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

    def check_turn():
        load_interior()
        start_cache()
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

    def check_leak():
        def load(camera, door):
            load_interior(CAMERA=camera, DOOR_OPENING=door)
            light = state["interior"].light
            light.setIntensity(light.getIntensity() * LEAK_LIGHT_SCALE)
            start_cache(REFERENCE_FRAMES)

        load("BRIGHT", 1.0)
        bright = capture_indirect("leak_bright").mean()
        load("DARK", 0.0)
        sealed = capture_indirect("leak_sealed").max()
        checks.check(sealed == 0.0, f"behind a closed door: at most {sealed:.5f}, in the bright room {bright:.4f}", "leak")
        load("DARK", 1.0)
        open_door = capture_indirect("leak_open").mean()
        harness.set_int("Realtime.GI.SettleFrames", FADE_FRAMES)
        state["interior"].set_door(0.0)
        faded = capture_indirect("leak_faded").mean()
        checks.check(open_door > 5.0 * MAX_LEAK * bright and faded < MAX_LEAK * bright,
                     f"in the dark room {open_door:.4f}, {faded:.5f} when the door was closed for {FADE_FRAMES} frames", "fading light")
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
                start_cache()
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
    steps += [(check, 0.0) for case, check in (("environment", check_environment), ("environment_average", check_environment_average), ("normals", check_normals), ("view", check_view), ("settle", check_settle),
                                                    ("turn", check_turn), ("leak", check_leak), ("cache_budget", check_cache_budget)) if case in cases]
    return checks.run(steps + [(state.clear, 0.0)])


if __name__ == "__main__":
    sys.exit(main())
