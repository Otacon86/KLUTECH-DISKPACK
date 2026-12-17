#!/usr/bin/env python3
"""Erstellt ein Release-ZIP mit Dateien aus bin/ (ohne bin/-Ordner) und README.md."""

from __future__ import annotations

import argparse
import datetime as dt
import os
import re
import subprocess
import sys
import zipfile
from pathlib import Path


ZIP_ENTRY_DT = dt.datetime(1986, 5, 28, 1, 31, 0)


def sanitize_version(raw: str) -> str:
    cleaned = re.sub(r"[^A-Za-z0-9._-]+", "-", raw.strip())
    cleaned = cleaned.strip("-.")
    return cleaned if cleaned else "dev"


def detect_version(explicit_version: str | None, repo_root: Path) -> str:
    if explicit_version:
        return sanitize_version(explicit_version)

    env_ver = os.environ.get("KDP_RELEASE_VERSION") or os.environ.get("RELEASE_VERSION")
    if env_ver:
        return sanitize_version(env_ver)

    try:
        res = subprocess.run(
            ["git", "describe", "--tags", "--always", "--dirty"],
            cwd=repo_root,
            capture_output=True,
            text=True,
            check=False,
        )
        if res.returncode == 0 and res.stdout.strip():
            return sanitize_version(res.stdout.strip())
    except OSError:
        pass

    return "v0.2701"


def collect_release_files(repo_root: Path) -> tuple[list[tuple[Path, str]], int]:
    items: list[tuple[Path, str]] = []
    bin_dir = repo_root / "bin"
    bin_count = 0

    if bin_dir.is_dir():
        for root_str, _, filenames in os.walk(bin_dir):
            root = Path(root_str)
            for fname in sorted(filenames):
                full = root / fname
                if full.is_file():
                    arc_name = full.relative_to(bin_dir).as_posix()
                    items.append((full, arc_name))
                    bin_count += 1

    readme_path = repo_root / "README.md"
    if readme_path.is_file():
        items.append((readme_path, "README.md"))

    return items, bin_count


def make_zipinfo(arc_name: str, stamp: dt.datetime) -> zipfile.ZipInfo:
    info = zipfile.ZipInfo(
        filename=arc_name,
        date_time=(stamp.year, stamp.month, stamp.day, stamp.hour, stamp.minute, stamp.second),
    )
    info.compress_type = zipfile.ZIP_DEFLATED
    info.create_system = 0
    return info


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Erstellt ein Release-ZIP (Inhalt aus bin/ ohne Ordner + README.md)."
    )
    parser.add_argument("--version", "-v", help="Versionskennung, z. B. v0.2612.14")
    parser.add_argument("--output-dir", "-o", default="releases", help="Zielordner (Standard: releases)")
    args = parser.parse_args()

    repo_root = Path(__file__).resolve().parent.parent
    releases_dir = (repo_root / args.output_dir).resolve()
    releases_dir.mkdir(parents=True, exist_ok=True)

    version = detect_version(args.version, repo_root)
    zip_name = f"KLUTECH-DiskPack-{version}.zip"
    zip_full = releases_dir / zip_name

    files, bin_count = collect_release_files(repo_root)
    if not files:
        print("FEHLER: Weder Dateien in bin/ noch README.md gefunden.")
        return 1

    if bin_count == 0:
        print("WARNUNG: Keine Dateien in bin/ gefunden – ZIP enthaelt nur README.md.")

    if zip_full.exists():
        zip_full.unlink()

    with zipfile.ZipFile(zip_full, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9) as zf:
        for full_path, arc_name in files:
            info = make_zipinfo(arc_name, ZIP_ENTRY_DT)
            with full_path.open("rb") as src_fp:
                zf.writestr(info, src_fp.read())

    ts = ZIP_ENTRY_DT.replace(tzinfo=dt.timezone.utc).timestamp()
    os.utime(zip_full, (ts, ts))

    size_bytes = zip_full.stat().st_size
    print(
        f"OK: Release erstellt -> {zip_full} ({size_bytes} Bytes, "
        f"{len(files)} Datei(en), Datum: 28.05.1986 01:31:00)"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())