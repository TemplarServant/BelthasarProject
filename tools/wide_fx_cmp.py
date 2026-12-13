#!/usr/bin/env python3
r"""A battle effect's layer in the widescreen (a mod): does it reach the sides, or stop at the view's 256 columns?

    python tools/wide_fx_cmp.py [case ...]          # default: flare

A case is a single tech cast in the forest's fight (scene 19 from saves/battle_re/forest_pre_wrapped.lakewram, a room
wider than the screen; the party and the learned techs poked as tools/battle_ab.py pokes them) with the widescreen at
16:9, and one presented frame of it (CT_WIDESHOTS). The view stands at the picture's left edge there (the camera at the
room's edge), so the seam to look at is the one at its right edge, between columns 255 and 256. Prints

    wide-fx: <case> f<N> <w>x224: seam rows <s> of <n> (inner <i>); the side's mean R G B <r g b>, the view's <r g b>

`seam rows` = the lines 8..150 where columns 255 and 256 differ by more than 24 in a channel; `inner` = the same
count between columns 253 and 254 (what a picture with no seam shows). An effect layer that stops at the view has a
seam on most lines and a side that keeps the arena's colours.

flare: Lucca's Flare (char 2, tech 7), frame 918 -- BG3's fire over the whole picture. docs/ROADMAP.md X5.

    python tools/wide_fx_cmp.py combo <hex id> ...   # a dual / triple tech (39-74), every second frame of it

A combo case casts the dual or triple tech `id` (tools/battle_ab.py combo_pokes: its participants as the party, only its
learned bit) from frame 600 and grades every second frame from 600 to 1700: for each frame the seam rows less the inner
rows (the excess). Prints

    wide-fx: combo <id> <names>: <n> frames, worst excess <e> at f<N> (seam <s>), frames with excess >= 40: <k>

The 2026-12-13 survey of 39-74: every combo but 73 under 34 and no frame at 40; 73 (Marle/Lucca/Ayla) at 54 on 27
frames -- its flashes give the sides other colours than the view (docs/ROADMAP.md X5).
"""
import glob
import os
import struct
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import battle_ab as B

SEED = 'saves/battle_re/forest_pre_wrapped.lakewram'
CASES = {'flare': (2, 7, 918)}                 # name: (char, its k-th tech, the presented frame)


def run(name, d):
    c, k, frame = CASES[name]
    b = bytearray(open(SEED, 'rb').read())
    o = b.index(b'RAM:131072:') + 11
    for a, v in B.tech_pokes(c, k).items():
        b[o + a] = v
    lw = os.path.join(d, name + '.lakewram')
    open(lw, 'wb').write(bytes(b))
    ini = os.path.join(d, 'wide.ini')
    open(ini, 'w').write('[video]\nwindow_scale=1\nscale=integer\naspect=pixel\nfilter=nearest\nwidescreen=16:9\n')
    seq = ['n:300']                             # the menu is up by then: Down (Tech), A, Down x k, A, A (the target)
    for x in ['d', 'a'] + ['d'] * k + ['a', 'a']:
        seq += ['%s:2' % x, 'n:10']
    seq.append('n:2000')
    pre = os.path.join(d, name)
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOAUDIO='1', CT_NOPACE='1',
               CT_SETTINGS=ini, CT_BATTLE_SCRIPT_ABS='1', CT_BATTLE_SCRIPT=','.join(seq),
               CT_WIDESHOTS=pre, CT_WIDESHOTS_EVERY='1', CT_WIDESHOTS_FROM=str(frame),
               CT_OVERLAY_SHOT=pre + '.bmp@%d:9' % (frame + 2))
    subprocess.run([os.path.abspath('build/Belthasar.exe'), '--assets', 'ct_assets.dat', '--scene', '19',
                    '--loadwram', lw], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=600)
    shot = '%s_f%d.raw' % (pre, frame)
    if not os.path.exists(shot):
        print('wide-fx: %s: no frame %d' % (name, frame)); return
    data = open(shot, 'rb').read()
    w, h = struct.unpack('<II', data[:8])
    px = data[8:]

    def at(x, y):
        i = (y * w + x) * 3
        return px[i], px[i + 1], px[i + 2]

    def jump(xa, xb):
        return sum(1 for y in range(8, 151) if max(abs(p - q) for p, q in zip(at(xa, y), at(xb, y))) > 24)

    def mean(x0, x1):
        n = (x1 - x0) * 143
        return tuple(sum(at(x, y)[ch] for y in range(8, 151) for x in range(x0, x1)) // n for ch in range(3))
    print('wide-fx: %s f%d %dx%d: seam rows %d of 143 (inner %d); the side\'s mean R G B %d %d %d, the view\'s %d %d %d'
          % ((name, frame, w, h, jump(255, 256), jump(253, 254)) + mean(256, w) + mean(0, 256)))
    for f in glob.glob(pre + '*'):
        os.remove(f)


def seam_excess(px, w):
    def jump(xa, xb):
        n = 0
        for y in range(8, 151):
            i, j = (y * w + xa) * 3, (y * w + xb) * 3
            if max(abs(px[i] - px[j]), abs(px[i + 1] - px[j + 1]), abs(px[i + 2] - px[j + 2])) > 24:
                n += 1
        return n
    s = jump(255, 256)
    return s - jump(253, 254), s


def run_combo(t, d, wait=600, span=1100, every=2):
    b = bytearray(open(SEED, 'rb').read())
    o = b.index(b'RAM:131072:') + 11
    for a, v in B.combo_pokes(t).items():
        b[o + a] = v
    lw = os.path.join(d, 'combo.lakewram')
    open(lw, 'wb').write(bytes(b))
    ini = os.path.join(d, 'wide.ini')
    open(ini, 'w').write('[video]\nwindow_scale=1\nscale=integer\naspect=pixel\nfilter=nearest\nwidescreen=16:9\n')
    seq = ['n:%d' % wait]                      # Down (Comb), A, eight Downs (the singles), A (the combo), A (the target)
    for x in ['d', 'a'] + ['d'] * 8 + ['a', 'a']:
        seq += ['%s:2' % x, 'n:10']
    seq.append('n:3000')
    pre = os.path.join(d, 'combo')
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOAUDIO='1', CT_NOPACE='1',
               CT_SETTINGS=ini, CT_BATTLE_SCRIPT_ABS='1', CT_BATTLE_SCRIPT=','.join(seq),
               CT_WIDESHOTS=pre, CT_WIDESHOTS_EVERY=str(every), CT_WIDESHOTS_FROM=str(wait),
               CT_OVERLAY_SHOT=pre + '.bmp@%d:9' % (wait + span))
    subprocess.run([os.path.abspath('build/Belthasar.exe'), '--assets', 'ct_assets.dat', '--scene', '19',
                    '--loadwram', lw], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=900)
    res = []
    for f in glob.glob(pre + '_f*.raw'):
        data = open(f, 'rb').read()
        w, _ = struct.unpack('<II', data[:8])
        e, s = seam_excess(data[8:], w)
        res.append((e, int(f.rsplit('_f', 1)[1][:-4]), s))
    for f in glob.glob(pre + '*'):
        os.remove(f)
    names = '/'.join(B.CHARS[c] for c in B.COMBO_GROUP[t])
    if not res:
        print('wide-fx: combo %02X %s: no frames' % (t, names)); return
    res.sort(reverse=True)
    print('wide-fx: combo %02X %s: %d frames, worst excess %d at f%d (seam %d), frames with excess >= 40: %d'
          % (t, names, len(res), res[0][0], res[0][1], res[0][2], sum(1 for r in res if r[0] >= 40)), flush=True)


def main():
    d = tempfile.mkdtemp(prefix='ct_widefx_')
    if sys.argv[1:2] == ['combo']:
        for a in sys.argv[2:] or ['%02X' % t for t in range(0x39, 0x75)]:
            run_combo(int(a, 16), d)
        return 0
    for name in sys.argv[1:] or ['flare']:
        run(name, d)
    return 0


if __name__ == '__main__':
    sys.exit(main())
