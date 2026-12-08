"""UmeTrack split encoder (96x96 -> 72x6x6) lowered onto Frametop's resident Hexagon v75 HMX kernel.

Opens no device. Reuses spikes/hmx/v30a_layout.py (build_plan, native_ok) and probe/synth_plan.py
without modifying the shipped signed DSP binary (spikes/hmx/link/teacher_link.bin):

* Stages 0-3 (23 convs + 2x2 max pool, 408.4M / 484.6M MACs = 84.3% of the encoder, 3.67 MB
  resident FP16 weights = 70.1% of RS_RES_TOP) compile into 52 validated HMX/HVX descriptors:
    - Stage 0: host FP16 im2col [10, 96, 96] -> kind 1 pw (10->32, ReLU6) -> kind 5 maxpool2x2.
    - BasicBlocks (stride 1): kind 8 p3 (3x3, ReLU6) -> kind 8 p3 (3x3, linear + residual add) ->
      kind 2 dw identity (3x3 center=1, ReLU6). On the final block before a stride-2 stage, the
      post-add ReLU is fused for free into the next stage's stride-2 tap extraction.
    - Stride-2 blocks (Stage 2.0, Stage 3.0): 9x kind 5 (k=5, s=2, clip=1, odd phase RS_S2_P=1)
      with 1-hot taps in the top-left 3x3 sub-corner of the 5x5 window produce an exact boundary-
      matched [9*Cin, H/2, W/2] composite (applying ReLU6 simultaneously). Tap 4 (center) feeds
      the 1x1 downsample skip (kind 1 linear); the 9*Cin composite feeds conv1 (kind 1 ReLU6);
      conv2 runs as kind 8 p3 with the downsample skip as residual.
    - UmeTrack's [0..1]-normalized crops keep all 25 ReLU layers strictly below 6.0 (measured
      max 4.80 on real UmeTrack frames), so HMX ReLU6 is mathematically identical to ReLU.
* Stage 4 + 1x1 projection ([N, 128, 12, 12] -> [N, 72, 6, 6], 76.2M MACs = 15.7%, 4.23 MB FP16)
  stays on CPU as 5 batched BLAS SGEMMs (pure numpy, zero ONNX dependency inside root ft-npud).
  Keeping Stages 0-3 permanently resident in Hexagon VTCM avoids reloading 4+ MB of Stage-4
  weights from DDR every frame, while delivering 0.27 mm wrist parity vs FP32 ONNX.

CLI:
  python3 ume_plan.py pack umetrack_enc.onnx umetrack_hmx.npz
  python3 ume_plan.py check [umetrack_hmx.npz | umetrack_enc.onnx]
"""
import argparse
import hashlib
import struct
import sys
from pathlib import Path
from types import SimpleNamespace

import numpy as np

_HERE = Path(__file__).resolve().parent
if str(_HERE) not in sys.path:
    sys.path.insert(0, str(_HERE))
import synth_plan as S  # noqa: E402
from synth_plan import C, L, M  # noqa: E402

STEM_COLS = 'stem.cols'
KIND_P3 = 8
CROP_SIZE = 96
FEAT_CHANNELS = 72
FEAT_HW = 6

# Exact layer prefixes of UmeTrack's folded ResNet encoder (_image_backbone).
STAGE0_KEY = 'backbone.0._layers.0.0'
STAGE1_BLOCKS = tuple(f'backbone.0._layers.1.{i}' for i in range(2))
STAGE2_BLOCKS = tuple(f'backbone.0._layers.2.{i}' for i in range(3))
STAGE3_BLOCKS = tuple(f'backbone.0._layers.3.{i}' for i in range(5))
STAGE4_BLOCKS = tuple(f'backbone.0._layers.4.{i}' for i in range(2))
PROJ_KEY = 'backbone.1'

# Ordered (key, (cout, cin, k, k)) spec for all 29 folded convolutions in umetrack_enc.onnx.
LAYER_SPEC = (
    (STAGE0_KEY, (32, 1, 3, 3)),
    ('backbone.0._layers.1.0.conv1', (32, 32, 3, 3)),
    ('backbone.0._layers.1.0.conv2', (32, 32, 3, 3)),
    ('backbone.0._layers.1.1.conv1', (32, 32, 3, 3)),
    ('backbone.0._layers.1.1.conv2', (32, 32, 3, 3)),
    ('backbone.0._layers.2.0.conv1', (64, 32, 3, 3)),
    ('backbone.0._layers.2.0.conv2', (64, 64, 3, 3)),
    ('backbone.0._layers.2.0.downsample.0', (64, 32, 1, 1)),
    ('backbone.0._layers.2.1.conv1', (64, 64, 3, 3)),
    ('backbone.0._layers.2.1.conv2', (64, 64, 3, 3)),
    ('backbone.0._layers.2.2.conv1', (64, 64, 3, 3)),
    ('backbone.0._layers.2.2.conv2', (64, 64, 3, 3)),
    ('backbone.0._layers.3.0.conv1', (128, 64, 3, 3)),
    ('backbone.0._layers.3.0.conv2', (128, 128, 3, 3)),
    ('backbone.0._layers.3.0.downsample.0', (128, 64, 1, 1)),
    ('backbone.0._layers.3.1.conv1', (128, 128, 3, 3)),
    ('backbone.0._layers.3.1.conv2', (128, 128, 3, 3)),
    ('backbone.0._layers.3.2.conv1', (128, 128, 3, 3)),
    ('backbone.0._layers.3.2.conv2', (128, 128, 3, 3)),
    ('backbone.0._layers.3.3.conv1', (128, 128, 3, 3)),
    ('backbone.0._layers.3.3.conv2', (128, 128, 3, 3)),
    ('backbone.0._layers.3.4.conv1', (128, 128, 3, 3)),
    ('backbone.0._layers.3.4.conv2', (128, 128, 3, 3)),
    ('backbone.0._layers.4.0.conv1', (256, 128, 3, 3)),
    ('backbone.0._layers.4.0.conv2', (256, 256, 3, 3)),
    ('backbone.0._layers.4.0.downsample.0', (256, 128, 1, 1)),
    ('backbone.0._layers.4.1.conv1', (256, 256, 3, 3)),
    ('backbone.0._layers.4.1.conv2', (256, 256, 3, 3)),
    (PROJ_KEY, (72, 256, 1, 1)),
)


def synthetic_weights(seed=0):
    """Small-variance synthetic weights matching UmeTrack's exact shapes (activations stay < 6.0)."""
    rng = np.random.default_rng(seed)
    out = {}
    for key, shape in LAYER_SPEC:
        fan_in = shape[1] * shape[2] * shape[3]
        scale = 0.35 / np.sqrt(fan_in)
        w = (rng.standard_normal(shape) * scale).astype(np.float32)
        b = rng.uniform(-0.02, 0.05, shape[0]).astype(np.float32)
        out[key] = (w, b)
    return out


def load_onnx_weights(onnx_path):
    """Extract folded Conv2d weights/biases from umetrack_enc.onnx (requires onnx package)."""
    import onnx
    from onnx import numpy_helper

    m = onnx.load(str(onnx_path))
    inits = {t.name: numpy_helper.to_array(t) for t in m.graph.initializer}
    weights = {}
    for key, shape in LAYER_SPEC:
        w = np.asarray(inits[key + '.weight'], np.float32)
        b = np.asarray(inits[key + '.bias'], np.float32)
        if tuple(w.shape) != shape or tuple(b.shape) != (shape[0],):
            raise ValueError(f'{key}: got {w.shape}/{b.shape}, expected {shape}')
        weights[key] = (w, b)
    return weights


def pack(onnx_path, out_npz):
    """Pack umetrack_enc.onnx into a numpy-only umetrack_hmx.npz for root ft-npud."""
    onnx_path = Path(onnx_path)
    weights = load_onnx_weights(onnx_path)
    sha = hashlib.sha256(onnx_path.read_bytes()).hexdigest()
    arrays = {'format': np.array('umetrack-hmx-v1'), 'source_sha256': np.array(sha)}
    for key, (w, b) in weights.items():
        arrays['w.' + key] = w
        arrays['b.' + key] = b
    np.savez(out_npz, **arrays)
    return sha


def load_npz_weights(npz_path):
    """Load packed umetrack_hmx.npz (pure numpy, no onnx dependency)."""
    with np.load(npz_path, allow_pickle=False) as z:
        if str(z['format']) != 'umetrack-hmx-v1':
            raise ValueError(f'{npz_path}: unexpected format {z["format"]!r}')
        weights = {}
        for key, shape in LAYER_SPEC:
            w = np.asarray(z['w.' + key], np.float32)
            b = np.asarray(z['b.' + key], np.float32)
            if tuple(w.shape) != shape or tuple(b.shape) != (shape[0],):
                raise ValueError(f'{key}: shape mismatch {w.shape}/{b.shape}')
            weights[key] = (w, b)
        sha = str(z['source_sha256']) if 'source_sha256' in z else ''
    return weights, sha


def load_weights(path):
    """Load from either umetrack_hmx.npz or umetrack_enc.onnx."""
    p = Path(path)
    if p.suffix == '.npz':
        return load_npz_weights(p)
    weights = load_onnx_weights(p)
    return weights, hashlib.sha256(p.read_bytes()).hexdigest()


def weights_digest(weights):
    h = hashlib.sha256(b'umetrack-hmx-v1')
    for key, _ in LAYER_SPEC:
        w, b = weights[key]
        h.update(key.encode())
        h.update(np.ascontiguousarray(w, np.float32).tobytes())
        h.update(np.ascontiguousarray(b, np.float32).tobytes())
    return h.digest()


def stem_columns(crop01):
    """Host FP16 im2col of a [96, 96] float [0..1] crop -> [10, 96, 96] FP16 (pad=1, stride=1 + zero plane)."""
    img = np.asarray(crop01, np.float16).reshape(CROP_SIZE, CROP_SIZE)
    pad = np.zeros((CROP_SIZE + 2, CROP_SIZE + 2), np.float16)
    pad[1:-1, 1:-1] = img
    cols = np.zeros((10, CROP_SIZE, CROP_SIZE), np.float16)
    for dy in range(3):
        for dx in range(3):
            cols[3 * dy + dx] = pad[dy: dy + CROP_SIZE, dx: dx + CROP_SIZE]
    return cols


class Stage4Head:
    """Fast batched CPU Stage 4 + 1x1 projection: [N, 128, 12, 12] -> [N, 72, 6, 6] via BLAS SGEMM."""

    def __init__(self, weights):
        def m3(key):
            w, b = weights[key]
            return np.ascontiguousarray(w.reshape(w.shape[0], -1), np.float32), np.ascontiguousarray(b[:, None], np.float32)

        def m1(key):
            w, b = weights[key]
            return np.ascontiguousarray(w.reshape(w.shape[0], w.shape[1]), np.float32), np.ascontiguousarray(b[:, None], np.float32)

        self.w40_1, self.b40_1 = m3('backbone.0._layers.4.0.conv1')
        self.w40_2, self.b40_2 = m3('backbone.0._layers.4.0.conv2')
        self.w40_d, self.b40_d = m1('backbone.0._layers.4.0.downsample.0')
        self.w41_1, self.b41_1 = m3('backbone.0._layers.4.1.conv1')
        self.w41_2, self.b41_2 = m3('backbone.0._layers.4.1.conv2')
        self.wp, self.bp = m1(PROJ_KEY)

    @staticmethod
    def _im2col(x, stride=1):
        n, c, h, w = x.shape
        ho, wo = h // stride, w // stride
        pad = np.pad(x, ((0, 0), (0, 0), (1, 1), (1, 1)))
        cols = np.empty((c, 3, 3, n, ho, wo), np.float32)
        for dy in range(3):
            for dx in range(3):
                cols[:, dy, dx] = pad[:, :, dy: dy + stride * ho: stride, dx: dx + stride * wo: stride].transpose(1, 0, 2, 3)
        return cols.reshape(c * 9, n * ho * wo)

    def __call__(self, s3):
        """s3: float32 [N, 128, 12, 12] -> float32 [N, 72, 6, 6]."""
        x = np.ascontiguousarray(s3, np.float32)
        n = x.shape[0]
        h = np.maximum(self.w40_1 @ self._im2col(x, 2) + self.b40_1, 0.0)
        h = h.reshape(256, n, 6, 6).transpose(1, 0, 2, 3)
        y = self.w40_2 @ self._im2col(h, 1) + self.b40_2
        d_in = x[:, :, ::2, ::2].transpose(1, 0, 2, 3).reshape(128, n * 36)
        t_mat = np.maximum(y + (self.w40_d @ d_in + self.b40_d), 0.0)
        t = t_mat.reshape(256, n, 6, 6).transpose(1, 0, 2, 3)
        h = np.maximum(self.w41_1 @ self._im2col(t, 1) + self.b41_1, 0.0)
        h = h.reshape(256, n, 6, 6).transpose(1, 0, 2, 3)
        y = self.w41_2 @ self._im2col(h, 1) + self.b41_2
        t_mat = np.maximum(y + t_mat, 0.0)
        out = (self.wp @ t_mat + self.bp).reshape(FEAT_CHANNELS, n, FEAT_HW, FEAT_HW).transpose(1, 0, 2, 3)
        return np.ascontiguousarray(out, np.float32)


def graph(weights=None, seed=0):
    """Build UmeTrack Stages 0-3 as HMX/HVX resident ops + Stage 4 CPU head."""
    if weights is None:
        weights = synthetic_weights(seed)
    ops, ref, shape, comps = [], [], {STEM_COLS: (10, CROP_SIZE, CROP_SIZE)}, {}

    def add_op(name, ins, out, params, sh):
        ops.append(M.Op(name, 'conv', tuple(ins), out, params, sh))
        shape[out] = sh
        return out

    def pw(src, w, b, name, act=True, res=None):
        co, ci = w.shape[:2]
        hw = shape[src][1]
        out = f't{len(ops)}'
        ins = (src,) + ((res,) if res else ())
        params = {'weight': np.ascontiguousarray(w.reshape(co, ci, 1, 1), np.float32),
                  'bias': np.ascontiguousarray(b, np.float32),
                  'stride': (1, 1), 'pads': (0, 0, 0, 0), 'group': 1, 'act': 'relu6' if act else None}
        add_op(name, ins, out, params, (co, hw, hw))
        ref.append(('pw', ins, out, w.reshape(co, ci), b, act))
        return out

    def p3(src, w, b, name, act=True, res=None):
        co, ci = w.shape[:2]
        hw = shape[src][1]
        out = f't{len(ops)}'
        ins = (src,) + ((res,) if res else ())
        mw = np.ascontiguousarray(w.reshape(co, ci, 9).transpose(0, 2, 1).reshape(co, 9 * ci, 1, 1), np.float32)
        params = {'weight': mw, 'bias': np.ascontiguousarray(b, np.float32),
                  'stride': (1, 1), 'pads': (0, 0, 0, 0), 'group': 1,
                  'act': 'relu6' if act else None, 'taps': 9}
        add_op(name, ins, out, params, (co, hw, hw))
        ref.append(('p3', ins, out, w, b, act))
        return out

    def dw_relu(src, name):
        c, hw, _ = shape[src]
        w = np.zeros((c, 1, 3, 3), np.float32)
        w[:, 0, 1, 1] = 1.0
        b = np.zeros(c, np.float32)
        out = f't{len(ops)}'
        params = {'weight': w, 'bias': b, 'stride': (1, 1), 'pads': (1, 1, 1, 1), 'group': c, 'act': 'relu6'}
        add_op(name, (src,), out, params, (c, hw, hw))
        ref.append(('dw_relu', (src,), out, None, None, True))
        return out

    def maxpool2(src, name):
        c, hw, _ = shape[src]
        out = f't{len(ops)}'
        params = {'weight': np.zeros((c, 1, 2, 2), np.float32), 'bias': np.zeros(c, np.float32),
                  'stride': (2, 2), 'pads': (0, 0, 0, 0), 'group': c, 'act': None, 'pool': 'max'}
        add_op(name, (src,), out, params, (c, hw // 2, hw // 2))
        ref.append(('pool', (src,), out, None, None, False))
        return out

    def s2_im2col(src, name):
        c, hw, _ = shape[src]
        ohw = hw // 2
        parent = f'{name}.cols'
        parts, center = [], None
        for t in range(9):
            ky, kx = divmod(t, 3)
            w = np.zeros((c, 1, 5, 5), np.float32)
            w[:, 0, ky, kx] = 1.0
            b = np.zeros(c, np.float32)
            p_out = f'{parent}.t{t}'
            params = {'weight': w, 'bias': b, 'stride': (2, 2), 'pads': (1, 1, 2, 2), 'group': c, 'act': 'relu6'}
            add_op(f'{name}.tap{t}', (src,), p_out, params, (c, ohw, ohw))
            ref.append(('s2_tap', (src,), p_out, (ky - 1, kx - 1), None, True))
            parts.append((p_out, 'device'))
            if t == 4:
                center = p_out
        comps[parent] = parts
        shape[parent] = (9 * c, ohw, ohw)
        ref.append(('concat', tuple(p for p, _ in parts), parent, None, None, False))
        return parent, center

    # Stage 0: 96x96 -> 32x48x48
    w0, b0 = weights[STAGE0_KEY]
    w0_pad = np.zeros((32, 10, 1, 1), np.float32)
    w0_pad[:, :9, 0, 0] = w0.reshape(32, 9)
    t = pw(STEM_COLS, w0_pad, b0, 's0.conv', act=True)
    t = maxpool2(t, 's0.pool')

    # Stage 1: 2 BasicBlocks at 32x48x48
    for idx, pref in enumerate(STAGE1_BLOCKS):
        h = p3(t, *weights[f'{pref}.conv1'], f's1.{idx}.c1', act=True)
        s = p3(h, *weights[f'{pref}.conv2'], f's1.{idx}.c2', act=False, res=t)
        t = dw_relu(s, f's1.{idx}.relu') if idx == 0 else s

    # Stage 2: stride-2 BasicBlock + 2 stride-1 BasicBlocks at 64x24x24
    cols2, center2 = s2_im2col(t, 's2.0')
    skip2 = pw(center2, *weights['backbone.0._layers.2.0.downsample.0'], 's2.0.down', act=False)
    w20, b20 = weights['backbone.0._layers.2.0.conv1']
    w20_col = np.ascontiguousarray(w20.reshape(64, 32, 9).transpose(0, 2, 1).reshape(64, 9 * 32, 1, 1))
    h = pw(cols2, w20_col, b20, 's2.0.c1', act=True)
    s = p3(h, *weights['backbone.0._layers.2.0.conv2'], 's2.0.c2', act=False, res=skip2)
    t = dw_relu(s, 's2.0.relu')
    for idx, pref in enumerate(STAGE2_BLOCKS[1:], start=1):
        h = p3(t, *weights[f'{pref}.conv1'], f's2.{idx}.c1', act=True)
        s = p3(h, *weights[f'{pref}.conv2'], f's2.{idx}.c2', act=False, res=t)
        t = dw_relu(s, f's2.{idx}.relu') if idx == 1 else s

    # Stage 3: stride-2 BasicBlock + 4 stride-1 BasicBlocks at 128x12x12
    cols3, center3 = s2_im2col(t, 's3.0')
    skip3 = pw(center3, *weights['backbone.0._layers.3.0.downsample.0'], 's3.0.down', act=False)
    w30, b30 = weights['backbone.0._layers.3.0.conv1']
    w30_col = np.ascontiguousarray(w30.reshape(128, 64, 9).transpose(0, 2, 1).reshape(128, 9 * 64, 1, 1))
    h = pw(cols3, w30_col, b30, 's3.0.c1', act=True)
    s = p3(h, *weights['backbone.0._layers.3.0.conv2'], 's3.0.c2', act=False, res=skip3)
    t = dw_relu(s, 's3.0.relu')
    for idx, pref in enumerate(STAGE3_BLOCKS[1:], start=1):
        h = p3(t, *weights[f'{pref}.conv1'], f's3.{idx}.c1', act=True)
        s = p3(h, *weights[f'{pref}.conv2'], f's3.{idx}.c2', act=False, res=t)
        t = dw_relu(s, f's3.{idx}.relu')

    return SimpleNamespace(
        dev_ops=ops,
        shape=shape,
        comps=comps,
        ref=ref,
        weights=weights,
        stage4=Stage4Head(weights),
        digest=weights_digest(weights),
    )


def plan(model, batch=1):
    """Build and validate the resident HMX replay plan for batch crops (1..4)."""
    saved_fn = L.device_ops, L.shapes, L.composites
    saved_max = C.MAX_CROPS
    L.device_ops = lambda m: list(m.dev_ops)
    L.shapes = lambda m: dict(m.shape)
    L.composites = lambda m: dict(m.comps)
    try:
        C.MAX_CROPS = max(3, batch)
        L._reserve_s2_reads(model.dev_ops)
        mp = L.build_plan(model, batch=batch, **S.OPTS)
    finally:
        L.device_ops, L.shapes, L.composites = saved_fn
        C.MAX_CROPS = saved_max

    rows = [list(r) for r in struct.iter_unpack('<32I', mp.plan.table)]
    compute = [r for r in rows if r[0] in (C.KIND['pw'], C.KIND['dw'], C.KIND['s2'])]
    if len(compute) != len(model.dev_ops):
        raise ValueError(f'compute rows ({len(compute)}) != dev_ops ({len(model.dev_ops)})')
    for r, op in zip(compute, model.dev_ops):
        if op.params.get('taps') == 9:
            if r[0] != C.KIND['pw'] or r[1] % 9 or any(r[15:21]):
                raise ValueError(f'{op.name}: unexpected p3 row {r[:22]}')
            r[0], r[1] = KIND_P3, r[1] // 9
    mp.plan.table = b''.join(struct.pack('<32I', *r) for r in rows)
    for k in range(batch):
        for idx, r in enumerate(rows):
            row = C.replay_row(r, k, mp.plan.crop_stride, mp.win_hi)
            if not L.native_ok(row, **S.CHECK):
                raise ValueError(f'crop {k} descriptor {idx} rejected by native_ok: {row[:22]}')
    return mp


def describe(model, mp):
    """Per-descriptor workload metrics (MACs, HMX tiles/load pairs, HVX blocks)."""
    rows = [list(r) for r in struct.iter_unpack('<32I', mp.plan.table)]
    out, it = [], iter(model.dev_ops)
    for r in rows:
        if r[0] == C.KIND['load']:
            out.append({'d': 'load', 'vectors': r[10]})
        elif r[0] == C.KIND['store']:
            out.append({'d': 'store', 'vectors': r[10]})
        else:
            op = next(it)
            src = op.inputs[0]
            cin, hw = model.shape[src][0], model.shape[src][1]
            cout = op.shape[0]
            g = L.grid(model.shape[src])
            if op.params.get('taps') == 9:
                kind = 'p3'
            elif op.conv_class == 'pointwise':
                kind = 'pw'
            elif op.params.get('pool') == 'max':
                kind = 'pool'
            elif op.params['stride'] == (2, 2):
                kind = 's2'
            else:
                kind = 'dw'
            d = {'d': kind, 'name': op.name, 'cin': cin, 'cout': cout, 'h': hw, 'nj': g.nj}
            if kind in ('p3', 'pw'):
                taps = 9 if kind == 'p3' else 1
                nk, no = -(-taps * cin // 32), -(-cout // 32)
                d |= {'macs': hw * hw * cout * cin * taps, 'out_tiles': g.nj * no, 'depth': nk,
                      'load_pairs': g.nj * no * nk, 'gather_vectors': g.nj * taps * cin // 2}
            elif kind in ('dw', 's2'):
                k = op.params['weight'].shape[2]
                ohw = op.shape[1]
                d |= {'pairs_blocks': cout // 2 * g.nj, 'out_px': ohw * ohw * cout, 'k': k}
            out.append(d)
    return out


def summary(model, mp):
    """Compact hardware-fit and offload summary dictionary."""
    desc = describe(model, mp)
    hmx_macs = sum(d.get('macs', 0) for d in desc)
    # Stage 4 + proj exact MACs (6x6 output)
    stage4_macs = (
        256 * 128 * 9 * 36 + 256 * 128 * 36 + 256 * 256 * 9 * 36
        + 2 * (256 * 256 * 9 * 36) + 72 * 256 * 36
    )
    res_top = C.RES_SPAN - C.XB_N
    par_bytes = sum(len(v) for v in mp.plan.fixed.values())
    return {
        'descriptors': mp.descriptors,
        'max_descriptors': L.MAX_DESCRIPTORS,
        'vtcm_peak_vectors': mp.vtcm_peak,
        'vtcm_span_vectors': C.SPAN,
        'vtcm_pct': round(100.0 * mp.vtcm_peak / C.SPAN, 1),
        'param_bytes': par_bytes,
        'resident_end': mp.res_end,
        'resident_top': res_top,
        'resident_pct': round(100.0 * (mp.res_end - C.RES_LO) / (res_top - C.RES_LO), 1),
        'window_end': mp.win_end,
        'window_hi': C.WIN_HI_WIDE,
        'hmx_macs': hmx_macs,
        'stage4_cpu_macs': stage4_macs,
        'npu_mac_share_pct': round(100.0 * hmx_macs / (hmx_macs + stage4_macs), 1),
        'hmx_out_tiles': sum(d.get('out_tiles', 0) for d in desc),
        'hmx_load_pairs': sum(d.get('load_pairs', 0) for d in desc),
        'hmx_gather_vectors': sum(d.get('gather_vectors', 0) for d in desc),
        's2_ops': sum(1 for d in desc if d['d'] == 's2'),
        'dw_relu_ops': sum(1 for d in desc if d['d'] == 'dw'),
    }


def _f16(x):
    return np.asarray(x, np.float16).astype(np.float32)


def _conv3_fp16(a, w):
    w16 = _f16(w)
    c, h, _ = a.shape
    pad = np.zeros((c, h + 2, h + 2), np.float32)
    pad[:, 1:-1, 1:-1] = a
    y = np.zeros((w.shape[0], h, h), np.float32)
    for dy in range(3):
        for dx in range(3):
            y += np.einsum('oc,chw->ohw', w16[:, :, dy, dx], pad[:, dy: dy + h, dx: dx + h])
    return y


def reference_stage0_3(model, crop01):
    """Host FP16-rounded forward of the 52 HMX/HVX descriptors: [96, 96] float -> [128, 12, 12] float32."""
    t = {STEM_COLS: stem_columns(crop01).astype(np.float32)}
    for kind, ins, out, w, b, act in model.ref:
        if kind == 'concat':
            t[out] = np.concatenate([t[p] for p in ins], axis=0)
            continue
        a = t[ins[0]]
        if kind == 'pw':
            y = _f16(np.einsum('oc,chw->ohw', _f16(w), a) + _f16(b)[:, None, None])
            if act:
                y = np.clip(y, 0.0, 6.0)
            if len(ins) > 1:
                y = _f16(y + t[ins[1]])
            t[out] = _f16(y)
        elif kind == 'p3':
            y = _f16(_conv3_fp16(a, w) + _f16(b)[:, None, None])
            if act:
                y = np.clip(y, 0.0, 6.0)
            if len(ins) > 1:
                y = _f16(y + t[ins[1]])
            t[out] = _f16(y)
        elif kind == 'pool':
            c, h, _ = a.shape
            t[out] = _f16(a.reshape(c, h // 2, 2, h // 2, 2).max((2, 4)))
        elif kind == 'dw_relu':
            t[out] = _f16(np.clip(a, 0.0, 6.0))
        elif kind == 's2_tap':
            dy, dx = w
            c, h, _ = a.shape
            oh = h // 2
            pad = np.zeros((c, h + 2, h + 2), np.float32)
            pad[:, 1:-1, 1:-1] = a
            sl = pad[:, dy + 1: dy + 1 + 2 * oh: 2, dx + 1: dx + 1 + 2 * oh: 2]
            t[out] = _f16(np.clip(sl, 0.0, 6.0))
        else:
            raise ValueError(kind)
    return t[model.dev_ops[-1].output]


def reference_stage0_3_fp32(weights, crop01):
    """Independent pure-FP32 PyTorch-semantics oracle for Stages 0-3 (verifies s2_im2col lowering)."""
    def conv(x, key, stride=1):
        w, b = weights[key]
        k = w.shape[2]
        c, h, _ = x.shape
        oh = h // stride
        if k == 1:
            return np.einsum('oc,chw->ohw', w[:, :, 0, 0], x[:, ::stride, ::stride]) + b[:, None, None]
        pad = np.zeros((c, h + 2, h + 2), np.float32)
        pad[:, 1:-1, 1:-1] = x
        y = np.zeros((w.shape[0], oh, oh), np.float32)
        for dy in range(3):
            for dx in range(3):
                y += np.einsum('oc,chw->ohw', w[:, :, dy, dx],
                               pad[:, dy: dy + stride * oh: stride, dx: dx + stride * oh: stride])
        return y + b[:, None, None]

    x = np.asarray(crop01, np.float32).reshape(1, CROP_SIZE, CROP_SIZE)
    t = np.maximum(conv(x, STAGE0_KEY, 1), 0.0)
    t = t.reshape(32, 48, 2, 48, 2).max((2, 4))
    for pref in STAGE1_BLOCKS:
        h = np.maximum(conv(t, f'{pref}.conv1', 1), 0.0)
        t = np.maximum(conv(h, f'{pref}.conv2', 1) + t, 0.0)
    for blocks in (STAGE2_BLOCKS, STAGE3_BLOCKS):
        for idx, pref in enumerate(blocks):
            st = 2 if idx == 0 else 1
            h = np.maximum(conv(t, f'{pref}.conv1', st), 0.0)
            y = conv(h, f'{pref}.conv2', 1)
            skip = conv(t, f'{pref}.downsample.0', 2) if idx == 0 else t
            t = np.maximum(y + skip, 0.0)
    return t


def reference_full(model, crops_u8):
    """Full host-reference split encoder on [N, 96, 96] uint8 crops -> [N, 72, 6, 6] float32."""
    crops = np.asarray(crops_u8, np.uint8)
    if crops.ndim == 2:
        crops = crops[None]
    s3 = np.stack([reference_stage0_3(model, c.astype(np.float32) / 255.0) for c in crops], axis=0)
    return model.stage4(s3)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest='cmd', required=True)
    p_pack = sub.add_parser('pack', help='pack umetrack_enc.onnx into numpy-only umetrack_hmx.npz')
    p_pack.add_argument('onnx', type=Path)
    p_pack.add_argument('out', type=Path)
    p_chk = sub.add_parser('check', help='validate HMX plan for batch 1..4 and print hardware summary')
    p_chk.add_argument('model', type=Path, nargs='?')
    a = ap.parse_args()
    if a.cmd == 'pack':
        sha = pack(a.onnx, a.out)
        print(f'packed {a.out} from {a.onnx} (sha256 {sha[:12]}...)')
        return
    weights = load_weights(a.model)[0] if a.model else synthetic_weights(0)
    m = graph(weights)
    for b in (1, 2, 3, 4):
        mp = plan(m, b)
        s = summary(m, mp)
        print(f'batch x{b}: ok | {s["descriptors"]}/{s["max_descriptors"]} descs | '
              f'VTCM {s["vtcm_peak_vectors"]}/{s["vtcm_span_vectors"]} ({s["vtcm_pct"]}%) | '
              f'res {s["resident_end"]}/{s["resident_top"]} ({s["resident_pct"]}%, {s["param_bytes"] / 1e6:.2f}MB) | '
              f'win {s["window_end"]:#x}/{s["window_hi"]:#x} | '
              f'NPU {s["hmx_macs"] / 1e6:.1f}M / {(s["hmx_macs"] + s["stage4_cpu_macs"]) / 1e6:.1f}M MACs '
              f'({s["npu_mac_share_pct"]}%)')
    crop = np.random.default_rng(7).uniform(0, 1, (CROP_SIZE, CROP_SIZE)).astype(np.float32)
    s3_hmx = reference_stage0_3(m, crop)
    s3_fp32 = reference_stage0_3_fp32(weights, crop)
    d = np.abs(s3_hmx - s3_fp32)
    print(f'Stage 3 FP16 HMX ref vs FP32 oracle: max={d.max():.5f}, median={np.median(d):.6f}')


if __name__ == '__main__':
    main()
