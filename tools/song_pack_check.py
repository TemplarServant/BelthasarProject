#!/usr/bin/env python3
"""A pack's songs and sound effects in the game (src/mods/soundpack.c, src/sound/keep_music.c) -- a check.

    python tools/song_pack_check.py [files|game|effects]

`files`: WAV files a pack may hold, each made here and looked at by `Belthasar --pack-check`: the kinds that are good, the ones refused
with their reason, and a pack that holds songs and nothing else (no pack.ini).
`game`: the field for some seconds with tones in place of the song, each sample as it is mixed (CT_KEEP_MUSIC_TAP, 32,040 a second). At each rate and
kind of sample the tone has to come out at its pitch and loudness with nothing beside it (the noise, in dB under the tone), through the
loop as well; a tone no console sample can carry has to be gone; and the game's pictures and its own sound machine stay those of a run
without the pack.
`effects`: the game's own effects written out and read back as a pack's (`ct.exe --keepmusic effectfiles`, in a folder that goes away).
"""
import array
import math
import os
import shutil
import struct
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXE = os.path.join(ROOT, 'build', 'Belthasar.exe')
RATE, FRAMES = 32040, 500


def chunk(name, data):
    return name + struct.pack('<I', len(data)) + data + b'\0' * (len(data) & 1)


def wav(path, rate, samples, kind='16', channels=2, loop=None, extra=b''):
    """`samples`: -1..1, one a frame; the right channel has them at half."""
    size = {'8': 1, '16': 2, '24': 3, '32': 4, 'f32': 4}[kind]
    top = 1 << (size * 8 - 1)

    def one(v):
        if kind == 'f32':
            return struct.pack('<f', v)
        n = max(-top, min(top - 1, round(v * top)))
        return bytes([n + 128]) if kind == '8' else (n & (1 << size * 8) - 1).to_bytes(size, 'little')
    data = b''.join(one(v) + (one(v / 2) if channels == 2 else b'') for v in samples)
    fmt = struct.pack('<HHIIHH', 3 if kind == 'f32' else 1, channels, rate, rate * channels * size, channels * size, size * 8)
    smpl = chunk(b'smpl', struct.pack('<9I6I', 0, 0, 0, 60, 0, 0, 0, 1, 0, 0, 0, loop[0], loop[1], 0, 0)) if loop else b''
    body = b'WAVE' + chunk(b'fmt ', fmt) + extra + smpl + chunk(b'data', data)
    with open(path, 'wb') as f:
        f.write(b'RIFF' + struct.pack('<I', len(body)) + body)


def tone(rate, hz, n, loud=0.5):
    return [loud * math.sin(2 * math.pi * hz * i / rate) for i in range(n)]


def files():
    with tempfile.TemporaryDirectory() as d:
        m = os.path.join(d, 'pack', 'music')
        os.makedirs(m)
        t = tone(44100, 441, 44100)
        wav(os.path.join(m, '000.wav'), 44100, t)
        wav(os.path.join(m, '001.WAV'), 8000, t, '8', 1)
        wav(os.path.join(m, '002.once.wav'), 192000, t, '24')
        wav(os.path.join(m, '003.wav'), 48000, t, 'f32', loop=(4410, 44099), extra=chunk(b'LIST', b'odd'))
        wav(os.path.join(m, '004.wav'), 48000, t, loop=(4410, 44100))
        wav(os.path.join(m, '005.wav'), 4000, t)
        wav(os.path.join(m, '006.wav'), 44100, t[:400])
        wav(os.path.join(m, '083.wav'), 44100, t)
        wav(os.path.join(m, '7.wav'), 44100, t)
        wav(os.path.join(m, '002.wav'), 44100, t)
        with open(os.path.join(m, '010.wav'), 'wb') as f:
            f.write(b'not a song at all')
        with open(os.path.join(m, '011.ogg'), 'wb') as f:
            f.write(b'OggS')
        whole = open(os.path.join(m, '000.wav'), 'rb').read()
        for name, at, v in (('012', 20, b'\x55\0'), ('013', 22, b'\6\0')):
            with open(os.path.join(m, name + '.wav'), 'wb') as f:
                f.write(whole[:at] + v + whole[at + 2:])
        with open(os.path.join(m, '014.wav'), 'wb') as f:      # cut short: what is there plays
            f.write(whole[:len(whole) // 2])
        with open(os.path.join(m, 'notes.txt'), 'w') as f:
            f.write('mine')
        for name in ('field', 'battle'):
            os.makedirs(os.path.join(d, 'pack', 'sfx', name))
        fx = lambda name: os.path.join(d, 'pack', 'sfx', *name.split('/'))
        wav(fx('field/000.wav'), 44100, t[:200])              # an effect may be this short, and its loop
        wav(fx('field/255.wav'), 22050, t[:4410], '8', 1, loop=(100, 199))
        wav(fx('battle/000.wav'), 96000, t, 'f32')
        wav(fx('field/256.wav'), 44100, t)
        wav(fx('field/001.once.wav'), 44100, t)
        wav(fx('battle/002.wav'), 44100, t[:10])
        wav(fx('battle/003.wav'), 44100, t, loop=(4410, 44100))
        wav(fx('battle/004.wav'), 8000, [0] * 480000, '8', 1)
        r = subprocess.run([EXE, '--pack-check', os.path.join(d, 'pack')], cwd=ROOT, capture_output=True, text=True, errors='replace')
        for line in sorted((r.stdout + r.stderr).replace(d + os.sep, '').splitlines()):
            if line.startswith(('sound pack', 'art pack')):
                print('song-pack: files: ' + line)
        print('song-pack: files: exit %d' % r.returncode)
    return 0


def effects():
    with tempfile.TemporaryDirectory() as d:
        env = dict(os.environ, CT_AUDIO_SPC='machine', CT_ART_PACK=os.path.join(d, 'pack'))
        ct = [os.path.join(ROOT, 'build', 'ct.exe'), '--keepmusic']
        rc = subprocess.run(ct + ['effectfiles', 'save=90'], cwd=ROOT, env=env).returncode
        for i, (rate, hz, kind) in enumerate(((44100, 1000, '16'), (96000, 3000, 'f32'), (22050, 1000, '24'))):
            pack = os.path.join(d, 'tone%d' % i)               # a loop of a fifth of a second, whole periods, after a silence
            os.makedirs(os.path.join(pack, 'sfx', 'field'))
            at = rate // 5
            wav(os.path.join(pack, 'sfx', 'field', '007.wav'), rate, [0.0] * at + tone(rate, hz, rate // 2)[at:], kind, loop=(at, at + rate // 5 - 1))
            print('keepmusic: effect tone: %d Hz at %d' % (hz, rate), flush=True)
            rc |= subprocess.run(ct + ['effecttone', '7', str(hz)], cwd=ROOT, env=dict(env, CT_ART_PACK=pack)).returncode
        return rc


def run(d, name, pack):
    base = os.path.join(d, name)
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', CT_AUDIO_FORCE='1', CT_AUDIO_SPC='machine',
               CT_AUDIO_PCM=base + '.pcm', CT_DSP_RAWPCM=base + '.dsp', CT_KEEP_MUSIC_TAP=base + '.tap')
    env.pop('CT_ART_PACK', None)
    if pack:
        env['CT_ART_PACK'] = pack
    return subprocess.Popen([EXE, '--assets', 'ct_assets.dat', '--scene', '1', '--selftest', base + '.pic', '--frames', str(FRAMES)], cwd=ROOT,
                            env=env, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)


def fit(x, hz):
    """A tone's loudness in x, and what is left without it, in dB under it."""
    w = [2 * math.pi * hz * i / RATE for i in range(len(x))]
    a = 2 * sum(v * math.sin(p) for v, p in zip(x, w)) / len(x)
    b = 2 * sum(v * math.cos(p) for v, p in zip(x, w)) / len(x)
    rest = sum((v - a * math.sin(p) - b * math.cos(p)) ** 2 for v, p in zip(x, w)) / len(x)
    return math.hypot(a, b), 10 * math.log10(max(rest, 1e-9) / max((a * a + b * b) / 2, 1e-9))


def game():
    cases = (('44100-16', 44100, 1000, '16', 2), ('48000-24', 48000, 3000, '24', 2), ('22050-8', 22050, 1000, '8', 1), ('96000-f32', 96000, 9000, 'f32', 2),
             ('32040-16', 32040, 1000, '16', 2), ('48000-20kHz', 48000, 20000, '16', 2))
    d, rc = tempfile.mkdtemp(), 0
    try:
        runs = {'plain': run(d, 'plain', None)}
        for name, rate, hz, kind, channels in cases:
            m = os.path.join(d, 'p' + name, 'music')
            os.makedirs(m)
            n = rate * 2                                      # (2 seconds: whole periods, so a loop is no step)
            wav(os.path.join(m, 'all.tmp'), rate, tone(rate, hz, n), kind, channels, (rate // 2, n - 1))
            for song in range(83):
                shutil.copy(os.path.join(m, 'all.tmp'), os.path.join(m, '%03d.wav' % song))
            runs[name] = run(d, name, os.path.dirname(m))
        err = {k: r.communicate(timeout=120)[1].decode('utf-8', 'replace') for k, r in runs.items()}
        read = lambda n, e: open(os.path.join(d, n + e), 'rb').read()
        for name, rate, hz, kind, channels in cases:
            tap = array.array('h', read(name, '.tap'))        # (music L R, effects L R, the console's L R)
            tail = array.array('h', (v for i in range(len(tap) - RATE * 6 * 4, len(tap), 6) for v in tap[i:i + 2]))   # the last 4 seconds: past a loop's end twice
            if read(name, '.pcm') == read('plain', '.pcm'):
                print('song-pack: game: %s: THE SPEAKERS GET THE GAME\'S SONG' % name)
                rc = 1
            if hz > 16000:
                print('song-pack: game: %s: at most %d of 32767' % (name, max(abs(v) for v in tail)))
            else:
                (l, noise), (r, _) = fit(tail[0::2], hz), fit(tail[1::2], hz)
                good = noise < (-40 if kind == '8' else -80)
                print('song-pack: game: %s: a tone of %d Hz %d%% and %d%% as loud as its file, noise %s' %
                      (name, hz, round(l / 163.84), round(r / (163.84 if channels == 1 else 81.92)), 'under %d dB' % (-40 if kind == '8' else -80) if good else '%.1f dB' % noise))
            same = read(name, '.pic') == read('plain', '.pic') and read(name, '.dsp') == read('plain', '.dsp')
            if not same or 'lost its step' in err[name]:
                print('song-pack: game: %s: THE GAME DIFFERS' % name)
                rc = 1
        print('song-pack: game: the pictures and the game\'s sound machine %s' % ('differ' if rc else 'are the plain run\'s'))
    finally:
        shutil.rmtree(d, ignore_errors=True)
    return rc


if __name__ == '__main__':
    sys.exit((files() if 'files' in sys.argv else 0) | (effects() if 'effects' in sys.argv else 0) | (game() if 'game' in sys.argv else 0))
