#!/bin/sh
# Build the UI simulator on the PC and render every screen to docs/img/screens/*.png (needs gcc and Python with Pillow).
set -e
cd "$(dirname "$0")/.."
out=${1:-docs/img/screens}
mkdir -p build-sim/gen "$out"
base=$(sed -n 's/^project(.* VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)
# the pictures go into the docs: the plain version, no commit
printf '#define FW_VERSION_BASE "%s"\n#define FW_VERSION "%s"\n' "$base" "$base" > build-sim/gen/version.h
gcc -std=gnu11 -O1 -Wall -Wno-unused-function -Isim/freertos -Ibuild-sim/gen -Isrc sim/sim.c src/font8x16.c src/logo.c -o build-sim/uisim -lm
build-sim/uisim "$out"
python3 - "$out" <<'PY'
import sys, pathlib
from PIL import Image
d = pathlib.Path(sys.argv[1])
for p in sorted(d.glob("*.ppm")):
    im = Image.open(p)
    im.resize((im.width * 2, im.height * 2), Image.NEAREST).save(p.with_suffix(".png"), optimize=True)
    p.unlink()
    print(p.with_suffix(".png"))
PY
