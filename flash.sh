#!/usr/bin/env bash
# Flash sigil-scope to a board over its native USB port: ./flash.sh <board> <port | MAC | name in tools/boards.txt>
# Asks the chip what it is and backs up its whole flash first (SIGIL_SCOPE_BACKUPS, or
# ~/Documents/Rune/firmware/backups), once per board and day. Close Rune first: it holds the port.
set -euo pipefail
cd "$(dirname "$0")"
b=${1:?board}; port=${2:?port, MAC, or a name in tools/boards.txt}
# A port path, or resolved from a MAC / name to /dev/serial/by-id: ttyACM numbers move when boards come and go.
port=$(python3 "$(dirname "$0")/tools/port.py" "$port") || exit 1
[ -f "build/$b/flash_args" ] || { echo "build it first: ./build.sh $b"; exit 1; }
if [ -z "${IDF_PATH:-}" ]; then set +u; . ~/esp/esp-idf-v6.1.1/export.sh >/dev/null 2>&1; set -u; fi
# awk reads to the end (no early exit): under pipefail a cut-short esptool would end the script here.
mac=$(python -m esptool --chip esp32s3 -p "$port" --before usb-reset read-mac 2>/dev/null | awk '/^MAC:/ && !m {gsub(":","",$2); m=$2} END {print m}') || true
[ -n "$mac" ] || { echo "no ESP32-S3 answered on $port"; exit 1; }
backups=${SIGIL_SCOPE_BACKUPS:-$HOME/Documents/Rune/firmware/backups}
mkdir -p "$backups"
bak="$backups/$b-$mac-before-sigil-scope-$(date +%F).bin"
if [ ! -f "$bak" ]; then
  echo "== backing up the whole flash to $bak"
  python -m esptool --chip esp32s3 -p "$port" --before usb-reset read-flash 0 ALL "$bak"
fi
echo "== flashing sigil-scope ($b)"
(cd "build/$b" && python -m esptool --chip esp32s3 -p "$port" --before usb-reset --after hard-reset write-flash @flash_args)
