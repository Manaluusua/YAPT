"""Checks how characters play clips: fades, exact times, root motion and the clock.

  - a figure whose root motion moves the character has to look like one that is moved by the clip itself, also after some
    loops and when the character is turned and scaled
  - figures that fade from clip to clip, one of them through an interrupted fade, look the same at the same time of the
    clock, whatever the order in which the times are set. Neighbouring times have to differ
  - Animation.TimeScale changes the speed of the clock and holds all poses at 0

    python Tests/Animation/playback_test.py --bin-dir Build/SmokeTest/All/Bin/Debug --backend Vulkan
"""

import gc
import math
import sys

import numpy as np

from generate_test_assets import CURVE_ANGLE, CURVE_LENGTH, WALK_DURATION, get_asset
from glb_writer import around, multiply, rotate
from image_checks import MAX_FRAMES, REALTIME, ImageChecks, create_test_stage, parse_args

WINDOW_SIZE = (480, 360)
PATH_TRACER = "BPT_WITH_NEE"
UP = [0.0, 1.0, 0.0]

#of the character with root motion
PLACE = np.array([-0.4, 0.01, -0.6])
ORIENTATION = around(UP, 0.5)
SCALE = 0.8
LOOPS = 2
TIME_IN_LOOP = 0.4

FIRST_TIME = 10.0
#since FIRST_TIME, the last fade ends at 1.3
TIMES = [0.8, 0.87, 0.95, 1.05, 1.15, 1.25, 1.4, 1.7, 2.1, 2.6]
ORDERS = [[0, 1, 2, 3, 4, 5, 6, 7, 8, 9], [7, 2, 9, 0, 5, 1, 8, 4, 6, 3]]

#stricter than the image regression test, poses take only a part of the image
MAX_REL_DOWN_PERCENT = 0.3


def main():
    output_dir = parse_args(__doc__)

    from yapt_harness import TestHarness
    from py_yapt import RootMotionMode, vec3, vec4

    harness = TestHarness(output_dir, *WINDOW_SIZE)
    checks = ImageChecks(harness)
    app = harness._app
    renderer, scene, resources = app.get_renderer(), app.get_scene(), app.get_resources()
    #everything that belongs to the renderer, so that it can be let go of before the shutdown
    state = {"characters": []}

    def compare(*args, **kwargs):
        checks.compare(*args, max_rel_down=MAX_REL_DOWN_PERCENT, **kwargs)

    def look_at(position, target):
        scene.get_main_camera().getTransform().lookAt(vec3(position), vec3(target), vec3(UP))

    def add_character(position, orientation=(0.0, 0.0, 0.0, 1.0), scale=1.0):
        character = scene.create_character("figure", state["asset"])
        transform = character.getTransform()
        transform.setTranslation(vec3([float(x) for x in position]))
        transform.setOrientation(vec4([float(x) for x in orientation]))
        transform.setScale(vec3(scale))
        state["characters"].append(character)
        return character

    def destroy_characters():
        for character in state["characters"]:
            scene.destroy_object(character)
        state["characters"].clear()
        character = None
        gc.collect()

    def load():
        create_test_stage(app)
        state["asset"] = resources.load_character(get_asset("humanoid.glb"))
        state["clips"] = resources.load_animations(get_asset("humanoid_walk.glb"))
        harness.set_output(denoise=False, tonemap=True, exposure=1.0)
        harness.set_int("_DEBUG.Accumulation.MaxFrames", MAX_FRAMES)
        #compiles its pipelines on first use
        harness.set_option("RenderPipeline", REALTIME)
        scene.set_animation_playing(False)

    def get_place_after_loops(turning):
        """Where root motion moves the character in some loops."""
        chord = CURVE_LENGTH * math.sin(0.5 * CURVE_ANGLE) / (0.5 * CURVE_ANGLE)
        step = chord * np.array([math.sin(0.5 * CURVE_ANGLE), 0.0, math.cos(0.5 * CURVE_ANGLE)])
        position, orientation = PLACE, ORIENTATION
        for _ in range(LOOPS):
            #the hips start above the origin of the character, so turning alone doesn't move it
            position = position + rotate(orientation, SCALE * step)
            orientation = multiply(orientation, around(UP, CURVE_ANGLE)) if turning else orientation
        return position, orientation

    def root_motion():
        look_at([1.2, 2.6, 5.0], [0.2, 0.7, 0.6])
        curve = state["clips"]["walk_curve"]
        pipelines = (REALTIME, PATH_TRACER)

        for turning in (False, True):
            suffix = "turning" if turning else "sliding"
            scene.set_animation_time(5.0)
            character = add_character(PLACE, ORIENTATION, SCALE)
            try:
                character.setRootMotion(RootMotionMode.EXTRACT, bone="no such bone")
                checks.check(False, "a bone that doesn't exist is refused", "unknown bone")
            except ValueError as error:
                checks.check("no such bone" in str(error), f"refused: {error}", "unknown bone")
            character.setRootMotion(RootMotionMode.EXTRACT, turning=turning)
            character.play(curve)
            for name, time in (("start", TIME_IN_LOOP), ("loops", LOOPS * WALK_DURATION + TIME_IN_LOOP)):
                scene.set_animation_time(5.0 + time)
                for pipeline in pipelines:
                    checks.capture_held(f"root_motion_{name}_{suffix}", pipeline)
            position, orientation = [np.array([*vector]) for vector in (character.getTransform().getTranslation(), character.getTransform().getOrientation())]
            print(f"  the character is at {np.round(position, 3)} with orientation {np.round(orientation, 3)}", flush=True)
            #setting the clock back undoes the movement
            scene.set_animation_time(5.0)
            harness.process_events(0.2)
            transform = character.getTransform()
            back = np.allclose([*transform.getTranslation()], PLACE, atol=1e-4) and np.allclose([*transform.getOrientation()], ORIENTATION, atol=1e-4)
            checks.check(back, f"the character is back at the start ({suffix})", f"back at the start ({suffix})")
            transform = character = None
            destroy_characters()

            for name, place in (("start", (PLACE, ORIENTATION)), ("loops", get_place_after_loops(turning))):
                add_character(*place, SCALE).play(curve, startTime=TIME_IN_LOOP, speed=0.0)
                for pipeline in pipelines:
                    checks.capture_held(f"root_motion_{name}_{suffix}_expected", pipeline)
                    compare(f"root_motion_{name}_{suffix}", f"root_motion_{name}_{suffix}_expected", pipeline)
                destroy_characters()
        compare("root_motion_start_sliding", "root_motion_loops_sliding", REALTIME, expect_same=False)
        compare("root_motion_loops_turning", "root_motion_loops_sliding", REALTIME, expect_same=False)

    def exact_times():
        look_at([0.0, 1.7, 5.2], [0.0, 0.9, 0.6])
        walk, curve = state["clips"]["walk"], state["clips"]["walk_curve"]
        scene.set_animation_time(FIRST_TIME)
        figures = [add_character([x, 0.01, 0.0]) for x in (-1.3, 0.0, 1.3)]
        for figure in figures[1:]:
            figure.setRootMotion(RootMotionMode.EXTRACT, turning=True)
        figures[0].play(walk, speed=1.4)
        figures[1].play(walk)
        figures[2].play(curve)
        scene.set_animation_time(FIRST_TIME + 0.4)
        figures[1].play(curve, fadeDuration=0.8)
        figures[2].play(None, fadeDuration=0.6)
        harness.process_events(0.1)
        #interrupts the fade
        scene.step_animation(0.3)
        figures[2].play(walk, startTime=0.5, fadeDuration=0.6)
        figure = None
        figures.clear()

        for round_index, order in enumerate(ORDERS):
            for index in order:
                scene.set_animation_time(FIRST_TIME + TIMES[index])
                checks.capture_held(f"time_{index}_{round_index}", REALTIME)
        for index in range(len(TIMES)):
            compare(f"time_{index}_0", f"time_{index}_1", REALTIME)
        for index in range(1, len(TIMES)):
            compare(f"time_{index - 1}_0", f"time_{index}_1", REALTIME, expect_same=False)
        destroy_characters()

    def clock():
        look_at([0.0, 1.3, 3.2], [0.0, 0.9, 0.0])
        add_character([0.0, 0.01, 0.0]).play(state["clips"]["walk"])
        time_scale = renderer.getRendererVariable("Animation.TimeScale")
        scene.set_animation_playing(True)

        def measure(scale):
            time_scale.setFromFloatArray([scale])
            harness.process_events(0.1)
            start = scene.get_animation_time()
            harness.process_events(1.0)
            return scene.get_animation_time() - start

        checks.frames_differ("time scale 1")
        normal, fast, held = measure(1.0), measure(3.0), measure(0.0)
        checks.check(2.0 < fast / normal < 4.0 and held == 0.0, f"in one second the clock moves by {normal:.2f} s, {fast:.2f} s with time scale 3, and {held:.2f} s with 0", "time scale")
        checks.capture_held("time_scale_0", REALTIME)
        time_scale.setFromFloatArray([1.0])
        checks.frames_differ("time scale 1 again")
        time_scale = None
        destroy_characters()

    def let_go():
        destroy_characters()
        state.clear()
        gc.collect()

    return checks.run([(load, 1.5), (root_motion, 0.1), (exact_times, 0.1), (clock, 0.1), (let_go, 0.5)])


if __name__ == "__main__":
    sys.exit(main())
