#!/usr/bin/env python3
r"""A fight's registers line by line, the port against the cartridge from one recipe state.

    python tools/fight_lines_cmp.py [name ...]

The port reads a fight's HDMA tables once a picture into CtFrameFight (src/core/frame.h, battle_fx_lines.c CtBattleLinesFill), and
every drawer reads that record. This tool plays a recipe's state under its own pad on both sides and compares the record
with the registers the cartridge's PPU drew each line with (CT_FIGHT_LINES_DUMP against ct --peek's PEEK_LINES), over lines
0-210: the V-IRQ blanks the screen from 211. The pictures are compared at ONE port lag:

    fightlines: <name> f<a>-f<b> at port <lag>: <n> pictures, <r> lines: BG1 / BG2 scroll <x> unlike, BG3 <x>, mosaic <x>,
      colours <x>; live: <n> lines scrolled apart, <n> of BG3, <n> in a mosaic, <n> with a fixed colour; <n> ungraded: ...

A layer's scroll counts only on lines that have the layer on a screen. A port line whose `fx` is 0 has no BG3 scroll and no
colours of its own (the drawer takes the picture's), so neither is graded there: `ungraded` counts those lines, and the
check pins the number, so a record that lost its `fx` cannot pass as "BG3 0, colours 0".
"""
import os
import shutil
import struct
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
import battle_picture_seq_cmp as Q  # noqa: E402
import playthrough as P  # noqa: E402

W = 11                                                 # words a line
REC = 224 * W * 2
LAST = 211                                             # the V-IRQ's line (frame.h CT_FIGHT_IRQ_LINE)
HP1 = '1:2603=01,2604=00,26A3=01,26A4=00,2793=01,2794=00'          # Crono's, Lucca's and Ayla's HP: 1
SCENES = {
    # The flee: the mosaic's rise and fall through the shadow, and the box's band opening and closing.
    'forest-flee': dict(Q.SEQUENCES['forest-flee']),
    # Death Peak's blizzard (loc 0F6, `$1DF9`: a scroll a line for BG3, FD/C2C1's wave): the party runs, and the exit's tail
    # shows the FIELD's channels -- the fight's own table has one scroll for the arena.
    'peak-flee': dict(state='saves/battle_re/death_peak_snow.state', pad=[(0x10, 100), (0, 150), (0xC00, 1000)], vram=1, a=350, b=1000,
                      lag=-1),
    # The Lavos Core fells a party at 1 HP: the last window closes, then the exit's tail, where the lines come from the FIELD's
    # channels and the counters are the tail NMI's (D1/F4F5).
    'core-lost': dict(state='saves/lavos_re/core_arrival.state', pad=[], poke=HP1, vram=1, a=234, b=1882, lag=-1),
    # The demo's Frog Squash (loc 07D): a colour ramp, a record a line, whose last lines run under the V-IRQ's blank -- the
    # fixed colour line 210 left is the one the next picture begins with. The port plays the demo from its boot.
    'demo-frog-squash': dict(state='saves/attract_07d_battle_f4540.state', pad=[], demo=1, a=225, b=460, lag=6518),
}


def records(path):
    d = open(path, 'rb').read()
    out = {}
    for i in range(0, len(d) - REC - 3, REC + 4):
        f = struct.unpack_from('<I', d, i)[0]
        out[f] = struct.unpack_from('<%dH' % (224 * W), d, i + 4)
    return out


def play(d, port, cart, scratch):
    P.TMP = scratch
    st = os.path.join(ROOT, d['state'])
    n = d['b'] + 4
    if d.get('demo'):
        env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', CT_AUDIO_LOCKSTEP='1',
                   CT_SHOTS=os.path.join(scratch, 'po'), CT_SHOTS_AT=str(d['b'] + d['lag'] + 2), CT_SHOTS_EXIT='1',
                   CT_FIGHT_LINES_DUMP=port)
        a = subprocess.Popen([P.FIELD, '--assets', 'ct_assets.dat', '--scene', '433'], cwd=ROOT, env=env,
                             stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        subprocess.run([P.CT, '--peek', st, os.path.join(scratch, 'co_end.raw'), '--btnscript', '0:%d' % n], cwd=ROOT,
                       env=dict(P.RULE, PEEK_LINES=cart), capture_output=True)
        a.wait()
        return
    pad, left = [], n
    for btn, q in d['pad'] + [(0, n)]:
        q = min(q, left)
        if q > 0:
            pad.append((btn, q))
            left -= q
    w = P.wram_of(st)
    lw = os.path.join(scratch, 'seed.lakewram')
    open(lw, 'wb').write(b'#lakewram\nRAM:131072:' + w)
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', CT_AUDIO_LOCKSTEP='1',
               CT_AUDIO_SEEDSTATE=st, CT_WS_BATTLE_LEAD='1', CT_SHOTS=os.path.join(scratch, 'po'), CT_SHOTS_AT=str(n),
               CT_SHOTS_EXIT='1', CT_SRAM_FRESH='1', CT_SRAM=os.path.join(scratch, 'port.srm'), CT_FIGHT_LINES_DUMP=port,
               **P.load_fade_env(st))
    envc = dict(P.RULE, PEEK_LINES=cart)
    if d.get('vram'):
        sv = os.path.join(scratch, 'seed.raw')
        subprocess.run([P.CT, '--peek', st, sv, '--btnscript', '0:1'], cwd=ROOT, env=dict(P.RULE), capture_output=True)
        env.update(CT_SEED_VRAM=sv + '.vram', CT_SEED_VRAM_KNOWN='1')
    if d.get('poke'):
        env['CT_POKEWRAM_LIST'] = envc['PEEK_POKE_AT'] = d['poke']
    wf = os.path.join(scratch, 'walk.txt')
    open(wf, 'w').write(P.walkscript(pad))
    loc = (w[0x100] | (w[0x101] << 8)) & 0x1FF
    a = subprocess.Popen([P.FIELD, '--assets', 'ct_assets.dat', '--scene', str(loc), '--loadwram', lw, '--walkfile', wf],
                         cwd=ROOT, env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    subprocess.run([P.CT, '--peek', st, os.path.join(scratch, 'co_end.raw'), '--frames', str(n), '--btnscript',
                    P.btnscript(pad)], cwd=ROOT, env=envc, capture_output=True)
    a.wait()


def grade(port, cart, a, b, lag):
    bad = {'scroll': 0, 'bg3': 0, 'mosaic': 0, 'colours': 0}
    live = {'apart': 0, 'wave': 0, 'mosaic': 0, 'colour': 0, 'ungraded': 0}
    pics, frames = 0, []
    for f in range(a, b + 1):
        p, c = port.get(f + lag), cart.get(f)
        if p is None or c is None:
            continue
        pics += 1
        miss = 0
        for l in range(LAST):
            x, y = p[l * W:l * W + W], c[l * W:l * W + W]
            on = (y[7] | (y[7] >> 8)) & 7
            s = ((on & 1) and x[0:2] != y[0:2]) or ((on & 2) and x[2:4] != y[2:4])
            b3 = (on & 4) and x[8] and x[9:11] != y[9:11]
            m = x[4] != y[4]
            k = bool(x[8]) and (x[5], x[6] & 0xFFF3, x[7]) != y[5:8]    # (CGWSEL bits 2-3 are not the PPU's)
            bad['scroll'] += bool(s)
            bad['bg3'] += bool(b3)
            bad['mosaic'] += m
            bad['colours'] += k
            live['ungraded'] += not x[8]
            miss += bool(s) + bool(b3) + m + k
            live['apart'] += y[0:4] != c[100 * W:100 * W + 4]
            live['wave'] += bool(on & 4) and y[9:11] != c[100 * W + 9:100 * W + 11]
            live['mosaic'] += y[4] != l
            live['colour'] += y[5] != 0
        if miss:
            frames.append((f, miss))
    return pics, bad, live, frames


def main():
    args = [x for x in sys.argv[1:] if not x.startswith('--')]
    miss = [x for x in args if x not in SCENES]
    if miss:
        print('fightlines: no scene named %s (known: %s)' % (', '.join(miss), ', '.join(sorted(SCENES))))
        return 1
    for name in args or sorted(SCENES):
        d = SCENES[name]
        scratch = os.path.join(os.environ.get('FIGHTLINES_TMP') or os.path.join(ROOT, 'build', '_fightlines'),
                               '%s_%d' % (name, os.getpid()))
        os.makedirs(scratch, exist_ok=True)
        try:
            pf, cf = os.path.join(scratch, 'port.bin'), os.path.join(scratch, 'cart.bin')
            play(d, pf, cf, scratch)
            if not (os.path.exists(pf) and os.path.exists(cf)):
                print('fightlines: %s: a side did not run' % name)
                return 1
            port, cart = records(pf), records(cf)
            lags = range(d['lag'] - 3, d['lag'] + 4) if '--lags' in sys.argv else [d['lag']]
            for lag in lags:
                n, bad, live, frames = grade(port, cart, d['a'], d['b'], lag)
                t = '; not: ' + ' '.join('f%d:%d' % x for x in frames[:12]) + (' ...' if len(frames) > 12 else '') if frames else ''
                print('fightlines: %s f%d-f%d at port %+d: %d pictures, %d lines: BG1 / BG2 scroll %d unlike, BG3 %d, mosaic %d, colours %d; '
                      'live: %d lines scrolled apart, %d of BG3, %d in a mosaic, %d with a fixed colour; '
                      '%d ungraded (no fx)%s'
                      % (name, d['a'], d['b'], lag, n, n * LAST, bad['scroll'], bad['bg3'], bad['mosaic'], bad['colours'],
                         live['apart'], live['wave'], live['mosaic'], live['colour'], live['ungraded'], t))
        finally:
            if '--keep' not in sys.argv:
                shutil.rmtree(scratch, ignore_errors=True)
    return 0


if __name__ == '__main__':
    sys.exit(main())
