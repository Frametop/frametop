"""Boot-local historical proof cannot bypass a new UI, suspend or current lock."""
import json
import os
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import pin_lock  # noqa: E402


class Proof(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory(prefix="ft-pin-proof-")
        self.addCleanup(self.tmp.cleanup)
        for target, name, value in ((pin_lock.ft_pinlock, "STATE", Path(self.tmp.name) / "state"),
                                    (pin_lock, "boot_id", lambda: "boot-a")):
            p = patch.object(target, name, value)
            p.start()
            self.addCleanup(p.stop)

    def save(self):
        pin_lock.save_proof(1000, (900, 900))

    def test_missing_evidence_does_not_authorize(self):
        self.assertIsNone(pin_lock.load_proof((1000, 1000)))

    def test_private_atomic_warm_restart_evidence(self):
        self.save()
        self.assertEqual(pin_lock.proof_path().stat().st_mode & 0o777, 0o600)
        self.assertEqual(pin_lock.load_proof((2000, 2000)), 1000)
        self.assertEqual(len(list(Path(self.tmp.name).iterdir())), 1)
        pin_lock.forget_proof()
        self.assertIsNone(pin_lock.load_proof((2000, 2000)))

    def test_reboot_invalidates_evidence_even_if_file_were_copied(self):
        self.save()
        with patch.object(pin_lock, "boot_id", return_value="boot-b"):
            self.assertIsNone(pin_lock.load_proof((1000, 1000)))

    def test_suspend_and_future_clocks_invalidate_evidence(self):
        self.save()
        for stamp in ((1200, 1000), (800, 1000), (1000, 800)):
            self.assertIsNone(pin_lock.load_proof(stamp))

    def test_malformed_records_do_not_authorize(self):
        self.save()
        record = json.loads(pin_lock.proof_path().read_text())
        for change in ({"version": True}, {"generation": True}, {"generation": float("nan")},
                       {"boot": -1}, {"mono": True}, {"unexpected": 1}):
            pin_lock.atomic_text(pin_lock.proof_path(), json.dumps(record | change))
            self.assertIsNone(pin_lock.load_proof((1000, 1000)))
        for text in ("", "null", "[]", "x" * 256):
            pin_lock.atomic_text(pin_lock.proof_path(), text)
            self.assertIsNone(pin_lock.load_proof((1000, 1000)))

    def test_unsafe_permissions_and_symlinks_are_rejected(self):
        self.save()
        path = pin_lock.proof_path()
        path.chmod(0o644)
        self.assertIsNone(pin_lock.load_proof((1000, 1000)))
        target = path.with_suffix(".target")
        path.rename(target)
        target.chmod(0o600)
        path.symlink_to(target)
        self.assertIsNone(pin_lock.load_proof((1000, 1000)))

    def test_fifo_cannot_block_or_authorize(self):
        os.mkfifo(pin_lock.proof_path(), 0o600)
        self.assertIsNone(pin_lock.load_proof((1000, 1000)))


if __name__ == "__main__":
    unittest.main()
