#!/usr/bin/env python3
r"""The widescreen's adjustments scene by scene (src/app/field_wide_scenes.c, a mod): nothing pops beside the view, and the game is
the same game.

    python tools/wide_side_scenes_cmp.py [case ...] [-jN]                    # default: all, two runs at a time

A script that places, shows or hides an object just past the 256 columns does it off the original screen; the widescreen's
sides show the place, and the object popped there (issue #50). Each case plays a leg of the route (tools/playthrough.py, the
port alone) up to the scene, at 16:9 and with the option off (home: the bird is not in the view where the game hides it;
launch: the Epoch's shaft, drawn from BG2's tilemap in the 256 columns):

    wide-scenes: <case> loc <L>: <n> pops; <p> pictures, <d> without the game's own 256 columns; the game's run: <same|differs>

`pops` are CT_WIDEPOP's lines for the location over the whole run (an object the sides alone show that appears, vanishes or
jumps more than 16 px in a frame); the pictures are the scene's, every one looked for whole in the wide picture of its frame; the
run is what the playthrough grades (location, story, places, party, clock ...), frame by frame.

Two more look at the wide picture alone. tank: the Dragon Tank comes in from the left side, and no picture lacks its body (its
sprite's class stands on frame 0) or its wheel (latched a frame after the body), by their colours. sea: the room of the winged
Epoch, its first frames; what stands in the sides is the 256 picture's sea, which repeats every 256 columns:

    wide-scenes: tank: <n> pictures, <b> without its body, <w> without its wheel
    wide-scenes: sea: <p> px of the sides are not the sea

door: the same tank with the option scene_adjustments, from the party's stop to its own: its head waits clear of the
tower's wall, it rolls from there to the game's place, and the game is the same game; a snapshot taken in the wait or in the roll
goes on as the run does. Each picture's wall, at the head's lines, is looked for among those with the tank far past it, and the snout's column (less the shake of the screen) is set against the picture's before:

    wide-scenes: door: <n> pictures, <t> with the head over the tower (<o> with the option off), <s> steps back or over a pixel;
    rolls <p> px; <w> without the wheel in its place; <d> unlike the game's once it stands there; a snapshot in the wait and one in the roll, loaded: <l> pictures,
    <u> unlike the run's; <q> pops; the game's run: <same|differs>

disasm/notes/wide_side_scenes.md has the scenes (checks `wide-side-scenes-*`).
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

# case: leg, location, the frames played, the scene's pictures (first frame, step)
CASES = {
    'bird': ('14_canyon_out', '070', 460, 200, 12),              # stands there from the load, not from the lead's coming near
    'bridge': ('63_zombor', '087', 2100, 1700, 20),              # three fallen knights set aside for after the fight: not shown
    'ledge': ('65_denadoro', '091', 3640, 3570, 4),              # walks off to the left and on, out of the picture
    'arrest': ('30_arrest', '015', 4800, 4620, 10),              # four soldiers walk in from the picture's edges
    'cave': ('58_heckran_cave', '02F', 10560, 10340, 12),        # four enemies come in from the left, one after another
    'bones': ('63_zombor', '087', 21850, 20880, 30),             # four of Zombor's come flying in from the right; Ozzie runs off
    'visit': ('61_zenan_supplies', '087', 18880, 18760, 8),      # the first visit: a knight walks out, and does not vanish midway
    'home': ('29_gate_home', '070', 780, 560, 20),               # the way back: the bird is hidden in the view, before the fight
    'launch': ('109_mt_woe_climb', '0F3', 11900, 11800, 10),     # BG2 driven on its own: rows of the tilemap, not of the map
    'rain': ('44_day_of_lavos', '1F7', 3816, 3700, 29),          # 1999's rain of fire falls beside the view too (RAIN)
}
TANK = ('35_dragon_tank', '01C', 1050, 1027, 1)
DOOR = ('35_dragon_tank', '01C', 1245, 960, 1)
DOOR_STOP = 1237                                             # the tank is at its own place from here on
DOOR_CLEAR = 1200                                            # ...and its head far past the tower, wherever it waited
DOOR_WAITS, DOOR_ROLLS = 1000, 1100                          # a snapshot in the wait and one in the middle of the roll

# The rain of fire lands at a random one of the view's 256 columns; the sides show the same fire 256 columns on. Each of its
# colours is brighter than anything on the map; the sides' columns next to the view are not looked at (a blast across the edge
# is not drawn twice).
RAIN = ('rain',)

# A text box is centred in the wide picture; the bridge's view stands at column 28 of it while Ozzie speaks, so his box is not
# where the 256 picture has it. Those frames' pictures are not compared (their pops are counted).
BOX = {'bones': range(21665, 21750)}


def play(case, wide, adjust=0, save=None):
    """One run of the case: (its pops, {frame: picture}, the graded cells' timeline)."""
    leg, loc, frames, first, step = {'tank': TANK, 'door': DOOR}.get(case) or CASES[case]
    import playthrough as P
    d = tempfile.mkdtemp(prefix='wide_scenes_')
    try:
        ini = os.path.join(d, 's.ini')
        with open(ini, 'w') as f:
            f.write('[video]\nvsync=0\nwindow_scale=1\nscale=integer\naspect=pixel\nfilter=nearest\n' +
                    ('widescreen=16:9\n' if wide else '') + ('scene_adjustments=1\n' if adjust else ''))
        os.environ.update(CT_SETTINGS=ini, CT_OVERLAY_SHOT=os.path.join(d, 'o.bmp') + '@99999999:9', CT_WIDEPOP='1',
                          CT_WIDESHOTS=os.path.join(d, 'w'), CT_WIDESHOTS_FROM=str(first), CT_WIDESHOTS_EVERY=str(step))
        for k in ('CT_SAVESTATE_AT', 'CT_SAVESTATE'):
            os.environ.pop(k, None)
        if save:
            os.environ.update(CT_SAVESTATE_AT=str(save[0]), CT_SAVESTATE=save[1])
        P.TMP = d
        legs = P.route()
        i = P.find(legs, leg)
        pad, n = [], frames
        for b, q in legs[i]['pad']:
            if n <= 0:
                break
            pad.append((b, min(q, n)))
            n -= q
        if n > 0:
            pad.append((0, n))                               # (past the leg's end: no button)
        tl, _ = P.port_timeline(P.start_of(legs, i), pad, P.last_key(legs, i))
        pops = [s for s in P.PORT_STDOUT.splitlines() if s.startswith('widepop:') and ' loc=%s ' % loc in s]
        pics = {}
        for f in range(first, frames + 1, step):
            fn = os.path.join(d, 'w_f%d.raw' % f)
            if os.path.exists(fn) and f not in BOX.get(case, ()):
                b = open(fn, 'rb').read()
                w, h = struct.unpack('<II', b[:8])
                pics[f] = np.frombuffer(b, np.uint8, w * h * 3, 8).reshape(h, w, 3)
        return pops, pics, tl
    finally:
        shutil.rmtree(d, ignore_errors=True)


def holds(wide, own):
    """The game's own picture stands whole in the wide one (at any column: the camera moves the view in it)."""
    w = own.shape[1]
    return wide.shape[0] == own.shape[0] and any(np.array_equal(wide[:, x:x + w], own) for x in range(wide.shape[1] - w + 1))


def tank():
    _, pics, _ = play('tank', 1)
    body = wheel = 0
    for p in pics.values():
        r, g, b = (p[60:210, :140].astype(int)[..., k] for k in range(3))
        body += int(((r > g + 30) & (g >= b)).sum()) < 1200
        r, g, b = r[60:145, :60], g[60:145, :60], b[60:145, :60]
        wheel += int(((abs(r - g) < 20) & (abs(g - b) < 30) & (r > 70) & (r < 180)).sum()) < 200
    return 'wide-scenes: tank: %d pictures, %d without its body, %d without its wheel' % (len(pics), body, wheel)


def loaded(state, frames):
    """The first pictures of a run that starts from a snapshot (--loadstate), in the widescreen with the option on."""
    d = tempfile.mkdtemp(prefix='wide_scenes_')
    try:
        at = os.path.join(d, 'l')
        with open(at + '.ini', 'w') as f:
            f.write('[video]\nvsync=0\nwindow_scale=1\nscale=integer\naspect=pixel\nfilter=nearest\nwidescreen=16:9\nscene_adjustments=1\n')
        env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOAUDIO='1', CT_NOPACE='1', CT_SETTINGS=at + '.ini',
                   CT_WIDESHOTS=at, CT_WIDESHOTS_FROM='0', CT_WIDESHOTS_EVERY='1', CT_OVERLAY_SHOT=at + '.bmp@%d:9' % (frames + 2))
        for k in ('CT_SAVESTATE_AT', 'CT_SAVESTATE'):
            env.pop(k, None)
        subprocess.run([os.path.join(ROOT, 'build', 'Belthasar.exe'), '--assets', 'ct_assets.dat', '--loadstate', state,
                        '--walkscript', '.:%d' % (frames + 20)], cwd=ROOT, env=env, stdout=subprocess.DEVNULL,
                       stderr=subprocess.DEVNULL, timeout=120)
        pics = []
        for f in range(frames):
            fn = at + '_f%d.raw' % f
            if os.path.exists(fn):
                b = open(fn, 'rb').read()
                w, h = struct.unpack('<II', b[:8])
                pics.append(np.frombuffer(b, np.uint8, w * h * 3, 8).reshape(h, w, 3))
        return pics
    finally:
        shutil.rmtree(d, ignore_errors=True)


def door():
    d = tempfile.mkdtemp(prefix='wide_scenes_')
    try:
        roll, wait = os.path.join(d, 'roll.state'), os.path.join(d, 'wait.state')
        pops, on, tl = play('door', 1, 1, (DOOR_ROLLS, roll))
        _, off, tl0 = play('door', 1, 0, (DOOR_WAITS, wait))         # (a snapshot holds the game, which is the same one)
        again = [(p, on[f + k]) for f, s in ((DOOR_WAITS, wait), (DOOR_ROLLS, roll)) for k, p in enumerate(loaded(s, 20))]
    finally:
        shutil.rmtree(d, ignore_errors=True)
    other = sum(not np.array_equal(p, q) for p, q in again)
    head = np.s_[62:78, :52]                                 # (the tower's wall at the lines of the tank's head)
    clear = {on[f][head].tobytes() for f in on if f >= DOOR_CLEAR}   # (the screen shakes: one for each of its places)
    wall = on[1240][60:84, 2:40]
    over, was = (sum(p[f][head].tobytes() not in clear for f in p) for p in (on, off))
    at, wheel = [], 0
    for f in sorted(on):
        shift = min(((dx, dy) for dx in (0, -1, 1) for dy in (0, -1, 1)),    # (...how far, by the wall behind the tank)
                    key=lambda s: int((on[f][60 + s[1]:84 + s[1], 2 + s[0]:40 + s[0]] != wall).sum()))
        r, g, b = (on[f][60:100, 58:185].astype(int)[..., k] for k in range(3))
        snout = int(np.nonzero(((r > g + 30) & (g >= b) & (r > 90)).any(0))[0].max())
        at.append(snout - shift[0])
        r, g, b = (on[f][118:142, snout - 4:snout + 26].astype(int)[..., k] for k in range(3))      # (its greys, 62 to 32 columns back)
        wheel += int(((abs(r - g) < 20) & (abs(g - b) < 30) & (r > 70) & (r < 180)).sum()) < 230
    steps = sum(not 0 <= y - x <= 1 for x, y in zip(at, at[1:]))
    unlike = sum(not np.array_equal(on[f], off[f]) for f in on if f >= DOOR_STOP)
    return 'wide-scenes: door: %d pictures, %d with the head over the tower (%d with the option off), %d steps back or over a pixel; rolls %d px; %d without the wheel in its place; ' \
           '%d unlike the game\'s once it stands there; a snapshot in the wait and one in the roll, loaded: %d pictures, %d unlike the run\'s; ' \
           '%d pops; the game\'s run: %s' % (
               len(on), over, was, steps, at[-1] - at[0], wheel, unlike, len(again), other, len(pops), 'same' if tl and tl == tl0 else 'differs')


def sea():
    d = tempfile.mkdtemp(prefix='wide_scenes_')
    try:
        pic = []
        for tag, w in (('wide', '16:9'), ('own', 'off')):
            at = os.path.join(d, tag)
            with open(at + '.ini', 'w') as f:
                f.write('[video]\nvsync=0\nwindow_scale=1\nscale=integer\naspect=pixel\nfilter=nearest\nwidescreen=%s\n' % w)
            env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOAUDIO='1', CT_NOPACE='1',
                       CT_SETTINGS=at + '.ini', CT_WIDESHOTS=at, CT_WIDESHOTS_FROM='60', CT_WIDESHOTS_EVERY='60',
                       CT_OVERLAY_SHOT=at + '.bmp@62:9')
            subprocess.run([os.path.join(ROOT, 'build', 'Belthasar.exe'), '--assets', 'ct_assets.dat', '--scene', str(0x1D9),
                            '--at', '8', '8'], cwd=ROOT, env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=120)
            b = open(at + '_f60.raw', 'rb').read()
            n, h = struct.unpack('<II', b[:8])
            pic.append(np.frombuffer(b, np.uint8, n * h * 3, 8).reshape(h, n, 3))
        wide, own = pic
        m = (wide.shape[1] - 256) // 2                       # (the view in the middle: the room has no edge)
        want = np.concatenate([own[:, 256 - m:], own, own[:, :m]], 1)
        ship = np.zeros(want.shape[1], bool)                 # (the columns the Epoch stands in, 256 from a side's)
        ship[:m] = np.arange(256 - m, 256) < 200
        ship[256 + m:] = np.arange(m) > 56
        return 'wide-scenes: sea: %d px of the sides are not the sea' % int((want != wide).any(2)[:, ~ship].sum())
    finally:
        shutil.rmtree(d, ignore_errors=True)


def fire_beside(pics):
    """(fire pixels in the sides, those not standing 256 columns from the view's own)."""
    n = unlike = 0
    for w in pics.values():
        fire = (w[..., 0] > 200) & (w[..., 1] > 160)
        side = (w.shape[1] - 256) // 2
        for a, b in ((fire[:, :side - 48], fire[:, 256:256 + side - 48]),
                     (fire[:, side + 256 + 48:], fire[:, side + 48:side + side])):
            n += int(a.sum())
            unlike += int((a != b).sum())
    return n, unlike


def first_difference(a, b):
    """Where two runs' graded cells ([(frame, {cell: value})] on change) part: a line for a check that fails."""
    for (f, x), (g, y) in zip(a, b):
        if (f, x) != (g, y):
            return 'f%d %s | f%d %s' % (f, x, g, y)
    return 'one ends sooner: %d and %d changes, the last %s | %s' % (len(a), len(b), a[-1:], b[-1:])


def main():
    names = [a for a in sys.argv[1:] if not a.startswith('-j')] or list(CASES) + ['tank', 'door', 'sea']
    jobs = ([int(a[2:]) for a in sys.argv[1:] if a.startswith('-j')] or [2])[0]
    for n in names:
        if n not in CASES and n not in ('tank', 'door', 'sea'):
            print('wide-scenes: no case %s (%s tank door sea)' % (n, ' '.join(CASES)))
            return 1
    os.chdir(ROOT)
    bad = 0
    with concurrent.futures.ProcessPoolExecutor(jobs, max_tasks_per_child=1) as ex:
        runs = {(n, w): ex.submit(play, n, w) for n in names if n in CASES for w in (1, 0)}
        looks = [ex.submit(f) for n, f in (('tank', tank), ('door', door), ('sea', sea)) if n in names]
        for n in [x for x in names if x in CASES]:
            pops, on, tl = runs[n, 1].result()
            _, off, tl0 = runs[n, 0].result()
            lost = [f for f in off if f not in on or not holds(on[f], off[f])]
            same = bool(tl) and tl == tl0
            print('wide-scenes: %s loc %s: %d pops; %d pictures, %d without the game\'s own 256 columns; the game\'s run: %s' % (
                n, CASES[n][1], len(pops), len(off), len(lost), 'same' if same else 'differs'), flush=True)
            if n in RAIN:
                fire, unlike = fire_beside(on)
                print('wide-scenes: %s: %d px of fire beside the view, %d unlike its own' % (n, fire, unlike), flush=True)
                bad |= not fire or bool(unlike)
            if not same:
                print('  the cells, on | off: ' + first_difference(tl, tl0))
            for s in pops[:4]:
                print('  ' + s)
            if lost:
                print('  first without them: f%d' % lost[0])
            bad |= bool(pops or lost or not same or not off)
        for q in looks:
            print(q.result(), flush=True)
    return bad


if __name__ == '__main__':
    sys.exit(main())
