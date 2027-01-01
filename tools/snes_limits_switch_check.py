#!/usr/bin/env python3
r"""The F1 overlay's switch "Ignore the SNES's limits" (src/platform/settings.c CtSettingsIgnoreSnesLimits), worked by a controller.

    python tools/snes_limits_switch_check.py

Each case starts from a settings file, opens F1 with the virtual controller (CT_VPADS), goes to the SNES limits tab, presses A on
the row named, closes the window and prints the five options the file is left with: sync, instant_sound_uploads, music_keeps_voices,
no_sprite_limits, fill_bottom_lines. Needs a build with Dear ImGui. No cartridge here: the options are the port's own.
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
KEYS = ('sync', 'instant_sound_uploads', 'music_keeps_voices', 'no_sprite_limits', 'fill_bottom_lines')
UP, DOWN, RIGHT, A, OPTIONS = 0x10, 0x20, 0x80, 0x1, 0x1000
OFF, ON = ('frame_perfect', 0, 0, 0, 0), ('free', 1, 1, 1, 1)
# (the name, the file's five, the rows A is pressed on: 0 the switch, 1-5 the options below it)
CASES = [('all off, the switch', OFF, (0,)), ('all off, the switch twice', OFF, (0, 0)),
         ('all on, the switch', ON, (0,)), ('the sprites alone on, the switch', ('frame_perfect', 0, 0, 1, 0), (0,)),
         ('free sync alone on, the switch', ('free', 0, 0, 0, 0), (0,)),
         ('all on, the free sync', ON, (1,)), ('all off, the music', OFF, (3,)),
         ('all off, the sprites', OFF, (4,)), ('all off, the bottom lines', OFF, (5,)),
         ('all off, no row', OFF, ())]


def text(v):
    sec = {'sync': 'timing', 'instant_sound_uploads': 'timing', 'music_keeps_voices': 'sound', 'no_sprite_limits': 'video', 'fill_bottom_lines': 'video'}
    return ''.join('[%s]\n%s=%s\n' % (sec[k], k, x) for k, x in zip(KEYS, v))


def start(d, i, was, rows):
    # (each press lasts one frame: a longer one repeats when the machine is busy and the frames are slow)
    keys, at = [UP, RIGHT, RIGHT, RIGHT, A, DOWN], 0
    for r in rows:
        keys += [DOWN if r > at else UP] * abs(r - at) + [A]
        at = r
    ini = os.path.join(d, '%d.ini' % i)
    with open(ini, 'w') as f:
        f.write(text(was))
    spec = '+0@0,0:%X@10:3' % OPTIONS + ''.join(',0:%X@%d:1' % (k, 20 + 6 * n) for n, k in enumerate(keys))
    spec += ',0:%X@%d:3' % (OPTIONS, 30 + 6 * len(keys))
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOAUDIO='1', CT_SETTINGS=ini, CT_VPADS=spec,
               CT_SRAM=os.path.join(d, '%d.srm' % i), CT_OVERLAY_SHOT=os.path.join(d, '%d.bmp' % i) + '@30:9')
    return ini, subprocess.Popen([os.path.join(ROOT, 'build', 'Belthasar.exe'), '--assets', 'ct_assets.dat', '--scene', '2',
                                  '--frames', '40', '--selftest', os.path.join(d, '%d.raw' % i)], cwd=ROOT, env=env,
                                 stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def main():
    d, runs = tempfile.mkdtemp(prefix='ct_snessw_'), []
    try:
        for i, (_, was, rows) in enumerate(CASES):
            runs.append(start(d, i, was, rows))
        for (name, was, _), (ini, r) in zip(CASES, runs):
            r.wait(timeout=100)
            with open(ini) as f:
                now = dict(re.findall(r'^(\w+)=(\S*)', f.read(), re.M))
            print('snes-limits: %s: %s -> %s' % (name, ' '.join(map(str, was)), ' '.join(now.get(k, '-') for k in KEYS)))
    finally:
        for _, r in runs:
            if r.poll() is None:
                r.kill()
                r.wait()
        shutil.rmtree(d, ignore_errors=True)
    return 0


if __name__ == '__main__':
    sys.exit(main())
