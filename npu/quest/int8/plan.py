"""The int8 Quest backbone (extract.py's file) as scales, parameter images and descriptors of kernel.c, and its
reference in numpy integers. Opens no device.

Scales. A map's byte is value / scale + zero point. Every conv's input has zero point 0 (it is a ReLU's output),
and the conv's own output clip is the ReLU. Meta's scales are kept but for three freedoms the kernel needs:

  the pool        has the stem's scale (Meta's requantizes between them)
  an add          is (shortcut * M + c2 * N + offset) >> shift with small integers, so the add's scale and c2's (and
                  a ds shortcut's, which is free) are the nearest ones at or above Meta's that M and N allow
  the last conv   Meta's int8 model runs it in float. Here its weights are int8 too, and its outputs are stored
                  COPIES times with biases 1/COPIES apart: their sum is the output in COPIES times finer steps
"""
import json
import struct

import numpy as np

FORMAT = 'frametop-quest-int8-1'
CROP, LANES, COPIES = 96, 4, 4
FEATURES = (60, 4, 4)
WIN_LO, WIN_HI = 0x1a40000, 0x1ff0000
SPAN = (0x311e0000 - 0x31002000) // 128
RES_LO, RES_TOP = SPAN + 16, (0x316eea80 - 0x31002000) // 128
PAGE = (0x31400000 - 0x31002000) // 128     # VTCM's 4 MiB pages meet here: a deep load across it faults
CONV, ADD, LOAD, STORE, STEM = 1, 2, 3, 4, 5
# VTCM: four maps (a 48 x 48 map's plane and the zeros before it each), the gather scratch, the stored input, the output
PLANE, PLANES, SCRATCH, INPUT, OUTPUT = 2480, [16 + 2480 * i for i in range(4)], 9936, 14544, 14848
INPUT_VECS, OUTPUT_VECS = 299, 2 * COPIES * 16


def load(path):
    with np.load(path, allow_pickle=False) as z:
        meta = json.loads(bytes(z['meta']).decode())
        arrays = {k: z[k] for k in z.files if k != 'meta'}
    if meta.get('format') != FORMAT:
        raise ValueError('%s: not a %s file' % (path, FORMAT))
    return meta, arrays


def up16(n):
    return (n + 15) // 16 * 16


def halves(k):
    """a conv's multiplier as the kernel's FP16 bias-block scale (512 k) and what it is worth"""
    f = (np.asarray(k, np.float64) * 512).astype(np.float16)
    return f, f.astype(np.float64) / 512


def add_scales(s_sh, s_c2, s_out, free):
    """-> (M, N, shift, shortcut's, c2's and output's scale): out = sh * M + c2 * N >> shift; free: the shortcut's
    scale may grow"""
    best = None
    for shift in range(8):
        one = 1 << shift
        for M in range(1, 128):
            sh, out = (s_out * M / one, s_out) if free else (s_sh, s_sh * one / M)
            if sh < s_sh * 0.9999 or out < s_out * 0.9999:
                continue
            N = int(np.ceil(s_c2 * one / out - 1e-6))
            if N < 1 or N > 127 or M + N > 128:
                continue
            c2 = out * N / one
            cost = (sh / s_sh - 1) + (c2 / s_c2 - 1) + (out / s_out - 1)
            if best is None or cost < best[0]:
                best = cost, M, N, shift, sh, c2, out
    if best is None:
        raise ValueError('no add for scales %g %g %g' % (s_sh, s_c2, s_out))
    return best[1:]


class Conv:
    """one conv: integer weights (og * 32, cin, k, k), and per output its bias and FP16 scale"""

    def __init__(self, name, w, sw, b, stride, s_in, s_out, zero, copies=1):
        self.name, self.w, self.stride, self.s_out, self.zero = name, w, stride, s_out, zero
        sw = np.where(sw > 0, sw, 1e-9)
        self.scale, k = halves(s_in * sw / s_out)
        self.k = k
        self.biases = [np.rint(b / (s_in * sw) + (zero + (0.5 if copies == 1 else r / copies)) / k).astype(np.int64)
                       for r in range(copies)]

    def image(self):
        """the parameter image: the weight tiles (every copy's), then the bias blocks"""
        cout, cin, kh, kw = self.w.shape
        og, ig, taps = (cout + 31) // 32, (cin + 31) // 32, kh * kw
        w = np.zeros((og * 32, ig * 32, taps), np.int8)
        w[:cout, :cin] = self.w.reshape(cout, cin, taps)
        w = w.reshape(og, 32, ig, 8, 4, taps).transpose(0, 5, 2, 3, 1, 4)      # og, tap, ig, in / 4, out, in % 4
        blocks = []
        for bias in self.biases:
            block = np.zeros((2, og * 32), '<u4')
            block[0, :cout] = np.ascontiguousarray(self.scale).view(np.uint16)
            block[1, :cout] = bias.astype('<i4').view('<u4')
            block = block.reshape(2, og, 32).transpose(1, 0, 2)
            blocks.append(block.tobytes())
        return w.tobytes() * len(self.biases) + b''.join(blocks)

    def ref(self, x, pad=True):
        """x: integers [c, h, w] -> the stored bytes [copies, cout, h', w'], int64"""
        cout, cin, kh, kw = self.w.shape
        if kh == 3 and pad:
            x = np.pad(x, ((0, 0), (1, 1), (1, 1)))
        c, h, w = x.shape
        s, H, W = self.stride, (h - kh) // self.stride + 1, (w - kw) // self.stride + 1
        cols = np.stack([x[:, dy:dy + s * (H - 1) + 1:s, dx:dx + s * (W - 1) + 1:s]
                         for dy in range(kh) for dx in range(kw)], 1).reshape(c * kh * kw, H * W)
        acc = (self.w.reshape(cout, -1).astype(np.float64) @ cols.astype(np.float64)).reshape(cout, H, W)
        k = self.k[:, None, None]
        return np.stack([np.clip(np.floor((acc + b[:, None, None]) * k), 0, 255) for b in self.biases]).astype(np.int64)


class Net:
    """the backbone in integers: .stem, .blocks [(c1, ds or None, c2, (M, N, shift, offset))], .proj"""

    def __init__(self, meta, arrays, out_range=None):
        """out_range: the last conv's outputs' (lowest, highest), [60] each; None: a wide guess (for calibration)"""
        self.meta = meta

        def conv(name, s_in, s_out=None):
            c = meta['convs'][name]
            return Conv(name, arrays[name + '_w'], arrays[name + '_s'].astype(np.float64),
                        arrays[name + '_b'].astype(np.float64), c['stride'], s_in, s_out or c['scale'], c['zero'])
        self.stem = conv('stem', 1 / 255)
        s, self.blocks, self.scales = self.stem.s_out, [], []
        for b, s_add in zip(meta['blocks'], meta['adds']):
            ds = b + 'ds' in meta['convs']
            s_sh = meta['convs'][b + 'ds']['scale'] if ds else s
            M, N, shift, sh, c2, out = add_scales(s_sh, meta['convs'][b + 'c2']['scale'], s_add, ds)
            c1 = conv(b + 'c1', s)
            c2 = conv(b + 'c2', c1.s_out, c2)
            d = conv(b + 'ds', s, sh) if ds else None
            off = (1 << shift >> 1) - N * c2.zero - (M * d.zero if ds else 0)
            self.blocks.append((c1, d, c2, (M, N, shift, off)))
            s = out
            self.scales.append(s)
        w = arrays['proj_w'].astype(np.float64)
        sw = np.abs(w).reshape(len(w), -1).max(1) / 127
        if out_range is None:
            out_range = np.full(60, -40.0), np.full(60, 40.0)
        lo, hi = (np.asarray(v, np.float64) for v in out_range)
        s_out = (hi - lo) / 255
        self.proj = Conv('proj', np.rint(w / sw[:, None, None, None]).astype(np.int8), sw, arrays['proj_b'], 1, s, s_out,
                         -lo / s_out, COPIES)
        self.gain = s * sw / self.proj.k          # a feature's step, exactly as the FP16 scale makes it
        self.zero = -lo / s_out
        self._scale32 = (self.gain / COPIES).astype(np.float32).reshape(1, 60, 1)
        self._bias32 = ((0.5 / COPIES - self.zero) * self.gain).astype(np.float32).reshape(1, 60, 1)

    def features(self, total):
        """the copies' summed bytes [60, ...] -> features"""
        shape = (60,) + (1,) * (total.ndim - 1)
        return (((total + 0.5) / COPIES - self.zero.reshape(shape)) * self.gain.reshape(shape)).astype(np.float32)

    def ref(self, crop, maps=None):
        """a 96 x 96 u8 crop -> its (60, 4, 4) features, as the DSP makes them but for HMX's rounding (a byte here
        and there one step off). maps: a list that gets each descriptor's map, [c, h, w], in descriptors' order"""
        maps = [] if maps is None else maps
        x = self.stem.ref(np.asarray(crop, np.int64)[None])[0]
        x = x.reshape(32, 48, 2, 48, 2).max((2, 4))
        maps.append(x)
        for c1, ds, c2, (M, N, shift, off) in self.blocks:
            maps.append(c1.ref(x)[0])
            y = maps[-1]
            sh = x
            if ds:
                sh = ds.ref(x)[0]
                maps.append(sh)
            y = c2.ref(y)[0]
            maps.append(y)
            x = np.clip((sh * M + y * N + off) >> shift, 0, 255)
            maps.append(x)
        return self.features(self.proj.ref(x, pad=False).sum(0))


def stem_image(c):
    """the stem's parameters: 4 output groups, the 2 x 2 pixels under a pooled one, over its 4 x 4 input pixels"""
    out = []
    for dy in range(2):
        for dx in range(2):
            w = np.zeros((32, 16, 1, 1), np.int8)
            for y in range(3):
                for x in range(3):
                    w[:, (dy + y) * 4 + dx + x, 0, 0] = c.w[:, 0, y, x]
            d = Conv.__new__(Conv)
            d.w, d.scale, d.biases = w, c.scale, c.biases
            out.append(d.image())
    return b''.join(i[:1024] for i in out) + b''.join(i[1024:] for i in out)


def descriptors(net):
    """-> (rows of 32 words, {window offset: bytes} of parameter images, input offset, output offset)"""
    table_at, rows, images = WIN_LO, [], {}
    at_in = table_at + 64 * 128
    at_out = at_in + INPUT_VECS * 128
    ddr, res = at_out + PLANE * 128, RES_LO          # room for a map: the self-test's check of each descriptor

    def put(image):
        nonlocal ddr, res
        n = len(image) // 128
        res = up16(res)
        if res < PAGE < res + n:
            res = PAGE
        here = ddr, res, n
        images[ddr] = image
        ddr, res = ddr + len(image), res + n
        if ddr > WIN_HI or res > RES_TOP:
            raise ValueError('the parameters do not fit: %d vectors, window 0x%x' % (res - RES_LO, ddr))
        return here

    def row(kind, **kw):
        names = ('kind vin ipitch ig wsi vout opitch og wso h taps st scr lb vpar npar dpar zero n M N shift off').split()
        r = [0] * 32
        r[0] = kind
        for k, v in kw.items():
            r[names.index(k)] = v & 0xffffffff
        rows.append(r)

    def plane(slot, h):
        return PLANES[slot] + up16(h + 2), up16(h * (h + 1) + h + 2)        # base, pitch

    def conv(c, src, dst, h_in, h, tiles):
        (vin, ipitch), (vout, opitch) = plane(src, h_in), plane(dst, h)
        d, v, n = put(c.image())
        ig, og = c.w.shape[1] // 32, c.w.shape[0] // 32
        row(CONV, vin=vin, ipitch=ipitch, ig=ig, wsi=h_in + 1, vout=vout, opitch=opitch, og=og, wso=h + 1, h=h,
            taps=c.w.shape[2] ** 2, st=c.stride, scr=SCRATCH, lb=tiles, vpar=v, npar=n, dpar=d, zero=1)
        return vout, og * opitch

    row(LOAD, vin=INPUT, npar=INPUT_VECS, dpar=at_in)
    d, v, n = put(stem_image(net.stem))
    vout, pitch = plane(0, 48)
    row(STEM, vin=INPUT, ig=1, wsi=49, vout=vout, opitch=pitch, og=1, wso=49, h=48, scr=SCRATCH, vpar=v, npar=n, dpar=d, zero=1)
    x, h = 0, 48
    for c1, ds, c2, (M, N, shift, off) in net.blocks:
        a, b, e = [s for s in range(4) if s != x]
        hi, h = h, h // c1.stride
        tiles = {48: 2, 24: 1}.get(h, 0)
        conv(c1, x, a, hi, h, tiles)
        sh = plane(x, h)[0]
        if ds:
            sh, _ = conv(ds, x, e, hi, h, 2 if h >= 24 else 1)
        vout, vecs = conv(c2, a, b, h, h, tiles)
        row(ADD, vin=sh, vout=vout, n=vecs, M=M, N=N, shift=shift, off=off)
        x = b
    vin, ipitch = plane(x, 6)
    d, v, n = put(net.proj.image())
    row(CONV, vin=vin + 7 + 1, ipitch=ipitch, ig=8, wsi=7, vout=OUTPUT, opitch=16, og=2 * COPIES, wso=4, h=4, taps=9, st=1,
        scr=SCRATCH, lb=0, vpar=v, npar=n, dpar=d)
    row(STORE, vin=OUTPUT, npar=OUTPUT_VECS, dpar=at_out)
    for r in rows:
        if not accepted(r):
            raise ValueError('a descriptor the kernel would reject: %s' % r)
    return rows, images, at_in, at_out


def accepted(r):
    """kernel.c's rs_get"""
    kind, vin, ipitch, ig, wsi, vout, opitch, og, wso, h, taps, st, scr, lb, vpar, npar, dpar, zero, n, M, N, shift = r[:22]
    if any(v > 0xffff for i, v in enumerate(r) if i not in (16, 22)):
        return False
    window = dpar % 128 == 0 and WIN_LO <= dpar <= WIN_HI and npar <= (WIN_HI - dpar) // 128
    if kind in (LOAD, STORE):
        return vin > 0 and npar > 0 and vin + npar <= SPAN and window
    if kind == ADD:
        return vin > 0 and vout > 0 and n > 0 and vin + n <= SPAN and vout + n <= SPAN and M < 128 and N < 128 and \
            M + N <= 128 and shift < 8
    if kind not in (CONV, STEM) or not window:
        return False
    if max(ig, wsi, og, wso, h) > 255 or ig == 0 or not og or not 2 <= wso <= 64 or not h or lb > 3 or \
            max(ipitch, opitch) > SPAN or any(v % 16 for v in (vout, opitch, scr, vpar)) or vpar < RES_LO or \
            vpar < PAGE < vpar + npar or \
            vpar + npar > RES_TOP or not 16 <= vout < SPAN or not scr or vin >= SPAN:
        return False
    T = (h * wso + 15) // 16
    if og > 16 or vout + og * opitch > SPAN or 16 * T > opitch or \
            zero and (vout < wso + 2 or h * wso + wso + 1 > opitch):
        return False
    if kind == STEM:
        return h == 48 and wso == 49 and og == 1 and npar == 40 and vin > 0 and vin + 300 <= SPAN and \
            scr + 4 * 240 <= SPAN and zero == 1
    K, edge = taps * ig, wsi + 1 if taps == 9 else 0
    reach = max(16 * T, (h * wsi + wso) * st)
    return ig <= 8 and taps in (1, 9) and st in (1, 2) and (T + (1 << lb) - 1) >> lb <= 255 and vin >= edge + 1 and \
        vin + (ig - 1) * ipitch + reach + edge <= SPAN and scr + (4 * K * 16 << lb) <= SPAN and \
        npar == og * (8 * K + 2) and zero <= 1


def table(rows):
    return b''.join(struct.pack('<32I', *r) for r in rows)


class Input:
    """up to four crops -> the input's window bytes: 98 rows of 97 words after a zero vector, word = the 4 crops"""

    def __init__(self):
        self.buf = np.zeros(INPUT_VECS * 128, np.uint8)
        self.view = memoryview(self.buf)
        self.img = self.buf[128:128 + 98 * 97 * 4].reshape(98, 97, 4)[1:97, :96]

    def __call__(self, crops):
        n = len(crops)
        for k in range(n):
            c = crops[k]
            self.img[:, :, k] = c if c.shape == (CROP, CROP) else c.reshape(-1)[:CROP * CROP].reshape(CROP, CROP)
        if n < LANES:
            self.img[:, :, n:] = 0
        return self.view


def read(net, raw, n):
    """the output's window bytes -> the first n crops' features, f32 [n, 960]"""
    a = np.frombuffer(raw, np.uint8).reshape(COPIES, 2, 16, 32, LANES)[:, :, :, :, :n]
    if hasattr(net, '_scale32'):
        total = a.sum(axis=0, dtype=np.float32).transpose(3, 0, 2, 1).reshape(n, 64, 16)[:, :60, :]
        return np.ascontiguousarray(total * net._scale32 + net._bias32, dtype=np.float32).reshape(n, -1)
    total = a.astype(np.int32).sum(0).transpose(0, 2, 1, 3).reshape(64, 4, 4, n)[:60]
    return np.ascontiguousarray(net.features(total).transpose(3, 0, 1, 2)).reshape(n, -1)
