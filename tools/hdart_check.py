#!/usr/bin/env python3
"""Replaced figures on the enlarged picture against the same art drawn by the vanilla pass -- a check.

    python tools/hdart_check.py <scene>:<frames>:<same|inverted|clear>[:<lo>-<hi>] ...

Each case runs build/Belthasar.exe twice through tools/port_ab.py --uploaded at 2x: once with the test art drawn on the
enlarged picture (CT_HDART), once with it drawn at 256x224 by the sprite pass and then enlarged (CT_HDART_REF; for `same`,
the sheets' own pixels, the plain game). `lo`-`hi`: only those sheets are replaced (CT_HDART_ONLY), so that they meet
figures with the ROM's art. One line a case: the pictures, how many differ, and what the drawer met inside the figures' boxes
(docs/DEBUG_SURFACE.md, CT_HDART) -- a case that meets nothing proves nothing.
"""
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
exe, bad = os.path.join(ROOT, 'build', 'Belthasar.exe'), 0
for case in sys.argv[1:]:
    scene, frames, art, only = (case.split(':') + [None])[:4]
    cmd = [sys.executable, os.path.join(ROOT, 'tools', 'port_ab.py'), exe, '--uploaded', '--scale', '2', '--every', '5',
           '--scene', scene, '--frames', frames, '--env-a', 'CT_HDART=' + art]
    if art != 'same':
        cmd += ['--env-b', 'CT_HDART_REF=' + art]
    if only:
        cmd += ['--env-a', 'CT_HDART_ONLY=' + only, '--env-b', 'CT_HDART_ONLY=' + only]
    r = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True, errors='replace')
    m = re.search(r'^port-ab: (\d+) uploaded pictures .* (\d+) differ', r.stdout, re.M)
    px = re.search(r'^A hdart: pixels (.*)$', r.stdout, re.M)
    met = [n for n, c in re.findall(r"([A-Za-z' ]+?) (\d+)(?:, |$)", px.group(1)) if int(c)] if px else []
    ok = r.returncode == 0 and bool(m) and bool(met)
    bad += not ok
    print('hdart-check: %s %s: %s pictures, %s differ; met: %s' % (case, 'ok' if ok else 'FAILS', *(m.groups() if m else ('no', '?')),
                                                                 ', '.join(met) or 'nothing'))
    if not ok:
        print('\n'.join(l for l in (r.stdout + r.stderr).splitlines() if l.startswith('port-ab:'))[:2000])
sys.exit(1 if bad else 0)
