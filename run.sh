#!/bin/bash
# Boot the game in PCSX2:  ./run.sh [level]   The log goes to engine/build/pcsx2.log
cd "$(dirname "$0")"
n=${1:-lakehouse}; elf="$PWD/engine/build/$n.elf"
[ -f "$elf" ] || { echo "$elf not found: build it first (make -C engine)"; exit 1; }
app=${PCSX2:-$(ls -d /Applications/PCSX2*.app 2>/dev/null | sort -V | tail -1)}
[ -n "$app" ] || { echo "PCSX2 not found; set PCSX2=/path/to/PCSX2.app"; exit 1; }
bin=$(ls "$app"/Contents/MacOS/* | head -1)
exec "$bin" -batch -fastboot -logfile "$PWD/engine/build/pcsx2.log" -elf "$elf"
