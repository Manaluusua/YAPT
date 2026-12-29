"""Checks where the realtime pipeline thinks that surfaces were in the previous frame, with its Motion debug view.

Every check looks at consecutive frames.
  - still camera: every pixel is black
  - camera that turns: the colors match the motion of every pixel, calculated in numpy from the two orientations
  - camera that turns and moves: hardly any pixel is black, and all of them are in the first frame after it stopped
  - no history: all pixels are white in the first frame after the pipeline was selected again and after a resize, and black in the next one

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

    def get_orientations():
        """The one at the start and after each of the turns."""
        orientations, yaw, pitch = [start["orientation"]], 0.0, 0.0
        for yaw_step, pitch_step in TURNS:
            yaw, pitch = yaw + yaw_step, pitch + pitch_step
            orientations.append(q_mul(q_axis_angle([0, 1, 0], yaw), q_mul(start["orientation"], q_axis_angle([1, 0, 0], pitch))))
        return orientations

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

    def check_resize():
        #the new size arrives a few frames later, maybe in more than one step
        frames = record(harness, [None, lambda: harness.resize(*RESIZED)] + [None] * 28)
        resized = [i for i in range(1, len(frames)) if frames[i].shape != frames[i - 1].shape]
        checks.check(len(resized) > 0, f"resize: from {frames[0].shape[1::-1]} to {frames[-1].shape[1::-1]} in {len(resized)} steps", "resize")
        if resized:
            check_all([frames[i] for i in resized], 255, "resize, frames with a new size", "frames with a new size")
            check_all([frame for i, frame in enumerate(frames) if i not in resized], 0, "resize, the other frames", "frames around a resize")

    return checks.run([(load, 1.0), (check_still, 0.1), (check_turning, 0.1), (check_turning_and_moving, 0.1), (check_selected_again, 0.1), (check_resize, 0.1)])


if __name__ == "__main__":
    sys.exit(main())
