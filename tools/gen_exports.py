"""Generate winmm proxy exports: every winmm export jumps through a pointer that
src/widescreen.c fills from the real (Wine builtin) winmm.dll, or asks ws_resolve
for a target while that pointer is still NULL.

usage: python3 -I gen_exports.py src/winmm_exports.txt OUT_DIR
Input lines are 'ORDINAL NAME' ('-' for exports that only have an ordinal).
Writes exports.def, exports.S and exports.h into OUT_DIR.
"""
import os
import sys


def main(listing, out_dir):
    exports = [(int(o), n) for o, n in (line.split() for line in open(listing) if line.strip())]
    with open(os.path.join(out_dir, 'exports.def'), 'w') as f:
        f.write('LIBRARY winmm.dll\nEXPORTS\n')
        for i, (ordinal, name) in enumerate(exports):
            f.write(f'  fwd_{i} @{ordinal} NONAME\n' if name == '-' else f'  {name}=fwd_{i} @{ordinal}\n')
    with open(os.path.join(out_dir, 'exports.S'), 'w') as f:
        # Fast path: jump to the resolved target. Until it is known, push the index and let
        # ws_resolve (stdcall, pops it) pick a target, then jump with the caller's frame intact.
        f.write('    .text\nws_slow:\n    call _ws_resolve@4\n    jmp *%eax\n')
        for i in range(len(exports)):
            f.write(f'    .globl _fwd_{i}\n_fwd_{i}:\n    movl _ws_real+{4 * i}, %eax\n'
                    f'    testl %eax, %eax\n    jz 1f\n    jmp *%eax\n1:  pushl ${i}\n    jmp ws_slow\n')
    with open(os.path.join(out_dir, 'exports.h'), 'w') as f:
        f.write(f'#define WS_EXPORT_COUNT {len(exports)}\n')
        f.write('static const struct { unsigned short ordinal; const char *name; } ws_exports[] = {\n')
        for ordinal, name in exports:
            f.write(f'  {{{ordinal}, {"0" if name == "-" else chr(34) + name + chr(34)}}},\n')
        f.write('};\n')


if __name__ == '__main__':
    main(*sys.argv[1:3])
