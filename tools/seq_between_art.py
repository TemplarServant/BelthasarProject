#!/usr/bin/env python3
r"""The frames between (a mod) of the sequence stages that draw their own art past the edge: entry 3 and entry 6.

    python tools/seq_between_art.py entry3|entry6 [--steam] [--exe EXE] [--keep DIR]

Entry 3 (`FF 23`, the Blackbird) with the scene adjustments, or with --steam the Steam margins (the player's own
ct_wide.dat), and entry 6 (`FF 26`, the Epoch into Lavos's shell) in any widescreen draw what lies past the 256 columns
from src/mods/scene_art.c, asked by the stage's compositor (seq_pic.h g_seqPicArt). The story's run into the stage is played at
16:9 twice through the port's own present, every presented picture dumped (CT_WIDESHOTS):

  1. with CT_SEQBETWEENCHECK=1: every stage frame redrawn at t = 256, 128 and 0 (and at 4x), the art asked again under
     the registers between. The port's `seqbetween:` lines are printed as they are: `0 differ at t=256` says each frame is
     redrawn byte for byte, sides and all, so the host shows frames between for it;
  2. without it: nothing between is drawn.

    seq-between-art: <stage> <n> pictures <w> wide, <d> differ with the frames between drawn

d = 0: asking the art between two frames leaves nothing behind (scene_art.c keeps the sky lines' scroll from one frame to
the next), so the frames that are not between are the same pictures.
"""
import argparse
import os
import shutil
import struct
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import playthrough  # noqa: E402

STAGES = {
    # name: (scene, the state's WRAM, the state, the pad, the last frame, the first frame dumped, options)
    # (the state seeds the VRAM and the sound processor: entry 6's script waits on the song's marker before it calls FF 26)
    'entry3': ('107', 'saves/blackbird_re/ff23_story_f18.lakewram', 'saves/blackbird_re/ff23_story_f18.state',
               'n:700', 700, 0, 'scene_adjustments=1\n'),
    'entry6': ('432', 'saves/lavos_re/cockpit_1b0_f1700.lakewram', 'saves/lavos_re/cockpit_1b0_f1700.state',
               ','.join(['n:30,a:2'] * 125), 1800, 1000, 'scene_adjustments=0\n'),
}


def run(exe, stage, out, between, steam):
    scene, wram, vram, pad, end, first, opts = STAGES[stage]
    os.makedirs(out)
    ini = os.path.join(out, 'o.ini')
    with open(ini, 'w') as f:
        f.write('[video]\nbackend=sdl\nfullscreen=0\nwindow_scale=1\nwidescreen=16:9\nrender_scale=1\ninterpolation=0\n'
                'vsync=0\nsteam_margins=%d\n%s' % (steam, opts))
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', CT_AUDIO_LOCKSTEP='1',
               CT_SETTINGS=ini, CT_SEED_VRAM=vram, CT_AUDIO_SEEDSTATE=vram, CT_WIDESHOTS=os.path.join(out, 'w'), CT_WIDESHOTS_EVERY='1',
               CT_WIDESHOTS_FROM=str(first), CT_OVERLAY_SHOT='%s@%d:9' % (os.path.join(out, 'end.bmp'), end), **playthrough.load_fade_env(vram))
    env.pop('CT_SEQBETWEENCHECK', None)
    if between:
        env['CT_SEQBETWEENCHECK'] = str(between)
    # (the overlay probe makes the host interactive, the only kind that reads the settings' mods; it ends the run)
    return subprocess.Popen([exe, '--assets', 'ct_assets.dat', '--scene', scene, '--loadwram', wram, '--walkscript', pad],
                            env=env, stdout=open(os.path.join(out, 'run.log'), 'wb'), stderr=subprocess.STDOUT)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('stage', choices=sorted(STAGES))
    ap.add_argument('--steam', action='store_true', help="the Steam margins too (the player's own ct_wide.dat)")
    ap.add_argument('--exe', default='build/Belthasar.exe')
    ap.add_argument('--keep', help='keep the pictures and the logs under this directory')
    ap.add_argument('--list', action='store_true', help='the stage frames one by one (CT_SEQBETWEENCHECK=2)')
    ap.add_argument('--timeout', type=int, default=600)
    o = ap.parse_args()
    exe = os.path.abspath(o.exe)
    os.chdir(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
    if o.steam and not os.path.exists(os.environ.get('CT_WIDE_DAT') or 'ct_wide.dat'):
        sys.exit("seq-between-art: no ct_wide.dat (tools/steam_wide.py makes it from the player's own copy)")
    root = os.path.abspath(o.keep) if o.keep else tempfile.mkdtemp(prefix='seq_between_art_')
    dirs = [os.path.join(root, d) for d in ('between', 'plain')]
    for d in dirs:
        shutil.rmtree(d, ignore_errors=True)
    procs = [run(exe, o.stage, d, b, int(o.steam)) for d, b in zip(dirs, (2 if o.list else 1, 0))]
    for p in procs:
        try:
            p.wait(timeout=o.timeout)
        except subprocess.TimeoutExpired:
            p.kill()
    for line in open(os.path.join(dirs[0], 'run.log'), encoding='utf-8', errors='replace'):
        if line.startswith('seqbetween'):
            print(line.rstrip())
    names = [set(f for f in os.listdir(d) if f.endswith('.raw')) for d in dirs]
    both = sorted(names[0] & names[1], key=lambda f: int(f.rsplit('_f', 1)[1][:-4]))
    data = lambda d, f: open(os.path.join(d, f), 'rb').read()
    differ = [f for f in both if data(dirs[0], f) != data(dirs[1], f)]
    wide = sorted({struct.unpack('<I', data(dirs[0], f)[:4])[0] for f in both})
    print('seq-between-art: %s%s %d pictures %s wide, %d differ with the frames between drawn%s'
          % (o.stage, ' steam' if o.steam else '', len(both), '/'.join(map(str, wide)) or '-',
             len(differ) + len(names[0] ^ names[1]), (': ' + ', '.join(differ[:6])) if differ else ''))
    if not o.keep:
        shutil.rmtree(root, ignore_errors=True)


if __name__ == '__main__':
    main()
