#!/usr/bin/env python3
"""A pack's words in the menus, the fights and on the maps (src/mods/wordpack.c, a mod), on drives of the game from a public save.

  same     the game's own words exported and put on as a pack: every picture is the one of the game without it
  changed  every word another, with accents: the pictures differ inside the words' places alone
  long     every word longer than its place: cut there, so the pictures differ inside the same places
  each of the three: the game's memory (its 128 KB, and the field's VRAM), looked at every 20 frames, is the one without the pack

    python tools/word_pack_check.py [<scene> ..]          (all of them: no name)
    python tools/word_pack_check.py --look <folder> <scene> <frame> ..      the changed pictures of these frames, as PNG files

A scene is a line of SCENES: a battery file, the buttons, the frames, the first one looked at and the places (x0, y0, x1, y1) the
words of the game's screens may stand in. A new list of words needs none of its own here: `reworded` changes every file there is.
"""
import glob
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXE = os.path.join(ROOT, 'build', 'Belthasar.exe')
OMEN = 'saves/public/fantasyanime/ctsave15-black_omen.srm'        # three saves; the party of three stands in a room
MENU = 'n:198,s:1,n:125,a:1,n:200,m:2,n:60'                       # the last save loaded, the menu open (frame 588)
SCENES = {
    'load': (OMEN, 'n:198,s:1,n:125,u:1,n:19,u:1,n:19', 370, 198, [(80, 36, 208, 132), (32, 144, 104, 168)]),
    'item': (OMEN, MENU + ',r:2,n:20,a:2,n:60,d:2,n:40,d:140,n:60,u:2,n:30', 950, 605, [(48, 84, 128, 208), (160, 84, 232, 208), (24, 54, 232, 72)]),
    'equip': (OMEN, MENU + ',a:2,n:40,a:2,n:40,d:2,n:20,a:2,n:60,d:2,n:60,d:60,n:20,b:2,n:60,b:2,n:60', 1030, 588,
              [(24, 60, 104, 208), (144, 76, 224, 128), (24, 180, 232, 204)]),
    'tech': (OMEN, MENU + ',r:2,n:12,r:2,n:30,a:2,n:60,a:2,n:60,d:2,n:60,r:2,n:60,d:2,n:60,r:2,n:40', 1000, 620, [(144, 52, 240, 156), (24, 174, 232, 196)]),
    'config': (OMEN, MENU + ',r:2,n:12,r:2,n:12,r:2,n:12,a:2,n:60,d:2,n:60,a:2,n:40,r:2,n:40,a:2,n:60', 900, 640, [(48, 180, 232, 204)]),
    'save': (OMEN, MENU + ',l:2,n:30,a:2,n:60,d:2,n:60', 740, 610, [(80, 22, 208, 112), (32, 134, 104, 158)]),
}


def game(args, **env):
    e = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', CT_NOAUDIO='1')
    e.pop('CT_ART_PACK', None)
    e.update(env)
    return subprocess.run([EXE, '--assets', 'ct_assets.dat'] + args, cwd=ROOT, env=e, capture_output=True, text=True,
                          encoding='utf-8', errors='replace', timeout=300).stdout


def play(tmp, scene, pack):
    """The scene's pictures by frame, and the game's memory on some of them."""
    save, script, frames, first, _ = SCENES[scene]
    pre, sram, ram = os.path.join(tmp, 'shot'), os.path.join(tmp, 'cart.srm'), os.path.join(tmp, 'ram')
    shutil.copyfile(os.path.join(ROOT, save), sram)
    env = {'CT_ART_PACK': pack} if pack else {}
    game(['--boot', '--selftest', os.path.join(tmp, 'last.raw'), '--frames', str(frames), '--walkscript', script], CT_SRAM=sram,
         CT_SETTINGS=os.path.join(tmp, 'none.ini'), CT_WIDESHOTS=pre, CT_WIDESHOTS_EVERY='1', CT_WIDESHOTS_FROM=str(first),
         CT_DUMPLIST=ram, CT_DUMPLIST_AT=','.join(str(n) for n in range(first, frames, 20)), **env)
    pics = {}
    for p in glob.glob(pre + '_f*.raw'):
        with open(p, 'rb') as f:
            pics[int(re.search(r'_f(\d+)', p).group(1))] = f.read()
        os.remove(p)
    memory = {}
    for p in glob.glob(ram + '_f*'):
        with open(p, 'rb') as f:
            memory[os.path.basename(p)] = f.read()
        os.remove(p)
    return pics, memory


def box(a, b):
    """The smallest place that holds every point that differs, or None."""
    w, h = struct.unpack_from('<II', a)
    at = [y for y in range(h) if a[8 + y * w * 3:8 + (y + 1) * w * 3] != b[8 + y * w * 3:8 + (y + 1) * w * 3]]
    return [(x, y) for y in at for x in range(w) if a[8 + (y * w + x) * 3:11 + (y * w + x) * 3] != b[8 + (y * w + x) * 3:11 + (y * w + x) * 3]]


def reworded(own, to, longer):
    """The exported files with other words in every entry: as many letters as its place holds, or more."""
    os.makedirs(os.path.join(to, 'texts'))
    for p in glob.glob(os.path.join(own, 'texts', '*.txt')):
        name, out, room = os.path.basename(p), [], ''
        if re.match(r'[0-9A-F]{6}\.txt', name):
            continue
        with open(p, encoding='utf-8') as f:
            for ln in f.read().split('\n'):
                room = ln if re.match(r'# \d+ (letters|points)', ln) else room
                number = re.match(r'\[(\d+)\]', ln)
                out.append(ln)
                if not number:
                    if ln[:1] != '#' and ln:
                        out.pop()
                    continue
                n, unit = re.match(r'# (\d+) (\w+)', room).groups()
                word = 'Ñú %s çãõéîj' % int(number[1]) if unit == 'letters' else 'Ímpar %s, só: ação à pé!' % int(number[1])
                if unit == 'points' and int(n) < 100:
                    word = 'Ão %s' % int(number[1])
                out.append((word * 9 if longer else word[:int(n)] if unit == 'letters' else word))
        with open(os.path.join(to, 'texts', name), 'w', encoding='utf-8') as f:
            f.write('\n'.join(out))
    return to


def look(folder, scene, frames):
    from PIL import Image
    tmp = tempfile.mkdtemp(prefix='word_pack_')
    try:
        game(['--texts-export', os.path.join(tmp, 'own')])
        pics, _ = play(tmp, scene, reworded(os.path.join(tmp, 'own'), os.path.join(tmp, 'changed'), False))
        for n in frames:
            w, h = struct.unpack_from('<II', pics[n])
            Image.frombytes('RGB', (w, h), pics[n][8:8 + w * h * 3]).resize((w * 3, h * 3), 0).save(os.path.join(folder, '%s_%d.png' % (scene, n)))
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


def main(names):
    tmp = tempfile.mkdtemp(prefix='word_pack_')
    try:
        own = os.path.join(tmp, 'own')
        print(re.sub(r'pack: .*?: (\d)', r'pack: \1', game(['--texts-export', own]).strip()))
        packs = {'same': own, 'changed': reworded(own, os.path.join(tmp, 'changed'), False), 'long': reworded(own, os.path.join(tmp, 'long'), True)}
        for name, pack in packs.items():
            out = game(['--pack-check', pack]).strip().split('\n')
            print('word-pack: %s: %s' % (name, ' / '.join(re.sub(r'text pack: .*?: (\d)', r'\1', ln) for ln in out[-2:])))
        for scene in names or SCENES:
            plain, memory = play(tmp, scene, None)
            for name, pack in packs.items():
                pics, end = play(tmp, scene, pack)
                hit = [d for d in (box(plain[k], pics[k]) for k in plain if plain[k] != pics.get(k, plain[k])) if d]
                places = SCENES[scene][4]
                out = {(x, y) for d in hit for x, y in d if not any(x0 <= x < x1 and y0 <= y < y1 for x0, y0, x1, y1 in places)}
                used = sum(any(x0 <= x < x1 and y0 <= y < y1 for d in hit for x, y in d) for x0, y0, x1, y1 in places)
                print('word-pack: %s %s: %d pictures, %d differ, in %d of %d places%s; the memory %s' % (
                    scene, name, len(pics), len(hit), used, len(places), ', %d points OUTSIDE them, x %d-%d y %d-%d' % (
                        len(out), min(x for x, _ in out), max(x for x, _ in out), min(y for _, y in out), max(y for _, y in out)) if out else '',
                    'was NOT READ' if len(set(memory.values())) < 4 else 'is the same, looked at %d times' % (len(memory) // 2) if end == memory else 'DIFFERS'))
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


if __name__ == '__main__':
    sys.stdout.reconfigure(encoding='utf-8')
    if sys.argv[1:2] == ['--look']:
        look(sys.argv[2], sys.argv[3], [int(n) for n in sys.argv[4:]])
    else:
        main(sys.argv[1:])
