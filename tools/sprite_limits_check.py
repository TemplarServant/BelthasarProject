#!/usr/bin/env python3
r"""The mod "No sprite limits" (settings `no_sprite_limits`, the F1 overlay's SNES limits tab; src/render/obj_limits.h), on Zombor.

    python tools/sprite_limits_check.py

The attract's fight on Zenan Bridge: at f9632 the PPU's rows 88 and 89 ask for 40 slivers and the SNES draws 34, so a piece of
Zombor's right thigh is missing for that one picture (disasm/notes/battle_enemy_cells.md, "Zombor's thigh"). Zombor stands
still there, so the pictures on both sides of it, f9631 and f9633, hold the pixels that go missing. Three runs from power-on:

    sprite-limits: off: f9632 against f9631 / f9633 on the cut rows: 50 / 50 px differ
    sprite-limits: on: 50 px changed at f9632, rows 88-89, columns 120-155; 0 / 0 of them differ from f9631 / f9633
    sprite-limits: on: f9631 and f9633 against off: 0 px differ
    sprite-limits: the settings file: f9631-f9633 against on: 0 px differ

The option is set by CT_NO_SPRITE_LIMITS=1 in the second run and by the settings file in the third (which needs the overlay's
probe, third_party/imgui, for an interactive run without a window).
"""
import os
import shutil
import subprocess
import sys
import tempfile

import numpy as np

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
F = (9631, 9632, 9633)


def start(d, tag, **env):
    e = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1',
             CT_SRAM=os.path.join(d, tag + '.srm'), **env)
    return subprocess.Popen([os.path.join(ROOT, 'build', 'Belthasar.exe'), '--assets', 'ct_assets.dat', '--boot'], cwd=ROOT,
                            env=e, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def pictures(d, tag):
    out = {}
    for f in F:
        p = os.path.join(d, '%s_f%d.raw' % (tag, f))
        if not os.path.exists(p):
            sys.exit('sprite-limits: %s wrote no picture at f%d' % (tag, f))
        b = np.fromfile(p, np.uint8)
        w, h = b[:8].view('<i4')
        out[f] = b[8:].reshape(h, w, 3)
    return out


def main():
    d, runs = tempfile.mkdtemp(prefix='ct_sprlim_'), []
    try:
        ini = os.path.join(d, 'on.ini')
        with open(ini, 'w') as fh:
            fh.write('[video]\nno_sprite_limits=1\nvsync=0\ninterpolation=0\n')
        shots = {'CT_SHOTS_AT': ','.join(map(str, F)), 'CT_SHOTS_EXIT': '1'}
        runs.append(start(d, 'off', CT_SHOTS=os.path.join(d, 'off'), **shots))
        runs.append(start(d, 'on', CT_SHOTS=os.path.join(d, 'on'), CT_NO_SPRITE_LIMITS='1', **shots))
        runs.append(start(d, 'file', CT_SETTINGS=ini, CT_WIDESHOTS=os.path.join(d, 'file'), CT_WIDESHOTS_EVERY='1',
                          CT_WIDESHOTS_FROM=str(F[0]), CT_OVERLAY_SHOT='%s@%d:3' % (os.path.join(d, 'file.bmp'), F[-1] + 1)))
        for r in runs:
            r.wait(timeout=280)
        off, on, file = pictures(d, 'off'), pictures(d, 'on'), pictures(d, 'file')
    finally:
        for r in runs:
            if r.poll() is None:
                r.kill()
                r.wait()
        shutil.rmtree(d, ignore_errors=True)
    a, b, c = F
    ne = lambda x, y: (x != y).any(axis=2)
    cut = ne(off[b], on[b])
    ys, xs = np.nonzero(cut)
    print('sprite-limits: off: f%d against f%d / f%d on the cut rows: %d / %d px differ'
          % (b, a, c, ne(off[b], off[a])[cut].sum(), ne(off[b], off[c])[cut].sum()))
    print('sprite-limits: on: %d px changed at f%d, rows %s, columns %s; %d / %d of them differ from f%d / f%d'
          % (cut.sum(), b, '%d-%d' % (ys.min(), ys.max()) if len(ys) else '-', '%d-%d' % (xs.min(), xs.max()) if len(xs) else '-',
             ne(on[b], on[a])[cut].sum(), ne(on[b], on[c])[cut].sum(), a, c))
    print('sprite-limits: on: f%d and f%d against off: %d px differ' % (a, c, ne(on[a], off[a]).sum() + ne(on[c], off[c]).sum()))
    print('sprite-limits: the settings file: f%d-f%d against on: %d px differ' % (a, c, sum(ne(file[f], on[f]).sum() for f in F)))
    return 0


if __name__ == '__main__':
    sys.exit(main())
