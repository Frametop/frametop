"""Python downloads that live through a network that drops, stalls or changes: scripts/net.sh's
rules, for urllib. Frametop Installer has this file too (installer/frametop_installer/netretry.py
links here), and scripts/framespace-demo.py and keyboard/fetch.py import it from here.

A urllib timeout is how long one read may stall, so a connection whose network went away ends with
an error after that long. Patience(wait).call(work) runs work() again after such an error, until
WAIT seconds went by without progress. An answer that waiting can't change (a 404, a full disk
while saving) is raised at once. Standard library only.
"""
import errno
import hashlib
import http.client
import time
import urllib.error
import urllib.request

LOCAL = {errno.ENOSPC, errno.EDQUOT, errno.EACCES, errno.EPERM, errno.EROFS, errno.ENOENT, errno.EIO}


def passing(error):
    """Could this error be gone once the network is back?"""
    if isinstance(error, urllib.error.HTTPError):
        return error.code in (408, 425, 429) or error.code >= 500
    if isinstance(error, urllib.error.URLError) and isinstance(error.reason, OSError):
        error = error.reason
    if isinstance(error, OSError):
        return error.errno not in LOCAL
    return isinstance(error, http.client.HTTPException)


class Patience:
    """Waits for the network for WAIT seconds in all, over every call made with it. say(error) is
    called once each time the connection drops."""

    def __init__(self, wait, pause=2, say=None, sleep=time.sleep, clock=time.monotonic):
        self.wait, self.pause, self.say, self.sleep, self.clock = wait, pause, say, sleep, clock
        self.spent = 0

    def call(self, work, progress=lambda: 0):
        """work()'s result. The wait starts over whenever progress() has changed since."""
        seen, said = progress(), False
        while True:
            began = self.clock()
            try:
                return work()
            except Exception as e:
                if not passing(e):
                    raise
                if progress() != seen:
                    seen, said, self.spent = progress(), False, 0
                else:
                    self.spent += self.clock() - began
                self.spent += self.pause
                if self.spent > self.wait:
                    raise
                if self.say and not said:
                    self.say(e)
                    said = True
            self.sleep(self.pause)


def body(response, limit):
    """A response's bytes. More than LIMIT is a ValueError; fewer than it said is an error that
    passes (http.client returns a body cut short as if it were whole)."""
    data = response.read(limit + 1)
    if len(data) > limit:
        raise ValueError(f"the answer is more than {limit} bytes")
    if getattr(response, "length", None):
        raise http.client.IncompleteRead(data, response.length)
    return data


def download(url, out, limit, headers=None, patience=None, timeout=30):
    """Write url's bytes to the open, empty file OUT, resuming after a break. Returns their sha256."""
    patience = patience or Patience(600)
    got, digest = 0, hashlib.sha256()

    def rest():
        nonlocal got, digest
        req = urllib.request.Request(url, headers=dict(headers or {}))
        if got:
            req.add_header("Range", f"bytes={got}-")
        with urllib.request.urlopen(req, timeout=timeout) as r:
            if got and not (getattr(r, "status", None) == 206
                            and r.headers.get("Content-Range", "").startswith(f"bytes {got}-")):
                out.seek(0)      # the whole file again: this server doesn't resume
                out.truncate()
                got, digest = 0, hashlib.sha256()
            while chunk := r.read(1 << 16):
                if got + len(chunk) > limit:
                    raise ValueError(f"{url}: more than {limit} bytes")
                out.write(chunk)
                digest.update(chunk)
                got += len(chunk)
            if getattr(r, "length", None):
                raise http.client.IncompleteRead(b"", r.length)
    patience.call(rest, lambda: got)
    return digest.hexdigest()
