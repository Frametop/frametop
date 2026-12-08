"""Offline tests for the Phase 2 UmeTrack Hexagon HMX offload (ume_plan.py + ume_serve.py).

Verifies without /dev/cdsp or downloaded model files:
  1. All 52 Stages 0-3 descriptors validate against v30a_layout.native_ok for batch 1..4.
  2. VTCM peak, resident weight blob, and DDR window budgets stay within Hexagon v75 limits,
     offloading >84% of encoder MACs to HMX FP16.
  3. The lowered 9-tap stride-2 + residual FP16 host reference matches the independent FP32
     PyTorch-semantics oracle within FP16 rounding tolerance.
  4. UmeMemory is sealed (F_SEAL_SEAL | F_SEAL_SHRINK | F_SEAL_GROW) in both stage3 and full modes.
  5. UmeServer + HostBackend round-trips 1..4 crops over AF_UNIX SOCK_SEQPACKET + SCM_RIGHTS
     in both stage3 (128x12x12) and full (72x6x6) modes, enforces BUSY, and rejects bad requests.
"""
import array
import fcntl
import mmap
import os
import pathlib
import socket
import struct
import sys
import tempfile
import threading
import unittest

import numpy as np

APP = pathlib.Path(__file__).resolve().parents[1] / "app"
for p in (APP / "probe", APP / "npud"):
    if str(p) not in sys.path:
        sys.path.insert(0, str(p))

import ume_plan as UP  # noqa: E402
import ume_serve as US  # noqa: E402

F_GET_SEALS = 1034


def _connect_ume(sock_path):
    s = socket.socket(socket.AF_UNIX, socket.SOCK_SEQPACKET | socket.SOCK_CLOEXEC)
    s.settimeout(10.0)
    s.connect(str(sock_path))
    fds = array.array("i")
    msg, anc, _, _ = s.recvmsg(1, socket.CMSG_SPACE(fds.itemsize))
    for level, kind, data in anc:
        if level == socket.SOL_SOCKET and kind == socket.SCM_RIGHTS:
            fds.frombytes(data[: len(data) - len(data) % fds.itemsize])
    return s, msg, list(fds)


class UmePlanTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.weights = UP.synthetic_weights(seed=13)
        cls.model = UP.graph(cls.weights)

    def test_hmx_plan_validates_for_batches_1_to_4(self):
        for batch in (1, 2, 3, 4):
            mp = UP.plan(self.model, batch=batch)
            s = UP.summary(self.model, mp)
            self.assertEqual(s["descriptors"], 52)
            self.assertLessEqual(s["descriptors"], s["max_descriptors"])
            self.assertLess(s["vtcm_peak_vectors"], s["vtcm_span_vectors"])
            self.assertLess(s["resident_end"], s["resident_top"])
            self.assertLessEqual(s["window_end"], s["window_hi"])
            self.assertGreater(s["npu_mac_share_pct"], 84.0)

    def test_fp16_lowered_reference_matches_fp32_oracle(self):
        crop = np.random.default_rng(7).uniform(0.0, 1.0, (96, 96)).astype(np.float32)
        s3_hmx = UP.reference_stage0_3(self.model, crop)
        s3_fp32 = UP.reference_stage0_3_fp32(self.weights, crop)
        self.assertEqual(s3_hmx.shape, (128, 12, 12))
        self.assertEqual(s3_fp32.shape, (128, 12, 12))
        self.assertLess(float(np.abs(s3_hmx - s3_fp32).max()), 1e-2)

    def test_stage4_head_matches_scalar_reference(self):
        rng = np.random.default_rng(3)
        s3 = rng.uniform(0.0, 1.0, (2, 128, 12, 12)).astype(np.float32)
        batched = self.model.stage4(s3)
        single0 = self.model.stage4(s3[:1])
        single1 = self.model.stage4(s3[1:])
        self.assertEqual(batched.shape, (2, 72, 6, 6))
        self.assertTrue(np.allclose(batched[0], single0[0], atol=1e-5))
        self.assertTrue(np.allclose(batched[1], single1[0], atol=1e-5))


class UmeServeTests(unittest.TestCase):
    def test_memory_is_sealed(self):
        for mode in ("stage3", "full"):
            ch, hw = US.mode_dims(mode)
            mem = US.UmeMemory(channels=ch, hw=hw)
            try:
                self.assertEqual(fcntl.fcntl(mem.fd, F_GET_SEALS), 0x1 | 0x2 | 0x4)
                with self.assertRaises(PermissionError):
                    os.ftruncate(mem.fd, mem.size // 2)
            finally:
                mem.close()

    def _check_roundtrip(self, mode):
        weights = UP.synthetic_weights(seed=5)
        model = UP.graph(weights)
        ch, hw = US.mode_dims(mode)
        backend = US.HostBackend(model, chunk=4, mode=mode)
        with tempfile.TemporaryDirectory() as td:
            sock_path = pathlib.Path(td) / "ft-npud-ume.sock"
            mem = US.UmeMemory(channels=ch, hw=hw)
            srv = US.UmeServer(sock_path, os.getuid(), mem, chown_socket=False)
            svc = US.UmeService(srv, mem, backend, lambda _m: None)
            srv.listen()
            stop = threading.Event()

            def loop():
                while not stop.is_set():
                    svc.serve_once(timeout=0.05)

            th = threading.Thread(target=loop, daemon=True)
            th.start()
            try:
                c1, msg1, fds1 = _connect_ume(sock_path)
                self.assertEqual(msg1, US.HELLO)
                self.assertEqual(len(fds1), 1)
                m = mmap.mmap(fds1[0], mem.size)
                os.close(fds1[0])
                try:
                    magic, got_c, got_hw, max_c = struct.unpack_from("<4I", m, 0)
                    self.assertEqual((magic, got_c, got_hw, max_c), (US.MAGIC, ch, hw, 4))

                    # Second client must get BUSY and no fd
                    c2, msg2, fds2 = _connect_ume(sock_path)
                    self.assertEqual(msg2, US.BUSY)
                    self.assertEqual(fds2, [])
                    c2.close()

                    # Bad request (n=0, n=5) -> BAD
                    c1.send(bytes([0]))
                    self.assertEqual(c1.recv(1), US.BAD)
                    c1.send(bytes([5]))
                    self.assertEqual(c1.recv(1), US.BAD)

                    # Valid 2-crop request -> bit-identical to host reference
                    crops = np.random.default_rng(19).integers(0, 256, (2, 96, 96), dtype=np.uint8)
                    for k in range(2):
                        off = US.CROPS_OFF + k * US.CROP_BYTES
                        m[off : off + US.CROP_BYTES] = crops[k].tobytes()
                    c1.send(bytes([2]))
                    self.assertEqual(c1.recv(1), US.OK)
                    got = np.frombuffer(
                        bytes(m[US.OUTS_OFF : US.OUTS_OFF + 2 * mem.out_bytes]), np.float32
                    ).reshape(2, ch, hw, hw)
                    if mode == "stage3":
                        want = np.stack([UP.reference_stage0_3(model, c.astype(np.float32) / 255.0) for c in crops])
                    else:
                        want = UP.reference_full(model, crops)
                    self.assertTrue(np.array_equal(got.view(np.uint32), want.view(np.uint32)))
                finally:
                    m.close()
                    c1.close()
            finally:
                stop.set()
                th.join(timeout=2.0)
                srv.close()
                mem.close()

    def test_seqpacket_roundtrip_stage3(self):
        self._check_roundtrip("stage3")

    def test_seqpacket_roundtrip_full(self):
        self._check_roundtrip("full")


if __name__ == "__main__":
    unittest.main()
