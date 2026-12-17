"""Compare C++ WaveformVerifier with GameSub's Python verifier."""
from __future__ import annotations

import argparse
from pathlib import Path
import subprocess
import sys

import numpy as np


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--gamesub-app", type=Path, required=True)
    parser.add_argument("--native-test", type=Path, required=True)
    parser.add_argument("--workspace", type=Path, required=True)
    args = parser.parse_args()

    sys.path.insert(0, str(args.gamesub_app.resolve()))
    from gamesub.target_fingerprint import TargetOptions, WaveformVerifier
    from gamesub.waveform_templates import FilteredReference

    workspace = args.workspace.resolve()
    allowed_root = (Path(__file__).resolve().parents[1] / "build").resolve()
    if not workspace.is_relative_to(allowed_root):
        raise ValueError(f"workspace must stay under {allowed_root}: {workspace}")
    workspace.mkdir(parents=True, exist_ok=True)

    rng = np.random.default_rng(20261217)
    rate = 11025
    query_length = round(2.35 * rate)
    reference = rng.normal(0, 0.15, rate * 4).astype("<f4")
    position = 3.0
    origin = round(position * rate) - query_length
    query = reference[origin : origin + query_length].copy()

    options = TargetOptions()
    verifier = WaveformVerifier(rate, options)
    filtered_reference = verifier._filter(reference)
    filtered_reference_f32 = filtered_reference.astype("<f4")
    filtered_view = filtered_reference_f32.view(FilteredReference)
    expected = verifier(query, filtered_view, position)
    if expected is None:
        raise RuntimeError("Python verifier rejected the positive fixture")

    query_path = workspace / "query.f32"
    reference_path = workspace / "reference-filtered.f32"
    query.tofile(query_path)
    filtered_reference_f32.tofile(reference_path)

    result = subprocess.run(
        [str(args.native_test), str(query_path), str(reference_path), str(position)],
        check=True,
        capture_output=True,
        text=True,
    )
    print("python:", expected)
    print("native:", result.stdout.strip())
    observed = dict(item.split("=", 1) for item in result.stdout.strip().split())
    position_error = abs(float(observed["position"]) - expected["position"])
    correlation_error = abs(float(observed["correlation"]) - expected["correlation"])
    print(f"errors: position={position_error} correlation={correlation_error}")
    if position_error > 1e-3 or correlation_error > 1e-3:
        raise RuntimeError("waveform verifier disagrees")
    print("waveform verifier agrees: True")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

