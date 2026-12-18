// Haller-2 Lite fallback: real weights, real crop/CTC decoder, memory bound,
// and one public camera-like sample where the old recognizer misses a word.
#include <unity.h>
#include <string.h>
#include <stdlib.h>
#include "../../src/app/haller_word.h"
#include "../../src/app/word_reader.h"
#include "../../src/app/page_reader.h"
#include "../../src/app/seed_create.h"
#include "../fixtures/word_vectors.h"
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#include "../../src/sim/stb_image.h"

constexpr size_t SCRATCH = 53512; // exact legacy buf_b allocation
alignas(16) static uint8_t scratch[SCRATCH + 16];
alignas(16) static uint8_t aux[WR_LEND_BYTES + 16];
static int banned;
static bool not_banned(int word) { return word != banned; }

void setUp() {}
void tearDown() { word_reader_free(); }

static void test_haller_crop_decode_and_wipe() {
    memset(scratch, 0xab, sizeof(scratch));
    memset(aux, 0xab, sizeof(aux));
    int words[2]; float scores[2];
    int n = haller_word_top(wv_strip[3], scratch, SCRATCH, aux, WR_LEND_BYTES, nullptr, 2, words, scores);
    TEST_ASSERT_EQUAL_INT(2, n);
    TEST_ASSERT_EQUAL_STRING("glare", seed_word(words[0]));
    TEST_ASSERT_GREATER_THAN_FLOAT(7, scores[0] - scores[1]);
    banned = words[0];
    n = haller_word_top(wv_strip[3], scratch, SCRATCH, aux, WR_LEND_BYTES, not_banned, 2, words, scores);
    TEST_ASSERT_GREATER_THAN(0, n);
    TEST_ASSERT_NOT_EQUAL(banned, words[0]);
    for (size_t i = 0; i < SCRATCH; ++i) TEST_ASSERT_EQUAL_UINT8(0, scratch[i]);
    for (size_t i = 0; i < WR_LEND_BYTES; ++i) TEST_ASSERT_EQUAL_UINT8(0, aux[i]);
    for (size_t i = SCRATCH; i < sizeof(scratch); ++i) TEST_ASSERT_EQUAL_UINT8(0xab, scratch[i]);
    for (size_t i = WR_LEND_BYTES; i < sizeof(aux); ++i) TEST_ASSERT_EQUAL_UINT8(0xab, aux[i]);
}

static void test_no_word_and_short_workspace() {
    static uint8_t blank[WR_W * WR_H];
    memset(blank, 200, sizeof(blank));
    int words[2]; float scores[2];
    TEST_ASSERT_EQUAL_INT(0, haller_word_top(blank, scratch, SCRATCH, aux, WR_LEND_BYTES,
                                           nullptr, 2, words, scores));
    TEST_ASSERT_EQUAL_INT(0, haller_word_top(wv_strip[3], scratch, 8, aux, WR_LEND_BYTES,
                                           nullptr, 2, words, scores));
    TEST_ASSERT_TRUE(word_reader_init(aux));
    WordResult r;
    TEST_ASSERT_FALSE(word_reader_read(blank, nullptr, &r));
    TEST_ASSERT_TRUE(word_reader_holds(aux));
}

static void test_recovers_when_on_public_page() {
    int w, h, channels;
    uint8_t *image = stbi_load("sim/samples/handwritten_page.png", &w, &h, &channels, 1);
    TEST_ASSERT_NOT_NULL(image);
    const int f = 4; // same box filter as page_cli 480
    int sw = w / f, sh = h / f;
    auto *gray = static_cast<uint8_t *>(malloc(sw * sh));
    TEST_ASSERT_NOT_NULL(gray);
    for (int y = 0; y < sh; ++y)
        for (int x = 0; x < sw; ++x) {
            int sum = 0;
            for (int dy = 0; dy < f; ++dy)
                for (int dx = 0; dx < f; ++dx) sum += image[(y*f+dy)*w+x*f+dx];
            gray[y*sw+x] = uint8_t(sum / (f*f));
        }
    stbi_image_free(image);
    static Page page;
    TEST_ASSERT_TRUE(page_find(gray, sw, sh, &page));
    TEST_ASSERT_TRUE(word_reader_init(aux));
    static uint8_t strip[WR_W * WR_H];
    bool recovered = false;
    int offered = 0;
    for (int i = 0; i < page.n; ++i) {
        page_strip(gray, &page, i, strip);
        WordResult r;
        if (!word_reader_read(strip, nullptr, &r)) continue;
        ++offered;
        if (!strcmp(seed_word(r.word), "when")) recovered = true;
    }
    free(gray);
    TEST_ASSERT_TRUE(recovered); // legacy best guess was "wheat"
    TEST_ASSERT_GREATER_OR_EQUAL_INT(23, offered);
}
int main() {
    UNITY_BEGIN();
    RUN_TEST(test_haller_crop_decode_and_wipe);
    RUN_TEST(test_no_word_and_short_workspace);
    RUN_TEST(test_recovers_when_on_public_page);
    return UNITY_END();
}
