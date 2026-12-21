#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
# SPDX-License-Identifier: GPL-3.0-or-later
"""Consistency checks for the Qbitra release SBOM (Qbitra.spdx.json).

The release SBOM is the single component and license data source for the about
window and release materials. This validator checks its SPDX 2.3 structure,
expected components and license facts, verbatim LicenseRef extracted texts,
LICENSES/ inventory, relationships, REUSE records, the artwork/Qt/translations/
Windows manifests and the retained notices. No network access is used.

SPDX 2.3 第 10.1、10.2 节要求每个已引用的 LicenseRef 有对应原文提取记录。
LicenseRef-Qt-Commercial 是 Qt licenseDeclared 中的上游选项，Qbitra 未选择它，
但仍将已安装 Qt 6.12.0 SBOM 的权威原文保存在 hasExtractedLicensingInfos 和
LICENSES/LicenseRef-Qt-Commercial.txt 中，不能以未选择为由豁免。
"""

import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path
import re
import sys
import tomllib
import xml.etree.ElementTree as ET


STANDARD_LICENSE_IDS = (
    "BSD-2-Clause",
    "CC-BY-4.0",
    "GPL-2.0-or-later",
    "GPL-3.0-only",
    "GPL-3.0-or-later",
    "LGPL-3.0-only",
    "LGPL-3.0-or-later",
    "MIT",
)
EXTRACTED_LICENSE_IDS = (
    "LicenseRef-Artwork-Notices",
    "LicenseRef-Qt-Notices",
    "LicenseRef-Qt-Commercial",
    "LicenseRef-GNU-License-Document",
    "LicenseRef-LGPL-version-unspecified",
)
QT_COMMERCIAL_REF = "LicenseRef-Qt-Commercial"
# 已逐字节核验已安装 qtbase/qtsvg-6.12.0.spdx.json 的同名 extractedText。
QT_COMMERCIAL_TEXT_SHA256 = "9b1f50aae6267f9d5e0ceb6775ee86450262c25ec7c0573e151fe5d3f18a4700"
QT_LICENSE_EXPRESSION = (
    "LicenseRef-Qt-Commercial OR LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only"
)
APACHE_ID = "Apache-2.0"
UUID_PATTERN = re.compile(
    r"[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}")
CREATED_PATTERN = re.compile(r"^\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}Z$")

EXPECTED_PACKAGE_FACTS = {
    "SPDXRef-Package-Qbitra": {
        "name": "Qbitra",
        "version": None,
        "downloadLocation": "https://github.com/lo3612/qbitra",
        "licenseDeclared": "GPL-3.0-or-later",
        "licenseConcluded": "GPL-3.0-or-later",
        "copyright_terms": ("2026", "lo3612"),
        "source_terms": (),
        "license_comment_terms": (),
    },
    "SPDXRef-Package-qBittorrent-Retained": {
        "name": "qBittorrent retained code and forms",
        "version": "5.3.0",
        "downloadLocation": (
            "https://github.com/qbittorrent/qBittorrent/tree/"
            "9213075dd5f7b352208361c6a84c1c115efc898e"),
        "licenseDeclared": "GPL-2.0-or-later",
        "licenseConcluded": "GPL-2.0-or-later",
        "copyright_terms": ("Christophe Dumez", "contributors"),
        "source_terms": ("9213075dd5f7b352208361c6a84c1c115efc898e",),
        "license_comment_terms": ("OpenSSL", "exception"),
    },
    "SPDXRef-Package-QtBase": {
        "name": "Qt Base",
        "version": "6.12.0",
        "downloadLocation": (
            "https://code.qt.io/cgit/qt/qtbase.git/tree/"
            "?id=025bdad181de241e81bf853c8a2d7bf3d19261a9"),
        "licenseDeclared": QT_LICENSE_EXPRESSION,
        "licenseConcluded": "LGPL-3.0-only",
        "copyright_terms": ("The Qt Company", "contributors"),
        "source_terms": ("025bdad181de241e81bf853c8a2d7bf3d19261a9",),
        "license_comment_terms": (
            "LicenseRef-Qt-Commercial", "not selected", "extracted text"),
    },
    "SPDXRef-Package-QtSvg": {
        "name": "Qt SVG",
        "version": "6.12.0",
        "downloadLocation": (
            "https://code.qt.io/cgit/qt/qtsvg.git/tree/"
            "?id=883a58532078d003cefef0a549bfe9f885ce41f5"),
        "licenseDeclared": QT_LICENSE_EXPRESSION,
        "licenseConcluded": "LGPL-3.0-only",
        "copyright_terms": ("The Qt Company", "contributors"),
        "source_terms": ("883a58532078d003cefef0a549bfe9f885ce41f5",),
        "license_comment_terms": (
            "LicenseRef-Qt-Commercial", "not selected", "extracted text"),
    },
    "SPDXRef-Package-QtTranslations": {
        "name": "Qt standard-control translations (qtbase_zh_CN)",
        "version": "6.12.0",
        "downloadLocation": (
            "https://github.com/qt/qttranslations/tree/"
            "2811457ceff8f0c24a1c4d14f947a283a17239d0"),
        "licenseDeclared": "GPL-3.0-only",
        "licenseConcluded": "GPL-3.0-only",
        "copyright_terms": ("Qt", "community"),
        "source_terms": ("2811457ceff8f0c24a1c4d14f947a283a17239d0",),
        "license_comment_terms": ("GPL-3.0-only",),
    },
    "SPDXRef-Package-Artwork-QbitraBranding": {
        "name": "Qbitra branding derived from the qBittorrent logo",
        "version": "2026-11-16",
        "downloadLocation": "https://github.com/lo3612/qbitra",
        "licenseDeclared": "GPL-2.0-or-later AND GPL-3.0-or-later",
        "licenseConcluded": "GPL-2.0-or-later AND GPL-3.0-or-later",
        "copyright_terms": ("HVS", "Atif Afzal", "lo3612"),
        "source_terms": (),
        "license_comment_terms": ("GPL-2.0-or-later", "GPL-3.0-or-later"),
    },
    "SPDXRef-Package-Artwork-QbtLogo": {
        "name": "qBittorrent application logo",
        "version": "5.3.0",
        "downloadLocation": (
            "https://github.com/qbittorrent/qBittorrent/tree/"
            "9213075dd5f7b352208361c6a84c1c115efc898e"),
        "licenseDeclared": "GPL-2.0-or-later",
        "licenseConcluded": "GPL-2.0-or-later",
        "copyright_terms": ("HVS", "Atif Afzal"),
        "source_terms": ("9213075dd5f7b352208361c6a84c1c115efc898e",),
        "license_comment_terms": ("GPL-2.0-or-later",),
    },
    "SPDXRef-Package-Artwork-Flags": {
        "name": "flag-icons country flags",
        "version": "7.2.3",
        "downloadLocation": "https://github.com/lipis/flag-icons/tree/v7.2.3",
        "licenseDeclared": "MIT",
        "licenseConcluded": "MIT",
        "copyright_terms": ("Panayiotis Lipiridis",),
        "source_terms": ("flag-icons", "7.2.3"),
        "license_comment_terms": ("MIT",),
    },
    "SPDXRef-Package-Artwork-LaCapitaine": {
        "name": "La-Capitaine artwork and retained derivatives",
        "version": "0.6.1",
        "downloadLocation": (
            "https://github.com/keeferrourke/la-capitaine-icon-theme/tree/"
            "1717f4d846cff745895ccdefbd65ba3726c20064"),
        "licenseDeclared": "GPL-3.0-or-later AND MIT",
        "licenseConcluded": "GPL-3.0-or-later AND MIT",
        "copyright_terms": ("Keefer Rourke",),
        "source_terms": ("1717f4d846cff745895ccdefbd65ba3726c20064",),
        "license_comment_terms": ("GPL-3.0-or-later", "MIT"),
    },
    "SPDXRef-Package-Artwork-Ionicons": {
        "name": "Ionicons-derived icons",
        "version": "5.5.2",
        "downloadLocation": (
            "https://github.com/ionic-team/ionicons/tree/"
            "24caaad7d988b0aec02f6a265fd92bee499b0422"),
        "licenseDeclared": "MIT AND GPL-3.0-or-later",
        "licenseConcluded": "MIT AND GPL-3.0-or-later",
        "copyright_terms": ("Ionic", "lo3612"),
        "source_terms": ("24caaad7d988b0aec02f6a265fd92bee499b0422",),
        "license_comment_terms": ("MIT", "GPL-3.0-or-later"),
    },
    "SPDXRef-Package-Artwork-FontAwesome": {
        "name": "Font Awesome-derived force-recheck icon",
        "version": "5.15.4",
        "downloadLocation": (
            "https://github.com/FortAwesome/Font-Awesome/tree/"
            "7d3d774145ac38663f6d1effc6def0334b68ab7e"),
        "licenseDeclared": "CC-BY-4.0",
        "licenseConcluded": "CC-BY-4.0",
        "copyright_terms": ("Font Awesome",),
        "source_terms": ("7d3d774145ac38663f6d1effc6def0334b68ab7e",),
        "license_comment_terms": ("CC-BY-4.0",),
    },
    "SPDXRef-Package-Artwork-FlowIcons": {
        "name": "flow-icon BSD artwork",
        "version": "20c12526cdbb2da30c2b877a17e7ae8282d9a485",
        "downloadLocation": (
            "https://github.com/Mazino-Urek/flow-icon/tree/"
            "20c12526cdbb2da30c2b877a17e7ae8282d9a485"),
        "licenseDeclared": "BSD-2-Clause",
        "licenseConcluded": "BSD-2-Clause",
        "copyright_terms": ("Nowshed H. Imran",),
        "source_terms": ("20c12526cdbb2da30c2b877a17e7ae8282d9a485",),
        "license_comment_terms": ("BSD-2-Clause",),
    },
    "SPDXRef-Package-Artwork-QbitraOriginal": {
        "name": "Qbitra primitive status, action and RSS artwork",
        "version": "2026-11-27",
        "downloadLocation": "https://github.com/lo3612/qbitra",
        "licenseDeclared": "GPL-3.0-or-later",
        "licenseConcluded": "GPL-3.0-or-later",
        "copyright_terms": ("2026", "lo3612"),
        "source_terms": (),
        "license_comment_terms": ("GPL-3.0-or-later",),
    },
    "SPDXRef-Package-Windows-VCRedist": {
        "name": "Microsoft Visual C++ v14 x64 Redistributable",
        "version": "v14",
        "downloadLocation": "https://aka.ms/vs/17/release/vc_redist.x64.exe",
        "licenseDeclared": "NOASSERTION",
        "licenseConcluded": "NOASSERTION",
        "copyright_terms": ("NOASSERTION",),
        "source_terms": (),
        "license_comment_terms": ("Microsoft", "terms"),
    },
}

ARTWORK_FAMILIES = {
    "qbitra-branding": {
        "package": "SPDXRef-Package-Artwork-QbitraBranding",
        "manifest_license_tokens": ("GPL-2.0-or-later", "GPL-3.0-or-later"),
        "package_license_tokens": ("GPL-2.0-or-later", "GPL-3.0-or-later"),
        "attribution_terms": ("HVS", "Atif Afzal", "lo3612"),
    },
    "qbt-logo": {
        "package": "SPDXRef-Package-Artwork-QbtLogo",
        "manifest_license_tokens": ("GPL-2.0-or-later",),
        "package_license_tokens": ("GPL-2.0-or-later",),
        "attribution_terms": ("HVS", "Atif Afzal"),
    },
    "flags": {
        "package": "SPDXRef-Package-Artwork-Flags",
        "manifest_license_tokens": ("MIT",),
        "package_license_tokens": ("MIT",),
        "attribution_terms": ("Panayiotis Lipiridis",),
    },
    "lacapitaine": {
        "package": "SPDXRef-Package-Artwork-LaCapitaine",
        "manifest_license_tokens": ("GPL-3.0-or-later", "MIT"),
        "package_license_tokens": ("GPL-3.0-or-later", "MIT"),
        "attribution_terms": ("Keefer Rourke",),
    },
    "ionicons": {
        "package": "SPDXRef-Package-Artwork-Ionicons",
        "manifest_license_tokens": ("MIT", "GPL-3.0-or-later"),
        "package_license_tokens": ("MIT", "GPL-3.0-or-later"),
        "attribution_terms": ("Ionic", "lo3612"),
    },
    "fontawesome": {
        "package": "SPDXRef-Package-Artwork-FontAwesome",
        "manifest_license_tokens": ("CC BY 4.0",),
        "package_license_tokens": ("CC-BY-4.0",),
        "attribution_terms": ("Font Awesome",),
    },
    "bsd": {
        "package": "SPDXRef-Package-Artwork-FlowIcons",
        "manifest_license_tokens": ("BSD 2-Clause",),
        "package_license_tokens": ("BSD-2-Clause",),
        "attribution_terms": ("Nowshed H. Imran",),
    },
    "qbitra-original": {
        "package": "SPDXRef-Package-Artwork-QbitraOriginal",
        "manifest_license_tokens": ("GPL-3.0-or-later",),
        "package_license_tokens": ("GPL-3.0-or-later",),
        "attribution_terms": ("lo3612",),
    },
}

QT_MODULES = (
    ("qtbase", "SPDXRef-Package-QtBase",
     "025bdad181de241e81bf853c8a2d7bf3d19261a9"),
    ("qtsvg", "SPDXRef-Package-QtSvg",
     "883a58532078d003cefef0a549bfe9f885ce41f5"),
)

REUSE_TARGETS = {
    "LICENSES/LicenseRef-Qt-Commercial.txt": {
        "license": "LicenseRef-Qt-Commercial",
        "copyright_terms": ("The Qt Company",),
        "require_annotation": True,
    },
    "Qbitra.spdx.json": {
        "license": "GPL-3.0-or-later",
        "copyright_terms": ("2026", "lo3612"),
        "require_annotation": True,
    },
    "src/remote/aboutdialog.cpp": {
        "license": "GPL-3.0-or-later",
        "copyright_terms": (),
        "require_annotation": False,
    },
    "src/remote/aboutdialog.h": {
        "license": "GPL-3.0-or-later",
        "copyright_terms": (),
        "require_annotation": False,
    },
    "src/remote/translations/qtbase_zh_CN.ts": {
        "license": "GPL-3.0-only",
        "copyright_terms": (),
        "require_annotation": False,
    },
    "third_party/artwork/flag-icons-MIT.txt": {
        "license": "MIT",
        "copyright_terms": (),
        "require_annotation": False,
    },
}


def _load_json(root, relative, problems):
    path = root / relative
    if not path.is_file():
        problems.append(f"{relative}: missing file")
        return None
    try:
        return json.loads(path.read_text(encoding="utf-8"))
    except (UnicodeDecodeError, json.JSONDecodeError) as error:
        problems.append(f"{relative}: invalid JSON: {error}")
        return None


def _package_terms_problem(package, field, terms):
    text = str(package.get(field, ""))
    return [term for term in terms if term not in text]


def _annotation_paths(annotation):
    paths = annotation.get("path")
    if isinstance(paths, str):
        return [paths]
    if isinstance(paths, list):
        return [path for path in paths if isinstance(path, str)]
    return []


def _annotation_copyright(annotation):
    value = annotation.get("SPDX-FileCopyrightText")
    if isinstance(value, str):
        return value
    if isinstance(value, list):
        return " ".join(str(item) for item in value)
    return ""


def _spdx_file_header_license(path):
    if not path.is_file():
        return None
    try:
        lines = path.read_text(encoding="utf-8", errors="replace").splitlines()
    except OSError:
        return None
    for line in lines[:60]:
        match = re.search(r"SPDX-License-Identifier:\s*(\S+)", line)
        if match:
            return match.group(1)
    return None


def _validate_structure(document, root, problems):
    if document.get("spdxVersion") != "SPDX-2.3":
        problems.append(
            "Qbitra.spdx.json: spdxVersion must be SPDX-2.3, got "
            f"{document.get('spdxVersion')!r}")
    if document.get("dataLicense") != "CC0-1.0":
        problems.append(
            "Qbitra.spdx.json: dataLicense must be CC0-1.0, got "
            f"{document.get('dataLicense')!r}")
    if document.get("SPDXID") != "SPDXRef-DOCUMENT":
        problems.append(
            "Qbitra.spdx.json: SPDXID must be SPDXRef-DOCUMENT, got "
            f"{document.get('SPDXID')!r}")

    name = document.get("name")
    if not isinstance(name, str) or "Qbitra" not in name:
        problems.append(
            f"Qbitra.spdx.json: name must identify Qbitra, got {name!r}")
    namespace = document.get("documentNamespace")
    if not isinstance(namespace, str) or not namespace.startswith("https://"):
        problems.append(
            "Qbitra.spdx.json: documentNamespace must be a stable https URI, got "
            f"{namespace!r}")
    elif UUID_PATTERN.search(namespace):
        problems.append(
            "Qbitra.spdx.json: documentNamespace must be deterministic, not a UUID: "
            f"{namespace}")

    creation = document.get("creationInfo")
    if not isinstance(creation, dict):
        problems.append("Qbitra.spdx.json: creationInfo must be an object")
    else:
        created = creation.get("created")
        if not isinstance(created, str) or not CREATED_PATTERN.match(created):
            problems.append(
                f"Qbitra.spdx.json: creationInfo.created must be a fixed UTC timestamp, got {created!r}")
        creators = creation.get("creators")
        if not isinstance(creators, list) or not creators:
            problems.append("Qbitra.spdx.json: creationInfo.creators must be a non-empty list")
        else:
            for required in ("Tool: Qbitra release SBOM", "Person: lo3612"):
                if required not in creators:
                    problems.append(
                        f"Qbitra.spdx.json: creationInfo.creators must include {required!r}")

    cmake_version = None
    cmake_path = root / "CMakeLists.txt"
    if not cmake_path.is_file():
        problems.append("CMakeLists.txt: missing file")
    else:
        match = re.search(
            r"^\s*project\(\s*Qbitra\s+VERSION\s+([0-9]+\.[0-9]+\.[0-9]+)",
            cmake_path.read_text(encoding="utf-8"),
            re.MULTILINE)
        if not match:
            problems.append("CMakeLists.txt: cannot find project(Qbitra VERSION x.y.z)")
        else:
            cmake_version = match.group(1)
            if isinstance(name, str) and cmake_version not in name:
                problems.append(
                    f"Qbitra.spdx.json: name must include CMake project version {cmake_version}")
    return cmake_version


def _validate_packages(document, cmake_version, problems):
    packages = document.get("packages")
    if not isinstance(packages, list) or not packages:
        problems.append("Qbitra.spdx.json: packages must be a non-empty list")
        return {}
    by_id = {}
    for index, package in enumerate(packages):
        if not isinstance(package, dict):
            problems.append(f"Qbitra.spdx.json: packages[{index}] must be an object")
            continue
        spdx_id = package.get("SPDXID")
        if not isinstance(spdx_id, str) or not spdx_id.startswith("SPDXRef-"):
            problems.append(
                f"Qbitra.spdx.json: packages[{index}] SPDXID must start with SPDXRef-")
        elif spdx_id in by_id:
            problems.append(f"Qbitra.spdx.json: duplicate package SPDXID {spdx_id}")
        else:
            by_id[spdx_id] = package
        label = spdx_id if isinstance(spdx_id, str) else f"packages[{index}]"
        for field in (
                "name", "versionInfo", "downloadLocation", "licenseDeclared",
                "licenseConcluded", "copyrightText", "sourceInfo",
                "licenseComments"):
            value = package.get(field)
            if not isinstance(value, str) or not value.strip():
                problems.append(
                    f"Qbitra.spdx.json: package {label} missing required field {field}")
        if package.get("filesAnalyzed") is not False:
            problems.append(
                f"Qbitra.spdx.json: package {label} must set filesAnalyzed to false")
        download = package.get("downloadLocation")
        if isinstance(download, str) and download != "NOASSERTION" and not download.startswith("https://"):
            problems.append(
                f"Qbitra.spdx.json: package {label} downloadLocation must be an https URL or NOASSERTION, got {download!r}")
        for field, value in package.items():
            if field == "extractedText":
                continue
            if isinstance(value, str) and APACHE_ID in value:
                problems.append(
                    f"Qbitra.spdx.json: package {label} {field} must not reference {APACHE_ID}")

    for expected_id in EXPECTED_PACKAGE_FACTS:
        if expected_id not in by_id:
            problems.append(
                f"Qbitra.spdx.json: missing expected package {expected_id}")
    for actual_id in by_id:
        if actual_id not in EXPECTED_PACKAGE_FACTS:
            problems.append(
                f"Qbitra.spdx.json: unexpected package {actual_id}")

    for spdx_id, facts in EXPECTED_PACKAGE_FACTS.items():
        package = by_id.get(spdx_id)
        if package is None:
            continue
        if package.get("name") != facts["name"]:
            problems.append(
                f"Qbitra.spdx.json: {spdx_id} name is {package.get('name')!r}, expected {facts['name']!r}")
        expected_version = cmake_version if facts["version"] is None else facts["version"]
        if expected_version and package.get("versionInfo") != expected_version:
            problems.append(
                f"Qbitra.spdx.json: {spdx_id} versionInfo is {package.get('versionInfo')!r}, expected {expected_version!r}")
        if package.get("downloadLocation") != facts["downloadLocation"]:
            problems.append(
                f"Qbitra.spdx.json: {spdx_id} downloadLocation is {package.get('downloadLocation')!r}, expected {facts['downloadLocation']!r}")
        for field in ("licenseDeclared", "licenseConcluded"):
            if package.get(field) != facts[field]:
                problems.append(
                    f"Qbitra.spdx.json: {spdx_id} {field} is {package.get(field)!r}, expected {facts[field]!r}")
        for field, terms in (
                ("copyrightText", facts["copyright_terms"]),
                ("sourceInfo", facts["source_terms"]),
                ("licenseComments", facts["license_comment_terms"])):
            missing = _package_terms_problem(package, field, terms)
            if missing:
                problems.append(
                    f"Qbitra.spdx.json: {spdx_id} {field} must mention {', '.join(missing)}")
    return by_id


def _validate_relationships(document, package_ids, problems):
    relationships = document.get("relationships")
    if not isinstance(relationships, list):
        problems.append("Qbitra.spdx.json: relationships must be a list")
        return
    known_ids = {"SPDXRef-DOCUMENT"} | set(package_ids)
    actual = []
    for index, relationship in enumerate(relationships):
        if not isinstance(relationship, dict):
            problems.append(f"Qbitra.spdx.json: relationships[{index}] must be an object")
            continue
        source = relationship.get("spdxElementId")
        kind = relationship.get("relationshipType")
        target = relationship.get("relatedSpdxElement")
        if not all(isinstance(value, str) and value for value in (source, kind, target)):
            problems.append(
                f"Qbitra.spdx.json: relationships[{index}] must set spdxElementId, relationshipType and relatedSpdxElement")
            continue
        if source not in known_ids:
            problems.append(
                f"Qbitra.spdx.json: relationship {index} has unknown source {source}")
        if target not in known_ids:
            problems.append(
                f"Qbitra.spdx.json: relationship {index} has unknown target {target}")
        actual.append((source, kind, target))

    expected = [("SPDXRef-DOCUMENT", "DESCRIBES", "SPDXRef-Package-Qbitra")]
    for spdx_id in EXPECTED_PACKAGE_FACTS:
        if spdx_id == "SPDXRef-Package-Qbitra":
            continue
        kind = "DEPENDS_ON" if spdx_id == "SPDXRef-Package-Windows-VCRedist" else "CONTAINS"
        expected.append(("SPDXRef-Package-Qbitra", kind, spdx_id))
    for relationship in expected:
        if relationship not in actual:
            problems.append(
                "Qbitra.spdx.json: missing relationship "
                f"{relationship[0]} {relationship[1]} {relationship[2]}")
    for relationship in actual:
        if relationship not in expected:
            problems.append(
                "Qbitra.spdx.json: unexpected relationship "
                f"{relationship[0]} {relationship[1]} {relationship[2]}")


def _validate_licenses(document, package_by_id, root, problems):
    extracted = document.get("hasExtractedLicensingInfos")
    infos = {}
    if not isinstance(extracted, list):
        problems.append(
            "Qbitra.spdx.json: hasExtractedLicensingInfos must be a list")
    else:
        for index, info in enumerate(extracted):
            if not isinstance(info, dict):
                problems.append(
                    f"Qbitra.spdx.json: hasExtractedLicensingInfos[{index}] must be an object")
                continue
            license_id = info.get("licenseId")
            if not isinstance(license_id, str) or not license_id.startswith("LicenseRef-"):
                problems.append(
                    f"Qbitra.spdx.json: hasExtractedLicensingInfos[{index}] licenseId must start with LicenseRef-")
                continue
            if license_id in infos:
                problems.append(
                    f"Qbitra.spdx.json: duplicate extracted licensing info {license_id}")
                continue
            infos[license_id] = info
            text = info.get("extractedText")
            if not isinstance(text, str) or not text:
                problems.append(
                    f"Qbitra.spdx.json: extracted licensing info {license_id} missing extractedText")
            for field, value in info.items():
                if field == "extractedText":
                    continue
                if isinstance(value, str) and APACHE_ID in value:
                    problems.append(
                        f"Qbitra.spdx.json: extracted licensing info {license_id} {field} must not reference {APACHE_ID}")

    for required in EXTRACTED_LICENSE_IDS:
        if required not in infos:
            problems.append(
                f"Qbitra.spdx.json: missing extracted licensing info {required}")
    for license_id in infos:
        if license_id not in EXTRACTED_LICENSE_IDS:
            problems.append(
                f"Qbitra.spdx.json: unexpected extracted licensing info {license_id}")

    license_dir = root / "LICENSES"
    if not license_dir.is_dir():
        problems.append("LICENSES: missing directory")
    else:
        actual_files = sorted(entry.name for entry in license_dir.iterdir())
        expected_files = {
            f"{license_id}.txt"
            for license_id in (*STANDARD_LICENSE_IDS, *EXTRACTED_LICENSE_IDS)
        }
        actual_names = set(actual_files)
        for name in sorted(expected_files - actual_names):
            problems.append(f"LICENSES: missing license file {name}")
        for name in sorted(actual_names - expected_files):
            problems.append(f"LICENSES: unexpected license file {name}")
        for license_id in EXTRACTED_LICENSE_IDS:
            license_path = license_dir / f"{license_id}.txt"
            info = infos.get(license_id)
            if not license_path.is_file():
                problems.append(
                    f"Qbitra.spdx.json: extractedText for {license_id} cannot match missing LICENSES/{license_id}.txt")
                continue
            try:
                authoritative = license_path.read_bytes().decode("utf-8")
            except UnicodeDecodeError as error:
                problems.append(
                    f"LICENSES/{license_id}.txt: not valid UTF-8: {error}")
                continue
            if info is None:
                continue
            if info.get("extractedText") != authoritative:
                problems.append(
                    f"Qbitra.spdx.json: extractedText for {license_id} does not match LICENSES/{license_id}.txt verbatim")
            if license_id == QT_COMMERCIAL_REF:
                digest = hashlib.sha256(authoritative.encode("utf-8")).hexdigest()
                if digest != QT_COMMERCIAL_TEXT_SHA256:
                    problems.append(
                        f"LICENSES/{license_id}.txt: SHA256 {digest} does not match authoritative Qt 6.12.0 SBOM extractedText {QT_COMMERCIAL_TEXT_SHA256}")

    license_references = {}
    license_fields = {
        "licenseDeclared", "licenseConcluded", "licenseInfoFromFiles",
        "licenseInfoInFiles", "licenseInfoInSnippets",
    }
    pending = [document]
    while pending:
        element = pending.pop()
        if isinstance(element, list):
            pending.extend(element)
        elif isinstance(element, dict):
            spdx_id = element.get("SPDXID", "SPDXRef-DOCUMENT")
            for field, value in element.items():
                if field in license_fields:
                    expressions = value if isinstance(value, list) else [value]
                    for expression in expressions:
                        if isinstance(expression, str):
                            for reference in re.findall(r"LicenseRef-[A-Za-z0-9.-]+", expression):
                                license_references.setdefault(reference, []).append((spdx_id, field))
                elif isinstance(value, (dict, list)):
                    pending.append(value)
    for reference, uses in license_references.items():
        if reference == QT_COMMERCIAL_REF:
            for spdx_id, field in uses:
                if field != "licenseDeclared" or spdx_id not in (
                        "SPDXRef-Package-QtBase", "SPDXRef-Package-QtSvg"):
                    problems.append(
                        f"Qbitra.spdx.json: {QT_COMMERCIAL_REF} may appear only in QtBase/QtSvg licenseDeclared, found in {spdx_id} {field}")
        if reference not in infos:
            problems.append(
                f"Qbitra.spdx.json: license reference {reference} has no extracted licensing info")
    if "LicenseRef-LGPL-version-unspecified" in license_references:
        problems.append(
            "Qbitra.spdx.json: historical LicenseRef-LGPL-version-unspecified must not be listed as a current package license")
    return infos


def _validate_artwork_manifest(root, package_by_id, problems):
    manifest = _load_json(root, "third_party/artwork/artwork-manifest.json", problems)
    if not isinstance(manifest, dict):
        return
    families = manifest.get("families")
    if not isinstance(families, dict):
        problems.append("third_party/artwork/artwork-manifest.json: families must be an object")
        return
    for family in sorted(set(ARTWORK_FAMILIES) - set(families)):
        problems.append(
            f"third_party/artwork/artwork-manifest.json: missing family {family}")
    for family in sorted(set(families) - set(ARTWORK_FAMILIES)):
        problems.append(
            f"third_party/artwork/artwork-manifest.json: unexpected family {family}")
    for family, facts in ARTWORK_FAMILIES.items():
        entry = families.get(family)
        if not isinstance(entry, dict):
            continue
        package_id = facts["package"]
        license_text = str(entry.get("license", ""))
        attribution = str(entry.get("attribution", ""))
        for token in facts["manifest_license_tokens"]:
            if token not in license_text:
                problems.append(
                    f"third_party/artwork/artwork-manifest.json: family {family} license {license_text!r} missing {token!r}")
        for term in facts["attribution_terms"]:
            if term not in attribution:
                problems.append(
                    f"third_party/artwork/artwork-manifest.json: family {family} attribution missing {term!r}")
        for text in entry.get("texts", []) or []:
            if isinstance(text, str) and not (root / text).is_file():
                problems.append(
                    f"third_party/artwork/artwork-manifest.json: family {family} license text missing: {text}")
        package = package_by_id.get(package_id)
        if package is None:
            continue
        declared = str(package.get("licenseDeclared", ""))
        for token in facts["package_license_tokens"]:
            if token not in declared:
                problems.append(
                    f"Qbitra.spdx.json: {package_id} licenseDeclared {declared!r} does not reflect artwork family {family} license {license_text!r}")
        copyright_text = str(package.get("copyrightText", ""))
        for term in facts["attribution_terms"]:
            if term not in copyright_text:
                problems.append(
                    f"Qbitra.spdx.json: {package_id} copyrightText must reflect artwork family {family} attribution (missing {term!r})")


def _validate_qt_manifest(root, package_by_id, problems):
    manifest = _load_json(root, "third_party/qt/qt-runtime-manifest.json", problems)
    if not isinstance(manifest, dict):
        return
    runtime = manifest.get("runtime")
    if not isinstance(runtime, list):
        problems.append("third_party/qt/qt-runtime-manifest.json: runtime must be a list")
    else:
        if len(runtime) != 16:
            problems.append(
                "third_party/qt/qt-runtime-manifest.json: expected 16 runtime DLLs, "
                f"found {len(runtime)}")
        module_counts = {}
        for entry in runtime:
            if not isinstance(entry, dict):
                problems.append(
                    "third_party/qt/qt-runtime-manifest.json: runtime entry must be an object")
                continue
            module = entry.get("module")
            module_counts[module] = module_counts.get(module, 0) + 1
            if entry.get("license_expression") != QT_LICENSE_EXPRESSION:
                problems.append(
                    "third_party/qt/qt-runtime-manifest.json: runtime "
                    f"{entry.get('path')!r} license_expression {entry.get('license_expression')!r} "
                    "must equal the upstream Qt expression")
        if module_counts != {"qtbase": 13, "qtsvg": 3}:
            problems.append(
                "third_party/qt/qt-runtime-manifest.json: expected 13 qtbase and "
                f"3 qtsvg runtime DLLs, found {module_counts}")
    sources = manifest.get("sources")
    if not isinstance(sources, dict):
        problems.append("third_party/qt/qt-runtime-manifest.json: sources must be an object")
        return
    if set(sources) != {"qtbase", "qtsvg"}:
        problems.append(
            "third_party/qt/qt-runtime-manifest.json: sources must contain exactly qtbase and qtsvg, "
            f"found {sorted(sources)}")
    for module, package_id, commit in QT_MODULES:
        source = sources.get(module)
        if not isinstance(source, dict):
            continue
        if source.get("commit") != commit:
            problems.append(
                f"third_party/qt/qt-runtime-manifest.json: sources[{module}].commit is "
                f"{source.get('commit')!r}, expected {commit!r}")
        package = package_by_id.get(package_id)
        if package is None:
            continue
        if commit not in str(package.get("sourceInfo", "")):
            problems.append(
                f"Qbitra.spdx.json: {package_id} sourceInfo must record Qt commit {commit}")
        if package.get("licenseConcluded") != "LGPL-3.0-only":
            problems.append(
                f"Qbitra.spdx.json: {package_id} licenseConcluded must be LGPL-3.0-only")


def _validate_translations_manifest(root, package_by_id, problems):
    manifest = _load_json(
        root, "third_party/qt-translations/source-manifest.json", problems)
    if not isinstance(manifest, dict):
        return
    version = manifest.get("version")
    commit = manifest.get("commit")
    selected = manifest.get("selected_license")
    if version != "6.12.0":
        problems.append(
            f"third_party/qt-translations/source-manifest.json: version is {version!r}, expected '6.12.0'")
    if commit != "2811457ceff8f0c24a1c4d14f947a283a17239d0":
        problems.append(
            f"third_party/qt-translations/source-manifest.json: commit is {commit!r}, expected '2811457ceff8f0c24a1c4d14f947a283a17239d0'")
    if selected != "GPL-3.0-only":
        problems.append(
            f"third_party/qt-translations/source-manifest.json: selected_license is {selected!r}, expected 'GPL-3.0-only'")
    package = package_by_id.get("SPDXRef-Package-QtTranslations")
    if package is not None:
        if package.get("versionInfo") != version:
            problems.append(
                "Qbitra.spdx.json: SPDXRef-Package-QtTranslations versionInfo must match "
                f"third_party/qt-translations/source-manifest.json version {version!r}")
        if package.get("licenseDeclared") != selected or package.get("licenseConcluded") != selected:
            problems.append(
                "Qbitra.spdx.json: SPDXRef-Package-QtTranslations license must match "
                f"source-manifest selected_license {selected!r}")
        if not isinstance(commit, str) or commit not in str(package.get("sourceInfo", "")):
            problems.append(
                f"Qbitra.spdx.json: SPDXRef-Package-QtTranslations sourceInfo must record commit {commit}")
    files = manifest.get("files")
    if isinstance(files, list):
        for entry in files:
            if not isinstance(entry, dict):
                continue
            project_path = entry.get("project_path")
            if isinstance(project_path, str) and not (root / project_path).is_file():
                problems.append(
                    f"third_party/qt-translations/source-manifest.json: file missing: {project_path}")


def _validate_windows_manifest(root, package_by_id, problems):
    manifest = _load_json(root, "third_party/windows/runtime-manifest.json", problems)
    if not isinstance(manifest, dict):
        return
    runtime = manifest.get("runtime")
    if runtime != []:
        problems.append(
            "third_party/windows/runtime-manifest.json: runtime must be empty, "
            f"found {runtime!r}")
    excluded = manifest.get("excluded")
    package = package_by_id.get("SPDXRef-Package-Windows-VCRedist")
    if not isinstance(excluded, list) or not excluded:
        problems.append(
            "third_party/windows/runtime-manifest.json: excluded must be a non-empty list")
    elif package is not None:
        haystack = " ".join(
            str(package.get(field, ""))
            for field in ("sourceInfo", "licenseComments", "copyrightText"))
        for item in excluded:
            if not isinstance(item, str) or item not in haystack:
                problems.append(
                    "Qbitra.spdx.json: SPDXRef-Package-Windows-VCRedist must record "
                    f"excluded runtime item {item!r}")
    if package is not None:
        url = manifest.get("download_url")
        if isinstance(url, str):
            if package.get("downloadLocation") != url:
                problems.append(
                    "Qbitra.spdx.json: SPDXRef-Package-Windows-VCRedist downloadLocation "
                    f"{package.get('downloadLocation')!r} must match windows manifest download_url {url!r}")
            if url not in str(package.get("licenseComments", "")):
                problems.append(
                    "Qbitra.spdx.json: SPDXRef-Package-Windows-VCRedist licenseComments must link the Microsoft installer URL")
        if package.get("licenseDeclared") != "NOASSERTION" or package.get("licenseConcluded") != "NOASSERTION":
            problems.append(
                "Qbitra.spdx.json: SPDXRef-Package-Windows-VCRedist must use NOASSERTION for licenseDeclared and licenseConcluded")


def _validate_notices(root, problems):
    # 标准许可副本不能与现有权威原文漂移；不修改任何法律文件。
    for license_id, authoritative in (
        ("BSD-2-Clause", "third_party/artwork/BSD-2-Clause.txt"),
        ("CC-BY-4.0", "third_party/artwork/CC-BY-4.0.txt"),
        ("MIT", "third_party/artwork/flag-icons-MIT.txt"),
        ("GPL-2.0-or-later", "COPYING.GPLv2"),
        ("GPL-3.0-only", "COPYING.GPLv3"),
        ("GPL-3.0-or-later", "COPYING.GPLv3"),
    ):
        path = root / f"LICENSES/{license_id}.txt"
        original = root / authoritative
        if not original.is_file():
            problems.append(f"{authoritative}: missing authoritative license")
        elif path.is_file() and path.read_bytes() != original.read_bytes():
            problems.append(f"LICENSES/{license_id}.txt: differs from authoritative license {authoritative}")
    artwork_first = root / "third_party/artwork/ARTWORK_NOTICES.txt"
    artwork_second = root / "LICENSES/LicenseRef-Artwork-Notices.txt"
    if not artwork_first.is_file():
        problems.append("third_party/artwork/ARTWORK_NOTICES.txt: missing")
    if not artwork_second.is_file():
        problems.append("LICENSES/LicenseRef-Artwork-Notices.txt: missing")
    if artwork_first.is_file() and artwork_second.is_file():
        if artwork_first.read_bytes() != artwork_second.read_bytes():
            problems.append(
                "third_party/artwork/ARTWORK_NOTICES.txt and "
                "LICENSES/LicenseRef-Artwork-Notices.txt must be byte-identical")
    qt_notices = root / "third_party/qt/NOTICES.txt"
    if not qt_notices.is_file() or qt_notices.stat().st_size == 0:
        problems.append("third_party/qt/NOTICES.txt: missing or empty")
    else:
        qt_license = root / "LICENSES/LicenseRef-Qt-Notices.txt"
        if qt_license.is_file() and qt_notices.read_bytes() != qt_license.read_bytes():
            problems.append(
                "third_party/qt/NOTICES.txt must match LICENSES/LicenseRef-Qt-Notices.txt")
    qbittorrent_copying = root / "third_party/qbittorrent/COPYING"
    if not qbittorrent_copying.is_file():
        problems.append("third_party/qbittorrent/COPYING: missing")
    else:
        text = qbittorrent_copying.read_text(encoding="utf-8", errors="replace")
        if "OpenSSL" not in text or "special exception" not in text:
            problems.append(
                "third_party/qbittorrent/COPYING: retained OpenSSL linking exception is missing")
    root_copying = root / "COPYING"
    if not root_copying.is_file():
        problems.append("COPYING: missing")
    else:
        text = root_copying.read_text(encoding="utf-8", errors="replace")
        if "OpenSSL" not in text:
            problems.append("COPYING: retained OpenSSL linking exception reference is missing")


def _validate_reuse(root, package_by_id, problems):
    reuse_path = root / "REUSE.toml"
    if not reuse_path.is_file():
        problems.append("REUSE.toml: missing file")
        return
    try:
        reuse = tomllib.loads(reuse_path.read_text(encoding="utf-8"))
    except (UnicodeDecodeError, tomllib.TOMLDecodeError) as error:
        problems.append(f"REUSE.toml: invalid TOML: {error}")
        return
    annotations = reuse.get("annotations")
    if not isinstance(annotations, list):
        problems.append("REUSE.toml: annotations must be a list")
        return
    resolved = {}
    for relative, target in REUSE_TARGETS.items():
        matches = [
            annotation for annotation in annotations
            if isinstance(annotation, dict) and relative in _annotation_paths(annotation)
        ]
        annotation = matches[-1] if matches else None
        if annotation is not None:
            license_id = annotation.get("SPDX-License-Identifier")
            if license_id != target["license"]:
                problems.append(
                    f"REUSE.toml: {relative} SPDX-License-Identifier is {license_id!r}, "
                    f"expected {target['license']!r}")
            copyright_text = _annotation_copyright(annotation)
            for term in target["copyright_terms"]:
                if term not in copyright_text:
                    problems.append(
                        f"REUSE.toml: {relative} SPDX-FileCopyrightText must include {term!r}")
            resolved[relative] = license_id
        elif target["require_annotation"]:
            problems.append(
                f"REUSE.toml: missing SPDX annotation for {relative}")
        else:
            header_license = _spdx_file_header_license(root / relative)
            if header_license is None:
                problems.append(
                    f"REUSE.toml: {relative} has no annotation or SPDX-License-Identifier header")
            elif header_license != target["license"]:
                problems.append(
                    f"{relative}: SPDX-License-Identifier is {header_license!r}, "
                    f"expected {target['license']!r}")
            else:
                resolved[relative] = header_license

    checks = (
        ("src/remote/aboutdialog.cpp", "SPDXRef-Package-Qbitra", ("licenseDeclared", "licenseConcluded")),
        ("src/remote/translations/qtbase_zh_CN.ts", "SPDXRef-Package-QtTranslations", ("licenseDeclared", "licenseConcluded")),
        ("third_party/artwork/flag-icons-MIT.txt", "SPDXRef-Package-Artwork-Flags", ("licenseDeclared", "licenseConcluded")),
    )
    for relative, package_id, fields in checks:
        license_id = resolved.get(relative)
        package = package_by_id.get(package_id)
        if license_id is None or package is None:
            continue
        for field in fields:
            if package.get(field) != license_id:
                problems.append(
                    f"Qbitra.spdx.json: {package_id} {field} {package.get(field)!r} "
                    f"does not match REUSE record {license_id!r} for {relative}")


def parse_legal_whitelist(source):
    """Return (documents, issues) for legalcontent.cpp's explicit whitelist.

    issues contains ("inventory-count", n), ("non-literal", None) or
    ("duplicate", name) tuples; documents is None when the single explicit
    inventory declaration is missing.
    """
    inventories = re.findall(
        r"\bstatic\s+const\s+QStringList\s+documents\s*\{([^{}]*)\}\s*;", source, re.S)
    if len(inventories) != 1:
        return None, [("inventory-count", len(inventories))]
    inventory = re.sub(r"//[^\n]*|/\*.*?\*/", "", inventories[0], flags=re.S)
    literal = re.compile(r'u"([^"\n]*)"_s')
    documents = literal.findall(inventory)
    issues = []
    if literal.sub("", inventory).strip(" \t\r\n,"):
        issues.append(("non-literal", None))
    for name, count in sorted(Counter(documents).items()):
        if count > 1:
            issues.append(("duplicate", name))
    return documents, issues


def _validate_resources(root, document, problems):
    relative = "src/remote/qbitra_legal.qrc"
    path = root / relative
    try:
        resources = ET.parse(path).getroot()
    except (OSError, ET.ParseError) as error:
        problems.append(f"{relative}: cannot read QRC: {error}")
        return
    aliases = {}
    sources = set()
    for group in resources.findall("qresource"):
        if group.get("prefix") != "/qbitra/legal":
            continue
        for element in group.findall("file"):
            alias = element.get("alias", "")
            if alias in aliases:
                problems.append(f"{relative}: duplicate QRC alias: {alias}")
            target = (path.parent / (element.text or "").strip()).resolve()
            try:
                source = target.relative_to(root.resolve()).as_posix()
            except ValueError:
                problems.append(f"{relative}: QRC source outside root: {element.text}")
                continue
            aliases[alias] = source
            sources.add(source)
            if not target.is_file():
                problems.append(f"{relative}: missing QRC source: {source}")
            if "/" in alias and alias != source:
                problems.append(f"{relative}: canonical QRC alias {alias} embeds {source}")
    for alias, source in (("Qbitra.spdx.json", "Qbitra.spdx.json"),
                          ("licensepresentation.json", "src/remote/licensepresentation.json")):
        if aliases.get(alias) != source:
            problems.append(f"{relative}: missing or mismatched QRC alias: {alias}")
    legal_path = root / "src/remote/legalcontent.cpp"
    try:
        source = legal_path.read_text(encoding="utf-8")
    except (OSError, UnicodeError) as error:
        problems.append(f"{legal_path}: cannot read legal whitelist: {error}")
        return
    documents, issues = parse_legal_whitelist(source)
    if documents is None:
        problems.append("legalcontent.cpp: expected one explicit legal whitelist")
        return
    if any(kind == "non-literal" for kind, _ in issues):
        problems.append("legalcontent.cpp: non-literal legal whitelist entry")
    if any(kind == "duplicate" for kind, _ in issues):
        problems.append("legalcontent.cpp: duplicate legal whitelist entry")
    expected = set(documents)
    for name in sorted(expected):
        if aliases.get(name) != name:
            problems.append(f"{relative}: missing or mismatched canonical QRC alias: {name}")
    actual = sources - {"src/remote/licensepresentation.json"}
    for name in sorted(actual - expected):
        problems.append(f"legalcontent.cpp: missing legal whitelist entry: {name}")
    for name in sorted(expected - actual):
        problems.append(f"legalcontent.cpp: whitelist document has no QRC source: {name}")

    presentation = _load_json(root, "src/remote/licensepresentation.json", problems)
    if not isinstance(presentation, dict):
        problems.append("licensepresentation.json: expected presentation object")
    else:
        packages = {package.get("SPDXID") for package in document.get("packages", [])
                    if isinstance(package, dict)}
        components = presentation.get("components")
        licenses = presentation.get("licenses")
        if not isinstance(components, dict) or not isinstance(licenses, dict):
            problems.append("licensepresentation.json: expected component and license maps")
        else:
            for package_id, component in components.items():
                if package_id not in packages:
                    problems.append(f"licensepresentation.json: unknown component: {package_id}")
                if not isinstance(component, dict) or not isinstance(component.get("documents"), list):
                    problems.append(f"licensepresentation.json: invalid component: {package_id}")
                    continue
                for name in component["documents"]:
                    if not isinstance(name, str) or name not in expected or aliases.get(name) != name:
                        problems.append(f"licensepresentation.json: invalid presentation document: {name}")
            license_ids = {path.stem for path in (root / "LICENSES").glob("*.txt")}
            if set(licenses) != license_ids:
                problems.append("licensepresentation.json: license map differs from LICENSES inventory")
            for license_id, info in licenses.items():
                name = info.get("document") if isinstance(info, dict) else None
                if name != f"LICENSES/{license_id}.txt" or aliases.get(name) != name:
                    problems.append(f"licensepresentation.json: invalid presentation document: {name}")

    deploy_path = root / "tools/deploy-remote.ps1"
    try:
        deploy = deploy_path.read_text(encoding="utf-8")
    except (OSError, UnicodeError) as error:
        problems.append(f"{deploy_path}: cannot read deployment inventory: {error}")
        return
    inventories = re.findall(r"\$standardLicenses\s*=\s*@\(([^)]*)\)", deploy, re.S)
    licenses = re.findall(r"'([^'\n]+)'", inventories[0]) if len(inventories) == 1 else []
    expected_licenses = {f"{name}.txt" for name in (*STANDARD_LICENSE_IDS, *EXTRACTED_LICENSE_IDS)}
    if set(licenses) != expected_licenses or len(licenses) != len(set(licenses)):
        problems.append("deploy-remote.ps1: deployment license inventory differs from LICENSES")
    inventories = re.findall(r"\$legalDocuments\s*=\s*@\(([^)]*)\)", deploy, re.S)
    documents = re.findall(r"'([^'\n]+)'", inventories[0]) if len(inventories) == 1 else []
    deployed = set(documents) | {f"LICENSES/{name}" for name in licenses}
    if deployed != expected or len(documents) != len(set(documents)):
        problems.append("deploy-remote.ps1: deployment document inventory differs from legal whitelist: "
                        + ", ".join(sorted(deployed ^ expected)))


def validate_release_sbom(root):
    """Return a list of human-readable consistency problems for root's SBOM."""
    root = Path(root)
    problems = []
    sbom_path = root / "Qbitra.spdx.json"
    if not sbom_path.is_file():
        return [f"Qbitra.spdx.json: missing release SBOM at {sbom_path}"]
    try:
        text = sbom_path.read_text(encoding="utf-8")
    except UnicodeDecodeError as error:
        return [f"Qbitra.spdx.json: not valid UTF-8: {error}"]
    try:
        document = json.loads(text)
    except json.JSONDecodeError as error:
        return [f"Qbitra.spdx.json: invalid JSON: {error}"]
    if not isinstance(document, dict):
        return ["Qbitra.spdx.json: top-level JSON value must be an object"]

    cmake_version = _validate_structure(document, root, problems)
    package_by_id = _validate_packages(document, cmake_version, problems)
    _validate_relationships(document, package_by_id, problems)
    _validate_licenses(document, package_by_id, root, problems)
    _validate_artwork_manifest(root, package_by_id, problems)
    _validate_qt_manifest(root, package_by_id, problems)
    _validate_translations_manifest(root, package_by_id, problems)
    _validate_windows_manifest(root, package_by_id, problems)
    _validate_notices(root, problems)
    _validate_reuse(root, package_by_id, problems)
    _validate_resources(root, document, problems)
    return problems


def main(argv=None):
    parser = argparse.ArgumentParser(
        description="Validate Qbitra.spdx.json against Qbitra release records")
    parser.add_argument(
        "--root",
        type=Path,
        default=Path(__file__).resolve().parents[1],
        help="repository root containing Qbitra.spdx.json",
    )
    args = parser.parse_args(argv)
    problems = validate_release_sbom(args.root)
    if problems:
        for problem in problems:
            print(problem, file=sys.stderr)
        print(
            f"release SBOM validation failed with {len(problems)} problem(s)",
            file=sys.stderr)
        return 1
    print(f"release SBOM validation passed: {args.root / 'Qbitra.spdx.json'}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
