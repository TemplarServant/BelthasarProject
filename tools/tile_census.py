#!/usr/bin/env python3
"""The map's art over the 512 locations, from the ROM alone (disasm/notes/field_tile_ids.md).

    python tools/tile_census.py [--mask] [--json FILE]
    python tools/tile_census.py --list              one line a location: its tileset, packets, assemblies, palette and map

For each location's maps as the ROM ships them (no script run, no animation step): which characters (8x8) and which metatiles
(16x16) its cells show, where each comes from, how many are distinct -- by the resource that holds them and by what they look
like -- and how often each is met again. "Look" is the colour numbers and the palette row, not the colours. Nothing of the
ROM is printed but counts. Many locations are parts of one map: the whole map counts for each, or, with --mask, BG1 and BG2
inside the location's camera box alone (header bytes 10-13; near enough for a BG2 that scrolls at its own pace).
"""
import collections
import json
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
sys.path.insert(0, os.path.join(ROOT, 'assets'))
from ctlib import rom as romlib                                     # noqa: E402
from lz import lz_decompress                                        # noqa: E402
import maps as M                                                    # noqa: E402
from sprites import get_entries_3byte                               # noqa: E402

CACHE = {}


def packet(rom, ptrs, i):
    k = (id(ptrs), i)
    if k not in CACHE:
        CACHE[k] = lz_decompress(rom, ptrs[i]) if i < len(ptrs) and ptrs[i] else b''
    return CACHE[k]


def flipped(ch, bpp, fx, fy):
    """A character's look with its flips applied, as rows of colour numbers."""
    k = (ch, bpp, fx, fy)
    if k not in CACHE:
        rows = []
        for y in range(8):
            v = [0] * 8
            for p in range(bpp):
                b = ch[(p >> 1) * 16 + y * 2 + (p & 1)]
                for x in range(8):
                    v[x] |= ((b >> (7 - x)) & 1) << p
            rows.append(bytes(v[::-1] if fx else v))
        CACHE[k] = b''.join(rows[::-1] if fy else rows)
    return CACHE[k]


def main():
    rom = romlib.load(os.environ.get('CT_ROM') or os.path.join(ROOT, 'Chrono_Trigger_USA_SNES.sfc'))
    gfx, asm = get_entries_3byte(rom, M.TS_PTRS, 204), get_entries_3byte(rom, M.ASM_PTRS, 64)
    asm3, mapp = get_entries_3byte(rom, M.ASM3_PTRS, 19), get_entries_3byte(rom, M.MAP_PTRS, 202)
    if '--list' in sys.argv:
        print('loc  BG1+BG2: tileset (= assembly) packets 0-5 | animated 6, 7   BG3: packet (= assembly)   palette   map')
        for loc in range(512):
            h = rom[M.SCENE_HDR + loc * 14: M.SCENE_HDR + loc * 14 + 14]
            sl = ['--' if x == 0xFF else '%02X' % x for x in rom[M.SCENE_TS + h[1] * 8: M.SCENE_TS + h[1] * 8 + 8]]
            print('%03X  %s   %s   %02X   %03X' % (loc, 'none' + ' ' * 25 if h[1] == 0xFF else '%02X: %s | %s' % (
                h[1], ' '.join(sl[:6]), ' '.join(sl[6:])), '--' if h[2] == 0xFF else '%02X' % h[2], h[3], h[4] | h[5] << 8))
        return
    S = {}                                                          # per family: BG1 + BG2, BG3
    for fam in ('bg12', 'bg3'):
        S[fam] = {k: collections.defaultdict(set) for k in (
            'char', 'charlook', 'meta', 'metalook', 'charpal', 'metapal', 'charinmeta')}
        S[fam].update(cells=0, metacells=0, blank=0, animcells=0, missing=0, low=0, mixed=set(), whole=set(), square=set(), use=collections.Counter(), locs=0)
    sets, bg3sets, palsof = collections.defaultdict(set), collections.defaultdict(set), collections.defaultdict(set)
    animated, animframes = set(), set()
    mask, mapsof = '--mask' in sys.argv, collections.defaultdict(set)
    for loc in range(512):
        h = rom[M.SCENE_HDR + loc * 14: M.SCENE_HDR + loc * 14 + 14]
        ts, ts3, pal, mi = h[1], h[2], h[3], h[4] | (h[5] << 8)
        if mi >= len(mapp):
            continue
        slots = rom[M.SCENE_TS + ts * 8: M.SCENE_TS + ts * 8 + 8]
        if ts != 0xFF:
            sets[ts].add(loc)
            palsof[ts].add(pal)
        mapsof[mi].add(loc)
        md = packet(rom, mapp, mi)
        size, bits = md[0], md[1]
        dim = [(((v >> s) & 3) * 16 + 16) for v, s in ((size, 0), (size, 2), (size, 4), (size, 6), (bits, 0), (bits, 2))]
        w1, h1, w2, h2, w3, h3 = dim
        p, has3 = 6, bool(bits & 0x80)
        l1 = list(md[p:p + w1 * h1]); p += w1 * h1
        l2 = list(md[p:p + w2 * h2]); p += w2 * h2
        l3 = list(md[p:p + w3 * h3]) if has3 else []
        p += w3 * h3 if has3 else 0
        sw, sh = max(w1, w2), max(h1, h2)
        a1, a2 = M.parse_props(md, p, sw * sh)
        l1 = [t | 256 if a1[(i // w1) * sw + i % w1] else t for i, t in enumerate(l1)]
        l2 = [t | 256 if a2[(i // w2) * sw + i % w2] else t for i, t in enumerate(l2)]
        if mask and h[10] != 0x80:
            inside = [h[10] <= x <= h[12] and h[11] <= y <= h[13] for y in range(64) for x in range(64)]
            l1 = [t for i, t in enumerate(l1) if inside[i // w1 * 64 + i % w1]]
            l2 = [t for i, t in enumerate(l2) if inside[i // w2 * 64 + i % w2]]
        anim = {}                                                   # characters FD/E022 replaces, and with what
        for dest, srcs, _ in M.parse_chip_anims(M.chip_anim_data(rom, ts)) if ts < 64 else []:
            for k in range(4):
                anim[dest + k] = [s + k for s in srcs]
        for fam, layers in (('bg12', (l1, l2)), ('bg3', (l3,))):
            st = S[fam]
            if (not has3 or ts3 == 0xFF) if fam == 'bg3' else ts == 0xFF:   # no tileset: C0/0960, C0/6DCF leave VRAM as it was
                continue
            st['locs'] += 1
            if fam == 'bg3':
                bg3sets[ts3].add(loc)
            bpp, tb = (4, 32) if fam == 'bg12' else (2, 16)
            rec = packet(rom, asm, ts % 64) if fam == 'bg12' else packet(rom, asm3, ts3)
            for t, n in collections.Counter(t for tl in layers for t in tl).items():
                parts, look = [], []
                for c in range(4):
                    o = t * 8 + c * 2
                    v = rec[o] | (rec[o + 1] << 8) if o + 1 < len(rec) else 0
                    q = v & 0x3FF
                    if fam == 'bg12':
                        if q < 256:
                            parts.append(None); look.append(None); st['low'] += n; continue
                        q -= 256
                        pk, ix, cap = slots[q >> 7], q & 127, 124 if (q >> 7) == 5 else 128
                    else:
                        if q == 0:
                            parts.append(None); look.append(None); st['blank'] += n; continue
                        pk, ix, cap = ts3, q, 256
                    data = packet(rom, gfx, pk) if pk != 0xFF else b''
                    ch = bytes(data[ix * tb: ix * tb + tb])
                    if fam == 'bg12' and q in anim:
                        animated.add((ts, q)); st['animcells'] += n
                        for s in anim[q]:
                            animframes.add((slots[7], s - 128) if s >= 128 and slots[7] != 0xFF else (slots[6], s))
                        ident = ('anim', ts, q)
                        ch = ch if len(ch) == tb else bytes(tb)
                    elif len(ch) < tb or ix >= cap:
                        parts.append(None); look.append(None); st['missing'] += n; continue
                    else:
                        ident = (pk, ix)
                    if not any(ch) and ident[0] != 'anim':
                        parts.append(None); look.append(None); st['blank'] += n; continue
                    row = (v >> 10) & 7
                    lk = min(flipped(ch, bpp, a, b) for a in (0, 1) for b in (0, 1))
                    st['cells'] += n; st['use'][ident] += n
                    st['char'][ident].add(loc); st['charlook'][lk].add(loc); st['charpal'][ident].add((pal, row))
                    st['charinmeta'][ident].add((ts if fam == 'bg12' else ts3, t))
                    parts.append((ident, v & 0xC000, row)); look.append((flipped(ch, bpp, v & 0x4000, v & 0x8000), row))
                if not any(parts):
                    continue
                st['metacells'] += n
                mid = (ts if fam == 'bg12' else ts3, t)
                st['meta'][mid].add(loc); st['metalook'][tuple(look)].add(loc)
                st['metapal'][mid].add(pal)
                if all(parts) and all(x[0][0] != 'anim' for x in parts):   # do the four stand together on the packet's sheet?
                    st['whole'].add(mid)
                    if any(all(parts[c][0] == (parts[0][0][0], parts[0][0][1] + d[c]) and not (parts[c][1] ^ parts[0][1]) for c in range(4))
                           for d in ((0, 1, 16, 17), (0, -1, 16, 15), (0, 1, -16, -15), (0, -1, -16, -17))):
                        st['square'].add(mid)
                if len({x[0][0] for x in parts if x}) > 1:
                    st['mixed'].add(mid)

    def dist(d, name):
        v = sorted((len(x) for x in d.values()), reverse=True)
        one = sum(1 for x in v if x == 1)
        return '%-34s %6d distinct; locations each: median %d, most %d, in one only %d (%.0f%%)' % (
            name, len(v), v[len(v) // 2], v[0], one, 100.0 * one / len(v)) if v else name + ' none'
    out = {}
    for fam, name in (('bg12', 'BG1 + BG2'), ('bg3', 'BG3')):
        st = S[fam]
        print('== %s: %d locations, %d drawn 8x8 cells (%d animated), %d blank, %d of characters 0-255 (no packet), %d past their packet; %d drawn metatile cells' % (
            name, st['locs'], st['cells'], st['animcells'], st['blank'], st['low'], st['missing'], st['metacells']))
        print(dist(st['char'], 'character, by packet and place'))
        print(dist(st['charlook'], 'character, by look (any flip)'))
        print(dist(st['meta'], 'metatile, by tileset and number'))
        print(dist(st['metalook'], 'metatile, by look'))
        cm = sorted(len(x) for x in st['charinmeta'].values())
        cp = sorted(len({r for _, r in x}) for x in st['charpal'].values())
        pc = sorted(len(x) for x in st['charpal'].values())
        mp = sorted(len(x) for x in st['metapal'].values())
        print('a character is in %d metatiles (median), %d at most, %d of %d in more than one' % (
            cm[len(cm) // 2], cm[-1], sum(1 for x in cm if x > 1), len(cm)))
        print('palette rows a character is used with: one for %d, more for %d (at most %d)' % (
            sum(1 for x in cp if x == 1), sum(1 for x in cp if x > 1), cp[-1]))
        print('location palettes: (palette, row) a character, median %d, most %d; palettes a metatile, median %d, most %d, one for %d of %d' % (
            pc[len(pc) // 2], pc[-1], mp[len(mp) // 2], mp[-1], sum(1 for x in mp if x == 1), len(mp)))
        print('metatiles whose characters are of more than one packet (or animated and not): %d' % len(st['mixed']))
        per = collections.Counter(k[0] for k in st['char'] if k[0] != 'anim')
        print('packets shown: %d; characters used of each: median %d, most %d; pixels to draw: %d by character, %d by metatile' % (
            len(per), sorted(per.values())[len(per) // 2], max(per.values()), len(st['char']) * 64, len(st['meta']) * 256))
        print('metatiles with four drawn, unanimated characters: %d; those four are a 2x2 square of the sheet (16 a row) in %d' % (
            len(st['whole']), len(st['square'])))
        use = sorted(st['use'].values(), reverse=True)
        print('half of the drawn cells are the %d most used characters' % next(
            i + 1 for i in range(len(use)) if sum(use[:i + 1]) * 2 >= sum(use)))
        out[fam] = {k: len(st[k]) for k in ('char', 'charlook', 'meta', 'metalook')}
    v = sorted((len(x) for x in sets.values()), reverse=True)
    print('tilesets: %d used, by %d locations at most, median %d; location palettes a tileset, median %d, most %d; BG3 sets: %d' % (
        len(v), v[0], v[len(v) // 2], sorted(map(len, palsof.values()))[len(v) // 2], max(map(len, palsof.values())), len(bg3sets)))
    print('animated characters shown: %d places (tileset, character), out of %d source characters' % (len(animated), len(animframes)))
    v = sorted(map(len, mapsof.values()), reverse=True)
    print('maps: %d for %d locations; %d of them by more than one, %d at most' % (len(v), sum(v), sum(1 for x in v if x > 1), v[0]))
    if '--json' in sys.argv:
        with open(sys.argv[sys.argv.index('--json') + 1], 'w') as f:
            json.dump(out, f, indent=1)


if __name__ == '__main__':
    main()
