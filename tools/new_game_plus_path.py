#!/usr/bin/env python3
r"""New Game +'s mark through the port's whole path: the game is finished, saved, closed and opened again.

    python tools/new_game_plus_path.py [battery.srm]

Four batteries, each a run of `Belthasar.exe` that reads the file the last one wrote (disasm/notes/new_game_plus.md sec. 5):

  * before: a copy of the public battery with the mark $30:7FE2 taken out. The Load screen has the plain "New Game" bar:
    Right on it does nothing.
  * finished: loc 1DF with $7F01A8 bit 7, the script's own `16 A8 80 86 03 / FF 9F` after the last fight (ended by the
    debug instant end). The mark is in the file.
  * saved: a save made over slot 0 in another place. The mark stays.
  * opened: the Load screen again. Up, Right, A, A: "New Game +" with slot 0.

Two more play on from there to Crono's room (loc 002), with the dump and without it (CT_NO_ROM=1): the same WRAM, so what
FF/FAED and the equip command C2/8D8F read is in ct_assets.dat or in the source.

And one more with the mark and no valid save (a damaged battery): the list does not open (C2/8D6A finds no save), the game
begins as on a blank cart and the mark is cleared (C2/8053). The cartridge does the same.
"""
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = 'build/_ngp_path'
MARK = 0x1FE2                                   # $30:7FE2
LOAD = 'n:198,s:1,n:136,'                       # the title's Start; the Load screen settled (tools/boot_loader_cmp.py)
PICK = LOAD + 'u:1,n:9,r:1,n:9,a:1,n:19,a:1,n:40'


def port(srm, *args, **env):
    r = subprocess.run([os.path.abspath('build/Belthasar.exe'), '--assets', 'ct_assets.dat', *args], cwd=ROOT, timeout=300,
                       env=dict(os.environ, CT_SRAM=srm, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', **env),
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    return r.stdout.decode('utf-8', 'replace')


def picks(srm):
    out = port(srm, '--boot', '--selftest', OUT + '/x.raw', '--frames', '420', '--walkscript', PICK)
    side = 'yes' if 'loader: top row side 78' in out else 'no'
    pick = re.search(r'loader: (NEW GAME \+ from slot \d \(FF/FAED\), \$7F01CF=\w\w|NEW GAME|LOAD slot \d)', out)
    return 'button %s, A: %s' % (side, pick.group(1) if pick else 'nothing')


def bag(no_rom):
    """WRAM in the new game's first room, with or without a dump beside ct_assets.dat (CT_NO_ROM)."""
    # the pick, the battle mode's screen, Crono's name, then A through the opening to loc 002
    play = LOAD + 'u:1,n:9,r:1,n:19,a:1,n:19,a:1,n:209,a:1,n:299,a:1,n:59,s:1,n:59,s:1,n:59' + ',a:1,n:39' * 80
    out = OUT + '/bag%d.wram' % no_rom
    if os.path.exists(out):
        os.remove(out)
    port(OUT + '/cart.srm', '--boot', '--selftest', OUT + '/x.raw', '--frames', '4275', '--walkscript', play, CT_DUMPWRAM=out,
         CT_DUMPWRAM_AT='4273', **({'CT_NO_ROM': '1'} if no_rom else {}))
    return open(out, 'rb').read() if os.path.exists(out) else b''


def main():
    os.chdir(ROOT)
    os.makedirs(OUT, exist_ok=True)
    src = sys.argv[1] if len(sys.argv) > 1 else 'saves/public/zophar/chrono-3.srm'
    srm = OUT + '/cart.srm'
    b = bytearray(open(src, 'rb').read())
    b[MARK] = 0
    open(srm, 'wb').write(b)

    def mark():
        return open(srm, 'rb').read()[MARK]

    print('new-game-plus-path: before: mark %02X, %s' % (mark(), picks(srm)))
    flags = bytearray(open('saves/savepoint_flags.bin', 'rb').read())
    flags[0x1A8] |= 0x80
    open(OUT + '/won.bin', 'wb').write(flags)
    port(srm, '--scene', '479', '--loadflags', OUT + '/won.bin', '--selftest', OUT + '/x.raw', '--frames', '700',
         CT_BATTLE_DEBUGEND='60')
    print('new-game-plus-path: finished: mark %02X' % mark())
    out = port(srm, '--scene', '8', '--loadflags', 'saves/savepoint_flags.bin', '--selftest', OUT + '/x.raw', '--frames', '339',
               '--play', 'wait:20; m:1; wait:49; l:1; w:8; a:1; wait:20; a:1; wait:20; a:1; wait:60', TB_AUTOADV='1')
    w = re.search(r'savewrite: slot=(\d)', out)
    print('new-game-plus-path: saved: slot %s written, mark %02X' % (w.group(1) if w else 'none', mark()))
    print('new-game-plus-path: opened: mark %02X, %s' % (mark(), picks(srm)))
    a, b = bag(0), bag(1)
    print('new-game-plus-path: no dump: loc %02X%02X, %d of %d WRAM bytes differ' % (
        a[0x101] if a else 0xFF, a[0x100] if a else 0xFF, sum(x != y for x, y in zip(a, b)), min(len(a), len(b))))
    b = bytearray(open(src, 'rb').read())
    b[0x1FF8:0x1FFE] = bytes(6)                 # the three signatures (FF/F9C4)
    open(srm, 'wb').write(b)
    was = mark()
    out = port(srm, '--boot', '--selftest', OUT + '/x.raw', '--frames', '420', '--walkscript', PICK)
    print('new-game-plus-path: damaged: mark %02X, %s, mark cleared: %s' % (
        was, 'the list opened' if 'loader: screen $0E' in out else 'no list', 'yes' if 'loader: blank cart' in out else 'no'))


if __name__ == '__main__':
    main()
