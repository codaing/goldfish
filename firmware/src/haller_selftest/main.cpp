// Test firmware, not the signer: Haller-2 lite int8 network self-test.
#include <Arduino.h>
#include <hardware/sync.h>
#include <lvgl.h>
#include <stdarg.h>
#include <stdio.h>

#include "../board/display.h"
#include "selftest.h"

extern "C" const uint8_t hw8_weights[], hw8_weights_end[];

static uint32_t work[120 * 1024 / 4];
static hw8_detector det;
static hw8_reader rdr;
static lv_obj_t *status_label;

// The self-test has no touch or signer UI, but it must make boot visible.
// Use the same panel driver/backlight as the production board firmware.
static void show_status(const char *text)
{
    if (!status_label) {
        lv_obj_t *screen = lv_obj_create(nullptr);
        lv_obj_set_style_bg_color(screen, lv_color_hex(0x101820), 0);
        lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(screen, 0, 0);
        lv_screen_load(screen);
        status_label = lv_label_create(screen);
        lv_obj_set_width(status_label, lv_pct(90));
        lv_obj_set_style_text_color(status_label, lv_color_hex(0xFFFFFF), 0);
        lv_obj_set_style_text_align(status_label, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_center(status_label);
    }
    lv_label_set_text(status_label, text);
    lv_obj_center(status_label);
    // Flush the changed screen now, before entering a long inference.
    lv_timer_handler();
    delay(20);
    lv_timer_handler();
}

// Keep the self-test independent of the USB host. Buffer the report while
// the networks run, then send it if a serial monitor connects.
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
    const uint32_t start = millis();
    while (!Serial && millis() - start < 15000)
        delay(10);
    if (Serial && serial_log_size) {
        Serial.write((const uint8_t *)serial_log, serial_log_size);
        Serial.flush();
    }
}

// second core: one job at a time, handed over through a shared slot.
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
        char message[80];
        snprintf(message, sizeof message, "HALLER-2 LITE\n%s\n%dx%d\nRunning...", label, hw[1], hw[0]);
        show_status(message);

        haller_selftest_result r;
        const int e = haller_selftest(&det, &rdr, hw[0], hw[1], work, sizeof work, now_us, &r);
        if (e) {
            append_log("self test failed (%d)\n", e);
            show_status("SELF-TEST FAILED\nSee USB serial");
            return false;
        }
        append_log("work %dx%d %u bytes\n", hw[1], hw[0], (unsigned)r.detector_work);
        append_log("detector %dx%d hash %016llx\n", hw[1], hw[0], (unsigned long long)r.detector_hash);
        append_log("detector+reader hash %016llx\n", (unsigned long long)r.hash);
        append_log("time detector %lld ms, reader %lld ms (20 strips)\n", (long long)(r.detector_us / 1000),
                   (long long)(r.reader_us / 1000));
        snprintf(message, sizeof message, "HALLER-2 LITE\n%s\n%dx%d\nPASS", label, hw[1], hw[0]);
        show_status(message);
    }
    return true;
}

void setup()
{
    Serial.begin(115200);
    lv_init();
    lv_tick_set_cb([]() -> uint32_t { return millis(); });
    display_init();
    show_status("HALLER-2 LITE\nStarting...");

    if (hw8_open(hw8_weights, (size_t)(hw8_weights_end - hw8_weights), &det, &rdr)) {
        append_log("weights: invalid blob\n");
        show_status("WEIGHTS INVALID\nSelf-test stopped");
    } else if (run("one core")) {
        hw8_set_parallel(two_cores, nullptr);
        if (run("two cores")) {
            append_log("done\n");
            show_status("HALLER-2 LITE\nSELF-TEST PASSED\nConnect USB for report");
        }
    }
    send_log_when_connected();
}

void loop()
{
    lv_timer_handler();
    delay(5);
}
