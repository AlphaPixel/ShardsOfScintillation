#!/bin/sh
# Builds the AGA program `forest` in the current folder, so run it from build/amiga. usage: build.sh TABLES.BIN
# Needs python3 and a GNU m68k toolchain (Ubuntu: gcc-m68k-linux-gnu). The amiga_forest PC program writes tables.bin.
set -e
src=$(cd "$(dirname "$0")" && pwd)
[ -n "$1" ] || { echo "usage: build.sh TABLES.BIN" >&2; exit 2; }
[ "$1" -ef tables.bin ] || cp "$1" tables.bin
CC=${CC:-m68k-linux-gnu-gcc}
flags="-m68020 -O2 -Wall -Wno-array-bounds -fwrapv -fomit-frame-pointer -ffreestanding -fno-pic -fno-tree-loop-distribute-patterns"
$CC $flags -DTRACE_ASM -c "$src/forest.c" -o forest.o
$CC $flags $EXTRA -c "$src/aga.c" -o aga.o
$CC $flags -c "$src/ilbm.c" -o ilbm.o
for f in trace start planes; do
    [ $f = trace ] && s=forest || s=$f
    m68k-linux-gnu-as -m68020 --register-prefix-optional "$src/$s.s" -o $f.o
done
m68k-linux-gnu-ld -q -N -Ttext=0 --no-warn-rwx-segments -o forest.elf start.o aga.o forest.o trace.o planes.o ilbm.o
python3 "$src/hunk.py" m68k-linux-gnu-readelf m68k-linux-gnu-objcopy forest.elf forest
