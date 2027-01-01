#!/usr/bin/env python3
"""save_file.py -- the battery's file is never left cut short, and a save that could not be written is said (src/core/menu/save_repair.c).

    python tools/save_file.py

A public save is loaded from the Load screen and saved from the menu, over the same file. The process is ended on the way
(CT_SRAM_FAULT), the disk is full, the file cannot be replaced: what is on the disk after each is the old file whole or the
new one whole, and the next start plays from it. Two cases run at a time, each in a folder of its own.
"""
import os
import shutil
import stat
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import save_repair as sr

OUT = os.path.join(sr.ROOT, 'build', '_save_file')
LOC, SAVED = 0x5F3, sr.LOAD + sr.SAVE


def play(srm, walk, fault=''):
    """The port over `srm`, with no ROM file: what it says of the file."""
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', CT_NO_ROM='1', CT_SRAM=srm, CT_SRAM_FAULT=fault)
    for k in ('CT_SRAM_FRESH', 'CT_SAVE_REPAIR'):
        env.pop(k, None)
    frames = sum(int(x.split(':')[1]) for x in walk.split(','))
    env.update(CT_SHOTS=srm + '.shot', CT_SHOTS_AT=str(frames - 1), CT_SHOTS_EXIT='1')
    r = subprocess.run([sr.EXE, '--assets', 'ct_assets.dat', '--boot', '--walkscript', walk], cwd=sr.ROOT, env=env,
                       capture_output=True, text=True, errors='replace', timeout=170)
    return [x for x in r.stdout.splitlines() if x.startswith('save-file:')]


def battery():
    slot = sr.slot_of('technoplaza/ct-state16.srm', 1)
    slot[LOC:LOC + 5] = sr.slot_of('fantasyanime/ctsave01-kidnapping.srm', 0)[LOC:LOC + 5]        # the overworld: a save anywhere
    return sr.cart(slot)


def saved_over(srm, was):
    b = sr.read(srm)
    return len(b) == 0x2000 and b != was and b[:0xA00] != was[:0xA00] and b[0x1FF0:0x1FF2] == sr.cart(bytearray(b[:0xA00]))[0x1FF0:0x1FF2]


def a_save(srm, was):
    return not play(srm, SAVED) and saved_over(srm, was) and not os.path.exists(srm + '.new')


def ended(fault):
    def case(srm, was):
        play(srm, SAVED, fault)
        return os.path.exists(srm + '.new') and sr.read(srm) == was and a_save(srm, was)           # (.new: it did stop there)
    return case


def not_saved(srm, was, fault=''):
    said = play(srm, SAVED, fault)
    return len(said) == 1 and 'NOT SAVED' in said[0] and sr.read(srm) == was


def full(srm, was):
    return not_saved(srm, was, 'full') and not os.path.exists(srm + '.new')


def locked(srm, was):
    if os.name != 'nt' and os.geteuid() == 0:                    # (root may write a read-only file: a folder in the new one's name)
        os.makedirs(srm + '.new/kept')                           # (an empty one would be taken away as a stale file is)
        return not_saved(srm, was)
    os.chmod(srm, stat.S_IREAD)
    try:
        return not_saved(srm, was) and not os.path.exists(srm + '.new')
    finally:
        os.chmod(srm, stat.S_IREAD | stat.S_IWRITE)


def shut(srm, was):
    """The folder takes no new file, though the one there can be written."""
    d = os.path.dirname(srm)
    if os.name == 'nt':
        icacls = lambda *a: subprocess.run(['icacls', d, *a], check=True, capture_output=True)
        icacls('/deny', '*S-1-1-0:(WD)')                         # (everyone: no new files)
    elif os.geteuid() == 0:                                      # (root may write in any folder: the new one's name is taken)
        os.makedirs(srm + '.new/kept')
    else:
        os.chmod(d, 0o555)
    try:
        said = play(srm, SAVED)
        return len(said) == 1 and 'NOT SAVED' in said[0] and 'its folder' in said[0] and sr.read(srm) == was
    finally:
        if os.name == 'nt':
            icacls('/remove:d', '*S-1-1-0')
        else:
            os.chmod(d, 0o755)


def unread(srm, was):
    said = play(srm, SAVED, 'read')
    return len(said) == 2 and 'could not be read' in said[0] and 'NOT SAVED' in said[1] and sr.read(srm) == was


def stale(srm, was):
    with open(srm + '.new', 'wb') as fh:
        fh.write(bytes(0x2000))
    return not play(srm, 'n:60') and sr.read(srm) == was and not os.path.exists(srm + '.new')


def linked(srm, was):
    far = srm + '.far'
    os.replace(srm, far)
    os.symlink(far, srm)
    return a_save(srm, was) and os.path.islink(srm) and saved_over(far, was)


def alone(srm, was):
    os.replace(srm, srm + '.new')
    said = play(srm, sr.LOAD)
    return len(said) == 1 and 'put in place' in said[0] and sr.read(srm) == was and not os.path.exists(srm + '.new')


def alone_cut(srm, was):
    os.remove(srm)
    with open(srm + '.new', 'wb') as fh:
        fh.write(was[:0x1000])
    return not play(srm, 'n:60') and not os.path.exists(srm)


CASES = [('a save', a_save, 'the new file whole, nothing beside it'),
         ('ended with half the new file written', ended('half'), 'the old file whole; the next start plays from it and saves'),
         ('ended before the new file takes its place', ended('whole'), 'the old file whole; the next start plays from it and saves'),
         ('a full disk', full, 'the old file whole, and it is said'),
         ('a file that cannot be replaced', locked, 'the old file whole, and it is said'),
         ('a folder that takes no new file', shut, 'the old file whole, and it is said, the folder with it'),
         ('a file that cannot be read', unread, 'it is said, and nothing is saved over it'),
         ('a new file alone, whole', alone, 'put in place'),
         ('a new file alone, cut short', alone_cut, 'left'),
         ('a new file left beside a whole one', stale, 'taken away')]
if os.name != 'nt':                                              # (Windows asks for a privilege to make one)
    CASES.append(('a link to the file', linked, 'the file it names is replaced, and the link stays'))


def run(k):
    d = os.path.join(OUT, str(k))
    os.makedirs(d)
    srm, was = os.path.join(d, 'ct_sram.srm'), battery()
    with open(srm, 'wb') as fh:
        fh.write(was)
    try:
        return '' if CASES[k][1](srm, was) else 'WRONG'
    except Exception as e:                                       # (the other cases' lines still come out)
        return 'WRONG: %r' % e


def main():
    for d, _, names in os.walk(OUT):                             # (a run cut short may leave a read-only file)
        for n in names:
            if not os.path.islink(os.path.join(d, n)):
                os.chmod(os.path.join(d, n), stat.S_IREAD | stat.S_IWRITE)
    shutil.rmtree(OUT, ignore_errors=True)
    with ThreadPoolExecutor(2) as ex:
        wrong = list(ex.map(run, range(len(CASES))))
    for (what, _, said), w in zip(CASES, wrong):
        print('save-file: %s: %s' % (what, w or said))
    return 1 if any(wrong) else 0


if __name__ == '__main__':
    sys.exit(main())
