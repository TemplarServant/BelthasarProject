"""The frames between two frames (src/mods/motion.c CtMotRaster, a mod) put each layer back at its own level.

With nothing moved, a frame redrawn from its own owners must be the frame itself: a sprite painted back over what covers it
shows here, on every frame, moving or not (CT_MOTSTILL=1). And where a sprite is seen through the map (mixed in under its
light or its snow), the map's pixel must not stand at a level that would hide the sprite as it moves.

  chancellor  0C6, before Yakra: the table and the light are BG3's priority 1, the chancellor behind them
  trees       the attract's 0A5: BG3's priority 1 with no light, over every sprite
  hall        082 at the start of leg 24: at frame 71 a sprite in front of the foreground lies under a later one behind it,
              and the foreground shows (OBJ is settled first, by the draw order alone)
  pillars     1D0, the End of Time: sprites seen through BG1's own priority 1
  snow, wind  0F6 and 0F1 / 0F2, Death Peak: sprites through the snow
  placed, placed-1d9  1B7 in leg 31 and 1D9 in leg 131, on the frame a script puts the lead elsewhere: the frame's list held
              him at two places, and his pixels were moved by the distance between them

    python tools/motion_still_check.py [case ...]
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import playthrough as P  # noqa: E402

# case: a leg of the route and how many of its frames, or the scene, a state and the frames
CASES = {'chancellor': (198, 'saves/field_re/yakra_defeat_039.state', 2960), 'trees': (433, None, 6200),
         'hall': ('24_sanctum_hall', 200), 'pillars': ('73_ayla', 300), 'snow': ('135_death_peak_0f6', 250),
         'wind': ('134_death_peak_wind', 2800), 'placed': ('31_trial', 3600), 'placed-1d9': ('131_c_trigger', 3900)}


def leg(name, frames):
    legs = P.route()
    i = P.find(legs, name)
    pad, left = [], frames
    for b, n in legs[i]['pad']:
        if left <= 0:
            break
        pad.append((b, min(n, left)))
        left -= n
    P.TMP = tempfile.mkdtemp(prefix='motion_still_')
    try:
        P.port_timeline(P.start_of(legs, i), pad, P.last_key(legs, i))
        return P.PORT_STDOUT
    finally:
        shutil.rmtree(P.TMP, ignore_errors=True)


def scene(no, state, frames):
    shot = os.path.join(tempfile.gettempdir(), 'motion_still_%d.raw' % os.getpid())
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', CT_SRAM_FRESH='1',
               CT_FIELDSHOT=shot, CT_FIELDSHOT_AT=str(frames))
    pad = ','.join(['n:28,a:2'] * (frames // 30) + ['n:60']) if state else 'n:%d' % (frames + 60)
    try:
        return subprocess.run([P.FIELD, '--assets', 'ct_assets.dat', '--scene', str(no)] +
                              (['--loadstate', state] if state else []) + ['--walkscript', pad], cwd=P.ROOT, env=env,
                              capture_output=True, text=True, errors='replace', timeout=900).stdout
    finally:
        if os.path.exists(shot):
            os.remove(shot)


def main():
    os.environ['CT_MOTSTILL'] = '1'
    bad = 0
    for name in sys.argv[1:] or list(CASES):
        case = CASES[name]
        out = leg(*case) if len(case) == 2 else scene(*case)
        a = re.search(r'motstill: (\d+) frames, (\d+) differ \(first (-?\d+)\), (\d+) pixels \((\d+) by the whole loop\); '
                      r"sprite pixels (\d+), under BG3's front (\d+), under BG3 over all (\d+)", out)
        b = re.search(r'motstill: (\d+) of (\d+) pixels a sprite is seen through', out)
        two = re.search(r'motstill: (\d+) frames hold an object at two places', out)
        if not a or not b or not two:
            print('motion-still: %s: NO REPORT' % name)
            bad += 1
            continue
        n = list(map(int, a.groups()))
        hide, seen = map(int, b.groups())
        two = int(two[1])
        bad += n[1] != 0 or hide != 0 or two != 0
        print("motion-still: %s: %d frames, %d differ, %d px; covered by BG3 at the foreground's level %d, over all %d; "
              'seen through %d, hidden %d; at two places %d' % (name, n[0], n[1], n[3] + n[4], n[6], n[7], seen, hide, two))
    print('motion-still: ' + ('OK' if not bad else 'FAIL (%d)' % bad))
    return bad != 0


if __name__ == '__main__':
    sys.exit(main())
