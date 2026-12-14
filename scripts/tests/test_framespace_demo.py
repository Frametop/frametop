"""scripts/framespace-demo.py against fake FrameSpace releases on file:// URLs: it installs the
newest stable release's demo pack with the pack's own install.sh, and refuses a pack whose sha256
isn't the release's, a prerelease, and a release without a demo pack."""
import hashlib
import importlib.util
import io
import json
import os
import pathlib
import tarfile
import tempfile
import unittest
from contextlib import redirect_stderr, redirect_stdout
from unittest import mock

ROOT = pathlib.Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location("framespace_demo", ROOT / "scripts" / "framespace-demo.py")
fsdemo = importlib.util.module_from_spec(spec)
spec.loader.exec_module(fsdemo)

# Stands in for the pack's install.sh: records its arguments and installs a VERSION.
INSTALL_SH = """#!/usr/bin/env bash
set -e
[ "$1" = --prefix ] && mkdir -p "$2" && cp "$(dirname "$0")/VERSION" "$2/" && : > "$2/menu-entries"
echo "$@" > "$2/args"
"""


class FrameSpaceDemo(unittest.TestCase):
    def setUp(self):
        self.tmp = pathlib.Path(tempfile.mkdtemp())
        self.addCleanup(__import__("shutil").rmtree, self.tmp, True)
        self.rel = self.tmp / "release"
        self.rel.mkdir()
        env = {"XDG_DATA_HOME": str(self.tmp / "data"), "XDG_CACHE_HOME": str(self.tmp / "cache")}
        patcher = mock.patch.dict(os.environ, env)
        patcher.start()
        self.addCleanup(patcher.stop)

    def release(self, tag="v0.2.0", prerelease=False, sha=None, digest=True, pack=True):
        name = f"FrameSpaceDemo-{tag}.tar.gz"
        buf = io.BytesIO()
        with tarfile.open(fileobj=buf, mode="w:gz") as t:
            for path, text in (("FrameSpace/install.sh", INSTALL_SH), ("FrameSpace/VERSION", tag + "\n")):
                data = text.encode()
                info = tarfile.TarInfo(path)
                info.size, info.mode = len(data), 0o755
                t.addfile(info, io.BytesIO(data))
        (self.rel / name).write_bytes(buf.getvalue())
        real = hashlib.sha256(buf.getvalue()).hexdigest()
        (self.rel / (name + ".sha256")).write_text(f"{sha or real}  {name}\n")
        assets = [{"name": name + ".sha256", "browser_download_url": (self.rel / (name + ".sha256")).as_uri()}]
        if pack:
            a = {"name": name, "browser_download_url": (self.rel / name).as_uri()}
            if digest:
                a["digest"] = "sha256:" + real
            assets.append(a)
        api = self.rel / "latest.json"
        api.write_text(json.dumps({"tag_name": tag, "draft": False, "prerelease": prerelease, "assets": assets}))
        return api.as_uri()

    def install(self, api, **kw):
        out = io.StringIO()
        with redirect_stdout(out), redirect_stderr(out):
            rc = fsdemo.install(api, **kw)
        return rc, out.getvalue()

    def prefix(self):
        return self.tmp / "data" / "framespace"

    def test_installs_with_the_packs_own_script(self):
        rc, _ = self.install(self.release())
        self.assertEqual(rc, 0)
        self.assertEqual((self.prefix() / "VERSION").read_text().strip(), "v0.2.0")
        self.assertEqual((self.prefix() / "args").read_text().split(), ["--prefix", str(self.prefix())])
        self.assertEqual(list((self.tmp / "cache" / "frametop").iterdir()), [], "the download stays behind")

    def test_same_release_is_left_alone(self):
        api = self.release()
        self.install(api)
        (self.prefix() / "args").unlink()
        rc, out = self.install(api)
        self.assertEqual(rc, 0)
        self.assertIn("installed already", out)
        self.assertFalse((self.prefix() / "args").exists())
        self.install(api, force=True)
        self.assertTrue((self.prefix() / "args").exists())

    def test_a_checkouts_framespace_is_left_alone(self):
        self.prefix().mkdir(parents=True)
        (self.prefix() / "VERSION").write_text("0a4d6e0\n")
        rc, out = self.install(self.release())
        self.assertEqual(rc, 0)
        self.assertIn("isn't a release", out)
        self.assertEqual((self.prefix() / "VERSION").read_text().strip(), "0a4d6e0")

    def test_an_older_release_is_replaced(self):
        self.install(self.release("v0.1.1"))
        self.install(self.release("v0.2.0"))
        self.assertEqual((self.prefix() / "VERSION").read_text().strip(), "v0.2.0")

    def test_wrong_sha256_is_refused(self):
        api = self.release(sha="0" * 64, digest=False)
        with self.assertRaisesRegex(fsdemo.Refused, "isn't the release's"):
            self.install(api)
        self.assertFalse(self.prefix().exists())
        self.assertEqual(list((self.tmp / "cache" / "frametop").iterdir()), [])

    def test_github_digest_has_to_agree(self):
        with self.assertRaisesRegex(fsdemo.Refused, "differ"):
            self.install(self.release(sha="0" * 64))

    def test_prerelease_is_refused(self):
        with self.assertRaisesRegex(fsdemo.Refused, "stable"):
            self.install(self.release(prerelease=True))

    def test_odd_tag_is_refused(self):
        with self.assertRaisesRegex(fsdemo.Refused, "stable"):
            self.install(self.release(tag="nightly"))

    def test_release_without_a_pack_is_refused(self):
        with self.assertRaisesRegex(fsdemo.Refused, "no demo pack"):
            self.install(self.release(pack=False))

    def test_main_reports_a_refusal(self):
        api = self.release(prerelease=True)
        err = io.StringIO()
        with mock.patch.object(fsdemo, "API", api), redirect_stderr(err):
            self.assertEqual(fsdemo.main(["install"]), 1)
        self.assertIn("not installed", err.getvalue())

    def test_installed(self):
        self.assertEqual(fsdemo.main(["installed"]), 1)
        self.install(self.release())
        self.assertEqual(fsdemo.main(["installed"]), 0)


if __name__ == "__main__":
    unittest.main()
