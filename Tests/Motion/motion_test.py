"""Checks where the realtime pipeline thinks that surfaces were in the previous frame, with its Motion and Reprojection debug views.

Every check looks at consecutive frames. In a scene that stands still, with the Motion view:
  - still camera: every pixel is black
  - camera that turns: the colors match the motion of every pixel, calculated in numpy from the two orientations
  - camera that turns and moves: hardly any pixel is black, and all of them are in the first frame after it stopped
  - no history: all pixels are white in the first frame after the pipeline was selected again and after a resize, and black in the next one
With the Reprojection view, which finds the real positions in the previous visibility target:
  - camera that turns, moves, does both and jumps, far away and close to an object: how far the calculated positions are off, and how
    often the test that decides whether a pixel of the previous frame can be used is wrong
  - still camera: no error at all
  - nothing is compared in the first frame of the view and when objects were created or deleted, and there are no positions in the first
    frame after the pipeline was selected again
In examples/load_motion_test_scene.py, where objects turn, move with changing speed, are mirrored and stretched, and bend with pose slots:
  - still camera: only the moving objects have motion, and nothing has in the first frame after they stopped. Also 10 km from the origin
  - still and moving camera: how far the calculated positions are off, for every object
  - new objects and meshes have no previous position for one frame, also objects that replace others
  - nothing is left of motion from before the pipeline was selected again, or was not queued for a few frames
  - objects that are created and deleted don't change the motion of others
  - skinned objects over many frames: they bend, move, share a slot, switch between slots and the undeformed mesh, and hold their pose
  - frames in which only poses change, a held pose with a moving camera, and a slot that is deleted in the frame in which its object switches to another one
In a scene that changes at random for some hundred frames (random_scene.py), objects, slots and the camera, with frames without the pipeline:
  - how far the calculated positions are off and how often the test for the previous frame is wrong, in every frame that can be compared
  - every frame without a history is recognized
  - the motion only depends on the two last states: a jump to the same two states in another order gives the same image
In a grid of objects, of which other ones move in every frame: only those have motion, and it is right

    python Tests/Motion/motion_test.py --bin-dir Build/SmokeTest/All/Bin/Debug --backend Vulkan
"""

import math
import os
import sys
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "Animation"))

from image_checks import REALTIME, ImageChecks, parse_args

WINDOW_SIZE = (640, 480)
RESIZED = (720, 420)
SCENE_SEED = "1234"
#yaw and pitch per frame in degrees, not constant so that a motion of the wrong frame is noticed
TURNS = [(0.5, 0.2), (-1.5, 0.8), (3.0, -1.0), (0.0, 0.7), (-0.4, 0.0), (0.05, -0.02)]
MIN_MOVING_SHARE = 0.99
MIN_MATCHING_SHARE = 0.999
#of a color channel
COLOR_TOLERANCE = 3

#the camera in consecutive frames, relative to where it stands: yaw and pitch in degrees, position
CAMERA_PATHS = {
    "turning": [(0.5, 0.2, (0, 0, 0)), (-1.0, 1.0, (0, 0, 0)), (2.0, 0.0, (0, 0, 0)), (2.05, -0.02, (0, 0, 0))],
    "moving": [(0, 0, (0.02, -0.01, 0.03)), (0, 0, (0.3, -0.1, 0.4)), (0, 0, (1.5, 0.3, -0.5))],
    "turning and moving": [(0.5, 0.2, (0.3, -0.1, 0.4)), (-1.0, 1.0, (1.5, 0.3, -0.5)), (2.0, 0.0, (-1.0, 0.8, 1.5))],
    "jumping": [(8.0, 2.0, (-8, 5, 6)), (0, 0, (0, 0, 0)), (-10.0, -3.0, (12, 8, 5))],
}
#positions are scaled by this for the camera that is far away
FAR_PATH_SCALE = 6.0
#the near camera looks at what is behind this pixel from this distance, there most triangles are large enough to be compared
NEAR_PIXEL, NEAR_DISTANCE = (205, 290), 45.0
#in pixels. Vertices snapped to 1/256 of a pixel alone give about 0.002 on average
MAX_MEAN_ERROR = 0.01
MAX_99_PERCENT_ERROR = 0.05
#of all pixels
MAX_WRONGLY_ACCEPTED_SHARE = 0.002
MAX_WRONGLY_REJECTED_SHARE = 0.001
MIN_COMPARED_SHARE = 0.2
#realtime/reprojectionCheck.hlsl, in sRGB bytes
WRONGLY_ACCEPTED = (255, 0, 0)
WRONGLY_REJECTED = (255, 255, 0)
NO_POSITION = (0, 0, 255)
NOT_COMPARABLE = (0, 0, 124)

#the camera in consecutive frames while objects move, like CAMERA_PATHS
MOVING_SCENE_PATHS = {
    "still": [(0, 0, (0, 0, 0))] * 5,
    "turning and moving": [(0.5, 0.2, (0.03, -0.01, 0.04)), (-1.0, 0.6, (0.2, 0.1, -0.1)), (1.0, -0.3, (-0.1, 0.05, 0.2)), (1.0, -0.3, (-0.1, 0.05, 0.2))],
}
FIRST_FRAME = 20
#of the pixels of an object
MIN_COLORED_SHARE = 0.99
MIN_COMPARED_OBJECT_SHARE = 0.1
#every combination of a switch and a step of load_motion_test_scene.py
SKINNED_FRAMES = 24
#in pixels, average and 99 %. A switch moves the surface so far that the half floats of the displacement can be noticed
MAX_SWITCHING_ERRORS = (0.03, 0.1)
#of all pixels
MIN_POSED_SHARE = 0.01
FAR_ORIGIN = (10000.0, 0.0, 0.0)
#world positions have steps of 1 mm there
MAX_FAR_ERROR = 0.2
RANDOM_SEED = 1
RANDOM_FRAMES = 300
#pairs of states that are shown again in another order
RANDOM_PAIRS = 120
#frames whose images are read back together
RANDOM_BATCH = 50
#in pixels. What is further off counts as wrong
RANDOM_TOLERANCE = 0.25
#of all pixels
MAX_WRONG_RANDOM_SHARE = 0.00005
GRID_COLUMNS, GRID_ROWS, GRID_SPACING = 24, 18, 0.5
GRID_FRAMES = 8
GRID_MOVING_SHARE = 0.4
#in some frames only a few objects far from each other move. Changes with more unchanged objects between them are uploaded separately
GRID_SPARSE_SHARE = 0.02
MAX_UPLOADED_GAP = 16
MIN_SEPARATE_CHANGES = 4
#in pixels. An object with the motion of another one, or of another frame, has a larger error everywhere
GRID_TOLERANCE = 0.1
MAX_WRONG_GRID_SHARE = 0.0002


def record(harness, actions):
    """One frame per action, the first that shows it. The actions run in consecutive ticks, None changes nothing."""
    from py_yapt import ReadbackTarget
    from yapt_harness import readback_to_rgb
    remaining, readbacks, errors = list(actions), [], []

    def tick(_):
        try:
            action = remaining.pop(0)
            if action is not None:
                action()
            readbacks.append(harness.renderer.readback(ReadbackTarget.FinalColor))
        except Exception as error:
            errors.append(error)
            remaining.clear()
        if not remaining:
            harness._app.remove_tick_listener(tick)

    harness._app.add_tick_listener(tick)
    try:
        while remaining:
            harness.process_events(0.01)
        if errors:
            raise errors[0]
        frames = []
        for readback in readbacks:
            harness._wait_for_readback(readback)
            frames.append(readback_to_rgb(readback.getData()))
        return frames
    finally:
        for readback in readbacks:
            readback.release()


def share_of(frame, value):
    return float((frame == value).all(axis=2).mean())


def to_matrix(orientation):
    from yapt.random_shapes import q_rotate
    return np.array([q_rotate(orientation, axis) for axis in np.eye(3)]).T


def calculate_motion(size, fov_y, orientation, previous_orientation):
    """Of every pixel since the previous frame, for a camera that only turned."""
    width, height = size
    pixels_per_unit = 0.5 * height / math.tan(0.5 * fov_y)
    pixels = np.stack(np.meshgrid(np.arange(width) + 0.5, np.arange(height) + 0.5), axis=-1)
    centered = (pixels - [0.5 * width, 0.5 * height]) / pixels_per_unit
    directions = np.stack([centered[..., 0], -centered[..., 1], -np.ones((height, width))], axis=-1)
    directions = directions @ (to_matrix(previous_orientation).T @ to_matrix(orientation)).T
    previous = directions[..., :2] / -directions[..., 2:]
    return pixels - (previous * [1.0, -1.0] * pixels_per_unit + [0.5 * width, 0.5 * height])


def motion_to_color(motion):
    """motionToColor in visibilityDebugResolve.frag, as the sRGB bytes of the image."""
    length = np.linalg.norm(motion, axis=-1)
    hue = np.arctan2(motion[..., 1], motion[..., 0]) / (2.0 * math.pi) + 0.5
    brightness = 0.15 + 0.85 * np.clip(np.log10(np.maximum(length, 1e-9)) * 0.25 + 0.5, 0.0, 1.0)
    rgb = np.clip(np.abs((hue[..., None] + np.array([0.0, 2.0, 1.0]) / 3.0) % 1.0 * 6.0 - 3.0) - 1.0, 0.0, 1.0) * brightness[..., None]
    rgb[length == 0.0] = 0.0
    return np.where(rgb <= 0.0031308, rgb * 12.92, 1.055 * rgb ** (1.0 / 2.4) - 0.055) * 255.0


def get_errors(pixels):
    """In pixels, of all pixels of the Reprojection view that were compared: the gray ones."""
    encoded = pixels[(pixels == pixels[..., :1]).all(axis=-1)][:, 0] / 255.0
    return np.where(encoded <= 0.04045, encoded / 12.92, ((encoded + 0.055) / 1.055) ** 2.4)


def get_worst_errors(pixels_of_frames):
    """Average, limit of 99 %, and the smallest share of compared pixels. None without any compared pixel in a frame."""
    errors = [get_errors(pixels) for pixels in pixels_of_frames]
    compared = min(e.size / max(pixels.size // 3, 1) for e, pixels in zip(errors, pixels_of_frames))
    if compared == 0.0:
        return None
    return max(float(e.mean()) for e in errors), max(float(np.percentile(e, 99)) for e in errors), compared


def main():
    output_dir = parse_args(__doc__)
    os.environ["YAPT_SCENE_SEED"] = SCENE_SEED

    from yapt_harness import SCRIPTS_DIR, TestHarness
    from yapt.random_shapes import q_axis_angle, q_mul
    from py_yapt import vec3, vec4

    harness = TestHarness(output_dir, *WINDOW_SIZE)
    checks = ImageChecks(harness)
    camera = harness._app.get_scene().get_main_camera()
    start = {}

    def load():
        harness.load_scene(SCRIPTS_DIR / "examples" / "load_random_shapes_scene.py")
        harness.set_option("RenderPipeline", REALTIME)
        harness.set_option("Realtime.DebugView", "Motion")
        translation, orientation = camera.getTransform().getTranslation(), camera.getTransform().getOrientation()
        start["translation"] = np.array([translation.x, translation.y, translation.z])
        start["orientation"] = (orientation.x, orientation.y, orientation.z, orientation.w)

    def turn(yaw, pitch):
        return q_mul(q_axis_angle([0, 1, 0], yaw), q_mul(start["orientation"], q_axis_angle([1, 0, 0], pitch)))

    def get_orientations():
        """The one at the start and after each of the turns."""
        orientations, yaw, pitch = [start["orientation"]], 0.0, 0.0
        for yaw_step, pitch_step in TURNS:
            yaw, pitch = yaw + yaw_step, pitch + pitch_step
            orientations.append(turn(yaw, pitch))
        return orientations

    def get_near_offset():
        """From the start to where the camera is close to the ground behind NEAR_PIXEL."""
        width, height = WINDOW_SIZE
        pixels_per_unit = 0.5 * height / math.tan(0.5 * camera.getFOVY())
        camera_to_world = to_matrix(start["orientation"])
        ray = camera_to_world @ [(NEAR_PIXEL[0] - 0.5 * width) / pixels_per_unit, (0.5 * height - NEAR_PIXEL[1]) / pixels_per_unit, -1.0]
        return -ray * start["translation"][1] / ray[1] + camera_to_world @ [0.0, 0.0, NEAR_DISTANCE]

    def place_camera(orientation, offset=(0.0, 0.0, 0.0)):
        def action():
            camera.getTransform().setOrientation(vec4(orientation))
            camera.getTransform().setTranslation(vec3((start["translation"] + offset).tolist()))
        return action

    def check_all(frames, value, text, failure):
        share = min(share_of(frame, value) for frame in frames)
        checks.check(share == 1.0, f"{text}: {len(frames)} frames, at least {100 * share:.2f} % {'white' if value else 'black'}", failure)

    def check_still():
        frames = record(harness, [None] * 5)
        checks.save("still", REALTIME, frames[-1])
        check_all(frames, 0, "still camera", "still camera")

    def check_turning():
        orientations = get_orientations()
        frames = record(harness, [place_camera(orientation) for orientation in orientations[1:]])
        checks.save("turning", REALTIME, frames[2])
        height, width = frames[0].shape[:2]
        shares = []
        for frame, previous, current in zip(frames, orientations, orientations[1:]):
            expected = motion_to_color(calculate_motion((width, height), camera.getFOVY(), current, previous))
            shares.append(float((np.abs(frame - expected).max(axis=2) <= COLOR_TOLERANCE).mean()))
        checks.check(min(shares) >= MIN_MATCHING_SHARE, f"turning camera: {', '.join(f'{100 * share:.2f}' for share in shares)} % have the expected color", "turning camera")
        record(harness, [place_camera(start["orientation"])])

    def check_turning_and_moving():
        orientations = get_orientations()[1:]
        moves = [place_camera(orientation, [3.0 * i, -1.0 * i, 4.0 * i * i]) for i, orientation in enumerate(orientations, 1)]
        frames = record(harness, moves + [None] * 3)
        moving, stopped = frames[:len(moves)], frames[len(moves):]
        checks.save("moving", REALTIME, moving[-2])
        shares = [1.0 - share_of(frame, 0) for frame in moving]
        checks.check(min(shares) > MIN_MOVING_SHARE, f"turning and moving camera: {', '.join(f'{100 * share:.2f}' for share in shares)} % not black", "turning and moving camera")
        check_all(stopped, 0, "camera stopped", "camera stopped")

    def check_selected_again():
        def select(pipeline):
            return lambda: harness.set_option("RenderPipeline", pipeline)
        frames = record(harness, [select("BPT_WITH_NEE"), None, select(REALTIME), None, None])
        check_all(frames[2:3], 255, "pipeline selected again, first frame", "pipeline selected again")
        check_all(frames[3:], 0, "pipeline selected again, frames after it", "frames after the pipeline was selected again")

    def select_motion_view():
        harness.set_option("Realtime.DebugView", "Motion")
        record(harness, [place_camera(start["orientation"])])

    def check_resize():
        #the new size arrives a few frames later, maybe in more than one step
        frames = record(harness, [None, lambda: harness.resize(*RESIZED)] + [None] * 28)
        resized = [i for i in range(1, len(frames)) if frames[i].shape != frames[i - 1].shape]
        checks.check(len(resized) > 0, f"resize: from {frames[0].shape[1::-1]} to {frames[-1].shape[1::-1]} in {len(resized)} steps", "resize")
        if resized:
            check_all([frames[i] for i in resized], 255, "resize, frames with a new size", "frames with a new size")
            check_all([frame for i, frame in enumerate(frames) if i not in resized], 0, "resize, the other frames", "frames around a resize")

    def check_no_comparison():
        record(harness, [place_camera(start["orientation"])])
        frames = record(harness, [lambda: harness.set_option("Realtime.DebugView", "Reprojection"), None, None])
        check_color(frames[0], NOT_COMPARABLE, "first frame of the view", "first frame of the Reprojection view")
        check_compared(frames[1:], "frames after it")

        def select(pipeline):
            return lambda: harness.set_option("RenderPipeline", pipeline)
        frames = record(harness, [select("BPT_WITH_NEE"), None, select(REALTIME), None])
        check_color(frames[2], NO_POSITION, "pipeline selected again", "Reprojection view after the pipeline was selected again")
        check_compared(frames[3:], "frame after it")

        scene, extra = harness._app.get_scene(), []
        mesh = harness._app.get_resources().load_meshes_from_path("models/plane.glb")[0][0][0]
        material = harness.renderer.createMaterial("reprojection_test_material")
        harness.process_events(1.0)

        def create():
            extra.append(scene.create_render_object("reprojection_test_object"))
            extra[0].setMesh(mesh)
            extra[0].setMaterial(material, 0)
            extra[0].getTransform().setTranslation(vec3([0.0, -1000.0, 0.0]))
        frames = record(harness, [None, create, None, lambda: scene.destroy_object(extra.pop()), None])
        check_color(frames[1], NOT_COMPARABLE, "object created", "Reprojection view after an object was created")
        check_color(frames[3], NOT_COMPARABLE, "object deleted", "Reprojection view after an object was deleted")
        check_compared([frames[0], frames[2], frames[4]], "frames around it")

    def check_color(frame, color, text, failure):
        share = share_of(frame, color)
        checks.check(share == 1.0, f"{text}: {100 * share:.2f} % not compared", failure)

    def check_compared(frames, text):
        """Without motion the calculated position is exact."""
        shares = [float((frame == 0).all(axis=2).mean()) for frame in frames]
        others = max(int(((frame != 0).any(axis=2) & (frame != NOT_COMPARABLE).any(axis=2)).sum()) for frame in frames)
        checks.check(min(shares) >= MIN_COMPARED_SHARE and others == 0, f"{text}: at least {100 * min(shares):.1f} % exact, {others} pixels wrong", text)

    def check_reprojection():
        for stand, offset, scale in [("far", np.zeros(3), FAR_PATH_SCALE), ("near", get_near_offset(), 1.0)]:
            for path, steps in CAMERA_PATHS.items():
                record(harness, [place_camera(start["orientation"], offset)])
                frames = record(harness, [place_camera(turn(yaw, pitch), offset + scale * np.array(position)) for yaw, pitch, position in steps])
                checks.save(f"reprojection_{stand}_{path.replace(' ', '_')}", REALTIME, frames[1])
                errors = get_worst_errors(frames)
                if errors is None:
                    checks.check(False, f"{stand} camera, {path}: a frame without any compared pixel", f"reprojection with a {stand} camera, {path}")
                    continue
                mean, nearly_all, compared = errors
                accepted = max(share_of(frame, WRONGLY_ACCEPTED) for frame in frames)
                rejected = max(share_of(frame, WRONGLY_REJECTED) for frame in frames)
                checks.check(mean < MAX_MEAN_ERROR and nearly_all < MAX_99_PERCENT_ERROR and accepted < MAX_WRONGLY_ACCEPTED_SHARE and
                             rejected < MAX_WRONGLY_REJECTED_SHARE and compared > MIN_COMPARED_SHARE,
                             f"{stand} camera, {path}: {mean:.4f} pixels off on average, 99 % below {nearly_all:.4f}, {100 * accepted:.3f} % wrongly accepted, "
                             f"{100 * rejected:.3f} % wrongly rejected, {100 * compared:.1f} % compared", f"reprojection with a {stand} camera, {path}")

    moving = {}

    def clear_scene():
        for obj in harness._app.get_scene().get_all_objects_list():
            harness._app.get_scene().destroy_object(obj)

    def create_hidden_object(name):
        obj = harness._app.get_scene().create_render_object(name)
        obj.setMesh(moving["ball"])
        obj.setMaterial(moving["material"], 0)
        obj.getTransform().setTranslation(vec3([0.0, -1000.0, 0.0]))
        return obj

    def load_moving_objects():
        clear_scene()
        moving["ball"] = harness._app.get_resources().load_meshes_from_path("models/Sphere.glb")[0][0][0]
        moving["material"] = harness.renderer.createMaterial("motion_test_material")
        #when this is deleted, the data indices of others change
        moving["first"] = create_hidden_object("motion_test_first")
        harness.resize(*WINDOW_SIZE)
        moving["scene"] = harness.load_scene(SCRIPTS_DIR / "examples" / "load_motion_test_scene.py")["motion_scene"]
        harness._app.remove_tick_listener(moving["scene"].tick)
        translation, orientation = camera.getTransform().getTranslation(), camera.getTransform().getOrientation()
        start["translation"] = np.array([translation.x, translation.y, translation.z])
        start["orientation"] = (orientation.x, orientation.y, orientation.z, orientation.w)

    def show(view):
        """The next frame has a history again."""
        harness.set_option("Realtime.DebugView", view)
        record(harness, [None] * 2)

    def place(frame, step=(0, 0, (0, 0, 0)), hidden=()):
        yaw, pitch, position = step

        def action():
            moving["scene"].place(frame, hidden)
            place_camera(turn(yaw, pitch), moving["scene"].origin + position)()
        return action

    def get_masks(placements, names=None):
        """Of every frame: name of a moving object -> its pixels, the ones that change in the Instances view when it is hidden."""
        show("Instances")
        names = list(names or moving["scene"].moving)
        frames = record(harness, [place(frame, step, hidden) for frame, step in placements for hidden in [()] + [(name,) for name in names]])
        frames = [frames[i:i + len(names) + 1] for i in range(0, len(frames), len(names) + 1)]
        return [{name: (image != all_objects).any(axis=2) for name, image in zip(names, others)} for all_objects, *others in frames]

    def get_background(masks):
        return ~np.any(list(masks.values()), axis=0)

    def check_moving_objects(text="moving objects"):
        placements = [(FIRST_FRAME + i, (0, 0, (0, 0, 0))) for i in range(6)]
        masks = get_masks(placements)
        show("Motion")
        record(harness, [place(FIRST_FRAME - 1)])
        frames = record(harness, [place(*placement) for placement in placements] + [None] * 2)
        moved, stopped = frames[:len(placements)], frames[len(placements):]
        checks.save(text.replace(" ", "_").replace(",", ""), REALTIME, moved[2])
        colored = [(frame != 0).any(axis=2) for frame in moved]
        outside = max(int((pixels & get_background(mask)).sum()) for pixels, mask in zip(colored, masks))
        shares, held = {}, 0
        for (frame, _), pixels, mask in zip(placements, colored, masks):
            for name in mask:
                if moving["scene"].is_moving(name, frame):
                    shares[name] = min(shares.get(name, 1.0), float(pixels[mask[name]].mean()))
                else:
                    held += int(pixels[mask[name]].sum())
        checks.check(outside == 0 and held == 0 and len(shares) == len(masks[0]) and min(shares.values()) >= MIN_COLORED_SHARE,
                     f"{text}: {outside} pixels with motion around them, {held} on objects that hold still, "
                     f"and {', '.join(f'{100 * share:.2f} % of the {name}' for name, share in shares.items())}", text)
        check_all(stopped, 0, f"{text} stopped", f"{text} stopped")

    def check_moving_reprojection():
        for path, steps in MOVING_SCENE_PATHS.items():
            placements = [(FIRST_FRAME + i, step) for i, step in enumerate(steps)]
            masks = get_masks(placements)
            show("Reprojection")
            record(harness, [place(FIRST_FRAME - 1)])
            frames = record(harness, [place(*placement) for placement in placements])
            checks.save(f"moving_objects_{path.replace(' ', '_')}", REALTIME, frames[1])
            for name in [*masks[0], "background"]:
                pixels = [frame[get_background(mask) if name == "background" else mask[name]] for frame, mask in zip(frames, masks)]
                check_object_errors(get_worst_errors(pixels), get_limits(name), f"{name}, camera {path}", f"reprojection of the {name} with the camera {path}")
            check_history(frames, f"camera {path}", f"history of moving objects, camera {path}")

    def get_limits(name):
        return MAX_SWITCHING_ERRORS if name == "switching" else (MAX_MEAN_ERROR, MAX_99_PERCENT_ERROR)

    def check_object_errors(errors, limits, text, failure):
        mean, nearly_all, compared = errors or (math.inf, math.inf, 0.0)
        checks.check(mean < limits[0] and nearly_all < limits[1] and compared > MIN_COMPARED_OBJECT_SHARE,
                     f"{text}: {mean:.4f} pixels off on average, 99 % below {nearly_all:.4f}, {100 * compared:.1f} % compared", failure)

    def check_history(frames, text, failure):
        accepted = max(share_of(frame, WRONGLY_ACCEPTED) for frame in frames)
        rejected = max(share_of(frame, WRONGLY_REJECTED) for frame in frames)
        checks.check(accepted < MAX_WRONGLY_ACCEPTED_SHARE and rejected < MAX_WRONGLY_REJECTED_SHARE,
                     f"{text}: {100 * accepted:.3f} % wrongly accepted, {100 * rejected:.3f} % wrongly rejected", failure)

    def check_skinned_surfaces():
        def get_step(i):
            return 0.8 * math.sin(0.9 * i), 0.4 * math.cos(0.7 * i), (0.1 * math.sin(i), 0.05 * math.cos(1.3 * i), 0.1 * math.cos(i))
        placements = [(FIRST_FRAME + i, get_step(i)) for i in range(SKINNED_FRAMES)]
        names = list(moving["scene"].shown_slots)
        masks = get_masks(placements, names)
        show("Reprojection")
        record(harness, [place(FIRST_FRAME - 1)])
        frames = record(harness, [place(*placement) for placement in placements])
        checks.save("skinned", REALTIME, frames[1])
        for name in names:
            check_object_errors(get_worst_errors([frame[mask[name]] for frame, mask in zip(frames, masks)]), get_limits(name),
                                f"{name}, {len(frames)} frames", f"reprojection of the {name} over many frames")
        check_history(frames, f"skinned objects, {len(frames)} frames", "history of skinned objects")

        held = [(FIRST_FRAME, get_step(i)) for i in range(5)]
        masks = get_masks(held, names)
        show("Reprojection")
        record(harness, [place(FIRST_FRAME)] * 2)
        frames = record(harness, [place(*placement) for placement in held])
        for name in names:
            check_object_errors(get_worst_errors([frame[mask[name]] for frame, mask in zip(frames, masks)]), (MAX_MEAN_ERROR, MAX_99_PERCENT_ERROR),
                                f"{name}, pose held while the camera moves", f"reprojection of the {name} with a held pose")

    def check_only_poses():
        """No object has a record in these frames."""
        def pose(frame):
            return lambda: moving["scene"].set_poses(frame)
        images = {}
        for view in ("Motion", "Reprojection"):
            show(view)
            record(harness, [place(FIRST_FRAME)] * 2)
            images[view] = record(harness, [pose(FIRST_FRAME + i) for i in range(1, 5)] + [None])
        colored = [(frame != 0).any(axis=2) for frame in images["Motion"]]
        share = min(float(pixels.mean()) for pixels in colored[:-1])
        checks.check(share > MIN_POSED_SHARE and not colored[-1].any(),
                     f"only poses change: at least {100 * share:.2f} % with motion, {100 * colored[-1].mean():.2f} % in the first frame after it", "motion of poses alone")
        posed = list(zip(images["Reprojection"], colored))[:-1]
        check_object_errors(get_worst_errors([frame[pixels] for frame, pixels in posed]), (MAX_MEAN_ERROR, MAX_99_PERCENT_ERROR),
                            "only poses change, what has motion", "reprojection of poses alone")
        wrong = max(int((get_errors(frame[~pixels]) > 0.0).sum()) for frame, pixels in posed)
        checks.check(wrong == 0, f"only poses change: {wrong} other pixels are off", "reprojection of the others while only poses change")

    def check_deleted_slot():
        """The motion of a switch needs the old slot, also when nobody refers to it anymore and a new slot could take its place."""
        from yapt import bending_tube
        scene, obj, created = moving["scene"], moving["scene"].objects["stepping"], {}

        def create_slot(angle):
            matrices = bending_tube.bend(angle)
            slot = harness.renderer.createPoseSlot(scene.slots["slow"].getMeshes(), bending_tube.JOINT_COUNT)
            slot.setPose(matrices, *bending_tube.get_posed_bounds(scene.geometries, matrices))
            return slot

        def show_old():
            created["old"] = create_slot(1.0)
            obj.setPoseSlot(created["old"])

        def switch(delete):
            def action():
                created["new"] = create_slot(-1.2)
                obj.setPoseSlot(scene.slots["slow"])
                if delete:
                    created.pop("old")
            return action

        show("Motion")
        record(harness, [place(FIRST_FRAME)] * 2)
        images = []
        for delete in (False, True):
            images.append(record(harness, [show_old, None, None, switch(delete), None]))
            created.clear()
            record(harness, [None] * 2)
        kept, deleted = images
        moved = 1.0 - share_of(kept[3], 0)
        wrong = max(int((a != b).any(axis=2).sum()) for a, b in zip(kept, deleted))
        checks.check(moved > 0.002 and wrong == 0, f"slot deleted while its object switches: {100 * moved:.2f} % with motion, {wrong} wrong pixels", "motion of a switch from a deleted slot")

    def check_new_surfaces():
        """New ones are white for one frame, everything else is black."""
        from yapt import bending_tube
        extra = []

        def create(x=0.0):
            extra.append(create_hidden_object("motion_test_new"))
            extra[0].getTransform().setTranslation(vec3([x, 2.5, 0.0]))

        def replace():
            """The new object has the mesh of the old one."""
            harness._app.get_scene().destroy_object(extra.pop())
            create(1.0)

        def replace_and_create_mesh():
            moving["new_mesh"] = bending_tube.create_mesh(harness.renderer, "motion_test_new_mesh", bending_tube.create_ball(), False)
            harness._app.get_scene().destroy_object(extra.pop())
            create(-1.0)

        def set_ball():
            moving["scene"].objects["cube"].setMesh(moving["ball"])

        show("Motion")
        record(harness, [place(FIRST_FRAME)] + [None] * 2)
        frames = record(harness, [create, None, set_ball, None, replace, None, replace_and_create_mesh, None])
        checks.save("new_mesh", REALTIME, frames[2])
        for frame, text in zip(frames[::2], ["new object", "another mesh", "object replaced", "object replaced while a mesh was created"]):
            white, black = share_of(frame, 255), share_of(frame, 0)
            checks.check(white > 0.005 and white + black == 1.0, f"{text}: {100 * white:.2f} % white, {100 * black:.2f} % black", text)
        check_all(frames[1::2], 0, "frames after a new object and mesh", "frames after a new object and mesh")
        harness._app.get_scene().destroy_object(extra.pop())
        moving["scene"].objects["cube"].setMesh(moving["cube_mesh"])
        record(harness, [None] * 2)

    def remember_cube_mesh():
        moving["cube_mesh"] = moving["scene"].objects["cube"].getMesh()

    def check_moved_without_history():
        """Objects that moved while another pipeline ran have to be compared with the first frame after that, not with one before it."""
        selector = harness._app.get_pipeline_selector()
        realtime, other = selector.get_pipeline(), harness.renderer.createRenderPipeline("BPT_WITH_NEE")

        def use(pipeline, action):
            def run():
                selector._pipeline = pipeline
                action()
            return run

        def select(name, action):
            def run():
                harness.set_option("RenderPipeline", name)
                action()
            return run

        show("Motion")
        #the switching tube shows the undeformed mesh in frame 31, and the same slot in 29 and 30
        record(harness, [place(28), place(29)])
        expected = record(harness, [place(30), place(31)])
        for text, leave, come_back in [("not queued for some frames", use(other, place(5)), use(realtime, place(29))),
                                       ("selected again", select("BPT_WITH_NEE", place(5)), select(REALTIME, place(29)))]:
            frames = record(harness, [leave, place(8), come_back, None, place(30), place(31)])
            check_all(frames[2:3], 255, f"objects moved, {text}: first frame", f"first frame, objects moved, {text}")
            check_all(frames[3:4], 0, f"objects moved, {text}: second frame", f"second frame, objects moved, {text}")
            same = all(np.array_equal(a, b) for a, b in zip(frames[4:], expected))
            checks.check(same, f"objects moved, {text}: the motion after that is the same as before", f"motion, objects moved, {text}")

    def check_changing_layout():
        show("Motion")
        frame_numbers = range(FIRST_FRAME, FIRST_FRAME + 8)
        record(harness, [place(FIRST_FRAME - 1)])
        expected = record(harness, [place(frame) for frame in frame_numbers])
        extra = []

        def create():
            extra.append(create_hidden_object("motion_test_extra"))

        def delete_first():
            harness._app.get_scene().destroy_object(moving.pop("first"))

        def delete_extra():
            harness._app.get_scene().destroy_object(extra.pop())

        changes = {1: create, 3: delete_first, 5: delete_extra}

        def place_and_change(i, frame):
            def action():
                place(frame)()
                changes.get(i, lambda: None)()
            return action
        record(harness, [place(FIRST_FRAME - 1)])
        frames = record(harness, [place_and_change(i, frame) for i, frame in enumerate(frame_numbers)])
        wrong = [int((a != b).any(axis=2).sum()) for a, b in zip(frames, expected)]
        checks.check(max(wrong) == 0, f"objects created and deleted while others move: {max(wrong)} wrong pixels", "motion while objects are created and deleted")

    def check_far_from_origin():
        moving["scene"].origin = np.array(FAR_ORIGIN)
        record(harness, [place(FIRST_FRAME)] * 3)
        check_moving_objects("moving objects, 10 km from the origin")
        show("Reprojection")
        record(harness, [place(FIRST_FRAME - 1)])
        frames = record(harness, [place(FIRST_FRAME + i) for i in range(5)])
        mean, nearly_all, compared = get_worst_errors(frames)
        checks.check(nearly_all < MAX_FAR_ERROR, f"10 km from the origin: {mean:.4f} pixels off on average, 99 % below {nearly_all:.4f}, {100 * compared:.1f} % compared",
                     "reprojection 10 km from the origin")

    def load_random_scene():
        from random_scene import RandomScene
        scene, app_scene = moving["scene"], harness._app.get_scene()
        scene.origin = np.zeros(3)
        scene.place(FIRST_FRAME)
        meshes = {name: scene.objects[name].getMesh() for name in ("cube", "head", "ball", "tube")}
        for name in scene.moving:
            app_scene.destroy_object(scene.objects.pop(name))
        moving["random"] = RandomScene(app_scene, harness.renderer, meshes, scene.geometries, moving["material"])

    def check_random_changes():
        from random_scene import RandomStates
        generated = RandomStates(RANDOM_SEED, RANDOM_FRAMES)
        states = generated.states
        selector = harness._app.get_pipeline_selector()
        realtime, other = selector.get_pipeline(), harness.renderer.createRenderPipeline("BPT_WITH_NEE")

        def change_to(state, is_queued=True):
            def action():
                selector._pipeline = realtime if is_queued else other
                moving["random"].show(state)
                yaw, pitch, offset = state.camera
                place_camera(turn(yaw, pitch), np.array(offset))()
            return action

        def play(view):
            show(view)
            record(harness, [change_to(states[0]), None])
            frames = [None]
            for first in range(1, len(states), RANDOM_BATCH):
                frames += record(harness, [change_to(state, state.is_queued) for state in states[first:first + RANDOM_BATCH]])
            record(harness, [change_to(states[-1])])
            return frames

        print(f"         {len(states) - 1} random frames: {', '.join(f'{count} {name}' for name, count in generated.changes.items())}", flush=True)
        first_frames = [i for i in range(1, len(states)) if states[i].is_queued and not states[i - 1].is_queued]
        with_history = [i for i in range(1, len(states)) if states[i].is_queued and states[i - 1].is_queued]
        judged = [i for i in with_history if not states[i].layout_changed]
        changed = [i for i in with_history if states[i].layout_changed]

        frames = play("Reprojection")
        shares = np.array([(share_of(frames[i], WRONGLY_ACCEPTED), share_of(frames[i], WRONGLY_REJECTED), float((get_errors(frames[i]) > RANDOM_TOLERANCE).sum()) / (frames[i].size // 3),
                            float(get_errors(frames[i]).size) / (frames[i].size // 3)) for i in judged])
        accepted, rejected, wrong = shares[:, :3].max(axis=0)
        worst = judged[int(shares[:, 0].argmax())]
        checks.save("random_worst", REALTIME, frames[worst])
        checks.check(accepted < MAX_WRONGLY_ACCEPTED_SHARE and rejected < MAX_WRONGLY_REJECTED_SHARE,
                     f"random changes, {len(judged)} frames compared: at most {100 * accepted:.3f} % wrongly accepted (frame {worst}, on average {100 * shares[:, 0].mean():.3f} %), "
                     f"{100 * rejected:.3f} % wrongly rejected", "history with random changes")
        checks.check(wrong < MAX_WRONG_RANDOM_SHARE and shares[:, 3].min() > MIN_COMPARED_SHARE,
                     f"random changes: at most {100 * wrong:.4f} % of the pixels are more than {RANDOM_TOLERANCE} pixels off, at least {100 * shares[:, 3].min():.1f} % compared", "reprojection with random changes")
        not_compared = min(share_of(frames[i], NOT_COMPARABLE) + share_of(frames[i], NO_POSITION) for i in changed)
        checks.check(not_compared == 1.0, f"random changes, {len(changed)} frames with other objects or meshes: at least {100 * not_compared:.2f} % not compared", "frames with other objects")

        frames = play("Motion")
        checks.save("random_motion", REALTIME, frames[worst])
        check_all([frames[i] for i in first_frames], 255, "random changes, first frame after others without the pipeline", "first frames with random changes")

        rng = np.random.default_rng(RANDOM_SEED)
        pairs = rng.permutation(changed + rng.permutation(judged).tolist()[:max(RANDOM_PAIRS - len(changed), 0)]).tolist()
        again = []
        for first in range(0, len(pairs), RANDOM_BATCH // 3):
            again += record(harness, [action for i in pairs[first:first + RANDOM_BATCH // 3] for action in (change_to(states[i - 1]), None, change_to(states[i]))])[2::3]
        different = np.array([int((image != frames[i]).any(axis=2).sum()) for i, image in zip(pairs, again)])
        checks.check(different.max() == 0, f"random changes, {len(pairs)} pairs of states in another order: {int((different > 0).sum())} images differ, by at most {different.max()} pixels",
                     "motion in another order")
        moving["random"].clear()

    def load_grid():
        from yapt import bending_tube
        cube, tube = moving["cube_mesh"], bending_tube.create_mesh(harness.renderer, "motion_test_tube", bending_tube.create_tube(), False)
        moving.pop("scene")
        clear_scene()
        moving["grid"] = []
        for i in range(GRID_COLUMNS * GRID_ROWS):
            obj = harness._app.get_scene().create_render_object(f"motion_test_grid_{i}")
            #the tube has two submeshes
            obj.setMesh(cube if i % 3 else tube)
            for submesh in range(obj.getMesh().getSubmeshCount()):
                obj.setMaterial(moving["material"], submesh)
            obj.getTransform().setScale(vec3(0.17 if i % 3 else 0.12))
            moving["grid"].append(obj)
        start["translation"], start["orientation"] = np.array([0.0, 0.0, 10.0]), (0.0, 0.0, 0.0, 1.0)

    def check_grid():
        positions = np.array([[(i % GRID_COLUMNS - 0.5 * (GRID_COLUMNS - 1)) * GRID_SPACING, (i // GRID_COLUMNS - 0.5 * (GRID_ROWS - 1)) * GRID_SPACING, 0.0]
                              for i in range(GRID_COLUMNS * GRID_ROWS)])

        def move(offsets):
            def action():
                for obj, position in zip(moving["grid"], positions + offsets):
                    obj.getTransform().setTranslation(vec3(position.tolist()))
            return action

        #many objects, a few that are far apart, a few neighbours, or nothing
        rng = np.random.default_rng(1)
        offsets, moved = [np.zeros_like(positions)], []
        for i in range(GRID_FRAMES):
            share = GRID_MOVING_SHARE if i % 3 == 1 else GRID_SPARSE_SHARE
            moves = rng.random(len(positions)) < share if i % 3 else (np.arange(len(positions)) // 5 == 3 * i + 7) & (i != 3)
            moved.append(moves)
            offsets.append(np.where(moves[:, None], rng.uniform(-0.06, 0.06, positions.shape), offsets[-1]))

        sparse = moved[2::3]
        separate = min(int((np.diff(np.flatnonzero(moves)) > MAX_UPLOADED_GAP).sum()) + 1 for moves in sparse)
        checks.check(separate >= MIN_SEPARATE_CHANGES, f"grid: at least {separate} separate groups of objects move in {len(sparse)} of the frames", "separate changes in a grid")
        record(harness, [place_camera(start["orientation"]), move(offsets[0])])
        for view in ("Motion", "Reprojection"):
            show(view)
            record(harness, [move(offsets[0]), None])
            frames = record(harness, [move(offset) for offset in offsets[1:]])
            checks.save(f"grid_{view.lower()}", REALTIME, frames[1])
            if view == "Motion":
                black = share_of(frames[3], 0)
                colored = [1.0 - share_of(frame, 0) for frame in frames]
                checks.check(black == 1.0 and min(colored[1::3]) > 0.02 and min(colored[2::3]) > 0.0, f"grid, {', '.join(str(int(m.sum())) for m in moved)} objects moved: "
                             f"{', '.join(f'{100 * share:.2f}' for share in colored)} % with motion", "motion in a grid")
            else:
                mean, nearly_all, compared = get_worst_errors(frames)
                wrong = max(float((get_errors(frame) > GRID_TOLERANCE).sum()) / (frame.size // 3) + share_of(frame, WRONGLY_REJECTED) for frame in frames)
                checks.check(wrong < MAX_WRONG_GRID_SHARE and compared > MIN_COMPARED_SHARE,
                             f"grid: {mean:.4f} pixels off on average, 99 % below {nearly_all:.4f}, {100 * wrong:.4f} % wrong, {100 * compared:.1f} % compared", "reprojection in a grid")

    return checks.run([(load, 1.0), (check_still, 0.1), (check_turning, 0.1), (check_turning_and_moving, 0.1), (check_selected_again, 0.1),
                       (check_no_comparison, 0.1), (check_reprojection, 0.1), (select_motion_view, 0.1), (check_resize, 0.1),
                       (load_moving_objects, 1.0), (remember_cube_mesh, 0.0), (check_moving_objects, 0.1), (check_moving_reprojection, 0.1), (check_skinned_surfaces, 0.1), (check_only_poses, 0.1), (check_deleted_slot, 0.1),
                       (check_new_surfaces, 0.1),
                       (check_moved_without_history, 0.1), (check_changing_layout, 0.1), (check_far_from_origin, 0.1),
                       (load_random_scene, 1.0), (check_random_changes, 0.1),
                       (load_grid, 1.0), (check_grid, 0.1), (moving.clear, 0.0)])


if __name__ == "__main__":
    sys.exit(main())
