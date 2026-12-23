#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 lo3612
"""Assemble the Windows/source ZIPs with fixed Qt corresponding-source artifacts."""

import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys
import zipfile

# -I 不加载当前目录；只显式加载受版本控制的同目录工具。
sys.path.insert(0, str(Path(__file__).resolve().parent))
from check_release_sbom import validate_release_sbom
from verify_runtime_licenses import verify_runtime_files


ROOT = Path(__file__).resolve().parents[1]
VERSION_SUFFIX = re.compile(
    r'set\s*\(\s*QBITRA_VERSION_SUFFIX\s+"([^"]*)"(?:\s+CACHE\s+STRING\s+"[^"]*")?\s*\)')


def source_version(configuration):
    """Read the project version plus the configured suffix (plain or cache form)."""
    version = re.search(r'project\(Qbitra VERSION ([0-9.]+)', configuration).group(1)
    suffix = VERSION_SUFFIX.search(configuration)
    if suffix is None:
        raise ValueError("CMakeLists.txt has no QBITRA_VERSION_SUFFIX setting")
    return version + suffix.group(1)


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def development_only_marker(runtime):
    if (runtime / "dev-only.json").exists():
        return "dev-only.json is present"
    manifest_path = runtime / "package-manifest.json"
    if manifest_path.is_file():
        try:
            manifest = json.loads(manifest_path.read_text(encoding="utf-8-sig"))
        except (UnicodeDecodeError, json.JSONDecodeError):
            manifest = None
        files = manifest.get("files") if isinstance(manifest, dict) else None
        if isinstance(files, list) and any(
                isinstance(entry, dict) and entry.get("path") == "dev-only.json" for entry in files):
            return "package-manifest.json lists dev-only.json"
    build_info_path = runtime / "build-info.json"
    if build_info_path.is_file():
        try:
            build_info = json.loads(build_info_path.read_text(encoding="utf-8-sig"))
        except (UnicodeDecodeError, json.JSONDecodeError):
            build_info = None
        if isinstance(build_info, dict) and build_info.get("developmentOnly") is True:
            return "build-info.json marks developmentOnly"
    return None


def archive(path, directory, names):
    with zipfile.ZipFile(path, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9) as output:
        for name in sorted(names):
            entry = zipfile.ZipInfo(name, date_time=(2026, 11, 25, 0, 0, 0))
            entry.compress_type = zipfile.ZIP_DEFLATED
            entry.external_attr = 0o100644 << 16
            output.writestr(entry, (directory / name).read_bytes())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--runtime", type=Path, required=True)
    parser.add_argument("--sources", type=Path, default=ROOT.parent / (ROOT.name + "-build") / "corresponding-source")
    parser.add_argument("--output", type=Path, default=ROOT.parent / (ROOT.name + "-build") / "delivery")
    arguments = parser.parse_args()
    problems = validate_release_sbom(ROOT)
    if problems:
        parser.error("Release SBOM/resources are inconsistent:\n" + "\n".join(problems))
    marker = development_only_marker(arguments.runtime)
    if marker:
        parser.error("Development-only deployment is not redistributable (dev-only.json marker): " + marker)
    verify_runtime_files(arguments.runtime)
    subprocess.run([str((arguments.runtime / "Qbitra.exe").resolve()), "--verify-license-bundle",
                    str(arguments.runtime.resolve())], check=True)
    delivery_path = ROOT / "third_party/qt/source-delivery.json"
    delivery = json.loads(delivery_path.read_text(encoding="utf-8"))
    qt_manifest = ROOT / "third_party/qt/qt-runtime-manifest.json"
    if digest(qt_manifest) != delivery["runtime_manifest_sha256"]:
        parser.error("Qt source delivery refers to another runtime snapshot")
    records = [{"file": entry["archive"], "sha256": entry["sha256"]} for entry in delivery["sources"]]
    records += delivery["build_materials"]
    records.append({"file": "source-delivery.json", "sha256": digest(delivery_path)})
    for entry in records:
        if digest(arguments.sources / entry["file"]) != entry["sha256"]:
            parser.error("Corresponding source/build material changed: " + entry["file"])
    configuration = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
    version = source_version(configuration)
    build_info = json.loads((arguments.runtime / "build-info.json").read_text(encoding="utf-8-sig"))
    manifest = json.loads((arguments.runtime / "package-manifest.json").read_text(encoding="utf-8-sig"))
    if build_info["version"] != version or manifest["version"] != version:
        parser.error("Runtime and source versions differ; deploy the matching build before packaging")
    source_sbom = ROOT / "Qbitra.spdx.json"
    runtime_sbom = arguments.runtime / "Qbitra.spdx.json"
    if not source_sbom.is_file():
        parser.error("Source tree is missing the release SBOM: Qbitra.spdx.json")
    if not runtime_sbom.is_file():
        parser.error("Deployed package is missing the release SBOM: Qbitra.spdx.json")
    if runtime_sbom.read_bytes() != source_sbom.read_bytes():
        parser.error("Deployed Qbitra.spdx.json differs from the source tree; deploy the matching build")
    if not any(entry.get("path") == "Qbitra.spdx.json" for entry in manifest["files"]):
        parser.error("Deployed package manifest does not cover Qbitra.spdx.json")
    for entry in manifest["files"]:
        if digest(arguments.runtime / entry["path"]) != entry["sha256"]:
            parser.error("Runtime changed after deployment: " + entry["path"])
    arguments.output.mkdir(parents=True, exist_ok=True)
    names = {"AUTHORS", "COPYING", "COPYING.GPLv2", "COPYING.GPLv3", "CMakeLists.txt",
             "Qbitra.spdx.json",
             "README.md", "REUSE.toml", ".gitattributes", ".gitignore",
             "THIRD_PARTY_NOTICES.md"}
    for directory in ("cmake", "LICENSES", "src", "third_party", "tests"):
        names.update(path.relative_to(ROOT).as_posix() for path in (ROOT / directory).rglob("*")
                     if path.is_file() and "__pycache__" not in path.parts
                     and path.suffix not in {".pyc", ".qm", ".obj", ".o", ".dll", ".exe", ".log"})
    names.update(path.relative_to(ROOT).as_posix() for path in (ROOT / "doc/images").rglob("*.png") if path.is_file())
    names.update(path.relative_to(ROOT).as_posix() for path in (ROOT / "doc").glob("*.md") if path.is_file())
    names.update("tools/" + name for name in (
        "bootstrap-qtsvg.ps1", "build.ps1", "check_artwork_notices.py", "check_artwork_geometry.py", "check_release_sbom.py", "collect_qt_notices.py",
        "deploy-remote.ps1", "generate-app-icon.cjs", "package_release.py", "prepare_qt_sources.py",
        "verify_qt_runtime_provenance.py", "verify_runtime_licenses.py"))
    archive(arguments.output / f"Qbitra-{version}-source.zip", ROOT, names)
    binary_files = {path.relative_to(arguments.runtime).as_posix() for path in arguments.runtime.rglob("*") if path.is_file()}
    archive(arguments.output / f"Qbitra-{version}-windows-x64.zip", arguments.runtime, binary_files)
    for entry in records:
        source = arguments.sources / entry["file"]
        target = arguments.output / entry["file"]
        if source.resolve() != target.resolve():
            shutil.copy2(source, target)
    copied = {entry["file"] for entry in records}
    copied.update({f"Qbitra-{version}-source.zip", f"Qbitra-{version}-windows-x64.zip"})
    sums = "".join(f"{digest(arguments.output / name)}  {name}\n" for name in sorted(copied))
    (arguments.output / "SHA256SUMS").write_text(sums, encoding="utf-8", newline="\n")
    print(f"Release delivery assembled: {len(names)} source files, {len(binary_files)} runtime files; {len(copied)} checked artifacts.")


if __name__ == "__main__":
    main()
