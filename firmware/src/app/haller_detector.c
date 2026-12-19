// Haller-2 Lite full-frame detector and Haller's word-layout engine.
// The Haller native sources are vendored unchanged; this is the Goldfish board adapter.
#define HW_LEAN_SEARCH
#define HW_BOX_CAPACITY 80
#define HW_MAPS_VALUES 4096
#define HW_LINK_Q 8
#define HW_LINE_MEMOS 1
#define HW_DETECTOR_WIDTH 224
#define HW_DETECTOR_HEIGHT 160

#include "page_reader.h"
#include "../../lib/haller/native/hw_read.h"
#include "hw8.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

extern const hw_settings hw_settings_default;
extern const uint8_t hw8_weights[], hw8_weights_end[];
extern void haller_parallel_bridge(void *, void (*)(void *), void *, void *);

static void wipe(void *p, size_t n) {
    volatile uint8_t *q = (volatile uint8_t *)p;
    while (n--) *q++ = 0;
}

#define DET_W HW_DETECTOR_WIDTH
#define DET_H HW_DETECTOR_HEIGHT
#define SCRATCH_BYTES (56u * 1024u)
#define HEIGHT_FACTOR 0.957

static hw8_detector detector;
static bool detector_opened;
static uint8_t memo_buffer[4096] __attribute__((aligned(16)));

static void haller_parallel(void *, void (*job)(void *), void *a, void *b) {
    haller_parallel_bridge(NULL, job, a, b);
}

static bool open_detector() {
    if (detector_opened) return true;
    const size_t n = (size_t)(hw8_weights_end - hw8_weights);
    if (hw8_open(hw8_weights, n, &detector, NULL) != HW8_OK) return false;
    hw8_set_parallel(haller_parallel, NULL);
    detector_opened = true;
    return true;
}

static int round_half_even(double x) {
    const double lo = floor(x);
    const double f = x - lo;
    if (f > 0.5 || (f == 0.5 && (((long long)lo) & 1))) return (int)lo + 1;
    return (int)lo;
}

static int median_gray(const uint8_t *p, int w, int h, int stride) {
    uint32_t hist[256] = {0};
    const size_t n = (size_t)w * h;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) hist[p[(size_t)y * stride + x]]++;
    size_t target = n / 2, seen = 0;
    for (int v = 0; v < 256; v++) {
        seen += hist[v];
        if (seen > target) return 255 - v;
    }
    return 0;
}

typedef struct InputRows {
    const uint8_t *photo;
    int stride, x0, y0, src_w, src_h;
    int dst_w, resized_w, resized_h, ox, oy, fill;
} InputRows;

typedef struct MapSink {
    hw_maps *maps;
    int width;
} MapSink;

typedef struct RunContext {
    InputRows input;
    MapSink sink;
} RunContext;

static void sample_axis(int out, int src, int dst, int *lo, int *hi, uint32_t *frac) {
    int64_t q = (((int64_t)(2 * out + 1) * src) << 15) / dst - 32768;
    if (q <= 0) {
        *lo = *hi = 0;
        *frac = 0;
    } else if (q >= (int64_t)(src - 1) * 65536) {
        *lo = *hi = src - 1;
        *frac = 0;
    } else {
        *lo = (int)(q >> 16);
        *hi = *lo + 1;
        *frac = (uint32_t)(q & 0xffff);
    }
}

static int detector_rows(void *arg, int pass, int y, int n, uint8_t *dst) {
    (void)pass;
    const RunContext *run = (const RunContext *)arg;
    const InputRows *r = &run->input;
    for (int k = 0; k < n; k++) {
        uint8_t *row = dst + (size_t)k * r->dst_w;
        memset(row, r->fill, (size_t)r->dst_w);
        const int yy = y + k - r->oy;
        if (yy < 0 || yy >= r->resized_h) continue;

        int y0, y1;
        uint32_t fy;
        sample_axis(yy, r->src_h, r->resized_h, &y0, &y1, &fy);
        const uint8_t *a = r->photo + (size_t)(r->y0 + y0) * r->stride + r->x0;
        const uint8_t *b = r->photo + (size_t)(r->y0 + y1) * r->stride + r->x0;
        for (int x = 0; x < r->resized_w; x++) {
            int x0, x1;
            uint32_t fx;
            sample_axis(x, r->src_w, r->resized_w, &x0, &x1, &fx);
            const uint64_t top = (uint64_t)a[x0] * (65536 - fx) + (uint64_t)a[x1] * fx;
            const uint64_t bot = (uint64_t)b[x0] * (65536 - fx) + (uint64_t)b[x1] * fx;
            const uint64_t value = (top * (65536 - fy) + bot * fy + (1ull << 31)) >> 32;
            row[r->ox + x] = (uint8_t)(255 - value);
        }
    }
    return 0;
}

static void detector_map(void *arg, int row, int channel, const float *values) {
    const RunContext *run = (const RunContext *)arg;
    const MapSink *s = &run->sink;
    if (channel == 7) {
        float scaled[DET_W / 2];
        for (int x = 0; x < s->width; x++) scaled[x] = values[x] * (float)HEIGHT_FACTOR;
        hw_maps_row(s->maps, row, channel, scaled);
    } else {
        hw_maps_row(s->maps, row, channel, values);
    }
}

static bool detect(hw_ctx *ctx, const int *region, void *work, size_t work_size, hw_det **out) {
    const int x0 = region ? region[0] : 0;
    const int y0 = region ? region[1] : 0;
    const int x1 = region ? region[2] : ctx->pw;
    const int y1 = region ? region[3] : ctx->ph;
    const int pw = x1 - x0, ph = y1 - y0;
    if (pw < 8 || ph < 8) return false;

    const double s0 = DET_W * ph < DET_H * pw ? (double)DET_W / pw : (double)DET_H / ph;
    const double s1 = DET_H * ph < DET_W * pw ? (double)DET_H / pw : (double)DET_W / ph;
    const bool turn = s1 > s0;
    const int width = turn ? DET_H : DET_W;
    const int height = turn ? DET_W : DET_H;
    const double sw = (double)width / pw, sh = (double)height / ph;
    const double scale = sw < sh ? sw : sh;
    int rw = round_half_even(pw * scale), rh = round_half_even(ph * scale);
    if (rw < 1) rw = 1;
    if (rh < 1) rh = 1;
    const int ox = (width - rw) / 2, oy = (height - rh) / 2;
    const int mh = height / 2, mw = width / 2;

    const size_t need = hw8_detector_work_size(&detector, height, width, NULL);
    if (!need || need > work_size) return false;

    hw_maps *maps = hw_maps_new(&ctx->search, ctx, mh, mw, HW_MAPS_CAPACITY(mh, mw));
    if (!maps) return false;

    InputRows rows = {ctx->photo, ctx->pw, x0, y0, pw, ph, width, rw, rh, ox, oy,
                      median_gray(ctx->photo + (size_t)y0 * ctx->pw + x0, pw, ph, ctx->pw)};
    MapSink sink = {maps, mw};
    RunContext run = {rows, sink};
    if (hw8_detector_run(&detector, height, width, detector_rows, detector_map, &run, work, work_size) != HW8_OK)
        return false;
    if (maps->overflow) return false;
    hw_maps_done(&ctx->search, maps);

    hw_det *d = (hw_det *)hw_take(&ctx->search, sizeof(hw_det));
    if (!d) return false;
    memset(d, 0, sizeof(*d));
    d->maps = maps;
    d->mh = mh;
    d->mw = mw;
    d->s = scale;
    d->ox = ox;
    d->oy = oy;
    d->x0 = x0;
    d->y0 = y0;
    const int on[4] = {y0 <= 0, y1 >= ctx->ph, x0 <= 0, x1 >= ctx->pw};
    const double at[4] = {-oy / 2.0, (oy + rh) / 2.0, -ox / 2.0, (ox + rw) / 2.0};
    for (int k = 0; k < 4; k++)
        if (on[k]) {
            d->frame_side[d->frames] = k;
            d->frame_at[d->frames++] = at[k];
        }
    if (hw_det_decode(ctx, d)) return false;

    // Goldfish does not read Haller's number/fingerprint/code lines. The geometry
    // layout path still uses the same Haller detection object and word boxes.
    d->reassigned = 1;
    ctx->det = d;
    *out = d;
    return true;
}

typedef struct Extent {
    double xmin, xmax, ymin, ymax;
    int points;
} Extent;

static void add_extent(Extent *e, const hw_det *d, double u, double v) {
    double x, y;
    hw_to_photo(d, u, v, &x, &y);
    if (!e->points || x < e->xmin) e->xmin = x;
    if (!e->points || x > e->xmax) e->xmax = x;
    if (!e->points || y < e->ymin) e->ymin = y;
    if (!e->points || y > e->ymax) e->ymax = y;
    e->points++;
}

static bool document_region(hw_ctx *ctx, const hw_det *d, int region[4]) {
    const double zero[3] = {0, 0, 0};
    double q[8];
    Extent e = {0, 0, 0, 0, 0};
    for (int i = 0; i < d->words.n; i++) {
        const hw_obox *b = &ctx->boxes[d->words.id[i]];
        if (b->score <= 0) continue;
        hw_box_quad(b, zero, q);
        for (int j = 0; j < 4; j++) add_extent(&e, d, q[2 * j], q[2 * j + 1]);
    }
    for (int k = 0; k < d->cards; k++) {
        const int begin = k ? d->card_ends[k - 1] : 0;
        const int end = d->card_ends[k];
        if (end <= begin) continue;
        intptr_t xmin = 0, xmax = 0, ymin = 0, ymax = 0;
        for (int i = begin; i < end; i++) {
            const intptr_t y = d->card_pixels[2 * (size_t)i];
            const intptr_t x = d->card_pixels[2 * (size_t)i + 1];
            if (i == begin || x < xmin) xmin = x;
            if (i == begin || x > xmax) xmax = x;
            if (i == begin || y < ymin) ymin = y;
            if (i == begin || y > ymax) ymax = y;
        }
        add_extent(&e, d, (double)xmin, (double)ymin);
        add_extent(&e, d, (double)(xmax + 1), (double)(ymax + 1));
    }
    if (e.points < 4 * ctx->s->min_group_words) return false;

    if (d->reassigned) {
        for (int i = 0; i < d->numbers.n; i++) {
            const hw_obox *b = &ctx->boxes[d->numbers.id[i]];
            if (b->score <= 0) continue;
            hw_box_quad(b, zero, q);
            for (int j = 0; j < 4; j++) add_extent(&e, d, q[2 * j], q[2 * j + 1]);
        }
        for (int r = HW_LINE_FINGERPRINT; r <= HW_LINE_CODE; r++)
            for (int i = 0; i < d->lines[r].n; i++) {
                hw_box_quad(&ctx->boxes[d->lines[r].id[i]], zero, q);
                for (int j = 0; j < 4; j++) add_extent(&e, d, q[2 * j], q[2 * j + 1]);
            }
    }

    const double mx = ctx->s->zoom_margin * (e.xmax - e.xmin);
    const double my = ctx->s->zoom_margin * (e.ymax - e.ymin);
    long long x0 = (long long)(e.xmin - mx), x1 = (long long)(e.xmax + mx) + 1;
    long long y0 = (long long)(e.ymin - my), y1 = (long long)(e.ymax + my) + 1;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > ctx->pw) x1 = ctx->pw;
    if (y1 > ctx->ph) y1 = ctx->ph;
    if ((double)((x1 - x0) * (y1 - y0)) >= ctx->s->zoom_share * ctx->pw * ctx->ph ||
        x1 - x0 < 8 || y1 - y0 < 8)
        return false;
    region[0] = (int)x0;
    region[1] = (int)y0;
    region[2] = (int)x1;
    region[3] = (int)y1;
    return true;
}

static bool box_quad_photo(hw_ctx *ctx, const hw_det *d, int box, double q[8]) {
    const double zero[3] = {0, 0, 0};
    double mapq[8];
    hw_box_quad(&ctx->boxes[box], zero, mapq);
    for (int j = 0; j < 4; j++)
        hw_to_photo(d, mapq[2 * j], mapq[2 * j + 1], &q[2 * j], &q[2 * j + 1]);
    return true;
}

static bool page_from_layout(const hw_layout *layout, const hw_settings *settings, int w, int h, Page *page) {
    const int n = layout->count;
    if (n <= 0 || n > PAGE_MAX_WORDS || !layout->quads || layout->variants < 1) return false;
    const int32_t *order = layout->orders.order && layout->orders.n ? layout->orders.order[0] : NULL;
    double dx_sum = 0, dy_sum = 0;
    for (int k = 0; k < n; k++) {
        const int idx = order ? order[k] : k;
        if (idx < 0 || idx >= n) return false;
        const double *q = layout->quads + (size_t)idx * 8;
        const double dx = (q[2] - q[0]) + (q[4] - q[6]);
        const double dy = (q[3] - q[1]) + (q[5] - q[7]);
        const double len = sqrt(dx * dx + dy * dy);
        if (len > 0) dx_sum += dx / len, dy_sum += dy / len;
    }
    const double angle = atan2(dy_sum, dx_sum);
    const double c = cos(angle), s = sin(angle);
    const double *m = settings->crop_variants_count ? settings->crop_variants[0] : NULL;
    const double left = m ? m[0] : 0, top = m ? m[1] : 0, bottom = m ? m[2] : 0;
    page->w = w;
    page->h = h;
    page->cos_a = (float)c;
    page->sin_a = (float)s;
    page->n = n;
    for (int k = 0; k < n; k++) {
        const int idx = order ? order[k] : k;
        const double *q = layout->quads + (size_t)idx * 8;
        double u0 = 1e30, u1 = -1e30, v0 = 1e30, v1 = -1e30;
        for (int j = 0; j < 4; j++) {
            const double x = q[2 * j], y = q[2 * j + 1];
            const double u = x * c + y * s, v = -x * s + y * c;
            if (u < u0) u0 = u;
            if (u > u1) u1 = u;
            if (v < v0) v0 = v;
            if (v > v1) v1 = v;
        }
        const double word_h = (v1 - v0) / (1.0 + top + bottom);
        u0 += left * word_h;
        u1 -= left * word_h;
        v0 += top * word_h;
        v1 -= bottom * word_h;
        if (u1 <= u0 || v1 <= v0) return false;
        PageWord *p = &page->words[k];
        memset(p, 0, sizeof(*p));
        p->u0 = (float)u0;
        p->u1 = (float)u1;
        p->v0 = (float)v0;
        p->v1 = (float)v1;
        p->u_text = p->u0;
        p->column = 0;
        p->guessed = layout->doubtful && layout->doubtful[idx];
    }
    return true;
}

static bool page_from_boxes(hw_ctx *ctx, const hw_det *d, int w, int h, Page *page) {
    hw_cols columns = {0};
    if (hw_word_columns(ctx, &d->words, &columns) < 0) return false;
    const int count = hw_word_count(&columns);
    if (count <= 0 || count > PAGE_MAX_WORDS || count > HW_BOX_CAPACITY) return false;
    hw_orders orders = {0};
    if (hw_candidate_orders(ctx, &columns, &orders)) return false;

    int32_t flat[HW_BOX_CAPACITY];
    int n = 0;
    for (int c = 0; c < columns.n; c++)
        for (int j = 0; j < columns.col[c].n && n < HW_BOX_CAPACITY; j++)
            flat[n++] = columns.col[c].id[j];
    if (n != count) return false;
    const int32_t *order = orders.order && orders.n ? orders.order[0] : NULL;

    double dx_sum = 0, dy_sum = 0, q[8];
    for (int k = 0; k < count; k++) {
        const int idx = order ? order[k] : k;
        if (idx < 0 || idx >= count || !box_quad_photo(ctx, d, flat[idx], q)) return false;
        const double dx = (q[2] - q[0]) + (q[4] - q[6]);
        const double dy = (q[3] - q[1]) + (q[5] - q[7]);
        const double len = sqrt(dx * dx + dy * dy);
        if (len > 0) dx_sum += dx / len, dy_sum += dy / len;
    }
    const double angle = atan2(dy_sum, dx_sum), c = cos(angle), s = sin(angle);
    page->w = w;
    page->h = h;
    page->cos_a = (float)c;
    page->sin_a = (float)s;
    page->n = count;
    for (int k = 0; k < count; k++) {
        const int idx = order ? order[k] : k;
        if (!box_quad_photo(ctx, d, flat[idx], q)) return false;
        double u0 = 1e30, u1 = -1e30, v0 = 1e30, v1 = -1e30;
        for (int j = 0; j < 4; j++) {
            const double x = q[2 * j], y = q[2 * j + 1];
            const double u = x * c + y * s, v = -x * s + y * c;
            if (u < u0) u0 = u;
            if (u > u1) u1 = u;
            if (v < v0) v0 = v;
            if (v > v1) v1 = v;
        }
        if (u1 <= u0 || v1 <= v0) return false;
        PageWord *p = &page->words[k];
        memset(p, 0, sizeof(*p));
        p->u0 = (float)u0;
        p->u1 = (float)u1;
        p->v0 = (float)v0;
        p->v1 = (float)v1;
        p->u_text = p->u0;
        p->column = 0;
    }
    return true;
}

bool page_find_with_workspace(const uint8_t *gray, int w, int h, void *search, size_t search_size, Page *page) {
    if (page) memset(page, 0, sizeof(*page));
    if (!gray || !page || w < 8 || h < 8 || !search || search_size < 32 * 1024) return false;
    if (!open_detector()) {
        wipe(search, search_size);
        return false;
    }

    void *scratch = malloc(SCRATCH_BYTES);
    if (!scratch) {
        wipe(search, search_size);
        return false;
    }
    uint8_t *aligned_search = (uint8_t *)(((uintptr_t)search + 7) & ~(uintptr_t)7);
    const size_t offset = (size_t)(aligned_search - (uint8_t *)search);
    const size_t usable_search = search_size > offset ? search_size - offset : 0;
    bool ok = false;

    hw_settings settings = hw_settings_default;
    settings.fingerprint_crops_count = 0;
    settings.check_code = 0;
    hw_engine engine = {0};
    engine.classes = 38;
    engine.words = 2048;
    engine.channels[HW_CH_WORD] = 0;
    engine.channels[HW_CH_NUMBER] = -1;
    engine.channels[HW_CH_CARD] = 2;
    engine.channels[HW_CH_HEIGHT] = 7;
    engine.channels[HW_CH_CARD_KERNEL] = 8;
    engine.channels[HW_CH_LINK] = 9;
    engine.channels[HW_CH_FINGERPRINT] = -1;
    engine.channels[HW_CH_CODE] = -1;
    engine.channels[HW_CH_OTHER_TEXT] = -1;
    engine.height_factor = 1.0;

    wipe(memo_buffer, sizeof(memo_buffer));
    hw_ctx ctx = {0};
    if (usable_search < 24 * 1024 ||
        hw_ctx_init(&ctx, &settings, &engine, memo_buffer, sizeof(memo_buffer),
                    aligned_search, usable_search, scratch, SCRATCH_BYTES))
        goto done;
    if (hw_ctx_photo(&ctx, gray, w, h)) goto done;

    hw_det *d = NULL;
    if (!detect(&ctx, NULL, scratch, SCRATCH_BYTES, &d)) goto done;
    int region[4];
    if (document_region(&ctx, d, region)) {
        // Haller's own two-stage flow: first locate the document in the full
        // photo, then run the detector again on that region at higher scale.
        if (hw_ctx_photo(&ctx, gray, w, h) || !detect(&ctx, region, scratch, SCRATCH_BYTES, &d)) {
            if (hw_ctx_photo(&ctx, gray, w, h) || !detect(&ctx, NULL, scratch, SCRATCH_BYTES, &d))
                goto done;
        }
    }
    ctx.det = d;

    hw_layout layout = {0};
    hw_not_found nf = {0};
    const hw_arena before = ctx.search;
    const int boxes_before = ctx.nboxes;
    const int found = hw_find_words(&ctx, 0, 0, &layout, &nf);
    if (found > 0 && page_from_layout(&layout, &settings, w, h, page)) {
        ok = true;
    } else {
        // An incomplete page may not have a valid 12/24-word layout yet.
        // Keep Haller's detector boxes and use Haller's own column/order helpers.
        ctx.search = before;
        ctx.nboxes = boxes_before;
        ctx.det = d;
        ok = page_from_boxes(&ctx, d, w, h, page);
    }

done:
    if (!ok) memset(page, 0, sizeof(*page));
    wipe(&ctx, sizeof(ctx));
    wipe(memo_buffer, sizeof(memo_buffer));
    wipe(scratch, SCRATCH_BYTES);
    free(scratch);
    wipe(search, search_size);
    return ok;
}

bool page_find(const uint8_t *gray, int w, int h, Page *page) {
    const size_t n = 96 * 1024;
    void *search = malloc(n);
    if (!search) {
        if (page) memset(page, 0, sizeof(*page));
        return false;
    }
    const bool ok = page_find_with_workspace(gray, w, h, search, n, page);
    wipe(search, n);
    free(search);
    return ok;
}
