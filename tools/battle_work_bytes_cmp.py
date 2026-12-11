#!/usr/bin/env python3
r"""The battle's action work bytes, port against the rule's cartridge, every frame (docs/ROADMAP.md B4).

    python tools/battle_work_bytes_cmp.py [-jN]

Five actions on tools/battle_ab.py's staging (GATO's fight from saves/battle_re/gato_wait.state): Crono's attack, his
first tech, Marle's first tech (a heal), a Tonic, and an attack with Marle in the party. On both sides the action
record `$AE91-$AE99`, the damage word `$AD89-$AD8A`, the roles `$A014-$A01C` and `$A013` are read every frame (the
cartridge's `--monitor`, the port's CT_FIELD_MEMMON) and compared from frame 600 to the run's end:

    work-bytes: <action>: <n> frames compared, 0 differ
    work-bytes: <action>: <n> frames compared, <d> differ; <addr> x<count> first f<frame> cartridge=<hex> port=<hex> ...

`$AD89` is C1/DCAD's (DCEA `STA $AD89`, DCF0-DCF6 the 0 -> 1 floor) and C1/EBF8's (EC0C: a restore's negation stays in
it). Regression check battle-work-bytes-vs-rule-cartridge.
"""
import concurrent.futures as cf
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import battle_ab as ab  # noqa: E402

REGS = [(0xAE91, 9), (0xAD89, 2), (0xA014, 9), (0xA013, 1)]
ATTACK = [(ab.MENU_AT, 'a', 2), (ab.MENU_AT + 12, 'a', 2)]
CASES = [('crono-attack', lambda: ab.pokes_for([0]), ATTACK, 1300),
         ('crono-tech-0', lambda: ab.pokes_for([0]), ab.drive_tech(0), 1500),
         ('marle-heal', lambda: ab.pokes_for([1]), ab.drive_tech(0), 1500),
         ('tonic', lambda: ab.item_pokes(0xBD), ab.drive_item(0), 1400),
         ('attack-with-marle', lambda: ab.pokes_for([0, 1]), ATTACK, 1700)]


def one(case):
    name, pokes, drive, total = case
    r = ab.run(pokes(), drive, total, 'workbytes_' + name, regs=REGS, raw=True)
    o, p = r[1], r[2]
    co, cp, cnt, first = {}, {}, {}, {}
    for f in range(total):
        if o.get(f): co.update(o[f])
        if p.get(f): cp.update(p[f])
        if f < 600: continue
        for a in co:
            if co.get(a) != cp.get(a):
                cnt[a] = cnt.get(a, 0) + 1
                first.setdefault(a, (f, co[a], cp.get(a)))
    n = total - 600
    if len(co) != len(REGS) or len(cp) != len(REGS):
        return 'work-bytes: %s: a side printed no rows (cartridge %d regions, port %d)' % (name, len(co), len(cp))
    if not cnt:
        return 'work-bytes: %s: %d frames compared, 0 differ' % (name, n)
    return 'work-bytes: %s: %d frames compared, %d differ; %s' % (
        name, n, max(cnt.values()), ' '.join('%04X x%d first f%d cartridge=%s port=%s' % ((a, cnt[a]) + first[a])
                                             for a in sorted(cnt)))


def main():
    jobs = 2
    for a in sys.argv[1:]:
        if a.startswith('-j'): jobs = int(a[2:])
    with cf.ThreadPoolExecutor(max_workers=max(1, jobs)) as ex:
        for line in ex.map(one, CASES):
            print(line, flush=True)
    return 0


if __name__ == '__main__':
    sys.exit(main())
