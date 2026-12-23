#!/usr/bin/env python3
r"""The field's native frames between over what is composed on the map: the iris, the colour window, the caption plane, the
sprites' colour math.

    python tools/native_fx_check.py [roll] [line] [gate] [lit] [moon] [disc] [circle] [fair] [burrow] [sunkeep] [epoch] [square]     # default: all

The native drawer (src/fieldnative.c, a mod: the frames between at 60+ fps) redraws a field frame from the map's layers,
the sprites' own pixels, and the window and the captions composed over them (CtFieldNativeFx). At t = 256 and 1x it must
be the composed frame (CT_NATIVECHECK). The runs:

  roll  the staff roll's caption plane: 05B's roll from tools/caption_plane_cmp.py's seed, 1400 frames
  line  the tutorial's colour window: scene 254's line from tools/tutorial_cmp.py's seed, 380 frames
  gate  the Telepod's gate and the arrival's iris: field-scene8-gate-warp-flow's own drive, 400 frames past it
  lit   the captions and the colour window at once, the map and the sprites on the sub screen alone: scene 057's credits
        (tools/caption_plane_cmp.py 057), 900 frames
  moon  window 1 on BG3 (issue #429), C0/2514's circle: BG3 stands inside it alone. `$0139` = 07 poked in loc 109, whose
        script does the same (`FF 99`), 200 frames; the player stands on the part of the moon the window hides
  disc  the same window from C0/2589 (`$0139` = 09, `FF 9A`): BG3 stands outside it alone, the rest on the sub screen.
        Poked in loc 005 from tools/field_colcircle_cmp.py's state, 500 frames: a figure walks through the circle late
  circle  window 1 on BG1 alone (issue #438), C0/264F's circle (`$0139` = 0C, `FF 9E`): BG2 stands inside it. Poked four times
        in loc 005 from the same state, 540 frames, in the widescreen: at 256 columns this drawer is not used there (BG2
        scrolls a line at a time). `FF 9E`'s own room, loc 0AC, cannot show it: its BG2 has the backdrop's colour there

and the light over the figures (issue #422), each from the start of a leg of the playthrough's route (LEGS):

  fair      050, the fair at the end of the game: the sub screen added to them and to the map (`$0BE0` = 17), no window
  burrow    08D, Frog's Burrow: the same, halved (52)
  sunkeep   147, the Sun Keep of 65,000,000 B.C.: the sub screen on them and on part of the map (13)
  epoch     179, the Epoch: a colour window, and nothing outside it (97)
  square    051, the last talk: a colour window that adds the sub screen (17), so the map takes it inside the window only

and the light over the figures (issue #422), each from the start of a leg of the playthrough's route (LEGS):

  fair      050, the fair at the end of the game: the sub screen added to them and to the map (`$0BE0` = 17), no window
  burrow    08D, Frog's Burrow: the same, halved (52)
  sunkeep   147, the Sun Keep of 65,000,000 B.C.: the sub screen on them and on part of the map (13)
  epoch     179, the Epoch: a colour window, and nothing outside it (97)
  square    051, the last talk: a colour window that adds the sub screen (17), so the map takes it inside the window only

and each prints the drawer's own counts:

  native-fx: roll: effects 1300 frames, 0 differ, 0 px (caption); every field frame 1000, 0 differ, 0 px

(the counts are printed every 100 effect frames / every 500 field frames: a run shorter than 500 has no field line)
"""
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


# case: the leg, how many of its frames, the present the comparison starts at
LEGS = {'fair': ('160_fair_farewells_the_end', 620, 0), 'burrow': ('71_melchior', 1020, 0), 'sunkeep': ('98_tyrano_lair_door', 720, 0),
        'epoch': ('128_epoch_d2', 320, 0), 'square': ('160_fair_farewells_the_end', 15720, 15300)}


def leg(name):
    """The drawer's lines over the first frames of a leg."""
    import playthrough as P
    legs = P.route()
    i = P.find(legs, LEGS[name][0])
    pad, left = [], LEGS[name][1]
    for b, n in legs[i]['pad']:
        if left <= 0:
            break
        pad.append((b, min(n, left)))
        left -= n
    P.TMP = tempfile.mkdtemp(prefix='native_fx_')
    os.environ['CT_NATIVECHECK'] = '1@%d' % LEGS[name][2]
    try:
        P.port_timeline(P.start_of(legs, i), pad, P.last_key(legs, i))
        return P.PORT_STDOUT
    finally:
        shutil.rmtree(P.TMP, ignore_errors=True)


def run(argv, extra):
    env = dict(os.environ); env.update(extra)
    env.update(SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', CT_NATIVECHECK='1')
    out = subprocess.run([os.path.join(ROOT, 'build', 'Belthasar.exe')] + argv, cwd=ROOT, env=env, capture_output=True,
                         text=True, errors='replace', timeout=1200).stdout
    return counts(out)


def counts(out):
    fx = re.findall(r'nativecheck-fx: (\d+) frames \(iris (\d) bg3 (\d) colour (\d) caption (\d) sprites (\d) now\), (\d+) differ, (\d+) px', out)
    al = re.findall(r'nativecheck: (\d+) frames, (\d+) differ, (\d+) px', out)
    kinds = [k for i, k in enumerate(('iris', 'BG3 window', 'colour', 'caption', 'sprites'), 1) if any(m[i] == '1' for m in fx)]
    return (fx[-1], ', '.join(kinds)) if fx else None, al[-1] if al else None


def case(name):
    if name == 'roll':
        import caption_plane_cmp as C
        return (['--assets', 'ct_assets.dat', '--scene', '91', '--loadwram', C.ensure_seed(), '--walkscript', '.:1500'],
                {'CT_AUDIO_SEEDSTATE': C.STATE, 'CT_SHOTS': os.path.join(ROOT, 'build', '_nfx'), 'CT_SHOTS_AT': '1400',
                 'CT_SHOTS_EXIT': '1'})
    if name == 'lit':
        import caption_plane_cmp as C
        return (['--assets', 'ct_assets.dat', '--scene', '91', '--loadwram', C.ensure_seed(0x57), '--walkscript', '.:1000'],
                {'CT_AUDIO_SEEDSTATE': C.STATE, 'CT_SHOTS': os.path.join(ROOT, 'build', '_nfx'), 'CT_SHOTS_AT': '950',
                 'CT_SHOTS_EXIT': '1'})
    if name in ('moon', 'disc'):
        import field_colcircle_cmp as R
        env = {'CT_POKEWRAM': '7E0139=07' if name == 'moon' else '7E0139=09', 'CT_POKEWRAM_AT': str(R.AT),
               'CT_SHOTS': os.path.join(ROOT, 'build', '_nfx'), 'CT_SHOTS_AT': '380' if name == 'moon' else '700', 'CT_SHOTS_EXIT': '1'}
        if name == 'moon':
            return ['--assets', 'ct_assets.dat', '--scene', '265', '--at', '45', '40', '--walkscript', '.:400'], env
        return (['--assets', 'ct_assets.dat', '--scene', R.SCENE, '--loadwram', R.LAKEWRAM, '--walkscript', '.:760'],
                dict(env, CT_AUDIO_SEEDSTATE=R.STATE))
    if name == 'circle':
        import field_colcircle_cmp as R
        d = os.path.join(ROOT, 'build', '_nfx_wide'); ini = os.path.join(d, 'wide.ini')
        os.makedirs(d, exist_ok=True)
        open(ini, 'w').write('[video]\nvsync=0\nwindow_scale=1\nscale=integer\naspect=pixel\nfilter=nearest\nwidescreen=16:9\n')
        # (CT_OVERLAY_SHOT lets a hidden run take the options; its frame is never reached)
        return (['--assets', 'ct_assets.dat', '--scene', R.SCENE, '--loadwram', R.LAKEWRAM, '--walkscript', '.:560'],
                {'CT_AUDIO_SEEDSTATE': R.STATE, 'CT_SETTINGS': ini, 'CT_OVERLAY_SHOT': os.path.join(d, 'end.bmp') + '@99999:9',
                 'CT_POKEWRAM_LIST': ';'.join('%d:7E0139=0C' % f for f in (30, 150, 270, 390)),
                 'CT_SHOTS': os.path.join(ROOT, 'build', '_nfx'), 'CT_SHOTS_AT': '540', 'CT_SHOTS_EXIT': '1'})
    if name == 'line':
        import tutorial_cmp as T
        _, lw = T.ensure_seed('line')
        phase = T.SEGMENTS['line'][0] % (T.PER + T.PRESS)
        return (['--assets', 'ct_assets.dat', '--scene', '254', '--loadwram', lw, '--walkscript', T.walk(400, phase)],
                {'CT_SHOTS': os.path.join(ROOT, 'build', '_nfx'), 'CT_SHOTS_AT': '380', 'CT_SHOTS_EXIT': '1'})
    chk = [c for c in json.load(open(os.path.join(ROOT, 'tools', 'regress_checks.json'), encoding='utf-8'))['checks']
           if c['name'] == 'field-scene8-gate-warp-flow'][0]
    argv = list(chk['argv'][1:]); i = argv.index('--frames'); argv[i + 1] = str(int(argv[i + 1]) + 400)
    return argv, dict(chk.get('env', {}))


def main():
    for name in sys.argv[1:] or ['roll', 'line', 'gate', 'lit', 'moon', 'disc', 'circle', *LEGS]:
        fx, al = counts(leg(name)) if name in LEGS else run(*case(name))
        tail = '; every field frame %s, %s differ, %s px' % al if al else ''
        if not fx:
            print('native-fx: %s: no native frame with an effect was checked%s' % (name, tail)); continue
        (n, *_, bad, px), kinds = fx
        print('native-fx: %s: effects %s frames, %s differ, %s px (%s)%s' % (name, n, bad, px, kinds, tail))
    return 0


if __name__ == '__main__':
    sys.exit(main())
