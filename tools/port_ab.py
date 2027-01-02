#!/usr/bin/env python3
r"""Port against port: do two builds of Belthasar draw the same pictures?

    python tools/port_ab.py <A.exe> <B.exe> [--scene 433] [--frames 9000] [--every 2] [--keep DIR] [--mods]
    python tools/port_ab.py <A.exe> [<B.exe>] --uploaded [--scale 4] [--loadwram F] [--at X,Y] [--ini 'sec.key=val' ..] [--env-a K=V ..] [--env-b K=V ..]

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

--uploaded compares the picture as it goes to the screen: enlarged --scale times (the internal resolution, a mod), which
the other two modes never see -- they take the frame before it is enlarged. CT_UPSHOTS writes each picture's size and
hash (a 4x picture is 2.7 MB); the frames between are off, so the wall clock has no say. --ini adds options to both
sides (`--ini video.widescreen=display`, whose size is the 1920 x 1080 screen's), --env-a / --env-b set a variable on one
side: with one build given, both sides run it, and the variables are what differs. --loadwram seeds both from a WRAM image, --at puts the lead there. A picture that is not --scale times
as large fails the run. To look at one: the same run with CT_UPSHOTS_AT=<frame>.

Prints `port-ab: <n> pictures, <k> on one side only, <d> differ` and the first differing frames; exit 0 when both
sides gave the same non-empty set of identical pictures.
"""
import argparse
import os
import shutil
import subprocess
import sys
import tempfile


def run_uploaded(exe, scene, frames, every, out, scale, ini, extra, wram, place=None, assets='ct_assets.dat', walk=None):
    opts = {'video': ['vsync=0', 'interpolation=0', 'render_scale=%d' % scale]}
    for o in ini:
        key, val = o.split('=', 1)
        sec, name = key.split('.', 1)
        opts.setdefault(sec, []).append('%s=%s' % (name, val))
    path = os.path.join(out, 'up.ini')
    with open(path, 'w') as f:
        f.write(''.join('[%s]\n%s\n' % (s, '\n'.join(v)) for s, v in opts.items()))
    # CT_OVERLAY_SHOT is what makes a headless run draw as the window does; CT_SHOTS_EXIT ends it before that shot's frame
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_AUDIO_LOCKSTEP='1', CT_NOPACE='1',
               CT_SETTINGS=path, CT_OVERLAY_SHOT=os.path.join(out, 'end.bmp') + '@%d:9' % (frames + 600),
               CT_OVERLAY_SHOT_SIZE='1920x1080' if any('widescreen' in o for o in ini) else '256x224',
               CT_UPSHOTS=os.path.join(out, 'up'), CT_UPSHOTS_EVERY=str(every), CT_SHOTS=os.path.join(out, 's'),
               CT_SHOTS_AT=str(frames), CT_SHOTS_EXIT='1', CT_SHOTS_LUMA='1')
    env.update(e.split('=', 1) for e in extra)
    more = (['--loadwram', wram] if wram else []) + (['--at', *place.split(',')] if place else []) + (['--walkscript', walk] if walk else [])
    log = open(os.path.join(out, 'run.log'), 'wb')
    return subprocess.Popen([exe, '--assets', assets, '--scene', str(scene)] + more, env=env, stdout=log,
                            stderr=subprocess.STDOUT)


def ended(p):
    """How a run ended, for one that ended too soon: Windows' code of a fault as Windows writes it."""
    return 'killed, out of time' if p.late else 'exit 0x%08X' % (p.returncode & 0xFFFFFFFF)


def compare_uploaded(dirs, scale, last, procs):
    sides = []
    for d in dirs:
        p = os.path.join(d, 'up.txt')
        rows = [l.split() for l in open(p)] if os.path.exists(p) else []
        sides.append({int(f[1:]): (size, h) for f, size, h in rows})
    a, b = sides
    both = sorted(set(a) & set(b))
    differ = [f for f in both if a[f] != b[f]]
    small = [(f, s[f][0]) for f in both for s in (a, b)
             if any(int(v) % scale for v in s[f][0].split('x')) or int(s[f][0].split('x')[1]) < 224 * scale]
    early = [(n, p) for n, s, p in zip('AB', sides, procs) if last not in s]   # (a run that died or hung, on both sides alike)
    one = len(set(a) ^ set(b))
    for n, d in zip('AB', dirs):                             # (what a side says of its own drawing: a pass over nothing shows)
        for l in open(os.path.join(d, 'run.log'), errors='replace'):
            if l.startswith(('hdart:', 'artmap:', 'fightfx:')):
                print(n, l.rstrip())
    print('port-ab: %d uploaded pictures (%s), %d on one side only, %d differ%s'
          % (len(both), ', '.join(sorted({a[f][0] for f in both})) or 'none', one, len(differ),
             (': ' + ', '.join('f%d' % f for f in differ[:8])) if differ else ''))
    if small:
        print('port-ab: %d not %d times as large (f%d %s)' % (len(small), scale, *small[0]))
    for n, p in early:
        print('port-ab: side %s ended before f%d (%s)' % (n, last, ended(p)))
    return bool(both) and not one and not differ and not small and not early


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
    ap.add_argument('a'); ap.add_argument('b', nargs='?')
    ap.add_argument('--scene', default='433'); ap.add_argument('--frames', type=int, default=9000)
    ap.add_argument('--every', type=int, default=2); ap.add_argument('--keep', help='keep the pictures under this directory')
    ap.add_argument('--mods', action='store_true', help="with the display's picture on: the sides and the extra lines")
    ap.add_argument('--uploaded', action='store_true', help='the picture as uploaded, enlarged --scale times')
    ap.add_argument('--scale', type=int, default=4); ap.add_argument('--ini', action='append', default=[])
    ap.add_argument('--loadwram')
    ap.add_argument('--at')
    ap.add_argument('--env-a', action='append', default=[]); ap.add_argument('--env-b', action='append', default=[])
    ap.add_argument('--timeout', type=int, default=1800)
    o = ap.parse_args()
    if not o.b and not o.uploaded:
        ap.error('two builds, or --uploaded')
    if not o.uploaded and (o.env_a or o.env_b or o.ini or o.loadwram or o.at or o.scale != 4):
        ap.error('--scale, --ini, --loadwram, --at, --env-a and --env-b belong to --uploaded')
    root = o.keep or tempfile.mkdtemp(prefix='port_ab_')
    dirs = [os.path.join(root, 'A'), os.path.join(root, 'B')]
    for d in dirs:
        shutil.rmtree(d, ignore_errors=True); os.makedirs(d)
    if o.uploaded:
        procs = [run_uploaded(os.path.abspath(e), o.scene, o.frames, o.every, d, o.scale, o.ini, x, o.loadwram, o.at)
                 for e, d, x in zip((o.a, o.b or o.a), dirs, (o.env_a, o.env_b))]
    else:
        procs = [run(os.path.abspath(e), o.scene, o.frames, o.every, d, o.mods) for e, d in zip((o.a, o.b), dirs)]
    for p in procs:
        p.late = False
        try:
            p.wait(timeout=o.timeout)
        except subprocess.TimeoutExpired:
            p.late = True; p.kill(); p.wait()
    if o.uploaded:
        ok = compare_uploaded(dirs, o.scale, o.frames // o.every * o.every, procs)
        if not o.keep:
            shutil.rmtree(root, ignore_errors=True)
        sys.exit(0 if ok else 1)
    names = [set(f for f in os.listdir(d) if f.endswith('.raw')) for d in dirs]
    both = sorted(names[0] & names[1], key=lambda f: int(f.rsplit('_f', 1)[1][:-4]))
    differ = [f for f in both
              if open(os.path.join(dirs[0], f), 'rb').read() != open(os.path.join(dirs[1], f), 'rb').read()]
    one = len(names[0] ^ names[1])
    print('port-ab: %d pictures, %d on one side only, %d differ%s'
          % (len(both), one, len(differ), (': ' + ', '.join(differ[:8])) if differ else ''))
    for n, p in zip('AB', procs):
        if one and (p.late or p.returncode):
            print('port-ab: side %s: %s' % (n, ended(p)))
    if not o.keep:
        shutil.rmtree(root, ignore_errors=True)
    sys.exit(0 if both and not one and not differ else 1)


if __name__ == '__main__':
    main()
