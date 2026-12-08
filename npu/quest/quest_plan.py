"""The Quest hand model's image backbone (hands/quest/convert.py's quest_backbone.npz) as descriptors of the
quest kernel (npu/quest/build_link.py). Opens no device.

Meta's backbone is a small ResNet on a 96 x 96 view: a 3x3 stem and a 2x2 max pool, four stages of basic
blocks (3x3, ReLU, 3x3, add, ReLU; a stage's first block halves the map with a stride-2 3x3 and a stride-2
1x1 shortcut) and a last 3x3 without padding, 60 x 4 x 4 out. On the kernel:

  3x3, stride 1    kind 8 (HMX with a 9-tap gather), the ReLU as its clip (the quest kernel's clip is a
                   plain ReLU), an add as its residual input (bias, the add, then the clip: a block's
                   add and the ReLU after it are this one op)
  3x3, stride 2    the stride-1 kind 8 with its ReLU, then kind 5 (3x3 stride 2) with a one-hot weight on
                   the tap that reads (2y, 2x): exact, and the only stride-2 dense conv the kernel can run
  1x1, stride 2    kind 5 picks (2y, 2x) of its input (a ReLU output, so the kind's clip changes nothing),
                   then a 1x1 (kind 1); the block's add is its residual when the 3x3 beside it ran first
  ReLU of an add   kind 2 (3x3 depthwise, stride 1) with a one-hot centre weight and the clip, where
                   the add is not a 3x3's residual
  max pool         kind 5 with nk 2
  the last 3x3     kind 8 with padding 1 on the 6 x 6 map; the host keeps the 4 x 4 inside

Every 3x3 and 1x1 has int8 weights, one scale per output channel: 3.9M weights are 7.8 MB as FP16 and
VTCM's blob region holds 5.2 MB. Before each of those ops a kind-9 descriptor expands its int8 image into
the expansion buffer, which the op then reads (build_link.py). The scales are FP16 and the kernel
multiplies them in qf16 and rounds to FP16, so the weights the op sees are fp16(q * s), which the reference
uses (the device's expanded weights matched it bit for bit, op by op).

Built on npu-hands/spikes/hmx/v30a_layout.build_plan (adapted from framenpu _mercury_layout.py, MIT,
NatTheDyke) the way app/probe/hnet_plan.py is: 3x3s go in as 1x1s over 9 * cin inputs and `plan` rewrites rows.
"""
import json
import struct
import sys
from pathlib import Path
from types import SimpleNamespace

import numpy as np

PROBE = Path(__file__).resolve().parent.parent / 'app/probe'   # the vendored planner (synth_plan, v30a_layout)
if str(PROBE) not in sys.path:
    sys.path.insert(0, str(PROBE))
import synth_plan as S                      # noqa: E402
from synth_plan import C, L, M, X           # noqa: E402

KIND_P3, KIND_XK = 8, 9
MAX_CROPS = 4
XP_N = 4645                         # npu/quest/build_link.py: the expansion buffer, in vectors
RES_TOP = C.RES_SPAN - C.XB_N       # the kernel's RS_RES_TOP (packed biases: RS_CBIAS)
XP = RES_TOP - XP_N                 # RS_XP: the buffer's first vector
FORMAT = 'frametop-quest-backbone-1'


def load(path):
    """-> (meta, weights) of a quest_backbone.npz"""
    with np.load(path, allow_pickle=False) as z:
        meta = json.loads(bytes(z['meta']).decode())
        weights = {k: np.asarray(z[k], np.float32) for k in z.files if k != 'meta'}
    if meta.get('format') != FORMAT:
        raise ValueError(f'{path}: not a {FORMAT} file')
    return meta, weights


def quantize(w):
    """Per-output-row int8 of a (cout, K) matrix -> (q int8, scale fp16, fp16(q * scale) as float32)."""
    w = np.asarray(w, np.float32)
    top = np.abs(w).max(1)
    s = np.asarray(top / 127.0, np.float16)
    s = np.where((s == 0) & (top > 0), np.float16(np.finfo(np.float16).smallest_subnormal), s)
    sf = s.astype(np.float32)
    q = np.clip(np.rint(np.divide(w, sf[:, None], out=np.zeros_like(w), where=sf[:, None] > 0)), -127, 127)
    eff = (q * sf[:, None]).astype(np.float16).astype(np.float32)
    return q.astype(np.int8), s, eff


def graph(meta, weights):
    """The device ops of a backbone, the host reference's steps, and each quantized op's int8 matrix."""
    ops, ref, quant, comps, res_off = [], [], {}, {}, {}
    shape = {X: (2, meta['crop'], meta['crop'])}
    nonneg = {X}

    def add(name, src, out_c, hw, w, b, act, extra=None, res=None, group=1, stride=1, pads=(0, 0, 0, 0)):
        out = f't{len(ops)}'
        params = {'weight': w, 'bias': np.asarray(b, np.float32), 'stride': (stride, stride), 'pads': pads,
                  'group': group, 'act': 'relu6' if act else None} | (extra or {})
        ops.append(M.Op(name, 'conv', (src,) + ((res,) if res else ()), out, params, (out_c, hw, hw)))
        shape[out] = (out_c, hw, hw)
        if act:
            nonneg.add(out)
        return out

    def dense(name, src, w, b, act, res=None):
        """3x3 (padding 1) or 1x1 at stride 1, int8 weights"""
        c, hw, _ = shape[src]
        cout, cin, k, _ = w.shape
        if cin < c:  # the stem: one channel, run as a pair
            w = np.concatenate([w, np.zeros((cout, c - cin, k, k), np.float32)], 1)
        m = w.reshape(cout, c, k * k).transpose(0, 2, 1).reshape(cout, k * k * c)  # tap-major K
        q, s, eff = quantize(m)
        extra = {'taps': 9} if k == 3 else {}
        nk = -(-k * k * c // 32)
        per = max(1, (XP_N - 64) // (16 * nk)) * 32   # output channels whose expanded image fits the buffer
        if cout <= per:
            out = add(name, src, cout, hw, eff.reshape(cout, k * k * c, 1, 1), b, act, extra, res)
            quant[name] = (q, s)
        else:  # parts of `per` output channels, one composite tensor (each part its own expansion)
            parts = []
            for j, a in enumerate(range(0, cout, per)):
                z = slice(a, min(cout, a + per))
                part = add(f'{name}.p{j}', src, z.stop - a, hw, eff[z].reshape(z.stop - a, k * k * c, 1, 1), b[z],
                           act, extra, res)
                quant[f'{name}.p{j}'] = (q[z], s[z])
                res_off[f'{name}.p{j}'] = a // 2
                parts.append(part)
            out = f'{parts[0]}.whole'
            shape[out] = (cout, hw, hw)
            comps[out] = [(p, 'device') for p in parts]
            if act:
                nonneg.add(out)
        w_eff = eff.reshape(cout, k * k, c).transpose(0, 2, 1).reshape(cout, c, k, k)
        ref.append(('p3' if k == 3 else 'pw', (src,) + ((res,) if res else ()), out, w_eff, b, act))
        return out

    def onehot(name, src, tap, stride):
        """kind 2 (stride 1, the centre tap: a ReLU) or kind 5 (stride 2, tap 0: (2y, 2x))"""
        c, hw, _ = shape[src]
        w = np.zeros((c, 1, 3, 3), np.float32)
        w[:, 0, tap // 3, tap % 3] = 1.0
        pads = (1, 1, 1, 1) if stride == 1 else (0, 0, 1, 1)
        out = add(name, src, c, hw // stride, w, np.zeros(c, np.float32), True, group=c, stride=stride, pads=pads)
        ref.append(('relu' if stride == 1 else 'pick', (src,), out, None, None, True))
        return out

    def pool(name, src):
        c, hw, _ = shape[src]
        out = add(name, src, c, hw // 2, np.zeros((c, 1, 2, 2), np.float32), np.zeros(c, np.float32), False,
                  {'pool': 'max'}, group=c, stride=2)
        ref.append(('pool', (src,), out, None, None, False))
        if src in nonneg:
            nonneg.add(out)
        return out

    mops = meta['ops']
    users = {}
    for o in mops:
        for i in o['inputs']:
            users.setdefault(i, []).append(o)
    alias, done = {meta['input']: X}, set()
    final = None
    for n, o in enumerate(mops):
        if o['output'] in done:
            continue
        kind = o['op']
        if kind == 'Conv':
            src, name = alias[o['inputs'][0]], o['output']
            w, b = weights[f'{name}.w'], weights[f'{name}.b']
            us = users.get(o['output'], [])
            relu = len(us) == 1 and us[0]['op'] == 'Relu'
            fadd = after = None
            if len(us) == 1 and us[0]['op'] == 'Add':
                other = [i for i in us[0]['inputs'] if i != o['output']][0]
                fadd = alias.get(other)
                after = users.get(us[0]['output'], [])
                # ReLU(conv + residual) in one op: the quest kernel clips after the add (build_link.py)
                relu = fadd is not None and len(after) == 1 and after[0]['op'] == 'Relu'
            k, s, p = o['k'], o['stride'], o['pad']
            last = n == len(mops) - 1
            if last:
                if not (k in (1, 3) and s == 1 and p == 0 and not us):
                    raise ValueError(f'{name}: the last op is not an unpadded 3x3 or 1x1')
                out = dense(name, src, w, b, False)
                final = out
            elif k == 3 and s == 1 and p == 1:
                out = dense(name, src, w, b, relu, fadd)
            elif k == 3 and s == 2 and p == 1 and relu:
                out = onehot(f'{name}.pick', dense(f'{name}.full', src, w, b, True), 0, 2)
            elif k == 1 and s == 2 and p == 0:
                if src not in nonneg:
                    raise ValueError(f'{name}: a stride-2 1x1 of a tensor that may be negative')
                out = dense(name, onehot(f'{name}.pick', src, 0, 2), w, b, relu, fadd)
            elif k == 1 and s == 1 and p == 0:
                out = dense(name, src, w, b, relu, fadd)
            else:
                raise ValueError(f'{name}: unsupported conv k{k} s{s} p{p}')
            if fadd and relu:
                alias[after[0]['output']] = out
                done |= {us[0]['output'], after[0]['output']}
            elif relu or fadd:
                alias[us[0]['output']] = out
                done.add(us[0]['output'])
            else:
                alias[o['output']] = out
        elif kind == 'Relu':
            alias[o['output']] = onehot(f"{o['output']}.relu", alias[o['inputs'][0]], 4, 1)
        elif kind == 'MaxPool':
            alias[o['output']] = pool(o['output'], alias[o['inputs'][0]])
        else:
            raise ValueError(f"{o['output']}: an add neither 3x3 nor 1x1 beside it can take")
    want = tuple(meta['features'])
    stored = shape[final] if final is not None else None
    if stored is None or stored[0] != want[0] or stored[1:] not in (want[1:], (want[1] + 2, want[2] + 2)):
        raise ValueError('the backbone does not end in its features')
    return SimpleNamespace(dev_ops=ops, shape=shape, ref=ref, quant=quant, final=final, meta=meta,
                           comps=comps, res_off=res_off)


def _src_image(q, s, fp16_image):
    """The int8 source image of a quantized op: its tiles as int8 (pw_image's tile order and packing),
    one scale vector per output pair of each output tile, then the FP16 image's tail (biases, masks)."""
    cout, k = q.shape
    nk, no = -(-k // 32), -(-cout // 32)
    m = np.zeros((no * 32, nk * 32), np.int8)
    m[:cout, :k] = q
    tiles = b''.join(m[32 * o: 32 * o + 32, 32 * t: 32 * t + 32].reshape(16, 2, 32).transpose(0, 2, 1).tobytes()
                     for o in range(no) for t in range(nk))
    sp = np.zeros(no * 32, np.float16)
    sp[:cout] = s
    scales = np.tile(sp.reshape(no * 16, 1, 2), (1, 32, 1)).astype('<f2').tobytes()
    tail = fp16_image[no * nk * 2048:]
    return tiles + scales + tail, (no, nk, len(tail) // 128)


def plan(model, batch=1, stop_after=None):
    """The resident replay plan, every descriptor checked against the kernel's mirror (kind 9 against
    xk_ok). Each quantized op's resident image is its int8 source image; its row reads the buffer."""
    saved = L.device_ops, L.shapes, L.composites, L.pw_image, C.MAX_CROPS
    real_pw = L.pw_image
    shapes_of = {}

    def pw_image(op, gin, group=1, cbias=False):
        image, scratch = real_pw(op, gin, group, cbias)
        if op.name in model.quant:
            q, s = model.quant[op.name]
            src, dims = _src_image(q, s, image)
            shapes_of[op.name] = (dims, len(image) // 128)
            return src + bytes(-len(src) % 2048), scratch
        return image, scratch

    L.device_ops, L.shapes, L.composites = (lambda m: list(m.dev_ops)), (lambda m: dict(m.shape)), (lambda m: m.comps)
    L.pw_image = pw_image
    C.MAX_CROPS = MAX_CROPS                  # the quest kernel's RS_MAX_CROPS (npu/quest/build_link.py)
    try:
        mp = L.build_plan(model, batch=batch, stop_after=stop_after, **S.OPTS)
    finally:
        L.device_ops, L.shapes, L.composites, L.pw_image, C.MAX_CROPS = saved
    if mp.res_end > XP:
        raise ValueError(f'resident images end at {mp.res_end}, past the expansion buffer at {XP}')
    rows = [list(r) for r in struct.iter_unpack('<32I', mp.plan.table)]
    compute = [r for r in rows if r[0] in (C.KIND['pw'], C.KIND['dw'], C.KIND['s2'])]
    names = [op.name for op in model.dev_ops]
    ops = model.dev_ops[:names.index(stop_after) + 1] if stop_after else model.dev_ops
    if len(compute) != len(ops):
        raise ValueError('compute rows do not match the ops')
    expand = {}
    for r, op in zip(compute, ops):
        if op.params.get('taps') == 9:
            if r[0] != C.KIND['pw'] or r[1] % 9 or any(r[16:21]):
                raise ValueError(f'{op.name}: unexpected 3x3 row {r[:22]}')
            r[0], r[1] = KIND_P3, r[1] // 9
        if op.name in model.quant:
            (no, nk, tail), full = shapes_of[op.name]
            xk = [KIND_XK, no, nk, tail, 0, 0, 0, 0, 0, r[9], r[10], 0, 0, 0, r[14]] + [0] * 17
            xk[21] = 16
            if r[10] != no * nk * 8 + no * 16 + tail + (-(no * nk * 8 + no * 16 + tail) % 16):
                raise ValueError(f'{op.name}: source image of {r[10]} vectors')
            xk[10] = no * nk * 8 + no * 16 + tail
            expand[id(r)] = xk
            r[9], r[10], r[14] = mp.plan.table_at, full, XP
        if op.name in model.res_off and r[13]:  # a part's residual is its channels of the whole residual
            r[13] += model.res_off[op.name] * L.grid(model.shape[op.inputs[1]]).nbin
    out = []
    for r in rows:
        if id(r) in expand:
            out.append(expand[id(r)])
        out.append(r)
    if len(out) > L.MAX_DESCRIPTORS:
        raise ValueError(f'{len(out)} descriptors, past {L.MAX_DESCRIPTORS}')
    mp.plan.table = b''.join(struct.pack('<32I', *r) for r in out)
    mp.descriptors = len(out)
    mp.plan.jobs[0].end = len(out)
    for k in range(batch):
        for r in out:
            row = C.replay_row(r, k, mp.plan.crop_stride, mp.win_hi)
            if not (xk_ok(row, mp.win_hi) if r[0] == KIND_XK else L.native_ok(row, **S.CHECK)):
                raise ValueError(f'descriptor rejected: {r[:22]}')
    return mp


def xk_ok(row, win_hi):
    """Mirror of xk_bad in npu/quest/build_link.py (True = accepted)."""
    w = [int(x) for x in row]
    kind, no, nk, tail, dpar, npar, vpar, rscr = w[0], w[1], w[2], w[3], w[9], w[10], w[14], w[21]
    big = rscr
    for i, x in enumerate(w[:21]):
        if i not in (9, 14):
            big |= x
    n8 = no * nk * 8
    bad = (big > 0x3FFF or rscr == 0 or no == 0 or nk == 0 or npar != n8 + 16 * no + tail or vpar < C.RES_LO
           or vpar + npar > XP or 2 * n8 + tail > XP_N or dpar & 127 or dpar < C.WIN_LO
           or dpar > win_hi or npar > (win_hi - dpar) // 128)
    return kind == KIND_XK and not bad


def _f16(x):
    return np.asarray(x, np.float16).astype(np.float32)


def _conv3(a, w):
    c, h, _ = a.shape
    pad = np.zeros((c, h + 2, h + 2), np.float32)
    pad[:, 1:-1, 1:-1] = a
    y = np.zeros((w.shape[0], h, h), np.float32)
    for dy in range(3):
        for dx in range(3):
            y += np.einsum('oc,chw->ohw', w[:, :, dy, dx], pad[:, dy: dy + h, dx: dx + h])
    return y


def stage_input(crop01):
    """A 96 x 96 crop in [0, 1] -> the device input (2, 96, 96): the crop and a zero channel."""
    x = np.zeros((2, *crop01.shape), np.float32)
    x[0] = crop01
    return x


def reference(model, x, keep=False):
    """Host forward as the device runs it: the quantized weights, FP16 biases, every tensor rounded to
    FP16. -> the stored (60, 6, 6) map (keep: every tensor by name). Close to the device, not bit-exact (accumulation differs)."""
    t = {X: _f16(x)}
    for kind, ins, out, w, b, act in model.ref:
        a = t[ins[0]]
        if kind == 'p3':
            y = _conv3(a, w) + _f16(b)[:, None, None]
        elif kind == 'pw':
            y = np.einsum('oc,chw->ohw', w[:, :, 0, 0], a) + _f16(b)[:, None, None]
        elif kind == 'pool':
            c, h, _ = a.shape
            y = a.reshape(c, h // 2, 2, h // 2, 2).max((2, 4))
        elif kind == 'pick':
            y = a[:, ::2, ::2]
        else:
            y = a
        if len(ins) > 1:
            y = _f16(y) + t[ins[1]]
        if act:
            y = np.maximum(y, 0.0)
        t[out] = _f16(y)
    return t if keep else t[model.final]


def features(stored, want=None):
    """The stored map -> the backbone's features: an unpadded 3x3's output is the padded one's inside;
    a 1x1 projection's output is already the feature map."""
    if want is None:
        return stored[:, 1:-1, 1:-1]
    _, fh, fw = want
    if stored.shape[1:] == (fh + 2, fw + 2):
        return stored[:, 1:-1, 1:-1]
    if stored.shape[1:] == (fh, fw):
        return stored
    raise ValueError(f'stored map {stored.shape} does not match features {want}')


if __name__ == '__main__':
    import sys
    meta, weights = load(sys.argv[1])
    m = graph(meta, weights)
    for batch in (1, 4):
        mp = plan(m, batch)
        res = sum(len(v) for v in mp.plan.fixed.values())
        print(f'x{batch}: ok, {mp.descriptors} descriptors, {len(m.dev_ops)} ops ({len(m.quant)} int8), '
              f'VTCM peak {mp.vtcm_peak}/{C.SPAN}, staged images {res / 1e6:.2f} MB, resident end {mp.res_end}/{XP}, '
              f'window end {mp.win_end:#x}/{mp.win_hi:#x}')
