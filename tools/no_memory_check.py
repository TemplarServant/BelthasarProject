#!/usr/bin/env python3
"""A game out of memory tells the player and leaves with an error: it does not crash, nor close without a word.

    python tools/no_memory_check.py [--frames N] [--points N] [--jobs N]

Belthasar plays the demo's first rooms and its fight. src/assets/ct_need.h's blocks -- what a room, a fight or a decompression
cannot do without -- are counted (CT_ALLOCFAIL=0), then refused one at a time (CT_ALLOCFAIL=n), at points spread over the
whole run and at the first blocks of every room. Each refused run must end with exit code 5, the reason on its output and
in ct_crash.txt. Then a location that is not in the data (CT_LOADFAIL), and the map's buffer, which must be asked for once.
Last, a run that saves over a file already there: each of its blocks refused, the file must be the old one or the new one whole.
And what the game can do without (CtSpare), refused over the whole demo: it goes on.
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


# From Crono's room to the overworld, its menu, and a save on the first slot (regress: field-save-overworld-position).
SAVE_WALK = 'd:20,n:90,l:180,n:20,m:1,n:48,l:1,n:8,a:1,n:20,a:1,n:40,a:1,n:60'
OLD_FILE = bytes(range(256)) * 32                 # the player's file before: any 8 KB the game never writes


def save(**env):
    """(exit code, output, the save file afterwards) of a run that saves over a file already there."""
    with tempfile.TemporaryDirectory(prefix='nomem') as d:
        srm = os.path.join(d, 'player.srm')
        with open(srm, 'wb') as f:
            f.write(OLD_FILE)
        e = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', TB_AUTOADV='1', CT_SRAM=srm,
                 CT_SRAM_FRESH='1', **env)
        r = subprocess.run([EXE, '--assets', os.path.join(ROOT, 'ct_assets.dat'), '--scene', '1', '--at', '176', '216',
                            '--selftest', '--frames', '638', '--walkscript', SAVE_WALK], cwd=d, env=e, capture_output=True,
                           text=True, errors='replace', timeout=300)
        with open(srm, 'rb') as f:
            return r.returncode, r.stdout + r.stderr, f.read()


def save_check(ex):
    """Every block of a run that saves refused in turn: the file is the one before or the new one whole, nothing between."""
    rc, out, new = save(CT_ALLOCFAIL='0')
    total = max([int(n) for n in re.findall(r'^ctneed: (\d+)', out, re.M)] or [0])
    wrote = rc == 0 and len(new) == len(OLD_FILE) and new != OLD_FILE
    got = list(ex.map(lambda n: save(CT_ALLOCFAIL=str(n)), range(1, total + 1)))
    torn = sum(g[2] not in (OLD_FILE, new) for g in got)
    silent = sum(g[0] != STOP_EXIT or REASON not in g[1] for g in got)
    before = sum(g[2] == OLD_FILE for g in got)
    said = ('no-memory: a save over a file: %s; %d blocks refused one at a time, %d before it was written'
          % ('written' if wrote else 'NOT WRITTEN', total, before))
    said += '\nno-memory: the save file after a refusal: %d torn, %d without telling' % (torn, silent)
    return bool(wrote and total and not torn and not silent), said


# What the game goes on without (CtSpare), refused for the whole demo in a wide picture: the layers apart (a mod), the
# tilemap's own cells, the chips a tile copy holds, the look-ahead of the per-line tables, the cells the last bake drew.
SPARE = ('layers', 'ring', 'held', 'ahead', 'seen')
CELLS = ('cells',)   # what the layers apart are drawn from: refused by itself, for without it the layers are never asked for


def spare_check(spare=SPARE, frames=11000):
    with tempfile.TemporaryDirectory(prefix='nomem') as d:
        ini = os.path.join(d, 's.ini')
        with open(ini, 'w') as f:
            f.write('[video]\nwindow_scale=1\nscale=integer\nwidescreen=16:9\ninterpolation=1\n')
        e = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', CT_SETTINGS=ini,
                 CT_SPAREFAIL=','.join(spare), CT_SRAM=os.path.join(d, 's.srm'),
                 CT_OVERLAY_SHOT='%s@%d:9' % (os.path.join(d, 's.bmp'), frames))
        r = subprocess.run([EXE, '--assets', os.path.join(ROOT, 'ct_assets.dat'), '--scene', '433', '--frames', str(frames)],
                           cwd=d, env=e, capture_output=True, text=True, errors='replace', timeout=600)
        there = os.path.exists(os.path.join(d, 's.bmp'))
    said = set(re.findall(r'^ctspare: (\w+) refused', r.stdout, re.M))
    on = r.returncode == 0 and there
    line = 'no-memory: without %s: the game %s' % (', '.join(sorted(said)), 'goes on' if on else 'STOPS (exit %d)' % r.returncode)
    return on and said == set(spare), line


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--frames', type=int, default=4000)
    ap.add_argument('--points', type=int, default=40)
    ap.add_argument('--jobs', type=int, default=8)
    a = ap.parse_args()
    # `runs` plays the games, never more than --jobs at once; `parts` only waits for them, so the parts go side by side
    with ThreadPoolExecutor(a.jobs) as runs, ThreadPoolExecutor(1) as parts:
        return check(a, runs, parts)


def check(a, runs, parts):
    others = [runs.submit(spare_check), runs.submit(spare_check, CELLS, 3000)]
    saved = parts.submit(save_check, runs)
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
    room = next(loc for loc, _ in rooms[1:])
    absent = runs.submit(play, a.frames, CT_LOADFAIL=room)
    got = list(runs.map(lambda n: (n, play(a.frames, CT_ALLOCFAIL=str(n))), points))
    bad = [(n, r[0]) for n, r in got if r[0] != STOP_EXIT or REASON not in r[1] or REASON not in r[2]]
    for n, r in bad[:12]:
        print('  block %d of %d refused: exit %s' % (n, total, r))
    print('no-memory: %s: %d of the refused runs left without telling (exit %d, the reason in the output and the report)'
          % ('PASS' if not bad else 'FAIL', len(bad), STOP_EXIT))
    rc2, out2, crash2 = absent.result()
    said = 'the location %s could not be loaded' % room
    good = rc2 == STOP_EXIT and said in out2 and said in crash2
    print('no-memory: a location that is not in the data: %s (exit %d)' % ('told' if good else 'NOT TOLD', rc2))
    print('no-memory: %d blocks refused one at a time, of %d' % (len(points), total))
    safe = True
    for part in [saved] + others:
        ok, line = part.result()
        print(line)
        safe = safe and ok
    return 0 if safe and not bad and good and rc == 0 and not crash and buffers == 1 else 1


if __name__ == '__main__':
    sys.exit(main())
