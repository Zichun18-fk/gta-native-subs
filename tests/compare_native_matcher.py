"""Compare C++ CompactMatcher with GameSub CompactLibrary on a synthetic fixture."""
from __future__ import annotations

import argparse
import json
from pathlib import Path
import shutil
import subprocess
import sys

import numpy as np


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--gamesub-app", type=Path, required=True)
    parser.add_argument("--compat-dll", type=Path, required=True)
    parser.add_argument("--native-test", type=Path, required=True)
    parser.add_argument("--workspace", type=Path, required=True)
    args = parser.parse_args()

    sys.path.insert(0, str(args.gamesub_app.resolve()))
    from gamesub import compact_postings
    from gamesub.compact_postings import CompactLibrary, CompactPostings
    from gamesub.config import Config
    from gamesub.fingerprint import Library, mono

    workspace = args.workspace.resolve()
    allowed_root = (Path(__file__).resolve().parents[1] / "build").resolve()
    if not workspace.is_relative_to(allowed_root):
        raise ValueError(f"workspace must stay under {allowed_root}: {workspace}")
    if workspace.exists():
        shutil.rmtree(workspace)
    workspace.mkdir(parents=True)
    fixture_dir = workspace / "fixture"
    fixture_dir.mkdir()

    rng = np.random.default_rng(20261214)
    samples_16k = rng.normal(0, 0.06, 16000 * 6).astype("<f4")
    cfg = Config(interval=0.25)
    cfg_path = fixture_dir / "radio.json"
    cfg.save(cfg_path)
    database = fixture_dir / "radio.sqlite"
    library = Library(database, cfg)
    audio_id = "audio_000000000_00000001"
    pcm = mono(samples_16k, 16000, cfg.rate)
    pairs = library.hashes(pcm)
    with library.db as db:
        db.executemany(
            "INSERT INTO meta VALUES (?,?)",
            [("resource_id", "radio"), ("audio_revision", "test")],
        )
        db.execute(
            "INSERT INTO tracks(n,id,title,duration,info) VALUES(1,?,?,?,?)",
            (audio_id, audio_id, 6.0, json.dumps({"categories": ["speech"]})),
        )
        db.executemany(
            "INSERT OR IGNORE INTO fp VALUES(?,1,?)",
            ((int(h), int(t)) for t, h in pairs),
        )
        db.execute(
            "INSERT INTO cue VALUES(1,0.,6.,?,?,?)",
            (audio_id, "测试电台", "radio"),
        )
    library.close()

    config_path = cfg_path
    index_dir = workspace / "radio-index"
    compact_postings.build(database, index_dir, cfg, "synthetic-test", full_postings=True)

    radio_11025 = pcm
    window_samples = round(cfg.window * cfg.rate)
    end_index = round(4.35 * cfg.rate)
    window = radio_11025[end_index - window_samples : end_index].astype("<f4")
    pcm_path = workspace / "window.f32"
    window.tofile(pcm_path)

    posting = CompactPostings(index_dir, database, cfg)
    library = CompactLibrary(database, cfg, posting)
    try:
        evidence = library.evidence(window, 4.35)
    finally:
        library.close()
    expected = evidence.discovery
    if expected is None:
        raise RuntimeError("Python reference matcher did not produce a match")
    print(
        "python:",
        json.dumps(
            {
                "audio_id": expected.audio_id,
                "offset": expected.offset_seconds,
                "confidence": expected.confidence,
                "votes": expected.matched_hash_count,
                "runner_up": expected.runner_up,
                "age": expected.evidence_age,
            },
            ensure_ascii=False,
        ),
    )

    result = subprocess.run(
        [
            str(args.native_test),
            str(args.compat_dll),
            str(index_dir / "index.json"),
            str(database),
            str(config_path),
            str(pcm_path),
            str(cfg.rate),
        ],
        check=True,
        capture_output=True,
        text=True,
    )
    lines = [line.strip() for line in result.stdout.strip().splitlines() if line.strip()]
    print("native:", lines[0])
    native = dict(item.split("=", 1) for item in lines[0].split())
    if native.get("audio_id") != expected.audio_id:
        raise RuntimeError("audio_id mismatch")
    if abs(float(native["offset"]) - expected.offset_seconds) > 0.05:
        raise RuntimeError("offset mismatch")
    if len(lines) < 2:
        raise RuntimeError("missing continuation match output")
    continuation = dict(item.split("=", 1) for item in lines[1].split())
    if continuation.get("continuation_audio_id") != expected.audio_id:
        raise RuntimeError("continuation audio_id mismatch")
    if abs(float(continuation["continuation_offset"]) - expected.offset_seconds) > 0.05:
        raise RuntimeError("continuation offset mismatch")
    print("match agrees: True")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

