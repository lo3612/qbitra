#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
# SPDX-License-Identifier: GPL-3.0-or-later
"""Regression checks for generated legal notices and active source URLs.

The artwork notice is generated only by tools/check_artwork_notices.py. Both
distributed copies must stay byte-identical to that renderer, and the
user-facing documents must not regress to superseded repository URLs or
mutable branch links. No network access is used.
"""

import importlib.util
import json
from pathlib import Path
import re
import shutil
import sys
import tempfile
import tomllib
import unittest
from unittest import mock
import xml.etree.ElementTree as ET


sys.dont_write_bytecode = True

ROOT = Path(__file__).resolve().parents[2]
TOOL = ROOT / "tools/check_artwork_notices.py"
TOOL_SBOM = ROOT / "tools/check_release_sbom.py"
SBOM = ROOT / "Qbitra.spdx.json"
MANIFEST = ROOT / "third_party/artwork/artwork-manifest.json"
NOTICES = (
    ROOT / "third_party/artwork/ARTWORK_NOTICES.txt",
    ROOT / "LICENSES/LicenseRef-Artwork-Notices.txt",
)
ACTIVE_TEXTS = (
    "README.md",
    "AUTHORS",
    "THIRD_PARTY_NOTICES.md",
    "Qbitra.spdx.json",
    "src/remote/aboutdialog.cpp",
    # 展示映射和新源码也遵守用户可见链接的来源约定。
    "src/remote/licensepresentation.json",
    "src/remote/licensepage.cpp",
    "src/remote/licensepage.h",
    "src/remote/releasesbom.cpp",
    "src/remote/releasesbom.h",
)
SAMPLE_FILES = (
    "Qbitra.spdx.json",
    "CMakeLists.txt",
    "COPYING",
    "COPYING.GPLv2",
    "COPYING.GPLv3",
    "REUSE.toml",
    "src/remote/aboutdialog.cpp",
    "src/remote/aboutdialog.h",
    # 样本根目录携带同一份展示资源，避免校验器读取主树中的副本。
    "src/remote/licensepresentation.json",
    "src/remote/qbitra_legal.qrc",
    "src/remote/licensepage.cpp",
    "src/remote/licensepage.h",
    "src/remote/releasesbom.cpp",
    "src/remote/releasesbom.h",
    "src/remote/translations/qtbase_zh_CN.ts",
)
SAMPLE_DIRS = ("LICENSES", "third_party")
EXPECTED_LICENSE_FILES = (
    "BSD-2-Clause.txt", "CC-BY-4.0.txt", "GPL-2.0-or-later.txt",
    "GPL-3.0-only.txt", "GPL-3.0-or-later.txt", "LGPL-3.0-only.txt",
    "LGPL-3.0-or-later.txt", "LicenseRef-Artwork-Notices.txt",
    "LicenseRef-GNU-License-Document.txt", "LicenseRef-LGPL-version-unspecified.txt",
    "LicenseRef-Qt-Commercial.txt", "LicenseRef-Qt-Notices.txt", "MIT.txt",
)
LEGACY_REPOSITORY_NAMES = ("qbitra-remote", "qbittorrent-remote")
MUTABLE_REFERENCE = re.compile(
    r"https://github\.com/[^/\s)]+/[^/\s)]+/(?:tree|blob)/(?:main|master)(?=[/)#?\s]|$)")
NON_QBITRA_OWNER_LINK = re.compile(r"https?://github\.com/lo3612/(?!qbitra\b)")
PLAINTEXT_LINK = re.compile(r"http://(?!localhost\b|127\.0\.0\.1\b)")


def load_tool():
    spec = importlib.util.spec_from_file_location("check_artwork_notices", TOOL)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def load_sbom_tool():
    spec = importlib.util.spec_from_file_location("check_release_sbom", TOOL_SBOM)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def write_sbom(root, document):
    (root / "Qbitra.spdx.json").write_text(
        json.dumps(document, ensure_ascii=False, indent=2) + "\n",
        encoding="utf-8", newline="\n")


def active_texts():
    yield from (ROOT / name for name in ACTIVE_TEXTS)
    yield from sorted((ROOT / "doc").glob("*.md"))


def active_text(path):
    text = path.read_text(encoding="utf-8")
    if path == SBOM:
        # extractedText is verbatim upstream legal/notice material and must not
        # be rewritten; scan every SBOM-authored field for URL conventions.
        document = json.loads(text)
        for info in document.get("hasExtractedLicensingInfos", []):
            info.pop("extractedText", None)
        return json.dumps(document, ensure_ascii=False)
    return text


def stale_url_problems(relative, text):
    problems = []
    for marker in LEGACY_REPOSITORY_NAMES:
        if marker in text:
            problems.append(f"{relative}: legacy repository name {marker}")
    for match in MUTABLE_REFERENCE.finditer(text):
        problems.append(f"{relative}: mutable branch link {match.group(0)}")
    for match in NON_QBITRA_OWNER_LINK.finditer(text):
        problems.append(f"{relative}: non-canonical project link {match.group(0)}")
    for match in PLAINTEXT_LINK.finditer(text):
        problems.append(f"{relative}: plaintext link {match.group(0)}")
    return problems


def sample_manifest():
    return {
        "review_date": "2026-01-02",
        "upstream_commit": "0" * 40,
        "families": {
            "sample": {
                "name": "Sample family",
                "license": "GPL-3.0-or-later",
                "attribution": "Sample author",
                "evidence": "Synthetic test input",
                "pending": "None",
                "texts": ["LICENSE-EXAMPLE.txt"],
            },
        },
        "files": [
            {
                "path": "sample.svg",
                "family": "sample",
                "resources": [":/sample.svg"],
            },
        ],
        "text_sources": {
            "LICENSE-EXAMPLE.txt": {
                "url": "https://example.invalid/LICENSE",
                "status": "Synthetic test input",
            },
        },
    }


class NoticeCopiesTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tool = load_tool()
        cls.manifest = json.loads(MANIFEST.read_text(encoding="utf-8"))

    def test_both_distributed_copies_match_the_renderer(self):
        expected = self.tool.render(self.manifest)
        for path in NOTICES:
            with self.subTest(path=path.relative_to(ROOT).as_posix()):
                self.assertEqual(path.read_bytes(), expected)

    def test_sync_detects_drift_and_write_repairs_both_copies(self):
        manifest = sample_manifest()
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            directory = root / "third_party/artwork"
            directory.mkdir(parents=True)
            (root / "LICENSES").mkdir()
            (root / "LICENSE-EXAMPLE.txt").write_text("sample license\n", encoding="utf-8")
            first = directory / "ARTWORK_NOTICES.txt"
            second = root / "LICENSES/LicenseRef-Artwork-Notices.txt"

            with mock.patch.object(self.tool, "ROOT", root), \
                    mock.patch.object(self.tool, "DIRECTORY", directory):
                self.tool.sync_notices(manifest, write=True)
                expected = self.tool.render(manifest)
                self.assertEqual(first.read_bytes(), expected)
                self.assertEqual(second.read_bytes(), expected)

                second.write_bytes(b"drifted\n")
                with self.assertRaisesRegex(ValueError, "LicenseRef-Artwork-Notices"):
                    self.tool.sync_notices(manifest)

                first.write_bytes(b"drifted\n")
                with self.assertRaisesRegex(ValueError, "ARTWORK_NOTICES"):
                    self.tool.sync_notices(manifest)

                self.tool.sync_notices(manifest, write=True)
                self.assertEqual(first.read_bytes(), expected)
                self.assertEqual(second.read_bytes(), expected)


class ActiveSourceUrlTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.manifest = json.loads(MANIFEST.read_text(encoding="utf-8"))

    def test_user_facing_texts_have_no_superseded_repository_url(self):
        problems = []
        for path in active_texts():
            problems.extend(stale_url_problems(
                path.relative_to(ROOT).as_posix(), active_text(path)))
        self.assertEqual(problems, [])

    def test_stale_url_detector_catches_legacy_forms(self):
        problems = stale_url_problems("sample.md", "\n".join((
            "https://github.com/lo3612/qbitra-remote",
            "https://github.com/lo3612/qbittorrent-remote/issues",
            "https://github.com/qbittorrent/qBittorrent/tree/master",
            "https://github.com/lo3612/other-project",
            "http://example.org/project",
        )))
        joined = "\n".join(problems)
        for expected in (
            "legacy repository name qbitra-remote",
            "legacy repository name qbittorrent-remote",
            "mutable branch link",
            "non-canonical project link",
            "plaintext link",
        ):
            self.assertIn(expected, joined, problems)

    def test_stale_url_detector_accepts_canonical_pinned_links(self):
        self.assertEqual(stale_url_problems("sample.md", "\n".join((
            '<a href="https://github.com/lo3612/qbitra">Source</a>',
            "<https://github.com/lo3612/qbitra/releases>",
            "https://github.com/qbittorrent/qBittorrent/tree/" + "0" * 40,
            "https://github.com/lipis/flag-icons/tree/v7.2.3",
        ))), [])

    def test_recorded_notice_sources_are_pinned_https_references(self):
        problems = []
        for name, source in self.manifest["text_sources"].items():
            url = source["url"]
            if not url.startswith("https://"):
                problems.append(f"{name}: not HTTPS: {url}")
            if not re.search(r"(?:[0-9a-f]{40}|/refs/tags/|/v\d|/tree/|/blob/|/tar\.gz/)", url):
                problems.append(f"{name}: not pinned to a tag or commit: {url}")
        self.assertEqual(problems, [])


class ReleaseSbomConsistencyTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tool = load_sbom_tool()

    def make_sample_root(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        root = Path(temporary.name)
        for relative in SAMPLE_FILES:
            target = root / relative
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(ROOT / relative, target)
        for relative in SAMPLE_DIRS:
            shutil.copytree(ROOT / relative, root / relative)
        return root

    def read_document(self, root):
        return json.loads((root / "Qbitra.spdx.json").read_text(encoding="utf-8"))

    def assert_problem(self, problems, *fragments):
        self.assertTrue(problems, "expected validation to fail")
        joined = "\n".join(problems)
        for fragment in fragments:
            self.assertIn(fragment, joined, problems)

    def test_release_sbom_passes_all_consistency_checks(self):
        self.assertEqual(self.tool.validate_release_sbom(ROOT), [])

    def test_unmodified_sample_copy_passes(self):
        root = self.make_sample_root()
        self.assertEqual(self.tool.validate_release_sbom(root), [])

    def test_missing_component_fails(self):
        root = self.make_sample_root()
        document = self.read_document(root)
        document["packages"] = [
            package for package in document["packages"]
            if package.get("SPDXID") != "SPDXRef-Package-Artwork-Flags"
        ]
        write_sbom(root, document)
        self.assert_problem(
            self.tool.validate_release_sbom(root),
            "SPDXRef-Package-Artwork-Flags", "missing expected package")

    def test_tampered_license_expression_fails(self):
        root = self.make_sample_root()
        document = self.read_document(root)
        for package in document["packages"]:
            if package.get("SPDXID") == "SPDXRef-Package-QtBase":
                package["licenseConcluded"] = "GPL-3.0-or-later"
        write_sbom(root, document)
        self.assert_problem(
            self.tool.validate_release_sbom(root),
            "SPDXRef-Package-QtBase", "LGPL-3.0-only")

    def test_qt_commercial_option_has_verbatim_extracted_text(self):
        document = self.read_document(ROOT)
        infos = {info["licenseId"]: info for info in document["hasExtractedLicensingInfos"]}
        self.assertEqual(
            infos["LicenseRef-Qt-Commercial"]["extractedText"].encode("utf-8"),
            (ROOT / "LICENSES/LicenseRef-Qt-Commercial.txt").read_bytes())
        self.assertEqual(self.tool.validate_release_sbom(ROOT), [])

    def test_deleting_any_referenced_license_info_fails(self):
        references = (
            "LicenseRef-Artwork-Notices", "LicenseRef-Qt-Notices",
            "LicenseRef-Qt-Commercial", "LicenseRef-GNU-License-Document",
            "LicenseRef-LGPL-version-unspecified",
        )
        for reference in references:
            with self.subTest(reference=reference):
                root = self.make_sample_root()
                document = self.read_document(root)
                document["packages"][0]["licenseDeclared"] = reference
                document["hasExtractedLicensingInfos"] = [
                    info for info in document["hasExtractedLicensingInfos"]
                    if info["licenseId"] != reference
                ]
                write_sbom(root, document)
                self.assert_problem(
                    self.tool.validate_release_sbom(root),
                    f"license reference {reference} has no extracted licensing info")

    def test_unknown_license_refs_in_file_and_snippet_expressions_fail(self):
        for collection, field in (("files", "licenseConcluded"),
                                  ("files", "licenseInfoInFiles"),
                                  ("snippets", "licenseInfoInSnippets")):
            with self.subTest(collection=collection, field=field):
                root = self.make_sample_root()
                document = self.read_document(root)
                reference = "LicenseRef-Unrecorded"
                value = [reference] if field.startswith("licenseInfo") else reference
                document[collection] = [{"SPDXID": "SPDXRef-Sample", field: value}]
                write_sbom(root, document)
                self.assert_problem(
                    self.tool.validate_release_sbom(root),
                    f"license reference {reference} has no extracted licensing info")

    def test_commercial_text_changed_in_both_copies_fails(self):
        root = self.make_sample_root()
        document = self.read_document(root)
        for info in document["hasExtractedLicensingInfos"]:
            if info["licenseId"] == "LicenseRef-Qt-Commercial":
                info["extractedText"] += "altered\n"
                (root / "LICENSES/LicenseRef-Qt-Commercial.txt").write_bytes(
                    info["extractedText"].encode("utf-8"))
        write_sbom(root, document)
        self.assert_problem(
            self.tool.validate_release_sbom(root),
            "LicenseRef-Qt-Commercial", "authoritative Qt 6.12.0 SBOM", "SHA256")

    def test_commercial_file_has_its_own_reuse_annotation(self):
        reuse = tomllib.loads((ROOT / "REUSE.toml").read_text(encoding="utf-8"))
        annotations = [annotation for annotation in reuse["annotations"]
                       if "LICENSES/LicenseRef-Qt-Commercial.txt" in annotation.get("path", [])]
        self.assertEqual(len(annotations), 1)
        self.assertEqual(annotations[0]["SPDX-License-Identifier"], "LicenseRef-Qt-Commercial")
        self.assertIn("The Qt Company", " ".join(annotations[0]["SPDX-FileCopyrightText"]))

    def test_missing_commercial_reuse_annotation_fails(self):
        root = self.make_sample_root()
        reuse_path = root / "REUSE.toml"
        text = reuse_path.read_text(encoding="utf-8").replace(
            'path = ["LICENSES/LicenseRef-Qt-Commercial.txt"]',
            'path = ["unused-commercial-notice.txt"]')
        reuse_path.write_text(text, encoding="utf-8", newline="\n")
        self.assert_problem(
            self.tool.validate_release_sbom(root),
            "REUSE.toml: missing SPDX annotation for LICENSES/LicenseRef-Qt-Commercial.txt")

    def test_tampered_extracted_text_fails(self):
        for reference in (
            "LicenseRef-Artwork-Notices", "LicenseRef-Qt-Notices",
            "LicenseRef-Qt-Commercial", "LicenseRef-GNU-License-Document",
            "LicenseRef-LGPL-version-unspecified",
        ):
            with self.subTest(reference=reference):
                root = self.make_sample_root()
                document = self.read_document(root)
                for info in document["hasExtractedLicensingInfos"]:
                    if info["licenseId"] == reference:
                        info["extractedText"] += "altered\n"
                write_sbom(root, document)
                self.assert_problem(
                    self.tool.validate_release_sbom(root), reference, "extractedText")

    def test_artwork_conclusions_retain_manifest_and_reuse_grants(self):
        document = self.read_document(ROOT)
        packages = {package["SPDXID"]: package for package in document["packages"]}
        manifest = json.loads(MANIFEST.read_text(encoding="utf-8"))
        reuse = tomllib.loads((ROOT / "REUSE.toml").read_text(encoding="utf-8"))
        for package_id, family, path, expression in (
            ("SPDXRef-Package-Artwork-QbitraBranding", "qbitra-branding",
             "src/remote/qbitra.svg", "GPL-2.0-or-later AND GPL-3.0-or-later"),
            ("SPDXRef-Package-Artwork-LaCapitaine", "lacapitaine",
             "src/icons/ip-blocked.svg", "GPL-3.0-or-later AND MIT"),
        ):
            with self.subTest(package=package_id):
                self.assertEqual(packages[package_id]["licenseDeclared"], expression)
                self.assertEqual(packages[package_id]["licenseConcluded"], expression)
                annotation = next(annotation for annotation in reuse["annotations"]
                                  if path in annotation.get("path", [])
                                  and annotation["precedence"] == "override")
                self.assertEqual(annotation["SPDX-License-Identifier"], expression)
                for license_id in expression.split(" AND "):
                    self.assertIn(license_id, manifest["families"][family]["license"])
        for package_id in ("SPDXRef-Package-QtBase", "SPDXRef-Package-QtSvg"):
            self.assertIn("LicenseRef-Qt-Commercial OR", packages[package_id]["licenseDeclared"])
            self.assertEqual(packages[package_id]["licenseConcluded"], "LGPL-3.0-only")

    def test_external_windows_runtime_requires_depends_on(self):
        document = self.read_document(ROOT)
        runtime = next(package for package in document["packages"]
                       if package["SPDXID"] == "SPDXRef-Package-Windows-VCRedist")
        self.assertEqual(runtime["licenseDeclared"], "NOASSERTION")
        self.assertEqual(runtime["licenseConcluded"], "NOASSERTION")
        relationships = [relationship for relationship in document["relationships"]
                         if relationship["relatedSpdxElement"]
                         == "SPDXRef-Package-Windows-VCRedist"]
        self.assertEqual(relationships, [{
            "spdxElementId": "SPDXRef-Package-Qbitra",
            "relationshipType": "DEPENDS_ON",
            "relatedSpdxElement": "SPDXRef-Package-Windows-VCRedist",
        }])
        self.assertEqual(self.tool.validate_release_sbom(ROOT), [])

    def test_external_windows_runtime_changed_to_contains_fails(self):
        root = self.make_sample_root()
        document = self.read_document(root)
        for relationship in document["relationships"]:
            if relationship["relatedSpdxElement"] == "SPDXRef-Package-Windows-VCRedist":
                relationship["relationshipType"] = "CONTAINS"
        write_sbom(root, document)
        self.assert_problem(
            self.tool.validate_release_sbom(root),
            "missing relationship SPDXRef-Package-Qbitra DEPENDS_ON SPDXRef-Package-Windows-VCRedist",
            "unexpected relationship SPDXRef-Package-Qbitra CONTAINS SPDXRef-Package-Windows-VCRedist")

    def test_relationship_drift_or_deletion_fails(self):
        with self.subTest(mutation="deleted"):
            root = self.make_sample_root()
            document = self.read_document(root)
            document["relationships"] = [
                relationship for relationship in document["relationships"]
                if not (
                    relationship.get("relationshipType") == "CONTAINS"
                    and relationship.get("relatedSpdxElement")
                    == "SPDXRef-Package-Artwork-Flags")
            ]
            write_sbom(root, document)
            self.assert_problem(
                self.tool.validate_release_sbom(root),
                "CONTAINS", "SPDXRef-Package-Artwork-Flags")
        with self.subTest(mutation="drifted"):
            root = self.make_sample_root()
            document = self.read_document(root)
            for relationship in document["relationships"]:
                if (
                    relationship.get("relationshipType") == "CONTAINS"
                    and relationship.get("relatedSpdxElement")
                    == "SPDXRef-Package-Artwork-Flags"
                ):
                    relationship["relatedSpdxElement"] = "SPDXRef-Package-Artwork-QbtLogo"
            write_sbom(root, document)
            self.assert_problem(
                self.tool.validate_release_sbom(root),
                "CONTAINS", "SPDXRef-Package-Artwork-Flags")

    def test_malformed_json_and_wrong_spdx_version_fail(self):
        with self.subTest(mutation="malformed-json"):
            root = self.make_sample_root()
            (root / "Qbitra.spdx.json").write_text(
                "{not valid json", encoding="utf-8", newline="\n")
            self.assert_problem(
                self.tool.validate_release_sbom(root),
                "Qbitra.spdx.json", "invalid JSON")
        with self.subTest(mutation="wrong-spdx-version"):
            root = self.make_sample_root()
            document = self.read_document(root)
            document["spdxVersion"] = "SPDX-2.2"
            write_sbom(root, document)
            self.assert_problem(
                self.tool.validate_release_sbom(root),
                "spdxVersion", "SPDX-2.3")

    def test_extra_license_file_fails(self):
        root = self.make_sample_root()
        (root / "LICENSES/LicenseRef-Extra.txt").write_text(
            "extra\n", encoding="utf-8", newline="\n")
        self.assert_problem(
            self.tool.validate_release_sbom(root),
            "LICENSES", "LicenseRef-Extra.txt")

    def test_missing_license_file_fails(self):
        with self.subTest(missing="standard-license"):
            root = self.make_sample_root()
            (root / "LICENSES/MIT.txt").unlink()
            self.assert_problem(
                self.tool.validate_release_sbom(root),
                "LICENSES", "MIT.txt")
        with self.subTest(missing="extracted-license"):
            root = self.make_sample_root()
            (root / "LICENSES/LicenseRef-Qt-Notices.txt").unlink()
            self.assert_problem(
                self.tool.validate_release_sbom(root),
                "LicenseRef-Qt-Notices", "extractedText")


class SbomDeliverySyncTest(unittest.TestCase):
    """Keep the embedded, deployed and packaged SBOM inventories in step."""

    def test_qrc_embeds_all_thirteen_license_files(self):
        document = ET.parse(ROOT / "src/remote/qbitra_legal.qrc").getroot()
        aliases = {element.get("alias"): element.text for element in document.iter("file")
                   if element.get("alias", "").startswith("LICENSES/")}
        self.assertEqual(aliases, {
            "LICENSES/" + name: "../../LICENSES/" + name
            for name in EXPECTED_LICENSE_FILES
        })
        self.assertEqual(
            sorted(path.name for path in (ROOT / "LICENSES").iterdir()),
            list(EXPECTED_LICENSE_FILES))

    def test_bundle_verifier_has_independent_thirteen_file_inventory(self):
        source = (ROOT / "src/remote/aboutdialog.cpp").read_text(encoding="utf-8")
        inventory = source.split("QStringList standardLicenseFiles()", 1)[1].split("}", 1)[0]
        self.assertEqual(re.findall(r'u"([^"\n]+\.txt)"_s', inventory),
                         list(EXPECTED_LICENSE_FILES))

    def test_desktop_checks_have_independent_thirteen_file_inventory(self):
        source = (ROOT / "tests/remote/desktop_checks.cpp").read_text(encoding="utf-8")
        inventory = source.split("const QStringList licenseNames", 1)[1].split("};", 1)[0]
        self.assertEqual(re.findall(r'u"([^"\n]+\.txt)"_s', inventory),
                         list(EXPECTED_LICENSE_FILES))

    def test_deploy_script_copies_all_thirteen_license_files(self):
        deploy = (ROOT / "tools/deploy-remote.ps1").read_text(encoding="utf-8")
        inventory = deploy.split("$standardLicenses = @(", 1)[1].split(")", 1)[0]
        self.assertEqual(re.findall(r"'([^'\n]+\.txt)'", inventory),
                         list(EXPECTED_LICENSE_FILES))

    def test_qrc_embeds_the_release_sbom_at_the_legal_root(self):
        document = ET.parse(ROOT / "src/remote/qbitra_legal.qrc").getroot()
        aliases = {element.get("alias"): element.text for element in document.iter("file")}
        self.assertEqual(aliases.get("Qbitra.spdx.json"), "../../Qbitra.spdx.json")

    def test_deploy_script_copies_the_sbom_before_verifying_the_bundle(self):
        deploy = (ROOT / "tools/deploy-remote.ps1").read_text(encoding="utf-8")
        self.assertIn("'Qbitra.spdx.json'", deploy)
        self.assertLess(
            deploy.index("'Qbitra.spdx.json'"),
            deploy.index("--verify-license-bundle $targetDirectory"),
            "the deployed SBOM must exist before the embedded/deployed comparison")

    def test_package_script_ships_and_reconciles_the_sbom(self):
        package = (ROOT / "tools/package_release.py").read_text(encoding="utf-8")
        self.assertIn('"Qbitra.spdx.json"', package)
        self.assertIn('arguments.runtime / "Qbitra.spdx.json"', package)


class LicensePresentationConsistencyTest(unittest.TestCase):
    """展示映射只补充文案与入口，组件和许可事实仍由发行 SBOM 提供。"""

    def read_presentation(self):
        path = ROOT / "src/remote/licensepresentation.json"
        self.assertTrue(path.is_file(), "missing src/remote/licensepresentation.json")
        return json.loads(path.read_text(encoding="utf-8"))

    def read_sbom(self):
        return json.loads(SBOM.read_text(encoding="utf-8"))

    def legal_resources(self):
        path = ROOT / "src/remote/qbitra_legal.qrc"
        document = ET.parse(path).getroot()
        resources = {}
        for group in document.findall("qresource"):
            if group.get("prefix") != "/qbitra/legal":
                continue
            for element in group.findall("file"):
                alias = element.get("alias")
                self.assertNotIn(alias, resources, f"duplicate legal resource alias: {alias}")
                resources[alias] = (path.parent / element.text).resolve()
        return resources

    def assert_translation_key(self, value):
        # 自有文案采用可翻译的英文源字符串，不把本地化结果写入映射。
        self.assertIsInstance(value, str)
        self.assertTrue(value)
        self.assertEqual(value, value.strip())
        self.assertRegex(value, r"^[\x20-\x7e]+$")
        self.assertRegex(value, r"[A-Za-z]")

    def assert_legal_document(self, relative, resources):
        # 只接受规范的源码相对离线路径；拒绝 URL、转义、遍历和旧短别名。
        self.assertIsInstance(relative, str)
        self.assertTrue(relative)
        self.assertNotRegex(relative, r"[\\:%?#\x00-\x20\x7f]")
        self.assertTrue(all(part not in ("", ".", "..") for part in relative.split("/")),
                        f"non-canonical legal document: {relative}")
        target = (ROOT / relative).resolve()
        self.assertTrue(target.is_relative_to(ROOT.resolve()), relative)
        self.assertTrue(target.is_file(), f"missing legal document: {relative}")
        self.assertIn(relative, resources, f"legal document has no QRC alias: {relative}")
        self.assertEqual(resources[relative], target,
                         f"QRC alias does not embed the canonical file: {relative}")

    def test_qrc_embeds_the_presentation_at_the_legal_root(self):
        resources = self.legal_resources()
        self.assertTrue("licensepresentation.json" in resources,
                        "missing legal QRC alias: licensepresentation.json")
        self.assertEqual(resources["licensepresentation.json"],
                         (ROOT / "src/remote/licensepresentation.json").resolve())
        self.assertTrue(resources["licensepresentation.json"].is_file())

    def test_presentation_has_only_component_and_license_maps(self):
        document = self.read_presentation()
        self.assertIsInstance(document, dict)
        self.assertEqual(set(document), {"components", "licenses"})
        for collection in ("components", "licenses"):
            self.assertIsInstance(document[collection], dict)
            self.assertTrue(document[collection])

    def test_component_map_references_sbom_packages_without_a_second_inventory(self):
        # 映射允许缺项，新增包由窗口回退展示；仅拒绝不存在于 SBOM 的陈旧映射。
        package_ids = {package["SPDXID"] for package in self.read_sbom()["packages"]}
        self.assertTrue(set(self.read_presentation()["components"]).issubset(package_ids))

    def test_components_contain_only_display_properties_not_sbom_facts(self):
        forbidden = {"version", "versionInfo", "licenseConcluded", "licenseDeclared",
                     "copyright", "copyrightText", "sourceInfo", "downloadLocation"}
        for package_id, component in self.read_presentation()["components"].items():
            with self.subTest(package=package_id):
                self.assertIsInstance(component, dict)
                self.assertEqual(set(component) & forbidden, set(),
                                 "SBOM facts must not be copied into the display map")
                self.assertEqual(set(component),
                                 {"name", "description", "group", "order", "documents"})
                for field in ("name", "description", "group"):
                    self.assert_translation_key(component[field])
                self.assertIs(type(component["order"]), int)

    def test_license_map_covers_every_license_file_and_extracted_reference(self):
        licenses = self.read_presentation()["licenses"]
        # 从真实 LICENSES 清单取预期集合，保留旧十三文件独立清单的覆盖。
        license_ids = {path.stem for path in (ROOT / "LICENSES").glob("*.txt")}
        self.assertEqual(set(licenses), license_ids)
        extracted_ids = {info["licenseId"]
                         for info in self.read_sbom()["hasExtractedLicensingInfos"]}
        self.assertEqual({license_id for license_id in licenses
                          if license_id.startswith("LicenseRef-")}, extracted_ids)

    def test_licenses_contain_only_explanation_and_canonical_embedded_document(self):
        resources = self.legal_resources()
        for license_id, license_info in self.read_presentation()["licenses"].items():
            with self.subTest(license=license_id):
                self.assertIsInstance(license_info, dict)
                self.assertEqual(set(license_info), {"explanation", "document"})
                self.assert_translation_key(license_info["explanation"])
                self.assertEqual(license_info["document"], f"LICENSES/{license_id}.txt")
                self.assert_legal_document(license_info["document"], resources)

    def test_component_documents_are_canonical_offline_files_embedded_by_qrc(self):
        resources = self.legal_resources()
        for package_id, component in self.read_presentation()["components"].items():
            with self.subTest(package=package_id):
                documents = component["documents"]
                self.assertIsInstance(documents, list)
                for relative in documents:
                    self.assert_legal_document(relative, resources)
                self.assertEqual(len(documents), len(set(documents)),
                                 "duplicate component document entry")

    def test_new_sources_do_not_hardcode_the_complete_sbom_package_inventory(self):
        package_ids = {package["SPDXID"] for package in self.read_sbom()["packages"]}
        hardcoded_ids = set()
        for relative in ("src/remote/licensepage.cpp", "src/remote/licensepage.h",
                         "src/remote/releasesbom.cpp", "src/remote/releasesbom.h"):
            path = ROOT / relative
            self.assertTrue(path.is_file(), f"missing {relative}")
            source = path.read_text(encoding="utf-8")
            hardcoded_ids.update(re.findall(r"SPDXRef-Package-[A-Za-z0-9.-]+", source))
        # 可识别少量特殊组件，但不能在源码里重新枚举整个发行版组件集合。
        self.assertLess(len(package_ids & hardcoded_ids), len(package_ids),
                        "the release SBOM, not a C++ package table, is the fact source")


if __name__ == "__main__":
    unittest.main()
