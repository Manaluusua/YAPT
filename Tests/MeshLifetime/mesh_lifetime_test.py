"""Stress test for mesh lifetimes: meshes are swapped out and render objects deleted while frames keep rendering.

Every round loads the shape meshes again (the Resources cache is bypassed, so they are new meshes) and
  - points every render object at its new copy while the async meshlet builds are still running, so the
    objects wait on uncommitted meshes for a few frames while their old meshes get released
  - deletes a third of the render objects and creates new ones in their place with the new meshes
A frame is read back after every round, and the process's dedicated GPU memory is sampled. It has to stay flat
across rounds. Then a few copies of a large mesh are added and deleted again, and the memory they took has to
come back. They are path traced first and deleted in realtime, where nothing traces: their acceleration structures
have to go there too. Every change leaves the scene looking the same, so the path traced image of the end has to match the
one from the start.

    python Tests/MeshLifetime/mesh_lifetime_test.py --bin-dir Build/SmokeTest/All/Bin/Debug --backend Vulkan
"""

import argparse
import gc
import os
import subprocess
import sys
from pathlib import Path

TEST_DIR = Path(__file__).resolve().parent
ROUNDS = 8
SCENE_SEED = "1234"
#memory may wobble a little (allocator blocks, readback buffers), a leak of the meshes grows by much more per round
ALLOWED_GROWTH_MB = 64.0
HEAVY_MESH = "models/dragon.glb"
HEAVY_COPIES = 16


def parse_args():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--bin-dir", required=True, help="Bin/<Config> folder of the build to test")
    parser.add_argument("--backend", default="DirectX12", choices=["DirectX12", "Vulkan"])
    parser.add_argument("--out", default=str(TEST_DIR / "results" / "default"), help="where captures are written")
    parser.add_argument("--rounds", type=int, default=ROUNDS)
    return parser.parse_args()


def dedicated_gpu_memory_mb():
    """Dedicated GPU memory of this process from the Windows performance counters, None if unavailable."""
    command = (f"(Get-Counter '\\GPU Process Memory(pid_{os.getpid()}_*)\\Dedicated Usage').CounterSamples"
               " | Measure-Object -Property CookedValue -Sum | ForEach-Object { $_.Sum }")
    try:
        result = subprocess.run(["powershell", "-NoProfile", "-Command", command], capture_output=True, text=True, timeout=30)
        return float(result.stdout.strip()) / (1024.0 * 1024.0)
    except (OSError, ValueError, subprocess.TimeoutExpired):
        return None


def main():
    args = parse_args()

    os.environ["YAPT_BIN_DIR"] = str(Path(args.bin_dir).resolve())
    os.environ["YAPT_SCENE_SEED"] = SCENE_SEED
    os.environ["YAPT_GRAPHICS_BACKEND"] = args.backend
    sys.path.insert(0, str(TEST_DIR.parent / "IntegratorCompare"))
    sys.path.insert(0, str(TEST_DIR.parent / "Animation"))

    from yapt_harness import TestHarness, HarnessError, SCRIPTS_DIR
    from image_checks import ImageChecks, MAX_FRAMES, REALTIME
    from yapt.random_shapes import MESH_PATHS
    from py_yapt import vec3

    harness = TestHarness(args.out, 1024, 640)
    app = harness._app
    resources = app.get_resources()
    scene = app.get_scene()
    checks = ImageChecks(harness)
    memory = []

    def render_objects():
        return [obj for obj in scene.get_all_objects_list() if hasattr(obj, "setMesh") and obj.getMesh() is not None]

    def load_fresh_meshes():
        """New meshes for every shape, keyed by (gltf mesh name, submesh count)."""
        resources.set_meshlet_mode("async")
        resources._meshes.clear()
        meshes = {}
        for path in MESH_PATHS.values():
            for mesh_array, _ in resources.load_meshes_from_path(path):
                for mesh in mesh_array:
                    meshes[(mesh.getName(), mesh.getSubmeshCount())] = mesh
        resources._meshes.clear()
        return meshes

    def check_frame(label):
        image = harness.capture(label)
        if image.max() == 0:
            raise HarnessError(f"{label}: frame is completely black")

    def sample_memory(label):
        gc.collect()
        harness.process_events(1.0)
        mb = dedicated_gpu_memory_mb()
        memory.append((label, mb))
        print(f"  {label:10s} dedicated GPU memory: {'n/a' if mb is None else f'{mb:9.1f} MB'}", flush=True)

    def load():
        harness.load_scene(SCRIPTS_DIR / "examples" / "load_random_shapes_scene.py")
        harness.set_option("RenderPipeline", "BPT_WITH_NEE")
        print(f"  {args.backend} backend, {len(render_objects())} render objects", flush=True)

    def capture_held(name):
        harness.set_output(denoise=False, tonemap=True, exposure=1.0)
        harness.set_int("_DEBUG.Accumulation.MaxFrames", MAX_FRAMES)
        checks.capture_held(name, "BPT")
        harness.set_int("_DEBUG.Accumulation.MaxFrames", 0)
        harness.set_output()
        harness.set_option("RenderPipeline", "BPT_WITH_NEE")
        harness.process_events(1.0)

    def baseline():
        capture_held("start")
        check_frame("00_loaded")
        sample_memory("loaded")

    def round_step(index):
        def step():
            fresh = load_fresh_meshes()
            objects = render_objects()
            if not objects:
                raise HarnessError("no render objects left")

            #swap while the new meshes' meshlets are still being built: the objects keep rendering their old meshes meanwhile
            for obj in objects:
                mesh = fresh.get((obj.getMesh().getName(), obj.getMesh().getSubmeshCount()))
                if mesh is not None:
                    obj.setMesh(mesh)
            harness.process_events(0.5)

            #replace a third of the objects with new ones
            for obj in objects[index % 3::3]:
                mesh = fresh.get((obj.getMesh().getName(), obj.getMesh().getSubmeshCount()))
                if mesh is None:
                    continue
                new_obj = scene.create_render_object(f"{obj.getName()}_r{index}")
                new_obj.setMesh(mesh)
                source = obj.getTransform()
                transform = new_obj.getTransform()
                transform.setScale(source.getScale())
                transform.setOrientation(source.getOrientation())
                transform.setTranslation(source.getTranslation())
                for submesh, material in enumerate(obj.getMaterials()):
                    if material is not None:
                        new_obj.setMaterial(material, submesh)
                source = transform = new_obj = None
                scene.destroy_object(obj)
            obj = mesh = objects = fresh = None
            gc.collect()

            harness.process_events(0.5)
            harness.wait_for_meshlet_builds()
        return step

    def round_check(index):
        def step():
            check_frame(f"{index + 1:02d}_round")
            sample_memory(f"round {index + 1}")
        return step

    heavy_objects = []

    def add_heavy_meshes():
        sample_memory("before heavy")
        resources.set_meshlet_mode("async")
        for i in range(HEAVY_COPIES):
            resources._meshes.clear()
            for mesh_array, _ in resources.load_meshes_from_path(HEAVY_MESH):
                for mesh in mesh_array:
                    obj = scene.create_render_object(f"heavy_{i}")
                    obj.setMesh(mesh)
                    obj.getTransform().setScale(vec3(0.001))
                    heavy_objects.append(obj)
        resources._meshes.clear()
        harness.wait_for_meshlet_builds()

    def check_heavy():
        check_frame("90_heavy")
        sample_memory("heavy")
        #the pipelines need different amounts of memory, so what the deletion gives back is measured within this one
        harness.set_option("RenderPipeline", REALTIME)
        harness.process_events(2.0)
        sample_memory("realtime")

    def remove_heavy_meshes():
        for obj in heavy_objects:
            scene.destroy_object(obj)
        heavy_objects.clear()
        gc.collect()

    def check_released():
        check_frame("91_released")
        sample_memory("released")
        capture_held("end")
        checks.compare("start", "end", "BPT")

    steps = [(load, 5.0), (baseline, 0.5)]
    for i in range(args.rounds):
        steps += [(round_step(i), 2.0), (round_check(i), 0.5)]
    steps += [(add_heavy_meshes, 2.0), (check_heavy, 0.5), (remove_heavy_meshes, 2.0), (check_released, 0.5)]

    try:
        harness.run(steps)
    except HarnessError as error:
        print(f"\n  FAILED: {error}", file=sys.stderr, flush=True)
        return 1

    by_label = dict(memory)
    rounds = [by_label.get(f"round {i + 1}") for i in range(args.rounds)]
    if all(mb is not None for mb in by_label.values()) and len(rounds) >= 2:
        growth = rounds[-1] - rounds[0]
        heavy = by_label["heavy"] - by_label["before heavy"]
        kept = heavy - (by_label["realtime"] - by_label["released"])
        print(f"\n  dedicated GPU memory from round 1 to round {args.rounds}: {growth:+.1f} MB", flush=True)
        print(f"  {HEAVY_COPIES} copies of {HEAVY_MESH}: {heavy:+.1f} MB, still held after deleting them: {kept:+.1f} MB", flush=True)
        if growth > ALLOWED_GROWTH_MB:
            print(f"  FAILED: GPU memory grew by {growth:.1f} MB over the rounds (allowed {ALLOWED_GROWTH_MB:g} MB)", file=sys.stderr, flush=True)
            return 1
        if heavy <= ALLOWED_GROWTH_MB:
            print(f"  FAILED: the copies only took {heavy:.1f} MB, nothing to check", file=sys.stderr, flush=True)
            return 1
        if kept > max(ALLOWED_GROWTH_MB, 0.25 * heavy):
            print(f"  FAILED: deleted meshes still hold {kept:.1f} MB", file=sys.stderr, flush=True)
            return 1
    else:
        print("\n  GPU memory counters unavailable, memory not checked", flush=True)

    if checks.failures:
        print(f"  FAILED: {', '.join(checks.failures)}", file=sys.stderr, flush=True)
        return 1

    print(f"\n  PASSED: {args.rounds} rounds", flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
