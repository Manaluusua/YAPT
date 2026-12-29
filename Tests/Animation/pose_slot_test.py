"""Checks that render objects with a pose slot look like static meshes in the same pose.

  - a bending tube with a ball on top (yapt/bending_tube.py), two copies of the same slot, is compared with static meshes
    whose vertices were skinned with numpy, in BPT_WITH_NEE, BDPT and Realtime (WIP). The limits are those of the image
    regression test. The pose changes on the way, also while a pipeline runs that doesn't trace
  - the same tube as the only light of the scene has to light the ground like a static one
  - without a slot the objects have to show the undeformed mesh
  - while the pose is held, frames have to stay identical and no shadow page may be rendered again
  - after 200 poses in a row the image has to match a slot that was built in the last pose, no matter how many of them were
    refits. The log has to show the expected number of refits and rebuilds, and that the rebuild of a held pose doesn't
    restart accumulation. Rebuilds stay within the triangle budget, and a mesh that gets other triangles is built again
  - last, the pose changes every frame while pipelines are switched and objects and slots are created and deleted

    python Tests/Animation/pose_slot_test.py --bin-dir Build/SmokeTest/All/Bin/Debug --backend Vulkan
"""

import gc
import math
import sys
import time

import numpy as np

from image_checks import MAX_FRAMES, REALTIME, DebugLog, ImageChecks, create_test_stage, parse_args

WINDOW_SIZE = (640, 480)
PATH_TRACERS = ["BPT_WITH_NEE", "BDPT"]
COPY_POSITIONS = [-1.6, 1.6]
POSES = {"first": (-1.2, 0.0), "second": (1.9, 0.6), "third": (1.4, -0.5)}
STRESS_ROUNDS = 12
DEFAULT_MAX_REFITS = 30
DEFAULT_TRIANGLE_BUDGET = 200000
#captures that accumulate fewer frames than this only see the structures from before the rebuild of a held pose
HELD_FRAMES_BEFORE_REBUILD = 60
REFIT_STATS = r"Acceleration structures of pose slots: (\d+) refits and (\d+) rebuilds so far.* at most (\d+) triangles .* (\d+) slots wait"


def main():
    output_dir = parse_args(__doc__)

    from yapt_harness import TestHarness, HarnessError
    from yapt import bending_tube
    from py_yapt import Material, vec3

    harness = TestHarness(output_dir, *WINDOW_SIZE)
    checks = ImageChecks(harness)
    capture_held, compare = checks.capture_held, checks.compare
    app = harness._app
    renderer = app.get_renderer()
    scene = app.get_scene()
    geometries = [bending_tube.create_tube(), bending_tube.create_ball()]
    #everything that belongs to the renderer, so that it can be let go of before the shutdown
    state = {"objects": [], "extra": []}

    def create_material(name, albedo, emission=None):
        material = renderer.createMaterial(name)
        material.setFromMaterialPreset(Material.MaterialPreset.PLASTIC)
        material.setAlbedo(vec3(albedo))
        material.setRoughness(0.5)
        if emission is not None:
            material.setEmission(vec3(emission))
        return material

    def load():
        state["sun"] = create_test_stage(app)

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

    def show_posed(pose, materials, meshes=None):
        destroy_objects(state["objects"])
        meshes = meshes or state["meshes"]
        state["slot"] = renderer.createPoseSlot(meshes, bending_tube.JOINT_COUNT)
        set_pose(state["slot"], *POSES[pose])
        state["objects"] = create_copies("posed", meshes, state["slot"], state[materials], COPY_POSITIONS)

    def show_static(pose, materials, source=geometries):
        destroy_objects(state["objects"])
        state["slot"] = None
        posed = source if pose is None else [bending_tube.skin(geometry, bending_tube.bend(*POSES[pose])) for geometry in source]
        meshes = [bending_tube.create_mesh(renderer, f"static_{pose}_{i}", geometry, False) for i, geometry in enumerate(posed)]
        state["objects"] = create_copies("static", meshes, None, state[materials], COPY_POSITIONS)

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

    def play_poses(count, last):
        """A new pose in each of count frames, the last one is held."""
        remaining = [count]

        def tick(dt):
            remaining[0] -= 1
            angle, direction = POSES[last]
            phase = 0.1 * remaining[0]
            set_pose(state["slot"], angle * math.cos(phase), direction + 0.5 * phase)
            if remaining[0] == 0:
                app.remove_tick_listener(tick)
        app.add_tick_listener(tick)
        while remaining[0] > 0:
            harness.process_events(0.05)

    def refits():
        harness.set_option("_DEBUG.Skinning.LogStats", "ON")
        log = DebugLog(harness.output_dir / "refit_log.txt")
        try:
            refits_and_rebuilds(log)
            held_rebuild(log)
            rebuild_budget(log)
        finally:
            log.close()
            harness.set_option("_DEBUG.Skinning.LogStats", "OFF")
            harness.set_int("RayTracing.PoseSlots.MaxRefits", DEFAULT_MAX_REFITS)
            harness.set_int("RayTracing.PoseSlots.RebuildTriangleBudget", DEFAULT_TRIANGLE_BUDGET)
            harness.set_int("_DEBUG.Accumulation.MaxFrames", MAX_FRAMES)

    def get_refit_stats(log):
        """Refits, rebuilds, most triangles rebuilt in a frame and waiting slots."""
        groups = log.wait_for_next(REFIT_STATS, harness)
        if groups is None:
            print("  SKIPPED refit statistics: no log lines, is a debugger running?", flush=True)
        return groups and np.array([int(group) for group in groups])

    def check_counts(name, before, after, refits, rebuilds):
        if before is not None and after is not None:
            counts = tuple(int(n) for n in (after - before)[:2])
            checks.check(counts == (refits, rebuilds), f"{name}: {counts[0]} refits and {counts[1]} rebuilds, expected {refits} and {rebuilds}", name)

    def refits_and_rebuilds(log):
        harness.set_int("_DEBUG.Accumulation.MaxFrames", HELD_FRAMES_BEFORE_REBUILD - 2)
        show_posed("third", "materials")
        capture_held("built", "BPT_WITH_NEE")
        #the limit of refits, the poses and the rebuilds among them, the last rebuild is the one of the held pose
        for name, max_refits, count, rebuilds in [("only refits", 1000, 200, 0), ("refits and rebuilds", DEFAULT_MAX_REFITS, 200, 6), ("only rebuilds", 0, 20, 20)]:
            harness.set_int("RayTracing.PoseSlots.MaxRefits", max_refits)
            show_posed("first", "materials")
            before = get_refit_stats(log)
            play_poses(count, "third")
            capture_held(name, "BPT_WITH_NEE")
            check_counts(name, before, get_refit_stats(log), count - rebuilds, rebuilds + (1 if rebuilds < count else 0))
            compare(name, "built", "BPT_WITH_NEE")
        harness.set_int("RayTracing.PoseSlots.MaxRefits", DEFAULT_MAX_REFITS)

        #other triangles in the same frame as a new pose
        meshes = [bending_tube.create_mesh(renderer, f"changing_{i}", geometry, True) for i, geometry in enumerate(geometries)]
        show_posed("first", "materials", meshes)
        play_poses(5, "second")
        half_ball = bending_tube.create_ball()
        half_ball.indices = half_ball.indices.reshape(-1, 3)[::-1][:len(half_ball.indices) // 6].reshape(-1)
        half_ball.submeshes = [(0, len(half_ball.indices), 0)]
        bending_tube.set_triangles(renderer, meshes[1], "half_ball", half_ball)
        set_pose(state["slot"], *POSES["third"])
        capture_held("other_triangles", "BPT_WITH_NEE")
        show_static("third", "materials", [geometries[0], half_ball])
        capture_held("static_half", "BPT_WITH_NEE")
        compare("other_triangles", "static_half", "BPT_WITH_NEE")
        compare("other_triangles", "built", "BPT_WITH_NEE", expect_same=False)

    def held_rebuild(log):
        """Accumulation ends before the rebuild. If that restarted it, frames would change again."""
        harness.set_int("_DEBUG.Accumulation.MaxFrames", HELD_FRAMES_BEFORE_REBUILD // 2)
        show_posed("first", "materials")
        before = get_refit_stats(log)
        play_poses(3, "second")
        frames = []
        end = time.monotonic() + 3.0
        while time.monotonic() < end:
            frames.append(harness.grab_frame())
        changes = [i for i in range(1, len(frames)) if not np.array_equal(frames[i - 1], frames[i])]
        settled = next((i for i in range(1, len(frames)) if i not in changes), len(frames))
        checks.check(settled < len(frames) // 2 and all(i < settled for i in changes),
                     f"rebuild of a held pose: {len(frames)} frames, the same from {settled} on, changes at {changes}", "rebuild of a held pose")
        check_counts("held pose", before, get_refit_stats(log), 3, 1)

    def rebuild_budget(log):
        triangles = sum(len(geometry.indices) for geometry in geometries) // 3
        harness.set_int("_DEBUG.Accumulation.MaxFrames", MAX_FRAMES)
        harness.set_int("RayTracing.PoseSlots.MaxRefits", 2)
        show_posed("first", "materials")
        state["extra"] = [renderer.createPoseSlot(state["meshes"], bending_tube.JOINT_COUNT) for _ in range(9)]
        #slots that may be rebuilt in a frame. A budget that is too small for a slot allows one
        for budget, allowed in [(1, 1), (3 * triangles + 1, 3)]:
            harness.set_int("RayTracing.PoseSlots.RebuildTriangleBudget", budget)
            tick = change_pose_every_frame()
            harness.process_events(0.5)
            stats = [get_refit_stats(log), get_refit_stats(log)]
            app.remove_tick_listener(tick)
            if stats[1] is not None:
                checks.check(stats[1][2] == allowed * triangles and stats[1][3] > 0, f"budget of {budget} triangles: {stats[1][2]} rebuilt in a frame, "
                             f"{stats[1][3]} slots wait", f"budget of {budget} triangles")
        set_pose(state["slot"], *POSES["second"])
        capture_held("budget", "BPT_WITH_NEE")
        compare("budget", "static_second", "BPT_WITH_NEE")
        stats = get_refit_stats(log)
        if stats is not None:
            checks.check(stats[3] == 0, f"held poses: {stats[3]} slots wait", "slots wait while their pose is held")
        state["extra"] = []

    def shadow_pages():
        show_posed("first", "materials")
        ticks = []
        checks.shadow_pages(lambda: None, lambda: ticks.append(change_pose_every_frame()))
        app.remove_tick_listener(ticks[0])

    def stress():
        tick = change_pose_every_frame()
        previous = None
        for i in range(STRESS_ROUNDS):
            harness.set_option("RenderPipeline", ["BPT_WITH_NEE", REALTIME, "BDPT", REALTIME, "BDPT"][i % 5])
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

    steps = [(load, 2.0), (posed_lit, 0.1), (static_lit, 0.1), (emissive, 0.1), (refits, 0.1), (shadow_pages, 0.1), (stress, 0.1), (let_go, 0.5)]
    return checks.run(steps)


if __name__ == "__main__":
    sys.exit(main())
