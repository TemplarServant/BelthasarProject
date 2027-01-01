#!/usr/bin/env python3
"""Two controllers on the port, connected and disconnected: SDL's virtual ones (CT_VPADS), through the code a player's go
through (src/app/field_pad.c). No cartridge here: the console has two sockets, and which controller is which is the host's.

    python tools/pad_two.py [<battery.srm>]
    python tools/pad_two.py --options

Prints, for each case, what the game makes of them each time it changes -- the controller it takes for 1 and its word, the one
it takes for 2 and its word (`-` = none), `t` while the touch buttons would show -- and then whether controller 2 changes a
picture outside the menu: the title, and a loaded game's field, with it pressing everything and without it.

`--options`: the F1 window (a build with Dear ImGui) opened by each controller, worked by each, and closed; then controller 1 gone
with the window open.
"""
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CASES = [
    ('one alone', '+0@0,0:C@10:5,0:1000@20:3,-0@40'),
    ('two: 2 presses, its options button and its stick', '+0@0,+1@5,1:C@10:5,1:1000@20:3,1:2000@25:3'),
    ('1 goes with Right held, comes back', '+0@0,+1@0,0:80@10:30,-0@20,1:100@30:5,+0@45,0:8@55:5,1:8@65:5'),
    ('1 goes while 2 holds A', '+0@0,+1@0,1:100@10:30,-0@20'),
    ('2 goes with Right held, comes back', '+0@0,+1@0,1:80@10:30,-1@20,0:100@30:5,+1@45,1:8@55:5,0:8@65:5'),
    ('three: 2 goes, then 1', '+0@0,+1@0,+2@0,2:100@5:3,-1@10,2:8@20:3,-0@30,2:8@40:3')]
MASH = '+0@0,+1@0,' + ','.join('1:%X@%d:4' % (1 << (i % 14), 60 + 8 * i) for i in range(50))


def run(spec, frames, script=None, srm=None, out='build/_pad_two.raw'):
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_VPADS=spec)
    if srm:
        env['CT_SRAM'] = srm
    r = subprocess.run([os.path.abspath('build/Belthasar.exe'), '--assets', 'ct_assets.dat', '--boot', '--selftest', out,
                        '--frames', str(frames)] + (['--walkscript', script] if script else []),
                       env=env, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, timeout=120)
    return r.stdout.decode('latin-1'), open(out, 'rb').read()


def options():
    # Down and SDL's A (the console's B) along the first tab's rows, on controller %d
    keys = ''.join(',%%d:%X@%d:3' % (k, 20 + 6 * i) for i, k in enumerate((32, 32, 1, 32, 1, 32, 1, 128, 1, 32, 1)))
    work = lambda n: keys.replace('%d', str(n))
    was = {}
    for name, spec in (('nobody works it', ''), ('1 works it', work(0)), ('2 works it', work(1)),
                       ('2 presses the options button', ',1:1000@5:3,1:1000@30:3'),
                       ('1 goes, 2 closes it', ',-0@40,1:1000@60:3')):
        ini = os.path.abspath('build/_pad_two.ini')
        open(ini, 'w').write('[controls]\nerase_save_one_controller=0\n')
        shut = '' if '-0@' in spec else ',0:1000@110:3'
        env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOAUDIO='1', CT_SETTINGS=ini,
                   CT_OVERLAY_SHOT=os.path.abspath('build/_pad_two.bmp') + '@30:9', CT_VPADS='+0@0,+1@0,0:1000@10:3' + spec + shut)
        out = subprocess.run([os.path.abspath('build/Belthasar.exe'), '--assets', 'ct_assets.dat', '--scene', '2', '--frames', '40',
                              '--selftest', 'build/_pad_two.raw'], env=env, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
                             timeout=60).stdout.decode('latin-1')
        at = [int(f) for f, o in re.findall(r'\[pads\] f(\d+) .*options=(\d)', out) if o == '1']
        shut = [int(f) for f, o in re.findall(r'\[pads\] f(\d+) .*options=(\d)', out) if o == '0' and at and int(f) > at[0]]
        was[name] = open(ini).read()
        print('pads: the F1 window, %s: open %s to %s, %s' % (name, at[0] if at else 'never', shut[0] if shut else 'the end',
              'the options as they were' if was[name] == was['nobody works it'] else 'an option changed'))


def main():
    os.chdir(ROOT)
    if '--options' in sys.argv:
        return options()
    for name, spec in CASES:
        seen = []
        for one, a, two, b, used in re.findall(r'\[pads\] f\d+ one=(-?\d) (\w+) two=(-?\d) (\w+) used=(\d)', run(spec, 75)[0]):
            now = '%s:%s/%s:%s%s' % (one, a, two, b, '' if used == '1' else 't')
            now = now.replace('-1:000', '-')
            if not seen or seen[-1] != now:
                seen.append(now)
        print('pads: %s: %s' % (name, ' '.join(seen[1:])))
    drives = [('the title', 460, 'n:460', None)]
    if len(sys.argv) > 1:
        srm = 'build/_pad_two.srm'
        open(srm, 'wb').write(open(sys.argv[1], 'rb').read())
        drives.append(('a loaded game', 800, 'n:198,s:1,n:126,a:1,n:474', srm))
    for name, frames, script, srm in drives:
        spec = MASH if not srm else re.sub(r'@(\d+):', lambda m: '@%d:' % (int(m[1]) + 330), MASH)
        none, two = run('+0@0', frames, script, srm)[1], run(spec, frames, script, srm)[1]
        one = run(spec.replace('1:', '0:'), frames, script, srm)[1]
        print('pads: %s, 2 presses everything: %s (1 presses the same: %s)' % (
            name, 'the same picture' if two == none else 'ANOTHER PICTURE', 'the same picture' if one == none else 'another picture'))


if __name__ == '__main__':
    main()
