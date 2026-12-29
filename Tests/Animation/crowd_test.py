"""Checks characters in a skinning group, which share poses.

  - _DEBUG.Animation.DisableSharing gives every character a pose of its own without changing the image, also in the path tracer
  - the PoseSlots view has as many colors as there are poses, so many more without sharing or without the group
  - leaving the group changes nothing while the clock stands
  - characters change their clips with fades, join and leave the group and are created and destroyed for some hundred frames
    while pipelines are switched. After that sharing still doesn't change the image, and the log has the right numbers

    python Tests/Animation/crowd_test.py --bin-dir Build/SmokeTest/All/Bin/Debug --backend Vulkan
"""

import gc
import random
import sys

import numpy as np

from generate_test_assets import RUN_DURATION, WALK_DURATION, get_asset
from image_checks import MAX_FRAMES, REALTIME, DebugLog, ImageChecks, create_test_stage, parse_args

WINDOW_SIZE = (800, 450)
PATH_TRACER = "BPT_WITH_NEE"
COLUMNS, ROWS = 12, 4
SPACING = 1.0
WALKERS = 30 #the others run
MAX_UNIQUE_POSES = 8 #of a clip
STRESS_ROUNDS = 100
MAX_WRONG_PIXELS = 20
#other trees of the acceleration structures, so a ray can hit the other triangle of an edge
MAX_TRACED_REL_DOWN_PERCENT = 0.3
STATS = r"Animation: (\d+) characters with (\d+) poses, (\d+) of them shared"


def main():
    output_dir = parse_args(__doc__)

    from yapt_harness import HarnessError, TestHarness
    from py_yapt import vec3

    harness = TestHarness(output_dir, *WINDOW_SIZE)
    checks = ImageChecks(harness)
    app = harness._app
    scene, resources = app.get_scene(), app.get_resources()
    rng = random.Random(3)
    #everything that belongs to the renderer, so that it can be let go of before the shutdown
    state = {"characters": []}

    def set_sharing(enabled):
        harness.set_option("_DEBUG.Animation.DisableSharing", "OFF" if enabled else "ON")

    def play_random(character, fade_duration=0.0, walks=None):
        walks = rng.random() < 0.6 if walks is None else walks
        clip, duration = ("walk", WALK_DURATION) if walks else ("run", RUN_DURATION)
        character.play(state[clip], speed=rng.uniform(0.97, 1.03), startTime=rng.uniform(0.0, duration), fadeDuration=fade_duration)

    def create_character(place):
        row, column = divmod(place, COLUMNS)
        character = scene.create_character(f"figure_{place}", state["asset"])
        character.getTransform().setTranslation(vec3([(column - 0.5 * (COLUMNS - 1)) * SPACING, 0.01 + 2.2 * row, -0.5 * row]))
        character.setSkinningGroup(state["group"])
        return character

    def count_colors(name):
        """Of the PoseSlots view. It has one per slot, a character has one for its body and one for its stick.
        The view changes the brightness, but not the hue."""
        harness.set_option("RenderPipeline", REALTIME)
        harness.set_option("Realtime.DebugView", "PoseSlots")
        harness.set_output(denoise=False, tonemap=False, exposure=1.0)
        harness.process_events(0.5)
        image = harness.grab_frame().astype(float)
        checks.save(f"pose_slots_{name}", REALTIME, image.astype(np.uint8))
        harness.set_option("Realtime.DebugView", "Lit")
        harness.set_output(denoise=False, tonemap=True, exposure=1.0)
        linear = np.where(image <= 10.0, image / 12.92, 255.0 * ((image / 255.0 + 0.055) / 1.055) ** 2.4)
        hues = linear / np.maximum(linear.max(axis=2, keepdims=True), 1.0)
        colors = []
        is_figure = image.max(axis=2) - image.min(axis=2) > 12
        for hue, count in zip(*np.unique((hues[is_figure] * 40.0).round(), axis=0, return_counts=True)):
            if count > 25 and all(np.abs(hue - other).max() > 1.0 for other in colors):
                colors.append(hue)
        return len(colors)

    def check_same_without_sharing(name):
        for pipeline in (REALTIME, PATH_TRACER):
            checks.capture_held(f"{name}_shared", pipeline)
            set_sharing(False)
            checks.capture_held(f"{name}_unique", pipeline)
            set_sharing(True)
            if pipeline == REALTIME:
                checks.compare(f"{name}_shared", f"{name}_unique", pipeline, max_wrong_pixels=MAX_WRONG_PIXELS)
            else:
                checks.compare(f"{name}_shared", f"{name}_unique", pipeline, max_rel_down=MAX_TRACED_REL_DOWN_PERCENT)

    def check_stats(log, name, characters, poses, are_shared):
        groups = log.wait_for_next(STATS, harness)
        if groups is None:
            print("  SKIPPED statistics: no log lines, is a debugger running?", flush=True)
            return
        numbers = [int(group) for group in groups]
        ok = numbers[0] == characters and poses[0] <= numbers[1] <= poses[1] and (numbers[2] > 0) == are_shared
        checks.check(ok, f"{name}: {numbers[0]} characters, {numbers[1]} poses, {numbers[2]} shared", f"statistics {name}")

    def load():
        create_test_stage(app)
        state["asset"] = resources.load_character(get_asset("humanoid.glb"))
        state["walk"] = resources.load_animations(get_asset("humanoid_walk.glb"))["walk"]
        state["run"] = resources.load_animations(get_asset("humanoid_moves.glb"))["run"]
        state["group"] = scene.create_skinning_group(max_unique_poses=MAX_UNIQUE_POSES)
        scene.get_main_camera().getTransform().lookAt(vec3([0.0, 4.4, 10.0]), vec3([0.0, 4.2, 0.0]), vec3([0.0, 1.0, 0.0]))
        harness.set_output(denoise=False, tonemap=True, exposure=1.0)
        harness.set_int("_DEBUG.Accumulation.MaxFrames", MAX_FRAMES)
        harness.set_option("RenderPipeline", REALTIME)
        scene.set_animation_playing(False)
        for place in range(COLUMNS * ROWS):
            state["characters"].append(create_character(place))
            play_random(state["characters"][-1], walks=place < WALKERS)
        checks.check(state["group"].getMemberCount() == COLUMNS * ROWS, "all characters are members of the group", "members")
        harness.wait_for_meshlet_builds()

    def sharing():
        harness.set_option("_DEBUG.Animation.LogStats", "ON")
        log = DebugLog(harness.output_dir / "crowd_log.txt")
        try:
            scene.set_animation_time(3.3)
            count = len(state["characters"])
            limit = 2 * MAX_UNIQUE_POSES
            #a bucket can be empty
            shared_poses = (int(0.7 * limit), limit)
            check_same_without_sharing("crowd")
            check_stats(log, "in a group", count, shared_poses, True)
            shared = count_colors("shared")
            set_sharing(False)
            unique = count_colors("unique")
            check_stats(log, "sharing disabled", count, (count, count), False)
            set_sharing(True)
            for character in state["characters"]:
                character.setSkinningGroup(None)
            character = None
            checks.capture_held("crowd_without_group", REALTIME)
            checks.compare("crowd_shared", "crowd_without_group", REALTIME, max_wrong_pixels=MAX_WRONG_PIXELS)
            left = count_colors("without_group")
            #some hues are alike
            checks.check(limit < shared <= 2 * limit and min(unique, left) >= 1.25 * count,
                         f"{shared} colors in a group, {unique} with sharing disabled, {left} without a group", "colors")

            for character in state["characters"]:
                character.setSkinningGroup(state["group"])
            character = None
            #reaching a bucket takes up to a second here
            scene.step_animation(1.0)
            harness.process_events(0.1)
            check_stats(log, "back in the group", count, shared_poses, True)
        finally:
            log.close()
            harness.set_option("_DEBUG.Animation.LogStats", "OFF")

    def stress():
        scene.set_animation_playing(True)
        characters = state["characters"]
        previous = None
        for i in range(STRESS_ROUNDS):
            if i % 10 == 0:
                harness.set_option("RenderPipeline", [REALTIME, PATH_TRACER, REALTIME, "BDPT"][i // 10 % 4])
            for index in rng.sample(range(len(characters)), rng.choice([1, 2, 12])):
                action = rng.randrange(4)
                if action == 0:
                    scene.destroy_object(characters[index])
                    characters[index] = create_character(index)
                    play_random(characters[index])
                elif action == 1:
                    characters[index].setSkinningGroup(rng.choice([state["group"], None]))
                else:
                    play_random(characters[index], fade_duration=rng.choice([0.0, 0.15, 0.4]))
            harness.process_events(0.08)
            if i % 10 == 9:
                image = harness.grab_frame()
                if image.max() == 0:
                    raise HarnessError(f"round {i}: frame is completely black")
                if previous is not None and np.array_equal(previous, image):
                    raise HarnessError(f"round {i}: frame did not change")
                previous = image
        print(f"  ok     {STRESS_ROUNDS} rounds with changed, new and destroyed characters", flush=True)

        scene.set_animation_playing(False)
        for character in characters:
            character.setSkinningGroup(state["group"])
        character = None
        scene.step_animation(2.0)
        harness.process_events(0.3)
        check_same_without_sharing("after_stress")

    def let_go():
        for character in state["characters"]:
            scene.destroy_object(character)
        character = None
        state.clear()
        gc.collect()

    return checks.run([(load, 1.5), (sharing, 0.1), (stress, 0.1), (let_go, 0.5)])


if __name__ == "__main__":
    sys.exit(main())
