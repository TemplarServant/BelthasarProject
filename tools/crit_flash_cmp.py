#!/usr/bin/env python3
r"""Crono's crit flash: the live CGRAM page, port against the rule's cartridge (disasm/notes/battle_crit_flash.md).

    python tools/crit_flash_cmp.py [--verbose]

The two whole-screen white washes of Crono's crit are not a render effect: the crit's effect track (role 8, CE/0400)
posts `80 12 A0` and then `80 12 A8` (C1/621B -> CD/001B -> CD/003E -> D1/F67A -> D1/F74D). Each stages two palette
records at $CCC1/$CCCD, the NMI's CD/0C48 moves them to records 8/9 ($7E:0580), and FD/E39C walks them, writing the
live page $7E:2200 (what the NMI uploads to CGRAM) from the base page $7E:2000.

The scenario is battle-pc-crit-vs-logical-oracle's: the cartridge under the rule (CT_ORACLE_LOGICAL=1 +
CT_ORACLE_VIRTUAL_BEAM=1) from saves/battle_re/bat3crit.state, A pressed 8 of every 16 frames. The port is
forest_pre.raw.wram on scene 19 with CT_BATTLE_CRITRATE=255. They are different fights, so each side is aligned on its
own $A013 rise (the crit's dispatch), and the page is compared at the same frame after it. Only the palettes the
records touch are graded here: the BG palettes, words 0-127 ($2200-$22FF). The OBJ half carries the hurt flash
(op 0x69's palette 4) of a victim placed elsewhere, which this tool does not grade.

Outside the wash the two pages differ only by the forest's own colour animation (words 17-19, the location's records
0-5), whose phase the two different fights do not share; so the page is graded on the frames a record 8/9 runs.

Lines:
  critflash: cartridge rise f<N>, port rise f<M>
  critflash: records 8/9 rel 0-<K>: <n> / <K+1> frames identical
  critflash: records live rel <runs> cartridge|port
  critflash: wash at rel <r>: BG words <first>-<last> (<n> words) cartridge, ... port
  critflash: BG page on the cartridge's <n> live frames: <m> / <n> identical
"""
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def exe(name):
    p = os.path.join(ROOT, 'build', name + '.exe')
    return p if os.path.exists(p) else os.path.join(ROOT, 'build', name)


STATE = 'saves/battle_re/bat3crit.state'
SEED = 'saves/battle_re/forest_pre.raw.wram'
SPAN = 200                                           # rel frames graded (the crit's span is A + 146, 176-179)


def runs(fs):
    out = []
    for f in sorted(fs):
        if out and f == out[-1][1] + 1:
            out[-1][1] = f
        else:
            out.append([f, f])
    return ','.join('%d' % a if a == b else '%d-%d' % (a, b) for a, b in out) or '-'


def oracle():
    env = dict(os.environ, CT_ORACLE_LOGICAL='1', CT_ORACLE_VIRTUAL_BEAM='1')
    r = subprocess.run([exe('ct'), '--monitor', '7EA013:1,7EA014:1,7E0580:24,7E2200:256',
                        '--from', STATE, '--input', ','.join(['100:8,0:8'] * 16), '--frames', '260'],
                       env=env, capture_output=True, text=True, errors='replace', cwd=ROOT)
    rows = {}
    for l in r.stdout.splitlines():
        m = re.match(r'\s*f(\d+)\s', l)
        v = dict(re.findall(r'7E([0-9A-F]{4})=([0-9A-F]+)', l))
        if m and len(v) == 4:
            rows[int(m.group(1))] = dict(a013=int(v['A013'], 16), a014=int(v['A014'], 16),
                                         rec=bytes.fromhex(v['0580']), page=bytes.fromhex(v['2200']))
    return rows


def port():
    env = dict(os.environ, CT_BATTLE_TRACE='1', CT_NOPACE='1', SDL_AUDIODRIVER='dummy', SDL_VIDEODRIVER='dummy',
               CT_BATTLE_SCRIPT='n:20,a:1,n:3,a:1,n:400', CT_BATTLE_DEBUGEND='400', CT_BATTLE_CRITRATE='255',
               CT_BATTLE_MEMMON='A013:1,A014:1,0580:18,2200:100')
    r = subprocess.run([exe('Belthasar'), '--assets', 'ct_assets.dat', '--scene', '19', '--battletest', SEED],
                       env=env, capture_output=True, text=True, errors='replace', cwd=ROOT)
    rows, last = {}, None
    for l in r.stderr.splitlines():
        m = re.match(r'memmon f(\d+) ', l)
        if not m:
            continue
        v = dict(re.findall(r'\b([0-9A-F]{4})=([0-9A-F]+)\*?', l))
        if len(v) != 4:
            continue
        f = int(m.group(1))
        cur = dict(a013=int(v['A013'], 16), a014=int(v['A014'], 16),
                   rec=bytes.fromhex(v['0580']), page=bytes.fromhex(v['2200']))
        if last is not None:                         # memmon prints on change only: fill the frames between
            for g in range(last[0] + 1, f):
                rows[g] = last[1]
        rows[f] = cur
        last = (f, cur)
    if last is not None:
        for g in range(last[0] + 1, last[0] + SPAN + 300):
            rows.setdefault(g, last[1])
    return rows


def rise(rows):
    fs = sorted(rows)
    for a, b in zip(fs, fs[1:]):
        if rows[b]['a013'] and not rows[a]['a013'] and rows[b]['a014'] == 0:
            return b
    return None


def live(rows, r0):
    """rel frames on which record 8 or 9 ($0580 / $058C) runs: mode byte 4x, FD/E82C's fade toward white."""
    return [k for k in range(SPAN + 1) if r0 + k in rows
            and ((rows[r0 + k]['rec'][0] & 0xF0) == 0x40 or (rows[r0 + k]['rec'][12] & 0xF0) == 0x40)]


def footprint(rows, r0, k):
    """the BG words (0-127) the wash changed at rel k against the page at the rise"""
    a, b = rows[r0]['page'], rows[r0 + k]['page']
    return [i // 2 for i in range(0, 256, 2) if a[i:i + 2] != b[i:i + 2]]


def span(ws):
    return '%02X-%02X (%d words)' % (ws[0], ws[-1], len(ws)) if ws else 'none'


def main():
    verbose = '--verbose' in sys.argv
    o, p = oracle(), port()
    ro, rp = rise(o), rise(p)
    if ro is None or rp is None:
        print('critflash: no crit rise (cartridge %s, port %s)' % (ro, rp))
        return 1
    print('critflash: cartridge rise f%d, port rise f%d' % (ro, rp))
    ks = [k for k in range(SPAN + 1) if ro + k in o and rp + k in p]
    same = [k for k in ks if o[ro + k]['rec'] == p[rp + k]['rec']]
    print('critflash: records 8/9 rel 0-%d: %d / %d frames identical' % (SPAN, len(same), SPAN + 1))
    lo, lp = live(o, ro), live(p, rp)
    print('critflash: records live rel %s cartridge' % runs(lo))
    print('critflash: records live rel %s port' % runs(lp))
    if lo:
        k0 = lo[0]
        print('critflash: wash at rel %d: BG words %s cartridge, %s port' % (
            k0, span(footprint(o, ro, k0)), span(footprint(p, rp, k0)) if rp + k0 in p else 'none'))
    ident = [k for k in lo if rp + k in p and o[ro + k]['page'] == p[rp + k]['page']]
    print('critflash: BG page on the cartridge\'s %d live frames: %d / %d identical' % (len(lo), len(ident), len(lo)))
    if verbose:
        for k in ks:
            if o[ro + k]['rec'] != p[rp + k]['rec'] or k in lo:
                print('  rel %3d rec cart %s port %s page %s' % (k, o[ro + k]['rec'].hex(), p[rp + k]['rec'].hex(),
                      'same' if o[ro + k]['page'] == p[rp + k]['page'] else 'DIFF'))
    return 0


if __name__ == '__main__':
    sys.exit(main())
