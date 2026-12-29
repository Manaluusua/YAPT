"""Checks how characters play clips: fades, exact times, root motion and the clock.

  - a figure whose root motion moves the character has to look like one that is moved by the clip itself, also after some
    loops and when the character is turned and scaled
  - figures that fade from clip to clip, one of them through an interrupted fade, look the same at the same time of the
    clock, whatever the order in which the times are set. Neighbouring times have to differ
  - a mix of walk and run, a wave on some of the bones and an additive clip have to look like static meshes in the poses that
    gltf_evaluation.py blends. Wrong calls are refused
  - Animation.TimeScale changes the speed of the clock and holds all poses at 0

    python Tests/Animation/playback_test.py --bin-dir Build/SmokeTest/All/Bin/Debug --backend Vulkan
"""

import gc
import math
import sys

import numpy as np

from generate_test_assets import (ARMATURE_POSITION, BREATHE_DURATION, CURVE_ANGLE, CURVE_LENGTH, RUN_DURATION, WALK_DURATION, WAVE_DURATION,
                                  get_asset)
from glb_writer import around, multiply, rotate
from gltf_evaluation import GlbFile, add_difference, blend_poses
from image_checks import MAX_FRAMES, REALTIME, ImageChecks, create_test_stage, get_materials, parse_args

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

#since the figures of the layer test began to play
LAYER_TIMES = [0.35, 3.1]
MIX_WEIGHTS = [0.3, 0.7]
RUN_OFFSET = 0.2
MASK = {"mixamorig:Spine1": 0.4, "mixamorig:RightArm": 1.0}
WAVE_WEIGHT = 0.9
BREATHE_WEIGHT = 0.8

#stricter than the image regression test, poses take only a part of the image
MAX_REL_DOWN_PERCENT = 0.3


def main():
    output_dir = parse_args(__doc__)

    from yapt_harness import TestHarness
    from yapt import bending_tube
    from py_yapt import LayerMode, RootMotionMode, vec3, vec4

    harness = TestHarness(output_dir, *WINDOW_SIZE)
    checks = ImageChecks(harness)
    app = harness._app
    renderer, scene, resources = app.get_renderer(), app.get_scene(), app.get_resources()
    #everything that belongs to the renderer, so that it can be let go of before the shutdown
    state = {"characters": [], "statics": []}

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
        for obj in state["statics"]:
            scene.destroy_object(obj)
        state["statics"].clear()
        obj = None
        gc.collect()

    def load():
        create_test_stage(app)
        state["asset"] = resources.load_character(get_asset("humanoid.glb"))
        state["clips"] = {**resources.load_animations(get_asset("humanoid_walk.glb")), **resources.load_animations(get_asset("humanoid_moves.glb"))}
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

    def expect_error(error_type, function, name):
        try:
            function()
            checks.check(False, f"{name} is refused", name)
        except error_type as error:
            checks.check(True, f"refused: {error}", name)

    def get_layer_poses(time):
        """What the figures of the layer test have to look like, from the files."""
        figure, walk_file, moves_file = [GlbFile(get_asset(name)) for name in ("humanoid.glb", "humanoid_walk.glb", "humanoid_moves.glb")]

        def get_pose(name, seconds):
            file = walk_file if name == "walk" else moves_file
            return figure.get_pose(file.get_clip_index(name), seconds, file)

        loops = time * (MIX_WEIGHTS[0] / WALK_DURATION + MIX_WEIGHTS[1] / RUN_DURATION)
        mix = blend_poses([get_pose("walk", loops % 1.0 * WALK_DURATION), get_pose("run", (loops + RUN_OFFSET) % 1.0 * RUN_DURATION)], MIX_WEIGHTS)

        walk, wave = get_pose("walk", time % WALK_DURATION), get_pose("wave", time % WAVE_DURATION)
        waving = list(walk)
        #the arm is below the spine
        for bone, weight in MASK.items():
            for node in figure.get_nodes_below(bone):
                waving[node], = blend_poses([[walk[node]], [wave[node]]], [1.0 - WAVE_WEIGHT * weight, WAVE_WEIGHT * weight])

        breathing = add_difference(walk, get_pose("breathe", time % BREATHE_DURATION), get_pose("breathe", 0.0), BREATHE_WEIGHT)
        return [figure.get_primitives(pose) for pose in (mix, waving, breathing)]

    def layers():
        look_at([0.0, 1.5, 3.6], [0.0, 0.95, 0.0])
        clips, asset = state["clips"], state["asset"]
        places = [[x, 0.01, 0.0] for x in (-1.2, 0.0, 1.2)]
        scene.set_animation_time(20.0)
        mixed, waving, breathing = [add_character(place) for place in places]
        mixed.playMix([clips["walk"], clips["run"]], MIX_WEIGHTS, phaseOffsets=[0.0, RUN_OFFSET])
        waving.play(clips["walk"])
        waving.play(clips["wave"], layer=waving.addLayer(mask=scene.create_bone_mask(asset, list(MASK), list(MASK.values())), weight=WAVE_WEIGHT))
        breathing.play(clips["walk"])
        breathing.play(clips["breathe"], layer=breathing.addLayer(LayerMode.ADDITIVE, weight=BREATHE_WEIGHT))

        expect_error(ValueError, lambda: mixed.playMix([clips["walk"], clips["run"]], [1.0]), "a mix with a missing weight")
        expect_error(ValueError, lambda: mixed.playMix([clips["walk"], clips["run"]], [0.0, 0.0]), "a mix without weights")
        expect_error(ValueError, lambda: mixed.setMixWeights([1.0]), "a missing new weight")
        expect_error(ValueError, lambda: scene.create_bone_mask(asset, ["no such bone"]), "a mask with an unknown bone")
        expect_error(ValueError, lambda: mixed.setLayerWeight(0, 0.5), "a weight for the base layer")
        expect_error(IndexError, lambda: mixed.play(clips["wave"], layer=1), "a layer that doesn't exist")
        checks.check([len(character.getClips(layer)) for character, layer in ((mixed, 0), (waving, 1), (breathing, 0))] == [2, 1, 1], "the layers have their clips", "clips of layers")

        for index, time in enumerate(LAYER_TIMES):
            scene.set_animation_time(20.0 + time)
            for pipeline in (REALTIME, PATH_TRACER):
                checks.capture_held(f"layers_{index}", pipeline)
        #the layers fade out, and the mix becomes the walk that the others are left with
        scene.set_animation_time(20.0)
        mixed.play(clips["walk"])
        waving.stopLayer(1, fadeDuration=0.5)
        breathing.setLayerWeight(1, 0.0, fadeDuration=0.5)
        scene.set_animation_time(20.0 + LAYER_TIMES[1])
        checks.capture_held("layers_ended", REALTIME)
        compare("layers_1", "layers_ended", REALTIME, expect_same=False)
        mixed = waving = breathing = None
        destroy_characters()

        for place in places:
            add_character(place).play(clips["walk"], startTime=LAYER_TIMES[1], speed=0.0)
        checks.capture_held("layers_ended_expected", REALTIME)
        compare("layers_ended", "layers_ended_expected", REALTIME)
        destroy_characters()

        for index, time in enumerate(LAYER_TIMES):
            for place, primitives in zip(places, get_layer_poses(time)):
                for primitive, material in zip(primitives, get_materials(asset), strict=True):
                    obj = scene.create_render_object("static")
                    geometry = bending_tube.Geometry(primitive.positions - ARMATURE_POSITION, primitive.normals, None, primitive.uvs, primitive.indices, [(0, len(primitive.indices), 0)])
                    obj.setMesh(bending_tube.create_mesh(renderer, "static", geometry, False))
                    obj.setMaterial(material, 0)
                    obj.getTransform().setTranslation(vec3(place))
                    state["statics"].append(obj)
            obj = material = None
            harness.wait_for_meshlet_builds()
            for pipeline in (REALTIME, PATH_TRACER):
                checks.capture_held(f"layers_{index}_expected", pipeline)
                compare(f"layers_{index}", f"layers_{index}_expected", pipeline)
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

    return checks.run([(load, 1.5), (root_motion, 0.1), (exact_times, 0.1), (layers, 0.1), (clock, 0.1), (let_go, 0.5)])


if __name__ == "__main__":
    sys.exit(main())
