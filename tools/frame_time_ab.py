#!/usr/bin/env python3
r"""What a frame of a fight costs, one executable against another.

    python tools/frame_time_ab.py <A.exe> <B.exe> [--runs 7] [--case NAME ...]

Every case is played headless with no pacing, A and B in turns so that both meet the same machine; a run drops its picture
at the window's two ends (CT_SHOTS_AT), and the time between the two files, over the frames between, is what a frame cost.
Printed: each side's median and range in ms, and B over A. Two runs of one executable give the machine's own spread:
`frame_time_ab.py A.exe A.exe` first, with nothing else running.

    frame-time: <case> f<a>-f<b>: A <median> ms (<min>-<max>), B <median> ms (<min>-<max>), B/A <ratio>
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
# name: arguments, the frames, widescreen, the internal resolution
CASES = {
    'diablos-wide': (DIABLOS, 450, 580, 'display', 4),          # (room 130: a wide room, its fight's arena drawn past the view)
    'diablos-4x3': (DIABLOS, 450, 580, None, 4),
    'zombor-wide': (ZOMBOR, 130, 230, 'display', 4),
    'zombor-magic-wide': (ZOMBOR, 385, 425, 'display', 4),
    'zombor-magic-4x3': (ZOMBOR, 385, 425, None, 4),
}


def run(exe, case, tmp):
    args, a, b, wide, scale = CASES[case]
    d = tempfile.mkdtemp(dir=tmp)
    ini = os.path.join(d, 't.ini')
    with open(ini, 'w') as f:
        f.write('[video]\nvsync=0\ninterpolation=0\nrender_scale=%d\n%s' % (scale, 'widescreen=%s\n' % wide if wide else ''))
    # (CT_OVERLAY_SHOT, past the end, makes a headless run draw as the window does)
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_AUDIO_LOCKSTEP='1', CT_NOPACE='1',
               CT_SETTINGS=ini, CT_OVERLAY_SHOT=os.path.join(d, 'end.bmp') + '@%d:9' % (b + 600),
               CT_OVERLAY_SHOT_SIZE='1920x1080' if wide else '256x224', CT_SHOTS=os.path.join(d, 's'),
               CT_SHOTS_AT='%d,%d' % (a, b), CT_SHOTS_EXIT='1')
    subprocess.run([os.path.abspath(exe), '--assets', 'ct_assets.dat'] + args, cwd=ROOT, env=env, timeout=600,
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    t = [os.stat(os.path.join(d, 's_f%d.raw' % f)).st_mtime_ns for f in (a, b)]
    shutil.rmtree(d, ignore_errors=True)
    return (t[1] - t[0]) / 1e6 / (b - a)


def main():
    p = argparse.ArgumentParser()
    p.add_argument('a')
    p.add_argument('b')
    p.add_argument('--runs', type=int, default=7)
    p.add_argument('--case', action='append', choices=sorted(CASES))
    o = p.parse_args()
    tmp = tempfile.mkdtemp(prefix='frame_time_')
    try:
        for case in o.case or CASES:
            t = {0: [], 1: []}
            for i in range(o.runs):
                for k in ((0, 1) if i % 2 == 0 else (1, 0)):
                    t[k].append(run((o.a, o.b)[k], case, tmp))
            m = [statistics.median(t[k]) for k in (0, 1)]
            print('frame-time: %s f%d-f%d: A %.3f ms (%.3f-%.3f), B %.3f ms (%.3f-%.3f), B/A %.3f'
                  % (case, CASES[case][1], CASES[case][2], m[0], min(t[0]), max(t[0]), m[1], min(t[1]), max(t[1]), m[1] / m[0]),
                  flush=True)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    return 0


if __name__ == '__main__':
    sys.exit(main())
