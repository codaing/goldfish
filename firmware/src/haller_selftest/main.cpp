// Test firmware, not the signer: self test of the Haller-2 lite int8 networks on the board (haller/selftest).
// Runs the board picture size (288 x 224) and the engine's default size (480 x 384) on one core, then on both cores,
// and prints over USB serial the hash lines of haller/selftest/expected.txt, the work size and the time of each step.
// Weights: the board blob of haller/weights.py, in flash, read in place; hot kernels in SRAM (HW8_HOT).
#include <Arduino.h>
#include <hardware/sync.h>
#include <stdarg.h>
#include <stdio.h>

#include "selftest.h"

extern "C" const uint8_t hw8_weights[], hw8_weights_end[];

static uint32_t work[120 * 1024 / 4];
static hw8_detector det;
static hw8_reader rdr;

// Keep the self-test independent of the USB host: some bootloaders and serial monitors
// reconnect after the application starts. Buffer the short report while the networks run.
static char serial_log[2048];
static size_t serial_log_size;

static void append_log(const char *format, ...)
{
    if (serial_log_size >= sizeof serial_log)
        return;
    va_list args;
    va_start(args, format);
    const size_t left = sizeof serial_log - serial_log_size;
    const int n = vsnprintf(serial_log + serial_log_size, left, format, args);
    va_end(args);
    if (n > 0) {
        const size_t written = (size_t)n < left ? (size_t)n : left - 1;
        serial_log_size += written;
    }
}

static void send_log_when_connected()
{
    // Wait after the test, not before it. A missing USB serial host must never
    // prevent the firmware from booting or running the self-test.
    const uint32_t start = millis();
    while (!Serial && millis() - start < 15000)
        delay(10);
    if (Serial && serial_log_size) {
        Serial.write((const uint8_t *)serial_log, serial_log_size);
        Serial.flush();
    }
}

// second core: one job at a time, handed over through a shared slot (the multicore FIFO is left to the core library)
static void (*volatile job_fn)(void *);
static void *volatile job_arg;

void setup1() {}

void loop1()
{
    void (*f)(void *) = job_fn;
    if (f) {
        __dmb();
        f(job_arg);
        __dmb();
        job_fn = nullptr;
    }
}

static void two_cores(void *, void (*job)(void *), void *arg0, void *arg1)
{
    job_arg = arg1;
    __dmb();
    job_fn = job;
    job(arg0);
    while (job_fn)
        tight_loop_contents();
    __dmb();
}

static int64_t now_us() { return (int64_t)time_us_64(); }

static bool run(const char *label)
{
    static const int sizes[2][2] = {{224, 288}, {384, 480}};
    append_log("%s\n", label);
    for (const auto &hw : sizes) {
        haller_selftest_result r;
        const int e = haller_selftest(&det, &rdr, hw[0], hw[1], work, sizeof work, now_us, &r);
        if (e) {
            append_log("self test failed (%d)\n", e);
            return false;
        }
        append_log("work %dx%d %u bytes\n", hw[1], hw[0], (unsigned)r.detector_work);
        append_log("detector %dx%d hash %016llx\n", hw[1], hw[0], (unsigned long long)r.detector_hash);
        append_log("detector+reader hash %016llx\n", (unsigned long long)r.hash);
        append_log("time detector %lld ms, reader %lld ms (20 strips)\n", (long long)(r.detector_us / 1000),
                      (long long)(r.reader_us / 1000));
    }
    return true;
}

void setup()
{
    Serial.begin(115200);
    if (hw8_open(hw8_weights, (size_t)(hw8_weights_end - hw8_weights), &det, &rdr)) {
        append_log("weights: invalid blob\n");
    } else {
        hw8_set_parallel(nullptr, nullptr);
        if (run("one core")) {
            hw8_set_parallel(two_cores, nullptr);
            run("two cores");
        }
        append_log("done\n");
    }
    send_log_when_connected();
}

void loop() { delay(1000); }
