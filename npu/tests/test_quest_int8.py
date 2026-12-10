"""The int8 Quest backbone's files (npu/quest/int8), offline: extract.py reads a made-up int8 ONNX backbone (no Meta
files), changes it as its tuning says and refuses one it can't serve right; tuning.json is whole; and link/ is the
kernel that kernel.c and build_link.py describe."""
import hashlib
import json
import pathlib
import sys
import tempfile
import unittest

import numpy as np

REPO = pathlib.Path(__file__).resolve().parents[2]
INT8 = REPO / "npu/quest/int8"
sys.path[:0] = [str(INT8), str(REPO / "hands/quest")]
import extract           # noqa: E402
import onnxpb as pb      # noqa: E402
import plan              # noqa: E402

ID = "ab" * 32
TYPES = {"float32": 1, "uint8": 2, "int8": 3, "int32": 6}
BLOCKS = [(s, b, (b == 1) + 1 if s > 1 else 1) for s, n in ((1, 2), (2, 3), (3, 5), (4, 2)) for b in range(1, n + 1)]
WIDTH = {0: 32, 1: 32, 2: 64, 3: 128, 4: 256}


class Onnx:
    """a backbone as Meta's int8 model has it: quantized convs, a ReLU and a quantize after each, float at the end"""

    def __init__(self):
        self.graph, self.rng = [], np.random.default_rng(1)

    def const(self, name, a):
        a = np.asarray(a)
        self.graph.append((pb.GRAPH_INITIALIZER, pb.LEN, pb.encode(
            [*((pb.TENSOR_DIMS, pb.VARINT, d) for d in a.shape), (pb.TENSOR_TYPE, pb.VARINT, TYPES[a.dtype.name]),
             (pb.TENSOR_NAME, pb.LEN, name.encode()), (pb.TENSOR_RAW, pb.LEN, a.tobytes())])))
        return name

    def node(self, op, inputs, out, strides=None):
        attrs = [(pb.NODE_ATTR, pb.LEN, pb.encode([(pb.ATTR_NAME, pb.LEN, b"strides"),
                                                  *[(pb.ATTR_INTS, pb.VARINT, strides)] * 2]))] if strides else []
        self.graph.append((pb.GRAPH_NODE, pb.LEN, pb.encode(
            [*((pb.NODE_INPUT, pb.LEN, i.encode()) for i in inputs), (pb.NODE_OUTPUT, pb.LEN, out.encode()),
             (pb.NODE_OP, pb.LEN, op.encode()), *attrs])))
        return out

    def quantized(self, x, scale, zero):
        q = [self.const(x + "_s", np.float32(scale)), self.const(x + "_z", np.uint8(zero))]
        return self.node("DequantizeLinear", [self.node("QuantizeLinear", [x, *q], x + "_q"), *q], x + "_dq")

    def conv(self, x, name, cin, cout, k, stride, zero=0):
        w = self.const(name + "_wq", self.rng.integers(-127, 128, (cout, cin, k, k), dtype=np.int8))
        s = self.const(name + "_ws", np.full(cout, .001, np.float32))
        b = self.const(name + "_bq", np.arange(cout, dtype=np.int32))
        bs = self.const(name + "_bs", np.full(cout, .00002, np.float32))
        wz, bz = self.const(name + "_wz", np.int8(0)), self.const(name + "_bz", np.int32(0))
        y = self.node("Conv", [x, self.node("DequantizeLinear", [w, s, wz], name + "_w"),
                               self.node("DequantizeLinear", [b, bs, bz], name + "_b")], name + "_y", stride)
        return self.quantized(y if zero else self.node("Relu", [y], name + "_r"), .02, zero)


def backbone():
    m = Onnx()
    x = m.node("MaxPool", [m.conv("images", "stem", 1, 32, 3, 1)], "pooled")
    for s, b, stride in BLOCKS:
        n, cin, cout = "s%db%d" % (s, b), WIDTH[s - 1 if b == 1 else s], WIDTH[s]
        y = m.conv(m.conv(x, n + "c1", cin, cout, 3, stride), n + "c2", cout, cout, 3, 1, 120)
        sh = m.conv(x, n + "ds", cin, cout, 1, stride, 120) if cin != cout else x
        x = m.quantized(m.node("Relu", [m.node("Add", [y, sh], n + "_a")], n + "_o"), .02, 0)
    w = m.rng.normal(0, .01, (60, 256, 3, 3)).astype(np.float32)
    m.node("Conv", [x, m.const("pw", w), m.const("pb", np.zeros(60, np.float32))], "out", 1)
    return pb.encode([(pb.MODEL_GRAPH, pb.LEN, pb.encode(m.graph))]), w


class Extract(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.onnx, cls.w = backbone()

    def setUp(self):
        d = tempfile.TemporaryDirectory()
        self.addCleanup(d.cleanup)
        self.dir = pathlib.Path(d.name)
        (self.dir / "fwdpe_2view_int8.onnx").write_bytes(self.onnx)
        self.npz()
        self.tuning = {ID: {"scale": {"s1b1c1": 2}, "zero": {"s2b1c2": -20}, "add": {"11": 1.5},
                            "range_lo": [-1.0] * 60, "range_hi": [1.0] * 60}}

    def npz(self, w=None, ident=ID):
        np.savez(self.dir / "quest_backbone.npz", **{
            "t0.w": np.zeros(1, np.float32), "t9.w": self.w if w is None else w, "t9.b": np.zeros(60, np.float32),
            "meta": np.frombuffer(json.dumps({"id": ident}).encode(), np.uint8)})

    def run_main(self):
        (self.dir / "tuning.json").write_text(json.dumps(self.tuning))
        extract.main(self.dir, self.dir / "out.npz", self.dir / "tuning.json")
        return plan.load(self.dir / "out.npz")

    def test_it_is_tuned_and_private(self):
        meta, arrays = self.run_main()
        self.assertEqual((meta["id"], len(meta["convs"]), len(meta["adds"])), (ID, 28, 12))
        self.assertAlmostEqual(meta["convs"]["s1b1c1"]["scale"], .04, places=6)
        self.assertAlmostEqual(meta["convs"]["s1b2c1"]["scale"], .02, places=6)
        self.assertEqual((meta["convs"]["s2b1c2"]["zero"], meta["convs"]["s2b1ds"]["stride"]), (100, 2))
        self.assertAlmostEqual(meta["adds"][11], .03, places=6)
        np.testing.assert_array_equal(arrays["proj_w"], self.w)
        np.testing.assert_allclose(arrays["stem_b"], np.arange(32) * .00002, rtol=1e-6)
        self.assertEqual((self.dir / "out.npz").stat().st_mode & 0o777, 0o600)

    def test_a_backbone_nobody_tuned_is_refused(self):
        self.npz(ident="cd" * 32)
        with self.assertRaisesRegex(ValueError, "tuned"):
            self.run_main()

    def test_files_of_two_models_are_refused(self):
        self.npz(self.w + 1)
        with self.assertRaisesRegex(ValueError, "one model"):
            self.run_main()

    def test_a_folder_without_the_int8_model_is_refused(self):
        (self.dir / "fwdpe_2view_int8.onnx").unlink()
        with self.assertRaises(OSError):
            self.run_main()


class Files(unittest.TestCase):
    def test_the_tuning(self):
        for ident, t in json.loads((INT8 / "tuning.json").read_text()).items():
            self.assertRegex(ident, r"^[0-9a-f]{64}$")
            self.assertEqual(sorted(t), ["add", "range_hi", "range_lo", "scale", "zero"])
            lo, hi = np.array(t["range_lo"]), np.array(t["range_hi"])
            self.assertEqual((lo.shape, hi.shape), ((60,), (60,)))
            self.assertTrue((hi > lo).all())

    def test_the_link_is_kernel_c(self):
        link = json.loads((INT8 / "link/link.json").read_text())
        self.assertEqual(link["npu_hands"]["sha256"], hashlib.sha256((INT8 / "kernel.c").read_bytes()).hexdigest())
        self.assertEqual(hashlib.sha256((INT8 / "link/teacher_link.bin").read_bytes()).hexdigest(), link["linked"]["sha256"])


if __name__ == "__main__":
    unittest.main()
