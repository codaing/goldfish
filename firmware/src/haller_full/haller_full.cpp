#include "haller_full.h"

#include <Arduino.h>
#include <wally_bip32.h>
#include <wally_bip39.h>

#include <cstdlib>
#include <cstring>
#include <cstdint>

extern "C" {
extern const uint8_t haller_weights[];
extern const uint8_t haller_weights_end[];
int64_t haller_platform_now_us(void) { return (int64_t)micros(); }
}

namespace {
static uint8_t *arena_base;
static size_t arena_size;
static uint8_t *model_storage;
static size_t model_storage_size;
static uint8_t *context_storage;
static size_t context_storage_size;
static haller_model *model;
static haller_ctx *context;
static haller_result result;
static void *memo_raw;
static void *search_raw;
static uint8_t *memo_memory;
static uint8_t *search_memory;
static size_t memo_bytes;
static size_t scratch_bytes;
static size_t search_bytes;
static const uint8_t *photo_memory;
static int photo_width;
static int photo_height;
static int photo_stride;
static void *scratch_memory;
static size_t scratch_capacity;
static bool active;

static void wipe_bytes(void *memory, size_t size)
{
    volatile uint8_t *p = (volatile uint8_t *)memory;
    while (size--)
        *p++ = 0;
}

static void *alloc_aligned(size_t size, void **raw)
{
    *raw = malloc(size + 15);
    if (!*raw)
        return nullptr;
    const uintptr_t aligned = ((uintptr_t)*raw + 15u) & ~(uintptr_t)15u;
    return (void *)aligned;
}

static int seed_fingerprint(const char *mnemonic, size_t length, uint8_t out[4], void *)
{
    char phrase[256];
    uint8_t seed[64];
    struct ext_key root;
    memset(&root, 0, sizeof root);
    if (!mnemonic || !out || length >= sizeof phrase)
        return -1;

    memcpy(phrase, mnemonic, length);
    phrase[length] = '\0';
    int rc = bip39_mnemonic_to_seed512(phrase, "", seed, sizeof seed);
    if (!rc)
        rc = bip32_key_from_seed(seed, sizeof seed, BIP32_VER_MAIN_PRIVATE, 0, &root);
    if (!rc)
        rc = bip32_key_get_fingerprint(&root, out, 4);

    wipe_bytes(phrase, sizeof phrase);
    wipe_bytes(seed, sizeof seed);
    wipe_bytes(&root, sizeof root);
    return rc ? -1 : 0;
}

static void release_read_memory(bool wipe_photo)
{
    if (context) {
        haller_wipe(context);
        context = nullptr;
    }
    if (memo_raw) {
        wipe_bytes(memo_raw, memo_bytes + 15);
        free(memo_raw);
    }
    if (search_raw) {
        wipe_bytes(search_raw, search_bytes + 15);
        free(search_raw);
    }
    if (arena_base && arena_size)
        wipe_bytes(arena_base, arena_size);
    if (wipe_photo && photo_memory && photo_stride > 0 && photo_height > 0)
        wipe_bytes((void *)photo_memory, (size_t)photo_stride * photo_height);

    memo_raw = search_raw = nullptr;
    memo_memory = search_memory = nullptr;
    scratch_memory = nullptr;
    arena_base = nullptr;
    arena_size = 0;
    model_storage = context_storage = nullptr;
    model_storage_size = context_storage_size = 0;
    model = nullptr;
    memo_bytes = scratch_bytes = search_bytes = scratch_capacity = 0;
    photo_memory = nullptr;
    photo_width = photo_height = photo_stride = 0;
    active = false;
    wipe_bytes(&result, sizeof result);
}
} // namespace

int haller_full_read(const uint8_t *photo, int width, int height, int stride,
                     void *scratch, size_t scratch_size,
                     haller_progress_fn progress, void *progress_user)
{
    if (!photo || width <= 0 || height <= 0 || stride < width || !scratch)
        return HALLER_ERR_ARGUMENT;
    if (active)
        return HALLER_ERR_ARGUMENT;

    size_t required_scratch = 0, required_review = 0;
    haller_memory_parts(&memo_bytes, &required_scratch, &search_bytes, &required_review);
    scratch_bytes = required_scratch;
    if (scratch_size < required_scratch || search_bytes < required_review)
        return HALLER_ERR_MEMORY;

    model_storage_size = haller_model_memory_size_lite();
    context_storage_size = haller_context_size();
    arena_base = (uint8_t *)scratch;
    arena_size = scratch_size;
    const size_t reserved = model_storage_size + context_storage_size;
    if (reserved > scratch_size || scratch_size - reserved < scratch_bytes)
        return HALLER_ERR_MEMORY;
    model_storage = arena_base;
    context_storage = arena_base + model_storage_size;
    scratch_memory = arena_base + reserved;
    scratch_capacity = scratch_size - reserved;

    const size_t weights_size = (size_t)(haller_weights_end - haller_weights);
    if (!model) {
        const int open_rc = haller_model_open_lite(&model, haller_weights, weights_size,
                                                   model_storage, model_storage_size);
        if (open_rc != HALLER_OK) {
            model = nullptr;
            release_read_memory(false);
            return open_rc;
        }
    }

    memo_memory = (uint8_t *)alloc_aligned(memo_bytes, &memo_raw);
    search_memory = (uint8_t *)alloc_aligned(search_bytes, &search_raw);
    if (!memo_memory || !search_memory) {
        release_read_memory(false);
        return HALLER_ERR_MEMORY;
    }

    photo_memory = photo;
    photo_width = width;
    photo_height = height;
    photo_stride = stride;

    const int init_rc = haller_init_parts(&context, model,
                                          context_storage, context_storage_size,
                                          memo_memory, memo_bytes,
                                          scratch_memory, scratch_bytes,
                                          search_memory, search_bytes,
                                          search_memory, search_bytes);
    if (init_rc != HALLER_OK) {
        release_read_memory(false);
        return init_rc;
    }

    haller_set_fingerprint(context, seed_fingerprint, nullptr);
    active = true;
    const int read_rc = haller_read(context, photo, width, height, stride,
                                    progress, progress_user, &result);
    if (read_rc != HALLER_OK) {
        release_read_memory(false);
        return read_rc;
    }
    return HALLER_OK;
}

void haller_full_wipe(void)
{
    release_read_memory(true);
    model = nullptr;
}

bool haller_full_active(void)
{
    return active && context;
}

const haller_result *haller_full_result(void)
{
    return haller_full_active() ? &result : nullptr;
}

int haller_full_confirm(int piece, int word)
{
    if (!haller_full_active() || piece < 0 || piece >= result.count || word < 0 || word >= 2048)
        return HALLER_ERR_ARGUMENT;
    return haller_confirm(context, &result, piece, (uint16_t)word, &result);
}

int haller_full_choices(int piece, haller_choice *out, int max)
{
    if (!haller_full_active())
        return HALLER_ERR_ARGUMENT;
    return haller_choices(context, &result, piece, out, max);
}

int haller_full_word_image(int piece, uint8_t *out, int width, int height)
{
    if (!haller_full_active() || piece < 0 || piece >= result.count || !out)
        return HALLER_ERR_ARGUMENT;
    return haller_word_image(photo_memory, photo_width, photo_height, photo_stride,
                             &result.words[piece], out, width, height);
}
