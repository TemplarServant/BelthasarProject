#!/usr/bin/env python3
"""load_any_slot.py -- what the Load screen's list loads from a slot no save was ever in, against the cartridge.

    python tools/load_any_slot.py [CASE ...]

A and a direction on one frame pick the next row whatever it holds (disasm/notes/boot_loader.md sec. 5), from the list and from New
Game +'s question. Each case is a battery whose picked slot is filled with one byte, or is a sound save standing on a word that is
no place's, and one run of tools/boot_loader_cmp.py over it, the port without the ROM file. Compared: the battery always; the memory after
the pick, but where the cartridge is lost; every picture of the place, but after New Game +'s question, which stops before Battle Mode. `reset`: L + R + Select + Start pressed there. Two cases run at a time.
"""
import os
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import vwf_cost_proto  # noqa: E402  (slot_sum: FF/FBE7's checksum)

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRM = os.path.join(ROOT, 'saves', 'public', 'fantasyanime', 'ctsave05-prehistoric.srm')
LIST, ASK = ['a+d'], ['d', 'r', 'u', 'a+d', 'n', 'n', 'a+d']
RESET = ['n'] * 10 + ['z+n'] + ['n'] * 26

CASES = {'never written, FF': (LIST, 0xFF), 'all 00': (LIST, 0x00), 'all 60': (LIST, 0x60)}
CASES.update({'New Game + from %02X' % v: (ASK, v) for v in (0xFF, 0x00, 0x60)})
CASES.update({'$0100 = %04X' % w: (LIST, w) for w in (0x03F1, 0x01F9, 0x81F0, 0x81FE, 0x81FF, 0xFE12)})
CASES.update({'reset, FF': (LIST + RESET, 0xFF), 'reset, all 60': (LIST + RESET, 0x60), 'reset, $0100 = 81F0': (LIST + RESET, 0x81F0)})


def battery(case, walk, what):
    """The hand's row is a sound save; the row under it is the case's. New Game +'s question opens on the first save."""
    slot = 1 if walk[:4] == ASK[:4] else 2
    with open(SRM, 'rb') as fh:
        d = bytearray(fh.read())
    b = slot * 0xA00
    if '$' in case:
        d[b + 0x5F3:b + 0x5F5] = what.to_bytes(2, 'little')
        d[0x1FF0 + 2 * slot:0x1FF2 + 2 * slot] = vwf_cost_proto.slot_sum(bytes(d), slot).to_bytes(2, 'little')
    else:
        d[b:b + 0xA00] = bytes([what]) * 0xA00
        for at in (0x1FF0 + 2 * slot, 0x1FF8 + 2 * slot):
            d[at:at + 2] = bytes([what, what])
    if slot == 2:
        d[0x1FE0] = 1
    else:
        d[0x1FE2] = 1
    tag = 'any-' + ''.join(c if c.isalnum() else '_' for c in case)
    out = os.path.join('build', '_bootldr', tag + '.srm')
    with open(os.path.join(ROOT, out), 'wb') as fh:
        fh.write(d)
    return out


def run(case):
    walk, what = CASES[case]
    ask = walk[:4] == ASK[:4]
    # (the question's pick is read before the Battle Mode screen, which the port's dump does not reach into)
    walk = walk + ['n'] * (2 if ask else 0 if 'z+n' in walk else 14)
    r = subprocess.run([sys.executable, os.path.join(ROOT, 'tools', 'boot_loader_cmp.py'), battery(case, walk, what), '--walk', ','.join(walk),
                        '--picked', '--loaded', '--no-rom'], cwd=ROOT, capture_output=True, text=True, errors='replace', timeout=600)
    said = {k: line.split(k + ': ', 1)[1] for line in r.stdout.splitlines() for k in ('picked', 'loaded', 'battery') if ' %s: ' % k in line}
    if len(said) < 3:
        return 'WRONG: ' + (r.stderr.strip().splitlines() or ['no measurement'])[-1]
    # the cartridge itself is lost on a word that is none of its eight worlds: its WRAM is what the copies left (boot_loader.md)
    lost = 'all 60' in case or '01F9' in case
    memory = '' if lost or 'reset' in case else said['picked'] + '; '
    return memory + said['loaded'] + '; battery: ' + said['battery'].split(',')[0]


def main():
    os.makedirs(os.path.join(ROOT, 'build', '_bootldr'), exist_ok=True)
    names = [c for c in CASES if not sys.argv[1:] or any(a in c for a in sys.argv[1:])]
    with ThreadPoolExecutor(2) as ex:
        for case, said in zip(names, ex.map(run, names)):
            print('load-any-slot: %s: %s' % (case, said), flush=True)


if __name__ == '__main__':
    sys.exit(main())
