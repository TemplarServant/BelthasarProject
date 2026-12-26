#!/usr/bin/env python3
"""The character sheets $7E:2600-287F and the settings of a new game, the port against the cartridge (tools/gen/ct_charbase.py).

C2/956E copies ROM $CC:0000 (0x280 bytes) to $2600, the derived block +0x36..+0x40 of chars 0-6 at 0xFF as the ROM
ships it; the menu shell's open (C2/8139 -> C2/9875 -> C2/99B2 -> C2/9137 / C2/916E) recomputes it. On the cartridge,
from power-on with a blank cart: the wipe at f21 and again at C2/8000's short circuit (C2/8048), the recompute at
f372-f374 (the ATB/naming shell). The sheets are compared whole, 0x280 bytes, and the gold:

  wipe     the port's natural boot (blank cart) 10 frames after its C2/956E wipe, against the cartridge's f340 (between
           the wipe and the shell's open: the block at 0xFF)
  shell    the port's natural boot past the naming shell's open, against the cartridge at Crono's bedroom
           (recipe bedroom: nothing but the open writes $2600 between)
  bypass   the same with CT_NAMEAS (the harness steps over the screen; it leaves the open's sheets)
  seed     a direct scene load (scene 2, the bedroom), whose first load seeds the sheets for the new game it skips
           (field_load.c), against the cartridge at the bedroom
  settings at the wipe case's moments, the config block $2990-299B (C2/95BB from C2/FCA6) and its button map again at
           $0408-0410 (C2/FCA9): 21 bytes; and the same run with no ROM (CT_NO_ROM), which reads them from ct_assets.dat
  gold     the three bytes $2C53-$2C55, FF before the wipe on both sides, right after it: C2/958F `STZ $2C53` and C2/9592
           `STZ $2C54` are 16-bit, so the high byte goes too (frames later scene 0's script writes a new game's 400 G)

Prints one line per case: `charbase: <case> = N/640 bytes vs the cartridge -> BYTE-EXACT` (or the first differences).
"""
import os
import re
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
os.chdir(ROOT)
BEDROOM = os.path.join('build', 'recipes', 'bedroom.state')        # power-on, NEW GAME, Crono free in his bedroom
BOOT = os.path.join('build', 'recipes', 'attract_boot.state')      # power-on + 1 frame, blank cart
PORT = os.path.join('build', 'Belthasar.exe')
CT = os.path.join('build', 'ct.exe')
CART_WIPE_F = 340
CART_POKE_F, CART_GOLD_F = 300, 325         # before C2/8048's wipe (f322) and after it, before the script's 400 G
GOLD = 0x2C53
FULL = ','.join('%04X=FF' % (GOLD + i) for i in range(3))


def wram_of_state(path):
    d = open(path, 'rb').read()
    pl = d[16:] if d[:4] == b'CTLS' else d
    return pl[69:69 + 0x20000]


def sheets(w):
    return w[0x2600:0x2880]


def settings(w):
    return w[0x2990:0x299C] + w[0x0408:0x0411]


def grade(case, port, cart, at=0x2600):
    same = sum(1 for a, b in zip(port, cart) if a == b)
    if same == len(cart):
        print('charbase: %s = %d/%d bytes vs the cartridge -> BYTE-EXACT' % (case, same, len(cart)))
        return True
    diffs = ['$%04X port %02X cart %02X' % (at + i, a, b) for i, (a, b) in enumerate(zip(port, cart)) if a != b]
    print('charbase: %s = %d/%d bytes vs the cartridge -> DIFFER: %s' % (case, same, len(cart), ', '.join(diffs[:8])))
    return False


def port_dump(tmp, name, frame, args, env):
    out = os.path.join(tmp, name + '.wram')
    e = dict(os.environ, CT_DUMPWRAM_AT=str(frame), CT_DUMPWRAM=out, SDL_VIDEODRIVER='dummy',
             SDL_AUDIODRIVER='dummy', CT_NOPACE='1')
    e.update(env)
    p = subprocess.run([PORT, '--assets', 'ct_assets.dat'] + args + ['--selftest', '--frames', str(frame + 2)],
                       env=e, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors='replace')
    if not os.path.exists(out):
        sys.exit('charbase: the port wrote no WRAM for %s:\n%s' % (name, p.stdout[-2000:]))
    return open(out, 'rb').read(), p.stdout


def main():
    cart_bed = sheets(wram_of_state(BEDROOM))
    with tempfile.TemporaryDirectory() as tmp:
        # the cartridge between the wipe and the shell's open: the title's presses (B, then START at f245), then f340
        def cart_at(frame, **env):
            raw = os.path.join(tmp, 'cart.raw')
            subprocess.run([CT, '--peek', BOOT, raw, '--btnscript', '0:239,1:6,0:%d' % (frame - 245)],
                           env=dict(os.environ, CT_ORACLE_LOGICAL='1', **env), stdout=subprocess.DEVNULL,
                           stderr=subprocess.DEVNULL)
            return open(raw + '.wram', 'rb').read()
        cart_w = cart_at(CART_WIPE_F)
        cart_wipe = sheets(cart_w)
        walk = 'n:198,s:1,n:400'
        # the port's wipe frame: the first run's log names it
        _, log = port_dump(tmp, 'probe', 300, ['--boot', '--walkscript', walk], {'CT_SRAM_FRESH': '1'})
        ok = True
        if 'loader: blank cart -> C2/956E wipe' not in log:
            sys.exit('charbase: the port never reached C2/8000\'s blank-cart wipe')
        wipe_f, seen = None, False          # the reload C2/832F's reboot makes after the wipe
        for line in log.splitlines():
            seen = seen or line.startswith('loader: blank cart')
            g = re.search(r'loadcost: scene 0 .* at f(\d+)', line)
            if g and seen and wipe_f is None:
                wipe_f = int(g.group(1))
        if wipe_f is None:
            sys.exit('charbase: no reload after the wipe in the port\'s log')
        w, _ = port_dump(tmp, 'wipe', wipe_f + 10, ['--boot', '--walkscript', walk], {'CT_SRAM_FRESH': '1'})
        ok &= grade('wipe (port f%d, cartridge f%d)' % (wipe_f + 10, CART_WIPE_F), sheets(w), cart_wipe)
        ok &= grade('settings', settings(w), settings(cart_w), 0x2990)
        w, _ = port_dump(tmp, 'norom', wipe_f + 10, ['--boot', '--walkscript', walk], {'CT_SRAM_FRESH': '1', 'CT_NO_ROM': '1'})
        ok &= grade('settings with no ROM', settings(w), settings(cart_w), 0x2990)
        ok &= grade('wipe with no ROM', sheets(w), cart_wipe)
        w, _ = port_dump(tmp, 'shell', 420, ['--boot', '--walkscript', walk], {'CT_SRAM_FRESH': '1'})
        ok &= grade('shell (port f420, cartridge at the bedroom)', sheets(w), cart_bed)
        w, _ = port_dump(tmp, 'bypass', 420, ['--boot', '--walkscript', walk],
                         {'CT_SRAM_FRESH': '1', 'CT_NAMEAS': 'Crono'})
        ok &= grade('bypass (CT_NAMEAS, port f420, cartridge at the bedroom)', sheets(w), cart_bed)
        w, _ = port_dump(tmp, 'seed', 1, ['--scene', '2'], {})
        ok &= grade('seed (scene 2 loaded directly, cartridge at the bedroom)', sheets(w), cart_bed)
        w, _ = port_dump(tmp, 'gold', wipe_f, ['--boot', '--walkscript', walk],
                         {'CT_SRAM_FRESH': '1', 'CT_POKEWRAM_LIST': '%d:%s' % (wipe_f - 20, FULL)})
        c = cart_at(CART_GOLD_F, PEEK_POKE_AT='%d:%s' % (CART_POKE_F, FULL))
        ok &= grade('gold (FF FF FF before the wipe)', w[GOLD:GOLD + 3], c[GOLD:GOLD + 3], GOLD)
    return 0 if ok else 1


if __name__ == '__main__':
    sys.exit(main())
