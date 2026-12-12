"""npu/app/npud/dspgate.py: how long ft-npud waits on the DSP's shared operation gate, and when it gives up; and
reboot.hmx_busy, which tells a start that HMX was left on (HmxPower.start would refuse it)."""
import pathlib
import sys
import unittest
from unittest import mock

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / "app/npud"))
import dspgate           # noqa: E402
import reboot            # noqa: E402


class Busy(Exception):
    pass


class Unsettled(Exception):
    pass


class ClaimBudget(unittest.TestCase):
    def test_set_inside_and_put_back_after(self):
        dev = type("Dev", (), {"claim_timeout": 0.5})()
        with dspgate.claim_budget(dev, 0.025):
            self.assertEqual(dev.claim_timeout, 0.025)
        self.assertEqual(dev.claim_timeout, 0.5)

    def test_put_back_after_an_error(self):
        dev = type("Dev", (), {"claim_timeout": 0.5})()
        with self.assertRaises(Busy), dspgate.claim_budget(dev, 0.025):
            raise Busy()
        self.assertEqual(dev.claim_timeout, 0.5)


@mock.patch.object(dspgate.time, "sleep", lambda s: None)
class RetryBusy(unittest.TestCase):
    def step(self, fails, exc=Busy):
        calls = []

        def step():
            calls.append(1)
            if len(calls) <= fails:
                raise exc("CDSP operation gate is busy")
            return "done"
        return step, calls

    def test_busy_a_while_then_done(self):
        step, calls = self.step(2)
        logs = []
        self.assertEqual(dspgate.retry_busy(step, Busy, logs.append, "retiring"), "done")
        self.assertEqual(len(calls), 3)
        self.assertEqual(logs, ["retiring: CDSP operation gate is busy; trying again"] * 2)

    def test_busy_every_try_raises_the_last(self):
        step, calls = self.step(99)
        with self.assertRaises(Busy):
            dspgate.retry_busy(step, Busy, lambda m: None, "retiring")
        self.assertEqual(len(calls), dspgate.TEARDOWN_TRIES)

    def test_anything_else_raises_at_once(self):
        step, calls = self.step(1, RuntimeError)
        with self.assertRaises(RuntimeError):
            dspgate.retry_busy(step, Busy, lambda m: None, "retiring")
        self.assertEqual(len(calls), 1)


@mock.patch.object(dspgate.time, "sleep", lambda s: None)
class Settle(unittest.TestCase):
    def check(self, errors):
        errors = list(errors)

        def check():
            if errors:
                raise Unsettled(errors.pop(0))
            return "sound"
        return check

    def test_another_users_job_still_running_is_waited_out(self):
        check = self.check(["unexpected post-session control: 0x3"] * 2)
        self.assertEqual(dspgate.settle(check, Unsettled), "sound")

    def test_one_that_never_settles_raises(self):
        with self.assertRaises(Unsettled):
            dspgate.settle(self.check(["unexpected post-session control: 0x3"] * 9), Unsettled)

    def test_any_other_fault_raises_at_once(self):
        check = self.check(["fatal error bit set", "unexpected post-session control: 0x3"])
        with self.assertRaisesRegex(Unsettled, "fatal error"):
            dspgate.settle(check, Unsettled)


class Refusals(unittest.TestCase):
    def test_gives_up_only_past_the_give_up_time(self):
        now = [0.0]
        r = dspgate.Refusals(lambda: now[0])
        self.assertFalse(r.refused())
        now[0] = dspgate.GIVE_UP_S
        self.assertFalse(r.refused())
        now[0] = dspgate.GIVE_UP_S + 0.1
        self.assertTrue(r.refused())

    def test_serving_starts_it_again(self):
        now = [0.0]
        r = dspgate.Refusals(lambda: now[0])
        r.refused()
        now[0] = dspgate.GIVE_UP_S - 1
        r.served()
        now[0] = dspgate.GIVE_UP_S + 1
        self.assertFalse(r.refused())


def idle():
    return {reboot._PLL: dict(reboot._PLL_IDLE), reboot._CLOCKS: dict(reboot._CLOCKS_IDLE),
            reboot._RSC: {o: 0 for o in reboot._RSC_ZERO}}


class HmxBusy(unittest.TestCase):
    def test_off_is_not_busy(self):
        self.assertIsNone(reboot.hmx_busy(idle()))

    def test_an_rsc_program_left_is(self):
        regs = idle()
        regs[reboot._RSC]["4bc"] = 4
        self.assertIn("RSC", reboot.hmx_busy(regs))

    def test_the_pll_left_on_is(self):
        regs = idle()
        regs[reboot._PLL]["000"] = 0x80000101
        self.assertIsNotNone(reboot.hmx_busy(regs))

    def test_a_clock_left_on_is(self):
        regs = idle()
        regs[reboot._CLOCKS]["184"] = 1
        self.assertIsNotNone(reboot.hmx_busy(regs))

    def test_registers_it_could_not_read_are(self):
        self.assertIsNotNone(reboot.hmx_busy({}))


if __name__ == "__main__":
    unittest.main()
