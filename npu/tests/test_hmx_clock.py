"""The HMX clock choice (framenpu power.hmx_clock, NPUD_HMX_MHZ in v30a_serve), offline on framenpu's simulated
registers: framenpu's default writes exactly what it always has, an operating point writes its PLL L with the
calibration L values and the undivided clock root, and closing puts every word back either way. ft-npud's own
default is one of the operating points, and NPUD_HMX_MHZ=own gives framenpu's back."""
import pathlib
import struct
import sys
import unittest

NPU = pathlib.Path(__file__).resolve().parents[1] / "app"
sys.path[:0] = [str(NPU / "framenpu/src"), str(NPU / "framenpu/tests"), str(NPU / "npud")]
from framenpu.power import HMX_MHZ, HmxPower, hmx_clock   # noqa: E402
from test_library import PowerTests                       # noqa: E402  (framenpu's simulated registers)
import v30a_serve as V                                     # noqa: E402

PLL, CLOCKS = 0x32341000, 0x32348000


def word(power, address, off):
    return struct.unpack_from("<I", power.views[address], off)[0]


def powered(mhz):
    power = PowerTests.make_power()
    power.l_val, power.cfg = hmx_clock(mhz)
    power.start()
    return power


class HmxClock(unittest.TestCase):
    def test_default_is_framenpus_own(self):
        self.assertEqual(hmx_clock(), (20, 0x203))
        self.assertEqual((HmxPower().l_val, HmxPower().cfg), (20, 0x203))
        power = powered(None)
        self.assertEqual((word(power, PLL, 0x10), word(power, CLOCKS, 0x184)), (20, 0x203))
        power.close()

    def test_operating_points(self):
        for mhz, l_val in HMX_MHZ.items():
            self.assertAlmostEqual(l_val * 19.2, mhz, places=6)
            power = powered(mhz)
            self.assertEqual(word(power, PLL, 0x10), 0x44440000 | l_val)
            self.assertEqual(word(power, CLOCKS, 0x184), 0x200)
            self.assertEqual(word(power, CLOCKS, 0x1A0), 1)   # the core clock runs
            power.close()

    def test_close_restores_the_inactive_state(self):
        power = powered(979.2)
        power.close()
        self.assertEqual([word(power, PLL, o) for o in (0, 4, 0x10, 0x14, 0x18)], [0x100, 0, 0, 0, 1])
        self.assertEqual(word(power, CLOCKS, 0x184), 0)

    def test_unknown_clock_refused(self):
        for bad in (384.0, 1000.0, 0.0):
            with self.assertRaises(ValueError):
                hmx_clock(bad)
            with self.assertRaises(ValueError):
                HmxPower(mhz=bad)

    def test_environment(self):
        self.assertEqual(V.hmx_mhz(None), V.HMX_MHZ)
        self.assertEqual(V.hmx_mhz(""), V.HMX_MHZ)
        self.assertIn(V.HMX_MHZ, HMX_MHZ)
        self.assertIsNone(V.hmx_mhz("own"))
        self.assertEqual(V.hmx_mhz("979.2"), 979.2)
        self.assertEqual(V.hmx_mhz("672"), 672.0)
        for bad in ("384", "fast", "nan"):
            with self.assertRaises(SystemExit):
                V.hmx_mhz(bad)


if __name__ == "__main__":
    unittest.main()
