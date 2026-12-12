"""npu/app/npud/v30a_serve.py's main, offline, with framenpu faked. Its teardown retires the image (admin 8) with
HMX power still held, then releases the power, each waiting out a busy operation gate a while, and writes the
window and reservation back only once the image is retired: when retiring it keeps finding the gate busy, the
image is still sealed and the arena is left as it is. A start that finds an image an earlier run left sealed
refuses to seal over it. A session that needs recovery writes the needs-reboot marker; a start that finds one
exits at once while HMX is still on, and otherwise keeps it until its self-test passes."""
import contextlib
import os
import pathlib
import sys
import tempfile
import types
import unittest
from unittest import mock

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / "app/npud"))
import dspgate           # noqa: E402
import reboot            # noqa: E402
import v30a_serve as V   # noqa: E402


class DeviceBusy(RuntimeError):
    pass


class RecoveryRequired(RuntimeError):
    pass


WIN_LO, WIN_HI, CODE, CODE_BYTES, SEAL_AT, SEAL, ARENA_END = 100, 200, 1000, 100, 2000, 0x544C4E4B, 4096
IDLE = {reboot._PLL: dict(reboot._PLL_IDLE), reboot._CLOCKS: dict(reboot._CLOCKS_IDLE),
        reboot._RSC: {o: 0 for o in reboot._RSC_ZERO}}     # HMX off, as HmxPower.start needs it


class Mem(bytearray):
    """the DSP's shared memory: records writes to the window and the reservation"""
    def __init__(self, writes):
        super().__init__(ARENA_END)
        self.writes = writes

    def __setitem__(self, k, v):
        if isinstance(k, slice) and k.start in (WIN_LO, CODE):
            self.writes.append(k.start)
        super().__setitem__(k, v)


def fakes(fail, writes, order, dsp):
    """framenpu and the HMX helpers as main imports them. fail: 'admin' (retiring keeps finding the gate busy),
    'admin once' (once), 'release' (releasing power keeps finding it busy), 'recovery' (the session needs
    recovery). ORDER: the teardown's steps. DSP: the device's state (its memory, HMX's registers) across runs"""
    def m(**kw):
        return types.SimpleNamespace(**kw)

    class Device:
        def __init__(self):
            self._transport = m(memory=dsp["mem"], poisoned=False)

        def __enter__(self):
            return self

        def __exit__(self, *a):
            return False

    class Dev(Device):
        def _hold_power(self):
            return m(abandon=lambda: None)

        def _release_power(self, held):
            order.append("release")
            if fail == "release":
                raise DeviceBusy("CDSP operation gate is busy")

    @contextlib.contextmanager
    def device(**kw):
        yield Dev()

    class Power:
        def __enter__(self):
            return self

        def __exit__(self, *a):
            return False

        def read(self):
            return dsp["regs"]

    hl = m(linked_completion=lambda *a, **k: None, CODE=CODE, CODE_BYTES=CODE_BYTES, SEAL_AT=SEAL_AT, SEAL=SEAL,
           load_link=lambda link: (None, b"img", {"npu_hands": {"ops": "stride-2 nk 2 (max pool), 3, 5"},
                                                  "reservation": {"bytes": CODE_BYTES}, "max_crops": 3}))
    return {
        "framenpu": m(Device=Device, RecoveryRequired=RecoveryRequired,
                      _mercury_common=m(WIN_LO=WIN_LO, WIN_HI_WIDE=WIN_HI, MAX_CROPS=3)),
        "framenpu.errors": m(DeviceBusy=DeviceBusy),
        "framenpu.power": m(HmxPower=lambda **kw: None, hmx_clock=lambda mhz: None),
        "framenpu.resident_gemm": m(_lease=lambda: m(close=lambda: None), RECORD=b"RECORDXX"),
        "framenpu.resident_landmark": m(CONTROL=4000, ARENA_START=0, ARENA_END=ARENA_END),
        "framenpu.mercury_runtime": m(_segment_metadata=None, RecoveryRequired=RecoveryRequired),
        "hardware_teacher_link": hl,
        "v30a_device": m(HL=hl),
        "hardware_hmx": m(PowerSnapshot=Power, audited_device=lambda power, audits: device),
        "hardware_resident": m(settled_health=lambda power, baseline: None),
        "instrument": m(Pace=None),
        "trust": m(untrusted=lambda f: [], loaded_files=lambda f: f, run_dir_untrusted=lambda d: []),
    }


class Runner:
    fail, order = None, None

    def __init__(self, dev, mem, loader, image):
        self.dev, self.mem, self.held_power, self.sealed, self.pace = dev, mem, None, False, None

    def install(self, mp):
        pass

    def seal(self):
        self.sealed = True
        self.mem[SEAL_AT:SEAL_AT + 4] = SEAL.to_bytes(4, "little")

    def admin(self, cmd):
        self.order.append("admin %d" % cmd)
        if self.fail == "admin" or (self.fail == "admin once" and self.order.count("admin 8") == 1):
            raise DeviceBusy("CDSP operation gate is busy")
        self.sealed = False
        self.mem[SEAL_AT:SEAL_AT + 4] = bytes(4)


def run(fail, marker=False, dsp=None):
    """main through its self-test to a Stop (or the failure; 'selftest': the self-test fails), with a needs-reboot
    marker from an earlier start or not: (what main raised, writes to the window and reservation, the log, the run
    dir's files)"""
    writes, logs, order = [], [], []
    dsp = dsp if dsp is not None else {"mem": Mem(writes), "regs": IDLE}
    dsp["mem"].writes = writes

    def selftest(self, runner, model, crops):
        if fail == "selftest":
            raise SystemExit("self-test: a 4-crop request differs from the crops alone")
        return {}

    def serve(self, runner):
        if fail == "recovery":
            raise RecoveryRequired("stock completion window expired after DSP completion")
        raise V.Stop()
    Runner.fail, Runner.order = fail, order
    with tempfile.TemporaryDirectory() as d, \
            mock.patch.dict(sys.modules, fakes(fail, writes, order, dsp)), \
            mock.patch.object(dspgate.time, "sleep", lambda s: None), \
            mock.patch.dict(os.environ, {"NPUD_NOPACE": "1", "NPUD_RT_PRIORITY": "0"}), \
            mock.patch.multiple(V, runner_class=lambda: Runner, load_model=lambda p: None, install_checks=lambda log: None,
                                Served=lambda model, image, chunk: types.SimpleNamespace(gid=1, mp=None, chunk=chunk),
                                heads_file=types.SimpleNamespace(pack_float=lambda gid: b"h")), \
            mock.patch.multiple(V.Service, selftest=selftest, serve=serve):
        if marker:
            reboot.write(pathlib.Path(d) / reboot.NEEDS_REBOOT, "an earlier start's", lambda m: None)
        a = types.SimpleNamespace(dir=pathlib.Path(d), uid=os.getuid(), graph=pathlib.Path("/dev/null"), det=None,
                                  require_root_owned=False)
        try:
            V.main(a, logs.append)
            raised = None
        except BaseException as e:   # noqa: B036 (SystemExit included)
            raised = type(e).__name__
        files = sorted(p.name for p in pathlib.Path(d).iterdir())
    run.order = order
    return raised, writes, logs, files


class Teardown(unittest.TestCase):
    def test_a_clean_stop_retires_the_image_and_restores(self):
        raised, writes, logs, _ = run(None)
        self.assertIsNone(raised)
        self.assertEqual(writes, [WIN_LO, WIN_LO, CODE])      # the window zeroed, then window and reservation back
        self.assertIn("arena restored: True", logs)

    def test_a_busy_gate_at_retiring_leaves_the_arena(self):
        raised, writes, logs, _ = run("admin")
        self.assertEqual(raised, "DeviceBusy")
        self.assertEqual(writes, [WIN_LO])                     # only the setup's: nothing over the sealed image
        self.assertIn("arena restored: False", logs)

    def test_the_image_is_retired_with_the_power_still_held(self):
        run(None)
        self.assertEqual(run.order, ["admin 8", "release"])

    def test_a_gate_busy_for_a_moment_is_waited_out(self):
        raised, writes, logs, _ = run("admin once")
        self.assertIsNone(raised)
        self.assertEqual(run.order, ["admin 8", "admin 8", "release"])
        self.assertIn("retiring the image: CDSP operation gate is busy; trying again", logs)
        self.assertIn("arena restored: True", logs)

    def test_a_gate_that_stays_busy_retires_but_leaves_the_power_on(self):
        raised, writes, logs, _ = run("release")
        self.assertEqual(run.order, ["admin 8"] + ["release"] * dspgate.TEARDOWN_TRIES)
        self.assertEqual(writes, [WIN_LO, WIN_LO, CODE])      # retired: the arena goes back
        self.assertIn("HMX power left on at exit: CDSP operation gate is busy", logs)

    def test_a_start_never_seals_over_an_image_left_sealed(self):
        dsp = {"mem": Mem([]), "regs": IDLE}
        self.assertEqual(run("admin", dsp=dsp)[0], "DeviceBusy")      # left sealed
        raised, writes, logs, files = run(None, dsp=dsp)
        self.assertEqual(raised, "RecoveryRequired")
        self.assertEqual(writes, [])                                   # nothing written over it
        self.assertIn(reboot.NEEDS_REBOOT, files)

    def test_a_session_that_needs_recovery_says_so(self):
        raised, writes, logs, files = run("recovery")
        self.assertEqual(raised, "RecoveryRequired")
        self.assertEqual(writes, [WIN_LO])
        self.assertIn(reboot.NEEDS_REBOOT, files)


class Marker(unittest.TestCase):
    def test_a_passing_self_test_clears_it(self):
        raised, _, logs, files = run(None, marker=True)
        self.assertIsNone(raised)
        self.assertNotIn(reboot.NEEDS_REBOOT, files)
        self.assertLess(logs.index("the DSP looks sound again: trying it"), logs.index("the DSP is sound again"))

    def test_hmx_left_on_exits_before_touching_anything(self):
        regs = {k: dict(v) for k, v in IDLE.items()}
        regs[reboot._RSC]["4bc"] = 4
        raised, writes, logs, files = run(None, marker=True, dsp={"mem": Mem([]), "regs": regs})
        self.assertEqual(raised, "SystemExit")
        self.assertEqual(writes, [])
        self.assertIn(reboot.NEEDS_REBOOT, files)
        self.assertTrue(any("HMX RSC is in use" in m for m in logs), logs)

    def test_a_failing_self_test_keeps_it(self):
        raised, _, logs, files = run("selftest", marker=True)
        self.assertEqual(raised, "SystemExit")
        self.assertIn(reboot.NEEDS_REBOOT, files)
        self.assertNotIn("the DSP is sound again", logs)


if __name__ == "__main__":
    unittest.main()
