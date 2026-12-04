#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 lo3612
"""Collect Qt notices from installed SBOMs and their matching source checkouts.

Uses the Python standard library. This is a notice collector, not a declaration
that the executable or the release satisfies every distribution requirement.
"""

import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess


ROOT = Path(__file__).resolve().parents[1]


def digest(path, algorithm="sha256"):
    return hashlib.new(algorithm, path.read_bytes()).hexdigest()


def read_tag_value(path):
    """Read Qt's SPDX 2.x tag-value records, retaining multiline text fields."""
    fields = []
    lines = iter(path.read_text(encoding="utf-8").splitlines())
    for line in lines:
        if not line or line.startswith("#"):
            continue
        key, value = line.split(": ", 1)
        if value.startswith("<text>"):
            parts = [value]
            while not parts[-1].endswith("</text>"):
                try:
                    parts.append(next(lines))
                except StopIteration as error:
                    raise ValueError(f"Unterminated SPDX text field: {key}") from error
            value = "\n".join(parts)
        fields.append((key, value))
    result = {"packages": [], "files": [], "relationships": []}
    record = None
    for key, value in fields:
        value = value.strip()
        if value.startswith("<text>"):
            if not value.endswith("</text>"):
                raise ValueError(f"Unterminated SPDX text field: {key}")
            value = value[6:-7]
        if key in ("PackageName", "FileName"):
            record = {"name" if key == "PackageName" else "fileName": value}
            result["packages" if key == "PackageName" else "files"].append(record)
        elif key == "Relationship":
            source, relation, target = value.split()
            result["relationships"].append({"spdxElementId": source,
                "relationshipType": relation, "relatedSpdxElement": target})
        elif record is not None:
            mapping = {"SPDXID": "SPDXID", "PackageVersion": "versionInfo",
                "PackageDownloadLocation": "downloadLocation", "PackageComment": "comment",
                "PackageCopyrightText": "copyrightText", "FileCopyrightText": "copyrightText",
                "PackageLicenseConcluded": "licenseConcluded", "LicenseConcluded": "licenseConcluded"}
            if key in mapping:
                record[mapping[key]] = value
            elif key == "FileChecksum":
                algorithm, checksum = value.split(": ")
                record.setdefault("checksums", []).append({"algorithm": algorithm, "checksumValue": checksum})
    return result


def one_file(directory, pattern):
    files = list(directory.glob(pattern))
    if len(files) != 1:
        raise ValueError(f"Expected one {pattern} in {directory}, found {len(files)}")
    return files[0]


def collect(args):
    roots = {"qtbase": args.qt_root, "qtsvg": args.svg_root}
    sources = {"qtbase": args.qtbase_source, "qtsvg": args.qtsvg_source}
    sbom_paths = {"qtbase": one_file(args.qt_root / "sbom", "qtbase-*.spdx.json"),
                  "qtsvg": one_file(args.svg_root / "sbom", "qtsvg-*.spdx")}
    sboms = {"qtbase": json.loads(sbom_paths["qtbase"].read_text(encoding="utf-8")),
             "qtsvg": read_tag_value(sbom_paths["qtsvg"])}
    provenance, packages, file_index, owners, edges = {}, {}, {}, {}, {}
    for module, sbom in sboms.items():
        top = next(p for p in sbom["packages"] if p["name"] == module)
        commit = top["downloadLocation"].rsplit("@", 1)[-1]
        actual = subprocess.check_output(["git", "-C", str(sources[module]), "rev-parse", "HEAD"], text=True).strip()
        if actual != commit:
            raise ValueError(f"{module} source HEAD differs from installed SBOM: {actual} != {commit}")
        if subprocess.check_output(["git", "-C", str(sources[module]), "status", "--porcelain"], text=True).strip():
            raise ValueError(f"{module} source checkout has local changes")
        provenance[module] = {"source": top["downloadLocation"], "commit": commit,
                              "sbom": sbom_paths[module].name, "sbom_sha256": digest(sbom_paths[module])}
        for package in sbom["packages"]:
            packages[package["SPDXID"]] = (module, package)
        for file in sbom["files"]:
            path = file["fileName"].removeprefix("./")
            if path.startswith(("bin/", "plugins/")) and path.endswith(".dll"):
                relative = path.split("/", 1)[1]
                if relative in file_index:
                    raise ValueError(f"Ambiguous runtime file: {relative}")
                file_index[relative] = (module, path, file)
        for relation in sbom["relationships"]:
            source = relation["spdxElementId"]
            target = relation["relatedSpdxElement"].split(":")[-1]
            if relation["relationshipType"] == "CONTAINS":
                owners.setdefault(target, []).append(source)
            elif relation["relationshipType"] == "DEPENDS_ON":
                edges.setdefault(source, []).append(target)

    runtime, pending = [], []
    for deployed in sorted(args.runtime.rglob("*.dll")):
        relative = deployed.relative_to(args.runtime).as_posix()
        if relative not in file_index:
            raise ValueError(f"DLL is not mapped by the supplied Qt SBOMs: {relative}")
        module, installed_path, file = file_index[relative]
        installed = roots[module] / installed_path
        package_ids = [x for x in owners.get(file["SPDXID"], []) if x in packages]
        if not package_ids:
            raise ValueError(f"No package owner for {relative}")
        pending.extend(package_ids)
        sbom_sha1 = next(c["checksumValue"] for c in file["checksums"] if c["algorithm"] == "SHA1")
        deployed_data = deployed.read_bytes()
        installed_data = installed.read_bytes()
        deployed_sha256 = hashlib.sha256(deployed_data).hexdigest()
        installed_sha256 = hashlib.sha256(installed_data).hexdigest()
        runtime.append({"path": relative, "module": module, "sha256": deployed_sha256,
            "installed_sha256": installed_sha256, "matches_installation": deployed_sha256 == installed_sha256,
            "sbom_sha1": sbom_sha1, "matches_sbom_sha1": hashlib.sha1(deployed_data).hexdigest() == sbom_sha1,
            "license_expression": file.get("licenseConcluded", "NOASSERTION"), "packages": package_ids})
    if not runtime:
        raise ValueError("No deployed DLLs found")
    selected = set()
    while pending:
        package_id = pending.pop()
        if package_id in selected:
            continue
        if package_id not in packages:
            raise ValueError(f"Unresolved dependency: {package_id}")
        selected.add(package_id)
        pending.extend(edges.get(package_id, []))

    texts, entries = {}, []

    def add_text(module, relative):
        path = (sources[module] / relative).resolve()
        relative = path.relative_to(sources[module].resolve()).as_posix()
        if not path.is_file():
            raise ValueError(f"Missing upstream notice: {module}/{relative}")
        key = f"{module}/{relative}"
        texts[key] = path.read_text(encoding="utf-8")
        return key

    for package_id in sorted(selected):
        module, package = packages[package_id]
        expression = package.get("licenseConcluded", "NOASSERTION")
        notice_files = []
        for identifier in re.findall(r"[A-Za-z0-9][A-Za-z0-9.+-]*", expression):
            if identifier in ("OR", "AND", "WITH", "NOASSERTION", "NONE"):
                continue
            license_path = f"LICENSES/{identifier}.txt"
            # A standard SPDX text may be supplied by the other pinned Qt module.
            provider = next((name for name in (module, *sources)
                             if (sources[name] / license_path).is_file()), module)
            notice_files.append(add_text(provider, license_path))
        comment = package.get("comment", "")
        match = re.search(r"/src_dir/" + module + r"/(.*?/qt_attribution.json)", comment)
        if match:
            relative = Path(match[1])
            # Qt attribution files can contain literal newlines in JSON strings.
            data = json.loads((sources[module] / relative).read_text(encoding="utf-8"), strict=False)
            items = data if isinstance(data, list) else [data]
            attribution_id = re.search(r"^\s+Id: (.+)$", comment, re.M).group(1)
            item = next(x for x in items if x["Id"] == attribution_id)
            if item["LicenseId"] != expression:
                raise ValueError(f"Source/SBOM license mismatch: {package_id}")
            add_text(module, relative)
            for field in ("LicenseFile", "LicenseFiles", "CopyrightFile", "CopyrightFiles"):
                value = item.get(field, [])
                for filename in ([value] if isinstance(value, str) else value):
                    notice_files.append(add_text(module, relative.parent / filename))
            # FreeType's LICENSE.txt refers to the actual FTL and GPL texts.
            if "FTL" in expression:
                notice_files.append(add_text(module, "src/3rdparty/freetype/docs/FTL.TXT"))
                notice_files.append(add_text(module, "src/3rdparty/freetype/docs/GPLv2.TXT"))
        entries.append({"id": package_id, "module": module, "name": package["name"],
            "version": package.get("versionInfo", "unknown"), "license_expression": expression,
            "copyright": package.get("copyrightText", "NOASSERTION"),
            "source": package.get("downloadLocation", "NOASSERTION"),
            "notice_files": sorted(set(notice_files))})

    header = ["Qbitra: Qt runtime notices", "", "Generated from installed Qt SBOMs and matching source commits.",
        "Upstream license alternatives are retained; this is not a release-compliance certificate.",
        "Dependency records may conservatively include build/header dependencies.",
        "The source archive, build materials, artwork notices and other release duties remain separate.",
        "Binary/SBOM hash differences are reported in qt-runtime-manifest.json, not silently accepted.",
        "A separate qt-runtime-provenance.json may reconcile signing-related changes for this exact snapshot.",
        "That report does not replace original package provenance or corresponding source delivery.", ""]
    for module, info in provenance.items():
        header.extend([f"{module}: {info['source']}", f"SBOM: {info['sbom']}", ""])
    for entry in entries:
        header.extend([f"Component: {entry['module']}/{entry['name']} ({entry['version']})",
            f"License expression: {entry['license_expression']}", entry["copyright"],
            "Texts: " + ", ".join(entry["notice_files"]), ""])
    for key, content in sorted(texts.items()):
        header.extend(["=" * 72, f"Upstream file: {key}", "=" * 72, content, ""])
    manifest = {"scope": "Locally deployed Qt DLLs and their SBOM dependency records; not complete release approval",
        "sources": provenance, "runtime": runtime, "packages": entries,
        "notice_sha256": {k: hashlib.sha256(v.encode("utf-8")).hexdigest() for k, v in sorted(texts.items())}}
    args.output.mkdir(parents=True, exist_ok=True)
    (args.output / "NOTICES.txt").write_text("\n".join(header), encoding="utf-8", newline="\n")
    (args.output / "qt-runtime-manifest.json").write_text(json.dumps(manifest, indent=2, ensure_ascii=False) + "\n",
                                                         encoding="utf-8", newline="\n")
    print(f"Collected {len(runtime)} DLLs, {len(entries)} dependency records and {len(texts)} upstream texts.")
    print(f"SBOM checksum differences: {sum(not x['matches_sbom_sha1'] for x in runtime)}; "
          f"installation differences: {sum(not x['matches_installation'] for x in runtime)}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--qt-root", type=Path, required=True)
    parser.add_argument("--svg-root", type=Path, required=True)
    parser.add_argument("--qtbase-source", type=Path, required=True)
    parser.add_argument("--qtsvg-source", type=Path, required=True)
    parser.add_argument("--runtime", type=Path, default=ROOT.parent / (ROOT.name + "-build") / "package")
    parser.add_argument("--output", type=Path, default=ROOT / "third_party/qt")
    collect(parser.parse_args())


if __name__ == "__main__":
    main()
