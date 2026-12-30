#!/usr/bin/env python3
r"""The endings' staff roll -- the caption plane (BG3 through WRAM) -- port against the rule's cartridge, every frame, the
whole picture.

    python tools/caption_plane_cmp.py                 the graded segments (below)
    python tools/caption_plane_cmp.py <first> <last>  one span at the plain alignment, every differing frame listed
    python tools/caption_plane_cmp.py 057 [<first> <last>]   scene 057's credits, by the same exit (default 9 900)
    python tools/caption_plane_cmp.py 0F6             a sprite under BG3 and the colour window, by the same exit
    python tools/caption_plane_cmp.py held            the sprites on the frame of a caption's clear, by the same exit
    python tools/caption_plane_cmp.py held-mods       ...and what the mods draw beside them (the port alone)

The roll is scenes 05B-05F: each fn0 runs `29 xx` (C0/3E84: the caption font to BG3's characters, $0BE9 -> BG3SC's size
at the load's C0/0AFE), obj1's function `2C 00 00 / 2A / 2B` clears BG3's two tilemap halves (C0/274D -> C0/75A0 ->
the NMI's C0/7F5D / 7F58) and writes the credits a line a frame (`2F col row / 32`: C0/278F from the ASCII table $FD:A000
into $7E:D800, the NMI's C0/EC77 to VRAM $0BE5). disasm/notes/field_caption_plane.md.

The cartridge state saves/field_re/s5b_roll_f2280.state is made when missing: `--teleport 91 8 8 0` from
saves/field_re/s19_power_tab.state (scene 05B, "PRODUCER"), then 2280 frames with no keys, 30 before 05B's own exit to
05C. The port is seeded from its WRAM (--loadwram) and its SPC (CT_AUDIO_SEEDSTATE) and runs the exits, the loads (fn0's
op 0x29 -> the font into its VRAM image), the clears and the lines itself -- a seed has no VRAM, so the plane must be
built by the port's own machine. Port frame k is set beside the cartridge's `--peek` k + 2 + d (the alignment P + 2,
docs/TESTING.md), the whole 256x224.

d is each scene's own: the exits are `E1` (C0/3B4B), whose C0/3B71 `LDA $4210 / BPL` spins on the NMI flag the field
NMI's own read races. The rule decides that race for the poll (disasm/notes/oracle_rdnmi_rule.md), so under it both
are 0; the tool still finds d per scene (-5..9, the most identical frames) and prints it:
  caption-plane: <scene> d=+<d> <k>/<n> frames identical, <c> with captions
05D is graded to its exit (the port leaves it after f1348): its NPCs are loaded hidden and shown by obj1's `7C`; obj6's
sprite 186 (`82 B3`) comes from the extractor's sweep of every scene's loads (sec. 9).

057 (scene 87, an ending's credits): BG3 alone is on the main screen (`$212C` 04), and the map and the sprites reach the
picture only through the sum with the sub screen (`$212D` 13), which the colour window allows inside a rectangle. Both
sides get there through 05B's own exit with one byte of it changed, the location (`E1 5C 00 08 08` -> `E1 57 ..`,
$7F:22D6): PEEK_POKE on the cartridge, the same byte in the port's seed. The port loads the scene itself. Prints
  caption-window: 057 <k>/<n> frames identical at d=+0
at that one alignment, so a caption that comes or goes a frame apart from the rest is a differing frame. Sec. 10.

0F6 (a snow storm on BG3, over the map and the sprites): the exit's arrival tile is changed too, so that the lead stands in
the view, and at frame 150 both sides take `FF 97`'s stores (PEEK_POKE_AT, CT_POKEWRAM_AT): C0/232A opens the colour window
as a circle on him. Outside it the storm alone shows. Prints
  caption-window: 0F6 <k>/<n> frames identical at d=+0

held: the NMI that uploads a clear ($46 bits 08 / 10) leaves by `BRL C0/EC15`, before the OAM's DMA and the OBJ tiles': the
cartridge shows the clear with the sprites of the frame before. Scenes 0FC, 02C, 0F0 and 056 round such frames, with
something moving on them. Sec. 11. Prints, per scene,
  caption-held: <scene> <k>/<n> frames identical at d=+0, $09A0 on <q>/<n>; the cartridge kept <what> on <frames>
with the upload queue's mark $09A0, which that NMI leaves set (CT_FIELD_MEMMON). The last part is read off the cartridge
alone: an OAM that is not the mirror $7E:0700 the frame before left (the bytes), an upload queue still waiting ("tiles").

held-mods: on such a frame nothing a mod draws may move either. The picture at 16:9 (02C, a figure beside the view) and on a
1920 x 1080 screen (0FC, one across the view's last line) against the frame before and the frame after; and 02C's frame
after a clear put back by the frames between's owners (CT_MOTCHECK).

Regression checks: field-caption-plane-staff-roll-vs-rule-cartridge, field-caption-under-the-colour-window-vs-rule-cartridge,
field-sprite-under-bg3-by-the-colour-window-vs-rule-cartridge, field-sprites-on-a-caption-clear-vs-rule-cartridge,
field-mods-on-a-caption-clear.
"""
import atexit
import os
import re
import shutil
import struct
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ctlib import peekshots  # noqa: E402
from ctlib.workdir import run_folder  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CT = os.path.join(ROOT, 'build', 'ct.exe')
FIELD = os.path.join(ROOT, 'build', 'Belthasar.exe')
OUT = os.path.join(ROOT, run_folder('_caption_plane'))   # (its own: three checks run at once)
STATE = os.path.join(ROOT, 'saves', 'field_re', 's5b_roll_f2280.state')
BASE = os.path.join(ROOT, 'saves', 'field_re', 's19_power_tab.state')
RULE = dict(os.environ, CT_ORACLE_LOGICAL='1')
W, H = 256, 224
SEGMENTS = [('05C', 40, 500), ('05D', 560, 1348)]     # port frames; 05B's are the seed's (its VRAM is not in a seed)
SHIFTS = range(-5, 10)
EXIT_LOC = 0x122D6                                     # the location byte of 05B's exit `E1 5C 00 08 08`, $7F:22D6
WINDOW_F6 = {EXIT_LOC: 0xF6, EXIT_LOC + 2: 0x28, EXIT_LOC + 3: 0x0C}           # ...and its arrival tile
CIRCLE_F6 = (150, '7E013A=88,7E013B=70,7E013C=00,7E013D=30,7E0139=04')         # C0/232A: the centre, radius 0 to 30
HELD = [(0x0FC, [(380, 400)]), (0x02C, [(1100, 1115), (1392, 1402)]), (0x0F0, [(1030, 1040), (1098, 1110)]),
        (0x056, [(2100, 2115)])]


def ensure_seed(loc=None):                              # loc: the exit's location, or {offset: byte} of the exit
    os.makedirs(OUT, exist_ok=True)
    atexit.register(shutil.rmtree, OUT, True)
    if not os.path.exists(STATE):
        tp = os.path.join(OUT, '_tp.state')
        subprocess.run([CT, '--teleport', '91', '8', '8', '0', '--from', BASE, '--frames', '200', '--out', tp],
                       cwd=ROOT, env=RULE, capture_output=True)
        subprocess.run([CT, '--peek', tp, os.path.join(OUT, '_x.raw'), '--btnscript', '0:2280'], cwd=ROOT,
                       env=dict(RULE, PEEK_SAVE=STATE), capture_output=True)
    raw = os.path.join(OUT, '_seed.raw')
    subprocess.run([CT, '--peek', STATE, raw, '--btnscript', '0:0'], cwd=ROOT, env=RULE, capture_output=True)
    pokes = {EXIT_LOC: loc} if isinstance(loc, int) else loc or {}
    lw = os.path.join(OUT, '_seed_%03X.lakewram' % pokes[EXIT_LOC] if pokes else '_seed.lakewram')
    w = bytearray(open(raw + '.wram', 'rb').read())
    if pokes and w[EXIT_LOC - 1:EXIT_LOC + 4] != b'\xe1\x5c\x00\x08\x08':
        sys.exit('caption-window: the exit is not at $%05X' % EXIT_LOC)
    for a, v in pokes.items():
        w[a] = v
    open(lw, 'wb').write(b'#lakewram\nRAM:131072:' + w)
    return lw


def poked(pokes):                                       # the same bytes as the cartridge's PEEK_POKE
    return ','.join('%X=%02X' % p for p in sorted(pokes.items()))


def field(lw, last, env, cwd=ROOT):                     # cwd: where F5 and F9 keep their ct_debug files
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', CT_AUDIO_SEEDSTATE=STATE, **env)
    env['CT_ROM'] = os.path.join(ROOT, env.get('CT_ROM') or 'Chrono_Trigger_USA_SNES.sfc')
    return subprocess.run([FIELD, '--assets', os.path.join(ROOT, 'ct_assets.dat'), '--scene', '91', '--loadwram', lw,
                           '--walkscript', '.:%d' % (last + 4)],
                          cwd=cwd, env=env, capture_output=True, text=True, errors='replace').stdout


def port(lw, frames, said=None, **env):                 # said: a list to fill with the run's printed lines
    text = field(lw, max(frames), dict(env, CT_SHOTS=os.path.join(OUT, 'p'), CT_SHOTS_AT=','.join(map(str, frames)),
                                       CT_SHOTS_EXIT='1'))
    if said is not None:
        said += text.splitlines()
    out = {}
    for k in frames:
        p = os.path.join(OUT, 'p_f%d.raw' % k)
        d = open(p, 'rb').read()
        w, h = struct.unpack('<II', d[:8])
        out[k] = d[8:8 + w * h * 3]
        os.remove(p)
    return out


def oracle(ks, env=RULE, side=None):                    # side: a dict to fill with each frame's (WRAM, OAM)
    got = peekshots.shots(STATE, '0:%d' % max(ks), ks, env=env, prefix=os.path.join(OUT, 'c'), sidecars=side is not None)
    out = {}
    for k in ks:
        if side is not None:
            side[k] = [open(got[k] + e, 'rb').read() for e in ('.wram', '.oam')]
        fb = open(got[k], 'rb').read()
        out[k] = bytes(fb[((y + 8) * 2 * 512 + x * 2) * 4 + c] for y in range(H) for x in range(W) for c in (3, 2, 1))
    peekshots.clean(got)
    return out


def caption_px(img):
    """The caption's colour at full brightness: palette 3's colours 1-3 read 7FFF (white) in 05B-05D."""
    return img.count(b'\xff\xff\xff')


def same_px(p, c):
    return sum(1 for i in range(W * H) if p[3 * i:3 * i + 3] == c[3 * i:3 * i + 3])


def credits_057(first=9, last=900):
    frames = list(range(first, last + 1))
    pp = port(ensure_seed(0x57), frames)
    cc = oracle([k + 2 for k in frames], dict(RULE, PEEK_POKE='%X=57' % EXIT_LOC))
    bad = [k for k in frames if pp[k] != cc[k + 2]]
    for k in bad[:8]:
        print('caption-window: f%d %d/%d identical' % (k, same_px(pp[k], cc[k + 2]), W * H))
    print('caption-window: 057 %d/%d frames identical at d=+0' % (len(frames) - len(bad), len(frames)))
    return 0


def window_0f6():
    at, circle = CIRCLE_F6
    frames = list(range(at - 10, at + 51))
    pp = port(ensure_seed(WINDOW_F6), frames, CT_POKEWRAM=circle, CT_POKEWRAM_AT=str(at))
    cc = oracle([k + 2 for k in frames], dict(RULE, PEEK_POKE=poked(WINDOW_F6), PEEK_POKE_AT='%d:%s' % (at, circle)))
    bad = [k for k in frames if pp[k] != cc[k + 2]]
    for k in bad[:8]:
        print('caption-window: f%d %d px differ' % (k, W * H - same_px(pp[k], cc[k + 2])))
    print('caption-window: 0F6 %d/%d frames identical at d=+0' % (len(frames) - len(bad), len(frames)))
    return 0


def queue_marks(said, last):
    """The port's $09A0 at the end of every frame, from CT_FIELD_MEMMON's lines (one where it changes)."""
    at, now, marks = {}, None, {}
    for line in said:
        m = re.match(r'fmemmon f(\d+) loc=\w+  09A0=(\w\w)', line)
        if m:
            at[int(m.group(1))] = int(m.group(2), 16)
    for k in range(last + 1):
        now = marks[k] = at.get(k, now)
    return marks


def held():
    for loc, spans in HELD:
        frames = [k for a, b in spans for k in range(a, b + 1)]
        said = []
        pp = port(ensure_seed(loc), frames, said, CT_FIELD_MEMMON='09A0:1')
        queue = queue_marks(said, max(frames))
        side, kept = {}, []
        cc = oracle(sorted({k + d for k in frames for d in (1, 2)}), dict(RULE, PEEK_POKE=poked({EXIT_LOC: loc})), side)
        for k in frames:
            w, oam = side[k + 1][0], side[k + 2][1]
            if not w[0x146] & 0x18:                    # (the job the NMI between the two frames took)
                continue
            n = sum(x != y for x, y in zip(w[0x700:0x920], oam))
            what = ['%d B of OAM' % n] * (n > 0) + ['tiles'] * (w[0x9A0] != 0)
            if what:
                kept.append('f%d (%s)' % (k, ', '.join(what)))
        bad = [k for k in frames if pp[k] != cc[k + 2]]
        for k in bad[:8]:
            print('caption-held: %03X f%d %d px differ' % (loc, k, W * H - same_px(pp[k], cc[k + 2])))
        same = sum(queue[k] == side[k + 1][0][0x9A0] for k in frames)
        print('caption-held: %03X %d/%d frames identical at d=+0, $09A0 on %d/%d; the cartridge kept its sprites on %s'
              % (loc, len(frames) - len(bad), len(frames), same, len(frames), ' '.join(kept) or 'none'))
    return 0


def wide_px(loc, f, option, size):
    """The presented picture's size, and its pixels that change into frame f and into f + 1."""
    lw, ini, pre = ensure_seed(loc), os.path.join(OUT, 'w.ini'), os.path.join(OUT, 'w')
    open(ini, 'w').write('[video]\nwindow_scale=1\nscale=integer\naspect=pixel\nfilter=nearest\nvsync=0\n'
                         'widescreen=%s\n' % option)
    env = dict(CT_SETTINGS=ini, CT_OVERLAY_SHOT=pre + '.bmp@%d:9' % (f + 3), CT_WIDESHOTS=pre, CT_WIDESHOTS_EVERY='1',
               CT_WIDESHOTS_FROM=str(f - 1))
    if size:
        env['CT_OVERLAY_SHOT_SIZE'] = size
    field(lw, f + 10, env)
    pic = [open('%s_f%d.raw' % (pre, k), 'rb').read() for k in (f - 1, f, f + 1)]
    w, h = struct.unpack('<II', pic[1][:8])
    return w, h, [sum(a[i:i + 3] != b[i:i + 3] for i in range(8, len(b), 3)) for a, b in zip(pic, pic[1:])]


def wide_f9(loc, f, last, stale, option, size):
    """F5 on f, F9 at `stale`: the pixels by which the picture and the next `last` differ from those of f on.
    In the run's own folder: at the root the keys would write over the player's captures and the one his F9 loads."""
    lw, ini, pre = ensure_seed(loc), os.path.join(OUT, 'w.ini'), os.path.join(OUT, 'w')
    open(ini, 'w').write('[video]\nwindow_scale=1\nscale=integer\naspect=pixel\nfilter=nearest\nvsync=0\n'
                         'widescreen=%s\n' % option)
    end = stale + last
    field(lw, end + 10, dict(CT_SETTINGS=ini, CT_OVERLAY_SHOT=pre + '.bmp@%d:9' % (end + 2), CT_WIDESHOTS=pre,
                             CT_WIDESHOTS_EVERY='1', CT_WIDESHOTS_FROM=str(f), CT_OVERLAY_SHOT_SIZE=size,
                             CT_DEBUG_KEYS='f5@%d,f9@%d' % (f, stale)), cwd=OUT)
    pic = lambda k: open('%s_f%d.raw' % (pre, k), 'rb').read()
    return [sum(a[i:i + 3] != b[i:i + 3] for i in range(8, len(b), 3))
            for a, b in ((pic(f + k), pic(stale + k)) for k in range(last + 1))]


def held_mods():
    for loc, f, option, size in ((0x02C, 825, '16:9', None), (0x0FC, 124, 'display', '1920x1080')):
        w, h, d = wide_px(loc, f, option, size)
        print('caption-held-mods: %03X %dx%d: %d px change into f%d, a clear\'s, %d into the next' % (loc, w, h, d[0], f, d[1]))
    print("caption-held-mods: 0FC F9 onto the frame before f124's clear: %s px off the pictures after F5"
          % wide_f9(0x0FC, 123, 2, 700, 'display', '1920x1080'))
    f = 1398
    out = field(ensure_seed(0x02C), f, dict(CT_MOTCHECK='2', CT_SHOTS=os.path.join(OUT, 'p'), CT_SHOTS_AT=str(f + 2),
                                            CT_SHOTS_EXIT='1'))
    m = re.search(r'^motion: f%d .*: plain (\d+), reprojected (\d+)' % f, out, re.M)
    print('caption-held-mods: 02C frames between: f%d, the frame after a clear, %s px moved, %s px off with each put back'
          % ((f,) + (m.groups() if m else ('?', '?'))))
    return 0


def main():
    if sys.argv[1:2] == ['057']:
        return credits_057(*map(int, sys.argv[2:4]))
    if sys.argv[1:] in (['0F6'], ['held'], ['held-mods']):
        return {'0F6': window_0f6, 'held': held, 'held-mods': held_mods}[sys.argv[1]]()
    lw = ensure_seed()
    if len(sys.argv) > 2:
        a, b = int(sys.argv[1]), int(sys.argv[2])
        frames = list(range(a, b + 1))
        pp, cc = port(lw, frames), oracle([k + 2 for k in frames])
        good = 0
        for k in frames:
            if pp[k] == cc[k + 2]:
                good += 1
            else:
                print('caption-plane: f%d %d/%d identical [%d caption px on the cartridge, %d on the port]'
                      % (k, same_px(pp[k], cc[k + 2]), W * H, caption_px(cc[k + 2]), caption_px(pp[k])))
        print('caption-plane: %d/%d frames identical' % (good, len(frames)))
        return 0
    frames = sorted({k for _, a, b in SEGMENTS for k in range(a, b + 1)})
    pp = port(lw, frames)
    cc = oracle(sorted({k + 2 + d for k in frames for d in SHIFTS}))
    for name, a, b in SEGMENTS:
        seg = range(a, b + 1)
        best = max(SHIFTS, key=lambda d: (sum(pp[k] == cc[k + 2 + d] for k in seg), -d))
        good = sum(pp[k] == cc[k + 2 + best] for k in seg)
        capt = sum(caption_px(pp[k]) > 0 and pp[k] == cc[k + 2 + best] for k in seg)
        print('caption-plane: %s d=%+d %d/%d frames identical, %d with captions' % (name, best, good, len(seg), capt))
    return 0


if __name__ == '__main__':
    sys.exit(main())
