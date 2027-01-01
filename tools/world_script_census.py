#!/usr/bin/env python3
r"""Every instruction the eight worlds' event scripts can reach, against what the port's object VM runs.

    python tools/world_script_census.py [-v]

The worlds' scripts (C6:FFE0's packets, run at $7F:0400 by C2/0F67) are walked by control flow from their first op: both
arms of every branch, every gosub, jump, spawned child (ops 08, 09, 43) and the bank C2 scripts those name. Each op is then
looked for in the source: an op needs a `case` in obRun (src/core/world/world.c), an op 34 its C2 native in obNative
(src/core/world/world_vehicle.c) or CtWorldMapNative (src/core/world/world_map.c), an op 4E its far target in CtWorldObjOp4E (src/core/world/world.c). At run time a missing `case` parks the
object for ever and a missing routine is stepped over with a line on stderr -- either can stop the story
(disasm/notes/black_omen_after_zeal.md) and neither shows unless something plays that script.

    world-scripts: world <w> <n> instructions, missing <none | what x sites>
    world-scripts: <n> instructions, <k> op(s) with no case, <a> C2 native(s) and <b> far target(s) missing

-v adds the sites ($7F address and the chain of spawns that leads there) and each world's exits.
"""
import os
import re
import sys

import src_tree

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path[:0] = [os.path.join(ROOT, 'tools'), os.path.join(ROOT, 'assets')]
from ctlib import rom as romlib  # noqa: E402
from lz import lz_decompress  # noqa: E402

BASE = 0x400
# op: its length, each handler's own `LDA #nnnn / RTS` (the table C2:0F91)
LENGTH = {0x00: 1, 0x01: 2, 0x02: 2, 0x03: 10, 0x04: 6, 0x05: 5, 0x07: 5, 0x08: 4, 0x09: 4, 0x0A: 2, 0x0B: 2, 0x0C: 2,
          0x0D: 3, 0x0E: 3, 0x0F: 3, 0x10: 3, 0x11: 3, 0x12: 3, 0x13: 4, 0x14: 4, 0x15: 4, 0x16: 4, 0x17: 4, 0x18: 3,
          0x19: 5, 0x1A: 3, 0x1B: 3, 0x1C: 3, 0x1D: 3, 0x1E: 4, 0x1F: 4, 0x20: 4, 0x21: 4, 0x22: 4, 0x23: 4, 0x24: 5,
          0x25: 5, 0x26: 5, 0x27: 5, 0x28: 2, 0x29: 2, 0x2A: 3, 0x2B: 3, 0x2C: 5, 0x2D: 2, 0x2E: 5, 0x2F: 5, 0x30: 2,
          0x31: 2, 0x32: 2, 0x33: 8, 0x34: 3, 0x35: 3, 0x36: 3, 0x37: 1, 0x38: 2, 0x39: 2, 0x3B: 3, 0x3C: 3, 0x3D: 2,
          0x3E: 2, 0x3F: 5, 0x40: 5, 0x43: 4, 0x44: 3, 0x45: 3, 0x46: 3, 0x47: 3, 0x48: 4, 0x49: 4, 0x4A: 2, 0x4B: 5,
          0x4C: 5, 0x4D: 5, 0x4E: 4, 0x4F: 9, 0x51: 3, 0x52: 1}
# op: which operand byte is its signed displacement, from the op's own address
BRANCH = {0x1B: 2, 0x1C: 2, 0x1D: 2, 0x1E: 3, 0x1F: 3, 0x20: 3, 0x21: 3, 0x22: 3, 0x23: 3, 0x24: 4, 0x25: 4, 0x26: 4,
          0x27: 4, 0x4C: 4, 0x4D: 4}
SPAWN, SLOT, GOSUB, JUMP, ENDS = (0x09, 0x43), 0x08, 0x36, 0x1A, (0x37, 0x52, 0x05)


def source_has():
    """(ops with a case, C2 natives, far targets) the C source handles, comments and strings taken out."""
    def code(name):
        s = open(os.path.join(ROOT, src_tree.find(name)), encoding='utf8').read()
        return re.sub(r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\\n])*"', ' ', s, flags=re.S)

    def body(s, head):
        i = s.index(head)
        return s[i:s.index('\n}', i)]
    world, vehicle, wmap = code('world.c'), code('world_vehicle.c'), code('world_map.c')
    run = body(world, 'int obRun(')
    return ({int(x, 16) for x in re.findall(r'case 0x([0-9A-Fa-f]{2})\s*:', run)},
            {int(x, 16) for x in re.findall(r'addr == 0x([0-9A-Fa-f]{4})\b', body(vehicle, 'void obNative('))}
            | {int(x, 16) for x in re.findall(r'case 0x([0-9A-Fa-f]{4})\s*:', body(wmap, 'int CtWorldMapNative('))},
            {int(x, 16) for x in re.findall(r'case 0x(C[0-9A-Fa-f]{5})\s*:', world)})


def world_script(rom, w):
    word = lambda o: rom[o] | rom[o + 1] << 8
    index = rom[0x060000 + word(0x6FD00 + 2 * w) + 0x16]
    if index & 0x80:
        return b''
    e = 0x6FFE0 + 3 * index
    return bytes(lz_decompress(rom, (word(e) | rom[e + 2] << 16) & 0x3FFFFF))


def walk(rom, s):
    """{(bank, pc): (the op's bytes, the spawns that lead there)}, [(bank, pc, op) the walk cannot step over]."""
    seen, stuck, todo = {}, [], [(0x7F, BASE, ())]
    while todo:
        bank, pc, via = todo.pop()
        while (bank, pc) not in seen:
            if bank == 0x7F:
                if not BASE <= pc < BASE + len(s):
                    break                                      # past the packet: a last child's endless wait
                op, at = s, pc - BASE
            else:
                op, at = rom, (bank & 0x3F) << 16 | pc
            n = LENGTH.get(op[at])
            q = bytes(op[at:at + (n or 1)])
            seen[bank, pc] = (q, via)
            if n is None:
                stuck.append((bank, pc, q[0]))
                break
            here = via + ('%04X' % pc,)
            if q[0] in SPAWN:
                todo.append((q[3], q[1] | q[2] << 8, here))
            elif q[0] in (SLOT, GOSUB):
                todo.append((bank, q[1] | q[2] << 8, here))
            elif q[0] in BRANCH:
                d = q[BRANCH[q[0]]]
                todo.append((bank, (pc + d - (d & 0x80) * 2) & 0xFFFF, via))
            if q[0] == JUMP:
                pc = ((q[1] | q[2] << 8) + 1) & 0xFFFF         # C2/136A: the operand is the byte before
                continue
            if q[0] in ENDS:
                break
            pc = (pc + n) & 0xFFFF
    return seen, stuck


def main():
    verbose = '-v' in sys.argv[1:]
    rom = romlib.load(os.path.join(ROOT, 'Chrono_Trigger_USA_SNES.sfc'))
    cases, natives, fars = source_has()
    total, gone = 0, {'op': set(), 'native': set(), 'far': set()}
    for w in range(8):
        seen, stuck = walk(rom, world_script(rom, w))
        total += len(seen)
        miss = {}
        for (bank, pc), (q, via) in sorted(seen.items()):
            what = None
            if q[0] not in cases:
                what = ('op', q[0], 'op %02X' % q[0])
            elif q[0] == 0x34 and (q[1] | q[2] << 8) not in natives:
                what = ('native', q[1] | q[2] << 8, 'C2/%02X%02X' % (q[2], q[1]))
            elif q[0] == 0x4E and (q[1] | q[2] << 8 | q[3] << 16) not in fars:
                what = ('far', q[1] | q[2] << 8, '%02X/%02X%02X' % (q[3], q[2], q[1]))
            if what:
                gone[what[0]].add(what[1])
                miss.setdefault(what[2], []).append('%02X:%04X' % (bank, pc) + ('<' + '<'.join(via[::-1]) if via else ''))
        print('world-scripts: world %d %d instructions, missing %s' % (
            w, len(seen), ', '.join('%s x%d' % (k, len(v)) for k, v in sorted(miss.items())) or 'none'))
        for b, pc, op in stuck:
            print('world-scripts: world %d op %02X at %02X:%04X has no known length: not walked past' % (w, op, b, pc))
        if verbose:
            for k, v in sorted(miss.items()):
                print('    %-10s %s' % (k, ' '.join(v)))
            print('    exits      ' + ' '.join('%04X:%03X' % (pc, q[1] | (q[2] & 1) << 8)
                                               for (b, pc), (q, _) in sorted(seen.items()) if q[0] == 0x05))
    print('world-scripts: %d instructions, %d op(s) with no case, %d C2 native(s) and %d far target(s) missing' % (
        total, len(gone['op']), len(gone['native']), len(gone['far'])))


if __name__ == '__main__':
    main()
