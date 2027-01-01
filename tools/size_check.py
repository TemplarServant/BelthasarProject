#!/usr/bin/env python3
r"""How long the engine's functions are and how much state its files share, as a ratchet (docs/DECOUPLING_PLAN.md, step 1).

Read from the sources, no build. Two rules:
  - a function has at most 300 lines, from its name to its closing brace. The instruction sets -- one `switch`, a case an
    op -- are named in SETS with the reason; the tests' own long ones are in tools/size_baseline.json and may only shrink.
  - a header declares no more variables (`extern`) than it did: a value another file needs is handed over, or asked for.

    python tools/size_check.py            the check
    python tools/size_check.py --list     every function over 200 lines, and the headers with the most variables
    python tools/size_check.py --update   write a lower baseline (it refuses a rise)
"""
import json
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import layer_check   # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BASELINE = os.path.join(ROOT, 'tools', 'size_baseline.json')
LIMIT = 300
SETS = {
    'src/core/room/ct_vm.c step': "the room's event script",
    'src/core/world/world.c obRun': "the overworld objects' script",
    'src/core/battle/battle_ai.c aiCond': "the conditions of the enemies' script",
    'src/core/battle/battle_fx_ops.c battleFleeProgOp': "the fight's background programs",
    'src/sound/driver.c event': "the songs' commands",
}
HEAD = re.compile(r'^(?![ \t#}/])(?!typedef|struct \w+ \{|enum|union)[\w \t\*&:<>,\[\]"]*?([A-Za-z_]\w*)\s*\(', re.M)


def functions(text):
    """(name, lines) of every function of a source: a name at the margin, its parameters, and a body."""
    src = layer_check.strip_strings(layer_check.strip_comments(text))
    src = re.sub(r'^[ \t]*#(?:[^\n]*\\\n)*[^\n]*', lambda m: '\n' * m.group(0).count('\n'), src, flags=re.M)
    out, at = [], 0
    while True:
        m = HEAD.search(src, at)
        if not m:
            return out
        end = layer_check.closing(src, m.end() - 1)
        if end < 0:
            at = m.end()
            continue
        body = re.compile(r'\)\s*(?:const\s*)?\{').match(src, end)
        if not body:
            at = end
            continue
        margin = re.compile(r'^\}|\}[ \t]*$', re.M)          # a body ends at the margin; one on its own line, at the line's end
        line = src.find('\n', body.end())
        one = margin.search(src, body.end() - 1, line if line > 0 else len(src))
        last = one if one and src.count('{', body.start(), one.end()) == src.count('}', body.start(), one.end()) \
            else re.compile(r'^\}', re.M).search(src, body.end())
        close = last.end() if last else len(src)
        out.append((m.group(1), src.count('\n', m.start(), close) + 1))
        at = close


def shared(text):
    """How many variables a header declares for the others: the names of its `extern` lines that are not functions."""
    src = layer_check.strip_strings(layer_check.strip_comments(text))
    return sum(1 + re.sub(r'\[[^\]]*\]', '', m.group(1)).count(',') for m in re.finditer(r'^\s*extern\s+([^;(){]*);', src, re.M))


def measure():
    long_ones, heads = {}, {}
    for p in layer_check.sources():
        rel = os.path.relpath(p, ROOT).replace(os.sep, '/')
        text = open(p, encoding='utf-8', errors='replace').read()
        if rel.endswith('.h'):
            n = shared(text)
            if n:
                heads[rel] = n
            continue
        for name, lines in functions(text):
            if lines > 200:
                long_ones[rel + ' ' + name] = lines
    return long_ones, heads


def main():
    long_ones, heads = measure()
    base = json.load(open(BASELINE)) if os.path.exists(BASELINE) else None
    over = {k: n for k, n in long_ones.items() if n > LIMIT and k not in SETS}
    print('size-check: %d functions over 200 lines, %d over %d, of them %d instruction sets; %d variables shared by %d headers'
          % (len(long_ones), sum(n > LIMIT for n in long_ones.values()), LIMIT, sum(k in long_ones for k in SETS),
             sum(heads.values()), len(heads)))
    if '--list' in sys.argv:
        for k, n in sorted(long_ones.items(), key=lambda x: -x[1]):
            print('  function %5d %s%s' % (n, k, ' (%s)' % SETS[k] if k in SETS else ''))
        for k, n in sorted(heads.items(), key=lambda x: -x[1])[:25]:
            print('  header   %5d %s' % (n, k))
    now = {'functions': over, 'headers': heads}
    fails = []
    if base:
        for k, n in over.items():
            if n > base['functions'].get(k, 0):
                fails.append('%s has %d lines, at most %d: divide it into named steps' % (k, n, max(LIMIT, base['functions'].get(k, 0))))
        for k, n in heads.items():
            if n > base['headers'].get(k, 0):
                fails.append('%s declares %d variables, baseline %d: hand the value over instead' % (k, n, base['headers'].get(k, 0)))
        for k in sorted(set(SETS) - set(long_ones)):
            fails.append('%s is not there or not long any more: take it out of SETS' % k)
    for m in fails:
        print('size-check: FAIL ' + m)
    if '--update' in sys.argv and not fails:
        with open(BASELINE, 'w', newline='\n') as f:
            json.dump(now, f, indent=1, sort_keys=True)
            f.write('\n')
        print('size-check: baseline written')
        return 0
    print('size-check: ratchet ' + ('FAIL' if fails or not base else 'OK'))
    return 1 if fails or not base else 0


if __name__ == '__main__':
    sys.exit(main())
