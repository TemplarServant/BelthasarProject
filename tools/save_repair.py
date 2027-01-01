"""save_repair.py -- a save damaged by a version up to 0.37.0 is put back as it is loaded (src/core/menu/save_repair.c).

The damage is planted here in a sound public save, as the two defects made it, so what the repair must give back is known:
the sound save itself (with the sword in the bag, not in the hand).

  python tools/save_repair.py          the rules over every public save and over each damage (Belthasar --saverepair)
  python tools/save_repair.py play     each damage loaded from the Load screen, saved from the menu and loaded again
  python tools/save_repair.py plus     New Game + from a save with wrong numbers, against the same save with the right ones
  python tools/save_repair.py slots    A with Down onto a slot the list shows empty: only a whole save is repaired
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


def run(srm, walk, repair, **more):
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', CT_NO_ROM='1', CT_SRAM=srm)
    env.pop('CT_SRAM_FRESH', None)
    env.pop('CT_SAVE_REPAIR', None)
    if repair:
        env['CT_SAVE_REPAIR'] = '1'
    frames = sum(int(x.split(':')[1]) for x in walk.split(','))
    env.update(CT_SHOTS=srm + '.shot', CT_SHOTS_AT=str(frames - 1), CT_SHOTS_EXIT='1', **more)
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
    os.makedirs(srm + '.new/kept')                               # and no whole new file either (an empty folder is taken away)
    save('nothing can be written', 'NOT SAVED', lambda: read(srm) == was)
    shutil.rmtree(d)
    return bad


PLUS = 'n:198,s:1,n:136,u:1,n:9,r:1,n:19,a:1,n:19,a:1'                      # "New Game +", with slot 0
OPENING = ',n:209,a:1,n:299,a:1,n:59,s:1,n:59,s:1,n:59' + ',a:1,n:39' * 80    # the battle mode, the name, to loc 002
BACK = 'n:198,s:1,n:136,u:1,n:9,r:1,n:19,a:1,n:19,b:1,n:19,d:1,n:19,a:1,n:420'   # B at the question, then that save loaded
AGAIN = ',HC0C:3,n:260,s:1,n:136'                                            # the console's reset, and the list again


def plus():
    bad = 0
    for name, dmg, good, bits in cases():
        fresh = bytearray(dmg)
        if name not in ('masamune', 'blackbird'):
            continue                                             # (op 66's flags: a new game has none of them)
        sound = bytearray(dmg)
        for p in range(7):
            sound[SHEET + p * 0x50] = p
            if dmg[SHEET + p * 0x50] != p and name == 'blackbird':
                sound[SHEET + p * 0x50 + 0x3D] ^= 0x15           # (cases() spoilt the attack there)
        if name == 'masamune':
            dmg[SHEET + 4 * 0x50 + 0x3D] ^= 0x15                  # his attack, worked out from another number

        def start(tag, slot, repair, walk=PLUS + OPENING, **more):
            srm = os.path.join(OUT, 'n_%s_%s.srm' % (name, tag))
            for f in glob.glob(srm[:-4] + '.*'):
                os.remove(f)
            was = bytearray(cart(slot))
            was[0x1FE2] = 0xFF                                   # the game is finished
            with open(srm, 'wb') as fh:
                fh.write(was)
            at = sum(int(x.split(':')[1]) for x in (PLUS + OPENING).split(',')) - 3
            out = run(srm, walk, repair, CT_DUMPWRAM=srm + '.wram', CT_DUMPWRAM_AT=str(at), **more)
            return out, read(srm + '.wram'), srm, bytes(was)

        _, want, _, _ = start('sound', sound, True)
        told, got, srm, was = start('repaired', dmg, True)
        silent, left, _, _ = start('left', dmg, False)
        faults = []
        if want[0x100] != 0x02 or want[0x101] or want[0x101CF] != 0x10:
            faults.append('no New Game + in loc 002')
        if got != want:
            faults.append('%d bytes of WRAM are not the sound save\'s' % sum(a != b for a, b in zip(got, want)))
        if silent or left == want:
            faults.append('a headless run repairs')
        if len(told) != 1 or not told[0].startswith('save-repair: 02 ') or read(srm) != was:
            faults.append('it is not said, or the file is written')
        walk = PLUS + OPENING + AGAIN
        at = sum(int(x.split(':')[1]) for x in walk.split(','))
        _, _, srm, was = start('kept', dmg, True, walk + ',n:20,a:1,n:20', CT_HOLDBTN2='C@%d:2' % at)      # the save erased
        copy = srm[:-4] + '.before-repair.srm'
        if read(srm) == was or not os.path.exists(copy) or read(copy) != was:
            faults.append('the old file is not kept')
        fresh[0x5F3:0x5F8] = good[0x5F3:0x5F8] = slot_of('fantasyanime/ctsave01-kidnapping.srm', 0)[0x5F3:0x5F8]   # the overworld
        srm = os.path.join(OUT, 'n_%s_back.srm' % name)
        for f in glob.glob(srm[:-4] + '.*'):
            os.remove(f)
        was = bytearray(cart(fresh))
        was[0x1FE2] = 0xFF
        with open(srm, 'wb') as fh:
            fh.write(was)
        told = run(srm, BACK, True)                              # (the load alone: what is said)
        if len(told) != 1 or not told[0].startswith('save-repair: %02X ' % bits) or read(srm) != was:
            faults.append('B and the same save loaded: not one notice of the whole repair: %s' % told)
        run(srm, BACK + SAVE, True)
        now, copy = read(srm), srm[:-4] + '.before-repair.srm'
        if now == was or any(now[i] != good[i] for i in range(0xA00) if fresh[i] != good[i]) or \
                not os.path.exists(copy) or read(copy) != was:
            faults.append('B and the same save loaded, then saved: the repair is not whole')
        bad += bool(faults)
        print('save-repair: %-9s New Game +: %s' % (name, '; '.join(faults) or
              'the same WRAM as from the sound save (%d bytes else), the old file kept; B and a plain load: one notice, all put back' % sum(a != b for a, b in zip(left, want))))
    return bad


def slots():
    """The hand on a sound save, A and Down on one frame: the slot below loads whatever it holds (boot_loader.md sec. 5)."""
    bad = 0
    good = slot_of('fantasyanime/ctsave01-kidnapping.srm', 0)
    dmg = next(c[1] for c in cases() if c[0] == 'blackbird')
    dmg[0x5F3:0x5F8] = good[0x5F3:0x5F8]
    junk = bytes(range(1, 0x81)) * 20                            # (no sheet has its number: the rule would fire)

    def lay(slot, sign, off=0):
        b, one = bytearray(cart(good)), cart(slot)
        b[0xA00:0x1400] = slot
        b[0x1FF2:0x1FF4] = bytes((one[0x1FF0] ^ off, one[0x1FF1]))
        b[0x1FFA:0x1FFC] = bytes(sign)
        b[0x1FE0], b[0x1FE2] = 0, 1                              # (the list opens on the first; New Game + is there)
        return bytes(b)
    for what, was, want in (('a save the list erased', lay(dmg, (0x02, 0xE4)), 1), ('its checksum wrong', lay(dmg, (0x1B, 0xE4), 1), 0),
                            ('its signature another', lay(dmg, (0x60, 0x60)), 0), ('never a save', lay(junk, (0x60, 0x60), 1), 0)):
        got = []
        for tag, walk, at in (('load', 'n:198,s:1,n:196', 335), ('plus', PLUS[:PLUS.rindex(',')] + ',n:60', 385)):
            srm = os.path.join(OUT, 's_%s.srm' % tag)
            with open(srm, 'wb') as fh:
                fh.write(was)
            wram = srm + '.wram'
            if os.path.exists(wram):
                os.remove(wram)
            got.append(sum(x.startswith('save-repair: ') for x in run(srm, walk, True, CT_HOLDBTN='480@%d:1' % at, CT_DUMPWRAM=wram,
                                                                      CT_DUMPWRAM_AT=str(at + 40))))
            took = os.path.exists(wram) and (read(wram)[0x414] == 1 if tag == 'load' else read(wram)[0x101CF] == 0x10)
            if read(srm) != was or not took:                     # (the slot was loaded, and the game still ran 40 frames on)
                got[-1] = -1
        ok = got == [want, want]
        bad += not ok
        print('save-repair: %s: %s' % (what, ('repaired' if want else 'left as it is') + ', from the list and from New Game +' if ok else 'WRONG %s' % got))
    return bad


if __name__ == '__main__':
    os.makedirs(OUT, exist_ok=True)
    sys.exit(1 if {'play': play, 'plus': plus, 'slots': slots}.get(''.join(sys.argv[1:]), rules)() else 0)
