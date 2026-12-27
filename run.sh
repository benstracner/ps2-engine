#!/bin/bash
# Boot a demo in PCSX2:  ./run.sh interior|lake   (log goes to <demo>/build/pcsx2.log)
cd "$(dirname "$0")"
d=${1:-interior}; elf="$PWD/$d/build/$d.elf"; [ -f "$elf" ] || elf="$PWD/prebuilt/$d.elf"
app=${PCSX2:-$(ls -d /Applications/PCSX2*.app 2>/dev/null | sort -V | tail -1)}
[ -n "$app" ] || { echo "PCSX2 not found; set PCSX2=/path/to/PCSX2.app"; exit 1; }
bin=$(ls "$app"/Contents/MacOS/* | head -1); mkdir -p "$d/build"
exec "$bin" -batch -fastboot -logfile "$PWD/$d/build/pcsx2.log" -elf "$elf"
