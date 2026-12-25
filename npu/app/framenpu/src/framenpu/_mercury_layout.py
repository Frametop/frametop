"""What a merged request's plan is made of on the resident kernel (tests/teacher_resident_probe.c): the grid, 1x1
parameter images, the tile layout and one crop's VTCM allocation. spikes/hmx/v30a_layout.py builds the plan with
them. Upstream's module also plans the Mercury networks, which Frametop doesn't run (npu/README.md). Opens no device.
"""

from dataclasses import dataclass, replace

from ._mercury_common import pack
from . import _mercury_common as RL

MAX_DESCRIPTORS = 160


def grid(shape):
    return RL.Grid(shape[2], shape[1])


def _bias(values, pairs, cbias):
    return RL._packed_pairs(values, pairs) if cbias else RL._splat_pairs(values, pairs)


def pw_image(op, gin, group=1, cbias=False):
    """Parameter image and VTCM scratch (vectors) of a 1x1 op; an RS_PW_GROUP build
    (group > 1) needs group * (nk + no) * 16 scratch vectors."""
    import numpy as np

    w = op.params["weight"]
    cout, cin = w.shape[:2]
    m16 = np.asarray(w.reshape(cout, cin), np.float16)
    nk, no = -(-cin // 32), -(-cout // 32)
    m = np.zeros((no * 32, nk * 32), np.float16)
    m[:cout, :cin] = m16
    tiles = b"".join(
        pack(m[32 * o : 32 * o + 32, 32 * t : 32 * t + 32]).tobytes()
        for o in range(no)
        for t in range(nk)
    )
    image = tiles + _bias(op.params["bias"], cout // 2, cbias) + gin.mask_bytes()[: gin.nj * 128]
    image += bytes(-len(image) % 2048)
    return image, (group * (nk + no) if group > 1 else nk) * 16


@dataclass
class MercuryPlan:
    mode: str
    plan: RL.Plan  # jobs/table/table_at as the teacher simulator and harness expect
    ops: list  # resident ops in request order
    final: str
    where: dict  # tensor -> window offset (inputs, host parts, stored tensors)
    shape: dict  # tensor -> (C, H, W)
    vtcm_peak: int
    descriptors: int
    external: list  # tensors the host stages whole into the window before the request
    host_parts: list  # composite parts the host stages into their parent's window slot
    composites: dict  # parent -> [(part, source)] for every composite of the network
    prefix: bool
    crops: tuple = ()  # batch: one window map per crop (parameter images shared)
    replay: bool = False  # RS_REPLAY: one crop's table; a request runs 1..batch crops
    resident: bool = False  # RS_RESIDENT: parameter images in the FeatureNN blob region
    res_end: int = 0  # first blob-region vector after this plan's resident images
    win_end: int = 0  # first window address after this plan
    cbias: bool = False  # RS_CBIAS: packed biases
    win_hi: int = RL.WIN_HI  # the build's window top

    def grid(self, name):
        return grid(self.shape[name])

    @property
    def batch(self):
        return len(self.crops) or 1

    def crop(self, k):
        """The plan as seen by crop k of a batch: its own input/output window slots."""
        return replace(self, where=self.crops[k]) if self.crops else self


def _gkey(g):
    return g.nbin, g.blk0, g.nj, g.ws


def _tile_tensors(ops, shape, external):
    """Tensors a tiles plan keeps in B-tile layout (see v30a_layout.build_plan)."""
    pw1 = lambda op: op.conv_class == "pointwise" and op.params.get("taps", 1) == 1  # noqa: E731
    fixed = set(external) | {ops[-1].output}
    out = set()
    for op in ops:
        t = op.output
        if t in fixed or shape[t][0] % 32:
            continue
        if not (pw1(op) or (op.conv_class != "pointwise" and op.params["stride"] == (1, 1))):
            continue
        users = [u for u in ops if t in u.inputs]
        g = grid(shape[t])
        if users and all(
            pw1(u) and t in u.inputs[:2] and _gkey(grid(shape[u.inputs[0]])) == _gkey(g) for u in users
        ):
            out.add(t)
    return out


def _merged_crop(ops, external, final, last_use, vec, vt, load, store, emit, tile):
    """One crop of a merged request; every VTCM block it takes is given back.
    Tile-layout tensors are 16-vector aligned."""
    at = {}
    for b in external:
        at[b] = vt.take(vec(b))
        load(b, at[b])
    for i, op in enumerate(ops):
        dst = op.output
        later = [k for k in range(i + 1, len(ops)) if dst in ops[k].inputs]
        at[dst] = vt.take(vec(dst), top=bool(later) and later[-1] > i + 1, align=16 if dst in tile else 1)
        emit(op, at, vt)
        if dst == final:
            store(dst, at[dst])
        for b in set(op.inputs):
            if last_use.get(b) == i:
                vt.give(at.pop(b), vec(b))
        if dst not in last_use:
            vt.give(at.pop(dst), vec(dst))
    if at:
        raise ValueError(f"crop leaves VTCM blocks held: {sorted(at)}")
