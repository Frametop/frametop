"""Where the resident landmark image, its reservation and the refusal record sit in the DSP's memory, and the loader
of a linked build. Upstream's module also holds the graph's plan and session, ResidentLandmark, which Frametop
doesn't use (npu/README.md)."""

import hashlib

from .landmark import PARAM_SHA, WEIGHTS_SHA  # noqa: F401
from .resident import ARENA_START, ARENA_END  # noqa: F401
from .errors import InvalidModel
from .job import Job

CONTROL = ARENA_START + 4096
STATE = CONTROL + 128
# Linked execution: one read-only operator image in the unused pages between
# the activation high-water mark and the packed-input page.
CODE = 0x1FF0000
CODE_BYTES = 12288
# The wide layout adds the one page left below SCRATCH; a loader accepts
# exactly its own reservation, so the loader name selects it.
CODE_LAYOUTS = {
    "resident_graph_loader_link_v1": CODE_BYTES,
    "resident_graph_loader_link_wide_v1": 16384,
}
SEAL = 0x434F4445

JOB_KINDS = {
    0: "admin",
    1: "hmx",
    3: "dw",
    4: "add",
    5: "pool",
    6: "sigmoid",
    7: "compact",
    8: "post",
    9: "pack",
    10: "stem",
    11: "avg",
}


def load_linked(folder):
    """Load a checked `build_resident_landmark.py --linked` output directory."""
    import json
    from pathlib import Path

    folder = Path(folder)
    record = json.loads((folder / "link.json").read_text())
    loader = Job.load(folder / "resident_graph_loader.fjob")
    image = (folder / "resident_graph_linked.bin").read_bytes()
    if (
        record.get("format") != "framenpu-resident-link-build"
        or record.get("version") != 1
        or record.get("code_offset") != CODE
        or record.get("code_reservation_bytes") != CODE_LAYOUTS.get(loader.name)
        or record["loader"] != {"bytes": len(loader.code), "sha256": _sha(loader.code)}
        or record["linked"] != {"bytes": len(image), "sha256": _sha(image)}
    ):
        raise InvalidModel("linked resident build record differs")
    return LinkedJobs(loader, image, record.get("conv_fast", False) is True)


def _sha(data):
    return hashlib.sha256(data).hexdigest()


class LinkedJobs(tuple):
    """(slot loader Job, operator image bytes, fused 1x1 path) for linked execution."""

    __slots__ = ()

    def __new__(cls, loader, image, fused=False):
        return super().__new__(cls, (loader, image, bool(fused)))

    loader = property(lambda self: self[0])
    image = property(lambda self: self[1])
    # True when the image adds bias and clips inside its HMX units.
    fused = property(lambda self: self[2])
