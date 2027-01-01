#!/usr/bin/env python3
r"""The field's four-sided window as what it is -- its corners -- against the lines it is drawn from.

    python tools/quad_intent_check.py [cases | scripts | scenes] [--jobs N]

C0/21E1's entry 6 (op FE) asks C3/0EFA for a quad and HDMA channel 5 hands window 1 out line by line. The frame keeps both: the
lines, which the picture is drawn from, and the corners (src/core/frame.h CtFrameQuad). With CT_QUADCHECK=1 Belthasar makes the lines
again from the corners alone, every frame the channel runs, and compares all 256.

  cases    a beam that opens (loc 0FE's), one closed by FF 9C, quads that begin, end or stay flat, one that crosses itself, corners
           on the first and the last line, a text box's window over it at either side, one a store stops halfway; and what ends a
           quad: a circle, the wipe, a store into its table; and the lesson of loc 0FE played by its own script
  scripts  every FE op the location scripts hold, read from the ROM, each run to its end
  scenes   the 512 locations, three quads in each

`kept` edges are bytes C3/0EFA does not write for those corners: they hold what an earlier build left, no request says it, and
they are counted, not compared. disasm/notes/field_quad_window.md, "The window as an intent".
"""
import os
import re
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LINE = re.compile(r'^quadcheck: (\d+) frames \((\d+) flat, (\d+) shown, (\d+) under a box\), (\d+) lines differ; (\d+) edges kept; '
                  r'(\d+) frames of other lines', re.M)


def fe(at, op):
    """Op FE's stores (C0/3F26) for its 17 operand bytes, as pokes on frame `at`."""
    b = bytes.fromhex(op) if isinstance(op, str) else op
    d, cells = b[0], [(0x1CE8, b[0])]
    for k in range(8):
        a, z = b[1 + 2 * k], b[2 + 2 * k]
        q = 0 if a == z else (abs(z - a) << 8) // d if d else 0xFFFF
        q = (q if z >= a else -q) & 0xFFFF
        cells += [(0x1CE9 + 2 * k, 0), (0x1CEA + 2 * k, a), (0x1CF9 + 2 * k, q & 255), (0x1CFA + 2 * k, q >> 8)]
    return '%d:' % at + ','.join('7F%04X=%02X' % c for c in cells) + ',0139=06'


BEAM = '30 48 48 4e 4e 48 48 52 52 48 ff 52 80 48 ff 4e 7c'
CASES = (
    ('a beam', 5, 260, fe(150, BEAM)),
    ('a beam and its end', 5, 260, fe(150, BEAM) + ';220:0139=0E'),
    ('flat, then open', 5, 260, fe(150, '40 72 72 00 00 72 72 00 6f 8d 8d 00 6f 8d 8d 00 00')),
    ('open, then flat', 5, 260, fe(150, '40 72 72 00 00 72 72 6d 00 8d 8d 6d 00 8d 8d 00 00')),
    ('flat after another', 5, 260, fe(150, BEAM) + ';' + fe(200, '20 30 90 40 40 30 90 40 40 60 f0 40 40 60 f0 40 40')),
    ('crossing itself', 5, 260, fe(150, '20 20 20 30 30 d0 d0 a0 a0 d0 d0 30 30 20 20 a0 a0')),
    ('the first and the last line', 5, 260, fe(150, '20 40 00 00 00 40 00 fe fe c0 ff fe fe c0 ff 00 00')),
    ('a box above', 5, 260, fe(150, BEAM) + ';160:0126=01,0127=28;180:0127=14'),
    ('a box below', 5, 260, fe(150, BEAM) + ';160:0126=02,0127=28;180:0127=14'),
    ('a box below, the quad under it', 5, 260, fe(150, '30 2d 2d 20 20 2d 2d 90 90 f1 f1 90 d6 f1 f1 20 20') + ';160:0126=02,0127=28;200:0127=14'),
    ('stopped halfway', 5, 260, fe(150, BEAM) + ';170:0139=00'),
    ('a circle after it', 5, 260, fe(150, BEAM) + ';210:0139=07'),
    ('the wipe after it', 5, 260, fe(150, BEAM) + ';210:0352=C8,0353=17,0354=7F,0351=00,0350=01,0139=03'),
    ('a store into the table', 5, 260, fe(150, BEAM) + ';210:7F17E0=55'),
    ('the lesson in loc 0FE', 254, 4000, '', ','.join(['.:30,a:2'] * 125)),
)
SCENE = ';'.join((fe(20, BEAM), fe(75, '10 7e 7e 61 00 7e 7e 61 61 82 82 61 61 82 82 61 00'),
                  fe(95, '20 a0 00 90 00 a0 00 90 90 d0 ff 70 ff d0 ff 70 00')))


def run(scene, frames, pokes, walk=None):
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOAUDIO='1', CT_NOPACE='1', CT_QUADCHECK='1')
    env.pop('CT_POKEWRAM_LIST', None)
    if pokes:
        env['CT_POKEWRAM_LIST'] = pokes
    r = subprocess.run([os.path.join(ROOT, 'build', 'Belthasar.exe'), '--assets', 'ct_assets.dat', '--scene', str(scene),
                        '--selftest', '--frames', str(frames)] + (['--walkscript', walk] if walk else []), cwd=ROOT, env=env, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, timeout=170)
    m = LINE.search(r.stdout.decode('latin-1'))
    return [int(x) for x in m.groups()] if m else None


def script_quads():
    """Every distinct FE operand of the location scripts, in the order met."""
    for d in ('tools', 'assets'):
        sys.path.insert(0, os.path.join(ROOT, d))
    import dialogue_refs_check as D
    from ctlib import rom as romlib
    rom, seen, done = romlib.load(), [], set()
    for loc in range(512):
        try:
            objs, body, si = D.cs.load(rom, loc)
        except Exception:
            continue
        if not objs or si in done:
            continue
        done.add(si)
        ops = D.script_ops(body, sorted(set(p for ob in objs for p in ob if 0 <= p < len(body))))
        for o, (op, _) in sorted(ops.items()):
            if op == 0xFE and bytes(body[o + 1:o + 18]) not in seen:
                seen.append(bytes(body[o + 1:o + 18]))
    return seen


def text(n):
    return '%d frames, %d flat, %d lines differ, %d edges kept; %d frames of other lines' % (n[0], n[1], n[4], n[5], n[6]) if n else 'no quadcheck line'


def main():
    args = sys.argv[1:]
    jobs = int(args[args.index('--jobs') + 1]) if '--jobs' in args else max(2, min(8, (os.cpu_count() or 4) - 1))
    with ThreadPoolExecutor(jobs) as ex:
        if 'scripts' not in args and 'scenes' not in args:
            for c, n in zip(CASES, ex.map(lambda c: run(*c[1:]), CASES)):
                print('quad-intent: %s: %s' % (c[0], text(n)), flush=True)
        if 'cases' not in args and 'scenes' not in args:
            q = script_quads()
            got = list(ex.map(lambda b: run(5, b[0] + 34, fe(30, b)), q))
            for b, n in zip(q, got):
                if not n or n[4] or n[0] < b[0] + 1:
                    print('  %s: %s' % (b.hex(' '), text(n)))
            print('quad-intent: %d FE ops of the scripts: %s' % (len(q), text([sum(n[i] for n in got if n) for i in range(7)])), flush=True)
        if 'cases' not in args and 'scripts' not in args:
            got = list(ex.map(lambda s: run(s, 140, SCENE), range(512)))
            none = [s for s, n in enumerate(got) if not n or not n[0]]
            print('quad-intent: 512 scenes: %d frames, %d lines differ; without a quad: %s' % (
                sum(n[0] for n in got if n), sum(n[4] for n in got if n), ' '.join('%03X' % s for s in none) or 'none'), flush=True)
            for s, n in enumerate(got):
                if n and n[4]:
                    print('  %03X: %s' % (s, text(n)))


if __name__ == '__main__':
    main()
