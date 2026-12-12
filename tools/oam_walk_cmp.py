#!/usr/bin/env python3
r"""The field's OAM mirror ($0700-$08FF) of the GAME (Belthasar) against the cartridge's while the party walks.

    python tools/oam_walk_cmp.py

`ct.exe --vmdiff`'s OAM ratchet (check vmdiff-oam-lockstep, VMDIFF_OAM=1) builds the OAM from the lockstep's own
image, and that harness has no host: nothing runs the lead's step commit (C0/881E), the lead's and the followers'
controllers (C0/9E84) or the camera except what it injects from the oracle. Its mismatch count is therefore not
a statement about the game. This is the same state and the same drive (saves/battle_re/party3_field, three in the
party, Left held) on the game itself: every sampled frame of the port's mirror against the cartridge's frame it
matches best among the three around it (the port's frame N carries the cartridge's pad of frame N-1). Prints

    oam-walk-cmp: port f<N> vs cartridge f<M>: <same> / 512 bytes identical     (one line per sampled frame)
    oam-walk-cmp: <k> of <n> sampled frames identical, the lead walked <dx> px

docs/ROADMAP.md F12.
"""
import os
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CT = os.path.join(ROOT, 'build', 'ct.exe')
FIELD = os.path.join(ROOT, 'build', 'Belthasar.exe')
STATE, SEED, SCENE = 'saves/battle_re/party3_field.state', 'saves/battle_re/party3_field.lakewram', 130
FRAMES = (6, 20, 35, 50, 65, 80, 95, 110, 125)
HOLD = 124


def port(n, tmp):
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1',
               CT_DUMPWRAM=tmp + '.wram', CT_DUMPWRAM_AT=str(n))
    subprocess.run([FIELD, '--assets', 'ct_assets.dat', '--scene', str(SCENE), '--loadwram', SEED, '--selftest',
                    tmp + '.raw', '--frames', str(n + 2), '--walkscript', 'n:5,l:%d,n:20' % HOLD],
                   cwd=ROOT, env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    return open(tmp + '.wram', 'rb').read()


def script(m):                                              # the pad of the cartridge's first m frames
    a = min(m, 4)
    b = min(max(m - 4, 0), HOLD)
    c = max(m - 4 - HOLD, 0)
    return ','.join('%s:%d' % (k, v) for k, v in (('0', a), ('40', b), ('0', c)) if v)


def cart(m, tmp):
    subprocess.run([CT, '--peek', STATE, tmp + 'o.raw', '--btnscript', script(m)], cwd=ROOT, env=dict(os.environ, CT_ORACLE_LOGICAL='1'),
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    return open(tmp + 'o.raw.wram', 'rb').read()


def main():
    tmp = os.path.join(ROOT, 'build', '_oamwalk_%d' % os.getpid())
    good, x0, x1 = 0, None, None
    for n in FRAMES:
        p = port(n, tmp)
        best = max(((sum(p[0x700 + i] == w[0x700 + i] for i in range(0x200)), m) for m in (n - 1, n, n + 1)
                    for w in [cart(m, tmp)]))
        lead = p[0x0197] * 1                                   # the lead's object offset ($0197 = party slot 0)
        x = p[0x1800 + lead] | p[0x1801 + lead] << 8
        x0 = x if x0 is None else x0
        x1 = x
        good += best[0] == 0x200
        print('oam-walk-cmp: port f%d vs cartridge f%d: %d / 512 bytes identical' % (n, best[1], best[0]))
    for e in ('.wram', '.wram.fxobj', '.raw', 'o.raw', 'o.raw.wram', 'o.raw.vram', 'o.raw.oam', 'o.raw.cgram'):
        if os.path.exists(tmp + e):
            os.remove(tmp + e)
    print('oam-walk-cmp: %d of %d sampled frames identical, the lead walked %d px' % (good, len(FRAMES), (x0 - x1) >> 4))


if __name__ == '__main__':
    main()
