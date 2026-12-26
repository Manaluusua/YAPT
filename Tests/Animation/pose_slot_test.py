"""Checks that render objects with a pose slot look like static meshes in the same pose.

  - a bending tube with a ball on top (yapt/bending_tube.py), two copies of the same slot, is compared with static meshes
    whose vertices were skinned with numpy, in BPT_WITH_NEE, BDPT and Realtime (WIP). The limits are those of the image
    regression test. The pose changes on the way, also while a pipeline runs that doesn't trace
  - the same tube as the only light of the scene has to light the ground like a static one
  - without a slot the objects have to show the undeformed mesh
  - while the pose is held, frames have to stay identical and no shadow page may be rendered again
  - last, the pose changes every frame while pipelines are switched and objects and slots are created and deleted

    python Tests/Animation/pose_slot_test.py --bin-dir Build/SmokeTest/All/Bin/Debug --backend Vulkan
"""

import argparse
import gc
import math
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

WINDOW_SIZE = (640, 480)
MAX_FRAMES = 64
SATURATION_TIMEOUT_S = 60.0
REALTIME = "Realtime (WIP)"
PATH_TRACERS = ["BPT_WITH_NEE", "BDPT"]
COPY_POSITIONS = [-1.6, 1.6]
POSES = {"first": (-1.2, 0.0), "second": (1.9, 0.6), "third": (1.4, -0.5)}
SHADOW_LOG_SECONDS = 3.0
STRESS_ROUNDS = 12


def parse_args():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--bin-dir", required=True, help="Bin/<Config> folder of the build to test")
    parser.add_argument("--backend", default="DirectX12", choices=["DirectX12", "Vulkan"])
    parser.add_argument("--out", default=str(TEST_DIR / "results"), help="captures are written to a folder per backend in here")
    return parser.parse_args()


class DebugLog:
    """This process's OutputDebugString lines. Only one listener gets a line, so there may be none with a debugger attached."""

    def __init__(self, path):
        self._path = path
        self._process = subprocess.Popen([sys.executable, str(COMPARE_DIR / "dbgview.py"), "120"],
                                         stdout=open(path, "w", encoding="utf-8", errors="replace"), stderr=subprocess.STDOUT)

    def count_lines(self):
        return len(self._read())

    def get_redrawn_pages(self, first_line):
        matches = [re.search(r"Realtime shadows: .* (\d+) rendered again", line) for line in self._read()[first_line:]]
        return [int(match.group(1)) for match in matches if match]

    def _read(self):
        prefix = f"[{os.getpid()}]"
        return [line for line in self._path.read_text(encoding="utf-8", errors="replace").splitlines() if line.startswith(prefix)]

    def close(self):
        self._process.terminate()
        self._process.wait()


def main():
    args = parse_args()
    os.environ["YAPT_BIN_DIR"] = str(Path(args.bin_dir).resolve())
    os.environ["YAPT_GRAPHICS_BACKEND"] = args.backend

    from yapt_harness import TestHarness, HarnessError
    from report import difference_stats
    from yapt import bending_tube
    from py_yapt import Material, Light, vec3

    harness = TestHarness(Path(args.out) / args.backend, *WINDOW_SIZE)
    app = harness._app
    renderer = app.get_renderer()
    scene = app.get_scene()
    geometries = [bending_tube.create_tube(), bending_tube.create_ball()]
    #everything that belongs to the renderer, so that it can be let go of before the shutdown
    state = {"objects": [], "extra": []}
    captures = {}
    failures = []

    def create_material(name, albedo, emission=None):
        material = renderer.createMaterial(name)
        material.setFromMaterialPreset(Material.MaterialPreset.PLASTIC)
        material.setAlbedo(vec3(albedo))
        material.setRoughness(0.5)
        if emission is not None:
            material.setEmission(vec3(emission))
        return material

    def load():
        ground = scene.create_render_object("ground")
        ground.setMesh(app.get_resources().load_meshes_from_path("models/plane.glb")[0][0][0])
        ground.setMaterial(create_material("ground_mat", [0.5, 0.5, 0.5]), 0)
        ground.getTransform().setScale(vec3(100.0))

        sun = scene.create_light("sun", Light.LightType.DIRECTIONAL)
        sun.getTransform().lookAt(vec3([4.0, 10.0, 8.0]), vec3([0.0, 0.0, 0.0]), vec3([0.0, 1.0, 0.0]))
        state["sun"] = sun
        set_lighting(True)

        state["materials"] = [create_material("tube_mat", [0.15, 0.3, 0.6]), create_material("ball_mat", [0.8, 0.35, 0.1])]
        state["emissive_materials"] = [create_material("tube_light_mat", [0.1, 0.1, 0.1], [6.0, 4.0, 2.0]), create_material("ball_light_mat", [0.1, 0.1, 0.1], [2.0, 4.0, 8.0])]
        state["meshes"] = [bending_tube.create_mesh(renderer, f"skinned_{i}", geometry, True) for i, geometry in enumerate(geometries)]

        scene.get_main_camera().getTransform().lookAt(vec3([0.0, 3.2, 8.0]), vec3([0.0, 1.6, 0.0]), vec3([0.0, 1.0, 0.0]))
        harness.set_output(denoise=False, tonemap=True, exposure=1.0)
        harness.set_int("_DEBUG.Accumulation.MaxFrames", MAX_FRAMES)
        #compiles its pipelines on first use
        harness.set_option("RenderPipeline", REALTIME)

    def set_lighting(on):
        state["sun"].setIntensity(3.0 if on else 0.0)
        harness.set_float("World.EnvIntensityScale", 0.3 if on else 0.0)

    def create_copies(name, meshes, slot, materials, positions):
        objects = []
        for x in positions:
            for part, mesh in enumerate(meshes):
                obj = scene.create_render_object(f"{name}_{x}_{part}")
                obj.setMesh(mesh)
                obj.setPoseSlot(slot)
                for submesh in range(mesh.getSubmeshCount()):
                    obj.setMaterial(materials[(part + submesh) % len(materials)], submesh)
                obj.getTransform().setTranslation(vec3([x, 0.01, 0.0]))
                objects.append(obj)
        return objects

    def destroy_objects(objects):
        for obj in objects:
            scene.destroy_object(obj)
        objects.clear()
        obj = None
        gc.collect()

    def set_pose(slot, angle, direction):
        matrices = bending_tube.bend(angle, direction)
        slot.setPose(matrices, *bending_tube.get_posed_bounds(geometries, matrices))

    def show_posed(pose, materials):
        destroy_objects(state["objects"])
        state["slot"] = renderer.createPoseSlot(state["meshes"], bending_tube.JOINT_COUNT)
        set_pose(state["slot"], *POSES[pose])
        state["objects"] = create_copies("posed", state["meshes"], state["slot"], state[materials], COPY_POSITIONS)

    def show_static(pose, materials):
        destroy_objects(state["objects"])
        state["slot"] = None
        posed = geometries if pose is None else [bending_tube.skin(geometry, bending_tube.bend(*POSES[pose])) for geometry in geometries]
        meshes = [bending_tube.create_mesh(renderer, f"static_{pose}_{i}", geometry, False) for i, geometry in enumerate(posed)]
        state["objects"] = create_copies("static", meshes, None, state[materials], COPY_POSITIONS)

    def capture_held(name, pipeline):
        """The image once accumulation has stopped. Fails when the frames never get identical."""
        harness.set_option("RenderPipeline", pipeline)
        harness.process_events(0.7)
        previous = harness.grab_frame()
        end = time.monotonic() + SATURATION_TIMEOUT_S
        while True:
            harness.process_events(0.4)
            current = harness.grab_frame()
            if np.array_equal(previous, current):
                break
            if time.monotonic() > end:
                raise HarnessError(f"{name} {pipeline}: frame still changing after {SATURATION_TIMEOUT_S:g}s")
            previous = current
        Image.fromarray(current).save(harness.output_dir / f"{name}_{pipeline.split(' ')[0].lower()}.png")
        captures[name, pipeline] = current

    def compare(a, b, pipeline, expect_same=True):
        stats = difference_stats(captures[a, pipeline], captures[b, pipeline])
        same = stats["rel_down"] <= MAX_REL_DOWN_PERCENT and abs(stats["mean_gap"]) <= MAX_MEAN_GAP_PERCENT
        ok = same == expect_same
        expected = "" if expect_same else " (has to differ)"
        print(f"  {'ok    ' if ok else 'FAILED'} {pipeline:15s} {a} / {b}{expected}: mean {stats['mean_a']:.3f} / {stats['mean_b']:.3f}, "
              f"gap {stats['mean_gap']:+.2f}%, rel|d| {stats['rel_down']:.2f}%, max {stats['max']:.0f}", flush=True)
        if not ok:
            failures.append(f"{a} / {b} in {pipeline}")

    def posed_lit():
        show_posed("first", "materials")
        capture_held("posed_first", "BPT_WITH_NEE")
        #nothing traces while the pose changes
        harness.set_option("RenderPipeline", REALTIME)
        harness.process_events(0.5)
        set_pose(state["slot"], *POSES["second"])
        capture_held("posed_second", REALTIME)
        capture_held("posed_second", "BPT_WITH_NEE")
        #and now the path tracer runs while it does
        for pose in ("first", "second", "third"):
            set_pose(state["slot"], *POSES[pose])
            harness.process_events(0.2)
        capture_held("posed_third", "BPT_WITH_NEE")
        capture_held("posed_third", "BDPT")
        for obj in state["objects"]:
            obj.setPoseSlot(None)
        capture_held("no_slot", REALTIME)

    def static_lit():
        show_static("second", "materials")
        capture_held("static_second", REALTIME)
        capture_held("static_second", "BPT_WITH_NEE")
        show_static("third", "materials")
        capture_held("static_third", "BPT_WITH_NEE")
        capture_held("static_third", "BDPT")
        show_static(None, "materials")
        capture_held("undeformed", REALTIME)

        compare("posed_second", "static_second", REALTIME)
        compare("posed_second", "static_second", "BPT_WITH_NEE")
        compare("posed_third", "static_third", "BPT_WITH_NEE")
        compare("posed_third", "static_third", "BDPT")
        compare("no_slot", "undeformed", REALTIME)
        compare("posed_first", "posed_second", "BPT_WITH_NEE", expect_same=False)
        compare("posed_second", "no_slot", REALTIME, expect_same=False)

    def emissive():
        set_lighting(False)
        show_posed("first", "emissive_materials")
        harness.set_option("RenderPipeline", "BDPT")
        harness.process_events(0.3)
        set_pose(state["slot"], *POSES["second"])
        for pipeline in PATH_TRACERS:
            capture_held("posed_light", pipeline)
        show_static("second", "emissive_materials")
        for pipeline in PATH_TRACERS:
            capture_held("static_light", pipeline)
            compare("posed_light", "static_light", pipeline)
        set_lighting(True)

    def change_pose_every_frame():
        state["time"] = 0.0

        def tick(dt):
            state["time"] += dt
            for i, slot in enumerate([state["slot"]] + state["extra"]):
                set_pose(slot, 1.8 * math.sin(2.0 * state["time"] + i), 0.7 * state["time"])
        app.add_tick_listener(tick)
        return tick

    def shadow_pages():
        show_posed("first", "materials")
        harness.set_option("RenderPipeline", REALTIME)
        harness.set_option("_DEBUG.Shadows.LogStats", "ON")
        log = DebugLog(harness.output_dir / "debug_log.txt")
        try:
            #the statistics are read back a few frames later
            harness.process_events(1.5)
            first_held = log.count_lines()
            harness.process_events(SHADOW_LOG_SECONDS)
            first_changing = log.count_lines()
            tick = change_pose_every_frame()
            harness.process_events(SHADOW_LOG_SECONDS)
            app.remove_tick_listener(tick)
            changing = log.get_redrawn_pages(first_changing)[1:]
            held = log.get_redrawn_pages(first_held)[:max(0, len(log.get_redrawn_pages(first_held)) - len(log.get_redrawn_pages(first_changing)))]
        finally:
            log.close()
            harness.set_option("_DEBUG.Shadows.LogStats", "OFF")

        if not held or not changing:
            print("  SKIPPED shadow pages: no log lines, is another debug output listener or a debugger running?", flush=True)
            return
        ok = max(held) == 0 and min(changing) > 0
        print(f"  {'ok    ' if ok else 'FAILED'} shadow pages rendered again: {held} while the pose is held, {changing} while it changes", flush=True)
        if not ok:
            failures.append("shadow pages")

    def stress():
        tick = change_pose_every_frame()
        previous = None
        for i in range(STRESS_ROUNDS):
            harness.set_option("RenderPipeline", ["BPT_WITH_NEE", REALTIME, "BDPT", REALTIME, "DBG_Normals"][i % 5])
            #new objects take ids, slots and memory of the deleted ones
            destroy_objects(state["objects"])
            state["extra"] = [renderer.createPoseSlot(state["meshes"], bending_tube.JOINT_COUNT) for _ in range(i % 3)]
            slots = [state["slot"]] + state["extra"] + [None]
            for k, x in enumerate([-2.4, -0.8, 0.8, 2.4]):
                state["objects"] += create_copies(f"stress_{i}_{k}", state["meshes"], slots[(i + k) % len(slots)], state["materials"], [x])
            slots = None
            harness.process_events(0.3)
            #objects lose or change their slot while they are shown
            for obj in state["objects"][i % 4::4]:
                obj.setPoseSlot(state["slot"] if i % 2 else None)
            obj = None
            harness.process_events(0.2)

            image = harness.grab_frame()
            if image.max() == 0:
                raise HarnessError(f"round {i}: frame is completely black")
            if previous is not None and np.array_equal(previous, image):
                raise HarnessError(f"round {i}: frame did not change")
            previous = image
        app.remove_tick_listener(tick)
        print(f"  ok     {STRESS_ROUNDS} rounds with a new pose every frame", flush=True)

    def let_go():
        destroy_objects(state["objects"])
        state.clear()
        gc.collect()

    steps = [(load, 2.0), (posed_lit, 0.1), (static_lit, 0.1), (emissive, 0.1), (shadow_pages, 0.1), (stress, 0.1), (let_go, 0.5)]
    try:
        harness.run(steps)
    except HarnessError as error:
        failures.append(str(error))

    if failures:
        print(f"\n  FAILED: {', '.join(failures)}", file=sys.stderr, flush=True)
        return 1
    print("\n  PASSED", flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
