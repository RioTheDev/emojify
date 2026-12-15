#!/usr/bin/env python3
"""Download the CLDR annotation XMLs used to bake localized emoji data."""

import argparse
import sys
import urllib.error
import urllib.request
from pathlib import Path

from create_emoji_list import LANGUAGES

ROOT = Path(__file__).resolve().parent
CLDR_RELEASE = "release-49"
EMOJI_VERSION = "17.0"
CLDR_BASE_URL = (
    f"https://raw.githubusercontent.com/unicode-org/cldr/{CLDR_RELEASE}/common"
)
EMOJI_TEST_URL = (
    f"https://www.unicode.org/Public/{EMOJI_VERSION}.0/emoji/emoji-test.txt"
)


def download(url: str, destination: Path, force: bool) -> None:
    if destination.exists() and not force:
        print(f"Skip (exists): {destination}")
        return
    destination.parent.mkdir(parents=True, exist_ok=True)
    print(f"Downloading {url} -> {destination}")
    try:
        with urllib.request.urlopen(url) as response:
            destination.write_bytes(response.read())
    except urllib.error.URLError as error:
        raise SystemExit(f"Failed to download {url}: {error}") from error


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--force", action="store_true", help="Re-download existing files"
    )
    args = parser.parse_args()

    annotations_dir = ROOT / "cldr" / "annotations"
    derived_dir = ROOT / "cldr" / "annotations-derived"

    for kind, destination_dir in (
        ("annotations", annotations_dir),
        ("annotationsDerived", derived_dir),
    ):
        for code, _ in LANGUAGES:
            url = f"{CLDR_BASE_URL}/{kind}/{code}.xml"
            download(url, destination_dir / f"{code}.xml", args.force)

    download(EMOJI_TEST_URL, ROOT / "emoji-test.txt", args.force)


if __name__ == "__main__":
    sys.exit(main())
