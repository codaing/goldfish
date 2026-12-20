# PlatformIO post-build script for the board: fails the build when the heap
# left after the static data is smaller than include/heap_budget.h promises
# (APP_HEAP_BYTES for the app, which the simulator gives it exactly, plus
# CORE_HEAP_BYTES for the Arduino core). Static data that grows past that has
# to lower APP_HEAP_BYTES, and the simulator then shows whether the app still
# fits: no more finding out on a board, as "Out of memory".
import os
import re
import subprocess

Import("env")  # noqa: F821


def budget(name):
    """The value of a #define in include/heap_budget.h: bytes, or (N * 1024)."""
    path = os.path.join(env["PROJECT_DIR"], "include", "heap_budget.h")  # noqa: F821
    m = re.search(r"^#define %s\s+\(?\s*(\d+)\s*(?:\*\s*(\d+)\s*)?\)?\s*$" % name, open(path).read(), re.M)
    if not m:
        print("Error: %s in %s isn't a number of bytes or (N * 1024)" % (name, path))
        env.Exit(1)  # noqa: F821
    return int(m.group(1)) * int(m.group(2) or 1)


def check(target, source, env):
    cc = env.subst("$CC")
    head, _, tail = cc.rpartition("gcc")   # arm-none-eabi-gcc -> arm-none-eabi-nm, wherever it lives
    nm = head + "nm" + tail
    syms = {}
    elf = env.subst("$BUILD_DIR/${PROGNAME}.elf")
    for line in subprocess.check_output([nm, elf], text=True).splitlines():
        parts = line.split()
        if len(parts) == 3 and parts[2] in ("end", "__HeapLimit"):
            syms[parts[2]] = int(parts[0], 16)
    heap = syms["__HeapLimit"] - syms["end"]
    need = budget("APP_HEAP_BYTES") + budget("CORE_HEAP_BYTES")
    print("Heap: %d bytes (app %d + core %d needed, %d to spare)"
          % (heap, budget("APP_HEAP_BYTES"), budget("CORE_HEAP_BYTES"), heap - need))
    # Verify the targeted kernel really linked into the SRAM startup-copy
    # section. On the 3.5-inch board the entire spare heap was < 1 KiB
    # before this change, so cap the kernel and preserve a little headroom.
    kernels = []
    for line in subprocess.check_output([nm, "-S", elf], text=True).splitlines():
        parts = line.split()
        if len(parts) == 4 and (parts[3] == "wide_2xg" or parts[3].startswith("wide_2xg.")):
            kernels.append((int(parts[0], 16), int(parts[1], 16), parts[3]))
    hot_ok = len(kernels) == 1 and all(0x20000000 <= addr and addr + size <= 0x20082000
                                     and 0 < size <= 512 for addr, size, _ in kernels)
    for addr, size, name in kernels:
        print("Haller MAC kernel %s: %d bytes at 0x%08x" % (name, size, addr))
    if not hot_ok:
        print("Error: Haller MAC kernel must be placed in SRAM and fit in 512 bytes")
    if heap < need + 256:
        print("Error: static data leaves %d bytes of heap; need %d plus 256 bytes margin" % (heap, need))
    if not hot_ok or heap < need + 256:
        # no image to flash by hand from the BOOT drive (the next build links again)
        for ext in ("uf2", "bin", "elf"):
            path = env.subst("$BUILD_DIR/${PROGNAME}.") + ext
            if os.path.exists(path):
                os.remove(path)
        env.Exit(1)


env.AddPostAction("buildprog", check)  # every build, also when nothing was relinked  # noqa: F821
