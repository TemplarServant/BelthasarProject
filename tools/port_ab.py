#!/usr/bin/env python3
r"""Port against port: do two builds of Belthasar draw the same pictures?

    python tools/port_ab.py <A.exe> <B.exe> [--scene 433] [--frames 9000] [--every 2] [--keep DIR] [--mods]

Runs both builds headless over the same scene (default: the attract, scene 433, which crosses the title, the
overworld, the field and the demo's fights) with CT_SHOTS, and compares every dumped picture byte for byte. It is the
fast gate for a change that must not move a pixel (a refactor of a compositor, the decoupling plan's frame parts):
minutes, no cartridge, no oracle. It does not say either build is RIGHT -- the suite's picture checks do that -- only
that B draws what A draws on this run. What the run never shows (a colour window outside the demo, a mod's picture)
it does not cover.

Typical use: build main, copy build/Belthasar.exe aside as A; build the branch, pass build/Belthasar.exe as B.

--mods compares the pictures as presented with the display's picture on (widescreen=display on a 1920 x 1080 screen: the
sides and the extra lines), dumped by CT_WIDESHOTS every --every presented frames (15 is enough: 601 pictures in under
two minutes). The default run reads no options and covers no mod.

Prints `port-ab: <n> pictures, <k> on one side only, <d> differ` and the first differing frames; exit 0 when both
sides gave the same non-empty set of identical pictures.
"""
import argparse
import os
import shutil
import subprocess
import sys
import tempfile


def run(exe, scene, frames, every, out, mods=False):
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_AUDIO_LOCKSTEP='1',
               CT_SHOTS=os.path.join(out, 's'), CT_SHOTS_EVERY=str(every), CT_SHOTS_AT=str(frames), CT_SHOTS_EXIT='1')
    if mods:
        ini = os.path.join(out, 'mods.ini')
        with open(ini, 'w') as f:
            f.write('[video]\nvsync=0\nwidescreen=display\nextra_lines_past_edge=sides\n')
        env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOAUDIO='1', CT_NOPACE='1',
                   CT_SETTINGS=ini, CT_OVERLAY_SHOT=os.path.join(out, 'end.bmp') + '@%d:9' % frames,
                   CT_OVERLAY_SHOT_SIZE='1920x1080', CT_WIDESHOTS=os.path.join(out, 's'), CT_WIDESHOTS_EVERY=str(every))
    log = open(os.path.join(out, 'run.log'), 'wb')
    return subprocess.Popen([exe, '--assets', 'ct_assets.dat', '--scene', str(scene)], env=env, stdout=log,
                            stderr=subprocess.STDOUT)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('a'); ap.add_argument('b')
    ap.add_argument('--scene', default='433'); ap.add_argument('--frames', type=int, default=9000)
    ap.add_argument('--every', type=int, default=2); ap.add_argument('--keep', help='keep the pictures under this directory')
    ap.add_argument('--mods', action='store_true', help="with the display's picture on: the sides and the extra lines")
    ap.add_argument('--timeout', type=int, default=1800)
    o = ap.parse_args()
    root = o.keep or tempfile.mkdtemp(prefix='port_ab_')
    dirs = [os.path.join(root, 'A'), os.path.join(root, 'B')]
    for d in dirs:
        shutil.rmtree(d, ignore_errors=True); os.makedirs(d)
    procs = [run(os.path.abspath(e), o.scene, o.frames, o.every, d, o.mods) for e, d in zip((o.a, o.b), dirs)]
    for p in procs:
        try:
            p.wait(timeout=o.timeout)
        except subprocess.TimeoutExpired:
            p.kill()
    names = [set(f for f in os.listdir(d) if f.endswith('.raw')) for d in dirs]
    both = sorted(names[0] & names[1], key=lambda f: int(f.rsplit('_f', 1)[1][:-4]))
    differ = [f for f in both
              if open(os.path.join(dirs[0], f), 'rb').read() != open(os.path.join(dirs[1], f), 'rb').read()]
    one = len(names[0] ^ names[1])
    print('port-ab: %d pictures, %d on one side only, %d differ%s'
          % (len(both), one, len(differ), (': ' + ', '.join(differ[:8])) if differ else ''))
    if not o.keep:
        shutil.rmtree(root, ignore_errors=True)
    sys.exit(0 if both and not one and not differ else 1)


if __name__ == '__main__':
    main()
