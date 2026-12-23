#!/usr/bin/env python3
r"""The overworld's party exchange coming up, frame by frame, against the rule's cartridge.

    python tools/ow_exch_open_cmp.py

Screen $07's build yields twice, whatever the X menu's ribbon was left on: C2/CAF3 comes after C2/CA2D and C2/CA33's `JSR
C2/821E`. The two frames show only when the song does not wait behind them, `$7F01CF` bit 6 set (C2/CB8B leaves the song
alone). With nobody to exchange (`$0F0B` + `$0F0C` = 0) C2/C823 stores $40 in `$0F0D` and C2/C973 asks the member named by
`$2980 + $40` to walk.

saves/ow_w0.state (one member), `$7F0000` = 80 and `$7F01CF` = 40 poked on frame 20 on both sides (PEEK_POKE_AT /
CT_POKEWRAM_LIST). Case `fresh`: Y on f40. Case `tab 2`: X, the ribbon to its third tab, B, then Y. The port's pictures
around the build and the fade against the cartridge's --peek P + 2 (the menus' own shift).

    ow-exch-open: <case>: <n> of <m> pictures differ: f<P> <px>, ...
"""
import concurrent.futures as cf
import glob
import os
import subprocess

from epoch_board_cmp import ROOT, raw_rgb

OUT = os.path.join(ROOT, 'build', '_owexch')
POKE = '20:7F0000=80,7F01CF=40'
CASES = (('fresh', '0:40,2:2,0:60', 78), ('tab 2', '0:40,200:2,0:70,80:2,0:10,80:2,0:20,1:2,0:80,2:2,0:60', 266))
SPAN = 14


def peek(tag, pad, n):
    o = os.path.join(OUT, '%s_o%d.raw' % (tag, n))
    bs, t = [], 0
    for it in pad.split(','):
        b, k = it.split(':'); k = int(k)
        if t + k >= n: bs.append('%s:%d' % (b, n - t)); break
        bs.append(it); t += k
    subprocess.run([os.path.join(ROOT, 'build', 'ct.exe'), '--peek', 'saves/ow_w0.state', o, '--btnscript', ','.join(bs)],
                   cwd=ROOT, capture_output=True, env=dict(os.environ, CT_ORACLE_LOGICAL='1', PEEK_POKE_AT=POKE))
    return raw_rgb(o, True)


def main():
    os.makedirs(OUT, exist_ok=True)
    for f in glob.glob(os.path.join(OUT, '*')): os.remove(f)
    for i, (name, pad, p0) in enumerate(CASES):
        walk = ['n:%d' % (int(k) + (j == 0)) if b == '0' else 'H%s:%s' % (b, k)
                for j, (b, k) in enumerate(it.split(':') for it in pad.split(','))]
        fs = list(range(p0, p0 + SPAN))
        env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', CT_AUDIO_LOCKSTEP='1',
                   CT_AUDIO_SEEDSTATE='saves/ow_w0.state', CT_POKEWRAM_LIST=POKE, CT_SHOTS=os.path.join(OUT, 'p%d' % i),
                   CT_SHOTS_AT=','.join(map(str, fs)), CT_SHOTS_EXIT='1')
        subprocess.run([os.path.join(ROOT, 'build', 'Belthasar.exe'), '--assets', 'ct_assets.dat', '--loadwram',
                        'saves/field_re/ow_w0.lakewram', '--walkscript', ','.join(walk) + ',n:200'], cwd=ROOT, env=env,
                       capture_output=True)
        with cf.ThreadPoolExecutor(4) as ex:
            oo = list(ex.map(lambda f: peek('c%d' % i, pad, f + 2), fs))
        bad = []
        for f, o in zip(fs, oo):
            pp = os.path.join(OUT, 'p%d_f%d.raw' % (i, f))
            if not os.path.exists(pp): bad.append('f%d MISSING' % f); continue
            p = raw_rgb(pp, False)
            n = sum(p(x, y) != o(x, y) for y in range(224) for x in range(256))
            if n: bad.append('f%d %d' % (f, n))
        lit = sum(any(raw_rgb(os.path.join(OUT, 'p%d_f%d.raw' % (i, f)), False)(x, 100) != (0, 0, 0) for x in range(256))
                  for f in fs if os.path.exists(os.path.join(OUT, 'p%d_f%d.raw' % (i, f))))
        print('ow-exch-open: %s: %d of %d pictures differ (%d not black)%s' % (
            name, len(bad), len(fs), lit, ': ' + ', '.join(bad) if bad else ''))


if __name__ == '__main__':
    main()
