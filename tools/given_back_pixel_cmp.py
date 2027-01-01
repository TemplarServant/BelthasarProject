#!/usr/bin/env python3
r"""A sprite's pixel given back to the map takes the map's colour math -- port against the rule's cartridge.

    python tools/given_back_pixel_cmp.py

A sprite of OBJ priority 0 / 1 that hides another sprite and is itself behind BG1 / BG2 leaves the background's pixel on
screen (the PPU picks the OBJ pixel by OAM index alone, then the BG beats it), so that pixel is the background's to the
colour math too. src/app/field_sprite.c spritePixels; disasm/notes/field_obj_unit_priority.md sec. 7.

FORCED: no room met so far has such a pixel while a fixed colour is on the map. saves/field_re/inn_sleep_10f.state plays
the inn's night (loc 00C: the bed's sheet hides the sleeper's lower half), whose CGADSUB is 03 -- the map takes the math,
the sprites do not; at frame 340 both sides get COLDATA's shadows $0121 / $0122 = 9F (the blue `F1 9F 00` sets), by
ct.exe PEEK_POKE_AT and Belthasar CT_POKEWRAM_AT. Then the whole picture at four frames of the cartridge, each against
the port's frame N + d for d in -4..+4: the best d and its differing pixels.
Regression check: field-sprite-given-back-to-the-map-takes-its-math-vs-cartridge.
"""
import os
import subprocess

from field_colcircle_cmp import ROOT, cart_rgb, port_rgb

SEED = 'saves/field_re/inn_sleep_10f'
SCENE = '271'
AT = 340
POKE = '7E0121=9F,7E0122=9F'
PICS = (346, 352, 364, 376)


def main():
    os.chdir(ROOT)
    out = os.path.join(ROOT, 'build', '_given_back')
    os.makedirs(out, exist_ok=True)
    for old in os.listdir(out): os.remove(os.path.join(out, old))
    last = PICS[-1] + 6
    shots = sorted({f + d for f in PICS for d in range(-4, 5)})
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', CT_AUDIO_LOCKSTEP='1',
               CT_AUDIO_SEEDSTATE=SEED + '.state', CT_POKEWRAM=POKE, CT_POKEWRAM_AT=str(AT),
               CT_SHOTS=os.path.join(out, 'p'), CT_SHOTS_AT=','.join(map(str, shots)))
    port = subprocess.Popen([os.path.abspath('build/Belthasar.exe'), '--assets', 'ct_assets.dat', '--scene', SCENE,
                             '--loadwram', SEED + '.lakewram', '--walkscript', 'n:%d' % last, '--selftest', '--frames',
                             str(last)], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    cenv = dict(os.environ, CT_ORACLE_LOGICAL='1', PEEK_POKE_AT='%d:%s' % (AT, POKE), PEEK_SHOTS=os.path.join(out, 'c'),
                PEEK_SHOTS_AT=','.join(map(str, PICS)))
    subprocess.run([os.path.abspath('build/ct.exe'), '--peek', SEED + '.state', os.path.join(out, 'c.raw'), '--frames',
                    str(PICS[-1] + 1)], env=cenv, capture_output=True)
    port.wait()
    for f in PICS:
        cart, best = cart_rgb(os.path.join(out, 'c_f%d.raw' % f)), None
        for d in range(-4, 5):
            fn = os.path.join(out, 'p_f%d.raw' % (f + d))
            if not os.path.exists(fn): continue
            pic = port_rgb(fn)
            px = sum(1 for k in range(0, len(cart), 3) if cart[k:k + 3] != pic[k:k + 3])
            if best is None or px < best[1]: best = (d, px)
        print('givenback: cartridge f%d best port %s' % (f, 'f%d (%+d): %d px differ' % (f + best[0], best[0], best[1])
                                                         if best else 'NO PICTURE'))


if __name__ == '__main__':
    main()
