#!/usr/bin/env python3
"""The frames an art pack's export writes for each figure (src/mods/artpack.c framesHas), against the ROM -- a check.

    python tools/artpack_frames.py

build/Belthasar.exe --art-export writes every figure at 1x to a temporary folder. Which frames each has is read here from the
ROM (assets/sprites.py), not from the data file: the rows of its assembly table ($E4:2300) up to the next datum or the first row
of zeros, and past them the ones its own animations name up to $FF, a sequence's end (C0/CB3A), with the walk and the run
read even where its set has none (a move op plays them, C0/5614). The data file's count of frames bounds both. Then --art-check over that folder with one picture more for each of the party, of
the first frame it does not have, has to name those seven and no other. disasm/notes/sprite_sheet_frames.md.
"""
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
os.chdir(ROOT)
sys.path[:0] = ['assets', 'tools']
import script  # noqa: E402
import sprites  # noqa: E402
from ctlib import rom as _rom  # noqa: E402

EXE = os.path.join(ROOT, 'build', 'Belthasar.exe')
PARTY = ('Crono', 'Marle', 'Lucca', 'Robo', 'Frog', 'Ayla', 'Magus')
ROW = {0: 40, 1: 80, 2: 120, 3: 240}                           # a frame's bytes: 10 a unit of 16x16


def packed():
    """{sheet: the frames the data file has of it}"""
    with open('ct_assets.dat', 'rb') as f:
        d = f.read()
    out = {}
    for i in range(struct.unpack_from('<I', d, 8)[0]):
        kind, sheet, off, _ = struct.unpack_from('<4I', d, 12 + i * 16)
        if kind == 15:
            out[sheet] = d[off + 1]
    return out


def text_tables(rom):
    """The string tables the scenes' scripts name (op 0xB8): one of them follows the last assembly of its bank."""
    out = set()
    for s in range(512):
        h = rom[0x360000 + s * 14:][:14]
        try:
            _, body = script.load_script(rom, h[8] | h[9] << 8)
        except Exception:                                      # (an unused entry)
            continue
        p = 0
        while p < len(body) - 3 and script.op_len(body, p) > 0:
            if body[p] == 0xB8:
                out.add(body[p + 1] | body[p + 2] << 8 | (body[p + 3] - 0xC0) << 16)
            p += script.op_len(body, p)
    return out


def named_by(rom, sheet):
    """The frames the sheet's animations name: its set's, and 1 (walk) and 6 (run) whatever the set holds."""
    poses, times = sprites._sprite_anim_tables(rom)
    s = sprites._anim_set_index(rom, sheet)
    facing = (min([a for a in poses if a > poses[s]] + [0x24A540]) - poses[s]) // 4
    out = set()
    for anim in set(range(facing // 4)) | {1, 6}:
        for f in range(4):
            for step in range(32):
                v = rom[poses[s] + f * facing + anim * 4 + step]
                if not rom[times[s] + anim * 4 + step] or v == 0xFF:
                    break
                out.add(v)
    return out


def main():
    rom = _rom.load('Chrono_Trigger_USA_SNES.sfc')
    _, tiles, _, assembly = sprites.parse_tables(rom)
    data, texts = set(tiles) | set(assembly), text_tables(rom)
    sheets, want, table, whole, named = packed(), {}, {}, 0, {}
    for k, n in sheets.items():
        h = sprites.read_header(rom, k)
        at, size = assembly[h['assembly']], ROW[h['size'] & 3]
        end = min([p for p in data | texts if p > at] + [(at | 0xFFFF) + 1])
        whole += (end - at) % size == 0
        rows = [any(rom[at + f * size:at + (f + 1) * size]) for f in range((end - at) // size)]
        table[k] = rows.index(False) if False in rows else len(rows)
        named[k] = sorted(v for v in named_by(rom, k) if table[k] <= v < n)
        want[k] = {f for f in range(n) if f < table[k]} | set(named[k])
    print('artpack-frames: %d figures; the table ends on a whole frame at the next datum in %d' % (len(sheets), whole))
    print('artpack-frames: the party: %s' % ', '.join('%s %d' % (name, table[k]) for k, name in enumerate(PARTY)))
    print('artpack-frames: %d frames in the data file, %d the figures have' % (sum(sheets.values()), sum(map(len, want.values()))))
    print('artpack-frames: past the table, named by the animations: %s' % '; '.join(
        '%d (%d) %s' % (k, table[k], ' '.join(map(str, v))) for k, v in sorted(named.items()) if v))
    tmp = tempfile.mkdtemp(prefix='artframes_')
    try:
        def port(*args):
            r = subprocess.run([EXE, '--assets', 'ct_assets.dat', *args], capture_output=True, text=True, errors='replace', timeout=300)
            return r.returncode, (r.stdout + r.stderr).replace(tmp, '<pack>')
        said = port('--art-export', tmp, '0-511', '1')[1].strip()
        got = {k: set() for k in sheets}
        for d, _, files in os.walk(os.path.join(tmp, 'field')):
            for f in files:
                got.setdefault(int(os.path.basename(d)), set()).add(int(f[:3]))
        wrong = [k for k in sorted(got) if got[k] != want.get(k, set())]
        print('artpack-frames: %s; %d figures with other frames than the ROM\'s%s' % (said, len(wrong), ''.join(
            '; %d: %d more, %d fewer' % (k, len(got[k] - want.get(k, set())), len(want.get(k, set()) - got[k])) for k in wrong[:5])))
        for k in range(len(PARTY)):
            folder = os.path.join(tmp, 'field', '%03d' % k)
            shutil.copy(os.path.join(folder, '000.png'), os.path.join(folder, '%03d.png' % table[k]))
        code, said = port('--art-check', tmp)
        for line in said.strip().split('\n'):
            print('artpack-frames: --art-check: %s' % re.sub(r'^art pack: ', '', line))
        print('artpack-frames: --art-check: exit %d' % code)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


if __name__ == '__main__':
    main()
