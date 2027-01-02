#!/usr/bin/env python3
"""What players made with 1.0.0 -- F5 files and a battery save -- and whether this build goes on from it as 1.0.0 did.

    python tools/release10.py check [--exe <Belthasar>] [name ...]   this build against 1.0.0's own answers, a line a file
    python tools/release10.py make  [--force] [name ...]             the files and the answers, by 1.0.0 itself
    python tools/release10.py build                                  1.0.0 from its tag (about 13 minutes)

The moments are tools/fixtures/release10.json's; the files hold the game's memory, so they are made here and never committed
(python tools/fixtures.py make all makes them too). 1.0.0 is the tag v1.0.0, built in a clone of its own with its own setup:
build/_release10, or the folder CT_RELEASE10 names. A tree that is not that tag as it was is refused.

Making one: 1.0.0 plays to the moment, F5 is pressed (CT_DEBUG_KEYS) and the run goes on: what its memory is then, frame by
frame, is "never left". Two more runs of 1.0.0 open the file, as `--loadstate` does and by F9 five frames later: those are
the answers. `check` does the same two with this build and compares every frame's picture, memory (128 KB), tiles (VRAM) and
sound. For the battery save both start from power-on and choose it in the Load screen.

    release10: <file>  start: as 1.0.0; F9: as 1.0.0, as if never left (60 frames)

"not as if never left" is something 1.0.0 itself loses; a build that mends it says "as if never left, where 1.0.0 was not".
"""
import argparse
import concurrent.futures as cf
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TAG, SCENE_BYTES, STATE_VERSION = 'v1.0.0', 22600, 6
WHAT = ('picture', 'memory', 'tiles', 'sound')
F9_AT, FRAME_SOUND = 5, 534 * 4                            # the frame F9 is pressed on (an entry's "f9" when it says one); a frame of CT_AUDIO_PCM
BOOT = ['--boot', '--walkscript', 'n:198,s:1,n:203,a:1,n:2000']   # Start at the title, A on the first save of the Load screen
BOOT_FROM = 390                                            # ...and the first frame compared, just before that A


def entries():
    with open(os.path.join(ROOT, 'tools', 'fixtures', 'release10.json'), encoding='utf-8') as f:
        return json.load(f)['fixtures']


def name_of(e):
    return os.path.basename(e['path']).rsplit('.', 1)[0]


# ---- 1.0.0 ----
def folder():
    return os.environ.get('CT_RELEASE10') or os.path.join(ROOT, 'build', '_release10')


def git(*a, cwd=ROOT):
    return subprocess.run(('git',) + a, cwd=cwd, capture_output=True, text=True).stdout.strip()


def program():
    """(1.0.0, its data), checked to be 1.0.0."""
    d = folder()
    exe = os.path.join(d, 'build', 'Belthasar.exe')
    if not os.path.exists(exe):
        raise SystemExit('release10: no 1.0.0 in %s: python tools/release10.py build (about 13 minutes)' % d)
    want = git('rev-parse', TAG + '^{commit}')
    size = subprocess.run([exe, '--statesize'], capture_output=True, text=True, timeout=60).stdout.strip()
    if not want or git('rev-parse', 'HEAD', cwd=d) != want or git('status', '--porcelain', '--untracked-files=no', cwd=d) or \
            size != 'ctfs: sizeof(CtScene)=%d version=%d' % (SCENE_BYTES, STATE_VERSION):
        raise SystemExit('release10: %s is not the tag %s as it was' % (d, TAG))
    return exe, os.path.join(d, 'ct_assets.dat')


def build():
    d = folder()
    if not os.path.exists(os.path.join(d, '.git')):
        if subprocess.run(['git', '-c', 'advice.detachedHead=false', 'clone', '-q', '--no-hardlinks', '--branch', TAG, ROOT, d]).returncode:
            raise SystemExit('release10: no tag %s here (git fetch --tags)' % TAG)
    for what in ('Chrono_Trigger_USA_SNES.sfc', 'third_party'):   # the dump, and the libraries fetched for this tree
        src, dst = os.path.join(ROOT, what), os.path.join(d, what)
        if os.path.exists(dst) or not os.path.exists(src):
            continue
        if os.path.isdir(src):
            shutil.copytree(src, dst)
        else:
            shutil.copyfile(src, dst)
    print('release10: building 1.0.0 with its own setup in %s (about 13 minutes)' % d, flush=True)
    env = {k: v for k, v in os.environ.items() if not k.startswith('CT_')}
    if subprocess.run([sys.executable, 'tools/setup.py', '--no-steam'], cwd=d, env=env).returncode:
        raise SystemExit('release10: 1.0.0 did not build')
    program()


# ---- A run ----
def play(prog, d, args, frames, keys='', env=None):
    """([the four sums of each frame], the last frame's memory, the log) of a run in the folder `d`."""
    e = {k: v for k, v in os.environ.items() if not k.startswith('CT_')}
    e.update(SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', CT_AUDIO_LOCKSTEP='1', CT_DEBUG_KEYS=keys,
             CT_SHOTS='s', CT_SHOTS_AT=','.join(map(str, frames)), CT_SHOTS_VRAM='1', CT_SHOTS_EXIT='1', CT_AUDIO_PCM='pcm',
             CT_SRAM='battery.srm', CT_SETTINGS='none.ini', CT_ROM=os.path.join(ROOT, 'Chrono_Trigger_USA_SNES.sfc'),
             PATH=os.path.join(ROOT, 'build') + os.pathsep + os.environ.get('PATH', ''), **(env or {}))
    args = [os.path.join(ROOT, a) if a.startswith('saves/') else a for a in args]
    r = subprocess.run([prog[0], '--assets', prog[1]] + args, cwd=d, env=e, capture_output=True, text=True, errors='replace', timeout=300)
    def read(name):
        p = os.path.join(d, name)
        if not os.path.exists(p):
            return b''
        with open(p, 'rb') as f:
            return f.read()
    sums, memory, pcm = [], b'', read('pcm')
    for f in frames:
        memory = read('s_f%d.wram' % f)
        parts = (read('s_f%d.raw' % f), memory, read('s_f%d.vram' % f), pcm[f * FRAME_SOUND:(f + 1) * FRAME_SOUND])
        if not all(parts):
            raise RuntimeError('the run ended before frame %d: %s' % (f, r.stderr[-300:]))
        sums.append([hashlib.blake2b(p, digest_size=8).hexdigest() for p in parts])
    return sums, memory, r.stderr


def pad(*parts):
    s = ','.join(p for p in parts if p)
    return ['--walkscript', s] if s else []


def opened(prog, path, then, frames, f9=F9_AT):
    """What `prog` does with the file: {'start': (sums, memory), 'F9': the same}; for a battery save, 'Load screen'."""
    with tempfile.TemporaryDirectory() as top:
        if path.endswith('.srm'):
            shutil.copyfile(path, os.path.join(top, 'battery.srm'))
            sums, memory, log = play(prog, top, BOOT, range(BOOT_FROM, BOOT_FROM + frames))
            return {'Load screen': (sums, memory)}
        out = {}
        for road, at in (('start', 0), ('F9', f9)):
            d = os.path.join(top, road)
            os.makedirs(d)
            for end in ('', '.apu'):
                if os.path.exists(path + end):
                    shutil.copyfile(path + end, os.path.join(d, 'ct_debug.state' + end))
            keys = 'f9@%d' % at if at else ''
            sums, memory, log = play(prog, d, ['--loadstate', 'ct_debug.state'] + pad('n:%d' % at if at else '', then), range(at, at + frames), keys)
            if '[loadstate] restored' not in log or (at and '[debug] F9: loaded' not in log):
                raise RuntimeError('not opened: ' + ' / '.join(re.findall(r'\[(?:state|loadstate|debug)\] .*', log)[:3]))
            out[road] = (sums, memory)
        return out


# ---- What a file holds: 1.0.0's struct by its offsets, so that a moment that moved is seen when it is made ----
def holds(path, owner):
    """The words of tools/fixtures/release10.json's "is" that are true of an F5 file."""
    with open(path, 'rb') as f:
        b = f.read()
    if struct.unpack_from('<4sII', b) != (b'CTFS', STATE_VERSION, SCENE_BYTES):
        raise RuntimeError('not a file of 1.0.0')
    scene, w = b[12:12 + SCENE_BYTES], b[12 + SCENE_BYTES + 32:12 + SCENE_BYTES + 32 + 0x20000]
    def num(at):
        return struct.unpack_from('<i', scene, at)[0]
    objects, header, box, speaker = num(12), num(16), num(21684), num(21716)
    out = {owner or 'a room'}
    if num(22288) > 0:
        out.add('a song on its way')
    if sum(not w[0x2980 + k] & 0x80 for k in range(3)) == 3:
        out.add('three characters')
    for k in range(objects):
        slot = struct.unpack_from('<16i', scene, 8236 + 64 * k)
        ip, level = slot[0] + header, slot[9]
        if slot[0] < 0:
            continue
        op, saved = w[0x12001 + ip], [q for q in range(level + 1, 8) if slot[1 + q]]
        out |= {word for word, true in (
            ('a call that waits', op in (4, 7) and w[0x10980 + 2 * k]), ('interrupted twice', len(saved) >= 2),
            ('a talk with an idle figure', box and speaker == k and level < 7 and not saved), ('a paused script', w[0x1000 + 2 * k] & 0x80),
            ('the party gathers after a fight', 0x16FF <= ip < 0x171F), ('the party walks to its tiles', 0x171F <= ip < 0x177F),
            ('a figure is shoved', 0x177F <= ip < 0x1785)) if true}
    return out


# ---- Making ----
def answer_of(path):
    return path + '.answer.json', path + '.answer.wram'


def make_one(prog, e):
    path, then, frames, f9 = os.path.join(ROOT, e['path']), e.get('then', ''), e['frames'], e.get('f9', F9_AT)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    stayed = None
    with tempfile.TemporaryDirectory() as d:
        if 'without' in e:                                 # a copy with a part left out
            src = os.path.join(ROOT, e['from'])
            with open(src, 'rb') as f:
                b = f.read()
            made = {'': b[:12 + SCENE_BYTES + 32 + 0x20000] if e['without'] == 'tiles' else b}
            if e['without'] != 'sound':
                with open(src + '.apu', 'rb') as f:
                    made['.apu'] = f.read()
        else:
            battery, at = path.endswith('.srm'), e['at']
            if battery:                                    # saved over a public save, so that it holds a whole story
                shutil.copyfile(os.path.join(ROOT, e['from']), os.path.join(d, 'battery.srm'))
            sums, _, log = play(prog, d, e['start'] + pad(*((e['pad'], then) if 'pad' in e else ())), range(at, at + frames),
                                '' if battery else 'f5@%d' % at, e.get('env'))
            names = {'': 'battery.srm'} if battery else {'': 'ct_debug_001.state', '.apu': 'ct_debug_001.state.apu'}
            made = {}
            for end, n in names.items():
                with open(os.path.join(d, n), 'rb') as f:
                    made[end] = f.read()
            if battery:
                with open(os.path.join(ROOT, e['from']), 'rb') as f:
                    if f.read() == made['']:
                        raise RuntimeError('%s: nothing was saved' % e['path'])
            if not battery:
                with open(os.path.join(d, 'ct_debug_log.txt'), encoding='utf-8', errors='replace') as f:
                    who = re.search(r'\[(.*?): ct_debug.state not updated\]', f.read())
                lacks = set(e['is']) - holds(os.path.join(d, names['']), who and who.group(1))
                if lacks:
                    raise RuntimeError('%s: frame %d is not the moment any more: %s' % (e['path'], at, ', '.join(sorted(lacks))))
                stayed = [s[1] for s in sums]
    for end in ('', '.apu'):
        if end in made:
            with open(path + end, 'wb') as f:
                f.write(made[end])
        elif os.path.exists(path + end):
            os.remove(path + end)
    got = opened(prog, path, then, frames, f9)
    if stayed is None and 'without' in e:                  # (never left: as the file it is a copy of)
        with open(answer_of(os.path.join(ROOT, e['from']))[0], encoding='utf-8') as f:
            stayed = json.load(f)['stayed']
    js, mem = answer_of(path)
    with open(mem, 'wb') as f:
        f.write(b''.join(m for _, m in got.values()))
    with open(js, 'w', encoding='utf-8', newline='\n') as f:
        json.dump({'by': TAG, 'then': then, 'frames': frames, 'f9': f9, 'stayed': stayed, 'roads': {r: s for r, (s, _) in got.items()}}, f)
    return e['path']


def missing(e):
    path = os.path.join(ROOT, e['path'])
    return [p for p in (path,) + answer_of(path) if not os.path.exists(p)]


def make(todo, jobs=4):
    """The fixtures `todo`, by 1.0.0: the copies of a file after the file."""
    prog = program()
    with cf.ThreadPoolExecutor(max(1, min(jobs, 4))) as ex:
        for some in ([e for e in todo if 'without' not in e], [e for e in todo if 'without' in e]):
            for p in ex.map(lambda e: make_one(prog, e), some):
                print('fixture %s: made by 1.0.0' % p, flush=True)


# ---- Checking ----
def apart(a, b):
    """' from frame 12: memory, sound', or '' for the same sums."""
    for k, (x, y) in enumerate(zip(a, b)):
        if x != y:
            return ' from frame %d: %s' % (k, ', '.join(w for j, w in enumerate(WHAT) if any(p[j] != q[j] for p, q in zip(a, b))))
    return ''


def verdict(road, want, got, stayed):
    d = apart(want, got)
    if road != 'F9' or not stayed:
        return 'DIFFERENT' + d if d else 'as 1.0.0'
    kept, keeps = ([s[1] for s in x] == stayed for x in (want, got))
    if not d:
        return 'as 1.0.0, %sas if never left' % ('' if kept else 'not ')
    return 'as if never left, where 1.0.0 was not' if keeps and not kept else 'DIFFERENT' + d


def check_one(prog, e, known):
    """(its line, the bytes that differ, whether this build does as 1.0.0 did or better)."""
    path = os.path.join(ROOT, e['path'])
    js, mem = answer_of(path)
    with open(js, encoding='utf-8') as f:
        a = json.load(f)
    with open(mem, 'rb') as f:
        m = f.read()
    try:
        got = opened(prog, path, a['then'], a['frames'], a['f9'])
    except RuntimeError as why:
        return '%s (1.0.0 opened it)' % str(why).strip(), [], False
    words, named, good = [], [], True
    for k, (road, want) in enumerate(a['roads'].items()):
        v = verdict(road, want, got[road][0], a['stayed'])
        words.append('%s: %s' % (road, v))
        if 'DIFFERENT' in v:
            good = False
            old, new = m[k * 0x20000:(k + 1) * 0x20000], got[road][1]
            named += ['%s $%05X %02X -> %02X %s' % (road, i, old[i], new[i], ' '.join(known.get(i, ()))) for i in range(0x20000) if old[i] != new[i]][:12]
    return '%s (%d frames)' % ('; '.join(words), a['frames']), named, good


def check(todo, exe):
    import legs_ab
    prog, known, bad = (os.path.abspath(exe), os.path.join(ROOT, 'ct_assets.dat')), legs_ab.wram_names(), 0
    lack = [e['path'] for e in todo if missing(e)]
    if lack:
        raise SystemExit('release10: not made here: %s (python tools/release10.py make)' % ', '.join(lack))
    with cf.ThreadPoolExecutor(4) as ex:
        for e, (line, named, good) in zip(todo, ex.map(lambda e: check_one(prog, e, known), todo)):
            print('release10: %-16s %s' % (name_of(e), line))
            for n in named:
                print('    ' + n)
            bad += not good
    return 1 if bad else 0


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('cmd', choices=['check', 'make', 'build'])
    ap.add_argument('names', nargs='*')
    ap.add_argument('--exe', default=os.path.join(ROOT, 'build', 'Belthasar.exe'))
    ap.add_argument('--force', action='store_true')
    a = ap.parse_intermixed_args()
    if a.cmd == 'build':
        return build()
    todo = [e for e in entries() if not a.names or name_of(e) in a.names]
    if a.cmd == 'check':
        return check(todo, a.exe)
    return make([e for e in todo if a.force or missing(e)])


if __name__ == '__main__':
    sys.exit(main())
