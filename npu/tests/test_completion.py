"""npu/app/npud/completion.py, with framenpu's checks faked: a metadata check that fails after a clean acknowledge
is Refused (answered BAD, the session sound), not RecoveryRequired, and says which descriptor; a failed completion
check logs the workers' rows and raises what it raised."""
import pathlib
import struct
import sys
import types
import unittest
from unittest import mock

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / "app/npud"))
import completion   # noqa: E402


class RecoveryRequired(RuntimeError):
    pass


def installed():
    """the checks installed over fakes: (the metadata check, the completion check, the log)"""
    def metadata(output, *rest, **kw):
        raise RecoveryRequired("Mercury replay metadata or budget differs")

    def complete(result, *rest, **kw):
        raise RecoveryRequired("kernel worker failed")
    R = types.SimpleNamespace(_segment_metadata=metadata, RecoveryRequired=RecoveryRequired)
    HL = types.SimpleNamespace(linked_completion=complete)
    logs = []
    with mock.patch.dict(sys.modules, {"framenpu": types.SimpleNamespace(mercury_runtime=R),
                                       "framenpu.mercury_runtime": R, "hardware_teacher_link": HL}):
        completion.install_checks(logs.append)
    return R._segment_metadata, HL.linked_completion, logs


class Checks(unittest.TestCase):
    def test_a_refused_job_is_refused_not_recovery(self):
        metadata, _, _ = installed()
        output = struct.pack("<5I", 0, 0, 0, 7, 2)                 # descriptor 6 refused, worker failure 2
        with self.assertRaises(completion.Refused) as e:
            metadata(output, 1, 2)
        self.assertIsInstance(e.exception, ValueError)             # what Service answers BAD
        self.assertIn("refused descriptor 6, worker failure 2", str(e.exception))

    def test_a_failed_completion_logs_the_workers_and_raises(self):
        _, complete, logs = installed()
        result = types.SimpleNamespace(workers=[(0, 1, 2, 0x31, 0x1000, 0x2000)], output=bytes(64))
        with self.assertRaises(RecoveryRequired):
            complete(result, 20480)
        self.assertEqual(logs[0], "worker 0 1 2 31 1000 2000")
        self.assertTrue(logs[1].startswith("output 0 0"))


if __name__ == "__main__":
    unittest.main()
