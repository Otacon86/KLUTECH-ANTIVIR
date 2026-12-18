#!/usr/bin/env python3
# -*- coding: cp1252 -*-
"""
make_release.py - Erstellt ein Release-ZIP fuer KLUTECH-ANTIVIR.

Verwendbarkeit:
    python scripts\\make_release.py [--version X.YZZZ] [--skip-build] [--keep-dates]

Standard-Version: 0.2701
Fester ZIP-Timestamp: 1986-05-28 01:31:00 (es sei denn --keep-dates)
"""

import argparse
import zipfile
import subprocess
import sys
from pathlib import Path
from datetime import datetime

DEFAULT_VERSION = "0.2701"
RELEASE_DIR = "Releases"
FIXED_DATE_TIME = (1986, 5, 28, 1, 31, 0)

# Pfade, die in das Release-ZIP aufgenommen werden
INCLUDE_PATHS = [
    "BIN",
    "virendb",
    "README.md",
    "README.TXT",
    "LICENSE",
]

# Ordner/Dateien, die innerhalb der inkludierten Pfade ausgeschlossen werden
EXCLUDE_NAMES = {"OBJ", ".git", "DEBUG.TXT"}


def parse_args():
    parser = argparse.ArgumentParser(
        description="Erstellt ein Release-ZIP fuer KLUTECH-ANTIVIR."
    )
    parser.add_argument(
        "--version",
        default=DEFAULT_VERSION,
        help="Versionsnummer (Standard: %(default)s)",
    )
    parser.add_argument(
        "--skip-build",
        action="store_true",
        help="Build-Schritte ueberspringen",
    )
    parser.add_argument(
        "--keep-dates",
        action="store_true",
        help="Originale Datei-Zeitstempel im ZIP beibehalten",
    )
    return parser.parse_args()


def run_build(build_bat):
    """
    Fuehrt eine .bat Build-Datei aus.
    Gibt True bei Erfolg zurueck, False bei Fehler.
    """
    print("Starte Build: {}".format(build_bat))
    result = subprocess.run(["cmd", "/c", build_bat])
    if result.returncode != 0:
        print(
            "FEHLER: Build {} fehlgeschlagen (Exit-Code {})".format(
                build_bat, result.returncode
            )
        )
        return False
    print("Build {} erfolgreich.".format(build_bat))
    return True


def get_date_time(path, keep_dates):
    """
    Gibt das date_time Tuple fuer zipfile.ZipInfo zurueck.
    Bei keep_dates=True: Originaler Datei-Zeitstempel.
    Sonst: fixer Timestamp 1986-05-28 01:31:00.
    """
    if keep_dates:
        ts = path.stat().st_mtime
        dt = datetime.fromtimestamp(ts)
        return (dt.year, dt.month, dt.day, dt.hour, dt.minute, dt.second)
    return FIXED_DATE_TIME


def add_path_to_zip(zf, path, arcname, keep_dates):
    """
    Fuegt eine Datei oder einen Ordner rekursiv zum ZIP hinzu.
    Excluierte Namen (OBJ, .git, DEBUG.TXT) werden ausgelassen.
    """
    if path.is_dir():
        # Verzeichniseintrag mit abschließendem Slash
        dir_arcname = arcname + "/"
        dt = get_date_time(path, keep_dates)
        info = zipfile.ZipInfo(filename=dir_arcname, date_time=dt)
        info.compress_type = zipfile.ZIP_DEFLATED
        info.external_attr = 0o40775 << 16  # Verzeichnis
        zf.writestr(info, b"")
        for child in sorted(path.iterdir()):
            if child.name in EXCLUDE_NAMES:
                continue
            child_arcname = dir_arcname + child.name
            add_path_to_zip(zf, child, child_arcname, keep_dates)
    else:
        dt = get_date_time(path, keep_dates)
        info = zipfile.ZipInfo(filename=arcname, date_time=dt)
        info.compress_type = zipfile.ZIP_DEFLATED
        info.external_attr = 0o100644 << 16  # Datei
        with open(path, "rb") as f:
            zf.writestr(info, f.read())


def main():
    args = parse_args()
    version = args.version
    skip_build = args.skip_build
    keep_dates = args.keep_dates

    root = Path(".").resolve()

    # Optional: Builds ausfuehren
    if not skip_build:
        build_bats = ["build_dos.bat", "build_w9x.bat", "build_w2k.bat"]
        for bat in build_bats:
            if not run_build(bat):
                print("Abbruch wegen Build-Fehler.")
                sys.exit(1)

    # Release-Verzeichnis erstellen
    release_dir = root / RELEASE_DIR
    release_dir.mkdir(parents=True, exist_ok=True)

    zip_name = "KLUTECH-ANTIVIR-{}.zip".format(version)
    zip_path = release_dir / zip_name

    print("Erstelle Release-ZIP: {}".format(zip_path))

    with zipfile.ZipFile(zip_path, "w", zipfile.ZIP_DEFLATED) as zf:
        for include in INCLUDE_PATHS:
            p = root / include
            if not p.exists():
                print("WARNUNG: Pfad nicht gefunden, uebersprungen: {}".format(include))
                continue
            add_path_to_zip(zf, p, include, keep_dates)

    print("Release erstellt: {}".format(zip_path))


if __name__ == "__main__":
    main()