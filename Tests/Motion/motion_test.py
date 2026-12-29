"""Checks where the realtime pipeline thinks that surfaces were in the previous frame, with its Motion and Reprojection debug views.

Every check looks at consecutive frames. With the Motion view:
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


def get_errors(frame):
    """In pixels, of all pixels of the Reprojection view that were compared: the gray ones."""
    encoded = frame[(frame == frame[..., :1]).all(axis=2)][:, 0] / 255.0
    return np.where(encoded <= 0.04045, encoded / 12.92, ((encoded + 0.055) / 1.055) ** 2.4)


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
                errors = [get_errors(frame) for frame in frames]
                compared = min(e.size / (frame.size // 3) for e, frame in zip(errors, frames))
                if compared == 0.0:
                    checks.check(False, f"{stand} camera, {path}: a frame without any compared pixel", f"reprojection with a {stand} camera, {path}")
                    continue
                #the worst frame counts
                mean = max(float(e.mean()) for e in errors)
                nearly_all = max(float(np.percentile(e, 99)) for e in errors)
                accepted = max(share_of(frame, WRONGLY_ACCEPTED) for frame in frames)
                rejected = max(share_of(frame, WRONGLY_REJECTED) for frame in frames)
                checks.check(mean < MAX_MEAN_ERROR and nearly_all < MAX_99_PERCENT_ERROR and accepted < MAX_WRONGLY_ACCEPTED_SHARE and
                             rejected < MAX_WRONGLY_REJECTED_SHARE and compared > MIN_COMPARED_SHARE,
                             f"{stand} camera, {path}: {mean:.4f} pixels off on average, 99 % below {nearly_all:.4f}, {100 * accepted:.3f} % wrongly accepted, "
                             f"{100 * rejected:.3f} % wrongly rejected, {100 * compared:.1f} % compared", f"reprojection with a {stand} camera, {path}")

    return checks.run([(load, 1.0), (check_still, 0.1), (check_turning, 0.1), (check_turning_and_moving, 0.1), (check_selected_again, 0.1),
                       (check_no_comparison, 0.1), (check_reprojection, 0.1), (select_motion_view, 0.1), (check_resize, 0.1)])


if __name__ == "__main__":
    sys.exit(main())
