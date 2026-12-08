"""quest_serve.py --graph QUEST_BACKBONE.npz --uid UID [--dir RUN_DIR] [--link LINK_DIR] [--cpus 2-4]
[--require-root-owned]: ft-npud serving the Quest hand model's image backbone (hands/quest/convert.py's
quest_backbone.npz, made from the wearer's own Quest firmware; nothing of Meta's ships with Frametop).

It is app/npud/v30a_serve.py's session unchanged (the lease, the seal, HMX power held, the paced wait, the early
answer, the request loop, the teardown), with the model-specific parts replaced, as app/npud/hnet_serve.py does:

  the graph file   quest_backbone.npz: its ops and float weights; quest_plan.py quantizes and plans them
  the link         the quest kernel (build_link.py: plain ReLU clips, int8 parameter images expanded on the DSP),
                   built once and committed as link/ (it holds no weights; npu/build.sh copies it into the tree)
  Served           quest_plan.plan, a crop's 96 x 96 pixels staged as FP16 (value / 255) into the window, the
                   last 3x3's 60 x 6 x 6 map read back and its 4 x 4 inside returned
  the self-test    four crops alone against the host reference (quest_plan.reference), inside SELFTEST, then
                   4-, 3-, 2- and 1-crop requests bit-equal to the crops alone

The client (ft-hands' Quest engine) writes each crop's 96 x 96 bytes at the start of its slot and reads FLOATS
f32 a crop: Meta's features (60, 4, 4), which it feeds to the model's head (fwdpe_*_head.onnx) on the CPU. The
heads file is version 4 (VERSION_FEATURES): its header names the feature shape, the crop and the first 8 bytes of
the backbone's id, so the client can tell its head files come from the same conversion.
"""
import argparse
import ctypes
import hashlib
import os
import struct
import sys
import time
from pathlib import Path
from types import SimpleNamespace

import numpy as np

HERE = Path(__file__).resolve().parent
NPUD = HERE.parent / 'app/npud'
sys.path[:0] = [str(HERE), str(NPUD)]
import quest_plan as Q                   # noqa: E402  (puts app/probe on sys.path)
import heads_file                        # noqa: E402
import transport                         # noqa: E402
import v30a_io as IO                     # noqa: E402
import v30a_serve as V                   # noqa: E402
from synth_plan import C                 # noqa: E402  (framenpu's _mercury_common)

LINK = HERE / 'link'                     # build_link.py's output, committed; --link names another
VERSION_FEATURES = 4
CROP = 96
FEATURES = (60, 4, 4)
FLOATS = int(np.prod(FEATURES))
# the self-test's bound: crop k's features against the host reference (FP16 accumulation order differs), as a
# fraction of the reference's largest feature
SELFTEST = {'features': 0.02}
_HEADS = {}                              # gid -> heads file, for v30a_serve.main
LUT = (np.arange(256, dtype=np.float32) / 255).astype('<f2')


def load(path):
    """-> the planner's graph of a quest_backbone.npz (quest_plan.graph), with its file's id"""
    meta, weights = Q.load(path)
    feats = tuple(meta['features'])
    if (meta['crop'] != CROP or len(feats) != 3 or any(d < 1 for d in feats) or feats[0] % 2
            or int(np.prod(feats)) * 4 > transport.OUT_BYTES):
        raise SystemExit('%s: unsupported features %s at crop %s (slot limit %d bytes)' % (
            path, meta['features'], meta['crop'], transport.OUT_BYTES))
    return Q.graph(meta, weights)


def pack_heads(gid, backbone_id, features=FEATURES):
    """a version 4 heads file: the header alone; words 3..5 the feature shape, 6..7 the backbone id's first 8
    bytes, 11 the crop"""
    c, h, w = features
    ident = struct.unpack('<2I', bytes.fromhex(backbone_id[:16]))
    return struct.pack('<12I', heads_file.MAGIC, VERSION_FEATURES, gid, c, h, w, *ident, 0, 0, 0, CROP)


class Stem:
    """a u8 crop (its slot's first 96 x 96 bytes) -> the input tensor's window bytes (the crop and a zero
    channel, one FP16 pair a position)"""

    def __init__(self, grid):
        idx, _ = C._grid_index(grid.w, grid.h)
        self.halves = 2 * np.asarray(idx)               # the crop is half 0 of each position's word
        self.nbytes = grid.tensor_bytes(2)
        self.buf = np.zeros(self.nbytes // 2, '<f2')

    def __call__(self, crop):
        crop = np.ascontiguousarray(crop).reshape(-1)
        if crop.dtype != np.uint8 or crop.size < CROP * CROP:
            raise ValueError('a crop of %s %s' % (crop.shape, crop.dtype))
        self.buf[self.halves] = LUT[crop[:CROP * CROP]]
        return self.buf.tobytes()


class Final:
    """the final conv's stored map -> (f32 [floats], 0), one gather. The kernel's 3x3 (kind 8) leaves values in
    its output's padding lanes, which no reader of a map sees, so there is no stray check (as hnet_serve's):
    stray stays 0, for v30a_serve's interface and the self-test's log."""

    def __init__(self, grid, features=FEATURES):
        # the plan stores compactly (synth_plan.OPTS compact: v30a_layout.read_compact): each pair's nj blocks.
        # Which stored half each feature is, found once by reading back halves that hold their own index
        # (two passes, each part exact in FP16), so a request is one gather
        self.features = tuple(features)
        self.floats = int(np.prod(self.features))
        self.grid, self.pairs, self.stray = grid, self.features[0] // 2, 0
        self.nbytes = self.pairs * grid.nj * 128
        n = self.nbytes // 2
        self.idx = (self._where(np.arange(n) % 1024) + 1024 * self._where(np.arange(n) // 1024)).astype(np.intp)
        if sorted(set(self.idx.tolist())) != sorted(self.idx.tolist()) or self.idx.size != self.floats:
            raise ValueError('the feature map does not read back one stored half a feature')

    def _where(self, halves):
        g, full = self.grid, np.zeros((self.pairs, self.grid.nbin, 128), np.uint8)
        full[:, g.blk0:g.blk0 + g.nj] = halves.astype('<f2').view(np.uint8).reshape(self.pairs, g.nj, 128)
        t, _ = g.from_bytes(full.tobytes(), self.features[0])
        return np.rint(Q.features(t, self.features).astype(np.float64)).reshape(-1)

    def __call__(self, raw):
        if len(raw) != self.nbytes:
            raise ValueError('a feature map of %d bytes' % len(raw))
        return np.frombuffer(raw, '<f2')[self.idx].astype(np.float32), 0


class Served:
    """v30a_serve.Served's fields for the Quest backbone"""

    def __init__(self, model, image, chunk=V.CHUNK):
        self.chunk = chunk
        self.features = tuple(model.meta['features'])
        self.floats = int(np.prod(self.features))
        IO.FLOATS = self.floats
        C.MAX_CROPS = chunk
        if chunk > Q.MAX_CROPS:
            raise SystemExit('quest link: %d crops a job, the plan holds %d' % (chunk, Q.MAX_CROPS))
        self.mp = mp = Q.plan(model, chunk)       # raises if the kernel would reject a descriptor
        if list(mp.external) != [Q.X] or list(mp.host_parts) or mp.plan.max_crops != chunk:
            raise SystemExit('quest plan: inputs %s, host parts %s, %d crops a job' % (
                mp.external, mp.host_parts, mp.plan.max_crops))
        self.stem, self.final = Stem(mp.grid(Q.X)), Final(mp.grid(model.final), self.features)
        self.stem_at = [mp.crop(k).where[Q.X] for k in range(chunk)]
        self.final_at = [mp.crop(k).where[model.final] for k in range(chunk)]
        h = hashlib.sha256(b'quest' + model.meta['id'].encode() + hashlib.sha256(image).digest() + mp.plan.table)
        self.gid = struct.unpack('<I', h.digest()[:4])[0]
        _HEADS[self.gid] = pack_heads(self.gid, model.meta['id'], self.features)


def selftest_crops():
    """four 96 x 96 u8 crops with a hand-like spread of values (smooth blobs, not noise: the reference's FP16
    rounding is the device's only on inputs like the cameras')"""
    rng = np.random.default_rng(5)
    yy, xx = np.mgrid[0:CROP, 0:CROP] / CROP
    out = []
    for _ in range(4):
        img = np.zeros((CROP, CROP))
        for _ in range(6):
            cy, cx, r, a = rng.uniform(0.2, 0.8), rng.uniform(0.2, 0.8), rng.uniform(0.05, 0.25), rng.uniform(0.2, 0.8)
            img += a * np.exp(-((yy - cy) ** 2 + (xx - cx) ** 2) / (2 * r * r))
        img += rng.normal(0, 0.02, img.shape)
        out.append(np.rint(255 * img.clip(0, 1)).astype(np.uint8))
    return out


class Service(V.Service):
    def selftest(self, runner, model, _crops):
        crops = selftest_crops()
        alone = np.stack([self.crops(runner, [c])[0][0] for c in crops])
        worst = 0.0
        for k, c in enumerate(crops):
            ref = Q.features(Q.reference(model, Q.stage_input(LUT[c].astype(np.float32))), self.s.features).reshape(-1)
            worst = max(worst, float(np.abs(alone[k] - ref).max() / max(np.abs(ref).max(), 1e-6)))
        errs = {'features': worst, 'padding_halves': self.s.final.stray}
        if worst > SELFTEST['features']:
            raise SystemExit('self-test: crops against the host reference: %s' % errs)
        for n in (4, 3, 2, 1):
            got = self.crops(runner, crops[:n])[0]
            if not np.array_equal(got.view(np.uint32), alone[:n].view(np.uint32)):
                raise SystemExit('self-test: a %d-crop request differs from the crops alone' % n)
        return errs


def main(a, log):
    # v30a_serve's session with this model: its loader, plan, self-test, link, output size and heads file (it
    # writes heads_file.pack_float(gid); this one's is version 4, made by Served)
    V.load_model, V.Served, V.Service, V.LINK, IO.FLOATS = load, Served, Service, a.link, FLOATS
    V.heads_file = SimpleNamespace(pack_float=lambda gid: _HEADS[gid])
    log('Quest backbone: %s, link %s' % (a.graph, a.link))
    return V.main(a, log)


if __name__ == '__main__':
    from affinity import pick_cpus
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--graph', type=Path, required=True)
    ap.add_argument('--link', type=Path, default=LINK)
    ap.add_argument('--uid', type=int, required=True)
    ap.add_argument('--dir', type=Path, default=Path('/run/ft-npud'))
    ap.add_argument('--cpus', default='2-4')
    ap.add_argument('--require-root-owned', action='store_true', help='refuse to serve unless every file loaded '
                    'is root-only all the way up (trust.py)')
    a = ap.parse_args()
    a.det = None
    libc = ctypes.CDLL(None, use_errno=True)
    libc.prctl(29, 1000, 0, 0, 0)   # PR_SET_TIMERSLACK, 1 us (as ft_npud.py)
    # all its pages kept in RAM, code included: a page read back from disk mid-job can miss the DSP's 40 ms
    # completion window (the unit's MemorySwapMax=0 covers only what would be swapped)
    if libc.mlockall(3) != 0:                                     # MCL_CURRENT | MCL_FUTURE
        print('mlockall: %s' % os.strerror(ctypes.get_errno()), file=sys.stderr, flush=True)
    if os.geteuid() != 0:
        ap.error('root required')
    cpus = pick_cpus(a.cpus)
    if cpus:
        os.sched_setaffinity(0, cpus)
    sys.exit(main(a, lambda m: print(time.strftime('%T ') + m, file=sys.stderr, flush=True)))
