#!/usr/bin/env python3
r"""The field's extra lines in the display's picture (a mod: widescreen=display, docs/ROADMAP.md X13 R2).

    python tools/display_tall_cmp.py [case ...]

For each case the port runs a field scene twice in a hidden window (CT_OVERLAY_SHOT, CT_OVERLAY_SHOT_SIZE stands for
the screen; CT_WIDESHOTS writes the picture as presented): once with `widescreen=display` at 1920 x 1080 (480 x 270 at
4x: 46 lines past the game's 224) and once with the widescreen off (the SNES's 256 x 224). Then:

  - where the game's 224 lines stand in the taller picture: the row whose 256 columns in the middle match the 256
    picture's lines 0-210 (211-223 are the V-IRQ's blank in the vanilla picture; the tall picture draws them);
  - how many pixels of those lines differ there (0: the game's picture is untouched; a room whose last row the camera
    shows on line 222 is held one line, "Fill the bottom lines"' hold, so its world moves a line under the boxes);
  - the view's lines 211-223: how many of their pixels are black (drawn with the extra lines, as the mod "Fill the
    bottom lines" draws them: the V-IRQ's blank would cut a black band between the view and the lines below);
  - the extra lines: how many, how many of their pixels are black -- with the option `extra_lines_past_edge` at
    `sides` (the default) and at `black` -- and how many the objects drew there (R3: against a run with CT_TALL_NOOBJ,
    the lines without them) and how many the per-line effects changed there (R4: against a run with CT_TALL_NOFX).

Cases: 5, the fair (a room taller than the picture, the camera inside it: the view centred, the map above and below);
8, Taban's Telepod square (a room 224 lines tall: held at its middle, black bands past its top and bottom); 6, Gato's
square at the fair (the camera near the room's top: the view held to row 8); 112, a cliffside forest (BG3's water
going on); 28, the skywalk (its sky a background past the edge); 423 and 246, rooms taller than the picture with BG3 scrolled a line
at a time (R4: the extra lines take the scroll of the nearest line, the wave goes on); box-top and box-bottom, the
Queen's chamber's cutscene with a window at the top and at the bottom (R5: the box placed in proportion of the taller
picture, found against a run with CT_TALL_NOBOX); world, 1000 A.D. outside Crono's house (R6: the map's rows above and
below the view, against CT_TALL_NOWORLD's black bands; the extra lines pinned by their FNV-1a); fight and fight-flare,
the forest fight (R6: the arena past the view against CT_TALL_NOBATTLE's black bands, the HUD strip placed as R5's
boxes, against CT_TALL_NOBOX). DISPLAY_TALL_DUMP=<dir> writes the pictures as PNG.

By name only (WINDOW_CASES), window 1 poked in a room taller than the picture ($0139 at frame 100): iris, on BG1 / BG2 in
scene 5 (entry 1), against the same run without the poke -- the columns it takes in the extra lines are those of the view's
line next to them; disc, on BG3 in scene 423 (entry 9, C0/2589: inside its circle the main screen is the backdrop), against
the same poke with the window alone taken away (W34SEL's shadow $0BDA cleared at frame 110) -- the same columns above the
view as on its first line, and no pixel lit there; figure, the iris in scene 129 (issue #440), where a figure stands across
the view's last line behind BG1 / BG2's priority tiles -- in the extra lines the window takes those tiles off it too: how
many pixels the objects drew there (against CT_TALL_NOOBJ), with the window and without it; behind, the same count for the
disc in scene 5 from tools/field_colcircle_cmp.py's state at frame 400 (OBJ on the sub screen alone), where a soldier stands
across the view's first line: the disc's backdrop hides him there, so in the lines above it too.

By name only: world-narrow, the world map in a window taller than wide (issue #446), 768 x 1024: a picture 256 columns wide and
341 lines tall, frame 120, while a bird crosses the view's top line. The view is compared with the 256 x 224 picture: only the
era placard's pixels may differ on its lines 0-210 (211-223 are the V-IRQ's blank there), and each stands again in the lines
below. Every other line is compared with the middle of a wider picture of the same height (1000 x 1024: 332 columns), the
placard's place aside. fight-narrow and flee-narrow, a fight in the same window: the forest fight under Lucca's Flare (f940)
and as the party runs away (f892, L + R held: the mosaic). The view is held at the picture's bottom, so every extra line
stands above it. How many pixels the fight's effects change there (against CT_TALL_NOFX), and how many differ from the
wider picture of the same height, where its camera has the view.

Prints, per case:
    display-tall: <case> <W>x<H>: the view from row <vy>, its lines 0-210 == the 256 picture (<d> px differ);
                  its lines 211-223 <l> black px; extra <n> lines, <b> black px, objects <o> px, effects <e> px | past the edge black: <b2> black px
    display-tall: box-<side> <W>x<H>: the box on rows <a>-<b> (without R5 <a0>-<b0>), its 256 columns == the box (<d> px differ)
"""
import os, struct, subprocess, sys, tempfile
import numpy as np
from ctlib import newgame_names
import playthrough

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXE = os.path.join(ROOT, 'build', 'Belthasar.exe')
SIZE = '1920x1080'

# (argv after --assets, frame): a room taller than the picture with the camera inside it, the same at its top and
# bottom, and an interior shorter than the picture (the bands past its top and bottom).
CASES = {
    '5': (['--scene', '5'], 150),                       # the fair: a tall map, the camera inside the room
    '8': (['--scene', '8'], 300),                       # (display_pic_cmp's scene)
    '6': (['--scene', '6'], 150),                       # a room as wide as its map
    '112': (['--scene', '112'], 150),
    '28': (['--scene', '28'], 150),                     # the skywalk: a sky that goes on past the room's edge
    '423': (['--scene', '423'], 150),                   # BG3 scrolled a line at a time, a tall room (R4)
    '246': (['--scene', '246'], 150),                   # (the same)
}
# The boxes (R5): the Queen's chamber (loc 07A, scene 122) between two boxes of a cutscene (wide_box_cmp.py's state);
# A pressed every 30 frames opens the next one.
BOX_STATE = 'saves/field_re/wide_box_07a.state'
BOX_CASES = {'box-top': 100, 'box-bottom': 260}


# The world map (R6): 1000 A.D. outside Crono's house (saves/field_re/ow_w0.lakewram, from its recipe), frame 60.
WORLD_SEED = 'saves/field_re/ow_w0.lakewram'
WORLD_CASES = {'world': 60}

NARROW_CASES = {'world-narrow': 120}
FIGHT_NARROW_CASES = {'fight-narrow': 940, 'flee-narrow': 892}


# The fights (R6): the forest fight of wide_fx_cmp.py (saves/battle_re/forest_pre_wrapped.lakewram), its command menu
# up at f400 (the camera at the room's bottom: the view held at the picture's bottom, the arena above it); at f918
# Lucca's Flare (the tech poked as wide_fx_cmp's case `flare` does) covers the arena.
FIGHT_SEED = 'saves/battle_re/forest_pre_wrapped.lakewram'
FIGHT_CASES = {'fight': 400, 'fight-flare': 918, 'fight-flare-column': 940}   # (940: the fire a column of the whole height)


# The stages (R6): entry 3's story run (the Blackbird over the ocean: saves/blackbird_re/ff23_story_f18.*, from its recipe),
# frame 204 (the cartridge's f205) -- the sky, the planet and the sea past the screen's top and bottom, against CT_TALL_NOSTAGE's black bands.
STAGE_SEED = 'saves/blackbird_re/ff23_story_f18'
STAGE_CASES = {'stage': 204, 'gate': 2899}
# ...and the gate warp (R6): the Telepod's warp of field-scene8-gate-warp-flow at f2899 (f2900 before the op jumped in its own visit) -- the tunnel past the top and
# bottom at its own scale (its rays run slantwise: about half the columns keep the edge line's colour).
GATE_FLAGS = 'saves/field_re/telepod_entry09.flags'


def stage_run(case):
    if case == 'gate':
        ws = 'i:110' + ',a:1,i:29' * 117
        return (['--scene', '8', '--loadflags', GATE_FLAGS, '--walkscript', ws, '--selftest', '--frames', '3644'],
                {'CT_NOPACE': '1', 'TB_AUTOADV': '1', 'CT_CALLFN': '11:1:2:100', 'CT_POKEWRAM': newgame_names.POKE},
                [GATE_FLAGS])
    return (['--scene', '107', '--loadwram', STAGE_SEED + '.lakewram', '--walkscript', 'n:1200'],
            dict(playthrough.load_fade_env(STAGE_SEED + '.state'), CT_SEED_VRAM=STAGE_SEED + '.state', CT_NOPACE='1'), [STAGE_SEED + '.lakewram', STAGE_SEED + '.state'])


# The title (R6): a fresh boot's title sequence at f450, the pendulum's rod going on past the screen's top (mode 7's plane;
# the host draws the title itself, so the picture is the screen's, CT_OVERLAY_SHOT's, at 1x), against CT_TALL_NOTITLE.
TITLE_CASES = {'title': 450}


def fight_args(case, tmp):
    if not case.startswith('fight-flare'):
        return ['--scene', '19', '--loadwram', FIGHT_SEED], {'CT_NOPACE': '1'}
    import battle_ab as B
    b = bytearray(open(os.path.join(ROOT, FIGHT_SEED), 'rb').read())
    o = b.index(b'RAM:131072:') + 11
    for a, v in B.tech_pokes(2, 7).items():
        b[o + a] = v
    lw = os.path.join(tmp, 'flare.lakewram')
    open(lw, 'wb').write(bytes(b))
    seq = ['n:300']
    for x in ['d', 'a'] + ['d'] * 7 + ['a', 'a']:
        seq += ['%s:2' % x, 'n:10']
    seq.append('n:2000')
    return ['--scene', '19', '--loadwram', lw], {'CT_NOPACE': '1', 'CT_BATTLE_SCRIPT_ABS': '1', 'CT_BATTLE_SCRIPT': ','.join(seq)}


def box_args(frame):
    ws = 'n:20' + ''.join(',a:2,n:28' for _ in range(frame // 30 + 2))
    return ['--scene', '122', '--loadstate', BOX_STATE, '--walkscript', ws]


def run(args, at, ini, tmp, tag, extra=None, size=None):
    ws = os.path.join(tmp, tag)
    bmp = os.path.join(tmp, tag + '.bmp')
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOAUDIO='1', CT_SETTINGS=ini,
               CT_OVERLAY_SHOT=bmp + '@%d:9' % at, CT_OVERLAY_SHOT_SIZE=size or SIZE, CT_WIDESHOTS=ws,
               CT_WIDESHOTS_EVERY='1', CT_WIDESHOTS_FROM=str(at - 1), **(extra or {}))
    subprocess.run([EXE, '--assets', 'ct_assets.dat'] + args, cwd=ROOT, env=env, stdout=subprocess.DEVNULL,
                   stderr=subprocess.DEVNULL, timeout=int(os.environ.get("DISPLAY_TALL_TIMEOUT", "300")))
    raws = sorted((f for f in os.listdir(tmp) if f.startswith(tag + '_f') and f.endswith('.raw')),
                  key=lambda f: int(f[len(tag) + 2:-4]))
    if not raws:
        return None
    d = open(os.path.join(tmp, raws[-1]), 'rb').read()
    w, h = struct.unpack('<II', d[:8])
    return np.frombuffer(d[8:], dtype=np.uint8).reshape(h, w, 3)


def ini(tmp, name, wide, edge):
    p = os.path.join(tmp, name + '.ini')
    open(p, 'w').write('[video]\nwindow_scale=1\nscale=integer\naspect=pixel\nfilter=nearest\nvsync=0\n'
                       'widescreen=%s\nextra_lines_past_edge=%s\n' % (wide, edge))
    return p


def box(case, tmp):
    at = BOX_CASES[case]
    if not os.path.exists(os.path.join(ROOT, BOX_STATE)):
        return 'display-tall: %s: SKIP, no %s (tools/fixtures.py make %s)' % (case, BOX_STATE, BOX_STATE)
    args = box_args(at)
    tall = run(args, at, ini(tmp, 'd', 'display', 'sides'), tmp, 't' + case)
    nobox = run(args, at, ini(tmp, 'd', 'display', 'sides'), tmp, 'x' + case, {'CT_TALL_NOBOX': '1'})
    if tall is None or nobox is None:
        return 'display-tall: %s: a picture is missing' % case
    H, W = tall.shape[:2]
    x0 = (W - 256) // 2
    dump = os.environ.get('DISPLAY_TALL_DUMP')
    if dump:
        from PIL import Image
        os.makedirs(dump, exist_ok=True)
        for nm, a in (('display', tall), ('nobox', nobox)):
            Image.fromarray(np.ascontiguousarray(a)).save(os.path.join(dump, '%s_%s.png' % (case, nm)))
    diff = [r for r in range(H) if (tall[r] != nobox[r]).any()]
    if not diff:
        return 'display-tall: %s %dx%d: no box moved' % (case, W, H)
    # (the box: the rows that differ between the two runs whose middle 256 columns the other run shows on another row)
    def boxrows(a, b):
        keys = {}
        for q in range(H):
            keys.setdefault(b[q, x0:x0 + 256].tobytes(), q)
        return [r for r in diff if keys.get(a[r, x0:x0 + 256].tobytes(), r) != r]
    mine, theirs = boxrows(tall, nobox), boxrows(nobox, tall)
    if not mine or not theirs:
        return 'display-tall: %s %dx%d: the box not found (%d rows differ)' % (case, W, H, len(diff))
    off = mine[0] - theirs[0]                          # (the whole box, its first row to its last, moved by `off`)
    d = int(sum((tall[r + off, x0:x0 + 256] != nobox[r, x0:x0 + 256]).any(1).sum()
                for r in range(theirs[0], theirs[-1] + 1) if 0 <= r + off < H))
    return ('display-tall: %s %dx%d: the box on rows %d-%d (without R5 %d-%d), its 256 columns == the box (%d px differ)'
            % (case, W, H, theirs[0] + off, theirs[-1] + off, theirs[0], theirs[-1], d))


def fnv(a):
    h = 2166136261                                                          # (FNV-1a/32: a pin)
    for b in a.tobytes():
        h = ((h ^ b) * 16777619) & 0xFFFFFFFF
    return h


def boxes_moved(tall, nobox, x0):
    # (the boxes: the rows that differ between the two runs whose middle 256 columns the other run shows on another
    #  row; each box a run of such rows, moved as a whole)
    H = tall.shape[0]
    diff = [r for r in range(H) if (tall[r] != nobox[r]).any()]
    def boxrows(a, b):
        keys = {}
        for q in range(H):
            keys.setdefault(b[q, x0:x0 + 256].tobytes(), q)
        return [r for r in diff if keys.get(a[r, x0:x0 + 256].tobytes(), r) != r]
    return diff, boxrows(tall, nobox), boxrows(nobox, tall)


def fight(case, tmp):
    at = FIGHT_CASES[case]
    if not os.path.exists(os.path.join(ROOT, FIGHT_SEED)):
        return 'display-tall: %s: SKIP, no %s (tools/fixtures.py make %s)' % (case, FIGHT_SEED, FIGHT_SEED)
    args, env = fight_args(case, tmp)
    tall = run(args, at, ini(tmp, 'd', 'display', 'sides'), tmp, 't' + case, env)
    bare = run(args, at, ini(tmp, 'd', 'display', 'sides'), tmp, 'f' + case, dict(env, CT_TALL_NOBATTLE='1'))
    nobox = run(args, at, ini(tmp, 'd', 'display', 'sides'), tmp, 'x' + case, dict(env, CT_TALL_NOBOX='1'))
    nofx = run(args, at, ini(tmp, 'd', 'display', 'sides'), tmp, 'e' + case, dict(env, CT_TALL_NOFX='1'))
    if tall is None or bare is None or nobox is None or nofx is None:
        return 'display-tall: %s: a picture is missing' % case
    H, W = tall.shape[:2]
    x0 = (W - 256) // 2
    dump = os.environ.get('DISPLAY_TALL_DUMP')
    if dump:
        from PIL import Image
        os.makedirs(dump, exist_ok=True)
        for nm, a in (('display', tall), ('nobattle', bare), ('nobox', nobox)):
            Image.fromarray(np.ascontiguousarray(a)).save(os.path.join(dump, '%s_%s.png' % (case, nm)))
    lit = [r for r in range(H) if bare[r].any()]       # (the view: the run without R6 lights only its 224 lines)
    if not lit:
        return 'display-tall: %s %dx%d: the view not found' % (case, W, H)
    vb = min(lit[0], H - 224)                           # (...and in the R6 picture, its lines 0-210 where they fit best)
    vy = min(range(H - 224 + 1), key=lambda r: int((nobox[r:r + 211, x0:x0 + 256] != bare[vb:vb + 211, x0:x0 + 256]).any(2).sum()))
    rows = [r for r in range(H) if r < vy or r >= vy + 224]
    diff, mine, theirs = boxes_moved(tall, nobox, x0)
    if not mine or not theirs:
        box = 'no box moved'
    else:
        off = mine[0] - theirs[0]
        d = int(sum((tall[r + off, x0:x0 + 256] != nobox[r, x0:x0 + 256]).any(1).sum()
                    for r in range(theirs[0], theirs[-1] + 1) if 0 <= r + off < H))
        box = 'the HUD on rows %d-%d (without R5 %d-%d), %d px differ' % (theirs[0] + off, theirs[-1] + off, theirs[0], theirs[-1], d)
    fx = int((tall[rows] != nofx[rows]).any(2).sum())  # (the fight's own effects in the extra lines: against CT_TALL_NOFX)
    return ('display-tall: %s %dx%d: the view from row %d; extra %d lines, %d black px (without R6 %d), fnv %08X; %s; '
            'effects %d px'
            % (case, W, H, vy, len(rows), int((~nobox[rows].any(2)).sum()), int((~bare[rows].any(2)).sum()),
               fnv(nobox[rows]), box, fx))


def world(case, tmp):
    at = WORLD_CASES[case]
    if not os.path.exists(os.path.join(ROOT, WORLD_SEED)):
        return 'display-tall: %s: SKIP, no %s (tools/fixtures.py make %s)' % (case, WORLD_SEED, WORLD_SEED)
    args = ['--loadwram', WORLD_SEED]
    tall = run(args, at, ini(tmp, 'd', 'display', 'sides'), tmp, 't' + case)
    bare = run(args, at, ini(tmp, 'd', 'display', 'sides'), tmp, 'w' + case, {'CT_TALL_NOWORLD': '1'})
    if tall is None or bare is None:
        return 'display-tall: %s: a picture is missing' % case
    H, W = tall.shape[:2]
    vy = (H - 224) // 2
    dump = os.environ.get('DISPLAY_TALL_DUMP')
    if dump:
        from PIL import Image
        os.makedirs(dump, exist_ok=True)
        for nm, a in (('display', tall), ('noworld', bare)):
            Image.fromarray(np.ascontiguousarray(a)).save(os.path.join(dump, '%s_%s.png' % (case, nm)))
    rows = [r for r in range(H) if r < vy or r >= vy + 224]
    view = int((tall[vy:vy + 224] != bare[vy:vy + 224]).any(2).sum())      # (the view: only the placard moved)
    h = fnv(tall[rows])                                                     # (the extra lines: a pin)
    return ('display-tall: %s %dx%d: the view from row %d, %d px differ from it without R6 (the era placard moved); '
            'extra %d lines, %d black px (without R6 %d), fnv %08X'
            % (case, W, H, vy, view, len(rows), int((~tall[rows].any(2)).sum()), int((~bare[rows].any(2)).sum()), h))


def narrow(case, tmp):
    at = NARROW_CASES[case]
    if not os.path.exists(os.path.join(ROOT, WORLD_SEED)):
        return 'display-tall: %s: SKIP, no %s (tools/fixtures.py make %s)' % (case, WORLD_SEED, WORLD_SEED)
    args = ['--loadwram', WORLD_SEED]
    tall = run(args, at, ini(tmp, 'd', 'display', 'sides'), tmp, 't' + case, size='768x1024')
    wide = run(args, at, ini(tmp, 'd', 'display', 'sides'), tmp, 'w' + case, size='1000x1024')
    base = run(args, at, ini(tmp, 'o', 'off', 'sides'), tmp, 'o' + case)
    if tall is None or wide is None or base is None:
        return 'display-tall: %s: a picture is missing' % case
    H, W = tall.shape[:2]
    if wide.shape[0] != H or W != 256:
        return 'display-tall: %s: pictures of %dx%d and %dx%d' % (case, W, H, wide.shape[1], wide.shape[0])
    vy, x0 = (H - 224) // 2, (wide.shape[1] - 256) // 2
    dy = H - 224 - vy                                                       # (the placard keeps its place against the bottom)
    ys, xs = np.where((tall[vy:vy + 211] != base[:211]).any(2))             # (the view: the placard's pixels alone)
    if not len(ys):
        return 'display-tall: %s: no placard' % case
    low = int((tall[ys + vy + dy, xs] == base[ys, xs]).all(1).sum())
    d = (tall != wide[:, x0:x0 + 256]).any(2)
    d[vy:vy + 211] = False
    y0, y1 = int(ys.min()) + vy + dy, int(ys.max()) + vy + dy
    d[y0:y1 + 1, :int(xs.max()) + 1] = False                                # (its place: the wider picture has it further left)
    return ('display-tall: %s %dx%d: the view differs from the 256 picture by %d px, all on its lines %d-%d (the era placard); '
            '%d of them stand %d lines lower; the other lines == the %d-wide picture (%d px differ)'
            % (case, W, H, len(ys), int(ys.min()), int(ys.max()), low, dy, wide.shape[1], int(d.sum())))


def fight_narrow(case, tmp):
    at = FIGHT_NARROW_CASES[case]
    if not os.path.exists(os.path.join(ROOT, FIGHT_SEED)):
        return 'display-tall: %s: SKIP, no %s (tools/fixtures.py make %s)' % (case, FIGHT_SEED, FIGHT_SEED)
    args, env = fight_args('fight-flare' if case == 'fight-narrow' else 'fight', tmp)
    if case == 'flee-narrow':
        env = dict(env, CT_HOLDBTN='30@250:900', CT_BATTLE_SCRIPT='n:1400')   # (L + R held: wide_sides_cmp.py's flee)
    d = ini(tmp, 'd', 'display', 'sides')
    tall = run(args, at, d, tmp, 't' + case, env, size='768x1024')
    nofx = run(args, at, d, tmp, 'e' + case, dict(env, CT_TALL_NOFX='1'), size='768x1024')
    wide = run(args, at, d, tmp, 'w' + case, env, size='1000x1024')
    if tall is None or nofx is None or wide is None:
        return 'display-tall: %s: a picture is missing' % case
    H, W = tall.shape[:2]
    if wide.shape[0] != H or W != 256:
        return 'display-tall: %s: pictures of %dx%d and %dx%d' % (case, W, H, wide.shape[1], wide.shape[0])
    dump = os.environ.get('DISPLAY_TALL_DUMP')
    if dump:
        from PIL import Image
        os.makedirs(dump, exist_ok=True)
        for nm, a in (('display', tall), ('nofx', nofx), ('wide', wide)):
            Image.fromarray(np.ascontiguousarray(a)).save(os.path.join(dump, '%s_%s.png' % (case, nm)))
    vy = H - 224                                       # (the camera at the room's bottom: every extra line above the view)
    x0 = min(range(wide.shape[1] - 255),               # (where the wider picture has the view: its camera stops at the room's side)
             key=lambda x: int((tall[vy:vy + 160] != wide[vy:vy + 160, x:x + 256]).any(2).sum()))
    d = (tall != wide[:, x0:x0 + 256]).any(2)
    return ('display-tall: %s %dx%d: the effects change %d px of the %d extra lines and %d px of the view; against the %d-wide '
            'picture, from its column %d, %d px of the extra lines and %d px of the view above the HUD differ'
            % (case, W, H, int((tall[:vy] != nofx[:vy]).any(2).sum()), vy, int((tall[vy:] != nofx[vy:]).any(2).sum()),
               wide.shape[1], x0, int(d[:vy].sum()), int(d[vy:vy + 160].sum())))


def stage(case, tmp):
    at = STAGE_CASES[case]
    args, env, need = stage_run(case)
    for f in need:
        if not os.path.exists(os.path.join(ROOT, f)):
            return 'display-tall: %s: SKIP, no %s (tools/fixtures.py make %s)' % (case, f, f)
    tall = run(args, at, ini(tmp, 'd', 'display', 'sides'), tmp, 't' + case, env)
    bare = run(args, at, ini(tmp, 'd', 'display', 'sides'), tmp, 's' + case, dict(env, CT_TALL_NOSTAGE='1'))
    if tall is None or bare is None:
        return 'display-tall: %s: a picture is missing' % case
    H, W = tall.shape[:2]
    vy = (H - 224) // 2
    dump = os.environ.get('DISPLAY_TALL_DUMP')
    if dump:
        from PIL import Image
        os.makedirs(dump, exist_ok=True)
        for nm, a in (('display', tall), ('nostage', bare)):
            Image.fromarray(np.ascontiguousarray(a)).save(os.path.join(dump, '%s_%s.png' % (case, nm)))
    rows = [r for r in range(H) if r < vy or r >= vy + 224]
    view = int((tall[vy:vy + 224] != bare[vy:vy + 224]).any(2).sum())      # (the view: untouched)
    # (the lines next to the view go on from its first and last lines: how many columns of the nearest extra line have the
    #  view's edge line's colour)
    near = int((tall[vy - 1] == tall[vy]).all(1).sum()) + int((tall[vy + 224] == tall[vy + 223]).all(1).sum())
    return ('display-tall: %s %dx%d: the view from row %d, %d px differ from it without R6; extra %d lines, %d black px '
            '(without R6 %d), %d of %d columns go on from the view\'s edge lines, fnv %08X'
            % (case, W, H, vy, view, len(rows), int((~tall[rows].any(2)).sum()), int((~bare[rows].any(2)).sum()),
               near, 2 * W, fnv(tall[rows])))


def screen(tmp, tag):
    from PIL import Image
    a = np.array(Image.open(os.path.join(tmp, tag + '.bmp')).convert('RGB'))
    k = a.shape[0] // 270
    return a[::k, ::k]


def title(case, tmp):
    at = TITLE_CASES[case]
    env = {'CT_NOPACE': '1', 'CT_SRAM_FRESH': '1'}
    if run(['--boot'], at, ini(tmp, 'd', 'display', 'sides'), tmp, 't' + case, env) is None:
        return 'display-tall: %s: a picture is missing' % case
    run(['--boot'], at, ini(tmp, 'd', 'display', 'sides'), tmp, 'n' + case, dict(env, CT_TALL_NOTITLE='1'))
    tall, bare = screen(tmp, 't' + case), screen(tmp, 'n' + case)
    H, W = tall.shape[:2]
    vy = (H - 224) // 2
    dump = os.environ.get('DISPLAY_TALL_DUMP')
    if dump:
        from PIL import Image
        os.makedirs(dump, exist_ok=True)
        for nm, a in (('display', tall), ('notitle', bare)):
            Image.fromarray(np.ascontiguousarray(a)).save(os.path.join(dump, '%s_%s.png' % (case, nm)))
    rows = [r for r in range(H) if r < vy or r >= vy + 224]
    view = int((tall[vy:vy + 224] != bare[vy:vy + 224]).any(2).sum())
    return ('display-tall: %s %dx%d: the view from row %d, %d px differ from it without R6; extra %d lines, %d px drawn '
            '(without R6 %d), fnv %08X'
            % (case, W, H, vy, view, len(rows), int(tall[rows].any(2).sum()), int(bare[rows].any(2).sum()), fnv(tall[rows])))


# Window 1 in the extra lines: the scene and C0/21E1's entry poked ($0139).
WINDOW_CASES = {'iris': ('5', '01'), 'disc': ('423', '09'), 'figure': ('129', '01'), 'behind': ('5', '09')}


def figures(case, tmp):
    scene, entry = WINDOW_CASES[case]
    args, at, poked, env = ['--scene', scene, '--walkscript', '.:200'], 149, 100, {'CT_NOPACE': '1'}
    if case == 'behind':
        import field_colcircle_cmp as R
        args, at, poked = ['--scene', R.SCENE, '--loadwram', R.LAKEWRAM, '--walkscript', '.:460'], 400, R.AT
        env['CT_AUDIO_SEEDSTATE'] = R.STATE
    px = []
    for k, poke in enumerate(({'CT_POKEWRAM': '7E0139=' + entry, 'CT_POKEWRAM_AT': str(poked)}, {})):
        a, b = (run(args, at, ini(tmp, 'd', 'display', 'sides'), tmp, '%s%d%s' % (case, k, t), dict(env, **poke, **e))
                for t, e in (('a', {}), ('b', {'CT_TALL_NOOBJ': '1'})))
        if a is None or b is None:
            return 'display-tall: %s: a picture is missing' % case
        H, W = a.shape[:2]
        d, vy = (a != b).any(2), (H - 224) // 2
        px.append(int(d[:vy].sum() + d[vy + 224:].sum()))
    return 'display-tall: %s %dx%d: the objects drew %d px of the extra lines with the window, %d without it' % (case, W, H, *px)


def window(case, tmp):
    if case in ('figure', 'behind'):
        return figures(case, tmp)
    scene, entry = WINDOW_CASES[case]
    args = ['--scene', scene, '--walkscript', '.:200']
    on = run(args, 150, ini(tmp, 'd', 'display', 'sides'), tmp, 't' + case,
             {'CT_NOPACE': '1', 'CT_POKEWRAM': '7E0139=' + entry, 'CT_POKEWRAM_AT': '100'})
    bare = {'CT_POKEWRAM': '7E0139=' + entry, 'CT_POKEWRAM_AT': '100', 'CT_POKEWRAM_LIST': '110:7E0BDA=00'} if case == 'disc' else {}
    off = run(args, 150, ini(tmp, 'd', 'display', 'sides'), tmp, 'o' + case, dict(bare, CT_NOPACE='1'))
    if on is None or off is None:
        return 'display-tall: %s: a picture is missing' % case
    dump = os.environ.get('DISPLAY_TALL_DUMP')
    if dump:
        from PIL import Image
        os.makedirs(dump, exist_ok=True)
        for nm, a in (('window', on), ('none', off)):
            Image.fromarray(np.ascontiguousarray(a)).save(os.path.join(dump, '%s_%s.png' % (case, nm)))
    H, W = on.shape[:2]
    vy = (H - 224) // 2
    def cols(y0, y1):
        c = np.nonzero((on[y0:y1] != off[y0:y1]).any(2).any(0))[0]
        return '%d-%d' % (c.min(), c.max()) if len(c) else 'none'
    if case == 'disc':
        dark = (on[:vy] != off[:vy]).any(2)
        return ('display-tall: disc %dx%d: columns %s above the view, %s on its first line; %d px of the %d lines above it, %d of them lit'
                % (W, H, cols(0, vy), cols(vy, vy + 1), int(dark.sum()), vy, int((on[:vy].any(2) & dark).sum())))
    return ('display-tall: iris %dx%d: columns %s above the view, %s on its first line; %s on its last line, %s below it'
            % (W, H, cols(0, vy), cols(vy, vy + 1), cols(vy + 223, vy + 224), cols(vy + 224, H)))


def one(case, tmp):
    if case in WINDOW_CASES:
        return window(case, tmp)
    if case in TITLE_CASES:
        return title(case, tmp)
    if case in STAGE_CASES:
        return stage(case, tmp)
    if case in BOX_CASES:
        return box(case, tmp)
    if case in NARROW_CASES:
        return narrow(case, tmp)
    if case in FIGHT_NARROW_CASES:
        return fight_narrow(case, tmp)
    if case in WORLD_CASES:
        return world(case, tmp)
    if case in FIGHT_CASES:
        return fight(case, tmp)
    args, at = CASES[case]
    tall = run(args, at, ini(tmp, 'd', 'display', 'sides'), tmp, 't' + case)
    tallB = run(args, at, ini(tmp, 'b', 'display', 'black'), tmp, 'b' + case)
    base = run(args, at, ini(tmp, 'o', 'off', 'sides'), tmp, 'o' + case)
    bare = run(args, at, ini(tmp, 'd', 'display', 'sides'), tmp, 'n' + case, {'CT_TALL_NOOBJ': '1'})
    nofx = run(args, at, ini(tmp, 'd', 'display', 'sides'), tmp, 'e' + case, {'CT_TALL_NOFX': '1'})
    if tall is None or base is None or tallB is None or bare is None or nofx is None:
        return 'display-tall: %s: a picture is missing' % case
    H, W = tall.shape[:2]
    best = None
    for x0 in sorted(range(0, W - 256 + 1), key=lambda x: abs(x - (W - 256) // 2)):
        for vy in range(0, H - 224 + 1):
            d = int((tall[vy:vy + 211, x0:x0 + 256] != base[:211]).any(2).sum())
            if best is None or d < best[0]:
                best = (d, vy, x0)
            if d == 0:
                break
        if best[0] == 0:
            break
    d, vy, x0 = best
    dump = os.environ.get('DISPLAY_TALL_DUMP')        # (a directory: the three pictures as PNG, to look at)
    if dump:
        from PIL import Image
        os.makedirs(dump, exist_ok=True)
        for nm, a in (('display', tall), ('black', tallB), ('off', base), ('noobj', bare)):
            Image.fromarray(np.ascontiguousarray(a)).save(os.path.join(dump, '%s_%s.png' % (case, nm)))
    rows = [r for r in range(H) if r < vy or r >= vy + 224]
    ext = tall[rows] if rows else np.zeros((0, W, 3), np.uint8)
    extB = tallB[rows] if rows else ext
    low = int((~tall[vy + 211:vy + 224].any(2)).sum())
    objs = int((tall[rows] != bare[rows]).any(2).sum()) if rows else 0   # (what the objects drew there)  # (the view's lines 211-223: drawn, not the V-IRQ's blank)
    fx = int((tall[rows] != nofx[rows]).any(2).sum()) if rows else 0     # (what the per-line effects changed there)
    black = int((~ext.any(2)).sum())
    blackB = int((~extB.any(2)).sum())
    where = '' if x0 == (W - 256) // 2 else ' (the view at column %d)' % x0
    return ('display-tall: %s %dx%d: the view from row %d%s, its lines 0-210 == the 256 picture (%d px differ); '
            'its lines 211-223 %d black px; extra %d lines, %d black px, objects %d px, effects %d px | past the edge black: '
            '%d black px' % (case, W, H, vy, where, d, low, len(rows), black, objs, fx, blackB))


def main():
    cases = sys.argv[1:] or list(CASES) + list(BOX_CASES) + list(WORLD_CASES) + list(FIGHT_CASES) + list(STAGE_CASES) + list(TITLE_CASES)
    with tempfile.TemporaryDirectory() as tmp:
        for c in cases:
            print(one(c, tmp), flush=True)


if __name__ == '__main__':
    main()
