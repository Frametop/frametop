"""serve.py --graph QUEST_INT8.npz --uid UID [--link LINK_DIR] [--dir RUN_DIR] [--cpus 2-4]
[--require-root-owned]: ft-npud serving the Quest hand model's image backbone in int8 (kernel.c, plan.py, extract.py's
file), for the same client as ../quest_serve.py, whose session it is (v30a_serve's). A request is one pass of the
kernel whatever its crop count: its four lanes are the crops.

The self-test runs four crops alone and then 4, 3, 2 and 1 together, which must be equal bit for bit, and bounds
their features against plan.py's integer reference (HMX rounds a byte here and there one step off it).
INT8_CHECK=1: first every descriptor's map against the reference's, logged.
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
sys.path[:0] = [str(HERE), str(HERE.parent), str(HERE.parents[1] / 'app/npud')]
import plan as P                         # noqa: E402
import quest_serve as Q                  # noqa: E402
import v30a_io as IO                     # noqa: E402
import v30a_serve as V                   # noqa: E402
from quest_plan import C                 # noqa: E402

# the self-test's bound: each crop's features against the reference, rms over the reference's rms. HMX puts 2% of a
# layer's bytes one step off it, either way, and the layers after spread that: 0.065 on these crops, 0.02 on real
# ones (as far as either is from the float model). A layer with wrong scales gave 2.1
SELFTEST = 0.12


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
        Q._HEADS[self.gid] = Q.pack_heads(self.gid, net.meta['id'])


class Service(V.Service):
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
        crops = Q.selftest_crops()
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
    import v30a_device                   # noqa: F401  (framenpu on sys.path)
    import framenpu.mercury_runtime as R
    metadata = R._segment_metadata

    def checked(output, *rest, **kw):
        """a request that completed with metadata to refuse failed, but the session is sound: an ordinary error, so
        that the teardown retires the image"""
        try:
            return metadata(output, *rest, **kw)
        except R.RecoveryRequired as e:
            words = struct.unpack('<256I', output)
            raise RuntimeError('%s: refused descriptor %d, worker failure %d, words %s' % (
                e, words[3] - 1, words[4], [(i, w) for i, w in enumerate(words) if w]))
    R._segment_metadata = checked
    import hardware_teacher_link as HL
    complete = HL.linked_completion

    def completion(result, *rest, **kw):
        try:
            return complete(result, *rest, **kw)
        except Exception:
            for row in result.workers:     # 2 status (2: a fault), 3 its SSR (cause in the low byte), 4 pc, 5 address
                log('worker ' + ' '.join('%x' % w for w in row))
            log('output ' + ' '.join('%x' % w for w in struct.unpack_from('<16I', result.output)) + ' ticks %s' %
                (struct.unpack_from('<48I', result.output, 384),))
            raise
    HL.linked_completion = completion
    V.load_model, V.Served, V.Service, V.LINK, IO.FLOATS = load, Served, Service, a.link, Q.FLOATS
    V.heads_file = SimpleNamespace(pack_float=lambda gid: Q._HEADS[gid])
    log('Quest backbone in int8: %s, link %s' % (a.graph, a.link))
    return V.main(a, log)


if __name__ == '__main__':
    from affinity import pick_cpus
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
    libc = ctypes.CDLL(None, use_errno=True)
    libc.prctl(29, 1000, 0, 0, 0)
    if libc.mlockall(3) != 0:             # as ../quest_serve.py: a page read back mid-job can miss the DSP's window
        print('mlockall: %s' % os.strerror(ctypes.get_errno()), file=sys.stderr, flush=True)
    if os.geteuid() != 0:
        ap.error('root required')
    cpus = pick_cpus(a.cpus)
    if cpus:
        os.sched_setaffinity(0, cpus)
    sys.exit(main(a, lambda m: print(time.strftime('%T ') + m, file=sys.stderr, flush=True)))
