"""Compare the C++ fingerprint frontend with GameSub's Python reference."""
from __future__ import annotations

import argparse
from pathlib import Path
import subprocess
import sys

import numpy as np


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--gamesub-app", type=Path, required=True)
    parser.add_argument("--compat-dll", type=Path, required=True)
    parser.add_argument("--native-test", type=Path, required=True)
    parser.add_argument("--output-dir", type=Path, required=True)
    parser.add_argument("--seconds", type=int, default=4)
    args = parser.parse_args()

    sys.path.insert(0, str(args.gamesub_app.resolve()))
    from gamesub.police_fingerprint import fast_analyzer
    from gamesub.vendor.landmark import landmarks2hashes

    args.output_dir.mkdir(parents=True, exist_ok=True)
    rng = np.random.default_rng(20261217)
    samples = rng.normal(0, 0.08, 11025 * args.seconds).astype("<f4")
    pcm_path = args.output_dir / "reference.f32"
    samples.tofile(pcm_path)

    analyzer = fast_analyzer(70)
    peaks = analyzer.find_peaks(samples, 11025)
    landmarks = analyzer.peaks2landmarks(peaks)
    reference = landmarks2hashes(landmarks).astype(np.int64, copy=False)

    result = subprocess.run(
        [str(args.native_test), str(args.compat_dll), str(pcm_path), "70"],
        check=True,
        capture_output=True,
        text=True,
    )
    observed = []
    for line in result.stdout.splitlines():
        if not line.strip():
            continue
        time_text, hash_text = line.split(",", 1)
        observed.append((int(time_text), int(hash_text)))
    observed_array = np.asarray(observed, dtype=np.int64).reshape(-1, 2)

    print("python peaks:", len(peaks))
    print("python landmarks:", len(landmarks))
    print("python hashes:", len(reference))
    print("native hashes:", len(observed_array))
    same_length = len(reference) == len(observed_array)
    same_values = same_length and np.array_equal(reference, observed_array)
    print("exact match:", same_values)
    if not same_values:
        common = min(len(reference), len(observed_array))
        mismatch = np.flatnonzero(
            np.any(reference[:common] != observed_array[:common], axis=1)
        )
        first = int(mismatch[0]) if len(mismatch) else common
        print("first mismatch:", first)
        for index in range(max(0, first - 3), min(common, first + 6)):
            print(index, "python", reference[index].tolist(), "native", observed_array[index].tolist())
        if first < common:
            return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

