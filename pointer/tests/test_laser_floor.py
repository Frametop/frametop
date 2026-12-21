"""The laser's height limit in frametop.conf (conf/ft_laser_floor.py), which the relay's laser_floor_toggle and
Frametop Settings write and ft-pointer reads: the same defaults and limits as ft-pointer's, an older
conf's POINTER_RAY_RAISED, and the toggle. Run: python3 pointer/tests/test_laser_floor.py"""
import re
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "conf"))
import ft_laser_floor as floor  # noqa: E402

HELPER = (ROOT / "pointer/helper/ft-pointer.cpp").read_text()


class LaserFloor(unittest.TestCase):
    def test_the_helper_has_the_same_limits(self):
        m = re.search(rf'ConfDouble\(conf, "{floor.CM_KEY}", (\d+)\), ([\d.]+), ([\d.]+)\)', HELPER)
        self.assertEqual([float(x) for x in m.groups()], [floor.CM_DEFAULT, floor.CM_MIN, floor.CM_MAX])

    def test_read(self):
        self.assertEqual(floor.read({}), (False, 30))
        self.assertEqual(floor.read({floor.ON_KEY: "1", floor.CM_KEY: "900"}), (True, 80))
        self.assertEqual(floor.read({floor.OLD_KEY: "35"}), (True, 35))
        self.assertEqual(floor.read({floor.OLD_KEY: "35", floor.ON_KEY: "0"}), (False, 30))

    def test_toggle(self):
        with tempfile.TemporaryDirectory() as d:
            path = str(Path(d) / "frametop.conf")
            Path(path).write_text("POINTER_RAY_RAISED=35   # mine\nPOINTER=1\n")
            self.assertEqual(floor.toggle(path), (False, 35))
            self.assertEqual(floor.toggle(path), (True, 35))
            self.assertEqual(Path(path).read_text(), "POINTER_RAY_RAISED=35   # mine\nPOINTER=1\n"
                             "POINTER_LASER_FLOOR_CM=35\nPOINTER_LASER_FLOOR=1\n")

    def test_notice_is_one_line_with_a_detail(self):
        for on in (True, False):
            self.assertRegex(floor.notice(on, 30), r"^[^|\n]+\|[^|\n]+$")


if __name__ == "__main__":
    unittest.main()
