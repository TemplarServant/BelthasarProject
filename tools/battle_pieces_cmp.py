#!/usr/bin/env python3
r"""The fight's sprite pieces against the OAM the port builds, drawn through the port's OBJ VRAM and CGRAM -- a check.

    python tools/battle_pieces_cmp.py [case ...|attract] [-v]     # cases: tools/battle_oam_cmp.py's (default: all + attract)

Step 2 of disasm/notes/battle_oam_build.md (sec. 7): before a piece takes its pixels from the ROM's source (name -> the
port's OBJ VRAM image, attribute -> the shipped CGRAM row, position / flips / size from the built OAM), measure that the
two paint the same thing. Belthasar with CT_BATTLE_PIECESCMP=1 (src/app/field_bpieces_cmp.c) prints, for every fight
picture, the sprite layer of the recorded pieces against the layer the built OAM (battle_oam.c on the compose's copy,
as the NMI shipped it; entries 0-3 from the host's bracket / hand latch) paints -- each class ALONE on both sides (the
pieces the painter drew for it, the entries the builder laid for it), no BG, no priority, no line limits.

Prints per fight and class

    battle-pieces: <case>: <class>: <k>/<n> pictures identical; px differ <d> (coverage <c>, index <i>, colour <p>);
                   pieces <np> (<r> not on their palette's shipped CGRAM row), entries <ne>

Since the source switch (step 3, sec. 8: src/app/field_bpieces_oam.c) the picture draws the pieces with their OAM entries'
tiles and colours; the class lines above still lay the PAINTER's pieces (as recorded: the list's order, the fallback)
against the OAM, and one more line per fight grades the pieces the picture draws:

    battle-pieces: <case>: the picture: <n> pictures, <d> differing from the OAM layer; pieces from the OAM <s>,
                   left the painter's <k>

-v adds the first differing pictures of each class.

    python tools/battle_pieces_cmp.py --oracle <case|attract-fight-N> <b,b,...>

lays three sprite layers of those pictures side by side, class by class: P the pieces the picture draws, O the port's built OAM through
the port's VRAM and CGRAM, and C the cartridge's own OAM through ITS VRAM and CGRAM (`ct.exe --peek` with PEEK_SHOTS at
the cartridge frame whose shipped OAM entries 4-127 equal the port's image; the port's entry tags name the classes, the
two OAMs being equal). It prints, per picture and class, P vs C and O vs C (px differing), and where O is not C, how
many of the class's entries name a tile whose 32 bytes differ between the two VRAMs and whether its CGRAM row differs:

    battle-pieces-oracle: <case> b<N> (cartridge f<M>): <class>: pieces-vs-cart <d1> px, oam-vs-cart <d2> px
                          (tiles differing <t>/<n> entries, cgram rows differing <r>)
(CT_PIECES_ORACLE=<exe> runs another copy of the oracle.) The fights are tools/battle_oam_cmp.py's: the GATO cases (its port
runner, the same pokes and drives) and the attract's three (--scene 433). No oracle runs: both layers are the port's.
"""
import os
import re
import struct
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import battle_ab as ab  # noqa: E402
import battle_oam_cmp as oc  # noqa: E402

ROOT = ab.ROOT
OUT = os.path.join(ROOT, 'build', '_battle_pieces')
LINE = re.compile(r'(\w+)=(\d+)/(\d+):c(\d+),i(\d+),p(\d+),r(\d+),n(\d+)/(\d+),m([0-9A-F]+)')
DISSOLVE = re.compile(r'dissolve=r(\d+),n(\d+),m([0-9A-F]+)')
ORDER = ['pc', 'enemy', 'icon', 'fx', 'popup', 'shadow', 'trail', 'cloud', 'bracket', 'hand']


def env_base(tag):
    return dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', CT_AUDIO_LOCKSTEP='1',
                CT_BATTLE_PIECESCMP='1', CT_SHOTS=os.path.join(OUT, tag + '_p'))


def seed_vram():
    """The cartridge's VRAM at the GATO state's first frame (as tools/battle_ab.py vram=True): a WRAM seed carries no
    VRAM, and without one the port keeps no OBJ VRAM image (fight_obj_vram.c g_bObjVramOn: g_fieldVramReal = 0)."""
    sv = os.path.join(OUT, 'seed_' + os.path.basename(ab.STATE) + '.raw')
    if not os.path.exists(sv + '.vram'):
        ct = os.environ.get('CT_PIECES_ORACLE') or os.path.join(ROOT, ab.BUILD, 'ct.exe')
        subprocess.run([ct, '--peek', ab.STATE, sv, '--btnscript', '0:1'], env=dict(os.environ, **ab.RULE), cwd=ROOT,
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    return {'CT_SEED_VRAM': os.path.abspath(sv + '.vram'), 'CT_SEED_VRAM_KNOWN': '1'}


SEED_VRAM = True   # -noseed: the GATO cases as tools/battle_oam_cmp.py runs them (no VRAM image)


def port_case(name):
    """(start, the case's printed lines): oc.port's run, with the check on (and the cartridge's VRAM seeded)."""
    pokes, drive, total = oc.CASES[name]
    pk = pokes()
    os.makedirs(OUT, exist_ok=True)
    w = bytearray(open(os.path.join(ROOT, ab.STATE), 'rb').read()[0x45:0x45 + 0x20000])
    for a, v in pk.items(): w[a] = v
    lw = os.path.join(OUT, name + '.lakewram')
    open(lw, 'wb').write(b'#lakewram\nRAM:131072:' + bytes(w))
    venv = seed_vram() if SEED_VRAM else {}
    start, out = 220, ''
    for _ in range(2):
        env = dict(env_base(name), **venv, CT_AUDIO_SEEDSTATE=ab.STATE, CT_BATTLE_SCRIPT_ABS='1',
                   CT_BATTLE_SCRIPT=ab.port_script(drive, start, total), CT_BATTLE_TRACE='1', CT_SHOTS_AT=str(total),
                   CT_SHOTS_EXIT='1')
        r = subprocess.run([os.path.join(ROOT, ab.BUILD, 'Belthasar.exe'), '--assets', 'ct_assets.dat', '--scene', '6',
                            '--loadwram', lw, '--walkscript', 'a:8'], env=env, capture_output=True, text=True,
                           errors='replace', cwd=ROOT)
        out = r.stdout
        m = re.search(r'battlephase: begins at field f(\d+)', r.stderr)
        if not m or int(m.group(1)) == start: break
        start = int(m.group(1))
    try: os.remove(lw)
    except OSError: pass
    f = fights(out)
    return start, (f[0] if f else [])


def port_attract_raw():
    os.makedirs(OUT, exist_ok=True)
    env = dict(env_base('attract'), CT_SHOTS_AT=str(oc.ATTRACT_PORT), CT_SHOTS_EXIT='1')
    r = subprocess.run([os.path.join(ROOT, ab.BUILD, 'Belthasar.exe'), '--assets', 'ct_assets.dat', '--scene', '433'],
                       env=env, capture_output=True, text=True, errors='replace', cwd=ROOT)
    return r.stdout


def port_attract():
    return [f for f in fights(port_attract_raw()) if len(f) > 4]


def fight_index(text, k):
    """The C side's fight count (every backward step of the battle frame) of the k-th real fight (more than 4 pictures)."""
    sizes, cur, prev = [], 0, None
    for l in text.splitlines():
        if not l.startswith('piecescmp') or ' none ' in l: continue
        b = int(l.split()[1][1:])
        if prev is not None and b < prev: sizes.append(cur); cur = 0
        prev = b; cur += 1
    sizes.append(cur)
    real = [i for i, s in enumerate(sizes) if s > 4]
    return real[k]


def fights(text):
    """[[line, ...] per fight]: one line per battle frame (a picture shown again after the fight's last is dropped)."""
    out, prev, seen = [], None, set()
    for l in text.splitlines():
        if not l.startswith('piecescmp') or ' none ' in l: continue
        b = int(l.split()[1][1:])
        if prev is None or b < prev:
            out.append([]); seen = set()
        prev = b
        if b in seen: continue
        seen.add(b); out[-1].append(l)
    return out


def grade(label, lines, verbose=False):
    tot, same, frames, first, pm, dis = {}, {}, {}, {}, {}, [0, 0, 0, 0]
    for l in lines:
        m = DISSOLVE.search(l)
        if m:
            dis[0] += 1; dis[1] += int(m.group(2)); dis[2] += int(m.group(1)); dis[3] |= int(m.group(3), 16)
        for m in LINE.finditer(l):
            c = m.group(1); v = list(map(int, m.groups()[1:9])); pm[c] = pm.get(c, 0) | int(m.group(10), 16)
            t = tot.setdefault(c, [0] * 8)
            for i in range(8): t[i] += v[i]
            frames[c] = frames.get(c, 0) + 1
            if v[0] == 0: same[c] = same.get(c, 0) + 1
            elif c not in first: first[c] = []
            if v[0] and len(first[c]) < 4: first[c].append(l.split()[1] + ' ' + m.group(0))
    noimg = sum(1 for l in lines if ' vram none ' in l)
    nd = sum(1 for l in lines if int(l.split(' diff ')[1].split()[0]))
    rows = ['battle-pieces: %s: %d pictures, %d with the whole layer differing; OBJ VRAM image %s' % (
        label, len(lines), nd, 'on' if not noimg else 'OFF on %d' % noimg)]
    # the pieces the picture draws (since the source switch, src/app/field_bpieces_oam.c): against the same OAM layer
    drawn = [l for l in lines if ' drawn ' in l]
    if drawn:
        dd = sum(1 for l in drawn if int(l.split(' drawn ')[1].split()[0]))
        sw = sum(int(l.split(' from-oam ')[1].split()[0]) for l in drawn)
        kp = sum(int(l.split(' kept ')[1].split()[0]) for l in drawn)
        rows.append('battle-pieces: %s: the picture: %d pictures, %d differing from the OAM layer; pieces from the OAM %d, '
                    "left the painter's %d" % (label, len(drawn), dd, sw, kp))
    for c in sorted(tot, key=lambda k: ORDER.index(k) if k in ORDER else 99):
        t = tot[c]
        rows.append('battle-pieces: %s: %s: %d/%d pictures identical; px differ %d (coverage %d, index %d, colour %d); '
                    'pieces %d (%d not on their palette\'s shipped CGRAM row; palettes %s), entries %d' % (
                        label, c, same.get(c, 0), frames[c], t[0], t[2], t[3], t[4], t[6], t[5],
                        ''.join(str(p) for p in range(8) if pm.get(c, 0) >> p & 1) or '-', t[7]))
        if c == 'enemy' and dis[0]:
            rows.append('battle-pieces: %s: dissolve (in enemy): %d pictures, pieces %d (%d not on their palette\'s shipped '
                        'CGRAM row; palettes %s)' % (label, dis[0], dis[1], dis[2],
                                                     ''.join(str(p) for p in range(8) if dis[3] >> p & 1)))
        if verbose:
            rows += ['    ' + x for x in first.get(c, [])]
    return rows


# ---- the cartridge's side (--oracle) ----
ATTRACT_LAG = (1739, 4424, 7201)   # tools/battle_oam_cmp.py attract's votes: port b laid at cartridge f = b + lag


def bpc_read(path):
    d = open(path, 'rb').read()
    assert d[:4] == b'BPC1'
    o = 4
    img = d[o:o + 0x220]; o += 0x220
    tags = d[o:o + 128]; o += 128
    menu = [d[o + 5 * k:o + 5 * k + 5] for k in range(4)]; o += 20
    vram = d[o:o + 0x4000]; o += 0x4000
    cg = d[o:o + 512]; o += 512
    n = struct.unpack('<i', d[o:o + 4])[0]; o += 4
    pieces = []
    for _ in range(n):
        h = d[o:o + 9]; o += 9
        px = d[o:o + 256]; o += 256
        rgb = d[o:o + 48]; o += 48
        x = struct.unpack('<h', h[1:3])[0]; y = struct.unpack('<h', h[3:5])[0]
        pieces.append((h[0], x, y, h[5], px, rgb))
    return img, tags, menu, vram, cg, pieces


CLS = ['none', 'pc', 'enemy', 'dissolve', 'icon', 'fx', 'popup', 'shadow', 'trail', 'cloud', 'bracket', 'hand']


def tag_cls(t):
    k = t & 15
    return {1: 'pc' if (t >> 4) < 3 else 'enemy', 2: 'popup', 3: 'icon', 4: 'fx', 5: 'shadow', 6: 'trail', 7: 'cloud'}.get(k, 'none')


def rgb555(w):
    r, g, b = w & 31, (w >> 5) & 31, (w >> 10) & 31
    return ((r << 3) | (r >> 2), (g << 3) | (g >> 2), (b << 3) | (b >> 2))


def tile_word(n):
    return ((0x1000 if n & 0x100 else 0) + (n & 0xFF) * 16)


def obj_pix(vram, n, x, y):
    base = tile_word(n)
    a = (base + y) * 2; b = (base + 8 + y) * 2
    p0, p1, p2, p3 = vram[a], vram[a + 1], vram[b], vram[b + 1]
    bit = 7 - x
    return ((p0 >> bit) & 1) | (((p1 >> bit) & 1) << 1) | (((p2 >> bit) & 1) << 2) | (((p3 >> bit) & 1) << 3)


def entries(img, tags, menu):
    """[(cls, x, y, name9, attr, size)], entry 127 first (painted first)."""
    out = []
    for e in range(127, -1, -1):
        if e < 4:
            r = menu[e]
            if not r[0]: continue
            out.append(('hand' if r[0] == 2 else 'bracket', r[1], r[2], r[3] | ((r[4] & 1) << 8), r[4], 16))
            continue
        hb = (img[0x200 + (e >> 2)] >> (2 * (e & 3))) & 3
        x = img[4 * e] | ((hb & 1) << 8)
        if x >= 256: x -= 512
        a = img[4 * e + 3]
        out.append((tag_cls(tags[e]), x, img[4 * e + 1], img[4 * e + 2] | ((a & 1) << 8), a, 16 if hb & 2 else 8))
    return out


def layer_oam(ents, vram, cg, only):
    L = {}
    for cls, x, y, name, attr, size in ents:
        if cls != only: continue
        pal, hf, vf = (attr >> 1) & 7, (attr >> 6) & 1, (attr >> 7) & 1
        for dy in range(size):
            row = (y + dy) & 0xFF
            if row >= 224: continue
            sy = size - 1 - dy if vf else dy
            for dx in range(size):
                col = x + dx
                if col < 0 or col >= 256: continue
                sx = size - 1 - dx if hf else dx
                n = (name & 0x100) | ((((name >> 4) + (sy >> 3)) & 15) << 4) | ((name + (sx >> 3)) & 15)
                v = obj_pix(vram, n, sx & 7, sy & 7)
                if not v: continue
                c = 0x100 + (pal * 16 + v) * 2
                L[(col, row)] = rgb555(cg[c] | (cg[c + 1] << 8))
    return L


def layer_pieces(pieces, only):
    L = {}
    for cls, x, y, size, px, rgb in pieces:
        c = CLS[cls] if cls < len(CLS) else 'none'
        if c == 'dissolve': c = 'enemy'
        if c != only: continue
        for dy in range(size):
            for dx in range(size):
                v = px[dy * 16 + dx]
                X, Y = x + dx, y + dy
                if not v or X < 0 or X >= 256 or Y < 0 or Y >= 224: continue
                L[(X, Y)] = tuple(rgb[3 * v:3 * v + 3])
    return L


def ldiff(a, b):
    return sum(1 for k in set(a) | set(b) if a.get(k) != b.get(k))


def oracle_shots(state, script, frames, env, prefix):
    ct = os.environ.get('CT_PIECES_ORACLE') or os.path.join(ROOT, ab.BUILD, 'ct.exe')
    e = dict(env, PEEK_SHOTS=prefix, PEEK_SHOTS_AT=','.join(map(str, sorted(frames))), PEEK_SHOTS_SIDECARS='1')
    last = max(frames)
    from ctlib import peekshots
    subprocess.run([ct, '--peek', state, prefix + '_end.raw', '--btnscript', peekshots.cut(script, last)], cwd=ROOT, env=e,
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    return {f: '%s_f%d.raw' % (prefix, f) for f in frames}


def same_oam(a, b):
    for e in range(4, 128):
        ea, eb = oc.entry(a, e), oc.entry(b, e)
        if ea['Y'] == 0xF0 and eb['Y'] == 0xF0: continue
        if ea != eb: return False
    return True


def oracle(label, bs):
    os.makedirs(OUT, exist_ok=True)
    pre = os.path.join(OUT, 'or_' + label)
    os.environ['CT_BATTLE_PIECESCMP_DUMP'] = pre
    os.environ['CT_BATTLE_PIECESCMP_AT'] = ','.join(map(str, bs))
    if label.startswith('attract-fight-'):
        k = int(label.rsplit('-', 1)[1])
        lines = port_attract_raw()
        fight = fight_index(lines, k)
        state, script, env, base = oc.ATTRACT_STATE, '0:%d' % (max(bs) + ATTRACT_LAG[k] + 4), dict(os.environ, CT_ORACLE_LOGICAL='1'), ATTRACT_LAG[k]
    else:
        pokes, drive, total = oc.CASES[label]
        pk = pokes()
        start, _ = port_case(label)
        fight = 0
        state, script = ab.STATE, ab.oracle_input(drive, total)
        env = dict(os.environ, **ab.RULE, PEEK_POKE=','.join('%X=%02X' % (a, v) for a, v in sorted(pk.items())))
        base = start
    want = sorted({base + b + d for b in bs for d in (-2, -1, 0, 1, 2)})
    shots = oracle_shots(state, script, want, env, pre + '_cart')
    for b in bs:
        path = '%s_%d_b%d.bpc' % (pre, fight, b)
        if not os.path.exists(path):
            print('battle-pieces-oracle: %s b%d: no port dump' % (label, b)); continue
        img, tags, menu, pv, pcg, pieces = bpc_read(path)
        hit = None
        for d in (1, 0, 2, -1, -2):
            sp = shots.get(base + b + d)
            if sp and os.path.exists(sp + '.oam') and same_oam(open(sp + '.oam', 'rb').read()[:544], img):
                hit = base + b + d; break
        if hit is None:
            print('battle-pieces-oracle: %s b%d: no cartridge frame near f%d ships the same OAM' % (label, b, base + b)); continue
        co = open(shots[hit] + '.oam', 'rb').read()
        cv = open(shots[hit] + '.vram', 'rb').read()
        ccg = co[1056:1056 + 512]
        cimg = co[:544]
        ents_p = entries(img, tags, menu)
        # the cartridge's own entries 0-3 (C1's), the rest as the port's image (equal: same_oam)
        cmenu = []
        for e in range(4):
            x, y, n, a = cimg[4 * e:4 * e + 4]
            cmenu.append(bytes([menu[e][0], x, y, n, a]) if menu[e][0] else bytes(5))
        ents_c = entries(cimg[:0x220], tags, cmenu)
        for c in ORDER:
            P = layer_pieces(pieces, c)
            if not P and not any(e[0] == c for e in ents_p): continue
            O = layer_oam(ents_p, pv, pcg, c)
            C = layer_oam(ents_c, cv, ccg, c)
            nt = sum(1 for e in ents_c if e[0] == c)
            td = 0; rows = set()
            for e in ents_c:
                if e[0] != c: continue
                name, size = e[3], e[5]
                subs = [name] if size == 8 else [(name & 0x100) | ((((name >> 4) + j) & 15) << 4) | ((name + i) & 15) for j in (0, 1) for i in (0, 1)]
                if any(pv[tile_word(n) * 2:tile_word(n) * 2 + 32] != cv[tile_word(n) * 2:tile_word(n) * 2 + 32] for n in subs): td += 1
                pal = (e[4] >> 1) & 7
                for v in range(1, 16):
                    o = 0x100 + pal * 32 + v * 2
                    if pcg[o:o + 2] != ccg[o:o + 2]: rows.add('%d.%d' % (pal, v))
            print('battle-pieces-oracle: %s b%d (cartridge f%d): %s: pieces-vs-cart %d px, oam-vs-cart %d px, pieces %d px, '
                  'cart %d px (tiles differing %d/%d entries, cgram colours differing %s)' % (
                      label, b, hit, c, ldiff(P, C), ldiff(O, C), len(P), len(C), td, nt,
                      ','.join(sorted(rows)) or 'none'), flush=True)
    for v in ([] if os.environ.get('BATTLE_PIECES_KEEP') else shots.values()):
        for ext in ('', '.wram', '.vram', '.oam'):
            try: os.remove(v + ext)
            except OSError: pass
    return 0


def main():
    args = sys.argv[1:]
    global SEED_VRAM
    if '-noseed' in args: SEED_VRAM = False
    if '--oracle' in args:
        i = args.index('--oracle')
        return oracle(args[i + 1], [int(x) for x in args[i + 2].split(',')])
    verbose = '-v' in args
    names = [a for a in args if a in oc.CASES or a == 'attract'] or list(oc.CASES) + ['attract']
    for n in names:
        if n == 'attract':
            for i, f in enumerate(port_attract()):
                for r in grade('attract-fight-%d' % i, f, verbose): print(r, flush=True)
            continue
        f = port_case(n)[1]
        if not f:
            print('battle-pieces: %s: no fight picture printed' % n, flush=True)
            continue
        for r in grade(n, f, verbose): print(r, flush=True)
    return 0


if __name__ == '__main__':
    sys.exit(main())
