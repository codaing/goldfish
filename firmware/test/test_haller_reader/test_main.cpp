#include <math.h>
#include <stdint.h>
#include <string.h>
#include <unity.h>
#include "../../src/app/word_reader.h"
extern "C" {
#include "hw8.h"
}
extern "C" const uint8_t hw8_weights[], hw8_weights_end[];

extern const char *const BIP39_ENGLISH[2048];
const char *seed_word(int index) { return index >= 0 && index < 2048 ? BIP39_ENGLISH[index] : ""; }
void secure_zero(void *p, size_t n) {
    volatile uint8_t *b = (volatile uint8_t *)p;
    while (n--) *b++ = 0;
}

void setUp(void) {}
void tearDown(void) {}

static void test_haller_reader_uses_embedded_weights_and_existing_buffers(void) {
    alignas(16) static uint8_t lend[WR_LEND_BYTES];
    TEST_ASSERT_TRUE(word_reader_init(lend));
    hw8_reader reader = {};
    const int opened = hw8_open(hw8_weights, (size_t)(hw8_weights_end - hw8_weights), nullptr, &reader);
    const size_t work = opened == HW8_OK ? hw8_reader_work_size(&reader, WR_W) : 0;
    printf("Haller adapter: open=%d classes=%d frames=%d work=%u available=%u\\n", opened, reader.classes,
           hw8_reader_frames(WR_W), (unsigned)work, (unsigned)word_reader_haller_available());
    TEST_ASSERT_EQUAL(HW8_OK, opened);
    TEST_ASSERT_EQUAL(37, reader.classes);
    TEST_ASSERT_EQUAL(WR_T, hw8_reader_frames(WR_W));
    TEST_ASSERT_TRUE(word_reader_haller_available());

    // Synthetic ink strokes only: deliberately not a mnemonic or recovery phrase.
    uint8_t strip[WR_H * WR_W];
    memset(strip, 230, sizeof(strip));
    for (int y = 5; y < 27; y++) {
        strip[y * WR_W + 24] = 25;
        strip[y * WR_W + 25] = 25;
        strip[y * WR_W + 48] = 40;
        strip[y * WR_W + 49] = 40;
    }
    for (int x = 24; x < 50; x++) strip[16 * WR_W + x] = 30;

    WordResult result;
    (void)word_reader_read(strip, nullptr, &result);
    TEST_ASSERT_TRUE(result.word == -1 || (result.word >= 0 && result.word < 2048));
    TEST_ASSERT_TRUE(isfinite(result.margin));
    word_reader_free();
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_haller_reader_uses_embedded_weights_and_existing_buffers);
    return UNITY_END();
}
