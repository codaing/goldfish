// The board's side of the Haller reading. The OV5640 JPEG hook is implemented
// by the camera driver (and enabled only in the diagnostic build); this
// whole-picture grayscale hook remains unused because the board lends no such buffer.
#include <stddef.h>
#include <stdint.h>
#include <pico/time.h>
#include "../app/qrscan.h"

// The engine paces its progress calls by a monotonic clock that the board's C library lacks (HALLER_PLATFORM_CLOCK):
// the microseconds since boot.
extern "C" int64_t haller_platform_clock_us(void) { return (int64_t)time_us_64(); }

const uint8_t *platform_camera_picture(int *width, int *height) {
    *width = *height = 0;
    return nullptr;
}

