"""Build the compact active-wave to subtitle-track lookup database.

The mod observes the game's active audio wave slots and maps each playing
resource to a subtitle track by:
  - mode (stem = 0, speech = 1)
  - stream index (speech only; -1 when unknown, as in police metadata)
  - 29-bit stream id
  - rounded stream duration in milliseconds

Only the supplied GameSub databases are read. No game files are bundled.
"""
from __future__ import annotations

import argparse
import json
import re
import sqlite3
import time
from collections import Counter
from pathlib import Path
from typing import Any


DEFAULT_ENGINE = Path(r"D:\GTA6_xbox\GTA6Subtitles-0.3.0")
MODE_STEM = 0
MODE_SPEECH = 1
STREAM_MASK = 0x1FFFFFFF
POLICE_STREAM = re.compile(r"audio_[0-9a-f]+_([0-9a-f]{1,8})$", re.IGNORECASE)
CHANNEL_CODES = {"npc": 0, "radio": 1, "police": 2, "music": 3}


def rounded_ms(value: Any, fallback: float = 0.0) -> int:
    try:
        number = float(value)
    except (TypeError, ValueError):
        number = fallback
    if number <= 0:
        return 0
    return int(round(number * 1000.0))


def parse_stream(info: dict[str, Any]) -> int:
    value = info.get("stream_id") or info.get("stream") or ""
    try:
        return int(str(value), 16) & STREAM_MASK
    except ValueError:
        return 0


def add_row(
    rows: set[tuple[int, int, int, int, str, str]],
    mode: int,
    stream_index: int,
    stream_id: int,
    duration_ms: int,
    channel: str,
    audio_id: str,
) -> None:
    if mode not in (MODE_STEM, MODE_SPEECH) or not stream_id or not duration_ms or not audio_id:
        return
    rows.add(
        (
            mode,
            stream_index,
            stream_id & STREAM_MASK,
            duration_ms,
            channel,
            audio_id,
        )
    )


def collect_music(root: Path, rows: set[tuple]) -> int:
    path = root / "GameSub" / "music" / "tracks.sqlite"
    if not path.is_file():
        return 0
    before = len(rows)
    with sqlite3.connect(path.resolve().as_uri() + "?mode=ro", uri=True) as db:
        for audio_id, duration, raw in db.execute("SELECT id, duration, info FROM tracks"):
            try:
                info = json.loads(raw) if raw else {}
            except (TypeError, json.JSONDecodeError):
                continue
            recording = info.get("game_recording")
            if not isinstance(recording, dict):
                continue
            audios = recording.get("audio")
            if not isinstance(audios, list):
                continue
            for audio in audios:
                if not isinstance(audio, dict):
                    continue
                layout = str(audio.get("layout", "")).lower()
                mode = MODE_STEM if layout == "stem" else MODE_SPEECH if layout == "speech" else None
                if mode is None:
                    continue
                stream_id = parse_stream(audio)
                duration_ms = rounded_ms(audio.get("duration_seconds"), duration or 0.0)
                if not duration_ms:
                    duration_ms = rounded_ms(recording.get("duration_ms"), 0.0)
                    if duration_ms == 0:
                        duration_ms = rounded_ms(duration, 0.0)
                try:
                    stream_index = int(audio.get("stream_index", 0))
                except (TypeError, ValueError):
                    stream_index = 0
                add_row(rows, mode, stream_index, stream_id, duration_ms, "music", str(audio_id))
    return len(rows) - before


def collect_simple(
    root: Path,
    relative: str,
    channel: str,
    rows: set[tuple],
) -> int:
    path = root / "GameSub" / relative
    if not path.is_file():
        return 0
    before = len(rows)
    with sqlite3.connect(path.resolve().as_uri() + "?mode=ro", uri=True) as db:
        for audio_id, duration, raw in db.execute("SELECT id, duration, info FROM tracks"):
            try:
                info = json.loads(raw) if raw else {}
            except (TypeError, json.JSONDecodeError):
                continue
            if not isinstance(info, dict):
                continue
            stream_id = parse_stream(info)
            if not stream_id:
                continue
            try:
                stream_index = int(info.get("stream_index", 0))
            except (TypeError, ValueError):
                stream_index = 0
            layout = str(info.get("layout", "")).lower()
            if channel == "npc":
                mode = MODE_SPEECH
            elif channel == "radio":
                mode = (
                    MODE_STEM
                    if layout == "stem"
                    else MODE_SPEECH
                    if layout == "speech"
                    else None
                )
            else:
                mode = None
            if mode is None:
                continue
            duration_ms = rounded_ms(info.get("duration_estimate"), duration or 0.0)
            if not duration_ms:
                duration_ms = rounded_ms(duration, 0.0)
            add_row(rows, mode, stream_index, stream_id, duration_ms, channel, str(audio_id))
    return len(rows) - before


def collect_police(root: Path, rows: set[tuple]) -> int:
    path = root / "GameSub" / "police" / "unified.tracks.sqlite"
    if not path.is_file():
        return 0
    before = len(rows)
    db = sqlite3.connect(path.resolve().as_uri() + "?mode=ro", uri=True)
    try:
        db.execute(
            "CREATE TEMP TABLE police_tracks("
            "source_asset_id TEXT PRIMARY KEY, duration REAL)"
        )
        db.executemany(
            "INSERT OR REPLACE INTO police_tracks(source_asset_id, duration) VALUES(?,?)",
            (
                (str(title), float(duration or 0.0))
                for title, duration in db.execute(
                    "SELECT title, duration FROM tracks"
                )
                if title
            ),
        )
        db.execute("CREATE INDEX temp.police_tracks_lookup ON police_tracks(source_asset_id)")
        cursor = db.execute(
            "SELECT rs.source_asset_id, rs.canonical_source_id, pt.duration "
            "FROM reference_sources rs "
            "JOIN police_tracks pt ON pt.source_asset_id=rs.source_asset_id"
        )
        while True:
            batch = cursor.fetchmany(20_000)
            if not batch:
                break
            for source_asset_id, canonical_source_id, duration in batch:
                match = POLICE_STREAM.search(str(source_asset_id))
                if not match:
                    continue
                stream_id = int(match.group(1), 16) & STREAM_MASK
                duration_ms = rounded_ms(duration, 0.0)
                add_row(
                    rows,
                    MODE_SPEECH,
                    -1,
                    stream_id,
                    duration_ms,
                    "police",
                    str(canonical_source_id or source_asset_id),
                )
    finally:
        db.close()
    return len(rows) - before


def write_database(output: Path, rows: set[tuple]) -> None:
    output.parent.mkdir(parents=True, exist_ok=True)
    if output.exists():
        output.unlink()
    track_ids: dict[tuple[str, str], int] = {}
    track_rows: list[tuple[int, int, str]] = []
    indexed_rows: list[tuple[int, int, int, int, int]] = []
    for mode, stream_index, stream_id, duration_ms, channel, audio_id in rows:
        key = (channel, audio_id)
        track_id = track_ids.get(key)
        if track_id is None:
            track_id = len(track_rows) + 1
            track_ids[key] = track_id
            track_rows.append((track_id, CHANNEL_CODES[channel], audio_id))
        indexed_rows.append((mode, stream_index, stream_id, duration_ms, track_id))
    with sqlite3.connect(output) as db:
        db.executescript(
            """
            PRAGMA journal_mode=OFF;
            PRAGMA synchronous=OFF;
            CREATE TABLE meta(key TEXT PRIMARY KEY, value TEXT);
            CREATE TABLE tracks(
                id INTEGER PRIMARY KEY,
                channel INTEGER NOT NULL,
                audio_id TEXT NOT NULL
            );
            CREATE TABLE wave_tracks(
                mode INTEGER NOT NULL,
                stream_index INTEGER NOT NULL,
                stream_id INTEGER NOT NULL,
                duration_ms INTEGER NOT NULL,
                track_id INTEGER NOT NULL,
                PRIMARY KEY(mode,stream_index,stream_id,duration_ms,track_id)
            ) WITHOUT ROWID;
            """
        )
        db.executemany(
            "INSERT INTO tracks(id,channel,audio_id) VALUES(?,?,?)",
            track_rows,
        )
        db.executemany(
            "INSERT OR IGNORE INTO wave_tracks"
            "(mode,stream_index,stream_id,duration_ms,track_id) "
            "VALUES(?,?,?,?,?)",
            indexed_rows,
        )
        db.execute("INSERT INTO meta(key,value) VALUES('version','1')")
        db.execute(
            "INSERT INTO meta(key,value) VALUES('stream_mask',?)",
            (str(STREAM_MASK),),
        )
        db.commit()


def build(engine_root: Path, output: Path) -> dict[str, Any]:
    started = time.time()
    rows: set[tuple[int, int, int, int, str, str]] = set()
    additions = {
        "music": collect_music(engine_root, rows),
        "radio": collect_simple(engine_root, "radio/tracks.sqlite", "radio", rows),
        "npc": collect_simple(engine_root, "npc/fingerprints.sqlite", "npc", rows),
        "police": collect_police(engine_root, rows),
    }
    write_database(output, rows)
    counts = Counter(row[4] for row in rows)
    return {
        "output": str(output),
        "bytes": output.stat().st_size,
        "rows": len(rows),
        "channels": dict(sorted(counts.items())),
        "added": additions,
        "seconds": round(time.time() - started, 2),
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
        / "wave-map.sqlite",
    )
    args = parser.parse_args()
    print(json.dumps(build(args.engine_root, args.output), ensure_ascii=False, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
