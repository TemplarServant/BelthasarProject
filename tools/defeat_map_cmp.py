#!/usr/bin/env python3
r"""World 0's map in perspective after the party falls to Lavos (scene 1DC -> world 1F0 -> scene 1DC), the port against the
rule's cartridge.

    python tools/defeat_map_cmp.py [--no-dump] [--wide] [-v]

Scene 1DC, the end of the Day of Lavos after a lost final battle, sets $7F01F4 bit 0 and leaves for world 1F0, whose script
builds the world's map as one mode-7 plane, turns it in perspective with its markers and comes back
(disasm/notes/lavos_defeat_map.md). Both sides start on one state: saves/ending_re/ending_052_f1745 (a recipe,
tools/recipes/lg_end_core_defeated.json) taken into 1DC by the ROM's own loader with the story's bytes set (SEED) -- the
fight is not fought. A is pressed every 30 frames.

    defeat-map: 1DC f0 -> 1F0 f120 -> 1DC f962, the cartridge's frames
    defeat-map: picture <k>/<n> frames identical over world 1F0
    defeat-map: wide <w>x224: the middle <k>/<n> frames the cartridge's, <m> with the map in the sides   (--wide)
    defeat-map: frames between: <n> of world 1F0's frames have any                                       (--wide)

Port frame f is the cartridge's f + 1; the visit's first frame still shows the field, f + 2. --no-dump runs the port on
ct_assets.dat alone. --wide runs it with the widescreen (16:9) and the frames between on: a mod's picture, whose middle must
still be the cartridge's and whose sides are the same plane; the drawer of the frames between knows the tile maps alone,
so under mode 7 there must be none (the visit's first frame, black, comes before the script turns it on). DEFEATMAP_PORT=<exe> is another build of the port.
"""
import argparse
import os
import re
import shutil
import struct
import subprocess
import sys
import hashlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import endings_cmp as E  # noqa: E402

FIELD = os.environ.get('DEFEATMAP_PORT') or E.FIELD
OUT = os.path.join(E.ROOT, 'build', '_defeatmap', str(os.getpid()))
SEED = {0x10000: 0xD6, 0x100CE: 4, 0x101ED: 1, 0x100DD: 0, 0x100AA: 0, 0x101F4: 0}
SCENE, SETTLE, FRAMES = 0x1DC, 120, 1000
PAD = E.pad_of('(100:4,0:26)*40', FRAMES)


def visits(locs):
    return ' -> '.join('%s f%d' % (l, f) for f, l in locs)


def wide(state, at, cart):
    """The same visit with the widescreen and the frames between: (width, frames whose middle is the cartridge's, frames
    with the map in the sides, how the frames between are drawn)."""
    pre, ini = os.path.join(OUT, 'w'), os.path.join(OUT, 'w.ini')
    open(ini, 'w').write('[video]\nwidescreen=16:9\ninterpolation=1\nvsync=0\n')
    lw, vram, loc = E.seed(state, {})
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', CT_AUDIO_LOCKSTEP='1',
               CT_AUDIO_SEEDSTATE=state, CT_SEED_VRAM=vram, CT_SRAM_FRESH='1', CT_SRAM=os.path.join(OUT, 'w.srm'),
               CT_SETTINGS=ini, CT_WIDESHOTS=pre, CT_WIDESHOTS_EVERY='1', CT_WIDESHOTS_FROM=str(min(at)),
               CT_OVERLAY_SHOT='%s.bmp@%d:9' % (pre, FRAMES + 2), CT_NATIVE_CENSUS='1')
    walk = ','.join(['.:1'] + ['H%X:%d' % t if t[0] else '.:%d' % t[1] for t in PAD])
    r = subprocess.run([FIELD, '--assets', 'ct_assets.dat', '--scene', str(loc), '--loadwram', lw, '--walkscript', walk],
                       cwd=E.ROOT, env=env, capture_output=True, text=True, errors='replace')
    same = sides = w = 0
    for f in at:
        p = '%s_f%d.raw' % (pre, f)
        if not os.path.exists(p):
            continue
        d = open(p, 'rb').read()
        w, h = struct.unpack('<II', d[:8])
        x0, px = (w - 256) // 2, d[8:]
        mid = b''.join(px[(y * w + x0) * 3:(y * w + x0 + 256) * 3] for y in range(h))
        same += hashlib.sha1(mid).hexdigest() == cart.get(at[f])
        # the plane goes on past the view: a row's side starts on the colours its middle ends on, on most rows
        edge = sum(px[(y * w + x0 - 1) * 3:(y * w + x0) * 3] == px[(y * w + x0) * 3:(y * w + x0 + 1) * 3] for y in range(h))
        sides += edge >= h // 2
    return w, same, sides, r.stdout


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--no-dump', action='store_true')
    ap.add_argument('--wide', action='store_true')
    ap.add_argument('-v', action='store_true')
    a = ap.parse_args()
    shutil.rmtree(OUT, ignore_errors=True)
    os.makedirs(OUT)
    E.OUT, E.FIELD = OUT, FIELD
    os.environ.pop('CT_NO_ROM', None)
    if a.no_dump:
        os.environ['CT_NO_ROM'] = '1'                           # (the port reads the pack alone, as a player's does)
    state = os.path.join(OUT, 'start.state')
    subprocess.run([E.CT, '--teleport', str(SCENE), '7', '10', '0', '--from', E.STATE, '--method', 'jmp', '--frames',
                    str(SETTLE), '--out', state], cwd=E.ROOT, env=dict(E.RULE, PEEK_POKE=E.poke_env(SEED)),
                   capture_output=True)
    got_c, locs_c = E.cart_run(state, {}, PAD, range(1, FRAMES + 1), {})
    locs_c = [(max(0, f - 1), l) for f, l in locs_c]            # (--peek counts a frame on)
    got_p, locs_p = E.port_run(state, {}, PAD, range(0, FRAMES - 1), {})
    print('defeat-map: %s%s' % (visits(locs_p), ', the cartridge\'s frames' if locs_p == locs_c else '; cartridge ' + visits(locs_c)))
    if len(locs_c) < 3:
        sys.exit('defeat-map: the cartridge never came back from the world')
    at = {f: f + (2 if f == locs_c[1][0] else 1) for f in range(locs_c[1][0], locs_c[2][0])}
    bad = [f for f in at if got_c.get(at[f]) != got_p.get(f)]
    print('defeat-map: picture %d/%d frames identical over world 1F0' % (len(at) - len(bad), len(at)))
    for t in sorted(set(x for x in open(os.path.join(OUT, 'p.log'), errors='replace').read().splitlines()
                        if 'UNDERIVED' in x or 'has no case' in x)):
        print('defeat-map: port says ' + t)
    if a.v and bad:
        print('    differ: ' + ' '.join('f%d' % f for f in bad[:60]))
    if a.wide:
        w, same, sides, log = wide(state, at, got_c)
        print('defeat-map: wide %dx224: the middle %d/%d frames the cartridge\'s, %d with the map in the sides' % (w, same, len(at), sides))
        rows = re.findall(r'native-census: f999 scene (\w+) field (\d+) overworld (\d+) reprojected (\d+)', log)
        n = [sum(map(int, x[1:])) for x in rows if x[0] == '100F0']    # (10000 | the low byte of $0100)
        print('defeat-map: frames between: %s' % ('no census' if not rows else '%d of world 1F0\'s frames have any' % sum(n)))
    shutil.rmtree(OUT, ignore_errors=True)


if __name__ == '__main__':
    main()
