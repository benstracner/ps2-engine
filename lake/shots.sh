#!/bin/sh
# render the standard review views into build/sheet.png
cd "$(dirname "$0")"
i=0; files=""
while read name x y z yaw pitch; do
  [ -z "$name" ] && continue
  ./build/host --cam $x $y $z $yaw $pitch build/shot_$name.ppm 2>&1 | tail -1 | sed "s/^/$name: /"
  files="$files build/shot_$name.ppm"
done <<VIEWS
a -12 -99 -95 -0.40 0.02
b -11.8 -99 -112 -0.02 -0.02
c 40 -99 -150 0.9 0.0
d -60 -99 -120 -1.2 -0.05
VIEWS
python3 - $files <<'PY'
import sys
from PIL import Image
fs = sys.argv[1:]
im = Image.new('RGB', (1280, 448 * ((len(fs) + 1) // 2)))
for i, f in enumerate(fs): im.paste(Image.open(f), ((i % 2) * 640, (i // 2) * 448))
im.save('build/sheet.png')
PY
