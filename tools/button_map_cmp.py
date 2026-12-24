#!/usr/bin/env python3
r"""The button map of Config (Control Pad: Custom) outside the menus: the port against the rule's cartridge.

    python tools/button_map_cmp.py field|world|fight [--map NAME ...] [-v]

disasm/notes/pad_readers.md says which reader follows the map ($7E2993-$299A) and which takes the button itself. Each
drive names a use (`dash`, `menu`, ...), pressed on the button the map gives it, or a button (`B`, `X`, ...), pressed as
it is: a reader that takes the wrong word acts on the wrong one of the two. The maps, both made of the screen's own
assignments (C2/C20F):

  swap   A and B changed over: B confirms, A cancels and dashes (two uses on one button, as B has at the factory)
  all    none of the eight uses on its factory button; B is Map and Page L

  field  `save`: a public battery save at a save point (ctjackie ch20, loc 17C) with the map in its record (slot +593,
         and the Custom one at +5EB, `$2990` bit 4), loaded by the game on both sides: Dash, Menu, Cancel, Party, Party and
         Menu on one frame (C0/1916 is polled first). `box`: Marle's pendant dialogue (scene 439): Confirm turns the
         pages and takes the choice, Party moves the window. `config`: the map made on the Config screen itself.
  world  `foot` (ch09, loc 1F0): Menu, Party, Map and Cancel. `enter` (the same save): Confirm takes the entrance the party
         stands on. `epoch` (ch24 with the story byte past the Black Omen's rising, so that Confirm boards into free
         flight): the time gauge and its pages, Map, Menu, Confirm.
  fight  GATO's fight (tools/battle_ab.py's fixture): the command row, the Item list and its pages, the target by Menu,
         Party (the windows' side) and L + R held, which run away under any map (CF/E70B). `attack`: with Save Battle
         Cursor on ($2991 bit 6), Menu on the command row picks Attack at once (C1/1198).

field and world compare the watched bytes on every frame from the loaded place lit to the end, but for what a menu makes its own
while it is up and on the frame it hands back: the cartridge keeps its window tables on $1800 / $1880, its NMI decodes no $F6
(C2/8487 calls C2/84EC alone), and the port is a frame late with the `$027C` that ends the overworld's party exchange. All
three are so with the factory's map too (--map factory). The menu's screen id $67 is compared while it is up.
In a fight the port's menu pass (one frame in four, $993A) is up to a pass off the cartridge's with any map, the factory's
too: there the changes of each byte have to be the same ones in the same order, each within 4 frames.

    button-map: <place> <drive> <map>: `$2993` <map bytes>, <n> frames, 0 differ | <n> changes, same within a pass
"""
import argparse
import os
import re
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import battle_ab  # noqa: E402  (pokes_for: the party and its techs)
from ctlib import lake  # noqa: E402  (a state's WRAM)
import vwf_cost_proto as V  # noqa: E402  (slot_sum: FF/FBE7's checksum)

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, 'build', '_btnmap')
SRM = os.path.join('saves', 'downloaded', 'ctjackie', 'srm')
# $2993..$299A: Confirm, Cancel, Menu, Dash, Map, Party, Page R, Page L
USES = ('confirm', 'cancel', 'menu', 'dash', 'map', 'party', 'pageR', 'pageL')
MAPS = {'factory': '8008400802041020', 'swap': '0880408002041020', 'all': '1020020408408008'}
SERIAL = {0x80: 0x100, 0x40: 0x200, 0x20: 0x400, 0x10: 0x800, 0x08: 1, 0x04: 2, 0x02: 4, 0x01: 8}   # $F0's bit -> the pad's
RAW = dict(A=0x100, B=1, X=0x200, Y=2, L=0x400, R=0x800, Select=4, Start=8, up=0x10, down=0x20, left=0x40, right=0x80)

PADS = [(0x2993, 8), (0x00F0, 4), (0x00F6, 4), (0x0150, 2)]
FIELD = PADS + [(0x0100, 2), (0x0126, 1), (0x0129, 1), (0x0134, 2), (0x0162, 2), (0x0407, 1), (0x1800, 8), (0x1880, 8)]
WORLD = PADS + [(0x0100, 2), (0x027C, 3), (0x0283, 4), (0x0290, 4), (0x0294, 1), (0x02AF, 1)]
FIGHT = [(0x2993, 8), (0xCA21, 1), (0x95DB, 4), (0x95E0, 16), (0x9609, 1), (0xA013, 1), (0x99CF, 1)]
#        (the windows' side; the command cursors; the lists' cursors and windows; the target; an action; L + R's count)

SAVE = [('-', 90), ('dash+left', 20), ('-', 4), ('B+left', 20), ('-', 4), ('left', 10), ('-', 10), ('menu', 2), ('-', 90),
        ('cancel', 2), ('-', 90), ('party', 2), ('-', 100), ('cancel', 2), ('-', 90), ('party+menu', 2), ('-', 90)]
BOX = [('-', 40), ('party', 2), ('-', 30), ('Y', 2), ('-', 26), ('confirm', 1), ('-', 60), ('A', 1), ('-', 38), ('confirm', 1),
       ('-', 60), ('up', 2), ('-', 10), ('down', 2), ('-', 25), ('confirm', 20), ('-', 80), ('confirm', 1), ('-', 60)]
# menu_audit_cmp.py's `cfgpad2` (Menu X -> Y -> R -> L, ...), out of the menu by B, then the new map's own buttons
CONFIG = [(m, f) for m, f in ((0x200, 4), (0x80, 50), (0x80, 60), (0x80, 70), (0x100, 100), (0x80, 140), (0x20, 160), (0x20, 180),
          (0x20, 200), (0x100, 230), (0x20, 270), (0x20, 290), (0x80, 320), (0x80, 345), (0x20, 370), (0x80, 395), (0x40, 420),
          (0x10, 450), (0x100, 480), (0x80, 510), (0x80, 535), (0x100, 560), (0x1, 600), (0x1, 640))]
FOOT = [('-', 90), ('dash+left', 20), ('-', 4), ('left', 10), ('-', 20), ('menu', 2), ('-', 90), ('cancel', 2), ('-', 90),
        ('party', 2), ('-', 100), ('cancel', 2), ('-', 90), ('map', 2), ('-', 60), ('cancel', 2), ('-', 60)]
EPOCH = [('-', 110), ('confirm', 2), ('-', 28), ('right', 16), ('-', 16), ('party', 2), ('-', 100), ('pageL', 2), ('-', 40),
         ('pageR', 2), ('-', 40), ('L', 2), ('-', 40), ('R', 2), ('-', 40), ('cancel', 2), ('-', 120), ('map', 2), ('-', 100),
         ('cancel', 2), ('-', 110), ('menu', 2), ('-', 60)]
BATTLE = [('confirm', 8), ('-', 640), ('party', 4), ('-', 40), ('Y', 4), ('-', 40), ('down', 2), ('-', 10), ('down', 2), ('-', 10),
          ('confirm', 2), ('-', 20), ('pageL', 2), ('-', 14), ('pageR', 2), ('-', 14), ('L', 2), ('-', 14), ('R', 2), ('-', 14),
          ('cancel', 2), ('-', 14), ('B', 2), ('-', 14), ('A', 2), ('-', 20), ('cancel', 2), ('-', 20), ('up', 2), ('-', 10),
          ('up', 2), ('-', 10), ('confirm', 2), ('-', 20), ('cancel', 2), ('-', 20), ('L+R', 30), ('-', 30), ('confirm', 2),
          ('-', 20), ('menu', 2), ('-', 40)]
ENTER = [('-', 110), ('A', 2), ('-', 10), ('confirm', 6), ('-', 50)]
ATTACK = [('confirm', 8), ('-', 640), ('X', 2), ('-', 20), ('menu', 2), ('-', 20), ('cancel', 2), ('-', 30)]
BAG = dict([(0x2400 + i, 0xBD + i) for i in range(10)] + [(0x2500 + i, 5) for i in range(10)])

# place: {drive: (kind, source, presses, watched)}; kind 'save' = a battery save booted, 'state' = a state and its WRAM
PLACES = {
    'field': {'save': ('save', ('ch20', {}), SAVE, FIELD + [(0x0067, 1)]),
              'box': ('state', ('saves/field_re/s439_marle_choice_lake.state', 'saves/field_re/s439_marle_choice.lakewram', 439, {}),
                      BOX, FIELD),
              'config': ('config', ('saves/battle_re/party3_field.state', 'saves/battle_re/party3_field.lakewram', 130, {}),
                         CONFIG, FIELD)},
    'world': {'foot': ('save', ('ch09', {}), FOOT, WORLD),
              'enter': ('save', ('ch09', {}), ENTER, WORLD),
              'epoch': ('save', ('ch24', {0x603: 0xD5}), EPOCH, WORLD)},
    'fight': {'gato': ('state', ('saves/battle_re/gato_wait.state', None, 6, {**BAG, **battle_ab.pokes_for([0, 1, 2])}),
                       BATTLE, FIGHT),
              'attack': ('state', ('saves/battle_re/gato_wait.state', None, 6,
                          {**battle_ab.pokes_for([0, 1, 2]), 0x2991: 0xE0}), ATTACK,
                         FIGHT + [(0xA0D4, 1), (0xA114, 1)])},
}
LOAD = 324            # the port's frame of the A on the Load list (--boot); the cartridge's is BOOT_SHIFT later
BOOT_SHIFT = 99


def word(tok, m):
    w = 0
    for t in tok.split('+'):
        if t != '-':
            w |= RAW[t] if t in RAW else SERIAL[bytes.fromhex(m)[USES.index(t)]]
    return w


def make_save(ch, edits, m, path):
    d = bytearray(open(os.path.join(ROOT, SRM, ch + '.srm'), 'rb').read())
    b = bytes.fromhex(m)
    d[0x590] |= 0x10
    d[0x593:0x59B], d[0x5EB:0x5F3] = b, b
    for a, v in edits.items():
        d[a] = v
    d[0x1FF0:0x1FF2] = V.slot_sum(bytes(d), 0).to_bytes(2, 'little')
    d[0x1FE0] = 0
    open(path, 'wb').write(d)


def rows(text, pat, shift, total):
    """{frame: {address: hex}}, each frame complete (both monitors print the frames on which something changes)."""
    got, cur, out = {}, {}, {}
    for l in text.splitlines():
        m = re.match(pat, l)
        if m:
            got[int(m.group(1)) - shift] = {int(a, 16) & 0xFFFF: v for a, v in
                                            re.findall(r'\b(?:7E)?([0-9A-F]{4})=([0-9A-F]+)', m.group(2))}
    for f in range(min(got, default=0), total):
        cur.update(got.get(f, {}))
        out[f] = dict(cur)
    return out


def cut(btn, n):
    """The button script's first n frames (--btnscript's length is the run's)."""
    out = []
    for t in btn.split(','):
        b, k = t.split(':')
        if n > 0:
            out.append('%s:%d' % (b, min(n, int(k))))
        n -= int(k)
    return ','.join(out)


def drive(kind, src, presses, watch, m, tag, shots=(), extra=({}, {})):
    """(the cartridge's rows, the port's, the first frame compared, the end), on the port's frames. `shots`: frames whose
    pictures both sides leave in OUT, <tag>_c_f<n>.raw and <tag>_f<n>.raw (n on each side's own count, BOOT_SHIFT apart),
    with the sound of the run in <tag>_c.pcm and <tag>.pcm. `extra`: more environment, (the cartridge's, the port's)."""
    base = os.path.join(OUT, tag)
    env = dict(os.environ, CT_ORACLE_LOGICAL='1')
    penv = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', CT_SRAM=base + '.srm',
                CT_FIELD_MEMMON=','.join('%04X:%X' % w for w in watch), CT_SHOTS=base, CT_SHOTS_EXIT='1')
    ct, port = os.path.join(ROOT, 'build', 'ct.exe'), [os.path.join(ROOT, 'build', 'Belthasar.exe'), '--assets', 'ct_assets.dat']
    if kind == 'config':
        seq, t = [], 0
        for w, f in presses:
            seq += [(0, f - t), (w, 2)]
            t = f + 2
        seq += [(0, 90)] + [(word(t, m), n) for t, n in (('dash+left', 16), ('-', 4), ('B+left', 16), ('-', 10), ('menu', 2), ('-', 60))]
    else:
        seq = [(word(t, m), n) for t, n in presses]
    span = sum(n for _, n in seq)
    pad = lambda fmt: ','.join(fmt % s for s in seq)
    if kind == 'save':
        ch, edits = src
        make_save(ch, edits, m, base + '.srm')
        env['CT_ORACLE_SRAM'] = base + '.srm'
        state, shift, first, end = base + '.state', BOOT_SHIFT, LOAD + 96, LOAD + 7 + span
        subprocess.run([ct, '--fb', base + '.raw', '--frames', '133'], cwd=ROOT, env=dict(env, PEEK_SAVE=state), capture_output=True)
        btn = '0:300,8:2,0:120,100:2,0:5,' + pad('%X:%d')
        args = ['--boot', '--walkscript', 'n:198,s:1,n:125,a:2,n:5,' + pad('H%X:%d') + ',n:9']
    else:
        state, seed, scene, pokes = src
        pokes = {**pokes, **({} if kind == 'config' else {0x2993 + i: b for i, b in enumerate(bytes.fromhex(m))})}
        shift, first, end = 0, 2, span
        env['PEEK_POKE'] = ','.join('%X=%02X' % kv for kv in sorted(pokes.items()))
        if seed:
            w = bytearray(open(os.path.join(ROOT, seed), 'rb').read())
            o = w.index(b'RAM:131072:') + 11
        else:                                               # the state's own WRAM, as battle_ab.py takes it
            w, o = bytearray(b'#lakewram\nRAM:131072:' + lake.wram(os.path.join(ROOT, state))), 21
        for a, v in pokes.items():
            w[o + a] = v
        open(base + '.lakewram', 'wb').write(w)
        btn = pad('%X:%d')
        penv.update(CT_SRAM_FRESH='1', CT_AUDIO_SEEDSTATE=state, CT_AUDIO_LOCKSTEP='1')
        args = ['--scene', str(scene), '--loadwram', base + '.lakewram', '--walkscript', 'n:1,' + pad('H%X:%d') + ',n:9']
    env.update(extra[0]), penv.update(extra[1])
    penv['CT_SHOTS_AT'] = ','.join(map(str, [*shots, end]))
    if shots:                                               # (and the sound: tools/battle_jsl_audio_cmp.py's streams)
        env['PEEK_PCM'], penv['CT_AUDIO_PCM'] = base + '_c.pcm', base + '.pcm'
    k = shots and subprocess.Popen([ct, '--peek', state, base + '_c.raw', '--frames', str(max(shots) + shift), '--btnscript', cut(btn, max(shots) + shift)],
                                   cwd=ROOT, env=dict(env, PEEK_SHOTS=base + '_c', PEEK_SHOTS_AT=','.join(str(n + shift) for n in shots)),
                                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    c = subprocess.Popen([ct, '--monitor', ','.join('7E%04X:%d' % w for w in watch), '--from', state, '--btnscript', btn,
                          '--frames', str(end + shift), '--diff'], cwd=ROOT, env=env, stdout=subprocess.PIPE,
                         stderr=subprocess.DEVNULL, text=True, errors='replace')
    p = subprocess.run(port + args, cwd=ROOT, env=penv, capture_output=True, text=True, errors='replace').stdout
    if k:
        k.wait()
    return (rows(c.communicate()[0], r'\s*f(\d+)\s+(.*)', shift, end), rows(p, r'fmemmon f(\d+) loc=\w+\s+(.*)', 0, end), first, end)


def changes(side, a, i, first, end):
    out, last = [], None
    for f in range(first, end):
        v = side.get(f, {}).get(a, '')[2 * i:2 * i + 2]
        if v != last:
            out.append((f, v))
            last = v
    return out


def one(place, name, mname, verbose):
    kind, src, presses, watch = PLACES[place][name]
    c, p, first, end = drive(kind, src, presses, watch, MAPS[mname] if mname in MAPS else CONFIG_MAP, '%s_%s_%s' % (place, name, mname))
    head = 'button-map: %s %s %s: ' % (place, name, mname)
    if not c or not p or end - 1 not in c or end - 1 not in p:
        return head + 'NO DATA (cartridge %d frames, port %d)' % (len(c), len(p))
    got = {s[end - 1].get(0x2993) for s in (c, p)}
    head += '`$2993` %s, ' % (got.pop() if len(got) == 1 else 'DIFFERENT')
    if place != 'fight':
        menu = {f for f in range(first, end) if c.get(f, {}).get(0x1800, '').endswith('C072D2B0') or c.get(f, {}).get(0x027C, '')[:2] in ('05', '09')}
        up, menu = menu, menu | {f + 1 for f in menu}
        bad = {a: [f for f in range(first, end - 1) if c.get(f, {}).get(a) != p.get(f, {}).get(a)
                   and not (f in menu and a in (0x00F6, 0x1800, 0x1880, 0x027C)) and not (a == 0x0067 and f not in up)] for a, _ in watch}
        n = len(set(f for b in bad.values() for f in b))
        s = head + '%d frames, %d differ' % (end - 1 - first, n)
        for a, b in sorted(bad.items()):
            if b:
                s += '\n  $%04X on %d from f%d: cartridge %s port %s' % (a, len(b), b[0], c.get(b[0], {}).get(a), p.get(b[0], {}).get(a))
    else:
        first, tot, wrong = 640, 0, []                      # the command menu is up on both sides
        for a, n in watch:
            for i in range(n):
                x, y = changes(c, a, i, first, end), changes(p, a, i, first, end)
                tot += len(x) - 1
                if [v for _, v in x] != [v for _, v in y] or any(abs(f - g) > 4 for (f, _), (g, _) in zip(x, y)):
                    wrong.append('  $%04X cartridge %s\n        port      %s' % (a + i, x, y))
        s = head + '%d changes, %s' % (tot, 'same within a pass' if not wrong else '%d byte(s) DIFFERENT' % len(wrong))
        s += ''.join('\n' + w for w in wrong)
    if verbose:
        for a, n in watch:
            for i in range(n):
                x = changes(c, a, i, first, end)
                if len(x) > 1 and a not in (0xF0, 0xF6):
                    s += '\n    $%04X %s' % (a + i, ' '.join('f%d:%s' % e for e in x[:16]))
    return s


CONFIG_MAP = '8008104002041020'   # what the `config` drive leaves on the screen: Menu on R, Dash on X


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('place', choices=sorted(PLACES))
    ap.add_argument('--map', nargs='+', default=['swap', 'all'], choices=sorted(MAPS))
    ap.add_argument('--drive', nargs='+', help='only these drives')
    ap.add_argument('-v', action='store_true', help="the cartridge's changes, byte by byte")
    a = ap.parse_args()
    os.chdir(ROOT)
    os.makedirs(OUT, exist_ok=True)
    jobs = [(a.place, d, m) for d in PLACES[a.place] if not a.drive or d in a.drive for m in (['screen'] if d == 'config' else a.map)]
    with ThreadPoolExecutor(3) as x:
        for s in x.map(lambda j: one(*j, a.v), jobs):
            print(s, flush=True)


if __name__ == '__main__':
    main()
