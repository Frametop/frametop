"""A trained flat H-net (train/hnet.py) as resident kernel descriptors. Opens no device.

The graph is the device half of hnet.HNet after BatchNorm folding and the RepVGG merge: per stage a 2x2 max pool
(kernel kind 5, nk 2), then dense 3x3 convs (kind 8); the heatmap, keypoint-feature and global heads are one 1x1
without a clip, whose output the request stores.

The plan comes from spikes/hmx/v30a_layout.build_plan, which only knows 1x1 and depthwise ops. The 3x3 convs go in as
1x1 ops over 9*cin inputs; `plan` then rewrites those rows to kind 8 and checks every row against the kernel's mirror.
"""
import struct
from types import SimpleNamespace

import numpy as np

import synth_plan as S
from synth_plan import C, L, M, X

KIND_P3 = 8

ARCHS = {
    # three stages and one 1x1 head (84 heatmap + 32 keypoint + 64 global channels), nothing upsampled
    'hx_f': dict(widths=(64, 128, 256), depths=(1, 1, 3), inp=224),
    'hx_f160': dict(widths=(64, 128, 256), depths=(1, 1, 3), inp=160),
    'hx_f192': dict(widths=(64, 128, 256), depths=(1, 1, 3), inp=192),
    'hx_f128': dict(widths=(64, 128, 256), depths=(1, 1, 3), inp=128),
    'hx_f224w': dict(widths=(64, 128, 224), depths=(1, 1, 3), inp=224),
    # a wider field at the same weights and MACs: five residual 3x3 at 192 channels instead of three at 256
    # (receptive field 256 px against 192; resident weights 4.4 MB against 4.8)
    'hx_fd': dict(widths=(64, 128, 192), depths=(1, 1, 5), inp=224),
    'hx_fd160': dict(widths=(64, 128, 192), depths=(1, 1, 5), inp=160),
    'hx_f0': dict(widths=(64, 128, 256), depths=(0, 1, 3), inp=224),
}


def graph(arch, weights):
    """The device ops of an arch. weights: {op name: (weight, bias)} of a trained network (train/fold.py)."""
    cfg = ARCHS[arch]
    h = cfg['inp'] // 4
    ops, ref, shape = [], [], {X: (16, h, h)}

    def add(kind, name, ins, cout, hw, w, b, act, **extra):
        out = f't{len(ops)}'
        params = {'weight': w, 'bias': b, 'stride': (1, 1), 'pads': (0, 0, 0, 0), 'group': 1,
                  'act': 'relu6' if act else None} | extra
        ops.append(M.Op(name, 'conv', tuple(ins), out, params, (cout, hw, hw)))
        shape[out] = (cout, hw, hw)
        return out

    def trained(name, want):
        w, b = (np.asarray(v, np.float32) for v in weights[name])
        if w.shape != want:
            raise ValueError(f'{name}: weight {w.shape}')
        return w, b

    def p3(src, cout, name):
        c, hw, _ = shape[src]
        w, b = trained(name, (cout, c, 3, 3))
        m = np.ascontiguousarray(w.reshape(cout, c, 9).transpose(0, 2, 1).reshape(cout, 9 * c, 1, 1))
        out = add('p3', name, [src], cout, hw, m, b, True, taps=9)
        ref.append(('p3', src, out, w, b))
        return out

    def pool(src, name):
        c, hw, _ = shape[src]
        out = f't{len(ops)}'
        params = {'weight': np.zeros((c, 1, 2, 2), np.float32), 'bias': np.zeros(c, np.float32), 'stride': (2, 2),
                  'pads': (0, 0, 0, 0), 'group': c, 'act': None, 'pool': 'max'}
        ops.append(M.Op(name, 'conv', (src,), out, params, (c, hw // 2, hw // 2)))
        shape[out] = (c, hw // 2, hw // 2)
        ref.append(('pool', src, out, None, None))
        return out

    t = X
    for i, (c, n) in enumerate(zip(cfg['widths'], cfg['depths'])):
        if i:
            t = pool(t, f's{i}.pool')
        t = p3(t, c, f's{i}.conv')
        for k in range(n):
            t = p3(t, c, f's{i}.res{k}')
    c, hw, _ = shape[t]
    w, b = trained('head', (180, c, 1, 1))
    ref.append(('pw', t, add('pw', 'head', [t], 180, hw, w, b, False), w, b))
    return SimpleNamespace(dev_ops=ops, shape=shape, ref=ref)


def plan(model, batch=1):
    mp = L.build_plan(model, batch=batch, **S.OPTS)
    rows = [list(r) for r in struct.iter_unpack('<32I', mp.plan.table)]
    compute = [r for r in rows if r[0] in (C.KIND['pw'], C.KIND['dw'], C.KIND['s2'])]
    if len(compute) != len(model.dev_ops):
        raise ValueError('compute rows do not match the ops')
    for r, op, (kind, *_) in zip(compute, model.dev_ops, model.ref):
        if kind == 'p3':
            if r[0] != C.KIND['pw'] or r[1] % 9 or any(r[15:21]):
                raise ValueError(f'{op.name}: unexpected 3x3 row {r[:22]}')
            r[0], r[1] = KIND_P3, r[1] // 9
    mp.plan.table = b''.join(struct.pack('<32I', *r) for r in rows)
    for k in range(batch):
        for r in rows:
            if not L.native_ok(C.replay_row(r, k, mp.plan.crop_stride, mp.win_hi), **S.CHECK):
                raise ValueError(f'descriptor rejected: {r[:24]}')
    return mp


def _conv3(a, w):
    c, h, _ = a.shape
    pad = np.zeros((c, h + 2, h + 2), np.float32)
    pad[:, 1:-1, 1:-1] = a
    y = np.zeros((w.shape[0], h, h), np.float32)
    for dy in range(3):
        for dx in range(3):
            y += np.einsum('oc,chw->ohw', w[:, :, dy, dx], pad[:, dy: dy + h, dx: dx + h])
    return y


def reference(model, x):
    """Host float32 forward, every tensor rounded to FP16 as the device stores it."""
    t = {X: S._f16(x)}
    for kind, src, out, w, b in model.ref:
        a = t[src]
        if kind == 'p3':
            y = np.clip(_conv3(a, w) + b[:, None, None], 0.0, 6.0)
        elif kind == 'pw':
            y = np.einsum('oc,chw->ohw', w[:, :, 0, 0], a) + b[:, None, None]
        else:
            c, h, _ = a.shape
            y = a.reshape(c, h // 2, 2, h // 2, 2).max((2, 4))
        t[out] = S._f16(y)
    return t[model.dev_ops[-1].output]
