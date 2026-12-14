#!/usr/bin/env python3
"""The pose engine's tile gather against the cartridge's VRAM: GATO's two idle poses, Crono's strike and the stances.

    python tools/animeng_pose_cmp.py

The cartridge: the recipe battle_gato_press_action (build/recipes/), run two ways from its state (the drivers of the
retired generator of src/data/battle_anim.h):
  - hold (A held 8 frames, then nothing): Crono sits in the command menu and GATO idles. Frame 395 is inside his arms'
    rest (the ROM's assembly 0x00), frame 460 inside the swap (0x05). His OBJ tiles 0x68-0x9F.
  - mash (A 16 frames on, 16 off): Crono attacks GATO. Frame 485 is inside the strike pose (Crono's E3 0x51). His OBJ
    tiles 0x08-0x0F and 0x18-0x1F.
  - hold, frame 460: Crono's and Marle's stances (E3 0xC6 / 0xDA; the frame the retired generator of
    src/data/battle_stance.h took): his tiles 0x08-0x0F / 0x18-0x1F, hers 0x20-0x27 / 0x30-0x37, and the OAM
    entries that name each stance cell (0x08, 0x0A, 0x0C, 0x0E; 0x20, 0x22, 0x24, 0x26) for their x and y.
  - hold, frame 460: GATO's sheet as the battle's boot decompressed it to $7F:8000 (the .wram dump at 0x18000).
Tile t is read from the VRAM dump at byte t * 32; OAM from the peek's .oam sidecar (tools/ctlib/oam.py).

The port: `Belthasar` with CT_ANIMENG_SELFCHECK and CT_ANIMENG_POSEDUMP writes ctAnimengGather(0x00)'s and (0x05)'s 56
tiles, then the PC gather of Crono's 0x51 over his 16, of his stance over his 16 and of Marle's over hers, then the
stances' 8 cells as (name, x, y) int16 triples, then GATO's sheet as the port decompresses it from $DF:0000 (a
uint32 byte count, the bytes). GATO's poses are gathered the ROM's way (C1/1C4A for combatant 3, CtBattleEnemyGatherTiles).

Prints one line a pose: `animeng-pose: <pose> vs the cartridge's VRAM at <frame> = N/M (...) -> BYTE-EXACT | MISMATCH`.
`animeng-pose: <who> stance cells vs the cartridge's OAM at hold f460 = N/4 -> BYTE-EXACT | MISMATCH` for each stance.
`animeng-pose: gato sheet vs the cartridge's $7F:8000 at hold f460 = N/M bytes -> BYTE-EXACT | MISMATCH`.
(These replaced the comparisons the build made against the captured src/data/battle_anim.h, battle_stance.h and
animeng_{e3,e4,sheet}_gato.h: ROADMAP D7.)
"""
import os
import struct
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ctlib import oam  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXE = os.path.join(ROOT, 'build', 'ct.exe')
PORT = os.path.join(ROOT, 'build', 'Belthasar.exe')
STATE = os.path.join(ROOT, 'build', 'recipes', 'battle_gato_press_action.state')
TMP = os.path.join(ROOT, 'build', '_animeng_pose')

GATO = list(range(0x68, 0xA0))
CRONO = list(range(0x08, 0x10)) + list(range(0x18, 0x20))
MARLE = list(range(0x20, 0x28)) + list(range(0x30, 0x38))


def hold(frames):
    return '100:8,0:%d' % (frames - 8)


def mash(frames):
    seq, n = [], 0
    while n < frames:
        on = min(16, frames - n)
        seq.append('100:%d' % on); n += on
        if n >= frames:
            break
        off = min(16, frames - n)
        seq.append('0:%d' % off); n += off
    return ','.join(seq)


def peek(tag, script):
    raw = os.path.join(TMP, tag + '.raw')
    if not os.path.exists(raw + '.vram'):
        subprocess.run([EXE, '--peek', STATE, raw, '--btnscript', script], check=True,
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, cwd=ROOT)
    return raw


def cart_tiles(tag, script, tiles):
    vram = open(peek(tag, script) + '.vram', 'rb').read()
    return [vram[t * 32:t * 32 + 32] for t in tiles]


def main():
    os.makedirs(TMP, exist_ok=True)
    for f in os.listdir(TMP):
        os.remove(os.path.join(TMP, f))
    poses = [  # name, where, cartridge tiles
        ('idx00', 'the idle rest (hold f395)', cart_tiles('rest', hold(395), GATO)),
        ('idx05', 'the idle swap (hold f460)', cart_tiles('swap', hold(460), GATO)),
        ('crono 0x51', 'the strike (mash f485)', cart_tiles('strike', mash(485), CRONO)),
        ('crono stance 0xC6', 'the stance (hold f460)', cart_tiles('swap', hold(460), CRONO)),
        ('marle stance 0xDA', 'the stance (hold f460)', cart_tiles('swap', hold(460), MARLE)),
    ]
    dump = os.path.join(TMP, 'poses.bin')
    if os.path.exists(dump):
        os.remove(dump)
    subprocess.run([PORT], env=dict(os.environ, CT_ANIMENG_SELFCHECK='1', CT_ANIMENG_POSEDUMP=dump, CT_NOPACE='1',
                                    SDL_AUDIODRIVER='dummy', SDL_VIDEODRIVER='dummy'),
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, cwd=ROOT)
    if not os.path.exists(dump):
        sys.exit('animeng-pose: the port wrote no dump')
    port = open(dump, 'rb').read()
    fixed = 32 * sum(len(c) for _, _, c in poses) + 8 * 6
    nsheet = struct.unpack_from('<I', port, fixed)[0] if fixed + 4 <= len(port) else -1
    whole = nsheet > 0 and len(port) == fixed + 4 + nsheet
    at = 0
    for name, where, cart in poses:
        n = sum(1 for k, c in enumerate(cart) if port[at + k * 32:at + k * 32 + 32] == c)
        blank = sum(1 for c in cart if not any(c))
        at += 32 * len(cart)
        print("animeng-pose: %s vs the cartridge's VRAM at %s = %d/%d (%d of the cartridge's blank) -> %s"
              % (name, where, n, len(cart), blank, 'BYTE-EXACT' if n == len(cart) and whole else 'MISMATCH'))
    sprites = oam.decode(oam.load(peek('swap', hold(460)) + '.oam'))
    for who, pal in (('crono', 5), ('marle', 6)):
        n = 0
        for j in range(4):
            name, x, y = struct.unpack_from('<hhh', port, at) if at + 6 <= len(port) else (-1, -999, -999)
            at += 6
            hit = [s for s in sprites if s['tile'] == name and s['pal'] == pal and s['y'] < 224]   # (on screen)
            if len(hit) == 1 and hit[0]['x'] == x and hit[0]['y'] == y:
                n += 1
        print("animeng-pose: %s stance cells vs the cartridge's OAM at hold f460 = %d/4 -> %s"
              % (who, n, 'BYTE-EXACT' if n == 4 and whole else 'MISMATCH'))
    wram = open(peek('swap', hold(460)) + '.wram', 'rb').read()
    sheet = port[fixed + 4:fixed + 4 + max(nsheet, 0)]
    cart = wram[0x18000:0x18000 + len(sheet)]
    n = sum(1 for a, b in zip(sheet, cart) if a == b)
    print("animeng-pose: gato sheet vs the cartridge's $7F:8000 at hold f460 = %d/%d bytes -> %s"
          % (n, len(sheet), 'BYTE-EXACT' if whole and n == len(sheet) else 'MISMATCH'))


if __name__ == '__main__':
    main()
