"""host_fast.Fast's tables with the compute in C (hostc.c, through ctypes): the scatter of a crop into the window's
halves, and the gather, soft-argmax and heads of each crop's head tensor. The device copies stay with the caller.
npu/build.sh builds work/hostc.so.
"""
import ctypes
from pathlib import Path

import numpy as np

import host_fast

SO = Path(__file__).resolve().parents[1] / 'work/hostc.so'
P = ctypes.c_void_p


class CHost(host_fast.Fast):
    def __init__(self, model, mp, z):
        super().__init__(model, mp)
        lib = ctypes.CDLL(str(SO))
        lib.hc_stage.argtypes = [P, P, P, ctypes.c_int, P, P]
        lib.hc_stage.restype = None
        lib.hc_heads.argtypes = [P, P] + [ctypes.c_int] * 5 + [P] * 6 + [ctypes.c_float, P, ctypes.c_float, P, P, P]
        lib.hc_heads.restype = None
        self.lib = lib
        c, n, _ = self.ridx.shape
        kpd, gd = int(z['kpd']), int(z['gd'])
        f32 = lambda a: np.ascontiguousarray(a, np.float32)  # noqa: E731
        self.keep = k = {
            'src': np.ascontiguousarray(self.src, np.int32), 'dst': np.ascontiguousarray(self.dst, np.int32),
            'lut': np.ascontiguousarray(host_fast.LUT), 'ridx': np.ascontiguousarray(self.ridx.reshape(-1), np.int32),
            'grid': f32(z['grid']), 'w0': f32(z['world0.w']), 'b0': f32(z['world0.b']), 'w2': f32(z['world2.w']),
            'b2': f32(z['world2.b']), 'wp': f32(z['pres.w']).reshape(-1), 'wr': f32(z['right.w']).reshape(-1),
            'o': np.empty(c * n * n, np.float32), 'feat': np.empty(gd + 21 * kpd + 256 + n * n, np.float32)}
        if k['w0'].shape != (256, gd + 21 * kpd) or k['w2'].shape != (63, 256):
            raise ValueError('world head shapes %s %s' % (k['w0'].shape, k['w2'].shape))
        a = {key: v.ctypes.data for key, v in k.items()}
        self.n_stage = len(k['src'])
        self.bytes = memoryview(self.buf).cast('B')     # the kept window buffer, as put wants it
        self.stage_args = (a['src'], a['dst'], self.n_stage, a['lut'], self.buf.ctypes.data)
        self.head_args = (a['ridx'], c, n, kpd, gd, 256, a['grid'], a['w0'], a['b0'], a['w2'], a['b2'], a['wp'],
                          float(np.asarray(z['pres.b']).reshape(-1)[0]), a['wr'],
                          float(np.asarray(z['right.b']).reshape(-1)[0]), a['o'], a['feat'])
