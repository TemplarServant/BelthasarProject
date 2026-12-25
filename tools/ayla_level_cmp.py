#!/usr/bin/env python3
r"""Ayla's Attack at every level, the port against the cartridge's own routine.

    python tools/ayla_level_cmp.py

C2/923C: Attack = (16 * strength + the level's word of CC/2D69) / 9, 255 at most. C2/924C doubles the level in 8 bits, so the
word is level & 7F and the levels from 128 up start over; C2/9254 adds in 16 bits, so a word near FFFF (level 116) wraps. No
level past 99 can be earned: they come from a slot no save was ever in (boot_loader.md sec. 5) or an edited save.

  * the cartridge: `ct.exe --callrom C2916E` on a sheet with no gear, each level in turn; the eleven bytes it leaves at $9B1C.
  * the port: `Belthasar.exe --equiptest` on images of seven such sheets, those bytes in the place C2/9137 keeps them.

    ayla-level: <n> level(s), <m> of them past 99: <d> not the cartridge's
"""
import concurrent.futures as cf
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, 'build', '_aylalevel')
EXT = '.exe' if os.name == 'nt' else ''
STATE = os.path.join(ROOT, 'saves', 'ow_w0.state')                        # any state: the routine reads what is poked alone


def sheet(level):
    s = bytearray(0x50)
    s[0] = 5                                                              # Ayla
    s[3], s[5] = 100, 100                                                 # HP, and its maximum
    s[0x0B:0x12] = bytes([20 + level % 60, 10, 10, 10, 10, 10, 10])       # the strength moves with the level
    s[0x12] = level
    return s


def rom(level):
    poke = ['7E%04X=%02X' % (0x9A90 + i, b) for i, b in enumerate(sheet(level))] + ['7E7B00=00', '7E7C00=00']   # (item 00)
    r = subprocess.run([os.path.join(ROOT, 'build', 'ct' + EXT), '--callrom', 'C2916E', '--from', STATE, '--regdp', '0000',
                        '--regdb', '7E', '--m8', '--x8', '--writes', '--pokewram', ','.join(poke)], cwd=ROOT,
                       env=dict(os.environ, CT_CALLROM_ALLWRITES='1', CT_CALLROM_NONMI='1'), capture_output=True, text=True)
    w = {int(a, 16): int(v, 16) for a, v in re.findall(r'w 7E(9B[12]\w) = (\w\w)', r.stdout)}
    if 'callrom: ret ' not in r.stdout or any(0x9B1C + i not in w for i in range(11)):
        sys.exit('ayla-level: the cartridge routine did not return at level %d' % level)
    return bytes(w[0x9B1C + i] for i in range(11))


def main():
    os.makedirs(OUT, exist_ok=True)
    levels = list(range(1, 256))                                          # (--equiptest skips level 0: no such character yet)
    with cf.ThreadPoolExecutor(4) as ex:
        want = list(ex.map(rom, levels))
    files = []
    for k in range(0, len(levels), 7):
        w = bytearray(0x20000)
        for j, (lv, b) in enumerate(zip(levels[k:k + 7], want[k:k + 7])):
            s = sheet(lv)
            s[0x36:0x41] = b
            w[0x2600 + j * 0x50:0x2650 + j * 0x50] = s
        files.append(os.path.join('build', '_aylalevel', '%02d.wram' % (k // 7)))
        open(os.path.join(ROOT, files[-1]), 'wb').write(w)
    r = subprocess.run([os.path.join(ROOT, 'build', 'Belthasar' + EXT), '--assets', 'ct_assets.dat', '--equiptest'] + files,
                       cwd=ROOT, capture_output=True, text=True, errors='replace')
    got = re.findall(r'char \d LV(\d+).*?atk=(\w\w).*?\| rom .*?atk=(\w\w).*? (match|DIFF)', r.stdout)
    bad = [g for g in got if g[3] != 'match']
    for g in bad[:12]:
        print('  level %s: port %s cartridge %s' % g[:3])
    print('ayla-level: %d level(s), %d of them past 99: %d not the cartridge\'s'
          % (len(got), sum(int(g[0]) > 99 for g in got), len(bad)))
    return 0 if len(got) == len(levels) and not bad else 1


if __name__ == '__main__':
    sys.exit(main())
