#!/usr/bin/env python3
"""Convert simple ClamAV NDB patterns to the KAV DAT format."""

import argparse
from datetime import date
import os
from pathlib import Path
import re
import sys
import tempfile
from typing import Iterable, Optional, Tuple

DOS_NAME_PREFIXES = (
    "dos.",
    "win.trojan.dos",
    "com.",
    "boot.",
    "bat.",
    "sys.",
    "eicar",
    "win.virus.dos",
    "legacy.",
)


def _validate_date(source: Path, number: int, value: str) -> None:
    if not re.fullmatch(r"\d{4}-\d{2}-\d{2}", value):
        raise ValueError(f"{source}:{number}: invalid DATE comment")
    try:
        date.fromisoformat(value)
    except ValueError as exc:
        raise ValueError(f"{source}:{number}: invalid DATE comment") from exc


def _is_msdos_signature(name: str, target: int) -> bool:
    lowered = name.lower()
    if any(lowered.startswith(prefix) for prefix in DOS_NAME_PREFIXES):
        return target in (0, 1)
    if ".dos." in lowered or "-dos-" in lowered or "_dos_" in lowered:
        return target in (0, 1)
    return False


def _sanitize_sig_name(name: str, truncate: bool) -> Optional[str]:
    cleaned = name.replace("=", "_").strip()
    if not cleaned:
        return None
    if len(cleaned) >= 32:
        if not truncate:
            return None
        cleaned = cleaned[:31]
    return cleaned


def _extract_hex_pattern(pattern: str) -> Optional[str]:
    candidate = pattern.strip()
    if not candidate:
        return None
    if "??" in candidate or "*" in candidate or "?" in candidate:
        blocks = re.findall(r"[0-9A-Fa-f]{16,}", candidate)
        if not blocks:
            return None
        candidate = max(blocks, key=len)
    if len(candidate) > 128 or len(candidate) % 2 != 0:
        return None
    if re.fullmatch(r"[0-9A-Fa-f]+", candidate) is None:
        return None
    return candidate.upper()


def convert_ndb_files(
    sources: Iterable[Path],
    destination: Path,
    max_signatures: Optional[int] = 256,
    database_date: Optional[str] = None,
    max_output_bytes: Optional[int] = None,
    dos_only: bool = False,
) -> Tuple[int, int]:
    source_files = tuple(Path(source) for source in sources)
    if not source_files:
        raise ValueError("at least one input .ndb file is required")
    if max_signatures is not None and max_signatures < 1:
        raise ValueError("max_signatures must be greater than zero")
    if max_output_bytes is not None and max_output_bytes < 1:
        raise ValueError("max_output_bytes must be greater than zero")
    if database_date is not None:
        _validate_date(destination, 0, database_date)

    for source in source_files:
        if source.resolve() == destination.resolve():
            raise ValueError("input and output files must be different")
        if source.suffix.lower() != ".ndb":
            raise ValueError(f"{source}: input must be an .ndb file")

    destination.parent.mkdir(parents=True, exist_ok=True)
    temporary_path = None
    converted = 0
    skipped = 0
    output_size = 0
    seen_patterns = set()
    temporary_file = tempfile.NamedTemporaryFile(
        mode="w",
        encoding="ascii",
        newline="",
        dir=destination.parent,
        prefix=destination.name + ".",
        suffix=".tmp",
        delete=False,
    )
    temporary_path = Path(temporary_file.name)
    try:
        with temporary_file as output_file:
            if database_date is not None:
                date_line = f"# DATE={database_date}\n"
                if (
                    max_output_bytes is not None
                    and len(date_line) > max_output_bytes
                ):
                    raise ValueError("database header exceeds output size limit")
                output_file.write(date_line)
                output_size += len(date_line)
            for source in source_files:
                with source.open(
                    "r", encoding="ascii", errors="strict", newline=""
                ) as input_file:
                    for number, line in enumerate(input_file, 1):
                        row = line.rstrip("\r\n")
                        if not row:
                            continue
                        if row.startswith("#"):
                            if row.startswith("# DATE="):
                                date_text = row[7:]
                                _validate_date(source, number, date_text)
                                if database_date is None:
                                    date_line = f"# DATE={date_text}\n"
                                    if (
                                        max_output_bytes is not None
                                        and output_size + len(date_line)
                                        > max_output_bytes
                                    ):
                                        raise ValueError(
                                            "database header exceeds output "
                                            "size limit"
                                        )
                                    output_file.write(date_line)
                                    output_size += len(date_line)
                            continue

                        fields = row.split(":")
                        if len(fields) < 4:
                            raise ValueError(
                                f"{source}:{number}: malformed NDB row"
                            )
                        if len(fields) != 4:
                            skipped += 1
                            continue
                        name, target_text, offset, pattern = fields
                        if not re.fullmatch(r"\d+", target_text):
                            raise ValueError(
                                f"{source}:{number}: invalid TargetType"
                            )
                        target = int(target_text, 10)
                        if dos_only:
                            if not _is_msdos_signature(name, target):
                                skipped += 1
                                continue
                            safe_name = _sanitize_sig_name(name, truncate=True)
                        else:
                            if target != 0 or "=" in name:
                                skipped += 1
                                continue
                            safe_name = _sanitize_sig_name(name, truncate=False)

                        hex_pattern = _extract_hex_pattern(pattern)
                        if (
                            safe_name is None
                            or offset not in ("*", "0")
                            or hex_pattern is None
                            or hex_pattern in seen_patterns
                            or (
                                max_signatures is not None
                                and converted >= max_signatures
                            )
                        ):
                            skipped += 1
                            continue

                        signature_line = f"{safe_name}={hex_pattern}\n"
                        if (
                            max_output_bytes is not None
                            and output_size + len(signature_line)
                            > max_output_bytes
                        ):
                            skipped += 1
                            continue
                        output_file.write(signature_line)
                        output_size += len(signature_line)
                        seen_patterns.add(hex_pattern)
                        converted += 1

        if converted == 0:
            raise ValueError(
                f"{source_files[0]}: no compatible signatures to convert"
            )
        os.replace(temporary_path, destination)
    finally:
        if temporary_path.exists():
            temporary_path.unlink()
    return converted, skipped


def convert_ndb(source: Path, destination: Path) -> Tuple[int, int]:
    return convert_ndb_files((source,), destination)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("input_ndb", type=Path)
    parser.add_argument("output_dat", type=Path)
    parser.add_argument("--dos-only", action="store_true")
    args = parser.parse_args()
    if not args.input_ndb.is_file():
        parser.error(f"input file does not exist: {args.input_ndb}")

    converted, skipped = convert_ndb_files(
        (args.input_ndb,), args.output_dat, dos_only=args.dos_only
    )
    print(f"Converted {converted} signatures; skipped {skipped} unsupported rows.")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, UnicodeError, ValueError) as error:
        print(error, file=sys.stderr)
        sys.exit(1)