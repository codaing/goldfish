#pragma once

#include "haller.h"
#include <stddef.h>
#include <stdint.h>

int haller_full_read(const uint8_t *photo, int width, int height, int stride,
                     void *scratch, size_t scratch_size,
                     haller_progress_fn progress, void *progress_user);
void haller_full_wipe(void);
bool haller_full_active(void);
const haller_result *haller_full_result(void);
int haller_full_confirm(int piece, int word);
int haller_full_choices(int piece, haller_choice *out, int max);
int haller_full_word_image(int piece, uint8_t *out, int width, int height);
