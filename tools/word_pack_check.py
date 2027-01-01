#!/usr/bin/env python3
"""A pack's words in the menus, the fights and on the maps (src/mods/wordpack.c, a mod), on drives of the game from a public save.

  same     the game's own words exported and put on as a pack: every picture is the one of the game without it
  changed  every word another, with accents: the pictures differ inside the words' places alone
  long     every word longer than its place: cut there, so the pictures differ inside the same places; and a treasure's box of its own
  each of the three: the game's memory (its 128 KB and the field's VRAM, and a fight's own page), looked at every 20 frames, is the one
            without the pack
  files    the files alone: what --pack-check says of one of each fault, and the export with no dump of the cartridge

    python tools/word_pack_check.py [files | <scene> ..]          (every scene: no name; about four minutes)
    python tools/word_pack_check.py --look <folder> <scene> <frame> ..      the changed pictures of these frames, as PNG files

A scene is a line of SCENES: a battery file (or a field's or a world's memory, or the game's arguments), the buttons, the frames, the first one looked at, the places (x0, y0,
x1, y1) the words of the game's screens may stand in, and more of the environment. The members of a battery are named after labels,
which the pack changes: their names stand in no place, so one that changes with the label is seen. A new list of words needs none of its own here: `reworded` changes every file there is.
"""
import glob
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import vwf_cost_proto  # noqa: E402  (slot_sum: FF/FBE7's checksum)

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXE = os.path.join(ROOT, 'build', 'Belthasar.exe')
OMEN = 'saves/public/fantasyanime/ctsave15-black_omen.srm'        # three saves; the party of three stands in a room
CASTLE = 'saves/public/fantasyanime/ctsave06-magus_castle.srm'    # weapons in the bag, techs still to learn
MENU = 'n:198,s:1,n:125,a:1,n:200,m:2,n:60'                       # the last save loaded, the menu open (frame 588)
NAMES = ['Armor', 'Save', 'Erase', 'Menu', 'Yes', 'No', 'Equip']      # the members'
SHOP = 'saves/field_re/shop90.lakewram'                           # the fair's merchant before the party (tools/fixtures.py makes it)
WORLD = 'saves/field_re/ow_w0.lakewram'                           # on foot by a town (tools/fixtures.py makes it)
ARENA = 'saves/battle_re/gato_wait.lakewram'                      # the fair's robot before his fight (tools/fixtures.py makes it)
BAG = '2401=9D,2501=01,2402=A8,2502=01,2403=02,2503=02'           # two rings and two swords: gear to compare, and a weapon to sell


def panel(x, y):
    """A member's panel, its text at x: LV, HP and MP. The name between them is the player's."""
    return [(x + 48, y, x + 64, y + 8), (x, y + 8, x + 24, y + 24)]


def saved(y):
    """What the Save and Load menus say of a save, from line y: the era, TIME, G, Save, and three members."""
    return [(32, y - 6, 104, y + 18), (24, y + 20, 64, y + 28), (96, y + 36, 104, y + 44), (24, y + 52, 64, y + 60)] + party(y)


def party(y):
    return [p for k in range(3) for p in ((192, y - 4 + 24 * k, 208, y + 4 + 24 * k), (144, y + 4 + 24 * k, 160, y + 12 + 24 * k),
                                          (192, y + 4 + 24 * k, 216, y + 12 + 24 * k))]


def staged(enemies, **at):
    """The memory of a fight with `enemies` (battle_sim.py: id, slot, x, y), three members with every tech, and `at`'s own bytes."""
    import battle_ab
    import battle_sim
    m = battle_ab.pokes_for([0, 1, 2], extra=battle_sim.staging_pokes(enemies))
    m.update({a: 0xFF for a in range(0x283E, 0x2850)})
    for i, item in enumerate((0xBD, 0xC2, 0xC8, 0xBE)):
        m[0x2400 + i], m[0x2500 + i] = item, 5 + i
    for name, v in zip(NAMES, range(7)):
        for k, c in enumerate(text(name).ljust(6, b'\0')):
            m[0x2C23 + 6 * v + k] = c
    m.update({int(a[1:], 16): v for a, v in at.items()})
    return m


def text(s):
    """A name in the game's letters."""
    return bytes(ord(c) - ord('a') + 0xBA if c.islower() else ord(c) - ord('A') + 0xA0 for c in s)


MESSAGE, ENEMIES = (7, 10, 248, 27), (7, 168, 96, 206)           # a fight's window, and its strip
COMMANDS = [(15 + 48 * k, 168, 48 + 48 * k, 206) for k in range(3)]
THREE = [(0x15, 5, 6, 7), (0x0C, 9, 8, 7), (0x0D, 8, 10, 7)]
NOVICE = dict({'x%X' % a: 0 for a in range(0x283E, 0x2850)}, x2837=0, x2830=0, x2838=0x80, x2831=1, x262B=1, x262C=0, x262D=1, x262E=0)   # one that rises and learns
NAME = (80, 64, 176, 80)                                          # the place's, over the lead
HEADER = [(56, 32, 136, 40), (152, 32, 232, 40)]                  # Use/Move, Organize
BAGS = HEADER + [(48, 84, 128, 208), (160, 84, 232, 208)]
TECHS = panel(40, 24) + [(40, 48, 96, 56), (144, 52, 240, 156), (24, 174, 232, 196)]
MERCHANT = [(24, 48, 104, 56), (80, 72, 88, 80), (32, 104, 96, 112), (32, 128, 96, 136)]   # Buy and Sell or Equip, the purse's G, Owned, Equipped
TITLES = (80, 36, 208, 132)
SCENES = {
    'load': (OMEN, 'n:198,s:1,n:125,u:1,n:19,u:1,n:19', 370, 198, [(104, 23, 184, 31), TITLES] + saved(149)),
    'item': (OMEN, MENU + ',r:2,n:20,a:2,n:60,d:2,n:40,d:140,n:60,u:2,n:30', 950, 605, BAGS + [(24, 54, 232, 72)]),
    'equip': (OMEN, MENU + ',a:2,n:40,a:2,n:40,d:2,n:20,a:2,n:60,d:2,n:60,d:60,n:20,b:2,n:60,b:2,n:60', 1030, 588,
              [(24, 60, 104, 208), (144, 76, 224, 128), (24, 180, 232, 204), (176, 64, 216, 72), (120, 132, 152, 164), (176, 132, 216, 164),
               (120, 168, 208, 176), (120, 184, 168, 200), (24, 176, 64, 184), (96, 192, 104, 200)] + panel(24, 24) + panel(24, 72) + panel(24, 120)),
    'tech': (OMEN, MENU + ',r:2,n:12,r:2,n:30,a:2,n:60,a:2,n:60,d:2,n:60,r:2,n:60,d:2,n:60,r:2,n:40', 1000, 620,
             TECHS + panel(40, 72) + panel(40, 120) + [(40, 96, 96, 104), (40, 144, 96, 152)]),
    'config': (OMEN, MENU + ',r:2,n:12,r:2,n:12,r:2,n:12,a:2,n:60,d:2,n:60,a:2,n:40,r:2,n:40,a:2,n:60', 900, 640,
               [(48, 180, 232, 204), (144, 32, 184, 40), (192, 32, 232, 40), (144, 80, 176, 88), (144, 100, 200, 168)]),
    'save': (OMEN, MENU + ',l:2,n:30,a:2,n:60,d:2,n:60', 740, 610, [(80, 22, 208, 112)] + saved(140)),
    'info': (CASTLE, MENU + ',r:2,n:20,a:2,n:60' + ',d:2,n:12' * 17 + ',a:2,n:30,a:2,n:60,b:2,n:30' + ',d:2,n:12' * 3 + ',a:2,n:30,a:2,n:60', 1160, 900, BAGS + [(24, 54, 232, 72), (144, 96, 160, 112), (144, 176, 192, 184)]),
    'need': (CASTLE, MENU + ',r:2,n:12,r:2,n:30,a:2,n:60,a:2,n:60,d:2,n:40,d:2,n:40,d:2,n:40,d:2,n:40,d:2,n:40,d:2,n:40', 980, 700,
             TECHS + [(40, 72, 120, 80), (40, 88, 80, 96)]),
    'form': (OMEN, MENU + ',l:2,n:12,l:2,n:30,a:2,n:60', 720, 650, panel(72, 24) + panel(72, 72) + panel(72, 120) + [(104, 184, 168, 192)]),
    'saveask': (OMEN, MENU + ',l:2,n:30,a:2,n:60,a:2,n:60,b:2,n:30', 760, 690, [(80, 22, 208, 112), (188, 28, 228, 60), (200, 64, 232, 88)] + saved(140)),
    'erase': (OMEN, 'n:198,s:1,n:125', 480, 410, [(104, 23, 184, 31), TITLES, (188, 53, 228, 85), (200, 89, 232, 113)] + saved(149), {'CT_HOLDBTN2': 'C@400:2'}),
    'plus': (OMEN, 'n:198,s:1,n:125,u:1,n:19,u:1,n:19,u:1,n:19,r:1,n:20,a:1,n:60,u:1,n:30', 490, 340,
             [(40, 23, 120, 31), (144, 23, 232, 31), TITLES, (32, 165, 104, 197)] + saved(149), {'finished': 1}),
    'shop': (SHOP, 'n:10,a:1,n:150,a:1,n:40,a:1,n:40,b:1,n:30,b:1,n:30,r:1,n:30,a:1,n:40,a:1,n:40,b:1,n:20,d:1,n:30,d:1,n:30,d:1,n:20,a:1,n:40', 620, 60,
             MERCHANT + [(120, 48, 200, 148), (128, 72, 208, 80), (136, 120, 192, 128), (224, 96, 232, 104)], {'CT_POKEWRAM': BAG}),
    'shopgear': (SHOP, 'n:10,a:1,n:50,d:1,n:90,a:1,n:90,u:1,n:30,a:1,n:30,d:1,n:30,u:1,n:30,a:1,n:30,d:1,n:30,b:1,n:30', 480, 60,
                 MERCHANT + [(24, 48, 104, 148), (152, 48, 232, 96), (128, 100, 160, 136), (184, 100, 224, 136), (128, 136, 216, 144), (24, 16, 232, 36)],
                 {'CT_POKEWRAM': BAG}),
    'exchange': (OMEN, 'n:198,s:1,n:125,a:1,n:500', 700, 560, [(48, 168, 112, 204)] + [p for k in range(7) for p in panel(24 if k < 3 else 152, 24 + 48 * (k if k < 3 else k - 3))], {'CT_HOLDBTN': '4@530:2'}),
    'refused': (OMEN, 'n:198,s:1,n:125,a:1,n:500', 640, 560, [(48, 168, 112, 204)] + [p for k in range(7) for p in panel(24 if k < 3 else 152, 24 + 48 * (k if k < 3 else k - 3))],
                {'CT_HOLDBTN': '4@530:2', 'CT_POKEWRAM_LIST': '515:100BA=01'}),       # (the byte a script sets where nobody may be exchanged)
    'mode': (('--newgame',), 'n:130,d:2,n:150', 280, 30, [(40, 134, 232, 168), (104, 80, 200, 92), (112, 96, 208, 108)]),
    'chest': (('--scene', '26', '--at', '488', '623'), 'u:2,.:4,a:4,.:120,a:4,.:40,a:4,.:120', 290, 2, [(8, 0, 248, 88), (8, 136, 248, 211)]),
    'gold': (('--scene', '14', '--at', '664', '159'), 'u:2,.:4,a:4,.:150', 150, 2, [(8, 0, 248, 88), (8, 136, 248, 211)]),
    'found': (('--scene', '33', '--talk', '12'), 'n:140', 140, 2, [(8, 0, 248, 88), (8, 136, 248, 211)], {'TB_AUTOADV': '1'}),
    'fight': (ARENA, 'a:8,n:1300,d:2,n:12,d:2,n:12,u:2,n:12,u:2,n:30,a:2,n:60,r:2,n:60,a:2,n:60', 1700, 250, [MESSAGE, ENEMIES] + COMMANDS,
              {'scene': '6', 'memory': lambda: staged(THREE)}),
    'lists': (ARENA, 'a:8,n:912,d:2,n:12,a:2,n:20' + ',d:2,n:12' * 13 + ',b:2,n:30,d:2,n:12,a:2,n:40,d:2,n:20,a:2,n:60,b:2,n:60', 1420, 920,
              [MESSAGE, ENEMIES, (23, 168, 168, 206), (175, 168, 232, 206)] + COMMANDS, {'scene': '6', 'memory': lambda: staged(THREE)}),
    'won': (ARENA, 'a:8,n:632,a:2,n:12,a:2,n:12,a:2,n:300' + ',a:2,n:38' * 40, 2000, 640, [MESSAGE, ENEMIES] + COMMANDS,
            {'scene': '6', 'memory': lambda: staged([(0x15, 5, 8, 7)], **NOVICE), 'CT_POKEWRAM': '60B0=01,60B1=00', 'CT_POKEWRAM_AT': '600'}),
    'fled': (ARENA, 'a:8,n:640,HC00:900', 1500, 250, [MESSAGE, ENEMIES] + COMMANDS,
             {'scene': '6', 'memory': lambda: staged([(0x1E, 3, 8, 7)]), 'CT_POKEWRAM': '2989=02', 'CT_POKEWRAM_AT': '900'}),   # (refused, then not)
    'place': (WORLD, 'n:43,l:72,d:8,l:8,n:60,r:30,n:30,l:30,n:60', 340, 100, [NAME],
              {'scene': '1', 'CT_POKEWRAM_LIST': '310:1B58=00;311:1B58=0C'}),   # to the town, off it, and back; and at once to another name
    'worldmap': (WORLD, 'n:43,l:72,d:8,l:8,n:800', 860, 180, [NAME, (78, 184, 176, 200)], {'scene': '1', 'CT_HOLDBTN': '02@180:2,08@520:2'}),   # its map, from the town
}


def game(args, **env):
    e = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', CT_NOAUDIO='1')
    e.pop('CT_ART_PACK', None)
    e.update(env)
    return subprocess.run([EXE, '--assets', 'ct_assets.dat'] + args, cwd=ROOT, env=e, capture_output=True, text=True,
                          encoding='utf-8', errors='replace', timeout=300).stdout


def battery(save, to, finished):
    """The battery with the members named after labels, which a pack changes: theirs must stay. `finished`: New Game + is there."""
    with open(os.path.join(ROOT, save), 'rb') as f:
        d = bytearray(f.read())
    for slot in range(3):
        for i, name in enumerate(NAMES):
            at = slot * 0x0A00 + 0x05B0 + i * 6
            d[at:at + 6] = text(name).ljust(6, b'\0')
        d[0x1FF0 + 2 * slot:0x1FF2 + 2 * slot] = vwf_cost_proto.slot_sum(bytes(d), slot).to_bytes(2, 'little')
    if finished:
        d[0x1FE2] = 0xFF
    with open(to, 'wb') as f:
        f.write(d)


def play(tmp, scene, pack):
    """The scene's pictures by frame, and the game's memory on some of them."""
    save, script, frames, first = SCENES[scene][:4]
    more = dict(SCENES[scene][5]) if len(SCENES[scene]) > 5 else {}
    pre, sram, ram = os.path.join(tmp, 'shot'), os.path.join(tmp, 'cart.srm'), os.path.join(tmp, 'ram')
    if isinstance(save, str) and save.endswith('.srm'):
        battery(save, sram, more.pop('finished', 0))
    pokes = more.pop('memory', dict)()                     # (a memory changed before the game reads it: a fight staged, battle_sim.py)
    if pokes:
        with open(os.path.join(ROOT, save), 'rb') as f:
            d = bytearray(f.read())
        for at, v in pokes.items():
            d[len(d) - 0x20000 + at] = v
        save = os.path.join(tmp, 'staged.lakewram')
        with open(save, 'wb') as f:
            f.write(d)
    start = list(save) if isinstance(save, tuple) else ['--boot'] if save.endswith('.srm') else ['--scene', more.pop('scene', '5'), '--loadwram', save]
    env = {'CT_ART_PACK': pack} if pack else {}
    end = ['--selftest', os.path.join(tmp, 'last.raw'), '--frames', str(frames)]
    if pokes:                                              # (a self-test fights in one step: the run ends at a last shot)
        end = []
        env.update(CT_SHOTS=os.path.join(tmp, 'last'), CT_SHOTS_AT=str(frames), CT_SHOTS_EXIT='1')
    game(start + end + ['--walkscript', script], CT_SRAM=sram,
         CT_SETTINGS=os.path.join(tmp, 'none.ini'), CT_WIDESHOTS=pre, CT_WIDESHOTS_EVERY='1', CT_WIDESHOTS_FROM=str(first),
         CT_DUMPLIST=ram, CT_DUMPLIST_AT=','.join(str(n) for n in range(first, frames, 20)), **env, **more)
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


def points(a, b):
    """Every point that differs."""
    w, h = struct.unpack_from('<II', a)
    at = [y for y in range(h) if a[8 + y * w * 3:8 + (y + 1) * w * 3] != b[8 + y * w * 3:8 + (y + 1) * w * 3]]
    return [(x, y) for y in at for x in range(w) if a[8 + (y * w + x) * 3:11 + (y * w + x) * 3] != b[8 + (y * w + x) * 3:11 + (y * w + x) * 3]]


def reworded(source, to, longer):
    """The exported files with other words in every entry: as many letters as its place holds, or more. Of the items and the techs the
    game spells alike the first stays the game's: the next one's words must stand for it wherever it is named."""
    os.makedirs(os.path.join(to, 'texts'))
    for p in glob.glob(os.path.join(source, 'texts', '*.txt')):
        name, out, room = os.path.basename(p), [], ''
        if re.match(r'[0-9A-F]{6}\.txt', name):                # (the dialogue stays the game's: an item's new name stands in it)
            if name == '1EFF00.txt' and longer:
                with open(os.path.join(to, 'texts', name), 'w', encoding='utf-8') as f:
                    f.write('[000]\nVocê ganhou\num {item}, só!\n[001]\n\n{number2} moedas já!\n[002]\nNão há nada.\n')
            continue
        with open(p, encoding='utf-8') as f:
            own = f.read()
        tags = {int(k): re.findall(r'{\w+}', words) for k, words in re.findall(r'\[(\d+)\]\n(.*)', own)}
        words = dict(re.findall(r'\[(\d+)\]\n(.*)', own)) if name in ('items.txt', 'techs.txt') else {}
        alike = {k for k in words if list(words.values()).count(words[k]) > 1 and k == next(n for n in words if words[n] == words[k])}
        for ln in own.split('\n'):
            room = ln if re.match(r'# \d+ (letters|points)', ln) else room
            number = re.match(r'\[(\d+)\]', ln)
            out.append(ln)
            if number and number[1] in alike:
                out.append(words[number[1]])
                continue
            if not number:
                if ln[:1] != '#' and ln:
                    out.pop()
                continue
            n, unit = re.match(r'# (\d+) (\w+)', room).groups()
            word = 'Ñú %s çãõéîj' % int(number[1]) if unit == 'letters' else 'Ímpar %s, só: ação à pé!' % int(number[1])
            if name == 'battle_messages.txt':            # (what the game tells of stands in it, the other way round)
                word = 'Só ' + ' é '.join(reversed(tags[int(number[1])]))
            if unit == 'points' and int(n) < 100:
                word = 'Ão %s' % int(number[1])
            out.append((word * 9 if longer else word[:int(n)] if unit == 'letters' else word))
        with open(os.path.join(to, 'texts', name), 'w', encoding='utf-8') as f:
            f.write('\n'.join(out))
    return to


FAULTY = {                                                 # a file of words, and what is wrong with it
    'items.txt': """words
[300]
[245]
Nada
[001]
Ñandú
outra
[001]
Ñandú
[002]
Lâmina do Norte
[003]
{crono} é
[004]
Brasão ♥
[005]
Меч
[061]
Ágil
[066]
Lento
[007] Machado
""",
    'places.txt': '[003]\nA casa de {crono} e de {epoch}, à beira do mar\n[004]\n{first}\n',
    'menus.txt': '[000]\nNv\n[060]\nNada\n[078]\nNada\n',
    '1EFF00.txt': '[000]\nUm {item}!\n[003]\nNada\n',
    'item.txt': 'not a file the game looks for\n',
    'enemies.txt': '[001]\nÇão\n[002]\nÓrfão\n'.encode('cp1252'),
    'techs.txt': '[001]\nÁgua\0\n[002]\nGelo\n'}


def files(tmp):
    """--texts-export with and without a dump, and again over itself; --pack-check on one fault of each kind."""
    def said(out, mark):
        for ln in out.strip().split('\n'):
            print('word-pack: files: %s%s' % (mark, re.sub(r'^text pack: (?:.:)?[^:]*[/\\][^:]*: ', '', ln).replace('text pack: ', '')))
    own, bare, bad = (os.path.join(tmp, n) for n in ('own', 'bare', 'bad'))
    said(game(['--texts-export', own]), '')
    said(game(['--texts-export', own]), 'again: ')
    said(game(['--texts-export', bare], CT_NO_ROM='1'), 'no dump: ')
    made = [{os.path.basename(p): open(p, 'rb').read() for p in glob.glob(os.path.join(d, 'texts', '*'))} for d in (own, bare)]
    print('word-pack: files: %d files, %d of them others with no dump' % (len(made[0]), sum(made[0].get(n) != made[1].get(n) for n in {**made[0], **made[1]})))
    os.makedirs(os.path.join(bad, 'texts'))
    with open(os.path.join(own, 'texts', 'battle_messages.txt'), encoding='utf-8') as f:
        own = f.read()
    named = re.search(r'\[(\d+)\]\n[^\n{]*\{\w+\}', own)[1]   # the first of the game's messages with a word in braces
    twice = re.search(r'\[(\d+)\]\n[^\n]*(\{\w+\})[^\n]*\2', own)         # ...and the first that has one of them twice
    for name, body in dict(FAULTY, **{'battle_messages.txt': '[%s]\nSó {tech}\n[%s]\nSó %s\n' % (named, twice[1], twice[2])}).items():
        with open(os.path.join(bad, 'texts', name), 'wb') as f:
            f.write(body if isinstance(body, bytes) else body.encode('utf-8'))
    out = game(['--pack-check', bad])
    said(out[out.index('text pack: '):], 'check: ')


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
        if names == ['files']:
            return files(tmp)
        own = os.path.join(tmp, 'own')
        print(re.sub(r'pack: .*?: (\d)', r'pack: \1', game(['--texts-export', own]).strip()))
        packs = {'same': own, 'changed': reworded(own, os.path.join(tmp, 'changed'), False), 'long': reworded(own, os.path.join(tmp, 'long'), True)}
        for name, pack in packs.items():
            out = game(['--pack-check', pack]).strip().split('\n')
            print('word-pack: %s: %s' % (name, ' / '.join(re.sub(r'text pack: .*?: (\d)', r'\1', ln) for ln in out[-2:])))
        for scene in names or SCENES:
            plain, memory = play(tmp, scene, None)
            seen = {k.split('.')[0] for k in memory}
            fight = sum(k.endswith('.fight') for k in memory)
            for name, pack in packs.items():
                pics, end = play(tmp, scene, pack)
                hit = [d for d in (points(plain[k], pics[k]) for k in plain if plain[k] != pics.get(k, plain[k])) if d]
                places = SCENES[scene][4]
                out = {(x, y) for d in hit for x, y in d if not any(x0 <= x < x1 and y0 <= y < y1 for x0, y0, x1, y1 in places)}
                used = sum(any(x0 <= x < x1 and y0 <= y < y1 for d in hit for x, y in d) for x0, y0, x1, y1 in places)
                print('word-pack: %s %s: %d pictures, %d differ, by %d points in all, in %d of %d places%s; the memory %s' % (
                    scene, name, len(pics), len(hit), sum(len(d) for d in hit), used, len(places), ', %d points OUTSIDE them, x %d-%d y %d-%d' % (
                        len(out), min(x for x, _ in out), max(x for x, _ in out), min(y for _, y in out), max(y for _, y in out)) if out else '',
                    'was NOT READ' if len(set(memory.values())) < 4 else 'is the same, looked at %d times%s' % (len(seen), ', %d in a fight' % fight if fight else '')
                    if end == memory else 'DIFFERS'))
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


if __name__ == '__main__':
    sys.stdout.reconfigure(encoding='utf-8')
    if sys.argv[1:2] == ['--look']:
        look(sys.argv[2], sys.argv[3], [int(n) for n in sys.argv[4:]])
    else:
        main(sys.argv[1:])
