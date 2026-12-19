#!/usr/bin/env bash
# Build the firmware's Haller page detector + word reader as native camera tools.
set -euo pipefail
cd "$(dirname "$0")"
FW=..
WALLY=$FW/.pio/libdeps/test/libwally-core
LVGL=$FW/.pio/libdeps/sim/lvgl
HALLER=$FW/lib/haller/native
WEIGHTS=$FW/.pio/haller
OUT=out
OBJ=$OUT/obj

PIO="$(command -v pio || true)"
if [ -z "$PIO" ] && [ -x "$HOME/pio/bin/pio" ]; then PIO="$HOME/pio/bin/pio"; fi

ensure_package() {
    local env="$1" file="$2" label="$3"
    [ -f "$file" ] && return
    [ -n "$PIO" ] || {
        echo "PlatformIO CLI missing; add ~/pio/bin to PATH or set PIO=~/pio/bin/pio." >&2
        exit 1
    }
    echo "$label missing; installing PlatformIO packages for env '$env'..."
    (cd "$FW" && "$PIO" pkg install -e "$env")
    [ -f "$file" ] || {
        echo "$label still missing after 'pio pkg install -e $env' in firmware/." >&2
        exit 1
    }
}
ensure_package test "$WALLY/include/wally_core.h" libwally
ensure_package sim "$LVGL/src/libs/qrcode/qrcodegen.h" LVGL

# The exact Haller-2 Lite model used by the firmware. weights.py verifies the
# upstream release checksums before producing the board-format weight blob.
mkdir -p "$WEIGHTS" "$OBJ"
if python3 -c 'import numpy' >/dev/null 2>&1; then
    python3 "$FW/haller/weights.py" --out "$WEIGHTS" >/dev/null
elif command -v uv >/dev/null 2>&1; then
    uv run --quiet --with numpy python "$FW/haller/weights.py" --out "$WEIGHTS" >/dev/null
else
    echo "Haller model generation needs numpy (install numpy or install uv)." >&2
    exit 1
fi

DEF="-DWALLY_ABI_NO_ELEMENTS"
if [ ! -f "$OBJ/wally.o" ] || [ "$FW/lib/wally/wally_amalgamation.c" -nt "$OBJ/wally.o" ]; then
    gcc -O2 -w $DEF -DBUILD_MINIMAL -I../fuzz/wally_config -I$FW/lib/wally/config -I$WALLY -I$WALLY/src \
        -I$WALLY/src/ccan -I$WALLY/src/secp256k1/include -c $FW/lib/wally/wally_amalgamation.c -o "$OBJ/wally.o"
fi

# Match lib/haller/library.json: the lean search/layout engine and int8 network.
HFLAGS=(-O2 -ffp-contract=off -std=gnu99 -DHW8_GROUP=2 -DHW_LEAN_SEARCH
        -DHW_BOX_CAPACITY=80 -DHW_MAPS_VALUES=4096 -DHW_LINK_Q=8 -DHW_LINE_MEMOS=1
        -DHW_DETECTOR_WIDTH=224 -DHW_DETECTOR_HEIGHT=160 -DHW_LEAN_RESAMPLE
        -I"$HALLER" -I"$HALLER/int8" -I"$FW/src/app" -I"$FW/include")
HALLER_SOURCES=(
    "$HALLER/haller.c" "$HALLER/handwriting.c" "$HALLER/harness.c"
    "$HALLER/hw_read.c" "$HALLER/hw_search.c" "$HALLER/hw_maps.c"
    "$HALLER/hw_layout.c" "$HALLER/hw_numbers.c" "$HALLER/hw_find.c"
    "$HALLER/hw_words.c" "$HALLER/hw_reading.c" "$HALLER/hw_bip39.c"
    "$HALLER/hw_verify.c" "$HALLER/hw_seed.c" "$HALLER/hw_settings_default.c"
    "$HALLER/hw_math.c" "$HALLER/hw_exp.c" "$HALLER/hw_log.c"
    "$HALLER/hw_hypot.c" "$HALLER/hw_atan2.c" "$HALLER/hw_sin.c" "$HALLER/hw_cos.c"
    "$HALLER/int8/hw8.c" "$FW/src/app/haller_detector.c"
)
HALLER_OBJECTS=()
for src in "${HALLER_SOURCES[@]}"; do
    obj="$OBJ/haller_$(basename "${src%.c}").o"
    gcc "${HFLAGS[@]}" -c "$src" -o "$obj"
    HALLER_OBJECTS+=("$obj")
done

WEIGHT_FILE="$(cd "$WEIGHTS" && pwd)/haller-2-board.bin"
WEIGHT_DEFINE="-DHW8_WEIGHTS_FILE=\\"$WEIGHT_FILE\\""
g++ -c -x assembler-with-cpp "$WEIGHT_DEFINE" \
    "$FW/src/haller/weights.S" -o "$OBJ/hw8_weights.o"

CXXFLAGS=(-std=gnu++17 -O2 -w $DEF -DHW8_WORD_READER
          -I"$FW/include" -I"$WALLY/include" -I"$FW/src/app"
          -I"$HALLER" -I"$HALLER/int8")
APP_SOURCES=(
    "$FW/src/app/page_reader.cpp" "$FW/src/app/word_reader.cpp"
    "$FW/src/app/seed_create.cpp" "$FW/src/app/bip39_english.cpp"
    "$FW/src/app/seedqr.cpp" "$FW/src/app/haller_page.cpp"
    native_parallel.cpp
)
APP_OBJECTS=()
for src in "${APP_SOURCES[@]}"; do
    obj="$OBJ/app_$(basename "${src%.cpp}").o"
    g++ "${CXXFLAGS[@]}" -c "$src" -o "$obj"
    APP_OBJECTS+=("$obj")
done

LINK=("${APP_OBJECTS[@]}" "${HALLER_OBJECTS[@]}" "$OBJ/hw8_weights.o" "$OBJ/wally.o" -lm)
g++ -std=gnu++17 -O2 -w $DEF -DHW8_WORD_READER -I"$FW/include" -I"$WALLY/include" \
    -I"$FW/src/app" -I"$HALLER" -I"$HALLER/int8" \
    -o "$OUT/page_cli" page_cli.cpp "${LINK[@]}"
g++ -std=gnu++17 -O2 -w $DEF -DHW8_WORD_READER -I"$FW/include" -I"$WALLY/include" \
    -I"$FW/src/app" -I"$HALLER" -I"$HALLER/int8" -I"$LVGL" \
    -o "$OUT/board_cli" board_cli.cpp "${LINK[@]}"
echo "built Haller-backed $OUT/page_cli, $OUT/board_cli (86,400-byte search workspace)"
