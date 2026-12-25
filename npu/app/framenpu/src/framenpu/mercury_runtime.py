"""Checks on the metadata a resident replay request returns. Upstream's module also holds its exclusive session,
MercurySession, which Frametop doesn't use (npu/README.md)."""

import struct

from . import _mercury_common as C
from .errors import RecoveryRequired

IMAGE_CACHED = 0x88FF0000


def _segment_metadata(output, count, descriptors, image_bytes, resident, kernel_ticks):
    """resident: None for a non-resident image; else this request's mode (bool).
    A resident image reports meta[12] = mode | copied << 1 | tagged << 2, and a
    complete request tags exactly when it copied."""
    m = list(struct.unpack("<256I", output))
    status = m[12]
    if resident is not None:
        if status not in ((3 | 4, 1) if resident else (0,)):
            raise RecoveryRequired("Mercury residency status differs")
        m[12] = 0
    ticks = list(m[96 : 96 + descriptors])
    ends = list(m[48 : 48 + count]) if count > 1 else [ticks[-1]]
    base = ends[-2] if count > 1 else 0
    if (
        m[0] != C.RS_MAGIC
        or m[2] != descriptors * count
        or not IMAGE_CACHED <= m[1] < IMAGE_CACHED + image_bytes
        or any(m[3:48])
        or any(m[48 + count : 96] if count > 1 else m[48:96])
        or any(m[96 + descriptors :])
        or any(b <= a for a, b in zip([0] + ends, ends))
        or any(b < a for a, b in zip(ticks, ticks[1:]))
        or not base
        < ticks[0]
        <= ticks[-1]
        == ends[-1]
        <= min(384000, kernel_ticks)
    ):
        raise RecoveryRequired("Mercury replay metadata or budget differs")
    return {
        "crops": count,
        "params_copied": bool(status & 2) if resident else None,
        "crop_end_ticks": ends,
        "crop_body_ms": [(b - a) / 19200 for a, b in zip([0] + ends, ends)],
        "body_ms": ends[-1] / 19200,
    }
