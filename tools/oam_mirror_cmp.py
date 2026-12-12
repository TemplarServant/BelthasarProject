#!/usr/bin/env python3
r"""The field's OAM mirror ($0700-$08FF) of the port against the cartridge's, from one state with no input.

    python tools/oam_mirror_cmp.py <state> [<frame>]

The port (build/Belthasar.exe --scene <the state's location> --loadwram <state's .lakewram>) dumps its WRAM at <frame>
(default 30); the cartridge (build/ct.exe --peek <state>, the rule's oracle) at <frame> and the three frames after it
(the port's field frame is the cartridge's a frame or two later; the nearest is the one compared). Prints

    oam-mirror-cmp: <state> port f<N> vs cartridge f<M>: <same> / 512 bytes identical
    oam-mirror-cmp: <state> classes <c0>/<c1>/<c2>/<c3>, class-0 units off the 16 grid <n>, class-3 priorities <set>

The second line reads the cartridge's own tables: the live objects' sprite class (`$1201,X & 3`), the class-0 units
whose Y offset (`$7F:4804 + $1700,X + 8k`) is not a multiple of 16 on an object whose two priority bytes differ
(`$0C00,X` / `$0C01,X`), and the OBJ priorities the class-3 records carry (`$7F:4BC7 + $1700,X + 8k`). It is what makes
the first line a test of the anim drain's per-unit priority byte (disasm/notes/field_obj_unit_priority.md sec. 2).
"""
import os
import subprocess
import sys

FIELD = os.path.abspath('build/Belthasar.exe')
CT = os.path.abspath('build/ct.exe')


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    st = sys.argv[1]
    n = int(sys.argv[2]) if len(sys.argv) > 2 else 30
    seed = st[:-len('.state')] + '.lakewram'
    b = open(seed, 'rb').read()
    o = b.index(b'RAM:131072:') + 11
    loc = (b[o + 0x100] | b[o + 0x101] << 8) & 0x1FF
    tmp = 'build/_oamcmp_%d' % os.getpid()
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1',
               CT_DUMPWRAM=tmp + '.wram', CT_DUMPWRAM_AT=str(n))
    subprocess.run([FIELD, '--assets', 'ct_assets.dat', '--scene', str(loc), '--loadwram', seed, '--selftest',
                    tmp + '.raw', '--frames', str(n + 2)], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    if not os.path.exists(tmp + '.wram'):
        sys.exit('oam-mirror-cmp: the port never reached frame %d' % n)
    p = open(tmp + '.wram', 'rb').read()
    best = None
    for m in range(n, n + 4):
        subprocess.run([CT, '--peek', st, tmp + 'o.raw', '--btnscript', '0:%d' % m],
                       env=dict(os.environ, CT_ORACLE_LOGICAL='1'), stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        w = open(tmp + 'o.raw.wram', 'rb').read()
        same = sum(p[0x700 + i] == w[0x700 + i] for i in range(0x200))
        if best is None or same > best[0]:
            best = (same, m, w)
    same, m, w = best
    cls = [0, 0, 0, 0]
    off = 0
    pri = set()
    for i in range(0, 0x80, 2):
        if w[0x1100 + i] & 0x80:
            continue
        c = w[0x1201 + i] & 3
        cls[c] += 1
        base = w[0x1700 + i] | w[0x1701 + i] << 8
        if c == 0 and (w[0x0C00 + i] ^ w[0x0C01 + i]) & 0x30:
            off += sum(1 for k in range(4) if w[0x10000 + ((0x4804 + base + k * 8) & 0xFFFF)] & 0x0F)
        if c == 3:
            pri |= {(w[0x10000 + ((0x4BC7 + base + k * 8) & 0xFFFF)] >> 4) & 3 for k in range(24)
                    if w[0x10000 + ((0x4BC7 + base + k * 8) & 0xFFFF)]}
    for e in ('.wram', '.wram.fxobj', '.raw', 'o.raw', 'o.raw.wram', 'o.raw.vram', 'o.raw.oam', 'o.raw.cgram'):
        if os.path.exists(tmp + e):
            os.remove(tmp + e)
    name = os.path.basename(st)
    print('oam-mirror-cmp: %s port f%d vs cartridge f%d: %d / 512 bytes identical' % (name, n, m, same))
    print('oam-mirror-cmp: %s classes %d/%d/%d/%d, class-0 units off the 16 grid %d, class-3 priorities %s'
          % (name, cls[0], cls[1], cls[2], cls[3], off, sorted(pri)))


if __name__ == '__main__':
    main()
