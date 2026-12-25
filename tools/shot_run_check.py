#!/usr/bin/env python3
"""A test's run (CT_OVERLAY_SHOT) and the machine it runs on -- a check.

    python tools/shot_run_check.py

- With no screen (the dummy video driver) it leaves the machine's controllers alone; with a window, hidden here, the game opens
  them as it does for a player. The second needs a window system.
- tools/port_ab.py says how a side ended that ended too soon: side A is brought down on frame 20 (CT_CRASH_SELFTEST).

These runs are interactive, so they are given a battery of their own (CT_SRAM): the player's is not opened.
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXE = os.path.join(ROOT, 'build', 'Belthasar.exe')


def controllers(driver, d):
    ini = os.path.join(d, 'shot.ini')
    with open(ini, 'w') as f:
        f.write('[video]\nvsync=0\n')
    env = dict(os.environ, CT_SRAM=os.path.join(d, 'none.srm'), SDL_AUDIODRIVER='dummy', CT_NOAUDIO='1', CT_SETTINGS=ini, CT_OVERLAY_SHOT=os.path.join(d, 'shot.bmp') + '@5:9')
    env.pop('SDL_VIDEODRIVER', None)
    if driver:
        env['SDL_VIDEODRIVER'] = driver
    r = subprocess.run([EXE, '--assets', 'ct_assets.dat', '--scene', '1'], cwd=ROOT, env=env, capture_output=True, text=True,
                       errors='replace', timeout=120)
    m = re.search(r"^overlay-shot: the machine's controllers: (.*)$", r.stdout, re.M)
    end = '' if r.returncode == 0 and 'overlay-shot: f5 ' in r.stdout else ' (exit 0x%08X, %s)' % (
        r.returncode & 0xFFFFFFFF, (r.stdout + r.stderr).strip().split('\n')[-1][:120])
    return (m.group(1) if m else 'not said') + end


def main():
    d = tempfile.mkdtemp(prefix='shot_run_')
    print("shot-run: no screen: the machine's controllers %s" % controllers('dummy', d))
    print("shot-run: a hidden window: the machine's controllers %s" % controllers(None, d))
    r = subprocess.run([sys.executable, os.path.join(ROOT, 'tools', 'port_ab.py'), EXE, '--uploaded', '--scale', '2', '--every', '5',
                        '--scene', '1', '--frames', '40', '--env-a', 'CT_CRASH_SELFTEST=20', '--env-a', 'CT_CRASH_REPORT=0'],
                       cwd=ROOT, env=dict(os.environ, CT_SRAM=os.path.join(d, 'none.srm')), capture_output=True, text=True, errors='replace')
    said = re.findall(r'^port-ab: (side .*)$', r.stdout, re.M)
    how = [re.sub(r'\(exit 0x(?!0{8})[0-9A-F]{8}\)', '(a fault\'s exit code)', s) for s in said]
    print('shot-run: port_ab, side A brought down: rc %d, %s' % (r.returncode, ' / '.join(how) or 'nothing said'))
    shutil.rmtree(d, ignore_errors=True)


if __name__ == '__main__':
    main()
