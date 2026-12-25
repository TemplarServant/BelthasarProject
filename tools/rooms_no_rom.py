"""rooms_no_rom.py -- every room and every overworld map opens on a port with no ROM file.

The ops that change the room (DC, DF, E1) only write the destination; what a player with no ROM can miss is the load that
follows: the room's tiles, palettes, figures, map events. This opens each of the 512 locations as a player's game does
(CT_NO_ROM=1: ct_assets.dat alone), runs it for some frames and lists every read no table and no packed stream covers
(CT_ROMVIEW_MISSLOG, CT_LZ_MISSLOG). A room opens by --scene; an overworld map (1F0-1F7) only by the game's own way in, so
those load from the Load screen, a public save standing on that map. The port must say it is there, and as what: a map on
the last frame; a room on its first, and on the last too or in a room its own script names (the ROM's ops DC-E1), since some
scripts go straight on to another. One line a location that fails, then the count.

  python tools/rooms_no_rom.py [first last] [--frames N] [-jN]
"""
import os
import re
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

import sweep_scripts

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXE = os.path.join(ROOT, 'build', 'Belthasar.exe' if os.name == 'nt' else 'Belthasar')
OUT = os.path.join(ROOT, 'build', '_rooms_no_rom')
WORLDS = range(0x1F0, 0x1F8)
SAVE = 'saves/public/fantasyanime/ctsave13-side_quests2.srm'
LOADED = 690                # the title, Continue, the slot, and the map lit


def play(tag, args, frames, env=None, timeout=120):
    """(what went wrong or None, the port's output): `frames` frames played with no ROM file and no uncovered read."""
    os.makedirs(OUT, exist_ok=True)
    shot = os.path.join(OUT, tag)
    logs, first, pic = [shot + '.view', shot + '.lz'], shot + '_f1.raw', '%s_f%d.raw' % (shot, frames)
    for p in logs + [first, pic]:
        if os.path.exists(p):
            os.remove(p)
    env = {**os.environ, 'CT_SRAM_FRESH': '1', 'CT_SRAM': shot + '.srm', **(env or {})}
    env.update(SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', CT_NO_ROM='1', CT_ROMVIEW_MISSLOG=logs[0],
               CT_LZ_MISSLOG=logs[1], CT_SHOTS=shot, CT_SHOTS_AT='1,%d' % frames, CT_SHOTS_EXIT='1')
    env = {k: v for k, v in env.items() if v is not None}
    try:
        r = subprocess.run([EXE, '--assets', 'ct_assets.dat'] + args, cwd=ROOT, env=env, capture_output=True, text=True,
                           errors='replace', timeout=timeout)
    except subprocess.TimeoutExpired:
        return 'does not end', ''
    miss = set()
    for p in logs:
        if os.path.exists(p):
            with open(p) as fh:
                miss |= {int(line.split()[0], 16) for line in fh if line.strip()}
    drawn = os.path.exists(pic)
    for p in (first, pic):
        if os.path.exists(p):
            os.remove(p)
    if miss:
        return 'reads the ROM at ' + ' '.join('%02X:%04X' % (0xC0 + (o >> 16), o & 0xFFFF) for o in sorted(miss)), r.stdout
    return (None if drawn else 'no picture at frame %d (exit %d)' % (frames, r.returncode)), r.stdout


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


def leads_to(rom, loc):
    """The rooms the script of `loc` can change to: the destination word of its ops DC-E1, nine bits (C0/3AC5, C0/3B25)."""
    return {(b[1] | b[2] << 8) & 0x1FF for b in sweep_scripts.script_ops(rom, loc) if 0xDC <= b[0] <= 0xE1}


def opens(loc, frames, rom):
    tag, env = '%03X' % loc, {}
    if loc in WORLDS:
        with open(os.path.join(ROOT, SAVE), 'rb') as fh:
            slot = bytearray(fh.read()[:0xA00])
        slot[0x5F3], slot[0x5F4] = loc & 0xFF, slot[0x5F4] & 0xFE | loc >> 8        # $0100, record 3 of FF/FA7B
        os.makedirs(OUT, exist_ok=True)
        env = {'CT_SRAM': os.path.join(OUT, tag + '.cart.srm'), 'CT_SRAM_FRESH': None}
        with open(env['CT_SRAM'], 'wb') as fh:
            fh.write(cart(slot))
        frames += LOADED
        args = ['--boot', '--walkscript', 'n:198,s:1,n:130,a:1,n:%d' % (frames - 320)]
    else:
        args = ['--scene', str(loc), '--walkscript', 'n:%d' % (frames + 10)]
    bad, out = play(tag, args, frames, env)
    at = {int(f): (int(n, 16), kind) for f, n, kind in re.findall(r'^shots: f(\d+) loc=(\w+) (\w+)', out, re.M)}
    first, last = at.get(1, (None, None)), at.get(frames, (None, None))
    if bad:
        return bad
    if loc in WORLDS:
        return None if last == (loc, 'ow') else 'opens as something else: %s %s' % last
    if first != (loc, 'field'):
        return 'opens as something else: %s %s' % first
    return None if last[0] == loc or last[0] in leads_to(rom, loc) else 'goes on to %03X, which its script does not name' % last[0]


def main():
    a = [x for x in sys.argv[1:] if not x.startswith('-j')]
    jobs = next((int(x[2:]) for x in sys.argv[1:] if x.startswith('-j')), 1)
    frames = 60
    if '--frames' in a:
        k = a.index('--frames')
        frames = int(a[k + 1])
        del a[k:k + 2]
    locs = range(int(a[0], 16), int(a[1], 16) + 1) if len(a) == 2 else range(0x200)
    with open(sweep_scripts.ROM, 'rb') as fh:
        rom = fh.read()
    with ThreadPoolExecutor(jobs) as ex:
        res = list(ex.map(lambda n: opens(n, frames, rom), locs))
    bad = [(n, w) for n, w in zip(locs, res) if w]
    for n, w in bad:
        print('rooms-no-rom: %03X %s' % (n, w))
    print('rooms-no-rom: %d of %d locations open and play %d frames from ct_assets.dat alone' %
          (len(res) - len(bad), len(res), frames))
    sys.exit(1 if bad else 0)


if __name__ == '__main__':
    main()
