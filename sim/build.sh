#!/bin/sh
# SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
# SPDX-License-Identifier: GPL-3.0-only
# Build the UI simulator on the PC and render every screen to docs/img/screens/*.png (needs gcc and Python with Pillow).
set -e
cd "$(dirname "$0")/.."
out=${1:-docs/img/screens}
mkdir -p build-sim/gen "$out" "$out/frames"
base=$(sed -n 's/^project(.* VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)
# the pictures go into the docs: the plain version, no commit
printf '#define FW_VERSION_BASE "%s"\n#define FW_VERSION "%s"\n' "$base" "$base" > build-sim/gen/version.h
gcc -std=gnu11 -O1 -Wall -Wno-unused-function -Isim/freertos -Ibuild-sim/gen -Isrc/apps/ftx -Isrc/apps/wspr -Isrc/apps/cw -Isrc/apps/fm -Isrc/apps/hfrx -Isrc/services/console -Isrc/services/qlog -Isrc/core -Isrc/drivers -Isrc/memtool -Isrc/platform -Isrc/radio -Isrc/ui -Isim sim/sim.c src/drivers/font8x16.c src/ui/logo.c -o build-sim/uisim -lm
build-sim/uisim "$out"
mkdir -p build-sim/stubs
printf '%s\n' '#pragma once' '/* host stand-in */' 'static inline void __disable_irq(void) {}' 'static inline void NVIC_SystemReset(void) {}' '#define NVIC_PRIORITY_GROUP_4 4' 'static inline void nvic_priority_group_config(int g) { (void)g; }' 'static inline void flash_unlock(void) {}' 'static inline void flash_lock(void) {}' 'static inline int flash_sector_erase(unsigned a) { (void)a; return 0; }' 'static inline int flash_halfword_program(unsigned a, unsigned short v) { (void)a; (void)v; return 0; }' > build-sim/stubs/at32f403a_407.h
gcc -std=gnu11 -O1 -Wall -Wno-unused-function -Isim/freertos -Ibuild-sim/stubs -Ibuild-sim/gen -Isrc/apps/ftx -Isrc/apps/wspr -Isrc/apps/cw -Isrc/apps/fm -Isrc/apps/hfrx -Isrc/services/console -Isrc/services/qlog -Isrc/core -Isrc/drivers -Isrc/memtool -Isrc/platform -Isrc/radio -Isrc/ui -Isim sim/memsim.c src/drivers/font8x16.c -o build-sim/memsim
build-sim/memsim "$out"
python3 - "$out" <<'PY'
import sys, pathlib
from PIL import Image
d = pathlib.Path(sys.argv[1])
frames = sorted((d / "frames").glob("qso-*.ppm"))
if frames:
    ims = [Image.open(p).convert("RGB") for p in frames]
    pal = [im.quantize(colors=128, method=Image.Quantize.MEDIANCUT) for im in ims]
    gif = d.parent / "qso.gif"
    pal[0].save(gif, save_all=True, append_images=pal[1:], duration=[1600] * (len(pal) - 1) + [3000], loop=0,
                optimize=True)
    for p in frames:
        p.unlink()
    (d / "frames").rmdir()
    print(gif)
for p in sorted(d.glob("*.ppm")):
    im = Image.open(p)
    im.resize((im.width * 2, im.height * 2), Image.NEAREST).save(p.with_suffix(".png"), optimize=True)
    p.unlink()
    print(p.with_suffix(".png"))
PY
