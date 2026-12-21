"""Generate the experimental 3.5-inch engine from the pinned vendored hw8.c.

No changes to the vendored tree or model. Exact anchors deliberately fail if
the upstream engine changes; the generated file is also used by the host tests.
"""
from pathlib import Path

FIRMWARE = Path(__file__).resolve().parent.parent
SOURCE = FIRMWARE / "lib/haller/native/int8/hw8.c"


def replace(text, old, new):
    if text.count(old) != 1:
        raise ValueError(f"Haller batch: unexpected upstream source near {old[:80]!r}")
    return text.replace(old, new, 1)


# Whole input/output tensors: keep the original DSP math and row layout, but
# both cores process the same output-channel block across their rows before
# proceeding. No activation or weights buffer is added.
FULL_LAYER = r'''
static int wide_block_channels(int C, int O)
{
    const int G = HW8_GROUP;
    int blk = HW8_WEIGHT_BLOCK / (9 * C * 2);
    blk = blk < G ? G : blk - blk % G;
    return blk > O ? O : blk;
}

typedef struct {
    const hw8_layer *L;
    const uint8_t *a, *b;
    int h, w, ca, cb, ph, pw, dil;
    uint8_t *out;
    int rb, re, ob, oe;
} full_job;

HW8_HOT static void job_full(void *p)
{
    const full_job *j = p;
    for (int r = j->rb; r < j->re; r++) {
        const uint8_t *ra[4] = {NULL}, *rb[4] = {NULL};
        for (int k = 0; k < j->ph + 2; k++) {
            const int y = j->ph * r - 1 + k;
            if (y < 0 || y >= j->h)
                continue;
            ra[k] = j->a + (size_t)y * j->w * j->ca;
            if (j->b)
                rb[k] = j->b + (size_t)(y / 2) * (j->w / 2) * j->cb;
        }
        conv_pool_row_wide(j->L, j->ca, j->cb, j->w, j->ph, j->pw, j->dil, ra,
                          j->b ? rb : NULL, j->out + (size_t)r * (j->w / j->pw) * j->L->O,
                          0, j->w / j->pw, j->ob, j->oe);
    }
}

/* a is h x w x ca; b, if present, is h/2 x w/2 x cb. All are disjoint. */
static void full_layer_wide(const hw8_layer *L, const uint8_t *a, const uint8_t *b,
                            int h, int w, int ca, int cb, int ph, int pw, int dil, uint8_t *out)
{
    const int blk = wide_block_channels(ca + cb, L->O), nr = h / ph;
    for (int ob = 0; ob < L->O; ob += blk) {
        const int oe = ob + blk < L->O ? ob + blk : L->O;
        full_job j = {L, a, b, h, w, ca, cb, ph, pw, dil, out, 0, nr, ob, oe};
        if (!par_fn || nr < 2) {
            job_full(&j);
        } else {
            full_job k = j;
            j.re = k.rb = nr / 2;
            par_fn(par_ctx, job_full, &j, &k);
        }
    }
}

'''

# The original planner and pass 2 stay unchanged. If all required intermediate
# tensors fit inside the already-advertised work area, reuse its ring storage.
# Otherwise run the original streaming pass 1 (including portable weights).
STAGED_PASS1 = r'''
static size_t tensor_bytes(const tensor *t)
{
    return align4((size_t)t->rows * row_bytes(t));
}

/* All six later layers use the existing widened row kernel, in block-major
 * order. The kept d4 is outside the shared work region, as in the old plan. */
static void batch_layer(run *R, int ti)
{
    const layer_desc *D = &R->desc[ti - 1];
    tensor *A = &R->t[D->a + 1], *B = D->b < 0 ? NULL : &R->t[D->b + 1], *T = &R->t[ti];
    const int p = D->pool ? 2 : 1;
    PROFILE_MARK(1, ti - 1, 1);
    full_layer_wide(&R->lay[ti - 1], A->buf, B ? B->buf : NULL, A->rows, A->cols, A->ch,
                    B ? B->ch : 0, p, p, D->dil, T->buf);
    PROFILE_MARK(1, ti - 1, 0);
    T->ring = T->rows;
    T->hi = T->rows - 1;
}

/* Return 0 for an unsupported shape or insufficient shared room, before
 * touching any state. The normal streaming pass remains available unchanged. */
static int batch_pass1(run *R, const hw8_det_sizes *s, uint8_t *area)
{
    enum { E4 = 4, E5, E6, E7, E8 };
    const size_t room = s->total - s->kept - s->temp - s->maps_row;
    const size_t n4 = tensor_bytes(&R->t[E4]), n5 = tensor_bytes(&R->t[E5]),
                 n6 = tensor_bytes(&R->t[E6]), n7 = tensor_bytes(&R->t[E7]),
                 n8 = tensor_bytes(&R->t[E8]);
    size_t early = n4;
    for (int t = 0; t < E4; t++)
        early += align4((size_t)s->rows[0][t] * row_bytes(&R->t[t]));
    if (early > room || n4 + n5 > room || n5 + n6 > room || n6 + n7 + n8 > room)
        return 0;
    for (int ti = E5; ti <= D4; ti++) {
        const layer_desc *D = &R->desc[ti - 1];
        const tensor *A = &R->t[D->a + 1], *B = D->b < 0 ? NULL : &R->t[D->b + 1];
        if (!R->lay[ti - 1].ww || A->ch % 4 || (B && (B->ch % 4 ||
                B->rows * 2 != A->rows || B->cols * 2 != A->cols)))
            return 0;
    }

    start_pass(R, 1);
    R->t[E4].buf = area;
    R->t[E4].ring = R->t[E4].rows;
    uint8_t *p = area + n4;
    for (int t = 0; t < E4; t++) {
        R->t[t].ring = s->rows[0][t];
        R->t[t].buf = p;
        p += align4((size_t)R->t[t].ring * row_bytes(&R->t[t]));
    }
    produce(R, E4, R->t[E4].rows - 1);
    if (R->failed)
        return 1;

    /* e4/e6 share the low end, e5 then e7/e8 share the high end. Keep e6
     * until d4 has consumed both it and e8. No overlap between live tensors. */
    R->t[E5].buf = area + room - n5;
    batch_layer(R, E5);
    R->t[E6].buf = area;
    batch_layer(R, E6);
    R->t[E7].buf = area + room - n7;
    batch_layer(R, E7);
    R->t[E8].buf = area + room - n7 - n8;
    batch_layer(R, E8);
    batch_layer(R, D4);
    return 1;
}

'''


def render(text):
    # Retain the original successful inner-kernel SRAM A/B placement.
    # Full HW8_HOT placement exceeds the application/core heap budget.
    text = replace(text, "HW8_HOT static void wide_2xg(",
                   'HW8_HOT __attribute__((section(".time_critical.hw8_inner"), noinline, noclone)) '
                   "static void wide_2xg(")
    text = replace(text,
        "const uint8_t *const *ra, const uint8_t *const *rb, uint8_t *out, int xb, int xe)\n{\n"
        "    const int O = L->O, C = ca + cb, wout = win / pw, G = HW8_GROUP;",
        "const uint8_t *const *ra, const uint8_t *const *rb, uint8_t *out, int xb, int xe, int ob, int oe)\n{\n"
        "    const int O = L->O, C = ca + cb, wout = win / pw, G = HW8_GROUP;")
    text = replace(text,
        "    seg sg[2][18];\n    int n[2];\n    for (int o0 = 0; o0 < O; o0 += blk) {\n"
        "        const int o1 = o0 + blk < O ? o0 + blk : O;",
        "    seg sg[2][18];\n    int n[2];\n    for (int o0 = ob; o0 < oe; o0 += blk) {\n"
        "        const int o1 = o0 + blk < oe ? o0 + blk : oe;")
    text = replace(text,
        "j->dil, j->ra, j->rb, j->out, j->xb, j->xe);",
        "j->dil, j->ra, j->rb, j->out, j->xb, j->xe, 0, j->L->O);")
    text = replace(text, "/* ---------- detector, streamed in two passes ---------- */",
                   FULL_LAYER + "/* ---------- detector, streamed in two passes ---------- */")
    text = replace(text, "int hw8_detector_run(const hw8_detector *det,",
                   STAGED_PASS1 + "int hw8_detector_run(const hw8_detector *det,")
    text = replace(text, "    place_rings(&R, &s, 0, w);\n    pass1(&R);",
                   "    if (!batch_pass1(&R, &s, w)) {\n        place_rings(&R, &s, 0, w);\n        pass1(&R);\n    }")
    text = replace(text,
        "    const uint8_t *ra[4];\n    for (int r = 0; r < h / ph; r++) {",
        "    if (L->ww && c % 4 == 0 && ph <= 2 && pw <= 2 && (pw == 1 || w % 2 == 0)) {\n"
        "        full_layer_wide(L, in, NULL, h, w, c, 0, ph, pw, 1, out);\n"
        "        return;\n    }\n"
        "    const uint8_t *ra[4];\n    for (int r = 0; r < h / ph; r++) {")
    return text


def generate(destination):
    text = render(SOURCE.read_text(encoding="utf-8"))
    destination.parent.mkdir(parents=True, exist_ok=True)
    if not destination.exists() or destination.read_text(encoding="utf-8") != text:
        destination.write_text(text, encoding="utf-8")
    return destination


if __name__ == "__main__":
    import sys
    generate(Path(sys.argv[1]))
