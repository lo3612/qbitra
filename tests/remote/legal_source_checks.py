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
import sys
import tempfile
import unittest
from unittest import mock


sys.dont_write_bytecode = True

ROOT = Path(__file__).resolve().parents[2]
TOOL = ROOT / "tools/check_artwork_notices.py"
MANIFEST = ROOT / "third_party/artwork/artwork-manifest.json"
NOTICES = (
    ROOT / "third_party/artwork/ARTWORK_NOTICES.txt",
    ROOT / "LICENSES/LicenseRef-Artwork-Notices.txt",
)
ACTIVE_TEXTS = (
    "README.md",
    "AUTHORS",
    "THIRD_PARTY_NOTICES.md",
    "src/remote/aboutdialog.cpp",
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


def active_texts():
    yield from (ROOT / name for name in ACTIVE_TEXTS)
    yield from sorted((ROOT / "doc").glob("*.md"))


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
                path.relative_to(ROOT).as_posix(), path.read_text(encoding="utf-8")))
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


if __name__ == "__main__":
    unittest.main()
