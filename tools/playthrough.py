#!/usr/bin/env python3
r"""The playthrough: one route from power-on to "The End", played on the rule's cartridge and on the port, leg by leg.

    python tools/playthrough.py try  <leg> "<pad>"     play <pad> on the cartridge from the leg's start (authoring)
    python tools/playthrough.py play <leg>|all          play the route's legs on the cartridge, writing their end states
    python tools/playthrough.py cmp  <leg>[,<leg>..]|all [-v] [-jN] each leg on both sides from its start state (-jN: N at a time)
    python tools/playthrough.py scene <leg> "<pad>"     authoring: the pad, then a scene played by its boxes (A when one waits)
    python tools/playthrough.py key-selftest            prove the oracle source key's rules on a copy of the closure
    python tools/playthrough.py keys [--migrate]        the cached leg states' keys: fresh, migratable (an earlier key form), stale, missing

The route (tools/playthrough/route.txt) is the cartridge's pad, frame by frame, in the --btnscript grammar (`hexbtn:frames`,
LakeSnes serial order: B=1 Y=2 Sel=4 Start=8 Up=10 Down=20 Left=40 Right=80 A=100 X=200 L=400 R=800), cut into legs:

    ## 01_bedroom -- Crono wakes; Mom; down to the kitchen
    0:120,100:2,0:40
    ...

A leg starts where the one before it ended (the first at power-on, on an erased cartridge) and lasts exactly the frames its
pad holds. `## name -- note [oracle-only]` opens one; `#` lines are comments; a line may repeat a group: `(100:2,0:38)*20`.
A BRANCH leg (`[branch of <leg>]` in its note) is another way through a point of the route: it starts from the named
leg's end state and nothing chains from it (47b_race_win wins Johnny's race where 47_race loses it). The branches come
after the last leg of the chain; every command takes them by name like any leg, and `cmp all` grades them too.
Every leg is written by playing it on the cartridge (`try`): the route is the cartridge's own play, under the rule
(CT_ORACLE_LOGICAL=1). Its states are made from power-on by `play` (saves/playthrough/, local: they are the ROM's output and
`play all` rebuilds them).

The comparison (`cmp`). From the leg's start state, the cartridge plays the pad (`ct.exe --monitor`) and the port plays the
same pad from the same WRAM and sound (`Belthasar --scene <loc> --loadwram`, CT_AUDIO_SEEDSTATE, CT_AUDIO_LOCKSTEP; the pad
as the walkscript's raw `H` tokens, one frame later: the port's keys are the cartridge's + 1).
Graded: the chain of locations ($0100), the storyline's values ($7F:0000) and the party ($2980-$2982) in order, and the
leg's last values -- the things a player sees happen, with no frame tolerance needed. Each change's frame on both sides is
printed (the offset, informational). A leg in which the port reads a ROM byte that ct_assets.dat has no table for is
DIFFERENT too, whatever it shows: a player has no ROM and gets 0 there. One line a leg:

    playthrough: 01_bedroom SAME -- locs 000 001 | story 00 01 | party 00 80 80 | end loc 001 story 01 ...
    playthrough: 3/3 legs SAME

A leg whose port was stopped before its last picture (killed, crashed, out of time) says nothing about the game: it is neither
SAME nor DIFFERENT, `playthrough: <leg> NOT FINISHED -- <why>`, and counts as not SAME. PT_PORT_SECONDS=<n> stops the port
after n seconds of wall clock.

`cmp ... --clock` (or PT_CLOCK=1) grades the port ON THE CARTRIDGE'S CLOCK: the leg's SPC stores are read off the cartridge
(oracle_tape) and the port makes each on the same SPC cycle (CT_APUTAPE, src/verify/apu_tape.c). A song upload's last line and a
fight's exit release follow the SPC driver's tick lattice, which follows C7's pace to a few hundred cycles -- timing the
game does not reproduce (CLAUDE.md, the 2026-11-07 decision); on the tape they are the cartridge's, so what still differs
is behaviour. The plain `cmp` stays the port's own clock.

The cartridge's side of a compare (its tape, its timeline, its last picture: three replays of the leg) is kept in
build/_playthrough_cart/, keyed by the start state's bytes, the pad, the oracle and the CT_ORACLE* / PEEK_* environment:
a second `cmp` of a leg runs the port alone. PT_NOCACHE=1 plays the cartridge again.
"""
import hashlib
import os
import re
import shutil
import struct
import subprocess
import sys
import src_tree

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CT = os.path.join(ROOT, 'build', 'ct.exe')
FIELD = os.environ.get('PT_FIELD') or os.path.join(ROOT, 'build', 'Belthasar.exe')   # PT_FIELD: another build's port
ROM = os.path.join(ROOT, 'Chrono_Trigger_USA_SNES.sfc')
ROUTE = os.environ.get('PT_ROUTE') or os.path.join(ROOT, 'tools', 'playthrough', 'route.txt')   # (PT_ROUTE / PT_STATES:
STATES = os.environ.get('PT_STATES') or os.path.join(ROOT, 'saves', 'playthrough')        #  another route, e.g. a scratch one)
TMP = os.environ.get('PT_TMP') or os.path.join(ROOT, 'build', '_playthrough')   # PT_TMP: a second run's own scratch
RULE = dict(os.environ, CT_ORACLE_LOGICAL='1')
# What is graded: the location, the storyline, the party. (The port's memmon names $7F:xxxx as 1xxxx.)
MON = [('loc', '7E0100', '0100', 2), ('story', '7F0000', '10000', 1), ('party', '7E2980', '2980', 3),
       ('gold', '7E2C53', '2C53', 3), ('hp', '7E2603', '2603', 2),          # gold (C1/D0A2), Crono's current HP ($2600 + 3)
       ('ctrl', '7E011F', '011F', 1),                                        # the player's control (op E3; a fight takes it)
       ('bri', '7E0119', '0119', 1)]                                         # the brightness: not graded, it gates `ctrl`
# A load's inside is not graded. A location load runs with the NMI off: C0/0BC4 sets $011F = 1 at its start and the new
# scene's fn0 may take it back before the fade-in (002: 1 at f511, `E3 00` at f541, the ramp from f551) -- CPU time on a
# black screen with no joypad, which the port does in one go (CLAUDE.md: timing artefacts are not reproduced). So the
# control byte is graded only on frames whose $0119 is not 0: the frames a player can see and act on.
GRADED = [k for k, _, _, _ in MON if k != 'bri']
CLOCK = '--clock' in sys.argv or os.environ.get('PT_CLOCK') == '1'      # cmp on the cartridge's clock (oracle_tape)
PORT_STDERR = ''
PORT_EXIT = 0                                                # its exit code; None: PT_PORT_SECONDS stopped it


# ------------------------------------------------------------------------------------------------------------ the route
def expand(text):
    """A pad's text -> a list of (mask, frames). `(a,b)*N` repeats a group."""
    text = re.sub(r'#.*', '', text)
    text = ','.join(''.join(line.split()) for line in text.splitlines())     # a line ends a token
    text = re.sub(r',+', ',', text).strip(',')
    while True:
        m = re.search(r'\(([^()]*)\)\*(\d+)', text)
        if not m:
            break
        text = text[:m.start()] + ','.join([m.group(1)] * int(m.group(2))) + text[m.end():]
    out = []
    for tok in filter(None, text.split(',')):
        mk, n = tok.split(':')
        out.append((int(mk, 16), int(n)))
    return out


def route():
    legs, cur = [], None
    for line in open(ROUTE, encoding='utf-8'):
        if line.startswith('##'):
            m = re.match(r'##\s*(\S+)\s*(?:--\s*(.*))?$', line.strip())
            cur = {'name': m.group(1), 'note': (m.group(2) or '').strip(), 'text': ''}
            cur['oracle_only'] = 'oracle-only' in cur['note']
            legs.append(cur)
        elif cur is not None:
            cur['text'] += line
    branch = False
    for lg in legs:
        lg['pad'] = expand(lg['text'])
        lg['frames'] = sum(n for _, n in lg['pad'])
        m = re.search(r'\[branch of (\S+)\]', lg['note'])
        lg['branch'] = m.group(1) if m else None
        # `[from <state>]`: a SEGMENT that starts from a cartridge state outside the chain (a path under the repository, as
        # the oracle wrote it) -- a stretch of the game whose way there is not cut into legs yet. The legs after it chain
        # from it; like the branches it goes after the chain's last leg, so the chain's keys and states do not move.
        m = re.search(r'\[from (\S+)\]', lg['note'])
        lg['startfile'] = os.path.join(ROOT, m.group(1)) if m else None
        if lg['branch']:
            branch = True
        elif lg['startfile']:
            branch = False
        elif branch:
            sys.exit('playthrough: %s comes after a branch leg -- the branches go after the last leg of the chain' % lg['name'])
    return legs


def seg_start(legs, i):
    """The `[from]` leg whose segment leg i is in (it or an earlier one, with no branch between), or -1."""
    k = i
    while k >= 0 and not legs[k].get('branch'):
        if legs[k].get('startfile'):
            return k
        k -= 1
    return -1


def prev_of(legs, i):
    """The leg whose end state leg i starts from: the one before it, or the one a branch leg names. -1 = power-on, -2 = a
    `[from]` leg's own state."""
    if legs[i].get('startfile'):
        return -2
    return find(legs, legs[i]['branch']) if legs[i].get('branch') else i - 1


def btnscript(pad):
    return ','.join('%X:%d' % (mk, n) for mk, n in pad)


def argpad(pad):
    """The pad for a command line. Windows takes 32,767 characters for a whole command: a pad whose text is longer
    (a pilot's fight, thousands of `0:4` steps) goes with its equal neighbours joined -- the same keys on the same
    frames. A shorter one goes as it is written, so the cartridge cache's keys (_cart_key: btnscript) do not move."""
    if len(btnscript(pad)) < 24000:
        return pad
    out = []
    for mk, k in pad:
        if out and out[-1][0] == mk:
            out[-1] = (mk, out[-1][1] + k)
        else:
            out.append((mk, k))
    return out


def compact(pad):
    """The pad in the route's grammar with a repeated pair folded: `(100:2,0:18)*12`."""
    toks = ['%X:%d' % (mk, n) for mk, n in pad]
    out, i = [], 0
    while i < len(toks):
        n = 1
        while i + 2 * n + 1 < len(toks) and toks[i + 2 * n] == toks[i] and toks[i + 2 * n + 1] == toks[i + 1]:
            n += 1
        if n >= 3:
            out.append('(%s,%s)*%d' % (toks[i], toks[i + 1], n)); i += 2 * n
        else:
            out.append(toks[i]); i += 1
    return ','.join(out)


def walkscript(pad, first=0):
    # one frame later on the port (its keys are the cartridge's + 1), so the port's frame 0 takes the pad of the frame
    # BEFORE the cut: `first` (last_key: a leg that begins mid-walk goes on walking on the cartridge's frame 0, whose
    # logic reads the pad the last NMI latched). A pad of 0 is an idle token.
    return ','.join(['H%X:1' % first if first else '.:1'] + ['H%X:%d' % (mk, n) if mk else '.:%d' % n for mk, n in pad])


def last_key(legs, i):
    """The pad of the frame before leg i's first: the previous leg's last (0 for the first leg and after an idle end)."""
    j = prev_of(legs, i)
    return legs[j]['pad'][-1][0] if j >= 0 and legs[j]['pad'] else 0


def state_of(name):
    return os.path.join(STATES, name + '.state')


def start_of(legs, i):
    j = prev_of(legs, i)
    if j == -2:
        return legs[i]['startfile']
    return 'boot' if j < 0 else state_of(legs[j]['name'])


def _oracle_closure(root=ROOT):
    """The oracle alone's source files: the ones CMakeLists.txt builds ct_oracle from (its add_executable block,
    ${SNES_SRC} = snes/*.c) and every header they include from the tree, transitively. Returns (block, files, texts),
    the texts with line endings normalised."""
    import re as _re
    with open(os.path.join(root, 'CMakeLists.txt'), encoding='utf-8') as f:
        cm = _re.sub(r'#[^\n]*', '', f.read())
    m = _re.search(r'add_executable\(ct_oracle(.*?)\)', cm, _re.S)
    block = ' '.join((m.group(1) if m else '').split())
    todo = []
    for tok in block.split():
        if tok == '${SNES_SRC}':
            todo += sorted('snes/' + f for f in os.listdir(os.path.join(root, 'snes')) if f.endswith('.c'))
        elif tok.endswith('.c'):
            todo.append(tok)
    seen, files, texts = set(), [], {}
    while todo:
        rel = todo.pop(0)
        if rel in seen:
            continue
        seen.add(rel)
        try:
            with open(os.path.join(root, rel), 'rb') as f:
                data = f.read().replace(b'\r\n', b'\n')
        except OSError:
            continue
        files.append(rel)
        texts[rel] = data
        for inc in _re.findall(rb'^\s*#\s*include\s*"([^"]+)"', data, _re.M):
            inc = inc.decode()
            for base in [os.path.dirname(rel)] + src_tree.include_dirs(root):
                cand = os.path.normpath(os.path.join(base, inc)).replace(os.sep, '/')
                if os.path.isfile(os.path.join(root, cand)):
                    todo.append(cand)
                    break
    return block, files, texts


def oracle_source_sha_v1(root=ROOT):
    """The key before 2026-12-18: the closure's bytes (oracle_source_sha's files) -- a comment or a new name in a header
    staled every state. Kept so a state made under it is accepted once and re-keyed (_legacy_oracle_shas)."""
    block, files, texts = _oracle_closure(root)
    h = hashlib.sha1(('ct_oracle|' + block).encode())
    for rel in files:
        h.update(rel.encode() + b'|' + hashlib.sha1(texts[rel]).digest())
    return 'src:' + h.hexdigest()


def _strip_c(data):
    """C text without its comments (string and character literals kept whole), each line's runs of blanks collapsed and
    blank lines dropped: a comment or an indentation change keys nothing."""
    import re as _re
    out, i, n = [], 0, len(data)
    while i < n:
        c = data[i]
        if c in '"\'':
            j = i + 1
            while j < n and data[j] != c and data[j] != '\n':
                j += 2 if data[j] == '\\' else 1
            out.append(data[i:j + 1])
            i = j + 1
        elif data.startswith('//', i):
            j = data.find('\n', i)
            i = n if j < 0 else j
        elif data.startswith('/*', i):
            j = data.find('*/', i + 2)
            i = n if j < 0 else j + 2
            out.append(' ')
        else:
            out.append(c)
            i += 1
    lines = (_re.sub(r'[ \t]+', ' ', l).strip() for l in ''.join(out).split('\n'))
    return '\n'.join(l for l in lines if l)


def oracle_source_sha(root=ROOT):
    """What the oracle is made of, as SOURCE -- the same on Windows, Linux and macOS and in every clone, where the
    binary's bytes differ by compiler and path: the closure's files (_oracle_closure) without their comments and blank
    runs (_strip_c); of the enumerators the closure defines one per line (`NAME = value,` inside an enum body), only the
    values the code uses; and without the declarations of names nothing else in the closure has (_drop_unused: a header
    the oracle includes declares port functions, variables and types it never uses) -- a name added to a header, or a
    comment, stales no state; a used value, a value a used one is built from, a declaration of a name the closure uses
    or defines, or any code does. An enumerator an implicit one follows (its value + 1) stays in the text."""
    return _oracle_source_key(root, 4)


def oracle_source_sha_v3(root=ROOT):
    """The key of 2026-12-19 to 2026-12-22: oracle_source_sha with only the one-line prototypes dropped -- a prototype on
    two lines, an `extern` variable or a CT_ macro of the port's staled every state. Accepted once and re-keyed
    (_legacy_oracle_shas)."""
    return _oracle_source_key(root, 3)


def oracle_source_sha_v2(root=ROOT):
    """The key of 2026-12-18 to 2026-12-19: oracle_source_sha with every prototype kept -- a port-only declaration in a
    header the oracle includes (scene.h, lz.h ...) staled every state. Accepted once and re-keyed (_legacy_oracle_shas)."""
    return _oracle_source_key(root, 2)


# a one-line prototype once _strip_c ran: a type, then the name, its parameters and `;` (a statement that calls a
# function begins with no type, or with one of these words)
_PROTO = r'^(?!(?:return|else|do|case|goto|typedef|sizeof)\b)(?:[A-Za-z_]\w*[ *]+)+\**([A-Za-z_]\w*) ?\([^;{}=]*\) ?;$'
# In a header, a declaration that makes no code: a prototype on one line or more, `extern` variables, a pointer to
# functions (an extern one, or a type), and an object of the preprocessor whose name is the tree's own (CT_...: any
# other name may be one a system header reads, `#define WIN32_LEAN_AND_MEAN`).
_DECLS = (r'^(?!(?:return|else|do|case|goto|typedef|sizeof|extern)\b)(?:[A-Za-z_]\w*[ *]+)+\**([A-Za-z_]\w*) ?\([^;{}=#]*\) ?;$',
          r'^extern (?!")([^;{}()=#]*) ?;$',
          r'^(?:extern|typedef) (?!")[^;{}()=#]*\( ?\* ?([A-Za-z_]\w*) ?\) ?\([^;{}=#]*\) ?;$',
          r'^#define (CT_[A-Z0-9_]+)(?:\([^)\n]*\))?(?: [^\n]*[^\\\n])?$')


def _drop_unused(texts):
    """The closure's texts ({file: _strip_c text}) without the declarations (_DECLS) in its headers of names that occur
    nowhere else in it, over and over until none is left (a type only a dropped prototype named goes with it). A
    declaration of several variables goes only when none of them is used."""
    import re as _re
    decls = [_re.compile(p, _re.M) for p in _DECLS]
    ident = _re.compile(r'\b[A-Za-z_][A-Za-z0-9_]*\b')
    array = _re.compile(r'(?: ?\[[^\]]*\])+ ?$')

    def names(k, m):
        if k != 1:
            return [m.group(1)]
        return [(ident.findall(array.sub('', d)) or [''])[-1] for d in m.group(1).split(',')]
    while True:
        count = {}
        for t in texts.values():
            for x in ident.findall(t):
                count[x] = count.get(x, 0) + 1
        dropped = 0
        for rel in texts:
            if not rel.endswith('.h'):
                continue
            for k, d in enumerate(decls):
                def one(m, k=k):
                    nonlocal dropped
                    if any(count.get(n) != 1 for n in names(k, m)):
                        return m.group(0)
                    dropped += 1
                    return ''
                texts[rel] = d.sub(one, texts[rel])
            texts[rel] = '\n'.join(l for l in texts[rel].split('\n') if l)
        if not dropped:
            return


def _oracle_source_key(root, form):
    import re as _re
    enum_line = _re.compile(r'^([A-Z][A-Z0-9_]*) ?= ?([^,;{}]+?) ?,?$')
    bare = _re.compile(r'^[A-Za-z_][A-Za-z0-9_]*,?$')
    ident = _re.compile(r'\b[A-Za-z_][A-Za-z0-9_]*\b')
    enum_body = _re.compile(r'(\benum\b[^{;]*\{\n)(.*?)(\n\})', _re.S)
    block, files, raw = _oracle_closure(root)
    texts, pairs = {}, {}

    def body(m):
        keep, ls = [], m.group(2).split('\n')
        for k, l in enumerate(ls):
            e = enum_line.match(l)
            if e and not (k + 1 < len(ls) and bare.match(ls[k + 1])):
                pairs[e.group(1)] = e.group(2)
            else:
                keep.append(l)
        return m.group(1) + '\n'.join(keep) + m.group(3)

    for rel in files:
        texts[rel] = enum_body.sub(body, _strip_c(raw[rel].decode('utf-8', 'replace')))
    if form >= 3:
        proto, count = _re.compile(_PROTO), {}
        for t in texts.values():
            for x in ident.findall(t):
                count[x] = count.get(x, 0) + 1
        for rel in files:
            texts[rel] = '\n'.join(l for l in texts[rel].split('\n')
                                   if not ((lambda m: m and count.get(m.group(1)) == 1)(proto.match(l))))
    if form >= 4:
        _drop_unused(texts)
    todo = [x for t in texts.values() for x in ident.findall(t) if x in pairs]
    need = set()
    while todo:
        x = todo.pop()
        if x not in need:
            need.add(x)
            todo += [y for y in ident.findall(pairs[x]) if y in pairs]
    h = hashlib.sha1(('ct_oracle|v%d|' % form + block).encode())
    for rel in files:
        h.update(rel.encode() + b'|' + hashlib.sha1(texts[rel].encode()).digest())
    for x in sorted(need):
        h.update(('%s=%s|' % (x, pairs[x])).encode())
    return 'src%d:' % form + h.hexdigest()


# The earlier-form keys this clone has seen under each oracle_source_sha: a state keyed under one of them was made from
# a source whose key is the same now, so it is accepted (a branch that adds a port-only declaration to a header keyed
# every state anew under the src2 or src3 form; what it made is good on main, and main's on it, once either side ran here).
ORACLE_KEYS = os.path.join(ROOT, 'build', '_playthrough_oracle_keys.json')


def _seen_keys(sha, also=None):
    import json
    try:
        with open(ORACLE_KEYS) as f:
            seen = json.load(f)
    except (OSError, ValueError):
        seen = {}
    if also and also not in seen.get(sha, []):
        seen.setdefault(sha, []).append(also)
        try:
            os.makedirs(os.path.dirname(ORACLE_KEYS), exist_ok=True)
            tmp = '%s.%d.tmp' % (ORACLE_KEYS, os.getpid())
            with open(tmp, 'w') as f:
                json.dump(seen, f, indent=1, sort_keys=True)
            os.replace(tmp, ORACLE_KEYS)
        except OSError:
            pass
    return seen.get(sha, [])


def _legacy_oracle_shas():
    """The keys the states had before oracle_source_sha: its src3 and src2 forms (oracle_source_sha_v3, _v2) -- this
    source's, and every one this clone saw with the same key now (_seen_keys) -- the closure's bytes (_v1) and, before that,
    build/ct_oracle.exe's bytes. A state or a cartridge run made under one is accepted once and re-keyed (key_fresh,
    _cart_key), so a clone's existing states are not played again."""
    if 'legacy' not in _SHA:
        own = [oracle_source_sha_v3(), oracle_source_sha_v2()]
        for x in own:
            seen = _seen_keys(_oracle_sha(), x)
        shas = own + [x for x in seen if x not in own] + [oracle_source_sha_v1()]
        try:
            import importlib.util
            spec = importlib.util.spec_from_file_location('_pt_oracle_cache',
                                                          os.path.join(ROOT, 'tools', 'ctlib', 'oracle_cache.py'))
            m = importlib.util.module_from_spec(spec)
            spec.loader.exec_module(m)
            oracle = os.path.join(ROOT, 'build', 'ct_oracle.exe')
            shas.append(m._exe_sha(oracle if os.path.exists(oracle) else CT))
        except OSError:
            pass
        _SHA['legacy'] = shas
    return _SHA['legacy']


# {an oracle's key: the key of the oracle before it}, for a change of the oracle that moves its pictures and nothing else.
# What was made under the second is accepted under the first where it holds no picture: the states (key_fresh) and the
# cache's timelines and tapes (_cart_key), never its pictures. Exact keys: any other change of the oracle matches no pair
# and stales everything, as before. A pair needs its proof: the same states from the two oracles.
#   2026-12-25: snes/snes_other.c snes_setPixels photographs the last whole picture where a run stops inside one. It swaps
#   the field, copies the buffer out and swaps back. The key also takes in what came with it, none of it the oracle's: two modes of
#   ct.exe (--keepmusic, --sweepfxtri), and declarations in scene.h, audio.h and battle_ram.h. Proof: 13 legs played again without a
#   cache (field, fights, race, world map, menu, Epoch, Black Omen; 78,433 frames), their 13 end states the same byte for byte.
PICTURE_ONLY = {'src4:d7b3c16a01eda2c3876f1e90af7f0d48201dcc04': 'src4:901be8bed84de4ce5cf74324703293a0baa077d0'}


# {an oracle's key: the key of the same oracle before it}, for a change of the source that compiles to the same program: what
# was made under the second is accepted under the first whole, its pictures too, and what the second accepts (PICTURE_ONLY, a
# pair of its own here) as well. Exact keys, as above. A pair needs its proof: the same ct_oracle.exe from the two sources.
#   2026-12-26: src/core/world/world.h (#589, #590) gives the port's stream another shape and declares the port's own functions; the
#   oracle includes it and uses neither. Proof: built in one folder from 84e09898 and from 3756a86b (tools/build.py
#   ct_oracle), ct_oracle.exe is the same file byte for byte, and so are the sections and relocations of its 21 objects.
#   2026-12-26: src/core/world/world.h (#594, #599, #600, #601) keeps the world map's camera in the WRAM's own words and declares the
#   port's functions so; the oracle uses none of it. Proof, as above: from 36fbfbba and from 686d05f1, the same file.
#   2026-12-26: src/core/world/world.h (#626) drops the port's second copy of the map's cursors; the oracle never used it. Proof, as
#   above: from a2cc867a and from 06c6e510, the same file.
#   2026-12-30 (#643): the world map's drawing; the oracle uses none of it. Proof: 8 states made again, the same bytes.
#   2026-12-30 (#593, #632): snes/ppu.c also keeps each line's scrolls, screens and mosaic row for `ct --peek` PEEK_LINES, and
#   nothing of the emulation reads them. ct_oracle.exe is NOT the same file here, so the proof is by play: 13 legs (field,
#   fights, world map, Magus, the shops, the Epoch, the Black Omen, the end) on both programs from the same states, their end
#   states and last pictures the same bytes.
#   2026-12-30: src/core/frame.h (the title's figures) changes a struct of the port's picture; the oracle uses none of it. Proof:
#   built in one folder before and after, ct_oracle.exe differs in the 69 bytes of its link identity alone (_exe_sha: equal).
#   2026-12-30: scene.h, world.h, battle.h, field_vm.h and frame.h (the widescreen's sides, the frames between) declare the
#   port's own; the oracle uses none of it. Proof: the ct_oracle.exe of the two sources, _exe_sha equal (e072f08c...).
#   2026-12-31: main.c copies the work RAM without boot.c's stub, and includes nothing used are gone; the emulation is the
#   same. Proof: ten legs played again from their own starts (field, fights, world map, race, Black Omen), the same bytes.
SAME_PROGRAM = {'src4:f858d1fe0cb732cbffb71148baa229e34618cc8d': 'src4:63571a3dad5c4e6a169f0463949d5ae8e2a6899f',
                'src4:674cb314e12dc0f85b073de63030816773c1809e': 'src4:63571a3dad5c4e6a169f0463949d5ae8e2a6899f',
                'src4:15a6c8d2f8c417dceb07d274af291958f025638d': 'src4:78265f8f3f9686046cfbd04f73c8aa429cfe394c',
                'src4:0dc0e1a1f5d4383f0558b47af9e7e46b0a43d5d6': 'src4:78265f8f3f9686046cfbd04f73c8aa429cfe394c',
                'src4:7c530faa108ce323264da5784064e98b0dc7466d': 'src4:78265f8f3f9686046cfbd04f73c8aa429cfe394c',
                'src4:78265f8f3f9686046cfbd04f73c8aa429cfe394c': 'src4:0a81da30a630401e9a73c7ca27b223922387419b',
                'src4:0a81da30a630401e9a73c7ca27b223922387419b': 'src4:3effe70553dc05969cfd392cb1ccf2537559a992',
                'src4:3effe70553dc05969cfd392cb1ccf2537559a992': 'src4:ec8b1ee3e9b214dc1ccd32b7f97ab8dd9c1530ec',
                'src4:ec8b1ee3e9b214dc1ccd32b7f97ab8dd9c1530ec': 'src4:6ecea0dc445e9fce01808066ba1aba05d5b01c51',
                'src4:6ecea0dc445e9fce01808066ba1aba05d5b01c51': 'src4:3cc8199d5d4bc40ba8d8ed04b4e7b50c1960cb42',
                'src4:3cc8199d5d4bc40ba8d8ed04b4e7b50c1960cb42': 'src4:b488b216ab8eebb2eece52c5ec60b74f2f857509',
                'src4:b488b216ab8eebb2eece52c5ec60b74f2f857509': 'src4:e270133093c5f1a8a5fe26018122d84b1c91f1cd',
                'src4:9675b09f74fe466a56facc667a7596ef279600e5': 'src4:d7b3c16a01eda2c3876f1e90af7f0d48201dcc04',
                'src4:f3007eba08790fb2a860a4a2f549a9caf16932b2': 'src4:9675b09f74fe466a56facc667a7596ef279600e5',
                'src4:e270133093c5f1a8a5fe26018122d84b1c91f1cd': 'src4:f3007eba08790fb2a860a4a2f549a9caf16932b2'}


def _older_shas(picture=False):
    """The oracle keys accepted besides the current one, for an entry that holds a picture or one that does not."""
    shas, sha, seen = list(_legacy_oracle_shas()), _oracle_sha(), set()
    while sha and sha not in seen:                          # back along the pairs; `seen` ends a ring
        seen.add(sha)
        if not picture and sha in PICTURE_ONLY:
            shas.append(PICTURE_ONLY[sha])
        sha = SAME_PROGRAM.get(sha)
        if sha:
            shas.append(sha)
    return shas


def key_fresh(keyfile, make):
    """A cached state's key file still names what would make it now: make(oracle_sha) is the key under an oracle
    hash. A key made under an earlier oracle hash (_older_shas) counts once and is rewritten."""
    if not os.path.exists(keyfile):
        return False
    stored = open(keyfile).read().strip()
    if stored == make(_oracle_sha()):
        return True
    if os.environ.get('PT_ORACLE_KEY') != 'exe' and any(stored == make(x) for x in _older_shas()):
        open(keyfile, 'w').write(make(_oracle_sha()))
        return True
    return False


def _oracle_sha():
    """What keys the cartridge's states and runs (key_of, _cart_key): the oracle's source (oracle_source_sha), so a state
    made on one machine or system is the same state everywhere -- copy build/_playthrough, build/_playthrough_cart and
    build/_fieldpic between clones and nothing is played again. PT_ORACLE_KEY=exe keys on the binary as before
    (build/ct_oracle.exe minus its link identity)."""
    if os.environ.get('PT_ORACLE_KEY') != 'exe':
        if 'src' not in _SHA:                              # once a process: the source does not change under a run
            _SHA['src'] = oracle_source_sha()
        return _SHA['src']
    import importlib.util
    spec = importlib.util.spec_from_file_location('_pt_oracle_cache', os.path.join(ROOT, 'tools', 'ctlib', 'oracle_cache.py'))
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    oracle = os.path.join(ROOT, 'build', 'ct_oracle.exe')
    return m._exe_sha(oracle if os.path.exists(oracle) else CT)


def key_selftest():
    """Prove oracle_source_sha's rules (src4:) and the older forms' migration, on a temporary copy of the oracle's closure."""
    global ORACLE_KEYS, CART_CACHE
    import json
    import tempfile
    _ABSENT = object()
    fails = 0
    tmp = tempfile.mkdtemp()
    try:
        def copy_rel(rel):
            dst = os.path.join(tmp, rel)
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            shutil.copyfile(os.path.join(ROOT, rel), dst)
        copy_rel('CMakeLists.txt')
        for name in os.listdir(os.path.join(ROOT, 'snes')):
            if name.endswith('.c'):
                copy_rel('snes/' + name)
        for rel in _oracle_closure(ROOT)[1]:
            copy_rel(rel)
        forms = (oracle_source_sha, oracle_source_sha_v3, oracle_source_sha_v2)
        base = [form(tmp) for form in forms]
        verify, setp = 'src/assets/rom_verify.h', 'void CtRomSetPath(const char* path);'
        layers = 'int CtFieldSceneLayers(void* h, CtSceneLayers* out);'
        # (name, file, old, new, stays the same under src4, src3, src2?)
        cases = [
            ('a comment added', verify, setp, setp + '   // a comment', (True, True, True)),
            ('an unused prototype', 'src/render/scene.h', layers, layers + '\nuint32_t CtFieldSceneBakeGenX(void* h);',
             (True, True, False)),
            ('two unused prototypes', 'src/render/scene.h', layers,
             layers + '\nint Aaa1(void);\nstatic long* Bbb2(int x, const char* y);', (True, True, False)),
            ('an unused prototype on two lines', 'src/render/scene.h', layers,
             layers + '\nint Aaa1(int x,\n         const char* y);', (True, False, False)),
            ('unused extern variables', 'src/render/scene.h', layers,
             layers + '\nextern int g_aaa1, *g_bbb2;\nextern const uint8_t g_ccc3[4][2];', (True, False, False)),
            ('an unused type of functions and the prototype that names it', 'src/render/scene.h', layers,
             layers + '\ntypedef void (*AaaFn1)(void* c, int* x);\nint Bbb2(AaaFn1 f,\n         void* c);', (True, False, False)),
            ('an unused macro of the tree', 'src/render/scene.h', layers, layers + '\n#define CT_AAA1 7', (True, False, False)),
            ('an unused macro and the variable it sizes', 'src/render/scene.h', layers,
             layers + '\n#define CT_AAA1 7\nextern int g_bbb2[CT_AAA1];', (True, False, False)),
            ('a macro a system header may read', 'src/render/scene.h', layers, layers + '\n#define WIN32_AAA1 7', (False,) * 3),
            ('extern variables, one of them used', verify, setp, setp + '\nextern int g_aaa1, CtRomSetPath;', (False,) * 3),
            ('a macro the code uses', verify, setp, setp + '\n#define CT_AAA1 7\nstatic int b(void) { return CT_AAA1; }',
             (False,) * 3),
            ("a variable's definition", verify, setp, setp + '\nint g_aaa1;', (False,) * 3),
            ("a used prototype's signature", verify, setp, 'void CtRomSetPath(char* path);', (False,) * 3),
            ('a second prototype of a used function', verify, setp, setp + '\n' + setp, (False,) * 3),
            ('a call statement', verify, setp, setp + '\nCtRomSetPathX(path);', (False,) * 3),
            ('a return of a call', verify, setp, setp + '\nreturn Zzz9(path);', (False,) * 3),
        ]
        word = lambda same: ', '.join('src%d %s' % (4 - k, 'same' if x else 'changed') for k, x in enumerate(same))
        for name, rel, old, new, want in cases:
            path = os.path.join(tmp, rel)
            with open(path, encoding='utf-8', newline='') as f:
                text = f.read()
            if text.count(old) != 1:
                print('FAIL %s: anchor not found in %s' % (name, rel)); fails += 1; continue
            with open(path, 'w', encoding='utf-8', newline='') as f:
                f.write(text.replace(old, new))
            try:
                got = tuple(form(tmp) == b for form, b in zip(forms, base))
            finally:
                with open(path, 'w', encoding='utf-8', newline='') as f:
                    f.write(text)
            if got == want:
                print('PASS %s: %s' % (name, word(got)))
            else:
                print('FAIL %s: %s (want %s)' % (name, word(got), word(want))); fails += 1
        # The older forms' migration, on the real tree's key but with a temp record file.
        saved_keys, saved_legacy, saved_src = ORACLE_KEYS, _SHA.get('legacy', _ABSENT), _SHA.get('src', _ABSENT)
        make = lambda sha: 'leg|' + sha
        keyfile = os.path.join(tmp, 'key-selftest.key')
        record = os.path.join(tmp, '_playthrough_oracle_keys.json')
        try:
            ORACLE_KEYS = record
            for form, sha in (('src3', oracle_source_sha_v3), ('src2', oracle_source_sha_v2)):
                _SHA.pop('legacy', None)
                with open(keyfile, 'w', encoding='utf-8', newline='') as f:
                    f.write(make(sha()))
                if key_fresh(keyfile, make) and open(keyfile).read().strip() == make(_oracle_sha()):
                    print('PASS a %s key is accepted and rewritten' % form)
                else:
                    print('FAIL a %s key is accepted and rewritten' % form); fails += 1
            seen = {}
            if os.path.exists(record):
                try:
                    with open(record, encoding='utf-8') as f:
                        seen = json.load(f)
                except (OSError, ValueError):
                    seen = {}
            current = _oracle_sha()
            if 'src2:selftest-seen' not in seen.get(current, []):
                seen.setdefault(current, []).append('src2:selftest-seen')
            with open(record, 'w', encoding='utf-8', newline='') as f:
                json.dump(seen, f, indent=1, sort_keys=True)
            _SHA.pop('legacy', None)
            with open(keyfile, 'w', encoding='utf-8', newline='') as f:
                f.write(make('src2:selftest-seen'))
            if key_fresh(keyfile, make):
                print('PASS a src2 key the clone saw under this key is accepted')
            else:
                print('FAIL a src2 key the clone saw under this key is accepted'); fails += 1
            with open(keyfile, 'w', encoding='utf-8', newline='') as f:
                f.write(make('src2:selftest-never'))
            if not key_fresh(keyfile, make):
                print('PASS an unseen src2 key is refused')
            else:
                print('FAIL an unseen src2 key is refused'); fails += 1
            # A change of the oracle that moves its pictures alone (PICTURE_ONLY): the pair, an oracle before both.
            saved_cache, saved_pairs, saved_env = CART_CACHE, dict(PICTURE_ONLY), os.environ.pop('PT_NOCACHE', None)
            saved_same = dict(SAME_PROGRAM)
            SAME_PROGRAM.clear()
            CART_CACHE, start = os.path.join(tmp, 'cart'), os.path.join(tmp, 'start.state')
            os.makedirs(CART_CACHE, exist_ok=True)
            with open(start, 'wb') as f:
                f.write(b'a state')
            before, third = 'src4:selftest-before', 'src4:selftest-third'
            PICTURE_ONLY.clear()
            PICTURE_ONLY[current] = before

            def taken(what, sha):
                """Is an entry of this kind made under oracle `sha` accepted now?"""
                if what == 'state':
                    with open(keyfile, 'w', encoding='utf-8', newline='') as f:
                        f.write(make(sha))
                    return key_fresh(keyfile, make)
                old = _cart_key_under(what, start, [], '', sha)
                with open(old, 'wb') as f:
                    f.write(sha.encode())
                now = _cart_key(what, start, [])
                got = os.path.exists(now)
                for p in (old, now):
                    if os.path.exists(p):
                        os.remove(p)
                return got
            try:
                for what in ('state', 'timeline', 'tape', 'picture'):
                    for who, sha, want in (('the oracle before', before, what != 'picture'), ('a third oracle', third, False)):
                        got = taken(what, sha)
                        say = "a %s of %s's is %s" % (what, who, 'accepted' if want else 'refused')
                        if got == want:
                            print('PASS ' + say)
                        else:
                            print('FAIL ' + say); fails += 1
                PICTURE_ONLY.clear()
                PICTURE_ONLY[third] = before
                if not taken('state', before) and not taken('timeline', before):
                    print("PASS another oracle's pair accepts nothing")
                else:
                    print("FAIL another oracle's pair accepts nothing"); fails += 1
                # The same program from another source (SAME_PROGRAM), and what that source's own pair accepts.
                same = 'src4:selftest-same'
                PICTURE_ONLY.clear()
                PICTURE_ONLY[same] = before
                SAME_PROGRAM.clear()
                SAME_PROGRAM[current] = same
                got = [(taken(w, same), taken(w, before), taken(w, third)) for w in ('state', 'timeline', 'tape', 'picture')]
                if got == [(True, True, False)] * 3 + [(True, False, False)]:
                    print("PASS the same program's entries are accepted, pictures too, and its own pair's without them")
                else:
                    print("FAIL the same program's entries are accepted, pictures too, and its own pair's without them:", got); fails += 1
                # Two such changes in a row: the program is the same from the first to the last. A ring of pairs ends.
                older = 'src4:selftest-older'
                PICTURE_ONLY.clear()
                PICTURE_ONLY[older] = before
                SAME_PROGRAM[same] = older
                got = [(taken(w, same), taken(w, older), taken(w, before), taken(w, third)) for w in ('state', 'picture')]
                SAME_PROGRAM[older] = current
                got.append(taken('picture', older))
                if got == [(True, True, True, False), (True, True, False, False), True]:
                    print("PASS two pairs in a row are followed to the first program")
                else:
                    print("FAIL two pairs in a row are followed to the first program:", got); fails += 1
            finally:
                CART_CACHE = saved_cache
                PICTURE_ONLY.clear()
                PICTURE_ONLY.update(saved_pairs)
                SAME_PROGRAM.clear()
                SAME_PROGRAM.update(saved_same)
                if saved_env is not None:
                    os.environ['PT_NOCACHE'] = saved_env
        finally:
            ORACLE_KEYS = saved_keys
            for key, saved in (('legacy', saved_legacy), ('src', saved_src)):
                if saved is _ABSENT:
                    _SHA.pop(key, None)
                else:
                    _SHA[key] = saved
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    if fails:
        print('playthrough key selftest: %d FAILED' % fails)
        return 1
    print('playthrough key selftest: OK')
    return 0


def key_of(legs, i, oracle_sha=None):
    """What leg i's end state is made of: every pad from power-on through it, and the oracle that played them
    (oracle_sha: that hash, default _oracle_sha())."""
    h = hashlib.sha1()
    j = prev_of(legs, i)
    k = seg_start(legs, i)
    if k >= 0:                                           # a `[from]` segment: its start state and its own pads
        with open(legs[k]['startfile'], 'rb') as f:
            h.update(hashlib.sha1(f.read()).digest())
        for lg in legs[k:i + 1]:
            h.update(btnscript(lg['pad']).encode() + b'|')
    else:
        for lg in legs[:j + 1] + [legs[i]]:
            h.update(btnscript(lg['pad']).encode() + b'|')
    # The oracle that played them: build/ct_oracle.exe (the oracle alone: main.c's modes, snes/*.c, the state loader), hashed
    # without its link identity (tools/ctlib/oracle_cache.py _exe_sha) -- a port fix rebuilds ct.exe but leaves these
    # states the cartridge's, so it no longer replays the chain from power-on (2 h for 96 legs).
    h.update((oracle_sha or _oracle_sha()).encode())
    # ...and the start state it was played from: a state made before its predecessor changed (a leg's pad edited without
    # `play`, then the keys rewritten by hand) no longer matches, so the chain from power-on is always the route's.
    # 2026-10-30: leg 83 gained 120 frames after its state was played; 84 was played from the short one and legs 85-94
    # were authored on it, until a rebuild regenerated the chain and leg 86 no longer reached the Magic Cave.
    if j >= 0 and os.path.exists(state_of(legs[j]['name'])):
        with open(state_of(legs[j]['name']), 'rb') as f:
            h.update(hashlib.sha1(f.read()).digest())
    return h.hexdigest()


def keys_report(legs, migrate):
    """Report each cached leg state's key against key_of, migrating the ones an earlier key form still matches."""
    counts = {'fresh': 0, 'migrated': 0, 'migratable': 0, 'stale': 0, 'missing': 0}
    first_stale = None
    legacy_shas = None
    for i, lg in enumerate(legs):
        name = lg['name']
        st, kf = state_of(name), state_of(name) + '.key'
        if not os.path.exists(st) or not os.path.exists(kf):
            status = 'missing'
        else:
            stored = open(kf).read().strip()
            if stored == key_of(legs, i):
                status = 'fresh'
            else:
                migratable = os.environ.get('PT_ORACLE_KEY') != 'exe'
                if migratable:
                    if legacy_shas is None:
                        legacy_shas = _older_shas()
                    migratable = any(stored == key_of(legs, i, x) for x in legacy_shas)
                if migratable:
                    if migrate:
                        key_fresh(kf, lambda o, i=i: key_of(legs, i, o))
                        status = 'migrated'
                    else:
                        status = 'migratable'
                else:
                    status = 'stale'
        if status == 'stale' and first_stale is None:
            first_stale = name
        counts[status] += 1
        if status != 'fresh':
            print('  %s: %s' % (name, status))
    print('keys: %d legs: %d fresh, %d migrated, %d migratable, %d stale, %d missing (first stale: %s)' % (
        len(legs), counts['fresh'], counts['migrated'], counts['migratable'], counts['stale'],
        counts['missing'], first_stale if first_stale is not None else 'none'))
    return 0


def ensure_states(legs, upto):
    """Make (or remake) the end states of legs 0..upto from power-on, wherever the route or the oracle changed."""
    for i in range(upto + 1):
        lg = legs[i]
        st, kf = state_of(lg['name']), state_of(lg['name']) + '.key'
        key = key_of(legs, i)
        if os.path.exists(st) and key_fresh(kf, lambda o: key_of(legs, i, o)):
            continue
        if not oracle_play(start_of(legs, i), lg['pad'], st, png=os.path.join(STATES, lg['name'] + '.png')):
            sys.exit('playthrough: the cartridge wrote no state for %s' % lg['name'])
        open(kf, 'w').write(key)
        print('playthrough: %s played on the cartridge (%d frames)' % (lg['name'], lg['frames']))


def route_bfs(w, s, g, z):
    """BFS over the location's tiles and the lead's plane, as C0/9C37 gates a step: a tile's plane is 0 (solid), 3 (any
    plane, and from 3 any tile) or 1/2 (the same plane); IGNORE_Z ($04) passes on planes 1/2 and keeps the plane; any
    other step sets the plane to the tile's (C0/9D54). A partial shape ($7E:30C0 >> 2 >= 2) has two halves, `b2 & 3` and
    `(b2 >> 3) & 3` with IGNORE_Z `$20` (C0/9AD3's walk and solid tails); either may be the one stepped on (the cartridge
    decides). Shape 1 is solid. A list of tiles from s to g, or None. (The Forest Maze, 11A, is crossed only so: its
    raised path's planes 1 and 2 meet at six plane-3 tiles.)"""
    from collections import deque

    def halves(x, y):
        if not (0 <= x < 64 and 0 <= y < 64):
            return []
        o = (y << 8) | x
        sh, b = (w[0x30C0 + o] >> 2) & 0x3F, w[0x7040 + o]
        if sh == 1:
            return []
        return [(b & 3, b & 4)] + ([((b >> 3) & 3, b & 0x20)] if sh >= 2 else [])
    z = z if z in (1, 2, 3) else 1
    start = (s[0], s[1], z)
    prev, q, end = {start: None}, deque([start]), None
    while q:
        c = q.popleft()
        if (c[0], c[1]) == tuple(g):
            end = c
            break
        for d in ((1, 0), (-1, 0), (0, 1), (0, -1)):
            nx, ny = c[0] + d[0], c[1] + d[1]
            for tz, ig in halves(nx, ny) or ([(c[2], 0)] if (nx, ny) == tuple(g) else []):
                ok = c[2] != 3 if ig else (tz != 0 and (tz == 3 or tz == c[2] or c[2] == 3))
                n = (nx, ny, c[2] if ig else tz)
                if ok and n not in prev:
                    prev[n] = c
                    q.append(n)
    if end is None:
        return None
    out = []
    while end is not None:
        out.append(end[:2])
        end = prev[end]
    return out[::-1]


def bfs(ok, s, g):
    from collections import deque
    prev = {s: None}
    q = deque([s])
    while q:
        c = q.popleft()
        if c == g:
            break
        for d in ((1, 0), (-1, 0), (0, 1), (0, -1)):
            n = (c[0] + d[0], c[1] + d[1])
            if n not in prev and (ok(*n) or n == g):
                prev[n] = c
                q.append(n)
    if g not in prev:
        return None
    out, c = [], g
    while c is not None:
        out.append(c)
        c = prev[c]
    return out[::-1]


def route_walk(cur, pad, gx, gy, want_exit, cap):
    """From the state `cur` (advanced in place), follow a BFS over the location's tiles -- the cartridge's own planes,
    $7E:30C0 (shape: 1 = solid) and $7E:7040 (z = & 3) on the lead's plane $0155 -- a few tiles at a time (16 frames a
    tile), recomputed from where the lead stands after each stretch; when control is gone ($011F = 0: a visible enemy, a
    scene) the fight is played by tools/battle_pilot.py's Pilot (attack, a Tonic under 35%) and a scene's boxes take A
    until control is back; a stretch that leaves the lead where it stood is followed by a half-tile nudge
    across it (a partial tile's corner). Returns pad + the stretches, merged."""
    import time
    from battle_pilot import Pilot, in_fight
    pilot = Pilot()
    fight_t0 = 0.0
    loc0, last, nudge, it, scene, waited = None, None, 0, 0, 0, 0
    fought, stood = 0, 0
    while it < cap:
        w = wram_of(cur)
        loc = (w[0x100] | (w[0x101] << 8)) & 0x1FF
        if loc0 is None:
            loc0 = loc
        if loc != loc0:
            print('route: loc %03X reached after %d stretches' % (loc, it)); break
        lead = w[0x0197]
        tx, ty, z = w[0x1801 + lead], w[0x1881 + lead], w[0x0155]
        here = (w[0x1800 + lead] | (w[0x1801 + lead] << 8), w[0x1880 + lead] | (w[0x1881 + lead] << 8))
        if w[0x011F] == 0 and in_fight(w):           # a fight: the pilot (not counted against the cap)
            if not fought:                           # its first frame: the state kept, so a fight that goes wrong is
                keep = os.path.join(TMP, 'fight_start.state')   # tried again from here (tools/battle_pilot.py), not
                os.makedirs(TMP, exist_ok=True)                 # from the leg's start
                shutil.copyfile(cur, keep)
                with open(keep + '.pad', 'w') as fh:            # the pad that led to it, from the walk's start
                    fh.write(btnscript(pad))
                print('route: fight starts -- its state kept in %s (try it: python tools/battle_pilot.py %s <out>)'
                      % (keep, keep))
                fight_t0 = time.time()
            elif time.time() - fight_t0 > FIGHT_WALL:  # one try at most FIGHT_WALL s: iterate from fight_start.state
                print('route: fight STOPPED after %d s (PT_FIGHT_WALL) -- iterate it from its kept state' % FIGHT_WALL)
                break
            fought = 1
            alive = any(w[0x5E30 + s * 0x80] | w[0x5E31 + s * 0x80] for s in range(3))
            if alive:
                stood = 1
            elif stood:                              # every seat at 0 HP after one stood: the fight is lost, and no
                print('route: fight LOST (the party is down)'); break    # pad from here can win it
            step, note = pilot.step(w)
            if note:
                print('route: fight: %s' % note)
            it -= 1
        elif fought and w[0x011F]:                   # control back from a fight: FIGHT_SLACK idle frames before the walk
            fought = 0                               # goes on, so a side whose exit lands a few frames apart (the battle
            step = [(0, FIGHT_SLACK)]                # exit's SPC poll class) starts the same pad from the same place
            it -= 1
            here = None                              # (an idle stretch is not a refused step: no nudge after it)
        elif w[0x011F] == 0 or w[0x0129]:            # a scene (or a fight's first frames): its boxes (box_step); never an
            scene += 1                               # A on a box that is not waiting -- it re-touches what the lead faces
            step, waited = box_step(w, waited)       # (the sanctum's organ, played again)
        elif (tx, ty) == (gx, gy) and not want_exit:
            print('route: at (%d,%d)' % (tx, ty)); break
        else:
            path = route_bfs(w, (tx, ty), (gx, gy), z)
            if not path:
                print('route: no tile path from (%d,%d) on plane %d' % (tx, ty, z)); break
            if len(path) == 1 and want_exit:       # on the goal tile: push on in the last direction
                step = [(pad[-1][0] & 0xF0 if pad and pad[-1][0] & 0xF0 in (0x10, 0x20, 0x40, 0x80) else 0x20, 16)]
            else:
                step = path_pad(path[:4])
            if here == last:                       # stuck: half a tile across the way it wanted to go
                d = step[0][0]
                side = (0x40, 0x80) if d in (0x10, 0x20) else (0x10, 0x20)
                step = [(side[nudge & 1], 8)] + step
                nudge += 1
            if os.environ.get('PT_RUN'):           # PT_RUN=1: the walk runs (B held) -- a floor that carries the lead
                step = [(mk | 0x01, n) for mk, n in step]   # (the Sunken Desert's sand) outpaces a walk
        last = here if w[0x011F] else None
        if w[0x011F]:
            scene = 0
        pad = pad + step
        nxt = cur + '.n'
        oracle_play(cur, step, nxt)
        os.replace(nxt, cur)
        it += 1
    merged = []
    for mk, n in pad:
        if merged and merged[-1][0] == mk and mk != 0x100:
            merged[-1][1] += n
        else:
            merged.append([mk, n])
    return [tuple(x) for x in merged]


FIGHT_SLACK = 24                # frames route_walk idles after a fight gives control back (see route_walk)
FIGHT_WALL = int(os.environ.get('PT_FIGHT_WALL') or 1200)   # a fight's wall-clock seconds in route_walk (one try)
BOX_SLACK = 6                   # frames a box waits (state 7) before the press: room for a load a frame or two apart


def box_step(w, waited):
    """One step through a scene, keyed on the message box (C0/1F87, field_textbox_a_press.md): A only when the box waits
    for it -- `$0129` = 7 with `$0134` = FFFF (no auto-advance countdown), or a decision box (`$0162` != 0) -- and only
    after it has waited BOX_SLACK frames, so the press lands inside the wait on both sides when they are a frame or two
    apart (a fixed-cadence press that meets a box on its first waiting frame misses it on the side a frame late, and the
    rest of the scene runs a box apart). Returns (pad, waited)."""
    waiting = w[0x0129] == 7 and ((w[0x0134] | (w[0x0135] << 8)) == 0xFFFF or w[0x0162] != 0)
    if not waiting:
        return [(0, 4)], 0
    if waited < BOX_SLACK:
        return [(0, 2)], waited + 2
    return [(0x100, 2), (0, 4)], 0


def scene_play(cur, pad, cap, quiet=60):
    """From the state `cur` (advanced in place), play a scene by its boxes (box_step) until the player has had control
    with no box for `quiet` frames, or `cap` frames. Returns pad + the scene's, merged."""
    waited, calm, n, step_pad = 0, 0, 0, []
    while n < cap:
        w = wram_of(cur)
        if w[0x011F] and w[0x0129] == 0:
            calm += 4
            if calm >= quiet:
                break
            step = [(0, 4)]
        else:
            calm = 0
            step, waited = box_step(w, waited)
        nxt = cur + '.n'
        oracle_play(cur, step, nxt)
        os.replace(nxt, cur)
        step_pad += step
        n += sum(k for _, k in step)
    merged = []
    for mk, k in pad + step_pad:
        if merged and merged[-1][0] == mk and mk != 0x100:
            merged[-1][1] += k
        else:
            merged.append([mk, k])
    return [tuple(x) for x in merged]


def path_pad(path):
    M = {(1, 0): 0x80, (-1, 0): 0x40, (0, 1): 0x20, (0, -1): 0x10}
    out = []
    for p0, p1 in zip(path, path[1:]):
        m = M[(p1[0] - p0[0], p1[1] - p0[1])]
        if out and out[-1][0] == m:
            out[-1] = (m, out[-1][1] + 16)
        else:
            out.append((m, 16))
    return out


def find(legs, name):
    for i, lg in enumerate(legs):
        if lg['name'] == name:
            return i
    sys.exit('playthrough: no leg %s in %s' % (name, ROUTE))


# --------------------------------------------------------------------------------------------------------- the cartridge
def need_state(state):
    """Stop here when a start state is not there ('boot' is power-on, no file). A route state (STATES, made by `play`) ends
    the run with the line tools/regress.py grades as a SKIP (ROUTE_SKIP there); any other missing state is an error."""
    if state == 'boot' or os.path.exists(state):
        return
    path = os.path.abspath(state)
    inside = os.path.normcase(path).startswith(os.path.normcase(os.path.abspath(STATES)) + os.sep)
    shown = path
    if os.path.normcase(path).startswith(os.path.normcase(ROOT) + os.sep):
        shown = os.path.relpath(path, ROOT)
    shown = shown.replace(os.sep, '/')
    sys.exit('route state %s does not exist: SKIP' % shown if inside else 'state %s does not exist' % shown)


def peek_wram(state, raw, btn='0:0', frames=None):
    """`ct.exe --peek` of a state into raw (and its .wram / .vram / .oam); returns the WRAM. A state that is not there, or
    a peek that fails, stops the run and says so: the files an earlier run left at raw are never read in its place."""
    need_state(state)
    for ext in ('', '.wram', '.vram', '.oam'):
        if os.path.exists(raw + ext):
            os.remove(raw + ext)
    r = subprocess.run([CT, '--peek', state, raw] + (['--frames', str(frames)] if frames is not None else []) +
                       ['--btnscript', btn], cwd=ROOT, env=RULE, capture_output=True, text=True, errors='replace')
    if r.returncode or not os.path.exists(raw + '.wram'):
        sys.exit('ct.exe --peek %s failed (exit code %d):\n%s' % (state, r.returncode, (r.stdout + r.stderr).strip()))
    with open(raw + '.wram', 'rb') as f:
        return f.read()


def oracle_play(start, pad, out_state, png=None, keep=None):
    """Play pad from start ('boot' = power-on, erased cartridge); write the end state (and its picture). True when the
    cartridge wrote it. The state is written beside out_state and moved there at the end, so start and out_state may be the
    same file; when the run fails, what an earlier one left at out_state goes too: it would pass for this run's. `keep`:
    where the last frame's picture and memory stay for the caller."""
    need_state(start)
    os.makedirs(os.path.dirname(out_state), exist_ok=True)
    os.makedirs(TMP, exist_ok=True)
    raw = keep or os.path.join(TMP, 'end.%d.raw' % os.getpid())       # (its own: two runs may remake states at once)
    part = '%s.%d.part' % (out_state, os.getpid())
    for p in [part] + [raw + ext for ext in ('', '.wram', '.vram', '.oam')]:
        if os.path.exists(p):
            os.remove(p)
    frames = sum(n for _, n in pad)
    r = subprocess.run([CT, '--peek', start, raw, '--frames', str(frames), '--btnscript', btnscript(argpad(pad)) or '0:0'],
                       cwd=ROOT, env=dict(RULE, PEEK_SAVE=part), capture_output=True, text=True, errors='replace')
    if r.returncode or not os.path.exists(part):
        sys.stderr.write('ct.exe --peek %s failed (exit code %d):\n%s\n' % (start, r.returncode, (r.stdout + r.stderr).strip()))
        same = start != 'boot' and os.path.exists(out_state) and os.path.samefile(start, out_state)
        for p in [part] + ([] if same else [out_state]):
            if os.path.exists(p):
                os.remove(p)
        return False
    os.replace(part, out_state)
    if png:
        subprocess.run([sys.executable, os.path.join(ROOT, 'tools', 'ct.py'), 'fb2png', raw, png], cwd=ROOT,
                       capture_output=True)
    for ext in ('', '.wram', '.vram', '.oam') if not keep else ():
        if os.path.exists(raw + ext):
            os.remove(raw + ext)
    return True


# The cartridge's side of a leg's compare never changes while the route, the start state and the oracle stand, and it
# is three replays of the leg (the tape, the timeline, the last picture): `cmp all` spent hours on them every time. They
# are kept in build/_playthrough_cart/<key>, the key made of the run's kind, the start state's bytes, the pad, the
# oracle (as key_of takes it) and the CT_ORACLE* / PEEK_* environment the cartridge runs under. PT_NOCACHE=1 plays them again.
CART_CACHE = os.path.join(ROOT, 'build', '_playthrough_cart')
_SHA = {}


def oracle_env(env):
    """The environment that changes what the cartridge plays. Where the oracle cache is and how large it may grow
    (CT_ORACLE_CACHE*, _VERIFY, _FRESH) changes nothing: in the key it had every leg of the route played again."""
    return sorted((k, v) for k, v in env.items() if k.startswith(('CT_ORACLE', 'PEEK_')) and
                  not k.startswith('CT_ORACLE_CACHE') and k not in ('CT_ORACLE_VERIFY', 'CT_ORACLE_FRESH'))


def _cart_key(kind, start, pad, extra=''):
    path = _cart_key_under(kind, start, pad, extra, None)
    if path and not os.path.exists(path) and os.environ.get('PT_ORACLE_KEY') != 'exe':
        for legacy in _older_shas(picture=kind == 'picture'):   # an entry made under an earlier oracle hash: re-keyed once
            old = _cart_key_under(kind, start, pad, extra, legacy)
            if old and os.path.exists(old):
                try:
                    os.replace(old, path)
                except OSError:                           # a parallel check renamed it first: it is at `path` now
                    pass
                break
    return path


def _cart_key_under(kind, start, pad, extra, oracle_sha):
    if os.environ.get('PT_NOCACHE') == '1' or start == 'boot' or not os.path.exists(start):
        return None
    if 'oracle' not in _SHA:
        _SHA['oracle'] = _oracle_sha()
    st = (start, os.path.getsize(start), os.path.getmtime(start))
    if st not in _SHA:
        with open(start, 'rb') as f:
            _SHA[st] = hashlib.sha1(f.read()).hexdigest()
    h = hashlib.sha1()
    for part in (kind, btnscript(pad), extra, oracle_sha or _SHA['oracle'], _SHA[st],
                 repr(oracle_env(RULE))):
        h.update(part.encode() + b'|')
    return os.path.join(CART_CACHE, h.hexdigest() + '.' + kind)


def _cart_put(path, data):
    if not path:
        return
    os.makedirs(CART_CACHE, exist_ok=True)
    tmp = '%s.%d.tmp' % (path, os.getpid())
    with open(tmp, 'wb') as f:
        f.write(data)
    os.replace(tmp, path)


def oracle_timeline(start, pad, mon=None):
    mon = mon or MON
    frames = sum(n for _, n in pad)
    ck = _cart_key('timeline', start, pad, repr(mon))
    if ck and os.path.exists(ck):
        import json
        with open(ck, 'r') as f:
            return [(f_, d) for f_, d in json.load(f)]
    need_state(start)
    r = subprocess.run([CT, ROM, '--monitor', ','.join('%s:%d' % (a, n) for _, a, _, n in mon), '--from', start,
                        '--input', btnscript(argpad(pad)), '--frames', str(frames), '--diff'], cwd=ROOT, env=RULE,
                       capture_output=True, text=True, errors='replace')
    out = []
    for line in r.stdout.splitlines():
        m = re.match(r'\s*f(\d+)\s+(.*)', line)
        if not m or int(m.group(1)) > frames:
            continue
        kv = dict(re.findall(r'\b([0-9A-F]{6})=([0-9A-F]+)', m.group(2)))
        if all(a in kv for _, a, _, _ in mon):
            out.append((int(m.group(1)), {k: kv[a] for k, a, _, _ in mon}))
    if ck and out and r.returncode == 0:
        import json
        _cart_put(ck, json.dumps(out).encode())
    return out


CLOCK_MON = [('clk', '7E0400', '0400', 2)]                             # the play clock (C2/85AE ticks it in the field's NMI)


def load_tapes(start, pad, otl):
    """cmp --clock: where the cartridge's loads end, for the port's NMI-off loads (src/app/field.c fieldTapeNext). CT_LITTAPE: the
    frames its `$0119` leaves 00 on (a loader ramp's first step); CT_CLKTAPE: the frames its play clock `$0400` ticks again
    after a pause of two frames or more -- the load's end where the room lights itself (op DE / DF / E1, `$011E` = 1)."""
    lit = os.path.join(TMP, 'littape.txt'); prev = None
    with open(lit, 'w') as fh:
        for f, d in otl:
            if prev == '00' and d['bri'] != '00':
                fh.write('%d' % f + chr(10))
            prev = d['bri']
    os.environ['CT_LITTAPE'] = lit
    clk = os.path.join(TMP, 'clktape.txt'); last = None
    with open(clk, 'w') as fh:
        for f, d in oracle_timeline(start, pad, CLOCK_MON):
            if last is not None and f - last >= 3:
                fh.write('%d' % f + chr(10))
            last = f
    os.environ['CT_CLKTAPE'] = clk


# --------------------------------------------------------------------------------------------------------------- the port
def oracle_tape(start, pad, out):
    """The cartridge's clock for a leg (cmp --clock): every store its CPU makes to $2140-$2143, `port value apuc` a line,
    in order -- the port's CT_APUTAPE (src/verify/apu_tape.c). Read off `--peek` PEEK_APUTRACE; nothing of the oracle changes."""
    frames = sum(n for _, n in pad)
    ck = _cart_key('tape', start, pad)
    if ck and os.path.exists(ck):
        shutil.copyfile(ck, out)
        with open(out, 'rb') as f:
            return f.read().count(bytes((10,)))
    need_state(start)
    raw = os.path.join(TMP, 'tape.raw')
    pr = subprocess.Popen([CT, '--peek', start, raw, '--frames', str(frames), '--btnscript', btnscript(argpad(pad)) or '0:0'], cwd=ROOT,
                          env=dict(RULE, PEEK_APUTRACE='0:%d' % frames), stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
                          text=True, errors='replace')
    n = 0
    with open(out, 'w') as fh:
        for line in pr.stdout:
            if ' CPU $214' not in line:
                continue
            m = re.search(r'CPU \$214([0-3]) = ([0-9A-F]{2}) .*apuc=(\d+)', line)
            if m:
                fh.write('%s %s %s' % m.groups() + chr(10)); n += 1
    pr.wait()
    if ck and n and pr.returncode == 0:
        with open(out, 'rb') as f:
            _cart_put(ck, f.read())
    return n


def wram_of(state):
    return peek_wram(state, os.path.join(TMP, 'seed.raw'))


SHOTS = range(-6, 7)            # the port's frames shot around the leg's end: the picture's offset is reported, not assumed
PORT_STDOUT = ''                # the port's whole stdout of the last port_timeline (a tool's own debug lines, e.g. `ringov:`)


def seed_in_load_fade(start, w):
    """Is the cartridge inside the load's fade-in ramp at this state? C0/2848 raises `$0119` one a frame in a loop of
    its own (C0/284D-2864: input dead, the scheduler under C0/00BF) and no WRAM byte says the CPU is in it, so the
    cartridge is asked: with `$0119` between 01 and 0E, the state's first frame writes the byte at C0:284F. The port
    takes the answer as CT_SEED_LOADFADE=1 and goes on with the ramp from the seed's brightness (field.c). Cached
    beside the state, with the state's size and time."""
    if start == 'boot' or not 0 < w[0x119] < 0x0F or (w[0x100] | (w[0x101] << 8)) >= 0x1F0:
        return False
    side = start + '.loadfade'
    stamp = '%d %d' % (os.path.getsize(start), int(os.path.getmtime(start)))
    if os.path.exists(side):
        got = open(side).read().split('|')
        if len(got) == 2 and got[0] == stamp:
            return got[1] == '1'
    r = subprocess.run([CT, '--monitor', '7E0119:1', '--from', start, '--input', '0:1', '--diff', '--writer'], cwd=ROOT, env=RULE,
                       capture_output=True, text=True, errors='replace')
    m = re.search(r'^\s*f0\s+7E0119=[0-9A-F]{2}\*?\((C0:[0-9A-F]{4})\)', r.stdout, re.M)
    ans = bool(m) and m.group(1) == 'C0:284F'
    open(side, 'w').write('%s|%d' % (stamp, ans))
    return ans


def load_fade_env(seed):
    """The port's environment for this seed (a state, or the .lakewram beside one): CT_SEED_LOADFADE=1 when the cartridge
    is inside the load's ramp there (seed_in_load_fade), else nothing. A tool that starts the port from a seed adds it."""
    st = seed[:-len('.lakewram')] + '.state' if seed.endswith('.lakewram') else seed
    if not os.path.exists(st):
        return {}
    from ctlib import lake
    return {'CT_SEED_LOADFADE': '1'} if seed_in_load_fade(st, lake.wram(st)) else {}


PAINT_NEAR = 60                 # frames painted before each shot, where the caller lets the others go unpainted (`near`)


def port_timeline(start, pad, first=0, battery=None, also=(), near=False):
    """The port's graded bytes on change, and its pictures around the leg's last frame ({offset: rgb bytes}).
    `near`: only the frames before a shot are painted (CT_DRAW_NEAR): the game's RAM is the same, in a third of the time. A
    caller whose picture then differs asks again without it. Never with no ROM: what the painting reads is graded there.
    `also`: more frames to shoot, from the end as SHOTS are. `first` is the pad of the frame before `pad` begins (walkscript); `battery` a .srm the port starts with (none: erased)."""
    boot = start == 'boot'                                   # the route's first leg: power-on, an erased cartridge
    if not boot:
        w = wram_of(start)
        lw = os.path.join(TMP, 'seed.lakewram')
        open(lw, 'wb').write(b'#lakewram\nRAM:131072:' + w)
        loc = (w[0x100] | (w[0x101] << 8)) & 0x1FF
    end = sum(n for _, n in pad)
    at = sorted({end + k for k in (*SHOTS, *also) if end + k > 0})
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', CT_AUDIO_LOCKSTEP='1',
               CT_AUDIO_SEEDSTATE=start, CT_WS_BATTLE_LEAD='1', CT_FIELD_MEMMON=','.join('%s:%d' % (p, n) for _, _, p, n in MON),
               CT_SHOTS=os.path.join(TMP, 'p'), CT_SHOTS_AT=','.join(map(str, at)), CT_SHOTS_EXIT='1',
               # the cartridge's battery: the route starts on an erased cartridge, so the port's is erased too (a save
               # left in the tree's ct_sram.srm would change the port's legs), and a save a leg makes lands in its own
               # scratch, never over the player's file
               CT_SRAM_FRESH='1', CT_SRAM=os.path.join(TMP, 'port.srm'))
    if near and not os.environ.get('CT_NO_ROM'):
        env['CT_DRAW_NEAR'] = str(PAINT_NEAR)
    if battery:
        del env['CT_SRAM_FRESH']
        shutil.copyfile(battery, env['CT_SRAM'])
    if boot:
        env.pop('CT_AUDIO_SEEDSTATE', None)              # (the port's own power-on: its SPC boots as the cartridge's does)
    if not boot and seed_in_load_fade(start, w):
        env['CT_SEED_LOADFADE'] = '1'                    # (a leg cut inside C0/2848's ramp: the port goes on with it)
    if not boot:                                         # (the seed's OBJ tiles, which a WRAM image does not carry)
        env['CT_SEED_VRAM'] = os.path.join(TMP, 'seed.raw.vram')
    where = ['--boot'] if boot else ['--scene', str(loc), '--loadwram', lw]   # (--boot: the port's own power-on)
    global PORT_STDOUT, PORT_STDERR, PORT_EXIT
    limit = float(os.environ.get('PT_PORT_SECONDS') or 0) or None
    p = subprocess.Popen([FIELD, '--assets', 'ct_assets.dat'] + where +
                         ['--walkscript', walkscript(argpad(pad), first) if first else walkscript(argpad(pad))], cwd=ROOT, env=env,
                         stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, errors='replace')
    try:
        PORT_STDOUT, PORT_STDERR = p.communicate(timeout=limit)
        PORT_EXIT = p.returncode
    except subprocess.TimeoutExpired:
        p.kill()
        PORT_STDOUT, PORT_STDERR = p.communicate()
        PORT_EXIT = None
    pics = {}
    for f in at:
        fn = os.path.join(TMP, 'p_f%d.raw' % f)
        if os.path.exists(fn):
            d = open(fn, 'rb').read()
            pw = struct.unpack('<I', d[:4])[0]
            pics[f - end] = b''.join(d[8 + y * pw * 3:8 + y * pw * 3 + 768] for y in range(224))
            os.remove(fn)
    out = []
    for line in PORT_STDOUT.splitlines():
        m = re.match(r'fmemmon f(\d+) loc=\S+\s+(.*)', line)
        if not m:
            continue
        # The port runs on past the leg's end for its pictures (SHOTS); the cartridge's timeline stops at the leg's last
        # frame, and the port's keys are the cartridge's one frame later. A value the next leg's first frames set is not
        # this leg's (leg 56: story 4E three frames into leg 57 on both sides, read as a difference of 56).
        if int(m.group(1)) > end + 1:
            continue
        kv = {k: v.rstrip('*') for k, v in re.findall(r'\b([0-9A-F]+)=([0-9A-F*]+)', m.group(2))}
        if all(p in kv for _, _, p, _ in MON):
            out.append((int(m.group(1)), {k: kv[p] for k, _, p, _ in MON}))
    return out, pics


def oracle_picture(start, pad, cache=False):
    """The cartridge's picture on the leg's last frame (256x224 rgb). It leaves the run's end.raw (+ .wram / .vram / .oam)
    in TMP, which other tools read -- so only `cmp` (cache=True) takes it from the cache, which keeps the picture alone."""
    ck = _cart_key('picture', start, pad) if cache else None
    if ck and os.path.exists(ck):
        with open(ck, 'rb') as f:
            return f.read()
    if not oracle_play(start, pad, os.path.join(TMP, 'cmp_end.state'), keep=os.path.join(TMP, 'end.raw')):
        sys.exit('playthrough: no picture of the cartridge from %s' % start)
    o = open(os.path.join(TMP, 'end.raw'), 'rb').read()
    px = bytearray()
    for y in range(224):
        r = (y + 8) * 1024
        for x in range(256):
            i = (r + x * 2) * 4
            px += bytes((o[i + 3], o[i + 2], o[i + 1]))
    _cart_put(ck, bytes(px))
    return bytes(px)


def picture_grade(c, pics):
    """(offset, differing pixels) of the port picture closest to the cartridge's last frame."""
    best = None
    for k, p in sorted(pics.items(), key=lambda t: abs(t[0])):
        n = sum(1 for i in range(0, len(c), 3) if c[i:i + 3] != p[i:i + 3])
        if best is None or n < best[1]:
            best = (k, n)
    return best or (None, -1)


# ------------------------------------------------------------------------------------------------------------ the grade
def loc_of(v):
    return '%03X' % ((int(v[2:4] + v[0:2], 16)) & 0x1FF)


def chains(tl):
    """The distinct values of each graded byte, in order, with the frame each one appeared."""
    ch = {k: [] for k in GRADED}
    for f, kv in tl:
        for k in ch:
            if k == 'ctrl' and kv['bri'] == '00':
                continue
            v = loc_of(kv[k]) if k == 'loc' else kv[k]
            if not ch[k] or ch[k][-1][1] != v:
                ch[k].append((f, v))
    return ch


def le(v):
    """A little-endian byte string (the monitors print memory order) as a decimal number."""
    return str(int(''.join(v[i:i + 2] for i in range(len(v) - 2, -2, -2)), 16))


def fmt(ch, k):
    return ' '.join(v for _, v in ch[k])


def port_reboot(locs):
    """The port alone went through a reboot (location 000) in this leg: what stands in place of the end picture, which would be
    the title's or a new game's. A fall is taken for one only on the ROM's two ways from it to a reboot, each on the port's own
    lines and on the frame the location goes:
      - the fight's end with the party beaten ($2A1F bit 5 clear, `C0/02A0`) and the cold init `C0/02CA BRL ->000E` asks for;
      - the final battle lost ($2A1F bit 5 set, C0/0304): world 1F7, loc 1DC -- no script and no exit leads there but that loss --
        and the reset at the end of the Day of Lavos, `$7E:63FA JML $00FF00` (disasm/notes/sequence_table.md sec. 16).
    Any other reboot (the pad's reset, another stage's end, one with no line at all) is named as wrong."""
    f = next((f for f, v in locs if v == '000'), None)
    if f is None:
        return None
    beaten = PORT_STDOUT.find('battle: GAME OVER (party defeated, $2A1F bit5 clear)')
    m = re.search(r'^reset: (.*?) -> C0/000E cold init at f(\d+)', PORT_STDOUT, re.M)
    if m and 0 <= beaten < m.start() and m.group(1) == 'C0/02CA BRL ->000E' and f - int(m.group(2)) in (0, 1):
        return "not graded, the port's party fell at f%d" % f
    before = [(g, v) for g, v in locs if g < f]
    lost = next((g for (g, v), (_, w) in zip(before, before[1:]) if v == '1F7' and w == '1DC'), None)
    if (m and lost is not None and m.group(1) == '7E:63FA JML 00:FF00' and f - int(m.group(2)) in (0, 1)
            and before[-1][1] == '1DC' and 'sequence: the Day of Lavos ended -> reset' in PORT_STDOUT):
        return "not graded, the port's party lost the final battle at f%d, the Day of Lavos ends at f%d" % (lost, f)
    return 'WRONG REBOOT of the port at f%d, no fall: %s' % (f, m.group(1) + ' at f' + m.group(2) if m else 'no reset line')


def port_unfinished(pics):
    """Why the port's run says nothing about the leg, or None: it was stopped or left with an error, or it made none of the
    pictures around the leg's end (the last thing a whole run does)."""
    if PORT_EXIT is None:
        return 'the port was stopped after %s s (PT_PORT_SECONDS)' % os.environ['PT_PORT_SECONDS']
    if PORT_EXIT:
        return 'the port left with exit code %d' % PORT_EXIT
    return None if pics else "the port made no picture of the leg's end"


def uncovered_reads(path):
    """The ROM pages (`C2:8000`) the port asked for and no table of ct_assets.dat covers (CT_ROMVIEW_MISSLOG, src/assets/romview.c;
    `tools/rom_census.py --viewmiss` names the callers), or the packed streams it lacks (CT_LZ_MISSLOG, src/assets/lz.c). With the ROM beside the port the bytes come from it and the leg plays
    right; a player has no ROM and gets 0 there."""
    if not os.path.exists(path):
        return []
    with open(path) as fh:
        offs = {int(line.split()[0], 16) for line in fh if line.strip()}
    return ['%02X:%04X' % (0xC0 + (o >> 16), o & 0xFFFF) for o in sorted(offs)]


def leg_pictures(legs, i):
    """{name: its entry} of the field pictures (tools/field_picture_cmp.py) this very run of the leg shows: from the leg's
    start, under the leg's own pad, on the same clock. `cmp --pictures` grades them here, so nothing plays the leg again."""
    from field_picture_cmp import PICTURES
    end, name = sum(n for _, n in legs[i]['pad']), legs[i]['name']
    return {n: d for n, d in PICTURES.items() if d.get('leg') == name and d.get('own') and not d.get('at') and not d.get('state')
            and bool(d.get('clock')) == CLOCK and d['frames'] <= end}


def oracle_pictures(start, pad, frames):
    """{frame: the cartridge's picture there}: the kept ones, and the others in one pass, each from the last one's state."""
    from field_picture_cmp import span
    got, cur, done = {}, start, 0
    keys = {f: _cart_key('picture', start, span(pad, 0, f)) for f in frames}
    for f, ck in keys.items():
        if ck and os.path.exists(ck):
            with open(ck, 'rb') as fh:
                got[f] = fh.read()
    for f in sorted(set(frames) - set(got)):
        got[f] = oracle_picture(cur, span(pad, done, f - done))
        cur, done = os.path.join(TMP, 'pictures.state'), f
        shutil.copyfile(os.path.join(TMP, 'cmp_end.state'), cur)
        _cart_put(keys[f], got[f])
    return got


def grade_pictures(legs, i, start, entries, pics):
    """The line field_picture_cmp.py prints for each picture, from the port's pictures of this run."""
    pad = legs[i]['pad']
    end = sum(n for _, n in pad)
    cart = oracle_pictures(start, pad, sorted({d['frames'] for d in entries.values()}))
    for name, d in sorted(entries.items(), key=lambda t: t[1]['frames']):
        mine = {k: pics[d['frames'] - end + k] for k in SHOTS if d['frames'] - end + k in pics}
        if 'lag' in d:
            mine = {k: p for k, p in mine.items() if k == d['lag']}
        k, px = picture_grade(cart[d['frames']], mine)
        if k is not None:                                    # (none drawn: no line, and the check runs its own command)
            print("fieldpicture: %s leg %s +%d frames of the leg's pad: %d px differ at port %+d" % (
                name, legs[i]['name'].split('_')[0], d['frames'], px, k))


def cmp_leg(legs, i, verbose, pictures=False):
    """The leg's verdict. Played first with only the pictures' own frames painted; a leg that is not SAME so is played again
    with every frame painted, and that is the one told."""
    import contextlib
    import io
    said = io.StringIO()
    with contextlib.redirect_stdout(said):
        same = cmp_leg_once(legs, i, verbose, pictures, True)
    if same is False or re.search(r'^fieldpicture: .*: [1-9]\d* px differ', said.getvalue(), re.M):
        return cmp_leg_once(legs, i, verbose, pictures, False)
    sys.stdout.write(said.getvalue())
    return same


def cmp_leg_once(legs, i, verbose, pictures, near):
    lg = legs[i]
    start = start_of(legs, i)
    if lg['oracle_only']:
        print('playthrough: %s oracle-only (%s)' % (lg['name'], lg['note']))
        return None
    need_state(start)
    os.makedirs(TMP, exist_ok=True)                          # (a cached cartridge side makes no file of its own here)
    if CLOCK:                                                # the cartridge's clock: its SPC stores, replayed (CT_APUTAPE)
        tape = os.path.join(TMP, 'aputape.txt')
        oracle_tape(start, lg['pad'], tape)
        os.environ['CT_APUTAPE'] = tape
    otl = oracle_timeline(start, lg['pad'])
    if CLOCK:                                                # ...and its lit frames: a load's black ends on the cartridge's
        load_tapes(start, lg['pad'], otl)
    missing = {v: os.path.join(TMP, v.lower() + '.txt') for v in ('CT_ROMVIEW_MISSLOG', 'CT_LZ_MISSLOG')}
    for v, path in missing.items():
        if os.path.exists(path):
            os.remove(path)
        os.environ[v] = path
    entries = leg_pictures(legs, i) if pictures else {}
    end = sum(n for _, n in lg['pad'])
    ptl, shown = port_timeline(start, lg['pad'], last_key(legs, i),
                               also=[d['frames'] - end + k for d in entries.values() for k in SHOTS], near=near)
    pics = {k: p for k, p in shown.items() if k in SHOTS}
    cut = port_unfinished(pics)
    if cut:
        print('playthrough: %s NOT FINISHED -- %s; its last change is at f%d of %d' % (
            lg['name'], cut, ptl[-1][0] if ptl else 0, sum(n for _, n in lg['pad'])))
        return False
    pages = [p for path in missing.values() for p in uncovered_reads(path)]
    if start == 'boot':
        # The power-on leg: before its first lit frame the cartridge's RAM is the power-on fill (the emulator's, not the
        # game's) until the reset's own stores -- C2/956E's wipe after the driver upload, f23 on the rule's cartridge --
        # and the screen is black; the port holds those frames black with its state already made. Graded from the first
        # picture on, on both sides (each side's values as they stand there).
        lit = next((f for f, d in otl if d['bri'] != '00'), 0)
        def from_lit(tl):
            last = None
            for f, d in tl:
                if f > lit:
                    break
                last = d
            return ([(lit, last)] if last else []) + [(f, d) for f, d in tl if f > lit]
        otl, ptl = from_lit(otl), from_lit(ptl)
    o, p = chains(otl), chains(ptl)
    k, npx = picture_grade(oracle_picture(start, lg['pad'], cache=True), pics)
    fell = None if '000' in [v for _, v in o['loc']] else port_reboot(p['loc'])
    same = all([v for _, v in o[k2]] == [v for _, v in p[k2]] for k2 in o) and npx == 0 and not pages
    if pages:
        print('playthrough: %s reads the ROM where ct_assets.dat has no table: %s' % (lg['name'], ' '.join(pages)))
    if CLOCK:
        m = re.search(r'^aputape: MISMATCH.*$', PORT_STDERR, re.M)
        print("playthrough: %s on the cartridge's clock%s" % (lg['name'], ' -- ' + m.group(0) if m else ''))
    print('playthrough: %s %s -- locs %s | story %s | party %s | gold %s | hp %s (%d) | ctrl %d | end picture %s' % (
        lg['name'], 'SAME' if same else 'DIFFERENT', fmt(o, 'loc'), fmt(o, 'story'), fmt(o, 'party'),
        le(o['gold'][-1][1]), le(o['hp'][-1][1]), len(o['hp']), len(o['ctrl']),
        fell if fell else
        '%d px at port %+d' % (npx, k) if k is not None else 'none'))
    if not same or verbose:
        for k2 in o:
            print('  %-5s cartridge %s' % (k2, ' '.join('%s@%d' % (v, f) for f, v in o[k2])))
            print('  %-5s port      %s' % (k2, ' '.join('%s@%d' % (v, f) for f, v in p[k2])))
    if entries:
        grade_pictures(legs, i, start, entries, shown)
    return same


# ------------------------------------------------------------------------------------------------------------- commands
def cmp_many(names, one, jobs, size=lambda k: 0):
    """Several legs graded by one(k) -> (stdout, exit code, stderr) of `cmp <names[k]>`, printed in order; the largest
    size(k) starts first. Returns [True SAME / False / None not a graded leg (oracle-only)]. A leg whose run stopped before its verdict (its start state is not there,
    ct.exe failed) is NOT GRADED: it counts among the legs and not among the SAME ones, so the check over them FAILs and
    the others' verdicts stay in sight. Only when every leg stopped for want of a state is the whole run a SKIP."""
    from concurrent.futures import ThreadPoolExecutor
    res, why = [], []
    with ThreadPoolExecutor(jobs) as ex:
        runs = {k: ex.submit(one, k) for k in sorted(range(len(names)), key=lambda k: -size(k))}
        for k, name in enumerate(names):
            out, rc, err = runs[k].result()
            m = re.search(r'^playthrough: (\d+)/(\d+) legs SAME$', out, re.M)
            sys.stdout.write(out[:m.start()] if m else out); sys.stdout.flush()
            if m and not rc:
                res.append(None if m.group(2) == '0' else m.group(1) == '1')
                continue
            last = (err.strip().splitlines() or ['no output'])[-1]
            why.append(last)
            print('playthrough: NOT GRADED %s -- %s' % (name, last[:-len(': SKIP')] if last.endswith(': SKIP') else last))
            sys.stderr.write('playthrough: cmp %s stopped (exit code %d):\n%s\n' % (
                name, rc, '\n'.join('  ' + l for l in err.strip().splitlines()[-12:])))
            res.append(False)
            sys.stdout.flush()
    if why and len(why) == len(names) and all(w.startswith('route state ') and w.endswith(': SKIP') for w in why):
        sys.exit(why[0])
    return res


def main():
    global TMP
    sys.stdout.reconfigure(line_buffering=True)      # a watched run shows each line as it is made
    a = sys.argv[1:]
    if not a:
        sys.exit(__doc__)
    if a[0] == 'key-selftest':
        sys.exit(key_selftest())
    legs = route()
    if a[0] == 'try':
        i = find(legs, a[1])
        if i > 0:
            ensure_states(legs, i - 1)
        pad = expand(a[2])
        start = start_of(legs, i)
        out = os.path.join(TMP, 'try.state')
        oracle_play(start, pad, out, png=os.path.join(TMP, 'try.png'))
        for k, v in chains(oracle_timeline(start, pad)).items():
            print('%-5s %s' % (k, ' '.join('%s@%d' % (x, f) for f, x in v)))
        print('try: %d frames from %s -> %s (picture build/_playthrough/try.png)' % (sum(n for _, n in pad), start, out))
    elif a[0] == 'keys':
        sys.exit(keys_report(legs, '--migrate' in a))
    elif a[0] == 'route':
        # route <leg> "<prefix pad>" <tile x> <tile y> [--exit] [--max N]: the prefix from the leg's start, then route_walk.
        i = find(legs, a[1])
        if i > 0:
            ensure_states(legs, i - 1)
        pad = expand(a[2]) or [(0, 1)]
        cur = os.path.join(TMP, 'route.state')
        oracle_play(start_of(legs, i), pad, cur)
        pad = route_walk(cur, pad, int(a[3]), int(a[4]), '--exit' in a,
                         int(a[a.index('--max') + 1]) if '--max' in a else 300)
        print('pad: %s' % compact(pad))
    elif a[0] == 'scene':
        # scene <leg> "<prefix pad>" [--max N]: the prefix from the leg's start, then the scene played by its boxes
        # (scene_play) until the player has control again; prints the whole pad.
        i = find(legs, a[1])
        if i > 0:
            ensure_states(legs, i - 1)
        pad = expand(a[2]) or [(0, 1)]
        cur = os.path.join(TMP, 'scene.state')
        oracle_play(start_of(legs, i), pad, cur)
        pad = scene_play(cur, pad, int(a[a.index('--max') + 1]) if '--max' in a else 30000)
        print('pad: %s' % compact(pad))
        print('scene: %d frames, end state %s' % (sum(n for _, n in pad), cur))
    elif a[0] == 'goto':
        # goto <state> <tile x> <tile y> <out.state> [--exit] [--max N]: route_walk from any state (authoring between
        # stretches); writes the end state, prints the stretch's pad.
        shutil.copyfile(a[1], a[4])
        pad = route_walk(a[4], [], int(a[2]), int(a[3]), '--exit' in a,
                         int(a[a.index('--max') + 1]) if '--max' in a else 300)
        print('pad: %s' % compact(pad))
    elif a[0] == 'walk':
        # walk <leg> "<prefix pad>" <tx> <ty> [--exit] [--lead=HEX]: the prefix from the leg's start, then tools/walkto.py
        # (the oracle's own collision, A* order) to the pixel or through the exit box; prints the whole pad.
        i = find(legs, a[1])
        if i > 0:
            ensure_states(legs, i - 1)
        pre = expand(a[2])
        tmp = os.path.join(TMP, 'walk_pre.state')
        oracle_play(start_of(legs, i), pre or [(0, 1)], tmp)
        extra = [x for x in a[5:] if x.startswith('--')]
        if not any(x.startswith('--lead') for x in extra) and '--ow' not in extra:
            rd = subprocess.run([CT, '--read', '7E0197+1', '--from', tmp], cwd=ROOT, env=RULE, capture_output=True,
                                text=True).stdout
            m = re.search(r'\] = ([0-9A-F]{2})', rd)
            if m:
                extra.append('--lead=' + m.group(1))        # $0197: the lead's object offset
        r = subprocess.run([sys.executable, os.path.join(ROOT, 'tools', 'walkto.py'), tmp, a[3], a[4],
                            os.path.join(TMP, 'walk_end.state'), '400', '--astar'] + extra, cwd=ROOT,
                           capture_output=True, text=True)
        print(r.stdout.strip().splitlines()[-3:] and '\n'.join(r.stdout.strip().splitlines()[-3:]))
        m = re.search(r'script: (\S+)', r.stdout)
        if m:
            print('pad: %s' % ','.join(filter(None, [btnscript(pre or [(0, 1)]), m.group(1)])))
    elif a[0] == 'diff':
        # diff <leg>: build/_playthrough/<leg>_diff.png -- the cartridge's last frame, the port's closest, the pixels apart
        i = find(legs, a[1])
        if i > 0:
            ensure_states(legs, i - 1)
        start = start_of(legs, i)
        if CLOCK:                                            # (diff <leg> --clock: the port on the cartridge's clock, as cmp)
            os.makedirs(TMP, exist_ok=True)
            tape = os.path.join(TMP, 'aputape.txt')
            oracle_tape(start, legs[i]['pad'], tape)
            os.environ['CT_APUTAPE'] = tape
            load_tapes(start, legs[i]['pad'], oracle_timeline(start, legs[i]['pad']))
        _, pics = port_timeline(start, legs[i]['pad'], last_key(legs, i))
        c = oracle_picture(start, legs[i]['pad'])
        k, n = picture_grade(c, pics)
        p = pics[k]
        rows = []
        for y in range(224):
            row = bytearray(b'\0')
            cr, pr = c[y * 768:(y + 1) * 768], p[y * 768:(y + 1) * 768]
            dr = bytearray()
            for x in range(0, 768, 3):
                dr += b'\xff\x00\x00' if cr[x:x + 3] != pr[x:x + 3] else bytes(v // 3 for v in cr[x:x + 3])
            row += cr + pr + dr
            rows.append(bytes(row))
        import zlib

        def chunk(t, d):
            return struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d) & 0xffffffff)
        out = os.path.join(TMP, '%s_diff.png' % legs[i]['name'])
        open(out, 'wb').write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', 768, 224, 8, 2, 0, 0, 0))
                              + chunk(b'IDAT', zlib.compress(b''.join(rows))) + chunk(b'IEND', b''))
        print('diff: %s %d px at port %+d -> %s' % (legs[i]['name'], n, k, out))
    elif a[0] == 'play':
        todo = range(len(legs)) if a[1] == 'all' else [find(legs, a[1])]
        for i in todo:
            lg = legs[i]
            ok = oracle_play(start_of(legs, i), lg['pad'], state_of(lg['name']),
                             png=os.path.join(STATES, lg['name'] + '.png'))
            if ok:
                open(state_of(lg['name']) + '.key', 'w').write(key_of(legs, i))
            print('play: %s %d frames -> %s' % (lg['name'], lg['frames'], 'ok' if ok else 'NO STATE'))
            if not ok:
                sys.exit(1)
    elif a[0] == 'cmp':
        if not os.environ.get('PT_TMP'):
            # Each compare its own scratch (the tape, the port's dumps): two checks of the suite run at once, and a branch's
            # check read the tape another leg's check had just written (`aputape: MISMATCH at store 0`, 2026-12-17); the two
            # whole-route checks shared their children's `j<i>` the same way.
            TMP = os.path.join(TMP, 'cmp_%s%s' % (hashlib.sha1(a[1].encode()).hexdigest()[:10], '_clock' if CLOCK else ''))
        todo = range(len(legs)) if a[1] == 'all' else [find(legs, n) for n in a[1].split(',')]   # (a leg, or a,b,c)
        ensure_states(legs, max(todo) - 1) if max(todo) > 0 else None
        jobs = [int(x[2:] or os.cpu_count() or 1) for x in a if x.startswith('-j')]
        if jobs and jobs[0] > 1 and len(todo) > 1:
            # -jN: the legs graded N at a time, each its own `cmp <leg>` with its own scratch (PT_TMP), printed in route
            # order. The start states are made above, once; a child finds them keyed and current. The longest legs start first:
            # one begun near the end would run on alone.
            def one(k):
                env = dict(os.environ, PT_TMP=os.path.join(TMP, 'j%d' % todo[k]), PT_CLOCK='1' if CLOCK else '0')
                os.makedirs(env['PT_TMP'], exist_ok=True)
                r = subprocess.run([sys.executable, os.path.abspath(__file__), 'cmp', legs[todo[k]]['name']] +
                                   [x for x in ('-v', '--pictures') if x in a], cwd=ROOT, env=env, capture_output=True,
                                   text=True, errors='replace')
                return r.stdout, r.returncode, r.stderr
            res = cmp_many([legs[i]['name'] for i in todo], one, jobs[0],
                           size=lambda k: sum(n for _, n in legs[todo[k]]['pad']))
        elif len(todo) > 1:
            def one(k):                                   # in this process, one after the other; a leg that stops stops alone
                try:
                    r = cmp_leg(legs, todo[k], '-v' in a, '--pictures' in a)
                except SystemExit as e:
                    return '', 1, str(e.code)
                return 'playthrough: %d/%d legs SAME\n' % (bool(r), r is not None), 0, ''
            res = cmp_many([legs[i]['name'] for i in todo], one, 1)
        else:
            res = [cmp_leg(legs, i, '-v' in a, '--pictures' in a) for i in todo]
        graded = [r for r in res if r is not None]
        print('playthrough: %d/%d legs SAME' % (sum(graded), len(graded)))
    else:
        sys.exit(__doc__)


if __name__ == '__main__':
    main()
