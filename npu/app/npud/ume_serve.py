"""ume_serve.py: UmeTrack split crop-encoder daemon speaking the UME1 protocol (ft-npud-ume.sock).

Runs UmeTrack Stages 0-3 (408.7M / 484.9M MACs = 84.3% of the 96x96 encoder) on Steam Frame's
Hexagon v75 HMX FP16 resident kernel (spikes/hmx/link/teacher_link.bin, zero DSP kernel changes).

Output modes (--mode):
  stage3 (default)  Returns [N, 128, 12, 12] float32 Stage-3 features directly (zero Python Stage 4
                    compute; early-answer publishes before DSP acknowledge so C++ ORT in ft-hands-ume
                    finishes Stage 4 + 1x1 projection in ~0.8 ms 1-hand / ~1.5 ms 2-hand in parallel).
  full              Finishes Stage 4 + 1x1 projection in Python numpy and returns [N, 72, 6, 6].

Client contract (matches hands/umeframe/backends/umetrack/crop_encoder.cpp NpuCropEncoder):
  socket    <dir>/ft-npud-ume.sock, AF_UNIX SOCK_SEQPACKET, mode 0600, peer-UID verified.
            On connect: 1 byte HELLO (0x01) + sealed memfd via SCM_RIGHTS, or BUSY (0x02).
  memory    sealed memfd (F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_SEAL):
              0..4095       header: <4I3fI (magic "UME1", C, HW, 4, dsp_ms, stage4_ms, total_ms, frames)
              4096..40959   4 crop slots of 96x96 uint8 (0..255)
              40960..       4 output slots of C*HW*HW float32 (stage3: 73,728 B/crop; full: 10,368 B/crop)
  request   1 byte n in 1..4; reply 1 byte OK (0x00) once outputs are written, or BAD (0x01).
"""
import argparse
import ctypes
import fcntl
import mmap
import os
import select
import signal
import socket
import struct
import sys
import time
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
PROBE = HERE.parent / 'probe'
HMX = HERE.parent / 'spikes/hmx'
for p in (HERE, PROBE, HMX):
    if str(p) not in sys.path:
        sys.path.insert(0, str(p))

import ume_plan as UP  # noqa: E402

F_ADD_SEALS = getattr(fcntl, 'F_ADD_SEALS', 1033)
F_SEAL_SEAL = getattr(fcntl, 'F_SEAL_SEAL', 0x1)
F_SEAL_SHRINK = getattr(fcntl, 'F_SEAL_SHRINK', 0x2)
F_SEAL_GROW = getattr(fcntl, 'F_SEAL_GROW', 0x4)

MAGIC = 0x554D4531  # "UME1" (matches NpuCropEncoder::kMagic)
MAX_CROPS = 4
CROP_BYTES = UP.CROP_SIZE * UP.CROP_SIZE  # 9216
CROPS_OFF = 4096
OUTS_OFF = CROPS_OFF + MAX_CROPS * CROP_BYTES  # 40960

STAGE3_CHANNELS, STAGE3_HW = 128, 12
FULL_CHANNELS, FULL_HW = UP.FEAT_CHANNELS, UP.FEAT_HW  # 72, 6

# Legacy full-mode constants kept for existing callers/tests.
OUT_FLOATS = FULL_CHANNELS * FULL_HW * FULL_HW  # 2592
OUT_BYTES = OUT_FLOATS * 4  # 10368
SHM_BYTES = (OUTS_OFF + MAX_CROPS * OUT_BYTES + 4095) // 4096 * 4096

HDR = struct.Struct('<4I3fI')
HELLO, BUSY, OK, BAD = b'\x01', b'\x02', b'\x00', b'\x01'

SELFTEST_STAGE3_MAX = 0.05  # FP16 HMX vs FP16 host ref bound (accumulation order differs)
SELFTEST_FEATS_MAX = 0.05


def mode_dims(mode):
    if mode == 'stage3':
        return STAGE3_CHANNELS, STAGE3_HW
    if mode == 'full':
        return FULL_CHANNELS, FULL_HW
    raise ValueError(f'unknown mode: {mode!r}')


def shm_bytes_for(channels, hw):
    out_bytes = channels * hw * hw * 4
    return (OUTS_OFF + MAX_CROPS * out_bytes + 4095) // 4096 * 4096


class Stop(Exception):
    pass


class UmeMemory:
    """Sealed memfd holding header, 4 u8 crop slots, and 4 f32 feature slots."""

    def __init__(self, channels=STAGE3_CHANNELS, hw=STAGE3_HW, size=None):
        self.channels = int(channels)
        self.hw = int(hw)
        self.out_bytes = self.channels * self.hw * self.hw * 4
        self.size = shm_bytes_for(self.channels, self.hw) if size is None else int(size)
        self.fd = os.memfd_create('ft-npud-ume', os.MFD_CLOEXEC | os.MFD_ALLOW_SEALING)
        os.ftruncate(self.fd, self.size)
        fcntl.fcntl(self.fd, F_ADD_SEALS, F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_SEAL)
        self.map = mmap.mmap(self.fd, self.size)
        self.write_header(0.0, 0.0, 0.0, 0)

    def write_header(self, dsp_ms, stage4_ms, total_ms, frames):
        HDR.pack_into(self.map, 0, MAGIC, self.channels, self.hw, MAX_CROPS,
                      float(dsp_ms), float(stage4_ms), float(total_ms), int(frames))

    def close(self):
        if self.map is not None:
            self.map.close()
            self.map = None
        if self.fd >= 0:
            os.close(self.fd)
            self.fd = -1


class UmeServer:
    """Single-client SOCK_SEQPACKET doorbell matching NpuCropEncoder (crop_encoder.cpp)."""

    def __init__(self, path, uid, memory, chown_socket=True):
        self.path = Path(path)
        self.uid = uid
        self.memory = memory
        self.conn = None
        self.rejected = 0
        if self.path.exists() or self.path.is_symlink():
            self.path.unlink()
        self.srv = socket.socket(socket.AF_UNIX, socket.SOCK_SEQPACKET | socket.SOCK_CLOEXEC)
        old = os.umask(0o177)
        try:
            self.srv.bind(str(self.path))
        finally:
            os.umask(old)
        if chown_socket and os.geteuid() == 0:
            os.chown(self.path, uid, -1, follow_symlinks=False)

    def listen(self):
        self.srv.listen(4)

    def _peer_ok(self, c):
        return struct.unpack('3i', c.getsockopt(socket.SOL_SOCKET, socket.SO_PEERCRED, 12))[1] == self.uid

    @staticmethod
    def _send(c, b, fds=()):
        try:
            if fds:
                c.sendmsg([b], [(socket.SOL_SOCKET, socket.SCM_RIGHTS, struct.pack('%di' % len(fds), *fds))],
                          socket.MSG_DONTWAIT)
            else:
                c.send(b, socket.MSG_DONTWAIT)
            return True
        except OSError:
            return False

    def _accept(self):
        c, _ = self.srv.accept()
        if not self._peer_ok(c) or self.conn is not None:
            if self._peer_ok(c):
                self._send(c, BUSY)
            self.rejected += 1
            c.close()
            return False
        if not self._send(c, HELLO, (self.memory.fd,)):
            c.close()
            return False
        self.conn = c
        return True

    def wait(self, timeout=None):
        while True:
            watch = [self.srv] + ([self.conn] if self.conn is not None else [])
            ready, _, _ = select.select(watch, [], [], timeout)
            if not ready:
                return 'timeout', None
            if self.conn is not None and self.conn in ready:
                try:
                    b = self.conn.recv(16)
                except OSError:
                    b = b''
                if b:
                    if self.srv in ready:
                        self._accept()
                    return 'request', b
                self.drop()
                return 'left', None
            if self.srv in ready and self._accept():
                return 'joined', None

    def reply(self, b):
        if self.conn is not None and self._send(self.conn, b):
            return True
        self.drop()
        return False

    def drop(self):
        if self.conn is not None:
            self.conn.close()
            self.conn = None

    def close(self):
        self.drop()
        self.srv.close()
        if self.path.exists():
            self.path.unlink()


class HostBackend:
    """Offline host-reference backend (validates HMX plan at init; runs FP16 ref + optional Stage 4)."""

    def __init__(self, model, chunk=4, mode='stage3'):
        self.model = model
        self.mode = mode
        self.channels, self.hw = mode_dims(mode)
        self.mp = UP.plan(model, batch=chunk)

    def encode(self, crops_u8, done=None):
        t0 = time.perf_counter()
        s3 = np.stack([UP.reference_stage0_3(self.model, c.astype(np.float32) / 255.0) for c in crops_u8], axis=0)
        t1 = time.perf_counter()
        if self.mode == 'stage3':
            out, s4_ms = s3, 0.0
        else:
            out = self.model.stage4(s3)
            s4_ms = (time.perf_counter() - t1) * 1e3
        dsp_ms = (t1 - t0) * 1e3
        if done is not None:
            done(out, dsp_ms, s4_ms)
        return out, dsp_ms, s4_ms


class DeviceBackend:
    """Real Hexagon v75 HMX backend using Frametop's shipped spikes/hmx/link/teacher_link.bin."""

    def __init__(self, model, mp, runner, chunk, mode='stage3'):
        import v30a_layout as L
        from framenpu import _mercury_common as C
        self.model = model
        self.mp = mp
        self.runner = runner
        self.chunk = chunk
        self.mode = mode
        self.channels, self.hw = mode_dims(mode)
        self.L = L
        self.stem_at = [mp.crop(k).where[UP.STEM_COLS] for k in range(chunk)]
        self.final_at = [mp.crop(k).where[mp.final] for k in range(chunk)]
        self.fg = mp.grid(mp.final)
        self.fc = mp.shape[mp.final][0]
        self.final_nbytes = (self.fc // 2) * self.fg.nj * 128

        # Precomputed scatter/gather tables (like probe/host_fast.py): ~0.34 ms/crop total host I/O.
        self._lut = (np.arange(256, dtype=np.float32) * (1.0 / 255.0)).astype('<f2').view('<u2')
        g_in = mp.grid(UP.STEM_COLS)
        idx_in, _ = C._grid_index(g_in.w, g_in.h)
        ch9 = np.arange(9)[:, None]
        p = np.arange(UP.CROP_SIZE * UP.CROP_SIZE)[None, :]
        y, x = p // UP.CROP_SIZE, p % UP.CROP_SIZE
        self._src_in = ((y + ch9 // 3) * (UP.CROP_SIZE + 2) + (x + ch9 % 3)).reshape(-1)
        self._dst_in = (((ch9 // 2) * g_in.nbin * 32 + idx_in[p]) * 2 + ch9 % 2).reshape(-1)
        self._pad_buf = np.zeros((UP.CROP_SIZE + 2, UP.CROP_SIZE + 2), '<u2')
        self._in_buf = np.zeros(5 * g_in.nbin * 64, '<u2')

        self._nraw = (self.fc // 2) * self.fg.nj * 64
        codes = np.arange(self._nraw)
        lo = self._through(codes % 1024 + 1)
        hi = self._through(codes // 1024 + 1)
        self._ridx = ((lo - 1) + 1024 * (hi - 1)).astype(np.intp)

    def _through(self, values):
        raw = values.astype('<f2').tobytes()
        got, _ = self.L.read_compact(self.mp.crop(0), lambda _at, n: raw[:n], self.mp.final)
        return np.rint(got).astype(np.int64)

    def _stage_crop(self, mem, k, crop_u8):
        self._pad_buf[1:-1, 1:-1] = self._lut[crop_u8]
        self._in_buf[self._dst_in] = self._pad_buf.reshape(-1)[self._src_in]
        b = self._in_buf.tobytes()
        a = self.stem_at[k]
        mem[a: a + len(b)] = b

    def _read_chunk(self, mem, s3, at, m, meta, check_stray):
        if meta['overflow_lanes']:
            raise ValueError('FP16 overflow in %d lanes' % meta['overflow_lanes'])
        for k in range(m):
            a = self.final_at[k]
            raw = bytes(mem[a: a + self.final_nbytes])
            if check_stray:
                got, stray = self.L.read_compact(self.mp.crop(k), lambda _off, _sz, r=raw: r, self.mp.final)
                if stray:
                    raise ValueError('crop %d: %d stray padding halves' % (at + k, stray))
                s3[at + k] = got.astype(np.float32)
            else:
                s3[at + k] = np.frombuffer(raw, '<f2')[self._ridx]

    def _stage3_dsp(self, crops_u8, check_stray=False, on_last=None):
        mem = self.runner.mem
        n = len(crops_u8)
        s3 = np.empty((n, self.fc, self.fg.h, self.fg.w), np.float32)
        dsp_ms = [0.0]
        for at in range(0, n, self.chunk):
            m = min(self.chunk, n - at)
            for k in range(m):
                self._stage_crop(mem, k, crops_u8[at + k])
            last = (at + m == n)
            got = []

            def ready(meta, at=at, m=m):
                self._read_chunk(mem, s3, at, m, meta, check_stray)
                dsp_ms[0] += meta['wrapper_ms']
                got.append(True)
                if on_last is not None:
                    on_last(s3, dsp_ms[0])

            meta = self.runner.run(self.mp, m, ready if (last and on_last is not None) else None)
            if not (last and on_last is not None):
                self._read_chunk(mem, s3, at, m, meta, check_stray)
                dsp_ms[0] += meta['wrapper_ms']
            elif not got:
                raise ValueError('DSP job finished without early answer')
        return s3, dsp_ms[0]

    def encode(self, crops_u8, done=None):
        if self.mode == 'stage3':
            # Early answer fires inside completion validator before DSP acknowledge,
            # letting C++ ORT Stage 4 overlap with DSP ack (~0.8 ms saved per frame).
            on_last = (lambda s3, dsp: done(s3, dsp, 0.0)) if done is not None else None
            s3, dsp_ms = self._stage3_dsp(crops_u8, check_stray=False, on_last=on_last)
            return s3, dsp_ms, 0.0
        s3, dsp_ms = self._stage3_dsp(crops_u8, check_stray=False)
        t0 = time.perf_counter()
        feats = self.model.stage4(s3)
        stage4_ms = (time.perf_counter() - t0) * 1e3
        if done is not None:
            done(feats, dsp_ms, stage4_ms)
        return feats, dsp_ms, stage4_ms

    def selftest(self):
        rng = np.random.default_rng(5)
        crops = list(rng.integers(0, 256, (4, UP.CROP_SIZE, UP.CROP_SIZE), dtype=np.uint8))
        alone_s3, _ = zip(*[self._stage3_dsp([c], check_stray=True) for c in crops])
        alone_s3 = np.concatenate(alone_s3, axis=0)
        ref0 = UP.reference_stage0_3(self.model, crops[0].astype(np.float32) / 255.0)
        err_s3 = float(np.abs(alone_s3[0] - ref0).max())
        if err_s3 > SELFTEST_STAGE3_MAX:
            raise SystemExit(f'self-test: crop 0 stage3 max diff {err_s3:.4f} > {SELFTEST_STAGE3_MAX}')
        for n in (4, 3, 2, 1):
            got, _ = self._stage3_dsp(crops[:n], check_stray=False)
            if not np.array_equal(got.view(np.uint32), alone_s3[:n].view(np.uint32)):
                raise SystemExit(f'self-test: {n}-crop replay differs from single crops')
        s3_2, dsp_ms = self._stage3_dsp(crops[:2], check_stray=False)
        feats_dsp = self.model.stage4(s3_2)
        feats_ref = UP.reference_full(self.model, crops[:2])
        err_f = float(np.abs(feats_dsp - feats_ref).max())
        if err_f > SELFTEST_FEATS_MAX:
            raise SystemExit(f'self-test: 2-crop feats max diff {err_f:.4f} > {SELFTEST_FEATS_MAX}')
        return {'stage3_max': err_s3, 'feats_max': err_f, 'dsp_2crop_ms': dsp_ms}


class UmeService:
    """Serves UME1 requests on UmeServer using either HostBackend or DeviceBackend."""

    def __init__(self, server, memory, backend, log):
        self.server = server
        self.memory = memory
        self.backend = backend
        self.log = log
        self.stats = {'frames': 0, 'errors': 0}
        self.idle = False
        self.stopping = False

    def install_signals(self):
        signal.signal(signal.SIGTERM, self._on_signal)
        signal.signal(signal.SIGINT, self._on_signal)

    def _on_signal(self, *_):
        self.stopping = True
        if self.idle:
            raise Stop()

    def serve_once(self, timeout=None):
        """Process one event; returns False on Stop or timeout."""
        self.idle = True
        try:
            if self.stopping:
                raise Stop()
            ev, b = self.server.wait(timeout=timeout)
        finally:
            self.idle = False
        if ev == 'timeout':
            return False
        if ev == 'joined':
            self.log('client connected')
            return True
        if ev == 'left':
            self.log('client left')
            return True
        if len(b) != 1 or not (1 <= b[0] <= MAX_CROPS):
            self.stats['errors'] += 1
            self.server.reply(BAD)
            return True
        n = b[0]
        t0 = time.perf_counter()
        crops = [
            np.frombuffer(
                self.memory.map[CROPS_OFF + k * CROP_BYTES: CROPS_OFF + (k + 1) * CROP_BYTES],
                np.uint8,
            ).reshape(UP.CROP_SIZE, UP.CROP_SIZE).copy()
            for k in range(n)
        ]
        answer = {}

        def done(out, dsp_ms, s4_ms):
            raw = np.ascontiguousarray(out, np.float32).tobytes()
            self.memory.map[OUTS_OFF: OUTS_OFF + len(raw)] = raw
            self.stats['frames'] += 1
            total_ms = (time.perf_counter() - t0) * 1e3
            self.memory.write_header(dsp_ms, s4_ms, total_ms, self.stats['frames'])
            answer['sent'] = self.server.reply(OK)

        try:
            self.backend.encode(crops, done=done)
        except ValueError as e:
            self.stats['errors'] += 1
            self.log(f'request refused: {e}')
            if 'sent' not in answer:
                self.server.reply(BAD)
            return True
        return True

    def serve(self):
        self.server.listen()
        while True:
            self.serve_once()


def _serve_device(a, model, log):
    import v30a_device as D
    import v30a_serve as V
    from framenpu import Device, RecoveryRequired
    from framenpu import _mercury_common as C
    from framenpu.errors import DeviceBusy
    from framenpu.resident_gemm import RECORD, _lease
    from framenpu.resident_landmark import ARENA_END, ARENA_START, CONTROL
    from hardware_hmx import PowerSnapshot, audited_device
    from hardware_resident import settled_health
    from instrument import Pace
    from trust import loaded_files, run_dir_untrusted, untrusted

    HL = D.HL
    loader, image, record = HL.load_link(V.LINK)
    chunk = record.get('max_crops', V.CHUNK)
    mp = UP.plan(model, batch=chunk)
    s = UP.summary(model, mp)
    ch, hw = mode_dims(a.mode)
    log(f'umetrack HMX ({a.mode}, {ch}x{hw}x{hw}): {s["descriptors"]} descs, VTCM {s["vtcm_pct"]}%, '
        f'resident {s["resident_pct"]}%, NPU {s["npu_mac_share_pct"]}% MACs, chunk {chunk}')

    if a.require_root_owned:
        extra = [V.LINK / n for n in V.LINK_FILES] + ([a.graph] if a.graph else [])
        bad = untrusted(loaded_files(extra))
        if bad:
            raise SystemExit('ume_serve: untrusted files: ' + '; '.join(bad))
    bad = run_dir_untrusted(a.dir)
    if bad:
        raise SystemExit(f'ume_serve: {a.dir} must be root-only: ' + '; '.join(bad))
    run_dir = Path(os.path.realpath(a.dir))
    sock_path = run_dir / 'ft-npud-ume.sock'
    try:
        lease = _lease()
    except DeviceBusy:
        raise SystemExit(f'ume_serve: another process holds the NPU; {sock_path} untouched')

    memory = UmeMemory(channels=ch, hw=hw)
    server = None
    svc = None
    try:
        run_dir.mkdir(mode=0o755, exist_ok=True)
        server = UmeServer(sock_path, a.uid, memory)
        Runner = V.runner_class()
        with PowerSnapshot() as power:
            baseline = power.read()
            settled_health(power, baseline)
            with Device() as observer:
                mem = observer._transport.memory
                if bytes(mem[CONTROL: CONTROL + 8]) == RECORD:
                    raise SystemExit('resident refusal record present')
                before = bytes(mem[ARENA_START: ARENA_END])
            window = before[C.WIN_LO - ARENA_START: C.WIN_HI_WIDE - ARENA_START]
            reservation = before[HL.CODE - ARENA_START: HL.CODE + HL.CODE_BYTES - ARENA_START]
            unsafe, retired = False, True
            audits = {'restored_jobs': 0, 'restored_hmx_jobs': 0}
            try:
                with audited_device(power, audits)(dispatch='direct') as dev:
                    runner = Runner(dev, dev._transport.memory, loader, image)
                    runner.mem[C.WIN_LO: C.WIN_HI_WIDE] = bytes(C.WIN_HI_WIDE - C.WIN_LO)
                    runner.install(mp)
                    try:
                        runner.seal()
                        runner.held_power = dev._hold_power()
                        log('image sealed, power held: self-test')
                        backend = DeviceBackend(model, mp, runner, chunk, mode=a.mode)
                        errs = backend.selftest()
                        if not os.environ.get('NPUD_NOPACE'):
                            runner.pace = Pace(dev._transport)
                            dev._transport.wait = runner.pace.wait
                        svc = UmeService(server, memory, backend, log)
                        svc.install_signals()
                        log('self-test ok (%s); serving %s' % (
                            ', '.join(f'{k}={v:.4f}' for k, v in errs.items()), sock_path))
                        svc.serve()
                    except RecoveryRequired:
                        unsafe = True
                        raise
                    except Stop:
                        log('stopping')
                    finally:
                        if runner.held_power is not None:
                            held, runner.held_power = runner.held_power, None
                            if unsafe or dev._transport.poisoned:
                                held.abandon()
                            else:
                                dev._release_power(held)
                        if runner.sealed:
                            retired = False
                            if not unsafe and not dev._transport.poisoned:
                                runner.admin(8)
                                retired = True
            except RecoveryRequired:
                unsafe = True
                raise
            finally:
                after = None
                if not unsafe and retired:
                    with Device() as observer:
                        mem = observer._transport.memory
                        mem[C.WIN_LO: C.WIN_HI_WIDE] = window
                        mem[HL.CODE: HL.CODE + HL.CODE_BYTES] = reservation
                        after = bytes(mem[ARENA_START: ARENA_END])
                log(f'arena restored: {after == before}')
            if after != before:
                raise SystemExit('arena differs after restoration')
            settled_health(power, baseline)
    finally:
        if server is not None:
            server.close()
        memory.close()
        lease.close()
        if svc is not None:
            log(f'exit after {svc.stats["frames"]} frames, {svc.stats["errors"]} errors')


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--graph', type=Path, help='umetrack_hmx.npz (or umetrack_enc.onnx)')
    ap.add_argument('--synthetic', action='store_true', help='serve synthetic weights (for testing)')
    ap.add_argument('--mode', choices=('stage3', 'full'), default='stage3',
                    help='stage3 returns 128x12x12 for C++ ORT Stage 4 (default, fastest); full returns 72x6x6')
    ap.add_argument('--host-ref', action='store_true', help='run FP16 host reference (no /dev/cdsp or root)')
    ap.add_argument('--uid', type=int, default=os.getuid())
    ap.add_argument('--dir', type=Path, default=Path('/run/ft-npud'))
    ap.add_argument('--cpus', default='2-4')
    ap.add_argument('--require-root-owned', action='store_true')
    a = ap.parse_args()
    if not a.graph and not a.synthetic:
        ap.error('specify --graph PATH or --synthetic')
    log = lambda m: print(time.strftime('%T ') + m, file=sys.stderr, flush=True)  # noqa: E731
    weights = UP.load_weights(a.graph)[0] if a.graph else UP.synthetic_weights(0)
    model = UP.graph(weights)

    if a.host_ref:
        ch, hw = mode_dims(a.mode)
        a.dir.mkdir(parents=True, exist_ok=True)
        memory = UmeMemory(channels=ch, hw=hw)
        server = UmeServer(a.dir / 'ft-npud-ume.sock', a.uid, memory, chown_socket=False)
        backend = HostBackend(model, chunk=MAX_CROPS, mode=a.mode)
        svc = UmeService(server, memory, backend, log)
        svc.install_signals()
        log(f'host-ref ({a.mode}, {ch}x{hw}x{hw}); serving {server.path}')
        try:
            svc.serve()
        except Stop:
            log('stopping')
        finally:
            server.close()
            memory.close()
        return

    if os.geteuid() != 0:
        ap.error('root required for /dev/cdsp device mode (use --host-ref for offline testing)')
    ctypes.CDLL(None, use_errno=True).prctl(29, 1000, 0, 0, 0)  # PR_SET_TIMERSLACK 1 us
    from affinity import pick_cpus
    cpus = pick_cpus(a.cpus)
    if cpus:
        os.sched_setaffinity(0, cpus)
    _serve_device(a, model, log)


if __name__ == '__main__':
    main()
