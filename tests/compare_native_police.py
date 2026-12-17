"""Build a synthetic unified Police library and test C++ PoliceNativeMatcher end to end."""
from __future__ import annotations

import argparse
import json
from pathlib import Path
import shutil
import sqlite3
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
    from gamesub.config import Config
    from gamesub.fingerprint import Library, mono
    from gamesub.target_fingerprint import TargetOptions, WaveformVerifier
    from gamesub import waveform_templates

    workspace = args.workspace.resolve()
    allowed_root = (Path(__file__).resolve().parents[1] / "build").resolve()
    if not workspace.is_relative_to(allowed_root):
        raise ValueError(f"workspace must stay under {allowed_root}: {workspace}")
    if workspace.exists():
        shutil.rmtree(workspace)
    workspace.mkdir(parents=True)

    rate = 11025
    cfg = Config(rate=rate, density=70, window=2.35, interval=0.25, warmup=1.5,
                 min_votes=9, margin=1.55, max_postings=1000, fresh=0.6, coast=0.8,
                 confirm=2, jump=0.65, slew=0.07, track_memory=2.0)
    cfg_path = workspace / "engine.json"
    cfg.save(cfg_path)
    rng = np.random.default_rng(20261217)
    samples_16k = rng.normal(0, 0.12, 16000 * 6).astype("<f4")
    reference = mono(samples_16k, 16000, rate).astype("<f4")
    duration = len(reference) / rate

    database = workspace / "tracks.sqlite"
    library = Library(database, cfg)
    internal_id = "variant:source_1"
    canonical_id = "canonical_1"
    pairs = library.hashes(reference)
    with library.db as db:
        db.executemany(
            "INSERT OR REPLACE INTO meta VALUES (?,?)",
            [
                ("resource_id", "police_unified"),
                ("audio_revision", "test-revision"),
                ("fingerprint", cfg.signature()),
            ],
        )
        db.execute(
            "INSERT INTO tracks(n,id,title,duration,info) VALUES(1,?,?,?,?)",
            (internal_id, "测试警务", duration, json.dumps({"source_kind": "police"})),
        )
        db.executemany(
            "INSERT OR IGNORE INTO fp VALUES(?,1,?)",
            ((int(h), int(t)) for t, h in pairs),
        )
        db.execute(
            "CREATE TABLE reference_sources("
            "n INTEGER PRIMARY KEY,source_asset_id TEXT,canonical_source_id TEXT,variant TEXT)"
        )
        db.execute(
            "INSERT INTO reference_sources VALUES(1,?,?,?)",
            ("source_1", canonical_id, "variant"),
        )
    library.close()
    index_dir = workspace / "postings"
    compact_postings.build(database, index_dir, cfg, "synthetic-police", full_postings=True)

    options = TargetOptions()
    verifier = WaveformVerifier(rate, options)
    filtered = verifier._filter(reference)
    packet = waveform_templates.encode(filtered)
    entry_dtype = np.dtype([("offset", "<u8"), ("bytes", "<u4")])
    entries = np.zeros(2, dtype=entry_dtype)
    entries[1] = (0, len(packet))
    np.save(workspace / "unified.dct.entries.npy", entries)
    (workspace / "unified.dct.packets.bin").write_bytes(packet)
    waveform_manifest = {
        "format": "police-dct-templates-v1",
        "filter": "butter4-300-3500-causal-emphasis09-v1",
        "rate": rate,
        "resource_id": "police_unified",
        "audio_revision": "test-revision",
        "fingerprint": cfg.signature(),
        "tracks": 1,
        "max_track": 1,
        "packet_bytes": len(packet),
    }
    (workspace / "unified.dct.templates.json").write_text(
        json.dumps(waveform_manifest, indent=2), encoding="utf-8"
    )

    query_length = round(cfg.window * rate)
    position = 4.0
    origin = round(position * rate) - query_length
    query = reference[origin : origin + query_length].copy()
    query += rng.normal(0, 0.003, len(query)).astype("<f4")
    query_path = workspace / "query.f32"
    query.tofile(query_path)

    result = subprocess.run(
        [
            str(args.native_test),
            str(args.compat_dll),
            str(database),
            str(cfg_path),
            str(index_dir / "index.json"),
            str(workspace / "unified.dct.templates.json"),
            str(query_path),
        ],
        check=True,
        capture_output=True,
        text=True,
    )
    print(result.stdout.strip())
    values = dict(item.split("=", 1) for item in result.stdout.strip().split())
    if values.get("public_id") != canonical_id or abs(float(values["offset"]) - position) > 0.08:
        raise RuntimeError("native Police matcher differs from expected match")
    print("native police agrees: True")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

