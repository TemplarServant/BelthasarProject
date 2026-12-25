#!/usr/bin/env python3
"""The mod "the music keeps its voices" (src/sound/keep_music.h) in the game: the cathedral's inner rooms (loc $082, song
$3C, its bass on voice 7), the menu open and the cursor moving -- the cursor's sound takes voices 7 and 6.

    python tools/keep_music_cmp.py

Three runs of the same frames: the mod off, the mod on, the mod on with the cursor left alone. Compared:
  - the game: the mod on prints what it prints off, and its last picture is the same;
  - the game's own sound machine: every sample it makes with the mod on is the one it makes off;
  - the music: the song's part is the same, sample for sample, whether the cursor moves or not.

    keepmusic-church: 48 cursor sounds; the game identical, its own machine identical, the music identical in <n> / <n> samples
"""
import array
import os
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join('build', '_keepmusic')
STATE = 'saves/battle_re/party3_field.lakewram'
MOVES = ','.join(['r:2,n:20,r:2,n:20,l:2,n:20,l:2,n:20'] * 6)
FRAMES = 1100


def start(name, on, script):
    base = os.path.join(OUT, name)
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', CT_AUDIO_FORCE='1',
               CT_AUDIO_LOCKSTEP='1', CT_AUDIO_SPC='machine', CT_MENUSFX='1', CT_KEEP_MUSIC=str(on),
               CT_DSP_RAWPCM=base + '.raw', CT_KEEP_MUSIC_TAP=base + '.tap')
    argv = [os.path.join(ROOT, 'build', 'Belthasar.exe'), '--assets', 'ct_assets.dat', '--scene', '130', '--loadwram', STATE,
            '--walkscript', script, '--selftest', base + '.pic', '--frames', str(FRAMES)]
    return subprocess.Popen(argv, cwd=ROOT, env=env, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)


def words(name):
    a = array.array('h')
    with open(os.path.join(ROOT, OUT, name), 'rb') as f:
        a.frombytes(f.read())
    return a


def read(name):
    with open(os.path.join(ROOT, OUT, name), 'rb') as f:
        return f.read()


def main():
    os.makedirs(os.path.join(ROOT, OUT), exist_ok=True)
    for f in os.listdir(os.path.join(ROOT, OUT)):
        if f.rsplit('.', 1)[-1] in ('raw', 'tap', 'pic'):
            os.remove(os.path.join(ROOT, OUT, f))
    move, still = 'n:400,m:1,n:60,%s,n:%d' % (MOVES, FRAMES), 'n:400,m:1,n:%d' % FRAMES
    runs = [start('off', 0, move), start('on', 1, move), start('still', 1, still)]
    out = [r.communicate(timeout=100)[0].decode('utf-8', 'replace') for r in runs]
    cursor = sum('posted' in l and 'cmd=18 id=00' in l for l in out[1].splitlines())
    game = out[0].replace('off.', 'on.') == out[1] and read('off.pic') == read('on.pic')
    raw, tap, alone = words('off.raw'), words('on.tap'), words('still.tap')      # L R | music L R, effects L R, console L R
    n, skip = len(tap) // 6, len(raw) // 2 - len(tap) // 6
    own = skip >= 0 and all(tap[4 + c::6] == raw[skip * 2 + c::2] for c in (0, 1))
    m = min(n, len(alone) // 6)
    same = sum(tap[i * 6] == alone[i * 6] and tap[i * 6 + 1] == alone[i * 6 + 1] for i in range(m))
    heard = any(tap[2::6]) and any(tap[0::6])
    print('keepmusic-church: %d cursor sounds%s; the game %s, its own machine %s, the music identical in %d / %d samples'
          % (cursor, '' if heard else ' (NOTHING HEARD)', 'identical' if game else 'DIFFERS', 'identical' if own else 'DIFFERS',
             same, n))
    return 0 if game and own and heard and cursor and same == n else 1


if __name__ == '__main__':
    sys.exit(main())
