#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Haller-2 Lite detects the complete photo, including the document and individual word regions.
// Haller's layout engine groups and orders the detected words. The result is kept as geometry only;
// Goldfish still crops the words, presents the review UI, and validates the BIP-39 seed.
//
// The photo is grayscale, one byte per pixel. The detector fits the whole image into its input
// while preserving aspect ratio, then refines the detection on the document region when useful.
// Each detected word is expressed in a common, tilted coordinate system so the existing band
// capture and strip extraction code can use it.
//
// Haller's page-level fingerprint and Word Check Code reading are not enabled here: Goldfish's
// existing review and BIP-39 validation remain responsible for accepting the seed.

// Temporary detector/search buffers are wiped before return; Page holds only geometry.

#define PAGE_MAX_WORDS 160

typedef struct PageWord {
    float u0, u1, v0, v1;   // the word's box along the tilt (u across, v down)
    float u_text;           // where its letters start: u0 without a row number joined in front
    int column;             // column group when known; Haller's flattened layouts use 0
    bool guessed;           // no ink found here, but the rows around it leave a gap for a word
    bool unsure;            // as narrow as a stray, kept for a short word that reaches up and down ("day"): a word only if read
    bool edge;              // every letter is next to the table round the page: a corner if short, kept only in a column
    bool apart;             // off the columns, not on a row of theirs (a title, a note): after them in reading order
} PageWord;

typedef struct Page {
    int w, h;
    float cos_a, sin_a;     // tilt: u = x cos + y sin, v = -x sin + y cos
    int n;
    PageWord words[PAGE_MAX_WORDS];
} Page;

// gray: w x h, one byte per pixel. False if no rows of words were found.
#ifdef __cplusplus
extern "C" {
#endif
bool page_find(const uint8_t *gray, int w, int h, Page *page);
// Board path: the caller lends a disposable search arena (the camera still buffer after its
// preview copy). The arena is wiped before return; the photo must remain valid during the call.
bool page_find_with_workspace(const uint8_t *gray, int w, int h, void *search, size_t search_size, Page *page);
// Short diagnostic for the last failed board/native page detection.
const char *page_find_diagnostic(void);
#ifdef __cplusplus
}
#endif
// The strip of page->words[i], WR_H x WR_W (word_reader.h).
void page_strip(const uint8_t *gray, const Page *page, int i, uint8_t *strip);
// The same strip cut from a sharper picture of the same view, `zoom` times
// page->w x page->h, of which only rows [y0, y0 + rows) are given (a band:
// the board can't hold the whole picture), with the word moved by (dx, dy)
// pixels of that picture. page_strip_rows says which rows the strip needs,
// [*y0, *y1), with `margin` more on each side; rows it needs but the band
// lacks are taken from the band's nearest edge. Returns how many columns of
// the strip are the word's (the rest is plain paper).
void page_strip_rows(const Page *page, int i, int zoom, int margin, int *y0, int *y1);
int page_strip_band(const uint8_t *band, int y0, int rows, int zoom, int dx, int dy, const Page *page, int i,
                    uint8_t *strip);
// The sharper picture is a later frame: the hand moves, and the camera's
// bigger output needn't line up exactly. Where word i moved to in it, as
// (*dx, *dy) in its pixels: the band, shrunk by zoom, is slid against `ref`
// (the picture page_find saw, or a copy of it at rw x rh) by up to PAGE_SHIFT
// pixels each way around the word, and the best match wins.
#define PAGE_SHIFT 6
void page_band_shift(const uint8_t *ref, int rw, int rh, const uint8_t *band, int y0, int rows, int zoom,
                     const Page *page, int i, int *dx, int *dy);
// Word i widened to the ink along its row in the band (moved by dx, dy, as
// page_band_shift found): the preview misses faint letters, most often at a
// word's ends. Never into another piece of the row. Before page_strip_band.
void page_band_refine(const uint8_t *band, int y0, int rows, int zoom, int dx, int dy, Page *page, int i);
// Corners of a word's box in image pixels (x0, y0 .. x3, y3), for drawing it.
void page_corners(const Page *page, int i, float xy[8]);
// The Check words list: one slot per piece, in reading order. With more
// slots than the seed has words (`want`, 12 or 24), the pieces that can't be
// words of it go until it has `want`: unread pieces (those set apart from the
// columns first, then the narrowest), then read pieces set apart (a title, a
// fingerprint, a note). Read words in the columns and guessed rows stay; if
// dropping the others isn't enough, or a list taken for 12 words has more
// than 16 slots (it may be a 24-word page), nothing goes (the user removes
// what's extra). pieces[i] is a
// page word, ok[i] whether it was read; keep[i] says whether it stays.
// Returns how many stay.
int page_fit_slots(const Page *page, const uint8_t *pieces, const bool *ok, int n, int want, bool *keep);
