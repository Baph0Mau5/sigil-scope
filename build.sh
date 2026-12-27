#!/usr/bin/env bash
# Build sigil-scope for one board, or all: ./build.sh xiao-esp32s3-sense | xiao-esp32s3 | esp32s3 | lilygo-t-deck-plus | lilygo-t-watch-ultra | all
# Needs ESP-IDF 6.1.1 (NoModem's version): . ~/esp/esp-idf-v6.1.1/export.sh
set -euo pipefail
cd "$(dirname "$0")"
boards=()
if [ "${1:-}" = all ]; then for f in sdkconfig.board.*; do boards+=("${f#sdkconfig.board.}"); done
elif [ -n "${1:-}" ] && [ -f "sdkconfig.board.$1" ]; then boards=("$1")
else echo "usage: $0 <board>|all; boards: $(ls sdkconfig.board.* | sed 's/sdkconfig.board.//' | tr '\n' ' ')"; exit 1; fi
if [ -z "${IDF_PATH:-}" ]; then . ~/esp/esp-idf-v6.1.1/export.sh >/dev/null; fi
for b in "${boards[@]}"; do
  echo "== $b"
  idf.py -B "build/$b" -D BOARD="$b" -D SDKCONFIG="build/$b/sdkconfig" set-target esp32s3 >/dev/null
  idf.py -B "build/$b" -D BOARD="$b" -D SDKCONFIG="build/$b/sdkconfig" build
done
