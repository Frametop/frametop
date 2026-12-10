#!/usr/bin/env python3
"""calibrate.py MODEL_DIR FLOAT.onnx CROPS.npy TUNING.json: adds MODEL_DIR's backbone to TUNING.json (tuning.json) for
extract.py: range_lo and range_hi, the last conv's outputs' range over real crops ([n, 96, 96] u8) with half as much
again on each side, and the changes to the layers' scales and zero points, searched one at a time, with the least
error against the float backbone on some of the crops. Run once for a backbone, off the headset: it needs torch and
onnxruntime. FLOAT.onnx: the backbone alone, its input /255.
"""
import copy
import json
import sys
from pathlib import Path

import numpy as np
import onnxruntime as ort
import torch
import torch.nn.functional as F

import extract
import plan

BATCH = 32


def floats(session, crops):
    name = session.get_inputs()[0].name
    return np.concatenate([session.run(None, {name: (crops[k:k + BATCH, None] / np.float32(255)).astype(np.float32)})[0]
                           for k in range(0, len(crops), BATCH)])


def conv(c, x, pad=True, rounded=True):
    if not hasattr(c, 'tensors'):
        c.tensors = [torch.tensor(np.ascontiguousarray(v), dtype=torch.float32) for v in (c.w, c.biases[0], c.k)]
    w, b, k = c.tensors
    y = F.conv2d(x, w, stride=c.stride, padding=1 if pad and w.shape[2] == 3 else 0)
    y = (y + b[:, None, None]) * k[:, None, None]
    return torch.floor(y).clamp(0, 255) if rounded else y


def ours(net, crops):
    """plan.Net.ref in torch, but for the last conv's rounding"""
    out = []
    for at in range(0, len(crops), BATCH):
        x = torch.tensor(crops[at:at + BATCH, None], dtype=torch.float32)
        x = F.max_pool2d(conv(net.stem, x), 2)
        for c1, ds, c2, (M, N, shift, off) in net.blocks:
            y = conv(c2, conv(c1, x))
            sh = conv(ds, x) if ds else x
            x = torch.floor((sh * M + y * N + off) / (1 << shift)).clamp(0, 255)
        y = conv(net.proj, x, pad=False, rounded=False).numpy()
        out.append((y - net.zero[:, None, None]) * net.gain[:, None, None])
    return np.concatenate(out)


def relative(got, want):
    e = np.sqrt(((got - want) ** 2).mean((1, 2, 3)) / (want ** 2).mean((1, 2, 3)))
    return 'median %.4f, 95%% %.4f' % tuple(np.percentile(e, [50, 95]))


def tune(meta, arrays, crops, want):
    weight = 1 / want.std((0, 2, 3))[:, None, None]

    def loss(m):
        try:
            net = plan.Net(m, arrays, (arrays['range_lo'], arrays['range_hi']))
        except ValueError:                     # scales no add can make
            return np.inf
        return float((((ours(net, crops) - want) * weight) ** 2).mean())
    best = loss(meta)
    for steps, zeros in (((.45, .7, .85), (-12, 12)), ((.85, .93, 1.07), (-3, 3))):
        trials = []
        for name, c in meta['convs'].items():
            trials += [('convs', name, 'scale', s) for s in steps] if name != 'proj' else []
            trials += [('convs', name, 'zero', z) for z in zeros] if c['zero'] else []
        trials += [('adds', i, None, s) for i in range(len(meta['adds'])) for s in steps]
        for part, key, what, by in trials:
            m = copy.deepcopy(meta)
            if what is None:
                m[part][key] *= by
            elif what == 'zero':
                m[part][key][what] = max(0, m[part][key][what] + by)
            else:
                m[part][key][what] *= by
            got = loss(m)
            if got < best * .9995:
                best, meta = got, m
                print(part, key, what or '', by, '%.6f' % best, flush=True)
    return meta


def changes(old, new, arrays):
    """what extract.tuned needs to make old into new"""
    pairs = [(k, c, new['convs'][k]) for k, c in old['convs'].items()]
    return {'scale': {k: round(n['scale'] / c['scale'], 6) for k, c, n in pairs if n['scale'] != c['scale']},
            'zero': {k: n['zero'] - c['zero'] for k, c, n in pairs if n['zero'] != c['zero']},
            'add': {str(i): round(n / c, 6) for i, (c, n) in enumerate(zip(old['adds'], new['adds'])) if n != c},
            **{k: [float(str(v)) for v in arrays[k]] for k in ('range_lo', 'range_hi')}}


if __name__ == '__main__':
    meta, arrays = extract.extract(Path(sys.argv[1]).expanduser())
    crops, out = np.load(sys.argv[3]), Path(sys.argv[4])
    want = floats(ort.InferenceSession(sys.argv[2]), crops)
    lo, hi = want.min((0, 2, 3)), want.max((0, 2, 3))
    arrays['range_lo'], arrays['range_hi'] = (lo + hi) / 2 - .75 * (hi - lo), (lo + hi) / 2 + .75 * (hi - lo)

    def report(m):
        net = plan.Net(m, arrays, (arrays['range_lo'], arrays['range_hi']))
        plan.descriptors(net)
        print('error against float:', relative(ours(net, crops[1::8]), want[1::8]), flush=True)
    report(meta)
    some = np.arange(0, len(crops), max(1, len(crops) // 60))
    best = tune(meta, arrays, crops[some], want[some])
    report(best)
    tuning = json.loads(out.read_text()) if out.exists() else {}
    tuning[meta['id']] = changes(meta, best, arrays)
    out.write_text(json.dumps(tuning, indent=1) + '\n')
