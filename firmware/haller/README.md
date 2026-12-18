# Experimental Haller-2 Lite fallback

Pizza Bitcoiner's [Haller-2](https://github.com/haller-project/haller) is a
handwriting recognizer for SeedSigner. This branch ports its actual word
recognizer from the [experimental RP2350 port](https://github.com/haller-project/goldfish/tree/09395f584c85d231e34176482d37d819b9e347ba)
into Goldfish's normal Scan seed flow. The upstream detector, model and
sources are MIT licensed (see LICENSE, NOTICE.md and ../lib/haller/LICENSE.md).

## What runs on the signer

Goldfish still finds and orders words on the camera image and attempts its
existing recognizer first. When its score lead is too small, the same strip
is processed by Haller-2 Lite (local background subtraction, ruled-line
removal, word cropping and ink normalization), the upstream 8-bit reader
with its released weights, and Haller's CTC dictionary decoder with its
number/space grammar and four-letter abbreviations. A result is offered only
with a raw score lead of at least 7 and at least two surviving candidates;
otherwise the original uncertain suggestion remains. Scores are never
combined across models. Haller's threshold is experimental, not a measured
confidence probability for the Goldfish camera.

The word model is loaded from flash, the existing 53.5 KB heap workspace
and 29 KB loan are reused sequentially. The normalized input is capped at
176 pixels wide instead of Haller's 256; both working buffers are wiped after
Haller runs. The two RP2350 cores use Goldfish's existing parallel hook.
The BIP39 checksum and existing manual word-by-word review are unchanged.
No network, USB data, logging, saved photos or secret-dependent persistent
storage is added. The firmware build does not download weights.

The Haller learned **page detector**, layout/search, fingerprint and Word
Check Code are not integrated. The upstream RP2350 experiment estimates
that those components require substantial additional RAM; it is not yet a
complete signer port. A bad Goldfish crop still limits recognition.

## Build and reproduce

Both board firmware targets and the desktop/browser simulators enable the
fallback. Native legacy unit tests retain the existing bit-exact model;
`pio test -e test_haller` tests the new fallback with the real Haller model.

`reader.bin` is the reader-only part of the upstream two-output-group board
blob, SHA-256 `aa185adcf5e4de7fae9b87bb75b5e41f09b818584c0032e69d8dd37281fe03ae`.
It is checked every build by `embed_weights.py`, which also generates a
level-ordered dictionary trie from Goldfish's BIP39 table. To reproduce it
using Python with NumPy:

1. Download `haller-2.bin` from the [Haller-2 release](https://github.com/haller-project/haller/releases/tag/haller-2).
2. Run `python haller/regenerate_weights.py /path/to/haller-2.bin` from firmware/.
   The script verifies both upstream hashes and the reader-only output hash.

## Local measurements

The native test harness (not running on a physical camera or RP2350) used
250 synthetic lowercase word strips, 50 fixed random dictionary words in
each of Caveat, Dancing Script, Indie Flower, Pacifico and Shadows Into
Light. Results: original reader offered 219 correct words, one incorrect
word; with the Haller fallback it offered 234 correct words, one incorrect
word (87.6% → 93.6% correct offered). Top guesses were right for 243 and 247
respectively. Fonts may overlap training data, so these are not independent
real handwriting accuracy figures. The public 24-word sample shrunk to
480 pixels improved from 22 to 23 correct offered readings, and the two
other public sample pages kept their correct offered counts (12 each).
The tests cover the recovery of the previously missed word, a restricted
dictionary, a blank strip, insufficient workspace and scratch-buffer wipes.

To repeat the synthetic comparison, supply the five Google Fonts files
listed (with SHA-256 hashes) in `benchmark.py` and run
`python haller/benchmark.py /path/to/fonts` from firmware/ (Pillow and a C/C++ compiler).
Fonts are not redistributed here.

These results do not establish parity with SeedSigner on real photos. The
fallback may take longer when many words are uncertain. Physical hardware
testing and a larger held-out set of real photos are needed, especially
for the 3.5-inch camera. Use only public/dummy test words during evaluation.
