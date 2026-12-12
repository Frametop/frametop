"""Frametop's two changes to the vendored framenpu for long sessions, offline: HmxPower reads and hashes the
5.8 MB firmware image once per process (again only when the file changes), not at each hold of HMX power; and
Transport.claim waits out another user's installed callback or command within its timeout, as it does a busy
gate, rather than failing the request at once."""
import ctypes
import pathlib
import struct
import sys
import tempfile
import types
import unittest

NPU = pathlib.Path(__file__).resolve().parents[1] / "app"
sys.path[:0] = [str(NPU / "framenpu/src")]
from framenpu import power as P                  # noqa: E402
from framenpu.errors import DeviceBusy           # noqa: E402
from framenpu.transport import Transport          # noqa: E402


class Program(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.image = pathlib.Path(self.tmp.name) / "cdsp.mbn"
        self.image.write_bytes(b"one")
        self.reads = []
        P._PROGRAMS.clear()

    def tearDown(self):
        P._PROGRAMS.clear()
        self.tmp.cleanup()

    def power(self):
        p = P.HmxPower.__new__(P.HmxPower)
        p.profile = types.SimpleNamespace(qcom_path=str(self.image), qcom_sha256="ab" * 32)
        p._read_program = lambda: self.reads.append(1) or tuple(range(76))
        return p

    def test_read_once_for_every_hold(self):
        for _ in range(5):
            self.assertEqual(self.power()._program(), tuple(range(76)))
        self.assertEqual(len(self.reads), 1)

    def test_read_again_once_the_file_changes(self):
        self.power()._program()
        self.image.write_bytes(b"another image")
        self.power()._program()
        self.assertEqual(len(self.reads), 2)
        self.assertEqual(len(P._PROGRAMS), 1)

    def test_a_refused_image_is_not_kept(self):
        p = self.power()

        def refuse():
            raise P.UnsupportedFirmware("Qualcomm firmware hash differs from the verified profile")
        p._read_program = refuse
        for _ in range(2):
            with self.assertRaises(P.UnsupportedFirmware):
                p._program()
        self.assertEqual(P._PROGRAMS, {})


class Claim(unittest.TestCase):
    """the operation gate in a bytearray: control word (state), +4 command, +8 owner; the callback word"""

    def transport(self, callback_for):
        t = Transport.__new__(Transport)
        t.profile = types.SimpleNamespace(control=0, callback=16)
        t.poisoned = t.owned = False
        t.transient_waits = 0
        mem = bytearray(32)
        struct.pack_into("<3I", mem, 0, 1, 0, 1)        # idle, no command, the gate free (owner 1)
        claims = []

        def get(off):
            if off == 16:
                return callback_for(len(claims))
            return struct.unpack_from("<I", mem, off)[0]

        def put(off, value):
            struct.pack_into("<I", mem, off, value)
        t.get, t.put, t.base = get, put, 0

        def cas(addr, expected, value, *_):
            cur = struct.unpack_from("<I", mem, addr)[0]
            want = ctypes.cast(expected, ctypes.POINTER(ctypes.c_uint32)).contents.value
            if cur != want:
                return False
            struct.pack_into("<I", mem, addr, value)
            claims.append(1)
            return True
        t._cas = cas
        return t, mem, claims

    def test_waits_out_a_callback_that_goes(self):
        t, mem, claims = self.transport(lambda n: 0x1000 if n < 3 else 0)
        t.claim(0.5)
        self.assertTrue(t.owned)
        self.assertEqual(len(claims), 3)                # given back twice, unchanged, then taken
        self.assertEqual(struct.unpack_from("<I", mem, 8)[0], 4)

    def test_one_that_stays_is_busy_at_the_timeout_with_what_it_saw(self):
        t, mem, claims = self.transport(lambda n: 0xF0A92000)
        with self.assertRaises(DeviceBusy) as cm:
            t.claim(0.02)
        self.assertIn("callback 0xf0a92000", str(cm.exception))
        self.assertFalse(t.owned)
        self.assertGreater(len(claims), 1)
        self.assertEqual(struct.unpack_from("<I", mem, 8)[0], 1)   # the gate given back


if __name__ == "__main__":
    unittest.main()
