#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 lo3612
"""Verify the complete Windows DLL set against reviewed runtime records."""

import argparse
import hashlib
import json
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]


def verify_runtime_files(runtime, root=ROOT):
    qt = json.loads((root / "third_party/qt/qt-runtime-manifest.json").read_text(encoding="utf-8"))
    windows = json.loads((root / "third_party/windows/runtime-manifest.json").read_text(encoding="utf-8"))
    expected = {entry["path"]: entry for entry in qt["runtime"] + windows["runtime"]}
    actual = {path.relative_to(runtime).as_posix(): path for path in runtime.rglob("*.dll")}
    if actual.keys() != expected.keys():
        raise ValueError(f"DLL inventory differs: missing={sorted(expected.keys() - actual.keys())}; "
                         f"unreviewed={sorted(actual.keys() - expected.keys())}")
    for name, path in actual.items():
        if hashlib.sha256(path.read_bytes()).hexdigest() != expected[name]["sha256"]:
            raise ValueError("DLL differs from its reviewed license record: " + name)
    return qt["runtime"]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--runtime", type=Path, required=True)
    arguments = parser.parse_args()
    try:
        qt = verify_runtime_files(arguments.runtime)
    except (OSError, ValueError, KeyError) as error:
        parser.exit(1, str(error) + "\n")
    print(f"Complete runtime DLL inventory verified against the reviewed manifests ({len(qt)} Qt DLLs).")


if __name__ == "__main__":
    main()
