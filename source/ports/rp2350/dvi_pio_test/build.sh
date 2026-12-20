#!/usr/bin/env bash
# usage: dvi_pio_test/build.sh [BOARD]   (default waveshare_rp2350_pizero); run inside devbox
# Output: ports/rp2350/build/dvi_pio_test-<board>/dvi_pio_test.uf2
set -e
here=$(cd "$(dirname "$0")" && pwd)
sdks=$(cd "$here/../../../.." && pwd)/sdks
board=${1:-waveshare_rp2350_pizero}
export PICO_SDK_PATH=${PICO_SDK_PATH:-$sdks/pico-sdk}
out=$here/../build/dvi_pio_test-$board
cmake -S "$here" -B "$out" -G Ninja -DGALAGINO_BOARD="$board"
cmake --build "$out"
