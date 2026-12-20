#pragma once
/*
 * Selective SRAM placement for the RP2350 signer. The vendored HW8_HOT
 * annotations mark six functions, but moving all six would spend the
 * signer heap. Put only the innermost DSP/MAC routine in the Pico SDK's
 * .time_critical.* section, which startup copies to SRAM.
 *
 * Line selection deliberately refers to the pinned, unmodified hw8.c:
 * a vendor update that moves/adds a marker must revisit these definitions.
 * The host uses the same annotation in regression tests (without ARM DSP).
 */
#if !defined(HW8_HOT) && ((defined(HALLER_READER) && defined(__ARM_FEATURE_DSP) && defined(__thumb2__)) || defined(HALLER_TEST_SRAM))
#define HALLER_SRAM_TAG_I(n) HALLER_SRAM_AT_##n
#define HALLER_SRAM_TAG(n) HALLER_SRAM_TAG_I(n)
#define HW8_HOT HALLER_SRAM_TAG(__LINE__)
/* wide_2xg: shared exact inner MAC loop, used by detector/head/reader. */
#define HALLER_SRAM_AT_316 __attribute__((noinline, noclone, section(".time_critical.hw8.wide_2xg")))
/* Other marked routines stay in flash. */
#define HALLER_SRAM_AT_379
#define HALLER_SRAM_AT_407
#define HALLER_SRAM_AT_471
#define HALLER_SRAM_AT_745
#define HALLER_SRAM_AT_1200
#endif
