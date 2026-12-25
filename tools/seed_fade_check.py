#!/usr/bin/env python3
r"""Is every state a check starts the port from told apart from the load's fade-in ramp?

    python tools/seed_fade_check.py            the verdict (the suite's check `seeds-inside-the-load-fade-say-so`)
    python tools/seed_fade_check.py --list     each state inside the ramp, with the checks that read it

The field load ends in a loop of its own, C0/2848 (C0/284D `INC $19 / JSR C0/00BF / JSR C0/EC60 / LDA $19 / CMP #$0F /
BMI`): the brightness `$0119` rises one a frame, and the scheduler runs in it. A state cut there holds the fact only in
the CPU's PC, which a WRAM seed (`--loadwram`) does not carry: the port then starts as if the load had ended, and its
colour cycles, its fades and its script are frames away from the cartridge's (disasm/notes/field_load_fade_in.md).
CT_SEED_LOADFADE=1 says it.

Nothing here is a list of names. The state answers: `$0119` in 01..0E and a field location (`$0100` < 1F0) make it a
suspect, and the cartridge decides -- the state's first frame stores `$0119` from C0:284F, or it does not (a script's own
slow fade passes through the same values: tools/playthrough.py seed_in_load_fade). A `.lakewram` is asked through the
state it was cut from, beside it; one that is a suspect and has no state beside it cannot be asked, and fails.

A check fails when it hands the port such a seed and neither its `env` has CT_SEED_LOADFADE=1 nor its tool asks the
same question itself (playthrough.load_fade_env / seed_in_load_fade). The seeds a check hands the port: the
`.lakewram` files in its `inputs`, its argv, its env and its tool's own text, and what follows `--loadwram`. A `.state` in
the ramp whose tool writes a `.lakewram` of its own is not judged (the tool may give the state to the cartridge only):
those are counted and named, and the count is pinned, so a new one is looked at.
"""
import json
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
from ctlib import lake  # noqa: E402
import input_provenance  # noqa: E402
import playthrough  # noqa: E402

ASKS = re.compile(r'\b(?:load_fade_env|seed_in_load_fade)\(')


def wram(path):
    if path.endswith('.lakewram'):
        return open(path, 'rb').read()[-0x20000:]
    return lake.wram(path)


def in_ramp(rel, seen={}):
    """True / False; None: a suspect the cartridge cannot be asked about (no state beside it)."""
    if rel not in seen:
        path = os.path.join(ROOT, rel)
        w = wram(path)
        if not 0 < w[0x119] < 0x0F or (w[0x100] | (w[0x101] << 8)) >= 0x1F0:
            seen[rel] = False
        else:
            st = path[:-len('.lakewram')] + '.state' if path.endswith('.lakewram') else path
            seen[rel] = playthrough.seed_in_load_fade(st, w) if os.path.exists(st) else None
    return seen[rel]


def main():
    listing = '--list' in sys.argv
    checks = json.load(open(os.path.join(ROOT, 'tools', 'regress_checks.json'), encoding='utf-8'))['checks']
    text, bad, absent, inside, said, unjudged = {}, [], set(), {}, 0, []
    read = set()
    for c in checks:
        argv = [str(a) for a in c.get('argv', [])]
        src = ''
        for a in argv:
            if a.startswith('tools/') and a.endswith('.py'):
                if a not in text:
                    p = os.path.join(ROOT, a)
                    text[a] = open(p, encoding='utf-8').read() if os.path.exists(p) else ''
                src += text[a]
        named = input_provenance.refs(c)
        own = {r + x for r in input_provenance.SAVE.findall(src) for x in ('', '.lakewram')}
        seeds = {r for r in named | own if r.endswith('.lakewram')}
        seeds |= {b for a, b in zip(argv, argv[1:]) if a == '--loadwram' and b.startswith('saves/')}
        states = {r for r in named if r.endswith('.state')} - {s[:-len('.lakewram')] + '.state' for s in seeds}
        absent |= {r for r in seeds & named if not os.path.exists(os.path.join(ROOT, r))}
        there = lambda rs: sorted(r for r in rs if os.path.exists(os.path.join(ROOT, r)))
        hit = []
        for r in there(seeds):
            read.add(r)
            k = in_ramp(r)
            if k is None:
                bad.append('%s starts the port from %s: `$0119` is mid-fade and no state beside it tells where' % (c['name'], r))
            elif k:
                hit.append(r)
        ok = (c.get('env') or {}).get('CT_SEED_LOADFADE') == '1' or bool(ASKS.search(src))
        for r in hit:
            inside.setdefault(r, []).append(c['name'])
            if not ok:
                bad.append('%s starts the port from %s, cut inside the load\'s ramp, without CT_SEED_LOADFADE=1' % (c['name'], r))
        said += bool(hit) and ok
        if '#lakewram' in src and not ASKS.search(src):
            unjudged += ['%s (%s)' % (c['name'], r) for r in there(states) if r.endswith('.state') and in_ramp(r)]
    if listing:
        for r in sorted(inside):
            print('%s: %s' % (r, ', '.join(sorted(inside[r]))))
    for b in bad:
        print('seed-fade: BAD ' + b)
    for u in unjudged:
        print('seed-fade: not judged: ' + u)
    if absent:
        print('seed-fade: %d seed(s) not here (python tools/fixtures.py make all): %s' % (len(absent), ' '.join(sorted(absent)[:4])))
    print('seed-fade: %d seed file(s) read, %d inside the load\'s ramp, %d check(s) start the port from them and say so, %d do not; '
          '%d not judged' % (len(read), len(inside), said, len(bad), len(unjudged)))
    return 1 if bad or absent else 0


if __name__ == '__main__':
    sys.exit(main())
