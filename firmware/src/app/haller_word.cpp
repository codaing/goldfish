#ifdef GOLDFISH_HALLER_READER
#include "haller_word.h"
#include "word_reader.h"
#include "seedqr.h"
#include <math.h>
#include <string.h>
extern "C" {
#include <int8/hw8.h>
#include <harness.h>
#include <handwriting.h>
#include <hw_math.h>
}
#include "reader_weights.h"

namespace {
// Upstream uses up to 256px. 176 allows the reader to fit the same 53.5KB
// heap block as the original Goldfish reader, even on the board.
constexpr int MAX_WIDTH = 176;
constexpr int CLASSES = 38;
constexpr int MAX_FRAMES = MAX_WIDTH / 4;
constexpr size_t INK_BYTES = WR_H * MAX_WIDTH;
constexpr size_t LOGIT_BYTES = CLASSES * MAX_FRAMES * sizeof(float);
constexpr int WORDS = 2048;
constexpr int NODES = sizeof(haller_parents) / sizeof(haller_parents[0]);
constexpr size_t RAW_BYTES = 2 * WORDS * sizeof(float);
static_assert(WR_H == HW8_STRIP_HEIGHT && LOGIT_BYTES + RAW_BYTES <= WR_LEND_BYTES, "Haller shape");
constexpr hw_word_settings settings = {WR_H, MAX_WIDTH, 64, 3.0, 1.6};
const hw_trie trie = {NODES, 2 * WORDS, haller_parents, haller_letters, haller_ends};
void parallel(void *, void (*fn)(void *), void *a, void *b) { platform_parallel(fn, a, b); }
struct DecodeJob { void (*fn)(void *, int); void *ctx; int part; };
void decode_part(void *arg) {
    auto *job = static_cast<DecodeJob *>(arg);
    job->fn(job->ctx, job->part);
}
}

// The Haller C decoder uses the same two cores as Goldfish's original network.
extern "C" void hw_parallel2(void (*fn)(void *, int), void *ctx) {
    DecodeJob a = {fn, ctx, 0}, b = {fn, ctx, 1};
    platform_parallel(decode_part, &a, &b);
}

int haller_word_top(const uint8_t *strip, void *scratch, size_t scratch_bytes,
                    void *aux, size_t aux_bytes, bool (*allowed)(int),
                    int k, int *words, float *scores) {
    if (!strip || !scratch || !aux || !words || !scores || k < 2 || k > WR_TOPK ||
        (reinterpret_cast<uintptr_t>(scratch) & 7) || (reinterpret_cast<uintptr_t>(aux) & 3) ||
        aux_bytes < LOGIT_BYTES + RAW_BYTES ||
        scratch_bytes < hw_word_work_size(WR_W, WR_H, &settings) ||
        scratch_bytes < hw_decoder_work_size(&trie)) return 0;
    hw8_reader reader;
    if (hw8_open(haller_weights, sizeof(haller_weights), nullptr, &reader) ||
        reader.classes != CLASSES) return 0;
    auto *ink = static_cast<uint8_t *>(aux);
    auto *logits = reinterpret_cast<float *>(ink + INK_BYTES);
    int box[4] = {};
    int width = hw_locate_word(strip, WR_W, WR_H, &settings, scratch, scratch_bytes, ink, box);
    secure_zero(box, sizeof(box));
    int n = 0;
    if (width > 0 && width <= MAX_WIDTH && hw8_reader_work_size(&reader, width) <= scratch_bytes) {
        hw8_set_parallel(parallel, nullptr);
        int frames = hw8_reader_logits(&reader, ink, width, scratch, scratch_bytes, logits);
        hw8_set_parallel(nullptr, nullptr);
        if (frames > 0 && frames <= MAX_FRAMES) {
            // Keep Haller's line-number/space grammar and sum over CTC paths
            // (not Goldfish's Viterbi approximation). Move logits to the
            // beginning of the loan; the raw scores fit just after them.
            hw_log_softmax_classes(logits, CLASSES, frames);
            memmove(aux, logits, CLASSES * frames * sizeof(float));
            auto *lp = static_cast<float *>(aux);
            float *raw = lp + CLASSES * frames;
            hw_word_scores_classes(&trie, lp, CLASSES, frames, 30.0f, scratch, raw);
            for (int i = 0; i < WORDS; ++i) {
                if (allowed && !allowed(i)) continue;
                float score = raw[i];
                // Same abbreviation penalty as Haller-2; short forms only for
                // words longer than four letters.
                if (haller_abbreviable[i]) {
                    float b = raw[WORDS + i] - 9.0f;
                    score = fmaxf(score, b) + hw_log1pf(hw_expf(-fabsf(score - b)));
                }
                if (!isfinite(score) || score <= -1e29f) continue;
                if (n == k && score <= scores[n - 1]) continue;
                int j = n < k ? n++ : k - 1;
                while (j > 0 && score > scores[j - 1]) {
                    scores[j] = scores[j - 1]; words[j] = words[j - 1]; --j;
                }
                scores[j] = score; words[j] = i;
            }
        }
    }
    // Both buffers may contain seed material, including on an error path.
    secure_zero(aux, aux_bytes);
    secure_zero(scratch, scratch_bytes);
    return n;
}
#endif
