# Haller-2 lite on Goldfish (experimental)

[Haller](https://github.com/haller-project/haller) reads handwritten BIP39 seed words from a picture taken by the
camera of a signing device: it finds the words on the page, reads them, and can check the result against a
fingerprint or a Word Check Code written on the same page. Haller-2 is its current model. Goldfish already reads
handwritten words with its own word reader; this folder and `lib/haller/` are an experiment to see whether Haller-2
can run on the Goldfish board (Waveshare RP2350-Touch-LCD-2: RP2350A, 520 KB of SRAM, no PSRAM, 16 MB of flash).

"Haller-2 lite" is Haller-2 with 8-bit integer networks and memory-saving options in the engine. The board
firmware now runs Haller's int8 detector over the complete camera picture, refines it on the detected document
region when useful, and uses Haller's layout engine to group and order the word regions. Haller-2 Lite then reads
each word strip. Goldfish's camera/display drivers, word-review UI, BIP39 word list, checksum validation and seed
construction remain in place. Haller's page-level fingerprint and Word Check Code reading paths are not enabled;
Goldfish continues to review and validate the resulting words itself.

## Status

The int8 detector and reader self-test has now been run on a physical Waveshare board; the four detector/reader output hashes matched the published reference in both one-core and two-core modes. This verifies the network kernels, not camera handwriting accuracy. Where each statement comes from:

- **Same bits on the computer and on a Cortex-M33** (tested here, `haller/selftest/`): the 8-bit detector and
  reader give the same output bits on a computer and on an emulated Cortex-M33 (QEMU, machine `mps2-an505`, with the
  memory map of the RP2350), on one core and with the work split in two halves as the two cores of the board would
  do. The self test feeds pseudo-random pictures and strips: it shows that the bits match, not how well Haller reads.
  The detector takes the picture one row at a time from a callback, as a camera would deliver it, and holds only its
  own work area (about 61 KB at the board's picture size).
- **Accuracy** (measured on my test sets with the desktop build of the same engine; these results are not
  published yet): the memory-saving options give the same readings, page for page, as the engine without them. The
  8-bit networks and the board's smaller picture keep the number of seeds read exactly within about 1 % of the full
  engine, and no wrong seed was ever marked "Verified" (Verified: the words agree with the fingerprint or the Word
  Check Code written on the page). The evaluation of the full Haller-2 engine is published with the
  [haller-2 release](https://github.com/haller-project/haller/releases/tag/haller-2) (`EVALUATION.md`).
- **Time to read a page**: an estimate from the emulator (instruction counts and the cycle costs of the
  Cortex-M33): about 11 to 15 s for a 24-word page on both cores at 150 MHz. Not measured on the board.
- **Memory**: also an estimate, from reading the Goldfish sources. About 218 KB could be reused during a reading
  without any change to Goldfish (the camera frame, the preview buffer and the free heap). The engine needs 84 KB of
  working memory, a cache of 48 to 64 KB, and about 108 KB for the word search on a typical page, more on crowded
  pages. Gathering a few buffers that are idle during a reading into one block would be enough for about 90 % of
  the pages of my test sets; the rest needs a mode of the engine that stops cleanly and lets the user type the
  words, which is not written yet.
- **Still not done**: Haller's fingerprint and Word Check Code reading/verification flows are not enabled in Goldfish. The Haller detector and layout engine now find and order the words; Goldfish still owns word review, BIP39 validation and seed construction. Camera handwriting accuracy and the bounded-memory layout path still need validation on on-device captures.

## Layout

All paths are relative to `firmware/`.

| Path | What it is |
|---|---|
| `lib/haller/native/` | the Haller engine, copied unchanged from [seedsigner-haller](https://github.com/haller-project/seedsigner-haller), branch `haller-2-lite` (`lib/haller/SOURCE`) |
| `lib/haller/library.json` | PlatformIO library: the Haller page/layout engine and the 8-bit networks (`native/int8/hw8.c`) |
| `haller/vendor.sh` | makes the copy and records the git tree id of the copied directory |
| `haller/weights.py` | downloads, checks and converts the weights (below) |
| `haller/pio_weights.py` | PlatformIO pre-build script of the env `haller_selftest`: makes the weights at build time |
| `haller/selftest/` | self test of the networks, shared by the computer, QEMU and board builds; `expected.txt` holds its hashes |
| `src/haller/weights.S` | shared, flash-resident Haller-2 Lite weights for the signer and self-test |
| `src/haller_selftest/`, envs `haller_selftest` and `haller_selftest_3_5` | the self test as a board program, with the matching panel driver and visible progress screen |
| `haller/tests/` | tests run on a computer |
| `haller/comparison/` | a script that runs Goldfish's word reader and Haller-2 lite on the same pictures ([README](comparison/README.md)) |

**Why a copy and not a submodule or a subtree**: Goldfish builds with PlatformIO from its own tree, and the engine
lives in a subdirectory of a much larger repository (a fork of SeedSigner). A plain copy keeps the firmware build
self-contained. `haller/vendor.sh` records the git tree id of the copied directory. A tree id depends only on the
files, so `git rev-parse <commit>:src/seedsigner/helpers/haller/native` in seedsigner-haller gives the same id for
the commit the copy comes from, and `haller/tests/test_vendored.py` fails if a vendored file is edited here. Changes
to the engine are made in seedsigner-haller and copied again, never edited in place.

## Weights

No weights are committed. `haller/weights.py` downloads `haller-2.bin` and `SHA256SUMS` from the
[haller-2 release](https://github.com/haller-project/haller/releases/tag/haller-2), checks `SHA256SUMS` against a
hash written in the script and the weights against `SHA256SUMS`, then converts them with the vendored
`lib/haller/native/int8/hw8_ref.py`: 8-bit packing (`w8 = clip(round_half_even(w16 / 16), ±127)`), then the 16-bit
pairs read by the board's kernels. Both results are checked against hashes written in the script. Output:
`.pio/haller/`.

## Build and test

All commands run from `firmware/`.

On a computer (C compiler, `make`, `git`, Python 3 with numpy and pytest; the tests download the weights
themselves):

```bash
python -m pytest haller/tests                   # weights checks, self test, vendored copy unchanged
```

On an emulated Cortex-M33 (Arm GNU Toolchain `arm-none-eabi-gcc` with newlib-nano and rdimon, `make`,
`qemu-system-arm`):

```bash
python haller/weights.py                        # weights into .pio/haller
haller/selftest/run_qemu.sh                     # builds, runs under QEMU, compares with expected.txt
```

On the board:

```bash
pio test -e test_haller                       # synthetic native adapter smoke test
pio run -e rp2350_touch_lcd_2                  # signer with Haller-2 Lite word reader
pio run -e rp2350_touch_lcd_3_5                # 3.5-inch signer with Haller-2 Lite word reader
pio run -e haller_selftest                     # 2-inch int8 kernel self-test
pio run -e haller_selftest_3_5                 # 3.5-inch int8 kernel self-test
```

**Choose the firmware for the exact board model.** These are different pin maps and panel controllers; the
2-inch UF2 is not interchangeable with the 3.5-inch board's UF2. Each build includes the matching LCD driver
and backlight, and shows startup, per-test progress, and PASS/FAIL on the screen. This replaces the signer until
you flash it again. Hold BOOT while plugging in the board, copy the matching
`.pio/build/<target>/firmware.uf2` to the drive that appears, and let it reboot. The test runs without needing
a USB serial monitor; its hash report is sent if a serial monitor connects within 15 seconds after the tests
finish. The same hashes as `haller/selftest/expected.txt` mean that the board computes the same bits as the
computer. To restore the signer, build the matching production target (`rp2350_touch_lcd_2` or
`rp2350_touch_lcd_3_5`) and flash its UF2 the same way.

## Licenses

Goldfish is MIT licensed (`LICENSE`, Alby Inc.). The Haller engine in `lib/haller/native` is MIT licensed
(`lib/haller/LICENSE.md`, the license of the repository it is copied from); the correctly rounded math functions
in it come from CORE-MATH (MIT, notices in their files). The Haller-2 weights are published under the MIT license
with the haller-2 release. The self test and the scripts of this folder are MIT licensed, as the rest of Goldfish.
