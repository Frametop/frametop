#!/usr/bin/env python3
"""extract.py MODEL_DIR OUT.npz [TUNING.json]: the backbone of Meta's int8 model (MODEL_DIR/fwdpe_2view_int8.onnx),
its weights, biases and scales, with the last conv's float weights, for plan.py. npu/quest/tree.sh runs it on the
headset, with the tree's own Python, so it needs only numpy. OUT holds Meta's weights: it stays on this machine, like
MODEL_DIR.

TUNING.json (tuning.json) is what calibrate.py found for a backbone, by its id: the last conv's output ranges, and
what some of Meta's scales and zero points are to be changed by. A backbone that isn't in it has no ranges to store
its features in, so it is refused.
"""
import json
import os
import sys
import zipfile
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
sys.path[:0] = [str(HERE), str(HERE.parents[2] / 'hands/quest')]
import onnxpb                            # noqa: E402
import plan                              # noqa: E402


def backbone(folder):
    """-> the backbone's id, and its last conv's weights and biases (quest_backbone.npz, hands/quest/convert.py's)"""
    with np.load(folder / 'quest_backbone.npz', allow_pickle=False) as z:
        meta = json.loads(bytes(z['meta']).decode())
        last = [k for k in z.files if k.endswith('.w')][-1][:-2]
        return meta['id'], z[last + '.w'], z[last + '.b']


def extract(folder):
    """-> plan.load's (meta, arrays), with Meta's scales as they are and no output ranges"""
    model = onnxpb.Model.load(folder / 'fwdpe_2view_int8.onnx')
    init, made, users = model.consts, model.producer(), {}
    for n in model.nodes:
        for i in n.inputs:
            users.setdefault(i, []).append(n)

    def after(x):
        """-> (scale, zero point) of the quantize a tensor goes through, a ReLU between or not"""
        n = users[x][0]
        if n.op in ('Relu', 'MaxPool'):
            n = users[n.outputs[0]][0]
        if n.op != 'QuantizeLinear':
            raise ValueError('%s: expected a quantize, found %s' % (x, n.op))
        return float(init[n.inputs[1]]), int(init[n.inputs[2]])

    arrays, convs, adds = {}, {}, []
    for n in model.nodes:
        if n.op == 'Conv':
            dq = made.get(n.inputs[1])
            if dq is None:            # the last one: float
                arrays['proj_w'], arrays['proj_b'] = init[n.inputs[1]], init[n.inputs[2]]
                break
            name = dq.inputs[0].removesuffix('_wq')
            bq = made[n.inputs[2]]
            arrays[name + '_w'], arrays[name + '_s'] = init[dq.inputs[0]], init[dq.inputs[1]]
            arrays[name + '_b'] = (init[bq.inputs[0]].astype(np.float64) * init[bq.inputs[1]]).astype(np.float32)
            s, z = after(n.outputs[0])
            convs[name] = {'stride': n.attrs['strides'][0], 'scale': s, 'zero': z}
        elif n.op == 'Add':
            adds.append(after(n.outputs[0])[0])
    blocks = [k[:-2] for k in convs if k.endswith('c1')]
    if 'proj_w' not in arrays or not blocks or len(adds) != len(blocks):
        raise ValueError('not the backbone this reads: %d adds, %d blocks' % (len(adds), len(blocks)))
    ident, w, b = backbone(folder)
    if not (np.array_equal(w, arrays['proj_w']) and np.array_equal(b, arrays['proj_b'])):
        raise ValueError('quest_backbone.npz and fwdpe_2view_int8.onnx are not of one model')
    return {'format': plan.FORMAT, 'id': ident, 'convs': convs, 'blocks': blocks, 'adds': adds}, arrays


def tuned(meta, arrays, tuning):
    """changes them by tuning ({backbone id: calibrate.py's changes})"""
    t = tuning.get(meta['id'])
    if t is None:
        raise ValueError('a backbone nobody has tuned (%s)' % meta['id'][:16])
    for name, by in t['scale'].items():
        meta['convs'][name]['scale'] *= by
    for name, by in t['zero'].items():
        meta['convs'][name]['zero'] += by
    for i, by in t['add'].items():
        meta['adds'][int(i)] *= by
    arrays['range_lo'], arrays['range_hi'] = (np.array(t[k], np.float32) for k in ('range_lo', 'range_hi'))


def main(folder, out, tuning=HERE / 'tuning.json'):
    meta, arrays = extract(Path(folder).expanduser())
    tuned(meta, arrays, json.loads(Path(tuning).read_text()))
    plan.descriptors(plan.Net(meta, arrays, (arrays['range_lo'], arrays['range_hi'])))     # raises if it won't serve
    with os.fdopen(os.open(out, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600), 'wb') as f:
        np.savez(f, meta=np.frombuffer(json.dumps(meta).encode(), np.uint8), **arrays)


if __name__ == '__main__':
    if len(sys.argv) not in (3, 4):
        raise SystemExit('usage: extract.py MODEL_DIR OUT.npz [TUNING.json]')
    try:
        main(*sys.argv[1:])
    except (OSError, ValueError, KeyError, IndexError, TypeError, zipfile.BadZipFile) as e:
        raise SystemExit('extract.py: %s: %s' % (type(e).__name__, e))
