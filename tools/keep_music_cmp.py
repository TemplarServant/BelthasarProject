#!/usr/bin/env python3
"""The mod "the music keeps its voices" (src/sound/keep_music.h) in the game: the cathedral's inner rooms (loc $082, song
$3C, its bass on voice 7), the menu open and the cursor moving -- the cursor's sound takes voices 7 and 6.

    python tools/keep_music_cmp.py

Three runs of the same frames: the mod off, the mod on, the mod on with the cursor left alone. Compared:
  - the game: the mod on prints what it prints off, and its last picture is the same;
  - the game's own sound machine: every sample it makes with the mod on is the one it makes off;
  - the music: the song's part is the same, sample for sample, whether the cursor moves or not.

    keepmusic-church: 48 cursor sounds; the game identical, its own machine identical, the music identical in <n> / <n> samples

    python tools/keep_music_cmp.py option

The option of ct_settings.ini (`music_keeps_voices` under [sound]), read as a run with a window reads it. The same frames,
and the sound that goes to the speakers (CT_AUDIO_PCM), against a run told CT_KEEP_MUSIC=0 or 1:
  - nobody asks: a headless run, and a run whose file lacks the key, sound as 0; the file saying 0 too;
  - the file says 1: as 1;
  - turned on and off as the song plays (CT_SETTINGS_AT): as 0 up to the frame it goes on and from the one it goes off.

    keepmusic-option: headless as today, no key as today, key=0 as today, key=1 the mod; turned on at 600: 0 of 600 frames before it differ, <n> of 200 with it, 0 of <n> after it goes off at 800; the game identical

    python tools/keep_music_cmp.py both

Both sound mods as the file has them, `instant_sound_uploads=1` with `music_keeps_voices` 0 and 1: the attract demo's first
6,500 frames, its songs changing between scenes and fights with their effects. The game prints the same and draws the same last
picture, its own sound machine makes the same samples, and the song's machine never loses its step; in every second the music
is there: its part is at least a quarter as loud as what the effects leave of the console's sound. A third run without the
instant uploads shows that they were on.

    keepmusic-both: 22 songs asked for, 18 effects; the game identical, its own machine identical in <n> samples, the sound to the speakers another, no step lost, the music gone in 0 of 106 seconds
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


ON, OFF, BLOCK = 600, 800, 534 * 4           # the switch's frames; a frame of CT_AUDIO_PCM


def start_option(name, ini, extra, game=None, frames=FRAMES, err=subprocess.DEVNULL):
    base = os.path.join(OUT, 'o_' + name)
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', CT_AUDIO_FORCE='1',
               CT_AUDIO_LOCKSTEP='1', CT_AUDIO_SPC='machine', CT_MENUSFX='1', CT_AUDIO_PCM=base + '.pcm',
               CT_SHOTS=base, CT_SHOTS_AT=str(frames), CT_SHOTS_EXIT='1', **extra)
    if 'CT_KEEP_MUSIC' not in extra:
        env.pop('CT_KEEP_MUSIC', None)
    if ini is not None:                                  # (a run that reads the file: a window, not shown)
        with open(os.path.join(ROOT, base + '.ini'), 'w') as f:
            f.write('[video]\nvsync=0\ninterpolation=0\n\n[sound]\n' + ini)
        env.update(CT_SETTINGS=base + '.ini', CT_OVERLAY_SHOT=base + '.bmp@%d:9' % (frames + 900), CT_OVERLAY_SHOT_SIZE='256x224')
    argv = [os.path.join(ROOT, 'build', 'Belthasar.exe'), '--assets', 'ct_assets.dat'] + (game or
            ['--scene', '130', '--loadwram', STATE, '--walkscript', 'n:400,m:1,n:60,%s,n:%d' % (MOVES, FRAMES)])
    return subprocess.Popen(argv, cwd=ROOT, env=env, stdout=subprocess.PIPE, stderr=err)


def both():
    ini, last, runs = 'music_keeps_voices=%d\n\n[timing]\ninstant_sound_uploads=%d\n', 6500, {}
    for name, inst, keep, frames in (('b_off', 1, 0, last), ('b_on', 1, 1, last), ('b_wait', 0, 0, 2500)):
        extra = {'CT_SNDPOSTS': '1', 'CT_DSP_RAWPCM': os.path.join(OUT, 'o_%s.dsp' % name)}
        if keep:
            extra['CT_KEEP_MUSIC_TAP'] = os.path.join(OUT, 'o_b_on.tap')
        runs[name] = start_option(name, ini % (keep, inst), extra, ['--scene', '433'], frames, subprocess.PIPE)
    text = {n: [x.decode('utf-8', 'replace').replace('o_' + n, '') for x in r.communicate(timeout=170)] for n, r in runs.items()}
    a, b = text['b_off'][0], text['b_on'][0]
    game = a == b and read('o_b_off_f%d.raw' % last) == read('o_b_on_f%d.raw' % last)
    dsp = read('o_b_off.dsp')
    own = dsp == read('o_b_on.dsp')
    posts = [l.split()[2] for l in a.splitlines() if l.startswith('sndpost ')]
    songs, effects = sum(p in ('cmd=10', 'cmd=11', 'cmd=14', 'cmd=15') for p in posts), sum(p in ('cmd=18', 'cmd=19') for p in posts)
    lost = text['b_on'][1].count('lost its step')
    other = read('o_b_off.pcm') != read('o_b_on.pcm')
    wait = read('o_b_wait.dsp')
    instant = wait != dsp[:len(wait)]
    tap, sec, loud, gone = words('o_b_on.tap'), 32000 * 6, 0, 0
    for k in range(0, len(tap) - sec, sec):                       # (the parts of a sample: the music, the effects, the console's own)
        music, fx, console = (sum(abs(x) for x in tap[k + c:k + sec:48]) for c in (0, 2, 4))
        if console > fx + 40 * (sec // 48):
            loud += 1
            gone += music * 4 < console - fx
    print('keepmusic-both: %d songs asked for%s, %d effects; the game %s, its own machine %s in %d samples, the sound to the speakers %s, %s, the music gone in %d of %d seconds'
          % (songs, '' if instant else ' (NOT INSTANT)', effects, 'identical' if game else 'DIFFERS', 'identical' if own else 'DIFFERS',
             len(dsp) // 4, 'another' if other else 'THE SAME', '%d STEPS LOST' % lost if lost else 'no step lost', gone, loud))
    return 0 if game and own and other and instant and not lost and not gone and loud and songs > 1 and effects else 1


def option():
    key = 'music_keeps_voices=%d\n'
    at = '%d:sound.music_keeps_voices=1,%d:sound.music_keeps_voices=0' % (ON, OFF)
    todo = [('off', '', {'CT_KEEP_MUSIC': '0'}), ('on', '', {'CT_KEEP_MUSIC': '1'}), ('headless', None, {}), ('nokey', '', {}),
            ('key0', key % 0, {}), ('key1', key % 1, {}), ('switch', '', {'CT_SETTINGS_AT': at})]
    for f in os.listdir(os.path.join(ROOT, OUT)):
        if f.startswith('o_'):
            os.remove(os.path.join(ROOT, OUT, f))
    text = {}
    for i in range(0, len(todo), 4):
        runs = [(t[0], start_option(*t)) for t in todo[i:i + 4]]
        for name, r in runs:
            text[name] = [l for l in r.communicate(timeout=100)[0].decode('utf-8', 'replace').splitlines()
                          if l.startswith(('menusfx', 'settings:'))]
    pcm = {t[0]: read('o_%s.pcm' % t[0]) for t in todo}
    pic = {t[0]: read('o_%s_f%d.raw' % (t[0], FRAMES)) for t in todo}
    off, on, sw = pcm['off'], pcm['on'], pcm['switch']
    n = len(off) // BLOCK
    diff = [k for k in range(n) if sw[k * BLOCK:(k + 1) * BLOCK] != off[k * BLOCK:(k + 1) * BLOCK]]
    before, held, after = (sum(a <= k < b for k in diff) for a, b in ((0, ON), (ON, OFF), (OFF, n)))
    switched = [l for l in text['switch'] if l.startswith('settings:')]
    game = all(pic[x] == pic['off'] and [l for l in text[x] if l.startswith('menusfx')] == text['off'] for x in pic) and text['off']
    says = lambda x: 'as today' if pcm[x] == off else 'the mod' if pcm[x] == on else 'NEITHER'
    print('keepmusic-option: headless %s, no key %s, key=0 %s, key=1 %s; turned on at %d: %d of %d frames before it differ, '
          '%d of %d with it, %d of %d after it goes off at %d; the game %s'
          % (says('headless'), says('nokey'), says('key0'), says('key1'), ON, before, ON, held, OFF - ON, after, n - OFF, OFF,
             'identical' if game else 'DIFFERS'))
    ok = (off != on and [says(x) for x in ('headless', 'nokey', 'key0', 'key1')] == ['as today'] * 3 + ['the mod']
          and not before and held and not after and len(switched) == 2 and len(sw) == len(off) and game)
    return 0 if ok else 1


def main():
    global OUT
    OUT = os.path.join(OUT, sys.argv[1] if len(sys.argv) > 1 else 'church')   # (the suite runs the three at once, and each empties its own)
    os.makedirs(os.path.join(ROOT, OUT), exist_ok=True)
    if sys.argv[1:] == ['option']:
        return option()
    if sys.argv[1:] == ['both']:
        return both()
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
