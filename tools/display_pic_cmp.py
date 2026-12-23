#!/usr/bin/env python3
"""The picture at the display's size (a mod: settings.h CT_WIDE_DISPLAY, docs/ROADMAP.md R1) against its definition.

    python tools/display_pic_cmp.py [WxH ...]        (default: 1920x1080 2560x1440 1280x800 1280x720
                                                      500x900 700x1400)

For each screen size the port runs scene 8 with `widescreen=display` in a hidden window of that size (CT_OVERLAY_SHOT
tab 9: the picture alone) and this compares, at frame 300:
  - the picture's size in SNES pixels with the plan's k = floor(height / 224), H = height / k, W = width / k (even);
    in a window taller than wide the width decides k, and H stops at 448 lines, the most the picture's buffers hold
    (issue #439: without the limit 700x1400, k = 2 and 700 lines, wrote past them and crashed);
  - where the game's own 224 lines stand in it (centred: the lines above and below are black in R1);
  - the window with the picture at k x, pixel for pixel (whole pixels), and what lies outside it (nothing lit).

Prints, per size:
    display-pic: WxH: picture PWxPH at Kx; the game's lines from row T; window == picture x K: yes|no; border lit: N px
"""
import os, struct, subprocess, sys, tempfile
import numpy as np

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXE = os.path.join(ROOT, 'build', 'Belthasar.exe')
INI = '[video]\nwindow_scale=1\nscale=integer\naspect=pixel\nfilter=nearest\nwidescreen=display\nvsync=0\n'


def read_bmp(path):
    """An uncompressed 24- or 32-bit BMP as an (h, w, 3) RGB array (what SDL_SaveBMP writes)."""
    d = open(path, 'rb').read()
    off, = struct.unpack('<I', d[10:14])
    w, h = struct.unpack('<ii', d[18:26])
    bpp, = struct.unpack('<H', d[28:30])
    n = bpp // 8
    stride = (w * n + 3) & ~3
    rows = np.frombuffer(d, dtype=np.uint8, count=stride * abs(h), offset=off).reshape(abs(h), stride)[:, :w * n]
    a = rows.reshape(abs(h), w, n)[:, :, [2, 1, 0]]
    return a[::-1].copy() if h > 0 else a.copy()


def one(sz, tmp):
    sw, sh = map(int, sz.split('x'))
    ini, bmp, ws = os.path.join(tmp, 'd.ini'), os.path.join(tmp, 'o.bmp'), os.path.join(tmp, 'ws')
    open(ini, 'w').write(INI)
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_SETTINGS=ini,
               CT_OVERLAY_SHOT=bmp + '@300:9', CT_OVERLAY_SHOT_SIZE=sz, CT_WIDESHOTS=ws, CT_WIDESHOTS_EVERY='1',
               CT_WIDESHOTS_FROM='299')
    subprocess.run([EXE, '--assets', 'ct_assets.dat', '--scene', '8'], cwd=ROOT, env=env, stdout=subprocess.DEVNULL,
                   stderr=subprocess.DEVNULL, timeout=240)
    raws = sorted(f for f in os.listdir(tmp) if f.startswith('ws_f') and f.endswith('.raw'))
    if not raws or not os.path.exists(bmp):
        return 'display-pic: %s: the port wrote no picture' % sz
    d = open(os.path.join(tmp, raws[-1]), 'rb').read()
    w, h = struct.unpack('<II', d[:8])
    p = np.frombuffer(d[8:], dtype=np.uint8).reshape(h, w, 3)
    lit = np.where(p.reshape(h, -1).any(1))[0]
    k = sh // 224
    while k > 1 and sw // k < 256:
        k -= 1
    want = ((sw // k) & ~1, min(sh // k, 448))
    a = read_bmp(bmp)
    x0, y0 = (a.shape[1] - w * k) // 2, (a.shape[0] - h * k) // 2
    same = a.shape[0] >= h * k and a.shape[1] >= w * k and bool(
        (a[y0:y0 + h * k, x0:x0 + w * k] == np.repeat(np.repeat(p, k, 0), k, 1)).all())
    out = a.copy()
    out[y0:y0 + h * k, x0:x0 + w * k] = 0
    for f in raws:
        os.remove(os.path.join(tmp, f))
    os.remove(bmp)
    return ('display-pic: %s: picture %dx%d at %dx%s; the game\'s lines from row %d; window == picture x %d: %s; border lit: %d px'
            % (sz, w, h, k, '' if (w, h) == want else ' (the plan: %dx%d)' % want, int(lit.min()) if len(lit) else -1, k,
               'yes' if same else 'no', int(out.any(2).sum())))


def main():
    sizes = sys.argv[1:] or ['1920x1080', '2560x1440', '1280x800', '1280x720', '500x900', '700x1400']
    with tempfile.TemporaryDirectory() as tmp:
        for sz in sizes:
            print(one(sz, tmp), flush=True)


if __name__ == '__main__':
    main()
