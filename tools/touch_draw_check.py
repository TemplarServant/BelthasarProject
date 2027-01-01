#!/usr/bin/env python3
r"""What is drawn over the picture during play: the touch buttons (src/platform/touchpad.c, src/platform/overlay.cpp) and a notice.

    python tools/touch_draw_check.py [--keep DIR]

Runs Belthasar without a visible window (CT_OVERLAY_SHOT, tab 9: the picture as the player sees it) on a wide and on a tall
screen, with fingers of its own (CT_TOUCHES) and a notice of its own (CT_NOTICE), and reads the pictures. The rasterisers of the
backends and systems differ at an edge and inside a letter, so nothing there is compared with a stored picture:

  * a shape's inside, off its border and its label, is its colour laid over the same frame without the buttons, at the
    opacity asked for, within TOL a channel, on every pixel;
  * a border and a label are there: a share of the pixels where each one goes are nearer to its colour;
  * everything off the shapes is the frame without them, to the bit;
  * the notice is its box over whatever is below it, the buttons too.

The shapes are worked out here from touchpad.h's layout, not asked of the game. Needs third_party/imgui.
"""
import os
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from options_overlay_check import read_bmp

TOL = 5                                             # a channel, of 255: how the backends round a blend
EDGE = 4                                            # pixels round a border left to the rasteriser
FILL, LIT, EDGES = (40, 40, 48, 170), (230, 230, 240, 200), (255, 255, 255, 220)
BOX = (20, 20, 28, 220)
NOTICE = 'Slot 1 was repaired as it was loaded.\nThe battery keeps the old one.'
SCREENS = [('wide', 1280, 720), ('tall', 720, 1280)]


def layout(W, H):
    """(name, shape, centre x, centre y, width, height), in pixels, at size 100."""
    s = min(W, H)
    mx, my = W * 0.04, H * 0.05
    r, b, d = 0.21 * s, 0.075 * s, 0.135 * s
    cy, fx = H - my - r, W - mx - d - b
    lx, rx = mx + 0.12 * s, W - mx - 0.12 * s
    sy = my + 0.09 * s + 0.06 * s + 0.035 * s
    return [('pad', 'dpad', mx + r, cy, 2 * r, 2 * r),
            ('A', 'circle', fx + d, cy, 2 * b, 2 * b), ('B', 'circle', fx, cy + d, 2 * b, 2 * b),
            ('X', 'circle', fx, cy - d, 2 * b, 2 * b), ('Y', 'circle', fx - d, cy, 2 * b, 2 * b),
            ('L', 'pill', lx, my + 0.045 * s, 0.24 * s, 0.09 * s), ('R', 'pill', rx, my + 0.045 * s, 0.24 * s, 0.09 * s),
            ('SELECT', 'pill', lx, sy, 0.20 * s, 0.07 * s), ('START', 'pill', rx, sy, 0.20 * s, 0.07 * s),
            ('MENU', 'pill', lx, sy + 0.035 * s + 0.06 * s + 0.03 * s, 0.16 * s, 0.06 * s)]


def over(c, below, a=1.0):
    """Colour c (R G B, alpha of 255 scaled by a) over a BMP pixel (B G R)."""
    k = int(c[3] * a + 1e-6) / 255.0
    return tuple(c[2 - i] * k + below[i] * (1 - k) for i in range(3))


def near(p, q):
    return all(abs(p[i] - q[i]) <= TOL for i in range(3))


def depth(shape, x, y, cx, cy, w, h):
    """How far inside the shape's border the pixel's centre is (negative: outside)."""
    dx, dy = abs(x + 0.5 - cx), abs(y + 0.5 - cy)
    if shape == 'circle':
        return w / 2 - (dx * dx + dy * dy) ** 0.5
    if shape == 'pill':
        return h / 2 - (max(dx - (w - h) / 2, 0) ** 2 + dy * dy) ** 0.5
    c = w / 8 if shape == 'arm' else 0              # an arm's round corners
    ex, ey = dx - w / 2 + c, dy - h / 2 + c
    return c - (ex * ex + ey * ey) ** 0.5 if ex > 0 and ey > 0 else c - max(ex, ey)


def grade(px, bare, W, H, a, lit):
    """(pixels off their colour inside the shapes, pixels touched off them, borders and labels missing)"""
    bad, missing, mine = 0, [], [bytearray(W) for _ in range(H)]
    for name, shape, cx, cy, w, h in layout(W, H):
        arms = [(name, shape, cx, cy, w, h)]
        t = w / 6
        if shape == 'dpad':
            arms = [('up', 'arm', cx, cy - 2 * t, 2 * t, 2 * t), ('down', 'arm', cx, cy + 2 * t, 2 * t, 2 * t),
                    ('left', 'arm', cx - 2 * t, cy, 2 * t, 2 * t), ('right', 'arm', cx + 2 * t, cy, 2 * t, 2 * t),
                    ('middle', 'box', cx, cy, 2 * t, 2 * t)]
        border, bordered, text, texts = {}, {}, [], 0
        for y in range(max(int(cy - h / 2) - EDGE, 0), min(int(cy + h / 2) + EDGE + 1, H)):
            for x in range(max(int(cx - w / 2) - EDGE, 0), min(int(cx + w / 2) + EDGE + 1, W)):
                p, below = px[y][x], bare[y][x]
                if shape == 'dpad':
                    disc = depth('circle', x, y, cx, cy, w, h)
                    if disc > -EDGE:
                        mine[y][x] = 1
                    below = over(FILL[:3] + (70,), below, a) if disc > EDGE else None
                near_edge = inside = None
                for arm in arms:
                    dep = depth(arm[1], x, y, *arm[2:])
                    if dep > -EDGE:
                        mine[y][x] = 1
                    if abs(dep) <= EDGE:
                        near_edge = arm[0]
                        if abs(dep) <= 3 and arm[0] != 'middle' and below:   # the line is two of these six pixels
                            on = over(LIT if arm[0] in lit else FILL, below, a)
                            border[arm[0]] = border.get(arm[0], 0) + 1
                            bordered[arm[0]] = bordered.get(arm[0], 0) + (sum(p) > (sum(on) + sum(over(EDGES, on, a))) / 2)
                    elif dep > EDGE:
                        inside = arm[0]
                if near_edge or not below:
                    continue
                want = over(LIT if inside in lit else FILL, below, a) if inside else below
                if shape != 'dpad' and abs(y - cy) < h * 0.27 and abs(x - cx) < w * (0.25 if shape == 'circle' else 0.42):
                    texts += 1                      # (where the label goes: its colour or the shape's)
                    ink = over((20, 20, 24, 255) if inside in lit else (255, 255, 255, 255), want, a)
                    if abs(sum(p) - sum(ink)) < abs(sum(p) - sum(want)):
                        text.append(x + 0.5)
                elif not near(p, want):
                    bad += 1
        missing += [n for n in border if bordered[n] < 0.2 * border[n]]
        if shape != 'dpad' and not (25 < len(text) < 0.7 * texts and abs(min(text) + max(text) - 2 * cx) < 0.2 * h):
            missing.append(name + "'s label")
    stray = sum(1 for y in range(H) if px[y] != bare[y] for x in range(W) if not mine[y][x] and px[y][x] != bare[y][x])
    return bad, stray, missing


def notice(px, below, alone, bare, W, H):
    """The notice over `below`: its box from the picture that has nothing else (`alone` over `bare`)."""
    rows = [y for y in range(H) if alone[y] != bare[y]]
    if not rows:
        return 'none'
    cols = [x for x in range(W) if any(alone[y][x] != bare[y][x] for y in rows[::4])]
    x0, x1, y0, y1 = cols[0], cols[-1] + 1, rows[0], rows[-1] + 1
    fs = max(H / 30.0, 13.0)
    if x1 - x0 > 0.9 * W + 2:                      # (a long line: the letters shrink until it fits)
        fs = None
    bad = ink = n = 0
    for y in range(y0 + EDGE, y1 - EDGE):
        for x in range(x0 + EDGE, x1 - EDGE):
            n += 1
            if near(alone[y][x], over(BOX, bare[y][x])):
                bad += not near(px[y][x], over(BOX, below[y][x]))
            else:
                ink += 1
                bad += abs(sum(px[y][x]) - sum(alone[y][x])) > 3 * (255 - BOX[3] + TOL)
    off = sum(1 for y in range(H) if px[y] != below[y] for x in range(W)
              if not (x0 <= x < x1 and y0 <= y < y1) and px[y][x] != below[y][x])
    if abs(x0 + x1 - W) > 4:
        return 'off the middle'
    top = H / 30.0
    if abs(y0 - top) > 3 and fs:
        return 'at line %d, not %d' % (y0, top)
    return '%d px off its colour, %d px off its box, %s' % (bad, off, 'its text there' if 0.02 * n < ink < 0.5 * n else 'NO TEXT')


def main():
    d = sys.argv[sys.argv.index('--keep') + 1] if '--keep' in sys.argv else tempfile.mkdtemp(prefix='ct_touch_')

    def shot(name, size, pad, opacity=45, touches='', text=''):
        ini, bmp = os.path.join(d, 'o.ini'), os.path.join(d, name + '.bmp')
        open(ini, 'w').write('[touch]\nvirtual_pad=%d\nopacity=%d\nsize=100\n' % (pad, opacity))
        env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOAUDIO='1', CT_SETTINGS=ini,
                   CT_SRAM=os.path.join(d, 'sram.srm'),       # (a game of its own, not the battery of whoever runs it)
                   CT_OVERLAY_SHOT=bmp + '@40:9', CT_OVERLAY_SHOT_SIZE='%dx%d' % size)
        for k, v in (('CT_TOUCHES', touches), ('CT_NOTICE', text)):
            env.pop(k, None)
            if v:
                env[k] = v
        subprocess.run([os.path.abspath('build/Belthasar.exe'), '--assets', 'ct_assets.dat', '--scene', '6'], env=env,
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=60)
        if not os.path.exists(bmp):
            sys.exit('touch: no picture (third_party/imgui missing?)')
        w, h, px = read_bmp(bmp)
        assert (w, h) == size
        return px

    try:
        for name, W, H in SCREENS:
            size, at = (W, H), {c[0]: c for c in layout(W, H)}
            touch = lambda keys: ';'.join('%f,%f@40' % (x / W, y / H) for x, y in keys)
            p = at['pad']
            tap = lambda *ks: [at[k][2:4] for k in ks]
            bare = shot(name + '_bare', size, 0)
            idle = shot(name + '_idle', size, 1)
            cases = [('nothing pressed, opacity 45', idle, 0.45, ()),
                     ('A, L, START and up-right pressed, opacity 45',
                      shot(name + '_some', size, 1, 45, touch(tap('A', 'L', 'START') + [(p[2] + p[4] / 4, p[3] - p[4] / 4)])),
                      0.45, ('A', 'L', 'START', 'up', 'right')),
                     ('B, X, Y, R, SELECT and left pressed, opacity 100',
                      shot(name + '_rest', size, 1, 100, touch(tap('B', 'X', 'Y', 'R', 'SELECT') + [(p[2] - p[4] / 3, p[3])])),
                      1.0, ('B', 'X', 'Y', 'R', 'SELECT', 'left'))]
            for what, px, a, lit in cases:
                bad, stray, missing = grade(px, bare, W, H, a, lit)
                print('touch: %s, %s: %d px off their colour, %d px off the buttons, %s' % (
                    name, what, bad, stray, 'missing ' + ' '.join(missing) if missing else 'every border and label there'))
            alone = shot(name + '_notice', size, 0, 45, '', NOTICE)
            both = shot(name + '_both', size, 1, 45, '', NOTICE)
            print('touch: %s, a notice: %s' % (name, notice(alone, bare, alone, bare, W, H)))
            print('touch: %s, a notice over the buttons: %s' % (name, notice(both, idle, alone, bare, W, H)))
    finally:
        if '--keep' not in sys.argv:
            shutil.rmtree(d, True)


if __name__ == '__main__':
    main()
