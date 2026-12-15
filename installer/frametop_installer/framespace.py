"""Optional handoff to FrameSpace's own installer, independent of Frametop releases."""
import hashlib
import json
import re
import subprocess
import tempfile
import urllib.error
from pathlib import Path

from . import host, netretry, releases, selfupdate

APP_ID = "io.github.frametop.FrameSpaceInstaller"
BUNDLE = "FrameSpaceInstaller.flatpak"
SLUG = "Frametop/framespace"


def installed():
    return host.run(["flatpak", "info", APP_ID], timeout=15)[0] == 0


def release_json(url):
    """GitHub's answer. A network that drops is waited for."""
    return netretry.Patience(selfupdate.WAIT).call(lambda: releases.fetch(url))


def fetch(get=selfupdate.fetch_file, metadata=release_json):
    """Accept only the stable channel and this project's fixed asset names."""
    try:
        release = json.loads(metadata(f"https://api.github.com/repos/{SLUG}/releases/latest"))
    except urllib.error.HTTPError as exc:
        if exc.code == 404:
            raise ValueError("No public FrameSpace runtime release is available yet.") from exc
        raise
    tag = release.get("tag_name", "")
    if (release.get("draft") or release.get("prerelease") or not re.fullmatch(r"v[0-9]+\.[0-9]+\.[0-9]+", tag)
            or not all(releases.asset(release, name) for name in (BUNDLE, selfupdate.SUMS))):
        raise ValueError("The current FrameSpace release has no verified installer bundle.")
    base = f"https://github.com/{SLUG}/releases/download/{tag}/"
    sums = get(base + selfupdate.SUMS, selfupdate.MAX_SUMS).decode("utf-8")
    digest = selfupdate.listed_sum(sums, BUNDLE)
    if not re.fullmatch("[0-9a-f]{64}", digest):
        raise ValueError("The FrameSpace installer checksum is missing.")
    data = get(base + BUNDLE, selfupdate.MAX_BUNDLE)
    if hashlib.sha256(data).hexdigest() != digest:
        raise ValueError("The FrameSpace installer download failed its checksum check.")
    return data


def start(download, dry_run=False):
    if dry_run:
        return "Test run complete. No software was installed or opened."
    if download:
        data = fetch()
        host.CACHE.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=host.CACHE) as tmp:
            path = Path(tmp) / BUNDLE
            path.write_bytes(data)
            code, out, err = host.run(selfupdate.install_args(path), timeout=600)
            if code:
                detail = (err or out).decode("utf-8", "replace").strip()
                raise RuntimeError(detail or "Flatpak could not install FrameSpace Installer.")
    if not installed():
        raise RuntimeError("FrameSpace Installer could not be found. Try installing it again.")
    # Leave the separate app running when the Frametop window closes.
    subprocess.Popen(host.command(["flatpak", "run", APP_ID]), start_new_session=True,
                     stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    return "Choose Install runtime in FrameSpace Installer. You can also open it from the applications menu."
