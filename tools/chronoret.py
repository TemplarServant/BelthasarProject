#!/usr/bin/env python3
r"""ChronoRET's routine names and notes, looked up by ROM address (a reading aid for RE, never a source of truth).

    python tools/chronoret.py fetch              # download the pinned commit into build/_chronoret, build the index
    python tools/chronoret.py lookup C0/2C41     # the routine holding that address: name, range, ChronoRET's note
    python tools/chronoret.py find LayerDrift    # routines whose name or note contains the text

ChronoRET (https://github.com/ThisIsAkill/ChronoRET, MIT) is a byte-exact matching disassembly of the US ROM with
labelled, commented 65816 source for banks $00, $C0-$C3, $C6, $C7, $CC-$CF, $D1, $FD, $FF. Its INSTRUCTIONS are the
ROM; its NAMES and NOTES are one person's reading of it, some marked as guesses, under independent review. Use them to
find a mechanism faster, then confirm it the project's way (tools/romdis.py on the ROM, the oracle's RAM): the mandate
in CLAUDE.md is unchanged. Nothing of it is tracked here (its data banks hold the game's bytes): `fetch` keeps it under
build/, pinned to COMMIT. tools/romdis.py prints a routine's name at its first byte when the index exists.
"""
import io
import json
import os
import re
import sys
import tarfile
import urllib.request

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEST = os.path.join(ROOT, 'build', '_chronoret')
INDEX = os.path.join(DEST, 'index.json')
REPO = 'ThisIsAkill/ChronoRET'
COMMIT = '89f1bf0248d31104f85e1f286e7fee7acf69605a'   # 2026-11-27; move it on purpose, not on every fetch

# `; $C0:2C41 — ScrollStepAccum (391 bytes, $2C41–$2DC7)` (the range is optional)
HEAD = re.compile(r'^; \$([0-9A-F]{2}):([0-9A-F]{4}) [—-]+ (\S+)(?: \((\d+) bytes?[^)]*\))?')


def parse(text):
    """Every routine header of one source file: (24-bit address, name, size or 0, the note's lines)."""
    out, lines = [], text.splitlines()
    for i, ln in enumerate(lines):
        m = HEAD.match(ln)
        if not m:
            continue
        note = []
        for nl in lines[i + 1:i + 60]:
            if not nl.startswith(';') or nl.startswith('; ====') or HEAD.match(nl):
                break
            note.append(nl[1:].strip())
        addr = (int(m.group(1), 16) << 16) | int(m.group(2), 16)
        out.append((addr, m.group(3), int(m.group(4) or 0), note))
    return out


def fetch():
    url = 'https://codeload.github.com/%s/tar.gz/%s' % (REPO, COMMIT)
    print('chronoret: downloading %s@%s' % (REPO, COMMIT[:10]), flush=True)
    data = urllib.request.urlopen(urllib.request.Request(url, headers={'User-Agent': 'ct-re-tools'}), timeout=120).read()
    routines = {}
    with tarfile.open(fileobj=io.BytesIO(data), mode='r:gz') as tf:
        for mem in tf.getmembers():
            if not (mem.isfile() and mem.name.endswith('.asm') and '/asm/' in mem.name):
                continue
            text = tf.extractfile(mem).read().decode('utf-8', 'replace')
            rel = mem.name.split('/', 1)[1]
            for addr, name, size, note in parse(text):
                routines['%06X' % addr] = dict(name=name, size=size, note=note, file=rel)
    os.makedirs(DEST, exist_ok=True)
    with open(INDEX, 'w', encoding='utf-8') as f:
        json.dump(dict(repo=REPO, commit=COMMIT, routines=routines), f, indent=0, ensure_ascii=False)
    print('chronoret: %d routines indexed -> %s' % (len(routines), os.path.relpath(INDEX, ROOT)))


def load():
    if not os.path.exists(INDEX):
        return None
    with open(INDEX, encoding='utf-8') as f:
        d = json.load(f)
    return d if d.get('commit') == COMMIT else None


def parse_addr(s):
    s = s.replace('$', '').replace(':', '/').upper()
    if '/' in s:
        b, o = s.split('/')
        return (int(b, 16) << 16) | int(o, 16)
    v = int(s, 16)
    return v if v > 0xFFFF else 0xC00000 | v


def containing(idx, addr):
    """The routine whose header address is the last one at or before addr in its bank (and covers it when sized)."""
    best = None
    for k, r in idx['routines'].items():
        a = int(k, 16)
        if a >> 16 == addr >> 16 and a <= addr and (best is None or a > best[0]):
            best = (a, r)
    if best and best[1]['size'] and addr >= best[0] + best[1]['size']:
        return None
    return best


def name_at(addr):
    """For tools/romdis.py: the routine name starting exactly at a 24-bit address, or None."""
    idx = load()
    r = idx and idx['routines'].get('%06X' % addr)
    return r['name'] if r else None


def main():
    if len(sys.argv) < 2 or sys.argv[1] not in ('fetch', 'lookup', 'find'):
        print(__doc__); return 2
    if sys.argv[1] == 'fetch':
        fetch(); return 0
    idx = load()
    if not idx:
        print('chronoret: no index for the pinned commit; run `python tools/chronoret.py fetch`'); return 1
    if sys.argv[1] == 'lookup':
        for s in sys.argv[2:]:
            a = parse_addr(s); hit = containing(idx, a)
            if not hit:
                print('%02X/%04X: no ChronoRET routine' % (a >> 16, a & 0xFFFF)); continue
            start, r = hit
            print('%02X/%04X: %s (+%X) -- %s at %02X/%04X, %d bytes, %s' % (a >> 16, a & 0xFFFF, r['name'], a - start,
                  r['name'], start >> 16, start & 0xFFFF, r['size'], r['file']))
            for ln in r['note']:
                print('    ' + ln)
        return 0
    text = ' '.join(sys.argv[2:]).lower()
    for k, r in sorted(idx['routines'].items()):
        if text in r['name'].lower() or any(text in ln.lower() for ln in r['note']):
            print('%s/%s %s (%d bytes)' % (k[:2], k[2:], r['name'], r['size']))
    return 0


if __name__ == '__main__':
    sys.exit(main())
