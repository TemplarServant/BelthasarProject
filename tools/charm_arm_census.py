#!/usr/bin/env python
"""Can a PHYSICAL hit reach the charm arm C1/D345 (`LDA $AE4D / AND #02 / BEQ / JSR C1/E9D5`)?

$AE4D on a physical is the staged 12-byte header's +7 (C1/EB0E `LDA $AEED / STA $AE4D`) with the stager's $B2CA OR-ed
in (the PC's C1/D629; the enemy's D85D-D871 only adds bit 5). The headers a physical can stage:
  * a PC's attack: CC/2583[charId] (C1/BFFF) -> the action record CC/1BEB + act * 11, its ids from +5 to the first
    with bit 7 -> the headers CC/213F + id * 12; $B2CA = record+1 bits 40 / 20 -> 20 / 10 (C1/D584-D5B0);
  * an enemy's: the action records CC/88CA (22 x 11) and, for `$AEE3 = 2`, CC/6FCA (255 x 11), their ids from +4 to the
    first with bit 7 -> the headers CC/89C6 / CC/7AC9 + id * 12; $B2CA = record+0 & 40 (D7EC-D7F9).
A header reaches C1/D2DE (the physical) when its kind (+0) is 03 (C1/D9D7's table). disasm/notes/battle_status_gate.md.

    python tools/charm_arm_census.py
"""
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
from ctlib import rom as _romlib  # noqa: E402  # the ROM through ctlib.rom: SHA-1 verified, a copier header stripped

ROM = _romlib.load(os.path.join(ROOT, 'Chrono_Trigger_USA_SNES.sfc'))


def ids(rec, first):
    out = []
    for b in rec[first:11]:
        if b & 0x80:
            break
        out.append(b)
    return out


def grade(label, headers, b2ca_bits):
    dmg = [(i, ROM[headers + i * 12 + 7]) for i in sorted(set(x for x in b2ca_bits))
           if ROM[headers + i * 12] == 0x03]
    arm1 = [i for i, f in dmg if (f | b2ca_bits[i]) & 0x02]
    arm2 = [i for i, f in dmg if (f | b2ca_bits[i]) & 0x04]
    print('charmarm: %s: %d headers, %d of kind 03 (C1/D2DE); $AE4D bit 1 (the charm arm D345): %d; bit 2 (the status '
          'rider D338): %d' % (label, len(b2ca_bits), len(dmg), len(arm1), len(arm2)))


def main():
    pc = {}
    for cid in range(7):
        act = ROM[0x0C2583 + cid]
        rec = ROM[0x0C1BEB + act * 11:0x0C1BEB + act * 11 + 11]
        extra = (0x20 if rec[1] & 0x40 else 0) | (0x10 if rec[1] & 0x20 else 0)
        for i in ids(rec, 5):
            pc[i] = pc.get(i, 0) | extra
    grade('PC attacks (CC/213F)', 0x0C213F, pc)
    for label, act, hdr, n in (('enemy attacks (CC/89C6)', 0x0C88CA, 0x0C89C6, 22),
                               ('enemy class 2 (CC/7AC9)', 0x0C6FCA, 0x0C7AC9, 255)):
        en = {}
        for a in range(n):
            rec = ROM[act + a * 11:act + a * 11 + 11]
            for i in ids(rec, 4):
                en[i] = en.get(i, 0) | (rec[0] & 0x40)
        grade(label, hdr, en)


if __name__ == '__main__':
    main()
