#!/usr/bin/env python3
r"""Which of the enemies' actions a measurement played: the ones their AI scripts can start, less the ones seen.

    python tools/enemy_actions.py list [ids]                # what each action is and who starts it
    python tools/enemy_actions.py play [ids] [--exe E] [--frames N] [-jN]    # each enemy in the forest's fight, nobody
                                                            #   pressing a button; what it began is kept
    python tools/enemy_actions.py missing                   # the actions no `play` kept has shown, and who starts them
    python tools/enemy_actions.py checks                    # the enemies the checks against the cartridge put in a fight,
                                                            #   and what those can start (a bound: not what they did;
                                                            #   battle_ab.py's and battle_sim.py's fights only)
    python tools/enemy_actions.py compare <blow|tech> <sel> [--enemy ID] [--fight SPEC] [--hide ID,..] [--state S --seat N] [--at F] [--drive F:K,..]
                                                            # the enemy sent straight to the action, port against the
                                                            #   rule's cartridge: every picture of it, every pixel

An action here is an animation script: a blow's (CD/5FF0) or a technique's (CD/61F0), by its selector `$9877`. The scripts
are read from the player's ROM each time (CC/8B08[id], two blocks: the enemy's own turn and its answer to a hit; an entry's
length from FD/BA4A, op 04's from C1/98C5). An entry becomes a selector as C1/44AF (a blow: CD/4926 or CD/4F26, six bytes an
enemy), C1/4682 (a technique: CD/5526, seven bytes) and C1/469A (the header's own) do. The orders a confused or a berserk
enemy takes instead (CC/8D08, CC/8D1E) are not in the count. disasm/notes/battle_ai_interp.md.

`play` reads CT_BATTLE_ASCTRACE: an action counts once its script is loaded, and the line says blow or technique
(`$AE92`). It keeps the result in build/_enemy_actions/seen.json; a second `play` adds to it.

`compare` puts the fight on both sides (tools/battle_sim.py, SPEC as there; the default is the enemy alone) and, once it runs,
the enemy's script pointer (`$B1D4` / `$B1E4`, its seat's) on the entry of its OWN script that starts the action, the party at
999 HP and nobody pressing a button. An action that names a partner needs a fight that holds it, and a transformation (75, 7C,
7D) the other form hidden (`--hide`: the field's op 7E on it, as the scenes that place the pair do). `--state` takes a saved
fight instead of a staged one, the enemy's seat there (0-7) from `--seat`; `--at` is the frame the pointer is put on, between the
enemy's choice and its turn; `--drive` the buttons that lead to the fight, the same on both sides (f:k,..). A fight that did not start, or an action that did not begin on both sides, is NOT COMPARED and fails.

    enemy-actions: <n> action(s) the enemies' scripts can start, <s> seen, <m> missing (<o> on the enemy's own turn, <a> only in answer to a hit)
    enemy-actions: tech 40 by C5: cartridge f355-f457, port f355-f457: 103 pictures, 0 differ; the whole fight 1225, 0 differ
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
    return [[(c, [e for _, e in ents]) for c, ents in secs] for secs in script_at(rom, eid)]


def script_at(rom, eid):
    """The same, each entry as (its address in bank CC, its bytes)."""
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
                entries.append((p & 0xFFFF, bytes(rom[p:p + n]))); p += n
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


def entry_for(rom, eid, a):
    """The address of the first entry of the enemy's script that starts action `a`, or None."""
    return next((p for secs in script_at(rom, eid) for _, ents in secs for p, e in ents if action(rom, eid, e) == a), None)


def spans(rows, total, series):
    """[(first frame, last, blow or tech, the actor's seat, selector)] of a side's rows: `$A013` up to down."""
    on, who, sel = (series(rows, x, total) for x in (0xA013, 0xAE91, 0x9877))
    out, up = [], None
    for f in range(1, total + 1):
        if on[f] == '01' and on[f - 1] != '01':
            up = f
        if up is not None and (f == total or on[f] != '01'):
            m = min(up + 3, f); w = who[m] or '000000'
            out.append((up, f, 'blow' if w[2:4] == '01' else 'tech', int(w[:2], 16), int(sel[m] or '0', 16))); up = None
    return out


def verdict(label, a, seats, cart, port, bad, total):
    """(line, whether it is equal) from the two sides' spans and the port's pictures {frame: whether it differs}."""
    c, p = ([x for x in s if x[2:] in {(a[0], k, a[1]) for k in seats}] for s in (cart, port))
    if not c or not p:
        return '%s: NOT COMPARED: it began on %s' % (label, 'neither side' if not c and not p else 'the port alone' if not c else 'the cartridge alone'), False
    c, p = c[0], p[0]
    pics = [f for f in bad if p[0] <= f <= p[1]]; n = sum(bad[f] for f in pics)
    ok = c == p and pics and not n and p[1] < total
    return '%s: cartridge f%d-f%d, port f%d-f%d%s: %d pictures, %d differ; the whole fight %d, %d differ' % (
        label, c[0], c[1], p[0], p[1], ' (cut by the end of the run)' if p[1] >= total else '', len(pics), n, len(bad), sum(bad.values())), bool(ok)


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


def cmd_compare(rom, o):
    import numpy as np
    import battle_sim as sim
    if len(o.args) != 2 or o.args[0] not in ('blow', 'tech'):
        raise SystemExit('enemy-actions: compare <blow|tech> <selector>')
    a, cat = (o.args[0], int(o.args[1], 16)), sim.catalog()
    who = [o.enemy] if o.enemy is not None else sorted(startable(rom).get(a, {}))
    if not who:
        raise SystemExit('enemy-actions: no enemy\'s script starts %s %02X' % a)
    if o.state:                                             # the saved fight as it is
        from ctlib import lake
        import playthrough
        w, seat = lake.wram(os.path.join(ROOT, o.state)), {who[0]: o.seat}
        placed, tag, arena = [], 'state', (o.state, (w[0x100] | w[0x101] << 8) & 0x1FF, playthrough.load_fade_env(os.path.join(ROOT, o.state)))
    else:
        placed, tag = sim.parse_enemies(o.fight or '%02X' % who[0], cat)
        placed, arena = sim.layout(placed), None
        seat = {}
        for e, op2, _, _ in reversed(placed):
            if e in who:
                seat[e] = (op2 & 0x7F) - 3
    if not seat:
        raise SystemExit('enemy-actions: nobody in that fight starts %s %02X: %s do' % (a + (' '.join('%02X' % e for e in who),)))
    eid = min(seat); at = entry_for(rom, eid, a); k = 2 * seat[eid]
    if at is None:
        raise SystemExit('enemy-actions: %02X does not start %s %02X' % ((eid,) + a))
    poke = [(x + k + i, at >> 8 * i & 0xFF) for x in (0xB1D4, 0xB1E4) for i in (0, 1)]
    poke += [(0x5E30 + s * 0x80 + i, v) for s in range(3) for i, v in enumerate((0xE7, 0x03) if o.state else (0xE7, 0x03, 0xE7, 0x03))]
    hidden = {int(x, 16) for x in o.hide.split(',') if x}
    stage = sim.staging_pokes

    def staging(pl):
        pk = stage(pl)
        for i, p in enumerate(pl):
            if p[0] in hidden:                              # op 7E before the script's own end
                pk[sim.PROG + i * 0x10 + 8], pk[sim.PROG + i * 0x10 + 9] = 0x7E, 0xB2
        return pk

    def grader(label, rows_c, rows_p, cth, pth, total, regs):
        cart, port = spans(rows_c, total, sim.series), spans(rows_p, total, sim.series)
        first = min([s[0] for s in cart + port] or [total])
        bad = {}
        for f, p in pth.items():
            if f >= min(first, o.at):
                bad[f] = not any(f + g in cth and np.array_equal(p, cth[f + g]) for g in (1, 2, 0, 3, -1, 4, -2, 5, -3, 6, -4))
        return verdict('enemy-actions: %s %02X by %02X' % (a + (eid,)), a, {seat[eid] + 3}, cart, port, bad, total)

    sim.staging_pokes = staging
    try:
        got = sim.fight(placed, 'ea_' + tag, drive=o.drive or '%d:n' % (o.frames + 10), hpat=o.at, total=o.frames, mon=[(0xAE91, 3)],
                        poke=poke, vram=True, arena=arena, grader=grader)
    finally:
        sim.staging_pokes = stage
    print(got[0])
    return 0 if got[1] else 1


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('what', choices=('list', 'play', 'missing', 'checks', 'compare'))
    p.add_argument('args', nargs='*', help='hex ids, comma separated; compare: the action')
    p.add_argument('--exe', default=os.path.join(ROOT, 'build', 'Belthasar.exe'))
    p.add_argument('--frames', type=int, default=1500)
    p.add_argument('-j', dest='jobs', type=int, default=2)
    p.add_argument('--enemy', type=lambda v: int(v, 16))
    p.add_argument('--fight', default='')
    p.add_argument('--hide', default='')
    p.add_argument('--state', default='')
    p.add_argument('--seat', type=int, default=0)
    p.add_argument('--at', type=int, default=353)
    p.add_argument('--drive', default='')
    o = p.parse_args()
    o.ids = [int(x, 16) for x in ' '.join(o.args if o.what != 'compare' else []).replace(',', ' ').split()]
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
    elif o.what == 'checks':
        cmd_checks(rom)
    else:
        return cmd_compare(rom, o)
    return 0


if __name__ == '__main__':
    sys.exit(main())
