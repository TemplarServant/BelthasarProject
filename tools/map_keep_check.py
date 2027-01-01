#!/usr/bin/env python3
r"""What a change of the field's map leaves as it was, against the whole map drawn from nothing (src/render/map_verify.c, CT_MAPVERIFY).

    python tools/map_keep_check.py [case ...]
    python tools/map_keep_check.py rooms:<first>-<last>[:<frames>] [...]   # every room of a range, in 4:3 and wide with the extra lines
    python tools/map_keep_check.py legs:<first>-<last>[:43|:wide]          # the playthrough's legs, on the port, in both or in one

(The legs start from tools/playthrough.py's states of the route: a leg without one is said and counted. MAP_KEEP_JOBS: how many at once, 3.)

Every frame of a case: the canvas's blocks in their nine planes, and the six layers' pictures each time they are made, against the same drawn apart;
and that no pass writes on them once they are ready. Prints, per case, how many frames and bakes, whether something was kept and
something drawn again (so a case that stops testing shows), and the pixels that differ:
`map-keep <case>: <frames> frames, <bakes> bakes; kept blocks, cells; drawn blocks, cells; <n> px differ`.
"""
import os
import re
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
EXE = os.environ.get('MAP_KEEP_EXE') or os.path.join('build', 'Belthasar.exe')
OUT = re.compile(r'^mapverify: (\d+) frames, (\d+) bakes; blocks kept (\d+), again (\d+); cells kept (\d+), again (\d+); '
                 r'canvas (\d+) px differ.*; layers (\d+) px differ; (\d+) written on; (\d+) not compared', re.M)
ART = re.compile(r'^artmap: frames (\d+) \| pixels with art (\d+)', re.M)       # (the run's end, with CT_ART_PACK: src/app/field_maphd.c)
WIDE = '[video]\nvsync=0\nwidescreen=display\nextra_lines_past_edge=sides\nscene_adjustments=1\nrender_scale=2\n'


def run(args, frames, wide=False, whole=True, ini='', **env):
    """The numbers of CT_MAPVERIFY's line over a run, or why there are none."""
    with tempfile.TemporaryDirectory(prefix='ct_mapkeep_') as tmp:
        e = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOAUDIO='1', CT_NOPACE='1',
                 CT_MAPVERIFY='2' if whole else '1', CT_SHOTS=os.path.join(tmp, 's'), CT_SHOTS_AT=str(frames), CT_SHOTS_EXIT='1',
                 CT_SHOTS_EVERY='1000000')
        if wide:
            path = os.path.join(tmp, 'mods.ini')
            with open(path, 'w') as f:
                f.write(WIDE + ini)
            e.update(CT_SETTINGS=path, CT_OVERLAY_SHOT=os.path.join(tmp, 'e.bmp') + '@%d:9' % (frames + 600), CT_OVERLAY_SHOT_SIZE='1920x1080')
        e.update(env)
        try:
            r = subprocess.run([EXE, '--assets', 'ct_assets.dat'] + [str(a) for a in args], cwd=ROOT, env=e, stdout=subprocess.PIPE,
                               stderr=subprocess.DEVNULL, timeout=900)
        except subprocess.TimeoutExpired:
            return 'no answer in 900 s'
    out = r.stdout.decode('latin-1')
    m = OUT.search(out)
    if not m:
        return 'no mapverify line (exit %d)' % r.returncode
    said = [ln for ln in out.splitlines() if re.match(r'mapverify: (f\d|\d+ px)', ln)]
    art = ART.search(out)
    return [int(v) for v in m.groups()] + [said, art and '; the pack on %s frames, %s of its pixels' % art.groups()]


def pack(tmp):
    """The scenery of a room as an art pack, exported from this tree's own data (gone with the check), or None: it was not."""
    d = os.path.join(tmp, 'pack')
    r = subprocess.run([EXE, '--assets', 'ct_assets.dat', '--art-export-map', d, 'location', '206'], cwd=ROOT, stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT, timeout=300)
    if r.returncode:
        print(r.stdout.decode('latin-1').strip())
    return None if r.returncode else d


def case(name, tmp):
    if name == 'demo':                               # (rooms one after the other, script tile copies, captions, fades)
        return run(['--scene', 433], 5000)
    if name == 'early':                              # (the sides ask for the layers between a room's load and its bake: 0AD, at 3410)
        return run(['--scene', 433], 3480, wide=True, whole=False)
    if name == 'demo-wide':                          # (all of it; not one of the suite's)
        return run(['--scene', 433], 9000, wide=True, whole=False)
    if name == 'zombor':
        return run(['--scene', 135, '--loadwram', 'saves/attract_zombor_pre.lakewram'], 440, wide=True, whole=False)
    if name == 'flare':
        import display_tall_cmp as D
        d = os.path.join(tmp, 'flare')
        os.makedirs(d, exist_ok=True)
        args, env = D.fight_args('fight-flare', d)
        return run(args, 960, wide=True, whole=False, **env)
    if name == 'waves':                              # (BG3 a line at a time, BG2 on the window's wave, from frame 200)
        return run(['--scene', 246], 400, CT_POKEWRAM_LIST='200:0139=0C')
    if name == 'light':                              # (the window and its colour: C0/264F's moon)
        return run(['--scene', 230], 300, wide=True, whole=False, CT_POKEWRAM='7E0139=07', CT_POKEWRAM_AT='100')
    if name == 'still':                              # (the still backdrops, a mod)
        return run(['--scene', 0x87], 200, wide=True)
    if name == 'margins':
        import native_fx_check as N
        w = os.path.join(tmp, 'wide.dat')
        N.margins_file(w, 96, 2, 0, 0)
        return run(['--scene', 96, '--at', 2, 47], 200, wide=True, ini='steam_margins=1\n', CT_WIDE_DAT=w)
    if name.startswith('stir-'):                     # (600 changes the game seldom makes, one after the other, on the room's first frame; 28 and 87 have a layer smaller than the room, which comes round again)
        return run(['--scene', name[5:]], 5, CT_MAPVERIFY='3')
    if name == 'refused':                            # (no memory for the cells seen: nothing is kept, and the picture is the same)
        return run(['--scene', 206], 300, CT_SPAREFAIL='seen')
    if name == 'pack':
        d = pack(tmp)
        if not d:
            return 'the pack was not exported'
        g = run(['--scene', 206], 200, wide=True, whole=False, CT_ART_PACK=d)
        return g if isinstance(g, str) or g[11] else 'the pack was not opened'
    raise SystemExit('map-keep: no case ' + name)


CASES = ('demo', 'early', 'zombor', 'flare', 'waves', 'light', 'still', 'margins', 'pack', 'stir-206', 'stir-19', 'stir-12', 'stir-135', 'stir-230', 'stir-28', 'stir-87', 'refused')


def rooms(what):
    span, _, frames = what[6:].partition(':')
    a, b = (int(v) for v in span.split('-'))
    jobs = [(s, w) for s in range(a, b + 1) for w in (False, True)]
    with ThreadPoolExecutor(int(os.environ.get('MAP_KEEP_JOBS', '3'))) as ex:
        got = list(ex.map(lambda j: run(['--scene', j[0]], int(frames or 130), wide=j[1], whole=not j[1], OMP_NUM_THREADS='1'), jobs))
    total, none, bad, busy = [0] * 10, [], [], 0
    for (s, w), g in zip(jobs, got):
        if isinstance(g, str):
            none.append('%d%s (%s)' % (s, 'w' if w else '', g))
            continue
        total = [t + v for t, v in zip(total, g[:10])]
        busy += g[1] > 1
        if sum(g[6:10]):
            bad.append('%d%s' % (s, 'w' if w else ''))
            print('\n'.join(g[10][:4]), flush=True)
    print('map-keep rooms %s: %d runs, %d of them with the map changing; %d frames, %d bakes; blocks kept %d, drawn again %d; cells kept %d, '
          'drawn %d; canvas %d px, layers %d px differ, %d written on, %d not compared; wrong: %s; no map: %s'
          % (span, len(jobs) - len(none), busy, *total, ' '.join(bad) or 'none', ', '.join(none) or 'none'), flush=True)


def leg(i, wide):
    """A leg of the route played on the port from its start, in a process and a scratch of its own (playthrough.py keeps both to itself)."""
    code = ('import os, sys; sys.path.insert(0, "tools"); import playthrough as P\n'
            'L = P.route(); i = int(sys.argv[1]); st = P.start_of(L, i); print("leg", L[i]["name"])\n'
            'if st != "boot" and not os.path.exists(st): sys.exit("no state")\n'
            'P.port_timeline(st, L[i]["pad"], P.last_key(L, i)); print(P.PORT_STDOUT)')
    with tempfile.TemporaryDirectory(prefix='ct_mapkeep_') as tmp:
        e = dict(os.environ, PT_FIELD=os.path.abspath(os.path.join(ROOT, EXE)), PT_TMP=tmp, CT_MAPVERIFY='1' if wide else '2', OMP_NUM_THREADS='1')
        if wide:
            path = os.path.join(tmp, 'mods.ini')
            with open(path, 'w') as f:
                f.write(WIDE)
            e.update(CT_SETTINGS=path, CT_OVERLAY_SHOT=os.path.join(tmp, 'e.bmp') + '@999999:9', CT_OVERLAY_SHOT_SIZE='1920x1080')
        r = subprocess.run([sys.executable, '-c', code, str(i)], cwd=ROOT, env=e, capture_output=True, text=True, errors='replace')
    name = re.search(r'^leg (\S+)', r.stdout, re.M)
    m = OUT.search(r.stdout)
    return (name.group(1) if name else str(i)), ([int(v) for v in m.groups()] if m else (r.stderr.strip().splitlines() or ['no mapverify line'])[-1])


def legs(what):
    span, _, view = what[5:].partition(':')
    a, b = (int(v) for v in span.split('-'))
    jobs = [(i, w) for i in range(a, b + 1) for w in (False, True) if view in ('', 'wide' if w else '43')]
    total, none, bad = [0] * 10, [], []
    with ThreadPoolExecutor(int(os.environ.get('MAP_KEEP_JOBS', '3'))) as ex:
        for (i, w), (name, g) in zip(jobs, ex.map(lambda j: leg(*j), jobs)):
            name += ' wide' if w else ' 4:3'
            if isinstance(g, str):
                none.append(name)
                print('leg %s: %s' % (name, g), flush=True)
                continue
            total = [t + v for t, v in zip(total, g)]
            if sum(g[6:10]):
                bad.append(name)
            print('leg %s: %d frames, %d bakes; blocks kept %d, drawn again %d; cells kept %d, drawn %d; canvas %d px, layers %d px differ, '
                  '%d written on, %d not compared' % (name, *g), flush=True)
    print('map-keep legs %s: %d of %d runs; %d frames, %d bakes; blocks kept %d, drawn again %d; cells kept %d, drawn %d; canvas %d px, '
          'layers %d px differ, %d written on, %d not compared; wrong: %s; not run: %s'
          % (span, len(jobs) - len(none), len(jobs), *total, ', '.join(bad) or 'none', ', '.join(none) or 'none'), flush=True)


def main():
    names = sys.argv[1:] or list(CASES)
    for n in [n for n in names if n.startswith('rooms:')]:
        rooms(n)
    for n in [n for n in names if n.startswith('legs:')]:
        legs(n)
    names = [n for n in names if not n.startswith(('rooms:', 'legs:'))]
    with tempfile.TemporaryDirectory(prefix='ct_mapkeep_') as tmp, ThreadPoolExecutor(2) as ex:
        for n, g in zip(names, ex.map(lambda n: case(n, tmp), names)):
            if isinstance(g, str):
                print('map-keep %s: %s' % (n, g))
                continue
            for ln in g[10][:4]:
                print(ln)
            print('map-keep %s: %d frames, %d bakes; kept %s, %s; drawn %s, %s; %d px differ, %d written on, %d not compared%s'
                  % (n, g[0], g[1], 'blocks' if g[2] else 'no blocks', 'cells' if g[4] else 'no cells', 'blocks' if g[3] else 'no blocks',
                     'cells' if g[5] else 'no cells', g[6] + g[7], g[8], g[9], g[11] or ''), flush=True)
            if os.environ.get('MAP_KEEP_NUMBERS'):
                print('   ', g[:10])
    return 0


if __name__ == '__main__':
    sys.exit(main())
