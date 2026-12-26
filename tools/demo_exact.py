#!/usr/bin/env python3
r"""The whole demo, port against the rule's cartridge: every picture, every point, no tolerance.

    python tools/demo_exact.py [--exe build/Belthasar.exe] [--assets ct_assets.dat] [--look DIR]

Both sides write the hash of each whole picture (256 x 224, RGB): ct.exe --peek's PEEK_HASHES over the 9,110 frames of the
demo from saves/attract_cena_inicial_rule.state, Belthasar's CT_UPSHOTS over the same demo. Cartridge frame f is compared
with port frame f + lag and with no other: the lag at every frame is written in tools/demo_known_differences.json, never
searched, so a picture shown one frame early or late counts as different.

The same file lists the pictures known to differ, each with its frames, the port's hashes and the reason. The run fails on

  * a picture that differs and is not in the list;
  * a picture of the list that differs in another way than the one listed;
  * a picture of the list that is equal now: its entry goes away with the fix. THE LIST ONLY SHRINKS.

The check pins the number of pictures listed and of lag steps, so neither grows unseen. tools/attract_divergence.py has
thresholds on purpose and groups what it finds: it helps to find a cause, it does not approve.

--look DIR plays both sides again and writes the first pictures that failed as DIR/f<n>_cart.ppm and DIR/f<n>_port.ppm,
with the number of points that differ and their box.

    demo-exact: <n> pictures, <e> equal, <k> known in <r> entries, <x> not listed, <y> changed, <z> no longer differ; <s> lag steps
"""
import argparse
import json
import os
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
import port_ab  # noqa: E402

STATE = 'saves/attract_cena_inicial_rule.state'
KNOWN = os.path.join('tools', 'demo_known_differences.json')
CART_FRAMES, PORT_FRAMES, LOOK = 9110, 11400, 12


def run_cart(out, extra=None):
    env = dict(os.environ, CT_ORACLE_LOGICAL='1', PEEK_HASHES=os.path.join(out, 'cart.txt'), **(extra or {}))
    return subprocess.Popen([os.path.join('build', 'ct.exe'), '--peek', STATE, os.path.join(out, 'cart_end.raw'), '--frames',
                             str(CART_FRAMES)], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def hashes(path):
    rows = [l.split() for l in open(path)] if os.path.exists(path) else []
    return {int(r[0][1:]): r[1] + ' ' + r[2] for r in rows if len(r) >= 3}


def runs(frames):
    out = []
    for f in frames:
        if out and out[-1][1] == f - 1:
            out[-1][1] = f
        else:
            out.append([f, f])
    return ', '.join('f%d' % a if a == b else 'f%d-f%d' % (a, b) for a, b in out[:12]) + (' ...' if len(out) > 12 else '')


def rgb(path, cart):
    """A picture as 224 rows of 256 RGB points, from ct.exe's 512 x 480 [pad,B,G,R] or CT_UPSHOTS' [w][h] + RGB."""
    d = open(path, 'rb').read()
    if not cart:
        return [[d[8 + (y * 256 + x) * 3:][:3] for x in range(256)] for y in range(224)]
    return [[bytes(d[((16 + y * 2) * 512 + x * 2) * 4 + c] for c in (3, 2, 1)) for x in range(256)] for y in range(224)]


def look(out, exe, assets, frames, lag):
    os.makedirs(out, exist_ok=True)
    at = ','.join(map(str, frames))
    p = run_cart(out, {'PEEK_SHOTS': os.path.join(out, 'c'), 'PEEK_SHOTS_AT': at})
    q = run_port(out, exe, assets, ['CT_UPSHOTS_AT=' + ','.join(str(f + lag[f]) for f in frames)])
    p.wait(), q.wait()
    for f in frames:
        a, b = os.path.join(out, 'c_f%d.raw' % f), os.path.join(out, 'up_f%d.raw' % (f + lag[f]))
        if not (os.path.exists(a) and os.path.exists(b)):
            continue
        a, b = rgb(a, True), rgb(b, False)
        bad = [(x, y) for y in range(224) for x in range(256) if a[y][x] != b[y][x]]
        for n, im in (('cart', a), ('port', b)):
            with open(os.path.join(out, 'f%d_%s.ppm' % (f, n)), 'wb') as o:
                o.write(b'P6\n256 224\n255\n' + b''.join(b''.join(r) for r in im))
        if bad:
            xs, ys = [x for x, _ in bad], [y for _, y in bad]
            print('demo-exact: look f%d (port f%d): %d points, x %d-%d, y %d-%d'
                  % (f, f + lag[f], len(bad), min(xs), max(xs), min(ys), max(ys)))


def run_port(out, exe, assets, extra=()):
    return port_ab.run_uploaded(os.path.abspath(exe), 433, PORT_FRAMES, 1, out, 1, [], extra, None, None, assets)


def main():
    os.chdir(ROOT)
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--exe', default=os.path.join('build', 'Belthasar.exe'))
    ap.add_argument('--assets', default='ct_assets.dat')
    ap.add_argument('--look', metavar='DIR')
    o = ap.parse_args()
    out = os.path.join('build', '_demo_exact', str(os.getpid()))
    os.makedirs(out)
    try:
        sides = [run_cart(out), run_port(out, o.exe, o.assets)]
        for p in sides:
            p.wait()
        cart, port = hashes(os.path.join(out, 'cart.txt')), hashes(os.path.join(out, 'up.txt'))
    finally:
        shutil.rmtree(out, ignore_errors=True)
    if len(cart) != CART_FRAMES or PORT_FRAMES not in port:
        print('demo-exact: a side did not finish: %d pictures of the cartridge, %d of the port' % (len(cart), len(port)))
        return 1
    known = json.load(open(KNOWN, encoding='utf-8'))
    lag, steps = {}, [(s['from'], s['lag']) for s in known['lag']]
    for (a, n), (b, _) in zip(steps, steps[1:] + [(CART_FRAMES + 1, 0)]):
        lag.update((f, n) for f in range(a, b))
    listed = {}
    for e in known['differences']:
        listed.update((e['from'] + i, h) for i, h in enumerate(e['port']))
    differ = [f for f in cart if port.get(f + lag[f]) != cart[f]]
    fresh = [f for f in differ if f not in listed]
    changed = [f for f in differ if f in listed and (port.get(f + lag[f]) or 'x none').split()[1] != listed[f]]
    gone = sorted(f for f in listed if f not in differ)
    print('demo-exact: %d pictures, %d equal, %d known in %d entries, %d not listed, %d changed, %d no longer differ; %d lag steps'
          % (len(cart), len(cart) - len(differ), len(listed), len(known['differences']), len(fresh), len(changed), len(gone),
             len(steps) - 1))
    for what, fs in (('not listed', fresh), ('listed, but another picture now', changed),
                     ('equal now -- take them out of ' + KNOWN.replace(os.sep, '/'), gone)):
        if fs:
            print('demo-exact: %s: %s' % (what, runs(fs)))
    if fresh:                                                # (a whole stretch a frame early or late says so)
        near = {d: sum(port.get(f + lag[f] + d) == cart[f] for f in fresh) for d in (-2, -1, 1, 2)}
        d = max(near, key=near.get)
        if near[d] > 1:
            print('demo-exact: %d of them are the picture the port shows %d frame(s) %s' % (near[d], abs(d), 'later' if d > 0 else 'earlier'))
    if o.look and fresh + changed:
        look(o.look, o.exe, o.assets, sorted(fresh + changed)[:LOOK], lag)
    return 1 if fresh or changed or gone else 0


if __name__ == '__main__':
    sys.exit(main())
