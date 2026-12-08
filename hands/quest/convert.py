#!/usr/bin/env python3
"""convert.py DIR: split a Quest 3 hand model (Meta's fwdpe ONNX files, which the user pulls from their
own headset's firmware) into what Frametop's NPU path runs. Nothing of Meta's ships with Frametop.

DIR holds fwdpe_1view.onnx, fwdpe_2view.onnx and fwdpe_scale.onnx. All three share one image backbone,
a ResNet-style stack of 3x3 convolutions that turns each 96 x 96 view into 60 x 4 x 4 features
(/d/qe/Conv_28_output_0); everything after it is a small head that mixes the views with the camera
transforms and the tracking memory. This writes, into DIR:

  quest_backbone.npz        the backbone as plain ops and float32 weights (ft-npud runs it on the DSP)
  quest_backbone.id         its id (sha256 of its ops and weights, hex), which ft-npud's heads file names, so
                            ft-hands knows the features it reads come from the backbone its heads were cut from
  fwdpe_<name>_head.onnx    each model with the backbone cut off: the features are an input
                            (ft-hands runs it with ONNX Runtime on the CPU)

The backbone must be the same in all three files (they are, in the firmware this was written for);
the graph is checked op by op, and anything unexpected stops the conversion with what differed.

  scripts/in-box /opt/frametop/venv/bin/python hands/quest/convert.py ~/.local/share/frametop-research/quest3

Standard library and numpy only (the release image's Python), files written 0600.
"""
import hashlib
import io
import json
import os
import struct
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.realpath(__file__)))
import onnxpb  # noqa: E402

MODELS = ('1view', '2view', 'scale')
FEATURES = '/d/qe/Conv_28_output_0'
FEATURE_SHAPE = (60, 4, 4)
UMETRACK_FEATURES = '/umetrack/features'
UMETRACK_FEATURE_SHAPE = (72, 6, 6)
BACKBONES = {
    FEATURES: FEATURE_SHAPE,
    UMETRACK_FEATURES: UMETRACK_FEATURE_SHAPE,
}
CROP = 96
BACKBONE_OPS = ('Conv', 'Relu', 'MaxPool', 'Add')
INPUT = 'crop'
FORMAT = 'frametop-quest-backbone-1'


def detect_backbone(model):
    """Which supported backbone output tensor MODEL produces: (feature_name, feature_shape)."""
    for n in model.nodes:
        for o in n.outputs:
            if o in BACKBONES:
                return o, BACKBONES[o]
    return FEATURES, FEATURE_SHAPE


def backbone(model, features=FEATURES):
    """The ops from the reshaped `images` input to FEATURES: [{op, inputs, output, ...}] and weights."""
    reshape = [n for n in model.nodes if n.op == 'Reshape' and n.inputs[0] == 'images']
    if len(reshape) != 1:
        raise ValueError('expected one Reshape of images (the views stacked for the backbone)')
    start = reshape[0].outputs[0]
    names = {start: INPUT}
    ops, weights = [], {}
    for n in model.nodes:
        data = [i for i in n.inputs if i and i not in model.consts]
        if not data or not all(i in names for i in data):
            continue
        if n.op not in BACKBONE_OPS:
            continue
        op = {'op': n.op, 'inputs': [names[i] for i in data], 'output': f't{len(ops)}'}
        if n.op == 'Conv':
            w = model.consts.get(n.inputs[1])
            b = model.consts.get(n.inputs[2]) if len(n.inputs) > 2 else None
            if w is None or b is None or w.ndim != 4:
                raise ValueError(f'{n.name}: conv weights are not constants')
            k = list(n.attrs.get('kernel_shape', w.shape[2:]))
            if (n.attrs.get('group', 1) != 1 or list(n.attrs.get('dilations', [1, 1])) != [1, 1]
                    or k[0] != k[1] or k[0] not in (1, 3)):
                raise ValueError(f'{n.name}: unsupported conv {n.attrs}')
            pads = list(n.attrs.get('pads', [0, 0, 0, 0]))
            strides = list(n.attrs.get('strides', [1, 1]))
            if len(set(pads)) != 1 or strides[0] != strides[1] or strides[0] not in (1, 2):
                raise ValueError(f'{n.name}: unsupported padding or stride {pads} {strides}')
            op |= {'k': k[0], 'pad': pads[0], 'stride': strides[0], 'cin': int(w.shape[1]), 'cout': int(w.shape[0])}
            weights[f"{op['output']}.w"] = np.asarray(w, np.float32)
            weights[f"{op['output']}.b"] = np.asarray(b, np.float32)
        elif n.op == 'MaxPool':
            if (list(n.attrs.get('kernel_shape', [])) != [2, 2] or list(n.attrs.get('strides', [])) != [2, 2]
                    or any(n.attrs.get('pads', [0]))):
                raise ValueError(f'{n.name}: unsupported max pool {n.attrs}')
        elif n.op == 'Add' and len(data) != 2:
            raise ValueError(f'{n.name}: an add of a constant')
        ops.append(op)
        names[n.outputs[0]] = op['output']
        if n.outputs[0] == features:
            break
    if features not in names:
        raise ValueError(f'{features} is not reached from images through {", ".join(BACKBONE_OPS)}')
    if ops[0]['op'] != 'Conv' or ops[0]['cin'] != 1:
        raise ValueError('the backbone does not start with a one-channel conv')
    return ops, weights


def check_shape(ops, expected=FEATURE_SHAPE):
    """Each tensor's (C, H, W); the last must be EXPECTED."""
    shape = {INPUT: (1, CROP, CROP)}
    for op in ops:
        a = shape[op['inputs'][0]]
        if op['op'] == 'Conv':
            if a[0] != op['cin']:
                raise ValueError(f"{op['output']}: {a[0]} channels into a conv of {op['cin']}")
            h = (a[1] + 2 * op['pad'] - op['k']) // op['stride'] + 1
            shape[op['output']] = (op['cout'], h, h)
        elif op['op'] == 'MaxPool':
            shape[op['output']] = (a[0], a[1] // 2, a[2] // 2)
        elif op['op'] == 'Add':
            if shape[op['inputs'][1]] != a:
                raise ValueError(f"{op['output']}: adds {a} and {shape[op['inputs'][1]]}")
            shape[op['output']] = a
        else:
            shape[op['output']] = a
    if shape[ops[-1]['output']] != expected:
        raise ValueError(f'features are {shape[ops[-1]["output"]]}, expected {expected}')
    return shape


def shape_source(model):
    """The heads still read `images` for its size alone (Shape, then Gather of its views or batch dimension),
    which they get from xf_view instead ([hands, views, 4, 4] to the images' [hands, views, 96, 96]), so
    ft-hands needn't pass images it doesn't have: {'images': 'xf_view'}, checked."""
    readers = [n for n in model.nodes if 'images' in n.inputs and n.op != 'Reshape']
    for n in readers:
        if n.op != 'Shape' or n.attrs or 'xf_view' not in model.inputs:
            raise ValueError(f'{n.name or n.op} reads images other than for its views and batch sizes')
        for k in (k for k in model.nodes if n.outputs[0] in k.inputs):
            index = model.consts.get(k.inputs[1]) if k.op == 'Gather' and len(k.inputs) > 1 else None
            if index is None or index.ndim != 0 or int(index) not in (0, 1) or k.attrs.get('axis', 0) != 0:
                raise ValueError(f'{k.name or k.op} reads more of the images\' shape than its views and batch sizes')
    return {'images': 'xf_view'} if readers else {}


def fingerprint(ops, weights):
    h = hashlib.sha256(json.dumps(ops, sort_keys=True).encode())
    for k in sorted(weights):
        h.update(k.encode())
        h.update(np.ascontiguousarray(weights[k], '<f4').tobytes())
    return h.hexdigest()


def write(path, data):
    tmp = f'{path}.part'
    fd = os.open(tmp, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    with os.fdopen(fd, 'wb') as f:
        f.write(data)
    os.replace(tmp, path)


def convert(folder):
    found, prints, targets = {}, {}, {}
    for name in MODELS:
        path = os.path.join(folder, f'fwdpe_{name}.onnx')
        model = onnxpb.Model.load(path)
        feat_name, feat_shape = detect_backbone(model)
        ops, weights = backbone(model, feat_name)
        check_shape(ops, feat_shape)
        found[name] = (model, ops, weights)
        prints[name] = fingerprint(ops, weights)
        targets[name] = (feat_name, feat_shape)
    if len(set(prints.values())) != 1 or len(set(targets.values())) != 1:
        raise ValueError('the three models do not share one backbone: ' +
                         ', '.join(f'{k} {v[:12]}' for k, v in prints.items()))
    _, ops, weights = found['2view']
    feat_name, feat_shape = targets['2view']
    meta = {'format': FORMAT, 'id': prints['2view'], 'input': INPUT, 'crop': CROP, 'features': list(feat_shape),
            'ops': ops}
    arrays = dict(weights)
    arrays['meta'] = np.frombuffer(json.dumps(meta).encode(), np.uint8)
    buf = io.BytesIO()
    np.savez(buf, **arrays)
    write(os.path.join(folder, 'quest_backbone.npz'), buf.getvalue())
    write(os.path.join(folder, 'quest_backbone.id'), (meta['id'] + '\n').encode())
    for name, (model, _, _) in found.items():
        head = model.cut(feat_name, ['hands_views', *feat_shape], shape_source(model))
        write(os.path.join(folder, f'fwdpe_{name}_head.onnx'), head)
    convs = [o for o in ops if o['op'] == 'Conv']
    params = sum(weights[f"{o['output']}.w"].size + o['cout'] for o in convs)
    print(f'quest_backbone.npz: {len(ops)} ops ({len(convs)} convs, {params / 1e6:.2f}M parameters), '
          f'id {meta["id"][:16]}; heads: ' + ', '.join(f'fwdpe_{n}_head.onnx' for n in MODELS))
    return meta


def main(argv):
    if len(argv) != 2:
        print(__doc__.strip().splitlines()[0], file=sys.stderr)
        return 2
    try:
        convert(argv[1])
    except (OSError, ValueError) as e:
        print(f'convert.py: {e}', file=sys.stderr)
        return 1
    except (IndexError, KeyError, TypeError, AttributeError, OverflowError, struct.error) as e:   # onnxpb.py reading a cut-off or other file
        print(f'convert.py: a model file in {argv[1]} is cut off or not an ONNX model ({type(e).__name__}: {e})',
              file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
