"""The runner of a build_v30a_link.py image on the DSP: sealed once into the 20 KiB reservation, then resident
replay requests (npud/v30a_serve.py's Runner adds the serving). framenpu's tests/hardware_mercury.py runner (MIT,
NatTheDyke), with a session tag in each request (framenpu mercury_runtime._segment_metadata checks the residency
status).
"""
import secrets
import struct
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1] / 'framenpu'
sys.path[:0] = [str(HERE), str(ROOT / 'src'), str(ROOT / 'tests'), str(ROOT / 'tools')]
import hardware_teacher_link as HL  # noqa: E402
from hardware_mercury import MercuryRunner  # noqa: E402

# the v30a image (17.4 KB) is a --code-kib 20 build: LinkRunner's seal, admin and reservation
# checks read these module constants at call time (framenpu mercury_runtime.reservation)
HL.CODE_BYTES = 0x5000
HL.SEAL_AT = HL.CODE + HL.CODE_BYTES - 128


class V30aRunner(MercuryRunner):
    """MercuryRunner's seal/admin/window access with resident replay requests (tag in words 5..8,
    word 9 = 1: slot 0)."""

    def __init__(self, dev, mem, loader, image):
        super().__init__(dev, mem, loader, image, profile=False, replay=True)
        self.tag = (0, 0, 0, 0)

    def install(self, mplan):
        """A new plan's resident images differ: a fresh tag makes the kernel copy them (status 3|4)
        on its first request. A kept tag would run the new plan on the last plan's images."""
        super().install(mplan)
        self.tag = (0, 0, 0, 0)
        while not self.tag[0]:
            self.tag = struct.unpack('<4I', secrets.token_bytes(16))
