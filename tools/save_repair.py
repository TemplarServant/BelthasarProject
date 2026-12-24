"""save_repair.py -- a save damaged by a version up to 0.37.0 is put back as it is loaded (src/save_repair.c).

The damage is planted here in a sound public save, as the two defects made it, so what the repair must give back is known:
the sound save itself (with the sword in the bag, not in the hand).

  python tools/save_repair.py          the rules over every public save and over each damage (Belthasar --saverepair)
  python tools/save_repair.py play     each damage loaded from the Load screen, saved from the menu and loaded again
"""
import glob
import os
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXE = os.path.join(ROOT, 'build', 'Belthasar.exe' if os.name == 'nt' else 'Belthasar')
OUT = os.path.join(ROOT, 'build', '_save_repair')
PUBLIC = os.path.join('saves', 'public')
SHEET, STORY, COUNT, HAND = 0x200, 0x603, 0x100, 0x29
LOAD = 'n:198,s:1,n:130,a:1,n:420'
SAVE = ',.:60,m:1,n:60,l:1,n:12,a:1,n:30,a:1,n:40,a:1,n:120'   # the last A: "Erase old save?" Yes


def slot_of(name, k):
    with open(os.path.join(ROOT, PUBLIC, name), 'rb') as fh:
        return bytearray(fh.read()[k * 0xA00:(k + 1) * 0xA00])


def cart(slot):
    """A battery image with `slot` in its first place, signed as FF/F9FB signs it."""
    a = c = 0
    for y in range(0x9FE, -2, -2):
        v = a + (slot[y] | slot[y + 1] << 8) + c
        a, c = v & 0xFFFF, v >> 16
    b = bytearray(b'\xff' * 0x2000)
    b[:0xA00] = slot
    b[0x1FF0:0x1FF2] = bytes((a & 0xFF, a >> 8))
    b[0x1FF8:0x1FFA] = b'\x1b\xe4'
    return bytes(b)


def cases():
    """(name, the damaged slot, the slot the repair must give, the bits it reports)"""
    # The Masamune: op D5 wrote 3D over Frog's number, which went to the bag as an item (04, and there it stays); his old
    # sword (3B) stayed in his hand
    good = slot_of('technoplaza/ct-state16.srm', 1)
    good[STORY] = 0x87
    free = good.index(0, 0, 0xF2)
    good[free], good[COUNT + free] = 0x04, 1
    bad = bytearray(good)
    bad[SHEET + 4 * 0x50] = 0x3D
    free = good.index(0, 0, 0xF2)
    good[free], good[COUNT + free] = 0x3D, 1
    yield 'masamune', bad, good, 0x03
    # The Blackbird: op D5 took each weapon with item 00, so the numbers went to 0 and the attack was Crono's
    good = slot_of('fantasyanime/ctsave09-epoch.srm', 0)
    bad = bytearray(good)
    for p in range(1, 7):
        bad[SHEET + p * 0x50] = 0
        bad[SHEET + p * 0x50 + 0x3D] ^= 0x15
    yield 'blackbird', bad, good, 0x02
    # Op 66's flags: the whole byte cleared
    def story(name, k, value, off, sound, left):
        g = slot_of(name, k)
        g[STORY] = value
        g[STORY + off] = sound
        b = bytearray(g)
        b[STORY + off] = left
        return b, g
    yield ('fair',) + story('zophar/chrono-6.srm', 0, 0x06, 0x54, 0x60, 0x00) + (0x04,)
    q = story('fantasyanime/ctsave01-kidnapping.srm', 1, 0x1C, 0xA0, 0x20, 0x00)
    yield ('queen',) + q + (0x08,)
    yield ('return',) + story('fantasyanime/ctsave01-kidnapping.srm', 0, 0x0C, 0x55, 0x80, 0x00) + (0x10,)


def wram(off):
    """The $7E/$7F image offset of a slot offset, for the records the repair writes."""
    return 0x10000 + off - STORY if off >= STORY else 0x2400 + off


def rules():
    bad = 0
    saves = sorted(glob.glob(os.path.join(ROOT, PUBLIC, '*', '*.srm')))
    r = subprocess.run([EXE, '--saverepair'] + saves, cwd=ROOT, capture_output=True, text=True)
    lines = [x for x in r.stdout.splitlines() if x.startswith('saverepair:')]
    touched = [x for x in lines if ' did 00 (0 bytes); again 00 same' not in x]
    bad += bool(touched)
    for x in touched[:5]:
        print(x)
    print('save-repair: %d of %d slots of %d public saves are left as they are' %
          (len(lines) - len(touched), len(lines), len(saves)))
    for name, dmg, good, bits in cases():
        p = os.path.join(OUT, name + '.srm')
        with open(p, 'wb') as fh:
            fh.write(cart(dmg))
        r = subprocess.run([EXE, '--saverepair', p], cwd=ROOT, capture_output=True, text=True).stdout
        want = {'%05X:%02X>%02X' % (wram(i), dmg[i], good[i]) for i in range(0xA00) if dmg[i] != good[i]}
        got = {w for w in r.split() if '>' in w and ':' in w}
        ok = got == want and ' did %02X ' % bits in r and r.rstrip().endswith('again 00 same')
        bad += not ok
        print('save-repair: %-9s %s' % (name, 'put back, %d bytes; a second pass changes nothing' % len(want) if ok else
                                        'NOT put back: missing %s, beyond %s' % (sorted(want - got), sorted(got - want))))
    return bad


def run(srm, walk, repair):
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', CT_NO_ROM='1', CT_SRAM=srm)
    env.pop('CT_SRAM_FRESH', None)
    env.pop('CT_SAVE_REPAIR', None)
    if repair:
        env['CT_SAVE_REPAIR'] = '1'
    frames = sum(int(x.split(':')[1]) for x in walk.split(','))
    env.update(CT_SHOTS=srm + '.shot', CT_SHOTS_AT=str(frames - 1), CT_SHOTS_EXIT='1')
    r = subprocess.run([EXE, '--assets', 'ct_assets.dat', '--boot', '--walkscript', walk], cwd=ROOT, env=env,
                       capture_output=True, text=True, errors='replace', timeout=170)
    return [x for x in r.stdout.splitlines() if x.startswith('save-repair:')]


def read(p):
    with open(p, 'rb') as fh:
        return fh.read()


def play():
    bad = 0
    for name, dmg, good, bits in cases():
        dmg[0x5F3:0x5F8] = good[0x5F3:0x5F8] = slot_of('fantasyanime/ctsave01-kidnapping.srm', 0)[0x5F3:0x5F8]   # the overworld
        srm, was = os.path.join(OUT, 'p_%s.srm' % name), cart(dmg)
        for p in glob.glob(srm[:-4] + '.*'):
            os.remove(p)
        with open(srm, 'wb') as fh:
            fh.write(was)
        earlier = srm[:-4] + '.before-repair.srm'
        with open(earlier, 'wb') as fh:
            fh.write(b'an earlier copy')
        faults = []
        if run(srm, LOAD, False) or read(srm) != was:
            faults.append('a headless run repairs')
        if not any(x.startswith('save-repair: %02X ' % bits) for x in run(srm, LOAD, True)) or read(srm) != was:
            faults.append('the load does not repair, or it writes the file')
        run(srm, LOAD + SAVE, True)
        now, copy = read(srm), srm[:-4] + '.before-repair-2.srm'
        marks = [i for i in range(0xA00) if dmg[i] != good[i]]
        if now == was or any(now[i] != good[i] for i in marks):
            faults.append('the save written lacks the repair')
        if not os.path.exists(copy) or read(copy) != was or read(earlier) != b'an earlier copy':
            faults.append('the old file is not kept')
        if run(srm, LOAD, True):
            faults.append('the repaired save is repaired again')
        bad += bool(faults)
        print('save-repair: %-9s %s' % (name, '; '.join(faults) or
              'loaded, saved and loaded again: repaired once, the old file kept beside an earlier copy'))
    return bad + copies()


def copies():
    """The three ways a repaired save is written when the first name for the copy cannot be used."""
    _, dmg, _, _ = next(c for c in cases() if c[0] == 'return')
    dmg[0x5F3:0x5F8] = slot_of('fantasyanime/ctsave01-kidnapping.srm', 0)[0x5F3:0x5F8]
    was, bad = cart(dmg), 0
    d = os.path.join(OUT, 'copy.d')                              # (a dot in the folder's name, and none of the port's own files)
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(d)
    srm = os.path.join(d, 'ct_sram.srm')
    names = [os.path.join(d, 'ct_sram.before-repair%s.srm' % ('' if k == 1 else '-%d' % k)) for k in range(1, 1000)]

    def save(what, said, ok):
        nonlocal bad
        with open(srm, 'wb') as fh:
            fh.write(was)
        out = run(srm, LOAD + SAVE, True)
        good = any(said in x for x in out) and ok() and not os.path.isfile(srm + '.new')
        bad += not good
        print('save-repair: %s: %s' % (what, said if good else 'WRONG: %s' % out[1:]))

    os.mkdir(names[0])                                           # a folder: a name that cannot be written
    save('one name for the copy fails', 'the file as it was is kept beside it',
         lambda: read(names[1]) == was and read(srm) != was)
    for p in names[1:]:
        open(p, 'ab').close()                                    # every name is taken
    save('no copy can be made', 'saved, with no copy of the file as it was',
         lambda: read(srm) != was and len(read(srm)) == 0x2000 and read(srm)[STORY + 0x55] & 0x80)
    os.mkdir(srm + '.new')                                       # and no whole new file either
    save('nothing can be written', 'NOT SAVED', lambda: read(srm) == was)
    shutil.rmtree(d)
    return bad


if __name__ == '__main__':
    os.makedirs(OUT, exist_ok=True)
    sys.exit(1 if (play() if sys.argv[1:] == ['play'] else rules()) else 0)
