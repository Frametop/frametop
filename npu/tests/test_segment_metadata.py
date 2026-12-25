"""framenpu's _segment_metadata, offline: ft-npud's check on the 1 KB of metadata each DSP request returns. Words it
doesn't expect, ticks out of order or over the job's time, and a wrong residency status are refused (completion.py turns
that into a BAD answer). From upstream's tests/test_mercury_runtime.py."""
import pathlib
import struct
import sys
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / "app/framenpu/src"))
from framenpu import _mercury_common as C        # noqa: E402
from framenpu import mercury_runtime as M        # noqa: E402
from framenpu.errors import RecoveryRequired     # noqa: E402

N = 55        # descriptors a crop


def words(count):
    """a sound request's metadata: 10 ticks a descriptor"""
    w = [0] * 256
    w[:3] = [C.RS_MAGIC, M.IMAGE_CACHED + 4, N * count]
    if count > 1:
        w[48:48 + count] = [10 * N * (k + 1) for k in range(count)]
    w[96:96 + N] = [(count - 1) * 10 * N + 10 * (k + 1) for k in range(N)]
    return w


def check(w, count, resident=None, ticks=2000):
    return M._segment_metadata(struct.pack("<256I", *w), count, N, 6960, resident, ticks)


class SegmentMetadata(unittest.TestCase):
    def test_a_sound_request_passes_and_a_changed_word_is_refused(self):
        for count in (1, 2, 3):
            w = words(count)
            self.assertEqual(check(w, count)["crops"], count)
            for index in (0, 2, 3, 51, 64, 151):
                bad = w.copy()
                bad[index] += 1
                with self.subTest(count=count, word=index), self.assertRaises(RecoveryRequired):
                    check(bad, count)

    def test_ticks_out_of_order_are_refused(self):
        for count in (2, 3):
            w = words(count)
            for index, value in ((48, 0), (48 + count - 1, 1), (96, w[48 + count - 2])):
                bad = w.copy()
                bad[index] = value
                with self.subTest(count=count, word=index), self.assertRaises(RecoveryRequired):
                    check(bad, count)

    def test_a_body_longer_than_the_job_is_refused(self):
        w = words(3)
        check(w, 3, ticks=w[50])
        with self.assertRaises(RecoveryRequired):
            check(w, 3, ticks=w[50] - 1)

    def test_an_address_outside_the_image_is_refused(self):
        for at in (M.IMAGE_CACHED - 1, M.IMAGE_CACHED + 6960):
            w = words(1)
            w[1] = at
            with self.subTest(at), self.assertRaises(RecoveryRequired):
                check(w, 1)

    def test_residency_status(self):
        def status(value, resident):
            w = words(1)
            w[12] = value
            return check(w, 1, resident)["params_copied"]
        self.assertTrue(status(7, True))
        self.assertFalse(status(1, True))
        self.assertIsNone(status(0, False))
        for value, resident in ((0, True), (3, True), (5, True), (6, True), (1, False), (7, False), (1, None)):
            with self.subTest(status=value, resident=resident), self.assertRaises(RecoveryRequired):
                status(value, resident)


if __name__ == "__main__":
    unittest.main()
