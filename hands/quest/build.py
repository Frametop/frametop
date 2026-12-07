#!/usr/bin/env python3
"""build.py TOOLS RUNTIME OUT: builds the Quest 3 hand model files ft-hands loads, from the files pulled off
the user's own Quest 3 (RUNTIME: its /odm/etc/handtracking/runtime, or the few files of it extract.py pulls),
with UmeFrame's decoders in TOOLS (umeframe.py fetches them). Writes into OUT, readable by the user alone:

  fwdpe_1view.onnx, fwdpe_2view.onnx, fwdpe_scale.onnx    Meta's DPEV32MG hand pose model (and its hand sizing
                                                          head), float, with the same inputs and outputs as
  fwdpe_*_int8.onnx                                       UmeFrame's export; and with the image encoder in int8
                                                          at Meta's own scales (the whole model on the CPU)
  hand_model.json                                         Meta's generic hand, the skeleton the model poses

UmeFrame's own build writes these with PyTorch (dpe_v32/export_dpe32_onnx.py). This writes the same network
op for op with onnxwrite.py from the decoded weights, so it needs only numpy: it runs in the release image's
Python, on the headset, in seconds. Its output matched UmeFrame's to float rounding in ONNX Runtime (2.6e-6)
and is the same bytes on every run and machine, so extract.py pins it by sha256 for the firmware it was
checked on. convert.py then cuts the backbone off for the NPU.

  scripts/in-box /opt/frametop/venv/bin/python hands/quest/build.py TOOLS RUNTIME OUT
"""
import json
import os
import sys
import tempfile

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.realpath(__file__)))
import convert  # noqa: E402
import decode  # noqa: E402
import msgpackmini  # noqa: E402
from onnxwrite import Graph  # noqa: E402

CROP = 96
MEM = 18
FTL_RATIO = 0.5
F32 = np.float32


def i64(*v):
    return np.array(v, np.int64)


class Builder:
    """One fwdpe graph: tracks each tensor's channels and size so the head's convs can be checked."""

    def __init__(self, net, name, quant):
        self.net, self.quant = net, quant
        self.g = Graph(name)
        self.shape = {}   # tensor -> (channels, height)

    def c(self, name, array):
        return self.g.const(name, array)

    def node(self, op, inputs, out=None, **attrs):
        return self.g.node(op, inputs, out, **attrs)

    def fq(self, x, scale, zero):
        """Fake 8-bit quantization at (scale, zero), as torch's fake_quantize_per_tensor_affine exports."""
        s, z = self.c(f'fq_{scale!r}', F32(scale)), self.c(f'fqz_{zero}', np.uint8(zero))
        y = self.node('DequantizeLinear', [self.node('QuantizeLinear', [x, s, z]), s, z])
        self.shape[y] = self.shape[x]
        return y

    def conv(self, prefix, name, conv, x, pad, relu, out=None, int8=False):
        cin, h = self.shape[x]
        w = conv.w
        if w.shape[1] < cin:
            raise ValueError(f'{name}: {cin} channels into a conv of {w.shape[1]}')
        if w.shape[1] > cin:   # torch pads the input with zero channels: the same as leaving their weights out
            w = w[:, :cin]
        k, stride = w.shape[2], conv.stride
        if int8:
            wq, bq = self.int8_params(name, conv)
            W = self.node('DequantizeLinear', wq, axis=0)
            B = self.node('DequantizeLinear', bq, axis=0)
        else:
            W, B = self.c(f'{prefix}.{name}.w', w), self.c(f'{prefix}.{name}.b', conv.b)
        y = self.node('Conv', [x, W, B], out, kernel_shape=[k, k], pads=[pad] * 4, strides=[stride, stride])
        self.shape[y] = (w.shape[0], (h + 2 * pad - k) // stride + 1)
        if relu:
            y = self.relu(y)
        return y

    def int8_params(self, name, conv):
        """UmeFrame's int8_weights: Meta's int8 weights with a per-channel scale, the bias in int32."""
        Q = conv.q
        q = Q['q'].astype(np.int8)
        k = Q['m'] * 2.0 ** -9
        si, so, zo = Q['s_in'], Q['s_out'], Q['zp_out']
        sw = (k * so / si).astype(F32)
        bq = np.round(Q['b'] - zo / k).astype(np.int32)
        bs = (si * sw).astype(F32)
        n = len(sw)
        return ([self.c(f'{name}_wq', q), self.c(f'{name}_wq_s', sw), self.c(f'{name}_wq_z', np.zeros(n, np.int8))],
                [self.c(f'{name}_bq', bq), self.c(f'{name}_bq_s', bs), self.c(f'{name}_bq_z', np.zeros(n, np.int32))])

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

    def channels(self, x, start, end):
        c, h = self.shape[x]
        y = self.node('Slice', [x, self.c(f'i64_{start}', i64(start)), self.c(f'i64_{end}', i64(end)), self.c('i64_1', i64(1))])
        self.shape[y] = (min(end, c) - start, h)
        return y

    def concat(self, xs):
        h = {self.shape[x][1] for x in xs}
        if len(h) != 1:
            raise ValueError(f'concatenating sizes {h}')
        y = self.node('Concat', xs, axis=1)
        self.shape[y] = (sum(self.shape[x][0] for x in xs), h.pop())
        return y

    # ---------------------------------------------------------------- the image encoder (UmeFrame's QEnc)
    def encoder(self, x):
        net, q = self.net, self.quant
        e = net.enc
        if q:
            x = self.fq(x, 1 / 255.0, 0)
        x = self.conv('enc', 'stem', e['stem'], x, 1, True, int8=q)
        if q:
            x = self.fq(x, e['stem'].s_out, e['stem'].z_out)
        c, h = self.shape[x]
        x = self.node('MaxPool', [x], kernel_shape=[2, 2], strides=[2, 2])
        self.shape[x] = (c, h // 2)
        if q:
            x = self.fq(x, net.pool, 0)
        for blk in net.blocks:
            y = self.conv('enc', blk + 'c1', e[blk + 'c1'], x, 1, True, int8=q)
            if q:
                y = self.fq(y, e[blk + 'c1'].s_out, e[blk + 'c1'].z_out)
            y = self.conv('enc', blk + 'c2', e[blk + 'c2'], y, 1, False, int8=q)
            if q:
                y = self.fq(y, e[blk + 'c2'].s_out, e[blk + 'c2'].z_out)
            r = x
            if blk + 'ds' in e:
                r = self.conv('enc', blk + 'ds', e[blk + 'ds'], x, 0, False, int8=q)
                if q:
                    r = self.fq(r, e[blk + 'ds'].s_out, e[blk + 'ds'].z_out)
            x = self.relu(self.add(y, r))
            if q:
                x = self.fq(x, net.add_out[blk], 0)
        x = self.conv('enc', 'proj', e['proj'], x, 0, False, out=convert.FEATURES)
        if self.shape[x] != (convert.FEATURE_SHAPE[0], convert.FEATURE_SHAPE[1]):
            raise ValueError(f'the encoder makes {self.shape[x]}, expected {convert.FEATURE_SHAPE}')
        return x

    # ---------------------------------------------------------------- the head (UmeFrame's DPE32.forward)
    def ftl(self, xf, fm):
        """Meta's feature transform: the first half of the channels, as x, y, z blocks, moved by the 4 x 4
        transform xf (rotated, then shifted); the rest passed through (ftl_reference.py)."""
        c, h = self.shape[fm]
        n = int(np.sign(c * FTL_RATIO) * np.floor(abs(c * FTL_RATIO) + 0.5))
        if n % 3:
            raise ValueError(f'a feature transform of {c} channels')
        k = n // 3 * h * h
        x = self.reshape(self.channels(fm, 0, n), [-1, 3, k])
        r = self.node('Slice', [xf, self.c('i64_0_0', i64(0, 0)), self.c('i64_3_3', i64(3, 3)), self.c('i64_1_2', i64(1, 2))])
        t = self.node('Slice', [xf, self.c('i64_0_3', i64(0, 3)), self.c('i64_3_4', i64(3, 4)), self.c('i64_1_2', i64(1, 2))])
        y = self.reshape(self.node('Add', [self.node('MatMul', [r, x]), t]), [-1, n, h, h], (n, h))
        return self.concat([y, self.channels(fm, n, c)]) if n < c else y

    def hc(self, name, x, pad=0, relu=False):
        return self.conv('head', name, self.net.head[name], x, pad, relu)

    def gap(self, x):
        y = self.node('GlobalAveragePool', [x])
        self.shape[y] = (self.shape[x][0], 1)
        return self.node('Flatten', [y], axis=1)

    def build(self, views, scale):
        g = self.g
        images = g.input('images', ['hands', views, CROP, CROP])
        xf_view = g.input('xf_view', ['hands', views, 4, 4])
        xf_canon = g.input('xf_canon', ['hands', 4, 4]) if views == 2 else None
        mem_in = g.input('mem_in', ['hands', MEM, 4, 4])
        xf_mem = g.input('xf_mem', ['hands', 4, 4])
        self.shape[mem_in] = (MEM, 4)
        x = self.reshape(images, [-1, 1, CROP, CROP], (1, CROP))
        pv = self.encoder(x)
        f = self.ftl(self.reshape(xf_view, [-1, 4, 4]), pv)
        if views == 1:
            img = f
        else:
            c, h = self.shape[f]
            f = self.reshape(f, [-1, views * c, h, h], (views * c, h))
            img = self.ftl(xf_canon, self.hc('f2', self.hc('f1', self.hc('f0', f, relu=True), relu=True)))
        mem = self.ftl(xf_mem, mem_in)
        t = self.hc('t8', self.hc('t7', self.hc('t6', self.concat([mem, img]), relu=True), relu=True))
        mem_out = self.channels(t, 0, MEM)
        temporal = self.channels(t, MEM, self.shape[t][0])
        if scale:
            a = self.relu(self.add(self.hc('s2', self.hc('s1', temporal, 1, True), 1), temporal))
            s = self.node('Gather', [self.gap(self.hc('s3', a)), self.c('i64_scalar_0', np.array(0, np.int64))], axis=1)
            g.output(self.node('Exp', [s], 'scale'), ['hands'])
            return g.model()
        axes = g.input('skel_axes', ['hands', 22, 3])
        rest = g.input('skel_rest', ['hands', 22, 3])
        n = self.net
        sk = self.reshape(self.node('Concat', [axes, rest], axis=2), [-1, n.skel_w.shape[1]])
        sk = self.node('Add', [self.node('MatMul', [sk, self.c('skel.wt', np.ascontiguousarray(n.skel_w.T))]),
                               self.c('skel.b', n.skel_b)])
        ch = n.bn_scale.size
        sk = self.reshape(sk, [-1, ch, 4, 4], (ch, 4))
        sk = self.node('Add', [self.node('Mul', [sk, self.c('bn.scale', n.bn_scale.reshape(ch, 1, 1))]),
                               self.c('bn.shift', n.bn_shift.reshape(ch, 1, 1))])
        self.shape[sk] = (ch, 4)
        x = self.concat([temporal, self.relu(sk)])
        a = self.relu(self.add(self.hc('p10', self.hc('p9', x, 1, True), 1), x))
        a = self.relu(self.add(self.hc('p12', self.hc('p11', a, 1, True), 1), a))
        pf = self.gap(self.hc('p13', a))
        self.shape[pf] = (self.shape[a][0], 1)

        def cols(start, end):
            return self.node('Slice', [pf, self.c(f'i64_{start}', i64(start)), self.c(f'i64_{end}', i64(end)),
                                       self.c('i64_1', i64(1))])

        self.node('Identity', [cols(0, 20)], 'joint_angles')
        self.reshape_out(cols(20, 41), [-1, 7, 3], 'wrist_pts')
        self.node('Clip', [self.node('Softplus', [cols(41, 62)]), self.c('sigma_min', F32(1e-5))], 'sigmas')
        self.node('Identity', [mem_out], 'mem_out')
        e = self.gap(self.hc('e15', self.hc('e14', img, 0, True)))
        self.node('Sigmoid', [self.reshape(e, [-1])], 'hand_existence')
        self.node('Flatten', [self.hc('mv', img)], 'mv_img_features', axis=1)
        for name, shape in (('joint_angles', ['hands', 20]), ('wrist_pts', ['hands', 7, 3]), ('sigmas', ['hands', 21]),
                            ('mem_out', ['hands', MEM, 4, 4]), ('hand_existence', ['hands']),
                            ('mv_img_features', ['hands', 128])):
            g.output(name, shape)
        return g.model()

    def reshape_out(self, x, shape, out):
        return self.node('Reshape', [x, self.c('shape_' + '_'.join(map(str, shape)), i64(*shape))], out)


def model(net, views, scale=False, quant=False):
    name = 'fwdpe_scale' if scale else f'fwdpe_{views}view'
    return Builder(net, name, quant).build(views, scale)


MODELS = (('fwdpe_1view', 1, False), ('fwdpe_2view', 2, False), ('fwdpe_scale', 2, True))
HAND_MODEL = 'hand_model.json'


def files(net):
    """{file name: bytes} of every fwdpe file."""
    out = {}
    for name, views, scale in MODELS:
        out[f'{name}.onnx'] = model(net, views, scale)
        out[f'{name}_int8.onnx'] = model(net, views, scale, quant=True)
    return out


def hand_model(tools, profile):
    """hand_model.json's bytes, as UmeFrame's meta_hand_model.py writes them, msgpack read by msgpackmini."""
    def run():
        sys.path.insert(0, tools)
        return decode._import(os.path.join(tools, 'meta_hand_model.py'), 'ume_meta_hand_model')

    mod = decode.with_stand_ins({'msgpack': msgpackmini}, run)
    with open(profile, 'rb') as f:
        hm = mod.hand_model(msgpackmini.unpackb(f.read(), raw=False, strict_map_key=False))
    return json.dumps(hm).encode()


def find(root, name):
    for d, _, fs in os.walk(root):
        if name in fs:
            return os.path.join(d, name)
    raise FileNotFoundError(f'{name} is not in {root}')


def build(tools, runtime, out):
    """Writes every file into out (0600); returns {name: bytes}."""
    os.makedirs(out, mode=0o700, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='ft-quest-build-') as work:
        net = decode.load(tools, find(runtime, 'DPEV32MG.ptez'), work)
    made = files(net)
    made[HAND_MODEL] = hand_model(tools, find(runtime, 'defaultProfile.msgpack'))
    for name, data in made.items():
        convert.write(os.path.join(out, name), data)
    return made


def main(argv):
    if len(argv) != 4:
        print(__doc__.strip().splitlines()[0], file=sys.stderr)
        return 2
    for name in build(*argv[1:]):
        print('wrote', os.path.join(argv[3], name))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
