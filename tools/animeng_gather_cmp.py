#!/usr/bin/env python3
"""The pose engine's tile gather against the cartridge's VRAM: GATO's up rear-up (the ROM's assembly 0x11).

    python tools/animeng_gather_cmp.py

The cartridge: the recipe battle_gato_press_action (build/recipes/), the fight run 400 frames (`100:8,0:392`), then Crono
placed above GATO and Marle fallen by a poke as the state loads (`$1D0C` / `$1D23` = (136,55); `$5EB0/1` = 0, `$5ECA` =
80) and 185 frames more: GATO has walked to Crono and holds the up rear-up (f175-f194 of that run). Its OBJ tiles
0x68-0x9F are read from the VRAM dump (tile t at byte t * 32).

The port: `Belthasar` with CT_ANIMENG_SELFCHECK and CT_ANIMENG_GATHERDUMP writes ctAnimengGather(0x11)'s same 56 tiles.

Prints `animeng-gather: idx11 vs the cartridge's VRAM at the up rear-up = N/56 -> BYTE-EXACT | MISMATCH`.
(This replaced the captured table src/data/battle_gato_atkfaces.h, whose only reader was this comparison made inside the
build: ROADMAP D7.)
"""
import os
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXE = os.path.join(ROOT, 'build', 'ct.exe')
PORT = os.path.join(ROOT, 'build', 'Belthasar.exe')
STATE = os.path.join(ROOT, 'build', 'recipes', 'battle_gato_press_action.state')
TMP = os.path.join(ROOT, 'build', '_animeng_gather')


def main():
    os.makedirs(TMP, exist_ok=True)
    quiet = dict(stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, cwd=ROOT)
    mid = os.path.join(TMP, 'gato_mid.state')
    subprocess.run([EXE, '--peek', STATE, os.path.join(TMP, 'mid.raw'), '--btnscript', '100:8,0:392'],
                   env=dict(os.environ, PEEK_SAVE=mid), check=True, **quiet)
    up = os.path.join(TMP, 'up.raw')
    subprocess.run([EXE, '--peek', mid, up, '--btnscript', '0:185'],
                   env=dict(os.environ, PEEK_POKE='1D0C=88,1D23=37,5EB0=00,5EB1=00,5ECA=80'), check=True, **quiet)
    vram = open(up + '.vram', 'rb').read()
    cart = vram[0x68 * 32:0xA0 * 32]
    dump = os.path.join(TMP, 'gather11.bin')
    if os.path.exists(dump):
        os.remove(dump)
    subprocess.run([PORT], env=dict(os.environ, CT_ANIMENG_SELFCHECK='1', CT_ANIMENG_GATHERDUMP=dump, CT_NOPACE='1',
                                    SDL_AUDIODRIVER='dummy', SDL_VIDEODRIVER='dummy'), **quiet)
    if not os.path.exists(dump):
        sys.exit('animeng-gather: the port wrote no dump')
    port = open(dump, 'rb').read()
    n = sum(1 for t in range(56) if port[t * 32:t * 32 + 32] == cart[t * 32:t * 32 + 32])
    blank = sum(1 for t in range(56) if not any(cart[t * 32:t * 32 + 32]))
    print("animeng-gather: idx11 vs the cartridge's VRAM at the up rear-up = %d/56 (%d of the cartridge's blank) -> %s"
          % (n, blank, 'BYTE-EXACT' if n == 56 and len(port) == 56 * 32 else 'MISMATCH'))


if __name__ == '__main__':
    main()
