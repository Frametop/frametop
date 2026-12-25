"""serve.py --graph QUEST_INT8.npz --uid UID [--link LINK_DIR] [--dir RUN_DIR] [--cpus 2-4]
[--require-root-owned]: ft-npud serving the Quest hand model's image backbone (hands/quest/convert.py's, made from
the wearer's own Quest firmware; nothing of Meta's ships with Frametop) in int8 (kernel.c, plan.py, extract.py's
file). It is app/npud/v30a_serve.py's session (the lease, the seal, HMX power held while a client is connected, the
paced wait, the early answer, the request loop, the teardown) with the model-specific parts replaced. A request is
one pass of the kernel whatever its crop count: its four lanes are the crops.

The client (ft-hands' Quest engine) writes each crop's 96 x 96 bytes at the start of its slot and reads FLOATS f32 a
crop: Meta's features (60, 4, 4), which it feeds to the model's head (fwdpe_*_head.onnx) on the CPU. The heads file
is version 4 (VERSION_FEATURES): its header names the feature shape, the crop and the first 8 bytes of the
backbone's id, so the client can tell its head files come from the same conversion.

The self-test runs four crops alone and then 4, 3, 2 and 1 together, which must be equal bit for bit, and bounds
their features against plan.py's integer reference (HMX rounds a byte here and there one step off it).
INT8_CHECK=1: first every descriptor's map against the reference's, logged.
"""
import argparse
import hashlib
import os
import struct
import sys
import time
from pathlib import Path
from types import SimpleNamespace

import numpy as np

HERE = Path(__file__).resolve().parent
sys.path[:0] = [str(HERE), str(HERE.parents[1] / 'app/npud'), str(HERE.parents[1] / 'app/probe')]
import plan as P                         # noqa: E402
import heads_file                        # noqa: E402
import v30a_io as IO                     # noqa: E402
import v30a_serve as V                   # noqa: E402
from synth_plan import C                 # noqa: E402  (framenpu's _mercury_common)

VERSION_FEATURES = 4
CROP = 96
FEATURES = (60, 4, 4)
FLOATS = int(np.prod(FEATURES))
_HEADS = {}                              # gid -> heads file, for v30a_serve.main

# the self-test's bound: each crop's features against the reference, rms over the reference's rms. HMX puts 2% of a
# layer's bytes one step off it, either way, and the layers after spread that: 0.065 on these crops, 0.02 on real
# ones (as far as either is from the float model). A layer with wrong scales gave 2.1
SELFTEST = 0.12


def pack_heads(gid, backbone_id):
    """a version 4 heads file: the header alone; words 3..5 the feature shape, 6..7 the backbone id's first 8
    bytes, 11 the crop"""
    c, h, w = FEATURES
    ident = struct.unpack('<2I', bytes.fromhex(backbone_id[:16]))
    return struct.pack('<12I', heads_file.MAGIC, VERSION_FEATURES, gid, c, h, w, *ident, 0, 0, 0, CROP)


def selftest_crops():
    """four 96 x 96 u8 crops with a hand-like spread of values (smooth blobs, not noise, like the cameras')"""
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


def load(path):
    meta, arrays = P.load(path)
    net = P.Net(meta, arrays, (arrays['range_lo'], arrays['range_hi']))
    net.sha = hashlib.sha256(Path(path).read_bytes()).digest()
    return net


def job(rows, fixed):
    """rows as v30a_serve's plan of one job"""
    return SimpleNamespace(plan=C.Plan(mode='rs', jobs=[C.Job('rs', 0, len(rows))], table=P.table(rows), table_at=P.WIN_LO,
                                       fixed=fixed, where={}, end=0, ops=[], shape_of={}))


class Served:
    def __init__(self, net, image, chunk=4):
        self.chunk, self.net = P.LANES, net
        self.rows, images, self.at_in, self.at_out = P.descriptors(net)
        self.mp = job(self.rows, images)
        self.input = P.Input()
        h = hashlib.sha256(b'quest-int8' + net.sha + hashlib.sha256(image).digest() + self.mp.plan.table)
        self.gid = struct.unpack('<I', h.digest()[:4])[0]
        _HEADS[self.gid] = pack_heads(self.gid, net.meta['id'])


class Service(V.Service):
    crop_shape = (CROP, CROP)

    def crops(self, runner, crops, done=None):
        s, mem, n = self.s, runner.mem, len(crops)
        t0 = time.perf_counter()
        data = s.input(crops)
        mem[s.at_in:s.at_in + len(data)] = data
        self._phase('stage', t0)
        got = []

        def ready(meta):
            t0 = time.perf_counter()
            outs = P.read(s.net, bytes(mem[s.at_out:s.at_out + P.OUTPUT_VECS * 128]), n)
            got.append((outs, meta['wrapper_ms']))
            self._phase('read', t0)
            if done is not None:
                done(outs, meta['wrapper_ms'])
        t0 = time.perf_counter()
        runner.run(s.mp, 1, ready)
        self._phase('submit', t0)
        if self.phases is not None:
            for k, v in (runner.last_phases or {}).items():
                self.phases['fw.' + k] = self.phases.get('fw.' + k, 0.0) + v
        if not got:
            raise ValueError('a request finished without its answer')
        return got[0]

    def check(self, runner, crops):
        """every descriptor's map, stored by a plan that ends there, against the reference's"""
        s, mem, maps = self.s, runner.mem, [[] for _ in crops]
        for c, m in zip(crops, maps):
            s.net.ref(c, m)
        self.crops(runner, crops)              # the whole plan, so that every parameter image is resident
        at = 0
        for i, r in enumerate(s.rows[1:-2], 1):
            kind, vout, h = r[0], r[5], maps[0][at].shape[1]
            vecs = r[18] if kind == P.ADD else r[6] * r[7]
            store = [0] * 32
            store[0], store[1], store[15], store[16] = P.STORE, vout, vecs, s.at_out
            mp = job(s.rows[:i + 1] + [store], {})
            mem[P.WIN_LO:P.WIN_LO + len(mp.plan.table)] = mp.plan.table
            meta = runner.run(mp, 1)
            raw = np.frombuffer(bytes(mem[s.at_out:s.at_out + vecs * 128]), np.uint8)
            og = maps[0][at].shape[0] // 32
            a = raw.reshape(og, vecs // og, 32, 4)
            body = a[:, :h * (h + 1)].reshape(og, h, h + 1, 32, 4)
            guards = int(np.count_nonzero(body[:, :, h])) + int(np.count_nonzero(a[:, h * (h + 1):]))
            got = body[:, :, :h].transpose(4, 0, 3, 1, 2).reshape(4, og * 32, h, h).astype(np.int64)
            e = got - np.stack([m[at] for m in maps])
            self.log('check %2d kind %d %3d x %2d: off by one %.3f%%, more %.3f%%, worst %d, guards %d, %.2f ms' % (
                i, kind, og * 32, h, 100 * (abs(e) == 1).mean(), 100 * (abs(e) > 1).mean(), abs(e).max(), guards,
                meta['body_ms']))
            at += 1
        mem[P.WIN_LO:P.WIN_LO + len(s.mp.plan.table)] = s.mp.plan.table

    def selftest(self, runner, net, _crops):
        crops = selftest_crops()
        if os.environ.get('INT8_CHECK'):
            self.check(runner, crops)
        alone = np.stack([self.crops(runner, [c])[0][0] for c in crops])
        ref = np.stack([net.ref(c).reshape(-1) for c in crops])
        errs = {'features': float((np.sqrt(((alone - ref) ** 2).mean(1) / (ref ** 2).mean(1))).max())}
        self.log('features against the reference: %.4f' % errs['features'])
        for n in (4, 3, 2, 1):
            got = self.crops(runner, crops[:n])[0]
            if not np.array_equal(got, alone[:n]):
                raise SystemExit('self-test: a %d-crop request differs from the crops alone (%g)' % (
                    n, np.abs(got - alone[:n]).max()))
        if errs['features'] > SELFTEST:
            raise SystemExit('self-test: crops against the reference: %s' % errs)
        return errs


def main(a, log):
    # v30a_serve's session with this model: its loader, plan, self-test, link, output size and heads file (it
    # writes heads_file.pack_float(gid); this one's is version 4, made by Served)
    V.load_model, V.Served, V.Service, V.LINK, IO.FLOATS = load, Served, Service, a.link, FLOATS
    V.heads_file = SimpleNamespace(pack_float=lambda gid: _HEADS[gid])
    log('Quest backbone in int8: %s, link %s' % (a.graph, a.link))
    return V.main(a, log)


if __name__ == '__main__':
    from affinity import pick_cpus
    from realtime import prepare_process
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--graph', type=Path, required=True)
    ap.add_argument('--link', type=Path, default=HERE / 'link')
    ap.add_argument('--uid', type=int, required=True)
    ap.add_argument('--dir', type=Path, default=Path('/run/ft-npud'))
    ap.add_argument('--cpus', default='2-4')
    ap.add_argument('--require-root-owned', action='store_true', help='refuse to serve unless every file loaded '
                    'is root-only all the way up (trust.py)')
    a = ap.parse_args()
    a.det = None
    if os.geteuid() != 0:
        ap.error('root required')
    prepare_process(pick_cpus(a.cpus))
    sys.exit(main(a, lambda m: print(time.strftime('%T ') + m, file=sys.stderr, flush=True)))
