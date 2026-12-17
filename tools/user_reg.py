"""Add, remove or show the mod's per-exe Wine DLL override in a Proton prefix's user.reg.

Only the "winmm" value under [Software\\Wine\\AppDefaults\\popcapgame1.exe\\DllOverrides]
is touched, so the override applies to the game process alone (not the DRM launcher, not
other apps). Other values in that key and every other key are kept byte for byte. A
"winmm" override that is not ours is left alone. The prefix must not be running
(wineserver rewrites user.reg on exit).

usage: python3 -I user_reg.py USER_REG set|unset|show
"""
import os
import re
import shutil
import sys
import tempfile
import time

KEY = 'software\\\\wine\\\\appdefaults\\\\popcapgame1.exe\\\\dlloverrides'   # as escaped in user.reg
VALUE = '"winmm"="native,builtin"'
HEADER = re.compile(r'^\[(.*)\](?: \d+)?$')


def split_blocks(lines):
    """Return the file header and key blocks; each block starts with a '[key]' line."""
    head, blocks = [], []
    for line in lines:
        if HEADER.match(line):
            blocks.append([line])
        elif blocks:
            blocks[-1].append(line)
        else:
            head.append(line)
    return head, blocks


def is_ours(block):
    return HEADER.match(block[0]).group(1).lower() == KEY


def is_winmm(line):
    return line.lower().startswith('"winmm"=')


def has_values(block):
    return any(line.startswith('"') or line.startswith('@=') for line in block[1:])


def new_block():
    now = int(time.time())
    filetime = (now + 11644473600) * 10_000_000
    return ['[Software\\\\Wine\\\\AppDefaults\\\\popcapgame1.exe\\\\DllOverrides] %d' % now,
            '#time=%x' % filetime, VALUE, '']


def set_override(blocks):
    ours = next((b for b in blocks if is_ours(b)), None)
    if ours is None:
        if blocks and blocks[-1][-1] != '':
            blocks[-1].append('')
        blocks.append(new_block())
        return 'set'
    current = [line for line in ours if is_winmm(line)]
    if current == [VALUE]:
        return 'already set'
    if current:
        sys.exit(f'refusing to replace an existing override: {current[0]}')
    last = max(i for i, line in enumerate(ours) if line.strip())
    ours.insert(last + 1, VALUE)
    return 'set'


def unset_override(blocks):
    ours = next((b for b in blocks if is_ours(b)), None)
    if ours is None or VALUE not in ours:
        return 'not set'
    ours.remove(VALUE)
    if not has_values(ours):
        blocks.remove(ours)
    return 'unset'


def write_atomic(path, text):
    fd, tmp = tempfile.mkstemp(prefix='.user.reg.', dir=os.path.dirname(os.path.abspath(path)))
    try:
        with os.fdopen(fd, 'w', encoding='utf-8', newline='') as f:
            f.write(text)
        shutil.copymode(path, tmp)
        os.replace(tmp, path)
    except BaseException:
        os.unlink(tmp)
        raise


def main(path, action):
    with open(path, encoding='utf-8', newline='') as f:
        text = f.read()
    head, blocks = split_blocks(text.split('\n'))
    if action == 'show':
        ours = next((b for b in blocks if is_ours(b)), None)
        print(VALUE if ours and VALUE in ours else 'override not set')
        return
    if action == 'set':
        result = set_override(blocks)
    elif action == 'unset':
        result = unset_override(blocks)
    else:
        sys.exit(f'unknown action {action}')
    out = '\n'.join(head + [line for b in blocks for line in b])
    if out != text:
        write_atomic(path, out)
    print(f'{result}: {path}')


if __name__ == '__main__':
    if len(sys.argv) != 3:
        sys.exit(__doc__.strip().splitlines()[-1])
    main(*sys.argv[1:3])
