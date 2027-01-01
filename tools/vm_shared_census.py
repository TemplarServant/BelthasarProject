#!/usr/bin/env python3
r"""How many field-script opcodes the graded runner and the live VM run through ONE body.

    python tools/vm_shared_census.py [--list]

`src/core/room/vm_runner.c`'s CtFieldRunnerOne is the runner `ct.exe --sweepops` micro-executes against the ROM; the game runs
`src/core/room/ct_vm.c`'s step() and its init pass. An opcode is SHARED when its arm in CtFieldRunnerOne is a call to a
`CtVm...` body that ct_vm.c calls too (then what is graded is what runs); otherwise the live VM has its own arm
(or none) and the count is PRIVATE. Read from the two sources, no build needed. Prints

    vm-shared-census: <n> opcodes in the graded runner: <s> shared with the live VM, <p> private

--list adds the private opcodes. docs/ROADMAP.md F11: the private count only goes down
(check vm-shared-census-ratchet).
"""
import os
import re
import sys

import src_tree

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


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


if __name__ == '__main__':
    main()
