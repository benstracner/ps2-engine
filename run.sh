#!/bin/bash
# Boot the game in PCSX2:  ./run.sh   (or an old demo: ./run.sh interior|lake)   The log goes to <folder>/build/pcsx2.log
cd "$(dirname "$0")"
n=${1:-lakehouse}; d=$n; [ "$n" = lakehouse ] && d=engine
elf="$PWD/$d/build/$n.elf"; [ -f "$elf" ] || elf="$PWD/prebuilt/$n.elf"
[ -f "$elf" ] || { echo "$elf not found: build it first (make -C $d)"; exit 1; }
app=${PCSX2:-$(ls -d /Applications/PCSX2*.app 2>/dev/null | sort -V | tail -1)}
[ -n "$app" ] || { echo "PCSX2 not found; set PCSX2=/path/to/PCSX2.app"; exit 1; }
bin=$(ls "$app"/Contents/MacOS/* | head -1); mkdir -p "$d/build"
exec "$bin" -batch -fastboot -logfile "$PWD/$d/build/pcsx2.log" -elf "$elf"
