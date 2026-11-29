"""Prepare archived opponents for the local simulator."""

from __future__ import annotations

import json
import os
import shutil
import subprocess
import tempfile
import zipfile
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass
from pathlib import Path, PurePosixPath

ROOT = Path(__file__).resolve().parents[1]


@dataclass(frozen=True)
class PackagedOpponent:
    directory: Path
    entrypoint: str


def _safe_package_files(archive: zipfile.ZipFile, names: set[str]) -> list[str]:
    selected = []
    for name in sorted(names):
        relative = PurePosixPath(name)
        if relative.is_absolute() or ".." in relative.parts or "\\" in name:
            raise ValueError(f"unsafe path in opponent package: {name!r}")
        if name not in archive.namelist():
            raise ValueError(f"opponent package is missing {name}")
        selected.append(name)
    return selected


def unpack_python_opponent(path: Path, directory: Path) -> PackagedOpponent:
    from seedcup.server.evaluation_manifest import manifest

    with zipfile.ZipFile(path) as archive:
        names = {entry.filename for entry in archive.infolist() if not entry.is_dir()}
        spec = manifest(archive.read("submission.json"), names)
        if spec["runtime"] != "python":
            raise ValueError(f"expected a Python self-play package: {path}")
        archive.extractall(directory, _safe_package_files(archive, names))
    entrypoint = spec["entrypoint"]
    if spec["class"]:
        entrypoint += f":{spec['class']}"
    return PackagedOpponent(directory, entrypoint)


def _package_sources(archive: zipfile.ZipFile) -> tuple[dict, list[str]]:
    manifest = json.loads(archive.read("submission.json"))
    if manifest.get("runtime") != "cpp":
        raise ValueError("only archived C++ bots can be used as league opponents")
    entrypoint = manifest.get("entrypoint")
    sources = manifest.get("sources")
    if not isinstance(entrypoint, str) or not isinstance(sources, list) or not sources:
        raise ValueError("C++ opponent manifest requires an entrypoint and sources list")
    names = {entrypoint, *sources}
    names.update(
        name for name in archive.namelist()
        if Path(name).suffix.lower() in {".h", ".hpp", ".hh", ".cc", ".cpp", ".cxx"}
    )
    return manifest, _safe_package_files(archive, names)


def _signature(archive: zipfile.ZipFile, names: list[str]) -> str:
    details = [
        (name, archive.getinfo(name).CRC, archive.getinfo(name).file_size)
        for name in names
    ]
    return json.dumps(details, separators=(",", ":"))


def _compile_one(archive_path: Path, compiler_path: str, binary: Path, signature: str) -> None:
    with zipfile.ZipFile(archive_path) as archive:
        manifest, names = _package_sources(archive)
        with tempfile.TemporaryDirectory(prefix="sources_", dir=binary.parent) as temporary:
            source_root = Path(temporary)
            for name in names:
                destination = source_root.joinpath(*PurePosixPath(name).parts)
                destination.parent.mkdir(parents=True, exist_ok=True)
                destination.write_bytes(archive.read(name))
            source_files = [manifest["entrypoint"], *manifest["sources"]]
            command = [
                compiler_path,
                "-std=c++17",
                "-O2",
                *[str(source_root.joinpath(*PurePosixPath(name).parts)) for name in source_files],
                "-o",
                str(binary),
            ]
            print(f"Compiling opponent {archive_path.stem} ...", flush=True)
            try:
                result = subprocess.run(
                    command,
                    cwd=source_root,
                    capture_output=True,
                    text=True,
                    encoding="utf-8",
                    errors="replace",
                    timeout=300,
                )
            except subprocess.TimeoutExpired as exc:
                raise RuntimeError(f"compiling {archive_path.name} exceeded 300 seconds") from exc
            if result.returncode != 0:
                raise RuntimeError(
                    f"compiling {archive_path.name} failed:\n{result.stderr[-6000:]}"
                )
        metadata = {"signature": signature, "binary": binary.name}
        (binary.parent / "build.json").write_text(json.dumps(metadata, indent=2), encoding="utf-8")


def compile_opponents(archives: list[Path], compiler: str, cache_dir: Path, workers: int = 1) -> list[dict]:
    compiler_path = shutil.which(compiler)
    if compiler_path is None and Path(compiler).is_file():
        compiler_path = str(Path(compiler).resolve())
    if compiler_path is None:
        raise SystemExit(f"C++ compiler not found: {compiler}. Install MinGW-w64 or pass --compiler.")

    cache_dir.mkdir(parents=True, exist_ok=True)
    cached: dict[str, Path] = {}
    for metadata_path in cache_dir.glob("build_*/build.json"):
        try:
            metadata = json.loads(metadata_path.read_text(encoding="utf-8"))
            binary = metadata_path.parent / metadata["binary"]
            if binary.is_file():
                cached[metadata["signature"]] = binary
        except (OSError, KeyError, json.JSONDecodeError):
            continue

    output = []
    builds = []
    for archive_path in archives:
        archive_path = archive_path.resolve()
        with zipfile.ZipFile(archive_path) as archive:
            _, names = _package_sources(archive)
            signature = _signature(archive, names)
        binary = cached.get(signature)
        if binary is None:
            build_dir = Path(tempfile.mkdtemp(prefix="build_", dir=cache_dir))
            binary = build_dir / ("bot.exe" if os.name == "nt" else "bot")
            cached[signature] = binary
            builds.append((archive_path, compiler_path, binary, signature))
        output.append({
            "name": archive_path.stem,
            "archive": str(archive_path),
            "executable": str(binary.resolve()),
        })

    with ThreadPoolExecutor(max_workers=workers) as pool:
        futures = [pool.submit(_compile_one, *job) for job in builds]
        for future in futures:
            future.result()
    if not output:
        raise SystemExit("no C++ opponent archives were found")
    unique_binaries = len({opponent["executable"] for opponent in output})
    print(f"Opponent pool ready: {len(output)} archives, {unique_binaries} distinct binaries.", flush=True)
    return output


def default_archives() -> list[Path]:
    archive_root = ROOT / "league_training" / "opponents" / "archives"
    archives = list(archive_root.glob("*.zip"))
    archives.extend(ROOT.glob("smith_seedcup*.zip"))
    archives.extend((ROOT / "ladder_bot" / "packages").glob("*.zip"))
    return sorted(path for path in archives if path.is_file())
