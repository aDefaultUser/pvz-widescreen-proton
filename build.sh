#!/usr/bin/env bash
# Build build/winmm.dll (32-bit). The patch table is generated from the installed,
# unmodified PlantsVsZombies.exe (only read) and the pinned upstream patcher.
#
# usage: ./build.sh PATH/TO/PlantsVsZombies.exe
# Usually run through ./pvz-widescreen.sh build, which finds the exe for you.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")" && pwd)"
GAME_EXE="${1:?usage: $0 PATH/TO/PlantsVsZombies.exe}"
UPSTREAM="${PVZ_UPSTREAM:-$ROOT/upstream/patch_widescreen.py}"
OUT="$ROOT/build"
mkdir -p "$OUT"

python3 -I "$ROOT/tools/gen_patches.py" "$GAME_EXE" "$UPSTREAM" "$OUT/patches.h"
python3 -I "$ROOT/tools/gen_exports.py" "$ROOT/src/winmm_exports.txt" "$OUT"

# No CRT: the DLL only imports kernel32 and user32, and must not pull in winmm itself.
i686-w64-mingw32-gcc -shared -O2 -Wall -Wextra -std=c11 -ffreestanding -fno-builtin \
    -fno-tree-loop-distribute-patterns -nostdlib -I"$OUT" -Wl,-e,_DllMain@12 \
    -Wl,--enable-stdcall-fixup -s -o "$OUT/winmm.dll.tmp" \
    "$ROOT/src/widescreen.c" "$ROOT/src/display.c" "$OUT/exports.S" "$OUT/exports.def" \
    -lkernel32 -luser32
mv "$OUT/winmm.dll.tmp" "$OUT/winmm.dll"
echo "built $OUT/winmm.dll"
