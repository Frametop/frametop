"""The flat H-net's host side as precomputed index tables, for hostc.c (host_c.py) to run: the scatter of a crop's
pixels to the window's halves, and the gather of the stored head tensor to [C, n, n], with no padding check. The
tables come from framenpu's own layout code (the grid index for the crop; the gather by pushing position codes through
read_compact). No device.
"""
import numpy as np

from synth_plan import C, L, X

LUT = (np.arange(256, dtype=np.float32) * (1 / 255.0)).astype('<f2').view('<u2')


class Fast:
    def __init__(self, model, mp):
        self.mp = mp
        c, q, _ = model.shape[X]
        s = 4 * q
        g = mp.grid(X)
        idx, _ = C._grid_index(g.w, g.h)                       # window word of every (y, x), row-major
        ch = np.arange(c)[:, None]
        p = np.arange(q * q)[None, :]
        y, x = p // q, p % q
        # channel dy * 4 + dx of the unshuffle is pixel (4y + dy, 4x + dx); channel 2i + j is half j of pair i
        self.src = ((4 * y + ch // 4) * s + 4 * x + ch % 4).reshape(-1)
        self.dst = (((ch // 2) * g.nbin * 32 + idx[p]) * 2 + ch % 2).reshape(-1)
        self.buf = np.zeros(c // 2 * g.nbin * 64, '<u2')
        self.final = mp.final
        fc = model.shape[mp.final][0]
        fg = mp.grid(mp.final)
        self.nraw = fc // 2 * fg.nj * 64                        # halves of a compact store
        codes = np.arange(self.nraw)
        lo = self._through(codes % 1024 + 1)
        hi = self._through(codes // 1024 + 1)
        self.ridx = ((lo - 1) + 1024 * (hi - 1)).astype(np.intp)   # [C, n, n] -> half of the stored bytes
        crops = [mp.crop(k) for k in range(len(mp.crops) or 1)]
        self.x_at, self.o_at = [c.where[X] for c in crops], [c.where[mp.final] for c in crops]

    def _through(self, values):
        raw = values.astype('<f2').tobytes()
        got, _ = L.read_compact(self.mp.crop(0), lambda at, n: raw[:n], self.final)   # codes in the padding: ignored
        return np.rint(got).astype(np.int64)
