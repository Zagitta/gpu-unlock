# SPDX-License-Identifier: GPL-2.0-only
"""Tests for firmware/fetch_artifacts.py digest verification. No network."""
from __future__ import annotations

import hashlib
import importlib.util
import tempfile
import unittest
from pathlib import Path

MODULE_PATH = Path(__file__).resolve().parents[2] / "firmware" / "fetch_artifacts.py"
spec = importlib.util.spec_from_file_location("fetch_artifacts", MODULE_PATH)
fetch_artifacts = importlib.util.module_from_spec(spec)
spec.loader.exec_module(fetch_artifacts)

PAYLOAD = b"not really nvidia firmware\n"
GOOD = hashlib.sha256(PAYLOAD).hexdigest()


class VerifyTest(unittest.TestCase):
    def setUp(self):
        self._dir = tempfile.TemporaryDirectory()
        self.path = Path(self._dir.name) / "artifact.bin"
        self.path.write_bytes(PAYLOAD)

    def tearDown(self):
        self._dir.cleanup()

    def test_accepts_matching_digest(self):
        fetch_artifacts.verify(self.path, GOOD)

    def test_accepts_uppercase_pinned_digest(self):
        fetch_artifacts.verify(self.path, GOOD.upper())

    def test_rejects_wrong_digest(self):
        with self.assertRaisesRegex(ValueError, "SHA-256 mismatch"):
            fetch_artifacts.verify(self.path, "0" * 64)

    def test_fails_closed_without_pinned_digest(self):
        with self.assertRaisesRegex(ValueError, "no pinned SHA-256"):
            fetch_artifacts.verify(self.path, None)


class FetchCachedTest(unittest.TestCase):
    def setUp(self):
        self._dir = tempfile.TemporaryDirectory()
        self.output = Path(self._dir.name)

    def tearDown(self):
        self._dir.cleanup()

    def entry(self, sha256):
        return {"filename": "artifact.bin", "url": "https://example.invalid/x", "sha256": sha256}

    def test_offline_cache_with_matching_digest_is_used(self):
        (self.output / "artifact.bin").write_bytes(PAYLOAD)
        result = fetch_artifacts.fetch(self.entry(GOOD), self.output, offline=True)
        self.assertEqual(result, self.output / "artifact.bin")

    def test_cache_with_wrong_digest_is_rejected(self):
        (self.output / "artifact.bin").write_bytes(b"tampered")
        with self.assertRaisesRegex(ValueError, "SHA-256 mismatch"):
            fetch_artifacts.fetch(self.entry(GOOD), self.output, offline=True)

    def test_unpinned_entry_is_rejected_even_when_cached(self):
        (self.output / "artifact.bin").write_bytes(PAYLOAD)
        with self.assertRaisesRegex(ValueError, "no pinned SHA-256"):
            fetch_artifacts.fetch(self.entry(None), self.output, offline=True)


if __name__ == "__main__":
    unittest.main()
