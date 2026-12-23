#!/usr/bin/env python3
r"""X on the overworld around a music region's border: the region object's three posts and the menu's two waits, against
the rule's cartridge.

    python tools/ow_menu_music_cmp.py

C2/2F94, the music region's object, runs in the world's pass: over a region whose song (`$1B9B[region]`) is not the one
playing (`$02AE`) it asks for the fade `81 0C 00 FF`, 60 passes later for the song `10 <song> FF 80` (and stores `$02AE`),
and on the next look for `81 00 FF FF`. Each request (C2/2ED9: `$1E00`, `$1BEC` = 1) is posted by the main loop, after the
NMI: C2/23EF in free roam, C2/0454 in the waits of 17 NMIs before and after the menu (C2/252F, C2/257F). The song's upload
keeps the main loop inside `JSL C7/0004` across vblanks: the passes go on, the wait's count does not, and a `$027C` = 5
stored meanwhile is met once it is back.

The border: `$02AE` = 05 poked on frame 20 of saves/ow_w0.state on both sides (PEEK_POKE_AT / CT_POKEWRAM_LIST), the
object's own compare then does the rest. X is pressed on each frame of PRESS; the last five close the menu with B, so
that the song falls in the way back. Per press, a side's line: the frames `$027C` and `$02AE` change, the frame of the
menu's own prelude (its last post), and the commands posted, in order.

    ow-menu-music: X f<n>: <same|DIFFERENT> -- <the cartridge's line>[ | port <...>]
    ow-menu-music: <n> of <m> presses differ
"""
import concurrent.futures as cf
import os
import re
import subprocess

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, 'build', '_owmusic')
PRESS = [(x, 0) for x in (18, 19, 22, 62, 63, 65, 77, 79, 80, 81, 82, 83)] + [(x, 60) for x in (44, 48, 52, 56, 58)]
CELLS = (('7E027C', 1), ('7E02AE', 1), ('7E1E00', 4))


def line(rows):
    out, posts, last, prelude = [], [], {}, 0
    for f, st, song, box in rows:
        for k, v in (('$027C', st), ('$02AE', song)):
            if v != last.get(k):
                if k in last:
                    out.append('%s=%s@%d' % (k, v, f))
                last[k] = v
        if box[:2] == '00' and box[2:] != last.get('box'):       # the driver took the command: `$1E00` back to 0
            last['box'] = box[2:]
            posts.append(box[2:]); prelude = f if box[2:4] == '01' else prelude
    return ' '.join(out) + ' menu@%d posts %s' % (prelude, ' '.join(posts[1:]))


def cart(p):
    x, close = p
    n = 320 if close else 200
    pad = '0:%d,200:2,' % x + ('0:%d,1:2,' % close if close else '') + '0:%d' % n
    r = subprocess.run([os.path.join(ROOT, 'build', 'ct.exe'), '--monitor', ','.join('%s:%d' % c for c in CELLS), '--from',
                        'saves/ow_w0.state', '--btnscript', pad, '--frames', str(n), '--diff'], cwd=ROOT, capture_output=True,
                       env=dict(os.environ, CT_ORACLE_LOGICAL='1', PEEK_POKE_AT='20:2AE=05'), text=True, errors='replace')
    return line([(int(m[1]), m[2], m[3], m[4]) for m in re.finditer(
        r'^\s+f(\d+)\s+7E027C=(..)\*?\s+7E02AE=(..)\*?\s+7E1E00=(.{8})', r.stdout, re.M)])


def port(p):
    x, close = p
    n = 320 if close else 200
    d = os.path.join(OUT, 'x%d' % x)
    os.makedirs(d, exist_ok=True)
    walk = 'n:%d,H200:2,' % (x + 1) + ('n:%d,H1:2,' % close if close else '') + 'n:%d' % n
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', CT_AUDIO_LOCKSTEP='1',
               CT_AUDIO_SEEDSTATE='saves/ow_w0.state', CT_POKEWRAM_LIST='20:2AE=05',
               CT_FIELD_MEMMON=','.join('%s:%d' % (a[2:], k) for a, k in CELLS),
               CT_SHOTS=os.path.join(d, 's'), CT_SHOTS_AT=str(n), CT_SHOTS_EXIT='1')
    r = subprocess.run([os.path.join(ROOT, 'build', 'Belthasar.exe'), '--assets', 'ct_assets.dat', '--loadwram',
                        'saves/field_re/ow_w0.lakewram', '--walkscript', walk], cwd=ROOT, env=env, capture_output=True,
                       text=True, errors='replace')
    return line([(int(m[1]), m[2], m[3], m[4]) for m in re.finditer(
        r'^fmemmon f(\d+) .*?027C=(..)\*? +02AE=(..)\*? +1E00=(.{8})', r.stdout, re.M)])


def main():
    os.makedirs(OUT, exist_ok=True)
    with cf.ThreadPoolExecutor(4) as ex:
        c, p = list(ex.map(cart, PRESS)), list(ex.map(port, PRESS))
    for (x, _), a, b in zip(PRESS, c, p):
        print('ow-menu-music: X f%d: %s -- %s%s' % (x, 'same' if a == b else 'DIFFERENT', a, '' if a == b else ' | port ' + b))
    print('ow-menu-music: %d of %d presses differ' % (sum(a != b for a, b in zip(c, p)), len(PRESS)))


if __name__ == '__main__':
    main()
