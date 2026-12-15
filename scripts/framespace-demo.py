#!/usr/bin/env python3
"""Install FrameSpace's demo pack (Blocks, Dicer and FishSlop AR in the shared space) from its
newest stable release, on the Frame. install.sh's optional last step runs it; run it by hand too.

    scripts/framespace-demo.py install [--force]
    scripts/framespace-demo.py installed     # exit 0 when a FrameSpace pack is installed here

It takes the newest release of github.com/Frametop/framespace that is neither a draft nor a
prerelease and has a vX.Y.Z tag, downloads FrameSpaceDemo-<tag>.tar.gz, checks it against the
release's FrameSpaceDemo-<tag>.tar.gz.sha256 (and GitHub's own digest of it, when given), unpacks
it in a fresh folder and runs the pack's own install.sh. That needs no password: it installs in
~/.local/share/framespace and adds a menu entry for each app (framespace-NAME.desktop), which
Frametop's menu and FRunner list. The download is deleted afterwards. The pack's uninstall.sh, in
that folder, takes it away again; uninstalling Frametop leaves FrameSpace alone.

An install of the same release is left as it is, and so is a FrameSpace that isn't a release
(one installed from a FrameSpace checkout): --force replaces either.
FRAMESPACE_API points it at another releases/latest URL (the tests use file:// ones).
"""
import argparse
import http.client
import json
import os
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
import urllib.request

sys.path.append(os.path.dirname(os.path.realpath(__file__)))   # (python3 -I)
import netretry  # noqa: E402

API = os.environ.get("FRAMESPACE_API", "https://api.github.com/repos/Frametop/framespace/releases/latest")
TAG = re.compile(r"v[0-9]+\.[0-9]+\.[0-9]+")
MAX_JSON = 4 << 20
MAX_SUM = 4096
MAX_PACK = 1 << 30  # 1 GiB: v0.1.1's is 57 MB
WAIT = 180          # seconds without the network before it gives up: it's an optional part
HEADERS = {"User-Agent": "frametop-installer", "Accept": "*/*"}


class Refused(Exception):
    pass


def data_home():
    return os.environ.get("XDG_DATA_HOME") or os.path.expanduser("~/.local/share")


def prefix():
    return os.path.join(data_home(), "framespace")


def patience():
    return netretry.Patience(WAIT, say=lambda e: print(
        f"The network dropped ({e}). Waiting for it to come back.", flush=True))


def get(url, limit, out=None):
    """The bytes at url (at most limit), or with out, written to that file (then their sha256). A
    network that drops is waited for, and a file goes on from where it stopped (netretry.py)."""
    if out is not None:
        return netretry.download(url, out, limit, HEADERS, patience())

    def read():
        with urllib.request.urlopen(urllib.request.Request(url, headers=HEADERS), timeout=30) as r:
            return netretry.body(r, limit)
    return patience().call(read)


def latest(api=API):
    """(tag, pack URL, its .sha256 URL, GitHub's sha256 of the pack or None) of the newest stable release."""
    rel = json.loads(get(api, MAX_JSON))
    tag = rel.get("tag_name") or ""
    if rel.get("draft") or rel.get("prerelease") or not TAG.fullmatch(tag):
        raise Refused(f"the newest FrameSpace release ({tag or '?'}) isn't a stable vX.Y.Z one")
    assets = {a.get("name"): a for a in rel.get("assets") or []}
    name = f"FrameSpaceDemo-{tag}.tar.gz"
    pack, sums = assets.get(name), assets.get(name + ".sha256")
    if not pack or not sums:
        raise Refused(f"FrameSpace {tag} has no demo pack ({name} and {name}.sha256)")
    digest = pack.get("digest") or ""
    digest = digest[7:].lower() if digest.startswith("sha256:") else None
    return tag, pack["browser_download_url"], sums["browser_download_url"], digest


def listed_sum(text, name):
    for line in text.splitlines():
        parts = line.split()
        if len(parts) == 2 and parts[1].lstrip("*") == name and re.fullmatch(r"[0-9a-fA-F]{64}", parts[0]):
            return parts[0].lower()
    raise Refused(f"no sha256 for {name} in its .sha256")


def installed_version(where):
    try:
        with open(os.path.join(where, "VERSION")) as f:
            return f.read().strip()
    except OSError:
        return None


def install(api=API, force=False, run=subprocess.run):
    where = prefix()
    tag, url, sum_url, digest = latest(api)
    have = installed_version(where)
    if have and not force:
        if have == tag:
            print(f"FrameSpace demo pack {tag}: installed already, in {where}")
            return 0
        if not TAG.fullmatch(have):
            print(f"FrameSpace {have} in {where} isn't a release (a FrameSpace checkout's?): left alone. "
                  "Replace it with: scripts/framespace-demo.py install --force")
            return 0
    name = url.rsplit("/", 1)[-1]
    want = listed_sum(get(sum_url, MAX_SUM).decode("utf-8", "replace"), f"FrameSpaceDemo-{tag}.tar.gz")
    if digest and digest != want:
        raise Refused(f"{name}: GitHub's sha256 and the release's .sha256 differ")
    cache = os.path.join(os.environ.get("XDG_CACHE_HOME") or os.path.expanduser("~/.cache"), "frametop")
    os.makedirs(cache, exist_ok=True)
    work = tempfile.mkdtemp(prefix="framespace-demo-", dir=cache)
    try:
        tarball = os.path.join(work, "pack.tar.gz")
        print(f"downloading FrameSpace demo pack {tag} ...", flush=True)
        with open(tarball, "wb") as out:
            got = get(url, MAX_PACK, out)
        if got != want:
            raise Refused(f"{name}: sha256 {got} isn't the release's {want}")
        unpacked = os.path.join(work, "unpacked")
        os.mkdir(unpacked)
        with tarfile.open(tarball) as t:
            t.extractall(unpacked, filter="data")
        script = os.path.join(unpacked, "FrameSpace", "install.sh")
        if not os.path.isfile(script):
            raise Refused(f"{name} has no FrameSpace/install.sh")
        return run(["bash", script, "--prefix", where]).returncode
    finally:
        shutil.rmtree(work, ignore_errors=True)


def main(argv=None):
    p = argparse.ArgumentParser(description="Install FrameSpace's demo pack from its newest release.")
    p.add_argument("command", choices=["install", "installed"])
    p.add_argument("--force", action="store_true", help="replace the same release, or a FrameSpace that isn't a release")
    a = p.parse_args(argv)
    if a.command == "installed":
        return 0 if os.path.isfile(os.path.join(prefix(), "menu-entries")) else 1
    try:
        return install(API, force=a.force)
    except (Refused, OSError, http.client.HTTPException, ValueError, tarfile.TarError) as e:
        print(f"FrameSpace demo pack: not installed: {e}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
