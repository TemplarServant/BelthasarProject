#!/usr/bin/env python3
r"""The overworld's own pictures under the mods: the world map (Select, C2/631F) and the Epoch's time gauge (Y, C2/6A34).

    python tools/ow_own_picture_cmp.py [map] [gauge]

Both are one screen of mode 7 shown in place of the walkable world, which goes on being composed under them. A mod that
draws from the world's parts must not draw them there (issue #473): the frames between showed the world's blocks in place
of the map, and the widescreen its cells at the sides.

The port runs with every option off (the picture graded against) and with each mode of MODES, `t` being the moment between
two frames that is drawn (CT_UPSHOTS_T); the picture is read as it is uploaded (CT_UPSHOTS). At FRAMES frames spread over
the stretch the screen is up, the frames without an NMI around it included:

    ow-own-picture: <screen> <mode> <w>x<h>: <n> frames f<a>-f<b>, <d> px of the view differ, <s> px of the sides are not black

And the turns, frame by frame with the frames between on: the world's last frames, the screen's first and last ones and the
world's first ones after it. A frame of the screen or a black one is exact; a world's differs only by what is part of its
way between two frames, its sprites and its clouds (the most of any frame, in the 4x picture's pixels):

    ow-own-picture: <screen> turns: <n> frames of the screen or black, <d> px differ; <n> of the world, at most <m> px

`lit`: the frames whose picture is not black (a stretch of black frames would prove nothing).
"""
import os
import re
import subprocess
import sys
import tempfile

import numpy as np

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRM = os.path.join(ROOT, 'saves', 'downloaded', 'ctjackie', 'srm', 'ch24.srm')
FRAMES = 24

# mode: (settings, the moment drawn, an art pack's scale)
MODES = [('between', {'interpolation': 1}, 128, 0),
         ('wide', {'widescreen': '16:9'}, None, 0),
         ('wide-between', {'widescreen': '16:9', 'interpolation': 1}, 128, 0),
         ('wide-between-x2', {'widescreen': '16:9', 'interpolation': 1, 'render_scale': 2}, 64, 0),
         ('wide-art-x3', {'widescreen': '16:9'}, None, 3)]

# (the gauge's run starts at the power-on, over a minute a mode: the two that show each defect; all five were 0 on 2026-12-24)
GAUGE_MODES = ('between', 'wide-between')


def screens():
    import epoch_board_cmp as E
    y = 3082 + E.WORLD_D4_SHIFT + 1
    return {
        # on foot in 1000 A.D.: Select, the map, B
        'map': (['--scene', '1', '--loadwram', 'saves/field_re/ow_w0.lakewram', '--walkscript', '.:900'],
                {'CT_SRAM_FRESH': '1', 'CT_HOLDBTN': '02@60:2,08@420:2'}, 760),
        # the Epoch in the air (tools/epoch_board_cmp.py --gauge's own drive): Y, the gauge, Up, A
        'gauge': (['--boot', '--walkscript', ','.join(E.GAUGE_P)], {'CT_SRAM': SRM, 'CT_HOLDBTN': '04@%d:2' % y}, y + 420)}


def run(screen, tmp, tag, settings, frames, t=None, art=0):
    args, env, last = screens()[screen]
    ini = os.path.join(tmp, tag + '.ini')
    with open(ini, 'w') as f:
        f.write('[video]\n' + ''.join('%s=%s\n' % kv for kv in dict({'widescreen': 'off', 'interpolation': 0}, **settings).items()))
    pre = os.path.join(tmp, tag)
    e = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', CT_OWGAUGETRACE='1',
             CT_SHOTS=pre + '_s', CT_SHOTS_AT=str(last), CT_SHOTS_EXIT='1', **env)
    if frames:                                     # (none: the probe, a plain headless run for the screen's own frames)
        e.update(CT_SETTINGS=ini, CT_OVERLAY_SHOT=pre + '.bmp@999999:9', CT_UPSHOTS=pre, CT_UPSHOTS_EVERY='0',
                 CT_UPSHOTS_AT=','.join(map(str, frames)))
    if t is not None:
        e['CT_UPSHOTS_T'] = str(t)
    if art:
        pack = os.path.join(tmp, 'pack')
        os.makedirs(pack, exist_ok=True)
        with open(os.path.join(pack, 'pack.ini'), 'w') as f:
            f.write('scale=%d\n' % art)
        e['CT_ART_PACK'] = pack
    r = subprocess.run([os.path.join(ROOT, 'build', 'Belthasar.exe'), '--assets', 'ct_assets.dat'] + args, cwd=ROOT, env=e,
                       capture_output=True, text=True, errors='replace', timeout=280)
    pics = {}
    for f in frames:
        p = '%s_f%d.raw' % (pre, f)
        if os.path.exists(p):
            b = np.fromfile(p, np.uint8)
            w, h = (int(v) for v in b[:8].view(np.uint32))
            pics[f] = b[8:].reshape(h, w, 3)
            os.remove(p)
    return r.stdout, pics


def grade(screen, tmp):
    out, _ = run(screen, tmp, 'probe', {}, [])
    m = re.search(r'%s: f(\d+) load, \d+ cycles = (\d+)' % ('owmap' if screen == 'map' else 'owgauge'), out)
    n = re.search(r'%s: f(\d+) return, \d+ cycles = (\d+)' % ('owmap' if screen == 'map' else 'owgauge'), out)
    if not m or not n:
        print('ow-own-picture: %s: the screen did not come up' % screen)
        return
    a, b = int(m.group(1)) + 1, int(n.group(1)) + int(n.group(2))
    frames = sorted({a + round(k * (b - a) / (FRAMES - 1)) for k in range(FRAMES)})
    w0 = b + 3                                       # the world's first frame after the screen's last black one
    turns = [*range(a - 32, a + 3), *range(a + int(m.group(2)) - 3, a + int(m.group(2)) + 6), *range(b - 40, b - 28), *range(b - 2, w0 + 34)]
    turns = sorted(set(turns))
    _, ref = run(screen, tmp, 'off', {}, turns)
    _, got = run(screen, tmp, 'turns', {'interpolation': 1}, turns, 128)
    px = {f: int((p != ref[f].repeat(4, 0).repeat(4, 1)).any(2).sum()) for f, p in got.items()}
    own = [px[f] for f in px if a - 2 <= f < w0]
    world = [px[f] for f in px if not a - 2 <= f < w0]
    print('ow-own-picture: %s turns: %d frames of the screen or black, %d px differ; %d of the world, at most %d px'
          % (screen, len(own), sum(own), len(world), max(world)))
    del ref, got
    _, ref = run(screen, tmp, 'off', {}, frames)
    lit = sum(bool(p.any()) for p in ref.values())
    print('ow-own-picture: %s off: %d frames f%d-f%d, %d lit' % (screen, len(ref), a, b, lit))
    for name, settings, t, art in MODES:
        if screen == 'gauge' and name not in GAUGE_MODES:
            continue
        _, got = run(screen, tmp, name, settings, frames, t, art)
        d = s = 0
        size = ''
        for f, p in got.items():
            h, w = p.shape[:2]
            size = '%dx%d' % (w, h)
            k, x0 = h // 224, (w - h // 224 * 256) // 2
            view = ref[f].repeat(k, 0).repeat(k, 1)
            d += int((p[:, x0:x0 + 256 * k] != view).any(2).sum())
            s += int(p[:, :x0].any(2).sum() + p[:, x0 + 256 * k:].any(2).sum())
        print('ow-own-picture: %s %s %s: %d frames f%d-f%d, %d px of the view differ, %d px of the sides are not black'
              % (screen, name, size, len(got), a, b, d, s))
        if os.environ.get('OW_OWN_DUMP') and got:
            from PIL import Image
            Image.fromarray(got[frames[len(frames) // 2]]).save(os.path.join(os.environ['OW_OWN_DUMP'], '%s_%s.png' % (screen, name)))


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as td:
        for sc in sys.argv[1:] or ['map', 'gauge']:
            grade(sc, td)
