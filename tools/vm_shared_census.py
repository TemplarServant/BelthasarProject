#!/usr/bin/env python3
r"""How many field-script opcodes the graded runner and the live VM run through ONE body.

    python tools/vm_shared_census.py [--list]

`src/core/room/vm_runner.c`'s CtFieldRunnerOne is the runner `ct.exe --sweepops` micro-executes against the ROM; the game runs
`src/core/room/ct_vm.c`'s step() and its init pass. An opcode is SHARED when its arm in CtFieldRunnerOne is a call to a
`CtVm...` body that ct_vm.c calls too (then what is graded is what runs); otherwise the live VM has its own arm
(or none) and the count is PRIVATE. Read from the two sources, no build needed. Prints

    vm-shared-census: <n> opcodes in the graded runner: <s> shared with the live VM, <p> private

and then what is still double around the instructions, over src/core/room:

    vm-shared-census: <d> functions dispatch an instruction, <l> loop over them, <w> write an object's place in its script
    vm-shared-census: uses of the second copies: <s> of the scheduler's rows, <c> of the script
    vm-shared-census: ratchet OK

A dispatcher is a function that calls eight of the instruction families or more; a loop over them is a for or a while with one
of those called in it, or the dispatcher's own. The copies are CtScene's st[] and its raw / body / rawLen. None of the five may
rise over LIMIT; a slice that lowers one lowers its number here. --list adds the private opcodes and the functions counted.
docs/ROADMAP.md F11: the private count only goes down (check vm-shared-census-ratchet).
"""
import os
import re
import sys

import src_tree
from layer_check import closing, strip_comments, strip_strings

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


LIMIT = {'dispatch': 4, 'loop': 6, 'place': 15, 'rows': 53, 'script': 71}


def functions(text):
    """{name: body} of a source's functions, comments and strings out: a body ends at its line's end or at a brace in column 0."""
    text = strip_strings(strip_comments(text))
    out = {}
    for m in re.finditer(r'(?m)^[A-Za-z_][^;{}()#]*?\b(\w+)\([^;{}]*\)\s*\{', text):
        line = text[m.end():text.find('\n', m.end())].rstrip()
        out[m.group(1)] = line[:-1] if line.endswith('}') else text[m.end():text.find('\n}', m.end())]
    return out


def around():
    """{measure: the places counted} of the script machine around its instructions (the module's text says what each is)."""
    fn = {}
    for f in src_tree.files(ROOT, ('.c',)):
        if f.startswith('src/core/room/'):
            for name, body in functions(open(os.path.join(ROOT, f), encoding='utf-8', errors='replace').read()).items():
                fn[os.path.basename(f) + ' ' + name] = body
    out = {k: [] for k in LIMIT}
    for who, body in fn.items():
        if len(set(re.findall(r'\b(CtVm\w+Family|vmSharedOp)\(', body))) >= 8:
            out['dispatch'].append(who)
    calls = re.compile(r'(?<![\w.>])(?:%s)\(' % '|'.join(w.split()[1] for w in out['dispatch']))
    for who, body in fn.items():
        for m in re.finditer(r'\b(?:for|while)\s*\(', body):
            rest = body[closing(body, m.end() - 1) + 1:].lstrip()
            inside = rest[:closing(rest, 0) + 1] if rest.startswith('{') else rest[:rest.find(';') + 1]
            if calls.search(inside) or (who in out['dispatch'] and len(re.findall(r'\bCtVm\w+\(', inside)) >= 8):
                out['loop'].append(who)
                break
        if re.search(r'\[[^\[\]]*\bFV_OBJ_IP\b(?! \+ 1)[^\[\]]*\]\s*=(?!=)|\bsetRam(?:8|16)\([^;]*?\bFV_OBJ_IP\b(?! \+ 1)', body):
            out['place'].append(who)
        out['rows'] += [who] * len(re.findall(r'->st\b', body))
        out['script'] += [who] * len(re.findall(r'->(?:raw|body|rawLen)\b', body))
    return out


def body_of(src, head):
    i = src.index(head)
    k = src.index('{', i) + 1
    d = 1
    while d:
        d += src[k] == '{'
        d -= src[k] == '}'
        k += 1
    return src[i:k]


def main():
    mv = src_tree.numbered(open(os.path.join(ROOT, src_tree.find('vm_runner.c'))).read())
    # the live VM is ct_vm.c and the ct_vm_*.c files split out of it (D8)
    vm = ''.join(open(os.path.join(ROOT, f)).read() for f in [src_tree.find('ct_vm.c')] +
                 [f for f in src_tree.files(ROOT, ('.c',)) if os.path.basename(f).startswith('ct_vm_')])
    live = set(re.findall(r'\b(CtVm\w+)\(', vm))
    run = body_of(mv, 'int CtFieldRunnerOne(')
    run = run[run.index('switch (op) {'):]
    # comments out: a comment between two case labels would otherwise split one arm into several (C0/554B's ten labels)
    run = re.sub(r'/\*.*?\*/', ' ', run, flags=re.S)
    run = re.sub(r'//[^\n]*', '', run)
    # the main switch's arms: a run of `case 0xNN:` labels, then the arm's text up to the next label run at the same depth
    depth, arms, cur, i = 0, [], None, 0
    lab = re.compile(r'case 0x([0-9A-Fa-f]{2})\s*:')
    pos = run.index('{') + 1
    depth = 1
    while pos < len(run) and depth > 0:
        c = run[pos]
        if c == '{':
            depth += 1
        elif c == '}':
            depth -= 1
        elif depth == 1:
            m = lab.match(run, pos)
            if m:
                if cur is None or cur[1].strip():
                    cur = [[], '']
                    arms.append(cur)
                cur[0].append(int(m.group(1), 16))
                pos = m.end()
                continue
        if cur is not None:
            cur[1] += c
        pos += 1
    shared, private = set(), set()
    for ops, text in arms:
        called = set(re.findall(r'\b(CtVm\w+)\(', text))
        (shared if called & live else private).update(ops)
    private -= shared
    n = len(shared | private)
    print('vm-shared-census: %d opcodes in the graded runner: %d shared with the live VM, %d private'
          % (n, len(shared), len(private)))
    if '--list' in sys.argv:
        print('vm-shared-census: private: ' + ' '.join('%02X' % o for o in sorted(private)))
    got = around()
    print('vm-shared-census: %d functions dispatch an instruction, %d loop over them, %d write an object\'s place in its script'
          % tuple(len(got[k]) for k in ('dispatch', 'loop', 'place')))
    print('vm-shared-census: uses of the second copies: %d of the scheduler\'s rows, %d of the script' % (len(got['rows']), len(got['script'])))
    if '--list' in sys.argv:
        for k, v in got.items():
            print('vm-shared-census: %s: %s' % (k, ', '.join('%s%s' % (w, ' x%d' % v.count(w) if v.count(w) > 1 else '') for w in sorted(set(v)))))
    up = ['%s %d, limit %d' % (k, len(v), LIMIT[k]) for k, v in got.items() if len(v) > LIMIT[k]]
    print('vm-shared-census: ratchet ' + ('FAIL: ' + '; '.join(up) if up else 'OK'))
    return 1 if up else 0


if __name__ == '__main__':
    sys.exit(main())
