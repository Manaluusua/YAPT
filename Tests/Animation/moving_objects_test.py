"""Checks that a scene looks the same no matter how its render objects got into their state.

  - for some hundred frames random objects are moved, created, deleted, and get other meshes, materials, flags, pose slots
    and poses, while the pipelines are switched
  - then, in realtime, every kind of change happens once more in a frame of its own, in an order in which none of them
    hides that an earlier one was missed. The objects that change come from outside of the view
  - the image has to match a scene whose objects were created in the final state, in BPT_WITH_NEE, BDPT and Realtime (WIP).
    The only mesh that emits light is the one that got its material last
  - no bottom level acceleration structure may be built in realtime, and exactly the missing ones once the path tracer
    runs again
  - setting the transforms that the objects already have must not restart accumulation
  - no shadow page may be rendered again while nothing changes, except below objects with the flag for it
  - changing a few of many objects has to write exactly those again, in every pipeline, also in one that was not queued
    while they changed
  - an emissive object whose number of materials is not the number of its submeshes has to light the scene like one with a
    material per submesh

    python Tests/Animation/moving_objects_test.py --bin-dir Build/SmokeTest/All/Bin/Debug --backend Vulkan
"""

import copy
import gc
import random
import sys

import numpy as np

from image_checks import MAX_FRAMES, REALTIME, DebugLog, ImageChecks, create_test_stage, parse_args

WINDOW_SIZE = (640, 480)
SEED = 7
PIPELINES = ["BPT_WITH_NEE", "BDPT", REALTIME]
OBJECT_COUNT = 40
#frames with random changes per pipeline, in this order
FRAMES_PER_PIPELINE = 60
PIPELINE_ORDER = [REALTIME, "BPT_WITH_NEE", REALTIME, "BDPT", "BPT_WITH_NEE", REALTIME]
CHANGES_PER_FRAME = 5
POSES = [(-1.2, 0.0), (1.9, 0.6), (1.4, -0.5)]
OUTSIDE = 60.0
#realtime renders the shadows in the whole box around an old and a new pose again, so it has to be small
POSE_OFFSET = 6.0
#a few can change with every switch of the pipeline
MAX_WRONG_PIXELS = 50
#of small objects. Enough that every GRID_STEPth one makes more ranges than are written separately
GRID_SIZE = (60, 40)
GRID_STEP = 24
NEW_STRUCTURES = r"Building (\d+) new bottom level acceleration structures"


class State:
    """What an object shows, enough to create it again."""

    def __init__(self, mesh, material, slot=None):
        self.mesh = mesh
        self.material = material
        self.slot = slot
        self.translation = [0.0, 0.0, 0.0]
        self.orientation = (0.0, 0.0, 0.0, 1.0)
        self.scale = [1.0, 1.0, 1.0]
        self.cast_shadow = True


def main():
    output_dir = parse_args(__doc__)

    from yapt_harness import TestHarness, HarnessError
    from yapt import bending_tube
    from yapt.random_shapes import q_axis_angle
    from py_yapt import Material, RenderObject, vec3, vec4

    harness = TestHarness(output_dir, *WINDOW_SIZE)
    checks = ImageChecks(harness)
    app = harness._app
    renderer = app.get_renderer()
    scene = app.get_scene()
    rng = random.Random(SEED)
    tube, ball = bending_tube.create_tube(), bending_tube.create_ball()
    skinned_geometries = [tube, ball]
    #everything that belongs to the renderer, so that it can be let go of before the shutdown. objects: [object, State]
    held = {"objects": [], "meshes": [], "materials": [], "slots": []}

    def create_material(name, albedo, emission=None):
        material = renderer.createMaterial(name)
        material.setFromMaterialPreset(Material.MaterialPreset.PLASTIC)
        material.setAlbedo(vec3(albedo))
        material.setRoughness(0.5)
        if emission is not None:
            material.setEmission(vec3(emission))
        return material

    def move_geometry(geometry, offset):
        moved = copy.copy(geometry)
        moved.positions = geometry.positions + np.array(offset, dtype=np.float32)
        return moved

    def set_pose(slot, pose, offset=0.0):
        matrices = bending_tube.bend(*POSES[pose])
        matrices[:, 0, 3] += offset
        slot.setPose(matrices, *bending_tube.get_posed_bounds(skinned_geometries, matrices))

    def apply(obj, state):
        obj.setMesh(state.mesh)
        obj.setPoseSlot(state.slot)
        apply_material(obj, state)
        apply_transform(obj, state)
        apply_flags(obj, state)

    def apply_flags(obj, state):
        obj.setFlags(obj.getFlags() | RenderObject.FLAG_CAST_SHADOW if state.cast_shadow else obj.getFlags() & ~RenderObject.FLAG_CAST_SHADOW)

    def apply_material(obj, state):
        obj.setMaterials([state.material] * state.mesh.getSubmeshCount())

    def apply_transform(obj, state):
        transform = obj.getTransform()
        transform.setTranslation(vec3(state.translation))
        transform.setOrientation(vec4(state.orientation))
        transform.setScale(vec3(state.scale))

    def create_object(state):
        obj = scene.create_render_object("moving")
        apply(obj, state)
        held["objects"].append([obj, state])
        return held["objects"][-1]

    def destroy_object(entry):
        held["objects"].remove(entry)
        scene.destroy_object(entry[0])
        entry.clear()

    def destroy_all_objects():
        for entry in list(held["objects"]):
            destroy_object(entry)

    def randomize_transform(state):
        state.translation = [rng.uniform(-5.0, 5.0), rng.uniform(0.0, 2.5), rng.uniform(-7.0, 2.0)]
        state.orientation = q_axis_angle([rng.uniform(-1.0, 1.0), 1.0, rng.uniform(-1.0, 1.0)], rng.uniform(0.0, 360.0))
        state.scale = [rng.uniform(0.2, 0.5) for _ in range(3)]

    def random_material():
        return rng.choice(held["materials"])

    def create_random_state():
        slot = rng.choice(held["slots"] + [None])
        mesh = rng.choice(held["skinned"]) if slot is not None else rng.choice(held["meshes"])
        state = State(mesh, random_material(), slot)
        randomize_transform(state)
        return state

    def change_randomly():
        for _ in range(CHANGES_PER_FRAME):
            kind = rng.choice(["create", "destroy", "transform", "transform", "transform", "mesh", "material", "flags", "slot", "pose", "geometry"])
            entry = rng.choice(held["objects"])
            obj, state = entry
            if kind == "create" and len(held["objects"]) < 1.5 * OBJECT_COUNT:
                create_object(create_random_state())
            elif kind == "destroy" and len(held["objects"]) > 0.5 * OBJECT_COUNT:
                destroy_object(entry)
            elif kind == "transform":
                randomize_transform(state)
                apply_transform(obj, state)
            elif kind == "mesh":
                changed = create_random_state()
                state.mesh, state.slot = changed.mesh, changed.slot
                apply(obj, state)
            elif kind == "material":
                state.material = rng.choice(held["materials"] + [held["emissive"]])
                apply_material(obj, state)
            elif kind == "flags":
                state.cast_shadow = not state.cast_shadow
                apply(obj, state)
            elif kind == "slot":
                state.slot = rng.choice(held["slots"] + [None])
                if state.slot is not None:
                    state.mesh = rng.choice(held["skinned"])
                apply(obj, state)
            elif kind == "pose":
                set_pose(rng.choice(held["slots"]), rng.randrange(len(POSES)))
            elif kind == "geometry" and rng.random() < 0.2:
                set_geometry(held["meshes"][-1], move_geometry(ball, [0.0, rng.uniform(-1.0, 1.0), 0.0]))
            obj = state = entry = None

    def set_geometry(mesh, geometry):
        bending_tube.set_vertices(renderer, mesh, "changed", geometry)
        bending_tube.set_triangles(renderer, mesh, "changed", geometry)

    def run_frames(changes):
        """Each of the functions ahead of a frame of its own."""
        remaining, errors = list(changes), []

        def tick(_):
            try:
                remaining.pop(0)()
            except Exception as error:
                errors.append(error)
                remaining.clear()
            if not remaining:
                app.remove_tick_listener(tick)
        app.add_tick_listener(tick)
        while remaining:
            harness.process_events(0.02)
        if errors:
            raise errors[0]
        harness.process_events(0.1)

    def load():
        create_test_stage(app)
        held["materials"] = [create_material(f"mat_{i}", albedo) for i, albedo in enumerate([[0.15, 0.3, 0.6], [0.8, 0.35, 0.1], [0.2, 0.6, 0.2], [0.7, 0.7, 0.7]])]
        held["emissive"] = create_material("light_mat", [0.1, 0.1, 0.1], [12.0, 8.0, 4.0])
        #the last one gets other vertices now and then
        held["meshes"] = [bending_tube.create_mesh(renderer, name, geometry, False) for name, geometry in [("tube", tube), ("ball", ball), ("changing", ball)]]
        held["skinned"] = [bending_tube.create_mesh(renderer, f"skinned_{i}", geometry, True) for i, geometry in enumerate(skinned_geometries)]
        held["slots"] = [renderer.createPoseSlot(held["skinned"], bending_tube.JOINT_COUNT) for _ in range(3)]
        for i, slot in enumerate(held["slots"]):
            set_pose(slot, i)
        for _ in range(OBJECT_COUNT):
            create_object(create_random_state())

        scene.get_main_camera().getTransform().lookAt(vec3([0.0, 3.2, 8.0]), vec3([0.0, 1.6, 0.0]), vec3([0.0, 1.0, 0.0]))
        harness.set_output(denoise=False, tonemap=True, exposure=1.0)
        harness.set_int("_DEBUG.Accumulation.MaxFrames", MAX_FRAMES)
        harness.set_option("RenderPipeline", REALTIME)

    def change_everything():
        for pipeline in PIPELINE_ORDER:
            harness.set_option("RenderPipeline", pipeline)
            run_frames([change_randomly] * FRAMES_PER_PIPELINE)
            if harness.grab_frame().max() == 0:
                raise HarnessError("frame is completely black")
        checks.check(True, f"{FRAMES_PER_PIPELINE * len(PIPELINE_ORDER)} frames with random changes, {len(held['objects'])} objects", "random changes")

    def place(state, x, z, height=0.4):
        state.translation, state.orientation, state.scale = [x, height, z], q_axis_angle([0.3, 1.0, 0.1], 40.0 * x), [0.5, 0.5, 0.35]
        return state

    def last_changes():
        """The objects are apart and have pose slots of their own, so that no shadow page is only right because of another change."""
        for entry in list(held["objects"]):
            if entry[1].material is held["emissive"]:
                entry[1].material = held["materials"][0]
                apply(*entry)
        entry = None
        set_pose(held["slots"][2], 2)
        own_slots = held["own_slots"] = [renderer.createPoseSlot(held["skinned"], bending_tube.JOINT_COUNT) for _ in range(3)]
        for i, slot in enumerate(own_slots):
            set_pose(slot, i, POSE_OFFSET)
        light, moving, changing, posed, switching = [create_object(state) for state in [
            place(State(held["meshes"][1], held["materials"][1]), -0.5, -1.0),
            place(State(held["meshes"][0], held["materials"][1]), OUTSIDE, 3.0),
            place(State(held["meshes"][-1], held["materials"][2]), -5.0, -3.0),
            place(State(held["skinned"][0], held["materials"][0], own_slots[0]), 0.9, 3.0),
            place(State(held["skinned"][0], held["materials"][3], own_slots[1]), 2.2, 3.0)]]
        attaching = create_object(place(State(held["skinned"][1], held["materials"][2]), 1.4, 1.8))
        #the only object with this mesh, its BLAS has to go too
        single = create_object(place(State(bending_tube.create_mesh(renderer, "single", tube, False), held["materials"][0]), 3.2, 0.0))
        run_frames([lambda: set_geometry(held["meshes"][-1], move_geometry(ball, [OUTSIDE, 0.0, 0.0]))])
        checks.capture_held("before", "BPT_WITH_NEE")

        def change_material():
            light[1].material = held["emissive"]
            apply_material(*light)

        def move():
            place(moving[1], -0.3, 3.0)
            apply_transform(*moving)

        def switch_slot():
            switching[1].slot = held["slots"][2]
            switching[0].setPoseSlot(held["slots"][2])

        def attach_slot():
            attaching[1].slot = own_slots[2]
            attaching[0].setPoseSlot(own_slots[2])

        def create():
            meshes = [bending_tube.create_mesh(renderer, name, geometry, False) for name, geometry in [("new_tube", tube), ("new_ball", ball)]]
            for i, mesh in enumerate(meshes):
                create_object(place(State(mesh, held["materials"][2 + i]), -2.5 + 0.7 * i, 3.0))

        harness.set_option("RenderPipeline", REALTIME)
        harness.process_events(0.5)
        log = DebugLog(harness.output_dir / "structures_log.txt")
        try:
            harness.process_events(1.0)
            first = log.count_lines()
            run_frames([lambda: set_geometry(held["meshes"][-1], ball), create, lambda: destroy_object(single), change_material, move,
                        lambda: set_pose(own_slots[0], 0), switch_slot, attach_slot, lambda: set_pose(own_slots[2], 1)])
            checks.capture_held("changed", REALTIME)
            harness.process_events(0.5)
            traced = log.count_lines()
            checks.capture_held("changed", "BPT_WITH_NEE")
            harness.process_events(0.5)
            untraced, built = log.find_numbers(NEW_STRUCTURES, first, traced), log.find_numbers(NEW_STRUCTURES, traced)
        finally:
            log.close()
        if not untraced and not built:
            print("  SKIPPED new structures: no log lines, is another debug output listener or a debugger running?", flush=True)
        else:
            #a tube has two submeshes, a ball one
            checks.check(not untraced and built == [4], f"new structures: {untraced} in realtime, {built} once the path tracer runs, expected [] and [4]", "new structures")
        checks.capture_held("changed", "BDPT")
        checks.compare("changed", "before", "BPT_WITH_NEE", expect_same=False)

    def same_transforms():
        checks.capture_held("changed", "BPT_WITH_NEE")

        def set_again():
            for obj, state in held["objects"]:
                apply_transform(obj, state)

        run_frames([set_again] * 5)
        frames = [harness.grab_frame() for _ in range(5)]
        checks.check(all(np.array_equal(frame, checks.get_capture("changed", "BPT_WITH_NEE")) for frame in frames),
                     "frames stay the same when objects get the transform they have", "the same transforms")

    def shadow_pages():
        obj, state = next(entry for entry in held["objects"] if entry[1].cast_shadow)

        def set_always_invalidate(on):
            flag = RenderObject.FLAG_SHADOW_ALWAYS_INVALIDATE
            obj.setFlags(obj.getFlags() | flag if on else obj.getFlags() & ~flag)

        set_always_invalidate(True)
        harness.process_events(0.2)
        checks.shadow_pages(lambda: set_always_invalidate(False), lambda: set_always_invalidate(True), 1.5)
        set_always_invalidate(False)

    def compare_with_new_objects():
        states = [state for _, state in held["objects"]]
        destroy_all_objects()
        gc.collect()
        harness.process_events(0.3)
        rng.shuffle(states)
        for state in states:
            create_object(state)
        for pipeline in PIPELINES:
            checks.capture_held("created", pipeline)
            checks.compare("changed", "created", pipeline, max_wrong_pixels=None if pipeline == "BDPT" else MAX_WRONG_PIXELS)

    def create_grid():
        """The objects next to each other are also neighbours in the instance data."""
        destroy_all_objects()
        held["grid_materials"] = [create_material(f"grid_{i}", albedo) for i, albedo in enumerate([[0.9, 0.9, 0.1], [0.1, 0.6, 0.6], [0.6, 0.1, 0.6]])]
        columns, rows = GRID_SIZE
        for i in range(columns * rows):
            #a few skinned ones, and a few with the mesh that gets other vertices
            mesh = {50: held["skinned"][0], 60: held["meshes"][-1]}.get(i % 100, held["meshes"][i % 2])
            state = State(mesh, held["grid_materials"][1 + i % 2])
            place_in_grid(state, i)
            create_object(state)

    def place_in_grid(state, i, height=0.0):
        column, row = i % GRID_SIZE[0], i // GRID_SIZE[0]
        state.translation = [0.13 * (column - 0.5 * GRID_SIZE[0]), 0.1 + height, 3.0 - 0.2 * row]
        state.scale = [0.05, 0.05, 0.05]

    def change_grid(offset):
        """One frame per change, none of them creates or destroys an object or changes a mesh. offset: another one changes others."""
        objects = held["objects"]
        count = len(objects)

        def move(indices, height):
            for i in indices:
                place_in_grid(objects[i][1], i, height)
                apply_transform(*objects[i])

        def change_material():
            entry = objects[count // 4 + 5 + offset]
            entry[1].material = held["emissive"]
            apply_material(*entry)

        def change_flags():
            entry = objects[count // 3 + 5 + offset]
            entry[1].cast_shadow = False
            apply_flags(*entry)

        def change_slot():
            entry = objects[100 * offset + 550]
            entry[1].slot = held["slots"][0]
            entry[0].setPoseSlot(entry[1].slot)

        def release_material():
            #nothing uses it, but the GPU data of the others may move
            held["grid_materials"][0] = None

        return [lambda: move(range(offset, count, GRID_STEP), 0.25), change_material, change_flags, change_slot, release_material,
                lambda: move([0, count // 2 + 5 + offset, count - 1], 0.4 + 0.02 * offset)]

    def use_pipeline(pipeline):
        """The selector makes a new one with every switch, which has not seen any object yet."""
        app.get_pipeline_selector()._pipeline = pipeline

    def compare_parts():
        for i, name in enumerate(PIPELINES):
            create_grid()
            checks.capture_held("grid", name)
            run_frames(change_grid(3))
            checks.capture_held("parts", name)
            checks.compare("parts", "grid", name, expect_same=False, max_wrong_pixels=MAX_WRONG_PIXELS)

            pipeline = app.get_pipeline_selector().get_pipeline()
            use_pipeline(renderer.createRenderPipeline("BDPT" if name == REALTIME else REALTIME))
            harness.process_events(0.5)
            run_frames(change_grid(10))
            use_pipeline(pipeline)
            pipeline = None
            #while the pipeline is active, so that the new acceleration structure can't get the memory of the old one
            harness.process_events(0.5)
            run_frames([lambda: set_geometry(held["meshes"][-1], move_geometry(ball, [0.0, 3.0 + i, 0.0]))])
            checks.capture_held("skipped", name)
            checks.compare("skipped", "parts", name, expect_same=False, max_wrong_pixels=MAX_WRONG_PIXELS)

            states = [state for _, state in held["objects"]]
            destroy_all_objects()
            harness.process_events(0.3)
            for state in states:
                create_object(state)
            checks.capture_held("new_grid", name)
            checks.compare("skipped", "new_grid", name, max_wrong_pixels=None if name == "BDPT" else MAX_WRONG_PIXELS)

    def compare_material_counts():
        destroy_all_objects()
        tube_mesh, ball_mesh = held["meshes"][:2]
        obj, _ = create_object(place(State(tube_mesh, held["emissive"]), 0.0, 1.0))
        checks.capture_held("two_materials", "BPT_WITH_NEE")
        obj.setMaterials([held["emissive"]])
        checks.capture_held("one_material", "BPT_WITH_NEE")
        obj.setMaterials([held["emissive"]] * 2)
        obj.setMesh(ball_mesh)
        checks.capture_held("leftover_material", "BPT_WITH_NEE")
        obj = None
        destroy_all_objects()
        create_object(place(State(ball_mesh, held["emissive"]), 0.0, 1.0))
        checks.capture_held("new_ball", "BPT_WITH_NEE")
        checks.compare("one_material", "two_materials", "BPT_WITH_NEE", max_wrong_pixels=MAX_WRONG_PIXELS)
        checks.compare("leftover_material", "new_ball", "BPT_WITH_NEE", max_wrong_pixels=MAX_WRONG_PIXELS)

    def let_go():
        destroy_all_objects()
        held.clear()
        gc.collect()

    return checks.run([(load, 2.0), (change_everything, 0.1), (last_changes, 0.1), (same_transforms, 0.1), (shadow_pages, 0.1),
                       (compare_with_new_objects, 0.1), (compare_parts, 0.1), (compare_material_counts, 0.1), (let_go, 0.5)])


if __name__ == "__main__":
    sys.exit(main())
