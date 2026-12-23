#!/usr/bin/env python3
r"""The boot Load screen (screen $0E) with a given battery, the port against the cartridge, pixel for pixel.

    python tools/boot_loader_cmp.py <battery.srm> [--edit SLOT:OFFSET=HEX ...] [--open ROW ...]

  * the cartridge: `ct.exe --fb` boots from power-on with CT_ORACLE_SRAM = the battery for 120 frames and saves the state
    (PEEK_SAVE); `--peek` from it presses Start at +13, +115 and +217 (the title, the menu) and dumps +257: the Load
    screen, settled. $0D79..$0D7B (C2/D266: each valid save's window colour) is read from that frame's WRAM.
  * the port: `Belthasar.exe --boot` with CT_SRAM = the same battery, Start at 133 (the boot checks' own drive), the frame
    at 260 (--selftest): the list is the shell's screen $0E, lit (C2/83B2's fade-in) by its f243.
`--edit` writes bytes into a save of a copy of the battery (OFFSET counts from the slot's start) and computes the slot's
checksum again (FF/FBE7), so a field a public battery does not hold can be shown; `--open` sets the last-slot byte
$30:7FE0, the row the screen opens on (C2/E7CF), one comparison and one line for each ROW.
The two are compared over the whole 256 x 224 with the oracle's 240-line frame 7 lines down -- the Load screen's own
convention (disasm/notes/boot_loader.md: its BG V scroll puts the port's line y at the frame's y + 7).
"""
import os
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ctlib import fb  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


SLOT = (0x0000, 0x0A00, 0x1400)                     # FF/FBE1


def checksum(save):
    """FF/FBE7: the slot's 0x0A00 bytes as words, summed from the last to the first, each with the carry of the one before."""
    a = c = 0
    for i in range(0x09FE, -1, -2):
        v = a + (save[i] | save[i + 1] << 8) + c
        a, c = v & 0xFFFF, v >> 16
    return a


def edited(srm, edits, row):
    b = bytearray(open(srm, 'rb').read())
    for e in edits:
        where, val = e.split('=')
        slot, off = where.split(':')
        val, at = bytes.fromhex(val), SLOT[int(slot)] + int(off, 16)
        b[at:at + len(val)] = val
        b[0x1FF0 + 2 * int(slot):0x1FF2 + 2 * int(slot)] = checksum(b[SLOT[int(slot)]:]).to_bytes(2, 'little')
    if row is not None:
        b[0x1FE0] = row
    out = 'build/_bootldr/%s%s.srm' % (os.path.splitext(os.path.basename(srm))[0], '' if row is None else '-row%d' % row)
    open(out, 'wb').write(bytes(b))
    return out


def main():
    os.chdir(ROOT)
    os.makedirs('build/_bootldr', exist_ok=True)
    args, edits, rows = sys.argv[1:], [], []
    while '--edit' in args:
        i = args.index('--edit')
        edits.append(args[i + 1])
        del args[i:i + 2]
    while '--open' in args:
        i = args.index('--open')
        rows.append(int(args[i + 1]))
        del args[i:i + 2]
    srm = args[0] if args else 'saves/field_re/colsave3.srm'
    if not edits and not rows:
        compare(srm)
    for row in rows or ([None] if edits else []):
        compare(edited(srm, edits, row))


def compare(srm):
    tag = os.path.splitext(os.path.basename(srm))[0]
    # a run that writes nothing must not be graded on a previous run's frames (a stale _p.raw from an older build would
    # read as a pass)
    for f in os.listdir('build/_bootldr'):
        if f.startswith((tag + '_o', tag + '_p', tag + '_f')):
            os.remove(os.path.join('build/_bootldr', f))
    st = 'build/_bootldr/%s_f120.state' % tag
    env = dict(os.environ, CT_ORACLE_LOGICAL='1', CT_ORACLE_SRAM=srm)
    subprocess.run([os.path.abspath('build/ct.exe'), '--fb', 'build/_bootldr/%s_f120.raw' % tag, '--frames', '120'],
                   env=dict(env, PEEK_SAVE=st), stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=600)
    oraw = 'build/_bootldr/%s_o.raw' % tag
    subprocess.run([os.path.abspath('build/ct.exe'), '--peek', st, oraw, '--btnscript',
                    '0:13,8:2,0:100,8:2,0:100,8:2,0:40'], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                   timeout=600)
    praw = 'build/_bootldr/%s_p.raw' % tag
    penv = dict(os.environ, CT_SRAM=srm, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy')
    subprocess.run([os.path.abspath('build/Belthasar.exe'), '--assets', 'ct_assets.dat', '--boot', '--selftest', praw,
                    '--frames', '325', '--walkscript', 'n:198,s:1,n:126'], env=penv, stdout=subprocess.DEVNULL,
                   stderr=subprocess.DEVNULL, timeout=600)
    w = open(oraw + '.wram', 'rb').read()
    ow, oh, o = fb.load(oraw)
    pw, ph, p = fb.load(praw)
    same = 0
    for y in range(ph):
        for x in range(pw):
            if p[(y * pw + x) * 3:(y * pw + x) * 3 + 3] == o[((y + 7) * ow + x) * 3:((y + 7) * ow + x) * 3 + 3]:
                same += 1
    print('boot-loader: %s screen $%02X $0D79=%s -- port vs cartridge %d / %d identical'
          % (tag, w[0x67], w[0x0D79:0x0D7C].hex(' '), same, pw * ph))


if __name__ == '__main__':
    main()
