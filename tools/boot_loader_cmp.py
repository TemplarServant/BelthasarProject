#!/usr/bin/env python3
r"""The boot Load screen (screen $0E) with a given battery, the port against the cartridge, pixel for pixel.

    python tools/boot_loader_cmp.py <battery.srm> [--edit SLOT:OFFSET=HEX ...] [--open ROW ...]
    python tools/boot_loader_cmp.py <battery.srm> [--loc SLOT:LOC] [--walk u,d,...] [--save]

  * the cartridge: `ct.exe --fb` boots from power-on with CT_ORACLE_SRAM = the battery for 120 frames and saves the state
    (PEEK_SAVE); `--peek` from it presses Start at +13, +115 and +217 (the title, the menu) and dumps +257: the Load
    screen, settled. $0D79..$0D7B (C2/D266: each valid save's window colour) is read from that frame's WRAM.
  * the port: `Belthasar.exe --boot` with CT_SRAM = the same battery, Start at 198 (the boot checks' own drive), the frame
    at 325 (--selftest): the list is the shell's screen $0E, lit (C2/83B2's fade-in) by its f243.
The two are compared over the whole 256 x 224 with the oracle's 240-line frame 7 lines down -- the Load screen's own
convention (disasm/notes/boot_loader.md: its BG V scroll puts the port's line y at the frame's y + 7).

`--edit` writes bytes into a save of a copy of the battery (OFFSET counts from the slot's start) and computes the slot's
checksum again (FF/FBE7), so a field a public battery does not hold can be shown; `--open` sets the last-slot byte
$30:7FE0, the row the screen opens on (C2/E7CF), one comparison and one line for each ROW.

`--loc SLOT:LOC` gives both sides a copy of the battery whose save SLOT (0-2) stands in location LOC (hex; the word at
the slot's base + $05F3) with the checksum FF/FBE7 makes of it; the slot becomes the last one saved ($30:7FE0), the row
the list opens on.

`--walk u,d,...` then moves the cursor, a press (u = Up, d = Down, l = Left, r = Right, a, b; n = none) every STEP
frames on both sides, and compares every
frame from the settled opening on: the whole picture, and the era line alone (the summary's first line, x 32-103,
y 149-164). One line a row the cursor stands on, and the sum:

    boot-loader: <name> walk <keys>: <F> frame(s), era line <a> differ, picture <b> differ

`--save` loads the row the list opens on (A) and goes to the Save screen of the game's own menu: X, Left (the Save tab), A
(the screen), Down, Up. The save has to stand where the menu can save (the overworld or a save point) and in slot 0: the
cartridge opens the screen on $0414, the slot loaded (C2/D097). Each picture is compared settled, the era line at y 140-155,
with the menu's 8-line head. The tab's own preview is printed and not in the sum (the cartridge draws $0414's summary there,
the port none: disasm/notes/boot_loader.md sec. 5.3):

    boot-loader: <name> save screen: 3 picture(s), era line <a> px, picture <b> px at most
"""
import os
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import vwf_cost_proto  # noqa: E402  (slot_sum: FF/FBE7's checksum)
from ctlib import fb, peekshots  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
O0, P0 = 257, 325            # the settled list: the cartridge's frames after its f120 state, the port's from power-on
STEP = 10                    # frames between two presses of the walk
SHIFT = O0 + 3 - P0          # the port's frame p of the walk is the cartridge's p + SHIFT: the settled frames, the pad latch
#                              a frame before the menu reads it, a frame's state on the next picture (menu_audit_cmp.py)
ERA = (32, 149, 104, 165)    # C2/D3E7: nine cells of BG3 rows 17-18 from column 4
KEYS = {'n': 0, 'u': 0x10, 'd': 0x20, 'l': 0x40, 'r': 0x80, 'a': 0x100, 'b': 0x1}
NAMES = {'u': 'Up', 'd': 'Down', 'l': 'Left', 'r': 'Right', 'a': 'A', 'b': 'B', 'n': '-'}


def moved(srm, spec, out):
    slot, loc = int(spec.split(':')[0]), int(spec.split(':')[1], 16)
    d = bytearray(open(srm, 'rb').read())
    b = slot * 0x0A00
    d[b + 0x05F3], d[b + 0x05F4] = loc & 0xFF, (d[b + 0x05F4] & 0xFE) | loc >> 8
    s = vwf_cost_proto.slot_sum(bytes(d), slot)
    d[0x1FF0 + slot * 2], d[0x1FF1 + slot * 2], d[0x1FE0] = s & 0xFF, s >> 8, slot
    open(out, 'wb').write(d)
    return out


def differ(o, p, box, head=7):
    """Pixels of `box` (x0, y0, x1, y1 on the port's picture) that are not the cartridge's, `head` lines down."""
    ow, _, od = o
    pw, _, pd = p
    x0, y0, x1, y1 = box
    n = 0
    for y in range(y0, y1):
        a, b = (y * pw + x0) * 3, ((y + head) * ow + x0) * 3
        r, q = pd[a:a + (x1 - x0) * 3], od[b:b + (x1 - x0) * 3]
        if r != q:
            n += sum(r[i:i + 3] != q[i:i + 3] for i in range(0, len(r), 3))
    return n


def save_screen(tag, st, start, env, port, penv):
    """`--save`: the drive below on both sides, each picture after the last frame its key waits for."""
    drive = [('a', 0x100, 200, None), ('m', 0x200, 60, None), ('l', 0x40, 40, 'the Save tab'), ('a', 0x100, 40, 'the screen'),
             ('d', 0x20, 30, 'Down'), ('u', 0x10, 30, 'Up')]
    o, p, no, np = [], [], O0 + 2, P0
    stops = []
    for key, mask, wait, name in drive:
        o.append('%X:2,0:%d' % (mask, wait - 2))
        p.append('%s:1,n:%d' % (key, wait - 1))
        no, np = no + wait, np + wait
        if name:
            stops.append((name, no, np - 1))
    shot = 'build/_bootldr/%s_s' % tag
    srm = 'build/_bootldr/%s_p.srm' % tag                  # (the port's battery is its own copy: a Save screen may write)
    open(srm, 'wb').write(open(penv['CT_SRAM'], 'rb').read())
    subprocess.run(port + ['build/_bootldr/%s_end.raw' % tag, '--frames', str(np), '--walkscript',
                           'n:198,s:1,n:%d,' % (P0 - 199) + ','.join(p)],
                   env=dict(penv, CT_SRAM=srm, CT_SHOTS=shot, CT_SHOTS_AT=','.join(str(s[2]) for s in stops)),
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=600)
    got = peekshots.shots(st, start % 40 + ',' + ','.join(o), [s[1] for s in stops], env=env,
                          prefix=os.path.abspath('build/_bootldr/%s_os' % tag))
    px = []
    for name, fo, fp in stops:
        a, b = fb.load(got[fo]), fb.load('%s_f%d.raw' % (shot, fp))
        px.append((differ(a, b, (32, 140, 104, 156), 8), differ(a, b, (0, 0, b[0], b[1]), 8)))
        print('  %-12s era line %d px, picture %d px' % ((name,) + px[-1]))
    print('boot-loader: %s save screen: %d picture(s), era line %d px, picture %d px at most'
          % (tag, len(px) - 1, max(e for e, _ in px[1:]), max(q for _, q in px[1:])))


def edited(srm, edits, row):
    d = bytearray(open(srm, 'rb').read())
    for e in edits:
        where, val = e.split('=')
        slot, off = int(where.split(':')[0]), int(where.split(':')[1], 16)
        val, at = bytes.fromhex(val), slot * 0x0A00 + off
        d[at:at + len(val)] = val
        d[0x1FF0 + 2 * slot:0x1FF2 + 2 * slot] = vwf_cost_proto.slot_sum(bytes(d), slot).to_bytes(2, 'little')
    if row is not None:
        d[0x1FE0] = row
    out = 'build/_bootldr/%s%s.srm' % (os.path.splitext(os.path.basename(srm))[0], '' if row is None else '-row%d' % row)
    open(out, 'wb').write(d)
    return out


def main():
    args = sys.argv[1:]
    opt = {}
    for k in ('--edit', '--open', '--loc', '--walk'):
        while k in args:
            i = args.index(k)
            opt.setdefault(k, []).append(args[i + 1])
            del args[i:i + 2]
    walk = [k for k in opt.get('--walk', [''])[0].split(',') if k]
    save = '--save' in args
    if save:
        args.remove('--save')
    srm = args[0] if args else 'saves/field_re/colsave3.srm'
    os.chdir(ROOT)
    os.makedirs('build/_bootldr', exist_ok=True)
    tag = os.path.splitext(os.path.basename(srm))[0]
    if '--loc' in opt:
        loc = opt['--loc'][0]
        tag += '-' + loc.replace(':', '-')
        srm = moved(srm, loc, 'build/_bootldr/%s.srm' % tag)
    tag += '-walk' * bool(walk) + '-save' * save
    edits, rows = opt.get('--edit', []), [int(r) for r in opt.get('--open', [])]
    if not edits and not rows:
        compare(srm, tag, walk, save)
    for row in rows or ([None] if edits else []):
        b = edited(srm, edits, row)
        compare(b, os.path.splitext(os.path.basename(b))[0], walk, save)


def compare(srm, tag, walk, save):
    # a run that writes nothing must not be graded on a previous run's frames (a stale _p.raw from an older build would
    # read as a pass)
    for f in os.listdir('build/_bootldr'):
        if f.startswith(tag + '_'):
            os.remove(os.path.join('build/_bootldr', f))
    st = 'build/_bootldr/%s_f120.state' % tag
    env = dict(os.environ, CT_ORACLE_LOGICAL='1', CT_ORACLE_SRAM=srm)
    subprocess.run([os.path.abspath('build/ct.exe'), '--fb', 'build/_bootldr/%s_f120.raw' % tag, '--frames', '120'],
                   env=dict(env, PEEK_SAVE=st), stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=600)
    start = '0:13,8:2,0:100,8:2,0:100,8:2,0:%d'
    oraw = 'build/_bootldr/%s_o.raw' % tag
    subprocess.run([os.path.abspath('build/ct.exe'), '--peek', st, oraw, '--btnscript', start % 40], env=env,
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=600)
    praw = 'build/_bootldr/%s_p.raw' % tag
    penv = dict(os.environ, CT_SRAM=srm, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy')
    port = [os.path.abspath('build/Belthasar.exe'), '--assets', 'ct_assets.dat', '--boot', '--selftest']
    subprocess.run(port + [praw, '--frames', str(P0), '--walkscript', 'n:198,s:1,n:126'], env=penv,
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=600)
    w = open(oraw + '.wram', 'rb').read()
    o, p = fb.load(oraw), fb.load(praw)
    pw, ph = p[0], p[1]
    print('boot-loader: %s screen $%02X $0D79=%s -- port vs cartridge %d / %d identical'
          % (tag, w[0x67], w[0x0D79:0x0D7C].hex(' '), pw * ph - differ(o, p, (0, 0, pw, ph)), pw * ph))
    if save:
        save_screen(tag, st, start, env, port, penv)
    if not walk:
        return

    end = P0 + STEP * (len(walk) + 1)
    frames = list(range(P0, end))
    shot = 'build/_bootldr/%s_s' % tag
    subprocess.run(port + ['build/_bootldr/%s_end.raw' % tag, '--frames', str(end), '--walkscript', 'n:198,s:1,n:%d,' % (
        P0 - 199 + STEP) + ','.join('%s:1,n:%d' % (k, STEP - 1) for k in walk)],
        env=dict(penv, CT_SHOTS=shot, CT_SHOTS_AT=','.join(map(str, frames))), stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL, timeout=600)
    got = peekshots.shots(st, start % (40 + STEP - 2) + ',' + ','.join('%X:2,0:%d' % (KEYS[k], STEP - 2) for k in walk),
                          [f + SHIFT for f in frames], env=env,
                          prefix=os.path.abspath('build/_bootldr/%s_os' % tag))
    era = pic = 0
    row = [0, 0]
    for f in frames:
        of, pf = got[f + SHIFT], '%s_f%d.raw' % (shot, f)
        o, p = fb.load(of), fb.load(pf)
        a, b = differ(o, p, ERA), differ(o, p, (0, 0, pw, ph))
        era, pic = era + (a > 0), pic + (b > 0)
        row = [max(row[0], a), max(row[1], b)]
        k = (f - P0) // STEP
        if (f - P0) % STEP == STEP - 1:
            print('  %-7s f%d-f%d: era line %d px, picture %d px at most' % (
                'open' if not k else '%d %s' % (k, NAMES[walk[k - 1]]), f - STEP + 1, f, row[0], row[1]))
            row = [0, 0]
    peekshots.clean(got)
    for f in frames:
        os.remove('%s_f%d.raw' % (shot, f))
    print('boot-loader: %s walk %s: %d frame(s), era line %d differ, picture %d differ'
          % (tag, ','.join(walk), len(frames), era, pic))


if __name__ == '__main__':
    main()
