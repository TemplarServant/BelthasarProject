#!/usr/bin/env python3
r"""Past the game's own picture (the widescreen's sides, the taller picture's lines: mods) an object keeps the colours it has in it.

    python tools/wide_side_colours_cmp.py [case ...]                         # default: all, two runs at a time

A script recolours an object through its OBJ palette row (op 0x88). The cartridge gives it a row near its picture and takes it
back past it; there the mods still show the object, and it changed colour at the crossing (issue #404). One line a case:

    wide-colours: <case> loc <L>: <p> pictures past the view, <s> in the colours of the view, <o> in others

    castle   loc 1BF, a sparkle the script leaves white, as the party goes down the stairs (leg 95 of the playthrough's route, with
             the option off too: the cells the playthrough grades must be the same on every frame)
    chain    loc 189, a sparkle its own loop tints blue: before the ROM first gives it a row, and on the frames after it does
             (f24-f27: the row has its own colours until the loop comes round to the op). With the option off too: the 128 KB of
             the game's memory must be the same at f26, one of them
    chain-back  the same sparkle after the ROM took the row back
    island   loc 188, another one, never near enough for a row
    stone    loc 0FF, the Sun Keep's stone, white and fading, over the top line of the taller picture; the fade goes on there:
             its colour (the mean of the box) in the first and the last picture
    pulse    the same, frame by frame over the end of one fade and the start of the next: both run at once, and the picture must have
             what the ROM's row has in the game's memory ($7E:2300 on: nobody takes it here)
    near     the same stone the first time the party comes up to it, before the ROM ever gave it a row
    near-600 the stone of loc 0BF, the same way. The ROM gives it a row its loop's fade is not on, as a sparkle has taken the one
             it was on: it comes into the view dark, so it must be dark over the line
    item-out 0BF again: the party takes what lay by the stone and goes down. The stone leaves the view as it fades, and the fade goes
             on over the line, as in the row it had (`pulse`'s comparison), though the ROM would now give it the sparkle's row, free
    item     the party turns back: the stone gets that row, and its fade is on the other one. Dark again
    taken    loc 12E, a monster no script recolours: it leaves the view, another one takes its palette row and leaves too, and
             the row, free again, has the other's colours
    back     loc 1BF again: the party comes back up to the sparkle. The ROM will give it its sheet's colours, so it must have
             them from the frame's edge on, not the white it left with

The colours are told apart inside a box where nothing else has them. disasm/notes/wide_side_scenes.md sec. 6 (checks
`wide-side-colours`).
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
INI = '[video]\nvsync=0\nwindow_scale=1\nscale=integer\naspect=pixel\nfilter=nearest\n'


def white(r, g, b):
    return np.minimum(np.minimum(r, g), b) >= 247


def blue(r, g, b):
    return (b >= 250) & (b - r >= 60)


def green(r, g, b):                                          # (both sparkles' sheet)
    return (g - b >= 16) & (g - r >= 40) & (g >= 190)


def pale(r, g, b):
    return (np.abs(r - g) <= 10) & (np.abs(g - b) <= 10) & (r >= 90)


def whitened(r, g, b):                                       # (the sparkle's greys once white: its sheet has only pure white)
    return (r == 247) & (g == 247) & (b == 247)


def brown(r, g, b):                                          # (the monster's coat, in its own row)
    return (r == 107) & (g == 66) & (b == 0)


def unlit(r, g, b):                                          # (0BF's stone in its sheet's colours)
    return ((r == 41) & (g == 41) & (b == 41)) | ((r == 49) & (g == 57) & (b == 49)) | ((r == 66) & (g == 49) & (b == 24))


def lit(r, g, b):                                            # (the same pixels a level or two up)
    return ((r == 57) & (g == 66) & (b == 57)) | ((r == 57) & (g == 57) & (b == 57)) | ((r == 74) & (g == 57) & (b == 33))


def bright(r, g, b):                                         # (any level from 3 up: nothing in the box is as grey but the stone)
    return (np.abs(r - g) <= 10) & (np.abs(g - b) <= 10) & (r >= 74) & (r != 90)


def teal(r, g, b):                                           # (the same pixels in the row the other one left)
    return (r == 82) & (g == 132) & (b == 115)


def dark(r, g, b):                                           # (the stone's sheet: its brightest pixel in those lines)
    return (r == 49) & (g == 57) & (b == 49)


# case: location, the option, the pictures past the view (first, last, step), the box, the colours of the view, the others,
# how many pixels of the first a picture must have, then how to get there: a leg, a leg's start and another pad, or the
# lead's place, the pad (or the steps of --play) and the story flags (offset: value)
ITEM = ((136, 420), 'w:30;g:8,13;g:5,13;u:8;a:3;w:60;a:3;w:60;g:8,13;d:135;w:4;u:60;w:20', {0x13A: 0x07})
ROW_OF = {'pulse': 0, 'item-out': 1}                         # the OBJ row the object's colours are compared with, in the game's memory
CASES = {
    'castle': (0x1BF, '16:9', (160, 180, 2), (340, 40, 398, 80), white, green, 30, '95_magus'),
    'chain': (0x189, '16:9', (14, 27, 1), (345, 84, 398, 110), blue, green, 15, ((265, 143), 'r:100,l:120', {})),
    'chain-back': (0x189, '16:9', (186, 212, 2), (345, 84, 398, 110), blue, green, 15, ((264, 143), 'r:100,l:120', {})),
    'island': (0x188, '16:9', (16, 56, 4), (18, 66, 42, 90), blue, green, 8, ((730, 495), '.:60', {})),
    'stone': (0x0FF, 'display', (208, 300, 4), (241, 0, 255, 6), pale, dark, 50, ((136, 330), '.:200,d:9,.:120', {0x13A: 0x37})),
    'pulse': (0x0FF, 'display', (384, 412, 1), (241, 0, 255, 6), None, None, 60, ((136, 330), '.:200,d:9,.:290', {0x13A: 0x37})),
    'near': (0x0FF, 'display', (142, 160, 2), (240, 0, 256, 10), pale, dark, 12, ((136, 420), '.:60,u:200,.:20', {0x13A: 0x37})),
    'near-600': (0x0BF, 'display', (142, 158, 2), (240, 0, 256, 22), unlit, lit, 12, ((136, 420), '.:60,u:200,.:20', {0x13A: 0x07})),
    'item-out': (0x0BF, 'display', (606, 611, 1), (240, 0, 256, 8), None, None, 12, ITEM),
    'item': (0x0BF, 'display', (622, 627, 1), (240, 0, 256, 8), unlit, bright, 12, ITEM),
    'taken': (0x12E, '16:9', (110, 170, 4), (340, 110, 398, 165), brown, teal, 100, ((400, 216), '.:10,l:70,.:4,r:40,.:50', {})),
    'back': (0x1BF, '16:9', (492, 540, 4), (340, 20, 398, 95), green, whitened, 4,
             ('95_magus', '0:8' + ',40:8,20:4' * 28 + ',80:16,10:16' * 8)),
}


def load(d, frames):
    out = {}
    for f in frames:
        q = os.path.join(d, 'w_f%d.raw' % f)
        if os.path.exists(q):
            b = open(q, 'rb').read()
            w, h = struct.unpack('<II', b[:8])
            out[f] = np.frombuffer(b, np.uint8, w * h * 3, 8).reshape(h, w, 3).astype(int)
    return out


def obj_row(path, slot):
    """The 12 colours (C0/71BC) of an OBJ palette row in the game's live CGRAM page, as the picture has them."""
    with open(path, 'rb') as f:
        f.seek(0x2300 + slot * 32 + 2)
        b = f.read(24)
    words = [b[k] | b[k + 1] << 8 for k in range(0, 24, 2)]
    return {tuple((c >> s & 31) << 3 | (c >> s & 31) >> 2 for s in (0, 5, 10)) for c in words}


MEMORY_AT = {'chain': 26}                                    # the frame the game's memory is compared at, the option on and off


def play(case, on=1):
    """One run of the case: ({frame: picture}, what must not depend on the option: a leg's graded cells' timeline, or the
    game's memory at one frame)."""
    loc, mod, (first, last, step), _, _, _, _, way = CASES[case]
    d = tempfile.mkdtemp(prefix='wide_colours_')
    try:
        ini = os.path.join(d, 's.ini')
        with open(ini, 'w') as f:
            f.write(INI + ('widescreen=%s\n' % mod if on else ''))
        env = dict(CT_SETTINGS=ini, CT_WIDESHOTS=os.path.join(d, 'w'), CT_WIDESHOTS_FROM=str(first), CT_WIDESHOTS_EVERY=str(step),
                   CT_OVERLAY_SHOT=os.path.join(d, 'end.bmp') + '@%d:9' % (last + 2), CT_NOAUDIO='1')
        if mod == 'display':
            env['CT_OVERLAY_SHOT_SIZE'] = '1920x1080'
        frames = range(first, last + 1, step)
        if isinstance(way, str) or len(way) == 2:
            import playthrough as P
            env.pop('CT_NOAUDIO')
            env['CT_OVERLAY_SHOT'] = os.path.join(d, 'end.bmp') + '@99999999:9'
            os.environ.update(env)
            P.TMP = d
            legs = P.route()
            i = P.find(legs, way if isinstance(way, str) else way[0])
            pad, n = [], last
            for b, q in legs[i]['pad'] if isinstance(way, str) else P.expand(way[1]):
                if n <= 0:
                    break
                pad.append((b, min(q, n)))
                n -= q
            tl, _ = P.port_timeline(P.start_of(legs, i), pad, P.last_key(legs, i))
            return load(d, frames), tl
        at, pad, flags = way
        argv = [FIELD, '--assets', 'ct_assets.dat', '--scene', str(loc), '--at', str(at[0]), str(at[1]),
                '--play' if 'g:' in pad else '--walkscript', pad]
        if flags:
            page = bytearray(0x200)
            for k, v in flags.items():
                page[k] = v
            with open(os.path.join(d, 'flags.bin'), 'wb') as f:
                f.write(page)
            argv += ['--loadflags', os.path.join(d, 'flags.bin')]
        if case in ROW_OF:
            env.update(CT_DUMPLIST=os.path.join(d, 'm'), CT_DUMPLIST_AT='%d-%d' % (first, last))
        if case in MEMORY_AT:
            env.update(CT_DUMPWRAM=os.path.join(d, 'wram'), CT_DUMPWRAM_AT=str(MEMORY_AT[case]))
        subprocess.run(argv, cwd=ROOT, env=dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', **env),
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=300)
        if case in ROW_OF:
            return load(d, frames), {f: obj_row(os.path.join(d, 'm_f%d.wram' % f), ROW_OF[case]) for f in frames}
        if case not in MEMORY_AT:
            return load(d, frames), None
        with open(os.path.join(d, 'wram'), 'rb') as f:
            return load(d, frames), f.read()
    finally:
        shutil.rmtree(d, ignore_errors=True)


def main():
    names = sys.argv[1:] or list(CASES)
    for n in names:
        if n not in CASES:
            print('wide-colours: no case %s (%s)' % (n, ' '.join(CASES)))
            return 1
    os.chdir(ROOT)
    bad = 0
    with concurrent.futures.ProcessPoolExecutor(2, max_tasks_per_child=1) as ex:
        runs = {n: ex.submit(play, n) for n in names}
        off = {n: ex.submit(play, n, 0) for n in names if isinstance(CASES[n][7], str) or n in MEMORY_AT}
        for n in names:
            loc, _, (first, last, step), (x0, y0, x1, y1), given, own, least, _ = CASES[n]
            pics, state = runs[n].result()
            rgb = [p[y0:y1, x0:x1].transpose(2, 0, 1) for p in pics.values()]
            if given:
                ng = sum(int(given(*p).sum()) >= least for p in rgb)
                no = sum(bool(own(*p).any()) for p in rgb)
            else:                                            # (what the row has: `state`)
                ng = sum(sum(tuple(c) in state[f] for c in p.reshape(3, -1).T.tolist()) >= least for f, p in zip(pics, rgb))
                no = len(pics) - ng
            run = '' if n not in off else "; the game's %s: %s" % (
                'memory' if n in MEMORY_AT else 'run', 'same' if state and state == off[n].result()[1] else 'differs')
            if n == 'stone' and rgb:
                m = [int(p.mean()) for p in rgb]
                run = '; its colour goes from %d to %d' % (m[0], m[-1])
                bad |= m[-1] > m[0] - 40
            print("wide-colours: %s loc %03X: %d pictures past the view, %d in the colours of the view, %d in others%s" % (
                n, loc, len(pics), ng, no, run), flush=True)
            if 'differs' in run and n not in MEMORY_AT:
                from wide_side_scenes_cmp import first_difference
                print('  the cells, on | off: ' + first_difference(state, off[n].result()[1]))
            bad |= len(pics) != len(range(first, last + 1, step)) or ng != len(pics) or no > 0 or 'differs' in run
    return bad


if __name__ == '__main__':
    sys.exit(main())
