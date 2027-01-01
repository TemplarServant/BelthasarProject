#!/usr/bin/env python3
"""name_offsets.py -- give raw WRAM offsets their names (docs/DECOUPLING_PLAN.md, phase P1).

    python tools/name_offsets.py <table.json> [<table.json> ...] --header src/core/battle/battle_ram.h --files 'src/battle*.c'
                                 [--arrays s,m,mem,w,h->mem,c->s] [--image 'h->mem,c->s'] [--also <header,...>]
                                 [--dry]

A table is a JSON list of {"addr": "0xA6DE", "name": "BR_X" | null, "expr": null | "BR_Y + 1", "index": "[seat]",
"comment": "...", "confidence": "high"} (entries with "skip", or a confidence other than "high", are left alone).
Each named entry becomes an enumerator in the header, kept in address order, and every index `ARR[0xA6DE ...]` of the
files becomes `ARR[BR_X ...]` (or `ARR[BR_Y + 1 ...]` for an "expr" entry) -- the same number, so the compiled
objects do not change (prove it: tools/obj_identity.py).

Only the $7E image is renamed. ARR must be one of --arrays, and when ARR is a local pointer its nearest definition
above the use (`uint8_t* s = <init>`) must take one of --image's expressions; a pointer defined from anything else
(a sheet, the $7F plane) keeps its numbers, and so does a function parameter of an unlisted name. Prints how many
indexes were renamed, per file, and what it left: `name-offsets: <n> index(es) renamed in <f> file(s), <k> name(s)
added, <u> use(s) left (another array)`.

The mutations of tools/regress_checks.json whose find / replace text quoted a renamed index take the names too.
"""
import glob, json, re, sys

RAW = re.compile(r'((?:[A-Za-z_]\w*(?:->|\.))*[A-Za-z_]\w*)\s*\[(0x[0-9A-Fa-f]{3,5})(?=\s*[-+\]])')
ENUM = re.compile(r'^\s*([A-Z][A-Z0-9]*_\w+)\s*=\s*(0x[0-9A-Fa-f]+)\s*,')


def opt(args, k, d=None):
    if k in args:
        i = args.index(k); v = args[i + 1]; del args[i:i + 2]; return v
    return d


def mutations(olds, sub, arrays):
    """A mutation's find / replace quotes the source: the ones a rename made stale take the names (the same numbers,
    so the same mutant). The file is edited as text, so nothing else in it moves."""
    import os
    p = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'regress_checks.json')
    raw = open(p, encoding='utf-8', newline='').read()
    d = json.loads(raw)

    def tr(t):
        return RAW.sub(lambda m: '%s[%s' % (m.group(1), sub[int(m.group(2), 16)])
                       if int(m.group(2), 16) in sub and m.group(1) in arrays else m.group(0), t)
    n = 0
    for c in (d['checks'] if isinstance(d, dict) else d):
        for x in c.get('mutations', []):
            for e in (x.get('edits') or [x]):
                f, k = e.get('file') or x.get('file'), e.get('find')
                if f not in olds or not k or k not in olds[f][0] or k in olds[f][1]:
                    continue
                if olds[f][1].count(tr(k)) != olds[f][0].count(k):
                    print('name-offsets: STALE mutation of %s (%s): fix its text by hand' % (c['name'], f))
                    continue
                for key in ('find', 'replace'):
                    v = e[key]; nv = tr(v)
                    for ea in (True, False):
                        a = json.dumps(v, ensure_ascii=ea)
                        if nv != v and a in raw:
                            raw = raw.replace(a, json.dumps(nv, ensure_ascii=ea)); n += 1
                            break
    open(p, 'w', encoding='utf-8', newline='').write(raw)
    return n


def main():
    args = sys.argv[1:]
    header = opt(args, '--header'); pat = opt(args, '--files')
    arrays = set(opt(args, '--arrays', 's,m,mem,w,h->mem,c->s').split(','))
    image = set(opt(args, '--image', 'h->mem,c->s').split(','))
    also = [x for x in (opt(args, '--also') or '').split(',') if x]
    dry = '--dry' in args
    tables = [a for a in args if a != '--dry']
    if not header or not pat or not tables:
        sys.exit(__doc__)
    hl = open(header, encoding='utf-8').read().split('\n')
    have, own = {}, set()
    for hp in [header] + also:   # --also: headers whose names an
        for l in open(hp, encoding='utf-8').read().split('\n'):                      # "expr" may use (not edited)
            m = ENUM.match(l)
            if m:
                have[m.group(1)] = int(m.group(2), 16)
                if hp == header:
                    own.add(m.group(1))
    sub, new = {}, {}
    for t in tables:
        for e in json.load(open(t, encoding='utf-8')):
            if e.get('skip') or e.get('confidence') != 'high':
                continue
            a = int(e['addr'], 16)
            if a in sub:
                sys.exit('name-offsets: %04X named twice' % a)
            if e.get('name'):
                n = e['name']
                if n in have or n in new:
                    sys.exit('name-offsets: %s is already a name' % n)
                if a in [have[x] for x in own]:      # (another header may name the address for its own subsystem)
                    sys.exit('name-offsets: %04X already has a name (%s wanted)' % (a, n))
                new[n] = (a, (e.get('index') or '').strip(), e['comment'].strip())
                sub[a] = n
            else:
                sub[a] = e['expr'].strip()
    known = dict(have); known.update({n: v[0] for n, v in new.items()})
    for a, x in sub.items():                             # an "expr" must evaluate to its address
        m = re.fullmatch(r'([A-Z][A-Z0-9]*_\w+)(?:\s*\+\s*(0[xX][0-9A-Fa-f]+|\d+))?', x)   # the offset in hex or decimal
        if not m or m.group(1) not in known or known[m.group(1)] + int(m.group(2) or '0', 0) != a:
            sys.exit('name-offsets: %04X = "%s" does not evaluate to the address' % (a, x))
    total = left = nfiles = 0
    olds = {}
    for f in sorted(x for g in pat.split(',') for x in glob.glob(g)):
        src = open(f, encoding='utf-8', errors='surrogateescape').read()
        lines = src.split('\n'); n = 0
        for i, l in enumerate(lines):
            def rep(m, i=i):
                nonlocal n, left
                arr, a = m.group(1), int(m.group(2), 16)
                if a not in sub:
                    return m.group(0)
                ok = arr in arrays
                if ok and arr not in image:              # a local pointer: what was it defined from?
                    d = re.compile(r'uint8_t\s*\*\s*(?:const\s+)?%s\s*=\s*([^;,]+)[;,]' % re.escape(arr))
                    for j in range(i, max(-1, i - 4000), -1):
                        dm = d.search(lines[j])
                        if dm:
                            init = dm.group(1).strip()
                            ok = init in image or bool(re.fullmatch(r'k \? gBattleLineCutRam\[k - 1\] : h->mem', init))
                            break
                        if re.match(r'^\S.*\buint8_t\s*\*\s*%s\s*[,)]' % re.escape(arr), lines[j]):
                            break                        # a parameter of that name: the caller's image
                        if lines[j].startswith('}'):
                            pass
                if not ok:
                    left += 1
                    return m.group(0)
                n += 1
                return '%s[%s' % (arr, sub[a])
            lines[i] = RAW.sub(rep, l)
        if n:
            nfiles += 1; total += n
            print('  %-28s %d' % (f, n))
            olds[f.replace('\\', '/')] = (src, '\n'.join(lines))
            if not dry:
                open(f, 'w', encoding='utf-8', errors='surrogateescape', newline='').write('\n'.join(lines))
    if new and not dry:
        ents = []
        body = [k for k, l in enumerate(hl) if ENUM.match(l)]
        if not body:                                     # a new header: `enum {` / `};` with nothing between
            k = next(k for k, l in enumerate(hl) if l.strip() == '};')
            hl.insert(k, ''); body = [k]
        first, last = body[0], body[-1]
        for l in hl[first:last + 1]:
            m = ENUM.match(l)
            if m or l.strip():
                ents.append((int(m.group(2), 16) if m else -1, l))
        for nme, (a, idx, c) in new.items():
            ents.append((a, '  %-27s = 0x%04X,   // %s%s' % (nme, a, (idx + ' ') if idx else '', c)))
        ents.sort(key=lambda t: t[0])
        hl[first:last + 1] = [l for _, l in ents]
        open(header, 'w', encoding='utf-8', newline='').write('\n'.join(hl))
    nm = 0 if dry else mutations(olds, sub, arrays)
    print('name-offsets: %d mutation text(s) in tools/regress_checks.json carry the names' % nm)
    print('name-offsets: %d index(es) renamed in %d file(s), %d name(s) added, %d use(s) left (another array)'
          % (total, nfiles, len(new), left))


if __name__ == '__main__':
    main()
