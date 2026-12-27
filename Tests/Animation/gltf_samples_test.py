"""Checks that animated glTF files look and move as the files say.

Every glb file in ASSET_PATH/Local/models/AnimTests is loaded the way File > Open Scene does it.

  - several times of every clip are compared with static meshes, whose vertices are calculated by gltf_evaluation.py, a
    second implementation that shares no code with the loader. Every copy is compared on its own, in Realtime (WIP) and
    BPT_WITH_NEE. As a control, the same comparison with the poses of other times has to fail
  - while the clips play, frames have to change. After stopping, they have to be identical and show the pose that belongs
    to the time of each character

    python Tests/Animation/gltf_samples_test.py --bin-dir Build/SmokeTest/All/Bin/Debug --backend Vulkan
"""

import gc
import math
import sys

import numpy as np

from gltf_evaluation import GlbFile
from image_checks import MAX_FRAMES, REALTIME, ImageChecks, create_test_stage, parse_args

SAMPLE_FOLDER = "Local/models/AnimTests"
WINDOW_SIZE = (800, 700)
PIPELINES = [REALTIME, "BPT_WITH_NEE"]
TIMES = [0.0, 0.21, 0.5, 0.83] #of the clip's length
TURN = 0.9 #around y, a view from the front hides most of an animal
CELL_SIZE = 1.0
FILL = 0.85 #how much of a cell the largest pose takes
#much stricter than the image regression test. Neighbouring poses of a walk differ by less than 1%
MAX_REL_DOWN_PERCENT = 0.3


class Cell:
    """A place in the grid of copies, in front of the camera."""

    def __init__(self, column, row, columns, rows):
        self.center = np.array([(column - 0.5 * (columns - 1)) * CELL_SIZE, (rows - row - 0.5) * CELL_SIZE + 0.05, 0.0])

    def get_transform(self, bounds):
        """Translation, rotation (x, y, z, w) and scale that center the bounds in the cell."""
        low, high = bounds
        scale = FILL * CELL_SIZE / np.linalg.norm(high - low)
        rotation = [0.0, math.sin(0.5 * TURN), 0.0, math.cos(0.5 * TURN)]
        return self.center - turn(scale * 0.5 * (low + high)), rotation, scale


def turn(v):
    c, s = math.cos(TURN), math.sin(TURN)
    return np.array([c * v[0] + s * v[2], v[1], c * v[2] - s * v[0]])


def main():
    output_dir = parse_args(__doc__)

    from yapt_harness import TestHarness, HarnessError
    from yapt import bending_tube
    from yapt.scene_loader import SceneLoader
    from yapt.settings import resolve_asset_path
    from py_yapt import CharacterObject, vec3, vec4
    from pathlib import Path

    folder = Path(resolve_asset_path(SAMPLE_FOLDER))
    paths = sorted(folder.glob("*.glb"))
    if not paths:
        print(f"  FAILED: no glb files in {folder}", file=sys.stderr)
        return 1

    harness = TestHarness(output_dir, *WINDOW_SIZE)
    checks = ImageChecks(harness)
    app = harness._app
    renderer = app.get_renderer()
    scene = app.get_scene()
    files = [GlbFile(path) for path in paths]
    clips = [(file, clip, duration) for file in range(len(files)) for clip, duration in enumerate(files[file].get_clips())]
    #everything that belongs to the renderer, so that it can be let go of before the shutdown
    state = {"objects": [], "loaders": []}

    def get_bounds(file, clip, duration):
        """Around all tested poses of the clip."""
        positions = np.concatenate([primitive.positions for time in TIMES for primitive in files[file].evaluate(clip, time * duration)])
        return positions.min(axis=0), positions.max(axis=0)

    def place(obj, transform, position=(0.0, 0.0, 0.0)):
        translation, rotation, scale = transform
        obj.getTransform().setTranslation(vec3((translation + turn(scale * np.array(position))).tolist()))
        obj.getTransform().setOrientation(vec4(rotation))
        obj.getTransform().setScale(vec3(scale))

    def look_at_grid(columns, rows):
        distance = 0.5 + 0.5 * max(rows, columns * WINDOW_SIZE[1] / WINDOW_SIZE[0]) * CELL_SIZE / math.tan(0.5 * scene.get_main_camera().getFOVY())
        center = 0.5 * rows * CELL_SIZE
        scene.get_main_camera().getTransform().lookAt(vec3([0.0, center, distance]), vec3([0.0, center, 0.0]), vec3([0.0, 1.0, 0.0]))
        harness.process_events(0.1)

        height, width, _ = harness.grab_frame().shape
        pixels = 0.5 * height / (distance * math.tan(0.5 * scene.get_main_camera().getFOVY()))

        def get_tile(cell):
            x, y = 0.5 * width + cell.center[0] * pixels, 0.5 * height - (cell.center[1] - center) * pixels
            half = 0.5 * CELL_SIZE * pixels
            return max(0, int(x - half)), max(0, int(y - half)), int(x + half), int(y + half)
        return get_tile

    def destroy_objects():
        for obj in state["objects"]:
            scene.destroy_object(obj)
        state["objects"].clear()
        obj = None
        gc.collect()

    def add_static(file, clip, time, transform):
        for i, primitive in enumerate(files[file].evaluate(clip, time)):
            geometry = bending_tube.Geometry(primitive.positions, primitive.normals, None, primitive.uvs, primitive.indices, [(0, len(primitive.indices), 0)])
            obj = scene.create_render_object(f"static_{file}_{clip}_{i}")
            obj.setMesh(bending_tube.create_mesh(renderer, f"static_{file}_{clip}_{i}", geometry, False))
            if primitive.material is not None:
                obj.setMaterial(state["loaders"][file].get_materials()[primitive.material], 0)
            place(obj, transform)
            state["objects"].append(obj)

    def load():
        create_test_stage(app)
        harness.set_output(denoise=False, tonemap=True, exposure=1.0)
        harness.set_int("_DEBUG.Accumulation.MaxFrames", MAX_FRAMES)
        state["loaders"] = [SceneLoader(app.get_resources(), scene, renderer) for _ in files]
        #compiles its pipelines on first use
        harness.set_option("RenderPipeline", REALTIME)

    def play():
        get_tile = look_at_grid(len(files), 1)
        transforms, characters, tiles = [], [], {}
        for i, (path, loader) in enumerate(zip(paths, state["loaders"])):
            before = len(scene.get_all_objects_list())
            roots = loader.load_scene_gltf(path)
            characters.append([obj for obj in roots if isinstance(obj, CharacterObject)])
            if not characters[i] or not all(character.getClips() for character in characters[i]):
                raise HarnessError(f"{path.name}: no character that plays a clip")
            parts = sum(len(character.getParts()) for character in characters[i])
            checks.check(len(scene.get_all_objects_list()) == before + len(characters[i]) + parts, f"{path.name}: nothing but the characters was created", path.name)
            state["objects"] += roots
            cell = Cell(i, 0, len(files), 1)
            transforms.append(cell.get_transform(get_bounds(i, 0, files[i].get_clips()[0])))
            tiles[path.stem] = get_tile(cell)
            for character in characters[i]:
                place(character, transforms[i], [*character.getTransform().getTranslation()])

        harness.wait_for_meshlet_builds()
        harness.process_events(1.0)
        checks.frames_differ("playing")
        scene.set_animation_playing(False)
        for pipeline in PIPELINES:
            checks.capture_held("stopped", pipeline)
        times = [loaded[0].getTime() for loaded in characters]
        characters.clear()
        roots = character = None
        destroy_objects()
        for pipeline in PIPELINES:
            checks.capture_held("empty", pipeline)
            checks.compare("stopped", "empty", pipeline, expect_same=False, tiles=tiles)

        for i, time in enumerate(times):
            print(f"  {paths[i].name} was stopped at {time:.3f} s", flush=True)
            add_static(i, 0, time, transforms[i])
        for pipeline in PIPELINES:
            checks.capture_held("stopped_expected", pipeline)
            checks.compare("stopped", "stopped_expected", pipeline, tiles=tiles, max_rel_down=MAX_REL_DOWN_PERCENT)
        destroy_objects()
        scene.set_animation_playing(True)

    def compare_clips():
        get_tile = look_at_grid(len(TIMES), len(clips))
        cells = [[Cell(column, row, len(TIMES), len(clips)) for column in range(len(TIMES))] for row in range(len(clips))]
        transforms = [[cell.get_transform(get_bounds(*clips[row])) for cell in cells[row]] for row in range(len(clips))]
        assets = [loader.load_character_assets(path) for path, loader in zip(paths, state["loaders"])]
        tiles = {}
        for row, (file, clip, duration) in enumerate(clips):
            for column, time in enumerate(TIMES):
                name = list(assets[file][0].clips)[clip]
                tiles[f"{paths[file].stem} {name} {time * duration:.2f} s"] = get_tile(cells[row][column])
                for asset in assets[file]:
                    character = scene.create_character(f"{paths[file].stem}_{row}_{column}", asset)
                    place(character, transforms[row][column], asset.position)
                    character.play(asset.clips[name], startTime=time * duration, speed=0.0)
                    state["objects"].append(character)
        character = asset = None
        assets.clear()
        harness.wait_for_meshlet_builds()
        for pipeline in PIPELINES:
            checks.capture_held("characters", pipeline)
        destroy_objects()

        for name, shift, pipelines in (("other_times", 1, [REALTIME]), ("expected", 0, PIPELINES)):
            for row, (file, clip, duration) in enumerate(clips):
                for column in range(len(TIMES)):
                    add_static(file, clip, TIMES[(column + shift) % len(TIMES)] * duration, transforms[row][column])
            for pipeline in pipelines:
                checks.capture_held(name, pipeline)
                checks.compare("characters", name, pipeline, expect_same=shift == 0, tiles=tiles, max_rel_down=MAX_REL_DOWN_PERCENT)
            destroy_objects()

    def let_go():
        destroy_objects()
        state.clear()
        gc.collect()

    return checks.run([(load, 1.5), (play, 0.1), (compare_clips, 0.1), (let_go, 0.5)])


if __name__ == "__main__":
    sys.exit(main())
