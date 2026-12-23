#!/usr/bin/env python3
"""Replaced figures on the enlarged picture against the same art drawn by the vanilla pass -- a check.

    python tools/hdart_check.py [--ini=<sec.key=val>] <scene>[^<X>,<Y>]:<frames>[/<every>]:<same|inverted|clear>[:<lo>-<hi>][~<t>][@<W>x<H>|@16:9|@21:9][+<WRAM image>] ...

Each case runs build/Belthasar.exe twice through tools/port_ab.py --uploaded at 2x: once with the test art drawn on the
enlarged picture (CT_HDART), once with it drawn at 256x224 by the sprite pass and then enlarged (CT_HDART_REF; for `same`,
the sheets' own pixels, the plain game). Every fifth frame is compared, or every `every`th. `lo`-`hi`: only those sheets are
replaced (CT_HDART_ONLY), so that they meet figures with the ROM's art. `~t`: instead of each frame the picture between it
and the last at that moment, of 256 (CT_UPSHOTS_T). `16:9`, `21:9`: that widescreen, whose sides draw figures of their own;
`W`x`H`: the display's picture (widescreen=display) on a screen of that size. A WRAM image seeds both runs (--loadwram);
`^X,Y` puts the lead there.
--ini sets an option for every case.

One line a case: the pictures and how many differ; the figures replaced, and those that kept the ROM's art and why (both runs
decide alike, so the counts are the only thing that shows a figure wrongly left out); and what the drawer met inside the
figures' boxes (docs/DEBUG_SURFACE.md, CT_HDART) -- a case that meets nothing proves nothing.
"""
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CASE = re.compile(r'(\d+)(?:\^(\d+,\d+))?:(\d+)(?:/(\d+))?:(same|inverted|clear)(?::(\d+-\d+))?(?:~(\d+))?(?:@(\d+x\d+|16:9|21:9))?(?:\+(.+))?$')


def run(case):
    m = CASE.match(case)
    if not m:
        sys.exit('hdart-check: not a case: ' + case)
    scene, place, frames, every, art, only, at, screen, wram = m.groups()
    cmd = [sys.executable, os.path.join(ROOT, 'tools', 'port_ab.py'), os.path.join(ROOT, 'build', 'Belthasar.exe'),
           '--uploaded', '--scale', '2', '--every', every or '5', '--scene', scene, '--frames', frames, '--env-a', 'CT_HDART=' + art]
    if art != 'same':
        cmd += ['--env-b', 'CT_HDART_REF=' + art]
    if only:
        cmd += ['--env-a', 'CT_HDART_ONLY=' + only, '--env-b', 'CT_HDART_ONLY=' + only]
    if at:
        cmd += ['--env-a', 'CT_UPSHOTS_T=' + at, '--env-b', 'CT_UPSHOTS_T=' + at]
    for v in INI:
        cmd += ['--ini', v]
    if screen and ':' in screen:
        cmd += ['--ini', 'video.widescreen=' + screen]
    elif screen:
        cmd += ['--ini', 'video.widescreen=display', '--env-a', 'CT_OVERLAY_SHOT_SIZE=' + screen,
                '--env-b', 'CT_OVERLAY_SHOT_SIZE=' + screen]
    if wram:
        cmd += ['--loadwram', wram]
    if place:
        cmd += ['--at', place]
    r = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True, errors='replace')
    n = re.search(r'^port-ab: (\d+) uploaded pictures .* (\d+) differ', r.stdout, re.M)
    lines = re.search(r'^A hdart: figures in the extra lines (\d+)', r.stdout, re.M)
    figs = re.search(r"^A hdart: .* figures (\d+), the sides' (\d+) \| kept the ROM's art: (.*)$", r.stdout, re.M)
    px = re.search(r'^A hdart: pixels (.*)$', r.stdout, re.M)

    def counted(s):
        return [(k, c) for k, c in re.findall(r"([A-Za-z' ]+?) (\d+)(?:, |$)", s) if int(c)]
    met = [k for k, _ in counted(px.group(1))] if px else []
    ok = r.returncode == 0 and bool(n) and bool(met) and (not at or art == 'clear' or 'between frames' in met)
    print('hdart-check: %s %s: %s pictures, %s differ; %s figures (%s in the sides%s); kept: %s; met: %s' % (
        case, 'ok' if ok else 'FAILS', *(n.groups() if n else ('no', '?')), *(figs.group(1, 2) if figs else ('no', '?')),
        ', %s in the extra lines' % (lines.group(1) if lines else 'none') if screen and 'x' in screen else '',
        (figs and ', '.join('%s %s' % kc for kc in counted(figs.group(3)))) or 'none', ', '.join(met) or 'nothing'))
    if not ok:
        print('\n'.join((r.stdout + r.stderr).splitlines()[-12:])[:2000])
    return ok


INI = [a[6:] for a in sys.argv[1:] if a.startswith('--ini=')]
CASES = [a for a in sys.argv[1:] if not a.startswith('--ini=')]
sys.exit(0 if all([run(c) for c in CASES]) and CASES else 1)
