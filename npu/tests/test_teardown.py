"""npu/app/npud/v30a_serve.py's main, offline, with framenpu faked. Its teardown writes the window and reservation
back only once the image is retired: when retiring it (admin 8) fails, on a busy operation gate or after releasing
HMX power failed too, the image is still sealed and the arena is left as it is. A session that needs recovery
writes the needs-reboot marker, and a start that finds one keeps it until its self-test passes."""
import contextlib
import os
import pathlib
import sys
import tempfile
import types
import unittest
from unittest import mock

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / "app/npud"))
import reboot            # noqa: E402
import v30a_serve as V   # noqa: E402


class DeviceBusy(RuntimeError):
    pass


class RecoveryRequired(RuntimeError):
    pass


WIN_LO, WIN_HI, CODE, CODE_BYTES, ARENA_END = 100, 200, 1000, 100, 4096


class Mem(bytearray):
    """the DSP's shared memory: records writes to the window and the reservation"""
    def __init__(self, writes):
        super().__init__(ARENA_END)
        self.writes = writes

    def __setitem__(self, k, v):
        if isinstance(k, slice) and k.start in (WIN_LO, CODE):
            self.writes.append(k.start)
        super().__setitem__(k, v)


def fakes(fail, writes):
    """framenpu and the HMX helpers as main imports them. fail: 'admin' (retiring finds the gate busy),
    'release' (releasing power does, and then retiring), 'recovery' (the session needs recovery)"""
    def m(**kw):
        return types.SimpleNamespace(**kw)

    class Device:
        def __init__(self):
            self._transport = m(memory=Mem(writes), poisoned=False)

        def __enter__(self):
            return self

        def __exit__(self, *a):
            return False

    class Dev(Device):
        def _hold_power(self):
            return m(abandon=lambda: None)

        def _release_power(self, held):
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
            return {}

    hl = m(linked_completion=lambda *a, **k: None, CODE=CODE, CODE_BYTES=CODE_BYTES,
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
    fail = None

    def __init__(self, dev, mem, loader, image):
        self.dev, self.mem, self.held_power, self.sealed, self.pace = dev, mem, None, False, None

    def install(self, mp):
        pass

    def seal(self):
        self.sealed = True

    def admin(self, cmd):
        if self.fail in ("admin", "release"):
            raise DeviceBusy("CDSP operation gate is busy")
        self.sealed = False


def run(fail, marker=False):
    """main through its self-test to a Stop (or the failure; 'selftest': the self-test fails), with a needs-reboot
    marker from an earlier start or not: (what main raised, writes to the window and reservation, the log, the run
    dir's files)"""
    writes, logs = [], []

    def selftest(self, runner, model, crops):
        if fail == "selftest":
            raise SystemExit("self-test: a 4-crop request differs from the crops alone")
        return {}

    def serve(self, runner):
        if fail == "recovery":
            raise RecoveryRequired("stock completion window expired after DSP completion")
        raise V.Stop()
    Runner.fail = fail
    with tempfile.TemporaryDirectory() as d, \
            mock.patch.dict(sys.modules, fakes(fail, writes)), \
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

    def test_a_busy_gate_at_release_and_retiring_leaves_the_arena(self):
        raised, writes, logs, _ = run("release")
        self.assertEqual(raised, "DeviceBusy")
        self.assertEqual(writes, [WIN_LO])
        self.assertIn("HMX power left on at exit: CDSP operation gate is busy", logs)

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

    def test_a_failing_self_test_keeps_it(self):
        raised, _, logs, files = run("selftest", marker=True)
        self.assertEqual(raised, "SystemExit")
        self.assertIn(reboot.NEEDS_REBOOT, files)
        self.assertNotIn("the DSP is sound again", logs)


if __name__ == "__main__":
    unittest.main()
