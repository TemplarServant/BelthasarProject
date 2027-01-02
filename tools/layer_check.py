#!/usr/bin/env python3
r"""The engine's layers and its coupling to the SNES, as a ratchet (docs/DECOUPLING_PLAN.md, phase P0).

    python tools/layer_check.py [--list] [--update]

Every source file under src/ (and src/sound/) belongs to one LAYER of the plan's target:

    core      the game's logic and state (event VM, movers, collision, battle, menus, overworld, the $C3 stages' logic)
    data      the assets, the table pack, the ROM view, the LZ decoder
    render    what draws: the compositors and the lowering the reference backend will own (OAM, HDMA, the bake)
    audio     the sound command's backend (the driver upload, the SPC in C)
    mod       the options beyond the cartridge (widescreen data, frames between, the art past the edge)
    platform  window, presenter, settings, overlay, launcher, OS integration
    host      Belthasar's glue (field*.c): today's frame loop, to be split by the plan's phases
    verify    the oracle harness, the shadow, the references; the only layer allowed to speak WRAM by address
    snes      the vendored LakeSnes headers (snes/*.h): the oracle's machine

A file's layer is the table below; a header is its source's (or the table's). Two measures are taken:

  RULES   -- an #include that crosses the plan's dependency rules:
             core      may include core and data only;
             data      may include data only;
             audio     may include audio, core and data;
             render    may not include platform, host or verify;
             nothing outside verify may include snes: the released program has neither (CT_REFERENCE, CMakeLists.txt).
  OFFSETS -- the WRAM addresses written as numbers, per file, outside the verify and snes layers and the tests and
             measurements that live in the host (TESTS), in four forms:
             index     a number as a term of an index: `[0x1D2A]`, `[i + 0x2980]`, `[(0x5E4B + b) & 0xFFFF]`;
             bank      a literal with a WRAM bank anywhere: `r8(sc->mem, 0x7E1800 + i)`, `lw16(w, 0x7F6001, v)`, a
                       table of 0x7E.... addresses;
             accessor  a number as the address argument of a function or macro that indexes WRAM by it: `rd16(s,
                       0xAAFC)`, `ram8(m, 0x1C00 + x)`, `SB(0xB03A + y)`, `WRAM_AT(0x0F00)`. The accessors are read
                       from the sources (a definition of a line or two that indexes a WRAM pointer by its parameter,
                       or hands it to one that does), so a new one is counted without a change here;
             pointer   a WRAM pointer plus a number, wherever it stands in the sum: `memcpy(v, s + 0xB400, n)`,
                       `obW(ram + 0x1B5B + i)`, `s + (odd ? 0xB400 : 0xB600)`, `ram + ((0x0283 + o) & 0xFFFF)`.
             One place counts once. A named constant (an enum in a *_ram.h, as src/core/battle/battle_ram.h does) does not count,
             nor does a number added to one (`BR_CGRAM_LIVE + 0x100`): naming the byte is phase P1's work.
             An address made with `|` (`D | 0x0386`) is a sum. The bank form lets a name's own definition through, which
             is an enumerator or a #define: an assignment to a variable counts.
             Out on purpose: an array's declared size; bank $7F's base (0x10000 in the flat image, 0x7F0000 on the
             bus) and the bus decoder's bounds; masks, shifts and factors; what is read through
             a pointer whose name says it is not WRAM (NOT_WRAM: the cartridge, SRAM, VRAM, CGRAM, a file's image), and
             the last two forms over src/sound/, whose memory is the sound CPU's; numbers under 0x100 (a direct-page byte and a field of a record look the same);
             a number that reaches the access through a variable or a table of 16-bit words, and one handed to a longer
             routine (CtSeqScript(w, 0x0A00, ..)): nothing in the text says it is an address. Not seen either: a sum on
             a pointer whose name says nothing (VAGUE: `p + 0x1D00`), a pointer reached through an array or a call
             (`q[i] + 0x1D00`, `CtSceneMem7E(vm) + 0x1D00`), and a direct page added in a macro (`DP(0x15)`).

  HIDDEN  -- three counts the offsets above do not see, over the same files and not over src/sound/:
             beside    a name plus a number, `BR_CHAR_SHEET + 0x29`: a byte named by its neighbour. Most are the high
                       byte of a word (`+ 1`) or a field of a record, which a view says by name (src/core/state/). A
                       number that is multiplied is a stride and does not count; a *_ram.h's own text does not.
             bank      the same in the second bank or in the fight's copy of a room: `B7_IMAGE(B7_HDMA_TM) + 1`.
             low       a number under 0x100 as the index of a pointer to bytes: a byte of the low page, `s[0x7C]`, or a
                       record's field, `sheet[0x29]`. Through a pointer that is not the image's by its name (IMAGE) only
                       a number in hex counts: `op[2]`, `out[1]` are a script's operand and an answer, no state.

All are ratchets against tools/layer_baseline.json: no file may cross more rules or write more raw offsets or hidden ones than
its baseline, and every source must be in the table (a new file says what layer it is). --update lowers the baseline to
today's counts (it never raises one; with no baseline file it writes the first). Prints

    layer-check: <n> files: core a, data b, ...
    layer-check: rule crossings <c> (baseline <C>), raw WRAM offsets <r> (baseline <R>)
    layer-check: raw offsets by form: index i, bank b, accessor a, pointer p
    layer-check: hidden by a name or a low number: beside a name b (baseline B), in the second bank s (baseline S), low l (baseline L)
    layer-check: ratchet OK            (or one FAIL line per file that went up, and "layer-check: ratchet FAIL")
"""
import json
import os
import re
import sys

import src_tree

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BASELINE = os.path.join(ROOT, 'tools', 'layer_baseline.json')

# The layer of each source is its folder (docs/ARCHITECTURE.md "The folders").
FOLDERS = {'core': 'core', 'assets': 'data', 'tables': 'data', 'render': 'render', 'audio': 'audio', 'sound': 'audio',
           'mods': 'mod', 'art': 'mod', 'platform': 'platform', 'app': 'host', 'verify': 'verify'}
# The ones whose folder does not say it: the three the generated files name by their place (src/data_revision.h,
# src/datapack.h, src/seq_xlat.h: tools/gen/, whose text the player's data is stamped with).
BY_NAME = {'data_revision': 'data', 'datapack': 'data', 'seq_xlat': 'verify'}
BARE = ('tables', 'sound', 'art')     # included by their path from src/; a source of any other folder by its bare name
SNES = {'snes', 'ppu', 'apu', 'cpu', 'dma', 'cart', 'spc', 'dsp', 'statehandler'}
SYSTEM_OK = None   # system headers (<...> and names with no source here) are not layered

ALLOWED = {
    'core': {'core', 'data'},
    'data': {'data'},
    'audio': {'audio', 'core', 'data'},
    'render': {'render', 'core', 'data', 'mod', 'audio'},
    'mod': {'mod', 'render', 'core', 'data', 'platform'},
    'platform': {'platform', 'core', 'data', 'render', 'mod', 'audio'},
    'host': {'host', 'core', 'data', 'render', 'mod', 'platform', 'audio'},
    'verify': None,   # anything
}

# The crossings that stay, each with its reason (docs/DECOUPLING_PLAN.md, "What stays"). Any other fails, in the baseline or not.
ACCEPTED = {}

# The files that only draw: every render file and these of the host's. None may name the running game's state; what they draw
# from is handed to them (frame.h's parts, field_fight.h's copy).
DRAWERS = {'battle_hd', 'field_bcompose', 'field_bpieces_oam', 'field_bpieces_cmp', 'field_hd', 'field_maphd'}
LIVE = re.compile(r'\b(?:CtSceneMem7E|fieldWram|liveHost|g_ram)\b')

# The forms of a raw WRAM offset (the module's text says what each one is and what stays out). A literal's own value is
# never judged beyond its size: the check cannot know what a number means, only that a number stands where a name should.
BANK = re.compile(r'(?<![\w.])0x7[EF](?!0000)[0-9A-Fa-f]{4}[uUlL]*(?!\w)')
ENUMERATOR = re.compile(r'\b[A-Za-z_]\w*\s*=\s*$')          # `NAME = 0x7E1B00`, inside an enum's braces only
DEFINE = re.compile(r'#\s*define\s+\w+\s+\(?\s*$')          # `#define NAME 0x7F0200u`
LOW = re.compile(r'(?<![\w.])0x[0-9A-Fa-f]{3,5}[uUlL]*(?!\w)')
CALL = re.compile(r'\b([A-Za-z_]\w*)\s*\(')
BYTE = r'(?:uint8_t|unsigned\s+char)'
PTR_DECL = re.compile(r'\b' + BYTE + r'\s*\*\s*(?:const\s+|restrict\s+)?([A-Za-z_]\w*)')
NOT_CALLS = {'if', 'while', 'for', 'switch', 'return', 'sizeof', 'defined'}
# Bytes that are not WRAM: the cartridge, the video and sound memories, a file's image, a buffer of pixels. An access
# through one of these names is not counted by the two forms that read the pointer (a pointer's sum, an accessor).
NOT_WRAM = re.compile(r'rom|vram|vr$|cgram|oam|aram|sram|srm|^sr$|img|image|file|bmp|pix|^px$|^rgb|spc|dsp|^buf|^out|^dst$|^src$|^tiles?|chr|pal$|^b$|^p$|^base$', re.I)
# ...of those, the names that say nothing of the bytes behind them: a helper that calls its parameter so is an accessor all
# the same, and what counts is the pointer each call hands it.
VAGUE = re.compile(r'^(?:b|p|src|dst|base|buf)$', re.I)
NAME = re.compile(r'\b(?:[BFMSW]R|FV|B7|OWOBJ|TMP|SW|CT)_[A-Z0-9_]+\b')   # a byte's name: NAME + 0x100 is a place inside a named thing
SHORT_BODY = 260   # an accessor is a function or macro of a line or two; a routine that takes an address is not one


FORMS = ('index', 'bank', 'accessor', 'pointer')


# Sources of another layer that only test or measure: their includes follow that layer's rules, their raw offsets are not
# the game's and are not counted, like the verify layer's.
TESTS = ('field_tests',)


def strip_strings(src):
    return re.sub(r'"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])+\'', lambda m: '"' + ' ' * (len(m.group(0)) - 2) + '"', src)


def closing(src, i):
    """The index of the bracket that closes src[i], or -1."""
    pairs = {'(': ')', '[': ']', '{': '}'}
    stack = []
    for j in range(i, len(src)):
        c = src[j]
        if c in pairs:
            stack.append(pairs[c])
        elif stack and c == stack[-1]:
            stack.pop()
            if not stack:
                return j
        elif c in ')]}':
            return -1
    return -1


def arguments(text):
    """The top-level comma-separated parts of a call's arguments."""
    out, depth, cur = [], 0, ''
    for c in text:
        if c in '([{':
            depth += 1
        elif c in ')]}':
            depth -= 1
        if c == ',' and depth == 0:
            out.append(cur)
            cur = ''
        else:
            cur += c
    return out + [cur]


def address_literal(expr):
    """Whether a low literal is a term of the address `expr`: alone or added, not a mask, a shift, a factor or a modulus."""
    flat = expr
    while re.search(r'\[[^\[\]]*\]', flat):
        flat = re.sub(r'\[[^\[\]]*\]', '', flat)   # a name inside an inner index names the inner byte only
    if NAME.search(flat):
        return False
    for m in LOW.finditer(expr):
        if int(m.group(0).rstrip('uUlL'), 16) in (0x10000, 0x20000):
            continue   # bank $7F's base in the flat image, as 0x7F0000 is on the bus; the image's size
        before, after = expr[:m.start()].rstrip(), expr[m.end():].lstrip()
        if re.search(r'(?:[&^%*/<>=!-]|\|\||\w\[)$', before) or re.match(r'[*%/]|<<|>>|[<>=!]=|&&|\|\|', after):
            continue
        if expr.count('[', 0, m.start()) > expr.count(']', 0, m.start()):
            continue   # inside an inner index: that index is its own access
        if any(n in NOT_CALLS or n not in CASTS for n in enclosing_calls(expr, m.start())):
            continue   # another call's argument
        return True
    return False


NOT_ACCESSORS = {'c2W', 'CtWorldHasObjClass'}   # an address in the cartridge's bank $C2; a class's number, not an address
CASTS = {'WRAM_AT', 'B7_IMAGE', 'FIELD_COPY'}   # the by-name wrappers: a number handed to one is still a number


def enclosing_calls(expr, pos):
    out = []
    for m in CALL.finditer(expr, 0, pos):
        end = closing(expr, m.end() - 1)
        if end < 0 or end > pos:
            out.append(m.group(1))
    return out


def definitions(src):
    """(name, parameters, body, is_static) of every short function or macro written in src."""
    out = []
    for m in re.finditer(r'^[ \t]*#[ \t]*define[ \t]+(\w+)\(([^)\n]*)\)((?:[^\n\\]|\\\n|\\)*)', src, flags=re.M):
        out.append((m.group(1), m.group(2), m.group(3), True))
    for m in re.finditer(r'^((?:static\s+|inline\s+|extern\s+)*)(?:const\s+)?\w[\w \t]*[\s*]+(\w+)\(([^;{}()]*)\)\s*\{', src, flags=re.M):
        end = closing(src, m.end() - 1)
        if end > 0 and end - m.end() <= SHORT_BODY:
            out.append((m.group(2), m.group(3), src[m.end():end], 'static' in m.group(1)))
    return out


def not_wram(name, vague_ok=False):
    return bool(NOT_WRAM.search(name)) and not (vague_ok and VAGUE.match(name))


def pointed(expr):
    """The name of the pointer an argument or an indexed expression reads through: `h->mem`, `(a->rom + 4)` -> mem, rom."""
    m = re.match(r'[\s(&*]*(?:\([^()]*\*\s*\)\s*)?((?:[A-Za-z_]\w*(?:->|\.))*)([A-Za-z_]\w*)', expr)
    return m.group(2) if m else ''


def pointers(src):
    return {n for n in PTR_DECL.findall(src) if not NOT_WRAM.search(n)}


def accessors_of(defs, known, ptrs, written):
    """{name: (the positions of its address arguments, that of its WRAM pointer or -1)}: the functions and macros that index WRAM bytes by a parameter,
    or hand the parameter to one that does. `written` are the pointers declared anywhere in the file: a macro reads the
    one in scope where it is used."""
    found = {}
    for name, params, body, _ in defs:
        names = [(re.findall(r'\w+', re.sub(r'\[[^\]]*\]', '', p)) or [''])[-1] for p in params.split(',')]
        own = {n for p, n in zip(params.split(','), names) if re.search(BYTE + r'\s*\*', p) and not not_wram(n, True)}
        macro_ptr = {n for n in names if n and re.search(r'\(?\b%s\b\)?\s*\[' % n, body)} if not re.search(r'\w+\s+\w', params) else set()
        if not re.search(r'\w+\s+\w', params):
            macro_ptr |= written
        hit = []
        if name in NOT_ACCESSORS or re.search('rom', name + body, re.I):
            continue   # it reads the cartridge
        for i, n in enumerate(names):
            if not n or n in own or re.search(r'\*', params.split(',')[i]):
                continue
            word = r'(?<![\w.>])%s(?!\w)' % re.escape(n)
            ok = False
            for ix in re.finditer(r'([A-Za-z_][\w>.-]*)\)?\s*\[', body):
                ptr = re.split(r'->|\.', ix.group(1))[-1]
                end = closing(body, ix.end() - 1)
                if end > 0 and re.search(word, body[ix.end():end]) and not not_wram(ptr, ptr in own) \
                        and (ptr in own or ptr in ptrs or ptr in macro_ptr):
                    ok = True
            for c in CALL.finditer(body):
                for pos in known.get(c.group(1), ((), -1))[0]:
                    end = closing(body, c.end() - 1)
                    args = arguments(body[c.end():end]) if end > 0 else []
                    if pos < len(args) and re.search(word, args[pos]):
                        ok = True
            for q in own | (ptrs & set(re.findall(r'\w+', body))):
                if re.search(r'(?<![\w])%s\)?\s*\+[^;,]*%s' % (re.escape(q), word), body):
                    ok = True
            if ok:
                hit.append(i)
        if hit:
            found[name] = (tuple(hit), next((i for i, n in enumerate(names) if n in own), -1))
    return found


def accessor_table(texts):
    """({path: its accessors}, the accessors every file sees), from the sources' stripped texts."""
    defs = {p: definitions(t) for p, t in texts.items()}
    members = set()
    for p, t in texts.items():
        for st in re.finditer(r'\bstruct\b[^;{()]*\{', t):
            end = closing(t, st.end() - 1)
            members |= pointers(t[st.end():end]) if end > 0 else set()
            members |= {n for n in re.findall(r'\b' + BYTE + r'\s+(\w+)\s*\[\s*0x(?:10000|20000)\s*\]', t[st.end():end]) if not NOT_WRAM.search(n)}
    ptrs = {}
    for p, t in texts.items():
        ptrs[p] = members | {n for n in re.findall(r'^(?:static\s+|extern\s+)*' + BYTE + r'\s*\*?\s*(\w+)\s*(?:\[|=|;)', t, flags=re.M) if not NOT_WRAM.search(n)}
    written = {p: pointers(t) for p, t in texts.items()}
    shared = {}
    local = {p: {} for p in texts}
    while True:
        before = (dict(shared), {p: dict(v) for p, v in local.items()})
        for p in texts:
            known = dict(shared)
            known.update({d[0]: ((), -1) for d in defs[p]})      # a file's own definition hides the shared one
            known.update(local[p])
            got = accessors_of(defs[p], known, ptrs[p], written[p])
            local[p] = got
            for name, _, _, static in defs[p]:
                if name in got and (p.endswith('.h') or not static):
                    shared[name] = got[name]
        if before == (shared, local):
            return {p: (local[p], {d[0] for d in defs[p]}) for p in texts}, shared, members


def raw_offsets(src, local=None, own_names=(), shared=None, members=()):
    """{form: [positions]} of the raw WRAM offsets in a stripped source text."""
    out = {f: [] for f in FORMS}
    seen = set()
    calls = {n: p for n, p in (shared or {}).items() if n not in own_names}
    calls.update(local or {})

    def add(form, at):
        if at not in seen:
            seen.add(at)
            out[form].append(at)

    # [0x1D2A], [0x2980 + i], [i + 0x2980], [(0x1801 + y) & 0xFFFF]; an array's declared size is not an index
    for m in re.finditer(r'\[', src):
        line = src[src.rfind('\n', 0, m.start()) + 1:m.start()]
        end = closing(src, m.start())
        if end < 0:
            continue
        inner = src[m.end():end]
        if not address_literal(inner):
            continue
        who = re.search(r'([A-Za-z_]\w*)\s*$', line)
        if who and not_wram(who.group(1), True):
            continue
        if re.search(r'(?:^|[;{(,]|\bstatic\b|\bconst\b)\s*(?:(?:static|const|unsigned|struct|extern)\s+)*(?:u?int\d*_t|char|int|short|long|float|double|unsigned|size_t|[A-Z]\w+)\s+\**[^;=()]*$', line) \
                and '=' not in re.split(r'[;{]', line)[-1]:
            continue
        add('index', m.start())
    # r8(m, 0x7E1B00 + x), lw16(w, 0x7F6001, v), a table of 0x7E.... addresses: every literal with a WRAM bank
    enums = [(m.end(), closing(src, m.end() - 1)) for m in re.finditer(r'\benum\b[^;{()]*\{', src)]
    for m in BANK.finditer(src):
        before = src[max(0, m.start() - 120):m.start()]
        if DEFINE.search(before) or (ENUMERATOR.search(before) and any(a <= m.start() < b for a, b in enums)) or re.search(r'(?:[<>]=?|-)\s*$', before):
            continue   # a name's own definition; the bounds of the bus decoder (ct_vm_priv.h r8 / w8)
        add('bank', m.start())
    # rd16(s, 0xAAFC), ram8(m, 0x1C00 + x), SB(0xB03A + y), WRAM_AT(0x0F00): the address argument of an accessor
    for m in CALL.finditer(src):
        pos, at_ptr = calls.get(m.group(1), ((), -1))
        if m.group(1) in CASTS:
            pos, at_ptr = (0,), -1
        if not pos:
            continue
        end = closing(src, m.end() - 1)
        if end < 0 or re.match(r'\s*\{', src[end + 1:end + 8]) or re.search(r'#\s*define\s+$', src[max(0, m.start() - 40):m.start()]):
            continue
        args = arguments(src[m.end():end])
        if 0 <= at_ptr < len(args) and not_wram(pointed(args[at_ptr])):
            continue   # the cartridge's bytes, or the picture's, through the same helper
        for i in pos:
            if i < len(args) and address_literal(args[i]):
                add('accessor', m.start())
                break
    # memcpy(v, s + 0xB400, n), obW(ram + 0x1B5B + i): a WRAM pointer plus a number
    for fn, at in functions(src):
        names = pointers(fn) | set(members)
        for m in re.finditer(r'(?:\b[A-Za-z_]\w*(?:->|\.))*\b([A-Za-z_]\w*)\s*\+(?![+=])', fn):
            whole = fn[m.start():m.end()] + summands(fn, m.end())
            if not address_literal(whole):
                continue
            if m.group(1) not in names or (m.group(1) in members and '->' not in whole and '.' not in whole and m.group(1) not in pointers(fn)):
                continue
            add('pointer', at + m.start(1))
    return out


# Of the names a byte has, the ones of the *_ram.h headers and field_vm.h (NAME also takes constants: CT_, SW_).
RAM_NAME, PLUS = r'(?:[BFMSW]R|FV|B7|OWOBJ|TMP)_[A-Z0-9_]+', r'\s*\+\s*(?:0x[0-9A-Fa-f]+|\d+)[uU]?\b(?!\s*(?:[*]|<<))'
BESIDE = re.compile(r'\b' + RAM_NAME + PLUS)
SECOND = re.compile(r'\b(?:B7_IMAGE|FIELD_COPY)\(\s*' + RAM_NAME + r'\s*\)' + PLUS)
LOW_TERM = re.compile(r'(?:^|\+)\s*(0x[0-9A-Fa-f]{1,2}|\d{1,2})[uU]?\s*(?=$|\+)')
IMAGE = re.compile(r'^(?:s|m|w|mem|ram|wram|dp)$')


def hidden_offsets(src, members=()):
    """{'beside': how many, 'bank': how many, 'low': how many} of a stripped source text."""
    low = 0
    for fn, _ in functions(src):
        names = pointers(fn) | set(members)
        for m in re.finditer(r'\b([A-Za-z_]\w*)\s*\[', fn):
            end = closing(fn, m.end() - 1)
            if m.group(1) not in names or end < 0 or not_wram(m.group(1)):
                continue
            flat = fn[m.end():end]
            while re.search(r'\[[^\[\]]*\]', flat):
                flat = re.sub(r'\[[^\[\]]*\]', '', flat)
            terms = LOW_TERM.findall(re.sub(r'\([^()]*\)', '()', flat))
            low += not NAME.search(flat) and any(IMAGE.match(m.group(1)) or n.startswith('0x') for n in terms)
    return {'beside': len(BESIDE.findall(src)), 'bank': len(SECOND.findall(src)), 'low': low}


def summands(src, i):
    """The rest of a sum that starts at src[i]: up to the bracket, the comma or the operator that ends it."""
    start = i
    while i < len(src):
        if src[i] in '([':
            i = closing(src, i)
            if i < 0:
                return ''
        elif src[i] in ')],;?:={}<>!&|^':
            break
        i += 1
    return src[start:i]


def functions(src):
    """(text, start) of the source cut at every top-level closing brace: a pointer's name is read inside its function."""
    out, i, start = [], 0, 0
    for m in re.finditer(r'^\}[^\n]*\n?', src, flags=re.M):
        out.append((src[start:m.end()], start))
        start = m.end()
    out.append((src[start:], start))
    return out


def strip_comments(src):
    src = re.sub(r'/\*.*?\*/', lambda m: '\n' * m.group(0).count('\n'), src, flags=re.S)
    return re.sub(r'//[^\n]*', '', src)


def layer_of(key):
    if not _LAYER:
        for p in sources() + [os.path.join(ROOT, *f.split('/')) for f in src_tree.files(ROOT, ('.h',)) if f.startswith('src/tables/')]:
            k, rel = key_of(p), os.path.relpath(p, os.path.join(ROOT, 'src')).replace(os.sep, '/')
            lay = BY_NAME.get(k) or (FOLDERS.get(rel.split('/')[0]) if '/' in rel else None)
            if _LAYER.setdefault(k, lay) != lay:
                sys.exit('layer-check: two sources called %s in folders of two layers' % k)
    return _LAYER.get(key)


_LAYER = {}


def sources():
    return sorted(os.path.join(ROOT, *f.split('/')) for f in src_tree.files(ROOT, ('.c', '.h', '.cpp', '.m'), src_tree.GENERATED + ('tables',)))


def key_of(path):
    rel = os.path.relpath(path, os.path.join(ROOT, 'src')).replace(os.sep, '/')
    k = os.path.splitext(rel)[0]
    return k if k.split('/')[0] in BARE else k.split('/')[-1]


def include_key(inc, from_key):
    base = os.path.splitext(inc)[0]
    if base in SNES:
        return 'snes', base
    if base.startswith('tables/') or base.startswith('sound/') or base.startswith('art/'):
        return layer_of(base), base
    if from_key.startswith('sound/') and layer_of('sound/' + base):
        return layer_of('sound/' + base), 'sound/' + base
    return layer_of(base), base


def measure():
    files, unclassified, cross, raw, forms = {}, [], {}, {}, dict.fromkeys(FORMS, 0)
    hidden = {'beside': {}, 'bank': {}, 'low': {}}
    texts = {p: strip_comments(open(p, encoding='utf-8', errors='replace').read()) for p in sources()}
    game = {p: strip_strings(t) for p, t in texts.items() if layer_of(key_of(p)) not in ('verify', None) and key_of(p) not in TESTS}
    local, shared, members = accessor_table({p: t for p, t in game.items() if not key_of(p).startswith('sound/')})
    for p in sources():
        k = key_of(p)
        lay = layer_of(k)
        if lay is None:
            unclassified.append(k)
            continue
        files[k] = lay
        src = texts[p]
        bad = []
        allowed = ALLOWED[lay]
        for inc in re.findall(r'^\s*#\s*include\s*"([^"]+)"', src, flags=re.M):
            il, ik = include_key(inc, k)
            if il is None or ik == k:
                continue
            if il == 'snes':
                if lay != 'verify':
                    bad.append(inc)
            elif allowed is not None and il not in allowed:
                bad.append(inc)
        ext = os.path.splitext(p)[1]
        rk = k + ext
        if bad:
            cross[rk] = sorted(set(bad))
        if p in game:
            # src/sound/ runs over the sound CPU's own 64 KB, not WRAM: only the first two forms are read there
            found = raw_offsets(game[p], *local[p], shared, members) if p in local else raw_offsets(game[p])
            for f, at in found.items():
                forms[f] += len(at)
            n = sum(len(at) for at in found.values())
            if n:
                raw[rk] = n
            if p in local and not rk.endswith('_ram.h'):
                for what, n in hidden_offsets(game[p], members).items():
                    if n:
                        hidden[what][rk] = n
    return files, unclassified, cross, raw, forms, hidden


def main():
    args = sys.argv[1:]
    files, unclassified, cross, raw, forms, hidden = measure()
    counts = {}
    for lay in files.values():
        counts[lay] = counts.get(lay, 0) + 1
    order = ['core', 'data', 'render', 'audio', 'mod', 'platform', 'host', 'verify']
    print('layer-check: %d files: %s' % (len(files), ', '.join('%s %d' % (l, counts.get(l, 0)) for l in order)))
    base = json.load(open(BASELINE)) if os.path.exists(BASELINE) else {'crossings': {}, 'raw': {}}
    nc = sum(len(v) for v in cross.values())
    bc = sum(len(v) for v in base['crossings'].values())
    nr, br = sum(raw.values()), sum(base['raw'].values())
    print('layer-check: rule crossings %d (baseline %d), raw WRAM offsets %d (baseline %d)' % (nc, bc, nr, br))
    print('layer-check: raw offsets by form: %s' % ', '.join('%s %d' % (f, forms[f]) for f in FORMS))
    print('layer-check: hidden by a name or a low number: beside a name %d (baseline %d), in the second bank %d (baseline %d), low %d (baseline %d)'
          % tuple(sum(d.get(k, {}).values()) for k in ('beside', 'bank', 'low') for d in (hidden, base)))
    by = {}
    for f, incs in cross.items():
        lay = files[os.path.splitext(f)[0]]
        by[lay] = by.get(lay, 0) + len(incs)
    print('layer-check: crossings by layer: %s' % ', '.join('%s %d' % (l, by.get(l, 0)) for l in order if by.get(l)))
    if '--list' in args:
        for f in sorted(cross):
            print('  cross %-28s [%s] -> %s' % (f, files[os.path.splitext(f)[0]], ' '.join(cross[f])))
        for what, per in [('raw', raw)] + sorted(hidden.items()):
            for f in sorted(per, key=lambda f: -per[f]):
                print('  %-6s %-28s %d' % (what, f, per[f]))
    fails = []
    for k in unclassified:
        fails.append('%s is in no layer: src/ has no folder of that name in tools/layer_check.py FOLDERS' % k)
    for f, incs in cross.items():
        new = sorted(set(incs) - set(base['crossings'].get(f, [])))
        if new:
            fails.append('%s crosses the layer rules with %s (not in the baseline)' % (f, ' '.join(new)))
        if f not in ACCEPTED:
            fails.append('%s crosses the layer rules with %s and has no reason in ACCEPTED' % (f, ' '.join(incs)))
    for f in sorted(set(ACCEPTED) - set(cross)):
        fails.append('%s crosses nothing any more: take it out of ACCEPTED' % f)
    for p in sources():
        k = key_of(p)
        if files.get(k) == 'render' or k in DRAWERS:
            live = sorted(set(LIVE.findall(strip_comments(open(p, encoding='utf-8', errors='replace').read()))))
            if live:
                fails.append('%s only draws, and names the running game (%s): hand it a part of the frame' % (k, ' '.join(live)))
    for f, n in raw.items():
        if n > base['raw'].get(f, 0):
            fails.append('%s writes %d raw WRAM offsets, baseline %d: name the byte (an enum in a *_ram.h) instead'
                         % (f, n, base['raw'].get(f, 0)))
    say = {'beside': 'a name plus a number: give the byte its own name, or read the record through a view (src/core/state/)',
           'bank': 'a name of the second bank plus a number: give the byte its own name',
           'low': 'a byte by a number under 0x100: name it, or read the record through a view (src/core/state/)'}
    for what, per in hidden.items():
        for f, n in per.items():
            if what in base and n > base[what].get(f, 0):
                fails.append('%s has %d places of %s; baseline %d' % (f, n, say[what], base[what].get(f, 0)))
    if '--update' in args:
        if fails and os.path.exists(BASELINE):
            for m in fails:
                print('layer-check: FAIL ' + m)
            print('layer-check: --update lowers the baseline only; fix the rises first')
            return 1
        json.dump({'crossings': {f: sorted(set(v)) for f, v in sorted(cross.items())},
                   'raw': dict(sorted(raw.items())),
                   **{k: dict(sorted(v.items())) for k, v in hidden.items()}}, open(BASELINE, 'w'), indent=1, sort_keys=True)
        open(BASELINE, 'a').write('\n')
        print('layer-check: baseline written (%d crossings, %d raw offsets)' % (nc, nr))
        return 0
    for m in fails:
        print('layer-check: FAIL ' + m)
    print('layer-check: ratchet ' + ('FAIL' if fails else 'OK'))
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main())
