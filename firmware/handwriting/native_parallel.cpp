// The native camera-analysis tools run the same Haller pipeline serially.
// Firmware and simulator builds replace this with their platform scheduler.
void platform_parallel(void (*fn)(void *), void *a, void *b) {
    (void)b;
    if (fn) fn(a);
}
