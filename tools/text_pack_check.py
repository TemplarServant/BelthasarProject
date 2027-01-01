#!/usr/bin/env python3
"""A pack's dialogue (src/mods/textpack.c, a mod), on four boxes: one page, a decision of two pages, an item found (its first
line is empty) and a line that begins with spaces the game types.

  same     the game's own dialogue exported and put on as a pack: every picture is the one of the game without it
  accents  the same words with an accent on every vowel, c and n: the pictures differ inside the box alone, and by accents:
           few points a letter, never a letter moved
  short    every page is one word: the box opens, types, turns and closes in the same frames, and shows that word
  first    the item's words written on the empty line: they are shown there
  none     the files the check refuses, each for its own reason

    python tools/text_pack_check.py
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
CASES = {'box': (['--scene', '2', '--talk', '9'], 200), 'decision': (['--scene', '434', '--talk', '11'], 544),
         'item': (['--scene', '33', '--talk', '12'], 140), 'typed spaces': (['--scene', '4', '--talk', '8'], 160)}
ACCENT = str.maketrans('aeioucnAEIOUCN', 'ãéíôüçñÃÉÍÔÜÇÑ')


def game(args, **env):
    e = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', CT_NOAUDIO='1', TB_AUTOADV='1')
    e.pop('CT_ART_PACK', None)
    e.update(env)
    return subprocess.run([EXE, '--assets', 'ct_assets.dat'] + args, cwd=ROOT, env=e, capture_output=True, text=True,
                          encoding='utf-8', errors='replace', timeout=300).stdout


def play(tmp, case, pack):
    """The case's pictures, and what the machine of the box ended on."""
    args, frames = CASES[case]
    pre = os.path.join(tmp, 'shot')
    env = {'CT_ART_PACK': pack} if pack else {}
    out = game(args + ['--selftest', os.path.join(tmp, 'last.raw'), '--frames', str(frames)],
               CT_WIDESHOTS=pre, CT_WIDESHOTS_EVERY='1', CT_WIDESHOTS_FROM='1', **env)
    pics = []
    for p in sorted(glob.glob(pre + '_f*.raw'), key=lambda p: int(re.search(r'_f(\d+)', p).group(1))):
        with open(p, 'rb') as f:
            pics.append(f.read())
        os.remove(p)
    end = re.search(r'textbox=.*? reveal=\d+', out)
    return pics, end.group(0) if end else '?'


def diff(a, b):
    """The points that differ: how many, and their first and last row."""
    w = struct.unpack_from('<I', a)[0]
    at = [i // 3 // w for i in range(0, len(a) - 8, 3) if a[8 + i:11 + i] != b[8 + i:11 + i]]
    return (len(at), at[0], at[-1]) if at else (0, 999, -1)


def rewritten(tmp, own, name, word):
    """The exported files with each line of a box changed by `word`."""
    to = os.path.join(tmp, name)
    os.makedirs(os.path.join(to, 'texts'))
    for p in glob.glob(os.path.join(own, 'texts', '*.txt')):
        with open(p, encoding='utf-8') as f, open(os.path.join(to, 'texts', os.path.basename(p)), 'w', encoding='utf-8') as o:
            o.write(word(f.read()))
    return to


def accented(text):
    return '\n'.join(ln if ln[:1] in '#[-' else re.sub(r'(\{\w+\})|([^{]+)', lambda m: m[1] or m[2].translate(ACCENT), ln)
                     for ln in text.split('\n'))


def one_word(text):
    out, fresh = [], False
    for ln in text.split('\n'):
        if ln[:1] in '#[' or ln == '---':
            out.append(ln)
            fresh = ln[:1] != '#'
        elif fresh:
            out.append('Olá!')
            fresh = False
    return '\n'.join(out) + '\n'


def first_line(text):
    return re.sub(r'(\[\d+\]\n)\n +', r'\1', text)


def main():
    tmp = tempfile.mkdtemp(prefix='text_pack_')
    try:
        own = os.path.join(tmp, 'own')
        print(re.sub(r'pack: .*?: (\d)', r'pack: \1', game(['--texts-export', own]).strip()))
        print(re.sub(r'pack: .*?: (\d)', r'pack: \1', game(['--pack-check', own]).strip().split('\n')[-1]))
        accents, short = rewritten(tmp, own, 'accents', accented), rewritten(tmp, own, 'short', one_word)
        print(re.sub(r'pack: .*?: (\d)', r'pack: \1', game(['--pack-check', accents]).strip().split('\n')[-1]))
        for case in CASES:
            plain, end = play(tmp, case, None)
            pics, e = play(tmp, case, own)
            print('text-pack: %s same: %d pictures, %d differ; the box %s' % (
                case, len(pics), sum(a != b for a, b in zip(plain, pics)), 'ends the same' if e == end else 'ENDS ' + e))
            for name, pack in (('accents', accents), ('short', short)):
                pics, e = play(tmp, case, pack)
                d = [diff(a, b) for a, b in zip(plain, pics)]
                hit = [k for k in d if k[0]]
                print('text-pack: %s %s: %d pictures, %d differ, by %d points at most, rows %d-%d; the box %s' % (
                    case, name, len(pics), len(hit), max(k[0] for k in d), min(k[1] for k in d), max(k[2] for k in d),
                    'ends the same' if e == end else 'ENDS ' + e))
        plain, end = play(tmp, 'item', None)
        pics, e = play(tmp, 'item', rewritten(tmp, own, 'first', first_line))
        rows = [diff(a, b) for a, b in zip(plain, pics)][69]
        print('text-pack: item first: %d points differ with the box full, rows %d-%d; the box %s' % (
            rows + ('ends the same' if e == end else 'ENDS ' + e,)))
        bad = os.path.join(tmp, 'bad')
        os.makedirs(os.path.join(bad, 'texts'))
        with open(os.path.join(bad, 'texts', '18D000.txt'), 'w', encoding='utf-8') as f:
            f.write('words\n[300]\n[001]\n%s\n[001]\nagain\n[002]\n1\n2\n3\n4\n5\n[003]\n{nobody} Привет\n{first}{second}{third}{item} here\n--- \n2\n---\n3\n---\n4\n---\n5\n---\n6\n' % ('W' * 40))
        for name, body in (('18DD80.txt', b'[001]\nHello\0\n[002]\nmore\n'), ('1EC000.TXT', b'[001]\nread\n'), ('1EE300.txt.txt', b'[001]\nnot\n'),
                           ('notes.txt', b'mine\n')):
            with open(os.path.join(bad, 'texts', name), 'wb') as f:
                f.write(body)
        for ln in game(['--pack-check', bad]).strip().split('\n')[1:] or ['?']:
            print(re.sub(r'pack: .*?: (\d+ boxes)', r'pack: \1', ln))
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


if __name__ == '__main__':
    sys.stdout.reconfigure(encoding='utf-8')
    main()
