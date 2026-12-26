#!/usr/bin/env python3
"""F5 and F9, the debug capture keys, in every mode of the game -- a check.

    python tools/debug_keys_modes.py [--seeds] [row ...]

A capture is made in a room (loc 001); each row then starts Belthasar in a folder of its own that holds it, reaches a
mode and presses a key there (CT_DEBUG_KEYS). Port only: the keys are the port's.

  refused   F9 names the mode and loads nothing: picture and WRAM 10, 60 and 150 frames later are those of the same run
            without the key. F5 changes nothing either, writes its numbered capture and leaves ct_debug.state alone.
  entered   F9 loads the capture and the room goes on as if it had never been left: when the play clock ($0400) comes to
            the same count, the picture is that of the run that stayed. (An open $C3 stage left behind stops the field's
            own frame: the picture looked right and the clock stood.) F5 there makes the capture F9 reads only in a room.

The rows without --seeds need no save: the demo of the game's own start goes through most modes. --seeds runs the rest
(the story's race, a defeat, the gate, the Epoch's dive), on states other checks read. Prints one line a row.
"""
import concurrent.futures as cf
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXE = os.environ.get('CT_KEYS_EXE') or os.path.join(ROOT, 'build', 'Belthasar.exe')
ROOM = 0x001
BOOT = ['--boot']
WORLD = ['--scene', '1', '--at', '176', '216', '--play']


def seed(p):
    return os.path.join(ROOT, 'saves', *p.split('/'))


def poke(text):
    return {'CT_POKEWRAM_LIST': text}


# row: (arguments, the key's frame, the word F9 gives or None when it loads, environment)
ROWS = {
    'opening': (BOOT, 300, None, {}),
    'title': (BOOT, 2000, None, {}),
    'credits': (BOOT, 2800, None, {}),
    'demo-room': (BOOT, 3600, None, {}),
    'demo-race': (BOOT, 8400, None, {}),
    'demo-panorama': (BOOT, 8950, None, {}),
    'demo-world': (BOOT, 10700, None, {}),
    'room': (['--scene', '2'], 300, None, {}),
    'song-load': (['--scene', '2'], 10, None, {'CT_AUDIO_LOCKSTEP': '1', 'CT_AUDIO_FORCE': '1'}),
    'world': (WORLD + ['d:8;w:900'], 150, None, {}),
    'demo-fight': (BOOT, 4200, 'fight', {}),
    'ending': (['--scene', '90'], 900, 'ending', {}),
    'menu': (['--scene', '8', '--play', 'w:100;m:1;w:900'], 180, 'menu', {}),
    'pause': (['--scene', '8', '--play', 'w:100;s:1;w:900'], 150, 'pause', {}),
    'naming': (['--newgame', '--play', 'w:60;a:1;w:20;a:1;w:900'], 150, 'naming', {}),
    'shop': (['--scene', '8'], 180, 'shop', poke('100:7E0117=40,7E0125=80')),
    'exchange': (['--scene', '8'], 180, 'party exchange', poke('100:7E0117=40,7E0125=00')),
    'save-list': (['--scene', '8'], 180, 'save list', poke('100:7E0117=40,7E0125=02')),
    'door': (['--scene', '8'], 12, 'transition', {'CT_CHANGELOC': '5,20,20,0'}),
    'same-room-door': (['--scene', '8'], 12, 'transition', {'CT_CHANGELOC': '8,8,20,0'}),
    'world-menu': (WORLD + ['d:8;w:90;m:1;w:900'], 150, 'menu', {}),
    'world-map': (WORLD + ['d:8;w:900'], 200, 'map', poke('140:7E027C=06')),
    'time-gauge': (WORLD + ['d:8;w:900'], 200, 'time gauge', poke('140:7E027C=08')),
}
SEEDED = {
    'race': (['--scene', '223', '--loadwram', seed('race_re/race_user.lakewram'), '--walkscript', 'n:30,a:2,n:3000'], 400, 'race',
             {'CT_AUDIO_LOCKSTEP': '1', 'CT_AUDIO_SEEDSTATE': seed('race_re/race_user.state'), 'CT_SEED_VRAM': seed('race_re/race_user.state')}),
    'defeat': (['--scene', '19', '--loadwram', seed('battle_re/forest_pre_wrapped.lakewram')], 900, 'fight',
               {'CT_AUDIO_LOCKSTEP': '1', 'CT_BATTLE_PCHP': '1'}),
    'gate': (['--scene', '8', '--loadwram', seed('field_re/scene8_gate_c2200.lakewram')], 217, 'gate', {}),
    'epoch-dive': (['--scene', '432', '--loadwram', seed('lavos_re/cockpit_1b0_f1700.lakewram'), '--walkscript', ','.join(['n:30,a:2'] * 45 + ['n:900'])],
                   1500, None, {'CT_AUDIO_LOCKSTEP': '1', 'CT_AUDIO_SEEDSTATE': seed('lavos_re/cockpit_1b0_f1700.state'),
                                'CT_SEED_VRAM': seed('lavos_re/cockpit_1b0_f1700.state')}),
}


def read(d, name):
    p = os.path.join(d, name)
    if not os.path.exists(p):
        return None
    with open(p, 'rb') as f:
        return f.read()


def play(d, args, keys, frames, extra):
    """One run in the folder `d`: (its stderr, {frame: (picture, WRAM)})."""
    env = {k: v for k, v in os.environ.items() if not k.startswith('CT_') or k in ('CT_ROM', 'CT_NO_ROM')}
    at = ','.join(str(f) for f in frames)
    env.update(SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', CT_DEBUG_KEYS=keys, CT_SHOTS='s', CT_SHOTS_AT=at,
               CT_SHOTS_EXIT='1', CT_SHOTS_VRAM='1', CT_SRAM=os.path.join(d, 'x.srm'))
    env.setdefault('CT_ROM', os.path.join(ROOT, 'Chrono_Trigger_USA_SNES.sfc'))
    env.update(extra)
    r = subprocess.run([EXE, '--assets', os.path.join(ROOT, 'ct_assets.dat')] + args, cwd=d, env=env, capture_output=True, text=True,
                       errors='replace', timeout=200)
    return r.stderr, {f: (read(d, 's_f%d.raw' % f), read(d, 's_f%d.wram' % f)) for f in frames}


def clock(wram):
    """The play clock in frames ($0400 frames, $0401 seconds, $0402 minutes)."""
    return wram[0x400] + 60 * wram[0x401] + 3600 * wram[0x402]


CLOCK = 420                                              # the play clock at which a restored room is compared, in frames


def at_clock(got):
    """The run's (picture, WRAM) when the play clock reads CLOCK."""
    return next((v for f, v in sorted(got.items()) if v[1] and clock(v[1]) == CLOCK), None)


def f5_word(top, room, name, row):
    """F5 pressed where F9 loads: only a room's own frame becomes the capture F9 reads."""
    args, at, _, extra = row
    d = os.path.join(top, name + 'f5')
    shutil.copytree(room, d)
    play(d, args, 'f5@%d' % at, (at + 2,), extra)
    log = (read(d, 'ct_debug_log.txt') or b'').decode(errors='replace')
    word = re.findall(r'\[(.*?): ct_debug.state not updated\]', log)
    kept = [read(d, n) == read(room, n) for n in ('ct_debug.state', 'ct_debug.state.apu')]
    if not log or any(kept) != all(kept):
        return 'F5 NOT WRITTEN' if not log else 'F5 SPLIT THE PAIR'
    return 'F5 (%s) kept the capture' % word[0] if kept[0] and word else 'F5 made the capture' if not kept[0] and not word else 'F5 WRONG'


def entered(top, room, name, row, still):
    args, at, _, extra = row
    d = os.path.join(top, name)
    shutil.copytree(room, d)
    err, got = play(d, args, 'f9@%d' % at, range(at + 60, at + 360), extra)
    if '[debug] F9: loaded ct_debug.state' not in err:
        return 'NOT LOADED: ' + ' / '.join(re.findall(r'\[debug\] (F9.*)', err))
    waited = ' after a wait' if '[debug] F9: waited' in err else ''
    now = at_clock(got)
    if not now:
        return 'entered%s, but its play clock never came to %d' % (waited, CLOCK)
    lead = [(w[0x197] & 0x7F, w[0x1800 + (w[0x197] & 0x7F)], w[0x1880 + (w[0x197] & 0x7F)]) for w in (still[1], now[1])]
    return 'entered%s, the picture %s, the lead %s, the sound %s; %s' % (
        waited, 'as if never left' if now[0] == still[0] else 'DIFFERENT', 'in place' if lead[0] == lead[1] else 'MOVED',
        'restored' if 'no ct_debug.state.apu' not in err else 'NOT RESTORED', f5_word(top, room, name, row))


def refused(top, room, name, row):
    args, at, word, extra = row
    frames = (at + 10, at + 60, at + 150)
    runs = {}
    for key in ('none', 'f9@%d' % at, 'f5@%d' % at):
        d = os.path.join(top, name + key[:2])
        shutil.copytree(room, d)
        runs[key[:2]] = (d,) + play(d, args, key if key != 'none' else '', frames, extra)
    base = runs['no'][2]
    said = re.findall(r'\[debug\] F9: not now \((.*?)\)', runs['f9'][1])
    if not all(p and w for p, w in base.values()):
        return 'the run ended early'
    same = {k: base == runs[k][2] for k in ('f9', 'f5')}
    d5 = runs['f5'][0]
    kept = all(read(d5, n) == read(room, n) for n in ('ct_debug.state', 'ct_debug.state.apu'))
    numbered = os.path.exists(os.path.join(d5, 'ct_debug_001_frame.ppm')) and any(
        os.path.exists(os.path.join(d5, 'ct_debug_001.' + e)) for e in ('state', 'wram'))
    logged = '[%s: ct_debug.state not updated]' % word in (read(d5, 'ct_debug_log.txt') or b'').decode(errors='replace')
    return 'refused (%s), the game %s; F5 %s, the game %s, the room\'s capture %s' % (
        ', '.join(said) or 'NO WORD', 'as without the key' if same['f9'] else 'CHANGED',
        'numbered and logged' if numbered and logged else 'NOT WRITTEN', 'as without the key' if same['f5'] else 'CHANGED',
        'kept' if kept else 'OVERWRITTEN')


def main():
    names = [a for a in sys.argv[1:] if not a.startswith('--')]
    rows = SEEDED if '--seeds' in sys.argv else ROWS
    rows = {n: r for n, r in rows.items() if not names or n in names}
    with tempfile.TemporaryDirectory() as top:
        first, room = os.path.join(top, '_first'), os.path.join(top, '_room')
        os.makedirs(first)
        os.makedirs(room)
        still = at_clock(play(first, ['--scene', str(ROOM)], 'f5@200', range(260, 560), {})[1])
        for n in ('ct_debug.state', 'ct_debug.state.apu'):
            shutil.copy(os.path.join(first, n), room)

        def one(item):
            name, row = item
            return name, refused(top, room, name, row) if row[2] else entered(top, room, name, row, still)
        with cf.ThreadPoolExecutor(4) as ex:
            for name, line in ex.map(one, rows.items()):
                print('debug-keys: %-14s %s' % (name, line), flush=True)


main()
