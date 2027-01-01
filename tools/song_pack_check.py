#!/usr/bin/env python3
"""A pack's songs and sound effects in the game (src/mods/soundpack.c, src/sound/keep_music.c) -- a check.

    python tools/song_pack_check.py [files|game|effects|songs|where]

`files`: WAV files a pack may hold, each made here and looked at by `Belthasar --pack-check`: the kinds that are good, the ones refused
with their reason, and a pack that holds songs and nothing else (no pack.ini).
`game`: the field for some seconds with tones in place of the song, each sample as it is mixed (CT_KEEP_MUSIC_TAP, 32,040 a second). At each rate and
kind of sample the tone has to come out at its pitch and loudness with nothing beside it (the noise, in dB under the tone), through the
loop as well; a tone no console sample can carry has to be gone; and the game's pictures and its own sound machine stay those of a run
without the pack.
`effects`: the game's own effects written out and read back as a pack's (`ct.exe --keepmusic effectfiles`, in a folder that goes away).
`songs`: five of the game's songs the same way (`ct.exe --keepmusic songfiles`): a short loop, two that end, a long one, one that never comes round.
`where`: the lists of where each song and effect plays (`Belthasar --sounds-where`, from the data file) against the same walk made here
over the ROM: the places' headers and scripts with the tools' own reader, the worlds' with world_script_census.
"""
import array
import math
import os
import re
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


def songs(which='12,1C,2E,41,13'):
    with tempfile.TemporaryDirectory() as d:
        env = dict(os.environ, CT_AUDIO_SPC='machine', CT_ART_PACK=os.path.join(d, 'pack'))
        return subprocess.run([os.path.join(ROOT, 'build', 'ct.exe'), '--keepmusic', 'songfiles', which], cwd=ROOT, env=env).returncode


def where():
    sys.path[:0] = [os.path.join(ROOT, 'tools'), os.path.join(ROOT, 'assets')]
    from ctlib import rom as romlib, script
    import world_script_census as census
    rom = romlib.load(os.path.join(ROOT, 'Chrono_Trigger_USA_SNES.sfc'))
    reader, mine, theirs = script._assets_script(), set(), set()
    kinds = ('the song of world', 'the song of', 'script of world', 'script of')

    def command(kind, place, cmd, sound):
        if cmd in (0x18, 0x19) or (cmd in (0x10, 0x11, 0x14, 0x15) and sound < 83):     # (song FF is a stop)
            mine.add(('song' if cmd < 0x18 else 'effect', sound, kind, place))
    for loc in range(512):
        head = script.scene_header(rom, loc)['raw']
        if not head[0] & 0x80:
            command('the song of', loc, 0x10, head[0])
        try:
            objs, body, _ = script.load(rom, loc)
        except Exception:                                      # (a place with no script)
            continue
        starts = sorted({p for o in objs for p in o if 0 <= p < len(body)} | {0})
        ops, at = {}, 0
        while at < len(body):                                  # (every instruction, also those after a return)
            ops[at] = body[at]
            at += max(1, reader.op_len(body, at)) if at + 3 < len(body) else 1
        if not set(starts) <= set(ops):
            print('sounds-where: place %03d: a function begins inside an instruction' % loc)
        for o, op in ops.items():
            if o + (2 if op == 0xEC else 1) >= len(body):
                continue
            if op in (0xE8, 0xEA):
                command('script of', loc, 0x18 if op == 0xE8 else 0x10, body[o + 1])
            elif op == 0xEC:
                command('script of', loc, body[o + 1], body[o + 2])
    for w in range(8):
        for q, _ in census.walk(rom, census.world_script(rom, w))[0].values():
            if q[0] in (0x3B, 0x3C, 0x3D, 0x4A):
                command('script of world', w, 0x18 if q[0] < 0x3D else 0x10, q[1])
            elif q[0] == 0x4B:
                command('script of world', w, q[1], q[2])
    with tempfile.TemporaryDirectory() as d:
        env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy')
        subprocess.run([EXE, '--assets', 'ct_assets.dat', '--sounds-where', d], cwd=ROOT, env=env, timeout=60, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        regions = own = 0
        for what, name in (('song', 'music'), ('effect', 'sfx')):
            sound = -1
            for line in open(os.path.join(d, name, 'where.txt'), encoding='utf8'):
                if re.match(r'(field/)?\d{3}  [0-9A-F]{2}$', line):
                    sound = int(line.split()[1], 16)
                    continue
                kind = next((k for k in kinds if line.startswith('    ') and k in line.replace('the world map', 'world')), None)
                if kind is None:
                    own += line.startswith('    ') and 'no use' not in line
                    continue
                for place in re.findall(r'(?:map|of|,) (\d+)', line):
                    if kind == 'the song of world':
                        regions += 1
                    else:
                        theirs.add((what, sound, kind, int(place)))
    for s in sorted(mine ^ theirs)[:10]:
        print('sounds-where: %s: %s' % ('NOT IN THE LIST' if s in mine else 'NOT IN THE ROM', s))
    print('sounds-where: %d uses in the ROM, %d in the lists, %d not in both; %d songs of the worlds\' regions, %d sounds of the code' %
          (len(mine), len(theirs), len(mine ^ theirs), regions, own))
    return mine != theirs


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
    sys.exit((files() if 'files' in sys.argv else 0) | (effects() if 'effects' in sys.argv else 0) | (songs() if 'songs' in sys.argv else 0) |
             (where() if 'where' in sys.argv else 0) | (game() if 'game' in sys.argv else 0))
