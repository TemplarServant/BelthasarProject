#!/usr/bin/env python3
r"""What a frame costs in a fight, a room, on the world on foot and in the Epoch, one executable against another.

    python tools/frame_time_ab.py <A.exe> <B.exe> [--runs 7] [--case NAME ...] [--limit MS] [--pictures DIR]

Every case is played headless with no pacing, A and B in turns so that both meet the same machine; a run drops its picture
at the window's two ends (CT_SHOTS_AT), and the time between the two files, over the frames between, is what a frame cost.
Printed: each side's median and range in ms, and B over A. Two runs of one executable give the machine's own spread:
`frame_time_ab.py A.exe A.exe` first, with nothing else running.

The rooms and the world start where a leg of the route does and play its pad (tools/playthrough/route.txt), so their state
is the route's own; without it the tool stops and says which leg is missing. `--limit 0.1` ends with an error (1) when B's
median is more than 0.1 ms over A's in any case. With it A runs twice a round, and a case whose two A medians are that far
apart or more is NOT JUDGED (exit 3 when no case is over): the machine was too busy, or the runs too few. `--pictures DIR`
keeps each side's last picture (the 256 x 224 view): a case that began from the wrong state still gives a time, and only its
picture says so.

    frame-time: <case> f<a>-f<b>: A <median> ms (<min>-<max>), B <median> ms (<min>-<max>), B/A <ratio>, B-A <ms>
    ...with --limit, and at its end: , A-A <ms>[ OVER THE LIMIT | NOT JUDGED]
"""
import argparse
import os
import shutil
import statistics
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DIABLOS = ['--scene', '130', '--loadwram', 'saves/battle_re/party3_field.lakewram', '--walkscript', 'l:150']
ZOMBOR = ['--scene', '135', '--loadwram', 'saves/attract_zombor_pre.lakewram']
# name: arguments (or the leg whose start and pad are played), the frames, widescreen ('tall': a window taller than wide, with
# the extra lines past the room's edge drawn), the internal resolution
CASES = {
    'diablos-wide': (DIABLOS, 450, 580, 'display', 4),          # (room 130: a wide room, its fight's arena drawn past the view)
    'diablos-4x3': (DIABLOS, 450, 580, None, 4),
    'zombor-wide': (ZOMBOR, 130, 230, 'display', 4),
    'zombor-magic-wide': (ZOMBOR, 385, 425, 'display', 4),
    'zombor-magic-4x3': (ZOMBOR, 385, 425, None, 4),
    'fair-wide': ('05_bellstairs', 60, 360, 'display', 4),      # (Leene Square, full of people)
    'fair-4x3': ('05_bellstairs', 60, 360, None, 4),
    'map-wide': ('04_to_fair', 30, 240, 'display', 4),          # (1000 A.D., the party walking to the fair)
    'map-4x3': ('04_to_fair', 30, 240, None, 4),
    'map-tall': ('04_to_fair', 30, 240, 'tall', 4),
    'epoch-wide': ('137w_sun_palace', 400, 600, 'display', 4),   # (the Epoch in flight)
    'epoch-4x3': ('137w_sun_palace', 400, 600, None, 4),
}


SCREENS = {None: ('256x224', ''), 'display': ('1920x1080', 'widescreen=display\n'),
           'tall': ('768x1024', 'widescreen=display\nextra_lines_past_edge=sides\n')}
SEEDS = {}                      # leg: (arguments, environment), made once


def leg_seed(leg, tmp):
    """The arguments and the environment that start the port where a leg of the route starts, with the leg's own pad."""
    if leg not in SEEDS:
        sys.path.insert(0, os.path.join(ROOT, 'tools'))
        import playthrough as P
        P.TMP = os.path.join(tmp, leg)
        os.makedirs(P.TMP)
        legs = P.route()
        i = next(k for k, x in enumerate(legs) if x['name'] == leg)
        start = P.start_of(legs, i)
        w = P.wram_of(start)
        lw = os.path.join(P.TMP, 'seed.lakewram')
        with open(lw, 'wb') as f:
            f.write(b'#lakewram\nRAM:131072:' + w)
        env = dict(CT_AUDIO_SEEDSTATE=start, CT_WS_BATTLE_LEAD='1', CT_SEED_VRAM=os.path.join(P.TMP, 'seed.raw.vram'),
                   CT_SRAM_FRESH='1', CT_SRAM=os.path.join(P.TMP, 'port.srm'), **P.load_fade_env(start))
        SEEDS[leg] = (['--scene', str((w[0x100] | w[0x101] << 8) & 0x1FF), '--loadwram', lw,
                       '--walkscript', P.walkscript(P.argpad(legs[i]['pad']), P.last_key(legs, i))], env)
    return SEEDS[leg]


def run(exe, case, tmp, keep=None):
    args, a, b, wide, scale = CASES[case]
    more = {}
    if isinstance(args, str):
        args, more = leg_seed(args, tmp)
    d = tempfile.mkdtemp(dir=tmp)
    ini = os.path.join(d, 't.ini')
    with open(ini, 'w') as f:
        f.write('[video]\nvsync=0\ninterpolation=0\nrender_scale=%d\n%s' % (scale, SCREENS[wide][1]))
    # (CT_OVERLAY_SHOT, past the end, makes a headless run draw as the window does)
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_AUDIO_LOCKSTEP='1', CT_NOPACE='1',
               CT_SETTINGS=ini, CT_OVERLAY_SHOT=os.path.join(d, 'end.bmp') + '@%d:9' % (b + 600),
               CT_OVERLAY_SHOT_SIZE=SCREENS[wide][0], CT_SHOTS=os.path.join(d, 's'),
               CT_SHOTS_AT='%d,%d' % (a, b), CT_SHOTS_EXIT='1', **more)
    subprocess.run([os.path.abspath(exe), '--assets', 'ct_assets.dat'] + args, cwd=ROOT, env=env, timeout=600,
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    t = [os.stat(os.path.join(d, 's_f%d.raw' % f)).st_mtime_ns for f in (a, b)]
    if keep:
        os.makedirs(os.path.dirname(keep), exist_ok=True)
        shutil.copyfile(os.path.join(d, 's_f%d.raw' % b), keep)
    shutil.rmtree(d, ignore_errors=True)
    return (t[1] - t[0]) / 1e6 / (b - a)


def main():
    p = argparse.ArgumentParser()
    p.add_argument('a')
    p.add_argument('b')
    p.add_argument('--runs', type=int, default=7)
    p.add_argument('--case', action='append', choices=sorted(CASES))
    p.add_argument('--limit', type=float, metavar='MS')
    p.add_argument('--pictures', metavar='DIR')
    o = p.parse_args()
    tmp = tempfile.mkdtemp(prefix='frame_time_')
    over, unsure = [], []
    exes = [o.a, o.b] + ([o.a] if o.limit is not None else [])
    try:
        for case in o.case or CASES:
            t = [[] for _ in exes]
            for i in range(o.runs):
                order = list(range(len(exes)))[i % len(exes):] + list(range(len(exes)))[:i % len(exes)]
                for k in order:
                    t[k].append(run(exes[k], case, tmp, o.pictures and not i and k < 2 and
                                    os.path.join(o.pictures, '%s_%s.raw' % (case, 'AB'[k]))))
            m = [statistics.median(x) for x in t]
            tail = ''
            if o.limit is not None:
                noise = abs(m[2] - m[0])
                tail = ', A-A %.3f' % noise
                if noise >= o.limit:
                    unsure.append(case)
                    tail += ' NOT JUDGED'
                elif m[1] - (m[0] + m[2]) / 2 > o.limit:
                    over.append(case)
                    tail += ' OVER THE LIMIT'
            a = statistics.mean(m[::2])
            print('frame-time: %s f%d-f%d: A %.3f ms (%.3f-%.3f), B %.3f ms (%.3f-%.3f), B/A %.3f, B-A %+.3f%s'
                  % (case, CASES[case][1], CASES[case][2], a, min(t[0]), max(t[0]), m[1], min(t[1]), max(t[1]), m[1] / a,
                     m[1] - a, tail), flush=True)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    for what, cases in (('over %s ms' % o.limit, over),
                        ('not judged, the same program differs from itself by the limit', unsure)):
        if cases:
            print('frame-time: %s: %s' % (what, ', '.join(cases)))
    return 1 if over else 3 if unsure else 0


if __name__ == '__main__':
    sys.exit(main())
