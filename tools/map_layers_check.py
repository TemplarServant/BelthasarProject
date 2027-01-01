#!/usr/bin/env python3
r"""The field's map worked out pixel by pixel from its layers, against the composed canvas (docs/DECOUPLING_PLAN.md, P3).

    python tools/map_layers_check.py

Runs Belthasar with CT_LAYERCHECK=1 (src/render/map_layers.c CtMapLayersCheck: every visible pixel of every field frame, nine
planes: the picture, each screen's pixel, coverage and level, the priority mask, the motion's layer) on
  attract   the demo to field frame 5000: the map's layers, and the tilemap's own cells
  waves     location 0F6 (BG3 scrolled a line at a time) with `$0139` = 0C poked at frame 200, the field effect that puts
            BG2 on the window wave (C0/264F): the lines of both, and the cells
  backdrop  location 039, whose backdrop takes the sub screen (CGADSUB bit 5)
  fight     the forest fight (location 013) from a cartridge state with its own tilemaps (CT_SEED_VRAM_KNOWN): cells the
            tilemap has empty where the map would draw a tile, and none may show it
  still     locations 087 and 107 on a 1920 x 1080 picture with the still backdrops on (mods), 107's over BG3's lines
Prints, per case, `map-layers <case>: <frames per kind>; <n> px differ`. The glow's row (a mod, scene_adjustments with a
ct_wide.dat) needs the player's own margins file, so no case has it.
"""
import os
import re
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
from ctlib import lake  # noqa: E402

FIGHT = os.path.join('saves', 'battle_re', 'forest_battle_3hetake.state')
INI = '[video]\nwidescreen=display\nextra_lines_past_edge=sides\nscene_adjustments=1\nvsync=0\n'


def run(tmp, scene, frames, args=(), **env):
    e = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOAUDIO='1', CT_NOPACE='1',
             CT_LAYERCHECK='1', CT_SHOTS=os.path.join(tmp, 's'), CT_SHOTS_AT=str(frames), CT_SHOTS_EXIT='1',
             CT_SHOTS_EVERY='100000', **env)
    r = subprocess.run([os.path.join(ROOT, 'build', 'Belthasar.exe'), '--assets', 'ct_assets.dat', '--scene', str(scene)] + list(args),
                       cwd=ROOT, env=e, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, timeout=900)
    out = r.stdout.decode('latin-1')
    m = re.search(r'^layercheck: (plain .*?); planes (.*?); (\d+) frames with another canvas', out, re.M)
    if not m:
        return 'no layercheck line (exit %d)' % r.returncode
    kinds = [(k, int(n)) for k, n in re.findall(r'(\w+) (\d+) frames', m.group(1))]
    bad = sum(int(n) for n in re.findall(r'(\d+) differ', m.group(1)))
    return '%s; %d px differ, %s frames with another canvas' % (
        ', '.join('%s %d' % kn for kn in kinds if kn[1]), bad, m.group(3))


def fight(tmp):
    """The state's WRAM as the port's seed, and its VRAM with every tilemap word known."""
    pay = lake.unwrap(open(os.path.join(ROOT, FIGHT), 'rb').read())[0]
    wram = pay[lake.WRAM_OFF:lake.WRAM_OFF + lake.WRAM_SIZE]
    seed, vram = os.path.join(tmp, 'fight.lakewram'), os.path.join(tmp, 'fight.vram')
    with open(seed, 'wb') as f:
        f.write(b'#lakewram\nRAM:131072:' + wram)
    with open(vram, 'wb') as f:
        f.write(pay[lake.VRAM_OFF:lake.VRAM_OFF + lake.VRAM_SIZE])
    return run(tmp, wram[0x100] | wram[0x101] << 8, 60, ('--loadwram', seed), CT_SEED_VRAM=vram, CT_SEED_VRAM_KNOWN='1')


def main():
    with tempfile.TemporaryDirectory() as tmp:
        ini = os.path.join(tmp, 'mods.ini')
        with open(ini, 'w') as f:
            f.write(INI)
        print('map-layers attract: ' + run(tmp, 433, 5000), flush=True)
        print('map-layers waves: ' + run(tmp, 246, 500, CT_POKEWRAM_LIST='200:0139=0C'), flush=True)
        print('map-layers backdrop: ' + run(tmp, 0x39, 60), flush=True)
        print('map-layers fight: ' + fight(tmp), flush=True)
        for s in (0x87, 0x107):
            print('map-layers still %03X: ' % s + run(tmp, s, 200, CT_SETTINGS=ini, CT_OVERLAY_SHOT=os.path.join(tmp, 'e.bmp') + '@200:9',
                                                      CT_OVERLAY_SHOT_SIZE='1920x1080'), flush=True)


if __name__ == '__main__':
    main()
