#!/usr/bin/env python3
"""The PC turn's pending latch and command record, port against the rule's cartridge, frame for frame.

    python tools/battle_pending_latch_cmp.py

GATO's fight from saves/battle_re/gato_wait.state with Crono, Marle and Lucca (tools/battle_ab.py's harness): three
Atts confirmed back to back, then run to f1300. Compared on every frame: `$B186` (the handlers' bits), `$B188-$B18A`
(the pending latch, C1/8570-8585), the three 7-byte command records `$93EE..` (81 queued, 41 confirmed, 01 running,
00 done), the confirm FIFO `$99D4-$99D8`, the boxes `$A6D9-$A6DB`, the chooser `$95D5` and `$A013`.

One byte is left out: an Att record's +6. C1/162E stores no `$84` for Att, so the record takes the direct-page scratch
as it stood -- and nothing reads it: the record's +6 has one reader, C1/B6E8, behind `$93EF,X & 40` (an Item command,
which stored its own). `$84` is the engine's scratch (fifteen writers on this fixture), which the port does not keep
(disasm/notes/battle_menu_pass.md sec. 7).
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import battle_ab as ab  # noqa: E402

REGS = [(0xB186, 2), (0xB188, 3), (0x93EE, 21), (0xA013, 1), (0x99D4, 5), (0xA6D9, 3), (0x95D5, 1)]
DRIVE = [(640 + 12 * i, 'a', 2) for i in range(6)]
FIRST, LAST = 340, 1300


def row(r):
    out = []
    for a, n in REGS:
        v = r.get(a, '')
        if a == 0x93EE and len(v) == 42:                      # the Att records' +6: the scratch $84
            v = ''.join('..' if i % 7 == 6 else v[2 * i:2 * i + 2] for i in range(21))
        out.append(v)
    return ' '.join(out)


def main():
    os.chdir(ab.ROOT)
    regs, o, p, cth, pth, out = ab.run(ab.pokes_for([0, 1, 2]), DRIVE, LAST + 5, 'pending_latch', regs=REGS, raw=True)
    last, changes, bad = [None, None], 0, []
    prev = None
    for f in range(FIRST, LAST):
        for k, rows in enumerate((o, p)):
            if rows.get(f) is not None: last[k] = rows[f]
        if last[0] is None or last[1] is None: continue
        c, q = row(last[0]), row(last[1])
        if (c, q) != prev:
            changes += 1; prev = (c, q)
            if c != q: bad.append((f, c, q))
    if '-v' in sys.argv or bad:
        for f, c, q in bad[:12]: print('  f%d\n    cartridge %s\n    port      %s' % (f, c, q))
    seen = any(r.get(0xB188, '').startswith('81') for r in o.values()) and any(r.get(0x99D4, '').startswith('00') for r in o.values())
    print('pending latch: %d changes f%d-f%d, %d differ%s' % (changes, FIRST, LAST, len(bad),
                                                              '' if seen else ' (THE DRIVE CONFIRMED NOTHING)'))
    return 1 if bad or not seen else 0


if __name__ == '__main__':
    sys.exit(main())
