#!/usr/bin/env python3
r"""The search finer than scan_rom_leaks.py's: small tables of the game written in the programs or in the source.

    python tools/release/fine_search.py programs <exe>... --corpus ct_assets.dat [--rom ROM] [--jobs 4]
        (the ct_assets.dat a package's own setup made: a developer's has no tables, and so no colours turned into RGB)
    python tools/release/fine_search.py source [src]      [--rom ROM]
    python tools/release/fine_search.py selftest          (planted cases in made-up data; no ROM)

scan_rom_leaks.py is sure to find a run of 39 bytes or more in a binary, and counts no window with fewer than 8 distinct
values. The Load screen's cursor table (36 bytes) shipped in 0.38.0 that way. This one lists, against the ROM and the
decompressed data:

  runs      every longest run of 16 bytes or more a program shares with them, wherever it is in the file
  columns   12 numbers or more of a program's data, one every 1-16 bytes, that are 12 bytes one every 1-16 of theirs: a table
            whose bytes became 16- or 32-bit numbers, or a field of a struct
  source    8 numbers or more of a constant table under src/, whole or by column, that are a byte or word column of the ROM

What a match is not told by itself: structure (a ramp, bit masks, a few values repeated) is left out here, the rest a person
reads. docs/RELEASE.md, "Game data and program constants", has the rule. A finding that was read and stays goes into
fine_known.json, by the hash of its bytes with the reason; no byte of the game is written there, nor printed without --show.
Exits 1 while a finding is not in that list:

    fine: programs: 31 finding(s), 31 read before, 0 to read
"""
import argparse
import glob
import hashlib
import json
import os
import re
import struct
import sys
from multiprocessing import Pool

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..'))
sys.path.insert(0, HERE)
KNOWN = os.path.join(HERE, 'fine_known.json')
RUN, COLUMN, TABLE = 16, 12, 8                    # the shortest finding of each kind
STEPS = range(1, 17)
PRIME = np.uint64(1099511628211)


# -- what is structure, not content --------------------------------------------------------------------------------------

def steps_evenly(v, lanes):
    """v read as interleaved lanes, each one stepping by a constant (modulo 256)."""
    return all(all((x[k + 1] - x[k]) & 255 == (x[1] - x[0]) & 255 for k in range(len(x) - 1))
               for x in (v[o::lanes] for o in range(lanes)))


def structure(v, column=False):
    """Too plain to be anyone's: under 5 values, bit masks, a ramp in 1, 2 or 4 lanes, mostly zeros, or fewer than 6
    numbers that the two before them do not foretell. A column also when fewer than 9 of its numbers are left once the
    lanes of one value are gone (the zeros between small 16-bit numbers), or its lanes only climb or fall by 3 or less."""
    if len(set(v)) < 5 or all(x & (x - 1) == 0 for x in v):
        return True
    if any(len(v) >= 4 * n and steps_evenly(v, n) for n in (1, 2, 4)):
        return True
    d = [(v[k + 1] - v[k]) & 255 for k in range(len(v) - 1)]
    if sum(1 for x in v if x) < 8 or sum(1 for k in range(1, len(d)) if d[k] != d[k - 1]) < 6:
        return True
    if not column:
        return False
    if steps_evenly(v, 3):
        return True
    for n in (1, 2, 4):
        live = [x for x in (v[o::n] for o in range(n)) if len(set(x)) > 1]
        if sum(map(len, live)) < 9 or all(slow(x) for x in live):
            return True
    return False


def slow(v):
    """v only climbs, or only falls, by 3 or less at a time."""
    d = [(v[k + 1] - v[k]) & 255 for k in range(len(v) - 1)]
    return all(x <= 3 for x in d) or all(x == 0 or x >= 253 for x in d)


# -- the programs ----------------------------------------------------------------------------------------------------------

def window_keys(a, width, step=1):
    """A 64-bit key of every window of `width` bytes, one every `step`."""
    n = len(a) - step * (width - 1)
    k = np.zeros(max(n, 0), np.uint64)
    for j in range(width if n > 0 else 0):
        k = k * PRIME + a[step * j:step * j + n].astype(np.uint64) + np.uint64(1)
    return k


def shared_runs(b, corpora):
    """{run: (place in b, corpus, place there)}: every longest run of RUN bytes or more of b that a corpus has."""
    from scan_rom_leaks import IDENT, KNOWN_BIN
    kb = window_keys(np.frombuffer(b, np.uint8), RUN)
    order = np.argsort(kb, kind='stable')
    ks, got = kb[order], {}
    for name, c in corpora:
        kc, done = window_keys(np.frombuffer(c, np.uint8), RUN), set()
        if not len(kc) or not len(ks):
            continue
        at = np.searchsorted(ks, kc)
        at[at == len(ks)] = 0
        for q in np.nonzero(ks[at] == kc)[0]:
            q, i = int(q), int(order[at[q]])
            if (i - q, q) in done or b[i:i + RUN] != c[q:q + RUN]:
                continue
            s, e = 0, RUN
            while i - s > 0 and q - s > 0 and b[i - s - 1] == c[q - s - 1]:
                s += 1
            while i + e < len(b) and q + e < len(c) and b[i + e] == c[q + e]:
                e += 1
            done.update((i - q, z) for z in range(q - s, q + e - RUN + 1))
            r = b[i - s:i + e]
            if (all(structure(r[z:z + RUN]) for z in range(len(r) - RUN + 1)) or IDENT.fullmatch(r)
                    or any(r in k for k in KNOWN_BIN)):
                continue
            got.setdefault(r, (i - s, name, q - s))
    return got


def table_data(c):
    """A CTAS container with our own words in it blanked, every place kept: the names, sizes and layout hashes that go before
    each generated table (tools/gen/pack_tables.py, entries 64-67). A program holds the same names; the tables' data stays."""
    if c[:4] != b'CTAS':
        return c
    out = bytearray(c)
    for k in range(struct.unpack_from('<I', c, 8)[0]):
        kind, _, at, size = struct.unpack_from('<IIII', c, 12 + 16 * k)
        if kind in (64, 67):
            out[at:at + size] = bytes(size)
        elif kind == 65:
            head = (1 + c[at] + 3) & ~3
            head += 16 + 4 * struct.unpack_from('<I', c, at + head + 12)[0]
            out[at:at + head] = bytes(head)
    return bytes(out)


def data_sections(b):
    """[(place in the file, bytes)] of a program's data: a PE's or an ELF's sections, else the whole file."""
    names = (b'.rdata', b'.data', b'.rodata', b'.data.rel.ro')
    if b[:2] == b'MZ':
        pe = struct.unpack_from('<I', b, 0x3C)[0]
        o = pe + 24 + struct.unpack_from('<H', b, pe + 20)[0]
        secs = [struct.unpack_from('<8sIIII', b, o + 40 * k) for k in range(struct.unpack_from('<H', b, pe + 6)[0])]
        return [(at, b[at:at + size]) for name, _, _, size, at in secs if name.rstrip(b'\0') in names]
    if b[:5] == b'\x7fELF\x02':
        off, = struct.unpack_from('<Q', b, 0x28)
        size, n, strings = struct.unpack_from('<HHH', b, 0x3A)
        secs = [struct.unpack_from('<IIQQQQ', b, off + size * k) for k in range(n)]
        out = [(s[4], b[s[4]:s[4] + s[5]]) for s in secs if s[1] == 1
               and b[secs[strings][4] + s[0]:].split(b'\0', 1)[0] in names] if n else []
        if out:
            return out
    return [(0, b)]


_JOB = {}


def _columns_start(sections, corpora):
    _JOB.update(sections=sections, corpora=[(n, np.frombuffer(c, np.uint8)) for n, c in corpora])


def _columns_job(steps):
    s, r = steps
    out = []
    for name, c in _JOB['corpora']:
        kc = window_keys(c, COLUMN, r)
        for base, raw in _JOB['sections']:
            a = np.frombuffer(raw, np.uint8)
            ka = window_keys(a, COLUMN, s)
            if not len(ka) or not len(kc):
                continue
            want = np.unique(ka)
            at = np.searchsorted(want, kc)
            at[at == len(want)] = 0
            hit = np.nonzero(want[at] == kc)[0]
            if not len(hit):
                continue
            hk = kc[hit]
            order = np.argsort(hk, kind='stable')
            hk, hit = hk[order], hit[order]
            at = np.searchsorted(hk, ka)
            at[at == len(hk)] = 0
            last = {}
            for i in np.nonzero(hk[at] == ka)[0]:
                i, q = int(i), int(hit[at[i]])
                if last.get(i % s, -1) >= i + s * (COLUMN - 1):
                    continue
                v = a[i:i + s * COLUMN:s].tolist()
                if v != c[q:q + r * COLUMN:r].tolist() or structure(v, True):
                    continue
                e = COLUMN
                while i + s * e < len(a) and q + r * e < len(c) and a[i + s * e] == c[q + r * e]:
                    e += 1
                last[i % s] = i + s * (e - 1)
                out.append((a[i:i + s * e:s].tobytes(), base + i, s, name, q, r))
    return out


def shared_columns(b, corpora, jobs):
    """{the numbers' low bytes: (place in b, step, corpus, place there, step there)}; a plain run (1, 1) is shared_runs'."""
    work, got = [(s, r) for s in STEPS for r in STEPS if (s, r) != (1, 1)], {}
    args = (data_sections(b), corpora)
    if jobs > 1:
        with Pool(jobs, _columns_start, args) as p:
            found = [f for l in p.imap_unordered(_columns_job, work) for f in l]
    else:
        _columns_start(*args)
        found = [f for w in work for f in _columns_job(w)]
    for v, *where in sorted(found, key=lambda f: (-len(f[0]), f[1:])):
        got.setdefault(v, tuple(where))
    return got


# -- the source ------------------------------------------------------------------------------------------------------------

COMMENT = re.compile(r'/\*.*?\*/|//[^\n]*', re.S)
TABLE_HEAD = re.compile(r'\b([A-Za-z_]\w*)\s*(?:\[[^\]=]*\]\s*)+=\s*\{')
NUMBER = re.compile(r"(?<![\w.])(-?(?:0[xX][0-9A-Fa-f]+|\d+))[uUlL]*\b(?!\.)|'(.)'")


def source_tables(text):
    """(line, name, numbers) of every array with an initializer: its numbers in the order they are written."""
    text = COMMENT.sub(lambda m: re.sub(r'[^\n]', ' ', m[0]), text)
    for m in TABLE_HEAD.finditer(text):
        i, depth = m.end(), 1
        while i < len(text) and depth:
            depth += (text[i] == '{') - (text[i] == '}')
            i += 1
        body = re.sub(r'"(?:\\.|[^"\\])*"', ' ', text[m.end():i - 1])
        v = [ord(x[2]) if x[2] else int(x[1], 0) for x in NUMBER.finditer(body) if x[2] or not re.fullmatch(r'-?0\d+', x[1])]
        yield text.count('\n', 0, m.start()) + 1, m[1], v


class Columns:
    """The byte and word columns of a corpus, to look one table up in."""
    def __init__(self, blob):
        a = np.frombuffer(blob, np.uint8)
        w = a[:-1].astype('<u2') | (a[1:].astype('<u2') << 8)
        self.byte = [(o, s, blob[o::s]) for s in STEPS for o in range(s)]
        self.word = [(o, s, w[o::s].tobytes()) for s in range(2, 17) for o in range(s)]

    def find(self, v):
        """(place, step) of the numbers, or None."""
        if all(-128 <= x <= 255 for x in v):
            want = bytes(x & 255 for x in v)
            for o, s, col in self.byte:
                at = col.find(want)
                if at >= 0:
                    return o + s * at, s
        elif all(-32768 <= x <= 65535 for x in v):
            want = b''.join((x & 0xFFFF).to_bytes(2, 'little') for x in v)
            for o, s, col in self.word:
                at = col.find(want)
                while at & 1 and at >= 0:
                    at = col.find(want, at + 1)
                if at >= 0:
                    return o + s * (at // 2), s
        return None


def table_match(v, columns):
    """The longest column of a table (every f-th number, f 1..12) the corpus has: (numbers, f, first, place, step)."""
    best = None
    for f in range(1, 13):
        if len(v) % f:
            continue
        for first in range(f):
            w = v[first::f]
            if len(w) < TABLE or best and len(w) <= len(best[0]) or structure([x & 0xFFFF for x in w]):
                continue
            at = columns.find(w)
            if at:
                best = (w, f, first) + at
    return best


# -- the list of what was read ------------------------------------------------------------------------------------------------

def name_of(kind, content):
    return kind + ':' + hashlib.sha256(content).hexdigest()[:16]


def report(kind, found, known, show):
    """found: [(name, where, content)]. Prints what nobody read yet; returns how many."""
    new = [f for f in found if f[0] not in known]
    for name, where, content in new:
        print('TO READ  %s  %s%s' % (name, where, '  ' + content.hex(' ') if show else ''))
    print('fine: %s: %d finding(s), %d read before, %d to read' % (kind, len(found), len(found) - len(new), len(new)))
    return len(new)


def programs(paths, corpora, jobs):
    found = {}
    for p in paths:
        b = open(p, 'rb').read()
        if not b:
            sys.exit('fine_search: %s is empty: nothing was read' % p)
        for r, (at, name, q) in shared_runs(b, corpora).items():
            found.setdefault(name_of('run', r), ('%d bytes, %s +%X = %s %06X' % (len(r), os.path.basename(p), at, name, q), r))
        for v, (at, s, name, q, r) in shared_columns(b, corpora, jobs).items():
            found.setdefault(name_of('column', v), ('%d numbers, %s +%X every %d = %s %06X every %d'
                                                    % (len(v), os.path.basename(p), at, s, name, q, r), v))
    return [(n, w, c) for n, (w, c) in sorted(found.items(), key=lambda f: (-len(f[1][1]), f[0]))]


def source(root, rom):
    columns, found, tables = Columns(rom), [], 0
    for p in sorted(glob.glob(os.path.join(root, '**', '*.[ch]*'), recursive=True)):
        rel = os.path.relpath(p, root).replace('\\', '/')
        if rel.startswith(('data/', 'xlat/')):    # the developer's own tables, made from the ROM and never in Git
            continue
        for line, name, v in source_tables(open(p, encoding='utf-8', errors='replace').read()):
            if not TABLE <= len(v) <= 4096:
                continue
            tables += 1
            m = table_match(v, columns)
            if m:
                w, f, first, at, step = m
                content = b''.join((x & 0xFFFF).to_bytes(2, 'little') for x in w)
                found.append((name_of('source', content), '%d of %d numbers, %s:%d %s, column %d of %d = ROM %06X every %d'
                              % (len(w), len(v), rel, line, name, first + 1, f, at, step), content))
    print('fine: source: %d table(s) read' % tables)
    if not tables:
        sys.exit('fine_search: no table under %s: nothing was read' % root)
    return found


# -- the planted cases ----------------------------------------------------------------------------------------------------------

def selftest():
    """Every kind of finding planted in made-up data, and what must not be one."""
    rng = np.random.default_rng(39)
    corpus = rng.integers(0, 256, 60000, np.uint8).tobytes()
    few = bytes([3, 9, 3, 27, 9, 40, 3, 27, 40, 77, 9, 3, 77, 27, 9, 40, 3, 9, 77, 40])     # 5 values: the scanner's blind spot
    corpora = [('made-up', corpus[:30000] + few + corpus[30000:])]
    pad = rng.integers(0, 256, 9000, np.uint8).tobytes()
    word = lambda v, n: b''.join(x.to_bytes(n, 'little') for x in v)
    fails = 0

    def say(ok, what):
        nonlocal fails
        fails += not ok
        print(('PASS ' if ok else 'FAIL ') + what)

    def runs(piece):
        return [len(r) for r in shared_runs(pad + piece + pad[::-1], corpora)]

    def columns(piece):
        return [len(v) for v in shared_columns(pad + piece + pad[::-1], corpora, 1)]
    a = corpus[1000:1036]
    say(runs(a[:16]) == [16], 'a run of 16 bytes is found, whole')
    say(runs(a[:15]) == [], 'a run of 15 is not')
    say(runs(few) == [20], 'a run of 5 different values is found')
    say(runs(b'') == [], 'a program that shares nothing has no finding')
    say(columns(word(a[:12], 2)) == [12], 'bytes written as 16-bit numbers are found')
    say(columns(word(a[:12], 4)) == [12], 'bytes written as 32-bit numbers are found')
    field = b''.join(bytes([7 * k & 255, x]) + pad[k * 10:k * 10 + 10] for k, x in enumerate(corpus[2000:2039:3]))
    say(columns(field) == [13], "a struct's field that is every third byte of the data is found")
    say(columns(word(a[:11], 2)) == [], 'eleven numbers are not')
    plain = [bytes(range(40, 80)), b'\x01\x02\x04\x08\x10\x20\x40\x80' * 4, bytes(40), word(range(9, 30), 2)]
    say(not any(shared_runs(pad + x + pad[::-1], [('made-up', corpus[:500] + x + corpus[500:])]) for x in plain),
        'ramps, bit masks and zeros are no finding')
    curve = [3, 4, 6, 7, 9, 11, 14, 16, 17, 20, 21, 24, 26, 29]
    between = [('made-up', b''.join(bytes([x, 0, y, 0]) for x, y in zip(curve, corpus[4000:4014])))]
    say(not shared_columns(pad + word(curve, 4) + pad[::-1], between, 1), 'numbers that climb slowly are no finding')
    table = 'static const uint8_t kA[] = { %s };  // 1, 2, 3\n' % ', '.join('0x%02X' % x for x in a[:8])
    pairs = 'static const int kB[][2] = { %s };\n' % ', '.join("{ %d, '%s' }" % (x, chr(65 + k)) for k, x in enumerate(a[:9]))
    wide = 'const unsigned short kC[8] = { %s };\n' % ', '.join('%du' % (corpus[k] | corpus[k + 1] << 8) for k in range(3000, 3032, 4))
    free = 'static const int kD[] = { 11, 250, 31, 7, 99, 180, 64, 5, 77 };\n'
    col = Columns(corpora[0][1])
    got = [(n, m and (len(m[0]), m[1], m[4])) for _, n, v in source_tables(table + pairs + wide + free) for m in [table_match(v, col)]]
    say(got[0] == ('kA', (8, 1, 1)), 'a table of 8 bytes in the source is found')
    say(got[1] == ('kB', (9, 2, 1)), "one column of a table's rows is found")
    say(got[2] == ('kC', (8, 1, 4)), 'a table of 16-bit numbers is found, one every 4 bytes')
    say(got[3] == ('kD', None), 'a table of its own is no finding')
    pe = bytearray(0x400)
    pe[:2], pe[0x3C:0x40], pe[0x80:0x84] = b'MZ', (0x80).to_bytes(4, 'little'), b'PE\0\0'
    struct.pack_into('<H', pe, 0x86, 2)
    struct.pack_into('<8sIIII', pe, 0x98, b'.text', 0, 0, 0x100, 0x200)
    struct.pack_into('<8sIIII', pe, 0x98 + 40, b'.rdata', 0, 0, 0x100, 0x300)
    say(data_sections(bytes(pe)) == [(0x300, bytes(0x100))], "a Windows program's data is its data sections")
    known = {name_of('run', a[:16]): 'read'}
    say(report('selftest', [(name_of('run', a[:16]), 'here', a[:16])], known, False) == 0
        and report('selftest', [(name_of('run', a[:17]), 'here', a[:17])], known, False) == 1, 'one byte more is another finding')
    name, body = b'ctSomeTableOfOurOwn', bytes((7 * k * k + 3) & 255 for k in range(40))
    head = bytes([len(name)]) + name + struct.pack('<IQI', len(body), 0x0123456789ABCDEF, 0)
    pack = b'CTAS' + struct.pack('<II', 3, 1) + struct.pack('<IIII', 65, 0, 28, len(head) + len(body)) + head + body
    clean = table_data(pack)
    say(len(clean) == len(pack) and name not in clean and clean.endswith(body), "a table's name is ours, its data is searched")
    say(table_data(body) == body, 'a corpus that is no container is searched whole')
    print('fine_search selftest: ' + ('FAIL' if fails else 'OK'))
    return 1 if fails else 0


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('what', choices=('programs', 'source', 'selftest'))
    ap.add_argument('path', nargs='*')
    ap.add_argument('--rom')
    ap.add_argument('--corpus', action='append', default=[])
    ap.add_argument('--jobs', type=int, default=4)
    ap.add_argument('--show', action='store_true', help="print the findings' bytes: the game's, never for a log that leaves this PC")
    a = ap.parse_args()
    if a.what == 'selftest':
        return selftest()
    from ctlib import rom as romlib
    rom = romlib.load(a.rom)
    known = json.load(open(KNOWN, encoding='utf-8'))
    if a.what == 'source':
        return 1 if report('source', source(a.path[0] if a.path else os.path.join(HERE, '..', '..', 'src'), rom), known, a.show) else 0
    if not a.path or not a.corpus:
        ap.error('programs needs the programs and --corpus ct_assets.dat (the scripts are compressed in the ROM)')
    corpora = [('ROM', rom)] + [(os.path.basename(c), table_data(open(c, 'rb').read())) for c in a.corpus]
    return 1 if report('programs', programs(a.path, corpora, a.jobs), known, a.show) else 0


if __name__ == '__main__':
    sys.exit(main())
