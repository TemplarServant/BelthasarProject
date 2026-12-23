#!/usr/bin/env python3
r"""Past the game's own picture (the widescreen's sides, the taller picture's lines: mods) figures take the scene's light, and
cover one another, as they do in it (issues #421 and #423).

    python tools/wide_side_light_cmp.py [case ...]                           # default: all, two runs at a time

Loc 050, Leene Square at night: its coloured lights are a sub screen added to the picture. The same pixels round a figure, past
the view in one picture and in it in another:

    wide-light: <case>: <n> pictures, <d> px differ from the view

At the end of the game (the start of leg 160 of the playthrough's route) the lights shine over the figures too, and come round
every 96 frames. The view goes up and to the right, so a figure that stands in it is beside it 96 or 192 frames later:

    sides    16:9, a figure of the left side, in twelve pictures with the view on the move
    corner   the taller picture, one that the left side and the lines below share
    left     the taller picture, one in its left side

The same frames of two runs, one of them on a walk to the left:

    rows     the taller picture on the leg's own walk, figures the view never comes near: the script gives them their palette row
             (op 0x33)
    lines    the taller picture with the lead still, figures of the lines above the view

Opened by itself, the room has its lights on the map alone. The same frame of two runs, the lead started in two places:

    pair     16:9, two figures of the right side, one before the other: no light of the map over them, and the front one in front

disasm/notes/wide_side_scenes.md sec. 7 (check `wide-side-light`).
"""
import concurrent.futures
import os
import shutil
import struct
import subprocess
import sys
import tempfile

import numpy as np

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
FIELD = os.environ.get('PT_FIELD') or os.path.join(ROOT, 'build', 'Belthasar.exe')
INI = '[video]\nvsync=0\nwindow_scale=1\nscale=integer\naspect=pixel\nfilter=nearest\nwidescreen=%s\n'
LEG = '160_fair_farewells_the_end'
UP_LEFT, STAY = ((0, 16), (16, 150), (64, 284)), ((0, 450),)   # a pad: still, up, left
# a run: the option, and the leg, a pad from the leg's start or the lead's place in 050
WIDE, TALL, LEFT, STILL = ('16:9', LEG), ('display', LEG), ('display', UP_LEFT), ('display', STAY)
SIDE, VIEW = ('16:9', (120, 120)), ('16:9', (420, 200))
# case: the size of the box; what the view's box must have for the picture to count, as (colours, the least pixels of them): the
# figure, and the colours it has only with the light on it (or the second figure); then (a run, the frame, the box's corner past the
# view; a run, the frame, its corner in the view)
CASES = {
    'sides': ((24, 40), (('FF8C29', 15), ('FF29EF FFFF84', 5)), [(WIDE, 374 + k, (40, 160), WIDE, 278 + k, (113 - k, 152 - k)) for k in range(4)]
              + [(WIDE, 381 + k, (40, 168), WIDE, 285 + k, (106 - k, 153 - k)) for k in range(8)]),
    'corner': ((24, 40), (('FF8C29', 15), ('397B84', 5)), [(TALL, 418, (128, 224), TALL, 226, (212, 172))]),
    'left': ((24, 40), (('9C295A', 15), ('31C6FF FFFF84 FFD67B', 5)), [(TALL, 302, (72, 128), TALL, 206, (168, 128))]),
    'rows': ((24, 40), (('C61042', 15), ('FFBD63 CE104A', 6)), [(TALL, 356 + k, (24, 56), LEFT, 356 + k, (312, 80)) for k in range(8)]),
    'lines': ((24, 40), (('C61042', 15), ('1031BD 4AFFFF FFFF9C FFFFB5 FFFF8C E7FF8C', 3)), [(STILL, 346 + k, (168, 0), LEFT, 346 + k, (312, 112)) for k in range(8)]),
    'pair': ((32, 48), (('639CBD', 15), ('7BAD4A', 10)), [(SIDE, 80, (343, 161), VIEW, 80, (158, 161))]),
}


def play(run, frames):
    """{frame: picture} of a run."""
    mod, way = run
    d = tempfile.mkdtemp(prefix='wide_light_')
    try:
        ini = os.path.join(d, 's.ini')
        with open(ini, 'w') as f:
            f.write(INI % mod)
        leg = way in (LEG, UP_LEFT, STAY)
        at = 99999999 if leg else max(frames) + 2            # (a leg ends by itself)
        os.environ.update(CT_SETTINGS=ini, CT_WIDESHOTS=os.path.join(d, 'w'), CT_WIDESHOTS_FROM=str(min(frames)), CT_WIDESHOTS_EVERY='1',
                          CT_OVERLAY_SHOT=os.path.join(d, 'end.bmp') + '@%d:9' % at)
        if mod == 'display':
            os.environ['CT_OVERLAY_SHOT_SIZE'] = '1920x1080'
        if leg:
            import playthrough as P
            P.TMP = d
            legs = P.route()
            i = P.find(legs, LEG)
            pad, left = [], max(frames)
            for b, n in legs[i]['pad'] if way == LEG else way:
                if left <= 0:
                    break
                pad.append((b, min(n, left)))
                left -= n
            P.port_timeline(P.start_of(legs, i), pad, P.last_key(legs, i))
        else:
            subprocess.run([FIELD, '--assets', 'ct_assets.dat', '--scene', '80', '--at', str(way[0]), str(way[1])], cwd=ROOT,
                           env=dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', CT_NOAUDIO='1'),
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=300)
        return {f: load(os.path.join(d, 'w_f%d.raw' % f)) for f in frames}
    finally:
        shutil.rmtree(d, ignore_errors=True)


def load(path):
    if not os.path.exists(path):
        return None
    with open(path, 'rb') as f:
        b = f.read()
    w, h = struct.unpack('<II', b[:8])
    return np.frombuffer(b, np.uint8, w * h * 3, 8).reshape(h, w, 3)


def main():
    names = sys.argv[1:] or list(CASES)
    for n in names:
        if n not in CASES:
            print('wide-light: no case %s (%s)' % (n, ' '.join(CASES)))
            return 1
    os.chdir(ROOT)
    want = {}                                                # (a run: the frames its cases need)
    for n in names:
        for p in CASES[n][2]:
            want.setdefault(p[0], set()).add(p[1])
            want.setdefault(p[3], set()).add(p[4])
    bad = False
    with concurrent.futures.ProcessPoolExecutor(2, max_tasks_per_child=1) as ex:
        runs = {r: ex.submit(play, r, sorted(f)) for r, f in want.items()}
        for name in names:
            (w, h), needs, pairs = CASES[name]
            n = d = 0
            for a, f, (x, y), b, g, (u, v) in pairs:
                p, q = runs[a].result()[f], runs[b].result()[g]
                if p is None or q is None:
                    continue
                p, q = p[y:y + h, x:x + w], q[v:v + h, u:u + w]
                n += all(sum(int((q == list(bytes.fromhex(c))).all(2).sum()) for c in cs.split()) >= k for cs, k in needs)
                d += int((p != q).any(2).sum())
            print('wide-light: %s: %d pictures, %d px differ from the view' % (name, n, d), flush=True)
            bad |= d > 0 or n != len(pairs)
    return bad


if __name__ == '__main__':
    sys.exit(main())
