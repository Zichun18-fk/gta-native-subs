"""Compare the C++ Police DCT template decoder with GameSub's Python decoder."""
from __future__ import annotations

import argparse
import json
from pathlib import Path
import sqlite3
import subprocess
import sys

import numpy as np


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--gamesub-app", type=Path, required=True)
    parser.add_argument("--police-dir", type=Path, required=True)
    parser.add_argument("--native-test", type=Path, required=True)
    parser.add_argument("--track", type=int, default=1)
    parser.add_argument("--workspace", type=Path, required=True)
    args = parser.parse_args()

    sys.path.insert(0, str(args.gamesub_app.resolve()))
    from gamesub.waveform_templates import TemplateReferences

    workspace = args.workspace.resolve()
    allowed_root = (Path(__file__).resolve().parents[1] / "build").resolve()
    if not workspace.is_relative_to(allowed_root):
        raise ValueError(f"workspace must stay under {allowed_root}: {workspace}")
    workspace.mkdir(parents=True, exist_ok=True)
    manifest = args.police_dir / "unified.dct.templates.json"
    database = args.police_dir / "unified.tracks.sqlite"

    db = sqlite3.connect(database.resolve().as_uri() + "?mode=ro", uri=True)
    row = db.execute("SELECT id,duration FROM tracks WHERE n=?", (args.track,)).fetchone()
    if row is None:
        raise RuntimeError("track not found")
    audio_id, duration = row
    references = TemplateReferences(db, manifest, 11025)
    expected = np.asarray(references(audio_id), dtype=np.float32)

    output = workspace / f"cpp-{args.track}.f32"
    result = subprocess.run(
        [str(args.native_test), str(manifest), str(args.track), str(duration), str(output)],
        check=True,
        capture_output=True,
        text=True,
    )
    observed = np.fromfile(output, dtype="<f4")
    print("python:", expected.shape, "native:", observed.shape, result.stdout.strip())
    if observed.shape != expected.shape:
        raise RuntimeError("decoded sample count differs")
    difference = np.abs(observed - expected)
    print(json.dumps({"max_abs": float(difference.max()), "mean_abs": float(difference.mean())}))
    if float(difference.max()) > 1e-4:
        raise RuntimeError("decoded PCM differs")
    print("template decode agrees: True")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
