"""Run NativeMatchEngine against a complete synthetic compact library without Python workers."""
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
    parser.add_argument("--channel", choices=("radio", "music", "npc", "police"), default="radio")
    args = parser.parse_args()

    sys.path.insert(0, str(args.gamesub_app.resolve()))
    from gamesub import compact_postings
    from gamesub.config import Config
    from gamesub.fingerprint import Library, mono

    workspace = args.workspace.resolve()
    allowed_root = (Path(__file__).resolve().parents[1] / "build").resolve()
    if not workspace.is_relative_to(allowed_root):
        raise ValueError(f"workspace must stay under {allowed_root}: {workspace}")
    if workspace.exists():
        shutil.rmtree(workspace)
    workspace.mkdir(parents=True)

    rng = np.random.default_rng(20261214)
    samples_16k = rng.normal(0, 0.06, 16000 * 6).astype("<f4")
    if args.channel == "music":
        cfg = Config(interval=0.5, window=6.0, warmup=1.0, coast=5.0)
    elif args.channel == "police":
        cfg = Config(interval=0.25, max_postings=1000)
    else:
        cfg = Config(interval=0.25)
    source_db = workspace / "source.sqlite"
    library = Library(source_db, cfg)
    audio_id = (
        "variant:source_1"
        if args.channel == "police"
        else f"audio_synthetic_{args.channel}_00000001"
    )
    public_id = (
        "canonical_police_1"
        if args.channel == "police"
        else audio_id
    )
    pcm = mono(samples_16k, 16000, cfg.rate).astype("<f4")
    pairs = library.hashes(pcm)
    with library.db as db:
        db.executemany(
            "INSERT OR REPLACE INTO meta VALUES (?,?)",
            [
                ("resource_id", "police_unified" if args.channel == "police" else args.channel),
                ("audio_revision", "test"),
                ("fingerprint", cfg.signature()),
            ],
        )
        info = (
            {"title": "测试音乐", "artist": "测试歌手", "instrumental": False, "categories": ["music"]}
            if args.channel == "music"
            else {"source_kind": "police"}
            if args.channel == "police"
            else {"categories": ["speech"]}
        )
        db.execute(
            "INSERT INTO tracks(n,id,title,duration,info) VALUES(1,?,?,?,?)",
            (
                audio_id,
                "测试音乐" if args.channel == "music" else audio_id,
                6.0,
                json.dumps(info, ensure_ascii=False),
            ),
        )
        db.executemany(
            "INSERT OR IGNORE INTO fp VALUES(?,1,?)",
            ((int(h), int(t)) for t, h in pairs),
        )
        db.execute(
            "INSERT INTO cue VALUES(1,0.,6.,?,?,?)",
            (
                "测试电台" if args.channel == "radio" else
                "测试路人" if args.channel == "npc" else audio_id,
                "合成电台" if args.channel == "radio" else
                "合成路人" if args.channel == "npc" else "合成音乐",
                args.channel,
            ),
        )
        if args.channel == "police":
            db.execute(
                "CREATE TABLE reference_sources("
                "n INTEGER PRIMARY KEY,source_asset_id TEXT,canonical_source_id TEXT,variant TEXT)"
            )
            db.execute(
                "INSERT INTO reference_sources VALUES(1,?,?,?)",
                ("source_1", public_id, "variant"),
            )
    library.close()

    engine_root = workspace / "engine"
    game_sub = engine_root / "GameSub"
    postings = game_sub / "postings"
    channel_dir = game_sub / "police"
    config_path = (
        channel_dir / "unified.engine.json"
        if args.channel == "police"
        else game_sub / f"{args.channel}.json"
    )
    database_path = (
        channel_dir / "unified.tracks.sqlite"
        if args.channel == "police"
        else game_sub / f"{args.channel}.sqlite"
    )
    game_sub.mkdir(parents=True)
    channel_dir.mkdir(parents=True, exist_ok=True)
    compact_postings.build(source_db, postings, cfg, "synthetic-test", full_postings=True)
    shutil.copyfile(source_db, database_path)
    cfg.save(config_path)

    compat_directory = game_sub / "app" / "gamesub"
    compat_directory.mkdir(parents=True)
    shutil.copyfile(args.compat_dll, compat_directory / "gamesub_compat.dll")

    subtitle_path = game_sub / args.channel / (
        "unified.subtitles.zh-Hans.sqlite"
        if args.channel == "police"
        else "subtitles.zh-Hans.sqlite"
    )
    subtitle_path.parent.mkdir(parents=True, exist_ok=True)
    with sqlite3.connect(subtitle_path) as db:
        db.execute(
            "CREATE TABLE subtitle_cue(audio_id TEXT,a REAL,b REAL,src TEXT,zh TEXT,speaker TEXT)"
        )
        db.execute(
            "INSERT INTO subtitle_cue VALUES(?,?,?,?,?,?)",
            (
                "source_1" if args.channel == "police" else audio_id,
                0.0,
                6.0,
                f"Synthetic {args.channel}",
                {
                    "radio": "合成电台",
                    "music": "合成音乐",
                    "npc": "合成路人",
                    "police": "合成警务",
                }[args.channel],
                None,
            ),
        )
        if args.channel == "police":
            db.execute(
                "CREATE TABLE subtitle_sources("
                "canonical_source_id TEXT PRIMARY KEY,source_asset_id TEXT,selection TEXT,"
                "available_cue_sets INTEGER)"
            )
            db.execute(
                "INSERT INTO subtitle_sources VALUES(?,?,?,?)",
                (public_id, "source_1", "preferred", 1),
            )

    if args.channel == "police":
        from gamesub.target_fingerprint import TargetOptions, WaveformVerifier
        from gamesub import waveform_templates

        filtered = WaveformVerifier(11025, TargetOptions())._filter(pcm)
        packet = waveform_templates.encode(filtered)
        entries = np.zeros(
            2, dtype=np.dtype([("offset", "<u8"), ("bytes", "<u4")])
        )
        entries[1] = (0, len(packet))
        np.save(channel_dir / "unified.dct.entries.npy", entries)
        (channel_dir / "unified.dct.packets.bin").write_bytes(packet)
        (channel_dir / "unified.dct.templates.json").write_text(
            json.dumps(
                {
                    "format": "police-dct-templates-v1",
                    "filter": "butter4-300-3500-causal-emphasis09-v1",
                    "rate": 11025,
                    "resource_id": "police_unified",
                    "audio_revision": "test",
                    "fingerprint": cfg.signature(),
                    "tracks": 1,
                    "max_track": 1,
                    "packet_bytes": len(packet),
                }
            ),
            encoding="utf-8",
        )

    if args.channel == "police":
        for source_suffix, target_suffix in (
            ("index.json", "unified.postings.index.json"),
            ("counts.npy", "unified.postings.counts.npy"),
            ("offsets.npy", "unified.postings.offsets.npy"),
            ("packed.npy", "unified.postings.packed.npy"),
        ):
            (postings / source_suffix).rename(postings / target_suffix)

    resources = {
        "version": 1,
        "resources": [
            {
                "id": "police_unified" if args.channel == "police" else args.channel,
                "enabled": True,
                "backend": "police_unified" if args.channel == "police" else "compact",
                "database": "police/unified.tracks.sqlite"
                if args.channel == "police"
                else f"{args.channel}.sqlite",
                "config": "police/unified.engine.json"
                if args.channel == "police"
                else f"{args.channel}.json",
                "index": "postings/unified.postings.index.json"
                if args.channel == "police"
                else "postings/index.json",
                "subtitles": {
                    "zh-Hans": "police/unified.subtitles.zh-Hans.sqlite"
                    if args.channel == "police"
                    else f"{args.channel}/subtitles.zh-Hans.sqlite"
                },
                **(
                    {"templates": "police/unified.dct.templates.json"}
                    if args.channel == "police"
                    else {}
                ),
            }
        ],
    }
    (game_sub / "resources.json").write_text(
        json.dumps(resources, ensure_ascii=False, indent=2),
        encoding="utf-8",
    )
    pcm_path = workspace / "synthetic.f32"
    pcm.tofile(pcm_path)

    result = subprocess.run(
        [str(args.native_test), str(engine_root), str(pcm_path), args.channel],
        check=True,
        capture_output=True,
        text=True,
    )
    print(result.stdout.strip())
    values = dict(item.split("=", 1) for item in result.stdout.strip().splitlines())
    expected_zh = {
        "radio": "合成电台",
        "music": "合成音乐",
        "npc": "合成路人",
        "police": "合成警务",
    }[args.channel]
    if values.get("audio_id") != public_id or values.get("zh") != expected_zh:
        raise RuntimeError("native engine end-to-end output differs")
    print("native engine agrees: True")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

