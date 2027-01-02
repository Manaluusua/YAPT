"""What the image tests in this folder, Tests/Motion and Tests/RealtimeGI share: command line, captures of held or consecutive frames, comparisons and the debug log.

Call parse_args before importing yapt_harness or py_yapt, it selects the build and the backend."""

import argparse
import os
import re
import subprocess
import sys
import time
from pathlib import Path

import numpy as np
from PIL import Image

TEST_DIR = Path(__file__).resolve().parent
COMPARE_DIR = TEST_DIR.parent / "IntegratorCompare"
sys.path.insert(0, str(COMPARE_DIR))
sys.path.insert(0, str(TEST_DIR.parent / "ImageRegression"))

from image_regression import MAX_REL_DOWN_PERCENT, MAX_MEAN_GAP_PERCENT

SATURATION_TIMEOUT_S = 20.0
REALTIME = "Realtime (WIP)"
#a capture that is compared with another one always has the same number of frames
MAX_FRAMES = 64
#a pixel is wrong when a channel differs by more
PIXEL_TOLERANCE = 3


def parse_args(doc, cases=None):
    """Returns the folder for captures. With cases, the names of parts of the test, also those that --cases selects (all by default)."""
    parser = argparse.ArgumentParser(description=doc, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--bin-dir", required=True, help="Bin/<Config> folder of the build to test")
    parser.add_argument("--backend", default="DirectX12", choices=["DirectX12", "Vulkan"])
    parser.add_argument("--out", default=str(Path(sys.argv[0]).resolve().parent / "results"), help="captures are written to a folder per backend in here")
    if cases:
        parser.add_argument("--cases", nargs="+", default=list(cases), choices=list(cases))
    args = parser.parse_args()
    os.environ["YAPT_BIN_DIR"] = str(Path(args.bin_dir).resolve())
    os.environ["YAPT_GRAPHICS_BACKEND"] = args.backend
    out = Path(args.out).resolve() / args.backend
    return (out, args.cases) if cases else out


def get_materials(asset):
    """The material of every primitive of a character. Primitives that share their buffers are one part."""
    return [material for materials in asset.part_materials for material in materials]


class DebugLog:
    """This process's OutputDebugString lines. Only one listener gets a line, so there may be none with a debugger attached."""

    def __init__(self, path):
        self._path = path
        self._process = subprocess.Popen([sys.executable, str(COMPARE_DIR / "dbgview.py"), "120"],
                                         stdout=open(path, "w", encoding="utf-8", errors="replace"), stderr=subprocess.STDOUT)

    def count_lines(self):
        return len(self._read())

    def get_lines(self, first_line=0):
        return self._read()[first_line:]

    def find_numbers(self, pattern, first_line, last_line=None):
        """The number in the first group of every line that matches."""
        matches = [re.search(pattern, line) for line in self._read()[first_line:last_line]]
        return [int(match.group(1)) for match in matches if match]

    def get_redrawn_pages(self, first_line, last_line=None):
        return self.find_numbers(r"Realtime shadows: .* (\d+) rendered again", first_line, last_line)

    def wait_for_next(self, pattern, harness, timeout_s=8.0):
        """The groups of the next line that matches, None without one. Other listeners may take some of the lines."""
        harness.process_events(0.3)
        first_line = self.count_lines()
        end = time.monotonic() + timeout_s
        while time.monotonic() < end:
            harness.process_events(0.2)
            for line in self._read()[first_line:]:
                match = re.search(pattern, line)
                if match:
                    return match.groups()
        return None

    def _read(self):
        prefix = f"[{os.getpid()}]"
        return [line for line in self._path.read_text(encoding="utf-8", errors="replace").splitlines() if line.startswith(prefix)]

    def close(self):
        self._process.terminate()
        self._process.wait()


class ImageChecks:
    def __init__(self, harness):
        self._harness = harness
        #it has a test of its own, builds acceleration structures in realtime and takes seconds to settle
        harness.set_option("Realtime.GI.Mode", "OFF")
        self._captures = {}
        self.failures = []

    def check(self, ok, text, failure):
        print(f"  {'ok    ' if ok else 'FAILED'} {text}", flush=True)
        if not ok:
            self.failures.append(failure)

    def capture_held(self, name, pipeline):
        """The image once accumulation has stopped. Fails when the frames never get identical."""
        from yapt_harness import HarnessError
        self._harness.set_option("RenderPipeline", pipeline)
        self._harness.process_events(0.7)
        previous = self._harness.grab_frame()
        end = time.monotonic() + SATURATION_TIMEOUT_S
        while True:
            self._harness.process_events(0.4)
            current = self._harness.grab_frame()
            if np.array_equal(previous, current):
                break
            if time.monotonic() > end:
                raise HarnessError(f"{name} {pipeline}: frame still changing after {SATURATION_TIMEOUT_S:g}s")
            previous = current
        self.save(name, pipeline, current)

    def save(self, name, pipeline, image):
        Image.fromarray(image).save(self._harness.output_dir / f"{name}_{pipeline.split(' ')[0].lower()}.png")
        self._captures[name, pipeline] = image

    def get_capture(self, name, pipeline):
        return self._captures[name, pipeline]

    def compare(self, a, b, pipeline, expect_same=True, tiles=None, max_rel_down=MAX_REL_DOWN_PERCENT, max_wrong_pixels=None):
        """tiles: name -> (x0, y0, x1, y1) in pixels. Each one has to be the same, or different.
        max_wrong_pixels finds small errors, for images without noise of their own."""
        from report import difference_stats
        for tile, (x0, y0, x1, y1) in (tiles or {"": (0, 0, None, None)}).items():
            image_a, image_b = self._captures[a, pipeline][y0:y1, x0:x1], self._captures[b, pipeline][y0:y1, x0:x1]
            stats = difference_stats(image_a, image_b)
            wrong_pixels = int((np.abs(image_a.astype(int) - image_b).max(axis=2) > PIXEL_TOLERANCE).sum())
            same = stats["rel_down"] <= max_rel_down and abs(stats["mean_gap"]) <= MAX_MEAN_GAP_PERCENT and \
                (max_wrong_pixels is None or wrong_pixels <= max_wrong_pixels)
            name = f"{a} / {b}{' ' if tile else ''}{tile}"
            expected = "" if expect_same else " (has to differ)"
            self.check(same == expect_same, f"{pipeline:15s} {name}{expected}: mean {stats['mean_a']:.3f} / {stats['mean_b']:.3f}, "
                       f"gap {stats['mean_gap']:+.2f}%, rel|d| {stats['rel_down']:.2f}%, max {stats['max']:.0f}{'' if max_wrong_pixels is None else f', {wrong_pixels} wrong pixels'}", f"{name} in {pipeline}")

    def frames_differ(self, name, seconds=0.3):
        before = self._harness.grab_frame()
        self._harness.process_events(seconds)
        self.check(not np.array_equal(before, self._harness.grab_frame()), f"{name}: frames change", f"{name}: frames don't change")

    def shadow_pages(self, hold, change, seconds=3.0):
        """No shadow page may be rendered again after hold(), some have to be after change()."""
        self._harness.set_option("RenderPipeline", REALTIME)
        self._harness.set_option("_DEBUG.Shadows.LogStats", "ON")
        log = DebugLog(self._harness.output_dir / "debug_log.txt")
        try:
            hold()
            #the statistics are read back a few frames later
            self._harness.process_events(1.5)
            first_held = log.count_lines()
            self._harness.process_events(seconds)
            first_changing = log.count_lines()
            change()
            self._harness.process_events(seconds)
            held = log.get_redrawn_pages(first_held, first_changing)
            changing = log.get_redrawn_pages(first_changing)[1:]
        finally:
            log.close()
            self._harness.set_option("_DEBUG.Shadows.LogStats", "OFF")

        if not held or not changing:
            print("  SKIPPED shadow pages: no log lines, is another debug output listener or a debugger running?", flush=True)
            return
        self.check(max(held) == 0 and min(changing) > 0,
                   f"shadow pages rendered again: {held} while held, {changing} while changing", "shadow pages")

    def run(self, steps):
        """Returns the exit code."""
        from yapt_harness import HarnessError
        try:
            self._harness.run(steps)
        except HarnessError as error:
            self.failures.append(str(error))
        if self.failures:
            print(f"\n  FAILED: {', '.join(self.failures)}", file=sys.stderr, flush=True)
            return 1
        print("\n  PASSED", flush=True)
        return 0


def record(harness, actions, shown=None, channels="RGB"):
    """One frame per action, the first that shows it. The actions run in consecutive ticks, None changes nothing. shown: indices of the frames to return"""
    from py_yapt import ReadbackTarget
    from yapt_harness import readback_to_rgb
    remaining, readbacks, errors = list(actions), [], []

    def tick(_):
        try:
            action = remaining.pop(0)
            if action is not None:
                action()
            if shown is None or len(actions) - len(remaining) - 1 in shown:
                readbacks.append(harness.renderer.readback(ReadbackTarget.FinalColor))
        except Exception as error:
            errors.append(error)
            remaining.clear()
        if not remaining:
            harness._app.remove_tick_listener(tick)

    harness._app.add_tick_listener(tick)
    try:
        while remaining:
            harness.process_events(0.01)
        if errors:
            raise errors[0]
        frames = []
        for readback in readbacks:
            harness._wait_for_readback(readback)
            frames.append(readback_to_rgb(readback.getData(), channels))
        return frames
    finally:
        for readback in readbacks:
            readback.release()


def create_test_stage(app):
    """A ground plane and a sun, for a camera that looks along -z. Returns the sun."""
    from py_yapt import Light, Material, vec3
    renderer, scene = app.get_renderer(), app.get_scene()
    material = renderer.createMaterial("ground_mat")
    material.setFromMaterialPreset(Material.MaterialPreset.PLASTIC)
    material.setAlbedo(vec3([0.5, 0.5, 0.5]))
    material.setRoughness(0.5)
    ground = scene.create_render_object("ground")
    ground.setMesh(app.get_resources().load_meshes_from_path("models/plane.glb")[0][0][0])
    ground.setMaterial(material, 0)
    ground.getTransform().setScale(vec3(100.0))

    sun = scene.create_light("sun", Light.LightType.DIRECTIONAL)
    sun.getTransform().lookAt(vec3([4.0, 10.0, 8.0]), vec3([0.0, 0.0, 0.0]), vec3([0.0, 1.0, 0.0]))
    sun.setIntensity(3.0)
    renderer.getRendererVariable("World.EnvIntensityScale").setFromFloatArray([0.3])
    return sun
