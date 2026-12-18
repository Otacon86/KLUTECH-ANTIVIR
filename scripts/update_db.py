#!/usr/bin/env python3
"""Build KAV databases from local ClamAV CVD files."""

from contextlib import contextmanager
from datetime import date
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

if __package__:
    from .convert_ndb import convert_ndb_files
    from .filter_db import (
        EXTENDED_HDB_FILENAME,
        EXTENDED_NDB_FILENAME,
        build_extended_database,
    )
else:
    from convert_ndb import convert_ndb_files
    from filter_db import (
        EXTENDED_HDB_FILENAME,
        EXTENDED_NDB_FILENAME,
        build_extended_database,
    )


ROOT = Path(__file__).resolve().parents[1]
CLAMAV_DIR = ROOT / "CLAMAV"
VIRENDB_DIR = ROOT / "VIRENDB"
DOS_OUTPUT_NAME = "KAVDOS.DAT"
TEST_DOS_OUTPUT_NAME = "TESTDOS.DAT"
MINI_OUTPUT_NAME = "KAVWMINI.DAT"
EXTENDED_HDB_NAME = "KAVEXT.HDB"
EXTENDED_NDB_NAME = "KAVEXT.NDB"
MAX_DOS_SIGNATURES = 4096
MAX_DOS_DATABASE_BYTES = 262_144
MAX_TEST_DOS_DATABASE_BYTES = 1_363_148
MAX_MINI_DATABASE_BYTES = 1_228_800


def find_clamav_tool(name: str) -> str:
    executable = shutil.which(name)
    if executable:
        return executable
    executable = shutil.which(name + ".exe")
    if executable:
        return executable

    roots = [
        os.environ.get("CLAMAV_HOME"),
        os.environ.get("ProgramFiles"),
        os.environ.get("ProgramFiles(x86)"),
        r"C:\ClamAV",
    ]
    for root in roots:
        if not root:
            continue
        candidates = [
            Path(root) / name,
            Path(root) / (name + ".exe"),
            Path(root) / "bin" / name,
            Path(root) / "bin" / (name + ".exe"),
            Path(root) / "ClamAV" / name,
            Path(root) / "ClamAV" / (name + ".exe"),
            Path(root) / "ClamAV" / "bin" / name,
            Path(root) / "ClamAV" / "bin" / (name + ".exe"),
        ]
        for candidate in candidates:
            if candidate.is_file():
                return str(candidate)
    raise RuntimeError(
        f"{name} was not found; install ClamAV and add its bin directory "
        "to PATH or set CLAMAV_HOME"
    )


def find_cvd_files() -> list:
    if not CLAMAV_DIR.is_dir():
        return []
    
    # Custom sort key: daily.* files come before main.* files
    def custom_sort_key(database: Path):
        name_lower = database.name.lower()
        if "daily" in name_lower:
            # Priority 0 for 'daily'
            return (0, name_lower)
        # Priority 1 for all other files
        return (1, name_lower)

    files = [
        database
        for database in CLAMAV_DIR.iterdir()
        if database.is_file() and (database.suffix.lower() == ".cvd" or database.suffix.lower() == ".cld")
    ]
    return sorted(files, key=custom_sort_key)


@contextmanager
def unpack_cvd_files(sigtool: str, databases: list):
    with tempfile.TemporaryDirectory(prefix="kav-clamav-") as temporary_directory:
        temporary_root = Path(temporary_directory)
        ndb_files = []
        hdb_files = []
        for index, database in enumerate(databases, 1):
            unpacked = temporary_root / f"cvd{index:04d}"
            unpacked.mkdir()
            result = subprocess.run(
                [sigtool, f"--unpack={database}"],
                cwd=str(unpacked),
                check=False,
            )
            if result.returncode != 0:
                raise RuntimeError(
                    f"sigtool failed to unpack {database} "
                    f"(exit code {result.returncode})"
                )
            ndb_files.extend(sorted(unpacked.rglob("*.ndb")))
            hdb_files.extend(sorted(unpacked.rglob("*.hdb")))
        if not ndb_files and not hdb_files:
            raise RuntimeError(
                f"sigtool did not extract any .ndb or .hdb files from "
                f"{CLAMAV_DIR}"
            )
        yield ndb_files, hdb_files


def main() -> int:
    if sys.version_info < (3, 8):
        raise RuntimeError("Python 3.8 or newer is required")

    VIRENDB_DIR.mkdir(parents=True, exist_ok=True)
    CLAMAV_DIR.mkdir(parents=True, exist_ok=True)
    databases = find_cvd_files()
    if not databases:
        raise RuntimeError(
            f"No .cvd files found in {CLAMAV_DIR}. Copy main.cvd and/or "
            "daily.cvd (or another .cvd file) into that folder."
        )

    sigtool = find_clamav_tool("sigtool")
    print(f"Processing {len(databases)} local CVD file(s) from {CLAMAV_DIR}...")
    database_date = date.today().isoformat()
    with unpack_cvd_files(sigtool, databases) as (ndb_files, hdb_files):
        if not ndb_files:
            raise RuntimeError(
                "No NDB files were extracted; KAVDOS.DAT, TESTDOS.DAT and "
                "KAVWMINI.DAT cannot be regenerated."
            )
        with tempfile.TemporaryDirectory(
            prefix="kavdb-", dir=str(VIRENDB_DIR)
        ) as temporary_directory:
            staging = Path(temporary_directory)
            extended_staging = staging / "EXT"
            extended_hdb_count, extended_ndb_count = (
                build_extended_database(
                    ndb_files, hdb_files, extended_staging
                )
            )
            dos_staging = staging / DOS_OUTPUT_NAME
            test_dos_staging = staging / TEST_DOS_OUTPUT_NAME
            mini_staging = staging / MINI_OUTPUT_NAME
            dos_converted, dos_skipped = convert_ndb_files(
                ndb_files,
                dos_staging,
                max_signatures=MAX_DOS_SIGNATURES,
                database_date=database_date,
                max_output_bytes=MAX_DOS_DATABASE_BYTES,
            )
            dos_size = dos_staging.stat().st_size
            if dos_size > MAX_DOS_DATABASE_BYTES:
                raise RuntimeError(
                    f"{DOS_OUTPUT_NAME} exceeds "
                    f"{MAX_DOS_DATABASE_BYTES} bytes"
                )
            test_dos_converted, test_dos_skipped = convert_ndb_files(
                ndb_files,
                test_dos_staging,
                max_signatures=None,
                database_date=database_date,
                max_output_bytes=MAX_TEST_DOS_DATABASE_BYTES,
                dos_only=True,
            )
            test_dos_size = test_dos_staging.stat().st_size
            if test_dos_size > MAX_TEST_DOS_DATABASE_BYTES:
                raise RuntimeError(
                    f"{TEST_DOS_OUTPUT_NAME} exceeds "
                    f"{MAX_TEST_DOS_DATABASE_BYTES} bytes"
                )
            mini_converted, mini_skipped = convert_ndb_files(
                ndb_files,
                mini_staging,
                max_signatures=None,
                database_date=database_date,
                max_output_bytes=MAX_MINI_DATABASE_BYTES,
            )
            mini_size = mini_staging.stat().st_size
            if mini_size > MAX_MINI_DATABASE_BYTES:
                raise RuntimeError(
                    f"{MINI_OUTPUT_NAME} exceeds "
                    f"{MAX_MINI_DATABASE_BYTES} bytes"
                )

            extended_outputs = (
                (EXTENDED_HDB_FILENAME, EXTENDED_HDB_NAME),
                (EXTENDED_NDB_FILENAME, EXTENDED_NDB_NAME),
            )
            for source_name, output_name in extended_outputs:
                source = extended_staging / source_name
                destination = VIRENDB_DIR / output_name
                if source.is_file():
                    os.replace(str(source), str(destination))
                elif destination.exists():
                    destination.unlink()
            os.replace(str(dos_staging), str(VIRENDB_DIR / DOS_OUTPUT_NAME))
            os.replace(
                str(test_dos_staging),
                str(VIRENDB_DIR / TEST_DOS_OUTPUT_NAME),
            )
            os.replace(
                str(mini_staging), str(VIRENDB_DIR / MINI_OUTPUT_NAME)
            )

    for legacy_name in ("KAVDB.DAT", "KAVHDB.HDB", "KAVNDB.NDB"):
        legacy_path = VIRENDB_DIR / legacy_name
        if legacy_path.exists():
            legacy_path.unlink()

    print(
        f"Created {VIRENDB_DIR / EXTENDED_HDB_NAME} "
        f"({extended_hdb_count} HDB file(s)) and "
        f"{VIRENDB_DIR / EXTENDED_NDB_NAME} "
        f"({extended_ndb_count} NDB file(s))."
    )
    print(
        f"Created {VIRENDB_DIR / DOS_OUTPUT_NAME} with {dos_converted} "
        f"signatures; skipped {dos_skipped} unsupported or over-limit rows; "
        f"{dos_size} of {MAX_DOS_DATABASE_BYTES} bytes."
    )
    print(
        f"Created {VIRENDB_DIR / TEST_DOS_OUTPUT_NAME} with "
        f"{test_dos_converted} signatures; skipped {test_dos_skipped} "
        f"unsupported or over-limit rows; {test_dos_size} of "
        f"{MAX_TEST_DOS_DATABASE_BYTES} bytes."
    )
    print(
        f"Created {VIRENDB_DIR / MINI_OUTPUT_NAME} with {mini_converted} "
        f"signatures; skipped {mini_skipped} unsupported or over-limit rows; "
        f"{mini_size} of {MAX_MINI_DATABASE_BYTES} bytes."
    )
    print(f"Database date: {database_date}")
    print(f"Output directory: {VIRENDB_DIR}")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, UnicodeError, ValueError, RuntimeError) as error:
        print(f"Database update failed: {error}", file=sys.stderr)
        sys.exit(1)