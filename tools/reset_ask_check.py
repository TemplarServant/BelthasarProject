#!/usr/bin/env python3
r"""The F1 options' "Restart the game", from the request to the title, on a port with no ROM file.

    python tools/reset_ask_check.py [name ...]

The button is the console's RESET, `$00:FF00`, and the port takes it as it takes L+R+Select+Start (disasm/notes/reset.md).
That path is graded against the cartridge by tools/soft_reset_cmp.py; this holds the request itself. In each place of the
game the request is made at one frame (CT_RESET_ASK_AT) and the run goes on to the title:

    reset-ask: <where>: asked f<N>, reset <+wait>, the title <+frames after the reset>, lit <+frames after that>
    reset-ask: <where>, L+R+Select+Start: <as the request|DIFFERENT>    (the pad is read a frame after the request)

The wait is 1 frame or less where the combo is heard, and the rest of the stretch where it is not (a load, the title's first
frames, a fight's boot and exit, op FF's jump, a gate warp). Where nothing would hear for long -- the ending, a boot that stopped
-- the request is met at the port's own limit (field_flow.c RESET_ASK_FRAMES). "Lit" is the first change of the title's
brightness (CT_SEQBRITRACE; none where a title was lit already). Two runs are the same when both are within a frame: the
driver's upload ends with the SPC's own clock. Then the F1 window itself, worked by a virtual controller:

    reset-ask: the window, <what the player does>: <the game resets|the game goes on>
"""
import os
import re
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
import playthrough as P  # noqa: E402
import load_any_slot as L  # noqa: E402
import soft_reset_cmp as S  # noqa: E402
import soft_reset_visits as V  # noqa: E402

EXE = os.path.join(ROOT, 'build', 'Belthasar.exe' if os.name == 'nt' else 'Belthasar')
WORK = os.path.join(ROOT, 'build', '_reset_ask', 'run%d' % os.getpid())
FIELD, WORLD, FIGHT = (c[1] for c in S.CASES)
RACE, ENDING = S.STAGES[1][1], S.STAGES[3][1]
AFTER = 420                                             # frames past the request: the boot, the title and its light coming up
A, X = 0x100, 0x200
SEEDS = {}                                              # state: (its WRAM, the load's ramp if it was cut there), before the runs start: one scratch file

SAVE, EPOCH = 'saves/field_re/colsave3.srm', 'saves/downloaded/ctjackie/srm/ch24.srm'   # (EPOCH: standing on the Epoch, on the overworld)
LIST = [(0, 198), (8, 1), (0, 200)]                     # from power-on: the title, Start, the load list
STOPS = {'a boot that stopped, C0/2E1E': 0x81F0, 'a boot that stopped, C2/0021': 0x01F9}   # the $0100 of the save picked with A + Down


def deaf(visit):
    """(state, pad, not heard): a short deaf stretch of tools/soft_reset_visits.py, where the tap falls."""
    v = next(v for v in V.VISITS if v[0] == visit)
    return v[1], v[2], False



# where: (a state, or a battery to boot with (None: an erased one), the pad before the request, whether the combo is heard then too)
_DOOR = next(v for v in V.VISITS if v[0].startswith('a door'))   # (its change of room commits on the pad's last frame)
CASES = {
    'the field': (FIELD, [(0, 50)], True),
    'the field, paused': (S.MENU_FIELD, [(0, 20), (8, 2), (0, 20)], True),
    'the X menu': (S.MENU_FIELD, S.X + [(0, 80)], True),
    "the menu's opening": (S.MENU_FIELD, S.X + [(0, 18)], False),
    'the shop': (S.MENU_SHOP, [(0, 11), (A, 2), (0, 150)], True),
    'the naming screen': (None, [(0, 198), (8, 1), (0, 200), (A, 2), (0, 100)], True),
    'the load list': (SAVE, LIST, True),
    'a save just chosen': (SAVE, LIST + [(A, 2), (0, 8)], False),
    'the overworld': (WORLD, [(0, 30)], True),
    'the world map': (WORLD, S.MAP_UP, True),
    'the Epoch, flying': (EPOCH, LIST + [(A, 2), (0, 500), (A, 2), (0, 200)], True),
    'a fight': (FIGHT, [(0, 4), (A, 8), (0, 300)], True),
    "a fight's boot": (FIGHT, S.STAGES[4][2], False),
    'a fight, paused': (FIGHT, [(0, 4), (A, 8), (0, 480), (8, 2), (0, 20)], True),
    "the reset's own boot": (FIELD, [(0, 50), (S.COMBO, 3), (0, 15)], False),
    "the title's first frames": (WORLD, S.STAGES[0][2], False),
    'the title': (WORLD, S.STAGES[0][2] + [(0, 200)], True),
    "the race's opening": (RACE, [(0, 10)], False),
    'the race': (RACE, [(0, 200)], True),
    'the ending': (ENDING, [(0, 140)], False),
    "a fight's exit tail": deaf("a fight's exit tail"),
    "op FF's jump": deaf("the race, the op's jump with the NMI off"),
    'a gate warp': deaf('a gate warp'),
    'a room being loaded': (_DOOR[1], _DOOR[2] + [(0, 30)], False),   # (never cut: the reset is the first frame after the load)
    **{n: (os.path.join('build', '_bootldr', 'any-%s.srm' % ''.join(c if c.isalnum() else '_' for c in '$0100 = %04X' % w)),
           LIST + [(0x120, 2), (0, 120)], False) for n, w in STOPS.items()},
}
TWICE = {'the field': 1, 'the title': 30}               # asked again that many frames after the first reset
AGAIN = {'the ending': 30}                              # ...after the first request, still waiting: nothing changes
OPTIONS = 0x1000                                        # CT_VPADS: the button that opens the options
UP, DOWN, RIGHT, PRESS, BACK = 0x010, 0x020, 0x080, 0x001, 0x100   # (ImGui reads the pad by place: SDL's A is the console's B)


def port(tag, state, pad, env):
    """The port's output, with no ROM file."""
    d = os.path.join(WORK, re.sub(r'\W+', '_', tag))
    os.makedirs(d, exist_ok=True)
    img, srm = os.path.join(d, 'seed.lakewram'), os.path.join(d, 'port.srm')
    boot = state is None or state.endswith('.srm')
    if boot:
        where, env = ['--boot'], dict(env, CT_SRAM_FRESH='1') if state is None else env
        if state:
            shutil.copyfile(os.path.join(ROOT, state), srm)   # (the game may write it)
    else:
        w, ramp = SEEDS[state]
        with open(img, 'wb') as fh:
            fh.write(b'#lakewram\nRAM:131072:' + w)
        where = ['--scene', str((w[0x100] | w[0x101] << 8) & 0x1FF), '--loadwram', img]
        env = dict(env, CT_SRAM_FRESH='1', CT_AUDIO_SEEDSTATE=state, **ramp)
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', CT_NO_ROM='1',
               CT_SRAM=srm, CT_AUDIO_LOCKSTEP='1', CT_WS_BATTLE_LEAD='1',
               CT_SEQBRITRACE='1', CT_FIELD_MEMMON='0100:2', CT_SHOTS=os.path.join(d, 'p'),
               CT_SHOTS_AT=str(sum(n for _, n in pad)), CT_SHOTS_EXIT='1', **env)
    cmd = [EXE, '--assets', 'ct_assets.dat'] + where + ['--walkscript', P.walkscript(P.argpad(pad))]
    try:
        return subprocess.run(cmd, cwd=ROOT, env=env, capture_output=True, text=True, errors='replace', timeout=120).stdout
    except subprocess.TimeoutExpired as e:              # (an options window left open waits for ever)
        return (e.stdout or b'').decode(errors='replace') if isinstance(e.stdout, (bytes, type(None))) else e.stdout


def after(out, at):
    """(the first reset from frame `at` on, the boot's first location and the title's light, both from that reset)."""
    resets = [(int(f), why) for why, f in re.findall(r'^reset: (.*?) -> C0/000E cold init at f(\d+)', out, re.M)]
    hit = next((r for r in resets if r[0] >= at), None)
    if not hit:
        return None, None, None, None
    r = hit[0]
    room = next((int(f) - r for f, v in re.findall(r'^fmemmon f(\d+) loc=\S+\s+0100=(\w+)', out, re.M) if int(f) > r and v[:4] == 'B101'),
                None)
    light = [(int(f) - r - (room or 0), b) for f, b in re.findall(r'^seqbri: f(\d+) \$038D=(\w+)', out, re.M) if int(f) > r + (room or 0)]
    return r, hit[1], room, light


def alike(a, b):
    """The title and its first light, of two runs: the same to a frame."""
    return all((x is None) == (y is None) and abs((x or 0) - (y or 0)) <= 1 for x, y in zip(a, b))


def run(name):
    state, pre, heard = CASES[name]
    at = sum(n for _, n in pre)
    r, why, room, light = after(port(name, state, pre + [(0, AFTER)], {'CT_RESET_ASK_AT': str(at)}), at)
    if r is None:
        return ['reset-ask: %s: asked f%d, never reset' % (name, at)]
    lit = lambda l: l[0][0] if l else None
    row = (room, lit(light))
    lines = ['reset-ask: %s: asked f%d, reset +%d (%s), the title %s, lit %s' % (name, at, r - at, why, *('never' if v is None else '+%d' % v for v in row))]
    if heard:
        c, _, *crow = after(port(name + ' combo', state, pre + [(S.COMBO, 3), (0, AFTER)], {}), at)
        lines.append('reset-ask: %s, L+R+Select+Start: %s' % (name, 'as the request' if c == r + 1 and alike((crow[0], lit(crow[1])), row) else
                                                              'DIFFERENT (reset %s, title %s)' % (c, crow[0])))
    if name in TWICE:
        two = '%d,%d' % (at, r + TWICE[name])
        s, _, *srow = after(port(name + ' twice', state, pre + [(0, AFTER + 120)], {'CT_RESET_ASK_AT': two}), r + 1)
        lines.append('reset-ask: %s, asked again +%d: %s' % (name, TWICE[name], 'never reset again' if s is None else
                     'reset +%d, the title %s' % (s - r, 'as after one' if alike((srow[0], None), (room, None)) else 'DIFFERENT')))
    if name in AGAIN:
        two = '%d,%d' % (at, at + AGAIN[name])
        s, _, *srow = after(port(name + ' again', state, pre + [(0, AFTER)], {'CT_RESET_ASK_AT': two}), at)
        lines.append('reset-ask: %s, asked again +%d while it waits: %s' % (name, AGAIN[name], 'as once' if s == r and alike((srow[0], lit(srow[1])), row) else 'DIFFERENT'))
    return lines


def window(what, keys):
    """The options opened at frame 30 and worked by a virtual controller, one press every six frames of its own clock."""
    spec = ',0:%X@30:3' % OPTIONS + ''.join(',0:%X@%d:3' % (k, 42 + 6 * i) for i, k in enumerate(keys))
    d = os.path.join(WORK, 'window')
    os.makedirs(d, exist_ok=True)
    out = port('window ' + what, FIELD, [(0, 90)], {
        'CT_VPADS': '+0@0' + spec, 'CT_SETTINGS': os.path.join(d, re.sub(r'\W+', '_', what) + '.ini'), 'CT_NOAUDIO': '1',
        'CT_OVERLAY_SHOT': os.path.join(d, 'o.bmp') + '@99999:9'})
    opened = re.search(r'^\[pads\] .*options=1', out, re.M)
    r = re.search(r"^reset: the options' Restart", out, re.M)
    return 'reset-ask: the window, %s: %s' % (what, 'it never opened' if not opened else 'the game resets' if r else 'the game goes on')


# Down past the first tab's rows, however many they are, to the last row's first button; Right, to Restart.
TO_BUTTON = [UP] + [DOWN] * 45 + [RIGHT]
WINDOW = {
    'Restart, Yes': TO_BUTTON + [PRESS, RIGHT, PRESS],
    'Restart, No': TO_BUTTON + [PRESS, PRESS, OPTIONS],
    'Restart, then the back button': TO_BUTTON + [PRESS, BACK, OPTIONS],
    'Restart, then the options button': TO_BUTTON + [PRESS, OPTIONS, OPTIONS],
}


def main():
    names = sys.argv[1:] or list(CASES)
    os.makedirs(os.path.join(ROOT, 'build', '_bootldr'), exist_ok=True)
    for word in STOPS.values():
        L.battery('$0100 = %04X' % word, L.LIST, word)
    need = {CASES[n][0] for n in names if n in CASES and CASES[n][0]} | {FIELD}
    for st in sorted(need):
        if not os.path.exists(os.path.join(ROOT, st)):
            print('reset-ask: no %s (python tools/fetch_saves.py, python tools/fixtures.py make)' % os.path.relpath(os.path.join(ROOT, st), ROOT))
            return 1
    P.TMP = WORK
    os.makedirs(WORK, exist_ok=True)
    SEEDS.update((st, (P.wram_of(st), P.load_fade_env(st))) for st in need if not st.endswith('.srm'))
    with ThreadPoolExecutor(14) as ex:
        rows = list(ex.map(run, [n for n in names if n in CASES]))
        wins = list(ex.map(lambda k: window(k, WINDOW[k]), [n for n in WINDOW if not sys.argv[1:] or n in names]))
    for lines in rows:
        print('\n'.join(lines))
    print('\n'.join(wins))
    return 0


if __name__ == '__main__':
    sys.exit(main())
