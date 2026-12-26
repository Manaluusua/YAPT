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

import gc
import math
import sys

import numpy as np

from image_checks import MAX_FRAMES, REALTIME, ImageChecks, create_test_stage, parse_args

WINDOW_SIZE = (640, 480)
PATH_TRACERS = ["BPT_WITH_NEE", "BDPT"]
COPY_POSITIONS = [-1.6, 1.6]
POSES = {"first": (-1.2, 0.0), "second": (1.9, 0.6), "third": (1.4, -0.5)}
STRESS_ROUNDS = 12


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

    steps = [(load, 2.0), (posed_lit, 0.1), (static_lit, 0.1), (emissive, 0.1), (shadow_pages, 0.1), (stress, 0.1), (let_go, 0.5)]
    return checks.run(steps)


if __name__ == "__main__":
    sys.exit(main())
