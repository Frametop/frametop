"""Reads Meta's DPEV32MG hand pose model, as the Quest 3's firmware has it, into plain numpy arrays.

The decoding of Meta's files is UmeFrame's (github.com/Minty245/UmeFrame, MIT): umeframe.py fetches its
tools at a pinned commit, and this runs them. Those tools only use PyTorch to hold tensors and to write
ONNX. The loaders run here with a stand-in that hands back numpy arrays (Torch below), and build.py
writes the ONNX files itself, so the release image's numpy is all the build needs.

  net = decode.load(tools, ptez, work)   ->  Net: the encoder's convs, the head's convs, the skeleton layer
"""
import importlib.util
import math
import os
import subprocess
import sys
import types
from dataclasses import dataclass, field

import numpy as np


class _Torch:
    """The parts of torch that UmeFrame's dpe_v32.py loaders call while reading the model (no maths:
    tensors are numpy arrays, modules plain objects)."""

    float32 = np.float32

    @staticmethod
    def tensor(x, dtype=None):
        a = np.asarray(x)
        return a.astype(np.float32) if dtype is np.float32 or a.dtype.kind == 'f' else a

    @staticmethod
    def from_numpy(a):
        return a

    @staticmethod
    def load(_path):
        raise RuntimeError('fitted head parameters are not supported: the biases come from the context')


def _torch_modules():
    torch = types.ModuleType('torch')
    for k in ('float32', 'tensor', 'from_numpy', 'load'):
        setattr(torch, k, getattr(_Torch, k))

    class Module:
        def __init__(self, *a, **k):
            pass

    nn = types.ModuleType('torch.nn')
    nn.Module, nn.Parameter, nn.ParameterDict = Module, (lambda x: x), dict
    functional = types.ModuleType('torch.nn.functional')
    torch.nn, nn.functional = nn, functional
    return {'torch': torch, 'torch.nn': nn, 'torch.nn.functional': functional}


def _import(path, name):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def with_stand_ins(modules, fn):
    """Runs fn() with `modules` ({name: module}) importable, then puts sys.modules and sys.path back."""
    saved = {k: sys.modules.get(k) for k in modules}
    path = list(sys.path)
    sys.modules.update(modules)
    try:
        return fn()
    finally:
        sys.path[:] = path
        for k, v in saved.items():
            if v is None:
                sys.modules.pop(k, None)
            else:
                sys.modules[k] = v


@dataclass
class Conv:
    w: np.ndarray          # float32 [cout, cin, k, k]
    b: np.ndarray          # float32 [cout]
    stride: int = 1
    s_out: float = 0.0     # the encoder's output quantization (int8 build), zero point z_out
    z_out: int = 0
    q: dict = field(default_factory=dict)   # the encoder's int8 tensors (UmeFrame's EncV32.Q[name])


@dataclass
class Net:
    enc: dict              # name -> Conv, in run order: stem, the blocks' c1, c2 (and ds), proj
    blocks: list           # the encoder's blocks in order ('s1b1', ...)
    add_out: dict          # block -> the scale its add's output is quantized to (int8 build)
    pool: float            # the max pool's output scale (int8 build)
    head: dict             # name (f0, t6, p9, ...) -> Conv
    skel_w: np.ndarray     # the skeleton encoder: [64, 132] then a batch norm (as a scale and a shift, [4])
    skel_b: np.ndarray
    bn_scale: np.ndarray
    bn_shift: np.ndarray


def unpack(tools, ptez, work):
    """DPEV32MG.ptez -> its .pte program and the program's two QNN contexts (d0: the image encoder,
    d1: the head) in `work`. Returns (pte, ctx0, ctx1)."""
    pte = os.path.join(work, 'DPEV32MG.pte')
    data = _import(os.path.join(tools, 'ptez_unpack.py'), 'ume_ptez_unpack').unpack(ptez)
    with open(pte, 'wb') as f:
        f.write(data)
    prefix = os.path.join(work, 'v32')
    subprocess.run([sys.executable, os.path.join(tools, 'boltnn_extract_ctx.py'), pte, prefix],
                   check=True, stdout=subprocess.DEVNULL)
    return pte, prefix + '_d0.ctx', prefix + '_d1.ctx'


def load(tools, ptez, work):
    pte, ctx0, ctx1 = unpack(tools, ptez, work)

    def read():
        sys.path.insert(0, tools)
        v32 = _import(os.path.join(tools, 'dpe_v32', 'dpe_v32.py'), 'ume_dpe_v32')
        enc = v32.EncV32(ctx0)
        head = v32.load_head(ctx1)
        params = v32.computed_params(ctx1)
        consts = v32.pte_consts(pte)
        return v32, enc, head, params, consts

    v32, enc, head, params, consts = with_stand_ins(_torch_modules(), read)
    convs = {}
    for _, name in v32.ORDER:
        w, b, stride, s_out, z_out = enc.P[name]
        convs[name] = Conv(np.asarray(w, np.float32), np.asarray(b, np.float32), int(stride), float(s_out), int(z_out),
                           enc.Q[name])
    heads = {}
    for k, g in v32.G.items():
        if k not in v32.HEAD_IO:   # 'vis': not part of the pose network
            continue
        h = head[g]
        # beta*kb + alpha*kq - gamma (UmeFrame's Head.cv), worked out in float64 and rounded once: numpy's float32
        # exp differs in the last bit between x86 and the Frame's arm64, and so would the files' bytes
        kb = np.asarray(h['kb'], np.float64)
        kq = np.asarray(h['k'] * h['q'].sum(axis=(1, 2, 3)), np.float64)
        lb, a, gm = (float(np.float32(params[f'{p}.{k}'])) for p in ('lb', 'a', 'g'))
        heads[k] = Conv(np.asarray(h['w'], np.float32), (math.exp(lb) * kb + a * kq - gm).astype(np.float32))
    # the batch norm as torch's DPE32 has it, sqrt(var + eps) rounded once, folded into a scale and a shift
    v = consts['bn_v'].astype(np.float32)
    den = np.sqrt((v + np.float32(1e-5)).astype(np.float64)).astype(np.float32)
    scale = (consts['bn_w'] / den).astype(np.float32)
    shift = (consts['bn_b'] - consts['bn_m'] * scale).astype(np.float32)
    return Net(enc=convs, blocks=list(v32.CH), add_out=dict(v32.ADD_OUT), pool=float(v32.POOL), head=heads,
               skel_w=consts['W'].astype(np.float32), skel_b=consts['b'].astype(np.float32),
               bn_scale=scale, bn_shift=shift)
