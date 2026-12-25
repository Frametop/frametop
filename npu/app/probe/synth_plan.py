"""What the plans in probe/ and quest/int8 share: framenpu and spikes/hmx on sys.path, and the options of the
resident kernel's build. Opens no device.
"""
import sys
from pathlib import Path

import numpy as np

NPU = Path(__file__).resolve().parents[1]
for p in (NPU / 'spikes/hmx', NPU / 'framenpu/src'):
    if str(p) not in sys.path:
        sys.path.insert(0, str(p))
from framenpu import mercury as M  # noqa: E402
from framenpu import _mercury_common as C  # noqa: E402
import v30a_layout as L  # noqa: E402

OPTS = dict(replay=True, pw_group=8, resident=True, tiles=True, deep8=True, cbias=True, win_hi=C.WIN_HI_WIDE,
            compact=True)
CHECK = dict(s2_direct=L.S2_PHASE, pw_group=8, mheads=True, resident=True, tiles=True, deep8=True, cbias=True,
             win_hi=C.WIN_HI_WIDE)
X = 'x'


def _f16(x):
    return np.asarray(x, np.float16).astype(np.float32)
