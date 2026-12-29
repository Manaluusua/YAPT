"""Checks clips that play on characters with other bones, proportions and rest poses than the skeleton they are made for.

  - the clips of humanoid_clips.glb on humanoid.glb and humanoid_tall.glb have to look like static meshes in the poses that
    gltf_evaluation.py retargets, and like the clips themselves on humanoid_source.glb
  - in these poses the feet that stand on the ground stay there: they neither sink nor slide
  - root motion moves the characters by the length of their legs
  - bones that are matched by hand, a turn that is given, and settings that change while the clock is stopped. The report is
    printed once, wrong settings are refused

    python Tests/Animation/retargeting_test.py --bin-dir Build/SmokeTest/All/Bin/Debug --backend Vulkan
"""

import contextlib
import gc
import io
import math
import sys

import numpy as np

from figure_assets import CROUCH_DURATION, SOURCE, STEP_LENGTH, TALL, WALK_DURATION
from generate_test_assets import ARMATURE_POSITION, get_asset
from glb_writer import around, to_matrix
from gltf_evaluation import LIKE_PARENT, LIKE_REST, GlbFile, retarget_pose
from image_checks import MAX_FRAMES, REALTIME, ImageChecks, create_test_stage, get_materials, parse_args

WINDOW_SIZE = (560, 360)
PATH_TRACER = "BPT_WITH_NEE"
UP = [0.0, 1.0, 0.0]

#at samples of the converted clips, in between the parts of a rotation are interpolated in another way
TIMES = {"walk_forward": 20 / 60, "crouch": 66 / 60, "wave": 13 / 60}
HUMANOID_LEGS = 0.43 + 0.42
MAX_REL_DOWN_PERCENT = 0.3
#in meters
MAX_FOOT_ERROR = 0.012

#the turn of the source, which looks along x
TURN = to_matrix(around(UP, -SOURCE.facing))


def get_matches(names, spine, shoulders, toes):
    """names: function from a part of the body to the bone of the target. spine: the parts of the source for each spine bone."""
    def get_names(target_part, source_part):
        return names(target_part), SOURCE.get_name(source_part)

    first, last = "spine0", f"spine{len(spine) - 1}"
    matches = {names("hips"): (SOURCE.get_name("hips"), get_names(first, "spine0"))}
    for i, part in enumerate(spine):
        pointing = get_names("neck", "neck") if i == len(spine) - 1 else get_names(f"spine{i + 1}", spine[i + 1])
        matches[names(f"spine{i}")] = (SOURCE.get_name(part), pointing)
    matches[names("neck")] = (SOURCE.get_name("neck"), get_names("head", "head"))
    matches[names("head")] = (SOURCE.get_name("head"), LIKE_REST)
    for side in ("left", "right"):
        limbs = [("upper_arm", "forearm"), ("forearm", "hand"), ("hand", LIKE_PARENT), ("upper_leg", "lower_leg"), ("lower_leg", "foot"), ("foot", LIKE_REST)]
        limbs += [("shoulder", "upper_arm")] if shoulders else []
        limbs += [("toes", LIKE_REST)] if toes else []
        for part, end in limbs:
            part = f"{part}_{side}"
            matches[names(part)] = (SOURCE.get_name(part), end if end in (LIKE_PARENT, LIKE_REST) else get_names(f"{end}_{side}", f"{end}_{side}"))
    return matches


def get_humanoid_name(part):
    names = {"hips": "Hips", "spine0": "Spine", "spine1": "Spine1", "neck": "Neck", "head": "Head", "upper_arm": "Arm", "forearm": "ForeArm", "hand": "Hand",
             "upper_leg": "UpLeg", "lower_leg": "Leg", "foot": "Foot"}
    base, _, side = part.rpartition("_")
    return "mixamorig:" + (side.capitalize() + names[base] if side in ("left", "right") else names[part])


SOURCE_LEGS = SOURCE.upper_leg + SOURCE.lower_leg
#file, matches, scale of the movement, where the file places it
TARGETS = {
    "humanoid": ("humanoid.glb", get_matches(get_humanoid_name, ["spine0", "spine2"], False, False), HUMANOID_LEGS / SOURCE_LEGS, ARMATURE_POSITION),
    "tall": ("humanoid_tall.glb", get_matches(TALL.get_name, ["spine0", "spine2"], True, True), (TALL.upper_leg + TALL.lower_leg) / SOURCE_LEGS, [0.0, 0.0, 0.0]),
}


def main():
    output_dir = parse_args(__doc__)

    from yapt_harness import TestHarness
    from yapt import bending_tube
    from py_yapt import RootMotionMode, vec3, vec4

    harness = TestHarness(output_dir, *WINDOW_SIZE)
    checks = ImageChecks(harness)
    app = harness._app
    renderer, scene, resources = app.get_renderer(), app.get_scene(), app.get_resources()
    #everything that belongs to the renderer, so that it can be let go of before the shutdown
    state = {"characters": [], "statics": []}
    clip_file, files = GlbFile(get_asset("humanoid_clips.glb")), {name: GlbFile(get_asset(target[0])) for name, target in TARGETS.items()}

    def compare(*args, **kwargs):
        checks.compare(*args, max_rel_down=MAX_REL_DOWN_PERCENT, **kwargs)

    def look_at(position, target):
        scene.get_main_camera().getTransform().lookAt(vec3(position), vec3(target), vec3(UP))

    def add_character(name, position):
        character = scene.create_character(name, state["assets"][name])
        character.getTransform().setTranslation(vec3(position))
        state["characters"].append(character)
        return character

    def destroy_all():
        for obj in state["characters"] + state["statics"]:
            scene.destroy_object(obj)
        obj = None
        state["characters"].clear()
        state["statics"].clear()
        gc.collect()

    def get_primitives(name, clip, time, matches=None, turn=TURN):
        """What a target has to look like, from the files."""
        _, default_matches, scale, position = TARGETS[name]
        source_pose = clip_file.get_pose(clip_file.get_clip_index(clip), time)
        primitives = files[name].get_primitives(retarget_pose(clip_file, source_pose, files[name], matches or default_matches, turn, scale))
        #the stick in its hand is a part of the skinned meshes in the renderer
        for primitive in primitives:
            primitive.positions = primitive.positions - position
        return primitives

    def add_static(name, primitives, position):
        for primitive, material in zip(primitives, get_materials(state["assets"][name]), strict=True):
            obj = scene.create_render_object("static")
            geometry = bending_tube.Geometry(primitive.positions, primitive.normals, None, primitive.uvs, primitive.indices, [(0, len(primitive.indices), 0)])
            obj.setMesh(bending_tube.create_mesh(renderer, "static", geometry, False))
            obj.setMaterial(material, 0)
            obj.getTransform().setTranslation(vec3(position))
            state["statics"].append(obj)

    def load():
        create_test_stage(app)
        state["assets"] = {name: resources.load_character(get_asset(target[0])) for name, target in TARGETS.items()}
        state["assets"]["source"] = resources.load_character(get_asset("humanoid_source.glb"))
        state["clips"] = resources.load_animations(get_asset("humanoid_clips.glb"))
        harness.set_output(denoise=False, tonemap=True, exposure=1.0)
        harness.set_int("_DEBUG.Accumulation.MaxFrames", MAX_FRAMES)
        #compiles its pipelines on first use
        harness.set_option("RenderPipeline", REALTIME)
        scene.set_animation_playing(False)

    PLACES = {"source": [-1.5, 0.0, 0.0], "humanoid": [0.0, 0.0, 0.0], "tall": [1.5, 0.0, 0.0]}

    def poses():
        look_at([0.0, 1.6, 4.6], [0.0, 1.0, 0.3])
        source = add_character("source", PLACES["source"])
        source.getTransform().setOrientation(vec4([float(x) for x in around(UP, -SOURCE.facing)]))
        others = {name: add_character(name, PLACES[name]) for name in TARGETS}
        for clip, time in TIMES.items():
            scene.set_animation_time(3.0)
            printed = io.StringIO()
            with contextlib.redirect_stdout(printed):
                for character in (source, *others.values()):
                    character.play(state["clips"][clip], startTime=time, speed=0.0)
            first = clip == next(iter(TIMES))
            checks.check(printed.getvalue().count("retargeting clips of humanoid_clips to") == (2 if first else 0), f"the reports are printed {'once' if first else 'only once'}", "printed reports")
            if first:
                print(printed.getvalue(), end="", flush=True)
            for pipeline in (REALTIME, PATH_TRACER):
                checks.capture_held(f"pose_{clip}", pipeline)
        source = character = None
        others.clear()
        destroy_all()

        for clip, time in TIMES.items():
            source = add_character("source", PLACES["source"])
            source.getTransform().setOrientation(vec4([float(x) for x in around(UP, -SOURCE.facing)]))
            source.play(state["clips"][clip], startTime=time, speed=0.0)
            source = None
            for name in TARGETS:
                add_static(name, get_primitives(name, clip, time), PLACES[name])
            harness.wait_for_meshlet_builds()
            for pipeline in (REALTIME, PATH_TRACER):
                checks.capture_held(f"pose_{clip}_expected", pipeline)
                compare(f"pose_{clip}", f"pose_{clip}_expected", pipeline)
            destroy_all()

    def feet():
        """Of the poses that the images were compared with."""
        for name, (_, matches, scale, _) in TARGETS.items():
            file = files[name]
            rest = min(primitive.positions[:, 1].min() for primitive in file.get_primitives(file.get_rest_pose()))
            names = [node.get("name") for node in file.json["nodes"]]
            feet = [names.index(bone) for bone, (match, _) in matches.items() if match in (SOURCE.get_name("foot_left"), SOURCE.get_name("foot_right"))]
            for clip, duration in (("walk_forward", WALK_DURATION), ("crouch", CROUCH_DURATION)):
                heights, slides = [], []
                for i in range(24):
                    phase = (i + 0.5) / 24
                    positions = []
                    for time in (phase * duration, phase * duration + 0.01):
                        source_pose = clip_file.get_pose(clip_file.get_clip_index(clip), time)
                        pose = retarget_pose(clip_file, source_pose, file, matches, TURN, scale)
                        positions.append(np.array([file.get_world_matrices(pose)[foot][:3, 3] for foot in feet]))
                    heights.append(min(primitive.positions[:, 1].min() for primitive in file.get_primitives(pose)) - rest)
                    speeds = np.linalg.norm((positions[1] - positions[0])[:, [0, 2]], axis=1) / 0.01
                    slides.append(speeds.max() if clip == "crouch" else speeds.min())
                speed = 2.0 * STEP_LENGTH * scale / WALK_DURATION
                checks.check(max(np.abs(heights)) < MAX_FOOT_ERROR, f"{name}, {clip}: the lowest point is {min(heights) * 1000:+.1f} to {max(heights) * 1000:+.1f} mm from the ground", f"height of the feet of {name} in {clip}")
                checks.check(max(slides) < 0.05 * speed, f"{name}, {clip}: the feet slide with up to {max(slides) * 1000:.0f} mm/s, walking has {speed * 1000:.0f} mm/s", f"sliding feet of {name} in {clip}")

    def root_motion():
        scene.set_animation_time(7.0)
        for name in TARGETS:
            character = add_character(name, PLACES[name])
            character.setRootMotion(RootMotionMode.EXTRACT)
            character.play(state["clips"]["walk_forward"])
        scene.set_animation_time(7.0 + 2.25 * WALK_DURATION)
        harness.process_events(0.2)
        for name, character in zip(TARGETS, state["characters"]):
            movement = np.array([*character.getTransform().getTranslation()]) - PLACES[name]
            expected = [0.0, 0.0, 2.25 * 2.0 * STEP_LENGTH * TARGETS[name][2]]
            checks.check(np.allclose(movement, expected, atol=2e-3), f"{name} walked by {np.round(movement, 3)}, expected {np.round(expected, 3)}", f"root motion of {name}")
        character = None
        destroy_all()

    def expect_error(function, name):
        try:
            function()
            checks.check(False, f"{name} is refused", name)
        except ValueError as error:
            checks.check(True, f"refused: {error}", name)

    def settings():
        look_at([0.0, 1.5, 3.4], [0.0, 1.0, 0.0])
        clip, asset = state["clips"]["wave"], state["assets"]["tall"]
        report = scene.get_retarget_report(clip, asset)
        checks.check(report.isRetargeted and report.matches["UpperLeg.L"] == "thigh_l" and report.matches["Armature"] is None and report.bonesWithoutMatch == ["Armature"] and
                     report.unusedBones == ["root", "spine_02"] and abs(report.turn + 90.0) < 1e-3 and abs(report.movementScale - 1.5) < 1e-4, "the report has the matches", "report")
        checks.check(not scene.get_retarget_report(clip, state["assets"]["source"]).isRetargeted, "clips are played as they are on their own skeleton", "report of the source")
        report = None
        expect_error(lambda: scene.set_retarget_settings(clip, asset, bones={"Hand.L": "no such bone"}), "an unknown bone of the source")
        expect_error(lambda: scene.set_retarget_settings(clip, asset, bones={"no such bone": None}), "an unknown bone of the target")
        expect_error(lambda: scene.set_retarget_settings(clip, asset, moving_bones=["no such bone"]), "an unknown moving bone")
        expect_error(lambda: scene.set_retarget_settings(clip, state["assets"]["source"]), "settings for the same skeleton")

        time = TIMES["wave"]
        add_character("tall", [0.0, 0.0, 0.0]).play(clip, startTime=time, speed=0.0)
        checks.capture_held("settings_default", REALTIME)
        #the figure of the clip seen from behind, so its right arm is on the left
        swapped = [(f"{part}_{side}", f"{part}_{other}") for side, other in (("left", "right"), ("right", "left")) for part in ("shoulder", "upper_arm", "forearm", "hand")]
        bones = {TALL.get_name(part): SOURCE.get_name(other) for part, other in swapped}
        scene.set_retarget_settings(state["assets"]["source"], asset, bones=bones, turn=90.0)
        checks.capture_held("settings_changed", REALTIME)
        scene.set_retarget_settings(clip, asset)
        checks.capture_held("settings_default_again", REALTIME)
        compare("settings_default", "settings_changed", REALTIME, expect_same=False)
        compare("settings_default", "settings_default_again", REALTIME)
        destroy_all()

        matches = dict(TARGETS["tall"][1])
        ends = {"shoulder": "upper_arm", "upper_arm": "forearm", "forearm": "hand"}
        for part, other in swapped:
            (limb, side), (_, other_side) = part.rsplit("_", 1), other.rsplit("_", 1)
            pointing = (TALL.get_name(f"{ends[limb]}_{side}"), SOURCE.get_name(f"{ends[limb]}_{other_side}")) if limb in ends else LIKE_PARENT
            matches[TALL.get_name(part)] = (SOURCE.get_name(other), pointing)
        add_static("tall", get_primitives("tall", "wave", time, matches, to_matrix(around(UP, 0.5 * math.pi))), [0.0, 0.0, 0.0])
        harness.wait_for_meshlet_builds()
        checks.capture_held("settings_changed_expected", REALTIME)
        compare("settings_changed", "settings_changed_expected", REALTIME)
        destroy_all()

    def let_go():
        destroy_all()
        state.clear()
        gc.collect()

    return checks.run([(load, 1.5), (poses, 0.1), (feet, 0.1), (root_motion, 0.1), (settings, 0.1), (let_go, 0.5)])


if __name__ == "__main__":
    sys.exit(main())
