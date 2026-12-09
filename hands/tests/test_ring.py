#!/usr/bin/python3
"""hands/tools/ring.py on a made-up ft-camd ring (camd/fhring.h, written by
recorder/fhformat.py's layout): a frame, the cameras' flags and dark_mean, and a colour
camera's frame. Needs numpy."""
import os
import struct
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "tools"))
sys.path.insert(0, os.path.dirname(os.path.dirname(HERE)))
from recorder import fhformat  # noqa: E402

try:
    import numpy  # noqa: F401
    import ring  # noqa: E402
except ImportError:
    ring = None

W, H, SLOTS = 8, 4, 2


def make_ring(path):
    """Three cameras: a mono one with frame 3 published and a dark mean, its dark twin, and a
    colour one with frame 1 (its Y rows 0, 1, 2..., its Cb,Cr rows 100, 101...)."""
    slot_bytes = fhformat.RING_SLOT.size + W * H
    color_bytes = fhformat.RING_SLOT.size + W * H * 3 // 2
    slot0 = fhformat.ring_cam_offset(fhformat.RING_MAX_CAMS)
    color0 = slot0 + 2 * SLOTS * slot_bytes
    size = color0 + SLOTS * color_bytes
    data = bytearray(size)
    fhformat.RING_HDR.pack_into(data, 0, fhformat.RING_MAGIC, fhformat.RING_VERSION, 0, 3, 0, size, 4242, 0)
    fhformat.RING_CAM.pack_into(data, fhformat.ring_cam_offset(2), b"imx616 0-001a", b"color_video3", 3, fhformat.FMT_NV12,
                                W, H, W, SLOTS, color0, color_bytes, 1, 1, 0, fhformat.CAM_COLOR, 0.0)
    off = color0 + (1 % SLOTS) * color_bytes
    fhformat.RING_SLOT.pack_into(data, off, 2 * 1 + 2, 1, 5, 6, 7, 8, 9.0)
    data[off + fhformat.RING_SLOT.size: off + color_bytes] = bytes(range(W * H)) + bytes(range(100, 100 + W * H // 2))
    for i, (name, flags, dark) in enumerate([(b"slam_left", 0, 12.5), (b"slam_left_dk", fhformat.CAM_DARK, 0.0)]):
        fhformat.RING_CAM.pack_into(data, fhformat.ring_cam_offset(i), b"og01a1b", name, 9 + i, fhformat.FMT_GREY8,
                                    W, H, W, SLOTS, slot0 + i * SLOTS * slot_bytes, slot_bytes,
                                    3 if i == 0 else 0, 3, 0, flags, dark)
    off = slot0 + (3 % SLOTS) * slot_bytes
    fhformat.RING_SLOT.pack_into(data, off, 2 * 3 + 2, 3, 111, 222, 333, 7, 40.0)
    data[off + fhformat.RING_SLOT.size: off + slot_bytes] = bytes(range(W * H))
    struct.pack_into("<Q", data, fhformat.RING_HEARTBEAT_OFF, 1)
    with open(path, "wb") as f:
        f.write(bytes(data))


@unittest.skipUnless(ring, "no numpy")
class RingTest(unittest.TestCase):
    def setUp(self):
        fd, self.path = tempfile.mkstemp(prefix="fhring-test-")
        os.close(fd)
        make_ring(self.path)
        self.ring = ring.Ring(self.path)

    def tearDown(self):
        self.ring.map.close()
        with open(self.path, "wb"):   # (emptied; the temp folder is the system's)
            pass

    def test_cameras_flags_and_dark_mean(self):
        mono, dark, color = self.ring.cams
        self.assertEqual((color.name, color.dark, color.color, color.format), ("color_video3", False, True, fhformat.FMT_NV12))
        self.assertEqual((mono.name, mono.flags, mono.dark, mono.color), ("slam_left", 0, False, False))
        self.assertEqual((dark.name, dark.dark, dark.color), ("slam_left_dk", True, False))
        self.assertEqual(self.ring.dark_mean(mono), 12.5)
        self.assertEqual(self.ring.dark_mean(dark), 0.0)

    def test_frame(self):
        mono = self.ring.cams[0]
        self.assertEqual(self.ring.latest(mono), 3)
        f = self.ring.read(mono)
        self.assertEqual((f.frame, f.capture_ns, f.dqbuf_ns, f.v4l2_seq, f.mean), (3, 111, 222, 7, 40.0))
        self.assertEqual(f.image.shape, (H, W))
        self.assertEqual(int(f.image[1, 0]), W)
        self.assertIsNone(f.chroma)
        self.assertIsNone(self.ring.read(self.ring.cams[1]))   # nothing published

    def test_colour_frame(self):
        f = self.ring.read(self.ring.cams[2])
        self.assertEqual((f.frame, f.dqbuf_ns), (1, 6))
        self.assertEqual((f.image.shape, f.chroma.shape), ((H, W), (H // 2, W // 2, 2)))
        self.assertEqual(int(f.image[1, 0]), W)
        # each pair is Cb then Cr; the second row of pairs comes after a whole row of them
        self.assertEqual([int(v) for v in f.chroma[0, 1]], [102, 103])
        self.assertEqual([int(v) for v in f.chroma[1, 0]], [100 + W, 101 + W])


if __name__ == "__main__":
    unittest.main()
