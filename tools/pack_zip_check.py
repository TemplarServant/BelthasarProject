#!/usr/bin/env python3
"""A pack installed from a .zip (src/mods/packzip.c, a mod), by --pack-install. The archives are made here, from files made here: no
ROM, no data file, no picture of the game.

  good    the folder that comes out is the pack that went in, byte for byte, however the archive was packed
  bad     an archive that is wrong is refused with its reason, leaves nothing behind, and what is installed stays as it was
  noise   archives with changed bytes: none crashes the program, writes outside its folder or leaves a part of itself, and a pack
          that still comes out has only the files that went in
  paths   every mode that takes a folder has it made absolute on a Mac (src/platform/macos_paths.m)

    python tools/pack_zip_check.py [good] [bad] [noise] [paths] [--exe <program>] [--seeds <n>]        (all four: no name)

--exe: another program that takes `--pack-install <zip> <folder>` (the installer alone under gcc's address sanitizer: docs/TESTING.md).
"""
import io
import os
import random
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import zipfile
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXE = os.path.join(ROOT, 'build', 'Belthasar.exe')
if not os.path.exists(EXE) and os.name != 'nt':
    EXE = EXE[:-4]
SAY = 'pack-zip: '


def content(seed, n):
    """n bytes, half of them noise and half runs, so that every kind of deflate block is met."""
    r = random.Random(seed)
    out = bytearray()
    while len(out) < n:
        out += r.randbytes(r.randint(1, 400)) if r.random() < .5 else bytes([r.randrange(256)]) * r.randint(1, 900)
    return bytes(out[:n])


PACK = {'pack.ini': b'scale=2\n', 'readme.md': b'a pack\n', 'field/000/001.png': content(1, 5000), 'field/000/002.png': content(2, 1),
        'map/010.png': content(3, 90000), 'map/010.txt': b'where\n', 'tech/obj/004.png': content(4, 700), 'tech/bg/005.png': content(5, 70),
        'music/011.wav': content(6, 1500000), 'music/012.ogg': content(7, 300), 'music/where.txt': b'', 'sfx/battle/009.wav': content(8, 66000),
        'texts/items.txt': '[001]\nAção\n'.encode()}
SONGS = {k: v for k, v in PACK.items() if k.startswith('music/')}
SMALL = {k: PACK[k] for k in ('pack.ini', 'field/000/001.png', 'field/000/002.png', 'texts/items.txt')}


def packed(files, folder='', method=zipfile.ZIP_DEFLATED, level=None, link=None):
    """An archive of (name, bytes), the names under `folder`."""
    b = io.BytesIO()
    with zipfile.ZipFile(b, 'w') as z:
        for name, data in files.items() if isinstance(files, dict) else files:
            i = zipfile.ZipInfo(folder + name, (2027, 1, 1, 0, 0, 0))
            i.create_system, i.external_attr = 3, (0o120777 if name == link else 0o100644) << 16
            i.compress_type = method
            z.writestr(i, data, compresslevel=level)
    return b.getvalue()


def entries(z):
    """Where each entry of the directory begins."""
    at, n = struct.unpack('<I', z[-6:-2])[0], struct.unpack('<H', z[-12:-10])[0]
    out = []
    for _ in range(n):
        out.append(at)
        at += 46 + sum(struct.unpack('<HHH', z[at + 28:at + 34]))
    return out


def patched(z, k, field, form, v):
    """The archive with a field of its k-th directory entry another (k None: of the end record)."""
    at = (len(z) - 22 if k is None else entries(z)[k]) + field
    return z[:at] + struct.pack('<' + form, v) + z[at + struct.calcsize('<' + form):]


def renamed(z, was, now):
    """The archive with a name replaced by one as long: what Python's zipfile does not write itself."""
    was, now = was if isinstance(was, bytes) else was.encode(), now if isinstance(now, bytes) else now.encode()
    assert len(was) == len(now) and z.count(was) == 2, (was, now)
    return z.replace(was, now)


def tree(folder):
    """Every file under the folder with its bytes, and every empty folder."""
    out = {}
    for at, dirs, files in os.walk(folder):
        rel = os.path.relpath(at, folder).replace(os.sep, '/')
        rel = '' if rel == '.' else rel + '/'
        for f in files:
            with open(os.path.join(at, f), 'rb') as h:
                out[rel + f] = h.read()
        if rel and not dirs and not files:
            out[rel] = None
    return out


def install(box, data, name='the pack.zip', before=None):
    """The archive installed in a box of its own: (0 installed, 1 refused, else a crash; what was said; the packs; the rest of the box)."""
    os.makedirs(os.path.join(box, 'in', 'packs'))
    with open(os.path.join(box, name), 'wb') as f:
        f.write(data)
    for p, v in (before or {}).items():
        p = os.path.join(box, 'in', 'packs', p)
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p, 'wb') as f:
            f.write(v)
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy')
    try:
        r = subprocess.run([EXE, '--pack-install', os.path.join('..', name), 'packs'], cwd=os.path.join(box, 'in'), env=env,
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=60)
        code, said = r.returncode, r.stdout.decode('utf-8', 'replace').strip()
    except subprocess.TimeoutExpired:
        code, said = -1, 'it never ended'
    if code == 1 and not said.startswith('pack: not installed: '):
        code = -2                                          # (a sanitizer's own exit code is 1 too)
    packs = tree(os.path.join(box, 'in', 'packs'))
    rest = {k for k in tree(box) if not k.startswith('in/packs/')} - {name}
    return code, said, packs, rest


def good(tmp):
    emoji = 'dragão \U0001F409'
    mac = dict(PACK, **{'cover.jpg': b'x', 'field/Thumbs.db': b'x', 'field/.DS_Store': b'x', 'music/011.mp3': b'x', 'run.exe': b'x', 'sfx/battle/a.png': b'x'})
    linked = dict(SMALL, **{'field/000/003.png': b'../../../../in/packs'})
    cases = [
        ('stored', packed(PACK, 'p/', zipfile.ZIP_STORED), 'p', PACK), ('deflated', packed(PACK, 'p/'), 'p', PACK),
        ('deflated fast', packed(PACK, 'p/', level=1), 'p', PACK), ('deflated hard', packed(PACK, 'p/', level=9), 'p', PACK),
        ('not deflated inside', packed(PACK, 'p/', level=0), 'p', PACK),
        ('a folder in a folder', packed(PACK, 'download/v2/p/'), 'p', PACK), ('no folder', packed(PACK), 'the pack', PACK),
        ('songs alone', packed(SONGS, 'p/'), 'p', SONGS), ('a name in other letters', packed(PACK, emoji + '/'), emoji, PACK),
        ('with a remark at its end', packed(SMALL, 'p/')[:-2] + struct.pack('<H', 400) + b'PK\5\6' * 100, 'p', SMALL),
        ('other files left out', packed(list({'p/' + k: v for k, v in mac.items()}.items()) + [('__MACOSX/p/music/._011.wav', b'x'), ('notes.txt', b'x')]), 'p', PACK),
        ('a link left out', packed(linked, 'p/', link='field/000/003.png'), 'p', SMALL),
        ('folders in capitals', renamed(renamed(packed(SMALL, 'p/'), 'p/field/000/001.png', 'p/FIELD/000/001.png'), 'p/pack.ini', 'p/Pack.INI'), 'p', SMALL),
        ('folders as entries', packed([('p/', b''), ('p/field/', b''), ('p/field/empty/', b'')] + [('p/' + k, v) for k, v in SMALL.items()]), 'p', SMALL)]
    back = packed(SMALL, 'p/')
    for k in SMALL:
        back = renamed(back, 'p/' + k, ('p/' + k).replace('/', '\\'))
    cases.append(('backslashes', back, 'p', SMALL))

    def beside(*more):                                     # the small pack in p/, and other files
        return packed([('p/' + k, v) for k, v in SMALL.items()] + list(more))
    caps = {'PACK.INI': b'scale=2\n', 'Tech/OBJ/004.PNG': b'a', 'sfx/Battle/009.WAV': b'b', 'TEXTS/Items.TXT': b'c', 'texts/36A0B0.TXT': b'd', 'ReadMe.TXT': b'e'}
    small = {'pack.ini': b'scale=2\n', 'tech/obj/004.png': b'a', 'sfx/battle/009.wav': b'b', 'texts/items.txt': b'c', 'texts/36A0B0.txt': b'd', 'ReadMe.TXT': b'e'}
    words = {'texts/items.txt': b'x'}
    cases += [
        ('a folder named in an old code page', packed(SMALL, 'DragQo/').replace(b'DragQo/', b'Drag\xC6o/'), 'Drag_o', SMALL),
        ('a letter of two bytes, the second a backslash', packed(SMALL, 'QQ/').replace(b'QQ/', b'\x95\x5C/'), '__', SMALL),
        ('a note named in an old code page', renamed(beside(('p/field/aQo.txt', b'x'), ('p/aQo.txt', b'x')), 'p/aQo.txt', b'p/a\xC6o.txt'), 'p', SMALL),
        ('a dot before each name', packed([('./', b'')] + [('./' + k, v) for k, v in SMALL.items()]), 'the pack', SMALL),
        ('a part that is a dot', packed(SMALL, 'p/./'), 'p', SMALL),
        ('a folder Windows cannot name', packed(SMALL, 'Sprites: HD./'), 'Sprites_ HD_', SMALL), ('... and one above it', packed(SMALL, 'vol. 1./C:/p/'), 'p', SMALL),
        ('capitals all the way', packed(caps, 'p/'), 'p', small),
        ('a pack named Music', packed(PACK, 'Music/'), 'Music', PACK), ('... or in a folder of that name', packed(PACK, 'Music/v2/p/'), 'p', PACK),
        ('words alone in a pack named texts', packed(words, 'texts/'), 'texts', words),
        ('a folder Music with nothing of a pack beside it', beside(('Music/preview.mp3', b'x'), ('Music/about.txt', b'x')), 'p', SMALL)]
    ok = 0
    for i, (what, data, name, want) in enumerate(cases):
        code, said, packs, rest = install(os.path.join(tmp, 'g%d' % i), data)
        fine = code == 0 and packs == {name + '/' + k: v for k, v in want.items()} and not rest
        ok += fine
        if not fine:
            print(SAY + 'good: %s: NOT AS ITS SOURCE (%s, %s): %s' % (what, code, said, sorted(packs)[:6]))
    left = install(os.path.join(tmp, 'left'), cases[10][1])[1]
    print(SAY + 'good: %d archives, %d come out as their source, byte for byte' % (len(cases), ok))
    print(SAY + 'good: ' + left)
    # A try that was stopped in the middle: what it wrote is its own to take away, a file that is not stays.
    half = {'.new-p/' + k: v[:3] for k, v in list(SMALL.items())[:3]}
    code, said, packs, rest = install(os.path.join(tmp, 'half'), packed(SMALL, 'p/'), before=half)
    print(SAY + 'good: after a try that was stopped: %s' % ('as its source' if code == 0 and packs == {'p/' + k: v for k, v in SMALL.items()} else 'WRONG: ' + said))
    code, said, packs, rest = install(os.path.join(tmp, 'mine'), packed(SMALL, 'p/'), before=dict(half, **{'.new-p/mine.txt': b'mine'}))
    print(SAY + 'good: ... with a file that is not its own: %s, %s' % (said[6:], 'the file stays' if packs == {'.new-p/mine.txt': b'mine'} else 'WRONG: %s' % sorted(packs)))


def bad(tmp):
    z = packed(SMALL, 'p/')
    one = 'p/field/000/001.png'
    stored = packed(SMALL, 'p/', zipfile.ZIP_STORED)
    broken = bytearray(stored)
    broken[stored.index(SMALL['field/000/001.png']) + 2500] ^= 4

    def named(now):                                        # a picture's name another
        return packed(list(('p/' + k, v) for k, v in SMALL.items()) + [(now, b'x')])
    sixteen = packed([('p/pack.ini', b'scale=1')] + [('p/field/%03d.png' % k, b'x') for k in range(17)])
    for k in range(17):
        sixteen = patched(sixteen, k + 1, 24, 'I', 128 << 20)
    cases = [
        ('a path up', named('p/field/../../../x.png')), ('a path up at its start', packed(SMALL, '../')), ('a path up in a file left out', named('../../x.exe')),
        ('a path from the top', packed(SMALL, '/p/')), ('a part that is none', named('p/field//x.png')),
        ('a path up with backslashes', renamed(named('p/field/aaaaaaaa/x.png'), 'p/field/aaaaaaaa/x.png', 'p/field/..\\..\\../x.png')),
        ('a stream', named('p/field/a.txt:b.png')), ('a zero byte', renamed(named('p/field/a_b.png'), 'p/field/a_b.png', 'p/field/a\0b.png')),
        ('a device', named('p/field/CON.png')), ('a device by number', named('p/music/com1.x/a.wav')), ('a dot at an end', named('p/field/a./b.png')),
        ('a name over 240 bytes', named('p/field/%s.png' % ('a' * 240))), ('a folder that is a device', packed(SMALL, 'NUL/')),
        ('a file twice', renamed(named('p/field/000/009.png'), 'p/field/000/009.png', one)),
        ('a file that is a folder too', named('p/field/000/001.png/x.png')),
        ('a size too small', patched(z, 1, 24, 'I', 4999)), ('a size too large', patched(z, 1, 24, 'I', 5001)), ('a false checksum', patched(z, 1, 16, 'I', 1)),
        ('a changed byte', bytes(broken)), ('two sizes', patched(stored, 1, 24, 'I', 4000)), ('a file over 128 MB', patched(z, 1, 24, 'I', (128 << 20) + 1)),
        ('over 2 GB in all', sixteen), ('a place past the end', patched(z, 1, 42, 'I', 0x7FFFFFF0)), ('a place that is none', patched(z, 1, 42, 'I', 7)),
        ('cut in half', z[:len(z) // 2]), ('cut at its end', z[:-3]), ('a directory too long', patched(z, None, 12, 'I', len(z))),
        ('more entries than it has', patched(patched(z, None, 8, 'H', 9), None, 10, 'H', 9)),
        ('encrypted', patched(z, 1, 8, 'H', 1)), ('another way of packing', packed(SMALL, 'p/', zipfile.ZIP_BZIP2)),
        ('zip64', patched(patched(z, None, 8, 'H', 0xFFFF), None, 10, 'H', 0xFFFF)), ('zip64 by its second end', z[:-22] + b'PK\6\7' + bytes(16) + z[-22:]),
        ('one of several parts', patched(z, None, 4, 'H', 1)), ('two packs', packed([(p + k, v) for p in ('p/', 'q/') for k, v in SMALL.items()])),
        ('a song beside the pack', packed([('p/' + k, v) for k, v in SMALL.items()] + [('Music/011.wav', b'x')])), ('two folders of songs', packed([(p + k, v) for p in ('p/', 'q/') for k, v in SONGS.items()])),
        ('pictures with no pack.ini', packed({'field/000/001.png': b'x'}, 'p/')), ('a pack.ini with no scale', packed(dict(SMALL, **{'pack.ini': b'x'}), 'p/')),
        ('no pack', packed({'a.txt': b'x'}, 'p/')), ('a folder with nothing of a pack', packed({'music/a.mp3': b'x'}, 'p/')), ('no file', packed({})),
        ('not a .zip', content(9, 3000)), ('nothing', b''), ('a name the menu cannot show', packed(SMALL, 'a##b/')), ('a name of 70 bytes', packed(SMALL, 'a' * 70 + '/'))]
    clean = 0
    there = {'mine/pack.ini': b'scale=1\n'}
    for i, (what, data) in enumerate(cases):
        code, said, packs, rest = install(os.path.join(tmp, 'b%d' % i), data, before=there)
        fine = code == 1 and packs == there and not rest
        clean += fine
        print(SAY + 'bad: %s: %s%s' % (what, said[len('pack: '):], '' if fine else '  -- LEFT SOMETHING (%s): %s %s' % (code, sorted(packs)[:6], sorted(rest)[:6])))
    print(SAY + 'bad: %d archives, %d refused with nothing left behind' % (len(cases), clean))
    there = {'P/old.txt': b'old'} if os.name == 'nt' else {'p/old.txt': b'old'}      # (Windows: one name in either case)
    code, said, packs, rest = install(os.path.join(tmp, 'taken'), z, before=there)
    print(SAY + 'bad: a name that is taken: %s, %s' % (said[len('pack: '):], 'as it was' if code == 1 and packs == there else 'CHANGED'))


def noise(tmp, seeds):
    bases = [packed(SMALL, 'p/'), packed(SMALL, 'p/', zipfile.ZIP_STORED), packed(dict(SMALL, **{'map/%03d.png' % k: content(k, 900) for k in range(12)}), 'a/b/p/')]
    known = set()
    for b in bases:
        with zipfile.ZipFile(io.BytesIO(b)) as z:
            known |= {z.read(n) for n in z.namelist()}

    def one(seed):
        r = random.Random(seed)
        z = bytearray(bases[seed % len(bases)])
        for _ in range(r.randint(1, 4)):
            top = entries(bases[seed % len(bases)])[0]
            at = r.randrange(top, len(z)) if r.random() < .6 and top < len(z) else r.randrange(len(z))   # (mostly in the directory)
            how = r.random()
            if how < .8:
                z[at] = r.choice((0, 0xFF, z[at] ^ 1 << r.randrange(8), r.randrange(256)))
            elif how < .9:
                del z[at:at + r.randint(1, 60)]
            else:
                z[at:at] = z[max(0, at - r.randint(1, 60)):at]
            if not z:
                z = bytearray(b'P')
        box = os.path.join(tmp, 'n%d' % seed)
        code, said, packs, rest = install(box, bytes(z))
        shutil.rmtree(box)
        wrong = ('CRASHED (%s)' % code if code not in (0, 1) else 'WROTE OUTSIDE' if rest else 'LEFT A PART' if code == 1 and packs or any(k.startswith('.new') for k in packs)
                 else 'A FILE THAT IS NOT THE PACK\'S' if any(v not in known for v in packs.values()) else None)
        return code, wrong, said
    with ThreadPoolExecutor(8) as pool:
        got = list(pool.map(one, range(seeds)))
    for seed, (code, wrong, said) in enumerate(got):
        if wrong:
            print(SAY + 'noise: seed %d: %s: %s' % (seed, wrong, said[:3000]))
    print(SAY + 'noise: %d damaged archives, %d handled wrongly' % (seeds, sum(1 for g in got if g[1])))
    print(SAY + 'noise: (%d still came out as a pack)' % sum(1 for g in got if g[0] == 0))


def paths():
    def read(name):
        with open(os.path.join(ROOT, name), encoding='utf-8') as f:
            return f.read()
    modes = set(re.findall(r'!strcmp\(argv\[i\], "(--[a-z-]+)"\)', read('src/app/field_modes.c').split('\nint fieldModeArt(')[1].split('\n}\n')[0])) - {'--assets'}
    mac = set(re.findall(r'"(--[a-z-]+)"', read('src/platform/macos_paths.m').split('\nstatic BOOL isPath(')[1].split('};')[0]))
    print(SAY + 'paths: %d modes take a folder, a Mac makes that of %d of them absolute%s' % (len(modes), len(modes & mac), ''.join(' MISSING ' + m for m in sorted(modes - mac))))
    print(SAY + 'paths: ... and the second of --pack-install: %s' % ('yes' if 'if (i > 2 && !strcmp(argv[i - 2], "--pack-install")) return YES;' in read('src/platform/macos_paths.m') else 'NO'))


def main():
    global EXE
    args, seeds = sys.argv[1:], 500
    if '--exe' in args:
        EXE = os.path.abspath(args[args.index('--exe') + 1])
        del args[args.index('--exe'):args.index('--exe') + 2]
    if '--seeds' in args:
        seeds = int(args[args.index('--seeds') + 1])
        del args[args.index('--seeds'):args.index('--seeds') + 2]
    with tempfile.TemporaryDirectory(prefix='ct_packzip_') as tmp:
        for what in args or ['good', 'bad', 'noise', 'paths']:
            noise(tmp, seeds) if what == 'noise' else paths() if what == 'paths' else {'good': good, 'bad': bad}[what](tmp)


if __name__ == '__main__':
    sys.stdout.reconfigure(encoding='utf-8', errors='replace')
    main()
