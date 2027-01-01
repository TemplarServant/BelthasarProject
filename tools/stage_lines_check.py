#!/usr/bin/env python3
r"""The sequence stages' HDMA tables, read once a frame into per-line records (src/core/frame.h CtFrameStageLines).

    python tools/stage_lines_check.py [STAGE ...]                       the records of each stage's drive (CT_STAGELINES)
    python tools/stage_lines_check.py --against EXE [--wide] [STAGE ...]   and its pictures, against another build's

A stage is played in the port from the recipe's state before it, as the story plays it. With no --against, prints for each

    stage-lines: <stage>: <n> frames, <w> writes (<m> on a line at most), <c> frames whose tables changed under the picture, <u> unlike the frame before

c = 0: nobody writes a table between its reading and the picture's end, so when in the drawing it is read cannot show. u says
the opposite of the frame's code: read before it runs, u frames would be drawn from the tables of the frame before.

--against dumps every second picture of both builds (the 256 x 224 frame; with --wide the presented picture at 16:9, its
sides drawn) and compares them byte for byte, with the frames between redrawn (CT_SEQBETWEENCHECK) and their counts compared:

    stage-ab: <stage>[ wide]: <n> pictures, <o> on one side only, <d> differ; the frames between's lines same|DIFFER
"""
import hashlib
import os
import shutil
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
import playthrough  # noqa: E402
A = lambda n, gap=30: ','.join(['n:%d,a:2' % gap] * n)
STAGES = {
    # name: (scene, the state (.lakewram and .state), the pad, frames, one picture in)
    'race': ('223', 'saves/race_re/race_user', 'n:30,a:2,n:3000', 3000, 2),
    'entry3': ('107', 'saves/blackbird_re/ff23_story_f18', 'n:1200', 1200, 2),
    'entry4': ('301', 'saves/tyranno_re/tele301_req', 'n:1,u:300,' + ','.join(['a:2,n:28'] * 145), 4700, 2),
    'entry5': ('223', 'saves/race_re/race_user', 'n:2400', 2400, 2),       # (requested by a poke: ENV)
    'entry6': ('432', 'saves/lavos_re/cockpit_1b0_f1700', A(125), 1800, 2),
    'entry7': ('476', 'saves/lavos_re/tele476_aa77', A(60), 2000, 2),
    'ending-2b-2e': ('81', 'saves/ending_re/ending_pre_ff2b', 'n:13000', 12800, 4),
    'ending-2d': ('343', 'saves/ending_re/dev_room_talks_done', 'n:10,' + ','.join(['n:38,a:2'] * 7) + ',n:3000', 2500, 2),
    'gate': ('8', 'flags', ','.join(['i:%d,a:1' % n for n in [110] + [29] * 60]) + ',i:3000', 3644, 2),
}
# Entry 5 (the vortex after Magus) is C0/21E1's entry 0B, taken when $0139 = 0B: the one drive that asks for its stage by a poke,
# in a room at rest; no recipe stands at the vortex. Its tables are the stage's own (C3's overlay), not the room's.
ENV = {
    'entry5': dict(CT_POKEWRAM='0139=0B', CT_POKEWRAM_AT='60'),
}
# (the presented picture needs the host's interactive run, where --selftest's help is not there: the text turned and the fight won)
WIDE = {
    'gate': ('8', 'saves/field_re/scene8_gate_c2200', ','.join(['n:29,a:1'] * 20) + ',n:3000', 1800, 2),
}
WIDE_ENV = {
    'entry4': dict(CT_POKEWRAM='5FB0=01,5FB1=00,61B0=01,61B1=00', CT_POKEWRAM_AT='1700', CT_WS_BATTLE_LEAD='1'),
}


def drive(exe, stage, out, wide=False, shots=True, more=None):
    scene, state, pad, frames, every = WIDE.get(stage, STAGES[stage]) if wide else STAGES[stage]
    os.makedirs(out, exist_ok=True)
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', CT_AUDIO_LOCKSTEP='1', **ENV.get(stage, {}), **(more or {}))
    if wide:
        env.update(WIDE_ENV.get(stage, {}))
    argv = [os.path.abspath(exe), '--assets', 'ct_assets.dat', '--scene', scene, '--walkscript', pad]
    if state == 'flags':
        argv += ['--loadflags', 'saves/field_re/telepod_entry09.flags']
        env.update(TB_AUTOADV='1', CT_CALLFN='11:1:2:100')
    else:
        argv += ['--loadwram', state + '.lakewram']
        env.update(playthrough.load_fade_env(state + '.state'), CT_SEED_VRAM=state + '.state', CT_AUDIO_SEEDSTATE=state + '.state')
    if wide:
        ini = os.path.join(out, 'o.ini')
        with open(ini, 'w') as f:
            f.write('[video]\nbackend=sdl\nfullscreen=0\nwindow_scale=1\nwidescreen=16:9\nrender_scale=1\ninterpolation=0\nvsync=0\nscene_adjustments=1\n')
        env.update(CT_SETTINGS=ini, CT_WIDESHOTS=os.path.join(out, 'w'), CT_WIDESHOTS_EVERY=str(every),
                   CT_SRAM=os.path.join(out, 'sram.srm'), CT_OVERLAY_SHOT='%s@%d:9' % (os.path.join(out, 'end.bmp'), frames))
    elif shots:
        env.update(CT_SHOTS=os.path.join(out, 's'), CT_SHOTS_EVERY=str(every))
    if not wide:
        argv += ['--selftest', '--frames', str(frames)]
    r = subprocess.run(argv, cwd=ROOT, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=900)
    pics = {}
    for f in sorted(os.listdir(out)):
        if f.endswith('.raw'):
            p = os.path.join(out, f)
            pics[f] = hashlib.md5(open(p, 'rb').read()).digest()
            os.remove(p)
    return pics, r.stdout.decode('latin-1').splitlines()


def main():
    args = sys.argv[1:]
    wide = '--wide' in args
    other = args[args.index('--against') + 1] if '--against' in args else None
    names = [a for a in args if a in STAGES] or list(STAGES)
    exe = os.path.join(ROOT, 'build', 'Belthasar.exe')
    tmp = tempfile.mkdtemp(prefix='stage_lines_')
    bad = 0
    try:
        with ThreadPoolExecutor(4) as pool:
            if not other:
                for n, (_, log) in zip(names, pool.map(lambda n: drive(exe, n, os.path.join(tmp, n), shots=False,
                                                                      more={'CT_STAGELINES': '1'}), names)):
                    said = [l for l in log if l.startswith('stagelines: ')]
                    print('stage-lines: %s: %s' % (n, said[-1][len('stagelines: '):] if said else 'NO STAGE DRAWN'))
                return 0
            jobs = {(n, s): pool.submit(drive, e, n, os.path.join(tmp, n + s), wide, True, {'CT_SEQBETWEENCHECK': '1'})
                    for n in names for s, e in (('A', other), ('B', exe))}
            for n in names:
                (a, la), (b, lb) = jobs[n, 'A'].result(), jobs[n, 'B'].result()
                btw = [[l for l in log if l.startswith('seqbetween')] for log in (la, lb)]
                diff = [f for f in a if f in b and a[f] != b[f]]
                same = btw[0] == btw[1]
                drew = btw[1] and ': 0 stage frames' not in btw[1][0]      # (a drive that never reached the stage proves nothing)
                bad += bool(diff or set(a) ^ set(b) or not a or not same or not drew)
                print("stage-ab: %s%s: %d pictures, %d on one side only, %d differ%s; the frames between's lines %s (%s)" % (
                    n, ' wide' if wide else '', len(set(a) & set(b)), len(set(a) ^ set(b)), len(diff),
                    ' from ' + diff[0] if diff else '', 'same' if same else 'DIFFER',
                    btw[1][0][12:].split(',')[0] if drew else 'NO STAGE DRAWN'), flush=True)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
