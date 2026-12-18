"""Compile and package the requested semifinal strategies."""

from __future__ import annotations

import argparse
import json
import re
import shutil
import subprocess
import zipfile
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT.parent / ".local" / "semifinal" / "build"


def build(version: str) -> None:
    BUILD.mkdir(parents=True, exist_ok=True)
    compiler = shutil.which("g++")
    if compiler is None:
        raise SystemExit("g++ was not found")
    manifest_path = ROOT / version / "submission.json"
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    sources = [manifest["entrypoint"], *manifest.get("sources", [])]
    executable = BUILD / f"{version}.exe"
    subprocess.run(
        [compiler, "-std=c++17", "-O2", "-Wall", "-Wextra", "-pedantic",
         *(str(ROOT / path) for path in sources), "-o", str(executable)],
        check=True,
    )
    archive = BUILD / f"semifinal-{version}.zip"
    files = [ROOT / "common" / "picojson.h"]
    if version in {"v0", "v1"}:
        files.append(ROOT / "common" / "bot.hpp")
    files.extend(path for path in (ROOT / version).rglob("*")
                 if path.is_file() and path.name != "submission.json")
    with zipfile.ZipFile(archive, "w", zipfile.ZIP_DEFLATED) as package:
        package.write(manifest_path, "submission.json")
        for path in files:
            package.write(path, path.relative_to(ROOT).as_posix())
    with zipfile.ZipFile(archive) as package:
        entries = package.infolist()
        if any(path not in package.namelist() for path in sources):
            raise ValueError("Submission is missing a source named in submission.json")
        if (archive.stat().st_size >= 10_000_000 or len(entries) > 128
                or sum(info.file_size for info in entries) > 32 * 1024 * 1024):
            raise ValueError("Submission exceeds the competition size limits")
    print(f"{version}: executable={executable}, package={archive}, bytes={archive.stat().st_size}")


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("versions", nargs="*", metavar="VERSION")
    available = sorted(
        (path.name for path in ROOT.iterdir() if path.is_dir()
         and re.fullmatch(r"v\d+", path.name)
         and (path / "submission.json").is_file()),
        key=lambda version: int(version[1:]),
    )
    # Keep the most recent numbered release as the default. latest is an
    # explicit local build target, never the submission used by the uploader.
    versions = parser.parse_args().versions or available[-1:]
    if (ROOT / "latest" / "submission.json").is_file():
        available.append("latest")
    if not versions or any(version not in available for version in versions):
        parser.error("available versions: " + ", ".join(available))
    for version in versions:
        build(version)


if __name__ == "__main__":
    main()
