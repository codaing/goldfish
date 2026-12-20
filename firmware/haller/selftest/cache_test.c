/* Same-image detector regression: cached and ordinary outputs must match
 * bit for bit, callbacks must be serviced in the same order, and the exact
 * borrowed prefix must be wiped (also when the image source fails). */
#include "hw8.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    int h, w, fail_pass, rows[2];
    uint64_t hash;
} input;

static int rows(void *ctx, int pass, int y, int n, uint8_t *out)
{
    input *p = ctx;
    if (pass < 1 || pass > 2 || y != p->rows[pass - 1] || y + n > p->h)
        return -1;
    if (p->fail_pass == pass && y >= p->h / 2)
        return -1;
    p->rows[pass - 1] += n;
    for (int r = 0; r < n; r++)
        for (int x = 0; x < p->w; x++)
            out[(size_t)r * p->w + x] = (uint8_t)((x * 13 + (y+r) * 17 + (x * (y+r)) % 29) % 256);
    return 0;
}

static void maps(void *ctx, int row, int channel, const float *values)
{
    input *p = ctx;
    (void)row;
    (void)channel;
    const uint8_t *b = (const uint8_t *)values;
    for (size_t i = 0; i < (size_t)p->w / 2 * sizeof(float); i++)
        p->hash = (p->hash ^ b[i]) * 1099511628211ull;
}

static void split(void *ctx, void (*job)(void *), void *a, void *b)
{
    (void)ctx;
    job(b);
    job(a);
}

static size_t expected_used(const hw8_detector *det, int h, int w, size_t cap)
{
    size_t used = 0;
    for (int i = 2; i >= 1; i--) {
        const size_t bytes = (size_t)(w >> (i + 1)) * det->channels[i];
        size_t count = (cap - used) / bytes;
        if (count > (size_t)(h >> (i + 1)))
            count = (size_t)(h >> (i + 1));
        used += bytes * count;
    }
    return used;
}

static int check(const hw8_detector *det, int h, int w)
{
    const size_t n = hw8_detector_work_size(det, h, w, NULL);
    void *work = malloc(n);
    const size_t capacity = 68 * 1024;
    uint8_t *loan = malloc(capacity + 2);
    if (!n || !work || !loan)
        return 1;
    input base = {h, w, 0, {0,0}, 1469598103934665603ull};
    if (hw8_detector_run(det, h, w, rows, maps, &base, work, n))
        return 2;
    const size_t sizes[] = {1, 4096, capacity};
    for (size_t k = 0; k < sizeof sizes / sizeof sizes[0]; k++) {
        size_t cap = sizes[k], used = expected_used(det, h, w, cap);
        memset(loan, 0xa5, capacity + 2);
        input test = {h, w, 0, {0,0}, 1469598103934665603ull};
        if (hw8_detector_run_cached(det, h, w, rows, maps, &test, work, n, loan + 1, cap)
            || base.hash != test.hash || memcmp(test.rows, base.rows, sizeof base.rows))
            return 3;
        for (size_t i = 0; i < capacity + 2; i++)
            if (loan[i] != (i > 0 && i <= used ? 0 : 0xa5))
                return 4;
        printf("%dx%d cache %zu, used %zu, hash %016llx\n", w, h, cap, used, (unsigned long long)test.hash);
    }
    for (int pass = 1; pass <= 2; pass++) {
        memset(loan, 0xa5, capacity + 2);
        input test = {h, w, pass, {0,0}, 1469598103934665603ull};
        input failed = test;
        int original = hw8_detector_run(det, h, w, rows, maps, &failed, work, n);
        int cached = hw8_detector_run_cached(det, h, w, rows, maps, &test, work, n, loan + 1, capacity);
        if (!original || original != cached)
            return 5;
        size_t used = expected_used(det, h, w, capacity);
        for (size_t i = 0; i < capacity + 2; i++)
            if (loan[i] != (i > 0 && i <= used ? 0 : 0xa5))
                return 6;
    }
    free(loan);
    free(work);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc != 2)
        return 2;
    FILE *f = fopen(argv[1], "rb");
    if (!f)
        return 2;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    void *blob = n > 0 ? malloc((size_t)n) : NULL;
    if (!blob || fread(blob, 1, (size_t)n, f) != (size_t)n)
        return 2;
    fclose(f);
    hw8_detector det;
    if (hw8_open(blob, (size_t)n, &det, NULL))
        return 3;
    int error = check(&det, 224, 288);
    hw8_set_parallel(split, NULL);
    if (!error)
        error = check(&det, 288, 224);
    free(blob);
    if (error)
        fprintf(stderr, "cache test failed: %d\n", error);
    return error;
}
