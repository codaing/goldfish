#pragma once
#include <stddef.h>
#include <stdint.h>

// Haller-2 Lite word recognition with the upstream crop, network and CTC
// dictionary decoder. Uses only the existing Goldfish reader work buffers.
// Returns candidates in score order or 0 if no usable crop/model/workspace.
int haller_word_top(const uint8_t *strip, void *scratch, size_t scratch_bytes,
                    void *aux, size_t aux_bytes, bool (*allowed)(int),
                    int k, int *words, float *scores);
