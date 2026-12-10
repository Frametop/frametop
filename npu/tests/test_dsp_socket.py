"""framenpu's Transport.publish reads what dsp_service has sent before it sends its own notification, offline on
a socket pair: a client that never reads fills its socket, and dsp_service then logs a failed notify for it on
every job. An empty socket costs no wait, and a closed one still fails at the send."""
import pathlib
import socket
import sys
import time
import types
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / "app/framenpu/src"))
from framenpu.transport import Transport   # noqa: E402


def transport(sock):
    t = Transport.__new__(Transport)   # no DSP here: only the socket and the two words publish writes
    t.sock, t.words = sock, {}
    t.profile = types.SimpleNamespace(callback=0, dsp_base=0x1000, code=0x20, control=64)
    t.put = t.words.__setitem__
    return t


class PublishDrains(unittest.TestCase):
    def setUp(self):
        self.ours, self.service = socket.socketpair(socket.AF_UNIX, socket.SOCK_STREAM)
        self.ours.settimeout(3)
        self.service.setblocking(False)
        self.addCleanup(self.ours.close)
        self.addCleanup(self.service.close)

    def test_reads_what_the_service_sent(self):
        sent = 0
        try:
            while True:                       # fill our socket, as a client that never reads ends up
                sent += self.service.send(b"n" * 4096)
        except BlockingIOError:
            pass
        self.assertGreater(sent, 0)
        t = transport(self.ours)
        t.publish(direct=True)
        self.assertEqual(self.service.send(b"n"), 1)   # there is room again
        self.assertEqual(self.service.recv(64), b"client_notification\0")
        self.assertEqual(t.words, {0: 0x1021, 68: 1})

    def test_nothing_to_read_costs_no_wait(self):
        began = time.monotonic()
        transport(self.ours).publish()
        self.assertLess(time.monotonic() - began, 0.5)   # the socket's own timeout is 3 s
        self.assertEqual(self.service.recv(64), b"client_notification\0")

    def test_a_closed_service_still_fails_at_the_send(self):
        self.service.close()
        with self.assertRaises(OSError):
            transport(self.ours).publish()


if __name__ == "__main__":
    unittest.main()
