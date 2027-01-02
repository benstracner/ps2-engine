#!/bin/bash
# Builds and runs the host test of the character: pass/fail checks, and contact sheets into outdir (PNG).
# The walk is repeated in the lakehouse when its level.bin is there.
#   run_tests.sh outdir [checks|sheets|swings]
out=${1:?outdir}; what=${2:-all}; mkdir -p "$out"; out=$(cd "$out" && pwd); cd "$(dirname "$0")"; py=../../../.venv/bin/python; mkdir -p build
cc -std=gnu11 -O2 -g -Wall -Wno-misleading-indentation -o build/test test.c stub_level.c ../../src/game.c ../../src/character.c ../../src/dummy.c ../../src/sword.c -lm || exit 2
lv=../../../levels/lakehouse/data/level.bin; cc -std=gnu11 -O2 -g -Wall -Wno-misleading-indentation -o build/test_level test_level.c ../../src/level.c ../../src/game.c ../../src/character.c ../../src/dummy.c ../../src/sword.c -lm || exit 2
"$py" -c "
from PIL import Image
for i, n in enumerate(('chr_body', 'chr_head', 'dummy', 'sword')): open('build/tex%d.raw' % i, 'wb').write(Image.open('out/' + n + '.png').tobytes())"
ok=0
if [ $what != sheets ] && [ $what != swings ]; then       # four programs side by side, printed one after the other
  ./build/test checks > build/out1 & a=$!; b=; d=; e=
  if [ -f $lv ]; then ./build/test_level $lv > build/out2 & b=$!; ./build/test_level $lv swings > build/out3 & d=$!; ./build/test_level $lv hurts > build/out4 & e=$!; fi
  wait $a || ok=1; cat build/out1
  [ -z "$b" ] || { wait $b || ok=1; echo "      the walk in $lv"; cat build/out2; wait $d || ok=1; echo "      swings in $lv"; cat build/out3; wait $e || ok=1; echo "      health in $lv"; cat build/out4; }
fi
[ $what = checks ] || { ./build/test sheets "$out" $([ $what = swings ] && echo swings) && "$py" - "$out" <<'P'
import glob, os, sys
from PIL import Image
for f in glob.glob(sys.argv[1] + '/*.ppm'): Image.open(f).save(f[:-4] + '.png'); os.remove(f)
P
}
exit $ok
