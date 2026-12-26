#!/usr/bin/env python3
r"""The overworld's own cells against the rule's cartridge, frame by frame: the lead, the camera, the tile cursors, the camera
step and the entrance under the lead -- the words the port keeps twice (WRAM and the host's structs).

    python tools/ow_cells_cmp.py walk       the walk of ow_follower_cmp.py in 600 A.D. (Crono and Lucca; the mist drifts on BG3)
    python tools/ow_cells_cmp.py step-out   the Epoch flies off, lands elsewhere, and the party walks from there
    python tools/ow_cells_cmp.py pan        world 7 after a fight lost to Lavos: its script pans the map (op 32)
    python tools/ow_cells_cmp.py trip-2300  the time gauge from the flying Epoch to 2300 A.D. and back out of it, then a flight there

    python tools/ow_cells_cmp.py dactyl     the ride on the Dactyls (epoch_board_cmp.py --dactyl), then a walk
    python tools/ow_cells_cmp.py event-600ad / event-heckran   an event's cell (ow_event_cmp.py), then a walk from where it left the party
    python tools/ow_cells_cmp.py drift-2300 / drift-zeal   a battery save on 1F2 / 1F4 booted, and a walk: the 16.16 drifts' own block

`walk` starts from saves/field_re/catedral_user (the .state on the cartridge, the .lakewram in the port), world 1, and is
aligned on the lead's first pixel. `step-out` is the drive of epoch_board_cmp.py --edges with a landing and a walk after it, world
6, aligned on the frame the Epoch's state goes to the landing (5).

Each cell is counted by itself, so one that differs hides no other:

    ow-cells walk: aligned c<C> p<P>; <n> frames; 0 differ in: <cells>
    ow-cells walk: <cell> differs on <k> frames, first at +<d>: cartridge <v> port <v>
"""
import os
import re
import subprocess
import sys

import epoch_board_cmp as epoch
import ow_event_cmp as event
import playthrough  # noqa: E402
import ow_follower_cmp as follower

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def cells(lead):
    """(name, address, length): the lead's block (class $3404) at `lead` -- $0DF0 on world 1, $0CF0 on world 6 -- then the
    world's words."""
    return [('lead.class', lead, 2), ('lead.phase', lead + 0x02, 1), ('lead.place', lead + 0x12, 8), ('lead.velocity', lead + 0x1A, 8),
            ('lead.props', lead + 0x22, 4), ('lead.walkpose', lead + 0x26, 1), ('lead.facing', lead + 0x28, 1), ('lead.probe', lead + 0x2A, 4),
            ('place', 0x0283, 4), ('place8', 0x0102, 2), ('module', 0x027E, 1), ('event', 0x0280, 1),
            ('bg1h', 0x20, 2), ('bg2h', 0x22, 2), ('bg3h', 0x24, 2), ('bg1v', 0x26, 2), ('bg2v', 0x28, 2), ('bg3v', 0x2A, 2),
            ('cursors', 0xE3, 8), ('camstep', 0x1BF1, 4), ('entrance', 0x1B32, 2)]


def oracle(state, script, mon, frames=None):
    env = dict(os.environ, CT_ORACLE_LOGICAL='1', CT_ORACLE_VIRTUAL_BEAM='1')
    argv = [os.path.join(ROOT, 'build', 'ct.exe'), '--monitor', ','.join('7E%04X:%d' % (a, n) for _, a, n in mon), '--diff',
            '--from', state, '--btnscript', ','.join(script)] + (['--frames', str(frames)] if frames else [])
    out = subprocess.run(argv, cwd=ROOT, env=env, capture_output=True, text=True, errors='replace').stdout
    return follower.dense(follower.parse(out.splitlines(), r'\s+f(\d+)\s'))


def port(argv, env, mon):
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1',
               CT_FIELD_MEMMON=','.join('%04X:%X' % (a, n) for _, a, n in mon), **env)
    out = subprocess.run([os.path.join(ROOT, 'build', 'Belthasar.exe'), '--assets', 'ct_assets.dat'] + argv, cwd=ROOT, env=env,
                         capture_output=True, text=True, errors='replace').stdout
    return follower.dense(follower.parse(out.splitlines(), r'fmemmon f(\d+)\s'))


def report(tag, graded, C, P, cf, pf, span):
    if cf is None or pf is None:
        print('ow-cells %s: FAILED -- no anchor (cartridge %s, port %s)' % (tag, cf, pf))
        return 1
    n, bad = 0, {}
    for d in span:
        if cf + d not in C or pf + d not in P:
            break
        n += 1
        for name, addr, _ in graded:
            a, b = C[cf + d].get('%04X' % addr), P[pf + d].get('%04X' % addr)
            if a != b or a is None:
                bad.setdefault(name, []).append((d, a, b))
    print('ow-cells %s: aligned c%d p%d; %d frames; 0 differ in: %s' % (
        tag, cf, pf, n, ' '.join(c[0] for c in graded if c[0] not in bad) or '-'))
    for name, l in bad.items():
        print('ow-cells %s: %s differs on %d frames, first at %+d: cartridge %s port %s' % ((tag, name, len(l)) + l[0]))
        if os.environ.get('OW_CELLS_DUMP'):
            print('   ' + ' '.join('%+d:%s/%s' % x for x in l[:40]))
    return 0


def walk():
    graded = cells(0x0DF0)
    mon = graded + [('loc', 0x0100, 2), ('follower', 0x0E44, 2)]
    lw = 'saves/field_re/catedral_user.lakewram'

    def run(drive):
        total = sum(n for _, n in drive) + 60
        os.makedirs(follower.OUT, exist_ok=True)
        return port(['--scene', '129', '--loadwram', lw, '--walkscript', ','.join('%s:%d' % x for x in drive) + ',.:60', '--selftest',
                     os.path.join(follower.OUT, 'cells.raw'), '--frames', str(total)], {}, mon)

    def world_init(D):                                 # (as ow_follower_cmp.py: the follower block first placed on loc $1F1)
        return next((f for f in sorted(D) if D[f].get('0100') == 'F101' and D[f].get('0E44') not in (None, '8080', '0000')), None)

    def first_pixel(D):
        prev = None
        for f in sorted(D):
            x = D[f].get('0E02')
            if D[f].get('0100') != 'F101' or x is None or x[4:8] in ('8080', '0000'):
                prev = None
                continue
            if prev is not None and x != prev:
                return f
            prev = x
        return None
    drive = follower.DRIVE
    C = oracle('saves/field_re/catedral_user.state', ['%X:%d' % (follower.MASK[d], n) for d, n in drive] + ['0:60'], mon)
    ci, pi = world_init(C), world_init(run(drive[:2]))
    if ci is None or pi is None:
        return report('walk', graded, C, {}, ci, pi, ())
    late = list(drive)
    late[1] = ('.', drive[1][1] - (ci - pi) + 1)       # (the port's press one frame later: ow_follower_cmp.py)
    P = run(late)
    return report('walk', graded, C, P, first_pixel(C), first_pixel(P), range(-8, 400))


def pan():
    graded = [c for c in cells(0x0CF0) if not c[0].startswith('lead.')]
    mon = graded + [('loc', 0x0100, 2)]
    st = 'saves/lavos_re/l1df_lost'
    C = oracle(st + '.state', ['0:3300'], mon, 3300)
    P = port(['--scene', '479', '--loadwram', st + '.lakewram', '--selftest', os.path.join(follower.OUT, 'cells.raw'), '--frames', '3500'],
             dict(playthrough.load_fade_env(os.path.join(ROOT, st + '.lakewram')), CT_AUDIO_LOCKSTEP='1', CT_AUDIO_SEEDSTATE=st + '.state'), mon)

    def first_group(D):                                # the frame the world's script places the cursors (ops 10 / 13, then 3E)
        prev = None
        for f in sorted(D):
            v = D[f].get('00E3') if D[f].get('0100') == 'F701' else None
            if prev not in (None, '0' * 16) and v is not None and v != prev:   # (0: the load has not placed them yet)
                return f
            prev = v
        return None
    return report('pan', graded, C, P, first_group(C), first_group(P), range(0, 897))


# From the free flight of epoch_board_cmp.py --edges: two cells right of the parking place, the landing, and a walk with no
# button A after it (the ground there gives way right, then down).
FLY = [('r', 16), ('.', 20), ('a', 2), ('.', 130), ('l', 24), ('u', 24), ('d', 24), ('r', 24), ('.', 20), ('d', 24), ('l', 40),
       ('.', 40)]
BUTTON = dict(follower.MASK, a=0x100)


def step_out():
    graded = cells(0x0CF0)
    mon = graded + [('epoch', 0x0DB2, 1), ('epoch.place', 0x0290, 4), ('epoch.flags', 0x0294, 1)]
    lead_o, lead_p = epoch.EDGE_O[:epoch.EDGE_O.index('0:44') + 1], epoch.EDGE_P[:epoch.EDGE_P.index('n:44') + 1]
    n = sum(k for _, k in FLY)
    os.makedirs(epoch.OUT, exist_ok=True)
    C = oracle(os.path.join('saves', 'downloaded', 'ctjackie', 'states', 'ch24.state'),
               lead_o + ['%X:%d' % (BUTTON[d], k) for d, k in FLY], mon, 3076 + n)
    P = port(['--boot', '--walkscript', ','.join(lead_p + ['%s:%d' % ('n' if d == '.' else d, k) for d, k in FLY]), '--selftest',
              os.path.join(epoch.OUT, 'cells.raw'), '--frames', str(3076 + n + epoch.WORLD_D4_SHIFT)],
             {'CT_SRAM': os.path.join(epoch.JK, 'srm', 'ch24.srm')}, mon)

    def landing(D, start):
        return next((f for f in sorted(D) if f > start and D[f].get('0DB2') == '05'), None)
    return report('step-out', graded, C, P, landing(C, 3073), landing(P, 3073 + epoch.WORLD_D4_SHIFT),
                  range(-45, 268))                     # (from the flight's last cells on)


def held(drive, port_side):
    return ['%s:%d' % ('n' if d == '.' else d, k) if port_side else '%X:%d' % (BUTTON[d], k) for d, k in drive]


WALK = [('l', 60), ('.', 10), ('d', 60), ('.', 10), ('r', 60), ('u', 60), ('.', 30)]


def dactyl():
    graded = cells(0x0D30)                             # world 3's lead
    mon = graded + [('module.f', 0x027F, 1)]
    st = os.path.join('saves', 'downloaded', 'ctjackie', 'states', 'ch17.state')
    n = sum(k for _, k in WALK)
    C = oracle(st, epoch.DACTYL_O + held(WALK, 0), mon, 540 + n)
    P = port(['--boot', '--walkscript', ','.join(epoch.DACTYL_P + held(WALK, 1)), '--selftest',
              os.path.join(epoch.OUT, 'cells.raw'), '--frames', str(980 + n)],
             {'CT_SRAM': os.path.join(epoch.JK, 'srm', 'ch17.srm')}, mon)
    aboard = lambda D: next((f for f in sorted(D) if D[f].get('027E') == '04'), None)
    return report('dactyl', graded, C, P, aboard(C), aboard(P), range(-28, 720))


def drift(tag, srm, loc, lead, block):
    """The BG3 drift's object (C2/7702 on 1F2, C2/77F2 on 1F4), from its first visit on, and the lead's walk over it."""
    graded = cells(lead) + [('drift.class', block, 2), ('drift.visited', block + 0x02, 1), ('drift.place', block + 0x12, 8),
                            ('drift.velocity', block + 0x1A, 8), ('drift.counter', block + 0x22, 2)]
    mon = graded + [('loc', 0x0100, 2)]
    path = os.path.join(epoch.JK, 'srm', srm + '.srm')
    os.makedirs(epoch.OUT, exist_ok=True)
    boot = os.path.join(epoch.OUT, tag + '_boot.state')
    env = dict(os.environ, CT_ORACLE_LOGICAL='1', CT_ORACLE_VIRTUAL_BEAM='1', CT_ORACLE_SRAM=path)
    subprocess.run([os.path.join(ROOT, 'build', 'ct.exe'), '--fb', os.path.join(epoch.OUT, tag + '_boot.raw'), '--frames', '133'],
                   cwd=ROOT, env=dict(env, PEEK_SAVE=boot), capture_output=True)
    n = sum(k for _, k in WALK)
    o = lambda wait, w: oracle(boot, (event.DRIVE_O % wait).split(',') + w, mon, 424 + wait + (n if w else 0) + 1)
    p = lambda wait, w: port(['--boot', '--walkscript', ','.join([event.DRIVE_P % wait] + w), '--selftest',
                              os.path.join(epoch.OUT, 'cells.raw'), '--frames', str(325 + wait + (n if w else 0))], {'CT_SRAM': path}, mon)
    first = lambda D: next((f for f in sorted(D) if D[f].get('0100') == loc and D[f].get('%04X' % (block + 2)) == '01'), None)
    co, po = first(o(200, [])), first(p(200, []))
    if co is None or po is None:
        return report(tag, graded, {}, {}, co, po, ())
    after = 200
    C, P = o(co + after - 424, held(WALK, 0)), p(po + after - 325 + 1, held(WALK, 1))
    return report(tag, graded, C, P, first(C), first(P), range(0, after + n))


def event_walk(tag, name, lead):
    graded = cells(lead)
    sc = event.SCEN[name]
    os.makedirs(event.OUT, exist_ok=True)
    srm = event.make_srm(name, sc)
    boot = os.path.join(event.OUT, name + '_boot.state')
    env = dict(os.environ, CT_ORACLE_LOGICAL='1', CT_ORACLE_VIRTUAL_BEAM='1', CT_ORACLE_SRAM=srm)
    subprocess.run([os.path.join(ROOT, 'build', 'ct.exe'), '--fb', os.path.join(event.OUT, name + '_boot.raw'), '--frames', '133'],
                   cwd=ROOT, env=dict(env, PEEK_SAVE=boot), capture_output=True)
    n = sum(k for _, k in WALK)
    o = lambda wait, w: oracle(boot, (event.DRIVE_O % wait).split(',') + w, graded, 424 + wait + sum(k for _, k in WALK if w) + 1)
    p = lambda wait, w: port(['--boot', '--walkscript', ','.join([event.DRIVE_P % wait] + w), '--selftest',
                              os.path.join(event.OUT, 'cells.raw'), '--frames', str(325 + wait + (n if w else 0))], {'CT_SRAM': srm}, graded)
    begins = lambda D: next((f for f in sorted(D) if D[f].get('0280') == '01'), None)
    co, po = begins(o(200, [])), begins(p(200, []))    # (each side's event, to press the walk the same frames after it)
    if co is None or po is None:
        return report(tag, graded, {}, {}, co, po, ())
    after = 300
    C, P = o(co + after - 424, held(WALK, 0)), p(po + after - 325 + 1, held(WALK, 1))
    return report(tag, graded, C, P, begins(C), begins(P), range(0, after + n))


# epoch_board_cmp.py's gauge drive with the needle turned four eras on (12000 B.C. -> 2300 A.D.), then a flight there.
FLY23 = [('.', 420), ('r', 60), ('.', 10), ('d', 60), ('.', 10), ('l', 40), ('u', 40), ('.', 60)]


def trip_2300():
    graded = [c for c in cells(0x0CF0) if not c[0].startswith('lead.')]
    mon = graded + [('loc', 0x0100, 2), ('state', 0x027C, 1), ('epoch.place', 0x0290, 4), ('epoch.flags', 0x0294, 1)]
    n = 3183 + 4 * 42 + 62 + sum(k for _, k in FLY23)
    C = oracle(os.path.join('saves', 'downloaded', 'ctjackie', 'states', 'ch24.state'),
               epoch.GAUGE_O[:epoch.GAUGE_O.index('10:2')] + ['10:2', '0:40'] * 4 + ['0:60', '100:2'] +
               ['%X:%d' % (BUTTON[d], k) for d, k in FLY23], mon, n)
    P = port(['--boot', '--walkscript', ','.join(epoch.GAUGE_P[:epoch.GAUGE_P.index('u:2')] + ['u:2', 'n:40'] * 4 + ['n:60', 'a:2'] +
                                                ['%s:%d' % ('n' if d == '.' else d, k) for d, k in FLY23]),
              '--selftest', os.path.join(epoch.OUT, 'cells.raw'), '--frames', str(n + epoch.WORLD_D4_SHIFT)],
             {'CT_SRAM': os.path.join(epoch.JK, 'srm', 'ch24.srm'), 'CT_HOLDBTN': '04@%d:2' % (3082 + epoch.WORLD_D4_SHIFT + 1)}, mon)

    def when(D, loc, state):                           # the first frame of this `$0100` and `$027C`, past the free flight
        return next((f for f in sorted(D) if f > 3080 and D[f].get('0100') == loc and D[f].get('027C') == state), None)
    report('gauge-return', graded, C, P, when(C, 'F601', '07'), when(P, 'F601', '07'), range(0, 270))
    return report('flight-2300', graded + mon[-2:], C, P, when(C, 'F201', '01'), when(P, 'F201', '01'), range(0, 680))


if __name__ == '__main__':
    sys.exit({'step-out': step_out, 'pan': pan, 'trip-2300': trip_2300, 'dactyl': dactyl,
              'drift-2300': lambda: drift('drift-2300', 'ch07', 'F201', 0x0DF0, 0x0CB0),
              'drift-zeal': lambda: drift('drift-zeal', 'ch18', 'F401', 0x0E30, 0x0DB0),
              'event-600ad': lambda: event_walk('event-600ad', 'w1', 0x0DF0),
              'event-heckran': lambda: event_walk('event-heckran', 'heckran', 0x0E30)}.get((sys.argv[1:] or ['walk'])[0], walk)())
