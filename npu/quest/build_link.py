#!/usr/bin/env python3
"""build_link.py OUT_DIR: the DSP kernel image for the Quest hand model's backbone (quest_link.bin).

It is the landmark kernel ft-npud already runs (npu-hands spikes/hmx/k/teacher_resident_probe.c,
framenpu's resident HMX kernel, MIT, NatTheDyke, 8c9baee, built by npu-hands'
spikes/hmx/build_v30a_link.py with the installed flags), changed in five places:

* four crops per request (RS_MAX_CROPS 4, as the installed image);
* every clip is a plain ReLU: the top is the largest finite FP16 (0x7bff) instead of 6.0, since
  Meta's backbone uses ReLU and its activations pass 6;
* the clip comes after the residual add (bias, add, clip: Meta's ReLU(conv + b + shortcut)), so a
  block's add and its ReLU are one op (quest_plan.py fuses them);
* kind 9, "expand": its source image (resident, staged and copied like any parameter image) holds
  int8 1x1 tiles, one FP16 scale vector per output-channel pair of each 32-channel output tile,
  then a tail of FP16 vectors (the packed biases and masks). It writes the FP16 tiles and the tail
  to the expansion buffer, the last RS_XP_N vectors below the bias scratch, where the next compute
  descriptor reads them as its parameter image. int8 halves the resident weights: Meta's 3.9M
  backbone weights fit VTCM's 5.2 MB blob region only that way. The tiles are split over the
  kernel's worker pool (rs_pool_run, as the depthwise kind's rows), and each int8 weight becomes
  FP16 with integer ops alone (xk_hf: this DSP has no IEEE HVX conversion), times its scale in qf16;
* a resident descriptor whose parameters are the expansion buffer is never copied from DDR.

The output is committed as quest/link (it holds no weights): rebuild it only when this file changes,
and copy link.json, teacher_link_loader.fjob and teacher_link.bin over.

The patch is applied to a copy (npu/build/quest-kernel, not committed) and every anchor must match
exactly once, so a change to the kernel source stops the build instead of building something else.
Needs the npu-hands checkout beside this repo's parent (~/Desktop/Projects/npu-hands) and the
Hexagon clang the npu-hands build uses. Opens no device.
"""
import hashlib
import json
import shutil
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
NPU_HANDS = Path.home() / 'Desktop/Projects/npu-hands'
XP_N = 4645  # vectors: 128 output channels of a 256-in 3x3 (4608) and its tail; RS_XP is 16-aligned
CLIP_OLD, CLIP_NEW = '0x46004600u', 'RS_CLIP_TOP'
CLIPS = 7

DEFINES = f'''#define RS_RES_TOP RS_RSPAN
#endif
/* Frametop quest: plain ReLU clips, and kind 9 (expand) writing int8 parameter images to the
 * expansion buffer as FP16 (npu/quest/build_link.py) */
#define RS_CLIP_TOP 0x7bff7bffu
#define XK_KIND 9u
#define RS_XP_N {XP_N}u
#define RS_XP (RS_RES_TOP - RS_XP_N)
'''

XK_BAD = '''    fnpu_u32 s2 = d->kind == 5;
    if (d->kind == XK_KIND) return xk_bad(d, big);
'''

XK_FUNCS = '''static __attribute__((noinline)) void rs_zero(volatile HVX_Vector *to, fnpu_u32 n) {
#pragma clang loop unroll(disable)
    for (fnpu_u32 i = 0; i < n; i++) to[i] = Q6_V_vzero();
}

/* Kind 9 (expand): cpi = output tiles (no), cpo = depth tiles (nk), nk = tail vectors. The source
 * image at FR(vpar), npar vectors staged at dpar, is no * nk * 8 int8 vectors (tile (o, t) at
 * (o * nk + t) * 8, each byte vector two FP16 vectors of the tile), no * 16 FP16 scale vectors
 * (one per output pair p of tile o, at 16 * o + p) and the tail. */
static __attribute__((noinline)) fnpu_u32 xk_bad(const rs_op *d, fnpu_u32 big) {
    fnpu_u32 n8 = d->cpi * d->cpo * 8;
    return (big > 0x3fff) | (d->rscr == 0) | (d->cpi == 0) | (d->cpo == 0) |
           (d->npar != n8 + 16 * d->cpi + d->nk) | (d->vpar < RS_RES_LO) | (d->vpar + d->npar > RS_XP) |
           (2 * n8 + d->nk > RS_XP_N) | (d->dpar & 127) | (d->dpar < RS_WIN_LO) | (d->dpar > RS_WIN_HI) |
           (d->npar > (RS_WIN_HI - d->dpar) / 128);
}

/* An int16 h in [-127, 127] as FP16 bits, built with integer ops alone: this DSP has no IEEE HVX
 * conversion (the kernel's FP16 arithmetic is qf16), and a qf16 route (0x6480 + h less 1152) came out
 * one too high for every nonzero multiple of 4. m = |h| in [2^e, 2^(e+1)) has vnormamt n = 14 - e, so
 * its bits are (15 + e) << 10 | (m << (10 - e)) & 0x3ff = ((28 - n) << 10) + (m << (n - 4)). */
static inline HVX_Vector xk_hf(HVX_Vector h) {
    HVX_Vector m = Q6_Vh_vabs_Vh(h), n = Q6_Vh_vnormamt_Vh(m);
    HVX_Vector e = Q6_Vh_vasl_VhR(Q6_Vh_vsub_VhVh(Q6_Vh_vsplat_R(28), n), 10);
    HVX_Vector f = Q6_Vh_vasl_VhVh(m, Q6_Vh_vsub_VhVh(n, Q6_Vh_vsplat_R(4)));
    HVX_Vector v = Q6_V_vor_VV(Q6_Vh_vadd_VhVh(e, f), Q6_V_vand_VV(h, Q6_Vh_vsplat_R(0x8000)));
    return Q6_V_vmux_QVV(Q6_Q_vcmp_eq_VhVh(m, Q6_V_vzero()), Q6_V_vzero(), v);
}

/* Tiles [i0, i1) of kind 9's source image (tile i = (o, t) = (i / nk, i % nk)), each 8 int8 vectors
 * at 8 i, expanded to 16 FP16 vectors at RS_XP + 16 i with output pair p's scale (scale vector
 * 16 o + p). Workers 0..2 each take a third (rs_xk); worker 0 also copies the tail. */
static __attribute__((noinline)) void rs_xk_range(const rs_op *d, fnpu_u32 w) {
    const fnpu_u32 n = d->cpi * d->cpo, nk = d->cpo, i0 = n * w / 3u, i1 = n * (w + 1u) / 3u;
    const HVX_Vector *src = (const HVX_Vector *)FR(d->vpar), *sc = src + n * 8;
    HVX_Vector *dst = (HVX_Vector *)FR(RS_XP);
    fnpu_u32 to = 0, tt = i0; /* tile i0's (o, t), without a divide (the image links no libgcc) */
#pragma clang loop unroll(disable)
    while (tt >= nk) { tt -= nk; to++; }
#pragma clang loop unroll(disable)
    for (fnpu_u32 i = i0; i < i1; i++) {
        const HVX_Vector *s = sc + 16 * to, *b = src + 8 * i;
        HVX_Vector *o = dst + 16 * i;
        if (++tt == nk) { tt = 0; to++; }
#pragma clang loop unroll(disable)
        for (fnpu_u32 j = 0; j < 8; j++) {
            HVX_VectorPair x = Q6_Wh_vunpack_Vb(b[j]);
            o[2 * j] = Q6_Vhf_equals_Vqf16(Q6_Vqf16_vmpy_VhfVhf(xk_hf(Q6_V_lo_W(x)), s[2 * j]));
            o[2 * j + 1] = Q6_Vhf_equals_Vqf16(Q6_Vqf16_vmpy_VhfVhf(xk_hf(Q6_V_hi_W(x)), s[2 * j + 1]));
        }
    }
    if (w == 0) rs_copy(FR(RS_XP) + 16 * n, FR(d->vpar) + 8 * n + 16 * d->cpi, d->nk);
}
'''

PATCHES = [
    ('#define RS_MAX_CROPS 3u', '#define RS_MAX_CROPS 4u'),
    ('#define RS_RES_TOP RS_RSPAN\n#endif\n', DEFINES),
    ('    fnpu_u32 s2 = d->kind == 5;\n', XK_BAD),
    ('static __attribute__((noinline)) void rs_zero(volatile HVX_Vector *to, fnpu_u32 n) {\n'
     '#pragma clang loop unroll(disable)\n'
     '    for (fnpu_u32 i = 0; i < n; i++) to[i] = Q6_V_vzero();\n'
     '}\n', XK_FUNCS),
    ('        else if (!d->rscr || (rload & (k == 0))) rs_copy(v, m, d->npar);',
     '        else if (!d->rscr || (rload & (k == 0) & (d->vpar != RS_XP))) rs_copy(v, m, d->npar);'),
    ('        if (d->kind == 2) rs_dw(d);\n', '        if (d->kind == 2) rs_dw(d);\n        if (d->kind == XK_KIND) rs_xk(d);\n'),
    # kind 9 runs on the worker pool (workers 0..2 a third of the tiles each), as kind 2 does
    ('#define RS_FN_DW 1u\n', '#define RS_FN_DW 1u\n#define RS_FN_XK 4u\n'),
    ('    } else if (fn == RS_FN_DW) rs_dw_range(d, c0, c1, fdst);\n',
     '    } else if (fn == RS_FN_DW) rs_dw_range(d, c0, c1, fdst);\n    else if (fn == RS_FN_XK) rs_xk_range(d, w);\n'),
    ('static void rs_dw(const rs_op *d) { rs_pool_run(RS_FN_DW, d); }\n',
     'static void rs_dw(const rs_op *d) { rs_pool_run(RS_FN_DW, d); }\nstatic void rs_xk(const rs_op *d) { rs_pool_run(RS_FN_XK, d); }\n'),
]


def _clip_after_residual():
    """The kernel clips, then adds the residual. Meta's blocks are ReLU(conv + bias + residual), so
    these swap the two steps at each of the kernel's four post sites (no v30a op has both, so its
    graph is unchanged), and the quest graph folds each residual's ReLU into its conv."""
    clip = 'Q6_Vhf_vmin_VhfVhf(Q6_Vhf_vmax_VhfVhf(v, Q6_V_vzero()), Q6_V_vsplat_R(RS_CLIP_TOP))'
    sites = [('    ', 'if (d->clip) v = ' + clip + ';\n',
              'if (d->vres) v = Q6_Vhf_equals_Vqf16(Q6_Vqf16_vadd_VhfVhf(v, P(vres)[at]));\n'),
             ('    ', 'if (clip) v = ' + clip + ';\n',
              'if (resid) v = Q6_Vhf_equals_Vqf16(Q6_Vqf16_vadd_VhfVhf(v, res[rr * rn]));\n'),
             ('        ', 'if (clip) v = ' + clip + ';\n',
              'if (res) v = Q6_Vhf_equals_Vqf16(Q6_Vqf16_vadd_VhfVhf(v, res[rr * nb])); /* check: no qf16+hf fusion */\n')]
    out = [(i + c + i + r, i + r + i + c) for i, c, r in sites]
    four = lambda f: ''.join(f'            v{k} = {f(k)};\n' for k in range(4))
    c4 = '        if (clip) {\n' + four(lambda k: f'Q6_Vhf_vmin_VhfVhf(Q6_Vhf_vmax_VhfVhf(v{k}, Q6_V_vzero()), six)') + '        }\n'
    r4 = '        if (resid) {\n' + four(lambda k: f'Q6_Vhf_equals_Vqf16(Q6_Vqf16_vadd_VhfVhf(v{k}, r{k}))') + '        }\n'
    return out + [(c4 + r4, r4 + c4)]


PATCHES += _clip_after_residual()


def patch(text):
    if text.count(CLIP_OLD) != CLIPS:
        raise SystemExit(f'expected {CLIPS} clip constants, found {text.count(CLIP_OLD)}')
    text = text.replace(CLIP_OLD, CLIP_NEW)
    for old, new in PATCHES:
        if text.count(old) != 1:
            raise SystemExit(f'patch anchor not found exactly once: {old.splitlines()[0]!r}')
        text = text.replace(old, new)
    return text


def main(out):
    sys.path.insert(0, str(NPU_HANDS / 'spikes/hmx'))
    import build_v30a_link as B
    work = HERE.parent / 'build/quest-kernel'
    shutil.rmtree(work, ignore_errors=True)
    shutil.copytree(NPU_HANDS / 'spikes/hmx/k', work / 'k')
    src = work / 'k/teacher_resident_probe.c'
    base = src.read_bytes()
    src.write_text(patch(base.decode()))
    B.HERE = work
    record = B.build(out)
    record['frametop_quest'] = {'base_sha256': hashlib.sha256(base).hexdigest(), 'xp_vectors': XP_N,
                                'clip_top': '0x7bff', 'expand_kind': 9}
    record['max_crops'] = 4
    (Path(out) / 'link.json').write_text(json.dumps(record, indent=2) + '\n')
    print(record['linked'], record['loader'])


if __name__ == '__main__':
    if len(sys.argv) != 2:
        raise SystemExit(__doc__.strip().splitlines()[0])
    main(sys.argv[1])
