#!/usr/bin/env python3
r"""Every status icon of a fight, and each changing into another, against the rule's cartridge.

    python tools/status_icon_cmp.py [-v]

GATO's fight (saves/battle_re/gato_wait.state), left alone. From f600 on, every STEP frames, the status bytes of Crono and
Marle are written on both sides on the same frame (the cartridge's PEEK_POKE_AT, the port's CT_POKEWRAM_LIST): the seven
statuses whose handler puts a sprite over the head (C1/3216; the icon groups of CC/F6D4), Marle one ahead of Crono, so that the
two show different ones and each changes into the next. An enemy has none: C1/2F97, which turns a status into an icon state,
runs for the three seats alone (measured: GATO's block written the same way, $A441 + 6 stays FF). The port has
its OBJ VRAM image (CT_SEED_VRAM), so an icon's tiles and colours are its OAM entry's (src/field_bpieces_oam.c). Prints

    status-icon: f<a>-f<b>: <n> of <m> pictures are the cartridge's (and <n> of <m> after the last status); the OAM shows ...
    status-icon: port: icons from the OAM <s>, left the painter's <k>; unlike the painter's: px <a> rgb <b> pal <c> prio <d>

The first line's tiles are counted on the cartridge's own OAM (16x16 entries, names 1A0-1CE). -v names the frames that differ.
"""
import os
import re
import shutil
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import battle_picture_seq_cmp as seq  # noqa: E402
import playthrough as P  # noqa: E402

ROOT, STATE = seq.ROOT, os.path.join(seq.ROOT, 'saves', 'battle_re', 'gato_wait.state')
OUT = os.path.join(ROOT, 'build', '_status_icon')
# (the byte of a combatant's block $5E2D + $80 * cmb, the bit): CC/F77F's records with an icon group of their own
# The last (icon state 3, C1/30E1) also stores CC:F77B-F77E over two colours of the seat's palette row (C1/3107-313D), which the
# port does not do yet (battle_status_render.md): the pictures from its first write on are counted apart.
STATUS = [(0x1E, 0x80), (0x1E, 0x04), (0x1E, 0x02), (0x1E, 0x08), (0x1E, 0x01), (0x1E, 0x40), (0x21, 0x80)]
FIRST, STEP = 600, 40
APART = FIRST + STEP * (len(STATUS) - 2)                      # (Marle's last status)
A, B, LAG = 590, FIRST + STEP * len(STATUS), -1
CMBS = (0, 1)                                                 # Crono, Marle
PAD = [(0x100, 8), (0, B + 4 - 8)]


def pokes():
    out = []
    for i in range(len(STATUS)):
        p = []
        for c in CMBS:
            byte, bit = STATUS[min(i + c, len(STATUS) - 1)]
            p += ['%X=%02X' % (0x5E2D + 0x80 * c + b, bit if b == byte else 0) for b in (0x1E, 0x21)]
        out.append('%d:%s' % (FIRST + STEP * i, ','.join(p)))
    return ';'.join(out)


def port(d):
    sv = os.path.join(d, 'seed.raw')
    subprocess.run([P.CT, '--peek', STATE, sv, '--btnscript', '0:1'], cwd=ROOT, env=dict(P.RULE), capture_output=True)
    w = P.wram_of(STATE)
    lw = os.path.join(d, 'seed.lakewram')
    open(lw, 'wb').write(b'#lakewram\nRAM:131072:' + w)
    wf = os.path.join(d, 'walk.txt')
    open(wf, 'w').write(P.walkscript(PAD))
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', CT_AUDIO_LOCKSTEP='1',
               CT_AUDIO_SEEDSTATE=STATE, CT_WS_BATTLE_LEAD='1', CT_SEED_VRAM=sv + '.vram', CT_SEED_VRAM_KNOWN='1',
               CT_BATTLE_PIECES_SRCTRACE='1', CT_POKEWRAM_LIST=pokes(), CT_SHOTS=os.path.join(d, 'po'),
               CT_SHOTS_AT=','.join(str(f + LAG) for f in range(A, B + 1)), CT_SHOTS_EXIT='1', CT_SRAM_FRESH='1',
               CT_SRAM=os.path.join(d, 'port.srm'))
    r = subprocess.run([P.FIELD, '--assets', 'ct_assets.dat', '--scene', str((w[0x100] | w[0x101] << 8) & 0x1FF), '--loadwram', lw,
                        '--walkfile', wf], cwd=ROOT, env=env, capture_output=True, text=True, errors='replace')
    return r.stdout


def cart(d):
    env = dict(P.RULE, PEEK_POKE_AT=pokes(), PEEK_SHOTS=os.path.join(d, 'co'), PEEK_SHOTS_AT=','.join(str(f) for f in range(A, B + 1)))
    subprocess.run([P.CT, '--peek', STATE, os.path.join(d, 'co_end.raw'), '--frames', str(B + 4), '--btnscript', P.btnscript(PAD)],
                   cwd=ROOT, env=env, capture_output=True)


def oam(d):
    """{frame: the names of the icons on the picture}: the cartridge's OAM after every frame."""
    o = subprocess.run([P.CT, '--monitor', 'O0:544', '--from', STATE, '--btnscript', P.btnscript(PAD), '--frames', str(B + 1), '--diff'],
                       cwd=ROOT, env=dict(P.RULE, PEEK_POKE_AT=pokes()), capture_output=True, text=True, errors='replace').stdout
    seen, cur = {}, set()
    for ln in o.splitlines():
        m = re.match(r'\s*f(\d+)\s+F10000=([0-9A-F]+)', ln)
        if not m:
            continue
        q, f = bytes.fromhex(m.group(2)), int(m.group(1))
        cur = {q[4 * e + 2] | (q[4 * e + 3] & 1) << 8 for e in range(4, 128)
               if q[4 * e + 1] < 0xE0 and (q[0x200 + (e >> 2)] >> (2 * (e & 3))) & 2 and q[4 * e + 3] & 1 and 0xA0 <= q[4 * e + 2] < 0xCF}
        seen[f] = cur
    out, last = {}, set()
    for f in range(B + 1):
        last = seen.get(f, last)
        if f >= A:
            for n in last:
                out[n] = out.get(n, 0) + 1
    return out


def main():
    d = os.path.join(OUT, 'run%d' % os.getpid())
    os.makedirs(d, exist_ok=True)
    P.TMP = d
    try:
        log = port(d)
        cart(d)
        names = oam(d)
        same, bad = [0, 0], []
        for f in range(A, B + 1):
            cp, q = os.path.join(d, 'co_f%d.raw' % f), seq.port_rgb(os.path.join(d, 'po_f%d.raw' % (f + LAG)))
            if q is None or not os.path.exists(cp):
                print('status-icon: picture f%d was not drawn' % f)
                return 1
            c = seq.cart_rgb(cp)
            if c == q:
                same[f >= APART] += 1
            else:
                bad.append((f, sum(c[i:i + 3] != q[i:i + 3] for i in range(0, len(c), 3))))
        print("status-icon: f%d-f%d: %d of %d pictures are the cartridge's (and %d of %d after the last status); the OAM shows icon tiles %s"
              % (A, APART - 1, same[0], APART - A, same[1], B - APART + 1, ' '.join('%03X=%d' % (n, names[n]) for n in sorted(names))))
        t = [0] * 6
        for m in re.finditer(r' icon=(\d+):px(\d+),rgb(\d+),pal(\d+),prio(\d+),kept(\d+)', log):
            t = [x + int(y) for x, y in zip(t, m.groups())]
        print("status-icon: port: icons from the OAM %d, left the painter's %d; unlike the painter's: px %d rgb %d pal %d prio %d"
              % (t[0], t[5], t[1], t[2], t[3], t[4]))
        if '-v' in sys.argv:
            print('  ' + ' '.join('f%d:%d' % x for x in bad))
    finally:
        if not os.environ.get('STATUS_ICON_KEEP'):
            shutil.rmtree(d, ignore_errors=True)
    return 0


if __name__ == '__main__':
    sys.exit(main())
