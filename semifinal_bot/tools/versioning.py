"""Copy and compare self-contained semifinal C++ strategy versions."""

from __future__ import annotations

import argparse
import json
import re
import shutil
from pathlib import Path, PurePosixPath, PureWindowsPath


SOURCE_SUFFIXES = {".cpp", ".cc", ".cxx", ".hpp", ".h"}
BOT_ROOT = Path(__file__).resolve().parents[1]


def version_name(name: str) -> bool:
    return bool(re.fullmatch(r"v[0-9]+|latest", name))


def strategy_data_file(version: Path, name: str) -> Path:
    """Locate a data header in current and legacy version layouts."""
    if Path(name).name != name or not name.endswith(".hpp"):
        raise ValueError(f"Invalid strategy data filename: {name!r}")
    locations = [version / "data" / name, version / name]
    matches = [path for path in locations if path.is_file()]
    if len(matches) != 1:
        raise ValueError(f"Expected one {name} in {version}, found {len(matches)}")
    return matches[0]


def relocate_manifest(manifest: dict, old: str, new: str) -> dict:
    """Retarget version-local compile units while preserving shared paths."""
    result = dict(manifest)

    def relocate(value: str) -> str:
        if not isinstance(value, str) or not value or "\\" in value:
            raise ValueError(f"Invalid source path in submission manifest: {value!r}")
        path = PurePosixPath(value)
        if path.is_absolute() or PureWindowsPath(value).drive or ".." in path.parts or not path.parts:
            raise ValueError(f"Unsafe source path in submission manifest: {value}")
        return str(PurePosixPath(new, *path.parts[1:])) if path.parts and path.parts[0] == old else value

    result["entrypoint"] = relocate(manifest["entrypoint"])
    if "sources" in manifest:
        result["sources"] = [relocate(value) for value in manifest["sources"]]
    return result


def copy_version(source: Path, target: Path, *, exist_ok: bool = False) -> None:
    """Copy a version and rewrite its manifest and versioned include guards."""
    if not version_name(source.name) or not version_name(target.name):
        raise ValueError("Expected latest or v followed by a number")
    if "latest" in (source.name, target.name) and exist_ok:
        raise ValueError("Cannot overwrite latest or an existing snapshot")
    if source.resolve() == target.resolve():
        raise ValueError("Source and target versions must differ")
    manifest = json.loads((source / "submission.json").read_text(encoding="utf-8"))
    manifest = relocate_manifest(manifest, source.name, target.name)
    if exist_ok and target.exists():
        source_files = {path.relative_to(source) for path in source.rglob("*") if path.is_file()}
        extra_files = sorted(path.relative_to(target).as_posix() for path in target.rglob("*")
                             if path.is_file() and path.relative_to(target) not in source_files)
        if extra_files:
            raise ValueError(f"Existing target contains unexpected files: {', '.join(extra_files)}")
    shutil.copytree(source, target, dirs_exist_ok=exist_ok)
    manifest_path = target / "submission.json"
    manifest_path.write_text(json.dumps(manifest, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    old_guard = "ZCY_SEMIFINAL_" + source.name.upper() + "_"
    new_guard = "ZCY_SEMIFINAL_" + target.name.upper() + "_"
    for path in target.rglob("*.hpp"):
        content = path.read_text(encoding="utf-8")
        updated = content.replace(old_guard, new_guard)
        if updated != content:
            path.write_text(updated, encoding="utf-8")


def changed_sources(first: Path, second: Path, *, exclude: set[str] | None = None) -> list[str]:
    """List changed C++ files, ignoring only version-specific include guards."""
    excluded = exclude or set()

    def snapshot(directory: Path) -> dict[str, bytes]:
        result = {}
        guard = ("ZCY_SEMIFINAL_" + directory.name.upper() + "_").encode()
        for path in directory.rglob("*"):
            if path.is_file() and path.suffix in SOURCE_SUFFIXES and path.name not in excluded:
                result[path.relative_to(directory).as_posix()] = path.read_bytes().replace(
                    guard, b"ZCY_SEMIFINAL_VERSION_"
                )
        return result

    before, after = snapshot(first), snapshot(second)
    return sorted(name for name in before.keys() | after.keys() if before.get(name) != after.get(name))


def snapshot_latest(root: Path) -> Path:
    """Save exactly the next version without modifying the working tree in latest."""
    versions = [int(p.name[1:]) for p in root.iterdir()
                if p.is_dir() and re.fullmatch(r"v[0-9]+", p.name)]
    if not versions or not (root / "latest" / "submission.json").is_file():
        raise ValueError("Initialize latest from a completed baseline tournament first")
    previous = root / f"v{max(versions)}"
    if not (previous / "submission.json").is_file():
        raise ValueError(f"Unfinished snapshot: {previous}")
    if not changed_sources(previous, root / "latest"):
        raise ValueError("No strategy changes since the previous snapshot")
    destination = root / f"v{max(versions)+1}"
    copy_version(root / "latest", destination)
    return destination


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, default=BOT_ROOT, help="Directory containing version folders")
    commands = parser.add_subparsers(dest="command", required=True)
    commands.add_parser("snapshot", help="Preserve latest as the next numbered version")
    copy_parser = commands.add_parser("copy", help="Create a new version without overwriting an existing one")
    copy_parser.add_argument("source", help="Existing version, for example v99")
    copy_parser.add_argument("target", help="New version, for example v100")
    args = parser.parse_args()
    if args.command == "snapshot":
        try:
            print(snapshot_latest(args.root).name)
        except (FileNotFoundError, FileExistsError, ValueError) as exc:
            parser.error(str(exc))
        return
    if not version_name(args.source) or not version_name(args.target):
        parser.error("Expected latest or v followed by a number")
    if args.source == args.target:
        parser.error("Source and target versions must differ")
    try:
        copy_version(args.root / args.source, args.root / args.target)
    except (FileNotFoundError, FileExistsError, ValueError) as exc:
        parser.error(str(exc))
    print(f"Created {args.root / args.target} from {args.root / args.source}")


if __name__ == "__main__":
    main()
