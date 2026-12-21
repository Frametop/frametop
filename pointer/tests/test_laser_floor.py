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

    def test_the_helper_reads_an_old_limit_the_same_way(self):
        # on, at its own height, only until POINTER_LASER_FLOOR is set
        self.assertRegex(HELPER, rf'raised = ConfDouble\(conf, "{floor.OLD_KEY}", 0\);\s+'
                         rf'if \(raised > 0 && !conf.count\("{floor.ON_KEY}"\)\)\s+'
                         rf'floorParams.on = true, floorParams.below = std::clamp\(raised, {floor.CM_MIN}.0, {floor.CM_MAX}.0\) / 100;')
        self.assertEqual(floor.read({floor.OLD_KEY: "30.5"}), (True, 30.5))
        self.assertEqual(floor.read({floor.OLD_KEY: "5", floor.CM_KEY: "50"}), (True, 10))

    def test_writes_only_what_is_asked(self):
        conf = {floor.ON_KEY: "0", floor.CM_KEY: "40"}
        self.assertEqual(floor.writes(conf, cm=45), {floor.CM_KEY: "45"})
        self.assertEqual(floor.writes(conf, on=True), {floor.ON_KEY: "1"})
        self.assertEqual(floor.writes({floor.OLD_KEY: "30.5"}, on=False), {floor.CM_KEY: "30.5", floor.ON_KEY: "0"})
        self.assertEqual(floor.writes({floor.OLD_KEY: "35"}, cm=50), {floor.CM_KEY: "50", floor.ON_KEY: "1"})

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
