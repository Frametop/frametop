"""Downloads through a network that drops, stalls or changes: scripts/net.sh with the real curl, and
scripts/netretry.py, against a server on this machine that stalls, breaks off, or refuses. curl is
a wrapper on PATH that allows http (the scripts only take https) and calls a stall after 1 second,
not 20; sleep is a short one."""
import http.server
import io
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile
import threading
import unittest

REPO = pathlib.Path(__file__).resolve().parents[2]
NET = REPO / "scripts" / "net.sh"
sys.path.insert(0, str(REPO / "scripts"))
import netretry  # noqa: E402

BODY = os.urandom(300_000)
HALF = len(BODY) // 2
CURL = r"""#!/bin/bash
args=()
for a in "$@"; do case $a in =https) a==http ;; 20) a=1 ;; https://github.com) a=$HERE ;; esac; args+=("$a"); done
exec "$REAL_CURL" --noproxy '*' "${args[@]}"
"""


class Handler(http.server.BaseHTTPRequestHandler):
    """Answers each GET as the server's plan says, in turn (the last one again from then on)."""

    def do_HEAD(self):
        self.send_response(200)
        self.end_headers()

    def do_GET(self):
        s = self.server
        s.ranges.append(self.headers.get("Range"))
        what = s.plan.pop(0) if len(s.plan) > 1 else s.plan[0]
        if isinstance(what, int):
            self.send_response(what)
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        start = 0
        m = re.match(r"bytes=(\d+)-", self.headers.get("Range") or "")
        if m and what != "no-ranges":
            start = int(m[1])
            self.send_response(206)
            self.send_header("Content-Range", f"bytes {start}-{len(BODY) - 1}/{len(BODY)}")
        else:
            self.send_response(200)
        self.send_header("Content-Length", str(len(BODY) - start))
        self.end_headers()
        self.wfile.write(BODY[start:HALF] if what in ("stall", "break") else BODY[start:])
        self.wfile.flush()
        if what == "stall":      # the network went away: nobody tells the client
            s.over.wait(30)

    def log_message(self, *a):
        pass


class Server(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory(prefix="ft-net-")
        self.addCleanup(self.tmp.cleanup)
        self.dir = pathlib.Path(self.tmp.name)
        self.file = self.dir / "file"

    def serve(self, *plan):
        s = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        s.daemon_threads, s.plan, s.ranges, s.over = True, list(plan), [], threading.Event()
        threading.Thread(target=s.serve_forever, daemon=True).start()
        self.server = s
        self.addCleanup(lambda: (s.over.set(), s.shutdown(), s.server_close()))
        return f"http://127.0.0.1:{s.server_port}/file"


@unittest.skipUnless(shutil.which("curl"), "no curl here")
class Shell(Server):
    def bash(self, script, url, wait=600):
        bin_ = self.dir / "bin"
        bin_.mkdir(exist_ok=True)
        for name, text in (("curl", CURL), ("sleep", "#!/bin/sh\nexec /usr/bin/env -i /bin/sleep 0.1\n")):
            (bin_ / name).write_text(text)
            (bin_ / name).chmod(0o755)
        env = dict(os.environ, PATH=f"{bin_}:{os.environ['PATH']}", REAL_CURL=shutil.which("curl"), HERE=url,
                   FRAMETOP_NET_WAIT=str(wait))
        return subprocess.run(["bash", "-c", f'set -euo pipefail; . "$1"; {script}', "x", str(NET), str(self.file), url],
                              env=env, capture_output=True, text=True, timeout=60)

    def fetch(self, url, **kw):
        return self.bash('net_fetch "$2" "$3" -sS', url, **kw)

    def test_a_stalled_download_is_dropped_and_resumed(self):
        r = self.fetch(self.serve("stall", "go on"))
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertEqual(self.file.read_bytes(), BODY)
        self.assertEqual(self.server.ranges, [None, f"bytes={HALF}-"])   # what had come wasn't fetched again
        self.assertIn("The network dropped.", r.stderr)
        self.assertIn("Connected again.", r.stderr)

    def test_one_that_breaks_off_or_a_server_in_trouble_is_tried_again(self):
        r = self.fetch(self.serve("break", 503, 503, "go on"))
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertEqual(self.file.read_bytes(), BODY)
        self.assertEqual(r.stderr.count("The network dropped."), 1)   # said once

    def test_a_server_that_cant_resume_sends_it_all_again(self):
        r = self.fetch(self.serve("break", "no-ranges"))
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertEqual(self.file.read_bytes(), BODY)

    def test_what_waiting_cant_mend_fails_at_once(self):
        r = self.fetch(self.serve(404))
        self.assertEqual(r.returncode, 22)
        self.assertEqual(len(self.server.ranges), 1)
        self.assertNotIn("Waiting", r.stderr)
        self.file = self.dir / "no such folder" / "file"
        self.assertEqual(self.fetch(self.serve("go on")).returncode, 23)

    def test_it_gives_up_in_the_end_and_keeps_what_came(self):
        self.file.write_bytes(BODY[:1000])
        r = self.bash('net_spent() { echo 3; }; net_fetch "$2" "$3" -sS', "http://127.0.0.1:1/file", wait=9)
        self.assertEqual(r.returncode, 7, r.stderr)
        self.assertIn("giving up", r.stderr)
        self.assertEqual(self.file.read_bytes(), BODY[:1000])

    def test_no_wait_tries_once(self):   # hands/models.sh, before hand tracking starts
        r = self.fetch(self.serve(503), wait=0)
        self.assertEqual((r.returncode, len(self.server.ranges)), (22, 1))
        self.assertNotIn("Waiting", r.stderr)

    def test_time_asleep_isnt_time_waited(self):
        r = self.bash("SECONDS=100000; net_spent 5; net_spent 99990; net_spent 200000", "http://x")
        self.assertEqual(r.stdout.split(), ["60", "10", "0"])

    def test_a_command_that_downloads_is_run_again(self):
        url = self.serve("go on")
        r = self.bash('n=0; f() { n=$((n + 1)); [ $n = 3 ]; }; net_retry f; echo "$n"', url)
        self.assertEqual((r.returncode, r.stdout.strip()), (0, "3"), r.stderr)
        r = self.bash('f() { echo tried; return 5; }; net_retry f', url)
        self.assertEqual((r.returncode, r.stdout.count("tried")), (5, 4))   # not forever


class OneCopy(unittest.TestCase):
    def test_get_sh_has_the_same_lines(self):
        def block(path):
            text = path.read_text()
            return text[text.index("# net.sh: begin"):text.index("# net.sh: end")]
        self.assertEqual(block(REPO / "get.sh"), block(NET))

    def test_the_installer_has_the_same_file(self):
        self.assertTrue((REPO / "installer/frametop_installer/netretry.py").samefile(REPO / "scripts/netretry.py"))


class Python(Server):
    def patience(self, wait=600):
        return netretry.Patience(wait, sleep=lambda s: None, say=self.said.append)

    def download(self, *plan, limit=1 << 20, wait=600):
        self.said, out = [], io.BytesIO()
        digest = netretry.download(self.serve(*plan), out, limit, patience=self.patience(wait), timeout=1)
        return out.getvalue(), digest

    def test_a_stall_and_a_break_are_resumed(self):
        for what in ("stall", "break"):
            with self.subTest(what):
                got, digest = self.download(what, "go on")
                self.assertEqual(got, BODY)
                self.assertEqual(digest, netretry.hashlib.sha256(BODY).hexdigest())
                first, second = self.server.ranges
                self.assertIsNone(first)
                self.assertRegex(second, r"^bytes=[1-9]\d*-$")
                self.assertEqual(len(self.said), 1)

    def test_a_server_that_cant_resume_sends_it_all_again(self):
        self.assertEqual(self.download("break", "no-ranges")[0], BODY)

    def test_what_waiting_cant_mend_fails_at_once(self):
        with self.assertRaises(netretry.urllib.error.HTTPError):
            self.download(404)
        self.assertEqual(len(self.server.ranges), 1)
        with self.assertRaises(ValueError):
            self.download("go on", limit=1000)
        self.assertFalse(netretry.passing(OSError(netretry.errno.ENOSPC, "No space left on device")))

    def test_it_gives_up_in_the_end(self):
        with self.assertRaises(netretry.urllib.error.HTTPError):
            self.download(503, wait=5)
        self.assertEqual(len(self.server.ranges), 3)

    def test_a_short_body_isnt_a_whole_one(self):
        with netretry.urllib.request.urlopen(self.serve("break"), timeout=5) as r, \
                self.assertRaises(netretry.http.client.IncompleteRead):
            netretry.body(r, 1 << 20)


if __name__ == "__main__":
    unittest.main()
