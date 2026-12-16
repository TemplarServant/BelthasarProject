#!/usr/bin/env python
"""Who can post the sound commands $30-$3F (C7/071D, play song 0-15) and $71 (C7/0755, load an effect bank)?

A static census of the ROM's posters of $1E00 (disasm/notes/audio_commands.md sec. 14):
  1. every field location script's raw op EC (C0/3C98: `$1E00 = op1`), decoded from each function pointer;
  2. the battle animation script's computed command (C1/61A4 / C1/61D3: `$9895 - $60`), by the opcodes the
     dispatch table C1/7A6B sends to those two handlers;
  3. every `LDA #imm / STA $1E00` (and the world mailbox's `STA $1BE8`) in the code banks C0-C3, CD and FF.
Not counted statically (printed as such): the world VM's op 4B (C2/191F, four bytes from the script) and the $C3
sequence op 6 (C3/0BD4), whose scripts this tool does not decode.

    python tools/audio_cmd_census.py
"""
import os, re, sys
from collections import Counter

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
from ctlib import script as cs            # noqa: E402
import dialogue_refs_check as D           # noqa: E402
from ctlib import rom as _romlib          # noqa: E402  # the ROM through ctlib.rom: SHA-1 verified, a copier header stripped

ROM = _romlib.load(os.path.join(ROOT, 'Chrono_Trigger_USA_SNES.sfc'))


def target(c):
    return (0x30 <= c < 0x40) or c == 0x71


def field_scripts():
    cnt, done = Counter(), set()
    for scene in range(512):
        try:
            objs, body, si = cs.load(ROM, scene)
        except Exception:
            continue
        if not objs or si in done:
            continue
        done.add(si)
        starts = sorted(set(p for ob in objs for p in ob if 0 <= p < len(body)))
        for o, (op, ln) in D.script_ops(body, starts).items():
            if op == 0xEC and o + 1 < len(body):
                cnt[body[o + 1]] += 1
    return len(done), cnt


def battle_ops():
    out = []
    for op in range(256):                 # JSR ($7A6B,X), X = op * 2 (C1/4CD4)
        h = ROM[0x17A6B + op * 2] | (ROM[0x17A6B + op * 2 + 1] << 8)
        if h == 0x619E:
            out.append(op - 0x78 + 0x18)  # C1/61A4 SEC / LDA $9895 / SBC #78 / CLC / ADC #18
        elif h == 0x61C1:
            out.append(op - 0x7A + 0x18)  # C1/61D3 SBC #7A
    return out


def constant_posts():
    cnt, other = Counter(), []
    banks = (0x00, 0x01, 0x02, 0x03, 0x0D, 0x3F)
    for pat in (rb'\x8D\x00\x1E', rb'\x8D\xE8\x1B'):
        for m in re.finditer(pat, ROM):
            a = m.start()
            if (a >> 16) not in banks:
                continue
            if ROM[a - 2] == 0xA9:
                cnt[ROM[a - 1]] += 1
            elif ROM[a - 3] == 0xA9:
                cnt[ROM[a - 2]] += 1          # LDA #imm16 (M = 16): the low byte goes to $1E00
            else:
                other.append('%02X/%04X' % (0xC0 + (a >> 16), a & 0xFFFF))
    return cnt, other


def main():
    n, ec = field_scripts()
    hits = sum(v for k, v in ec.items() if target(k))
    print('audiocensus: field op EC in %d location scripts: %d posts, commands %s; $30-$3F/$71: %d'
          % (n, sum(ec.values()), ' '.join('%02X' % k for k in sorted(ec)), hits))
    b = battle_ops()
    print('audiocensus: battle C1/61A4 / C1/61D3 by the opcode table: commands %s; $30-$3F/$71: %d'
          % (' '.join('%02X' % c for c in sorted(set(b))), sum(1 for c in b if target(c))))
    cnt, other = constant_posts()
    print('audiocensus: constant posts in C0-C3/CD/FF: %d, commands %s; $30-$3F/$71: %d'
          % (sum(cnt.values()), ' '.join('%02X' % k for k in sorted(cnt)), sum(v for k, v in cnt.items() if target(k))))
    print('audiocensus: computed stores (traced in audio_commands.md sec. 14): %s' % ' '.join(other))
    print('audiocensus: not counted statically: world op 4B (C2/191F) and the $C3 sequences\' op 6 (C3/0BD4)')


if __name__ == '__main__':
    main()
