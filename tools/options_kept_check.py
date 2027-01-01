#!/usr/bin/env python3
r"""An option changed in the F1 window is in the file while the window is still open (src/platform/settings.c CtSettingsKeep).

    python tools/options_kept_check.py

A phone ends an app swiped away with no close. Each case opens F1 with the virtual controller (CT_VPADS), turns "No sprite limits"
on or not, and ends the process with the window open, as the system does. Prints what the file is left with. No cartridge here: the
options are the port's own.
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
UP, DOWN, RIGHT, A, OPTIONS = 0x10, 0x20, 0x80, 0x1, 0x1000
TO_ROW = [UP, RIGHT, RIGHT, RIGHT, A] + [DOWN] * 5           # (the SNES limits tab, its row of the sprites)
INI = '[video]\nvsync=0\nno_sprite_limits=0\n[sound]\nvolume=40\n'
LAST = 20 + 6 * len(TO_ROW)                                  # the frame of the press on the row
# (the name, A pressed on the row, what the system does: a frame of the F1 window is 16 ms or more)
CASES = [('changed, then a second with the window open', True, 'end@%d' % (LAST + 65)),
         ('changed, and to the background two frames later', True, 'bg@%d,end@%d' % (LAST + 2, LAST + 3)),
         ('nothing changed', False, 'bg@%d,end@%d' % (LAST + 40, LAST + 65))]


def start(d, i, press, then):
    ini = os.path.join(d, '%d.ini' % i)
    with open(ini, 'w', newline='\n') as f:
        f.write(INI)
    keys = TO_ROW + ([A] if press else [])
    spec = '+0@0,0:%X@10:3' % OPTIONS + ''.join(',0:%X@%d:1' % (k, 20 + 6 * n) for n, k in enumerate(keys)) + ',' + then
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOAUDIO='1', CT_SETTINGS=ini, CT_VPADS=spec,
               CT_SRAM=os.path.join(d, '%d.srm' % i), CT_OVERLAY_SHOT=os.path.join(d, '%d.bmp' % i) + '@30:9')
    return ini, subprocess.Popen([os.path.join(ROOT, 'build', 'Belthasar.exe'), '--assets', 'ct_assets.dat', '--scene', '2',
                                  '--frames', '40', '--selftest', os.path.join(d, '%d.raw' % i)], cwd=ROOT, env=env,
                                 stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True, errors='replace')


def main():
    d, runs = tempfile.mkdtemp(prefix='ct_optkept_'), []
    try:
        for i, (_, press, then) in enumerate(CASES):
            runs.append(start(d, i, press, then))
        for (name, _, _), (ini, r) in zip(CASES, runs):
            out = r.communicate(timeout=30)[0]
            opened = 'options=1' in out and 'options=0' not in out[out.rindex('options=1'):]
            with open(ini, newline='') as f:
                now = f.read()
            v = dict(re.findall(r'^(\w+)=(\S*)', now, re.M))
            print('options-kept: %s: window %s, no_sprite_limits=%s volume=%s, the file %s%s' % (
                name, 'open' if opened else 'CLOSED', v.get('no_sprite_limits', '-'), v.get('volume', '-'),
                'as it was' if now == INI else 'whole' if 'instant_sound_uploads' in v else 'CUT',
                ', a .new LEFT' if os.path.exists(ini + '.new') else ''))
    finally:
        for _, r in runs:
            if r.poll() is None:
                r.kill()
                r.wait()
        shutil.rmtree(d, ignore_errors=True)
    return 0


if __name__ == '__main__':
    sys.exit(main())
