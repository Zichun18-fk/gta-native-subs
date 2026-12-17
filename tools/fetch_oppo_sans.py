"""Fetch the official OPPO Sans package and install only the three UI faces.

The font files are not part of GTA Native Subs. They are downloaded directly
from OPPO's public distribution URL on the user's machine.
"""
from __future__ import annotations

import argparse
from pathlib import Path, PurePosixPath
import shutil
import sys
import tempfile
import urllib.request
import zipfile


OFFICIAL_URL = "https://coloros-website-cn.allawnfs.com/font/OPPOSans3.0.zip"
OFFICIAL_REFERER = "https://www.coloros.com/article/A00000050/"
USER_AGENT = (
    "Mozilla/5.0 (Windows NT 10.0; Win64; x64) "
    "AppleWebKit/537.36 Chrome/131.0 Safari/537.36"
)
FONT_NAMES = (
    "OPPOSans-Regular.ttf",
    "OPPOSans-Medium.ttf",
    "OPPOSans-Bold.ttf",
)


def download_archive(target: Path) -> None:
    request = urllib.request.Request(
        OFFICIAL_URL,
        headers={"User-Agent": USER_AGENT, "Referer": OFFICIAL_REFERER},
    )
    with urllib.request.urlopen(request, timeout=120) as response:
        with target.open("wb") as output:
            shutil.copyfileobj(response, output, length=1024 * 1024)


def extract_fonts(archive_path: Path, output: Path, force: bool) -> list[Path]:
    destination = output.resolve()
    destination.mkdir(parents=True, exist_ok=True)
    wanted = {name.lower(): name for name in FONT_NAMES}
    extracted: list[Path] = []
    with zipfile.ZipFile(archive_path) as archive:
        matches: dict[str, zipfile.ZipInfo] = {}
        for info in archive.infolist():
            base_name = PurePosixPath(info.filename).name.lower()
            if base_name in wanted and not info.is_dir():
                matches[base_name] = info
        missing = sorted(set(wanted) - set(matches))
        if missing:
            raise RuntimeError(
                "Archive is missing expected fonts: " + ", ".join(missing)
            )
        for key, exact_name in wanted.items():
            target = destination / exact_name
            if target.is_file() and not force:
                extracted.append(target)
                continue
            with archive.open(matches[key]) as source, target.open("wb") as output_file:
                shutil.copyfileobj(source, output_file)
            extracted.append(target)
    return extracted


def main() -> int:
    repo_root = Path(__file__).resolve().parent.parent
    parser = argparse.ArgumentParser(
        description="Download OPPO Sans from OPPO and install it for GTA Native Subs."
    )
    parser.add_argument(
        "--output",
        type=Path,
        default=repo_root / "build" / "dist" / "gtasubs-data" / "fonts",
        help="destination folder for the three TTF files",
    )
    parser.add_argument(
        "--zip",
        dest="zip_path",
        type=Path,
        help="use an already downloaded official OPPOSans3.0.zip",
    )
    parser.add_argument(
        "--force",
        action="store_true",
        help="replace existing TTF files in the output folder",
    )
    args = parser.parse_args()

    if args.zip_path is not None:
        archive_path = args.zip_path.resolve()
        if not archive_path.is_file():
            parser.error(f"ZIP file not found: {archive_path}")
        files = extract_fonts(archive_path, args.output, args.force)
    else:
        with tempfile.TemporaryDirectory(prefix="gtasubs-oppo-") as temp_dir:
            archive_path = Path(temp_dir) / "OPPOSans3.0.zip"
            print("Downloading official OPPO Sans package...")
            download_archive(archive_path)
            files = extract_fonts(archive_path, args.output, args.force)

    for file in files:
        print(f"Installed: {file}")
    print(
        "OPPO Sans is (c) OPPO and is governed by OPPO's font license. "
        "Do not redistribute these TTF files; each user should fetch them "
        "from OPPO's official page: " + OFFICIAL_REFERER
    )
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except Exception as error:
        print(f"Error: {error}", file=sys.stderr)
        raise SystemExit(1)
