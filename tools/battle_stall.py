#!/usr/bin/env python3
r"""A sound handshake that holds the main thread puts off what is left of a battle action and drops none of it.

    python tools/battle_stall.py [pc|tech|item|enemy ...] [-jN]

The action's waits (C1/007E in C1/4841-48EB, C1/40B0-40CE, C1/40E1-41BA) are made by the thread that sits in the JSL
C7/0004 (disasm/notes/battle_action_clock_stall.md). So the same fight, with a stall of N frames put into the action at a
chosen frame of its own (CT_BATTLE_SNDSTALL), must run the same script -- every op, sound and the close at the same frame of
the action -- and end N frames later. The port alone, on its own clock, from GATO's fight (tools/battle_ab.py).

    battle-stall <action>: <n> stalls (<frames>), the script whole each time, the close put off by each stall
"""
import concurrent.futures
import os
import re
import subprocess
import sys

TOOLS = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, TOOLS)
import battle_ab as ab  # noqa: E402

START = 220                              # the battle's frame 0 on the field's clock (checked below)
STALL = 17                               # frames a stall lasts (leg 155h's)
# the action: (drive, the trace line that opens it, the WRAM pokes)
KINDS = {
    'pc': ([(640, 'a', 2), (652, 'a', 2)], 'pc-act', lambda: ab.pokes_for([0])),
    'tech': (ab.drive_tech(0), 'pc-act', lambda: ab.pokes_for([0])),
    'item': (ab.drive_item(0), 'pc-act', lambda: ab.pokes_for([0], extra={0x2400: 0xBD, 0x2500: 5})),
    'enemy': ([], 'enemy-arrive', lambda: ab.pokes_for([0])),
}


def play(kind, stall=None):
    drive, _, pokes = KINDS[kind]
    tag = 'stall_%s_%s' % (kind, stall if stall is not None else 'none')
    os.makedirs(ab.OUT, exist_ok=True)
    w = bytearray(open(os.path.join(ab.ROOT, ab.STATE), 'rb').read()[0x45:0x45 + 0x20000])
    for a, v in pokes().items():
        w[a] = v
    lw = os.path.join(ab.OUT, tag + '.lakewram')
    open(lw, 'wb').write(b'#lakewram\nRAM:131072:' + bytes(w))
    total = 1250
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', CT_AUDIO_LOCKSTEP='1',
               CT_AUDIO_SEEDSTATE=ab.STATE, CT_BATTLE_SCRIPT_ABS='1',
               CT_BATTLE_SCRIPT=ab.port_script(drive, START, total), CT_BATTLE_TRACE='1', CT_BATTLE_ASCTRACE='1',
               CT_SHOTS=os.path.join(ab.OUT, tag), CT_SHOTS_AT=str(total), CT_SHOTS_EXIT='1')
    env.pop('CT_BATTLE_SNDSTALL', None)
    if stall is not None:
        env['CT_BATTLE_SNDSTALL'] = '%d:%d' % (stall, STALL)
    r = subprocess.run([os.path.abspath(os.path.join(ab.BUILD, 'Belthasar.exe')), '--assets', 'ct_assets.dat', '--scene', '6',
                        '--loadwram', lw, '--walkscript', 'a:8'], env=env, capture_output=True, text=True, errors='replace')
    os.remove(lw)
    m = re.search(r'battlephase: begins at field f(\d+)', r.stderr)
    if not m or int(m.group(1)) != START:
        raise SystemExit('battle-stall: the fight does not begin at f%d (%s)' % (START, m and m.group(1)))
    return r.stderr


def action(kind, text):
    """(the open's frame, the close's frame, the lines between them without their frame)"""
    opened, first, out = KINDS[kind][1], None, []
    for ln in text.splitlines():
        m = re.match(r'(battletrace|asc|battlesfx) (?:arm |off )?f(\d+)\s+(.*)', ln)
        if not m:
            continue
        f = int(m.group(2))
        if first is None:
            if m.group(1) == 'battletrace' and m.group(3).startswith(opened):
                first = f
            continue
        if m.group(1) == 'battletrace':
            if m.group(3).startswith('act-end'):
                return first, f, out
            continue
        if 'cursor-blip' not in ln:                          # (the menu's own, not the action's)
            out.append(re.sub(r'\bf\d+ ', '', ln))
    raise SystemExit('battle-stall %s: no action from %s to its act-end' % (kind, opened))


def grade(kind, pool):
    f0, f1, base = action(kind, play(kind))
    arm = [i for i, s in enumerate(base) if s.startswith('asc arm')]
    if len(arm) != 1:
        return 'battle-stall %s: the action loads %d scripts, not one' % (kind, len(arm))
    n = f1 - f0
    # frames of the action a stall is put on: around the staging's end (the load frame is one of them), in the script, and
    # over the script's end and the close's waits
    at = sorted(set([2, 8, 12, 16, 19, 20, 21, 22, 30, 40, n // 2, n - 8, n - 4, n - 3, n - 2, n - 1]))
    at = [k for k in at if 0 < k < n]
    bad = []
    for k, text in zip(at, pool.map(lambda k: play(kind, f0 + k), at)):
        g0, g1, got = action(kind, text)
        if g0 != f0:
            bad.append('+%d: the action opens at f%d, not f%d' % (k, g0, f0))
        elif got != base:
            i = next((i for i, (x, y) in enumerate(zip(base, got)) if x != y), min(len(base), len(got)))
            bad.append('+%d: line %d of %d/%d is %r, not %r' % (k, i, len(got), len(base), (got + ['nothing'])[i][:60],
                                                             (base + ['nothing'])[i][:60]))
        elif g1 - f1 != STALL:
            bad.append('+%d: the close moves by %d frames, not %d' % (k, g1 - f1, STALL))
    if bad:
        return 'battle-stall %s: %d of %d stalls change the action -- %s' % (kind, len(bad), len(at), '; '.join(bad[:4]))
    return 'battle-stall %s: %d stalls of %d frames (+%s), the script whole each time (%d lines), the close put off by each' % (
        kind, len(at), STALL, ' +'.join(map(str, at)), len(base))


def main():
    os.chdir(ab.ROOT)
    jobs = int(next((x[2:] for x in sys.argv[1:] if x.startswith('-j')), '2') or 2)
    kinds = [x for x in sys.argv[1:] if not x.startswith('-')] or list(KINDS)
    with concurrent.futures.ThreadPoolExecutor(jobs) as pool:
        for k in kinds:
            print(grade(k, pool), flush=True)
    return 0


if __name__ == '__main__':
    sys.exit(main())
