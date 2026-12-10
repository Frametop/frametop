/* The Quest hand backbone in int8: an HMX kernel for ft-npud's sealed image (npu/quest/int8/build_link.py).
 *
 * The session around it is the landmark kernel's (npu-hands spikes/hmx/k/teacher_resident_probe.c, framenpu's
 * resident HMX kernel, MIT, NatTheDyke): the request words, the residency tag, the worker pool and its mailbox,
 * the 20 ms budget. The math is its own.
 *
 * Four crops run at once. A vector (128 B) is one position of a map: 32 channels x 4 crops, u8, byte ch * 4 + crop.
 * An HMX activation tile (2 KiB) is 16 such vectors, its 64 "positions" 16 map positions x 4 crops, so one pass over
 * a map serves every crop. A conv is a 1x1 over taps x channels: worker threads 1 and 2 copy each output tile's
 * taps together ("gather", whole vectors), worker 0 runs HMX on them (one deep load of every tap and channel group),
 * and HMX writes the output map itself:
 *     out = clamp((sum w x + bias) * scale / 512, 0, 255)           w s8, x u8, bias s32, scale FP16
 *
 * A map of w x h and 32 g channels is g planes of h rows of ws = w + 1 vectors (one guard column), `pitch` vectors
 * apart, with ws + 1 zero vectors before the first and after each: the taps off the map's edge read zeros (every
 * conv's input has zero point 0). HMX writes whole tiles, the guards too, so the workers zero them after.
 *
 * Descriptor (32 words): 0 kind, 1 vin, 2 input pitch, 3 input groups, 4 input row stride, 5 vout, 6 output pitch,
 * 7 output groups, 8 output row stride, 9 output rows, 10 taps (1 or 9), 11 stride (1 or 2), 12 scratch,
 * 13 log2 tiles a block, 14 parameters (VTCM), 15 their vectors, 16 their bytes' window offset, 17 zero the guards,
 * 18 vectors, 19 M, 20 N, 21 shift, 22 offset. VTCM offsets are in vectors, never 0.
 *   1 conv    parameters: per output group, taps x groups x 1024 B weights; then per output group a 256 B bias block
 *   2 add     vout[i] = clamp((vin[i] * M + vout[i] * N + offset) >> shift) over word 18's vectors
 *   3 load    word 15 vectors, window -> vin        4 store   word 15 vectors, vin -> window
 *   5 stem    the 3x3 over the 96 x 96 input and its 2x2 max pool: vin is 98 rows of 97 words (a word: the 4 crops'
 *             pixel; rows 0 and 97 and column 96 zero) after one zero vector; parameters as a conv's of 4 output
 *             groups, the 32 channels at each pixel of the 2x2 over its 4 x 4 pixels */
#include "landmark_common.h"
#define RS_MAGIC 0x31535254u
#define RS_OPCODE 111u
#define RS_DDR 0xf0000000u
#define RS_WIN_LO 0x1a40000u
#define RS_WIN_HI 0x1ff0000u
#define RS_META 1024u
#define SPAN ((0x311e0000u - 0x31002000u) / 128u)
#define RS_RSPAN ((0x316eea80u - 0x31002000u) / 128u)
#define RS_RES_LO (SPAN + 16u)
#define RS_PAGE ((0x31400000u - 0x31002000u) / 128u) /* VTCM's 4 MiB pages meet here: a deep load across it faults */
#define RS_BLOB_FLAG ((volatile fnpu_u32 *)0xf0b12014u)
#define RS_TAG ((volatile fnpu_u32 *)(0x31002000u + 128u * SPAN))
#define RS_NSLOT 4u
#define LV(i) ((volatile HVX_Vector *)(0x31000000u + 128u * (i)))
#define RS_DESC LV(32)
#define FR(i) ((HVX_Vector *)(0x31002000u + 128u * (i)))
#define RS_STR_(x) #x
#define RS_STR(x) RS_STR_(x)
#define INLINE static inline __attribute__((always_inline))
#define LEAF static __attribute__((noinline))
#define PLAIN _Pragma("clang loop unroll(disable)")
typedef long rs_uv __attribute__((__vector_size__(128), __aligned__(4)));

typedef struct {
    fnpu_u32 kind, vin, ipitch, ig, wsi, vout, opitch, og, wso, h, taps, st, scr, lb, vpar, npar, dpar, zero, n, M, N,
        shift, off, pad[9];
} rs_op;

INLINE fnpu_u32 rs_ticks(void) {
    unsigned long long t;
    __asm__ volatile("%0 = c31:30" : "=r"(t)::"memory");
    return (fnpu_u32)t;
}

/* ---- HMX, int8. Inline: a call would keep the tile loops' state on the DDR stack, and every barrier waits
 * ~1.9 us for pending DDR stores. */
INLINE void hmx_bias(const HVX_Vector *b) { __asm__ volatile("{ r0 = %0 }\n .word 0x9200c3fe" :: "r"(b) : "r0", "memory"); }
INLINE void hmx_clear(void) { __asm__ volatile(".word 0xa6e0c011" ::: "memory"); }
/* { activation.ub = mxmem(r0, r1):deep; weight.b = mxmem(r2, r3) } */
INLINE void hmx_load(fnpu_u32 a, fnpu_u32 ra, fnpu_u32 w, fnpu_u32 rw) {
    __asm__ volatile("{ r0 = %0; r1 = %1 }\n { r2 = %2; r3 = %3 }\n .word 0x920041e0\n .word 0x9202e3e0"
                     :: "r"(a), "r"(ra), "r"(w), "r"(rw) : "r0", "r1", "r2", "r3", "memory");
}
/* cvt.ub = acc(r0); mxmem(r0, r1) = cvt */
INLINE void hmx_store(fnpu_u32 o) {
    __asm__ volatile("{ r0 = #0 }\n .word 0xa6e0d710\n { r0 = %0; r1 = #0 }\n .word 0xa6e0c118" :: "r"(o) : "r0", "r1", "memory");
}

/* ---- the worker pool: worker 0 posts a job (an operator and its descriptor) in a mailbox at LV(40), runs its own
 * share and waits for both workers. Words 0/1 = seq/~seq mark it open for this request only; 2 job, 3 operator,
 * 4 descriptor, 5-6 done(w), 7 HMX blocks done, 8 exit, 9-10 exit ack(w), 11 failure, 12-13 blocks gathered(w),
 * 14-15 frame_job's return address and result. The loader reads 0, 1, 8, 9 and 10. */
#define RS_MB ((volatile fnpu_u32 *)LV(40))
#define RS_SEQ (*(const volatile fnpu_u32 *)0xf0a93000u)
#define RS_W0_SAVED (*(const volatile fnpu_u32 *)0xf0a93424u)
#define RS_W0_DONE (*(const volatile fnpu_u32 *)0xf0a93400u)
#define RS_POOL_TICKS 38400u /* 2 ms bound per wait */
enum { MB_OPEN = 0, MB_OPEN2 = 1, MB_JOB = 2, MB_FN = 3, MB_ARG = 4, MB_DONE = 4, MB_HMXD = 7, MB_EXIT = 8, MB_ACK = 8,
       MB_FAIL = 11, MB_GATH = 11 };
#define RS_BARRIER() __asm__ volatile("barrier" ::: "memory")
#define RS_PAUSE() __asm__ volatile("pause(#8)" ::: "memory")
#define RS_IDLE() do { PLAIN for (fnpu_u32 q_ = 0; q_ < 2; q_++) __asm__ volatile("pause(#255)" ::: "memory"); } while (0)

LEAF void rs_pool_open(void) {
    const fnpu_u32 seq = RS_SEQ;
    for (fnpu_u32 k = 2; k < 14; k++) RS_MB[k] = 0;
    RS_BARRIER();
    RS_MB[MB_OPEN2] = ~seq;
    RS_MB[MB_OPEN] = seq;
    RS_BARRIER();
}
LEAF fnpu_u32 rs_pool_wait(fnpu_u32 base, fnpu_u32 want) {
    const fnpu_u32 t0 = rs_ticks();
    while (RS_MB[base + 1] != want || RS_MB[base + 2] != want) {
        if (rs_ticks() - t0 > RS_POOL_TICKS) return 0;
        RS_PAUSE();
    }
    RS_BARRIER();
    return 1;
}
static __attribute__((used, noinline)) fnpu_u32 rs_pool_close(void) {
    const fnpu_u32 seq = RS_SEQ;
    if (RS_MB[MB_OPEN] != seq || RS_MB[MB_OPEN2] != ~seq) return 1;
    RS_BARRIER();
    RS_MB[MB_EXIT] = seq;
    RS_BARRIER();
    return rs_pool_wait(MB_ACK, seq);
}
/* 1 once word reaches base + n; 0 on a failed request or after the bound (marked failed) */
INLINE fnpu_u32 rs_pool_until(fnpu_u32 word, fnpu_u32 base, fnpu_u32 n) {
    const fnpu_u32 t0 = rs_ticks();
    while ((int)(RS_MB[word] - base) < (int)n) {
        if (RS_MB[MB_FAIL]) return 0;
        if (rs_ticks() - t0 > RS_POOL_TICKS) {
            RS_MB[MB_FAIL] = 1;
            return 0;
        }
        __asm__ volatile("pause(#1)" ::: "memory");
    }
    return 1;
}

LEAF void rs_copy(HVX_Vector *to, const HVX_Vector *from, fnpu_u32 n) {
#pragma clang loop unroll_count(4)
    for (fnpu_u32 i = 0; i < n; i++) to[i] = from[i];
}
LEAF void rs_zero(HVX_Vector *to, fnpu_u32 n) {
#pragma clang loop unroll_count(4)
    for (fnpu_u32 i = 0; i < n; i++) to[i] = Q6_V_vzero();
}

/* ---- conv. Block k (1 << lb output tiles) is gathered by worker 1 + (k & 1) into slot 2 (k & 1) + (k >> 1 & 1) of
 * four, then run by worker 0; a worker refills a slot once HMX has passed block k - 4. */
#define K_OF(d) ((d)->taps * (d)->ig)
#define TILES(d) (((d)->h * (d)->wso + 15) >> 4)
#define SLOT(k) (2u * ((k) & 1u) + (((k) >> 1) & 1u))

LEAF void cv_hmx(const rs_op *d, fnpu_u32 base) {
    const fnpu_u32 K = K_OF(d), T = TILES(d), lb = d->lb, bt = 1u << lb, nb = (T + bt - 1) >> lb, og = d->og;
    const fnpu_u32 two = K > 36, k1 = two ? K >> 1 : K, ra = k1 * 2048 - 1, rw = k1 * 1024 - 1;
    const fnpu_u32 scr = (fnpu_u32)FR(d->scr), sb = (K * 2048) << lb, tb = K * 2048, wb = K * 1024;
    const fnpu_u32 w0 = (fnpu_u32)FR(d->vpar), b0 = w0 + og * wb, op = d->opitch * 128;
    fnpu_u32 out0 = (fnpu_u32)FR(d->vout);
    PLAIN for (fnpu_u32 k = 0; k < nb; k++, out0 += 2048u << lb) {
        const fnpu_u32 g = T - (k << lb) < bt ? T - (k << lb) : bt, slot = scr + SLOT(k) * sb;
        if (!rs_pool_until(MB_GATH + 1 + (k & 1), base, (k >> 1) + 1)) return;
        fnpu_u32 w = w0, b = b0, oo = out0;
        PLAIN for (fnpu_u32 o = 0; o < og; o++, w += wb, b += 256, oo += op) {
            hmx_bias((const HVX_Vector *)b);
            fnpu_u32 a = slot, t = oo;
            PLAIN for (fnpu_u32 j = 0; j < g; j++, a += tb, t += 2048) {
                hmx_clear();
                hmx_load(a, ra, w, rw);
                if (two) hmx_load(a + (tb >> 1), ra, w + (wb >> 1), rw);
                hmx_store(t);
            }
        }
        RS_BARRIER();
        RS_MB[MB_HMXD] = base + k + 1;
    }
}

/* 16 consecutive vectors */
INLINE void cp16(HVX_Vector *to, const HVX_Vector *from) {
#pragma clang loop unroll_count(4)
    for (fnpu_u32 i = 0; i < 16; i++) to[i] = from[i];
}
/* the taps of one tile at consecutive positions (stride 1, same row stride): in is its first position's centre */
LEAF void cv_tile_run(const rs_op *d, HVX_Vector *to, const HVX_Vector *in) {
    const fnpu_u32 ig = d->ig, ip = d->ipitch;
    const int ws = (int)d->wsi, r = d->taps == 9 ? 1 : 0;
    PLAIN for (int dy = -r; dy <= r; dy++)
        PLAIN for (int dx = -r; dx <= r; dx++) {
            const HVX_Vector *s = in + dy * ws + dx;
            PLAIN for (fnpu_u32 g = 0; g < ig; g++, to += 16, s += ip) cp16(to, s);
        }
}
/* the taps of one position, to its vector of each of the tile's K input tiles */
LEAF void cv_pos(const rs_op *d, HVX_Vector *to, const HVX_Vector *in) {
    const fnpu_u32 ig = d->ig, ip = d->ipitch;
    const int ws = (int)d->wsi, r = d->taps == 9 ? 1 : 0;
    PLAIN for (int dy = -r; dy <= r; dy++)
        PLAIN for (int dx = -r; dx <= r; dx++) {
            const HVX_Vector *s = in + dy * ws + dx;
            PLAIN for (fnpu_u32 g = 0; g < ig; g++, to += 16, s += ip) *to = *s;
        }
}
LEAF void cv_gather(const rs_op *d, fnpu_u32 k) {
    const fnpu_u32 K = K_OF(d), T = TILES(d), lb = d->lb, bt = 1u << lb, t0 = k << lb, g = T - t0 < bt ? T - t0 : bt;
    HVX_Vector *to = FR(d->scr) + ((SLOT(k) * K * 16) << lb);
    const HVX_Vector *in = FR(d->vin);
    if (d->st == 1 && d->wsi == d->wso) {
        PLAIN for (fnpu_u32 j = 0; j < g; j++) cv_tile_run(d, to + j * K * 16, in + 16 * (t0 + j));
        return;
    }
    const fnpu_u32 ws = d->wso, st = d->st, rows = d->h;
    fnpu_u32 x = 16 * t0, y = 0;
    PLAIN while (x >= ws) x -= ws, y++; /* no divide: the image links no libgcc */
    PLAIN for (fnpu_u32 p = 0; p < 16 * g && y < rows; p++) {
        cv_pos(d, to + (p >> 4) * K * 16 + (p & 15), in + (y * d->wsi + x) * st);
        if (++x == ws) x = 0, y++;
    }
}
/* n vectors ws apart (out of line: a zero vector held across cv_guards' calls would go on the DDR stack) */
LEAF void rs_zero_col(HVX_Vector *c, fnpu_u32 ws, fnpu_u32 n) {
    PLAIN for (fnpu_u32 y = 0; y < n; y++, c += ws) *c = Q6_V_vzero();
}
/* worker w's planes' guard columns and the zeros after them (and before the first) */
LEAF void cv_guards(const rs_op *d, fnpu_u32 w) {
    const fnpu_u32 ws = d->wso, h = d->h;
    if (w == 1) rs_zero(FR(d->vout) - (ws + 1), ws + 1);
    PLAIN for (fnpu_u32 o = w - 1; o < d->og; o += 2) {
        HVX_Vector *b = FR(d->vout) + o * d->opitch;
        rs_zero_col(b + ws - 1, ws, h);
        rs_zero(b + h * ws, d->opitch - h * ws);
    }
}
LEAF void cv_hvx(const rs_op *d, fnpu_u32 w, fnpu_u32 base) {
    const fnpu_u32 nb = (TILES(d) + (1u << d->lb) - 1) >> d->lb;
    PLAIN for (fnpu_u32 k = w - 1; k < nb; k += 2) {
        if (k >= 4 && !rs_pool_until(MB_HMXD, base, k - 3)) return;
        cv_gather(d, k);
        RS_BARRIER();
        RS_MB[MB_GATH + w] = base + (k >> 1) + 1;
    }
    if (!d->zero) return;
    if (!rs_pool_until(MB_HMXD, base, nb)) return;
    RS_BARRIER();
    cv_guards(d, w);
}

/* ---- the stem and its pool. Block k is pooled row k: a slot is 48 input vectors (the 4 x 4 pixels under each
 * pooled position, bytes 0..63) then 4 x 48 output vectors (the 32 channels at each pixel of its 2 x 2). */
#define STEM_W 48u
#define STEM_WS 97
#define STEM_SLOT (5u * STEM_W)
LEAF void st_hmx(const rs_op *d, fnpu_u32 base) {
    const fnpu_u32 w0 = (fnpu_u32)FR(d->vpar), b0 = w0 + 4096, scr = (fnpu_u32)FR(d->scr), h = d->h;
    PLAIN for (fnpu_u32 k = 0; k < h; k++) {
        const fnpu_u32 slot = scr + SLOT(k) * STEM_SLOT * 128;
        if (!rs_pool_until(MB_GATH + 1 + (k & 1), base, (k >> 1) + 1)) return;
        fnpu_u32 t = slot + STEM_W * 128;
        PLAIN for (fnpu_u32 o = 0; o < 4; o++) {
            hmx_bias((const HVX_Vector *)(b0 + 256 * o));
            PLAIN for (fnpu_u32 j = 0; j < 3; j++, t += 2048) {
                hmx_clear();
                hmx_load(slot + 2048 * j, 2047, w0 + 1024 * o, 1023);
                hmx_store(t);
            }
        }
        RS_BARRIER();
        RS_MB[MB_HMXD] = base + k + 1;
    }
}
LEAF void st_gather(const rs_op *d, fnpu_u32 k) {
    HVX_Vector *to = FR(d->scr) + SLOT(k) * STEM_SLOT;
    const char *p = (const char *)(FR(d->vin) + 1) + 4 * ((int)(2 * k * STEM_WS) - 1);
    const int r = 4 * (STEM_WS - 4);
    const HVX_VectorPred q1 = Q6_Q_vsetq_R(16), q2 = Q6_Q_vsetq_R(32), q3 = Q6_Q_vsetq_R(48), q4 = Q6_Q_vsetq_R(64);
    const HVX_Vector z = Q6_V_vzero();
    PLAIN for (fnpu_u32 x = 0; x < STEM_W; x++, p += 8) {
        HVX_Vector a = *(const rs_uv *)p, b = *(const rs_uv *)(p + r);
        HVX_Vector c = *(const rs_uv *)(p + 2 * r), e = *(const rs_uv *)(p + 3 * r);
        to[x] = Q6_V_vmux_QVV(q2, Q6_V_vmux_QVV(q1, a, b), Q6_V_vmux_QVV(q3, c, Q6_V_vmux_QVV(q4, e, z)));
    }
}
LEAF void st_pool(const rs_op *d, fnpu_u32 k) {
    const HVX_Vector *s = FR(d->scr) + SLOT(k) * STEM_SLOT + STEM_W;
    HVX_Vector *to = FR(d->vout) + k * d->wso;
#pragma clang loop unroll_count(4)
    for (fnpu_u32 x = 0; x < STEM_W; x++)
        to[x] = Q6_Vub_vmax_VubVub(Q6_Vub_vmax_VubVub(s[x], s[x + STEM_W]), Q6_Vub_vmax_VubVub(s[x + 2 * STEM_W], s[x + 3 * STEM_W]));
}
LEAF void st_hvx(const rs_op *d, fnpu_u32 w, fnpu_u32 base) {
    const fnpu_u32 h = d->h;
    fnpu_u32 n = 0;
    PLAIN for (fnpu_u32 i = 0; i < 2 && 2 * i + w - 1 < h; i++) {
        st_gather(d, 2 * i + w - 1);
        RS_BARRIER();
        RS_MB[MB_GATH + w] = base + ++n;
    }
    PLAIN for (fnpu_u32 k = w - 1; k < h; k += 2) {
        if (!rs_pool_until(MB_HMXD, base, k + 1)) return;
        st_pool(d, k);
        if (k + 4 < h) {
            st_gather(d, k + 4);
            RS_BARRIER();
            RS_MB[MB_GATH + w] = base + ++n;
        }
    }
    cv_guards(d, w);
}

/* ---- the residual add, over vectors [n w / 3, n (w + 1) / 3) */
LEAF void add_run(const rs_op *d, fnpu_u32 w) {
    const fnpu_u32 i0 = d->n * w / 3u, i1 = d->n * (w + 1u) / 3u, sh = d->shift;
    const fnpu_u32 rt = (d->M | d->N << 8) * 0x10001u;
    const HVX_Vector off = Q6_Vh_vsplat_R((int)d->off);
    const HVX_Vector *s = FR(d->vin);
    HVX_Vector *o = FR(d->vout);
#pragma clang loop unroll_count(2)
    for (fnpu_u32 i = i0; i < i1; i++) {
        HVX_VectorPair p = Q6_Wh_vmpa_WubRb(Q6_W_vcombine_VV(o[i], s[i]), (int)rt);
        o[i] = Q6_Vub_vasr_VhVhR_sat(Q6_Vh_vadd_VhVh(Q6_V_hi_W(p), off), Q6_Vh_vadd_VhVh(Q6_V_lo_W(p), off), (int)sh);
    }
}

static void rs_pool_slice(fnpu_u32 fn, const rs_op *d, fnpu_u32 w, fnpu_u32 job) {
    if (fn == 1) {
        if (w) cv_hvx(d, w, job << 8);
        else cv_hmx(d, job << 8);
    } else if (fn == 5) {
        if (w) st_hvx(d, w, job << 8);
        else st_hmx(d, job << 8);
    } else if (fn == 2) add_run(d, w);
}
LEAF void rs_pool_run(fnpu_u32 fn, const rs_op *d) {
    if (RS_MB[MB_FAIL]) return;
    const fnpu_u32 job = RS_MB[MB_JOB] + 1u;
    RS_MB[MB_FN] = fn;
    RS_MB[MB_ARG] = (fnpu_u32)d;
    RS_BARRIER();
    RS_MB[MB_JOB] = job;
    rs_pool_slice(fn, d, 0, job);
    RS_BARRIER();
    if (!rs_pool_wait(MB_DONE, job)) RS_MB[MB_FAIL] = 1;
}

/* Workers 1 and 2 run on a VTCM stack (LV(33..39) below LV(40) for worker 1, LV(41..47) below LV(48) for worker 2;
 * 896 bytes each, inside the saved page): a barrier waits ~1.9 us for any pending store to the DDR stack. */
#define RS_WSTACK_TOP(w) (0x31001400u + 0x400u * ((w) - 1u))
static __attribute__((used, noinline)) fnpu_u32 rs_pool_worker_body(fnpu_u32 w);
fnpu_u32 rs_on_vtcm(fnpu_u32 w, fnpu_u32 sp);
__asm__(".text\n"
        ".p2align 4\n"
        "rs_on_vtcm:\n" /* r0 = w, r1 = stack top: rs_pool_worker_body(w) on that stack */
        " { allocframe(#8) }\n"
        " { memw(r29+#0) = r16 }\n"
        " { r16 = r29 }\n"
        " { r29 = r1 }\n"
        " { call rs_pool_worker_body }\n"
        " { r29 = r16 }\n"
        " { r16 = memw(r29+#0) }\n"
        " { dealloc_return }\n");
fnpu_u32 tl_pool_worker(fnpu_u32 w) {
    if (w - 1u > 1u) return 0;
    return rs_on_vtcm(w, RS_WSTACK_TOP(w));
}
static __attribute__((used, noinline)) fnpu_u32 rs_pool_worker_body(fnpu_u32 w) {
    const fnpu_u32 seq = RS_SEQ;
    while (RS_W0_SAVED != 1u) {
        if (RS_W0_DONE == seq) return 0;
        __asm__ volatile("pause(#255)" ::: "memory");
    }
    fnpu_u32 last = 0;
    for (;;) {
        if (RS_MB[MB_OPEN] != seq || RS_MB[MB_OPEN2] != ~seq) {
            if (RS_W0_DONE == seq) return 0; /* never opened, or the page is restored */
            RS_IDLE();
            continue;
        }
        const fnpu_u32 job = RS_MB[MB_JOB];
        if (job != last) {
            rs_pool_slice(RS_MB[MB_FN], (const rs_op *)RS_MB[MB_ARG], w, job);
            RS_BARRIER();
            RS_MB[MB_DONE + w] = job;
            last = job;
            continue;
        }
        if (RS_MB[MB_EXIT] == seq) {
            RS_BARRIER();
            RS_MB[MB_ACK + w] = seq;
            RS_BARRIER();
            return 0;
        }
        RS_IDLE();
    }
}

/* A descriptor refused here, or a worker that timed out, still ends the request normally (a native error status
 * would cost the session): words 3 (the descriptor + 1) and 4 of the metadata say so, and the host refuses it.
 *
 * Fetch descriptor i; nonzero if any index it implies leaves bounds. Every word but the window offset is below 2^16
 * and every count below 2^8, so no sum or product below wraps (d->n and pitches are bounded by SPAN). */
LEAF fnpu_u32 rs_get(fnpu_u32 tab, fnpu_u32 i, rs_op *d) {
    rs_copy((HVX_Vector *)RS_DESC, (const HVX_Vector *)(RS_DDR + tab) + i, 1);
    fnpu_u32 *t = (fnpu_u32 *)d, big = 0, small = 0;
    PLAIN for (fnpu_u32 w = 0; w < 32; w++) {
        t[w] = ((const volatile fnpu_u32 *)RS_DESC)[w];
        if (w != 16 && w != 22) big |= t[w];
    }
    if (big > 0xffff) return 1;
    if (d->kind == 3 || d->kind == 4)
        return (d->vin == 0) | (d->npar == 0) | (d->vin + d->npar > SPAN) | (d->dpar & 127) | (d->dpar < RS_WIN_LO) |
               (d->dpar > RS_WIN_HI) | (d->npar > (RS_WIN_HI - d->dpar) / 128);
    if (d->kind == 2)
        return (d->vin == 0) | (d->vout == 0) | (d->n == 0) | (d->vin + d->n > SPAN) | (d->vout + d->n > SPAN) |
               (d->M > 127) | (d->N > 127) | (d->M + d->N > 128) | (d->shift > 7);
    if (d->kind != 1 && d->kind != 5) return 1;
    small = d->ig | d->wsi | d->og | d->wso | d->h;
    if ((small > 255) | (d->ig == 0) | (d->og == 0) | (d->wso < 2) | (d->h == 0) | (d->wso > 64) | (d->lb > 3) |
        (d->ipitch > SPAN) | (d->opitch > SPAN) | ((d->vout | d->opitch | d->scr | d->vpar) & 15) | (d->dpar & 127) |
        (d->dpar < RS_WIN_LO) | (d->dpar > RS_WIN_HI) | (d->npar > (RS_WIN_HI - d->dpar) / 128) |
        ((d->vpar < RS_PAGE) & (d->vpar + d->npar > RS_PAGE)) | (d->vpar < RS_RES_LO) | (d->vpar + d->npar > RS_RSPAN) | (d->vout < 16) | (d->scr == 0) | (d->vout >= SPAN) |
        (d->vin >= SPAN))
        return 1;
    const fnpu_u32 T = TILES(d);
    fnpu_u32 bad = (d->og > 16) | (d->vout + d->og * d->opitch > SPAN) | (16 * T > d->opitch) |
                   (d->zero & ((d->vout < d->wso + 2) | (d->h * d->wso + d->wso + 1 > d->opitch)));
    if (d->kind == 5)
        return bad | (d->h != STEM_W) | (d->wso != STEM_W + 1) | (d->og != 1) | (d->npar != 40) | (d->vin == 0) |
               (d->vin + 300 > SPAN) | (d->scr + 4 * STEM_SLOT > SPAN) | (d->zero != 1);
    const fnpu_u32 nine = d->taps == 9, K = K_OF(d), edge = nine ? d->wsi + 1 : 0;
    const fnpu_u32 a = 16 * T, b = (d->h * d->wsi + d->wso) * d->st;
    return bad | (d->ig > 8) | ((d->taps != 1) & !nine) | (d->st - 1 > 1) | (((T + (1u << d->lb) - 1) >> d->lb) > 255) |
           (d->vin < edge + 1) | (d->vin + (d->ig - 1) * d->ipitch + (a > b ? a : b) + edge > SPAN) |
           (d->scr + ((4 * K * 16) << d->lb) > SPAN) | (d->npar != d->og * (8 * K + 2)) | (d->zero > 1);
}

/* Every return of the request closes the pool before the loader restores VTCM. frame_job keeps its return address
 * and rs_job's result in mailbox words 14 and 15 instead of a stack frame. */
static __attribute__((used, noinline)) fnpu_u32 rs_job(const fnpu_context *c);
__asm__(".text\n"
        ".globl " RS_STR(frame_job) "\n"
        ".type " RS_STR(frame_job) ",@function\n"
        ".p2align 4\n" RS_STR(frame_job) ":\n"
        " { r1 = ##0x31001438 }\n"
        " { memw(r1+#0) = r31 }\n"
        " { call rs_job }\n"
        " { r1 = ##0x31001438 }\n"
        " { memw(r1+#4) = r0 }\n"
        " { call rs_pool_close }\n"
        " { r1 = ##0x31001438 }\n"
        " { r31 = memw(r1+#0) }\n"
        " { r2 = memw(r1+#4) }\n"
        " { p0 = cmp.eq(r0,#0) }\n"
        " { if (p0) r2 = #0x7e }\n"
        " { r0 = r2; jumpr r31 }\n"
        ".size " RS_STR(frame_job) ", .-" RS_STR(frame_job) "\n");
static __attribute__((used, noinline)) fnpu_u32 rs_job(const fnpu_context *c) {
    const volatile fnpu_u32 *in = fnpu_input(c);
    fnpu_u32 tab = in[1], n = in[2], a = c->params[1], b = c->params[2], i, steps = 0, stop = 0;
    rs_op ds[1];
    rs_op *d = ds;
    if (!valid(c) || c->opcode != RS_OPCODE || c->params[0] != 1 || c->input_bytes != 128 || c->output_bytes != RS_META ||
        in[0] != RS_MAGIC || in[3] > 1 || (tab & 127) || n > 64 || b > n || tab < RS_WIN_LO || tab > RS_WIN_HI ||
        n > (RS_WIN_HI - tab) / 128)
        return FNPU_BAD_ARGUMENT;
    volatile fnpu_u32 *meta = fnpu_output(c);
    rs_zero((HVX_Vector *)meta, RS_META / 128);
    rs_pool_open();
    fault_control(c);
    /* the parameter images stay resident in FeatureNN's model-blob region under a session tag (rslot's); rload: copy
     * them, the region is not ours. Clearing the blob flag first makes FeatureNN reload its blob before using it. */
    const fnpu_u32 rslot = in[9] >> 1;
    fnpu_u32 rload = 0;
    if (!(in[9] & 1u) | (rslot >= RS_NSLOT) | (in[5] == 0)) return FNPU_BAD_ARGUMENT;
    volatile fnpu_u32 *rtag = RS_TAG + 4u * rslot;
    {
        fnpu_u32 evicted = *RS_BLOB_FLAG != 0;
        rload = evicted | (rtag[0] != in[5]) | (rtag[1] != in[6]) | (rtag[2] != in[7]) | (rtag[3] != in[8]);
        if (rload) {
            *RS_BLOB_FLAG = 0;
            RS_BARRIER();
            if (*RS_BLOB_FLAG != 0) return FNPU_BAD_ARGUMENT;
            fnpu_u32 w0 = evicted ? 0u : 4u * rslot, w1 = evicted ? 4u * RS_NSLOT : 4u * rslot + 4u;
            for (fnpu_u32 w = w0; w < w1; w++) RS_TAG[w] = 0;
            RS_BARRIER();
        }
    }
    const fnpu_u32 t0 = rs_ticks();
    PLAIN for (i = a; i < b && !stop; i++) {
        if (rs_get(tab, i, d)) {
            meta[3] = i + 1;
            break;
        }
        HVX_Vector *win = (HVX_Vector *)(RS_DDR + d->dpar);
        if (d->kind == 3) rs_copy(FR(d->vin), win, d->npar);
        else if (d->kind == 4) rs_copy(win, FR(d->vin), d->npar);
        else {
            if (rload && d->kind != 2) rs_copy(FR(d->vpar), win, d->npar);
            RS_BARRIER();
            rs_pool_run(d->kind, d);
        }
        const fnpu_u32 t = rs_ticks() - t0;
        meta[96 + i - a] = t;
        steps++;
        if (t > 384000u) stop = 1;
    }
    fnpu_u32 pc;
    __asm__ volatile("%0 = pc" : "=r"(pc)::"memory");
    const fnpu_u32 tagged = rload & !stop & (a == 0) & (b == n) & !RS_MB[MB_FAIL];
    RS_BARRIER();
    if (tagged) {
        for (fnpu_u32 w = 0; w < 4; w++) rtag[w] = in[5 + w];
        RS_BARRIER();
    }
    meta[4] = RS_MB[MB_FAIL];
    meta[12] = 1u | rload << 1 | tagged << 2;
    meta[0] = RS_MAGIC, meta[1] = pc, meta[2] = steps;
    RS_BARRIER();
    return FNPU_OK;
}
