#!/usr/bin/env python3
"""Generate Shields endpoint badge data for the README."""

from __future__ import annotations

import json
import os
import re
import subprocess
import urllib.error
import urllib.parse
import urllib.request
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
BADGE_DIR = ROOT / "badges"
AUR_PACKAGE = os.environ.get("AUR_PACKAGE", "disco-parrot-git")


def write_badge(name: str, label: str, message: str, color: str) -> None:
    BADGE_DIR.mkdir(parents=True, exist_ok=True)
    badge = {
        "schemaVersion": 1,
        "label": label,
        "message": message,
        "color": color,
    }
    (BADGE_DIR / f"{name}.json").write_text(
        json.dumps(badge, indent=2) + "\n", encoding="utf-8"
    )


def get_version() -> tuple[str, str]:
    tags = subprocess.run(
        ["git", "tag", "--merged", "HEAD", "--sort=-v:refname"],
        cwd=ROOT,
        check=False,
        capture_output=True,
        text=True,
    )
    if tags.returncode == 0:
        latest = next(
            (line.strip() for line in tags.stdout.splitlines() if line.strip()),
            None,
        )
        if latest:
            return latest, "blue"

    commit = subprocess.run(
        ["git", "rev-parse", "--short", "HEAD"],
        cwd=ROOT,
        check=False,
        capture_output=True,
        text=True,
    )
    if commit.returncode == 0 and commit.stdout.strip():
        return commit.stdout.strip(), "lightgrey"
    return "unknown", "lightgrey"


def get_aur_status() -> tuple[str, str]:
    query = urllib.parse.urlencode({"arg[]": AUR_PACKAGE})
    request = urllib.request.Request(
        f"https://aur.archlinux.org/rpc/v5/info?{query}",
        headers={"User-Agent": "disco-parrot-badge-updater"},
    )
    try:
        with urllib.request.urlopen(request, timeout=15) as response:
            payload = json.load(response)
    except (OSError, ValueError, urllib.error.URLError):
        return "unavailable", "lightgrey"

    if not payload.get("resultcount"):
        return "not found", "red"

    try:
        package = payload["results"][0]
        version = str(package["Version"])
    except (KeyError, IndexError, TypeError):
        return "unavailable", "lightgrey"

    color = "blue" if package.get("OutOfDate") is None else "orange"
    return version, color


def get_license() -> tuple[str, str]:
    try:
        text = (ROOT / "LICENSE").read_text(encoding="utf-8")
    except OSError:
        return "none", "lightgrey"

    patterns = [
        (r"\bMIT License\b", "MIT"),
        (r"\bApache License\b[\s\S]*\bVersion 2\.0\b", "Apache-2.0"),
        (r"\bGNU GENERAL PUBLIC LICENSE\b[\s\S]*\bVersion 3\b", "GPL-3.0"),
        (r"\bGNU GENERAL PUBLIC LICENSE\b[\s\S]*\bVersion 2\b", "GPL-2.0"),
        (r"\bBSD 3-Clause License\b", "BSD-3-Clause"),
        (r"\bBSD 2-Clause License\b", "BSD-2-Clause"),
        (r"\bISC License\b", "ISC"),
    ]
    for pattern, identifier in patterns:
        if re.search(pattern, text, flags=re.IGNORECASE):
            return identifier, "green"
    return "NOASSERTION", "lightgrey"


def main() -> None:
    version, version_color = get_version()
    aur_version, aur_color = get_aur_status()
    license_name, license_color = get_license()

    write_badge("version", "version", version, version_color)
    write_badge("aur", "AUR", aur_version, aur_color)
    write_badge("license", "license", license_name, license_color)


if __name__ == "__main__":
    main()
