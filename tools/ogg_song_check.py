#!/usr/bin/env python3
"""A pack's OGG songs (src/mods/oggfile.c) -- a check.

    python tools/ogg_song_check.py [decoder|files|noise|seek|game]

`decoder`: the vendored decoder is the one that was read (its SHA-256), one file of ours sees it, and none calls its upper half, vorbisfile
(ov_...): ov_time_tell, ov_crosslap and every ov_..._lap have known faults in libvorbis 1.3.7 and no mended release.
`files`: OGG files a pack may hold, each made here and looked at by `Belthasar --pack-check`: loops said in every way, and the ones refused
with their reason, among them files no encoder writes: a codebook too large for the sound program's stack, a thousand streams in a row.
`noise`: 498 files with bytes changed at random, their pages' checksums made right again so that the change reaches the decoder: each is
played or refused, and the program ends by itself.
`seek`: `ct.exe --keepmusic oggread`: a place read after a seek is the place read from the beginning, sample for sample, and the song has all
its frames; also where the pages say their place wrong, as in a file cut or put into another container without encoding it again.
`game`: the field with an OGG tone in place of its song (as song_pack_check.py's `game`): its pitch, its loudness and what is beside it,
through the loop; the pictures and the game's own sound machine are those of a run without the pack.

The tone is ours: two steady tones and a click, encoded once by libvorbis at quality 6 (TONE: the headers and the 25 packets that differ).
Each tone's period fits a packet's 1,024 frames, so a packet may be repeated: songs of any length are put together here.
"""
import array
import base64
import hashlib
import math
import os
import random
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXE = os.path.join(ROOT, 'build', 'Belthasar.exe')
DUMMY = dict(SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy')
DECODER = 'e18ce0aaf7c63ca6a05e412a3e9a3b5ccf0c739aad5570d23986b419cbf0b8cf'     # minivorbis.h of edubart/minivorbis 4e40a167
FORBIDDEN = re.compile(r'\b(_?ov_\w+|ANALYSIS|TRAIN_\w+)\b')
RATE, HZ, FRAMES = 32040, 23 * 44100 / 1024, 500                                 # the sound processor's; the first tone's; the game run's
TONE = """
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
+bDdjp3ZazN2TUP/z13l3+eRo6k=
"""
CRC = []
for _i in range(256):
    _r = _i << 24
    for _ in range(8):
        _r = (_r << 1 ^ (0x04C11DB7 if _r & 0x80000000 else 0)) & 0xFFFFFFFF
    CRC.append(_r)


def crc(b):
    r = 0
    for v in b:
        r = (r << 8 & 0xFFFFFFFF) ^ CRC[r >> 24 ^ v]
    return r


def page(packets, gran, serial, no, flags):
    """A page of whole packets (255 pieces at most)."""
    lace = b''.join(b'\xff' * (len(p) // 255) + bytes([len(p) % 255]) for p in packets)
    b = bytearray(b'OggS\0' + struct.pack('<BqIIIB', flags, gran, serial, no, 0, len(lace)) + lace + b''.join(packets))
    b[22:26] = struct.pack('<I', crc(b))
    return bytes(b)


def stream(head, tags, setup, audio, serial=7, each=16, says=lambda at: at, pieces=0):
    """`audio`: (packet, frames it brings) pairs; `tags`: the comments; `says`: what a page says for its true place; `pieces`: pages of
    so many pieces of 255 bytes, the packets made longer, instead of `each` packets, so that a packet goes on from one page to the next."""
    said = b'\3vorbis' + struct.pack('<I', 4) + b'ours' + struct.pack('<I', len(tags)) + b''.join(struct.pack('<I', len(t)) + t for t in tags) + b'\1'
    out, at, no = [page([head], 0, serial, 0, 2)], 0, 2
    if len(said) + len(setup) < 60000:
        out.append(page([said, setup], 0, serial, 1, 0))
    else:                                                     # (comments of several pages: pieces of 255 x 255 bytes, each page after the first "continued")
        rest = said
        while len(rest) >= 65025:
            b = bytearray(b'OggS\0' + struct.pack('<BqIIIB', 1 if rest is not said else 0, -1, serial, no - 1, 0, 255) + b'\xff' * 255 + rest[:65025])
            b[22:26] = struct.pack('<I', crc(b))
            out.append(bytes(b))
            rest, no = rest[65025:], no + 1
        out.append(page([rest, setup], 0, serial, no - 1, 1))
        no += 1
    if pieces:
        cut, went = [], False                                  # (the pieces, whether one ends a packet, the place then)
        for k, (p, n) in enumerate(audio):
            p, at = p.ljust(400 + k % 2 * 110, b'\0'), at + n         # (longer, with zeros, which are no sound: a piece is as long as two packets)
            cut += [(p[i:i + 255], i + 255 > len(p), at) for i in range(0, len(p) + 1, 255)]
        for i in range(0, len(cut), pieces):
            some = cut[i:i + pieces]
            ends = [a for _, end, a in some if end]
            b = bytearray(b'OggS\0' + struct.pack('<BqIIIB', went | (4 if i + pieces >= len(cut) else 0), ends[-1] if ends else -1, serial, no, 0, len(some)) +
                          bytes(len(x) for x, _, _ in some) + b''.join(x for x, _, _ in some))
            b[22:26] = struct.pack('<I', crc(b))
            out.append(bytes(b))
            went, no = not some[-1][1], no + 1
        return b''.join(out)
    for i in range(0, len(audio), each):
        part = audio[i:i + each]
        at += sum(n for _, n in part)
        out.append(page([p for p, _ in part], says(at), serial, no, 4 if i + each >= len(audio) else 0))
        no += 1
    return b''.join(out)


def tone():
    b, parts = zlib.decompress(base64.b64decode(TONE)), []
    while b:
        n = struct.unpack('<H', b[:2])[0]
        parts.append(b[2:2 + n])
        b = b[2 + n:]
    return parts


def song(plan, tags=(), **how):
    """`plan`: 'a' and 'b' 1,024 frames of the first tone and of the second, 'c' and 'd' clicks (short blocks between long ones)."""
    p = tone()
    kinds = {'a': p[4:5], 'b': p[16:17], 'c': p[5:16], 'd': p[17:27]}
    size = lambda x: 2048 if x[0] & 2 else 256
    seq, audio, was = p[2:4] + [x for k in plan for x in kinds[k]], [], 0
    for x in seq:
        audio.append((x, (was + size(x)) // 4 if was else 0))
        was = size(x)
    return stream(p[0], [t.encode() for t in tags], p[1], audio, **how)


START = 128 // 2 + 1024 // 2                                  # the frames before the first 'a' (a short packet, then a long one): 576


class Bits:
    def __init__(self):
        self.v, self.n = 0, 0

    def __call__(self, v, n):
        self.v |= v << self.n
        self.n += n
        return self

    def bytes(self):
        return self.v.to_bytes((self.n + 7) // 8, 'little')


def crafted(books=((1 << 14, 1),), packets=64, serial=7):
    """Silence by the smallest headers there are, with codebooks of (entries, a power of two, and dimensions)."""
    head = b'\1vorbis' + struct.pack('<IBIIIIB', 0, 1, 44100, 0, 0, 0, 0x88) + b'\1'
    b = Bits()
    b(len(books) - 1, 8)
    for entries, dim in books:                                # every codeword as long as the next: a full tree
        bits = entries.bit_length() - 1
        b(0x564342, 24)(dim, 16)(entries, 24)(1, 1)(bits - 1, 5)(entries, entries.bit_length())(0, 4)
    b(0, 6)(0, 16)                                            # (a time setting: nothing)
    b(0, 6)(1, 16)(0, 5)(0, 2)(8, 4)                          # a floor of no partitions
    b(0, 6)(0, 16)(0, 24)(0, 24)(0, 24)(0, 6)(0, 8)(0, 3)(0, 1)   # a residue of nothing
    b(0, 6)(0, 16)(0, 1)(0, 1)(0, 2)(0, 8)(0, 8)(0, 8)        # one mapping
    b(0, 6)(0, 1)(0, 16)(0, 16)(0, 8)(1, 1)                   # one mode, short blocks
    return stream(head, [], b'\5vorbis' + b.bytes(), [(b'\0', 128 if i else 0) for i in range(packets)], serial)


def put(path, data):
    with open(path, 'wb') as f:
        f.write(data)


def look(d, pack, limit=60):
    t = time.time()
    r = subprocess.run([EXE, '--pack-check', pack], cwd=ROOT, env=dict(os.environ, **DUMMY), capture_output=True, text=True, errors='replace', timeout=limit)
    return r.returncode, (r.stdout + r.stderr).replace(d + os.sep, '').splitlines(), time.time() - t


def decoder():
    rc = 0
    with open(os.path.join(ROOT, 'vorbis', 'minivorbis.h'), 'rb') as f:
        same = hashlib.sha256(f.read().replace(b'\r\n', b'\n')).hexdigest() == DECODER
    sees, calls = [], []
    for base, _, names in os.walk(os.path.join(ROOT, 'src')):
        for name in names:
            if not name.endswith(('.c', '.h', '.cpp', '.m')):
                continue
            text = open(os.path.join(base, name), encoding='utf8', errors='replace').read()
            code = re.sub(r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\\n])*"', lambda m: m.group() if 'minivorbis.h' in m.group() and m.group()[0] == '"' else ' ', text, flags=re.S)
            sees += [name] if 'minivorbis.h' in code else []
            calls += ['%s in %s' % (m.group(1), name) for l in code.splitlines() for m in FORBIDDEN.finditer(l) if not l.startswith('#undef ')]
    lists = [os.path.join(ROOT, *p) for p in (('CMakeLists.txt',), ('android', 'CMakeLists.cmake'), ('switch', 'CMakeLists.cmake'))]
    lists = ''.join(open(p, encoding='utf8').read() for p in lists if os.path.exists(p))      # (a mutation lab has no android/)
    calls += ['%s in a build list' % m.group(1) for m in FORBIDDEN.finditer(lists)]
    if not same or calls or sees != ['oggfile.c']:
        rc = 1
    print('ogg-song: decoder: %s; seen by %s; %s' % ('as it was read' if same else 'CHANGED', ', '.join(sees), 'calls ' + '; '.join(calls) if calls else 'none of its faulty functions called'))
    return rc


def files():
    with tempfile.TemporaryDirectory() as d:
        pack = os.path.join(d, 'pack')
        m = os.path.join(pack, 'music')
        os.makedirs(m)
        os.makedirs(os.path.join(pack, 'sfx', 'field'))
        ab, p = 'aaaaaaaaaaaacbbbbbbbbbbbb', tone()
        n = lambda plan: START + sum({'a': 1024, 'b': 1024, 'c': 3200, 'd': 3072}[k] for k in plan)   # c: 1024 + 576 + 8 x 128 + 576
        plain = song(ab)
        hurt = bytearray(song(ab, each=3))
        hurt[-1500] ^= 1
        for name, data in {
                '000.ogg': song(ab),
                '001.OGG': song(ab, ['LOOPSTART=4672', 'LOOPLENGTH=8192']),
                '002.ogg': song(ab, ['title=mine', 'LoopStart=4672', 'loopend=12864']),
                '003.ogg': song(ab, ['LOOPSTART=4672', 'LOOPLENGTH=8192', 'LOOPEND=12864', 'LOOPSTART=4672']),
                '004.ogg': song(ab, ['LOOPSTART=4672']),
                '005.ogg': song(ab, ['LOOPSTART=4672', 'LOOPEND=%d' % n(ab)]),       # (the song's end is the frame after its last)
                '006.once.ogg': song(ab, ['LOOPSTART=nowhere']),                      # played once: its tags are not looked at
                '007.ogg': song(ab, ['LOOPSTART=4672', 'LOOPEND=%d' % (n(ab) + 1)]),
                '008.ogg': song(ab, ['LOOPSTART=4672', 'LOOPLENGTH=8192', 'LOOPEND=12863']),
                '009.ogg': song(ab, ['LOOPSTART=4672', 'LOOPLENGTH=0x2000']),
                '010.ogg': song(ab, ['LOOPLENGTH=8192']),
                '011.ogg': song(ab, ['LOOPSTART=4672', 'LOOPSTART=4673']),
                '012.ogg': song(ab, ['LOOPSTART=99999999999999999999', 'LOOPLENGTH=8192']),
                '013.ogg': song(ab, ['LOOPSTART=4672', 'LOOPLENGTH=4095']),
                '014.ogg': song('a'),
                '015.ogg': song(ab, each=3)[:-700],                                   # cut short: what is there plays
                '016.ogg': song(ab, ['METADATA_BLOCK_PICTURE=' + 'A' * 3000000]),     # a cover
                '017.ogg': b'OggS',
                '018.ogg': b'not a song at all' * 9,
                '019.ogg': page([b'OpusHead\1\2\0\0\x80\xbb\0\0\0\0\0'], 0, 7, 0, 2) + page([b'OpusTags\0\0\0\0\0\0\0\0'], 0, 7, 1, 0),
                '020.ogg': b'OggS' + bytes(random.Random(1).randbytes(20000)),
                '021.ogg': song(ab)[:3000],
                '022.ogg': stream(p[0][:11] + b'\6' + p[0][12:], [], p[1], [(p[2], 0)]),
                '023.ogg': stream(p[0][:12] + struct.pack('<I', 4000) + p[0][16:], [], p[1], [(p[2], 0)]),
                '024.ogg': crafted(),                                                 # the largest codebook that is taken
                '025.ogg': crafted(((1 << 15, 1),)),
                '026.ogg': crafted(((1 << 14, 1), (1 << 4, 0))),
                '027.ogg': crafted(((1 << 22, 1),) * 128),                             # half a gigabyte of codebooks in some hundred bytes
                '028.ogg': song(ab) + song(ab, serial=8),
                '029.ogg': b''.join(crafted(packets=2, serial=k) for k in range(20000)),   # the decoder calls itself once for each stream
                '030.ogg': page([p[0]], 0, 9, 0, 2) + song(ab),
                '031.ogg': song(ab) + b'\0' * 30000000,                                # its last page is looked for from the end back
                '032.ogg': song(ab).replace(struct.pack('<q', n(ab)), struct.pack('<q', n(ab) + 500000)),
                '037.ogg': bytes(hurt),                                                # one byte of its sound
                '038.ogg': song(ab, ['LOOPSTART= 4672 ', 'LOOPLENGTH=8192\0']),
                '039.ogg': song(ab, ['LOOPSTART=4672.0', 'LOOPLENGTH=8192']),
                '040.ogg': song(ab, ['LOOPEND=12864']),
                '041.ogg': song(ab, ['LOOPSTART=0', 'LOOPLENGTH=0']),                 # no loop, as some programs say it
                '042.ogg': song(ab, ['LOOPSTART=12864', 'LOOPEND=4672']),
                '043.ogg': page([b'\x80theora'], 0, 9, 0, 2) + plain[:58] + page([b'\x81theora', b'\x82theora'], 0, 9, 1, 0) + page([b'\0' * 9000], 64, 9, 2, 4) + plain[58:],   # a cover, as ffmpeg writes it
                '044.ogg': song(ab) + b'TAG' + b' ' * 125,
                '033.mp3': b'ID3', '034.ogx': b'OggS', '35.ogg': song(ab), '036.once.wave': b''}.items():
            if name == '032.ogg':                                                     # (it says more than it has; the page's checksum made right)
                at = data.rindex(b'OggS')
                last = bytearray(data[at:])
                last[22:26] = b'\0' * 4
                last[22:26] = struct.pack('<I', crc(last))
                data = data[:at] + bytes(last)
            put(os.path.join(m, name), data)
        put(os.path.join(pack, 'sfx', 'field', '000.ogg'), song(ab))
        rc, lines, _ = look(d, pack)
        for line in sorted(lines):
            if line.startswith('sound pack'):
                print('ogg-song: files: ' + line)
        print('ogg-song: files: exit %d' % rc)
    return 0


def noise(seed=1, turns=6):
    rnd, answers, slow, rc = random.Random(seed), 0, 0, 0
    base = [song('aaaaaaaacbbbbbbbbdaaaa', ['LOOPSTART=4672'], each=e) for e in (3, 16)] + [crafted(((1 << 8, 2), (1 << 4, 1)))]
    with tempfile.TemporaryDirectory() as d:
        for turn in range(turns):
            pack = os.path.join(d, 'p%d' % turn)
            m = os.path.join(pack, 'music')
            os.makedirs(m)
            for s in range(83):
                put(os.path.join(m, '%03d.ogg' % s), damaged(rnd, rnd.choice(base)))
            before = set(os.listdir(m))
            code, lines, took = look(d, pack, 120)
            said = next((re.search(r'(\d+) songs and 0 effects good, (\d+) refused', l) for l in lines if 'songs and' in l), None)
            good = said and int(said[1]) + int(said[2]) == 83 and code in (0, 1) and set(os.listdir(m)) == before
            answers, slow = answers + (83 if good else 0), max(slow, took)
            if not good:
                rc = 1
                print('ogg-song: noise: pack %d: EXIT %d, %s' % (turn, code, lines[-1:]))
    print('ogg-song: noise: %d of %d damaged files played or refused%s' % (answers, turns * 83, '' if slow < 30 else ', BUT A PACK TOOK %d SECONDS' % slow))
    return rc


def damaged(rnd, data):
    """Bytes changed, taken away or put in; most pages get a right checksum again."""
    b = bytearray(data)
    how = rnd.random()
    for _ in range(rnd.choice((1, 1, 2, 4, 12))):
        at = rnd.randrange(len(b)) if how < 0.4 else rnd.randrange(min(4200, len(b)))   # (half of them in the headers)
        kind = rnd.random()
        if len(b) < 600 or kind < 0.7:
            b[at] = rnd.choice((b[at] ^ 1 << rnd.randrange(8), rnd.randrange(256), 0, 255))
        elif kind < 0.85:
            del b[at:at + rnd.randrange(1, 300)]
        else:
            b[at:at] = b[at:at + rnd.randrange(1, 300)]
    if rnd.random() < 0.9:
        at = b.find(b'OggS')
        while at >= 0 and at + 27 <= len(b):
            end = at + 27 + b[at + 26]
            end += sum(b[at + 27:end])
            if end <= len(b):
                b[at + 22:at + 26] = b'\0' * 4
                b[at + 22:at + 26] = struct.pack('<I', crc(b[at:end]))
            at = b.find(b'OggS', at + 4)
    return bytes(b)


def seek():
    rnd, rc = random.Random(5), 0
    long = {'a': 1024, 'b': 1024, 'c': 3200, 'd': 3072}
    with tempfile.TemporaryDirectory() as d:
        for name, blocks, how in (('short', 12, {}), ('a page a packet', 300, dict(each=1)), ('long', 4000, dict(each=40)),
                                  ('packets over pages', 300, dict(pieces=7)), ('small pages', 60, dict(pieces=1)),
                                  ('cut, its start before 0', 300, dict(says=lambda at: max(at - 4810, 0))),
                                  ('cut, its start above 0', 300, dict(says=lambda at: at + 321930)),
                                  ('its places rounded', 300, dict(says=lambda at: round(round(at / 44.1) * 44.1) + at // 90000)),
                                  ('its first page says 100 less', 300, dict(each=2, says=lambda at: at - 100))):
            one = 1                                          # (the tones and the clicks in no order: no place is like another)
            plan = ''
            while len(plan) < blocks:
                plan += rnd.choice('ab' if one else 'b') * rnd.randrange(1, 9) + rnd.choice('cd')
            start = START + 1024 * 2
            put(os.path.join(d, 's.ogg'), song(plan, ['LOOPSTART=%d' % start, 'LOOPLENGTH=9000'], **how))
            r = subprocess.run([os.path.join(ROOT, 'build', 'ct.exe'), '--keepmusic', 'oggread', os.path.join(d, 's.ogg')], cwd=ROOT,
                               env=dict(os.environ, CT_AUDIO_SPC='machine'), capture_output=True, text=True, timeout=120)
            for line in (r.stdout + r.stderr).splitlines():
                if line.startswith('oggread: '):
                    print('ogg-song: seek: %s: of %d, %s' % (name, START + sum(long[k] for k in plan), line[9:]))
            rc |= r.returncode
    return rc


def run(d, name, pack):
    base = os.path.join(d, name)
    env = dict(os.environ, **DUMMY, CT_NOPACE='1', CT_AUDIO_FORCE='1', CT_AUDIO_SPC='machine', CT_AUDIO_PCM=base + '.pcm', CT_DSP_RAWPCM=base + '.dsp',
               CT_KEEP_MUSIC_TAP=base + '.tap')
    env.pop('CT_ART_PACK', None)
    if pack:
        env['CT_ART_PACK'] = pack
    return subprocess.Popen([EXE, '--assets', 'ct_assets.dat', '--scene', '1', '--selftest', base + '.pic', '--frames', str(FRAMES)], cwd=ROOT,
                            env=env, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)


def fit(x, hz):
    """A tone's loudness in x and what is left without it, in dB under it (least squares: no whole number of periods is needed)."""
    w = [2 * math.pi * hz * i / RATE for i in range(len(x))]
    s, c = [math.sin(p) for p in w], [math.cos(p) for p in w]
    dot = lambda a, b: sum(u * v for u, v in zip(a, b))
    ss, cc, sc, xs, xc = dot(s, s), dot(c, c), dot(s, c), dot(x, s), dot(x, c)
    det = ss * cc - sc * sc
    a, b = (xs * cc - xc * sc) / det, (xc * ss - xs * sc) / det
    rest = sum((v - a * u - b * t) ** 2 for v, u, t in zip(x, s, c)) / len(x)
    return math.hypot(a, b), 10 * math.log10(max(rest, 1e-9) / max((a * a + b * b) / 2, 1e-9))


def game():
    d, rc = tempfile.mkdtemp(), 0
    try:
        m = os.path.join(d, 'pack', 'music')
        os.makedirs(m)
        # a loop of 62 packets that begins inside one and ends at the same place of another: no step in the tone, with tone b after it
        put(os.path.join(m, 'all.tmp'), song('a' * 80 + 'b' * 9, ['LOOPSTART=%d' % (START + 9 * 1024 + 300), 'LOOPEND=%d' % (START + 71 * 1024 + 300)]))
        for s in range(83):
            shutil.copy(os.path.join(m, 'all.tmp'), os.path.join(m, '%03d.ogg' % s))
        runs = {'plain': run(d, 'plain', None), 'ogg': run(d, 'ogg', os.path.dirname(m))}
        err = {k: r.communicate(timeout=120)[1].decode('utf-8', 'replace') for k, r in runs.items()}
        read = lambda n, e: open(os.path.join(d, n + e), 'rb').read()
        tap = array.array('h', read('ogg', '.tap'))            # (music L R, effects L R, the console's L R)
        last = len(tap) // 6 - RATE * 4                        # the last 4 seconds: round the loop twice
        (l, noise_l), (r, noise_r) = (fit([tap[i * 6 + c] for i in range(last, len(tap) // 6)], HZ) for c in (0, 1))
        worst = max(noise_l, noise_r)
        print('ogg-song: game: a tone of %d Hz %d%% and %d%% as loud as its file, noise %s' %
              (HZ, round(l / 163.84), round(r / 81.92), 'under -40 dB' if worst < -40 else '%.1f dB' % worst))
        if '-v' in sys.argv:
            print('ogg-song: game: %.2f and %.2f dB' % (noise_l, noise_r))
        rc = read('ogg', '.pic') != read('plain', '.pic') or read('ogg', '.dsp') != read('plain', '.dsp') or 'lost its step' in err['ogg']
        print('ogg-song: game: the pictures and the game\'s sound machine %s' % ('differ' if rc else 'are the plain run\'s'))
    finally:
        shutil.rmtree(d, ignore_errors=True)
    return int(rc)


if __name__ == '__main__':
    asked = [a for a in sys.argv[1:] if a[0] != '-'] or ['decoder', 'files', 'noise', 'seek', 'game']
    sys.exit(max({'decoder': decoder, 'files': files, 'noise': noise, 'seek': seek, 'game': game}[a]() for a in asked))
