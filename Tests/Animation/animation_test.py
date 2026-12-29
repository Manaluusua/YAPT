"""Checks characters from glb files, their clips and the stop switch, with the files of generate_test_assets.py.

  - the tube has to look like static meshes that were skinned with numpy (yapt/bending_tube.py), and the figure with the
    clip from another file like the ones that gltf_evaluation.py calculates
  - while the figures walk, frames change and shadow pages are rendered again. After stopping, frames stay identical in the
    path tracer and no shadow page is rendered again. After starting they change again
  - characters are created and destroyed while others play and pipelines are switched
  - static objects placed with node matrices are where the same ones with translation, rotation and scale are
  - textures inside of a glb file look like the same ones in files of their own, and are converted only once

    python Tests/Animation/animation_test.py --bin-dir Build/SmokeTest/All/Bin/Debug --backend Vulkan
"""

import gc
import shutil
import sys

import numpy as np

from generate_test_assets import ARMATURE_POSITION, get_asset
from gltf_evaluation import GlbFile
from image_checks import MAX_FRAMES, REALTIME, ImageChecks, create_test_stage, get_materials, parse_args
from tube_assets import BEND_ANGLES, BEND_DIRECTION

WINDOW_SIZE = (640, 480)
PATH_TRACER = "BPT_WITH_NEE"
BEND_TIMES = [0.15, 0.9]
WALK_TIMES = [0.1, 0.72]
STRESS_ROUNDS = 12
#stricter than the image regression test, poses take only a part of the image
MAX_REL_DOWN_PERCENT = 0.3
#the realtime image can change in a few pixels when its pipeline is created again, also without characters
MAX_SWITCH_PIXELS = 150


def main():
    output_dir = parse_args(__doc__)

    from yapt_harness import TestHarness, HarnessError
    from yapt import bending_tube
    from yapt.resources import Resources
    from yapt.scene_loader import SceneLoader
    from yapt.texture_loader_ktx import TextureLoader
    from py_yapt import vec3

    harness = TestHarness(output_dir, *WINDOW_SIZE)
    checks = ImageChecks(harness)
    capture_held = checks.capture_held
    app = harness._app
    renderer, scene, resources = app.get_renderer(), app.get_scene(), app.get_resources()
    #everything that belongs to the renderer, so that it can be let go of before the shutdown
    state = {"objects": []}

    def compare(*args, **kwargs):
        checks.compare(*args, max_rel_down=MAX_REL_DOWN_PERCENT, **kwargs)

    def look_at(position, target):
        scene.get_main_camera().getTransform().lookAt(vec3(position), vec3(target), vec3([0.0, 1.0, 0.0]))

    def destroy_objects():
        for obj in state["objects"]:
            scene.destroy_object(obj)
        state["objects"].clear()
        obj = None
        gc.collect()

    def add_character(asset, position):
        character = scene.create_character(asset.name, asset)
        character.getTransform().setTranslation(vec3(position))
        state["objects"].append(character)
        return character

    def add_static(geometry, materials, position):
        obj = scene.create_render_object("static")
        obj.setMesh(bending_tube.create_mesh(renderer, "static", geometry, False))
        for submesh, material in enumerate(materials):
            obj.setMaterial(material, submesh)
        obj.getTransform().setTranslation(vec3(position))
        state["objects"].append(obj)

    def load():
        create_test_stage(app)
        state["tube"] = resources.load_character(get_asset("tube.glb"))
        state["humanoid"] = resources.load_character(get_asset("humanoid.glb"))
        state["walk"] = resources.load_animations(get_asset("humanoid_walk.glb"))["walk"]
        checks.check(np.allclose([*state["humanoid"].position], ARMATURE_POSITION), "the figure is placed by the armature node", "position")
        harness.set_output(denoise=False, tonemap=True, exposure=1.0)
        harness.set_int("_DEBUG.Accumulation.MaxFrames", MAX_FRAMES)
        #compiles its pipelines on first use
        harness.set_option("RenderPipeline", REALTIME)

    def tube():
        look_at([0.0, 3.2, 8.0], [0.0, 1.6, 0.0])
        for x, time in zip([-1.6, 1.6], BEND_TIMES):
            add_character(state["tube"], [x, 0.01, 0.0]).play(state["tube"].clips["bend"], startTime=time, speed=0.0)
        harness.wait_for_meshlet_builds()
        for pipeline in (REALTIME, "BDPT"):
            capture_held("tube", pipeline)
        destroy_objects()

        for x, time in zip([-1.6, 1.6], BEND_TIMES):
            angle = BEND_ANGLES[0] + time * (BEND_ANGLES[1] - BEND_ANGLES[0])
            for geometry, materials in zip([bending_tube.create_tube(), bending_tube.create_ball()], state["tube"].part_materials, strict=True):
                add_static(bending_tube.skin(geometry, bending_tube.bend(angle, BEND_DIRECTION)), materials, [x, 0.01, 0.0])
        for pipeline in (REALTIME, "BDPT"):
            capture_held("tube_expected", pipeline)
            compare("tube", "tube_expected", pipeline)
        destroy_objects()

    def show_walkers():
        look_at([0.0, 1.3, 3.2], [0.0, 0.9, 0.0])
        return [add_character(state["humanoid"], [x, 0.01, 0.0]) for x in (-0.7, 0.7)]

    def figure():
        for character, time in zip(show_walkers(), WALK_TIMES):
            character.play(state["walk"], startTime=time, speed=0.0)
        character = None
        harness.wait_for_meshlet_builds()
        for pipeline in (REALTIME, PATH_TRACER):
            capture_held("figure", pipeline)
        for character in state["objects"]:
            character.play(None)
        character = None
        capture_held("figure_rest", REALTIME)
        compare("figure", "figure_rest", REALTIME, expect_same=False)
        destroy_objects()

        figure_file, walk_file = GlbFile(get_asset("humanoid.glb")), GlbFile(get_asset("humanoid_walk.glb"))
        for x, time in zip([-0.7, 0.7], WALK_TIMES):
            for primitive, material in zip(figure_file.evaluate(0, time, walk_file), get_materials(state["humanoid"]), strict=True):
                positions = primitive.positions - ARMATURE_POSITION
                geometry = bending_tube.Geometry(positions, primitive.normals, None, primitive.uvs, primitive.indices, [(0, len(primitive.indices), 0)])
                add_static(geometry, [material], [x, 0.01, 0.0])
        for pipeline in (REALTIME, PATH_TRACER):
            capture_held("figure_expected", pipeline)
            compare("figure", "figure_expected", pipeline)
        destroy_objects()

    def stop_switch():
        for character in show_walkers():
            character.play(state["walk"])
        character = None
        harness.set_option("RenderPipeline", REALTIME)
        harness.process_events(0.5)
        checks.frames_differ("playing")
        scene.set_animation_playing(False)
        capture_held("stopped", REALTIME)
        time = scene.get_animation_time()
        capture_held("stopped", PATH_TRACER)
        capture_held("stopped_later", REALTIME)
        checks.check(scene.get_animation_time() == time, "the clock stands while another pipeline runs", "held clock")
        scene.step_animation(1.0 / 60.0)
        capture_held("stepped", REALTIME)
        held, stepped = [np.count_nonzero(np.any(checks.get_capture("stopped", REALTIME) != checks.get_capture(name, REALTIME), axis=2)) for name in ("stopped_later", "stepped")]
        checks.check(held <= MAX_SWITCH_PIXELS < stepped, f"{held} pixels change while another pipeline runs, {stepped} in a step of 1/60 s", "held pose")
        checks.shadow_pages(lambda: None, lambda: scene.set_animation_playing(True))
        checks.frames_differ("playing again")

        #the menu entry and the variable are the same switch
        app._main_window.toggle_animations()
        checks.check(not scene.is_animation_playing(), "the menu entry stops", "menu entry")
        app._main_window.toggle_animations()
        checks.check(scene.is_animation_playing(), "the menu entry starts", "menu entry")
        destroy_objects()

    def stress():
        previous = None
        for i in range(STRESS_ROUNDS):
            harness.set_option("RenderPipeline", [PATH_TRACER, REALTIME, "BDPT", REALTIME, "BDPT"][i % 5])
            #longer than the slots of destroyed characters are kept, from time to time
            for obj in state["objects"][i % 3::2]:
                scene.destroy_object(obj)
                state["objects"].remove(obj)
            obj = None
            for k in range(3 + i % 3):
                asset, clip = (state["tube"], state["tube"].clips["bend"]) if (i + k) % 3 == 0 else (state["humanoid"], state["walk"])
                add_character(asset, [1.2 * (k - 2), 0.01, -0.8 * (i % 4)]).play(clip, startTime=0.13 * (k % 2), speed=1.0 + 0.5 * (k % 2))
            harness.process_events(0.3 if i % 4 else 1.0)
            image = harness.grab_frame()
            if image.max() == 0:
                raise HarnessError(f"round {i}: frame is completely black")
            if previous is not None and np.array_equal(previous, image):
                raise HarnessError(f"round {i}: frame did not change")
            previous = image
        #a part can outlive its character
        part = state["objects"][-1].getParts()[0]
        destroy_objects()
        harness.process_events(2.5)
        part = None
        gc.collect()
        print(f"  ok     {STRESS_ROUNDS} rounds with new and destroyed characters", flush=True)

    def capture_file(name, file_resources):
        others = set(scene.get_all_objects_list())
        SceneLoader(file_resources, scene, renderer).load_scene_gltf(get_asset(f"{name}.glb"))
        state["objects"] = [obj for obj in scene.get_all_objects_list() if obj not in others]
        others.clear()
        harness.wait_for_meshlet_builds()
        capture_held(name, REALTIME)
        capture_held(name, PATH_TRACER)
        destroy_objects()

    def node_matrices():
        look_at([0.0, 2.5, 7.0], [0.0, 0.9, 0.0])
        for name in ("node_transforms", "node_matrices"):
            capture_file(name, resources)
        capture_held("no_nodes", REALTIME)
        compare("node_matrices", "node_transforms", REALTIME)
        compare("node_matrices", "node_transforms", PATH_TRACER)
        compare("node_matrices", "no_nodes", REALTIME, expect_same=False)

    def textures():
        look_at([0.0, 2.5, 6.0], [0.0, 0.8, 0.0])
        cache_dir = harness.output_dir / "ktx_cache"
        shutil.rmtree(cache_dir, ignore_errors=True)

        def load_with_empty_memory(name):
            file_resources = Resources(renderer)
            file_resources._tex_loader = TextureLoader(cache_dir=cache_dir)
            capture_file(name, file_resources)
            return {path.name: path.stat().st_mtime_ns for path in cache_dir.iterdir()}

        written = load_with_empty_memory("textures_embedded")
        #two different images, one of them converted for colors and for data
        checks.check(len(written) == 5, f"{len(written)} files in the texture cache", "texture cache")
        checks.check(load_with_empty_memory("textures_embedded") == written, "nothing is converted by the second load", "second load")
        for name in ("textures_external", "textures_none"):
            capture_file(name, resources)
            for pipeline in (REALTIME, PATH_TRACER):
                compare("textures_embedded", name, pipeline, expect_same=name == "textures_external")

    def let_go():
        destroy_objects()
        state.clear()
        gc.collect()

    return checks.run([(load, 1.5), (tube, 0.1), (figure, 0.1), (stop_switch, 0.1), (stress, 0.1), (node_matrices, 0.1), (textures, 0.1), (let_go, 0.5)])


if __name__ == "__main__":
    sys.exit(main())
