#!/usr/bin/env python3
r"""The player's files as the Android app takes them (src/platform/player_files.c), with no ROM and no phone.

    python tools/player_files_check.py            build ct_player_files, ask it, read the sources
    python tools/player_files_check.py --keep     leave the made-up files in <build>/_playerfiles

The app's file screen (SetupActivity.java) and its start (src/platform/android.c) ask one function whether the game runs on the
folder's ct_assets.dat, so a file the start refuses always opens the screen. Until 0.39.0 the screen had its own copy of
the checks: it took a container of another version, the start refused it on every launch, and the way out it left was
clearing the app's storage, the save with it. It also asked for version 3 of ct_wide.dat when the game read version 4.

The files here are made up by tests/player_files_ask.c: a container of zeros with this build's own stamp, table layout
and #defines, and each fault set in a copy of it. Prints one line per group; exit 0 only if every answer is the expected.
"""
import os
import re
import shutil
import struct
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BUILD = os.path.join(ROOT, os.environ.get('CT_BUILD_DIR') or 'build')
OUT = os.path.join(BUILD, '_playerfiles')
EXE = os.path.join(BUILD, 'ct_player_files' + ('.exe' if os.name == 'nt' else ''))
JAVA = 'android/app/src/main/java/org/belthasar/ct/SetupActivity.java'
T_ROM_FREE, T_REVISION, T_HEADER, T_TABLE, T_DEFINES = 37, 38, 64, 65, 67
ASSETS, TABLES, WIDE, SAVE = 'ct_assets.dat', 'ct_tables.dat', 'ct_wide.dat', 'ct_sram.srm'


def read(rel):
    with open(os.path.join(ROOT, rel), encoding='utf-8') as f:
        return f.read()


def ask(what, path):
    r = subprocess.run([EXE, what, path], capture_output=True, text=True)
    return r.stdout.strip() if r.returncode == 0 else 'exit %d' % r.returncode


def entries(d):
    """[(type, id, offset, length, the entry's own place)]"""
    n = struct.unpack_from('<I', d, 8)[0]
    return [struct.unpack_from('<4I', d, 12 + 16 * i) + (12 + 16 * i,) for i in range(n)]


def turned(d, typ, at):
    """The container with a bit of the first `typ` entry's byte `at` turned (negative: from its end)."""
    e = next(x for x in entries(d) if x[0] == typ)
    b = bytearray(d)
    b[e[2] + (at if at >= 0 else e[3] + at)] ^= 1
    return bytes(b)


def retyped(d, typ):
    b = bytearray(d)
    for e in entries(d):
        if e[0] == typ:
            struct.pack_into('<I', b, e[4], 0x7FFF)
    return bytes(b)


def only(d, keep):
    es = [e for e in entries(d) if keep(e[0])]
    head, body = b'', b''
    for t, i, off, ln, _ in es:
        head += struct.pack('<4I', t, i, 12 + 16 * len(es) + len(body), ln)
        body += d[off:off + ln]
    return d[:8] + struct.pack('<I', len(es)) + head + body


def write(name, data):
    p = os.path.join(OUT, name)
    os.makedirs(os.path.dirname(p), exist_ok=True)
    with open(p, 'wb') as f:
        f.write(data)
    return p


def main():
    bad = []

    def want(group, label, got, expect):
        ok = got == expect if not expect.startswith('refused') else got.startswith('refused') and expect[9:] in got
        if not ok:
            bad.append('%s: %s: got "%s", expected "%s"' % (group, label, got, expect))
        return ok

    if '--no-build' not in sys.argv:
        p = subprocess.run([sys.executable, 'tools/build.py', 'ct_player_files'], cwd=ROOT, capture_output=True, text=True)
        if p.returncode:
            print(p.stdout[-3000:] + p.stderr[-1000:])
            print('player-files: FAIL: ct_player_files did not build')
            return 1
    shutil.rmtree(OUT, ignore_errors=True)
    os.makedirs(OUT)
    base = os.path.join(OUT, 'base.dat')
    if ask('pack', base) != 'written':
        print('player-files: FAIL: no container made')
        return 1
    good = open(base, 'rb').read()
    pack_types = lambda t: T_HEADER <= t <= T_DEFINES
    bare = only(good, lambda t: not pack_types(t))
    alone = only(good, pack_types)

    # the folder's container, as the screen and the start both ask
    folders = [
        ('this version', {ASSETS: good}, 'runs'),
        ('no tables inside, a pack beside it', {ASSETS: bare, TABLES: alone}, 'runs'),
        ('no file', {}, 'refused: missing'),
        ('cut short', {ASSETS: good[:-1]}, 'refused: damaged'),
        ('not a container', {ASSETS: b'\0' * 4096}, 'refused: damaged'),
        ('one that needs the ROM', {ASSETS: retyped(good, T_ROM_FREE)}, 'refused: needs the ROM'),
        ('another version', {ASSETS: turned(good, T_REVISION, 0)}, 'refused: another version'),
        ('from before the stamp', {ASSETS: retyped(good, T_REVISION)}, 'refused: another version'),
        ('no tables', {ASSETS: bare}, 'refused: no tables'),
        ('another set of tables', {ASSETS: turned(good, T_HEADER, -1)}, 'refused: tables'),
        ('a table of another layout', {ASSETS: turned(good, T_TABLE, only_layout(good))}, 'refused: tables'),
        ('a #define renamed', {ASSETS: turned(good, T_DEFINES, 5)}, 'refused: tables'),
    ]
    n = 0
    for i, (label, files, expect) in enumerate(folders):
        d = os.path.join(OUT, 'f%02d' % i)
        os.makedirs(d)
        save = write('f%02d/%s' % (i, SAVE), bytes(range(256)) * 32)
        for name, data in files.items():
            write('f%02d/%s' % (i, name), data)
        n += want('folder', label, ask('run', d), expect)
        if open(save, 'rb').read() != bytes(range(256)) * 32 or sorted(os.listdir(d)) != sorted(list(files) + [SAVE]):
            bad.append('folder: %s: the folder changed' % label)
    print('player-files: a folder: %d of %d answers right' % (n, len(folders)))

    # a picked file, known by its content
    version = int(re.search(r'memcmp\(d, "CTWD", 4\) \|\| rd32\(d \+ 4\) != (\d+)', read('src/mods/widext.c')).group(1))   # the game's reader
    wide = os.path.join(OUT, 'wide.dat')
    ask('wide%d' % version, wide)
    w = open(wide, 'rb').read()
    picks = [
        ('the assets', good, ASSETS), ('a table pack', alone, TABLES), ('assets without tables', bare, ASSETS),
        ('the Steam margins', w, WIDE), ('a save', b'\1' * 8192, SAVE),
        ('the assets of another version', turned(good, T_REVISION, 7), 'refused: another version'),
        ('margins one version older', w[:4] + struct.pack('<I', version - 1) + w[8:], 'refused: made by another version'),
        ('margins one version newer', w[:4] + struct.pack('<I', version + 1) + w[8:], 'refused: made by another version'),
        ('margins cut short', w[:12], 'refused: damaged'),
        ('a ROM', b'\0' * (4 << 20), 'refused: looks like the ROM'),
        ('a ROM with a header', b'\0' * ((4 << 20) + 512), 'refused: looks like the ROM'),
        ('a note', b'hello', 'refused: an 8192-byte battery save, and a pack has to be a .zip'),
    ]
    n = 0
    for i, (label, data, expect) in enumerate(picks):
        n += want('picked', label, ask('name', write('p%02d.bin' % i, data)), expect)
    print('player-files: a picked file: %d of %d answers right' % (n, len(picks)))

    # one number for the margins in its three places, and no check of the screen's own
    app = re.search(r'WIDE_VERSION = (\d+)', read('src/platform/player_files.c')).group(1)
    want('sources', 'ct_wide.dat: src/platform/player_files.c takes the version src/mods/widext.c reads', app, str(version))
    py = re.search(r"b'CTWD' \+ struct\.pack\('<IIII', (\d+)", read('tools/steam_wide.py'))
    want('sources', 'ct_wide.dat: tools/steam_wide.py writes the version src/mods/widext.c reads', py.group(1) if py else 'not found', str(version))
    java, jni = read(JAVA), read('src/platform/android.c')
    natives = re.findall(r'static native \w+ (\w+)\(', java)
    want('sources', 'the screen asks the library', ' '.join(sorted(natives)), 'assetsProblem fileName packInstall packIs wideProblem')
    for f in natives:
        if 'Java_org_belthasar_ct_SetupActivity_%s(' % f not in jni:
            bad.append('sources: SetupActivity.%s has no function in src/platform/android.c' % f)
    if 'CtPlayerAssetsRun(' not in jni.split('int CtAndroidConfigure', 1)[1]:
        bad.append('sources: the start does not ask CtPlayerAssetsRun')
    copied = re.findall(r"RandomAccessFile|== '[A-Z]'|\b(?:8192|4194304|1024 \* 1024)\b", java)
    if copied:
        bad.append('sources: SetupActivity.java reads a file\'s content itself: %s' % ', '.join(sorted(set(copied))))
    print('player-files: ct_wide.dat version %d; the screen asks %d questions of the library' % (version, len(natives)))
    for b in bad:
        print('player-files: ' + b)
    if '--keep' not in sys.argv:
        shutil.rmtree(OUT, ignore_errors=True)
    print('player-files: %s' % ('FAIL: %d wrong' % len(bad) if bad else 'OK'))
    return 1 if bad else 0


def only_layout(d):
    """The place of the first table's layout hash in its entry: after its name (a length byte), padded to 4, and its size."""
    e = next(x for x in entries(d) if x[0] == T_TABLE)
    return ((1 + d[e[2]] + 3) & ~3) + 4


if __name__ == '__main__':
    sys.exit(main())
