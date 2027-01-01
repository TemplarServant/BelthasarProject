#!/usr/bin/env python3
r"""The fight's draw list against a search by place, piece by piece, over real fights -- a check of the port against itself.

    python tools/fight_list_check.py [attract] [tank] [status] [lost]        (default: all four)

Belthasar with CT_FIGHTLISTCHECK=1 (src/app/field_bpieces_oam.c; disasm/notes/object_list_above_oam.md sec. 8): for every piece
of every fight picture, the OAM entry the builder's list (src/core/battle/fight_list.c) names for its combatant, kind and place in the
run, beside the entry found by the piece's class, place on the picture, size and flips. One line a case, all of a run's:

    fight-list: <case>: <n> pictures, <p> pieces: another entry on <a>, not in the list <b>, no entry at the place <c>,
                pictures with one <d>; <e> entries listed, <f> laid by another, <g> shown outside the list | <class>=<n> ...

The cases, all from the ROM's data or a recipe's state:
  attract   the demo's three fights (afterimages, the critical hit's cloud, numbers, effects)
  tank      the Dragon Tank's fight with tools/dragon_tank_cmp.py's pad: effect cells that leave the picture, which the
            painter skips and the builder lays
  status    the nuns' fight, A pressed, every physical hit putting its target to sleep (CT_BATTLE_STATUSTEST=99): status icons
  lost      Lavos's core with the party at 1 HP: afterimages beside effects, the menu's bracket and hand
"""
import os
import re
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
import dragon_tank_cmp as tank  # noqa: E402
import playthrough  # noqa: E402

OUT = os.path.join(ROOT, 'build', '_fight_list')
MASH = {'CT_BATTLE_MASHA': '1', 'TB_AUTOADV': '1'}
# case: (scene, the state without its extension, frames, walkscript, more env)
CASES = {
    'attract': (433, None, 11400, None, {}),
    'tank': (28, 'saves/field_re/tank/tele01c', 7400, tank.port_script(tank.drive()), {}),
    'status': (129, 'saves/field_re/m81_nuns_lake', 3000, 'l:60,n:40', dict(MASH, CT_BATTLE_STATUSTEST='99')),
    'lost': (479, 'saves/lavos_re/l1df_lost', 3000, 'l:60,n:40', MASH),
}


def run(name):
    scene, state, frames, walk, more = CASES[name]
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', CT_AUDIO_LOCKSTEP='1',
               CT_FIGHTLISTCHECK='1', CT_SHOTS=os.path.join(OUT, name), CT_SHOTS_AT=str(frames), CT_SHOTS_EXIT='1', **more)
    cmd = [os.path.join(ROOT, 'build', 'Belthasar.exe'), '--assets', 'ct_assets.dat', '--scene', str(scene)]
    if state:                               # (the pieces take entries only where the fight has its OBJ VRAM image)
        seed = os.path.join(OUT, name + '_seed')
        subprocess.run([os.path.join(ROOT, 'build', 'ct.exe'), '--peek', state + '.state', seed, '--btnscript', '0:0'], cwd=ROOT,
                       env=dict(os.environ, CT_ORACLE_LOGICAL='1'), stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        env.update(playthrough.load_fade_env(state + '.state'), CT_AUDIO_SEEDSTATE=state + '.state', CT_SEED_VRAM=seed + '.vram')
        cmd += ['--loadwram', state + '.lakewram', '--walkscript', walk]
    r = subprocess.run(cmd, cwd=ROOT, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors='replace')
    lines = [ln for ln in r.stdout.splitlines() if ln.startswith('fightlist')]
    total = [ln for ln in lines if ln.startswith('fightlist: ')]
    out = ['fight-list: %s: %s' % (name, total[-1][len('fightlist: '):] if total else 'no fight picture (exit %d)' % r.returncode)]
    return out + ['  ' + ln for ln in lines if re.match(r'fightlist b', ln)][:12]


def main():
    names = sys.argv[1:] or list(CASES)
    bad = [n for n in names if n not in CASES]
    if bad:
        print('unknown case %s (%s)' % (' '.join(bad), ' '.join(CASES)))
        return 2
    os.makedirs(OUT, exist_ok=True)
    with ThreadPoolExecutor(2) as ex:
        for out in ex.map(run, names):
            print('\n'.join(out), flush=True)
    return 0


if __name__ == '__main__':
    sys.exit(main())
