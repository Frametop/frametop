"""Exercise the real watch loop with fake Steam and an isolated private lease."""
import os
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import pin_lock  # noqa: E402


def snapshot(**changes):
    value = dict(generation=1000, active=False, mandatory=False, resetting=False, configured=True)
    value.update(changes)
    return value


class Watch(unittest.TestCase):
    def run_watch(self, samples, *, pauses=None, query_ms=0, trusted_generation=None):
        samples = iter(samples)
        publications = []
        clock = [1000, 1000]
        pauses = iter(pauses or [])
        def evaluate(expression):
            self.assertEqual(expression, pin_lock.SNAPSHOT,
                             "Guard must only read Steam state, never request locking/authentication")
            value = next(samples)
            clock[0] += query_ms
            clock[1] += query_ms
            if isinstance(value, Exception):
                raise value
            return value
        def sleep(_seconds):
            boot, mono = next(pauses, (150, 150))
            clock[0] += boot
            clock[1] += mono
        with tempfile.TemporaryDirectory(prefix="ft-pin-watch-") as folder:
            with (patch.object(pin_lock.ft_pinlock, "STATE", Path(folder) / "state"),
                  patch.object(pin_lock.ft_pinlock, "enabled", return_value=True),
                  patch.object(pin_lock.ft_pinlock, "clocks", side_effect=lambda: tuple(clock)),
                  patch.object(pin_lock, "publish", side_effect=lambda permit, stamp: publications.append(permit)),
                  patch.object(pin_lock.steamui, "evaluate", side_effect=evaluate),
                  patch.object(pin_lock.signal, "signal"), patch.object(pin_lock.time, "sleep", sleep)):
                if trusted_generation is not None:
                    pin_lock.save_proof(trusted_generation, tuple(clock))
                with self.assertRaises(StopIteration):
                    pin_lock.watch()
                self.last_proof = pin_lock.load_proof(tuple(clock))
        return publications

    def test_cold_start_inactive_flags_cannot_precede_initial_pin(self):
        states = self.run_watch([snapshot(), snapshot(active=True, mandatory=True), snapshot()])
        self.assertEqual(states, [False, False, False, True, False])

    def test_delayed_boot_prompt_never_leases_during_loaded_inactive_window(self):
        states = self.run_watch([snapshot()] * 30 + [snapshot(active=True, mandatory=True), snapshot()])
        self.assertFalse(any(states[:-2]))
        self.assertEqual(states[-2:], [True, False])

    def test_unknown_and_reset_revoke_access(self):
        for failure in (None, snapshot(resetting=True), pin_lock.steamui.SteamUnreachable("test")):
            states = self.run_watch([snapshot(active=True, mandatory=True), snapshot(), failure])
            self.assertEqual(states[:3], [False, False, True])
            self.assertFalse(states[-1])
            self.assertFalse(states[-2])

    def test_no_pin_only_when_explicit_and_well_formed(self):
        states = self.run_watch([None, snapshot(configured=False),
                                          snapshot(configured=False, generation=True),
                                          snapshot(configured=False, mandatory=True)])
        self.assertEqual(states, [False, False, True, False, False, False])

    def test_scheduling_gap_discards_authentication(self):
        states = self.run_watch(
            [snapshot(active=True, mandatory=True), snapshot(), snapshot()],
            pauses=[(150, 150), (800, 800)])
        self.assertEqual(states, [False, False, True, False, False, False])

    def test_suspend_discards_unexpired_unlock(self):
        states = self.run_watch(
            [snapshot(active=True, mandatory=True), snapshot(), snapshot()],
            pauses=[(150, 150), (300, 150)])
        self.assertEqual(states, [False, False, True, False, False, False])

    def test_slow_response_cannot_establish_unlock_proof(self):
        states = self.run_watch(
            [snapshot(active=True, mandatory=True), snapshot()], query_ms=800)
        self.assertFalse(any(states))

    def test_slow_no_pin_response_cannot_allow_access(self):
        states = self.run_watch([snapshot(configured=False)], query_ms=800)
        self.assertFalse(any(states))

    def test_repeated_unknown_never_requests_a_prompt(self):
        states = self.run_watch([None] * 20)
        self.assertFalse(any(states))

    def test_failed_observation_requires_new_mandatory_cycle(self):
        states = self.run_watch([snapshot(active=True, mandatory=True), snapshot(),
                                 pin_lock.steamui.SteamUnreachable("test"), snapshot(), snapshot(),
                                 snapshot(active=True, mandatory=True), snapshot()])
        self.assertEqual(states, [False, False, True, False, False, False, False, True, False])

    def test_ui_restart_uses_current_snapshot_instead_of_old_unlock(self):
        states = self.run_watch([snapshot(active=True, mandatory=True), snapshot(),
                                 snapshot(generation=2000, active=True), None,
                                 snapshot(generation=2000, active=True, mandatory=True),
                                 snapshot(generation=2000)])
        self.assertEqual(states, [False, False, True, False, False, False, True, False])

    def test_loaded_settings_alone_do_not_establish_authentication(self):
        states = self.run_watch([None, {}, snapshot()])
        self.assertEqual(states, [False, False, False, False, False])

    def test_warm_start_uses_saved_proof_and_fresh_inactive_query(self):
        self.assertEqual(self.run_watch([snapshot()], trusted_generation=1000), [False, True, False])

    def test_warm_start_cannot_restore_proof_in_new_ui(self):
        self.assertFalse(any(self.run_watch([snapshot(generation=2000)], trusted_generation=1000)))

    def test_warm_start_proof_cannot_override_locked_or_failed_query(self):
        self.assertEqual(self.run_watch([snapshot(active=True, mandatory=True)], trusted_generation=1000),
                         [False, False, False])
        self.assertIsNone(self.last_proof)
        for value in (None, pin_lock.steamui.SteamUnreachable("test")):
            self.assertFalse(any(self.run_watch([value, snapshot()], trusted_generation=1000)))
            self.assertIsNone(self.last_proof)

    def test_stale_response_cannot_restore_warm_start_proof(self):
        self.assertFalse(any(self.run_watch([snapshot()], trusted_generation=1000, query_ms=800)))

    def test_observed_cycle_saves_proof_for_next_guard_start(self):
        self.run_watch([snapshot(active=True, mandatory=True), snapshot()])
        self.assertEqual(self.last_proof, 1000)
        self.assertEqual(self.run_watch([snapshot()], trusted_generation=self.last_proof), [False, True, False])

    def test_no_pin_start_does_not_create_authentication_evidence(self):
        self.assertEqual(self.run_watch([snapshot(configured=False)]), [False, True, False])
        self.assertIsNone(self.last_proof)

    def test_atomic_private_publication(self):
        with tempfile.TemporaryDirectory(prefix="ft-pin-publish-") as folder:
            path = Path(folder) / "state"
            with patch.object(pin_lock.ft_pinlock, "STATE", path):
                pin_lock.publish(True, (1000, 999))
                self.assertEqual(path.read_text(), f"FTPIN1 1 1000 999 {os.getpid()}\n")
                self.assertEqual(path.stat().st_mode & 0o777, 0o600)
                pin_lock.publish(False, (1001, 1000))
                self.assertTrue(path.read_text().startswith("FTPIN1 0 "))
                self.assertEqual(list(Path(folder).iterdir()), [path])


if __name__ == "__main__":
    unittest.main()
