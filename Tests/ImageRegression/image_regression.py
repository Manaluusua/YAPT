"""Image regression check for refactors that must not change what gets rendered.

capture  renders a fixed scene with every pipeline until accumulation stops at
         _DEBUG.Accumulation.MaxFrames, and writes one png per pipeline
compare  compares two capture folders and fails if any pipeline drifted

    python image_regression.py capture --bin-dir Build/SmokeTest/All/Bin/Debug --backend DirectX12 --out results/baseline/DirectX12
    python image_regression.py compare results/baseline/DirectX12 results/current/DirectX12

GPU float atomics (BDPT light paths) make results not bit exact between runs, so compare
judges the 16x block averaged difference (bias) rather than per pixel equality.
"""

import argparse
import os
import sys
import time
from pathlib import Path

import numpy as np
from PIL import Image

TEST_DIR = Path(__file__).resolve().parent
sys.path.insert(0, str(TEST_DIR.parent / "IntegratorCompare"))

PIPELINES = ["BPT", "BPT_WITH_NEE", "BDPT", "Realtime (WIP)"]
WINDOW_SIZE = (640, 480)
SCENE_SEED = "1234"
MAX_FRAMES = 64
SATURATION_TIMEOUT_S = 120.0

MAX_REL_DOWN_PERCENT = 1.0
MAX_MEAN_GAP_PERCENT = 0.5


def file_name(pipeline):
    return pipeline.lower().replace(" ", "_").replace("(", "").replace(")", "") + ".png"


def capture(args):
    os.environ["YAPT_BIN_DIR"] = str(Path(args.bin_dir).resolve())
    os.environ["YAPT_SCENE_SEED"] = SCENE_SEED
    os.environ["YAPT_GRAPHICS_BACKEND"] = args.backend

    from yapt_harness import TestHarness, HarnessError, SCRIPTS_DIR

    out_dir = Path(args.out).resolve()
    harness = TestHarness(out_dir, *WINDOW_SIZE)

    def load():
        harness.load_scene(SCRIPTS_DIR / "examples" / "load_random_shapes_scene.py")
        harness.set_output(denoise=False, tonemap=True, exposure=1.0)
        harness.set_int("_DEBUG.Accumulation.MaxFrames", MAX_FRAMES)

    def render_until_saturated(pipeline):
        def step():
            harness.set_option("RenderPipeline", pipeline)
            harness.process_events(1.0)
            previous = harness.grab_frame()
            end = time.monotonic() + SATURATION_TIMEOUT_S
            while True:
                harness.process_events(0.5)
                current = harness.grab_frame()
                if np.array_equal(previous, current):
                    break
                if time.monotonic() > end:
                    raise HarnessError(f"{pipeline}: frame still changing after {SATURATION_TIMEOUT_S:g}s")
                previous = current
            Image.fromarray(current).save(out_dir / file_name(pipeline))
            print(f"  captured {pipeline:16s} mean={current.mean():7.3f}", flush=True)
        return step

    steps = [(load, 5.0)] + [(render_until_saturated(p), 0.5) for p in PIPELINES]

    try:
        harness.run(steps)
    except HarnessError as error:
        print(f"\n  FAILED: {error}", file=sys.stderr, flush=True)
        return 1
    return 0


def compare(args):
    from report import difference_stats

    failed = False
    print(f"  {'pipeline':16s} {'mean A':>8s} {'mean B':>8s} {'gap':>8s} {'rel|d| 16x':>11s} {'max':>5s}")
    for pipeline in PIPELINES:
        a_path = Path(args.baseline) / file_name(pipeline)
        b_path = Path(args.current) / file_name(pipeline)
        if not a_path.exists() or not b_path.exists():
            print(f"  {pipeline:16s} missing capture ({a_path if not a_path.exists() else b_path})")
            failed = True
            continue

        a = np.asarray(Image.open(a_path).convert("RGB"))
        b = np.asarray(Image.open(b_path).convert("RGB"))
        if a.shape != b.shape:
            print(f"  {pipeline:16s} size differs {a.shape} vs {b.shape}")
            failed = True
            continue

        s = difference_stats(a, b)
        bad = s["rel_down"] > MAX_REL_DOWN_PERCENT or abs(s["mean_gap"]) > MAX_MEAN_GAP_PERCENT
        failed = failed or bad
        print(f"  {pipeline:16s} {s['mean_a']:8.3f} {s['mean_b']:8.3f} {s['mean_gap']:+7.2f}% "
              f"{s['rel_down']:10.2f}% {s['max']:5.0f}{'   <-- DRIFTED' if bad else ''}")

    print("\n  FAILED" if failed else "\n  PASSED", flush=True)
    return 1 if failed else 0


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)

    cap = sub.add_parser("capture")
    cap.add_argument("--bin-dir", required=True, help="Bin/<Config> folder of the build to render with")
    cap.add_argument("--backend", default="DirectX12", choices=["DirectX12", "Vulkan"])
    cap.add_argument("--out", required=True, help="folder the captures are written to")

    cmp = sub.add_parser("compare")
    cmp.add_argument("baseline")
    cmp.add_argument("current")

    args = parser.parse_args()
    return capture(args) if args.command == "capture" else compare(args)


if __name__ == "__main__":
    sys.exit(main())
