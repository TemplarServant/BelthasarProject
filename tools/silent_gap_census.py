"""What the ROM's data reaches and the port has no case for (disasm/notes/silent_gaps.md).

Eight dispatches of the ROM are walked over the whole of the game's data, every branch both ways, and each value met is
looked for among the port's cases, read from src/. A value with no case is a GAP: the port steps over it, parks on it or
stops the script there. The gaps known on the day this was written are in KNOWN, with what each costs; one that is not
there fails the check `silent-gaps-none-new`.

    python tools/silent_gap_census.py            the summary, and every gap the data reaches
    python tools/silent_gap_census.py --all      also the values with a real ROM handler, no case, and no user

It reads case labels, so it finds a MISSING case. A case that is there and does the wrong thing, or half of the routine,
is not its business, and neither are the menus and the pad: the note lists what was found there by reading.
"""
import collections
import glob
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path[:0] = [os.path.join(ROOT, 'assets'), os.path.join(ROOT, 'tools')]
from ctlib import rom as _romlib  # noqa: E402
from lz import lz_decompress  # noqa: E402
import script as fieldscript  # noqa: E402

# (dispatch, value) -> what it costs. Remove a line when its case lands (the run says `closed`).
KNOWN = {
    ('field op', 0xDC): 'none: five bytes only an arm nobody takes reads ($7E:010A-010E)',
    ('init op', 0x96): 'none: loc 047 @0A99, behind two flags that are only ever set together',
    ('world op', 0x33): 'STORY: world 6 never leaves its second scene',
    ('world op', 0x48): 'picture: world 6, the glow of the falling Omen',
    ('world native', 0x7C4F): 'STORY: $7F00DA; without it Zeal is fought again for ever',
    ('world native', 0x7C48): 'STORY: $7F00CE',
    ('world native', 0x7BD8): 'picture (world 6)',
    ('world native', 0x26A8): 'picture (world 0, the turning map)',
    ('world native', 0x27DE): 'picture (world 0, the turning map)',
    ('world native', 0x6400): 'picture (world 0, the turning map)',
    ('world native', 0x65B2): 'picture (world 0, the turning map)',
    ('world native', 0x68F4): 'picture (world 0, the turning map)',
    ('world far call', 0xC6E7FA): 'picture (world 0, the turning map)',
    ('world far call', 0xC6E90F): 'picture (world 0, the turning map)',
    ('world far call', 0xC6E9F5): 'picture (world 0, the turning map)',
    ('world far call', 0xC6E318): 'picture (world 6)',
    ('world far call', 0xC6E340): 'picture (world 6)',
    ('world far call', 0xC6E368): 'picture (world 6)',
    ('world far call', 0xC6E391): 'picture (world 6)',
    ('effect op', 0xAD): "picture: program 13, the enemies' tech 1A",
    ('effect op', 0xAE): "picture: program 13, the enemies' tech 1A",
    ('effect op', 0xDD): "picture: program 13, the enemies' tech 1A",
    ('effect op', 0xF8): "picture: program 8E, the enemies' tech A5",
}


# ---- the port's cases, from its source ----------------------------------------------------------------------------------

def source(*names):
    """The files' text with the comments blanked."""
    out = []
    for name in names:
        for path in sorted(glob.glob(os.path.join(ROOT, 'src', name))):
            text = open(path, encoding='utf-8').read()
            text = re.sub(r'/\*.*?\*/', ' ', text, flags=re.S)
            out.append(re.sub(r'//[^\n]*', '', text))
    if not out:
        raise SystemExit('silent-gaps: no source file %s' % (names,))
    return '\n'.join(out)


def body_of(text, name, optional=False):
    """The body of the function `name` (its definition, not a prototype)."""
    m = re.search(r'^[A-Za-z][^;{}\n]*\b%s\([^;{}]*\)\s*\{' % name, text, re.M)
    if not m and optional:
        return ''
    if not m:
        raise SystemExit('silent-gaps: %s is not in src/ any more: teach tools/silent_gap_census.py its new name' % name)
    depth, at = 1, m.end()
    while depth:
        depth += {'{': 1, '}': -1}.get(text[at], 0)
        at += 1
    return text[m.end():at - 1]


DEFINES = dict((n, int(v, 16)) for n, v in re.findall(r'#define\s+(OWOBJ_CLASS_\w+)\s+0x([0-9A-Fa-f]+)', source('*.h')))


def tests_of(text, var):
    """Every value `var` is tested for: ==, a range, the case labels, and a refusal of everything else at a body's head."""
    out = {int(v, 16) for v in re.findall(r'\bcase 0x([0-9A-Fa-f]+)\s*:', text)}
    out |= {int(v, 16) for v in re.findall(r'\b%s == 0x([0-9A-Fa-f]+)' % var, text)}
    out |= {DEFINES[v] for v in re.findall(r'\b%s [=!]= (OWOBJ_CLASS_\w+)' % var, text)}
    for lo, hi in re.findall(r'\b%s >= 0x([0-9A-Fa-f]+) && %s <= 0x([0-9A-Fa-f]+)' % (var, var), text):
        out |= set(range(int(lo, 16), int(hi, 16) + 1))
    for refusal in re.findall(r'if \(((?:(?:%s|script\[ip\]) != 0x[0-9A-Fa-f]+(?:\s*&&\s*)?)+)\)\s*return 0;' % var, text):
        out |= {int(v, 16) for v in re.findall(r'!= 0x([0-9A-Fa-f]+)', refusal)}      # (a body that takes these only)
    return out


def closing(text, at):
    """The index of the bracket that closes the one at `at`."""
    pair, depth = {'(': ')', '{': '}'}[text[at]], 0
    for i in range(at, len(text)):
        depth += (text[i] == text[at]) - (text[i] == pair)
        if not depth:
            return i
    raise SystemExit('silent-gaps: an unbalanced bracket in src/')


def dispatched(text, name, var):
    """The values the function `name` itself picks out by `var`: the labels of its switch, the conditions of its ifs. What an
    arm says of `var` inside is not counted: it is there only for a value the arm already has. A script-VM body (vm...,
    CtVm...) asked in a condition with no value in it is offered every op, so its own tests count."""
    body = body_of(text, name)
    out, at = set(), 0
    for m in re.finditer(r'\bswitch \(%s\) \{|\bif \(' % var, body):
        if m.start() < at:
            continue
        if m.group().startswith('switch'):
            at = closing(body, m.end() - 1)
            arms, depth = body[m.end():at], 0
            for t in re.finditer(r'[{}]|\bcase 0x([0-9A-Fa-f]+)\s*:', arms):
                depth += {'{': 1, '}': -1}.get(t.group(), 0)
                if t.group(1) and not depth:
                    out.add(int(t.group(1), 16))
        else:
            end = closing(body, m.end() - 1)
            test = body[m.end():end]
            if 'gEnvTrace' in test:
                continue
            found = tests_of(test, var)
            for helper in re.findall(r'\b(\w+)\(%s\) >= 0' % var, test):         # (pcSprite: which PC an op loads)
                found |= tests_of(body_of(text, helper), var)
            out |= found
            if found:                              # past its arm: a block, or the one statement
                arm = re.compile(r'\s*').match(body, end + 1).end()
                at = closing(body, arm) if body[arm] == '{' else body.index(';', arm)
            else:
                for called in re.findall(r'\b((?:CtVm|vm)[A-Z]\w*)\(', test):
                    out |= offered(text, called, var)
    return out


def offered(text, name, var):
    body = body_of(text, name)
    out = tests_of(body, var)
    for called in set(re.findall(r'\b(CtVm[A-Z]\w*(?:Family|Op33|Op7F|LocNow))\(', body)):
        out |= offered(text, called, var)
    return out


# ---- the field's scripts: C0/5D6E ---------------------------------------------------------------------------------------

STUB = 0x5F6E                                      # `LDX #1639 / BRL ->2E1E`: the ROM's own halt
BRANCH_AT = {0x12: 4, 0x14: 4, 0x15: 4, 0x16: 4, 0x13: 5, 0x18: 2, 0x1A: 2, 0x27: 2, 0x28: 2, 0xC9: 2, 0xCF: 2, 0xD2: 2,
             0xCC: 3, 0x2D: 1}                     # where the forward displacement is


def field_len(b, a):
    return {0x47: 2, 0xCC: 4, 0xCD: 3, 0xCE: 3}.get(b[a]) or max(1, fieldscript.op_len(b, a))


def field_walk(b, start, handler):
    """Every op from `start` to the 00 that ends each path, both ways at a branch."""
    seen, todo = set(), [start]
    while todo:
        a = todo.pop()
        if a in seen or not 0 <= a < len(b):
            continue
        seen.add(a)
        op = b[a]
        if op == 0:
            continue
        try:
            if op == 0x10:
                todo.append(a + 1 + b[a + 1])
            elif op == 0x11:
                todo.append(a + 1 - b[a + 1])
            else:
                todo.append(a + field_len(b, a))
                at = BRANCH_AT.get(op) or (1 if 0x30 <= op <= 0x44 and op not in (0x32, 0x33) and handler[op] != STUB else 0)
                if at:
                    todo.append(a + at + b[a + at])
        except IndexError:
            pass
    return seen


def field(rom, use):
    handler = [rom[0x5D6E + 2 * i] | rom[0x5D6F + 2 * i] << 8 for i in range(256)]
    locs = collections.defaultdict(list)
    for loc in range(512):
        locs[rom[0x360008 + loc * 14] | rom[0x360009 + loc * 14] << 8].append(loc)
    walked = 0
    for si in sorted(locs):
        try:
            objs, b = fieldscript.load_script(rom, si)
        except Exception:                          # (eight locations no exit names have a script that does not unpack)
            continue
        if not b:
            continue
        walked += 1
        b, ev, init = bytes(b), set(), set()
        for funcs in objs:
            for p in funcs:
                ev |= field_walk(b, p, handler)
            first = field_walk(b, funcs[0], handler)      # C0/58ED: function 0 to its first 00, at the load
            init |= first
            for a in first:
                if a < len(b) and b[a] == 0:
                    ev |= field_walk(b, a + 1, handler)   # ... and what stands behind it is the object's idle code
        for a in ev:
            use['field op', b[a]].append('loc %03X @%04X' % (locs[si][0], a))
            if b[a] == 0xFF:
                use['screen mode', b[a + 1]].append('loc %03X @%04X' % (locs[si][0], a))
        for a in init:
            use['init op', b[a]].append('loc %03X @%04X' % (locs[si][0], a))
    vm = source('ct_vm*.c', 'move.c')
    has = {'field op': dispatched(vm, 'step', 'op') | dispatched(vm, 'applyEffect', 'op'),
           'init op': dispatched(vm, 'runFunc', 'op')}
    real = {k: {o for o in range(256) if handler[o] != STUB} for k in has}
    # op FF: below 80 an entry of $7E:3043's table, by the stages' own tests; from 80 a warp or a screen mode
    flow = body_of(source('field_flow.c'), 'fieldSequenceFrame')
    text = source('seq_*.c', 'title_intro.c')
    modes = set(range(0x80, 0x84)) | set(range(0x90, 0xA0))   # the four warps, C0/4008's sixteen screen modes
    for name in set(re.findall(r'\b(Ct\w+StageHas)\(', flow)):
        test = re.search(r'int %s\(uint8_t operand\) \{(.*?)\}' % name, text, re.S).group(1)
        for e in (int(v) for v in re.findall(r'(?:0x1F\)|\be) == (\d+)', test)):
            modes |= {o for o in range(0x80) if o & 0x1F == e and not (o & 0x40 and '0x40' in test)}
    own = {int(v) for v in re.findall(r'\bseq(?:Id|Entry) == (\d+)', flow)}                 # the race's two, the title
    own |= {int(v) for v in re.findall(r'case (\d+):', body_of(text, 'ctSeqEntry'))}          # the staff credits
    modes |= {o for o in range(0x80) if o & 0x1F in own}
    has['screen mode'], real['screen mode'] = modes, set(range(0xA0))
    return has, real, '%d field scripts' % walked


# ---- the overworld's scripts: C2:0F91 -----------------------------------------------------------------------------------

WORLD_LEN = [1, 2, 2, 10, 6, 5, 0, 5, 4, 4, 2, 2, 2, 3, 3, 3, 3, 3, 3, 4, 4, 4, 4, 4, 3, 5, 3, 3, 3, 3, 4, 4,
             4, 4, 4, 4, 5, 5, 5, 5, 2, 2, 3, 3, 5, 2, 5, 5, 2, 2, 2, 8, 3, 3, 3, 1, 2, 2, 3, 3, 3, 2, 2, 5,
             5, 0, 3, 4, 3, 3, 3, 3, 4, 4, 2, 5, 5, 5, 4, 9, 5, 3, 0]
WORLD_BRANCH_AT = {0x1B: 2, 0x1C: 2, 0x1D: 2, 0x1E: 3, 0x1F: 3, 0x20: 3, 0x21: 3, 0x22: 3, 0x23: 3, 0x24: 4, 0x25: 4,
                   0x26: 4, 0x27: 4, 0x4C: 4, 0x4D: 4}
WORLD_ENDS = (0x06, 0x37, 0x41, 0x52)


def world(rom, use):
    word = lambda b, o: b[o] | b[o + 1] << 8
    unpack = lambda table, i: b'' if i & 0x80 else lz_decompress(
        rom, (rom[table + 3 * i] | rom[table + 1 + 3 * i] << 8 | rom[table + 2 + 3 * i] << 16) & 0x3FFFFF)
    total = 0
    for w in range(8):
        header = 0x60000 + word(rom, 0x6FD00 + 2 * w)
        cells, code = unpack(0x6FFC0, rom[header + 0x15]), unpack(0x6FFE0, rom[header + 0x16])
        ram = bytearray(0x10000)
        ram[0x400:0x400 + len(cells)] = cells
        ram[0x400:0x400 + len(code)] = code
        end = 0x400 + max(len(cells), len(code))
        at = 0
        for size in (7, 3, 3):                     # the entrances, the event cells, the transition cells
            at += 1 + size * cells[at]
        todo = [(0x7F, 0x400)] + [(0x7F, word(cells, at + 1 + 2 * i)) for i in range(cells[at])]
        seen = set()
        while todo:
            bank, pc = todo.pop()
            if (bank, pc) in seen or (bank == 0x7F and not 0x400 <= pc < end):
                continue
            seen.add((bank, pc))
            mem = ram if bank == 0x7F else rom[(bank & 0x3F) << 16:((bank & 0x3F) << 16) + 0x10000]
            op, b = mem[pc], mem[pc:pc + 10]
            where = 'world %d $%02X:%04X' % (w, bank, pc)
            use['world op', op].append(where)
            if op > 0x52:
                continue
            if op == 0x34:
                use['world native', word(b, 1)].append(where)
            if op == 0x35:
                use['world class', word(b, 1)].append(where)
            if op == 0x4E:
                use['world far call', word(b, 1) | b[3] << 16].append(where)
            if op in (0x09, 0x43):
                todo.append((b[3], word(b, 1)))
            if op == 0x08:
                todo.append((0x7F, word(b, 1)))
            if op == 0x36:
                todo.append((bank, word(b, 1)))
            if op in WORLD_BRANCH_AT:
                d = b[WORLD_BRANCH_AT[op]]
                todo.append((bank, (pc + (d ^ 0x80) - 0x80) & 0xFFFF))
            if op == 0x1A:
                todo.append((bank, (word(b, 1) + 1) & 0xFFFF))
            elif op not in WORLD_ENDS:
                todo.append((bank, pc + WORLD_LEN[op]))
        total += len(seen)
    text = source('world*.c')
    has = {'world op': dispatched(text, 'obRun', r'op\[0\]'),
           'world native': dispatched(text, 'obNative', 'addr'),
           'world class': tests_of(body_of(text, 'CtWorldAmbientFrame'), 'cls'),
           'world far call': dispatched(text, 'CtWorldObjOp4E', 'tgt')}
    return has, {'world op': set(range(0x53))}, '%d ops of 8 overworld packets' % total


# ---- a fight: the animation scripts C1/7A6B, the effect programs CD/16B5, the enemies' AI C1/B80D and C1/B88D ------------

def fight(rom, use):
    word = lambda o: rom[o] | rom[o + 1] << 8
    # the AI: per enemy, a turn's section and a counter's; each entry is conditions (4 bytes) to FE and actions to FE
    size = [rom[0x3DBA4A + i] for i in range(0x17)]
    size[4] = 1                                    # the random pick: one byte before its entries
    techs = collections.defaultdict(set)
    for enemy in range(256):
        p = 0x0C0000 | word(0x0C8B08 + 2 * enemy)
        for _ in range(2):
            while rom[p] != 0xFF:
                while rom[p] != 0xFE:
                    use['AI condition', rom[p]].append('enemy %02X' % enemy)
                    p += 4
                p += 1
                while rom[p] not in (0xFE, 0xFF):
                    op = rom[p]
                    use['AI action', op].append('enemy %02X' % enemy)
                    at = {0x02: 1, 0x12: 1, 0x15: 1, 0x07: 2, 0x09: 1, 0x0A: 1, 0x10: 2, 0x16: 2}.get(op)
                    if at:
                        techs[rom[p + at]].add(enemy)
                    if op > 0x16 or size[op] == 0xFF:
                        break
                    p += size[op]
                if rom[p] == 0xFF:                 # (enemy 7F: a section that ends inside its actions)
                    break
                p += 1
            p += 1
    # the animation scripts the actions' records select, both words of tracks, the shared pieces (op 1E) descended
    timing = source('battle_timing.c')
    given = {}
    for labels, n in re.findall(r'((?:case 0x[0-9A-F]{4}:\s*)+)return (\d);', timing):
        given.update((int(h, 16), int(n)) for h in re.findall(r'0x([0-9A-F]{4})', labels))

    def anim_len(op):
        h = word(0x17A6B + 2 * op) if op < 0xDB else -1
        if h < 0 or h in (0x5D12, 0x5840, 0x5879):
            return -1 if h < 0 else 1
        for o in range(0x10000 + h, 0x10000 + h + 0x60):   # `LDA #n / JMP C1/75BB`: the handler's own length
            if rom[o] == 0xA9 and rom[o + 2:o + 5] == b'\x4C\xBB\x75':
                return rom[o + 1]
            if rom[o] in (0x4C, 0x60, 0x6B):
                break
        return given.get(h, -1)
    lengths = [anim_len(op) for op in range(256)]
    ends = {op for op in range(0xDB) if word(0x17A6B + 2 * op) in (0x4CF0, 0x4CF7)}
    tracks = 0

    def anim_walk(p, who, depth=0):
        for _ in range(2000):
            op = rom[p]
            use['anim op', op].append(who)
            if op in ends or op == 0x1F:
                return
            n = 1 + (rom[p + 1] & 15) if op == 0x80 else lengths[op]
            if n <= 0:
                return
            if op == 0x1E and depth < 3:
                anim_walk(0xE0000 | word(0xE0000 + 2 * rom[p + 1]), who, depth + 1)
            p += n
    picks = [('attack', 0xD5EC6, 0xE0000, {rom[a + c] for a in (0xD4000, 0xD4007, 0xD400E) for c in range(7)}),
             ("party's tech", 0xD5EF0, 0xE0000, {rom[0xD45A6 + 7 * i] for i in range(1, 0x75)}),
             ('item', 0xD63F0, 0xE0000, {rom[0xD5C26 + 7 * i] for i in range(0x14)}),
             ("enemies' attack", 0xD5FF0, 0xD0000, {rom[t + 6 * i] for t in (0xD4926, 0xD4F26) for i in range(256)}),
             ("enemies' tech", 0xD61F0, 0xD0000, {rom[0xD5526 + 7 * i] for i in range(256)})]
    for kind, table, bank, selected in picks:
        for sel in sorted(selected):
            head = bank | word(table + 2 * sel)
            p = head + 4
            for mask in (rom[head] << 8 | rom[head + 1], rom[head + 2] << 8 | rom[head + 3]):
                for _ in range(bin(mask).count('1')):
                    anim_walk(bank | word(p), '%s script %02X' % (kind, sel))
                    tracks += 1
                    p += 2
    # the effect programs: each action's record names an effect (+6), CD's table D1:6240 its two programs
    effects = collections.defaultdict(set)
    for i in range(1, 0x75):
        effects[rom[0xD45A6 + 7 * i + 6]].add("party's tech %02X" % i)
    for i in range(256):
        if techs[i]:
            effects[rom[0xD5526 + 7 * i + 6]].add("enemies' tech %02X" % i)
    for fx, who in ((0x87, "a fight's end"), (0x84, "a fight's end"), (0x40, "a boss's death")):
        effects[fx].add(who)
    programs = collections.defaultdict(set)
    for fx in range(0x8B):
        for prog in rom[0x116240 + 4 * fx:0x116242 + 4 * fx]:
            if prog != 0xFF:
                programs[prog] |= effects[fx]
    sized = {1: (0x84, 0x86, 0xC3, 0xC9, 0xE1, 0xEF), 4: (0x8F, 0x93, 0x97, 0xDF), 5: (0x89, 0x8A, 0xA2, 0xA7),
             3: (0x9C, 0xA9, 0xAC, 0xB1, 0xCB, 0xD5, 0xD6, 0xD8, 0xD9, 0xDA, 0xEA, 0xF8, 0xF9, 0x91, 0xCA),
             6: (0xBC, 0xC2), 8: (0x8E, 0xA3, 0xA4, 0xC6), 9: (0xC0,), 10: (0xA8,)}
    flen = {op: n for n, ops in sized.items() for op in ops}
    for prog, who in sorted(programs.items()):
        if not who:
            continue
        seen, todo = set(), [word(0x11646C + 2 * prog) + 1]
        while todo:
            p = todo.pop()
            if p in seen:
                continue
            seen.add(p)
            op, x = rom[0x110000 + p], rom[0x110001 + p:0x110004 + p]
            if op < 0x80:                          # a wait
                todo.append(p + 1)
                continue
            use['effect op', op].append('program %02X: %s' % (prog, ', '.join(sorted(who))))
            if op == 0xFF:
                continue
            if op in (0xD0, 0xD1):                 # a jump table, as long as its nearest target lets it be
                q, first = p + 2, 0x10000
                while q < first and q < p + 34:
                    t = word(0x110000 + q)
                    todo.append(t)
                    first = min(first, t if t > p else first)
                    q += 2
                continue
            if op == 0xCA:
                todo.append(x[0] | x[1] << 8)
                continue
            if op in (0x91, 0xCB):
                todo.append(x[0] | x[1] << 8)
            if op in (0xA9, 0xD5, 0xD6):
                todo.append(p + 2 - x[1])
            if op in (0xBF, 0xF1, 0xF6):
                todo.append(p + 2 - x[0])
            if op != 0x92:
                todo.append(p + flen.get(op, 2))
    ai, anim = source('battle_ai.c'), source('battle_script.c')
    guard = r'case 0x05:[^}]*?c->unported'         # turn op 05 (C1/9B48) has a label that only raises the flag
    turn = body_of(ai, 'aiTurnOp')
    has = {'AI condition': dispatched(ai, 'aiCond', 'op'),
           'AI action': dispatched(ai, 'aiTurnOp', 'op') - ({5} if re.search(guard, turn) else set()),
           'anim op': dispatched(anim, 'battleAscOp', 'op') | dispatched(anim, 'battleAscTrack', 'op') | ends,
           'effect op': dispatched(source('battle_effects.c'), 'battleFleeProgOp', 'op') | {0xFF}}
    real = {'AI condition': set(range(0x29)), 'AI action': set(range(0x17)),
            'anim op': {op for op in range(0xDB) if lengths[op] > 0}, 'effect op': set(range(0x80, 0xFA))}
    return has, real, '%d animation tracks, %d effect programs, 256 AI scripts' % (tracks, sum(map(bool, programs.values())))


def main():
    rom, use = _romlib.load(os.path.join(ROOT, 'Chrono_Trigger_USA_SNES.sfc')), collections.defaultdict(list)
    has, real, walked = {}, {}, []
    for part in (field, world, fight):
        h, r, text = part(rom, use)
        has.update(h)
        real.update(r)
        walked.append(text)
    print('silent-gaps: walked %s' % ', '.join(walked))
    print('silent-gaps: values met: %s' % ', '.join('%s %d' % (kind, sum(k == kind for k, _ in use)) for kind in has))
    new = 0
    for kind in has:
        met = sorted(v for k, v in use if k == kind)
        gaps = [v for v in met if v not in has[kind]]
        print('%s: %d without a case' % (kind, len(gaps)))
        for v in gaps:
            at = sorted(set(use[kind, v]))
            why = KNOWN.get((kind, v))
            new += why is None
            print('  %s %s %02X x%d  %s  [%s]' % ('known' if why else 'NEW', kind, v, len(at), why or '?',
                                                  '; '.join(at[:4]) + ('; ...' if len(at) > 4 else '')))
        for k, v in sorted(KNOWN):
            if k == kind and v not in gaps:
                print('  closed %s %02X: take its line out of KNOWN' % (kind, v))
        if '--all' in sys.argv:
            print('  no case, no user: ' + ' '.join('%02X' % v for v in sorted(real.get(kind, set()) - has[kind] - set(met))))
    print('silent-gaps: %d new' % new)
    return 1 if new else 0


if __name__ == '__main__':
    sys.exit(main())
