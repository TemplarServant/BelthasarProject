#!/usr/bin/env python3
r"""The fight's OAM as the ROM builds it from the port's state, against the OAM the rule's cartridge ships, every frame.

    python tools/battle_oam_cmp.py [case ...] [-v] [-lag N]     # cases: gato-idle gato-attack crono-tech-0 marle-heal
                                                                #        tonic attack-with-marle (default: all)

Step 0 of disasm/notes/battle_oam_build.md sec. 4 (a check, no pixel): the port's side is Belthasar's
CT_BATTLE_OAMBUILD -- at each NMI head the mirror $0700-$091F built by src/render/battle_oam.c (the park CE/F066 and the
compose CF/E83A, ported) from the state the port kept at its compose -- and the cartridge's is the PPU's OAM after each
frame (ct.exe --monitor O0:544: what CF/E300's DMA put there). The fights are tools/battle_ab.py's (GATO's arena from
saves/battle_re/gato_wait.state, a party and a drive poked/pressed on both sides alike).

Graded: entries 4-127 (0-3 are the main loop's: the bracket and the hand) -- an entry whose Y is F0 on both sides is
parked (off the picture) and equal whatever its other bytes hold; otherwise X (9 bits), Y, name, attribute and size
must be equal. The port's battle frame b is laid against cartridge frame start + b + lag, the lag the one (-4..8) with
the fewest differing entries over the fight (printed; -lag N fixes it). Prints per case

    battle-oam: <case>: lag <L>, <n> frames, <k> identical, <d> differ (<e> entries); first f<c> (battle f<b>) entry <i> <field> cartridge=<..> port=<..>

and with -v one line per differing frame: its entry count and the first entries' bytes on both sides.
"""
import os
import re
import struct
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import battle_ab as ab  # noqa: E402

ROOT = ab.ROOT
OUT = os.path.join(ROOT, 'build', '_battle_oam')
REC = 4 + 0x220
ATTACK = [(ab.MENU_AT, 'a', 2), (ab.MENU_AT + 12, 'a', 2)]
CASES = {
    'gato-idle': (lambda: ab.pokes_for([0]), [], 1100),
    'gato-attack': (lambda: ab.pokes_for([0]), ATTACK, 1300),
    'crono-tech-0': (lambda: ab.pokes_for([0]), ab.drive_tech(0), 1500),
    'marle-heal': (lambda: ab.pokes_for([1]), ab.drive_tech(0), 1500),
    'tonic': (lambda: ab.item_pokes(0xBD), ab.drive_item(0), 1400),
    'attack-with-marle': (lambda: ab.pokes_for([0, 1]), ATTACK, 1700),
}


def cart(pokes, drive, total, tag):
    """{frame: 544 bytes}: the PPU's OAM after every frame of the rule's cartridge."""
    pk = ','.join('%X=%02X' % (a, v) for a, v in sorted(pokes.items()))
    env = dict(os.environ, **ab.RULE, PEEK_POKE=pk)
    o = subprocess.run([os.path.join(ROOT, ab.BUILD, 'ct.exe'), '--monitor', 'O0:544', '--from', ab.STATE, '--input',
                        ab.oracle_input(drive, total), '--diff'], env=env, capture_output=True, text=True,
                       errors='replace', cwd=ROOT).stdout
    rows, last = {}, None
    for l in o.splitlines():
        m = re.match(r'\s*f(\d+)\s+F10000=([0-9A-F]+)', l)
        if m: rows[int(m.group(1))] = bytes.fromhex(m.group(2))
    out = {}
    for f in range(total):
        if f in rows: last = rows[f]
        if last is not None: out[f] = last
    return out


def port(pokes, drive, total, tag):
    """(start, {battle frame: 544 bytes}): the port's built mirror at each NMI head, and the field frame the fight began."""
    os.makedirs(OUT, exist_ok=True)
    w = bytearray(open(os.path.join(ROOT, ab.STATE), 'rb').read()[0x45:0x45 + 0x20000])
    for a, v in pokes.items(): w[a] = v
    lw = os.path.join(OUT, tag + '.lakewram')
    open(lw, 'wb').write(b'#lakewram\nRAM:131072:' + bytes(w))
    rec = os.path.join(OUT, tag + '.oambuild')
    start = 220
    for _ in range(2):
        if os.path.exists(rec): os.remove(rec)
        env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', CT_AUDIO_LOCKSTEP='1',
                   CT_AUDIO_SEEDSTATE=ab.STATE, CT_BATTLE_SCRIPT_ABS='1', CT_BATTLE_SCRIPT=ab.port_script(drive, start, total),
                   CT_BATTLE_TRACE='1', CT_BATTLE_OAMBUILD=rec, CT_SHOTS=os.path.join(OUT, tag + '_p'),
                   CT_SHOTS_AT=str(total), CT_SHOTS_EXIT='1')
        r = subprocess.run([os.path.join(ROOT, ab.BUILD, 'Belthasar.exe'), '--assets', 'ct_assets.dat', '--scene', '6',
                            '--loadwram', lw, '--walkscript', 'a:8'], env=env, capture_output=True, text=True,
                           errors='replace', cwd=ROOT)
        m = re.search(r'battlephase: begins at field f(\d+)', r.stderr)
        if not m or int(m.group(1)) == start: break
        start = int(m.group(1))
    d = open(rec, 'rb').read() if os.path.exists(rec) else b''
    out = {}
    for i in range(len(d) // REC):
        f, = struct.unpack('<i', d[i * REC:i * REC + 4])
        if f & 0x40000000: continue                     # (this NMI ships no OAM: CF/E300's gates)
        out[f] = d[i * REC + 4:(i + 1) * REC]
    for p in (lw, rec):
        if not os.environ.get('BATTLE_OAM_KEEP'):
            try: os.remove(p)
            except OSError: pass
    return start, out


def entry(img, e):
    hb = (img[0x200 + (e >> 2)] >> (2 * (e & 3))) & 3
    x, y, n, a = img[4 * e], img[4 * e + 1], img[4 * e + 2], img[4 * e + 3]
    return {'X': x | ((hb & 1) << 8), 'Y': y, 'name': n, 'attr': a, 'size': hb >> 1}


def diff(c, p):
    """[(entry, field, cartridge value, port value)] over entries 4-127."""
    out = []
    for e in range(4, 128):
        ce, pe = entry(c, e), entry(p, e)
        if ce['Y'] == 0xF0 and pe['Y'] == 0xF0: continue
        for k in ('Y', 'X', 'name', 'attr', 'size'):
            if ce[k] != pe[k]:
                out.append((e, k, ce[k], pe[k]))
    return out


def grade(cf, pf, start, lag):
    rows = []
    for b in sorted(pf):
        c = cf.get(start + b + lag)
        if c is None: continue
        rows.append((b, start + b + lag, diff(c, pf[b])))
    return rows


def one(name, verbose=False, lag=None):
    pokes, drive, total = CASES[name]
    pk = pokes()
    cf = cart(pk, drive, total, name)
    start, pf = port(pk, drive, total, name)
    if not cf or not pf:
        return 'battle-oam: %s: a side printed nothing (cartridge %d frames, port %d)' % (name, len(cf), len(pf)), []
    lags = [lag] if lag is not None else range(-4, 9)
    best = min(lags, key=lambda L: sum(len({e for e, *_ in d}) for b, f, d in grade(cf, pf, start, L)))
    rows = grade(cf, pf, start, best)
    return summary(name, best, rows), (detail(rows, cf, pf) if verbose else [])


def summary(name, best, rows):
    bad = [r for r in rows if r[2]]
    nent = sum(len({e for e, *_ in d}) for b, f, d in bad)
    tally = {}
    for b, f, d in bad:
        for e, k, cv, pv in d: tally[k] = tally.get(k, 0) + 1
    line = 'battle-oam: %s: lag %d, %d frames, %d identical, %d differ (%d entries; %s)' % (
        name, best, len(rows), len(rows) - len(bad), len(bad), nent,
        ' '.join('%s %d' % (k, tally[k]) for k in ('Y', 'X', 'name', 'attr', 'size') if k in tally) or 'none')
    if bad:
        b, f, d = bad[0]
        e, k, cv, pv = d[0]
        line += '; first f%d (battle f%d) entry %d %s cartridge=%X port=%X' % (f, b, e, k, cv, pv)
    return line


def detail(rows, cf, pf):
    det = []
    if True:
        for b, f, d in [r for r in rows if r[2]]:
            ents = sorted({e for e, *_ in d})
            c, p = cf[f], pf[b]
            det.append('  f%d b%d: %d entries: %s' % (f, b, len(ents), ' '.join(
                '%d[c %02X%02X%02X%02X/%d p %02X%02X%02X%02X/%d]' % (
                    e, c[4 * e], c[4 * e + 1], c[4 * e + 2], c[4 * e + 3], (c[0x200 + (e >> 2)] >> (2 * (e & 3))) & 3,
                    p[4 * e], p[4 * e + 1], p[4 * e + 2], p[4 * e + 3], (p[0x200 + (e >> 2)] >> (2 * (e & 3))) & 3)
                for e in ents[:6])))
    return det


ATTRACT_STATE, ATTRACT_CART, ATTRACT_PORT = 'saves/attract_cena_inicial_rule.state', 9110, 11400


def sig(img):
    return tuple((e['X'], e['Y'], e['name'], e['attr'], e['size']) if e['Y'] != 0xF0 else None
                 for e in (entry(img, k) for k in range(4, 128)))


def attract(verbose=False):
    """The attract demo's fights (0AD, 07D, 087): the cartridge from tools/attract_divergence.py's state under the rule,
    the port from --scene 433 (its numbering); each fight of the port laid at the cartridge frames its built mirror
    matches exactly most often (a vote over the fight's frames), the frames outside the cartridge's run left out."""
    os.makedirs(OUT, exist_ok=True)
    o = subprocess.run([os.path.join(ROOT, ab.BUILD, 'ct.exe'), '--monitor', 'O0:544', '--from', ATTRACT_STATE,
                        '--frames', str(ATTRACT_CART), '--diff'], env=dict(os.environ, CT_ORACLE_LOGICAL='1'),
                       capture_output=True, text=True, errors='replace', cwd=ROOT).stdout
    rows, cf, last = {}, {}, None
    for l in o.splitlines():
        m = re.match(r'\s*f(\d+)\s+F10000=([0-9A-F]+)', l)
        if m: rows[int(m.group(1))] = bytes.fromhex(m.group(2))
    for f in range(ATTRACT_CART):
        if f in rows: last = rows[f]
        if last is not None: cf[f] = last
    rec = os.path.join(OUT, 'attract.oambuild')
    if os.path.exists(rec): os.remove(rec)
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', CT_AUDIO_LOCKSTEP='1',
               CT_SHOTS=os.path.join(OUT, 'attract_p'), CT_SHOTS_AT=str(ATTRACT_PORT), CT_SHOTS_EXIT='1',
               CT_BATTLE_OAMBUILD=rec)
    subprocess.run([os.path.join(ROOT, ab.BUILD, 'Belthasar.exe'), '--assets', 'ct_assets.dat', '--scene', '433'],
                   env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, cwd=ROOT)
    d = open(rec, 'rb').read() if os.path.exists(rec) else b''
    fights, prev = [], None
    for i in range(len(d) // REC):
        f, = struct.unpack('<i', d[i * REC:i * REC + 4])
        b = f & 0x3FFFFFFF
        if prev is None or b <= prev: fights.append({})
        prev = b
        if not f & 0x40000000: fights[-1][b] = d[i * REC + 4:(i + 1) * REC]
    byc = {}
    for f, img in cf.items(): byc.setdefault(sig(img), []).append(f)
    out = []
    for n, pf in enumerate(fights):
        votes = {}
        for b, img in pf.items():
            for f in byc.get(sig(img), [])[:50]: votes[f - b] = votes.get(f - b, 0) + 1
        how = 'exact-match vote'
        if not votes:
            # No built frame equals a shipped one: lay each 16th port frame at the cartridge frame it differs least
            # from (entries compared whole) and take the most common offset.
            how = 'nearest-frame vote'
            sigs = list(byc.items())
            for b in sorted(pf)[::16]:
                s = sig(pf[b])
                best = min(sigs, key=lambda kv: sum(x != y for x, y in zip(s, kv[0])))
                for f in best[1][:50]: votes[f - b] = votes.get(f - b, 0) + 1
        if not votes:
            out.append(('attract-fight-%d' % n, 'battle-oam: attract-fight-%d: no port frame recorded' % n, []))
            continue
        lag = max(votes, key=votes.get)
        print('battle-oam: attract-fight-%d: port b%d-b%d laid at cartridge f%d- (%s)' % (n, min(pf), max(pf), min(pf) + lag, how), flush=True)
        rows = [(b, b + lag, diff(cf[b + lag], pf[b])) for b in sorted(pf) if b + lag in cf]
        out.append(('attract-fight-%d' % n, summary('attract-fight-%d' % n, lag, rows), detail(rows, cf, pf) if verbose else []))
    return out


def main():
    args = sys.argv[1:]
    verbose = '-v' in args
    lag = None
    if '-lag' in args:
        lag = int(args[args.index('-lag') + 1])
    names = [a for a in args if a in CASES or a == 'attract'] or list(CASES) + ['attract']
    for n in names:
        if n == 'attract':
            for _, line, det in attract(verbose):
                print(line, flush=True)
                for d in det: print(d)
            continue
        line, det = one(n, verbose, lag)
        print(line, flush=True)
        for d in det: print(d)
    return 0


if __name__ == '__main__':
    sys.exit(main())
