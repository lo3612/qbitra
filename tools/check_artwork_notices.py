#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 lo3612
"""Check the reviewed artwork inventory; optionally render its offline notice.

This does not infer licenses or approve newly added artwork. Update the reviewed
manifest and evidence explicitly when resources change. No network is used.
"""

import argparse
import hashlib
import json
from pathlib import Path
import re
import tarfile
import xml.etree.ElementTree as ET


ROOT = Path(__file__).resolve().parents[1]
DIRECTORY = ROOT / "third_party/artwork"


def digest(data):
    return hashlib.sha256(data).hexdigest()


def resources():
    result = {}
    for name in ("src/icons/icons.qrc", "src/remote/qbitra_branding.qrc"):
        path = ROOT / name
        for group in ET.parse(path).getroot().findall("qresource"):
            for item in group.findall("file"):
                source = (path.parent / item.text).resolve().relative_to(ROOT).as_posix()
                alias = ":" + group.get("prefix", "/").rstrip("/") + "/" + item.get("alias", item.text)
                result.setdefault(source, []).append(alias)
    rc = ROOT / "src/remote/qbitra.rc"
    for name in re.findall(r'^\s*\S+\s+ICON\s+"([^"]+)"', rc.read_text(encoding="utf-8"), re.MULTILINE):
        source = (rc.parent / name).resolve().relative_to(ROOT).as_posix()
        result.setdefault(source, []).append("Windows executable ICON resource")
    return {key: sorted(value) for key, value in sorted(result.items())}


def render(manifest):
    parts = [
        "Qbitra artwork attribution and collected license texts\n",
        "Reviewed snapshot: " + manifest["review_date"] + "\n",
        "Upstream qBittorrent baseline: " + manifest["upstream_commit"] + "\n",
        "This is an artwork inventory and collected notice document, not release clearance.\n"
        "All packaged artwork is listed, including resources hidden in the current UI.\n"
        "Original upstream AUTHORS is retained. Historical names are mapped below.\n"
        "Unresolved origins and license versions are stated explicitly; no blanket\n"
        "GPL grant or attribution to lo3612 is asserted for third-party artwork.\n"
        "See artwork-manifest.json and README.md for evidence and reproduction.\n",
    ]
    for key, family in manifest["families"].items():
        parts.append("\n" + "=" * 72 + "\n" + family["name"] + "\n")
        parts.append("Recorded terms: " + family["license"] + "\n")
        parts.append("Attribution: " + family["attribution"] + "\n")
        parts.append("Evidence and limits: " + family["evidence"] + "\n")
        parts.append("Scope note: " + family["pending"] + "\n")
        parts.append("Packaged files:\n")
        for entry in manifest["files"]:
            if entry["family"] == key:
                line = "  " + entry["path"]
                if entry.get("historical_name"):
                    line += " (AUTHORS name: " + entry["historical_name"] + ")"
                parts.append(line + "\n")
                if entry.get("note"):
                    parts.append("    " + entry["note"] + "\n")
        for name in family["texts"]:
            if name in manifest["text_sources"]:
                source = manifest["text_sources"][name]
                parts.append("\nText status: " + source["status"] + "\n")
                parts.append("Text source: " + source["url"] + "\n")
            parts.append("\n--- Retained text: " + name + " ---\n")
            parts.append((ROOT / name).read_text(encoding="utf-8"))
            parts.append("\n--- End retained text ---\n")
    return "".join(parts).encode("utf-8")


def check(manifest, flag_archive=None):
    actual = resources()
    recorded = {entry["path"]: entry["resources"] for entry in manifest["files"]}
    if len(recorded) != len(manifest["files"]) or recorded != actual:
        raise ValueError("Packaged artwork paths/aliases differ from the reviewed manifest")
    for entry in manifest["files"] + manifest["evidence_files"]:
        if digest((ROOT / entry["path"]).read_bytes()) != entry["sha256"]:
            raise ValueError("Reviewed file changed: " + entry["path"])
    for entry in manifest["files"]:
        if entry["family"] not in manifest["families"]:
            raise ValueError("Unknown artwork family: " + entry["family"])
    audit = json.loads((DIRECTORY / "geometry-audit.json").read_text(encoding="utf-8"))
    targets = [entry["target"] for entry in audit["files"]]
    expected = {entry["path"] for entry in manifest["files"]
                if entry["family"] not in {"flags", "qbt-logo", "qbitra-branding"}}
    if len(targets) != len(set(targets)) or set(targets) != expected:
        raise ValueError("Current geometry/source-reference inventory is incomplete or duplicated")
    evidence = {entry["path"] for entry in manifest["evidence_files"]}
    if "third_party/artwork/geometry-audit.json" not in evidence:
        raise ValueError("Source-reference records are not covered by reviewed evidence hashes")
    for entry in audit["files"]:
        if entry["mode"] != "generated-ico" and entry.get("source_file") and entry["source_file"] not in evidence:
            raise ValueError("Unreviewed source-reference file: " + entry["source_file"])
    if flag_archive:
        archive = Path(flag_archive)
        source = manifest["flag_source"]
        if digest(archive.read_bytes()) != source["archive_sha256"]:
            raise ValueError("flag-icons source archive differs from the reviewed archive")
        with tarfile.open(archive) as bundle:
            for entry in manifest["files"]:
                if entry["family"] == "flags":
                    name = source["archive_root"] + "/flags/4x3/" + Path(entry["path"]).name
                    if digest(bundle.extractfile(name).read()) != entry["sha256"]:
                        raise ValueError("flag-icons source mismatch: " + entry["path"])
            license_text = bundle.extractfile(source["archive_root"] + "/LICENSE").read()
            if license_text != (DIRECTORY / "flag-icons-MIT.txt").read_bytes():
                raise ValueError("flag-icons license differs from source archive")


def sync_notices(manifest, write=False):
    """Keep both distributed copies byte-identical to the sole renderer."""
    expected = render(manifest)
    notices = (DIRECTORY / "ARTWORK_NOTICES.txt",
               ROOT / "LICENSES/LicenseRef-Artwork-Notices.txt")
    for notice in notices:
        if write:
            notice.write_bytes(expected)
        elif notice.read_bytes() != expected:
            raise ValueError(f"{notice.relative_to(ROOT).as_posix()} does not match the reviewed inputs")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--write-notices", action="store_true", help="Render notices after checking reviewed inputs")
    parser.add_argument("--flag-archive", help="Additionally compare flags and license with the reviewed source tar.gz")
    args = parser.parse_args()
    manifest = json.loads((DIRECTORY / "artwork-manifest.json").read_text(encoding="utf-8"))
    try:
        check(manifest, args.flag_archive)
        sync_notices(manifest, write=args.write_notices)
    except (OSError, ValueError, KeyError, ET.ParseError, tarfile.TarError) as error:
        parser.exit(1, str(error) + "\n")
    print(f"Artwork snapshot matches: {len(manifest['files'])} files; "
          f"{sum(len(entry['resources']) for entry in manifest['files'])} resource entries. "
          "Historical provenance limits remain recorded; this is not release clearance.")


if __name__ == "__main__":
    main()
