#!/bin/bash
# Boot an ELF in PCSX2 with a private profile, wait for it to print "TEST DONE" on the EE console, then stop it.
#   tools/pcsx2/ps2test.sh game.elf outdir [max_seconds=40] [game args...]
# The game's host: folder is <outdir>/host (screenshots written there are converted to PNG). Log: <outdir>/emu.log.
# Exit status: 0 = TEST DONE seen, 1 = timeout or crash. Your own PCSX2 settings are never touched; the BIOS is copied
# (VU1 is timed honestly: the "instant VU1" speed hack and threaded VU1 are switched off here.)
# from them into the private profile (outdir must stay out of git). Runs with different outdirs can go in parallel.
elf=$1; out=$2; max=${3:-40}; shift; shift; shift
[ -f "$elf" ] && [ -n "$out" ] || { sed -n 2,7p "$0"; exit 2; }
here=$(cd "$(dirname "$0")" && pwd); app=${PCSX2:-$(ls -d /Applications/PCSX2*.app | sort -V | tail -1)}
user="$HOME/Library/Application Support/PCSX2"
mkdir -p "$out"; out=$(cd "$out" && pwd); d="$out/profile/PCSX2"
rm -rf "$out/profile" "$out/host" "$out/emu.log"; mkdir -p "$d/inis" "$d/bios" "$out/host"
cp "$user"/bios/*.* "$d/bios/" 2>/dev/null
sed -E -e 's/^HostFs = .*/HostFs = true/' -e 's/^Enable(EE|IOP)Console = .*/Enable\1Console = true/' -e 's/^OutputMuted = .*/OutputMuted = true/' \
  -e 's/^ConfirmShutdown = .*/ConfirmShutdown = false/' -e 's/^upscale_multiplier = .*/upscale_multiplier = 1/' -e 's/^Slot([12])_Enable = .*/Slot\1_Enable = false/' \
  -e 's/^SDL = .*/SDL = false/' -e 's/^vu1Instant = .*/vu1Instant = false/' -e 's/^vuThread = .*/vuThread = false/' -e '/ = SDL-0/d' -e '/^RecursivePaths/d' -e '/^Paths = /d' \
  -e "s/^BIOS = *\$/BIOS = $(cd "$d/bios" && ls *.bin | head -1)/" "$user/inis/PCSX2.ini" > "$d/inis/PCSX2.ini"
cp "$elf" "$out/host/game.elf"
args=(); [ $# -gt 0 ] && args=(-gameargs "$*")
"$app/Contents/MacOS/PCSX2" -datapath "$out/profile" -batch -nogui -fastboot -logfile "$out/emu.log" -elf "$out/host/game.elf" "${args[@]}" >/dev/null 2>&1 &
p=$!; ok=1
for ((i = 0; i < max * 5; i++)); do
  sleep 0.2
  grep -aq 'TEST DONE' "$out/emu.log" 2>/dev/null && { ok=0; break; }
  kill -0 $p 2>/dev/null || break
done
kill $p 2>/dev/null; wait $p 2>/dev/null
grep -aE 'PERF|PROF|TEST|ASSERT|TLB Miss|xception|SHOT' "$out/emu.log" | sed 's/^\[ *[0-9.]*\] //'
rm -rf "$out/profile" "$out/host/game.elf"
py="$here/../../.venv/bin/python"; [ -x "$py" ] || py=python3
"$py" - "$out/host" <<'P'
import glob, sys
from PIL import Image
for f in glob.glob(sys.argv[1] + '/*.tga'):
    Image.open(f).convert('RGB').resize((640, 448), Image.BILINEAR).save(f[:-4] + '.png')
P
[ $ok = 0 ] || echo "ps2test: no TEST DONE after $((i / 5)) s, see $out/emu.log" >&2
exit $ok
