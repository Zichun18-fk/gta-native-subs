"""Validate a Veyra-LocalizationPlus or GTA6Subtitles GameSub engine."""
from __future__ import annotations

import json
from pathlib import Path
import sys


DEFAULT_ROOT = Path(r"D:\GTA6_xbox\GTA6Subtitles-0.3.0")


def main() -> int:
    root = Path(sys.argv[1]) if len(sys.argv) > 1 else DEFAULT_ROOT
    engine = root / "GameSub"
    manifest = engine / "resources.json"
    native_compat = engine / "app" / "gamesub" / "gamesub_compat.dll"
    bridge = root / "Bridge" / "worker.py"
    python = engine / "runtime" / "python.exe"

    required = [manifest, native_compat, engine / "app"]
    missing = [str(path) for path in required if not path.exists()]
    if missing:
        print("Missing files:", file=sys.stderr)
        for path in missing:
            print(f"  {path}", file=sys.stderr)
        return 1

    data = json.loads(manifest.read_text("utf-8-sig"))
    rows = data.get("resources")
    if not isinstance(rows, list) or not rows:
        print("No subtitle resources in GameSub/resources.json", file=sys.stderr)
        return 1

    installed: list[str] = []
    problems: list[str] = []
    if bridge.is_file() and not python.is_file():
        problems.append(f"Python fallback bridge requires {python}")

    for row in rows:
        resource_id = row.get("id", "<unknown>")
        enabled = bool(row.get("enabled"))
        declared: list[str] = []
        for key in (
            "database",
            "config",
            "index",
            "track_index",
            "templates",
            "spectral_templates",
            "conversations",
            "police_metadata",
            "police_reset_audio",
        ):
            relative = row.get(key)
            if isinstance(relative, str):
                declared.append(relative)
                if not (engine / relative).is_file():
                    problems.append(f"{resource_id}: missing {relative}")
        subtitles = row.get("subtitles")
        if isinstance(subtitles, dict):
            relative = subtitles.get("zh-Hans") or subtitles.get("default")
            if isinstance(relative, str):
                declared.append(relative)
                if not (engine / relative).is_file():
                    problems.append(f"{resource_id}: missing {relative}")
        if declared and enabled:
            installed.append(resource_id)

    print(f"Engine: {root}")
    print(f"Native compat: {native_compat}")
    if not bridge.is_file():
        print("Fallback bridge: not required (native path available)")
    print("Ready:", ", ".join(installed) if installed else "<none>")
    if problems:
        print("Problems:", file=sys.stderr)
        for problem in problems:
            print(f"  {problem}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

