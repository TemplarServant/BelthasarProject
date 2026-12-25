#!/usr/bin/env python3
r"""X on the overworld, tapped on every frame of a step: when the menu opens and where the lead stands, against the
rule's cartridge.

    python tools/ow_menu_press_cmp.py

C2/3567 is the lead's input frame, phase 1 of the table C2:345D: X (`$00F8` bit 0x0040) is read there and nowhere else, so
a tap inside the step (phase 2, C2/36ED) does nothing and a held X opens the menu on the frame after the step's last.
C2/35F3 stores `$027C` = 5 and goes on at C2/35B3, the standing pose.

Both sides walk left from saves/ow_w0.state and hold X on two frames, starting on each of the 16 frames from WALK + 16
(two steps of 8). A line a side: per start, the frames from the tap to `$027C` = 5 ('-': the menu does not open) and the
lead's X then (`$0283`; a cell is 8 pixels).

    ow-menu-press: cartridge <...>
    ow-menu-press: port      <...>
    ow-menu-press: <n> of 16 taps differ

Two more drives, each side's changes of `$027C` (from the tap; in the event, from `$0280` = 1): X held from the middle of a
step through the menu's close (C2/3572 reads the held word: it opens again a frame after C2/2585's 1), and X tapped twice
while an event cell walks the party (C2:345D's second row, 3772 / 37A1 / 37BB, reads no pad): ow_event_cmp.py's boot onto
the whirlpool's cell.

    ow-menu-press: held: cartridge <...> port <...>
    ow-menu-press: event: cartridge <...> port <...>

And that save with no one in the party's first place ($2980 bit 7), Down held for 20 frames and then X for two, `$027C` and
the lead's place (`$0283`, `$0285`) first and last, and how often they change: C2/3404 returns at once, so nothing is walked and no menu opens. The
same drive with the leader there, beside it:

    ow-menu-press: no leader: cartridge <...> port <...>
    ow-menu-press: leader: cartridge <...> port <...>
"""
import concurrent.futures as cf
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
import ow_event_cmp as EV  # noqa: E402  (the save on the event's cell)

OUT = os.path.join(ROOT, 'build', '_owpress')
WALK, TAPS, TAIL = 40, range(16, 32), 14
CELLS = '7E027C:1,7E0283:2'


def first5(lines, pat, tap):
    """The first frame `$027C` is 5, from the tap, and the lead's X on it."""
    x = None
    for l in lines:
        m = pat.match(l)
        if not m:
            continue
        x = int(m.group(3)[2:4] + m.group(3)[:2], 16)
        if m.group(2) == '05':
            return '+%d@%03X' % (int(m.group(1)) - tap, x)
    return '-'


def ct(state, cells, pad, frames, **env):
    r = subprocess.run([os.path.join(ROOT, 'build', 'ct.exe'), '--monitor', cells, '--from', state, '--btnscript', pad,
                        '--frames', str(frames), '--diff'], cwd=ROOT, env=dict(os.environ, CT_ORACLE_LOGICAL='1', **env),
                       capture_output=True, text=True, errors='replace')
    return r.stdout.splitlines()


def belthasar(args, cells, walk, frames, tag, **env):
    d = os.path.join(OUT, tag)
    os.makedirs(d, exist_ok=True)
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', CT_FIELD_MEMMON=cells,
               CT_SHOTS=os.path.join(d, 's'), CT_SHOTS_AT=str(frames), CT_SHOTS_EXIT='1', **env)
    r = subprocess.run([os.path.join(ROOT, 'build', 'Belthasar.exe'), '--assets', 'ct_assets.dat'] + args + ['--walkscript', walk],
                       cwd=ROOT, env=env, capture_output=True, text=True, errors='replace')
    return r.stdout.splitlines()


SEED = ['--loadwram', 'saves/field_re/ow_w0.lakewram']


def cart(k):
    t = WALK + k
    out = ct('saves/ow_w0.state', CELLS, '0:%d,40:%d,240:2,40:%d' % (WALK, k, TAIL), t + 2 + TAIL)
    return first5(out, re.compile(r'\s+f(\d+)\s+7E027C=(..)\*?\s+7E0283=(....)'), t)


def port(k):
    t = WALK + k                                                 # (the keys go one frame later, at WALK + 1: the cells of
                                                                 #  the port's f<n> are the cartridge's row f<n>)
    out = belthasar(SEED, '027C:1,0283:2', 'n:%d,H40:%d,H240:2,H40:%d' % (WALK + 1, k, TAIL + 4), t + 3 + TAIL, 'p%d' % k)
    return first5(out, re.compile(r'fmemmon f(\d+) .*?027C=(..).*?0283=(....)'), t)


def changes(lines, pat, t0=None):
    """`$027C`'s changes from `t0`, or from the frame the pattern's second group (`$0280`) is 01."""
    out, last = [], None
    for m in filter(None, map(pat.match, lines)):
        f, v = int(m.group(1)), m.group(2)
        if t0 is None and m.group(3) == '01':
            t0 = f
        if t0 is not None and f >= t0 and v != last:
            out.append('+%d:%s' % (f - t0, v)); last = v
    return ' '.join(out) or 'nothing', t0


def held():
    c = ct('saves/ow_w0.state', '7E027C:1', '0:40,40:20,240:60,200:60,201:2,200:80', 262)
    p = belthasar(SEED, '027C:1', 'n:41,H40:20,H240:60,H200:60,H201:2,H200:84', 263, 'held')
    return (changes(c, re.compile(r'\s+f(\d+)\s+7E027C=(..)()'), 60)[0],
            changes(p, re.compile(r'fmemmon f(\d+) .*?027C=(..)()'), 60)[0])


def event():
    EV.OUT = OUT
    srm = EV.make_srm('heckran', EV.SCEN['heckran'])
    boot = os.path.join(OUT, 'boot.state')
    subprocess.run([os.path.join(ROOT, 'build', 'ct.exe'), '--fb', os.path.join(OUT, 'boot.raw'), '--frames', '133'], cwd=ROOT,
                   env=dict(os.environ, CT_ORACLE_LOGICAL='1', CT_ORACLE_SRAM=srm, PEEK_SAVE=boot), capture_output=True)
    co, po = re.compile(r'\s+f(\d+)\s+7E027C=(..)\*?\s+7E0280=(..)'), re.compile(r'fmemmon f(\d+) .*?027C=(..).*?0280=(..)')
    c = lambda pad, n: ct(boot, '7E027C:1,7E0280:1', pad, n, CT_ORACLE_SRAM=srm)
    p = lambda pad, n, tag: belthasar(['--boot'], '027C:1,0280:1', pad, n, tag, CT_SRAM=srm)
    _, tc = changes(c(EV.DRIVE_O % 700, 520), co)                # the frame the event starts, each side's own
    _, tp = changes(p(EV.DRIVE_P % 900, 420, 'ev0'), po)
    pad = '%s:2,%s:88,%s:2,%s:148'                               # X at +60 and at +150, of the event's 265
    c2 = c(EV.DRIVE_O % (tc + 60 - 422) + ',' + pad % ('200', '0', '200', '0'), tc + 300)
    p2 = p(EV.DRIVE_P % (tp + 60 - 325) + ',' + pad % ('H200', 'n', 'H200', 'n'), tp + 300, 'ev1')
    return changes(c2, co, None)[0], changes(p2, po, None)[0]


def party(lead):
    """The save's world loaded with `lead` in the first place: Down, then X, on both sides."""
    p = os.path.join(OUT, 'lead%02X.srm' % lead)
    s = bytearray(open(os.path.join(EV.JK, 'srm', 'ch04.srm'), 'rb').read())
    s[0x580] = lead
    c = EV.V.slot_sum(bytes(s), 0)
    s[0x1FF0:0x1FF2] = bytes([c & 0xFF, c >> 8])
    open(p, 'wb').write(s)
    boot = os.path.join(OUT, 'lead%02X.state' % lead)
    subprocess.run([os.path.join(ROOT, 'build', 'ct.exe'), '--fb', os.path.join(OUT, 'lead%02X.raw' % lead), '--frames', '133'],
                   cwd=ROOT, env=dict(os.environ, CT_ORACLE_LOGICAL='1', CT_ORACLE_SRAM=p, PEEK_SAVE=boot), capture_output=True)
    c = ct(boot, '7E027C:1,7E0283:4', EV.DRIVE_O % 200 + ',20:20,0:40,200:2,0:60', 740, CT_ORACLE_SRAM=p)
    b = belthasar(['--boot'], '027C:1,0283:4', EV.DRIVE_P % 200 + ',H20:20,n:40,H200:2,n:60', 640, 'lead%02X' % lead, CT_SRAM=p)

    def seen(lines, pat, t0):                                    # (a row is printed when a cell changes: the last one before
        out = []                                                 #  t0 is what stands there)
        for m in filter(None, map(pat.match, lines)):
            v = '%s@%s' % (m.group(2), m.group(3))
            if int(m.group(1)) < t0:
                out = [v]
            elif not out or out[-1] != v:
                out.append(v)
        return ' '.join(out[:1] + out[-1:] * (len(out) > 1)) + ', %d change(s)' % (len(out) - 1)
    return (seen(c, re.compile(r'\s+f(\d+)\s+7E027C=(..)\*?\s+7E0283=(\w{8})'), 610),
            seen(b, re.compile(r'fmemmon f(\d+) .*?027C=(..).*?0283=(\w{8})'), 510))


def main():
    os.makedirs(OUT, exist_ok=True)
    with cf.ThreadPoolExecutor(4) as ex:
        c, p = list(ex.map(cart, TAPS)), list(ex.map(port, TAPS))
    print('ow-menu-press: cartridge ' + ' '.join(c))
    print('ow-menu-press: port      ' + ' '.join(p))
    print('ow-menu-press: %d of %d taps differ' % (sum(1 for a, b in zip(c, p) if a != b), len(c)))
    with cf.ThreadPoolExecutor(2) as ex:
        for name, r in [(n, ex.submit(f)) for n, f in (('held', held), ('event', event),
                                                         ('no leader', lambda: party(0x80)), ('leader', lambda: party(0)))]:
            print('ow-menu-press: %s: cartridge %s port %s' % ((name,) + r.result()))


if __name__ == '__main__':
    main()
