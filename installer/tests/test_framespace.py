"""The optional runtime has its own release source and lifetime."""
import hashlib
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from frametop_installer import framespace as fs  # noqa: E402


class FrameSpaceTest(unittest.TestCase):
    def test_tagged_assets_and_digest(self):
        data = b"example"
        info = dict(tag_name="v0.1.0", assets=[{"name": name, "browser_download_url": "ignored"}
                                             for name in [fs.BUNDLE, "SHA256SUMS"]])
        seen = []

        def get(url, limit):
            seen.append(url)
            if url.endswith("/SHA256SUMS"):
                return (hashlib.sha256(data).hexdigest() + "  " + fs.BUNDLE).encode()
            return data

        def fetch(**kw):
            return fs.fetch(get, lambda url: json.dumps({**info, **kw}))

        self.assertEqual(fetch(), data)
        base = "https://github.com/Frametop/framespace/releases/download/v0.1.0/"
        self.assertEqual(seen, [base + "SHA256SUMS", base + fs.BUNDLE])
        for bad in (dict(draft=True), dict(prerelease=True), dict(tag_name="v1/other"), dict(assets=[])):
            with self.assertRaises(ValueError):
                fetch(**bad)
        self.assertEqual(len(seen), 2)
        with self.assertRaisesRegex(ValueError, "checksum"):
            fs.fetch(lambda url, n: get(url, n) if url.endswith("SUMS") else b"wrong", lambda url: json.dumps(info))

    @patch.object(fs.subprocess, "Popen")
    @patch.object(fs.host, "run")
    @patch.object(fs, "fetch", return_value=b"test")
    def test_explicit_only(self, fetch, run, launch):
        run.return_value = (0, b"", b"")
        fs.start(True, dry_run=True)
        fetch.assert_not_called()
        run.assert_not_called()
        launch.assert_not_called()
        fs.start(False)
        fetch.assert_not_called()
        self.assertEqual(launch.call_args.args[0][-3:], ["flatpak", "run", fs.APP_ID])
        run.reset_mock()
        with tempfile.TemporaryDirectory() as cache, patch.object(fs.host, "CACHE", Path(cache)):
            fs.start(True)
            self.assertFalse(list(Path(cache).iterdir()))
        self.assertEqual(run.call_count, 2)
        cmd = run.call_args_list[0].args[0]
        self.assertEqual(cmd[:4], ["flatpak", "install", "--user", "--bundle"])
        self.assertEqual(Path(cmd[-1]).name, fs.BUNDLE)
        self.assertEqual(run.call_args.args[0], ["flatpak", "info", fs.APP_ID])


if __name__ == "__main__":
    unittest.main()
