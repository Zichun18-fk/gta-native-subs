"""Build a compact SQLite resource-name to subtitle-track index for direct hooks."""
from __future__ import annotations

import argparse
from collections import defaultdict
import json
from pathlib import Path
import sqlite3
from typing import Any, Iterable


DEFAULT_ENGINE = Path(r"D:\GTA6_xbox\GTA6Subtitles-0.3.0")
MAX_IDS_PER_KEY = 8
KEY_FIELDS = {
    "audio_id",
    "original_name",
    "context_name",
    "context_hash",
    "stream_id",
    "container_hash",
    "name_hash",
    "wave_hash",
    "resolved_wave_name",
    "bank",
    "bank_offset_hex",
    "title",
    "display_title",
    "title_key",
    "sound_hash",
    "trackid",
    "trackid_effective",
    "snapmatic_id",
    "parent_stream_id",
    "parent",
}


def normalize(value: Any) -> str:
    if not isinstance(value, (str, int)):
        return ""
    text = str(value).strip().casefold()
    return text if text and len(text) <= 256 else ""


def collect_values(value: Any, output: list[str]) -> None:
    if isinstance(value, dict):
        for key, child in value.items():
            if key in KEY_FIELDS and isinstance(child, (str, int)):
                text = normalize(child)
                if text:
                    output.append(text)
            elif isinstance(child, (dict, list)):
                collect_values(child, output)
    elif isinstance(value, list):
        for child in value:
            collect_values(child, output)


def add_id(mapping: dict[str, list[str]], key: str, audio_id: str) -> None:
    key = normalize(key)
    if not key:
        return
    values = mapping[key]
    if audio_id in values or len(values) >= MAX_IDS_PER_KEY:
        return
    values.append(audio_id)


def load_cues(path: Path) -> dict[str, list[list[Any]]]:
    grouped: dict[str, list[list[Any]]] = defaultdict(list)
    with sqlite3.connect(path.resolve().as_uri() + "?mode=ro", uri=True) as db:
        for audio_id, begin, end, source, chinese in db.execute(
            "SELECT audio_id,a,b,src,zh FROM subtitle_cue ORDER BY audio_id,a"
        ):
            if not audio_id or begin is None or end is None or end <= begin:
                continue
            grouped[str(audio_id)].append(
                [float(begin), float(end), str(source or ""), str(chinese or "")]
            )
    return grouped


def resource_files(resource: dict[str, Any]) -> tuple[Path | None, Path | None]:
    database = resource.get("database")
    subtitles = resource.get("subtitles")
    subtitle = None
    if isinstance(subtitles, dict):
        subtitle = subtitles.get("zh-Hans") or subtitles.get("default")
    return (
        Path(database) if isinstance(database, str) else None,
        Path(subtitle) if isinstance(subtitle, str) else None,
    )


def add_track_keys(
    info: dict[str, Any],
    audio_id: str,
    keys: dict[str, list[str]],
    pairs: dict[str, list[str]],
) -> None:
    values: list[str] = [normalize(audio_id)]
    collect_values(info, values)
    for value in values:
        add_id(keys, value, audio_id)

    contexts: list[str] = []
    other_names: list[str] = []
    for field, destination in (
        ("context_name", contexts),
        ("context_hash", contexts),
        ("original_name", other_names),
        ("segment_kind", other_names),
        ("stream_id", other_names),
        ("wave_hash", other_names),
        ("sound_hash", other_names),
    ):
        value = normalize(info.get(field))
        if value:
            destination.append(value)

    game_recording = info.get("game_recording")
    if isinstance(game_recording, dict):
        for field in ("hash", "sound_hash", "title_key"):
            value = normalize(game_recording.get(field))
            if value:
                other_names.append(value)

    for first in contexts:
        for second in other_names:
            add_id(pairs, first + "|" + second, audio_id)
            add_id(pairs, second + "|" + first, audio_id)

    title = normalize(info.get("title") or info.get("display_title"))
    artist = normalize(info.get("artist"))
    if title and artist:
        add_id(pairs, title + "|" + artist, audio_id)
        add_id(pairs, artist + "|" + title, audio_id)


def write_database(
    output: Path,
    tracks: dict[str, dict[str, Any]],
    keys: dict[str, list[str]],
    pairs: dict[str, list[str]],
) -> None:
    output.parent.mkdir(parents=True, exist_ok=True)
    if output.exists():
        output.unlink()
    with sqlite3.connect(output) as db:
        db.executescript(
            """
            PRAGMA journal_mode=OFF;
            PRAGMA synchronous=OFF;
            CREATE TABLE tracks(
                audio_id TEXT PRIMARY KEY,
                channel TEXT NOT NULL,
                title TEXT NOT NULL,
                duration REAL NOT NULL
            ) WITHOUT ROWID;
            CREATE TABLE cues(
                audio_id TEXT NOT NULL,
                a REAL NOT NULL,
                b REAL NOT NULL,
                src TEXT NOT NULL,
                zh TEXT NOT NULL,
                PRIMARY KEY(audio_id,a)
            ) WITHOUT ROWID;
            CREATE TABLE keys(
                key TEXT NOT NULL,
                audio_id TEXT NOT NULL,
                rank INTEGER NOT NULL,
                PRIMARY KEY(key,audio_id)
            ) WITHOUT ROWID;
            CREATE INDEX keys_lookup ON keys(key,rank);
            CREATE TABLE pairs(
                key TEXT NOT NULL,
                audio_id TEXT NOT NULL,
                rank INTEGER NOT NULL,
                PRIMARY KEY(key,audio_id)
            ) WITHOUT ROWID;
            CREATE INDEX pairs_lookup ON pairs(key,rank);
            """
        )
        db.executemany(
            "INSERT INTO tracks(audio_id,channel,title,duration) VALUES(?,?,?,?)",
            (
                (audio_id, item["channel"], item["title"], item["duration"])
                for audio_id, item in tracks.items()
            ),
        )
        db.executemany(
            "INSERT INTO cues(audio_id,a,b,src,zh) VALUES(?,?,?,?,?)",
            (
                (audio_id, cue[0], cue[1], cue[2], cue[3])
                for audio_id, item in tracks.items()
                for cue in item["cues"]
            ),
        )
        db.executemany(
            "INSERT OR IGNORE INTO keys(key,audio_id,rank) VALUES(?,?,?)",
            (
                (key, audio_id, rank)
                for key, values in keys.items()
                for rank, audio_id in enumerate(values)
            ),
        )
        db.executemany(
            "INSERT OR IGNORE INTO pairs(key,audio_id,rank) VALUES(?,?,?)",
            (
                (key, audio_id, rank)
                for key, values in pairs.items()
                for rank, audio_id in enumerate(values)
            ),
        )
        db.execute("INSERT INTO keys(key,audio_id,rank) VALUES('__meta_version__','1',0)")
        db.execute("DELETE FROM keys WHERE key='__meta_version__'")
        db.commit()


def build(engine_root: Path, output: Path, include_police: bool) -> dict[str, Any]:
    manifest_path = engine_root / "GameSub" / "resources.json"
    manifest = json.loads(manifest_path.read_text("utf-8-sig"))
    resources = manifest.get("resources")
    if not isinstance(resources, list):
        raise ValueError("Unsupported GameSub resources.json")

    tracks: dict[str, dict[str, Any]] = {}
    keys: dict[str, list[str]] = defaultdict(list)
    pairs: dict[str, list[str]] = defaultdict(list)
    resources_used: list[str] = []
    tracks_skipped = 0
    cues_skipped = 0
    seen_ids: set[str] = set()

    for resource in resources:
        if not isinstance(resource, dict):
            continue
        resource_id = str(resource.get("id", ""))
        mapped = "police" if resource_id == "police_unified" else resource_id
        if mapped not in ("radio", "music", "npc", "police"):
            continue
        if mapped == "police" and not include_police:
            continue

        database, subtitles = resource_files(resource)
        if database is None or subtitles is None:
            continue
        database_path = engine_root / "GameSub" / database
        subtitle_path = engine_root / "GameSub" / subtitles
        if not database_path.is_file() or not subtitle_path.is_file():
            continue

        resources_used.append(mapped)
        cues_by_id = load_cues(subtitle_path)
        with sqlite3.connect(database_path.resolve().as_uri() + "?mode=ro", uri=True) as db:
            rows = db.execute("SELECT id,title,duration,info FROM tracks").fetchall()

        for audio_id, title, duration, info_text in rows:
            audio_id = str(audio_id or "")
            if not audio_id or audio_id in seen_ids:
                continue
            cues = cues_by_id.get(audio_id)
            if not cues:
                tracks_skipped += 1
                continue
            try:
                info = json.loads(info_text) if info_text else {}
            except (TypeError, json.JSONDecodeError):
                info = {}
            if not isinstance(info, dict):
                info = {}

            seen_ids.add(audio_id)
            tracks[audio_id] = {
                "channel": mapped,
                "title": str(title or info.get("display_title") or audio_id),
                "duration": float(duration or 0.0),
                "cues": cues,
            }
            add_track_keys(info, audio_id, keys, pairs)

        cues_skipped += sum(len(values) for key, values in cues_by_id.items() if key not in tracks)

    result = {
        "version": 1,
        "resources": resources_used,
        "tracks": tracks,
        "keys": {key: values for key, values in keys.items() if values},
        "pairs": {key: values for key, values in pairs.items() if values},
    }
    write_database(output, tracks, keys, pairs)
    return {
        "output": str(output),
        "bytes": output.stat().st_size,
        "resources": resources_used,
        "tracks": len(tracks),
        "keys": len(keys),
        "pairs": len(pairs),
        "tracks_without_cues": tracks_skipped,
        "unused_cue_groups": cues_skipped,
    }


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--engine-root", type=Path, default=DEFAULT_ENGINE)
    parser.add_argument(
        "--output",
        type=Path,
        default=Path(__file__).resolve().parents[1]
        / "build"
        / "dist"
        / "gtasubs-data"
        / "event-map.sqlite",
    )
    parser.add_argument("--include-police", action="store_true")
    args = parser.parse_args()
    summary = build(args.engine_root, args.output, args.include_police)
    print(json.dumps(summary, ensure_ascii=False, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

