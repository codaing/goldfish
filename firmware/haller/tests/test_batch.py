"""Test the actual generated 3.5-inch engine with the pinned release weights.

The two detector captures in selftest.c deliberately differ. Their hashes
must remain identical to the original engine; caching e3 across passes would
break that contract. Check that the fast path actually runs at 288x224 and
that the larger canvas and portable weights use the streaming fallback.
"""
import subprocess
from pathlib import Path

import pytest

import hw8_batch

SELFTEST = Path(__file__).resolve().parents[1] / "selftest"
EXPECTED = (SELFTEST / "expected.txt").read_text().splitlines()

HARNESS = r"""
#include <assert.h>
#include <pthread.h>
#include "hw8.h"
#define main original_main
#include "host.c"
#undef main

static unsigned e5_events;
static void profile(void *ctx, int pass, int slot, int begin)
{
    (void)ctx;
    if (pass == 1 && slot == 4 && begin)
        e5_events++;
}
struct worker {
    void (*fn)(void *);
    void *arg;
};
static void *worker_entry(void *p)
{
    struct worker *w = p;
    w->fn(w->arg);
    return NULL;
}
static void threaded(void *ctx, void (*fn)(void *), void *a, void *b)
{
    (void)ctx;
    struct worker w = {fn, a};
    pthread_t t;
    if (pthread_create(&t, NULL, worker_entry, &w))
        abort();
    fn(b);
    if (pthread_join(t, NULL))
        abort();
}
int main(int argc, char **argv)
{
    hw8_set_profile(profile, NULL);
    if (argc > 4 && !strcmp(argv[4], "threaded"))
        hw8_set_parallel(threaded, NULL);
    int rc = original_main(argc, argv);
    printf("pass 1 e5 jobs %u\n", e5_events);
    return rc;
}
"""


@pytest.fixture(scope="module")
def binary(tmp_path_factory):
    tmp = tmp_path_factory.mktemp("batch")
    generated = hw8_batch.generate(tmp / "hw8.c")
    harness = tmp / "harness.c"
    harness.write_text(HARNESS)
    exe = tmp / "test_batch"
    subprocess.run([
        "cc", "-O2", "-ffp-contract=off", "-std=c99", "-Wall", "-Wextra", "-Werror",
        "-DHW8_GROUP=2", "-DHALLER_LAYER_PROFILE", "-pthread",
        "-I", str(SELFTEST), "-I", str(hw8_batch.SOURCE.parent),
        str(harness), str(SELFTEST / "selftest.c"), str(generated), "-o", str(exe),
    ], check=True)
    return exe


@pytest.mark.parametrize("height,width,offset,events,work", [
    (224, 288, 0, 1, 61216),
    (384, 480, 2, 24, 114736),
])
@pytest.mark.parametrize("mode", ["single", "split", "threaded"])
def test_board_batch(binary, weights_dir, height, width, offset, events, work, mode):
    out = subprocess.check_output([
        str(binary), str(weights_dir / "haller-2-board.bin"), str(height), str(width), mode
    ], text=True).splitlines()
    assert [line for line in out if "hash" in line] == EXPECTED[offset:offset + 2]
    assert f"pass 1 e5 jobs {events}" in out
    assert f"work {width}x{height} {work} bytes" in out


def test_portable_fallback(binary, weights_dir):
    out = subprocess.check_output([
        str(binary), str(weights_dir / "haller-2-int8.bin"), "224", "288", "single"
    ], text=True).splitlines()
    assert [line for line in out if "hash" in line] == EXPECTED[:2]
    assert "pass 1 e5 jobs 14" in out
