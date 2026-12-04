#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 lo3612
"""Archive clean Qt source revisions recorded by the installed runtime SBOMs."""

import argparse
from datetime import date
import gzip
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[1]


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--qtbase-source", type=Path, required=True)
    parser.add_argument("--qtsvg-source", type=Path, required=True)
    parser.add_argument("--output", type=Path, default=ROOT.parent / (ROOT.name + "-build") / "corresponding-source")
    arguments = parser.parse_args()
    runtime = json.loads((ROOT / "third_party/qt/qt-runtime-manifest.json").read_text(encoding="utf-8"))
    arguments.output.mkdir(parents=True, exist_ok=True)
    records = []
    for module in ("qtbase", "qtsvg"):
        source = getattr(arguments, module + "_source")
        expected = runtime["sources"][module]["commit"]
        actual = subprocess.check_output(["git", "-C", str(source), "rev-parse", "HEAD"], text=True).strip()
        if actual != expected:
            parser.error(f"{module} revision differs from the runtime SBOM")
        if subprocess.check_output(["git", "-C", str(source), "status", "--porcelain"], text=True).strip():
            parser.error(f"{module} source has local modifications")
        tree = subprocess.check_output(["git", "-C", str(source), "ls-tree", "-r", "HEAD"], text=True)
        if any(line.startswith("160000") for line in tree.splitlines()):
            parser.error(f"{module} has submodules; include their matching sources before archiving")
        name = f"{module}-{expected}.tar.gz"
        target = arguments.output / name
        with tempfile.TemporaryFile() as raw:
            subprocess.run(["git", "-C", str(source), "archive", "--format=tar",
                            f"--prefix={module}-{expected}/", "HEAD"], stdout=raw, check=True)
            raw.seek(0)
            with target.open("wb") as output, gzip.GzipFile(filename="", fileobj=output, mode="wb", mtime=0) as compressed:
                shutil.copyfileobj(raw, compressed)
        records.append({"module": module, "commit": expected, "archive": name,
                        "repository": runtime["sources"][module]["source"].split("@")[0],
                        "sha256": digest(target), "selected_module_license": "LGPL-3.0-only"})
    materials = []
    for name in ("config_qtbase.opt.txt", "config_qtbase.summary.txt"):
        source = ROOT / "third_party/qt" / name
        shutil.copy2(source, arguments.output / name)
        materials.append({"file": name, "sha256": digest(source)})
    recipe = ROOT / "doc/qt-source-build.md"
    shutil.copy2(recipe, arguments.output / recipe.name)
    materials.append({"file": recipe.name, "sha256": digest(recipe)})
    report = {"schema": 1, "recorded_date": date.today().isoformat(), "sources": records,
              "build_materials": materials, "runtime_manifest_sha256": digest(ROOT / "third_party/qt/qt-runtime-manifest.json"),
              "basis": "Git source archives from clean trees at the installed SBOM source commits. Upstream export rules omit Git housekeeping files and expand .tag metadata. Qt DLL/source relationships are recorded by the SBOM and checked separately by the runtime provenance verifier.",
              "limits": "This preparation does not claim byte-for-byte QtBase build reproduction or recover the original installer. Third-party licenses inside each module remain applicable."}
    (ROOT / "third_party/qt/source-delivery.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8", newline="\n")
    shutil.copy2(ROOT / "third_party/qt/source-delivery.json", arguments.output / "source-delivery.json")
    print(f"Prepared {len(records)} Qt source archives and {len(materials)} build-material records in {arguments.output}")


if __name__ == "__main__":
    main()
