"""Checks the ways in which a glTF file can store a character, with the files of generate_test_assets.py.

  - every tube_<variant>.glb (tube_assets.py) has to look like tube.glb at a fixed time of the clip. Those that change which
    side of a triangle is outside are also rendered with the path tracer. As a control, tube.glb at another time has to differ
  - the figure whose bones have a mesh each and no skin has to look like the skinned one
  - meshes that animated nodes carry move in a file without skins, and those that share a clip are one character
  - lights below a joint belong to the character, others don't
  - normal maps look the same with tangents from the file and with generated ones, and boxes also without uvs
  - a sphere with a normal map and a mapping that is mirrored on one half looks like one that has the bumps in its vertex
    normals, in the path tracer also from the back side of the surface (realtime doesn't draw it)

    python Tests/Animation/import_test.py --bin-dir Build/SmokeTest/All/Bin/Debug --backend Vulkan
"""

import gc
import sys

import numpy as np

from generate_test_assets import get_asset
from gltf_evaluation import GlbFile
from image_checks import MAX_FRAMES, REALTIME, ImageChecks, create_test_stage, parse_args
from tube_assets import LAMP_JOINT, LAMP_POSITION, STAND_POSITION, VARIANTS

WINDOW_SIZE = (480, 480)
PATH_TRACER = "BPT_WITH_NEE"
#a multiple of a sixtieth of a second, see tube_assets.py
BEND_TIME = 0.9
WALK_TIME = 0.72
DRIVE_TIME = 0.35
WITH_PATH_TRACER = ["mirrored", "rigid_ball", "rigid_ball_mirrored", "no_normals", "no_tangents"]
#much stricter than the image regression test, see gltf_samples_test.py
MAX_REL_DOWN_PERCENT = 0.3


def main():
    output_dir = parse_args(__doc__)

    from yapt_harness import TestHarness
    from yapt import bending_tube
    from yapt.scene_loader import SceneLoader
    from py_yapt import CharacterObject, vec3

    harness = TestHarness(output_dir, *WINDOW_SIZE)
    checks = ImageChecks(harness)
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

    def capture(name, pipelines):
        harness.wait_for_meshlet_builds()
        for pipeline in pipelines:
            checks.capture_held(name, pipeline)
        destroy_objects()

    def capture_character(name, asset, clip, time, pipelines):
        character = scene.create_character(name, asset)
        character.play(clip, startTime=time, speed=0.0)
        state["objects"].append(character)
        character = None
        capture(name, pipelines)

    def capture_tube(name, time=BEND_TIME, file=None, pipelines=(REALTIME,)):
        asset = resources.load_character(get_asset(f"{file or name}.glb"))
        capture_character(name, asset, asset.clips["bend"], time, pipelines)

    def load():
        create_test_stage(app)
        harness.set_output(denoise=False, tonemap=True, exposure=1.0)
        harness.set_int("_DEBUG.Accumulation.MaxFrames", MAX_FRAMES)
        #compiles its pipelines on first use
        harness.set_option("RenderPipeline", REALTIME)

    def tubes():
        look_at([1.0, 3.2, 7.0], [0.2, 1.6, 0.0])
        capture_tube("tube", pipelines=(REALTIME, PATH_TRACER))
        capture_tube("tube_other_time", BEND_TIME - 0.05, "tube")
        compare("tube", "tube_other_time", REALTIME, expect_same=False)
        for variant in VARIANTS:
            name = f"tube_{variant}"
            if variant in ("no_normals", "lights"):
                continue
            pipelines = (REALTIME, PATH_TRACER) if variant in WITH_PATH_TRACER else (REALTIME,)
            capture_tube(name, pipelines=pipelines)
            for pipeline in pipelines:
                compare("tube", name, pipeline)

        for name in ("tube", "tube_no_tangents", "tube_no_normals"):
            character = scene.create_character(name, resources.load_character(get_asset(f"{name}.glb")))
            state["objects"].append(character)
            checks.check(len(character.getParts()) == 2, f"{name} is a tube of two submeshes and a ball", f"parts of {name}")
        character = None
        destroy_objects()

    def compare_with_evaluation(name, path, time, get_materials):
        pipelines = (REALTIME, PATH_TRACER)
        capture(name, pipelines)
        for primitive in GlbFile(path).evaluate(0, time):
            geometry = bending_tube.Geometry(primitive.positions, primitive.normals, None, primitive.uvs, primitive.indices, [(0, len(primitive.indices), 0)])
            obj = scene.create_render_object("static")
            obj.setMesh(bending_tube.create_mesh(renderer, "static", geometry, False))
            obj.setMaterial(get_materials()[primitive.material], 0)
            state["objects"].append(obj)
        obj = None
        capture(f"{name}_expected", pipelines)
        for pipeline in pipelines:
            compare(name, f"{name}_expected", pipeline)

    def flat_normals():
        path = get_asset("tube_no_normals.glb")
        loader = SceneLoader(resources, scene, renderer)
        asset, = loader.load_character_assets(path)
        state["objects"].append(scene.create_character("tube_no_normals", asset))
        state["objects"][0].play(asset.clips["bend"], startTime=BEND_TIME, speed=0.0)
        compare_with_evaluation("tube_no_normals", path, BEND_TIME, loader.get_materials)

    def moving_nodes():
        look_at([1.5, 3.0, 5.0], [0.0, 1.0, 0.0])
        path = get_asset("moving_nodes.glb")
        loader = SceneLoader(resources, scene, renderer)
        body, *characters = loader.load_scene_gltf(path)
        checks.check(body.getName() == "body" and [len(character.getParts()) for character in characters] == [2, 1],
                     "a static object and a character per clip are loaded", "moving nodes")
        characters[0].play(characters[0].getClips()[0], startTime=DRIVE_TIME, speed=0.0)
        characters[1].play(None)
        state["objects"] = [body, *[obj for obj in scene.get_all_objects_list() if obj.getName() == "body_0"], *characters]
        characters.clear()
        body = None
        compare_with_evaluation("moving_nodes", path, DRIVE_TIME, loader.get_materials)

    def figure_without_skin():
        look_at([1.2, 1.4, 2.6], [0.3, 0.9, 0.0])
        pipelines = (REALTIME, PATH_TRACER)
        walk = resources.load_animations(get_asset("humanoid_walk.glb"))["walk"]
        capture_character("figure_skinned", resources.load_character(get_asset("humanoid.glb")), walk, WALK_TIME, pipelines)
        asset = resources.load_character(get_asset("humanoid_nodes.glb"))
        capture_character("figure_nodes", asset, asset.clips["walk"], WALK_TIME, pipelines)
        #its bones are the same as in a file with only the clip
        capture_character("figure_nodes_other_clip", asset, walk, WALK_TIME, (REALTIME,))
        for pipeline in pipelines:
            compare("figure_skinned", "figure_nodes", pipeline)
        compare("figure_skinned", "figure_nodes_other_clip", REALTIME)

    def lights():
        others = set(scene.get_all_objects_list())
        roots = SceneLoader(resources, scene, renderer).load_scene_gltf(get_asset("tube_lights.glb"))
        state["objects"] = [obj for obj in scene.get_all_objects_list() if obj not in others]
        others.clear()
        objects = {obj.getName(): obj for obj in state["objects"]}
        character = next(root for root in roots if isinstance(root, CharacterObject))
        checks.check([root.getName() for root in roots] == ["stand", character.getName()], "a static node with a light and the character are loaded", "roots")

        def is_parent(parent, child):
            return objects[child].getTransform().getParentId() == parent.getTransform().getId()

        lamp_position = np.array([0.0, LAMP_JOINT * bending_tube.BONE_LENGTH, 0.0]) + LAMP_POSITION
        checks.check(is_parent(character, "lamp") and is_parent(objects["lamp"], "lamp_light") and np.allclose([*objects["lamp"].getTransform().getTranslation()], lamp_position),
                     "the light below a joint is at its rest position in the character", "light below a joint")
        checks.check(is_parent(objects["stand"], "stand_light") and np.allclose([*objects["stand"].getTransform().getTranslation()], STAND_POSITION),
                     "the light above the skeleton is not part of the character", "light above the skeleton")
        checks.check(np.allclose([*character.getTransform().getTranslation()], STAND_POSITION), "the static node places the character", "position")
        objects.clear()
        roots = character = None
        harness.process_events(0.5)
        destroy_objects()

    def tangents():
        #from the side of the sun, since the normal bias of realtime shadows follows the vertex normals
        look_at([1.8, 4.0, 2.6], [0.0, 0.9, 0.0])
        pipelines = (REALTIME, PATH_TRACER)
        for name in ("bumps_file", "bumps_generated", "bumps_flipped", "bumps_normals", "bumps_open", "bumps_open_normals", "box_file", "box_generated", "box_no_uvs"):
            if name == "box_file":
                look_at([2.6, 2.0, 3.0], [0.0, 0.9, 0.0])
            others = set(scene.get_all_objects_list())
            SceneLoader(resources, scene, renderer).load_scene_gltf(get_asset(f"{name}.glb"))
            state["objects"] = [obj for obj in scene.get_all_objects_list() if obj not in others]
            others.clear()
            capture(name, (PATH_TRACER,) if name.startswith("bumps_open") else pipelines)
        compare("bumps_open", "bumps_open_normals", PATH_TRACER)
        for pipeline in pipelines:
            compare("bumps_file", "bumps_generated", pipeline)
            compare("bumps_file", "bumps_flipped", pipeline, expect_same=False)
            compare("bumps_file", "bumps_normals", pipeline)
            compare("box_file", "box_generated", pipeline)
            compare("box_file", "box_no_uvs", pipeline)

    def let_go():
        destroy_objects()
        state.clear()
        gc.collect()

    return checks.run([(load, 1.5), (tubes, 0.1), (flat_normals, 0.1), (figure_without_skin, 0.1), (moving_nodes, 0.1), (lights, 0.1), (tangents, 0.1), (let_go, 0.5)])


if __name__ == "__main__":
    sys.exit(main())
