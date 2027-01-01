#!/usr/bin/env python3
r"""Which ROM routines the cartridge runs along the playthrough that the port's source never names.
    python tools/rom_coverage.py [legs ...] [-j N] [--report-only]
The playthrough's legs (tools/playthrough/route.txt) are played on the oracle under the rule (`ct.exe --shadow --census`,
from each leg's start state with the leg's own pad): the census counts the target of every JSR / JSL / JSR (abs,X) the
cartridge executes (src/verify/ct_shadow.c). The port cites the ROM where it ports it -- `C0/881E`, `$C2:8000`, `CD/04B5-04C2`
in its comments -- so a routine the cartridge calls and no line of src/ names is a place the port has no counterpart
for, or one it models without saying where: where a difference from the cartridge may still hide. (The idea: a recomp's
function map that must cover every byte the program runs -- akitaonrails.com, 2026-12-01.)
A routine is NAMED when a citation falls inside it: at its entry or after it, before the next routine the run entered in
that bank (at most $400 bytes on). Routines entered only by an interrupt or a JMP table are not in the census.
Per-leg results are kept in build/_romcov/<leg>.txt (rerun a leg by deleting its file); the report is
build/_romcov/report.txt:
    romcov: <legs> legs, <n> routines called (<calls> calls); <k> named in src/, <u> not named (<uc> calls)
then one line per routine not named, the most-called first: `<BB/AAAA> <calls> calls in <m> legs, first <leg>`.
"""
import os
import re
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
import playthrough as P  # noqa: E402

OUT = os.path.join(ROOT, 'build', '_romcov')
CT = os.path.join(ROOT, 'build', 'ct.exe')
CITE = re.compile(r'(?<![0-9A-Fa-f])\$?([C-F][0-9A-F]|7E|7F)[/:]([0-9A-F]{4})(?:\s*-\s*([0-9A-F]{4}))?(?![0-9A-Fa-f])')
CEN = re.compile(r'census ungraded ([0-9A-F]{2})/([0-9A-F]{4})\s+(\d+) calls')   # (a registered entry is ported)


def script_of(pad):
    return ','.join('%x:%d' % (b, q) for b, q in pad if q > 0)


def run_leg(legs, i):
    lg = legs[i]
    out = os.path.join(OUT, lg['name'] + '.txt')
    if os.path.exists(out):
        return lg['name'], 'kept'
    st = P.start_of(legs, i)
    if st == 'boot':
        return lg['name'], 'skipped (power-on leg)'
    frames = sum(q for _, q in lg['pad'])
    btn = os.path.join(OUT, lg['name'] + '.btn')
    open(btn, 'w').write(script_of(lg['pad']) + '\n')
    env = dict(os.environ, CT_ORACLE_LOGICAL='1', SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy')
    r = subprocess.run([CT, '--shadow', '--frames', str(frames), '--loadstate', st, '--btnfile', btn, '--census', '1000000'],
                       cwd=ROOT, env=env, capture_output=True, text=True, errors='replace')
    lines = [l for l in (r.stdout + r.stderr).splitlines() if l.startswith('census') or CEN.search(l)]
    if not any(l.startswith('census:') for l in lines):
        return lg['name'], 'FAILED: ' + (r.stdout + r.stderr)[-300:].replace('\n', ' ')
    open(out + '.tmp', 'w').write('\n'.join(lines) + '\n')
    os.replace(out + '.tmp', out)
    return lg['name'], 'done'


BARE = re.compile(r'(?<![0-9A-Za-z_$/:])([0-9A-F]{4})(?:\s*-\s*([0-9A-F]{4}))?(?![0-9A-Za-z_])')


def citations():
    """Every ROM span the source names, as (lo, hi) with lo/hi = bank << 16 | addr: a citation `BB/AAAA`, a range
    `BB/AAAA-CCCC` (the whole span), and on the same line a bare `AAAA` or `AAAA-CCCC` after a banked citation, which
    takes that bank (`C0/9A0E ... 9A3D`), as do the next five lines' (`944B X+` under `C0/93E1`)."""
    spans = []
    for dp, _, fns in os.walk(os.path.join(ROOT, 'src')):
        for fn in fns:
            if not fn.endswith(('.c', '.h', '.cpp')):
                continue
            carry, carryLeft = None, 0                   # a banked citation's bank holds for the next 5 lines
            for line in open(os.path.join(dp, fn), encoding='utf-8', errors='replace'):
                bank, taken = None, []
                for m in CITE.finditer(line):
                    bk = int(m.group(1), 16); a = int(m.group(2), 16)
                    b = int(m.group(3), 16) if m.group(3) else a
                    spans.append(((bk << 16) | a, (bk << 16) | max(a, b)))
                    taken.append((m.start(), m.end()))
                    bank = bk if bank is None else bank
                if bank is not None:
                    carry, carryLeft = bank, 5
                elif carryLeft > 0:
                    bank = carry; carryLeft -= 1
                if bank is None:
                    continue
                for m in BARE.finditer(line):
                    if any(s <= m.start() < e for s, e in taken):
                        continue
                    a = int(m.group(1), 16); b = int(m.group(2), 16) if m.group(2) else a
                    spans.append(((bank << 16) | a, (bank << 16) | max(a, b)))
    return sorted(spans)


def report(legs):
    calls, nlegs, first = {}, {}, {}
    done = 0
    for lg in legs:
        p = os.path.join(OUT, lg['name'] + '.txt')
        if not os.path.exists(p):
            continue
        done += 1
        for l in open(p):
            m = CEN.search(l)
            if not m:
                continue
            k = (int(m.group(1), 16) << 16) | int(m.group(2), 16)
            calls[k] = calls.get(k, 0) + int(m.group(3)); nlegs[k] = nlegs.get(k, 0) + 1
            first.setdefault(k, lg['name'])
    cites = citations()
    import bisect
    pts = set()                                          # every address a span covers (a span of over $1000: its ends)
    for lo, hi in cites:
        pts.update(range(lo, hi + 1) if hi - lo <= 0x1000 else (lo, hi))
    cites = sorted(pts)
    ents = sorted(calls)
    named, unnamed = [], []
    for idx, e in enumerate(ents):
        nxt = ents[idx + 1] if idx + 1 < len(ents) and (ents[idx + 1] >> 16) == (e >> 16) else e + 0x400
        end = min(nxt, e + 0x400)
        j = bisect.bisect_left(cites, e)
        (named if j < len(cites) and cites[j] < end else unnamed).append(e)
    unnamed.sort(key=lambda e: (-calls[e], e))
    allc = sum(calls.values()); uc = sum(calls[e] for e in unnamed)
    head = 'romcov: %d legs, %d routines called (%d calls); %d named in src/, %d not named (%d calls)' % (
        done, len(ents), allc, len(named), len(unnamed), uc)
    with open(os.path.join(OUT, 'report.txt'), 'w') as f:
        f.write(head + '\n')
        for e in unnamed:
            f.write('%02X/%04X %d calls in %d legs, first %s\n' % (e >> 16, e & 0xFFFF, calls[e], nlegs[e], first[e]))
    print(head)
    print('  -> ' + os.path.join(OUT, 'report.txt'))


def main():
    args = sys.argv[1:]
    jobs = 4
    if '-j' in args:
        k = args.index('-j'); jobs = int(args[k + 1]); del args[k:k + 2]
    only_report = '--report-only' in args
    args = [a for a in args if a != '--report-only']
    os.makedirs(OUT, exist_ok=True)
    legs = P.route()
    idx = [P.find(legs, a) for a in args] if args else list(range(len(legs)))
    if not only_report:
        with ThreadPoolExecutor(jobs) as ex:
            for name, how in ex.map(lambda i: run_leg(legs, i), idx):
                print('romcov: %-40s %s' % (name, how), flush=True)
    report(legs)


if __name__ == '__main__':
    main()
