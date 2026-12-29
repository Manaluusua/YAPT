"""Checks how often characters in skinning groups get a new pose, from the statistics in the log.

  - the rate falls with the size on screen, down to the smallest one for characters that are out of view
  - Animation.UpdateRateScale scales it, and Animation.MaxSkinnedVerticesPerFrame limits the vertices of every frame
  - when the animation stops, all characters reach the same time: the images match the ones without a group
  - at a low rate the acceleration structures of a pose are refitted, and not rebuilt while the pose is held

The numbers need the log, so no other debug output listener or debugger may run.

    python Tests/Animation/update_rate_test.py --bin-dir Build/SmokeTest/All/Bin/Debug --backend Vulkan
"""

import gc
import math
import random
import sys
import time

from generate_test_assets import RUN_DURATION, WALK_DURATION, get_asset
from image_checks import MAX_FRAMES, REALTIME, DebugLog, ImageChecks, create_test_stage, parse_args

WINDOW_SIZE = (640, 360)
PATH_TRACER = "BPT_WITH_NEE"
COUNT = 24
SPACING = 0.7
FULL_RATE_SCREEN_SIZE = 0.5
ORTHOGRAPHIC_HEIGHT = 12.0
MIN_UPDATE_RATE = 5.0
FULL_RATE = 60.0
LOW_RATE = 3.0
#the body and the stick
SLOTS_PER_CHARACTER = 2
#around a walking figure and its stick
FIGURE_RADIUS = (0.9, 1.3)
MAX_WRONG_PIXELS = 20
MAX_TRACED_REL_DOWN_PERCENT = 0.3
STATS = r"Animation: (\d+) characters .* (\d+) poses evaluated in (\d+) frames.* At most (\d+) vertices in a frame, (\d+) poses had to wait"
REFIT_STATS = r"Acceleration structures of pose slots: (\d+) refits and (\d+) rebuilds so far"


def main():
    output_dir = parse_args(__doc__)

    from yapt_harness import TestHarness
    from py_yapt import vec3

    harness = TestHarness(output_dir, *WINDOW_SIZE)
    checks = ImageChecks(harness)
    app = harness._app
    scene, resources = app.get_scene(), app.get_resources()
    #everything that belongs to the renderer, so that it can be let go of before the shutdown
    state = {}

    def look(distance, target=(0.0, 0.0)):
        scene.get_main_camera().getTransform().lookAt(vec3([0.0, 1.0, distance]), vec3([target[0], 1.0, target[1]]), vec3([0.0, 1.0, 0.0]))

    def set_group(group):
        for character in state["characters"]:
            character.setSkinningGroup(group)

    def load():
        create_test_stage(app)
        asset = resources.load_character(get_asset("humanoid.glb"))
        clips = [(resources.load_animations(get_asset("humanoid_walk.glb"))["walk"], WALK_DURATION), (resources.load_animations(get_asset("humanoid_moves.glb"))["run"], RUN_DURATION)]
        #0 unique poses: the characters never share, so that every one of them counts
        state["group"] = scene.create_skinning_group(max_unique_poses=0, min_update_rate=MIN_UPDATE_RATE, full_rate_screen_size=FULL_RATE_SCREEN_SIZE)
        state["slow_group"] = scene.create_skinning_group(max_unique_poses=0, update_rate=LOW_RATE)
        rng = random.Random(5)
        state["characters"] = []
        for i in range(COUNT):
            character = scene.create_character(f"figure_{i}", asset)
            character.getTransform().setTranslation(vec3([(i % 6 - 2.5) * SPACING, 0.01, -0.2 * (i // 6)]))
            clip, duration = clips[i % 2]
            character.play(clip, startTime=rng.uniform(0.0, duration))
            state["characters"].append(character)
        set_group(state["group"])
        harness.set_output(denoise=False, tonemap=True, exposure=1.0)
        harness.set_int("_DEBUG.Accumulation.MaxFrames", MAX_FRAMES)
        harness.set_option("RenderPipeline", REALTIME)
        look(8.0)
        harness.wait_for_meshlet_builds()

    def get_stats(log):
        """Evaluated poses and frames of about a second, most vertices in a frame, most waiting poses."""
        #the first line has frames from before the change
        for _ in range(2):
            groups = log.wait_for_next(STATS, harness)
        if groups is None:
            print("  SKIPPED statistics: no log lines, is a debugger running?", flush=True)
            return None
        return [int(group) for group in groups[1:]]

    def check_rate(log, name, low, high):
        stats = get_stats(log)
        if stats is not None:
            rate = stats[0] / COUNT
            checks.check(0.9 * low <= rate <= 1.1 * high, f"{name}: {rate:.1f} poses per second, expected {low:.1f} to {high:.1f}", name)

    def check_rate_of_height(log, name, height):
        sizes = [2.0 * radius / height for radius in FIGURE_RADIUS]
        check_rate(log, name, *[MIN_UPDATE_RATE + (FULL_RATE - MIN_UPDATE_RATE) * size / FULL_RATE_SCREEN_SIZE for size in sizes])

    def rates():
        camera = scene.get_main_camera()
        set_group(state["group"])
        harness.set_int("Animation.MaxSkinnedVerticesPerFrame", 0)
        scene.set_animation_playing(True)
        harness.set_option("RenderPipeline", REALTIME)
        harness.set_option("_DEBUG.Animation.LogStats", "ON")
        log = DebugLog(harness.output_dir / "update_rate_log.txt")
        try:
            look(8.0, target=(0.0, 16.0))
            check_rate(log, "behind the camera", MIN_UPDATE_RATE, MIN_UPDATE_RATE)
            look(8.0, target=(24.0, 0.0))
            check_rate(log, "beside the view", MIN_UPDATE_RATE, MIN_UPDATE_RATE)
            harness.set_float("Animation.UpdateRateScale", 0.5)
            check_rate(log, "half of the scale", 0.5 * MIN_UPDATE_RATE, 0.5 * MIN_UPDATE_RATE)
            harness.set_float("Animation.UpdateRateScale", 1.0)

            for distance in (24.0, 12.0):
                look(distance)
                check_rate_of_height(log, f"{distance:g} m away", 2.0 * distance * math.tan(0.5 * camera.getFOVY()))
            perspective = (camera.getFOVY(), camera.getAspectRatio(), camera.getNearPlane(), camera.getFarPlance())
            camera.setProjectionOrthographic(ORTHOGRAPHIC_HEIGHT, *perspective[1:])
            check_rate_of_height(log, "orthographic", ORTHOGRAPHIC_HEIGHT)
            camera.setProjectionPerspective(*perspective)

            look(2.5)
            harness.set_float("Animation.UpdateRateScale", 1.0)
            set_group(None)
            stats = get_stats(log)
            if stats is None:
                return
            vertices = stats[2] // COUNT
            checks.check(stats[0] == COUNT * stats[1] and stats[2] == COUNT * vertices, f"without a group: {stats[0]} poses in {stats[1]} frames", "rate without a group")

            set_group(state["group"])
            harness.set_int("Animation.MaxSkinnedVerticesPerFrame", 5 * vertices)
            look(1.0)
            stats = get_stats(log)
            if stats is not None:
                checks.check(0 < stats[2] <= 5 * vertices and stats[3] > 0 and stats[0] <= 5 * stats[1],
                             f"limit of {5 * vertices} vertices: {stats[2]} in a frame, {stats[0]} poses in {stats[1]} frames, {stats[3]} had to wait", "limit of vertices")
        finally:
            log.close()
            harness.set_option("_DEBUG.Animation.LogStats", "OFF")

    def reach_clock():
        """With a limit and a low rate, so that hardly any pose is at the time of the clock before the animation stops.
        Has to come before the camera is close to the characters, because the shadows keep their finest level for a while."""
        look(6.0)
        harness.set_int("Animation.MaxSkinnedVerticesPerFrame", 1)
        set_group(state["slow_group"])
        for i, stop in enumerate([lambda: scene.set_animation_playing(False), lambda: scene.set_animation_time(2.9)]):
            scene.set_animation_playing(True)
            harness.process_events(1.1)
            stop()
            scene.set_animation_playing(False)
            pipelines = (REALTIME, PATH_TRACER)
            for pipeline in pipelines:
                checks.capture_held(f"held_{i}", pipeline)
            set_group(None)
            for pipeline in pipelines:
                checks.capture_held(f"exact_{i}", pipeline)
            checks.compare(f"held_{i}", f"exact_{i}", REALTIME, max_wrong_pixels=MAX_WRONG_PIXELS)
            checks.compare(f"held_{i}", f"exact_{i}", PATH_TRACER, max_rel_down=MAX_TRACED_REL_DOWN_PERCENT)
            set_group(state["slow_group"])
        checks.compare("held_0", "held_1", REALTIME, expect_same=False, max_wrong_pixels=MAX_WRONG_PIXELS)

    def refits():
        set_group(state["slow_group"])
        harness.set_int("Animation.MaxSkinnedVerticesPerFrame", 0)
        harness.set_option("RenderPipeline", PATH_TRACER)
        harness.set_option("_DEBUG.Skinning.LogStats", "ON")
        scene.set_animation_playing(True)
        log = DebugLog(harness.output_dir / "update_rate_refit_log.txt")
        try:
            harness.process_events(1.0)
            before = log.wait_for_next(REFIT_STATS, harness)
            start = time.monotonic()
            harness.process_events(4.0)
            after = log.wait_for_next(REFIT_STATS, harness)
            seconds = time.monotonic() - start
        finally:
            log.close()
            harness.set_option("_DEBUG.Skinning.LogStats", "OFF")
        if before is None or after is None:
            print("  SKIPPED refits: no log lines, is a debugger running?", flush=True)
            return
        refit_count, rebuild_count = [int(a) - int(b) for a, b in zip(after, before)]
        #the log lines are up to a second old
        poses = [LOW_RATE * COUNT * SLOTS_PER_CHARACTER * (seconds + margin) for margin in (-1.5, 1.5)]
        checks.check(poses[0] <= refit_count + rebuild_count <= poses[1] and rebuild_count < 0.2 * refit_count,
                     f"{LOW_RATE:g} poses per second: {refit_count} refits and {rebuild_count} rebuilds, expected {poses[0]:.0f} to {poses[1]:.0f} together", "refits at a low rate")

    def let_go():
        for character in state["characters"]:
            scene.destroy_object(character)
        character = None
        state.clear()
        gc.collect()

    return checks.run([(load, 1.5), (reach_clock, 0.1), (rates, 0.1), (refits, 0.1), (let_go, 0.5)])


if __name__ == "__main__":
    sys.exit(main())
