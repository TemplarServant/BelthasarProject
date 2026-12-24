#!/usr/bin/env python3
"""A game out of memory tells the player and leaves with an error: it does not crash, nor close without a word.

    python tools/no_memory_check.py [--frames N] [--points N] [--jobs N]

Belthasar plays the demo's first rooms and its fight. src/ct_need.h's blocks -- what a room, a fight or a decompression
cannot do without -- are counted (CT_ALLOCFAIL=0), then refused one at a time (CT_ALLOCFAIL=n), at points spread over the
whole run and at the first blocks of every room. Each refused run must end with exit code 5, the reason on its output and
in ct_crash.txt. Then a location that is not in the data (CT_LOADFAIL), and the map's buffer, which must be asked for once.
"""
import argparse
import os
import re
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXE = os.path.join(ROOT, 'build', 'Belthasar.exe' if os.name == 'nt' else 'Belthasar')
REASON = 'the system has no memory left'
STOP_EXIT = 5


def play(frames, **env):
    """(exit code, output, ct_crash.txt or '') of one run, in a folder of its own."""
    with tempfile.TemporaryDirectory(prefix='nomem') as d:
        e = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', **env)
        r = subprocess.run([EXE, '--assets', os.path.join(ROOT, 'ct_assets.dat'), '--scene', '433', '--selftest', '--frames',
                            str(frames)], cwd=d, env=e, capture_output=True, text=True, errors='replace', timeout=600)
        p = os.path.join(d, 'ct_crash.txt')
        return r.returncode, r.stdout + r.stderr, open(p, encoding='utf8', errors='replace').read() if os.path.exists(p) else ''


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--frames', type=int, default=4000)
    ap.add_argument('--points', type=int, default=40)
    ap.add_argument('--jobs', type=int, default=4)
    a = ap.parse_args()
    rc, out, crash = play(a.frames, CT_ALLOCFAIL='0', CT_MAPDBG='1', CT_FIELD_MEMMON='0100:2')
    total, rooms, last = 0, [], None
    for m in re.finditer(r'^ctneed: (\d+)|^fmemmon f\d+ loc=(\w+)', out, re.M):
        if m[1]:
            total = int(m[1])
        elif m[2] != last:
            last = m[2]
            rooms.append((last, total))
    buffers = len(re.findall(r'^mapcanvas:', out, re.M))
    print('no-memory: untouched run exit %d, %d rooms, map buffer asked for %d time(s)' % (rc, len(rooms), buffers))
    if total < 2:
        print('no-memory: no block was counted (%d)' % total)
        return 1
    spread = {1 + i * (total - 1) // (a.points - 1) for i in range(a.points)}
    spread |= {n + k for _, n in rooms[:-1] for k in (1, 2, 3) if n + k <= total}
    points = sorted(spread)
    with ThreadPoolExecutor(a.jobs) as ex:
        got = list(ex.map(lambda n: (n, play(a.frames, CT_ALLOCFAIL=str(n))), points))
    bad = [(n, r[0]) for n, r in got if r[0] != STOP_EXIT or REASON not in r[1] or REASON not in r[2]]
    for n, r in bad[:12]:
        print('  block %d of %d refused: exit %s' % (n, total, r))
    print('no-memory: %s: %d of the refused runs left without telling (exit %d, the reason in the output and the report)'
          % ('PASS' if not bad else 'FAIL', len(bad), STOP_EXIT))
    room = next(loc for loc, _ in rooms[1:])
    rc2, out2, crash2 = play(a.frames, CT_LOADFAIL=room)
    said = 'the location %s could not be loaded' % room
    good = rc2 == STOP_EXIT and said in out2 and said in crash2
    print('no-memory: a location that is not in the data: %s (exit %d)' % ('told' if good else 'NOT TOLD', rc2))
    print('no-memory: %d blocks refused one at a time, of %d' % (len(points), total))
    return 0 if not bad and good and rc == 0 and not crash and buffers == 1 else 1


if __name__ == '__main__':
    sys.exit(main())
