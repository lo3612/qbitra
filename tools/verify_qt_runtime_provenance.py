#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 lo3612
"""Reconcile this Windows Qt runtime with its installed SBOMs without editing DLLs.

The PE transformation is a narrowly scoped reconstruction of the observed
pre-signing bytes, not an Authenticode digest algorithm or signature verifier.
Windows verifies signatures separately. Original archive/source reproducibility
is outside the scope of this check.
"""

import argparse
import hashlib
import json
from pathlib import Path
import shutil
import struct
import subprocess
import sys

# -I 不加载工作目录；只显式加载受版本控制的同目录工具。
sys.path.insert(0, str(Path(__file__).resolve().parent))
from collect_qt_notices import read_tag_value
from verify_runtime_licenses import verify_runtime_files


ROOT = Path(__file__).resolve().parents[1]


def digest(data, algorithm="sha256"):
    return hashlib.new(algorithm, data).hexdigest()


def signing_fields_removed(data):
    """Handle only PE32+ AMD64 with a certificate table appended at EOF."""
    if len(data) < 64 or data[:2] != b"MZ":
        raise ValueError("Not a DOS/PE image")
    pe = struct.unpack_from("<I", data, 0x3c)[0]
    if pe < 64 or pe + 24 > len(data) or data[pe:pe + 4] != b"PE\0\0":
        raise ValueError("Invalid PE header")
    machine, sections = struct.unpack_from("<HH", data, pe + 4)
    optional_size = struct.unpack_from("<H", data, pe + 20)[0]
    optional = pe + 24
    if machine != 0x8664 or optional_size < 152 or optional + optional_size > len(data):
        raise ValueError("Expected complete AMD64 optional header")
    if struct.unpack_from("<H", data, optional)[0] != 0x20b:
        raise ValueError("Only PE32+ is supported")
    directory_count = struct.unpack_from("<I", data, optional + 108)[0]
    if directory_count < 5 or 112 + directory_count * 8 > optional_size:
        raise ValueError("Incomplete PE data directories")
    checksum_offset = optional + 64
    security_offset = optional + 112 + 4 * 8
    certificate_offset, certificate_size = struct.unpack_from("<II", data, security_offset)
    section_table = optional + optional_size
    section_end = section_table + 40 * sections
    if not sections or section_end > len(data):
        raise ValueError("Incomplete PE section table")
    for index in range(sections):
        size, start = struct.unpack_from("<II", data, section_table + index * 40 + 16)
        if size:
            section_end = max(section_end, start + size)
    if (certificate_size < 8 or certificate_offset < section_end
            or certificate_offset % 8 or certificate_offset + certificate_size != len(data)):
        raise ValueError("Expected a non-overlapping certificate table at EOF")
    position = certificate_offset
    while position < len(data):
        if position + 8 > len(data):
            raise ValueError("Truncated WIN_CERTIFICATE")
        length, revision, kind = struct.unpack_from("<IHH", data, position)
        if length < 8 or revision != 0x200 or kind != 2 or position + length > len(data):
            raise ValueError("Unsupported WIN_CERTIFICATE record")
        position += (length + 7) & ~7
    if position != len(data):
        raise ValueError("Invalid certificate-table alignment")
    reconstructed = bytearray(data[:certificate_offset])
    reconstructed[checksum_offset:checksum_offset + 4] = bytes(4)
    reconstructed[security_offset:security_offset + 8] = bytes(8)
    return bytes(reconstructed), {
        "certificate_offset": certificate_offset,
        "certificate_size": certificate_size,
        "checksum_offset": checksum_offset,
        "original_checksum": struct.unpack_from("<I", data, checksum_offset)[0],
        "security_directory_offset": security_offset,
    }


def signatures(paths):
    # JSON is passed over stdin as data, never interpolated into PowerShell code.
    script = r"""
$ErrorActionPreference = 'Stop'
[Console]::InputEncoding = [System.Text.UTF8Encoding]::new($false)
[Console]::OutputEncoding = [System.Text.UTF8Encoding]::new($false)
$taskPaths = [Console]::In.ReadToEnd() | ConvertFrom-Json
$taskResults = @(foreach ($taskPath in $taskPaths) {
    $taskSignature = Get-AuthenticodeSignature -LiteralPath $taskPath
    [pscustomobject]@{
        status = $taskSignature.Status.ToString()
        subject = $taskSignature.SignerCertificate.Subject
        thumbprint = $taskSignature.SignerCertificate.Thumbprint
        timestamp_subject = $taskSignature.TimeStamperCertificate.Subject
        file_version = (Get-Item -LiteralPath $taskPath).VersionInfo.FileVersion
    }
})
ConvertTo-Json -InputObject $taskResults -Depth 4 -Compress
"""
    output = subprocess.check_output(
        [shutil.which("pwsh") or "powershell.exe", "-NoProfile", "-NonInteractive", "-Command", script],
        input=json.dumps([str(path.resolve()) for path in paths]), encoding="utf-8")
    result = json.loads(output)
    if len(result) != len(paths):
        raise ValueError("Incomplete Windows signature results")
    return result


def collect(args):
    manifest_path = ROOT / "third_party/qt/qt-runtime-manifest.json"
    manifest_bytes = manifest_path.read_bytes()
    manifest = json.loads(manifest_bytes)
    roots = {"qtbase": args.qt_root, "qtsvg": args.svg_root}
    sbom_files = {}
    for module, source in manifest["sources"].items():
        path = roots[module] / "sbom" / source["sbom"]
        data = path.read_bytes()
        if digest(data) != source["sbom_sha256"]:
            raise ValueError("Installed SBOM differs from reviewed manifest")
        sbom = json.loads(data) if path.suffix == ".json" else read_tag_value(path)
        sbom_files[module] = {entry["fileName"].removeprefix("./"): entry for entry in sbom["files"]}
    # Extra CRT files have their own reviewed records; unknown DLLs still fail.
    verify_runtime_files(args.runtime)
    signed_paths = [args.runtime / entry["path"] for entry in manifest["runtime"]
                    if entry["module"] == "qtbase"]
    signature_records = iter(signatures(signed_paths))
    records = []
    for entry in manifest["runtime"]:
        relative = entry["path"]
        installed_relative = ("plugins/" if "/" in relative else "bin/") + relative
        data = (args.runtime / relative).read_bytes()
        installed = (roots[entry["module"]] / installed_relative).read_bytes()
        if data != installed or digest(data) != entry["sha256"]:
            raise ValueError("Runtime bytes changed: " + relative)
        sbom_file = sbom_files[entry["module"]][installed_relative]
        expected_sha1 = next(c["checksumValue"] for c in sbom_file["checksums"] if c["algorithm"] == "SHA1")
        if expected_sha1 != entry["sbom_sha1"]:
            raise ValueError("Recorded SBOM hash changed: " + relative)
        record = {"path": relative, "module": entry["module"], "sha256": digest(data),
                  "installed_sha256": digest(installed), "raw_sha1": digest(data, "sha1"),
                  "sbom_sha1": expected_sha1}
        if entry["module"] == "qtbase":
            unsigned, fields = signing_fields_removed(data)
            signature = next(signature_records)
            if signature["status"] != "Valid" or "O=The QT Company Oy" not in (signature["subject"] or ""):
                raise ValueError("Expected valid Qt Company signature: " + relative)
            if digest(unsigned, "sha1") != expected_sha1:
                raise ValueError("Signing-field reconstruction does not match SBOM: " + relative)
            record.update(pe_fields=fields, authenticode=signature,
                          reconstructed_sha1=digest(unsigned, "sha1"),
                          result="matches_sbom_after_signing_field_reconstruction")
        elif digest(data, "sha1") == expected_sha1:
            record["result"] = "matches_sbom_without_transformation"
        else:
            raise ValueError("Unexpected unaccounted SBOM mismatch: " + relative)
        records.append(record)
    config = {}
    for name in ("config_qtbase.opt", "config_qtbase.summary"):
        data = (args.qt_root / name).read_bytes()
        if data != (ROOT / "third_party/qt" / (name + ".txt")).read_bytes():
            raise ValueError("Retained Qt build configuration differs: " + name)
        config[name] = digest(data)
    return {"schema": 1, "runtime_manifest_sha256": digest(manifest_bytes),
            "method": "Read-only; remove EOF certificate table in memory, zero PE CheckSum and Security directory; compare ordinary SHA1 to installed SBOM. Windows verifies Authenticode separately.",
            "limits": "Explains this snapshot's byte-level differences; not a generic Authenticode digest, source-build reproduction or original installer/archive provenance proof.",
            "build_configuration_sha256": config, "runtime": records}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--qt-root", type=Path, required=True)
    parser.add_argument("--svg-root", type=Path, required=True)
    parser.add_argument("--runtime", type=Path, default=ROOT.parent / (ROOT.name + "-build") / "package")
    parser.add_argument("--write-report", action="store_true")
    args = parser.parse_args()
    report = collect(args)
    path = ROOT / "third_party/qt/qt-runtime-provenance.json"
    if args.write_report:
        path.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8", newline="\n")
    elif json.loads(path.read_text(encoding="utf-8")) != report:
        parser.error("Fresh verification differs from the reviewed provenance report")
    print(f"Verified {len(report['runtime'])} DLLs against installation and SBOM; "
          "QtBase signing fields reconciled and signatures valid; runtime files unchanged.")


if __name__ == "__main__":
    main()
