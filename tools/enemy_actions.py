#!/usr/bin/env python3
r"""Which of the enemies' actions a measurement played: the ones their AI scripts can start, less the ones seen.

    python tools/enemy_actions.py list [ids]                # what each action is and who starts it
    python tools/enemy_actions.py play [ids] [--exe E] [--frames N] [-jN]    # each enemy in the forest's fight, nobody
                                                            #   pressing a button; what it began is kept
    python tools/enemy_actions.py missing                   # the actions no `play` kept has shown, and who starts them
    python tools/enemy_actions.py checks                    # the enemies the checks against the cartridge put in a fight,
                                                            #   and what those can start (a bound: not what they did;
                                                            #   battle_ab.py's and battle_sim.py's fights only)

An action here is an animation script: a blow's (CD/5FF0) or a technique's (CD/61F0), by its selector `$9877`. The scripts
are read from the player's ROM each time (CC/8B08[id], two blocks: the enemy's own turn and its answer to a hit; an entry's
length from FD/BA4A, op 04's from C1/98C5). An entry becomes a selector as C1/44AF (a blow: CD/4926 or CD/4F26, six bytes an
enemy), C1/4682 (a technique: CD/5526, seven bytes) and C1/469A (the header's own) do. The orders a confused or a berserk
enemy takes instead (CC/8D08, CC/8D1E) are not in the count. disasm/notes/battle_ai_interp.md.

`play` reads CT_BATTLE_ASCTRACE: an action counts once its script is loaded, and the line says blow or technique
(`$AE92`). It keeps the result in build/_enemy_actions/seen.json; a second `play` adds to it.

    enemy-actions: <n> action(s) the enemies' scripts can start, <s> seen, <m> missing (<o> on the enemy's own turn, <a> only in answer to a hit)
"""
import argparse
import concurrent.futures
import json
import os
import re
import subprocess
import sys
import tempfile

sys.path.append(os.path.dirname(os.path.abspath(__file__)))
from ctlib import rom as romlib  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SEEN = os.path.join(ROOT, 'build', '_enemy_actions', 'seen.json')
SEED = os.path.join(ROOT, 'saves', 'battle_re', 'forest_pre_wrapped.lakewram')
AI_TABLE, ENTRY_LENGTHS = 0x0C8B08, 0x3DBA4A
GATO = 0x92
BLOW_A, BLOW_B, TECH_CONFIG = 0x0D4926, 0x0D4F26, 0x0D5526


def script(rom, eid):
    """The two blocks of the enemy's script: [[(conditions, entries), ...], [...]]."""
    p = 0x0C0000 | rom[AI_TABLE + 2 * eid] | rom[AI_TABLE + 2 * eid + 1] << 8
    blocks = []
    for _ in range(2):
        sections = []
        while rom[p] != 0xFF:
            conds, entries = [], []
            while rom[p] != 0xFE:
                conds.append(bytes(rom[p:p + 4])); p += 4
            p += 1
            while rom[p] not in (0xFE, 0xFF):
                op = rom[p]
                n = 1 if op == 0x04 else rom[ENTRY_LENGTHS + op]
                if op > 0x16 or op == 0x05 or not 0 < n < 0x20:
                    raise SystemExit('enemy-actions: enemy %02X: no entry with op %02X' % (eid, op))
                entries.append(bytes(rom[p:p + n])); p += n
            sections.append((conds, entries))
            if rom[p] == 0xFF:                              # (7F's first block ends without its last section's FE)
                break
            p += 1
        p += 1
        blocks.append(sections)
    return blocks


def action(rom, eid, e):
    """(blow or tech, selector) of an entry, or None: it starts no action."""
    op = e[0]
    if op == 0x01:
        return 'blow', rom[(BLOW_A if e[1] == 0 else BLOW_B) + 6 * eid]
    if op in (0x02, 0x12, 0x15):
        return 'tech', rom[TECH_CONFIG + 7 * e[1]]
    if op in (0x09, 0x0A):
        return 'tech', e[1]
    if op in (0x07, 0x10, 0x16):
        return 'tech', e[2]
    return None


def startable(rom, ids=range(0x100)):
    """{action: {enemy: the blocks that hold it (1 its own turn, 2 its answer)}}."""
    out = {}
    for eid in ids:
        for b, sections in enumerate(script(rom, eid), 1):
            for _, entries in sections:
                for e in entries:
                    a = action(rom, eid, e)
                    if a:
                        out.setdefault(a, {}).setdefault(eid, set()).add(b)
    return out


def line(a, users):
    return '    %s %02X: %s' % (a[0], a[1], ' '.join('%02X%s' % (i, '' if 1 in b else ' (answer)') for i, b in sorted(users.items())))


def play_one(exe, eid, frames):
    with open(SEED, 'rb') as f:
        seed = bytearray(f.read())
    o = seed.index(b'RAM:131072:') + 11
    for i in range(0x40):                                   # every field object of kind 04 / 05 takes the id (wide_fx_cmp.py)
        if seed[o + 0x1100 + 2 * i] in (4, 5):
            seed[o + 0x1101 + 2 * i] = eid
    with tempfile.TemporaryDirectory(prefix='enemy_actions_') as d:
        lw = os.path.join(d, 'enemy.lakewram')
        with open(lw, 'wb') as f:
            f.write(seed)
        env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOAUDIO='1', CT_NOPACE='1',
                   CT_BATTLE_SCRIPT_ABS='1', CT_BATTLE_SCRIPT='n:%d' % (frames + 100), CT_BATTLE_ASCTRACE='1',
                   CT_SHOTS=os.path.join(d, 's'), CT_SHOTS_AT=str(frames), CT_SHOTS_EXIT='1')
        r = subprocess.run([exe, '--assets', 'ct_assets.dat', '--scene', '19', '--loadwram', lw], cwd=ROOT, env=env,
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=600)
        if not os.path.exists(os.path.join(d, 's_f%d.raw' % frames)):
            raise SystemExit('enemy-actions: enemy %02X: the run never reached f%d' % (eid, frames))
    return eid, began(r.stdout.decode('latin-1'))


def began(log):
    """The enemies' actions a CT_BATTLE_ASCTRACE log begins (seats 3..10)."""
    out = set()
    for m in re.finditer(r'^asc arm f\d+ sel=(\w\w) .* actor=(-?\d+) .*AE91=\w\w (\w\w)', log, re.M):
        if int(m[2]) >= 3:
            out.add(('blow' if m[3] == '01' else 'tech', int(m[1], 16)))
    return out


def load_seen():
    if not os.path.exists(SEEN):
        return {}
    with open(SEEN) as f:
        return {int(k, 16): {(c, s) for c, s in v} for k, v in json.load(f).items()}


def cmd_play(rom, o):
    seen, can = load_seen(), startable(rom)
    exe = os.path.abspath(o.exe)
    with concurrent.futures.ThreadPoolExecutor(o.jobs) as ex:
        for eid, got in ex.map(lambda i: play_one(exe, i, o.frames), o.ids or range(0x100)):
            seen.setdefault(eid, set()).update(got)
            odd = [a for a in got if eid not in can.get(a, {})]
            print('enemy-actions: %02X began %s%s' % (eid, ', '.join('%s %02X' % a for a in sorted(got)) or 'none',
                  '; NOT in its script: ' + ', '.join('%s %02X' % a for a in odd) if odd else ''), flush=True)
    os.makedirs(os.path.dirname(SEEN), exist_ok=True)
    with open(SEEN, 'w') as f:
        json.dump({'%02X' % k: sorted(v) for k, v in sorted(seen.items())}, f)


def cmd_missing(rom):
    can, seen = startable(rom), set().union(*load_seen().values(), set())
    left = {a: u for a, u in can.items() if a not in seen}
    own = {a: u for a, u in left.items() if any(1 in b for b in u.values())}
    print('enemy-actions: %d action(s) the enemies\' scripts can start, %d seen, %d missing (%d on the enemy\'s own turn, %d only '
          'in answer to a hit)' % (len(can), len(can) - len(left), len(left), len(own), len(left) - len(own)))
    for a in sorted(left, key=lambda a: (a not in own, a)):
        print(line(a, left[a]))


def fights(argv, formations):
    """The enemies a check's command stages, or None: not one of the two harnesses that name them."""
    a = [str(x) for x in argv]
    tool = next((k for k, x in enumerate(a) if x in ('tools/battle_ab.py', 'tools/battle_sim.py')), None)
    if tool is None or len(a) < tool + 3 or a[tool + 1] not in ('enemies', 'sweep', 'fight'):
        return None
    spec = a[tool + 2]
    if spec == 'native':
        return {GATO}
    if spec.startswith('@'):
        sc, obj = spec[1:].split(':')
        return {e['id'] for f in formations if f['scene'] == int(sc, 16) and any(e['obj'] == int(obj) for e in f['enemies'])
                for e in f['enemies']}
    return {int(x.split('/')[0], 16) for x in spec.split(',')}


def cmd_checks(rom):
    import battle_sim
    with open(os.path.join(ROOT, 'tools', 'regress_checks.json'), encoding='utf-8') as f:
        checks = json.load(f)['checks']
    formations = battle_sim.catalog()['formations']
    ids, n = set(), 0
    for c in checks:
        got = fights(c['argv'], formations)
        if got is not None:
            ids |= got; n += 1
    can = startable(rom)
    reach = {a for a, u in can.items() if ids & set(u)}
    print('enemy-actions: %d check(s) stage %d enemies against the cartridge; their scripts can start %d of the %d actions'
          % (n, len(ids), len(reach), len(can)))
    print('    enemies: ' + ' '.join('%02X' % i for i in sorted(ids)))


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('what', choices=('list', 'play', 'missing', 'checks'))
    p.add_argument('ids', nargs='?', default='', help='hex ids, comma separated')
    p.add_argument('--exe', default=os.path.join(ROOT, 'build', 'Belthasar.exe'))
    p.add_argument('--frames', type=int, default=1500)
    p.add_argument('-j', dest='jobs', type=int, default=2)
    o = p.parse_args()
    o.ids = [int(x, 16) for x in o.ids.split(',') if x]
    rom = romlib.load()
    if o.what == 'list':
        can = startable(rom, o.ids or range(0x100))
        print('enemy-actions: %d action(s)' % len(can))
        for a in sorted(can):
            print(line(a, can[a]))
    elif o.what == 'play':
        cmd_play(rom, o)
    elif o.what == 'missing':
        cmd_missing(rom)
    else:
        cmd_checks(rom)
    return 0


if __name__ == '__main__':
    sys.exit(main())
