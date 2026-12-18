#!/usr/bin/env python3
"""Filter compact NDB inputs or merge unfiltered HDB/NDB databases."""

import argparse
import os
from pathlib import Path
import shutil
import sys
import tempfile
from typing import Tuple


EXTENDED_HDB_FILENAME = "KAVHDB.HDB"
EXTENDED_NDB_FILENAME = "KAVNDB.NDB"


def filter_ndb(source: Path, destination: Path) -> Tuple[int, int]:
    kept = 0
    skipped = 0
    destination.parent.mkdir(parents=True, exist_ok=True)
    with source.open("r", encoding="ascii", errors="strict", newline="") as src:
        with destination.open("w", encoding="ascii", newline="") as dst:
            for number, line in enumerate(src, 1):
                stripped = line.rstrip("\r\n")
                if not stripped or stripped.startswith("#"):
                    dst.write(line)
                    continue
                fields = stripped.split(":", 3)
                if len(fields) < 4:
                    raise ValueError(f"{source}:{number}: malformed NDB row")
                try:
                    target = int(fields[1], 10)
                except ValueError as exc:
                    raise ValueError(
                        f"{source}:{number}: invalid TargetType"
                    ) from exc
                if target in (0, 1):
                    dst.write(line)
                    kept += 1
                else:
                    skipped += 1
    return kept, skipped


def _merge_database_files(sources, destination: Path) -> int:
    merged = 0
    ended_with_newline = True
    with destination.open("wb") as output:
        for source in sorted(sources, key=lambda path: str(path).lower()):
            if not source.is_file():
                raise ValueError(f"database file does not exist: {source}")
            with source.open("rb") as input_file:
                first_byte = input_file.read(1)
                if not first_byte:
                    continue
                if merged and not ended_with_newline:
                    output.write(b"\n")
                output.write(first_byte)
                shutil.copyfileobj(input_file, output, 1024 * 1024)
                input_file.seek(-1, os.SEEK_END)
                ended_with_newline = input_file.read(1) == b"\n"
                merged += 1
    return merged


def build_extended_database(ndb_sources, hdb_sources, output_dir: Path):
    ndb_sources = tuple(Path(source) for source in ndb_sources)
    hdb_sources = tuple(Path(source) for source in hdb_sources)
    if not ndb_sources and not hdb_sources:
        raise ValueError("no HDB or NDB files were provided")
    for source in ndb_sources:
        if source.suffix.lower() != ".ndb":
            raise ValueError(f"{source}: input must be an .ndb file")
    for source in hdb_sources:
        if source.suffix.lower() != ".hdb":
            raise ValueError(f"{source}: input must be an .hdb file")

    output_dir = Path(output_dir)
    output_dir.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(
        prefix="kavext-", dir=str(output_dir.parent)
    ) as temporary_directory:
        staging = Path(temporary_directory)
        staged_hdb = staging / EXTENDED_HDB_FILENAME
        staged_ndb = staging / EXTENDED_NDB_FILENAME
        merged_hdb = _merge_database_files(hdb_sources, staged_hdb)
        merged_ndb = _merge_database_files(ndb_sources, staged_ndb)
        if not merged_hdb and not merged_ndb:
            raise ValueError("HDB and NDB inputs contain no database data")

        hdb_destination = output_dir / EXTENDED_HDB_FILENAME
        ndb_destination = output_dir / EXTENDED_NDB_FILENAME
        if merged_hdb:
            os.replace(str(staged_hdb), str(hdb_destination))
        elif hdb_destination.exists():
            hdb_destination.unlink()
        if merged_ndb:
            os.replace(str(staged_ndb), str(ndb_destination))
        elif ndb_destination.exists():
            ndb_destination.unlink()
    return merged_hdb, merged_ndb


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("input_dir", type=Path)
    parser.add_argument("output_dir", type=Path)
    parser.add_argument(
        "--extended",
        action="store_true",
        help="merge all HDB/NDB records unchanged into 8.3-named files",
    )
    args = parser.parse_args()
    source_root = args.input_dir.resolve()
    output_root = args.output_dir.resolve()
    if not source_root.is_dir():
        parser.error(f"input directory does not exist: {source_root}")
    if source_root == output_root or source_root in output_root.parents:
        parser.error("output directory must be outside the input directory")

    if args.extended:
        ndb_sources = sorted(source_root.rglob("*.ndb"))
        hdb_sources = sorted(source_root.rglob("*.hdb"))
        hdb_count, ndb_count = build_extended_database(
            ndb_sources, hdb_sources, output_root
        )
        print(
            f"Merged {hdb_count} HDB and {ndb_count} NDB file(s) without "
            "filtering their records."
        )
        return 0

    ndb_kept = 0
    ndb_skipped = 0
    hdb_copied = 0
    for source in sorted(source_root.rglob("*")):
        if not source.is_file():
            continue
        suffix = source.suffix.lower()
        if suffix not in (".hdb", ".ndb"):
            continue
        destination = output_root / source.relative_to(source_root)
        if suffix == ".hdb":
            destination.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(source, destination)
            hdb_copied += 1
        else:
            kept, skipped = filter_ndb(source, destination)
            ndb_kept += kept
            ndb_skipped += skipped
    print(
        f"Copied {hdb_copied} HDB files; kept {ndb_kept} NDB rows; "
        f"skipped {ndb_skipped} NDB rows."
    )
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, UnicodeError, ValueError) as error:
        print(error, file=sys.stderr)
        sys.exit(1)
