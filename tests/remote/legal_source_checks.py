#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
# SPDX-License-Identifier: GPL-3.0-or-later
"""Regression checks for generated legal notices and active source URLs.

The artwork notice is generated only by tools/check_artwork_notices.py. Both
distributed copies must stay byte-identical to that renderer, and the
user-facing documents must not regress to superseded repository URLs or
mutable branch links. No network access is used.
"""

from collections import Counter
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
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
    "src/remote/legalcontent.cpp",
    "AUTHORS",
    "README.md",
    "THIRD_PARTY_NOTICES.md",
    "src/gui/thanks.html",
    "src/gui/translators.html",
    # 样本根目录携带同一份展示资源，避免校验器读取主树中的副本。
    "src/remote/licensepresentation.json",
    "src/remote/qbitra_legal.qrc",
    "src/remote/licensepage.cpp",
    "src/remote/licensepage.h",
    "src/remote/releasesbom.cpp",
    "src/remote/releasesbom.h",
    "src/remote/translations/qtbase_zh_CN.ts",
)
SAMPLE_DIRS = ("LICENSES", "third_party", "doc", "tools", "cmake")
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


def current_release_document_problems(relative, text):
    # 旧图与旧变更记录保留，但不能成为当前版本或当前产物名。
    if relative == "README.md":
        text = re.sub(r'!\[Qbitra 0\.1\.2[^\n]*\n', '', text)
        text = re.sub(r'\*Qbitra 0\.1\.2 historical screenshot.*?\*', '', text, flags=re.S)
    elif relative == "doc/changelog.md":
        text = text.split("## 0.1.2 — 2026-12-05", 1)[0]
    problems = []
    if "0.1.3" not in text:
        problems.append(f"{relative}: missing current version 0.1.3")
    if re.search(r'\b0\.1\.[12]\b', text):
        problems.append(f"{relative}: stale current release version")
    if "Help > About > WebAPI Support" in text:
        problems.append(f"{relative}: obsolete About navigation")
    return problems


def presentation_translation_problems(presentation, translations):
    keys = {component[field] for component in presentation["components"].values()
            for field in ("name", "description", "group")}
    keys.update(info["explanation"] for info in presentation["licenses"].values())
    return translation_key_problems(keys, translations, "Remote::LicensePage")


def translation_key_problems(keys, translations, context_name):
    contexts = [context for context in translations.findall("context")
                if context.findtext("name") == context_name]
    if len(contexts) != 1:
        return [f"{context_name}: expected one context, found {len(contexts)}"]
    messages = {}
    for message in contexts[0].findall("message"):
        messages.setdefault(message.findtext("source"), []).append(message)
    problems = []
    placeholder = re.compile(r"%(?:L?[1-9][0-9]?|L?n)")
    for key in sorted(keys):
        label = f"{context_name}: {key!r}"
        matches = messages.get(key, [])
        if len(matches) != 1:
            problems.append(f"{label}: expected one message, found {len(matches)}")
            continue
        message = matches[0]
        translation = message.find("translation")
        if translation is None:
            problems.append(f"{label}: missing translation")
            continue
        inactive = {"unfinished", "obsolete", "vanished"}
        if message.get("type") in inactive or translation.get("type") in inactive:
            problems.append(f"{label}: translation not finished")
        # 每个复数/长度变体都须完整；占位符可换序，但编号、类型和次数须相同。
        forms = translation.findall("numerusform") or [translation]
        for form in forms:
            for variant in form.findall("lengthvariant") or [form]:
                text = "".join(variant.itertext())
                if not text.strip():
                    problems.append(f"{label}: empty translation")
                if Counter(placeholder.findall(text)) != Counter(placeholder.findall(key)):
                    problems.append(f"{label}: placeholder mismatch")
    return problems


def legal_document_sync_problems(source, resources, root):
    documents, issues = load_sbom_tool().parse_legal_whitelist(source)
    if documents is None:
        count = issues[0][1] if issues else 0
        return [f"expected one static const QStringList documents, found {count}"]
    problems = []
    for kind, value in issues:
        if kind == "non-literal":
            problems.append("non-literal legal whitelist entry")
        elif kind == "duplicate":
            problems.append(f"duplicate legal whitelist entry: {value}")
    root = root.resolve()
    qrc_directory = root / "src/remote"
    sources = set()
    aliases = {}
    for group in resources.findall("qresource"):
        if group.get("prefix") != "/qbitra/legal":
            continue
        for element in group.findall("file"):
            # 以 QRC 所在目录解析源路径，再转为源码根目录相对路径。
            # 旧短 alias 与规范 alias 可嵌入同一文件，源路径去重后再比较。
            try:
                relative = (qrc_directory / (element.text or "").strip()).resolve().relative_to(
                    root).as_posix()
            except ValueError:
                problems.append(f"QRC source outside root: {element.text}")
                continue
            if relative == "src/remote/licensepresentation.json":
                continue
            sources.add(relative)
            alias = element.get("alias", "")
            aliases.setdefault(alias, set()).add(relative)
            if "/" in alias and alias != relative:
                problems.append(f"canonical QRC alias {alias} embeds {relative}")
    # 旧 alias 不能替代生产读取所需的同名规范 alias，包括根目录文档。
    for relative in sorted(set(documents)):
        targets = aliases.get(relative)
        if targets is None:
            problems.append(f"missing canonical QRC alias: {relative}")
        elif targets != {relative}:
            problems.append(f"canonical QRC alias {relative} has mismatched sources: {sorted(targets)}")
    for relative in sorted(sources - set(documents)):
        problems.append(f"missing legal whitelist entry: {relative}")
    for relative in sorted(set(documents) - sources):
        problems.append(f"whitelist document has no QRC source: {relative}")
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


class CurrentReleaseDocumentationTest(unittest.TestCase):
    def test_current_documents_and_artifact_names_are_0_1_3(self):
        problems = []
        for relative in ("README.md", "doc/distribution.md", "doc/development.md",
                         "doc/upstream-parity.md", "doc/upstream-reference.md", "doc/changelog.md"):
            document = (ROOT / relative).read_text(encoding="utf-8")
            problems.extend(current_release_document_problems(relative, document))
            current_document = document.split("## 0.1.2 — 2026-12-05", 1)[0]
            with self.subTest(file=relative):
                self.assertNotRegex(current_document.lower(),
                                    r"unreleased|not a published release|not an accepted|"
                                    r"not a.*release acceptance claim|"
                                    r"their availability is not claimed|"
                                    r"intended (?:artifact|binary|windows|corresponding-source)|"
                                    r"candidate acceptance or\s+publication")
        self.assertEqual(problems, [])
        configuration = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
        self.assertIn("project(Qbitra VERSION 0.1.3", configuration)
        suffix = re.search(
            r'set\s*\(\s*QBITRA_VERSION_SUFFIX\s+"([^"]*)"(?:\s+CACHE\s+STRING\s+"[^"]*")?\s*\)',
            configuration)
        self.assertIsNotNone(suffix, "QBITRA_VERSION_SUFFIX must accept the cache variable form")
        self.assertEqual(suffix.group(1), "", "the released source keeps an empty version suffix")
        self.assertRegex(configuration,
                         r'set\s*\(\s*QBITRA_VERSION_SUFFIX\s+""\s+CACHE\s+STRING\s+')
        changelog = (ROOT / "doc/changelog.md").read_text(encoding="utf-8")
        current = changelog.split("## 0.1.2 — 2026-12-05", 1)[0]
        self.assertRegex(current, r"(?m)^## 0\.1\.3\s*$")
        self.assertIn("Qbitra.spdx.json", current)
        self.assertIn("About", current)
        self.assertIn("## 0.1.1", changelog)

    def test_version_detector_preserves_history_but_rejects_stale_current_names(self):
        history = "## 0.1.3\nAbout and SBOM.\n## 0.1.2 — 2026-12-05\n0.1.1\n"
        self.assertEqual(current_release_document_problems("doc/changelog.md", history), [])
        screenshot = ('Source version 0.1.3\n![Qbitra 0.1.2 screenshot](doc/images/gui.png)\n'
                      '*Qbitra 0.1.2 historical screenshot, not 0.1.3.*\n')
        self.assertEqual(current_release_document_problems("README.md", screenshot), [])
        for text in ("Qbitra 0.1.2", "Qbitra 0.1.3: Qbitra-0.1.2-source.zip",
                     "Qbitra 0.1.3: Help > About > WebAPI Support"):
            with self.subTest(text=text):
                self.assertTrue(current_release_document_problems("doc/distribution.md", text))

    def test_source_url_detector_covers_current_ui_mapping_and_documents(self):
        for relative in ("src/remote/licensepresentation.json", "src/remote/aboutdialog.cpp",
                         "doc/distribution.md", "README.md"):
            with self.subTest(file=relative):
                source = (ROOT / relative).read_text(encoding="utf-8")
                self.assertEqual(stale_url_problems(relative, source), [])
                self.assertTrue(stale_url_problems(
                    relative, source + "\nhttps://github.com/lo3612/qbitra-remote"))


class IsolatedReleaseToolsTest(unittest.TestCase):
    def test_deploy_script_is_ascii_with_spdx_headline_and_parses_in_powershell(self):
        path = ROOT / "tools/deploy-remote.ps1"
        data = path.read_bytes()
        self.assertFalse(data.startswith(b"\xef\xbb\xbf"))
        self.assertTrue(data.startswith(b"# SPDX-FileCopyrightText:"))
        data.decode("ascii")
        script = ('$tokens = $null; $errors = $null; '
                  '[System.Management.Automation.Language.Parser]::ParseFile('
                  '$env:QBITRA_SCRIPT_UNDER_TEST, [ref]$tokens, [ref]$errors) | Out-Null; '
                  'if ($errors.Count) { $errors | Out-String | Write-Output; exit 1 }')
        environment = dict(os.environ, QBITRA_SCRIPT_UNDER_TEST=str(path))
        result = subprocess.run(["powershell.exe", "-NoProfile", "-NonInteractive", "-Command", script],
                                env=environment, capture_output=True, text=True, timeout=30)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_package_version_reader_accepts_plain_and_cache_suffix_forms(self):
        spec = importlib.util.spec_from_file_location("package_release", ROOT / "tools/package_release.py")
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        cases = {
            'project(Qbitra VERSION 0.1.3 LANGUAGES CXX)\nset(QBITRA_VERSION_SUFFIX "")\n': "0.1.3",
            'project(Qbitra VERSION 0.1.3 LANGUAGES CXX)\n'
            'set(QBITRA_VERSION_SUFFIX "" CACHE STRING "Optional version suffix for development builds")\n':
                "0.1.3",
            'project(Qbitra VERSION 0.1.3 LANGUAGES CXX)\n'
            'set(QBITRA_VERSION_SUFFIX "-dev.abc1234" CACHE STRING "Optional version suffix")\n':
                "0.1.3-dev.abc1234",
            'project(Qbitra VERSION 0.1.3 LANGUAGES CXX)\n'
            'set(QBITRA_VERSION_SUFFIX "-dev.abc1234")\n': "0.1.3-dev.abc1234",
        }
        for configuration, expected in cases.items():
            with self.subTest(expected=expected):
                self.assertEqual(module.source_version(configuration), expected)

    def test_build_script_exposes_the_version_suffix_override(self):
        build = (ROOT / "tools/build.ps1").read_text(encoding="utf-8")
        self.assertIn("[string]$VersionSuffix = ''", build)
        self.assertIn('"-DQBITRA_VERSION_SUFFIX=$VersionSuffix"', build)

    def test_deployment_and_packaging_tools_run_in_isolated_mode(self):
        for name in ("check_release_sbom.py", "check_artwork_notices.py",
                     "verify_qt_runtime_provenance.py", "verify_runtime_licenses.py", "package_release.py"):
            with self.subTest(tool=name), tempfile.TemporaryDirectory() as temporary:
                # 恶意工作目录不能影响标准库或同目录工具的导入。
                root = Path(temporary)
                for module in ("json", "collect_qt_notices", "verify_runtime_licenses"):
                    (root / (module + ".py")).write_text(
                        'raise RuntimeError("unexpected working-directory import")\n', encoding="utf-8")
                result = subprocess.run([sys.executable, "-I", str(ROOT / "tools" / name), "--help"],
                                        cwd=root, capture_output=True, text=True, timeout=30)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertIn("usage:", result.stdout)


@unittest.skipUnless(sys.platform == "win32", "Windows deployment script")
class DeployRuntimeModesTest(unittest.TestCase):
    """Exercise deploy-remote.ps1 modes through its CLI and temporary fixtures."""

    @classmethod
    def setUpClass(cls):
        cls.temporary = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.temporary.cleanup)
        cls.workspace = Path(cls.temporary.name)
        cls.root = cls.workspace / "project"
        cls.root.mkdir()
        for directory in ("LICENSES", "cmake", "doc", "src", "third_party", "tools"):
            shutil.copytree(ROOT / directory, cls.root / directory,
                            ignore=shutil.ignore_patterns("__pycache__", "*.pyc"))
        for path in ROOT.iterdir():
            if path.is_file() and path.name != ".git":
                shutil.copy2(path, cls.root / path.name)

        cls.runtime_bytes = {}
        manifest_path = cls.root / "third_party/qt/qt-runtime-manifest.json"
        manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
        for entry in manifest["runtime"]:
            content = ("fixture reviewed runtime " + entry["path"] + "\n").encode("utf-8")
            cls.runtime_bytes[entry["path"]] = content
            entry["sha256"] = hashlib.sha256(content).hexdigest()
            entry["installed_sha256"] = entry["sha256"]
        manifest_bytes = (json.dumps(manifest, ensure_ascii=False, indent=2) + "\n").encode("utf-8")
        manifest_path.write_bytes(manifest_bytes)
        delivery_path = cls.root / "third_party/qt/source-delivery.json"
        delivery = json.loads(delivery_path.read_text(encoding="utf-8"))
        delivery["runtime_manifest_sha256"] = hashlib.sha256(manifest_bytes).hexdigest()
        delivery_path.write_text(json.dumps(delivery, ensure_ascii=False, indent=2) + "\n",
                                 encoding="utf-8", newline="\n")

        cls.reviewed = cls.workspace / "reviewed-runtime"
        for relative, content in cls.runtime_bytes.items():
            path = cls.reviewed / relative
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(content)
        (cls.reviewed / "Qbitra.exe").write_bytes(b"stale reviewed executable\n")
        (cls.reviewed / "build-info.json").write_text('{"version":"stale"}\n', encoding="utf-8")
        (cls.reviewed / "package-manifest.json").write_text('{"files":[]}\n', encoding="utf-8")
        (cls.reviewed / "unrelated.txt").write_text("must not be copied\n", encoding="utf-8")
        (cls.reviewed / "doc").mkdir()
        (cls.reviewed / "doc/usage.md").write_text("stale usage document\n", encoding="utf-8")

        cls.success_executable = cls.workspace / "fixture-success.exe"
        cls.failing_executable = cls.workspace / "fixture-failure.exe"
        for output, exit_code in ((cls.success_executable, 0), (cls.failing_executable, 1)):
            source = cls.workspace / (output.stem + ".cs")
            source.write_text(
                "using System.Reflection;\n"
                "[assembly: AssemblyVersion(\"1.2.3.4\")]\n"
                "[assembly: AssemblyFileVersion(\"1.2.3.4\")]\n"
                "public class Program { public static int Main(string[] args) { return "
                + str(exit_code) + "; } }\n", encoding="utf-8")
            result = subprocess.run(
                ["powershell.exe", "-NoProfile", "-NonInteractive", "-Command",
                 "Add-Type -Path $env:QBITRA_FIXTURE_SOURCE -OutputAssembly "
                 "$env:QBITRA_FIXTURE_OUTPUT -OutputType ConsoleApplication"],
                env=dict(os.environ, QBITRA_FIXTURE_SOURCE=str(source),
                         QBITRA_FIXTURE_OUTPUT=str(output)),
                capture_output=True, text=True, timeout=60)
            if result.returncode:
                raise AssertionError(result.stdout + result.stderr)
        cls.versions = {}

    def product_version(self, executable):
        key = str(executable)
        if key not in self.versions:
            script = "(Get-Item -LiteralPath $env:QBITRA_TEST_FILE).VersionInfo.ProductVersion"
            result = subprocess.run(
                ["powershell.exe", "-NoProfile", "-NonInteractive", "-Command", script],
                env=dict(os.environ, QBITRA_TEST_FILE=key),
                capture_output=True, text=True, timeout=30)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.versions[key] = result.stdout.strip()
        return self.versions[key]

    def make_build(self, directory, executable=None):
        if executable is None:
            executable = self.success_executable
        build = Path(directory) / "build"
        (build / "src/remote").mkdir(parents=True)
        copied_executable = build / "src/remote/Qbitra.exe"
        shutil.copy2(executable, copied_executable)
        info = {
            "project": "Qbitra",
            "version": self.product_version(copied_executable),
            "upstreamBaseline": "fixture-baseline",
            "sourceRevision": "fixture-revision",
            "sourceDirty": "false",
        }
        (build / "build-info.json").write_text(
            json.dumps(info, indent=2) + "\n", encoding="utf-8", newline="\n")
        return build, info

    def make_sdk(self, directory):
        sdk = Path(directory) / "sdk"
        (sdk / "bin").mkdir(parents=True)
        shutil.copy2(self.success_executable, sdk / "bin/windeployqt.exe")
        for relative in ("bin/Qt6Svg.dll", "plugins/iconengines/qsvgicon.dll",
                         "plugins/imageformats/qsvg.dll"):
            path = sdk / relative
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(b"fixture sdk svg\n")
        return sdk

    def run_deploy(self, *arguments):
        environment = dict(os.environ)
        environment["PATH"] = str(Path(sys.executable).resolve().parent) + os.pathsep + environment.get("PATH", "")
        return subprocess.run([
            "powershell.exe", "-NoProfile", "-NonInteractive", "-ExecutionPolicy", "Bypass",
            "-File", str(self.root / "tools/deploy-remote.ps1"),
            *[str(argument) for argument in arguments],
        ], env=environment, capture_output=True, text=True, timeout=180,
            stdin=subprocess.DEVNULL)

    def assert_manifest_matches_tree(self, target):
        files = {path.relative_to(target).as_posix() for path in target.rglob("*") if path.is_file()}
        manifest = json.loads((target / "package-manifest.json").read_text(encoding="utf-8-sig"))
        listed = {entry["path"]: entry["sha256"] for entry in manifest["files"]}
        self.assertEqual(set(listed), files - {"package-manifest.json"})
        self.assertEqual(len(listed), len(manifest["files"]))
        for relative, sha256 in listed.items():
            self.assertEqual(hashlib.sha256((target / relative).read_bytes()).hexdigest(), sha256, relative)
        return files, manifest

    def test_reviewed_mode_reuses_reviewed_runtime_and_current_documents(self):
        with tempfile.TemporaryDirectory() as temporary:
            build, info = self.make_build(temporary)
            target = Path(temporary) / "target"
            missing_sdk = Path(temporary) / "no-sdk"
            result = self.run_deploy(
                "-QtRoot", missing_sdk, "-SvgRoot", missing_sdk, "-BuildDirectory", build,
                "-DestinationDirectory", target, "-ReviewedRuntimeDirectory", self.reviewed)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            files, manifest = self.assert_manifest_matches_tree(target)
            self.assertNotIn("dev-only.json", files)
            self.assertEqual(manifest["version"], info["version"])
            self.assertEqual(manifest["build"], info)
            self.assertEqual({name for name in files if name.lower().endswith(".dll")}, set(self.runtime_bytes))
            for relative, content in self.runtime_bytes.items():
                self.assertEqual((target / relative).read_bytes(), content, relative)
            self.assertEqual((target / "Qbitra.exe").read_bytes(), (build / "src/remote/Qbitra.exe").read_bytes())
            self.assertEqual(json.loads((target / "build-info.json").read_text(encoding="utf-8-sig"))["version"], info["version"])
            self.assertNotIn("unrelated.txt", files)
            self.assertEqual((target / "doc/usage.md").read_bytes(), (self.root / "doc/usage.md").read_bytes())
            self.assertEqual((target / "qt.conf").read_text(encoding="utf-8").split(), ["[Paths]", "Prefix=.", "Plugins=."])
            for relative in ("Qbitra.spdx.json", "LICENSES/MIT.txt", "third_party/qt/qt-runtime-manifest.json",
                             "third_party/qt/qt-runtime-provenance.json", "src/remote/qbitra.svg",
                             "third_party/artwork/ARTWORK_NOTICES.txt"):
                self.assertEqual((target / relative).read_bytes(), (self.root / relative).read_bytes(), relative)
            for markdown in (self.root / "doc").glob("*.md"):
                self.assertEqual((target / "doc" / markdown.name).read_bytes(), markdown.read_bytes(), markdown.name)
            for image in (self.root / "doc/images").glob("*.png"):
                self.assertEqual((target / "doc/images" / image.name).read_bytes(), image.read_bytes(), image.name)
            self.assertEqual(len(files), 172)
            self.assertEqual(len(manifest["files"]), 171)

    def test_reviewed_mode_rejects_missing_corrupt_unknown_and_reparse_runtime(self):
        for case in ("missing", "corrupt", "unknown", "reparse"):
            with self.subTest(case=case), tempfile.TemporaryDirectory() as temporary:
                runtime = Path(temporary) / "runtime"
                shutil.copytree(self.reviewed, runtime)
                junction = None
                if case == "missing":
                    (runtime / "tls/qschannelbackend.dll").unlink()
                elif case == "corrupt":
                    (runtime / "Qt6Core.dll").write_bytes(b"corrupt runtime\n")
                elif case == "unknown":
                    (runtime / "rogue.dll").write_bytes(b"unreviewed runtime\n")
                else:
                    real = Path(temporary) / "platforms-target"
                    shutil.move(str(runtime / "platforms"), str(real))
                    completed = subprocess.run(
                        ["cmd", "/c", "mklink", "/J", str(runtime / "platforms"), str(real)],
                        capture_output=True, text=True)
                    self.assertEqual(completed.returncode, 0, completed.stdout + completed.stderr)
                    junction = runtime / "platforms"
                try:
                    build, _ = self.make_build(temporary)
                    target = Path(temporary) / "target"
                    result = self.run_deploy(
                        "-BuildDirectory", build, "-DestinationDirectory", target,
                        "-ReviewedRuntimeDirectory", runtime)
                    output = result.stdout + result.stderr
                    self.assertNotEqual(result.returncode, 0, output)
                    self.assertFalse(target.exists(), "rejected runtime must not create the target")
                    if case == "missing":
                        self.assertIn("qschannelbackend.dll", output)
                    elif case == "corrupt":
                        self.assertIn("Qt6Core.dll", output)
                    elif case == "unknown":
                        self.assertIn("rogue.dll", output)
                    else:
                        self.assertIn("reparse", output.lower())
                finally:
                    if junction is not None:
                        subprocess.run(["cmd", "/c", "rmdir", str(junction)], capture_output=True)

    def test_reviewed_mode_rejects_overlap_and_non_empty_target(self):
        with tempfile.TemporaryDirectory() as temporary:
            runtime = Path(temporary) / "runtime"
            shutil.copytree(self.reviewed, runtime)
            build, _ = self.make_build(temporary)
            nested = runtime / "nested-target"
            result = self.run_deploy(
                "-BuildDirectory", build, "-DestinationDirectory", nested,
                "-ReviewedRuntimeDirectory", runtime)
            self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("overlap", (result.stdout + result.stderr).lower())
            self.assertFalse(nested.exists())

            target = Path(temporary) / "existing-target"
            target.mkdir()
            kept = target / "kept.txt"
            kept.write_text("keep\n", encoding="utf-8")
            result = self.run_deploy(
                "-BuildDirectory", build, "-DestinationDirectory", target,
                "-ReviewedRuntimeDirectory", self.reviewed)
            self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("empty", (result.stdout + result.stderr).lower())
            self.assertEqual(kept.read_text(encoding="utf-8"), "keep\n")
            self.assertFalse((target / "Qbitra.exe").exists())

            other = Path(temporary) / "mutual-target"
            result = self.run_deploy(
                "-BuildDirectory", build, "-DestinationDirectory", other,
                "-ReviewedRuntimeDirectory", self.reviewed, "-DevelopmentOnly")
            self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("mutually exclusive", (result.stdout + result.stderr).lower())
            self.assertFalse(other.exists())

    def test_development_only_marks_manifest_and_skips_reviewed_provenance(self):
        with tempfile.TemporaryDirectory() as temporary:
            sdk = self.make_sdk(temporary)
            build, info = self.make_build(temporary)
            target = Path(temporary) / "target"
            result = self.run_deploy(
                "-QtRoot", sdk, "-SvgRoot", sdk, "-BuildDirectory", build,
                "-DestinationDirectory", target, "-DevelopmentOnly")
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            files, manifest = self.assert_manifest_matches_tree(target)
            self.assertIn("dev-only.json", files)
            marker = json.loads((target / "dev-only.json").read_text(encoding="utf-8"))
            self.assertIs(marker["developmentOnly"], True)
            self.assertIs(marker["redistributable"], False)
            self.assertEqual(marker["runtimePolicy"], "unreviewed-sdk")
            self.assertEqual(marker["version"], info["version"])
            self.assertEqual(marker["sourceRevision"], info["sourceRevision"])
            self.assertIn("dev-only.json", {entry["path"] for entry in manifest["files"]})
            self.assertEqual(manifest["version"], info["version"])
            self.assertEqual({name for name in files if name.lower().endswith(".dll")},
                             {"Qt6Svg.dll", "iconengines/qsvgicon.dll", "imageformats/qsvg.dll"})

    def test_development_only_rejects_license_bundle_failure(self):
        with tempfile.TemporaryDirectory() as temporary:
            sdk = self.make_sdk(temporary)
            build, _ = self.make_build(temporary, self.failing_executable)
            target = Path(temporary) / "target"
            result = self.run_deploy(
                "-QtRoot", sdk, "-SvgRoot", sdk, "-BuildDirectory", build,
                "-DestinationDirectory", target, "-DevelopmentOnly")
            self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("license", (result.stdout + result.stderr).lower())
            self.assertFalse((target / "dev-only.json").exists())
            self.assertFalse((target / "package-manifest.json").exists())

    def test_default_mode_keeps_strict_sdk_provenance_check(self):
        with tempfile.TemporaryDirectory() as temporary:
            sdk = self.make_sdk(temporary)
            build, _ = self.make_build(temporary)
            target = Path(temporary) / "target"
            result = self.run_deploy(
                "-QtRoot", sdk, "-SvgRoot", sdk, "-BuildDirectory", build,
                "-DestinationDirectory", target)
            output = result.stdout + result.stderr
            self.assertNotEqual(result.returncode, 0, output)
            self.assertTrue("provenance" in output.lower() or "DLL inventory" in output, output)
            self.assertFalse((target / "dev-only.json").exists())
            self.assertFalse((target / "package-manifest.json").exists())

    def test_package_release_rejects_development_only_runtime(self):
        for case in ("marker-file", "manifest-entry", "build-info"):
            with self.subTest(case=case), tempfile.TemporaryDirectory() as temporary:
                runtime = Path(temporary) / "runtime"
                runtime.mkdir()
                if case == "marker-file":
                    (runtime / "dev-only.json").write_text(
                        '{"developmentOnly":true,"redistributable":false}\n', encoding="utf-8")
                elif case == "manifest-entry":
                    (runtime / "package-manifest.json").write_text(
                        json.dumps({"files": [{"path": "dev-only.json", "sha256": "0" * 64}]}) + "\n",
                        encoding="utf-8")
                else:
                    (runtime / "build-info.json").write_text(
                        '{"version":"0.1.3","developmentOnly":true}\n', encoding="utf-8")
                output = Path(temporary) / "delivery"
                result = subprocess.run([
                    sys.executable, "-I", str(ROOT / "tools/package_release.py"),
                    "--runtime", str(runtime), "--sources", str(Path(temporary) / "sources"),
                    "--output", str(output),
                ], capture_output=True, text=True, timeout=60, stdin=subprocess.DEVNULL)
                self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertIn("Development-only", result.stderr)
                self.assertIn("dev-only.json", result.stderr)
                self.assertFalse(output.exists())


class AboutLocalizationTest(unittest.TestCase):
    def test_about_sources_have_finished_chinese_translations(self):
        translations = ET.parse(ROOT / "src/remote/translations/qbitra_zh_CN.ts").getroot()
        problems = []
        for relative, context in (
            ("src/remote/aboutdialog.cpp", "Remote::AboutDialog"),
            ("src/remote/releasesbom.cpp", "Remote::AboutDialog"),
            ("src/remote/licensepage.cpp", "Remote::LicensePage"),
        ):
            source = (ROOT / relative).read_text(encoding="utf-8")
            keys = {json.loads('"' + value + '"')
                    for value in re.findall(r'\btr\("((?:[^"\\]|\\.)*)"\)', source)}
            self.assertTrue(keys, relative)
            problems.extend(translation_key_problems(keys, translations, context))
        ui = ET.parse(ROOT / "src/gui/aboutdialog.ui").getroot()
        keys = {element.text for element in ui.iter("string")
                if element.text and element.get("notr") != "true"}
        problems.extend(translation_key_problems(keys, translations, "AboutDialog"))
        problems.extend(translation_key_problems({
            "Copy link", "Copy resource path", "Document unavailable: %1\nReason: %2",
        }, translations, "Remote::LegalContent"))
        self.assertEqual(problems, [])

    def test_active_chinese_catalog_has_no_unfinished_or_old_about_tab_wording(self):
        path = ROOT / "src/remote/translations/qbitra_zh_CN.ts"
        translations = ET.parse(path).getroot()
        for context in translations.findall("context"):
            for message in context.findall("message"):
                translation = message.find("translation")
                if translation is not None and translation.get("type") in {"obsolete", "vanished"}:
                    continue
                self.assertIsNotNone(translation, message.findtext("source"))
                self.assertNotEqual(translation.get("type"), "unfinished", message.findtext("source"))
        for relative in ("src/remote/aboutdialog.cpp", "src/remote/translations/qbitra_zh_CN.ts"):
            self.assertNotIn("WebAPI Support tab", (ROOT / relative).read_text(encoding="utf-8"))

    def test_dead_about_legacy_combo_and_tab_messages_are_removed(self):
        translations = ET.parse(ROOT / "src/remote/translations/qbitra_zh_CN.ts").getroot()
        sources = {message.findtext("source") for context in translations.findall("context")
                   if context.findtext("name") in {"AboutDialog", "Remote::AboutDialog"}
                   for message in context.findall("message")}
        for source in (
            "About",
            "Remote qBittorrent client",
            "Copy build information",
            "License overview",
            "Qbitra licensing notice (COPYING)",
            "License document",
            "Attribution document",
            "Upstream licensing notice",
            "Current license index",
            "License text and links",
            "Third-party notices",
            "Qt licenses",
            "Artwork licenses",
            "Windows runtime",
            "Source code and distribution",
            "GNU GPL 3.0",
            "GNU GPL 2.0",
            "Licensing notice",
            "Current distribution",
            "Qbitra-authored code",
            "Upstream and third-party components",
        ):
            with self.subTest(source=source):
                self.assertNotIn(source, sources)

    def test_release_summary_is_explicitly_non_legal(self):
        source = (ROOT / "src/remote/releasesbom.cpp").read_text(encoding="utf-8")
        self.assertIn('tr("Informal summary (not legal text)")', source)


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

    def test_missing_embedded_support_document_fails(self):
        root = self.make_sample_root()
        (root / "doc/changelog.md").unlink()
        self.assert_problem(self.tool.validate_release_sbom(root),
                            "missing QRC source", "doc/changelog.md")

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

    def test_changed_standard_license_copy_fails(self):
        for name in ("MIT", "GPL-2.0-or-later", "GPL-3.0-only"):
            with self.subTest(license=name):
                root = self.make_sample_root()
                path = root / f"LICENSES/{name}.txt"
                path.write_bytes(path.read_bytes() + b"changed\n")
                self.assert_problem(self.tool.validate_release_sbom(root),
                                    f"LICENSES/{name}.txt", "authoritative license")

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


class ReleaseBuildGateTest(unittest.TestCase):
    """执行生产 CMake 门禁；不运行 CTest，增量构建仍必须拒绝漂移。"""

    make_sample_root = ReleaseSbomConsistencyTest.make_sample_root

    def configure_gate(self):
        root = self.make_sample_root()
        (root / "CMakeLists.txt").write_text(
            'cmake_minimum_required(VERSION 3.21)\n'
            'project(Qbitra VERSION 0.1.3 LANGUAGES NONE)\n'
            'set(BUILD_TESTING OFF)\n'
            'add_custom_target(qbitra_translations)\n'
            'include(cmake/check-release-sbom.cmake)\n', encoding="utf-8", newline="\n")
        build = root / "build"
        result = subprocess.run([
            "cmake", "-S", str(root), "-B", str(build), "-G", "Ninja",
            "-DPython3_EXECUTABLE=" + sys.executable,
        ], capture_output=True, text=True, timeout=60)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        return root, build

    def build_gate(self, build):
        return subprocess.run([
            "cmake", "--build", str(build), "--target", "qbitra_translations",
        ], capture_output=True, text=True, timeout=60)

    def test_incremental_build_rejects_invalid_sbom_without_ctest(self):
        root, build = self.configure_gate()
        result = self.build_gate(build)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        (root / "Qbitra.spdx.json").write_text("{broken", encoding="utf-8")
        result = self.build_gate(build)
        self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("invalid JSON", result.stdout + result.stderr)

    def test_deploy_and_package_reject_invalid_sbom_before_outputs(self):
        root = self.make_sample_root()
        (root / "Qbitra.spdx.json").write_text("{broken", encoding="utf-8")
        output = root / "candidate"
        commands = [[sys.executable, "-I", str(root / "tools/package_release.py"),
                     "--runtime", str(root / "missing-runtime"), "--output", str(output)]]
        if sys.platform == "win32":
            commands.append([
                "powershell.exe", "-NoProfile", "-File", str(root / "tools/deploy-remote.ps1"),
                "-DestinationDirectory", str(output)])
        for command in commands:
            with self.subTest(entry=command[0]):
                result = subprocess.run(command, capture_output=True, text=True, timeout=60)
                self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertIn("invalid JSON", result.stdout + result.stderr)
                self.assertFalse(output.exists(), "invalid source must not produce candidate files")

    def test_gui_build_uses_the_existing_mandatory_gate(self):
        source = (ROOT / "src/remote/CMakeLists.txt").read_text(encoding="utf-8")
        self.assertIn('include("${PROJECT_SOURCE_DIR}/cmake/check-release-sbom.cmake")', source)
        self.assertIn("add_dependencies(qbt_remote_widgets qbitra_translations)", source)
        gate = (ROOT / "cmake/check-release-sbom.cmake").read_text(encoding="utf-8")
        self.assertIn("find_package(Python3 3.11 REQUIRED COMPONENTS Interpreter)", gate)
        self.assertIn("TARGET qbitra_translations POST_BUILD", gate)
        self.assertNotIn("BUILD_TESTING", gate)

    def test_build_rejects_missing_resources_and_inventory_drift(self):
        mutations = (
            ("LICENSES/MIT.txt", None, None, "missing"),
            ("doc/changelog.md", None, None, "missing QRC source"),
            ("src/remote/qbitra_legal.qrc", 'alias="doc/changelog.md"',
             'alias="old-changelog.md"', "canonical QRC alias"),
            ("src/remote/licensepresentation.json", '"LICENSES/MIT.txt"',
             '"LICENSES/unknown.txt"', "presentation document"),
            ("tools/deploy-remote.ps1", "'LicenseRef-Qt-Commercial.txt'",
             "'LicenseRef-Unlisted.txt'", "deployment license inventory"),
            ("tools/deploy-remote.ps1", "'doc/changelog.md'",
             "'doc/old-changelog.md'", "deployment document inventory"),
            ("src/remote/qbitra_legal.qrc", '</qresource>',
             '<file alias="Qbitra.spdx.json">../../Qbitra.spdx.json</file></qresource>',
             "duplicate QRC alias"),
            ("src/remote/qbitra_legal.qrc", '../../Qbitra.spdx.json',
             '../../LICENSES/MIT.txt', "mismatched QRC alias"),
            ("src/remote/legalcontent.cpp", 'u"doc/changelog.md"_s',
             'u"doc/old-changelog.md"_s', "missing legal whitelist entry"),
            ("src/remote/licensepresentation.json", 'SPDXRef-Package-Artwork-Flags',
             'SPDXRef-Package-Unknown', "unknown component"),
            ("src/remote/licensepresentation.json", None, None, "missing QRC source"),
            ("LICENSES/MIT.txt", "Permission is hereby granted", "Permission has changed",
             "authoritative license"),
        )
        for relative, old, new, expected in mutations:
            with self.subTest(file=relative):
                root, build = self.configure_gate()
                result = self.build_gate(build)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                path = root / relative
                if old is None:
                    path.unlink()
                else:
                    text = path.read_text(encoding="utf-8")
                    self.assertIn(old, text)
                    path.write_text(text.replace(old, new), encoding="utf-8", newline="\n")
                result = self.build_gate(build)
                self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertIn(expected, result.stdout + result.stderr)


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

    def test_allowed_legal_documents_match_qrc_canonical_sources(self):
        source = (ROOT / "src/remote/legalcontent.cpp").read_text(encoding="utf-8")
        resources = ET.parse(ROOT / "src/remote/qbitra_legal.qrc").getroot()
        self.assertEqual(legal_document_sync_problems(source, resources, ROOT), [])

        # 预期来自独立小样本，不把 QRC alias 当作法律文档清单。
        sample_source = """static const QStringList documents {
            u"third_party/qt/NOTICES.txt"_s, u"doc/distribution.md"_s,
            u"src/gui/thanks.html"_s
        };"""
        fixture = ET.fromstring("""<RCC><qresource prefix="/qbitra/legal">
            <file alias="NOTICES.txt">../../third_party/qt/NOTICES.txt</file>
            <file alias="third_party/qt/NOTICES.txt">../../third_party/qt/NOTICES.txt</file>
            <file alias="distribution.md">../../doc/distribution.md</file>
            <file alias="doc/distribution.md">../../doc/../doc/distribution.md</file>
            <file alias="thanks.html">../gui/thanks.html</file>
            <file alias="src/gui/thanks.html">../gui/thanks.html</file>
            <file alias="licensepresentation.json">licensepresentation.json</file>
            </qresource><qresource prefix="/unrelated">
            <file alias="other.txt">other.txt</file></qresource></RCC>""")
        self.assertEqual(legal_document_sync_problems(sample_source, fixture, ROOT), [])

        def clone():
            document = ET.fromstring(ET.tostring(fixture))
            return document, document.find("qresource")

        def rejects(mutated_source, document, *fragments):
            problems = legal_document_sync_problems(mutated_source, document, ROOT)
            self.assertTrue(problems, "legal inventory mutation must be detected")
            for fragment in fragments:
                self.assertIn(fragment, "\n".join(problems), problems)

        with self.subTest(mutation="missing-whitelist-entry"):
            rejects(sample_source.replace('u"doc/distribution.md"_s,', ""), fixture,
                    "missing legal whitelist entry", "doc/distribution.md")
        with self.subTest(mutation="extra-whitelist-entry"):
            rejects(sample_source.replace("};", ', u"LICENSES/MIT.txt"_s };'), fixture,
                    "whitelist document has no QRC source", "LICENSES/MIT.txt")
        with self.subTest(mutation="presentation-in-whitelist"):
            rejects(sample_source.replace(
                "};", ', u"src/remote/licensepresentation.json"_s };'), fixture,
                "whitelist document has no QRC source", "src/remote/licensepresentation.json")
        with self.subTest(mutation="duplicate-whitelist-entry"):
            rejects(sample_source.replace("};", ', u"doc/distribution.md"_s };'), fixture,
                    "duplicate legal whitelist entry", "doc/distribution.md")
        for declaration in ("static const QStringList otherDocuments", "QStringList documents"):
            with self.subTest(mutation="missing-explicit-whitelist", declaration=declaration):
                rejects(sample_source.replace("static const QStringList documents", declaration),
                        fixture, "expected one static const QStringList documents")
        with self.subTest(mutation="empty-whitelist"):
            rejects("static const QStringList documents {};", fixture,
                    "missing legal whitelist entry", "third_party/qt/NOTICES.txt")
        with self.subTest(mutation="non-literal-whitelist-entry"):
            rejects(sample_source.replace("};", ", extraDocuments };"), fixture,
                    "non-literal legal whitelist entry")
        with self.subTest(mutation="missing-qrc-source"):
            document, group = clone()
            for element in list(group):
                if element.get("alias") in ("distribution.md", "doc/distribution.md"):
                    group.remove(element)
            rejects(sample_source, document,
                    "whitelist document has no QRC source", "doc/distribution.md")
        with self.subTest(mutation="extra-qrc-source"):
            document, group = clone()
            ET.SubElement(group, "file", alias="AUTHORS").text = "../../AUTHORS"
            rejects(sample_source, document, "missing legal whitelist entry", "AUTHORS")
        for relative, legacy in (
            ("third_party/qt/NOTICES.txt", "NOTICES.txt"),
            ("doc/distribution.md", "distribution.md"),
            ("src/gui/thanks.html", "thanks.html"),
        ):
            with self.subTest(mutation="missing-canonical-alias", document=relative):
                document, group = clone()
                group.remove(next(element for element in group
                                  if element.get("alias") == relative))
                self.assertTrue(any(element.get("alias") == legacy for element in group),
                                "the legacy alias must remain in the mutation")
                rejects(sample_source, document, "missing canonical QRC alias", relative)
        with self.subTest(mutation="canonical-alias-drift"):
            document, group = clone()
            next(element for element in group
                 if element.get("alias") == "doc/distribution.md").text = "../../AUTHORS"
            rejects(sample_source, document, "canonical QRC alias", "doc/distribution.md")
        with self.subTest(mutation="qrc-source-outside-root"):
            document, group = clone()
            ET.SubElement(group, "file", alias="outside.txt").text = "../../../outside.txt"
            rejects(sample_source, document, "QRC source outside root", "outside.txt")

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

    def test_package_tools_include_the_build_validator(self):
        package = (ROOT / "tools/package_release.py").read_text(encoding="utf-8")
        inventory = package.split('names.update("tools/" + name for name in (', 1)[1].split("))", 1)[0]
        self.assertIn('"check_release_sbom.py"', inventory)

    def test_deploy_and_package_validate_before_writing_outputs(self):
        deploy = (ROOT / "tools/deploy-remote.ps1").read_text(encoding="utf-8")
        self.assertIn("tools/check_release_sbom.py", deploy)
        self.assertLess(deploy.index("tools/check_release_sbom.py"),
                        deploy.index("& $deploymentTool --release"))
        package = (ROOT / "tools/package_release.py").read_text(encoding="utf-8")
        self.assertIn("validate_release_sbom(ROOT)", package)
        self.assertLess(package.index("validate_release_sbom(ROOT)"),
                        package.index("verify_runtime_files(arguments.runtime)"))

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

    def test_presentation_keys_have_unique_finished_chinese_translations(self):
        translations = ET.parse(
            ROOT / "src/remote/translations/qbitra_zh_CN.ts").getroot()
        self.assertEqual(presentation_translation_problems(
            self.read_presentation(), translations), [])

        # 独立小样本不要求全包映射；共享文案不应被误判为重复 TS key。
        presentation = {
            "components": {
                "sample": {"name": "Example %1 %1 %L2 %n %Ln",
                           "description": "Example description.", "group": "Example group"},
                "another": {"name": "Example %1 %1 %L2 %n %Ln",
                            "description": "Example description.", "group": "Example group"},
            },
            "licenses": {"MIT": {"explanation": "Example explanation."}},
        }
        fixture = ET.fromstring("""<TS><context><name>Remote::LicensePage</name>
            <message><source>Example %1 %1 %L2 %n %Ln</source>
                <translation>示例 %Ln %n %L2 %1 %1</translation></message>
            <message><source>Example description.</source><translation>描述。</translation></message>
            <message><source>Example group</source><translation>分组</translation></message>
            <message><source>Example explanation.</source><translation>说明。</translation></message>
            </context></TS>""")
        self.assertEqual(presentation_translation_problems(presentation, fixture), [])

        def clone():
            document = ET.fromstring(ET.tostring(fixture))
            return document, document.find("context")

        def rejects(document, *fragments):
            problems = presentation_translation_problems(presentation, document)
            self.assertTrue(problems, "translation mutation must be detected")
            for fragment in fragments:
                self.assertIn(fragment, "\n".join(problems), problems)

        for index, field in enumerate(("name", "description", "group", "explanation")):
            with self.subTest(mutation="missing-key", field=field):
                document, context = clone()
                message = context.findall("message")[index]
                key = message.findtext("source")
                context.remove(message)
                rejects(document, key, "expected one message")

        with self.subTest(mutation="wrong-context"):
            document, context = clone()
            context.find("name").text = "Remote::AboutDialog"
            rejects(document, "Remote::LicensePage")
        with self.subTest(mutation="duplicate-context"):
            document, context = clone()
            document.append(ET.fromstring(ET.tostring(context)))
            rejects(document, "Remote::LicensePage", "expected one context")
        with self.subTest(mutation="duplicate-key"):
            document, context = clone()
            context.append(ET.fromstring(ET.tostring(context.find("message"))))
            rejects(document, "Example %1", "expected one message")
        with self.subTest(mutation="missing-translation"):
            document, context = clone()
            message = context.find("message")
            message.remove(message.find("translation"))
            rejects(document, "Example %1", "missing translation")
        for value in ("", " \n\t "):
            with self.subTest(mutation="empty-translation", value=value):
                document, context = clone()
                context.find("message/translation").text = value
                rejects(document, "Example %1", "empty translation")
        for status in ("unfinished", "obsolete", "vanished"):
            with self.subTest(mutation="inactive-translation", status=status):
                document, context = clone()
                context.find("message/translation").set("type", status)
                rejects(document, "Example %1", "not finished")
        for value in (
            "示例 %Ln %n %L2 %1",       # 重复占位符丢失一次。
            "示例 %Ln %n %L2 %1 %2",    # 参数编号改变。
            "示例 %Ln %n %2 %1 %1",     # 本地化占位符变成普通占位符。
            "示例 %Ln %n %L2 %1 %1 %3", # 多出参数。
            "示例 %L2 %1 %1",          # 计数占位符丢失。
        ):
            with self.subTest(mutation="placeholder-drift", value=value):
                document, context = clone()
                context.find("message/translation").text = value
                rejects(document, "Example %1", "placeholder mismatch")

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
