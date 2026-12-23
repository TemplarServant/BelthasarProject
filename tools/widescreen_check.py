#!/usr/bin/env python3
r"""The widescreen field against the SNES's 256 columns: the view in its middle must be the same picture.

    python tools/widescreen_check.py [scene ...]

For each scene (default 5 6 112) runs Belthasar twice with a settings file (CT_SETTINGS) -- widescreen 16:9 and off, the
window at x1 with the picture at integer scale, so the window's pixels are the picture's -- and saves the frame at f150
without the overlay (CT_OVERLAY_SHOT ...:9, under the dummy video driver). Then:

    widescreen: scene <n> <w>x224: the middle 256 == the 256 picture (<d> px differ); sides <s> px, <b> black

The sides' black pixels are the room's end (the scroll mask): a room no wider than the screen shows nothing beside it.

More cases (in the default set) need a seed and a frame of their own: `roll`, the staff roll's caption plane (scene
05B's roll from tools/caption_plane_cmp.py's seed), f450; `line`, the tutorial's colour window (scene 254's line from
tools/tutorial_cmp.py's seed), f100 -- both must write their rows with the wide picture's stride; and `forest`, a live
battle (scene 19 from saves/battle_re/forest_pre_wrapped.lakewram, A mashed), f300: the arena is composed wide round
the battle's own 256 view. A room as wide as its map ends at its edge like any other: black past it but for a
background layer. The widescreen's camera is the Steam release's clamped one: at a room's edge the room's edge stands
at the wide screen's edge and the view slides off the middle (`5-edge`, the fair with Crono at its left edge: the view
at x 0; the forest's fight at f300). When the view stands off the middle the line says where (the screen-fixed boxes
stay at the middle: what still differs there). `fast-credits` (not in the default set) is $C3 entry 13's last screen (loc
157's `FF 2D`), f700: its names and its closing words are one screen wide and its stars are sprites, so the sides are black.
`defeat`: that fight lost, f780, the picture held after
it: the fighters stand on the arena.
"""
import atexit
import os
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from backends_compare import read_bmp


def case(scene):
    """(argv after --assets, frame, extra env) for a scene number or a named case."""
    if scene == 'roll':
        import caption_plane_cmp as C
        return (['--scene', '91', '--loadwram', C.ensure_seed(), '--walkscript', '.:1000'], 450,
                {'CT_AUDIO_SEEDSTATE': C.STATE})
    if scene == 'line':
        import tutorial_cmp as T
        _, lw = T.ensure_seed('line')
        phase = T.SEGMENTS['line'][0] % (T.PER + T.PRESS)
        return (['--scene', '254', '--loadwram', lw, '--walkscript', T.walk(140, phase)], 100, {})
    if scene == 'forest':                          # a live battle (the arena wide: the field map, BG3 and its math)
        return (['--scene', '19', '--loadwram', 'saves/battle_re/forest_pre_wrapped.lakewram'], 300,
                {'CT_BATTLE_MASHA': '1', 'CT_NOPACE': '1'})
    if scene == 'fast-credits':                    # FF 2D's last screen: "The End" and the names, one screen wide each
        return (['--scene', '343', '--loadwram', 'saves/ending_re/dev_room_talks_done.lakewram', '--walkscript',
                 'n:10' + ',n:38,a:2' * 7 + ',n:1000'], 700, {'CT_NOPACE': '1'})
    if scene == 'defeat':                          # the same fight lost (the party at 1 HP from f80): the picture held after it
        return (['--scene', '19', '--loadwram', 'saves/battle_re/forest_pre_wrapped.lakewram'], 780,
                {'CT_POKEWRAM': '5E30=01,5E31=00,5EB0=01,5EB1=00,5F30=01,5F31=00', 'CT_POKEWRAM_AT': '80', 'CT_NOPACE': '1'})
    if scene == '5-edge':                          # the fair (768 wide) with Crono at its left edge: the camera stops
        return (['--scene', '5', '--at', '40', '500'], 120, {})
    return (['--scene', str(scene)], 150, {})


def shot(scene, wide, d):
    ini = os.path.join(d, 'w%s_%s.ini' % (wide, scene)); bmp = os.path.join(d, 'w%s_%s.bmp' % (wide, scene))
    open(ini, 'w').write('[video]\nwindow_scale=1\nscale=integer\naspect=pixel\nfilter=nearest\nwidescreen=%s\n' % wide)
    args, at, extra = case(scene)
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOAUDIO='1', CT_SETTINGS=ini,
               CT_OVERLAY_SHOT=bmp + '@%d:9' % at, **extra)
    subprocess.run([os.path.abspath('build/Belthasar.exe'), '--assets', 'ct_assets.dat'] + args,
                   env=env, capture_output=True, text=True, errors='replace', timeout=300)
    return read_bmp(bmp) if os.path.exists(bmp) else None


def main():
    scenes = sys.argv[1:] or ['5', '5-edge', '6', '112', 'roll', 'line', 'forest', 'defeat']
    d = tempfile.mkdtemp(prefix='ct_wide_')
    atexit.register(shutil.rmtree, d, True)   # the pictures and settings are read here, never kept
    for sc in scenes:
        a, b = shot(sc, '16:9', d), shot(sc, 'off', d)
        if not a or not b:
            print('widescreen: scene %s: a shot is missing' % sc); continue
        (w, h, pw), (nw, nh, pn) = a, b
        x0 = (w - nw) // 2

        def differ(v0):
            return sum(1 for y in range(h) for x in range(nw)
                       if pw[(y * w + v0 + x) * 3:(y * w + v0 + x) * 3 + 3] != pn[(y * nw + x) * 3:(y * nw + x) * 3 + 3])
        diff = differ(x0)
        where = ''
        if diff:                                   # the camera stopped at a room's edge: where the world's view stands
            best = min(range(0, w - nw + 1), key=differ)
            if best != x0:
                where = "; the view stands at x %d (the camera at the room's edge), %d px differ there" % (best, differ(best))
        side = [(y, x) for y in range(h) for x in list(range(x0)) + list(range(x0 + nw, w))]
        black = sum(1 for y, x in side if y < 211 and pw[(y * w + x) * 3:(y * w + x) * 3 + 3] == b'\0\0\0')
        print('widescreen: scene %s %dx%d: the middle %d %s the %d picture (%d px differ); sides %d px, %d black%s'
              % (sc, w, h, nw, '==' if diff == 0 else '!=', nw, diff, len(side), black, where))
        if sc == 'forest':                         # the HUD strip (rows 160-207) stays at the middle whole, wherever the
            hud = sum(1 for y in range(160, 208) for x in range(nw)   # camera stopped: none of the arena through it
                      if pw[(y * w + x0 + x) * 3:(y * w + x0 + x) * 3 + 3] != pn[(y * nw + x) * 3:(y * nw + x) * 3 + 3])
            print('widescreen: scene forest: the HUD rows 160-207 at the middle: %d px differ' % hud)
    return 0


if __name__ == '__main__':
    sys.exit(main())
