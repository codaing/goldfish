#!/usr/bin/env bash
# Build page_cli and board_cli (the firmware's page + word reader, native) for eval_pages.py.
set -euo pipefail
cd "$(dirname "$0")"
FW=..
WALLY=$FW/.pio/libdeps/test/libwally-core
LVGL=$FW/.pio/libdeps/sim/lvgl   # board_cli's fit.h (the simulator's camera) includes LVGL's qrcodegen.h

# capture.py calls this script after the diagnostic UF2 has been flashed. Make
# its native analysis tools self-contained: fetch the pinned PlatformIO packages
# on first run instead of stopping with a manual-install message.
ensure_package() {
    local env="$1" file="$2" label="$3"
    [ -f "$file" ] && return
    command -v pio >/dev/null 2>&1 || {
        echo "PlatformIO CLI missing; install PlatformIO, then rerun this command." >&2
        exit 1
    }
    echo "$label missing; installing PlatformIO packages for env '$env'..."
    (cd "$FW" && pio pkg install -e "$env")
    [ -f "$file" ] || {
        echo "$label still missing after 'pio pkg install -e $env' in firmware/." >&2
        exit 1
    }
}
ensure_package test "$WALLY/include/wally_core.h" libwally
ensure_package sim "$LVGL/src/libs/qrcode/qrcodegen.h" LVGL
mkdir -p out/obj
DEF="-DWALLY_ABI_NO_ELEMENTS"
if [ ! -f out/obj/wally.o ] || [ build.sh -nt out/obj/wally.o ]; then
    gcc -O2 -w $DEF -DBUILD_MINIMAL -I../fuzz/wally_config -I$FW/lib/wally/config -I$WALLY -I$WALLY/src \
        -I$WALLY/src/ccan -I$WALLY/src/secp256k1/include -c $FW/lib/wally/wally_amalgamation.c -o out/obj/wally.o
fi
g++ -std=gnu++17 -O2 -w $DEF -I$FW/include -I$WALLY/include -I$FW/src/app -o out/page_cli page_cli.cpp \
    $FW/src/app/page_reader.cpp $FW/src/app/word_reader.cpp $FW/src/app/seed_create.cpp $FW/src/app/bip39_english.cpp \
    $FW/src/app/seedqr.cpp out/obj/wally.o
g++ -std=gnu++17 -O2 -w $DEF -I$FW/include -I$WALLY/include -I$FW/src/app -I$LVGL -o out/board_cli board_cli.cpp \
    $FW/src/app/page_reader.cpp $FW/src/app/word_reader.cpp $FW/src/app/seed_create.cpp $FW/src/app/bip39_english.cpp \
    $FW/src/app/seedqr.cpp out/obj/wally.o
echo "built out/page_cli, out/board_cli"
