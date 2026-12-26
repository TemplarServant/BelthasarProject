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

In a walk `e` is controller 2's Select + Start, which opens "Erase old save? Yes / No" over the list, `x` the same with Y held
too, `h` the same held for the whole step, `a` / `b` controller 1's A and B, `n` nothing. `p` and `q` are controller 2's Down and A, which do nothing. `--flag` sets $30:7FE2 (the New
Game+ flag) in the battery first. After such a walk both sides' batteries are read back and compared, with the bytes that are
no longer the battery's:

    boot-loader: <name> battery: <n> byte(s) differ, written <offset=was>now ...>

`--pads` drives the port's side of a walk with two of SDL's virtual controllers (CT_VPADS), through the code a player's go through.
Capital letters are a program that shows one controller as two: both hold the button (E Select + Start, H held to the next press,
S Start, V Select, L L, A A).

`--one-pad` grades the option "Erase a save with one controller" (a mod, off by default): Select + Start held on controller 1.
The port's picture has to be the cartridge's list or the cartridge's prompt with the hand on No, whichever the hold calls for,
and a Yes after it has to leave the cartridge's battery:

    boot-loader: <name> one controller, <case>: list | prompt | neither

Keys joined with a `+` go down on the same frame (`a+d`). `--fill SLOT:HEX` fills a save with one byte first, its checksum and
signature words too -- a slot no save was ever in --, `--erase SLOT` leaves it as the list's own erase does. `--picked` compares, on
the walk's last frame, what the pick left in the WRAM: `$0414` (the slot), the bag and the sheets (`$2400-$297F`), the settings
(`$2990-$29AC`), the names and the gold (`$2C23-$2C55`), and `$7F0000-$7F01FF`:

    boot-loader: <name> picked: slot <n>, <a> byte(s) of the sheets and the bag, <b> of $7F0000-01FF differ

`z+n` is L + R + Select + Start. `--loaded` looks at what the pick led to: the place's own pictures (8 lines down, as the field's
are), each against the cartridge's of that frame and of the three before and after it, for the load may end a frame or two apart;
`--no-rom` runs the port without the ROM file:

    boot-loader: <name> loaded: <n> lit frame(s), <m> not the cartridge's

`--save` loads the row the list opens on (A) and goes to the Save screen of the game's own menu: X, Left (the Save tab), A
(the screen), Down, Up. The save has to stand where the menu can save (the overworld or a save point) and in slot 0: the
cartridge opens the screen on $0414, the slot loaded (C2/D097). Each picture is compared settled, the era line at y 140-155,
with the menu's 8-line head. The tab's own preview is printed and not in the sum (the cartridge draws $0414's summary there,
the port none: disasm/notes/boot_loader.md sec. 5.3):

    boot-loader: <name> save screen: 3 picture(s), era line <a> px, picture <b> px at most
"""
import atexit
import os
import shutil
import struct
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import vwf_cost_proto  # noqa: E402  (slot_sum: FF/FBE7's checksum)
from ctlib import fb, lake, peekshots  # noqa: E402
from ctlib.workdir import run_folder  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DIR = os.environ.get('BOOTLDR_TMP') or run_folder('_bootldr')   # a folder a run: the suite plays several at once
O0, P0 = 257, 325            # the settled list: the cartridge's frames after its f120 state, the port's from power-on
STEP = 10                    # frames between two presses of the walk
SHIFT = O0 + 3 - P0          # the port's frame p of the walk is the cartridge's p + SHIFT: the settled frames, the pad latch
#                              a frame before the menu reads it, a frame's state on the next picture (menu_audit_cmp.py)
BAT = 0x2000                 # a state ends in the cart's RAM; controller 2's pressed and latched words are right before it
LOADED = False               # --loaded
LEVEL = 0                    # controller 2's level on the port, frames after its step's first
ERA = (32, 149, 104, 165)    # C2/D3E7: nine cells of BG3 rows 17-18 from column 4
KEYS = {'u': 0x10, 'd': 0x20, 'l': 0x40, 'r': 0x80, 'a': 0x100, 'b': 0x01, 'n': 0, 'e': 0x800C, 'x': 0x800E, 'h': 0x800C, 'p': 0x8020, 'q': 0x8100, 'z': 0xC0C,
        'E': 0xC00C, 'S': 0xC008, 'V': 0xC004, 'L': 0xC400, 'A': 0xC100, 'H': 0xC00C}   # (capitals: both controllers hold it)
NAMES = {'u': 'Up', 'd': 'Down', 'l': 'Left', 'r': 'Right', 'a': 'A', 'b': 'B', 'n': 'nothing', 'e': 'erase', 'x': 'erase + Y', 'h': 'erase, held', 'p': '2: Down', 'q': '2: A', 'z': 'L + R + Select + Start',
         'E': 'both: erase', 'S': 'both: Start', 'V': 'both: Select', 'L': 'both: L', 'A': 'both: A', 'H': 'both: erase, held'}


def spare(srm, fills, erased, out):
    d = bytearray(open(srm, 'rb').read())
    for s in erased:
        d[0x1FF8 + 2 * int(s)] = 2 * int(s)               # C2/E8B7: the signature's low byte alone
    for f in fills:
        s, v = int(f.split(':')[0]), int(f.split(':')[1], 16)
        d[s * 0x0A00:(s + 1) * 0x0A00] = bytes([v]) * 0x0A00
        for at in (0x1FF0 + 2 * s, 0x1FF8 + 2 * s):
            d[at:at + 2] = bytes([v, v])
    open(out, 'wb').write(d)
    return out


def picked(state, port):
    o, p = lake.wram(state), open(port, 'rb').read()
    n = lambda a, b: sum(o[i] != p[i] for i in range(a, b))
    return 'slot %d%s, %d byte(s) of the sheets and the bag, %d of $7F0000-01FF differ' % (
        o[0x0414], '' if o[0x0414] == p[0x0414] else ' (the port: %d)' % p[0x0414],
        n(0x2400, 0x2980) + n(0x2990, 0x29AD) + n(0x2C23, 0x2C56), n(0x10000, 0x10200))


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
    shot = DIR + '/%s_s' % tag
    srm = DIR + '/%s_p.srm' % tag                  # (the port's battery is its own copy: a Save screen may write)
    open(srm, 'wb').write(open(penv['CT_SRAM'], 'rb').read())
    subprocess.run(port + [DIR + '/%s_end.raw' % tag, '--frames', str(np), '--walkscript',
                           'n:198,s:1,n:%d,' % (P0 - 199) + ','.join(p)],
                   env=dict(penv, CT_SRAM=srm, CT_SHOTS=shot, CT_SHOTS_AT=','.join(str(s[2]) for s in stops)),
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=600)
    got = peekshots.shots(st, start % 40 + ',' + ','.join(o), [s[1] for s in stops], env=env,
                          prefix=os.path.abspath(DIR + '/%s_os' % tag))
    px = []
    for name, fo, fp in stops:
        a, b = fb.load(got[fo]), fb.load('%s_f%d.raw' % (shot, fp))
        px.append((differ(a, b, (32, 140, 104, 156), 8), differ(a, b, (0, 0, b[0], b[1]), 8)))
        print('  %-12s era line %d px, picture %d px' % ((name,) + px[-1]))
    print('boot-loader: %s save screen: %d picture(s), era line %d px, picture %d px at most'
          % (tag, len(px) - 1, max(e for e, _ in px[1:]), max(q for _, q in px[1:])))


ONEPAD = [   # (the case, the option, the pad as (mask, from, frames) after the settled list's first frame, frames until the picture)
    ('held 59 frames', 1, [('SS', 10, 59)], 75), ('held 60 frames', 1, [('SS', 10, 60)], 75),
    ('held 60 frames, looked at a frame early', 1, [('SS', 10, 60)], 68), ('held 30 + 30', 1, [('SS', 10, 30), ('SS', 42, 30)], 80),
    ('Select first', 1, [('S', 10, 90), ('T', 30, 70)], 95), ('with Y at the start', 1, [('SSY', 10, 5), ('SS', 15, 90)], 110),
    ('Y in the middle', 1, [('SS', 10, 90), ('Y', 40, 2)], 105), ('held since before the list', 1, [('SS', -120, 230)], 105),
    ('option off, held 120', 0, [('SS', 10, 120)], 135)]
HOLD = {'u': 0x0800, 'd': 0x0400, 'l': 0x0200, 'r': 0x0100, 'a': 0x80, 'b': 0x08, 'n': 0, 'z': 0x33}   # (the same)
MASK = {'SS': 0x03, 'S': 0x02, 'T': 0x01, 'SSY': 0x07, 'Y': 0x04}   # CT_HOLDBTN's ($00F2) bits


def shots2(st, script, frames, env, prefix, end=None):
    """peekshots.shots for a script whose tokens may be controller 2's (bit 15 set: `800C:2` = its Select + Start, controller
    1's pad up; bit 14 with it: both). The button scripts drive controller 1 alone; controller 2's buttons are part of the machine's state and stay
    as the state has them, so the run is cut where they change and goes on from its own state with the new ones."""
    runs = []                                             # (controller 2's buttons, [controller 1's tokens])
    left = max(frames) - sum(int(t.split(':')[1]) for t in script.split(','))
    for tok in script.split(',') + ['0:%d' % left] * (left > 0):
        m, n = tok.split(':')
        b = int(m, 16)
        p2 = b & 0xFFF if b & 0x8000 else 0
        b = b & 0xFFF if b & 0x4000 or not p2 else 0      # (bit 14 too: both controllers hold it)
        if not runs or runs[-1][0] != p2:
            runs.append((p2, []))
        runs[-1][1].append('%X:%s' % (b, n))
    got, done, cur, seg = {}, 0, st, prefix + '_seg.state'
    for p2, toks in runs:
        if p2 or done:
            d = bytearray(lake.read_payload(cur)[0])
            struct.pack_into('<H', d, len(d) - BAT - 4, p2)
            lake.write_wrapped(seg, bytes(d))
            cur = seg
        n = sum(int(t.split(':')[1]) for t in toks)
        want = sorted({f - done for f in frames if done < f <= done + n} | {n})
        part = peekshots.shots(cur, ','.join(toks), want, env=dict(env, PEEK_SAVE=os.path.abspath(seg)),
                               prefix='%s_%d' % (prefix, done))
        for k, path in part.items():
            if done + k in frames:
                got[done + k] = path
            else:
                os.remove(path)
        done, cur = done + n, seg
    if end:
        os.replace(seg, end)
    return got


def one_pad(srm, tag, st, start, env, port, penv):
    got, was = {}, open(srm, 'rb').read()
    for name, keys, n in (('list', '0:20', 20), ('prompt', '800C:2,0:8,20:2,0:20', 32), ('yes', '800C:2,0:8,100:2,0:20', 32)):
        end = os.path.abspath(DIR + '/%s_%s.state' % (tag, name))
        pic = shots2(st, start % 40 + ',' + keys, [O0 + n], env, os.path.abspath(DIR + '/%s_%s' % (tag, name)), end)
        got[name] = fb.load(pic[O0 + n])

    def run(case, on, holds, at, tail=''):
        ini, bat, shot = (DIR + '/%s_one%s' % (tag, e) for e in ('.ini', '.srm', '.raw'))
        open(ini, 'w').write('[controls]\nerase_save_one_controller=%d\n' % on)
        open(bat, 'wb').write(was)
        subprocess.run(port + [shot, '--frames', str(P0 + at), '--walkscript', 'n:198,s:1,n:%d' % (P0 - 199 + 10) + tail],
                       env=dict(penv, CT_SRAM=bat, CT_SETTINGS=os.path.abspath(ini),
                                CT_HOLDBTN=','.join('%X@%d:%d' % (MASK[m], P0 + f, n) for m, f, n in holds)),
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=600)
        p = fb.load(shot)
        is_a = [n for n in ('list', 'prompt') if not differ(got[n], p, (0, 0, p[0], p[1]))]
        return (is_a or ['neither'])[0], open(bat, 'rb').read()
    for c in ONEPAD:
        print('boot-loader: %s one controller, %s: %s' % (tag, c[0], run(*c)[0]))
    kept = run('', 1, [('SS', 10, 60)], 100, ',n:70,a:1,n:19')
    print('boot-loader: %s one controller, held 60 frames, then A: %s, battery %s' % (
        tag, kept[0], 'as it was' if kept[1] == was else 'changed'))
    bat = run('', 1, [('SS', 10, 60)], 110, ',n:70,u:1,n:9,a:1,n:19')[1]
    cart = battery(os.path.abspath(DIR + '/%s_yes.state' % tag))
    print('boot-loader: %s one controller, held 60 frames, then Up and A: battery %s, %d byte(s) written' % (
        tag, "the cartridge's" if bat == cart else 'NOT the cartridge\'s', sum(a != b for a, b in zip(was, bat))))


def battery(state):
    return lake.read_payload(state)[0][-BAT:]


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
    out = DIR + '/%s%s.srm' % (os.path.splitext(os.path.basename(srm))[0], '' if row is None else '-row%d' % row)
    open(out, 'wb').write(d)
    return out


def main():
    args = sys.argv[1:]
    opt = {}
    if not os.environ.get('BOOTLDR_TMP'):                    # BOOTLDR_TMP=<folder>: the run's files are kept there
        atexit.register(shutil.rmtree, os.path.join(ROOT, DIR), True)
    for k in ('--edit', '--open', '--loc', '--walk', '--fill', '--erase'):
        while k in args:
            i = args.index(k)
            opt.setdefault(k, []).append(args[i + 1])
            del args[i:i + 2]
    walk = [k for k in opt.get('--walk', [''])[0].split(',') if k]
    for k in walk:
        if '+' in k:                                      # (controller 1's keys alone)
            KEYS[k] = sum(KEYS[c] for c in k.split('+'))
            NAMES[k] = ' + '.join(NAMES[c] for c in k.split('+'))
    pick = '--picked' in args
    if pick:
        args.remove('--picked')
    global LOADED
    if '--loaded' in args:
        args.remove('--loaded')
        LOADED = True
    if '--no-rom' in args:
        args.remove('--no-rom')
        os.environ['CT_NO_ROM'] = '1'                      # (the port; ct.exe does not read it)
    if '--flag' in args:
        args.remove('--flag')
        d = bytearray(open(args[0], 'rb').read())
        d[0x1FE2] = 1
        os.chdir(ROOT)
        os.makedirs(DIR, exist_ok=True)
        args[0] = DIR + '/%s-flag.srm' % os.path.splitext(os.path.basename(args[0]))[0]
        open(args[0], 'wb').write(d)
    onepad = '--one-pad' in args
    if onepad:
        args.remove('--one-pad')
    pads = '--pads' in args
    if pads:
        args.remove('--pads')
    save = '--save' in args
    if save:
        args.remove('--save')
    srm = args[0] if args else 'saves/field_re/colsave3.srm'
    os.chdir(ROOT)
    os.makedirs(DIR, exist_ok=True)
    tag = os.path.splitext(os.path.basename(srm))[0]
    if '--loc' in opt:
        loc = opt['--loc'][0]
        tag += '-' + loc.replace(':', '-')
        srm = moved(srm, loc, DIR + '/%s.srm' % tag)
    if '--fill' in opt or '--erase' in opt:
        tag += ''.join('-%s' % f.replace(':', 'x') for f in opt.get('--fill', [])) + ''.join('-e%s' % s for s in opt.get('--erase', []))
        srm = spare(srm, opt.get('--fill', []), opt.get('--erase', []), DIR + '/%s.srm' % tag)
    tag += '-walk' * bool(walk) + '-pads' * pads + '-save' * save
    edits, rows = opt.get('--edit', []), [int(r) for r in opt.get('--open', [])]
    if not edits and not rows:
        compare(srm, tag, walk, save, onepad, pads, pick)
    for row in rows or ([None] if edits else []):
        b = edited(srm, edits, row)
        compare(b, os.path.splitext(os.path.basename(b))[0], walk, save, pick=pick)


def compare(srm, tag, walk, save, onepad=False, pads=False, pick=False):
    # a run that writes nothing must not be graded on a previous run's frames (a stale _p.raw from an older build would
    # read as a pass)
    for f in os.listdir(DIR):
        if f.startswith(tag + '_'):
            os.remove(os.path.join(DIR, f))
    st = DIR + '/%s_f120.state' % tag
    env = dict(os.environ, CT_ORACLE_LOGICAL='1', CT_ORACLE_SRAM=srm)
    subprocess.run([os.path.abspath('build/ct.exe'), '--fb', DIR + '/%s_f120.raw' % tag, '--frames', '120'],
                   env=dict(env, PEEK_SAVE=st), stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=600)
    start = '0:13,8:2,0:100,8:2,0:100,8:2,0:%d'
    oraw = DIR + '/%s_o.raw' % tag
    subprocess.run([os.path.abspath('build/ct.exe'), '--peek', st, oraw, '--btnscript', start % 40], env=env,
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=600)
    praw = DIR + '/%s_p.raw' % tag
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
    if onepad:
        one_pad(srm, tag, st, start, env, port, penv)
    if not walk:
        return

    end = P0 + STEP * (len(walk) + 1)
    frames = list(range(P0, end))
    shot = DIR + '/%s_s' % tag
    pwram = os.path.abspath(DIR + '/%s_port.wram' % tag)
    held = {k: STEP if k in 'hH' else 2 for k in KEYS}      # (controller 2's level lasts as long on both sides)
    psrm, ost = DIR + '/%s_port.srm' % tag, DIR + '/%s_end.state' % tag
    open(psrm, 'wb').write(open(srm, 'rb').read())        # (the port writes its battery: its own copy)
    subprocess.run(port + [DIR + '/%s_end.raw' % tag, '--frames', str(end), '--walkscript', 'n:198,s:1,n:%d,' % (
        P0 - 199 + STEP) + ','.join('%s:1,n:%d' % ('n' if pads or KEYS[k] & 0x8000 or '+' in k else k, STEP - 1) for k in walk)],
        env=dict(penv, CT_SRAM=psrm, **{'CT_VPADS' if pads else 'CT_HOLDBTN2': '+0@0,+1@0,' * pads + ','.join(
            '%s%X@%d:%d' % ('%d:' % n if pads else '', KEYS[k] & 0xFFF, P0 + STEP * (i + 1) + LEVEL, held[k])
            for i, k in enumerate(walk) for n in (0, 1) if (KEYS[k] & 0x8000 if n else pads and KEYS[k] & 0xC000 != 0x8000))},
                 CT_HOLDBTN=','.join('%X@%d:1' % (sum(HOLD[c] for c in k.split('+')), P0 + STEP * (i + 1)) for i, k in enumerate(walk) if '+' in k),
                 CT_DUMPWRAM=pwram, CT_DUMPWRAM_AT=str(end - 1),
                 CT_SHOTS=shot, CT_SHOTS_AT=','.join(map(str, frames))), stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL, timeout=600)
    got = shots2(st, start % (40 + STEP - 2) + ',' + ','.join('%X:%d' % (KEYS[k], held[k]) + ',0:%d' % (STEP - held[k]) * (held[k] < STEP) for k in walk),
                 [f + SHIFT for f in frames], env, os.path.abspath(DIR + '/%s_os' % tag),
                 os.path.abspath(ost))
    if LOADED:
        first = P0 + STEP * (1 + max(i for i, k in enumerate(walk) if 'a' in k)) + 20        # (the list has faded)
        here = {f: fb.load('%s_f%d.raw' % (shot, f)) for f in frames if f >= first}
        there = {f: fb.load(got[f + SHIFT]) for f in here}
        lit = [f for f in here if any(here[f][2]) or any(there[f][2])]
        # (a frame near the end may have its picture past it)
        off = [f for f in lit if f < end - 3 and all(differ(there[g], here[f], (0, 0, pw, ph), 8) for g in range(f - 3, f + 4) if g in there)]
        print('boot-loader: %s loaded: %d lit frame(s), %d not the cartridge\'s' % (tag, len(lit), len(off)))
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
    if pick:
        print('boot-loader: %s picked: %s' % (tag, picked(ost, pwram)))
    if set(walk) <= set('ud'):
        return
    was, port_bat = open(srm, 'rb').read(), open(psrm, 'rb').read()
    cart = battery(ost)
    print('boot-loader: %s battery: %d byte(s) differ, written %s' % (
        tag, sum(a != b for a, b in zip(cart, port_bat)) if len(cart) == len(port_bat) else -1,
        ' '.join('%04X=%02X>%02X' % (i, a, b) for i, (a, b) in enumerate(zip(was, cart)) if a != b) or 'nothing'))


if __name__ == '__main__':
    main()
