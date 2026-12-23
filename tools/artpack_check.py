#!/usr/bin/env python3
"""An art pack's pictures on the screen (src/artpack.c, src/hdraster.c) -- a check.

    python tools/artpack_check.py <scene>:<frames>:<sheets>[+<WRAM image>] ...      (sheets: `0`, `0-6`)
    python tools/artpack_check.py refusals

Two packs of the sheets a case names, written to a temporary folder from this tree's ct_assets.dat
(build/Belthasar.exe --art-export), each shown for the case's frames of the scene:

- `unedited`: the pack as exported, at 4x. Every picture has to equal the plain game's, enlarged.
- `noise`: each picture replaced by random pixels at 2x, a third of them clear. The sprite pass of the 256x224 picture then draws the same art with one of its
  four pixels standing for each of the game's (CT_HDART_REF=pack, CT_HDART_PHASE), four runs; a picture at 2x has to be
  those four, pixel by pixel. It says that every pixel of finer art lands in its place, with the masks, the priorities and
  the colours of the game's own drawing.

Both are saved again by this tool's own PNG writer, as an editor would: compressed, with every filter, 4 and 8 bits a pixel.

One line a pack: the pictures and how many differ, the figures drawn from it, on how many of the game's pixels (more for
`noise`, whose outline is the whole piece), and what they met. A scene that shows the title
does not fit `noise`: the title is drawn finer at 2x, with or without a pack.

`refusals`: files a pack may hold by mistake (damaged, another size, more colours, ...), each named with its reason by
build/Belthasar.exe --art-check, the rest of the pack still good. Then the folder itself: files whose names the game never
looks for, paint where the figure has no piece, a pack.ini as Windows' Notepad may save it and one that is no file, an
export over a pack (what is there stays) and the command lines it does not take.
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
spec = importlib.util.spec_from_file_location('port_ab', os.path.join(ROOT, 'tools', 'port_ab.py'))
port_ab = importlib.util.module_from_spec(spec)
spec.loader.exec_module(port_ab)


def chunk(name, data):
    return struct.pack('>I', len(data)) + name + data + struct.pack('>I', zlib.crc32(name + data))


def paeth(a, b, c):
    pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
    return a if pa <= pb and pa <= pc else b if pb <= pc else c


def write_png(path, w, h, px, palette, rng):
    depth = rng.choice((4, 8))
    rows, up = [], bytes((w * depth + 7) // 8)
    for y in range(h):
        r = px[y * w:y * w + w]
        if depth == 4:
            r += b'\0' * (w & 1)
            r = bytes(r[i] << 4 | r[i + 1] for i in range(0, len(r), 2))
        kind = rng.randrange(5)
        left, corner = b'\0' + r[:-1], b'\0' + up[:-1]
        guess = (lambda i: 0, lambda i: left[i], lambda i: up[i], lambda i: (left[i] + up[i]) // 2,
                 lambda i: paeth(left[i], up[i], corner[i]))[kind]
        rows.append(bytes([kind]) + bytes((r[i] - guess(i)) & 255 for i in range(len(r))))
        up = r
    c = zlib.compressobj(rng.randrange(10), zlib.DEFLATED, 15, 9, rng.choice((zlib.Z_DEFAULT_STRATEGY, zlib.Z_FIXED, zlib.Z_HUFFMAN_ONLY)))
    z = c.compress(b''.join(rows)) + c.flush()
    cut = rng.randrange(len(z))
    with open(path, 'wb') as f:
        f.write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, depth, 3, 0, 0, 0)) + chunk(b'PLTE', palette) +
                chunk(b'tEXt', b'Comment\0noise') + chunk(b'IDAT', z[:cut]) + chunk(b'IDAT', z[cut:]) + chunk(b'IEND', b''))


def export(folder, sheets, scale):
    r = subprocess.run([EXE, '--assets', 'ct_assets.dat', '--art-export', folder, sheets, str(scale)], cwd=ROOT, capture_output=True,
                       text=True, errors='replace')
    if r.returncode:
        sys.exit('artpack-check: ' + (r.stdout + r.stderr).strip())


def save_again(folder, noise):
    rng, art = random.Random(5), random.Random(7)            # (apart: how much the writer draws depends on its zlib)
    for at, _, names in sorted(os.walk(folder)):
        for name in sorted(names):
            if not name.endswith('.png'):
                continue
            d = open(os.path.join(at, name), 'rb').read()     # (as the port writes it: four bits a pixel, no filter)
            w, h = struct.unpack('>II', d[16:24])
            plte, idat = d.index(b'PLTE') + 4, d.index(b'IDAT')
            rows = zlib.decompress(d[idat + 4:idat + 4 + int.from_bytes(d[idat - 4:idat], 'big')])
            n = 1 + (w + 1) // 2
            px = b''.join(bytes(v for b in rows[y * n + 1:y * n + n] for v in (b >> 4, b & 15))[:w] for y in range(h))
            if noise:
                px = bytes(art.choice((0, 0, 0, 0, 0, 0, 0, *range(1, 16))) for _ in px)
            write_png(os.path.join(at, name), w, h, px, d[plte:plte + 48], rng)


def refusals():
    tmp = tempfile.mkdtemp(prefix='artpack_')
    try:
        export(tmp, '0', 1)

        def at(n):
            return os.path.join(tmp, 'field', '000', '%03d.png' % n)

        def made(w, h, depth=8, kind=3, lace=0, row=None, rows=None):
            data = (row or b'\0' + b'\1' * w) * (h if rows is None else rows)
            return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, depth, kind, 0, 0, lace)) +
                    chunk(b'PLTE', b'\0' * 48) + chunk(b'IDAT', zlib.compress(data)) + chunk(b'IEND', b''))
        bad = {'cut short': lambda d, w, h: d[:len(d) // 2], 'a bit flipped': lambda d, w, h: d[:60] + bytes([d[60] ^ 1]) + d[61:],
               'twice as wide': lambda d, w, h: made(w * 2, h), 'true colour': lambda d, w, h: made(w, h, kind=2, row=bytes(1 + 3 * w)),
               'interlaced': lambda d, w, h: made(w, h, lace=1), 'colour 16': lambda d, w, h: made(w, h, row=b'\0' + b'\x10' * w),
               'a text': lambda d, w, h: b'Crono', 'an unknown filter': lambda d, w, h: made(w, h, row=b'\5' + b'\1' * w),
               'a row missing': lambda d, w, h: made(w, h, rows=h - 1), 'a row too many': lambda d, w, h: made(w, h, rows=h + 1),
               'an empty file': lambda d, w, h: b'',
               'blocks that hold nothing': lambda d, w, h: (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 3, 0, 0, 0)) +
                                                            chunk(b'PLTE', b'\0' * 48) + chunk(b'IDAT', b'\x78\1' + b'\2\x08\x20\x80\0' * 1000000) + chunk(b'IEND', b''))}
        for n, wrong in enumerate(bad.values()):
            d = open(at(n), 'rb').read()
            open(at(n), 'wb').write(wrong(d, *struct.unpack('>II', d[16:24])))
        shutil.copy(at(20), at(255))
        def port(*args):
            r = subprocess.run([EXE, '--assets', 'ct_assets.dat', *args], cwd=ROOT, capture_output=True, text=True, errors='replace')
            return r, '%s; exit %d' % ((r.stdout + r.stderr).strip().replace(tmp, '<pack>').replace('\n', ' | '), r.returncode)
        r = port('--art-check', tmp)[0]
        said = dict(re.findall(r'field/000/(\d+)\.png refused: (.*)', r.stderr))
        for n, name in [*enumerate(bad), (255, 'a frame past the last')]:
            print('artpack-check: %s: %s' % (name, said.pop('%03d' % n, 'NOT REFUSED')))
        print('artpack-check: refusals: %s; others refused: %d; exit %d' % (r.stdout.strip().replace(tmp, '<pack>'), len(said), r.returncode))
        shutil.rmtree(os.path.join(tmp, 'field'))
        ini = os.path.join(tmp, 'pack.ini')
        print('artpack-check: another scale: %s' % port('--art-export', tmp, '9', '2')[1])
        export(tmp, '9', 1)
        for n in (1, 14):
            d = open(os.path.join(tmp, 'field', '009', '%03d.png' % n), 'rb').read()
            w, h = struct.unpack('>II', d[16:24])
            write_png(os.path.join(tmp, 'field', '009', '%03d.png' % n), w, h, b'\1' * (w * h), b'\0' * 48, random.Random(5))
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
        os.remove(ini)
        if hasattr(os, 'mkfifo'):                            # (a pipe is no file, and nobody would write to it)
            os.mkfifo(ini)
        print('artpack-check: pack.ini not a file: %s' % port('--art-check', tmp)[1])
        for args in (['0-1,3'], ['5-2'], ['4', '5'], ['0-99999999999'], ['Crono']):
            print('artpack-check: --art-export <pack> %s: exit %d' % (' '.join(args), port('--art-export', tmp, *args)[0].returncode))
        return True                                        # (the suite holds the lines)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


def picture(path):
    d = open(path, 'rb').read()
    w, h = struct.unpack('<2I', d[:8])
    return w, h, d[8:]


def report(d, case, pack, pictures, differ, first):
    log = open(os.path.join(d, 'run.log'), errors='replace').read()
    figs = re.search(r"^hdart: .* figures (\d+) \| kept the ROM's art: (.*)$", log, re.M)
    px = re.search(r'^hdart: pixels (.*)$', log, re.M)

    def counted(s):
        return [(k, c) for k, c in re.findall(r"([A-Za-z' ]+?) (\d+)(?:, |$)", s) if int(c)]
    met = [k for k, _ in counted(px.group(1))] if px else []
    ok = pictures > 0 and not differ and bool({'art', 'mixed'} & set(met)) and 'refused' not in log
    print('artpack-check: %s %s %s: %d pictures, %d differ%s; %s figures on %d pixels; kept: %s; met: %s' % (
        case, pack, 'ok' if ok else 'FAILS', pictures, differ, first, figs.group(1) if figs else 'no',
        sum(int(c) for k, c in (counted(px.group(1)) if px else []) if k in ('art', 'mixed')),
        (figs and ', '.join('%s %s' % kc for kc in counted(figs.group(2)))) or 'none', ', '.join(met) or 'nothing'))
    if not ok:
        print('\n'.join(l for l in log.splitlines() if 'art' in l)[:1500])
    return ok


PACKS = {}


def packs(sheets, root):
    if sheets not in PACKS:                                    # (the cases of the same sheets share them)
        one, two = (os.path.join(root, '%s_%s' % (sheets, n)) for n in ('unedited', 'noise'))
        export(one, sheets, 4)
        export(two, sheets, 2)
        save_again(one, False)
        save_again(two, True)
        PACKS[sheets] = one, two
    return PACKS[sheets]


def run(case, root):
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
            return d, port_ab.run_uploaded(EXE, scene, frames, every, d, scale, [], extra, wram)
        one, two = packs(sheets, root)
        at = list(range(every, frames + 1, every))
        # (`own`: the option left at 1x -- the pack alone enlarges the picture)
        sides = {'plain': go('plain', 4, []), 'own': go('own', 1, ['CT_ART_PACK=' + one]), 'noise': go('noise', 1, ['CT_ART_PACK=' + two], at)}
        for p in range(4):
            sides[p] = go('ref%d' % p, 1, ['CT_ART_PACK=' + two, 'CT_HDART_REF=pack', 'CT_HDART_PHASE=%d,%d' % (p & 1, p >> 1)], at)
        for _, proc in sides.values():
            proc.wait(1800)
        rows = [dict(l.rstrip().split(' ', 1) for l in open(os.path.join(sides[s][0], 'up.txt'))) for s in ('plain', 'own')]
        bad = [f for f in rows[0] if rows[0][f] != rows[1].get(f)]
        ok = report(sides['own'][0], case, 'unedited', len(rows[0]), len(bad), ': ' + ', '.join(bad[:6]) if bad else '')
        bad, seen = [], 0
        for f in at:
            try:
                w, h, big = picture(os.path.join(sides['noise'][0], 'up_f%d.raw' % f))
                small = [picture(os.path.join(sides[p][0], 'up_f%d.raw' % f)) for p in range(4)]
            except OSError:
                bad.append('f%d missing' % f)
                continue
            seen += 1
            woven = bytearray(len(big))
            for p, (sw, sh, s) in enumerate(small):
                if (w, h) != (sw * 2, sh * 2):
                    bad.append('f%d %dx%d against %dx%d' % (f, w, h, sw, sh))
                    break
                for y in range(sh):
                    row = ((y * 2 + (p >> 1)) * w + (p & 1)) * 3
                    for z in range(3):
                        woven[row + z:row + w * 3:6] = s[y * sw * 3 + z:(y + 1) * sw * 3:3]
            else:
                if bytes(woven) != big:
                    bad.append('f%d (%d)' % (f, sum(woven[i:i + 3] != big[i:i + 3] for i in range(0, len(big), 3))))
        return report(sides['noise'][0], case, 'noise', seen, len(bad), ': ' + ', '.join(bad[:6]) if bad else '') and ok
    finally:
        if not os.environ.get('ARTPACK_KEEP'):
            shutil.rmtree(tmp, ignore_errors=True)


def main():
    root = tempfile.mkdtemp(prefix='artpack_')
    try:
        return all([refusals() if c == 'refusals' else run(c, root) for c in sys.argv[1:]]) and bool(sys.argv[1:])
    finally:
        if os.environ.get('ARTPACK_KEEP'):
            print('artpack-check: kept ' + root)
        else:
            shutil.rmtree(root, ignore_errors=True)


if __name__ == '__main__':
    sys.exit(0 if main() else 1)
