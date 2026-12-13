#!/usr/bin/env python3
"""The pose engine's tile gather against the cartridge's VRAM: GATO's two idle poses and Crono's strike.

    python tools/animeng_pose_cmp.py

The cartridge: the recipe battle_gato_press_action (build/recipes/), run two ways from its state (the drivers of the
retired generator of src/data/battle_anim.h):
  - hold (A held 8 frames, then nothing): Crono sits in the command menu and GATO idles. Frame 395 is inside his arms'
    rest (the ROM's assembly 0x00), frame 460 inside the swap (0x05). His OBJ tiles 0x68-0x9F.
  - mash (A 16 frames on, 16 off): Crono attacks GATO. Frame 485 is inside the strike pose (Crono's E3 0x51). His OBJ
    tiles 0x08-0x0F and 0x18-0x1F.
Tile t is read from the VRAM dump at byte t * 32.

The port: `Belthasar` with CT_ANIMENG_SELFCHECK and CT_ANIMENG_POSEDUMP writes ctAnimengGather(0x00)'s and (0x05)'s 56
tiles, then the PC gather of Crono's 0x51 over his 16.

Prints one line a pose: `animeng-pose: <pose> vs the cartridge's VRAM at <frame> = N/M (...) -> BYTE-EXACT | MISMATCH`.
(These replaced the comparisons the build made against the captured src/data/battle_anim.h: ROADMAP D7.)
"""
import os
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXE = os.path.join(ROOT, 'build', 'ct.exe')
PORT = os.path.join(ROOT, 'build', 'Belthasar.exe')
STATE = os.path.join(ROOT, 'build', 'recipes', 'battle_gato_press_action.state')
TMP = os.path.join(ROOT, 'build', '_animeng_pose')

GATO = list(range(0x68, 0xA0))
CRONO = list(range(0x08, 0x10)) + list(range(0x18, 0x20))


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


def cart_tiles(tag, script, tiles):
    raw = os.path.join(TMP, tag + '.raw')
    subprocess.run([EXE, '--peek', STATE, raw, '--btnscript', script], check=True,
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, cwd=ROOT)
    vram = open(raw + '.vram', 'rb').read()
    return [vram[t * 32:t * 32 + 32] for t in tiles]


def main():
    os.makedirs(TMP, exist_ok=True)
    poses = [  # name, where, cartridge tiles
        ('idx00', 'the idle rest (hold f395)', cart_tiles('rest', hold(395), GATO)),
        ('idx05', 'the idle swap (hold f460)', cart_tiles('swap', hold(460), GATO)),
        ('crono 0x51', 'the strike (mash f485)', cart_tiles('strike', mash(485), CRONO)),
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
    whole = len(port) == 32 * sum(len(c) for _, _, c in poses)
    at = 0
    for name, where, cart in poses:
        n = sum(1 for k, c in enumerate(cart) if port[at + k * 32:at + k * 32 + 32] == c)
        blank = sum(1 for c in cart if not any(c))
        at += 32 * len(cart)
        print("animeng-pose: %s vs the cartridge's VRAM at %s = %d/%d (%d of the cartridge's blank) -> %s"
              % (name, where, n, len(cart), blank, 'BYTE-EXACT' if n == len(cart) and whole else 'MISMATCH'))


if __name__ == '__main__':
    main()
