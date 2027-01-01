#!/usr/bin/env python3
"""Which rooms of a map are other rooms (the widescreen's sides and the filled bottom lines, mods): src/app/field_wide_rooms.c's
table, derived from the maps.

    python tools/wide_rooms.py census            (every location: the ones whose picture can reach another room)
    python tools/wide_rooms.py write             (the census, and the table written into src/app/field_wide_rooms.c)
    python tools/wide_rooms.py check [--plant]   (the tabled locations derived again: the table is what the maps give)
    python tools/wide_rooms.py show <loc> <png>  (the rooms drawn over the map)

A map often packs several rooms, the empty cells between them the only border: the scroll mask covers them all. The SNES
never shows two of them at once, so a wider or taller picture has to know. The rule: a room is a group of touching 8 x 8
cells that are not the map's empty colour (BG1 and BG2, no colour math). From every place the lead can stand in a room the
ROM's camera (C0/99DE: the lead at 128, 136, held in the scroll mask) shows 256 x 211 pixels; what those views show of
another group by SEEN pixels or more both ways belongs with the room, the rest is another room. The table holds the groups
as rectangles (cells) and which go together; no byte of the map. docs/WIDESCREEN.md, "The other rooms of a map".
"""
import os
import re
import subprocess
import sys

import numpy as np

import src_tree

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FIELD = os.environ.get('PT_FIELD') or os.path.join(ROOT, 'build', 'Belthasar.exe' if os.name == 'nt' else 'Belthasar')
ROM = os.path.join(ROOT, 'Chrono_Trigger_USA_SNES.sfc')
TABLE = os.path.join(ROOT, src_tree.find('field_wide_rooms.c'))
TMP = os.path.join(ROOT, 'build', '_wide_rooms')
SEEN = 24                       # px, both ways: less of a room is its edge at the view's border
ENTERED = 64                    # field_wide_rooms.c ROOM_ENTERED
VIEW_W, VIEW_H = 256, 211
REACH, LINES = 140, 64          # past the 256 x 224 view: a 21:9 side and then some; the taller picture's lines
# Not rooms: one place whose floor is the empty colour (lamps and a star in the dark, lights), or three castle fronts that
# touch (12A: only a scrap in the map's corner would be another room).
ONE_PLACE = {0x0B0, 0x178, 0x1BE, 0x1BF, 0x12A}
# One map drawn over and over, the copies touching: no empty cells between them (cells, x0 y0 x1 y1; and the empty cell).
COPIES = {
    # The prison's bridge: a copy every 16 rows from row 15; under the bridge BG1 is empty.
    0x01C: ([(0, 0, 96, 30), (0, 30, 96, 62), (0, 62, 96, 94), (0, 94, 96, 126), (0, 126, 96, 128)], (24, 29)),
}
COPIES[0x05A] = COPIES[0x15B] = COPIES[0x01C]
SIDES = ((0, 1), (1, 0), (0, -1), (-1, 0))
TOUCH = SIDES + ((1, 1), (1, -1), (-1, 1), (-1, -1))


def label(cells, steps):
    """The groups of cells that touch by `steps`: a number a cell (0: none, then in reading order), and how many."""
    out, n = np.zeros(cells.shape, int), 0
    for start in zip(*np.nonzero(cells)):
        if out[start]:
            continue
        n += 1
        out[start], todo = n, [start]
        while todo:
            y, x = todo.pop()
            for dy, dx in steps:
                v, u = y + dy, x + dx
                if 0 <= v < cells.shape[0] and 0 <= u < cells.shape[1] and cells[v, u] and not out[v, u]:
                    out[v, u] = n
                    todo.append((v, u))
    return out, n


def boxes(at):
    """Each numbered group's rectangle, x0 y0 x1 y1."""
    out = {}
    for i in np.unique(at[at > 0]):
        ys, xs = np.nonzero(at == i)
        out[int(i)] = (int(xs.min()), int(ys.min()), int(xs.max()) + 1, int(ys.max()) + 1)
    return out


def dump(loc):
    """The location's BG1 + BG2 picture, its solid cells and its scroll mask (pixels)."""
    os.makedirs(TMP, exist_ok=True)
    raw = os.path.join(TMP, 'map_%d.raw' % os.getpid())
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_DUMPMAP=raw, CT_SCENEISO='3',
               CT_COLLDUMP='1', CT_SRAM=raw + '.srm', CT_SRAM_FRESH='1')
    for k in ('CT_SETTINGS', 'CT_WIDE_DAT'):
        env.pop(k, None)
    p = subprocess.run([FIELD, '--assets', os.path.join(ROOT, 'ct_assets.dat'), '--scene', str(loc)], cwd=ROOT, env=env,
                       capture_output=True, text=True, errors='replace', timeout=60)
    m = re.search(r'colldump: scene \d+ (\d+)x(\d+)', p.stdout)
    if not m or not os.path.exists(raw):
        sys.exit('wide-rooms: location %03X gave no map' % loc)
    d = open(raw, 'rb').read()
    os.remove(raw)
    W, H = np.frombuffer(d, '<u4', 2)
    pic = np.frombuffer(d, np.uint8, W * H * 3, 8).reshape(H, W, 3)
    solid = np.ones((H // 16, W // 16), bool)
    for q in re.finditer(r'colldump (\w\w) (\w\w) \w\w \w\w \w\w (\w\w)', p.stdout):
        x, y = int(q[1], 16), int(q[2], 16)
        if y < solid.shape[0] and x < solid.shape[1]:
            solid[y, x] = int(q[3], 16) == 1
    with open(ROM, 'rb') as f:
        f.seek(0x360000 + loc * 14 + 10)
        a = f.read(4)
    mask = (0, 0, W, H) if a[0] & 0x80 else (a[0] * 16, a[1] * 16, min((a[2] + 1) * 16, W), min((a[3] + 1) * 16, H))
    return pic, solid, tuple(int(v) for v in mask)


def empty_colour(pic):
    """The colour of most one-coloured 16 x 16 cells (None: the map has next to none, one scenery)."""
    H, W = pic.shape[:2]
    c = pic.reshape(H // 16, 16, W // 16, 16, 3).transpose(0, 2, 1, 3, 4).reshape(-1, 256, 3)
    flat = c[(c == c[:, :1]).all((1, 2)), 0]
    if len(flat) < 12:
        return None
    v, n = np.unique(flat, axis=0, return_counts=True)
    return v[n.argmax()] if n.max() >= 12 else None


def pieces(own, others):
    """`own` (cells) as rectangles that hold no cell of `others`: its box when it can be."""
    out, left = [], own.copy()
    while left.any():
        ys, xs = np.nonzero(left)
        x0, y0, x1, y1 = xs.min(), ys.min(), xs.max() + 1, ys.max() + 1
        if others[y0:y1, x0:x1].any():                      # the largest free one from its first cell
            y0, x0 = ys[0], xs[ys == ys[0]].min()
            best = None
            for up in range(x0, -1, -1):
                if others[y0, up]:
                    break
                w = own.shape[1]
                for y in range(y0, own.shape[0]):
                    r = np.nonzero(others[y, up:w])[0]
                    w = up + (r[0] if len(r) else w - up)
                    if w <= x0:
                        break
                    n = left[y0:y + 1, up:w].sum()
                    if best is None or n > best[0]:
                        best = (n, up, y0, w, y + 1)
            q = left[best[2]:best[4], best[1]:best[3]]
            ys, xs = np.nonzero(q)
            x0, y0, x1, y1 = best[1] + xs.min(), best[2] + ys.min(), best[1] + xs.max() + 1, best[2] + ys.max() + 1
        out.append((int(x0), int(y0), int(x1), int(y1)))
        left[y0:y1, x0:x1] = False
    return out


def shown(rooms, goes, cx, cy):
    """field_wide_rooms.c roomsShown, for a larger picture: the rooms drawn, as bits."""
    deep = [max(0, max(min(min(x1 * 8, cx + VIEW_W) - max(x0 * 8, cx), min(y1 * 8, cy + 1 + VIEW_H) - max(y0 * 8, cy + 1))
                       for x0, y0, x1, y1 in room)) for room in rooms]
    on = 0
    for k, room in enumerate(rooms):
        size = min(max(p[2] for p in room) - min(p[0] for p in room), max(p[3] for p in room) - min(p[1] for p in room)) * 8
        if max(deep) and deep[k] >= min(ENTERED, size, max(deep)):
            on |= goes[k]
    return on or -1


def derive(loc):
    """None: nothing of another room comes near the picture. Else (rooms as lists of rectangles, what each goes with as
    bits, the empty cell), and the notes for the census."""
    if loc in COPIES:
        rects, cell = COPIES[loc]
        return [[r] for r in rects], [1 << i for i in range(len(rects))], cell, []
    if loc in ONE_PLACE:
        return None
    pic, solid, m = dump(loc)
    empty = empty_colour(pic)
    if empty is None:
        return None
    H, W = pic.shape[:2]
    px = (pic != empty).any(2)
    cells = px.reshape(H // 8, 8, W // 8, 8).any((1, 3))
    lab, n = label(cells, TOUCH)
    at = np.repeat(np.repeat(lab, 8, 0), 8, 1) * px
    box = boxes(at)
    inside = [i for i, b in box.items() if b[0] < m[2] and b[2] > m[0] and b[1] < m[3] and b[3] > m[1]]
    # Where the lead can stand: passable, drawn (the empty colour is often passable too), inside the scroll mask.
    ground = ~solid & (px.reshape(H // 16, 16, W // 16, 16).mean((1, 3)) >= 0.75)
    ground[:m[1] // 16] = ground[m[3] // 16:] = ground[:, :m[0] // 16] = ground[:, m[2] // 16:] = False
    floor, regions = label(ground, SIDES)
    size = np.bincount(lab.ravel(), minlength=n + 1)
    seen, views = {}, {}
    for r in range(1, regions + 1):
        ys, xs = np.nonzero(floor == r)
        q = lab[np.repeat(np.repeat(floor == r, 2, 0), 2, 1)]
        walked = [i for i in inside if (q == i).sum() >= 4]  # (one floor through several groups: one room)
        for home in walked:
            seen.update({(home, a): SEEN for a in walked if a != home})
        for y, x in zip(ys, xs):
            for fy in (0, 8, 15):
                for fx in (0, 8, 15):
                    cam = (int(min(max(x * 16 + fx - 128, m[0]), max(m[0], m[2] - 256))),
                           int(min(max(y * 16 + fy - 136, m[1]), max(m[1], m[3] - 224))))
                    for home in walked:
                        views.setdefault(home, set()).add(cam)
    for home, cams in views.items():
        for cx, cy in cams:
            for a in inside:
                b = box[a]
                x0, y0, x1, y1 = max(b[0], cx), max(b[1], cy + 1), min(b[2], cx + VIEW_W), min(b[3], cy + 1 + VIEW_H)
                if a == home or min(x1 - x0, y1 - y0) <= seen.get((home, a), 0):
                    continue
                v = at[y0:y1, x0:x1] == a
                if v.any():
                    vy, vx = np.nonzero(v.any(1))[0], np.nonzero(v.any(0))[0]
                    seen[home, a] = max(seen.get((home, a), 0), int(min(vx[-1] - vx[0], vy[-1] - vy[0]) + 1))
    rooms = [pieces(lab == a, (lab > 0) & (lab != a)) for a in inside]
    goes = [1 << k | sum(1 << j for j, a in enumerate(inside)
                         if a != home and home in views and seen.get((home, a), 0) >= min(SEEN, box[a][2] - box[a][0], box[a][3] - box[a][1]))
            for k, home in enumerate(inside)]
    full = np.pad(cells.reshape(H // 16, 2, W // 16, 2).any((1, 3)), 1, constant_values=True)     # (the border counts as drawn)
    ys, xs = (v[:, None, None] for v in np.nonzero(full))
    gy, gx = np.mgrid[1:H // 16 + 1, 1:W // 16 + 1]
    far = ((gy - ys) ** 2 + (gx - xs) ** 2).min(0)          # the empty cell furthest from anything drawn
    ey, ex = np.unravel_index(far.argmax(), far.shape)
    notes, matters = [], False
    for home, cams in views.items():                        # the engine's own choice, from every place the lead can stand
        k = inside.index(home)
        for cx, cy in cams:
            on = shown(rooms, goes, cx, cy)
            if not on >> k & 1:
                notes.append('room %d not drawn at %d,%d' % (k, cx, cy))
            for j, a in enumerate(inside):
                b = box[a]
                if (on & ~goes[k]) >> j & 1:
                    notes.append('room %d drawn from room %d' % (j, k))
                matters |= not on >> j & 1 and bool(max(b[0], m[0]) < min(cx + VIEW_W + REACH, m[2]) and
                                                    min(b[2], m[2]) > max(cx - REACH, m[0]) and b[1] < cy + 225 + LINES and b[3] > cy - LINES)
    if not matters:                                         # (no picture meets what is left out)
        return None
    return rooms, goes, (int(ex), int(ey)), sorted(set(notes))


def text(found):
    """The table's C lines: the locations with one map (and mask) share a row."""
    groups = {}
    for loc, (rooms, goes, cell, _) in sorted(found.items()):
        groups.setdefault((tuple(tuple(r) for r in rooms), tuple(goes), cell), []).append(loc)
    a, b = [], []
    first = 0
    for (rooms, goes, cell), locs in groups.items():
        row = []
        for k, (room, g) in enumerate(zip(rooms, goes)):
            row += ['{%d,%d,%d,%d, %d, 0x%X}' % (r + (k, g)) for r in room]
        a.append('  // ' + ' '.join('%03X' % l for l in locs))
        line = ' '
        for r in row:
            if len(line) + len(r) > 116:
                a.append(line)
                line = ' '
            line += ' ' + r + ','
        a.append(line)
        for l in locs:
            b.append('{ 0x%03X, %d, %d, %d, %d }' % (l, first, len(row), cell[0], cell[1]))
        first += len(row)
    out = ['static const RoomPiece kPieces[] = {'] + a + ['};', 'static const RoomMap kMaps[] = {']
    for i in range(0, len(b), 4):
        out.append('  ' + ', '.join(b[i:i + 4]) + ',')
    return '\n'.join(out + ['};']) + '\n'


MARKS = re.compile(r'(?s)(// \[wide_rooms\.py\n)(.*?)(// wide_rooms\.py\]\n)')


def table():
    with open(TABLE, encoding='utf-8', newline='') as f:
        return f.read().replace('\r\n', '\n')


# (a location, where the lead is put, the options, what the picture then shows): the neighbour it meets is left out.
SCENES = [(0x048, (560, 500), 'widescreen=16:9\nsteam_margins=0\nfill_bottom_lines=1\n', 'the sides'),
          (0x129, (784, 440), 'widescreen=off\nfill_bottom_lines=1\n', 'the bottom lines')]


def pictures():
    """Belthasar's own pictures: every cell of a room left out shows the map's empty colour, and the room it is in is drawn."""
    import tempfile
    import numpy as np
    t = MARKS.search(table()).group(2)
    pieces = [tuple(int(v, 0) for v in m) for m in re.findall(r'\{(\d+),(\d+),(\d+),(\d+), (\d+), (0x[0-9A-F]+)\}', t)]
    maps = {int(a, 16): (int(b), int(c)) for a, b, c in re.findall(r'\{ 0x([0-9A-F]{3}), (\d+), (\d+),', t)}
    for loc, (x, y), options, what in SCENES:
        with tempfile.TemporaryDirectory(prefix='wide_rooms_') as tmp:
            ini, out = os.path.join(tmp, 's.ini'), os.path.join(tmp, 'w')
            with open(ini, 'w') as f:
                f.write('[video]\nvsync=0\ninterpolation=0\n' + options)
            env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', CT_SETTINGS=ini, CT_CAMINFO='1',
                       CT_SRAM=os.path.join(tmp, 's.srm'), CT_SRAM_FRESH='1', CT_WIDESHOTS=out, CT_WIDESHOTS_EVERY='60',
                       CT_WIDESHOTS_FROM='60', CT_OVERLAY_SHOT=os.path.join(tmp, 'e.bmp') + '@130:9')
            r = subprocess.run([FIELD, '--assets', 'ct_assets.dat', '--scene', str(loc), '--at', str(x), str(y), '--walkscript', '.:140'],
                               cwd=ROOT, env=env, capture_output=True, text=True, errors='replace', timeout=60)
            d = open(out + '_f120.raw', 'rb').read()
        camx, camy = map(int, re.findall(r'CAMINFO W=.* camx=(-?\d+) camy=(-?\d+)', r.stderr)[-1])
        w, h = (int(v) for v in np.frombuffer(d[:8], np.uint32))
        im = np.frombuffer(d[8:8 + w * h * 3], np.uint8).reshape(h, w, 3)
        first, n = maps[loc]
        rooms, goes = {}, {}
        for q in pieces[first:first + n]:
            rooms.setdefault(q[4], []).append(q[:4])
            goes[q[4]] = q[5]
        on = shown([rooms[k] for k in sorted(rooms)], [goes[k] for k in sorted(goes)], camx, camy)
        part = {True: [], False: []}
        for k in rooms:
            for x0, y0, x1, y1 in rooms[k]:
                ys = slice(max(0, y0 * 8 - camy), max(0, y1 * 8 - camy - 1))      # (map row camy + 1 is the picture's first, or its second)
                xs = slice(max(0, x0 * 8 - camx + (w - VIEW_W) // 2), max(0, x1 * 8 - camx + (w - VIEW_W) // 2))
                part[bool(on >> k & 1)].append(im[ys, xs].reshape(-1, 3))
        away, here = np.concatenate(part[False]), np.concatenate(part[True])
        empty = away[0] if len(away) else np.zeros(3)
        print('wide-rooms: %03X, %s: %d px of the other rooms, %d drawn; %s' % (loc, what, len(away), (away != empty).any(1).sum(),
              'its own room is there' if (here != empty).any(1).mean() > 0.3 else 'ITS OWN ROOM IS NOT THERE'))


def main():
    mode = sys.argv[1] if len(sys.argv) > 1 else 'check'
    if mode == 'check':
        if not (os.path.exists(ROM) and os.path.exists(os.path.join(ROOT, 'ct_assets.dat'))):
            print('wide-rooms: SKIP (no ROM)')
            return
        now = MARKS.search(table()).group(2)
        locs = [int(x, 16) for x in re.findall(r'\{ 0x([0-9A-F]{3}), \d+, \d+, \d+, \d+ \}', now)]
        if '--plant' in sys.argv:
            now = now.replace('{', '{ ', 1).replace(', 0x1}', ', 0x3}', 1)
        found = {l: derive(l) for l in locs}
        gone = [l for l, v in found.items() if not v]
        good = not gone and text(found) == now
        print('wide-rooms: %s (%d locations, %d rectangles)' % ('the table is what the maps give' if good else 'THE TABLE DIFFERS from the maps',
                                                                len(locs), now.count('0x') - len(locs)))
        return
    if mode == 'pictures':
        pictures()
        return
    if mode == 'show':
        from PIL import Image, ImageDraw
        loc = int(sys.argv[2], 16)
        im = Image.fromarray(dump(loc)[0])
        d = ImageDraw.Draw(im)
        for k, room in enumerate((derive(loc) or ([],))[0]):
            for x0, y0, x1, y1 in room:
                d.rectangle((x0 * 8, y0 * 8, x1 * 8 - 1, y1 * 8 - 1), outline=((255, 80, 80), (80, 255, 80), (90, 140, 255), (255, 255, 0), (0, 255, 255))[k % 5])
                d.text((x0 * 8 + 3, y0 * 8 + 2), str(k), fill=(255, 255, 255))
        im.save(sys.argv[3])
        return
    found = {}
    for loc in range(0x1F0):
        v = derive(loc)
        if v:
            found[loc] = v
            print('%03X: %d rooms, %d rectangles, empty cell %s; %s' % (loc, len(v[0]), sum(map(len, v[0])), v[2], '; '.join(v[3][:6]) or 'as derived'), flush=True)
    print('wide-rooms: %d locations' % len(found))
    if mode == 'write':
        src = MARKS.sub(lambda m: m.group(1) + text(found) + m.group(3), table())
        with open(TABLE, 'w', encoding='utf-8', newline='\n') as f:
            f.write(src)


if __name__ == '__main__':
    main()
