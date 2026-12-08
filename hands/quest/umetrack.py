#!/usr/bin/env python3
"""umetrack.py OUT_DIR [--from DIR] [--no-convert]: build Meta's public UmeTrack hand pose model
(github.com/facebookresearch/UmeTrack, CC BY-NC 4.0) into Frametop's Quest engine format, without PyTorch,
the onnx package, or a Quest 3 headset. Nothing of UmeTrack's weights ships with Frametop: this fetches
the pinned checkpoint on your own machine, checks every input by sha256, folds BatchNorms in float64,
writes fwdpe_{1view,2view,scale}.onnx and hand_model.json with onnxwrite.py, and splits the backbone for
the Hexagon NPU with convert.py.

  scripts/in-box /opt/frametop/venv/bin/python3 hands/quest/umetrack.py ~/.local/share/frametop-research/quest3

Standard library and numpy only (the release image's Python), files written 0600.
"""
import argparse
import codecs
import collections
import hashlib
import io
import json
import os
import pickle
import sys
import tempfile
import urllib.request
import zipfile

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.realpath(__file__)))
import convert  # noqa: E402
from onnxwrite import Graph  # noqa: E402

REPO = 'facebookresearch/UmeTrack'
COMMIT = 'e263ec0844abf73457468a050a75853444d33d69'
ARCHIVE_URL = f'https://github.com/{REPO}/archive/{COMMIT}.zip'
USER_AGENT = 'frametop-umetrack-build'
TIMEOUT = 120
MAX_ARCHIVE = 64 << 20
FILES = {
    'pretrained_models/pretrained_weights.torch': '72eab0ea2c5c4518188ede4cf62e98f62eb1e4ef13628c0f20ad3fc56d1bf18d',
    'dataset/generic_hand_model.json': '2eb8029a8e1cedc2cf5b40c14c0955e2004277024df3c6304ce0bb74106a7c31',
    'LICENSE': '336255dc30193e8e15d689d9481bb05673d89055718f3a96923a7ffb99adbbaf',
}

CROP = 96
FEAT_C, FEAT_H = 72, 6
MEM = 18
BN_EPS = 1e-5
F32 = np.float32
STAGES = (
    (1, 2, False),
    (2, 3, True),
    (3, 5, True),
    (4, 2, True),
)
_DTYPES = {
    'FloatStorage': np.dtype('<f4'),
    'DoubleStorage': np.dtype('<f8'),
    'LongStorage': np.dtype('<i8'),
    'IntStorage': np.dtype('<i4'),
}


def i64(*v):
    return np.array(v, np.int64)


def _sha256_bytes(data):
    return hashlib.sha256(data).hexdigest()


def _sha256_file(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for chunk in iter(lambda: f.read(1 << 20), b''):
            h.update(chunk)
    return h.hexdigest()


class _StorageType:
    def __init__(self, name):
        self.name = name


def _rebuild_tensor_v2(storage, storage_offset, size, stride, requires_grad, backward_hooks):
    del requires_grad, backward_hooks
    return ('tensor', storage, int(storage_offset), tuple(int(s) for s in size), tuple(int(s) for s in stride))


def load_torch_state_dict(path):
    """Read a PyTorch zip checkpoint's tensor dict into numpy arrays without importing torch.
    Uses a strict unpickler allowlist so arbitrary globals in untrusted files are rejected."""
    with zipfile.ZipFile(path) as zf:
        pkls = [n for n in zf.namelist() if n.endswith('data.pkl')]
        if len(pkls) != 1:
            raise ValueError(f'{path}: expected one data.pkl in PyTorch zip archive')
        pkl_name = pkls[0]
        prefix = pkl_name[:-len('data.pkl')]

        class RestrictedUnpickler(pickle.Unpickler):
            def find_class(self, module, name):
                if module == 'collections' and name == 'OrderedDict':
                    return collections.OrderedDict
                if module == '_codecs' and name == 'encode':
                    return codecs.encode
                if module == 'torch._utils' and name == '_rebuild_tensor_v2':
                    return _rebuild_tensor_v2
                if module == 'torch' and name in _DTYPES:
                    return _StorageType(name)
                raise ValueError(f'disallowed pickle global: {module}.{name}')

            def persistent_load(self, pid):
                if not isinstance(pid, tuple) or len(pid) != 5 or pid[0] != 'storage':
                    raise ValueError(f'unsupported persistent id: {pid!r}')
                _, stype, key, _loc, numel = pid
                if not isinstance(stype, _StorageType):
                    raise ValueError(f'unsupported storage type: {stype!r}')
                return (stype.name, str(key), int(numel))

        raw = RestrictedUnpickler(io.BytesIO(zf.read(pkl_name))).load()
        if not isinstance(raw, dict):
            raise ValueError(f'{path}: checkpoint root is not a state dict')
        cache = {}
        out = {}
        for k, v in raw.items():
            if not (isinstance(v, tuple) and len(v) == 5 and v[0] == 'tensor'):
                continue
            _, (sname, key, numel), offset, shape, stride = v
            if key not in cache:
                dtype = _DTYPES[sname]
                blob = zf.read(f'{prefix}data/{key}')
                arr = np.frombuffer(blob, dtype=dtype, count=numel)
                cache[key] = arr
            flat = cache[key]
            size = int(np.prod(shape)) if shape else 1
            if shape == ():
                out[k] = flat[offset].copy()
            else:
                expected_stride = []
                acc = 1
                for dim in reversed(shape):
                    expected_stride.append(acc)
                    acc *= dim
                expected_stride.reverse()
                if tuple(expected_stride) == stride or size <= 1:
                    out[k] = flat[offset:offset + size].reshape(shape).copy()
                else:
                    item = flat.strides[0]
                    view = np.lib.stride_tricks.as_strided(
                        flat[offset:], shape=shape, strides=tuple(s * item for s in stride)
                    )
                    out[k] = np.ascontiguousarray(view)
        return out


def fold_bn(w, b, bn_w, bn_b, mean, var, eps=BN_EPS):
    """Fold a BatchNorm2d (eval mode) into Conv2d weights and bias in float64."""
    w64 = np.asarray(w, np.float64)
    b64 = np.zeros(w64.shape[0], np.float64) if b is None else np.asarray(b, np.float64)
    s = np.asarray(bn_w, np.float64) / np.sqrt(np.asarray(var, np.float64) + eps)
    wf = (w64 * s.reshape(-1, 1, 1, 1)).astype(F32)
    bf = (np.asarray(bn_b, np.float64) + (b64 - np.asarray(mean, np.float64)) * s).astype(F32)
    return wf, bf


def bn_affine(bn_w, bn_b, mean, var, eps=BN_EPS):
    """BatchNorm2d (eval mode) as per-channel scale and shift in float64."""
    s = np.asarray(bn_w, np.float64) / np.sqrt(np.asarray(var, np.float64) + eps)
    shift = np.asarray(bn_b, np.float64) - np.asarray(mean, np.float64) * s
    return s.astype(F32), shift.astype(F32)


def _conv_bn(sd, conv_pfx, bn_pfx=None):
    w = sd[f'{conv_pfx}.weight']
    b = sd.get(f'{conv_pfx}.bias')
    if bn_pfx is not None:
        return fold_bn(w, b, sd[f'{bn_pfx}.weight'], sd[f'{bn_pfx}.bias'],
                       sd[f'{bn_pfx}.running_mean'], sd[f'{bn_pfx}.running_var'])
    if b is None:
        b = np.zeros(w.shape[0], F32)
    return np.asarray(w, F32), np.asarray(b, F32)


def rigid_wrist_points():
    """UmeTrack's 7 canonical wrist alignment samples (lib/models/regressor.py::_gen_rigid_features)."""
    raw = np.array([
        [0, 0, 0],
        [1, 0, 0],
        [0, 1, 0],
        [0, 0, 1],
        [-1, -1, 0],
        [-1, 0, -1],
        [0, -1, -1],
    ], np.float64)
    out = np.empty_like(raw)
    for i, row in enumerate(raw):
        n = np.linalg.norm(row)
        out[i] = row if n == 0 else row / n * 0.1
    return out.astype(F32).tolist()


def hand_model_json(generic_json_bytes):
    """Convert UmeTrack's generic_hand_model.json (mm) into Frametop/UmeFrame's hand_model.json (m)."""
    hm = json.loads(generic_json_bytes.decode('utf-8'))
    mm = 0.001
    out = {
        'source': 'UmeTrack dataset/generic_hand_model.json (CC BY-NC 4.0)',
        'units': 'metres; left hand; joint angles in radians',
        'joint_rotation_axes': hm['joint_rotation_axes'],
        'joint_rest_positions': (np.asarray(hm['joint_rest_positions'], np.float64) * mm).tolist(),
        'landmark_rest_positions': (np.asarray(hm['landmark_rest_positions'], np.float64) * mm).tolist(),
        'landmark_rest_bone_indices': hm['landmark_rest_bone_indices'],
        'landmark_rest_bone_weights': hm['landmark_rest_bone_weights'],
        'joint_limits': hm['joint_limits'],
        'wrist_rigid_points': rigid_wrist_points(),
    }
    return (json.dumps(out) + '\n').encode('utf-8')


class Builder:
    """Build one UmeTrack ONNX graph (1view, 2view, or scale) matching Frametop's Quest engine contract."""

    def __init__(self, sd, name, weight_int8=False):
        self.sd, self.weight_int8 = sd, weight_int8
        self.g = Graph(name)
        self.shape = {}

    def c(self, name, array):
        return self.g.const(name, array)

    def node(self, op, inputs, out=None, **attrs):
        return self.g.node(op, inputs, out, **attrs)

    def _quant_w(self, name, w):
        """Per-output-channel symmetric int8 weight tensor with DequantizeLinear (axis=0)."""
        flat = w.reshape(w.shape[0], -1)
        top = np.abs(flat).max(axis=1)
        scale = np.where(top > 0, top / 127.0, 1.0).astype(F32)
        q = np.clip(np.rint(w / scale.reshape(-1, 1, 1, 1)), -127, 127).astype(np.int8)
        zp = np.zeros(w.shape[0], np.int8)
        return self.node('DequantizeLinear', [self.c(f'{name}.wq', q), self.c(f'{name}.ws', scale),
                                              self.c(f'{name}.wz', zp)], axis=0)

    def conv(self, name, w, b, x, stride=1, pad=0, relu=False, out=None, quant=False):
        cin, h = self.shape[x]
        if w.shape[1] != cin:
            raise ValueError(f'{name}: {cin} channels into conv expecting {w.shape[1]}')
        k = w.shape[2]
        W = self._quant_w(name, w) if quant else self.c(f'{name}.w', w)
        B = self.c(f'{name}.b', b)
        y = self.node('Conv', [x, W, B], out, kernel_shape=[k, k], pads=[pad] * 4, strides=[stride, stride])
        self.shape[y] = (w.shape[0], (h + 2 * pad - k) // stride + 1)
        if relu:
            y = self.relu(y)
        return y

    def relu(self, x):
        y = self.node('Relu', [x])
        self.shape[y] = self.shape[x]
        return y

    def add(self, a, b):
        if self.shape[a] != self.shape[b]:
            raise ValueError(f'adding {self.shape[a]} and {self.shape[b]}')
        y = self.node('Add', [a, b])
        self.shape[y] = self.shape[a]
        return y

    def reshape(self, x, shape, known=None):
        y = self.node('Reshape', [x, self.c('shape_' + '_'.join(map(str, shape)), i64(*shape))])
        if known:
            self.shape[y] = known
        return y

    def slice1(self, x, start, end, out=None):
        y = self.node('Slice', [x, self.c(f'i64_{start}', i64(start)), self.c(f'i64_{end}', i64(end)),
                                self.c('i64_1', i64(1))], out)
        if x in self.shape:
            self.shape[y] = (end - start, self.shape[x][1])
        return y

    def concat(self, xs):
        h = {self.shape[x][1] for x in xs}
        if len(h) != 1:
            raise ValueError(f'concatenating sizes {h}')
        y = self.node('Concat', xs, axis=1)
        self.shape[y] = (sum(self.shape[x][0] for x in xs), h.pop())
        return y

    def basic_block(self, pfx, tag, x, stride=1, downsample=False, quant=False):
        w1, b1 = _conv_bn(self.sd, f'{pfx}.conv1', f'{pfx}.bn1')
        w2, b2 = _conv_bn(self.sd, f'{pfx}.conv2', f'{pfx}.bn2')
        y = self.conv(f'{tag}.c1', w1, b1, x, stride=stride, pad=1, relu=True, quant=quant)
        y = self.conv(f'{tag}.c2', w2, b2, y, stride=1, pad=1, relu=False, quant=quant)
        r = x
        if downsample:
            wd, bd = _conv_bn(self.sd, f'{pfx}.downsample.0', f'{pfx}.downsample.1')
            r = self.conv(f'{tag}.ds', wd, bd, x, stride=stride, pad=0, relu=False, quant=quant)
        return self.relu(self.add(y, r))

    def encoder(self, x):
        bb = '_feature_extractor._image_backbone.0._layers'
        ws, bs = _conv_bn(self.sd, f'{bb}.0.0', f'{bb}.0.1')
        x = self.conv('enc.stem', ws, bs, x, stride=1, pad=1, relu=True)
        c, h = self.shape[x]
        x = self.node('MaxPool', [x], kernel_shape=[2, 2], strides=[2, 2])
        self.shape[x] = (c, h // 2)
        for stage, nblocks, ds0 in STAGES:
            for b in range(nblocks):
                stride = 2 if (b == 0 and ds0) else 1
                x = self.basic_block(f'{bb}.{stage}.{b}', f'enc.s{stage}b{b}', x, stride=stride,
                                     downsample=(b == 0 and ds0), quant=self.weight_int8)
        wp, bp = _conv_bn(self.sd, '_feature_extractor._image_backbone.1')
        x = self.conv('enc.proj', wp, bp, x, stride=1, pad=0, relu=False, out=convert.UMETRACK_FEATURES)
        if self.shape[x] != (FEAT_C, FEAT_H):
            raise ValueError(f'UmeTrack encoder made {self.shape[x]}, expected {(FEAT_C, FEAT_H)}')
        return x

    def ftl(self, xf, fm):
        """UmeTrack spatial/temporal FTL (ratio 1.0: all channels rotated + translated by xf)."""
        c, h = self.shape[fm]
        if c % 3:
            raise ValueError(f'FTL channels {c} not divisible by 3')
        k = (c // 3) * h * h
        x = self.reshape(fm, [-1, 3, k])
        r = self.node('Slice', [xf, self.c('i64_0_0', i64(0, 0)), self.c('i64_3_3', i64(3, 3)),
                                self.c('i64_1_2', i64(1, 2))])
        t = self.node('Slice', [xf, self.c('i64_0_3', i64(0, 3)), self.c('i64_3_4', i64(3, 4)),
                                self.c('i64_1_2', i64(1, 2))])
        return self.reshape(self.node('Add', [self.node('MatMul', [r, x]), t]), [-1, c, h, h], (c, h))

    def gap(self, x):
        y = self.node('GlobalAveragePool', [x])
        self.shape[y] = (self.shape[x][0], 1)
        return self.node('Flatten', [y], axis=1)

    def build(self, views, scale):
        g = self.g
        images = g.input('images', ['hands', views, CROP, CROP])
        xf_view = g.input('xf_view', ['hands', views, 4, 4])
        xf_canon = g.input('xf_canon', ['hands', 4, 4]) if views == 2 else None
        mem_in = g.input('mem_in', ['hands', MEM, FEAT_H, FEAT_H])
        xf_mem = g.input('xf_mem', ['hands', 4, 4])
        self.shape[mem_in] = (MEM, FEAT_H)

        x = self.reshape(images, [-1, 1, CROP, CROP], (1, CROP))
        pv = self.encoder(x)
        f = self.ftl(self.reshape(xf_view, [-1, 4, 4]), pv)
        if views == 1:
            img = f
        else:
            c, h = self.shape[f]
            f = self.reshape(f, [-1, views * c, h, h], (views * c, h))
            mv = '_feature_extractor._multi_view_fusion'
            w0, b0 = _conv_bn(self.sd, f'{mv}.0', f'{mv}.1')
            w1, b1 = _conv_bn(self.sd, f'{mv}.3', f'{mv}.4')
            w2, b2 = _conv_bn(self.sd, f'{mv}.6')
            f = self.conv('mv.0', w0, b0, f, relu=True)
            f = self.conv('mv.1', w1, b1, f, relu=True)
            f = self.conv('mv.2', w2, b2, f, relu=False)
            img = self.ftl(xf_canon, f)

        mem = self.ftl(xf_mem, mem_in)
        tm = '_temporal._temporal_module'
        t = self.concat([mem, img])
        for idx, do_relu in ((0, True), (2, True), (4, False)):
            wt, bt = _conv_bn(self.sd, f'{tm}.{idx}')
            t = self.conv(f'tm.{idx}', wt, bt, t, relu=do_relu)
        mem_out = self.slice1(t, 0, MEM, out='mem_out')
        fused = self.slice1(t, MEM, MEM + FEAT_C)

        if scale:
            rp = '_regressor_u._pose_regression_layers'
            a = self.basic_block(f'{rp}.0', 'sc.b0', fused)
            a = self.basic_block(f'{rp}.1', 'sc.b1', a)
            wo, bo = _conv_bn(self.sd, f'{rp}.2')
            flat = self.gap(self.conv('sc.out', wo, bo, a))
            log_s = self.node('Gather', [flat, self.c('i64_scalar_41', np.array(41, np.int64))], axis=1)
            g.output(self.node('Exp', [log_s], 'scale'), ['hands'])
            return g.model()

        axes = g.input('skel_axes', ['hands', 22, 3])
        rest = g.input('skel_rest', ['hands', 22, 3])
        sk_w = np.asarray(self.sd['_skeleton_enc._layers.0.weight'], F32)
        sk_b = np.asarray(self.sd['_skeleton_enc._layers.0.bias'], F32)
        bn_s, bn_sh = bn_affine(
            self.sd['_skeleton_enc._layers.2.weight'], self.sd['_skeleton_enc._layers.2.bias'],
            self.sd['_skeleton_enc._layers.2.running_mean'], self.sd['_skeleton_enc._layers.2.running_var'],
        )
        sk = self.reshape(self.node('Concat', [axes, rest], axis=2), [-1, sk_w.shape[1]])
        sk = self.node('Add', [self.node('MatMul', [sk, self.c('skel.wt', np.ascontiguousarray(sk_w.T))]),
                               self.c('skel.b', sk_b)])
        ch = bn_s.size
        sk = self.reshape(sk, [-1, ch, FEAT_H, FEAT_H], (ch, FEAT_H))
        sk = self.node('Add', [self.node('Mul', [sk, self.c('skel.bn_s', bn_s.reshape(ch, 1, 1))]),
                               self.c('skel.bn_sh', bn_sh.reshape(ch, 1, 1))])
        self.shape[sk] = (ch, FEAT_H)
        x = self.concat([fused, self.relu(sk)])

        rp = '_regressor_k._pose_regression_layers'
        a = self.basic_block(f'{rp}.0', 'pk.b0', x)
        a = self.basic_block(f'{rp}.1', 'pk.b1', a)
        wo, bo = _conv_bn(self.sd, f'{rp}.2')
        out = self.gap(self.conv('pk.out', wo, bo, a))
        ja = self.slice1(out, 0, 20, out='joint_angles')
        wp = self.node('Reshape', [self.slice1(out, 20, 41), self.c('shape_wp', i64(-1, 7, 3))], 'wrist_pts')
        sg_raw = self.node('Softplus', [self.slice1(out, 41, 62)])
        sg = self.node('Clip', [sg_raw, self.c('sigma_min', np.array(1e-5, F32))], 'sigmas')
        g.output(ja, ['hands', 20])
        g.output(wp, ['hands', 7, 3])
        g.output(sg, ['hands', 21])
        g.output(mem_out, ['hands', MEM, FEAT_H, FEAT_H])
        return g.model()


def fetch_inputs(dest, opener=urllib.request.urlopen):
    """Download the pinned UmeTrack archive into DEST (0700) and extract FILES, verifying each by sha256."""
    os.makedirs(dest, mode=0o700, exist_ok=True)
    req = urllib.request.Request(ARCHIVE_URL, headers={'User-Agent': USER_AGENT})
    with opener(req, timeout=TIMEOUT) as r:
        data = r.read(MAX_ARCHIVE + 1)
    if len(data) > MAX_ARCHIVE:
        raise ValueError(f'UmeTrack archive exceeded {MAX_ARCHIVE} bytes')
    with zipfile.ZipFile(io.BytesIO(data)) as zf:
        members = zf.namelist()
        if not members:
            raise ValueError('empty UmeTrack archive')
        top = members[0].split('/')[0]
        for rel, want in FILES.items():
            blob = zf.read(f'{top}/{rel}')
            got = _sha256_bytes(blob)
            if got != want:
                raise ValueError(f'UmeTrack {rel}: sha256 {got[:16]}... != expected {want[:16]}...')
            dst = os.path.join(dest, rel)
            os.makedirs(os.path.dirname(dst), mode=0o700, exist_ok=True)
            convert.write(dst, blob)
    return dest


def build(src_dir, out_dir, verify=True, run_convert=True, include_int8=True):
    """Build UmeTrack ONNX models and hand_model.json from SRC_DIR into OUT_DIR (mode 0700 / 0600)."""
    for rel, want in FILES.items():
        path = os.path.join(src_dir, rel)
        if not os.path.isfile(path):
            raise FileNotFoundError(f'missing {path}')
        if verify:
            got = _sha256_file(path)
            if got != want:
                raise ValueError(f'{rel}: sha256 {got[:16]}... != expected {want[:16]}...')

    sd = load_torch_state_dict(os.path.join(src_dir, 'pretrained_models/pretrained_weights.torch'))
    with open(os.path.join(src_dir, 'dataset/generic_hand_model.json'), 'rb') as f:
        hm_bytes = hand_model_json(f.read())
    with open(os.path.join(src_dir, 'LICENSE'), 'rb') as f:
        lic_bytes = f.read()

    os.makedirs(out_dir, mode=0o700, exist_ok=True)
    specs = (
        ('fwdpe_1view', 1, False),
        ('fwdpe_2view', 2, False),
        ('fwdpe_scale', 2, True),
    )
    variants = (('', False), ('_int8', True)) if include_int8 else (('', False),)
    for base, views, scale in specs:
        for sfx, q in variants:
            data = Builder(sd, f'umetrack_{base}{sfx}', weight_int8=q).build(views, scale)
            convert.write(os.path.join(out_dir, f'{base}{sfx}.onnx'), data)
    convert.write(os.path.join(out_dir, 'hand_model.json'), hm_bytes)
    convert.write(os.path.join(out_dir, 'LICENSE.UmeTrack'), lic_bytes)
    if run_convert:
        return convert.convert(out_dir)
    return None


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('out_dir', help='destination folder (e.g. ~/.local/share/frametop-research/quest3)')
    ap.add_argument('--from', dest='src_dir', help='local UmeTrack checkout/folder (skip download)')
    ap.add_argument('--no-convert', action='store_true', help='skip convert.py NPU backbone split')
    a = ap.parse_args(argv[1:])
    out_dir = os.path.expanduser(a.out_dir)
    try:
        if a.src_dir:
            build(os.path.expanduser(a.src_dir), out_dir, verify=True, run_convert=not a.no_convert)
        else:
            with tempfile.TemporaryDirectory(prefix='ft-umetrack-') as tmp:
                fetch_inputs(tmp)
                build(tmp, out_dir, verify=True, run_convert=not a.no_convert)
    except (OSError, ValueError, zipfile.BadZipFile, KeyError) as e:
        print(f'umetrack.py: {e}', file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
