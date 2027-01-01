#!/usr/bin/env python3
"""An art pack's scenery on the screen (src/mods/artmap.c, src/mods/maphd.c, src/app/field_maphd.c) -- a check.

    python tools/artmap_check.py [unedited:|noise:|own<r>:]<scene>:<frames>[+<WRAM image>[,]][~<t>[!]][@<widescreen>] ...
    python tools/artmap_check.py list:<location> running:<scene>:<frames> refusals

A case writes a pack of the sheets its location uses to a temporary folder from this tree's ct_assets.dat (build/Belthasar.exe
--art-export-map <pack> location <scene>) and shows it for the scene's first frames. No art is kept.

- `unedited`: the pack as exported, at 4x. Every picture has to equal the plain game's, enlarged.
- `noise`: every pixel the game's art does not leave clear in another colour of its palette row, at random, at 2x. The game's
  own picture is then drawn with one of the art's four pixels standing for each of its own (CT_HDART_REF=pack,
  CT_HDART_PHASE), four runs; the picture at 2x has to be those four, pixel by pixel: the rows, the flips, the animated tiles,
  the windows and the colour math of the game's drawing, with each pixel of the finer art in its place. (The clear pixels stay:
  what a sprite stands behind follows the game's shapes.)
  Two things are told apart from a wrong pixel and counted: `kept`, the game's own art (a sprite mixed with the scenery behind
  it takes the game's scenery), and `mirrored`, the background the port goes on with past the edge of a room that shows one
  still, which is drawn the other way round, the art's pixels too.
Without either word a case takes both. `own<r>` takes both with the sheets in colours of their own, exported for the palette row r
(<sheet>.row<r>.png) and saved again as an editor may (full colour, 16 bits, a palette): unedited they are the plain picture in
every row; the noise is of colours no palette of the game has, part transparent (less than half: clear), and `as painted` counts the pixels of the picture that show one
of them unchanged, as the cells of that row do where nothing is mixed with them. `own<r><s>`: a picture for each of two rows.

`+flare` in place of a WRAM image: the forest fight under Lucca's Flare (scene 19, whose effect reaches the extra lines at frames 896 to 904), as
tools/display_tall_cmp.py has it.
`~<t>` takes the picture between each frame and the last at that moment (of 256), `~<t>!` made by moving the frame's pixels
(motion.c). Those are 16 pixels to one of the game's; in `noise` each has to be one of the four, and `off their place` counts the ones a moving
map shows at another part of a pixel. `@16:9`, `@display`: in that widescreen (`display`: on a 1920 x 1080 screen, with the lines above and below, and the sides past the room).

`list:<location>`: the export's lists against each other and against the files: the location's sheets, those sheets' locations, the
characters' palette rows against the rows the picture shows them in. A second export writes nothing over what is there.
`running:<scene>:<frames>`: every sheet exported a quarter of the way into a run (CT_ART_EXPORT_AT: the options' button), whose pictures
have to be the ones of a run without (no ROM file: a table out of use reads as zeros). The folder is a pack at 2x already, with a picture, its text, the
list and pack.ini edited: those stay as they are, and the others are the command line's at 2x.
`refusals`: sheets a pack may hold by mistake, each with its reason by --art-check, and the command lines it does not take.
"""
import importlib.util
import os
import random
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib

import numpy as np

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
spec = importlib.util.spec_from_file_location('artpack_check', os.path.join(ROOT, 'tools', 'artpack_check.py'))
art = importlib.util.module_from_spec(spec)
spec.loader.exec_module(art)
CASE = re.compile(r'(?:(unedited|noise|own[0-7]+):)?(\d+):(\d+)(?:\+([^~@,]+),?)?(?:~(\d+)(!)?)?(?:@(\S+))?$')
WIDE = {'display': ['video.widescreen=display', 'video.extra_lines_past_edge=sides']}


def port(*args):
    r = subprocess.run([art.EXE, '--assets', 'ct_assets.dat', *args], cwd=ROOT, capture_output=True, text=True, errors='replace', timeout=60)
    return r, (r.stdout + r.stderr).strip()


def export(folder, what, which, scale, *more):
    r, said = port('--art-export-map', folder, what, str(which), str(scale), *more)
    if r.returncode:
        sys.exit('artmap-check: ' + said)
    return said


def sheet(path):
    """An exported sheet: its width, its height, the palette, the places in it (as the port writes it: 8 bits, no filter)."""
    d = open(path, 'rb').read()
    w, h = struct.unpack('>II', d[16:24])
    plte, idat = d.index(b'PLTE') + 4, d.index(b'IDAT')
    pal = d[plte:plte + int.from_bytes(d[plte - 8:plte - 4], 'big')]
    rows = np.frombuffer(zlib.decompress(d[idat + 4:idat + 4 + int.from_bytes(d[idat - 4:idat], 'big')]), np.uint8).reshape(h, w + 1)
    assert not rows[:, 0].any()
    return w, h, pal, rows[:, 1:]


def save(path, w, h, pal, px, rng):
    n = len(pal) // 3
    data = px.astype(np.uint8).tobytes()
    art.write_png(path, w, h, lambda y: data[y * w:y * w + w], 3, 8,
                  art.chunk(b'PLTE', pal) + art.chunk(b'tRNS', bytes(0 if i % (n // 8) == 0 else 255 for i in range(n))), rng)


def noise(folder):
    rng, dice = random.Random(5), np.random.RandomState(7)
    for name in sorted(os.listdir(os.path.join(folder, 'map'))):
        if name.endswith('.png'):
            path = os.path.join(folder, 'map', name)
            w, h, pal, px = sheet(path)
            row = len(pal) // 24
            save(path, w, h, pal, np.where(px % row, px // row * row + dice.randint(1, row, px.shape), px), rng)


def own_colours(folder, dice):
    """The sheets of a pack in colours of their own: as they are, or (`dice`) in random ones that are no palette's (each value's low
    three bits are never its high three, as the console's five bits give)."""
    rng = random.Random(5)
    for k, name in enumerate(sorted(n for n in os.listdir(os.path.join(folder, 'map')) if n.endswith('.png'))):
        path = os.path.join(folder, 'map', name)
        w, h, pal, px = sheet(path)
        rgb = np.frombuffer(pal, np.uint8).reshape(-1, 3)[px]
        if dice:
            five = dice.randint(0, 32, (h, w, 3))
            rgb = five << 3 | (five >> 2 ^ 4)
        elif k % 3 == 2:
            continue                                           # (as the port writes it: its palette is the picture's own too)
        shown = px[..., None] > 0
        clear = np.where(shown, dice.randint(128, 256, shown.shape), dice.randint(0, 128, shown.shape)) if dice else shown * 255
        a = np.concatenate([rgb if dice else rgb * shown, clear], -1).astype(np.uint8)
        if dice or k % 3:
            data = a.tobytes()
            art.write_png(path, w, h, lambda y: data[y * w * 4:y * w * 4 + w * 4], 6, 8, b'', rng)
        else:
            art.colours(path, w, h, list(map(tuple, a.reshape(-1, 4).tolist())), rng)


def picture(d, f):
    b = open(os.path.join(d, 'up_f%d.raw' % f), 'rb').read()
    w, h = struct.unpack('<II', b[:8])
    return np.frombuffer(b[8:], np.uint8).reshape(h, w, 3)


def drawn(d):
    for l in open(os.path.join(d, 'run.log'), errors='replace'):
        if l.startswith('artmap:'):
            return l.split('pixels with art ')[1].strip()
    return 'none'


def run(case, root):
    m = CASE.match(case)
    if not m:
        sys.exit('artmap-check: not a case: ' + case)
    only, scene, frames, wram, moment, moved, wide = m.groups()
    frames, ini, env = int(frames), WIDE.get(wide, ['video.widescreen=' + wide] if wide else []), []
    if moment:
        env = ['CT_UPSHOTS_T=' + moment] + (['CT_NATIVE_OFF=1'] if moved else [])
    own_row = only[3:] if only and only.startswith('own') else ''
    case = case.split(':', 1)[1] if only and not own_row else case
    tmp = tempfile.mkdtemp(dir=root)
    if wram == 'flare':                                        # (display_tall_cmp.py's fight, whose effect takes the extra lines)
        import display_tall_cmp
        args, more = display_tall_cmp.fight_args('fight-flare', tmp)
        wram, scene = args[-1], args[1]
        env += ['%s=%s' % kv for kv in more.items()]

    def go(name, scale, extra, every):
        d = os.path.join(tmp, name)
        os.makedirs(d)
        return d, art.port_ab.run_uploaded(art.EXE, scene, frames, every, d, scale, ini, extra + env, wram)

    def pack(name, scale):
        for r in own_row or [None]:
            export(os.path.join(tmp, name), 'location', scene, scale, *(['row', r] if r else []))
        return 'CT_ART_PACK=' + os.path.join(tmp, name)
    ok = True
    try:
        if only != 'noise':
            four = pack('exported', 4)
            if own_row:
                own_colours(os.path.join(tmp, 'exported'), None)
            sides = [go('plain', 4, [], 5), go('own', 1, [four], 5)]
            for _, p in sides:
                p.wait(300)
            rows = [dict(l.rstrip().split(' ', 1) for l in open(os.path.join(d, 'up.txt'))) for d, _ in sides]
            bad = [f for f in rows[0] if rows[0][f] != rows[1].get(f)] + [f for f in rows[1] if f not in rows[0]]
            ok = bool(rows[0]) and not bad
            print('artmap-check: %s unedited %s: %d pictures, %d differ%s; pixels %s'
                  % (case, 'ok' if ok else 'FAIL', len(rows[0]), len(bad), ': ' + ', '.join(bad[:6]) if bad else '', drawn(sides[1][0])))
        if only != 'unedited':
            step = max(1, frames // 3)
            at = list(range(step, frames + 1, step))
            env.append('CT_UPSHOTS_AT=' + ','.join(map(str, at)))
            two = pack('noise', 2)
            own_colours(os.path.join(tmp, 'noise'), np.random.RandomState(7)) if own_row else noise(os.path.join(tmp, 'noise'))
            sides = [go('big', 1, [two], step), go('game', 1, [], step)]
            sides += [go('part%d' % p, 1, [two, 'CT_HDART_REF=pack', 'CT_HDART_PHASE=%d,%d' % (p & 1, p >> 1)], step) for p in range(4)]
            for _, p in sides:
                p.wait(300)
            wrong = kept = other = off = new = seen = painted = 0
            for f in at:
                try:
                    big, game, *part = [picture(d, f) for d, _ in sides]
                except OSError:
                    continue
                part = np.array(part)
                if not moment:
                    big = big.reshape(*game.shape[:1], 2, game.shape[1], 2, 3) if big.shape[0] == 2 * game.shape[0] else None
                    if big is None:
                        continue
                    big = big.transpose(1, 3, 0, 2, 4).reshape(part.shape)   # by part, as the four runs are
                    good, back = (big == part).all(-1), (big == part[[1, 0, 3, 2]]).all(-1)
                else:
                    if big.shape != game.shape:
                        continue
                    y, x = np.indices(game.shape[:2])
                    each = (part == big[None]).all(-1)
                    good, back = each.any(0), np.zeros(game.shape[:2], bool)
                    off += int((good & ~each[y % 4 // 2 * 2 + x % 4 // 2, y, x]).sum())
                seen += 1
                painted += int(((big & 7) == (big >> 5 ^ 4)).all(-1).sum())
                back &= ~good if (~good & back).sum() > 1000 else False   # (not a few that are alike by chance)
                own = (big == game).all(-1) & ~good & ~back
                new += int((big != game).any(-1).sum())
                kept += int(own.sum())
                other += int(back.sum())
                wrong += int((~good & ~own & ~back).sum())
            fine = seen == len(at) and not wrong and new > 0
            ok = ok and fine
            print('artmap-check: %s noise %s: %d pictures of %d, %d pixels of other art, %d wrong, %d kept, %d mirrored%s'
                  % (case, 'ok' if fine else 'FAIL', seen, len(at), new, wrong, kept, other, (', %d off their place' % off if moment else '') + (', %d as painted' % painted if own_row else '')))
        return ok
    finally:
        if not os.environ.get('ARTPACK_KEEP'):
            shutil.rmtree(tmp, ignore_errors=True)


def lists(loc, root):
    tmp = os.path.join(root, 'list%d' % loc)
    said = export(tmp, 'location', loc, 1).replace(tmp, '<pack>')
    at = os.path.join(tmp, 'map')
    names = sorted(n[:3] for n in os.listdir(at) if n.endswith('.png'))
    head, tail = open(os.path.join(at, 'list.txt'), encoding='utf-8').read().split('\nLOCATIONS\n')
    of = {l[:3]: re.findall(r'\b\d{3}\b', l[27:]) for l in tail.splitlines() if l.strip()}
    uses = {m[1]: re.findall(r'(?:^|, )(\d{3})\b', m[2]) for m in re.finditer(r'^(\d{3})  .*\n +(.*)$', head, re.M)}
    crossed = sorted((s, l) for l, ss in of.items() for s in set(ss)) == sorted((s, l) for s, ls in uses.items() for l in ls)
    rows = wrong = 0
    for n in names:
        w, h, pal, px = sheet(os.path.join(at, n + '.png'))
        text = open(os.path.join(at, n + '.txt'), encoding='utf-8').read()
        if re.findall(r'(?:^|, )(\d{3})\b', text.split('Locations: ')[1].split('\n')[0]) != uses[n]:
            wrong += 1
        chars = int(re.search(r'(\d+) characters', text)[1])
        table = [re.findall(r'.{7}', l[5:].ljust(112)) for l in text.split('\n') if re.match(r' *\d+  [-\d]', l)][-((chars + 15) // 16):]
        for c in range(chars):
            cell = px[c // 16 * 8:c // 16 * 8 + 8, c % 16 * 8:c % 16 * 8 + 8]
            used = set((cell[cell > 0] // (len(pal) // 24)).tolist())
            first = table[c // 16][c % 16].strip().split(',')[0]
            rows += first != '-'
            wrong += len(used) > 1 or (first != '-' and bool(used) and used != {int(first)})
    again = export(tmp, 'location', loc, 1).replace(tmp, '<pack>')
    ok = names == sorted(set(of['%03d' % loc])) and crossed and not wrong
    print('artmap-check: list:%d %s: %s; the locations and the sheets say the same: %s; %d characters with their rows, %d wrong; again: %s'
          % (loc, 'ok' if ok else 'FAIL', said, 'yes' if crossed else 'no', rows, wrong, again))
    return ok


def running(case, root):
    scene, frames = map(int, case.split(':')[1:])
    tmp = os.path.join(root, 'running%d' % scene)
    every = frames // 20
    runs = []
    pack, line = os.path.join(tmp, 'pack'), os.path.join(tmp, 'line')
    export(line, 'sheet', '0-255', 2)
    mine = {n: open(os.path.join(line, n), 'rb').read() for n in ('pack.ini', 'map/list.txt', 'map/109.txt', 'map/109.png')}
    os.makedirs(os.path.join(pack, 'map'))
    for n in mine:
        mine[n] += b'\n; mine\n'
        open(os.path.join(pack, n), 'wb').write(mine[n])
    for name, extra in (('plain', []), ('exports', ['CT_ART_EXPORT_AT=%d:%s' % (frames // 4, pack)])):
        d = os.path.join(tmp, name)
        os.makedirs(d)
        runs.append((d, art.port_ab.run_uploaded(art.EXE, scene, frames, every, d, 1, [], extra + ['CT_ROM=' + os.path.join(tmp, 'none')], None)))
    for _, p in runs:
        p.wait(120)
    a, b = (open(os.path.join(d, 'up.txt')).read().split('\n')[:-1] for d, _ in runs)
    said = re.search(r'art-export: .*', open(os.path.join(tmp, 'exports', 'run.log'), errors='replace').read())

    def files(top):
        return {os.path.relpath(os.path.join(d, n), top).replace(os.sep, '/'): open(os.path.join(d, n), 'rb').read() for d, _, ns in os.walk(top) for n in ns}
    got, want = files(pack), files(line)
    changed = [n for n in mine if got.get(n) != mine[n]]
    same = got.keys() == want.keys() and all(got[n] == want[n] for n in want if n not in mine)
    ok = len(a) >= 20 and a == b and same and not changed
    print('artmap-check: %s %s: %s; %d pictures, %d other; %d differ; edited files %d, changed: %s; the others are the command line\'s at 2x: %s'
          % (case, 'ok' if ok else 'FAIL', said[0] if said else 'nothing written', len(a), abs(len(a) - len(b)), sum(x != y for x, y in zip(a, b)), len(mine), ', '.join(changed) or 'none', 'yes' if same else 'no'))
    return ok


def refusals(root):
    tmp = os.path.join(root, 'refusals')
    export(tmp, 'sheet', '0-40', 1)
    at = os.path.join(tmp, 'map')
    sheets = sorted(n for n in os.listdir(at) if n.endswith('.png'))
    rng = random.Random(5)

    def said(*args):
        r, text = port(*args)
        return '%s; exit %d' % (text.replace(tmp, '<pack>').replace('\n', ' | '), r.returncode)
    print('artmap-check: as exported: ' + said('--art-check', tmp))

    def tried(what, wrong):
        path = os.path.join(at, sheets[-1])
        good = open(path, 'rb').read()
        wrong(path, *sheet(path))
        text = port('--art-check', tmp)[1]
        why = re.search(re.escape(sheets[-1]) + r' refused: (.*)', text)
        print('artmap-check: %s: %s' % (what, why[1] if why else 'NOT REFUSED'))
        open(path, 'wb').write(good)
    tried('another size', lambda p, w, h, pal, px: save(p, w, h - 8, pal, px[:-8], rng))
    tried('another palette', lambda p, w, h, pal, px: save(p, w, h, bytes(255 - v for v in pal), px, rng))
    tried('its rows in another order', lambda p, w, h, pal, px: save(p, w, h, pal[48:] + pal[:48], px, rng))
    tried('full colour with no row in its name', lambda p, w, h, pal, px: art.write_png(p, w, h, lambda y: b'\x40\x50\x60' * w, 2, 8, b'', rng))
    tried('part transparent', lambda p, w, h, pal, px: art.write_png(p, w, h, lambda y: b'\1' * w, 3, 8, art.chunk(b'PLTE', pal) + art.chunk(b'tRNS', b'\0\x80'), rng))
    tried('a colour past the palette', lambda p, w, h, pal, px: art.write_png(p, w, h, lambda y: b'\xfe' * w, 3, 8, art.chunk(b'PLTE', pal + bytes(768 - len(pal))), rng))
    tried('a text', lambda p, *_: open(p, 'wb').write(b'Crono'))
    full = os.path.join(at, sheets[-1])
    w, h, pal, px = sheet(full)
    for name, size in (('.row3.png', h), ('.row4.png', h + 8)):
        art.write_png(full[:-4] + name, w, size, lambda y: b'\x40\x50\x60\x30\x40\x50\x60\x90' * (w // 2), 6, 8, b'', rng)
    print('artmap-check: colours of its own for a row, and a picture of another size: ' + said('--art-check', tmp))
    for name in ('.row3.png', '.row4.png'):
        os.remove(full[:-4] + name)
    path = os.path.join(at, sheets[0])
    w, h, pal, px = sheet(path)
    save(path, w, h, pal + bytes([1] * (768 - len(pal))), px, rng) if len(pal) < 768 else None
    print('artmap-check: the palette padded to 256: ' + said('--art-check', tmp))
    save(path, w, h, pal, np.ones_like(px), rng)
    print('artmap-check: painted all over: ' + said('--art-check', tmp))
    for name in ('7.png', '255.png', '000.row8.png'):
        shutil.copy(path, os.path.join(at, name))
    print('artmap-check: names the game never looks for: ' + said('--art-check', tmp))
    for args in (['location'], ['room', '4'], ['location', '4', '5'], ['sheet', '5-2'], ['sheet', '3', '2'], ['sheet', '3', '1', 'row', '8'], ['sheet', '3', 'row']):
        print('artmap-check: --art-export-map <pack> %s: exit %d' % (' '.join(args), port('--art-export-map', tmp, *args)[0].returncode))
    return True                                                # (the suite holds the lines)


def main():
    root = tempfile.mkdtemp(prefix='artmap_')
    try:
        return all([refusals(root) if c == 'refusals' else running(c, root) if c.startswith('running:') else lists(int(c[5:]), root) if c.startswith('list:') else run(c, root)
                    for c in sys.argv[1:]]) and bool(sys.argv[1:])
    finally:
        if os.environ.get('ARTPACK_KEEP'):
            print('artmap-check: kept ' + root)
        else:
            shutil.rmtree(root, ignore_errors=True)


if __name__ == '__main__':
    sys.exit(0 if main() else 1)
