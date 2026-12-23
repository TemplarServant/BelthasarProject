#!/usr/bin/env python3
"""A fight's frames between under an effect's light -- a check (a mod; issue #444).

    python tools/fight_light_check.py uncovered|owners [<fight> ...]

The fights: `zombor` (Lucca's and Frog's crystal over Zombor, the attract demo's) and `flametoss` (the Naga-ettes' chapel).
Each runs build/Belthasar.exe headless, 16:9 at 2x, and looks at the picture halfway between every two frames (CT_UPSHOTS_T=128).

`uncovered`: the pixels of it darker than everything within 4 of the game's pixels, both in the frame and in the one before.
A picture between only moves what the frames show, so such a pixel is one that a combatant uncovered; laid without the
effect's light, it is a dark speck in it.
`owners`: the same pictures against the ones whose figures are drawn again from their own art (CT_HDART=same), each at its
combatant's place: a combatant whose owner was lost to the light stays behind and differs.
Each line says how many pictures, and pixels of them, are not the frame's own: a combatant that lost its owner in both runs
alike stands still in both, and only that count tells.
"""
import os
import subprocess
import sys
import tempfile

import numpy as np

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
NEAR = 8                                             # 4 of the game's pixels, at 2x
NAGA = 'saves/field_re/m81_nuns_lake'
FIGHTS = {                                           # scene, WRAM image, the first and the last picture, what else the run needs
    'zombor': (135, 'saves/attract_zombor_pre.lakewram', 330, 470, {}),
    'flametoss': (129, NAGA + '.lakewram', 640, 700, {
        'CT_POKEWRAM': '2839=80', 'CT_AUDIO_SEEDSTATE': NAGA + '.state', 'CT_SEED_VRAM': NAGA + '.state', 'CT_BATTLE_SCRIPT_ABS': '1',
        'CT_BATTLE_SCRIPT': 'n:137,a:2,n:10,a:2,n:345,d:2,n:10,a:2,n:10,a:2,n:6,d:2,n:10,a:2,n:200'}),
}


def start(d, fight, t, **more):
    scene, wram, first, last, env = FIGHTS[fight]
    os.makedirs(d)
    ini = os.path.join(d, 'up.ini')
    with open(ini, 'w') as f:
        f.write('[video]\nvsync=0\ninterpolation=0\nrender_scale=2\nwidescreen=16:9\n')
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_AUDIO_LOCKSTEP='1', CT_NOPACE='1', CT_SETTINGS=ini,
               CT_OVERLAY_SHOT=os.path.join(d, 'end.bmp') + '@%d:9' % (last + 600), CT_OVERLAY_SHOT_SIZE='1920x1080',
               CT_UPSHOTS=os.path.join(d, 'up'), CT_UPSHOTS_T=str(t), CT_UPSHOTS_AT=','.join(map(str, range(first - 1, last + 1))),
               CT_SHOTS=os.path.join(d, 's'), CT_SHOTS_AT=str(last + 1), CT_SHOTS_EXIT='1', CT_SHOTS_LUMA='1', **env, **more)
    return subprocess.Popen([os.path.join(ROOT, 'build', 'Belthasar.exe'), '--assets', 'ct_assets.dat', '--scene', str(scene),
                             '--loadwram', wram], cwd=ROOT, env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def picture(d, n):
    with open(os.path.join(d, 'up_f%d.raw' % n), 'rb') as f:
        b = f.read()
    w, h = np.frombuffer(b[:8], '<u4')
    return np.frombuffer(b[8:], np.uint8).reshape(h, w, 3)


def light(p):
    return p.astype(np.int32) @ np.array([299, 587, 114]) // 1000


def darkest_near(a):
    """The darkest value within NEAR of each place."""
    for axis in (0, 1):
        pad = [(0, 0), (0, 0)]
        pad[axis] = (NEAR, NEAR)
        a = np.lib.stride_tricks.sliding_window_view(np.pad(a, pad, mode='edge'), 2 * NEAR + 1, axis).min(-1)
    return a


def check(what, fight):
    first, last = FIGHTS[fight][2:4]
    with tempfile.TemporaryDirectory(prefix='fight_light_') as root:
        half, other = os.path.join(root, 'half'), os.path.join(root, 'other')
        whole = os.path.join(root, 'whole')
        runs = [start(half, fight, 128), start(whole, fight, 256)]
        if what == 'owners':
            runs.append(start(other, fight, 128, CT_HDART='same'))
        for r in runs:
            r.wait(timeout=240)
        moved = movedpx = found = pictures = 0
        for n in range(first, last + 1):
            p, now = picture(half, n), picture(whole, n)
            px = int((p != now).any(-1).sum())
            moved += px > 0
            movedpx += px
            if what == 'owners':
                off = int((p != picture(other, n)).any(-1).sum())
            else:
                off = int((light(p) < darkest_near(np.minimum(light(now), light(picture(whole, n - 1))))).sum())
            found += off
            pictures += off > 0
    print('fight-light: %s: %s: %d pictures between frames, %d of them moved (%d px); %s: %d px in %d pictures' % (
        what, fight, last + 1 - first, moved, movedpx,
        'differ from the figures drawn apart' if what == 'owners' else 'darker than all around', found, pictures))


def main():
    if len(sys.argv) < 2 or sys.argv[1] not in ('uncovered', 'owners') or set(sys.argv[2:]) - set(FIGHTS):
        sys.exit(__doc__)
    for fight in sys.argv[2:] or FIGHTS:
        check(sys.argv[1], fight)


if __name__ == '__main__':
    main()
