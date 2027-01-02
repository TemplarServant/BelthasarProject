#!/usr/bin/env python3
"""An art pack's pictures on the screen (src/mods/artpack.c, src/mods/hdraster.c) -- a check.

    python tools/artpack_check.py <scene>:<frames>:<sheets>[+<WRAM image>] ...      (sheets: `0`, `0-6`)
    python tools/artpack_check.py unedited:<scene>:<frames>:<sheets> painted:<scene>:<frames>:<sheet> tinted:<scene>:<frames>:<sheet> refusals

A case writes packs of its sheets to a temporary folder from this tree's ct_assets.dat (build/Belthasar.exe --art-export) and
shows them for the first frames of the scene. The pictures are saved by this tool's own PNG writer, as an editor would:
compressed, with every filter, 4, 8 and 16 bits.

A plain case takes two packs, `unedited:` the first alone, a line each: the pictures and how many differ, the figures drawn from it, on how many
pixels (more for `noise`, whose outline is the whole piece), and what they met. The pixels are the game's; those of a frame between two (`~<t>`)
the enlarged picture's, 16 to one of the game's at 4x.

- `unedited`: the pack as exported, at 4x, a third of its pictures in the figure's palette and the rest in colours of their
  own. Every picture has to equal the plain game's, enlarged.
- `noise`: each picture replaced by random places of the palette at 2x, a third of them clear. The sprite pass of the 256x224
  picture then draws the same art with one of its four pixels standing for each of the game's (CT_HDART_REF=pack,
  CT_HDART_PHASE), four runs; a picture at 2x has to be those four, pixel by pixel. It says that every pixel of finer art
  lands in its place, with the masks, the priorities and the colours of the game's own drawing. A scene that shows the
  title does not fit: the title is drawn finer at 2x, with or without a pack.

`painted`: colours of the pictures' own that say their place in the file. On the screen each has to stand as far from it as the
others, and the same colours part transparent have to be mixed that much with the picture without the figure. (One figure of
the sheet, in its usual palette.)
`tinted`: colours far from four of the sheet's, in a scene that shows it with another palette. Each has to stay as far from the
one it follows as the change of the palette leaves it (hdraster.c hdKeeps), the twelve colours of the moment read from packs
in the figure's palette, a colour each. (Not mixed with the sub screen.)
`~<t>` after a case takes the picture between each frame and the last at that moment (of 256) instead of the frame's own (a run that
drew no such picture fails); `~<t>!` has it made by moving the frame's pixels (motion.c), as where the map's layers are not at hand;
`@16:9` or `@21:9` after it shows the case in that widescreen. (Not `~<t>` in a plain case: the enlarged picture places a
moving figure finer than the 256x224 one its `noise` is held to.)
`tech:<member>,<k>`: a fight (saves/battle_re/gato_wait.state) in which that member alone uses his k-th tech, with a pack of the
sheets of sprites it loads, found by the list the export writes (tech/list.txt): `unedited` at 4x and, on the game's own frames, `noise`
at 2x, held to the same two truths as a figure. It says how many sprites took the pack's art and how many tiles had no known sheet.
`techbg:<member>,<k>`, or `techbg:x<id>` for a combination (hexadecimal): the same with the eight sheets its background loads and no others, which the picture's own reference draws windows, scroll and colour
math and all: over the sprites and under them, `@16:9` past the view too. `techall:`, written as `techbg:`: the sprites, the background and the
party's figures in one pack, each of them over and under the others' art.
`refusals`: files a pack may hold by mistake (damaged, another size, ...), each named with its reason by
build/Belthasar.exe --art-check, the rest of the pack still good. Then the folder itself: files whose names the game never
looks for, paint where the figure has no piece, a pack.ini as Windows' Notepad may save it and one that is no file, an
export over a pack (what is there stays) and the command lines it does not take. `techfiles`: the same of the techs' sheets, and that
the export is the same with no dump of the cartridge: sprites and backgrounds.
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

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXE = os.path.join(ROOT, 'build', 'Belthasar.exe')
CASE = re.compile(r'(\d+):(\d+):(\d+(?:-\d+)?)(?:\+(.+))?$')
MOMENT = re.compile(r'(.*?)(?:~(\d+)(!)?)?(?:@(16:9|21:9))?$')
INI, ENV, AT = [], [], ['']                                    # what every run of the case at hand takes, and how it was written
spec = importlib.util.spec_from_file_location('port_ab', os.path.join(ROOT, 'tools', 'port_ab.py'))
port_ab = importlib.util.module_from_spec(spec)
spec.loader.exec_module(port_ab)


def chunk(name, data):
    return struct.pack('>I', len(data)) + name + data + struct.pack('>I', zlib.crc32(name + data))


def paeth(a, b, c):
    pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
    return a if pa <= pb and pa <= pc else b if pb <= pc else c


def write_png(path, w, h, rows_of, kind, depth, extra, rng):
    """`rows_of(y)`: row y's samples as bytes; `kind`, `depth`: the header's; `extra`: the chunks before the data."""
    samples = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[kind]
    back = max(1, samples * depth // 8)
    rows, up = [], bytes((w * samples * depth + 7) // 8)
    for y in range(h):
        r = rows_of(y)
        how = rng.randrange(5)
        left, corner = bytes(back) + r, bytes(back) + up       # (zip stops at the row's end)
        rows.append(bytes([how]) + (
            r if how == 0 else
            bytes([(v - a) & 255 for v, a in zip(r, left)]) if how == 1 else
            bytes([(v - b) & 255 for v, b in zip(r, up)]) if how == 2 else
            bytes([(v - (a + b) // 2) & 255 for v, a, b in zip(r, left, up)]) if how == 3 else
            bytes([(v - paeth(a, b, c)) & 255 for v, a, b, c in zip(r, left, up, corner)])))
        up = r
    c = zlib.compressobj(rng.randrange(10), zlib.DEFLATED, 15, 9, rng.choice((zlib.Z_DEFAULT_STRATEGY, zlib.Z_FIXED, zlib.Z_HUFFMAN_ONLY)))
    z = c.compress(b''.join(rows)) + c.flush()
    cut = rng.randrange(len(z))
    with open(path, 'wb') as f:
        f.write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, depth, kind, 0, 0, 0)) + extra +
                chunk(b'tEXt', b'Comment\0noise') + chunk(b'IDAT', z[:cut]) + chunk(b'IDAT', z[cut:]) + chunk(b'IEND', b''))


def export(folder, sheets, scale, how='--art-export'):
    r = subprocess.run([EXE, '--assets', 'ct_assets.dat', how, folder, sheets, str(scale)], cwd=ROOT, capture_output=True,
                       text=True, errors='replace', timeout=60)
    if r.returncode:
        sys.exit('artpack-check: ' + (r.stdout + r.stderr).strip())


def places(path, w, h, px, pal, rng):
    """`px`: places in the palette `pal`."""
    depth = rng.choice((4, 8))

    def row(y):
        r = px[y * w:y * w + w]
        if depth == 8:
            return r
        r += b'\0' * (w & 1)
        return bytes(r[i] << 4 | r[i + 1] for i in range(0, len(r), 2))
    write_png(path, w, h, row, 3, depth, chunk(b'PLTE', pal) + chunk(b'tRNS', b'\0'), rng)


def colours(path, w, h, px, rng):
    """`px`: (r, g, b, a) a pixel, in one of the ways an editor may save them."""
    flat = set(px)
    way = rng.choice(['rgba', 'rgba16'] + ['key', 'key16'] * (all(c[3] in (0, 255) for c in flat) and (255, 0, 255, 255) not in flat) +
                     ['indexed'] * (len(flat) <= 256))
    if way in ('key', 'key16'):                               # no alpha: one colour stands for clear
        flat = {c: c[:3] if c[3] else (255, 0, 255) for c in flat}
    wide = way.endswith('16')
    kind, depth, extra = {'k': 2, 'r': 6, 'i': 3}[way[0]], 16 if wide else 8, b''
    if way == 'indexed':
        table = sorted(flat, key=lambda c: rng.random())
        at = {c: i for i, c in enumerate(table)}
        extra = chunk(b'PLTE', b''.join(bytes(c[:3]) for c in table)) + chunk(b'tRNS', bytes(c[3] for c in table))
        flat = {c: (at[c],) for c in table}
    if kind == 2:
        extra = chunk(b'tRNS', bytes((255, 255, 0, 0, 255, 255) if wide else (0, 255, 0, 0, 0, 255)))

    said = {c: bytes(v for v in (flat[c] if isinstance(flat, dict) else c) for _ in range(1 + wide)) for c in flat}

    def row(y):
        return b''.join([said[c] for c in px[y * w:y * w + w]])
    write_png(path, w, h, row, kind, depth, extra, rng)


def repaint(folder, draw):
    """Every picture of an exported pack drawn again: draw(path, frame, w, h, places in the palette, the palette)."""
    for at, _, names in sorted(os.walk(folder)):
        for name in sorted(names):
            if not name.endswith('.png'):
                continue
            path = os.path.join(at, name)
            d = open(path, 'rb').read()                       # (as the port writes it: four bits a pixel, no filter)
            w, h = struct.unpack('>II', d[16:24])
            plte, idat = d.index(b'PLTE') + 4, d.index(b'IDAT')
            rows = zlib.decompress(d[idat + 4:idat + 4 + int.from_bytes(d[idat - 4:idat], 'big')])
            n = 1 + (w + 1) // 2
            px = b''.join(bytes(v for b in rows[y * n + 1:y * n + n] for v in (b >> 4, b & 15))[:w] for y in range(h))
            draw(path, int(name[:3]), w, h, px, d[plte:plte + 48])


def unedited(folder):
    rng = random.Random(5)

    def draw(path, frame, w, h, px, pal):
        if frame % 3 == 1:
            return places(path, w, h, px, pal, rng)
        colours(path, w, h, [(*pal[v * 3:v * 3 + 3], 255) if v else (0, 0, 0, 0) for v in px], rng)
    repaint(folder, draw)


def noise(folder):
    rng, art = random.Random(5), random.Random(7)             # (apart: how much the writer draws depends on its zlib)

    def draw(path, frame, w, h, px, pal):                     # (the weapon's three colours where the game's art has them)
        new = [art.choice((0, 0, 0, 0, 0, 0, 0, *range(1, 16))) for _ in px]
        places(path, w, h, bytes(v if v < 13 or max(px) > 12 else v - 12 for v in new), pal, rng)
    repaint(folder, draw)


def refusals():
    tmp = tempfile.mkdtemp(prefix='artpack_')
    try:
        export(tmp, '0', 1)

        def at(n):
            return os.path.join(tmp, 'field', '000', '%03d.png' % n)

        def made(w, h, depth=8, kind=3, lace=0, row=None, rows=None, plte=b'\0' * 48):
            data = (row or b'\0' + b'\1' * w) * (h if rows is None else rows)
            return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, depth, kind, 0, 0, lace)) +
                    chunk(b'PLTE', plte) + chunk(b'IDAT', zlib.compress(data)) + chunk(b'IEND', b''))
        bad = {'cut short': lambda d, w, h: d[:len(d) // 2], 'a bit flipped': lambda d, w, h: d[:60] + bytes([d[60] ^ 1]) + d[61:],
               'twice as wide': lambda d, w, h: made(w * 2, h), 'a kind there is not': lambda d, w, h: made(w, h, kind=5),
               'colours of 4 bits': lambda d, w, h: made(w, h, 4, 2, row=bytes(1 + (3 * w + 1) // 2)),
               'a palette cut short': lambda d, w, h: made(w, h, plte=bytes(47)),
               'interlaced': lambda d, w, h: made(w, h, lace=1), 'colour 16 of 0-15': lambda d, w, h: made(w, h, row=b'\0' + b'\x10' * w),
               'a text': lambda d, w, h: b'Crono', 'an unknown filter': lambda d, w, h: made(w, h, row=b'\5' + b'\1' * w),
               'a row missing': lambda d, w, h: made(w, h, rows=h - 1), 'a row too many': lambda d, w, h: made(w, h, rows=h + 1),
               'an empty file': lambda d, w, h: b'',
               'blocks that hold nothing': lambda d, w, h: (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 3, 0, 0, 0)) +
                                                            chunk(b'PLTE', b'\0' * 48) + chunk(b'IDAT', b'\x78\1' + b'\2\x08\x20\x80\0' * 200000) + chunk(b'IEND', b'')),
               'empty chunks without end': lambda d, w, h: d[:33] + chunk(b'tEXt', b'') * 100000 + d[33:]}
        for n, wrong in enumerate(bad.values()):
            d = open(at(n), 'rb').read()
            open(at(n), 'wb').write(wrong(d, *struct.unpack('>II', d[16:24])))
        shutil.copy(at(20), at(255))
        def port(*args):
            r = subprocess.run([EXE, '--assets', 'ct_assets.dat', *args], cwd=ROOT, capture_output=True, text=True, errors='replace', timeout=20)
            return r, '%s; exit %d' % ((r.stdout + r.stderr).strip().replace(tmp, '<pack>').replace('\n', ' | '), r.returncode)
        r = port('--art-check', tmp)[0]
        said = dict(re.findall(r'field/000/(\d+)\.png refused: (.*)', r.stderr))
        for n, name in enumerate(bad):
            print('artpack-check: %s: %s' % (name, said.pop('%03d' % n, 'NOT REFUSED')))
        print('artpack-check: refusals: %s; others refused: %d; exit %d' % (r.stdout.strip().replace(tmp, '<pack>').replace('\n', ' | '), len(said), r.returncode))
        shutil.rmtree(os.path.join(tmp, 'field'))
        ini = os.path.join(tmp, 'pack.ini')
        print('artpack-check: another scale: %s' % port('--art-export', tmp, '9', '2')[1])
        export(tmp, '9', 1)
        first = open(os.path.join(tmp, 'field', '009', '001.png'), 'rb').read()
        for n in (1, 14):
            d = open(os.path.join(tmp, 'field', '009', '%03d.png' % n), 'rb').read()
            w, h = struct.unpack('>II', d[16:24])
            places(os.path.join(tmp, 'field', '009', '%03d.png' % n), w, h, b'\1' * (w * h), d[d.index(b'PLTE') + 4:][:48], random.Random(5))
        os.remove(os.path.join(tmp, 'field', '009', '002.png'))
        print('artpack-check: over a pack: %s' % port('--art-export', tmp, '9')[1])
        print('artpack-check: painted all over: %s' % port('--art-check', tmp)[1])
        os.rename(os.path.join(tmp, 'field', '009', '001.png'), os.path.join(tmp, 'field', '009', '1.png'))
        os.remove(os.path.join(tmp, 'field', '009', '014.png'))
        print('artpack-check: a name the game never looks for: %s' % port('--art-check', tmp)[1])
        os.rename(os.path.join(tmp, 'field', '009'), os.path.join(tmp, 'field', '9'))
        print('artpack-check: a folder it never looks for: %s' % port('--art-check', tmp)[1])
        os.rename(os.path.join(tmp, 'field', '9'), os.path.join(tmp, 'field', '009'))
        os.remove(os.path.join(tmp, 'field', '009', '1.png'))
        open(ini, 'wb').write(b'\xef\xbb\xbfScale = 1\r\n')
        print("artpack-check: pack.ini as an editor may save it: %s" % port('--art-check', tmp)[1])
        open(ini, 'wb').write(b'scales=1\n\nscale=5\n')
        print('artpack-check: no scale of 1 to 4: %s' % port('--art-check', tmp)[1])
        open(ini, 'w').write('scale=1\n')
        d = open(os.path.join(tmp, 'field', '009', '004.png'), 'rb').read()   # (`first`: frame 1's, which has a corner with no piece)
        size, plte = struct.unpack('>II', d[16:24]), d[d.index(b'PLTE') + 4:][:48]
        for name, pal, clear, v in (('the palette kept, nothing said of transparency', plte, b'', 1), ('the palette padded to 256', plte + b'\1' * 720, b'\0', 1),
                                    ("a colour in a place that is nobody's", plte[:39] + b'\0\xff\0' + bytes(6), b'\0', 13),
                                    ('a place part transparent', plte, b'\0\x80', 1), ('another palette', bytes(48), b'\0', 1)):
            shutil.rmtree(os.path.join(tmp, 'field', '009'))
            os.makedirs(os.path.join(tmp, 'field', '009'))
            write_png(os.path.join(tmp, 'field', '009', '004.png'), *size, lambda y: bytes([0]) + bytes([v]) * (size[0] - 1), 3, 8,
                      chunk(b'PLTE', pal) + (chunk(b'tRNS', clear) if clear else b''), random.Random(5))
            print('artpack-check: %s: %s' % (name, port('--art-check', tmp)[1]))
        os.remove(os.path.join(tmp, 'field', '009', '004.png'))
        size = struct.unpack('>II', first[16:24])
        for name, pal, v in (('the same, nothing said of transparency', plte, 13), ('another palette, nothing said of transparency', plte[:3] + b'\xff' * 45, 1)):
            write_png(os.path.join(tmp, 'field', '009', '001.png'), *size, lambda y: (bytes(size[0] // 2) + bytes([v if y == size[1] // 2 else 0])).ljust(size[0], b'\0'), 3, 8,
                      chunk(b'PLTE', pal), random.Random(5))
            print('artpack-check: %s: %s' % (name, port('--art-check', tmp)[1]))
        shutil.rmtree(os.path.join(tmp, 'field'))
        print('artpack-check: no pictures: %s' % port('--art-check', tmp)[1])
        blocked = os.path.join(tmp, 'field', '009', '000.png')   # (no file, and in the way: writing to a pipe would wait for ever)
        os.makedirs(os.path.dirname(blocked))
        os.mkfifo(blocked) if hasattr(os, 'mkfifo') else os.mkdir(blocked)
        print("artpack-check: something else in a picture's place: %s" % port('--art-export', tmp, '9')[1])
        os.remove(ini)
        if hasattr(os, 'mkfifo'):                            # (a pipe is no file, and nobody would write to it)
            os.mkfifo(ini)
        print('artpack-check: pack.ini not a file: %s' % port('--art-check', tmp)[1])
        for args in (['0-1,3'], ['5-2'], ['4', '5'], ['0-99999999999'], ['Crono']):
            print('artpack-check: --art-export <pack> %s: exit %d' % (' '.join(args), port('--art-export', tmp, *args)[0].returncode))
        return True                                        # (the suite holds the lines)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


def tech_files():
    """The sheets of the techs' sprites and backgrounds as files: the export, with and without a dump, over itself, and what --pack-check says of each fault."""
    tmp = tempfile.mkdtemp(prefix='artpack_')

    def port(*args, **env):
        r = subprocess.run([EXE, '--assets', 'ct_assets.dat', *args], cwd=ROOT, capture_output=True, text=True, errors='replace', timeout=60, env=dict(os.environ, **env))
        return '%s; exit %d' % ((r.stdout + r.stderr).strip().replace(tmp, '<pack>').replace('\\', '/').replace('\n', ' | '), r.returncode)

    def say(what, line):
        print('artpack-check: techs: %s: %s' % (what, line))

    def every(folder):
        return {os.path.relpath(os.path.join(at, n), folder): open(os.path.join(at, n), 'rb').read() for at, _, names in os.walk(folder) for n in names}
    try:
        a, b = os.path.join(tmp, 'a'), os.path.join(tmp, 'b')
        say('all', port('--art-export-tech', a))
        say('with no dump', port('--art-export-tech', b, CT_NO_ROM='1') + '; the same %d files: %s' % (len(every(a)), 'yes' if every(a) == every(b) else 'NO'))
        said = open(os.path.join(a, 'tech', 'list.txt')).read()
        by_sheet = {(s, kind, int(e)) for s, lines in re.findall(r'^((?:bg/)?\d{3})\n((?:    .*\n)+)', said, re.M)
                    for kind, es in re.findall(r"^    ([a-z' ]+): (.*)$", lines, re.M) for e in re.findall(r'(?:^|, )(\d{3})(?=[ ,]|$)', es)}
        by_user = set()
        for title, body in re.findall(r"^([A-Z' ]+)\n((?:\d{3}.*:.*\n)+)", said, re.M):
            for e, sheets in re.findall(r'^(\d{3})[^:\n]*?: ((?:[a-z]+: )?\d{3} \d{3}.*)$', body, re.M):
                own, _, under = sheets.partition(' + bg ')
                by_user |= {(s, title.lower().removeprefix('the '), int(e)) for s in re.findall(r'\d{3}', own) + ['bg/' + b for b in under.split()]}
        falls = len(re.findall(r'^    the fall of a boss$', said, re.M))
        say('the list', '%d sheets, %d users, %d of a boss\'s fall; the sheets and the users say the same: %s' % (
            len({s for s, _, _ in by_sheet}), len({u[1:] for u in by_user}), falls, 'yes' if by_sheet == by_user else 'NO, %d' % len(by_sheet ^ by_user)))
        say('as exported', port('--pack-check', a))
        mine = os.path.join(a, 'tech', 'obj', '000.png')
        open(mine, 'wb').write(b'mine')
        os.remove(os.path.join(a, 'tech', 'obj', '002.png'))
        say('over a pack', port('--art-export-tech', a) + '; what was there stays: %s' % ('yes' if open(mine, 'rb').read() == b'mine' else 'NO'))
        say('another scale', port('--art-export-tech', a, '3', '2'))
        c = os.path.join(tmp, 'c')
        export(c, '0-9', 1, '--art-export-tech')
        export(c, 'bg/0-4', 1, '--art-export-tech')
        rng, plte = random.Random(5), bytes(48)

        def put(name, w=128, h=16, v=1, kind=3, more=b'\0', plte=plte, of='obj'):
            row = bytes([0]) + bytes([v]) * (w * {3: 1, 6: 4}[kind] - 1)
            write_png(os.path.join(c, 'tech', of, name), w, h, lambda y: row, kind, 8, (chunk(b'PLTE', plte) + chunk(b'tRNS', more)) if kind == 3 else b'', rng)
        put('000.png', 128, 32); put('001.png', kind=6, v=255); put('002.png', v=16, plte=bytes(51)); put('003.png', more=b'\0\x80')
        open(os.path.join(c, 'tech', 'obj', '004.png'), 'wb').write(b'Crono')
        put('005.png', plte=bytes(768)); put('006.png', plte=bytes(6))   # (filled up to 256, and cut to the two it uses: both are good)
        put('000.png', v=4, of='bg'); put('001.png', v=3, of='bg')   # (a background has four numbers)
        say('refused', port('--pack-check', c))
        os.remove(os.path.join(c, 'tech', 'bg', '000.png'))
        for n in range(5):
            os.remove(os.path.join(c, 'tech', 'obj', '%03d.png' % n))
        put('7.png'); put('060.png'); put('256.png')          # (060: no tech, item or attack loads it)
        put('030.png', of='bg'); put('128.png', of='bg')      # (030: no background has a tile of it)
        os.makedirs(os.path.join(c, 'tech', 'sprites'))
        open(os.path.join(c, 'tech', 'obj', 'notes.txt'), 'w').write('mine')
        say('names the game never looks for', port('--pack-check', c))
        mixed = os.path.join(tmp, 'd')                        # (as an editor that sorts the palette leaves it: the colours the same, the numbers not)
        export(mixed, '0-2', 1, '--art-export-tech')
        export(mixed, 'bg/0', 1, '--art-export-tech')

        def turned(path, n, w, h, px, pal):
            last = 3 if os.path.basename(os.path.dirname(path)) == 'bg' else 15
            if n != 1:
                places(path, w, h, bytes(v and last + 1 - v for v in px), pal[:3] + b''.join(pal[v * 3:v * 3 + 3] for v in range(last, 0, -1)), rng)
        repaint(mixed, turned)
        say('the numbers reordered', port('--pack-check', mixed))
        os.remove(os.path.join(c, 'pack.ini'))
        os.makedirs(os.path.join(c, 'music'))
        say('songs, and no pack.ini', port('--pack-check', c))
        for args in (['0-1,3'], ['5-2'], ['4', '5'], ['Crono'], ['1', '2', '3'], ['bg/5-2'], ['bg/']):
            say('--art-export-tech <pack> ' + ' '.join(args), port('--art-export-tech', c, *args)[-6:])
        return True                                        # (the suite holds the lines)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


def picture(path):
    d = open(path, 'rb').read()
    w, h = struct.unpack('<2I', d[:8])
    return w, h, d[8:]


def report(d, case, pack, pictures, differ, first):
    log = open(os.path.join(d, 'run.log'), errors='replace').read()
    figs = re.search(r"^hdart: .* figures (\d+), the sides' (\d+) \| kept the ROM's art: (.*)$", log, re.M)
    px = re.search(r'^hdart: pixels (.*)$', log, re.M)

    def counted(s):
        return [(k, c) for k, c in re.findall(r"([A-Za-z' ]+?) (\d+)(?:, |$)", s) if int(c)]
    met = [k for k, _ in counted(px.group(1))] if px else []
    ok = pictures > 0 and not differ and bool({'art', 'mixed', 'between frames'} & set(met)) and ('between frames' in met) == bool(ENV) and 'refused' not in log
    print('artpack-check: %s%s %s %s: %d pictures, %d differ%s; %s figures (%s in the sides) on %d pixels; kept: %s; met: %s' % (
        case, AT[0], pack, 'ok' if ok else 'FAILS', pictures, differ, first, *(figs.group(1, 2) if figs else ('no', '?')),
        sum(int(c) for k, c in (counted(px.group(1)) if px else []) if k in ('art', 'mixed', 'between frames')),
        (figs and ', '.join('%s %s' % kc for kc in counted(figs.group(3)))) or 'none', ', '.join(met) or 'nothing'))
    if not ok:
        print('\n'.join(l for l in log.splitlines() if 'art' in l)[:1500])
    return ok


PACKS = {}


def pack(sheets, root, draw, scale):
    folder = os.path.join(root, '%s_%s' % (sheets, draw.__name__))
    if folder not in PACKS:                                    # (the cases of the same sheets share them)
        PACKS[folder] = export(folder, sheets, scale)
        draw(folder)
    return folder


def unlike(f, w, h, big, small):
    """What of the picture at 2x is not the four of the reference (`small`), one of its pixels each: [] or a line."""
    woven = bytearray(len(big))
    for p, (sw, sh, s) in enumerate(small):
        if (w, h) != (sw * 2, sh * 2):
            return ['f%d %dx%d against %dx%d' % (f, w, h, sw, sh)]
        for y in range(sh):
            row = ((y * 2 + (p >> 1)) * w + (p & 1)) * 3
            for z in range(3):
                woven[row + z:row + w * 3:6] = s[y * sw * 3 + z:(y + 1) * sw * 3:3]
    return [] if bytes(woven) == big else ['f%d (%d)' % (f, sum(woven[i:i + 3] != big[i:i + 3] for i in range(0, len(big), 3)))]


def run(case, root):
    half = case.startswith('unedited:')
    case = case.removeprefix('unedited:')
    m = CASE.match(case)
    if not m:
        sys.exit('artpack-check: not a case: ' + case)
    scene, frames, sheets, wram = m.groups()
    frames = int(frames)
    every = 5
    tmp = tempfile.mkdtemp(dir=root)
    try:
        def go(name, scale, extra, at=None):
            d = os.path.join(tmp, name)
            os.makedirs(d)
            if at:
                extra = extra + ['CT_UPSHOTS_AT=' + ','.join(map(str, at))]
            return d, port_ab.run_uploaded(EXE, scene, frames, every, d, scale, INI, extra + ENV, wram)
        at = list(range(every, frames + 1, every))
        # (`own`: the option left at 1x -- the pack alone enlarges the picture)
        sides = {'plain': go('plain', 4, []), 'own': go('own', 1, ['CT_ART_PACK=' + pack(sheets, root, unedited, 4)])}
        two = None if half else pack(sheets, root, noise, 2)
        if two:
            sides['noise'] = go('noise', 1, ['CT_ART_PACK=' + two], at)
        for p in range(4 if two else 0):
            sides[p] = go('ref%d' % p, 1, ['CT_ART_PACK=' + two, 'CT_HDART_REF=pack', 'CT_HDART_PHASE=%d,%d' % (p & 1, p >> 1)], at)
        for _, proc in sides.values():
            proc.wait(1800)
        rows = [dict(l.rstrip().split(' ', 1) for l in open(os.path.join(sides[s][0], 'up.txt'))) for s in ('plain', 'own')]
        bad = [f for f in rows[0] if rows[0][f] != rows[1].get(f)]
        ok = report(sides['own'][0], case, 'unedited', len(rows[0]), len(bad), ': ' + ', '.join(bad[:6]) if bad else '')
        if half:
            return ok
        bad, seen = [], 0
        for f in at:
            try:
                w, h, big = picture(os.path.join(sides['noise'][0], 'up_f%d.raw' % f))
                small = [picture(os.path.join(sides[p][0], 'up_f%d.raw' % f)) for p in range(4)]
            except OSError:
                bad.append('f%d missing' % f)
                continue
            seen += 1
            bad += unlike(f, w, h, big, small)
        return report(sides['noise'][0], case, 'noise', seen, len(bad), ': ' + ', '.join(bad[:6]) if bad else '') and ok
    finally:
        if not os.environ.get('ARTPACK_KEEP'):
            shutil.rmtree(tmp, ignore_errors=True)


TECH_LAST, TECH_FIRST = 1500, 700                              # the fight's pictures, and the first with the tech


def tech_pack(root, number, name, scale, draw, parts):
    """A pack of the sheets the tech loads, as the export's list has them, each picture drawn again by draw(path, px, rng). `parts`: `obj` its sprites'
    sheets, `bg` its background's, `field` the party's figures."""
    told, folder = os.path.join(root, 'told'), os.path.join(root, name)
    if not os.path.isdir(told):
        export(told, '0', 1, '--art-export-tech')
    first = re.search(r'^TECHS$.*?^%03d [^:\n]*: (\d+) \d+ \d+ \d+, (\d+) \d+(?: \+ bg ([\d ]+))?$' % number, open(os.path.join(told, 'tech', 'list.txt')).read(), re.M | re.S)
    # (a background: the eight from the first it has tiles of, for a pack may hold those whose tiles the effect loads and leaves clear)
    back = first.group(3) and int(first.group(3)[:3])               # (None: a tech with no background)
    for which in (['bg/%d-%d' % (back, back + 7)] if 'bg' in parts and back is not None else []) + [
            '%d-%d' % (int(a), int(a) + n - 1) for a, n in zip(first.groups(), (4, 2))] * ('obj' in parts):
        export(folder, which, scale, '--art-export-tech')
    if 'field' in parts:
        export(folder, '0-6', scale)
    rng, art = random.Random(5), random.Random(7)
    repaint(folder, lambda path, sheet, w, h, px, pal: places(path, w, h, draw(path, px, art), pal, rng))
    return folder


def tech_noise(path, px, art):
    kind = os.path.basename(os.path.dirname(path))
    some = (0, 0, 1, 2, 3) if kind == 'bg' else (0, 0, 0, 0, 0, 0, 0, *range(1, 16))
    new = [art.choice(some) for _ in px]
    return bytes(new if kind in ('bg', 'obj') else (v if v < 13 or max(px) > 12 else v - 12 for v in new))   # (a figure's: as noise, above)


def tech(case, root):
    import battle_ab                                          # (the fight's pokes and its buttons; numpy)
    from ctlib import lake
    parts, which = {'tech': ('obj',), 'techbg': ('bg',), 'techall': ('obj', 'bg', 'field')}[case.split(':')[0]], case.split(':')[1]
    both = int(which[1:], 16) if which[0] == 'x' else 0
    who, k = (0, 0) if both else map(int, which.split(','))
    last = TECH_LAST + 400 * bool(both)
    number, state = both or battle_ab.tech_id(who, k), os.path.join(ROOT, battle_ab.STATE)
    tmp = tempfile.mkdtemp(dir=root)
    wram = bytearray(lake.wram(state))
    for a, v in (battle_ab.combo_pokes(both) if both else battle_ab.tech_pokes(who, k)).items():
        wram[a] = v
    with open(os.path.join(tmp, 'fight.lakewram'), 'wb') as f:
        f.write(b'#lakewram\nRAM:131072:' + bytes(wram))
    fight = ['%s=%s' % v for v in lake.seed_vram_env(state, os.path.join(tmp, 'fight.vram')).items()] + [
             'CT_SEED_VRAM_KNOWN=1', 'CT_BATTLE_TRACE=1', 'CT_BATTLE_SCRIPT_ABS=1', 'CT_AUDIO_SEEDSTATE=' + state,
             'CT_BATTLE_SCRIPT=' + battle_ab.port_script(battle_ab.drive_combo(900) if both else battle_ab.drive_tech(k), 220, last)]   # (the fight begins at 220, held below)
    at = list(range(TECH_FIRST, last, 20))

    def go(name, scale, extra, at=None):
        d = os.path.join(tmp, name)
        os.makedirs(d)
        return d, port_ab.run_uploaded(EXE, '6', last, 5, d, scale, INI, fight + extra + ENV + (['CT_UPSHOTS_AT=' + ','.join(map(str, at))] if at else []),
                                       os.path.join(tmp, 'fight.lakewram'), walk='a:8')

    def told(pack, pictures, bad, log, more=''):
        good = [told_of(part, pack, pictures, bad, log, more) for part in ('bg', 'obj') if part in parts]
        return all(good)

    def told_of(part, pack, pictures, bad, log, more):
        if part == 'bg':
            tiles = re.search(r"^fightfx: the backgrounds' tiles: of a known sheet (\d+), of none (\d+) \| pixels of sprites under them (\d+)$", log, re.M)
            art = re.search(r'^artmap: frames (\d+) \| pixels with art (\d+)', log, re.M)
            # (the third count is of those no figure of the pack's is near: the others are drawn with it)
            ok = pictures and not bad and tiles and art and int(tiles.group(1)) and not int(tiles.group(2)) and (int(art.group(2)) + int(tiles.group(3)) or 'field' in parts) and 'begins at field f220' in log and 'refused' not in log
            print('artpack-check: %s%s %s %s: %d pictures, %d differ%s%s; tiles of a known sheet %s, of none %s; %s pixels of sprites under them; on %s frames, %s pixels' % (
                case, AT[0], pack, 'ok' if ok else 'FAILS', pictures, len(bad), ': ' + ', '.join(bad[:6]) if bad else '', more,
                *(tiles.groups() if tiles else '???'), *(art.groups() if art else '??')))
            return ok
        m = re.search(r'^hdart: effects: tiles of a known sheet (\d+), of none (\d+); pieces drawn from the pack (\d+), left as they are (\d+)$', log, re.M)
        px = re.search(r'^hdart: pixels art (\d+).*?(?:between frames (\d+))?$', log, re.M)
        dots = [int(v or 0) for v in px.groups()] if px else [0, 0]
        if 'field' in parts and not m:                        # (Luminaire: a background and the party, and no sprite of a sheet)
            ok = pictures and not bad and dots[bool(ENV)]
            print('artpack-check: %s%s %s %s: no sprites of its own; the party on %d pixels' % (case, AT[0], pack, 'ok' if ok else 'FAILS', dots[0]))
            return ok
        ok = pictures and not bad and m and int(m.group(3)) and not int(m.group(2)) and dots[bool(ENV)] and 'begins at field f220' in log and 'refused' not in log
        print('artpack-check: %s%s %s %s: %d pictures, %d differ%s%s; tiles of a known sheet %s, of none %s; sprites from the pack %s, left %s; on %d pixels%s' % (
            case, AT[0], pack, 'ok' if ok else 'FAILS', pictures, len(bad), ': ' + ', '.join(bad[:6]) if bad else '', more, *(m.groups() if m else '????'), dots[0],
            ', %d between frames' % dots[1] if ENV else ''))
        return ok
    runs = {'plain': go('plain', 4, []), 'own': go('own', 1, ['CT_ART_PACK=' + tech_pack(tmp, number, 'unedited', 4, lambda path, px, art: px, parts)])}
    if not ENV:
        two = ['CT_ART_PACK=' + tech_pack(tmp, number, 'noise', 2, tech_noise, parts)]
        runs.update({'noise': go('two', 1, two, at), 'bare': go('bare', 2, [], at)})
        runs.update({p: go('ref%d' % p, 1, two + ['CT_HDART_REF=pack', 'CT_HDART_PHASE=%d,%d' % (p & 1, p >> 1)], at) for p in range(4)})
    for _, proc in runs.values():
        proc.wait(600)
    logs = {n: open(os.path.join(d, 'run.log'), errors='replace').read() for n, (d, _) in runs.items()}
    rows = [dict(l.rstrip().split(' ', 1) for l in open(os.path.join(runs[n][0], 'up.txt'))) for n in ('plain', 'own')]
    ok = told('unedited', len(rows[0]), [f for f in rows[0] if rows[0][f] != rows[1].get(f)], logs['own'])
    if ENV:
        return ok
    bad, other = [], 0
    for f in at:
        big, bare, *small = [picture(os.path.join(runs[n][0], 'up_f%d.raw' % f)) for n in ('noise', 'bare', 0, 1, 2, 3)]
        bad += unlike(f, *big, small)
        other += big != bare
    return told('noise', len(at), bad, logs['noise'], ', %d other than the game\'s' % other) and other and ok


def shown(folders, scene, frames, root):
    """The pictures the packs give, a tuple a frame: `every` fifth of the scene's first `frames`."""
    at = list(range(5, frames + 1, 5))
    tmp = tempfile.mkdtemp(dir=root)
    runs = []
    for i, folder in enumerate(folders):
        d = os.path.join(tmp, str(i))
        os.makedirs(d)
        runs.append((d, port_ab.run_uploaded(EXE, scene, frames, 5, d, 1, INI, ENV + ['CT_ART_PACK=' + folder,
                                              'CT_UPSHOTS_AT=' + ','.join(map(str, at))], None)))
    for _, proc in runs:
        proc.wait(1800)
    if ENV and not re.search(r'^hdart: pixels .*between frames [1-9]', open(os.path.join(runs[1][0], 'run.log'), errors='replace').read(), re.M):
        print('artpack-check: %s: no picture between two frames was drawn' % scene)
        return
    for f in at:
        got = [picture(os.path.join(d, 'up_f%d.raw' % f)) for d, _ in runs]
        yield f, got[0][0], [[g[2][i:i + 3] for i in range(0, len(g[2]), 3)] for g in got]


def flat_packs(root, sheet, scale, how):
    """Packs of the sheet, one a function of how(frame, x, y): (r, g, b, a), or a place in the palette; or one place for all."""
    folders = []
    for fn in how:
        folders.append(tempfile.mkdtemp(dir=root))
        export(folders[-1], sheet, scale)
        rng = random.Random(9)

        def draw(path, frame, w, h, px, pal):
            new = bytes([fn]) * (w * h) if isinstance(fn, int) else [fn(frame, x, y) for y in range(h) for x in range(w)]
            places(path, w, h, bytes(new), pal, rng) if isinstance(new[0], int) else colours(path, w, h, new, rng)
        repaint(folders[-1], draw)
    return folders


def painted(scene, frames, sheet, root):
    def solid(f, x, y):
        return x & 255, y & 255, 0x40 | x >> 8 | y >> 8 << 2, 255

    def part(f, x, y):
        return (*solid(f, x, y)[:3], (x * 5 + y * 3) & 255)
    pictures = pixels = bad = 0
    for f, w, (none, full, half) in shown(flat_packs(root, sheet, 2, [lambda f, x, y: (0, 0, 0, 0), solid, part]), scene, frames, root):
        pictures += 1
        places_seen, k = set(), len(none) // w // 224 // 2    # (k: the enlarged picture's pixels to one of the pack's)
        for i, (n, s, p) in enumerate(zip(none, full, half)):
            a = 0
            if s != n:
                x, y = s[0] | (s[2] & 3) << 8, s[1] | (s[2] >> 2 & 3) << 8
                a = (x * 5 + y * 3) & 255
                places_seen.add((i % w - x * k, i // w - y * k, s[2] >> 4))
                pixels += 1
            bad += p != bytes((s[z] * a + n[z] * (255 - a) + 127) // 255 for z in range(3))
        # (one figure: every pixel of the file as far from its place there, k x k on the picture)
        bad += any(max(v) - min(v) >= n for v, n in zip(zip(*places_seen), (k, k, 1)))
    print('artpack-check: %s:%d:%s%s painted %s: %d pictures, %d pixels in their own colours, %d wrong' % (
        scene, frames, sheet, AT[0], 'FAILS' if bad or not pixels else 'ok', pictures, pixels, bad))
    return pixels and not bad


def keeps(was, now):
    """How much of its distance from each of the colours 1-12 a pixel keeps (hdraster.c hdKeeps), in 4096ths."""
    def left(v, light):
        w, n = (sum(light(c) for c in p[v]) for p in (was, now))
        every_w, every_n = (sum(light(c) for i in range(1, 13) for c in p[i]) for p in (was, now))
        whole = every_n * 4096 // every_w if every_n < every_w else 4096
        return n * 4096 // w if w >= 128 else (n * 4096 + (128 - w) * whole) // 128
    return {v: min(4096, left(v, lambda c: c), left(v, lambda c: 255 - c)) for v in range(1, 13)}


def tone(c, was, now, keep):
    d = (c - was) * keep
    return max(0, min(255, now + (abs(d) + 2048) // 4096 * (1 if d >= 0 else -1)))


def tinted(scene, frames, sheet, root):
    """Colours far from the darkest and the three lightest of the sheet's, which the scene shows changed."""
    folder = tempfile.mkdtemp(dir=root)
    export(folder, sheet, 1)
    used, pals = {}, []
    repaint(folder, lambda path, frame, w, h, px, pal: (used.update({frame: set(px) & set(range(1, 13))}), pals.append(pal)))
    pal = [pals[0][i:i + 3] for i in range(0, 48, 3)]

    def far(c, v):
        return sum((a - b) ** 2 for a, b in zip(c, pal[v]))
    chosen = {}                                               # a frame's: (place, the farthest colour that follows it), up to four
    grid = [(r, g, b) for r in (0, 80, 170, 255) for g in (0, 90, 160, 255) for b in (0, 100, 180, 255)]
    for frame, u in used.items():
        own = {}
        for c in grid:
            v = min(sorted(u), key=lambda i: far(c, i)) if u else 0
            if v and (v not in own or far(c, v) > far(own[v], v)):
                own[v] = c
        by_light = sorted(own.items(), key=lambda e: sum(pal[e[0]]))
        chosen[frame] = by_light[:1] + by_light[1:][-3:] or [(0, (0, 0, 0))]     # (the darkest, and the three lightest)

    def pick(f, x, y):
        return chosen[f][(x + y) % len(chosen[f])]
    every = {e for u in chosen.values() for e in u if e[0]}
    twins = {v: [t for t in range(1, 13) if pal[t] == pal[v]] for v in range(1, 13)}   # (as near: the place's own colour decides)
    pictures = pixels = bad = dark = black = grey = 0
    met = set()
    for f, w, (none, live, own, *row) in shown(flat_packs(root, sheet, 1, [
            0, lambda f, x, y: pick(f, x, y)[0], lambda f, x, y: (*pick(f, x, y)[1], 255 * (pick(f, x, y)[0] > 0)), *range(1, 13)]), scene, frames, root):
        pictures += 1
        for i, (n, o) in enumerate(zip(none, own)):
            now = [bytes(3)] + [r[i] for r in row]
            if all(c == n for c in now[1:]):
                continue
            pixels += 1
            keep = keeps(pal, now)
            hits = {t for v, c in every if now[v] == live[i] for t in twins[v]
                    if o == bytes(tone(c[z], pal[t][z], now[t][z], keep[t]) for z in range(3))}
            bad += not hits
            dark += keep[1] < 4096
            black += not any(map(any, now[1:]))
            grey += any(o) and not any(map(any, now[1:]))
            met |= {v for v in hits if now[v] != pal[v]}
    print('artpack-check: %s:%d:%s%s tinted %s: %d pictures, %d pixels, %d wrong, %d nearer by the change; under an all black palette %d, not black %d; changed colours met: %s' % (
        scene, frames, sheet, AT[0], 'FAILS' if bad or grey or not met else 'ok', pictures, pixels, bad, dark, black, grey, ' '.join(map(str, sorted(met)))))
    return met and not bad and not grey


def one(case, root):
    if case in ('refusals', 'techfiles'):
        return refusals() if case == 'refusals' else tech_files()
    case, at, moved, wide = MOMENT.match(case).groups()
    INI[:] = ['video.widescreen=' + wide] if wide else []
    ENV[:] = ['CT_UPSHOTS_T=' + at] + (['CT_NATIVE_OFF=1'] if moved else []) if at else []
    AT[:] = [('~' + at + (moved or '') if at else '') + ('@' + wide if wide else '')]
    if case.startswith(('tech:', 'techbg:', 'techall:')):
        return tech(case, root)
    if case.startswith(('painted:', 'tinted:')):
        what, scene, frames, sheet = case.split(':')
        return {'painted': painted, 'tinted': tinted}[what](scene, int(frames), sheet, root)
    return run(case, root)


def main():
    root = tempfile.mkdtemp(prefix='artpack_')
    try:
        return all([one(c, root) for c in sys.argv[1:]]) and bool(sys.argv[1:])
    finally:
        if os.environ.get('ARTPACK_KEEP'):
            print('artpack-check: kept ' + root)
        else:
            shutil.rmtree(root, ignore_errors=True)


if __name__ == '__main__':
    sys.exit(0 if main() else 1)
