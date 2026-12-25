"""ctypes bindings for the FrameNPU host kernels (host/fnpu_host.c).

The bundled library (data/host_aarch64.so) is loaded only on aarch64, and only after
its size and SHA-256 match data/host_aarch64.json; anything else returns None and
callers use the Python path. power.py's register check calls ``Host.lib`` directly.
"""

import ctypes
import hashlib
import json
import platform
from pathlib import Path

DATA = Path(__file__).with_name("data")
ABI = 4

_i32, _f32, _p = ctypes.c_int32, ctypes.c_float, ctypes.c_void_p
_SIGNATURES = {
    "fnpu_abi": (_i32, ()),
    "fnpu_read32": (None, (_p, _p, _i32, _p)),
    "fnpu_nonfinite32": (_i32, (_p, _i32)),
    "fnpu_to_f16": (_i32, (_p, _p, _i32)),
    "fnpu_from_f16": (None, (_p, _p, _i32)),
    "fnpu_stem_columns": (None, (_p, _p)),
    "fnpu_grid_pack": (None, (_p, _i32, _i32, _p, _i32, _p)),
    "fnpu_grid_unpack": (None, (_p, _i32, _i32, _p, _i32, _p, _p)),
    "fnpu_dense": (None, (_p, _p, _p, _i32, _i32, _i32, _i32, _p, _p)),
    "fnpu_conv1x1": (None, (_p, _p, _p, _i32, _i32, _i32, _i32, _p, _p)),
    "fnpu_avgpool": (None, (_p, _i32, _i32, _i32, _i32, _i32, _i32, _i32, _p)),
    "fnpu_hint": (_i32, (_p, _p, _p, _p, _i32, _i32, _i32, _i32, _p, _p, _p)),
    "fnpu_conv1x1_f16": (None, (_p, _p, _p, _i32, _i32, _i32, _i32, _p, _p)),
}


class Host:
    """The host kernels of one verified library file."""

    def __init__(self, path, record):
        path = Path(path)
        data = path.read_bytes()
        if (
            record.get("format") != "framenpu-host-native"
            or record.get("abi") != ABI
            or record.get("bytes") != len(data)
            or record.get("sha256") != hashlib.sha256(data).hexdigest()
        ):
            raise ValueError(f"{path.name} does not match its manifest")
        self.path, self.sha256 = path, record["sha256"]
        self.lib = ctypes.CDLL(str(path))
        for name, (res, args) in _SIGNATURES.items():
            f = getattr(self.lib, name)
            f.restype, f.argtypes = res, args
        if self.lib.fnpu_abi() != ABI:
            raise ValueError("host library ABI differs")


_BUNDLED = {}


def bundled():
    """The verified bundled library on aarch64, else None (callers use NumPy)."""
    if "host" not in _BUNDLED:
        host = None
        if platform.machine() == "aarch64":
            lib, rec = DATA / "host_aarch64.so", DATA / "host_aarch64.json"
            if lib.is_file() and rec.is_file():
                host = Host(lib, json.loads(rec.read_text()))
        _BUNDLED["host"] = host
    return _BUNDLED["host"]
