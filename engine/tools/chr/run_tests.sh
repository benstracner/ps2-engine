#!/bin/bash
# Builds and runs the host test of the character: pass/fail checks, and contact sheets into outdir (PNG).
# The walk is repeated in the lakehouse when its level.bin is there.
#   run_tests.sh outdir [checks|sheets]
out=${1:?outdir}; what=${2:-all}; mkdir -p "$out"; out=$(cd "$out" && pwd); cd "$(dirname "$0")"; py=../../../.venv/bin/python; mkdir -p build
cc -std=gnu11 -O2 -g -Wall -Wno-misleading-indentation -o build/test test.c stub_level.c ../../src/game.c ../../src/character.c ../../src/dummy.c -lm || exit 2
lv=../../../levels/lakehouse/data/level.bin; cc -std=gnu11 -O2 -g -Wall -Wno-misleading-indentation -o build/test_level test_level.c ../../src/level.c ../../src/game.c ../../src/character.c ../../src/dummy.c -lm || exit 2
"$py" -c "
from PIL import Image
for i, n in enumerate(('chr_body', 'chr_head', 'dummy')): open('build/tex%d.raw' % i, 'wb').write(Image.open('out/' + n + '.png').tobytes())"
ok=0
[ $what = sheets ] || { ./build/test checks || ok=1; [ ! -f $lv ] || { echo "      the walk in $lv"; ./build/test_level $lv || ok=1; }; }
[ $what = checks ] || { ./build/test sheets "$out" && "$py" - "$out" <<'P'
import glob, os, sys
from PIL import Image
for f in glob.glob(sys.argv[1] + '/*.ppm'): Image.open(f).save(f[:-4] + '.png'); os.remove(f)
P
}
exit $ok
