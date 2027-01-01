#!/usr/bin/env python3
r"""The Steam release's widescreen margins, read from the player's own copy into a local file (a mod's data; never shipped).

    python tools/steam_wide.py "<Steam's Chrono Trigger folder or its resources.bin>" [-o ct_wide.dat]
    python tools/steam_wide.py <folder> --list            (the locations that carry margins, and their sizes)

The Steam release (2018-2023) draws its rooms wider than the SNES: for each location it keeps a map of the strip past the
room's scroll mask, `Game/field/mapext_bin/mapext_<location>.bin`, inside its `resources.bin`. This copies those maps,
for the locations the port has (0..511), into `ct_wide.dat`, which Belthasar reads when the option "Steam margins" is on
(settings.h wideSteamMargins, the F1 overlay's video tab; ROADMAP X4). The file holds Square Enix's data from the player's
own purchase, so it is written next to the player's ct_assets.dat and is never committed or published (.gitignore *.dat).

The archive ("ARC1"): each block XORed with an LCG keystream seeded by the block's file offset, then a big-endian length
and gzip -- the format as GitExl/CTViewer reads it (src/filesystem/resourcesbin.rs, MIT; credited to RiverNyxx's
CTExplore). A margins map: [w, h] (16-px cells) then four planes of w*h little-endian u16 cells: 0 = nothing, v = the
location's BG1/BG2 metatile v - 1 (the Steam executable's drawer, 0x54FD5C: page (v - 1) >> 8, tile (v - 1) & 255 of a
16 x 16 sheet; pages 2 and up are tiles the Steam release added, below). It spans the room's columns -x .. right+x and
rows 0 .. bottom, where x = (w - (right + 1)) / 2 (6 for a room as narrow as the screen); the planes are drawn 3, 2, 1, 0.
After them an optional u16 flag and a fifth plane (the loader 0x4DAE30).

The margins are drawn with the Steam release's own tiles: it redefined metatiles the margins use (Guardia Forest's 268,
284, 300, 316: a closed canopy where the SNES's were partly empty) and loads chip sets the SNES's tileset leaves empty
(set 233 in slot 5 of tileset 3). So each location also carries its tileset's chip sets for slots 0-5 (Steam
`BGSetTable/bgsettable_<tileset>` -> `map_bin/cg<set>.bin`, kept once per set) and the Steam definition of every
metatile its margins use (`ChipTable/ChipTable_<assembly>`, 3 bytes a corner: chip 0x3FF, H 0x400, V 0x800, palette
>> 12; priority byte 2 bit 0). The room itself keeps the ROM's.

The planes are the Steam release's map layers (its texture builder 0x4DE2F0 draws them into its layer textures through
0x4DFA30): plane 3 with BG2's low-priority tiles, plane 2 with BG1's, planes 1 and 0 with the priority-1 tiles (the
layer above the sprites), and the fifth plane -- after a u16 flag, 15 locations, cells in 2 of them -- drawn with BG3
(opaque, colour 0 too: 0x550260; the port reads it at BG3's scroll, under every other layer). Cells of page 2 and up ((v - 1) >> 8 >= 2) are tiles the Steam release added: pixel
sheets of 256 x 256 (u32 w, u32 h, one CGRAM index a pixel, 0 = nothing), `map_bin/cgext<location in decimal>.bin` as
page 2, or `cgext<location>_<k>.bin` as page 2 + k for 107, 165, 475 and 592 (the loader 0x4D9870, called from
0x559AEE-0x559D2E); 0x1C and 0x15B take `cg_bg.bin` as page 1 and 0x15A-0x15E and 0x1C8-0x1CB `cgext_lavos.bin` as
page 2, both after the room's own pages are built.

The builder's cases by location (0x4DE2F0, the margins' passes 0x4DEDDA-0x4DF0EA; room_cases below) are applied to the
planes written here, so the file holds what the builder draws when a location loads: some planes are cells the
executable carries itself (tables built on the stack of 0x4DFA30, chosen by its last argument, the location, at
0x54F4A5-0x54F8B7), read from the player's `Chrono Trigger.exe` when it is the build this was derived from
(STEAM_EXE_SHA256; otherwise those cases are left out and the rest applied).

ct_wide.dat (all LE): b"CTWD", u32 version 4, u32 locations, u32 sets, u32 sheets; per set: u8 set, 128 x 64 chip pixels
(0..15); per sheet: 256 x 256 CGRAM indices; per location: u16 location, u8 w, u8 h, 5 * w * h u16 (planes 0-4; the
fifth zero where the Steam release has none), u8 slot set[6] (0xFF none), u16 metatiles, per metatile: u16 id, 4 corners
x (u16 chip, u8 palette, u8 flags: H 1, V 2, priority 4), u8 pages, per page: u8 page, u16 sheet, u8 BG3 flags (the
fifth plane's drawing: BG3_OPAQUE, BG3_BG3_WIDTH, BG3_AS_PLANE2; its rows stop at BG3's height, 0x54FD35). Then b"SPCL", u32
images, per image: u8 name length, the name, u16 w, u16 h, w * h RGBA -- the special scenes' extension art (SPECIAL),
halved to the SNES's pixels. Then b"PALS", u32 palettes, per palette: u16 location, 128 LE BGR555 -- the Steam release's
colours of the location's BG half, for the locations with added sheets: never drawn, a key to their indices
(steam_palette).
"""
import argparse
import gzip
import os
import struct
import sys

LOCATIONS = 0x200


def _keystream_xor(data, seed):
    out = bytearray(len(data))
    n = (0x19000000 + seed) & 0xFFFFFFFF
    for i, b in enumerate(data):
        n = (n * 0x41C64E6D + 12345) & 0xFFFFFFFF
        out[i] = b ^ (n >> 24)
    return bytes(out)


def _block(f, off, size):
    f.seek(off)
    d = _keystream_xor(f.read(size), off)
    return gzip.decompress(d[4:])[:struct.unpack('>I', d[:4])[0]]


def directory(f):
    f.seek(0)
    h = _keystream_xor(f.read(16), 0)
    if h[:4] != b'ARC1':
        sys.exit('steam-wide: not the Steam release\'s resources.bin (no ARC1 header)')
    _, doff, dlen = struct.unpack('<III', h[4:16])
    d = _block(f, doff, dlen)
    files = {}
    for k in range(struct.unpack('<I', d[:4])[0]):
        po, off, sz = struct.unpack('<III', d[4 + 12 * k:16 + 12 * k])
        files[d[po:d.index(b'\0', po)].decode('utf-8', 'replace')] = (off, sz)
    return files


def chip_set(f, files, s):
    """A Steam chip set: 4-byte header, then 4bpp nibbles (high first) of a 128-px-wide sheet, 16 chips a row."""
    e = files.get('Game/field/map_bin/cg%d.bin' % s)
    if not e:
        return None
    raw = _block(f, *e)[4:]
    sheet = bytearray(len(raw) * 2)
    sheet[0::2] = bytes(b >> 4 for b in raw)
    sheet[1::2] = bytes(b & 15 for b in raw)
    out = bytearray(128 * 64)
    for c in range(128):
        x, y = (c % 16) * 8, (c // 16) * 8
        for r in range(8):
            o = (y + r) * 128 + x
            out[c * 64 + r * 8:c * 64 + r * 8 + 8] = sheet[o:o + 8] if o + 8 <= len(sheet) else bytes(8)
    return bytes(out)


def sheet(f, files, name):
    """A Steam pixel sheet (cgext*, cg_bg): u32 w, u32 h, then one CGRAM index a pixel; 256 x 256 or None."""
    e = files.get('Game/field/map_bin/' + name)
    if not e:
        return None
    d = _block(f, *e)
    w, h = struct.unpack('<II', d[:8])
    return d[8:8 + 65536] if (w, h) == (256, 256) and len(d) >= 8 + 65536 else None


def sheet_pages(loc):
    """The pages past the room's own the Steam release loads for a location (0x559AEE-0x559D2E): [(page, sheet name)],
    later entries replacing earlier ones."""
    multi = {0x6B: 3, 0xA5: 2, 0x1DB: 2}
    pages = ([(2 + k, 'cgext%d_%d.bin' % (loc, k)) for k in range(multi[loc])] if loc in multi
             else [(2, 'cgext%d.bin' % loc)])
    if loc in (0x1C, 0x15B):
        pages.append((1, 'cg_bg.bin'))
    if 0x15A <= loc <= 0x15E or 0x1C8 <= loc <= 0x1CB:
        pages.append((2, 'cgext_lavos.bin'))
    return pages


def steam_palette(f, files, loc):
    """The Steam release's palette of a location, its BG half (CGRAM 0-127, 128 LE BGR555): `palette_bin/plt<id>.bin`
    (u16 0x100, then 256 colours), id = the location's ROM header byte 3 (`Mapinfo` u16 5, equal to it in 511 of 512) -- or None. The Steam release
    recoloured its rooms; the port keeps the ROM's colours, so this is never drawn:
    the added sheets were painted with its indices, and where two of them are one colour in it but not in the ROM's (06B's
    0x2A and 0x5A, both 080808: the sky's 000010 and the machine's body 000000 in the ROM's) it tells the port which of
    the room's own colours a sheet's pixel stands for (scene.c CtFieldSceneBakeExt)."""
    info = files.get('Game/field/Mapinfo/mapinfo_%d.dat' % loc)
    if not info:
        return None
    e = files.get('Game/field/palette_bin/plt%d.bin' % struct.unpack('<11H', _block(f, *info)[:22])[5])
    if not e:
        return None
    d = _block(f, *e)
    return d[2:2 + 256] if len(d) >= 2 + 512 and struct.unpack('<H', d[:2])[0] == 0x100 else None


STEAM_EXE_SHA256 = '8fe9d75e4cdc279645c5bc932fc163fd67147255fc0c673ac45bbf0a6d2e00d7'   # Chrono Trigger.exe, 2023/07/26
_TABLE_INIT = (0x4DFA60, 0x54F46B)       # 0x4DFA30's stack tables: `mov dword [ebp - d], imm32` from here to there
# Table k (1-25) is the dword array ending at [ebp - TABLE_BASE[k - 1]], cell i at [ebp - base + 4 i]... read downwards:
# the case code (0x54F962-0x54FCEB) loads [ebp + 4 i - base] with i = y * w + x.
TABLE_BASE = (0x29094, 0x1604, 0x29794, 0x28A04, 0x24204, 0xB304, 0xD904, 0x9504, 0x10104, 0x20204, 0x3504, 0x5104,
              0x15704, 0x18D04, 0x2CA94, 0x1FB04, 0x12B04, 0x6504, 0x2C394, 0x7904, 0x1C304, 0x3D04, 0x2104, 0x704, 0xE04)

BG3_OPAQUE = 1          # every cell of the fifth plane drawn, colour 0 too (0x550260): a 0 cell is metatile 0 (0x54FD3F)
BG3_BG3_WIDTH = 2       # ... and only BG3's own columns (0x550190: from the margins' column 0, BG3's width in cells)
BG3_AS_PLANE2 = 4       # a table drawn into BG3 as plane 2 (0x4DEF81: see-through, not opaque) -- 06B's air band

# The builder's cases by location, as it runs when a location loads (the location in [ebp + 0xC]; the state flags it
# also reads, [this + 4] -- 0x4DEC11, 0x4DEC7B, 0x4DE4BF -- are cleared at the load, 0x559266, and only set by event
# code later: those cases are not here). Locations past 0x1FF are not the port's.
#  - BG2's pass (0x4DE5DC-0x4DE60B, the jump table 0x4DF29C/0x4DF2A8): BG2 a background ([ebp - 0x73D]) -> plane 3 is
#    not drawn (0x4DEFBA).
BG2_BACKGROUND = (0x01C, 0x0AD, 0x15B, 0x16A, 0x16B, 0x16C, 0x16D, 0x16E, 0x179, 0x188, 0x189, 0x18A, 0x18B, 0x1A6, 0x1A7,
                  0x1C1, 0x1D3, 0x1D8, 0x1D9, 0x1DD, 0x1E1)
#  - ... and plane 3 from a table instead of the map (0x4DEFC6-0x4DEFD1: the location as 0x4DFA30's last argument).
#    (table, w, h); w None = the plane's (the case 0x54F5C8 for 06B: table 0x18 for plane 3, 16 rows; 0x54F883 for 107).
PLANE3_TABLE = {0x06B: (0x18, None, 16), 0x107: (0x17, 44, 16)}
#  - the priority layer's pass (0x4DEE43-0x4DEEA9): 16C draws planes 1 and 0 0x100 pixels to the right.
PRIO_SHIFT = {0x16C: 16}
#  - BG3's pass (0x4DEBE2-0x4DECA4: [ebp - 0x770] set for these, 0x4DECA4) -> the fifth plane from a table, drawn as
#    plane 4 (opaque) -- 06B's as plane 2 (0x4DEF81: not opaque). (table, w, h); w / h None = the plane's.
BG3_TABLE = {0x06B: (0x01, None, None), 0x091: (0x0B, 40, 32), 0x092: (0x0C, 40, 32), 0x093: (0x06, 60, 32),
             0x095: (0x07, 76, 32), 0x09F: (0x0A, 28, 16), 0x117: (0x14, 40, 32), 0x118: (0x12, 40, 32),
             0x119: (0x0F, 28, 16), 0x11A: (0x0E, 72, 48), 0x125: (0x08, 28, 64), 0x126: (0x0D, 44, 64),
             0x188: (0x02, 32, 16), 0x189: (0x02, 32, 16), 0x18A: (0x02, 32, 16), 0x1A6: (0x03, 28, 16),
             0x1A7: (0x03, 28, 16), 0x1D3: (0x03, 28, 16),
             **{loc: (0x19, 28, 16) for loc in (0x15A, 0x15B, 0x15C, 0x15D, 0x15E, 0x1C8, 0x1C9, 0x1CA, 0x1CB)}}
BG3_TRANSPARENT = (0x06B,)
#  - ... otherwise, with the fifth plane's flag (the loader's [this + 0xAC], 0x4DB108), the Blackbird's rooms fill BG3
#    with metatile 0 (0x550190, 0x4DF051-0x4DF0EA) and the rest draw the fifth plane opaque.
BG3_FILL = (0x16F, 0x172, 0x173, 0x174, 0x175, 0x176, 0x177, 0x1BA, 0x1BB, 0x1BC, 0x1BD)


def _pe_sections(d):
    """The PE sections of an x86 executable: [(virtual address, virtual size, raw offset, raw size)], VAs absolute."""
    pe = struct.unpack('<I', d[0x3C:0x40])[0]
    nsec, opt = struct.unpack('<H', d[pe + 6:pe + 8])[0], struct.unpack('<H', d[pe + 20:pe + 22])[0]
    base = struct.unpack('<I', d[pe + 24 + 28:pe + 24 + 32])[0]
    out = []
    for k in range(nsec):
        o = pe + 24 + opt + 40 * k
        vs, va, rs, ro = struct.unpack('<IIII', d[o + 8:o + 24])
        out.append((base + va, max(vs, rs), ro, rs))
    return out


def exe_tables(folder):
    """The 25 tables 0x4DFA30 builds on its stack, from the Steam executable beside resources.bin: {k: (cell dwords by
    index)}, or None when the executable is missing or not the build these addresses were read from."""
    import hashlib
    try:
        d = open(os.path.join(folder, 'Chrono Trigger.exe'), 'rb').read()
    except OSError:
        return None
    if hashlib.sha256(d).hexdigest() != STEAM_EXE_SHA256:
        return None
    secs = _pe_sections(d)

    def off(va):
        for v, vs, ro, rs in secs:
            if v <= va < v + vs:
                return ro + va - v
        return None
    stack = {}
    o, end = off(_TABLE_INIT[0]), off(_TABLE_INIT[1])
    while o < end:                                         # C7 85 disp32 imm32 / C7 45 disp8 imm32, nothing else
        if d[o] == 0xC7 and d[o + 1] == 0x85:
            disp, imm = struct.unpack('<iI', d[o + 2:o + 10]); o += 10
        elif d[o] == 0xC7 and d[o + 1] == 0x45:
            disp, imm = struct.unpack('<bI', d[o + 2:o + 7]); o += 7
        else:
            return None
        stack[-disp] = imm

    def table(base):
        return lambda i: stack.get(base - 4 * i, 0)
    return {k + 1: table(base) for k, base in enumerate(TABLE_BASE)}


def _table_plane(table, w, h, tw, th):
    """A table of tw x th cells laid on the margins' w x h grid from its column 0 and row 0 (0x4DFA30 draws cell (x, y) at
    the texture's (16 x, 16 y); what falls past the grid is not the port's)."""
    pl = [0] * (w * h)
    for y in range(min(h, th)):
        for x in range(min(w, tw)):
            pl[y * w + x] = table(y * tw + x) & 0xFFFF
    return pl


def room_cases(loc, w, h, planes, fifth_flag, tables):
    """The builder's cases for a location (the tables and sets above): the five planes (lists of w * h cells) as it draws them, and
    the fifth plane's BG3 flags."""
    if loc in BG2_BACKGROUND:
        planes[3] = [0] * (w * h)
    if loc in PLANE3_TABLE and tables:
        k, tw, th = PLANE3_TABLE[loc]
        planes[3] = _table_plane(tables[k], w, h, tw or w, th or h)
    if loc in PRIO_SHIFT:
        s = PRIO_SHIFT[loc]
        for p in (0, 1):
            planes[p] = [planes[p][y * w + x - s] if x >= s else 0 for y in range(h) for x in range(w)]
    flags, extent = 0, None
    if loc in BG3_TABLE:
        if not tables:
            planes[4] = [0] * (w * h)
        else:
            k, tw, th = BG3_TABLE[loc]
            planes[4] = _table_plane(tables[k], w, h, tw or w, th or h)
            if loc not in BG3_TRANSPARENT:
                flags, extent = BG3_OPAQUE, (tw or w, th or h)
            else:
                flags = BG3_AS_PLANE2
    elif fifth_flag and loc in BG3_FILL:
        planes[4] = [1] * (w * h)
        flags = BG3_OPAQUE | BG3_BG3_WIDTH
    elif fifth_flag:
        flags, extent = BG3_OPAQUE, (w, h)
    if extent:                                             # (a 0 cell of an opaque plane: metatile 0, page 0)
        ew, eh = min(w, extent[0]), min(h, extent[1])
        planes[4] = [1 if not v and x < ew and y < eh else v for y in range(h) for x in range(w) for v in [planes[4][y * w + x]]]
    return planes, flags


def margins(f, files, tables=None):
    """The locations' margins as the builder draws them at a load: {location: (w, h, planes bytes, slots, metatiles,
    pages, BG3 flags)}. tables: exe_tables(), or None (the cases that need it left out)."""
    out = {}
    for loc in range(LOCATIONS):
        e = files.get('Game/field/mapext_bin/mapext_%d.bin' % loc)
        info = files.get('Game/field/Mapinfo/mapinfo_%d.dat' % loc)
        if not e or not info:
            continue
        d = _block(f, *e)
        w, h = d[0], d[1]
        planes = d[2:2 + 8 * w * h]
        if len(planes) != 8 * w * h or not any(planes):
            continue
        o = 2 + 8 * w * h                                  # the flag and the fifth plane (0x4DB0C4; the flag sets
        flag = len(d) >= o + 2 and d[o] | d[o + 1]          #  [this + 0xAC], 0x4DB108)
        fifth = d[o + 2:o + 2 + 2 * w * h] if flag and len(d) >= o + 2 + 2 * w * h else b''
        planes += fifth if len(fifth) == 2 * w * h else bytes(2 * w * h)
        n = w * h
        cells = struct.unpack('<%dH' % (5 * n), planes)
        cells, bg3 = room_cases(loc, w, h, [list(cells[k * n:(k + 1) * n]) for k in range(5)], bool(flag), tables)
        planes = struct.pack('<%dH' % (5 * n), *[v for p in cells for v in p])
        hd = struct.unpack('<11H', _block(f, *info)[:22])
        tileset, assembly = hd[1], hd[2]
        bs = files.get('Game/field/BGSetTable/bgsettable_%d.dat' % tileset)
        slots = list(_block(f, *bs)[:6]) if bs else [0xFF] * 6
        ce = files.get('Game/field/ChipTable/ChipTable_%04d.dat' % assembly)
        asm = _block(f, *ce) if ce else b''
        ids = sorted(set(v - 1 for v in struct.unpack('<%dH' % (5 * w * h), planes) if 0 < v <= 512))
        metas = []
        for t in ids:
            if (t + 1) * 12 > len(asm):
                continue
            corners = []
            for k in range(4):
                o = (t * 4 + k) * 3
                v = asm[o] | asm[o + 1] << 8
                corners.append((v & 0x3FF, (v >> 12) & 15, (1 if v & 0x400 else 0) | (2 if v & 0x800 else 0) | (4 if asm[o + 2] & 1 else 0)))
            metas.append((t, corners))
        out[loc] = (w, h, planes, slots, metas, sheet_pages(loc), bg3)
    return out


STEAM_APP = 613830                                       # Chrono Trigger on Steam


def _steam_roots():
    """The Steam installations this machine may have: the registry's on Windows, the usual folders elsewhere."""
    roots = []
    if sys.platform == 'win32':
        try:
            import winreg
            for hive, key, name in ((winreg.HKEY_CURRENT_USER, r'Software\Valve\Steam', 'SteamPath'),
                                    (winreg.HKEY_LOCAL_MACHINE, r'SOFTWARE\WOW6432Node\Valve\Steam', 'InstallPath'),
                                    (winreg.HKEY_LOCAL_MACHINE, r'SOFTWARE\Valve\Steam', 'InstallPath')):
                try:
                    with winreg.OpenKey(hive, key) as k:
                        roots.append(winreg.QueryValueEx(k, name)[0])
                except OSError:
                    pass
        except ImportError:
            pass
        roots += [r'C:\Program Files (x86)\Steam', r'C:\Program Files\Steam']
    else:
        home = os.path.expanduser('~')
        roots += [os.path.join(home, p) for p in ('.steam/steam', '.local/share/Steam',
                                                  '.var/app/com.valvesoftware.Steam/.local/share/Steam',
                                                  'Library/Application Support/Steam')]
    return roots


def find_steam():
    """The folder of an installed Steam copy of Chrono Trigger (its resources.bin an ARC1 archive), or None.
    CT_STEAM_DIR names one directly. Every library of every Steam installation found is looked in (libraryfolders.vdf),
    then the usual library folders on each drive (Windows)."""
    env = os.environ.get('CT_STEAM_DIR')
    cands = [env] if env else []
    libs = []
    for root in _steam_roots():
        root = os.path.normpath(root)
        if not os.path.isdir(root):
            continue
        libs.append(root)
        vdf = os.path.join(root, 'steamapps', 'libraryfolders.vdf')
        try:
            import re
            libs += [p.replace('\\\\', '\\') for p in re.findall(r'"path"\s+"([^"]+)"', open(vdf, encoding='utf-8', errors='replace').read())]
        except OSError:
            pass
    if sys.platform == 'win32':
        libs += ['%s:\\SteamLibrary' % d for d in 'CDEFGHIJ']
    for lib in libs:
        sa = os.path.join(lib, 'steamapps')
        inst = 'Chrono Trigger'
        try:
            import re
            m = re.search(r'"installdir"\s+"([^"]+)"', open(os.path.join(sa, 'appmanifest_%d.acf' % STEAM_APP), encoding='utf-8', errors='replace').read())
            if m:
                inst = m.group(1)
        except OSError:
            pass
        cands.append(os.path.join(sa, 'common', inst))
    seen = set()
    for c in cands:
        if not c or os.path.normcase(c) in seen:
            continue
        seen.add(os.path.normcase(c))
        rb = os.path.join(c, 'resources.bin') if os.path.isdir(c) else c
        try:
            with open(rb, 'rb') as f:
                if _keystream_xor(f.read(16), 0)[:4] == b'ARC1':
                    return c
        except OSError:
            pass
    return None


def _png_rgba(data):
    """A PNG (8-bit: palette with tRNS, grey, RGB or RGBA; no interlace) as (w, h, RGBA bytes) -- the stdlib only."""
    import zlib
    if data[:8] != b'\x89PNG\r\n\x1a\n':
        return None
    o, idat, plte, trns = 8, b'', b'', b''
    w = h = depth = ctype = 0
    while o + 8 <= len(data):
        n, typ = struct.unpack('>I4s', data[o:o + 8]); body = data[o + 8:o + 8 + n]; o += 12 + n
        if typ == b'IHDR': w, h, depth, ctype = struct.unpack('>IIBB', body[:10])
        elif typ == b'PLTE': plte = body
        elif typ == b'tRNS': trns = body
        elif typ == b'IDAT': idat += body
    ch = {0: 1, 2: 3, 3: 1, 6: 4}.get(ctype)
    if depth != 8 or not ch:
        return None
    raw = zlib.decompress(idat); stride = w * ch; rows = []; prev = bytearray(stride); p = 0
    for _ in range(h):
        f = raw[p]; line = bytearray(raw[p + 1:p + 1 + stride]); p += 1 + stride
        for i in range(stride):
            a = line[i - ch] if i >= ch else 0; b = prev[i]; c = prev[i - ch] if i >= ch else 0
            if f == 1: line[i] = (line[i] + a) & 255
            elif f == 2: line[i] = (line[i] + b) & 255
            elif f == 3: line[i] = (line[i] + (a + b) // 2) & 255
            elif f == 4:
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                line[i] = (line[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        rows.append(line); prev = line
    out = bytearray()
    for line in rows:
        for x in range(w):
            if ctype == 3:
                k = line[x]
                out += plte[3 * k:3 * k + 3] + bytes([trns[k] if k < len(trns) else 255])
            elif ctype == 0: out += bytes([line[x]] * 3 + [255])
            elif ctype == 2: out += line[3 * x:3 * x + 3] + b'\xff'
            else: out += line[4 * x:4 * x + 4]
    return w, h, bytes(out)


def _halve(w, h, px):
    """The Steam release's special scenes are drawn at twice the SNES's resolution: back to its pixels, each 2 x 2 block's
    most common colour (see-through when most of the block is)."""
    out = bytearray()
    for y in range(0, h - 1, 2):
        for x in range(0, w - 1, 2):
            q = [px[4 * ((y + j) * w + x + i):4 * ((y + j) * w + x + i) + 4] for j in (0, 1) for i in (0, 1)]
            op = [c for c in q if c[3] >= 128]
            if len(op) < 2:
                out += b'\0\0\0\0'
            else:
                out += max(op, key=op.count)[:3] + b'\xff'
    return w // 2, h // 2, bytes(out)


# The special scenes' extension art the port draws (src/mods/scene_art.c), halved to the SNES's pixels: the Epoch's cockpit
# walls beside the dashboard, past the 256 (sequence entry 6, the Epoch into Lavos).
SPECIAL = ['Game/special/into_lavos/40_kokscr_ext.png']


def specials(f, files):
    out = []
    for name in SPECIAL:
        if name in files:
            img = _png_rgba(_block(f, *files[name]))
            if img:
                out.append((name.rsplit('/', 1)[1],) + _halve(*img))
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('steam', nargs='?', help="the Steam release's Chrono Trigger folder or its resources.bin (default: look for it)")
    ap.add_argument('-o', '--out', default='ct_wide.dat')
    ap.add_argument('--list', action='store_true')
    ap.add_argument('--find', action='store_true', help='only say where the Steam copy is')
    a = ap.parse_args()
    if not a.steam or a.find:
        found = find_steam()
        if a.find:
            print('steam-wide: %s' % (found or 'no Steam copy of Chrono Trigger found'))
            return 0 if found else 1
        if not found:
            sys.exit('steam-wide: no Steam copy of Chrono Trigger found (name its folder, or CT_STEAM_DIR)')
        a.steam = found
        print('steam-wide: the Steam copy at %s' % found)
    src = os.path.join(a.steam, 'resources.bin') if os.path.isdir(a.steam) else a.steam
    with open(src, 'rb') as f:
        files = directory(f)
        tables = exe_tables(os.path.dirname(os.path.abspath(src)))
        if not tables:
            print('steam-wide: no Chrono Trigger.exe of the known build beside it: the builder\'s tables by location left out')
        m = margins(f, files, tables)
        sets = {}
        for loc, (_, _, _, slots, _, _, _) in m.items():
            for s in slots:
                if s != 0xFF and s not in sets:
                    sets[s] = chip_set(f, files, s)
        sets = {s: px for s, px in sets.items() if px}
        sheets, index = [], {}                             # each sheet once; a location names its pages by index
        for loc in m:
            pages = []
            for pg, name in m[loc][5]:
                if name not in index:
                    px = sheet(f, files, name)
                    index[name] = len(sheets) if px else None
                    if px:
                        sheets.append(px)
                if index[name] is not None:
                    pages = [p for p in pages if p[0] != pg] + [(pg, index[name])]
            m[loc] = m[loc][:5] + (pages,) + m[loc][6:]
        spc = specials(f, files)
        pals = {loc: p for loc in m if m[loc][5] for p in [steam_palette(f, files, loc)] if p}
    if a.list:
        for loc, (w, h, _, _, metas, pages, bg3) in sorted(m.items()):
            print('location %03X: %dx%d cells, %d metatiles, pages %s, BG3 flags %d' % (loc, w, h, len(metas), [p for p, _ in pages], bg3))
    with open(a.out, 'wb') as o:
        o.write(b'CTWD' + struct.pack('<IIII', 4, len(m), len(sets), len(sheets)))
        for s, px in sorted(sets.items()):
            o.write(struct.pack('<B', s) + px)
        for px in sheets:
            o.write(px)
        for loc, (w, h, planes, slots, metas, pages, bg3) in sorted(m.items()):
            o.write(struct.pack('<HBB', loc, w, h) + planes)
            o.write(bytes(s if s in sets else 0xFF for s in slots))
            o.write(struct.pack('<H', len(metas)))
            for t, corners in metas:
                o.write(struct.pack('<H', t) + b''.join(struct.pack('<HBB', c, p, fl) for c, p, fl in corners))
            o.write(struct.pack('<B', len(pages)) + b''.join(struct.pack('<BH', pg, s) for pg, s in pages))
            o.write(struct.pack('<B', bg3))
        o.write(b'SPCL' + struct.pack('<I', len(spc)))   # (after the locations: a reader stops before it)
        for name, w, h, px in spc:
            o.write(struct.pack('<B', len(name)) + name.encode() + struct.pack('<HH', w, h) + px)
        o.write(b'PALS' + struct.pack('<I', len(pals)))  # (after the images: an older reader stops ahead of it)
        for loc, pal in sorted(pals.items()):
            o.write(struct.pack('<H', loc) + pal)
    print('steam-wide: %d locations with margins, %d chip sets, %d sheets, %d special images, %d palettes -> %s'
          % (len(m), len(sets), len(sheets), len(spc), len(pals), a.out))


if __name__ == '__main__':
    sys.exit(main())
