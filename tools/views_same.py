#!/usr/bin/env python3
"""views_same.py -- prove that code written through the typed views reads and writes the bytes it did by number.

    python tools/views_same.py [<base ref, default origin/main>] [--show <function>] [--list]

A view (src/core/state/) is a struct of bytes over the game's 128 KB: `ctSheetC(m, c)->weapon` for `m[0x2600 + c * 0x50 + 0x29]`.
The two seldom compile to the same code, so tools/obj_identity.py cannot prove the change. This compares the sources: every
function of the base and of the working tree whose text differs is read as C, and every access to bytes is written in one way,
`byte[the sum of its address]`. To get there, names become their numbers, macros their text, the views' one-line functions
(and, where that is not enough, a file's own one-line functions and its locals that only hold an address) what they stand for;
the two halves of a word are put in one order. What is left must be the same, statement by statement. Nothing else is
forgiven: another order of the statements, another variable, a mask or a cast more or less is a difference, and so is a
function this cannot read (`unread`) whose text changed. No compiler, no game. It prints the functions that differ, then

    views-same: <n> function(s) against <base>: <t> the same text, <v> the same bytes, <d> differ, <u> unread, <g> gone, <a> new
    views-same: <n> declaration(s): <s> the same, <d> differ

and exits 1 when something differs, is unread, or is gone without being a one-line function of its file (those are read
where they were called). A variable of a file's own level is compared in its file, or where it went; src/tables as text.
--list names the functions the views changed; --show prints one's two readings.

tests/test_views_same.py holds what it must not let through: a wrong offset, swapped halves, a lost mask, a moved line.

What it takes on trust: a struct's pointer to bytes (a host's to the 128 KB, `h->mem`) does not move while a function runs.
"""
import difflib
import os
import re
import subprocess
import sys

import src_tree
from c_read import LONG, Names, Parser, STORAGE, Scope, U8, Unread, acts, changed, clean, expand, moved_names, swap, tokens, walk

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
VIEWS = 'src/core/state/'


# ---- One way to write an access ---------------------------------------------------------------------------------------------

class Reader(Scope):
    """Expressions and statements written in one way."""
    def __init__(self, names, env, deep=False, shared=()):
        super().__init__(names, env)
        self.deep = deep
        self.taken = set(shared)                                 # the names whose address is taken: a call may change them

    # -- sums: {term: how many times}, the constant under ''
    def add(self, a, b, n=1):
        out = dict(a)
        for t, c in b.items():
            out[t] = out.get(t, 0) + c * n
        return {t: c for t, c in out.items() if c}

    def sum(self, e):
        """An integer that is part of an address."""
        k, v = e[0], self.constant(e)
        if v is not None:
            return {'': v} if v else {}
        if k == 'cast' and e[1][0] == 'O' and e[1][1] in LONG:
            return self.sum(e[2])
        if k == 'as' and self.whole_number(e[2]):
            return self.sum(e[2])
        if k == 'un' and e[1] in '+-':
            return self.add({}, self.sum(e[2]), 1 if e[1] == '+' else -1)
        if k == 'bin':
            op = e[1]
            if op in '+-':
                return self.add(self.sum(e[2]), self.sum(e[3]), 1 if op == '+' else -1)
            b = self.constant(e[3]) if op == '<<' else None
            if b is not None and 0 <= b < 32:
                return {t: c << b for t, c in self.sum(e[2]).items()}
            if op == '*':
                out = {}
                for t, c in self.sum(e[2]).items():
                    for u, d in self.sum(e[3]).items():
                        out = self.add(out, {'*'.join(sorted(x for x in t.split('*') + u.split('*') if x)) if '(' not in t + u and '[' not in t + u
                                             else '*'.join(sorted(x for x in (t, u) if x)): c * d})
                return out
        return {self.say(e, True): 1}

    def address(self, e):
        """Where a byte, a view or an array of them lies."""
        k = e[0]
        if k == 'id':
            return {e[1]: 1}
        if k == 'idx':
            t = self.type(e[1])
            i = {} if e[2] is None else self.sum(e[2])
            return self.add(self.pointer(e[1]), i, self.names.size(t[1]))
        if k == 'un' and e[1] == '*':
            return self.pointer(e[2])
        if k == 'mem':
            t = self.type(e[1])
            s = t[1] if e[3] == '->' else t
            return self.add(self.pointer(e[1]) if e[3] == '->' else self.address(e[1]), {'': self.names.get('struct', s[1])[0][e[2]][0]})
        raise Unread('the address of a %s' % k)

    def pointer(self, e):
        k, t = e[0], self.type(e)
        if k == 'num' and not e[1]:
            return {}
        if t and t[0] == 'A' and (k == 'id' or self.placed(e)):
            return self.address(e)
        if k == 'un' and e[1] == '&' and self.placed(e[2]):
            return self.address(e[2])
        if k == 'bin' and e[1] in '+-' and self.over(t):
            a, b = e[2], e[3]
            if not (self.type(a) and self.type(a)[0] in 'PA'):
                a, b = b, a
            return self.add(self.pointer(a), self.sum(b), self.names.size(t[1]) * (1 if e[1] == '+' else -1))
        if k == 'cast' and self.over(t):
            u = self.type(e[2])
            return self.pointer(e[2]) if self.over(u) or e[2] == ('num', 0, '') else {self.say(e[2]): 1}
        return {self.plain(e): 1}

    def placed(self, e):
        """Whether e is bytes of a view or through a pointer to bytes: something with an address this can sum."""
        t = self.type(e)
        if t is None:
            return False
        if e[0] == 'id':
            return t[0] == 'S' or (t[0] == 'A' and self.over(t))
        if e[0] == 'idx' or (e[0] == 'un' and e[1] == '*'):
            return self.over(self.type(e[1] if e[0] == 'idx' else e[2]))
        if e[0] == 'mem':
            u = self.type(e[1])
            return bool(u) and (self.over(u) if e[3] == '->' else u[0] == 'S' and self.placed(e[1]))
        return False

    def terms(self, s):
        out = []
        for t in sorted(s):
            out.append(('%d' % s[t]) if not t else t if s[t] == 1 else '%d*%s' % (s[t], t))
        return ' + '.join(out) or '0'

    def type_text(self, t):
        if t[0] == 'A':
            return '%s[%s]' % (self.type_text(t[1]), t[2])
        if t[0] == 'P':
            return ('u8' if t[1][0] == 'S' else self.type_text(t[1])) + '*'         # (a view and its bytes: one address)
        return 'u8[%d]' % self.names.size(t) if t[0] == 'S' else t[-1]

    # -- expressions
    def is_byte(self, e):
        return self.type(e) == U8 and self.placed(e)

    def halves(self, e):
        """Whether e is a byte moved up by whole bytes, as half a word is."""
        return self.is_byte(e) or (e[0] == 'bin' and e[1] == '<<' and self.is_byte(e[2]) and self.constant(e[3]) in (8, 16, 24))

    def flat(self, op, e):
        if e[0] == 'bin' and e[1] == op:
            return self.flat(op, e[2]) + self.flat(op, e[3])
        return [e]

    def low(self, e):
        """What is left to say of a value that is stored in a byte: a cast to one or a mask of eight bits changes nothing."""
        while True:
            if e[0] == 'cast' and e[1] == U8:
                e = e[2]
            elif e[0] == 'bin' and e[1] == '&' and self.constant(e[3]) == 0xFF and self.whole_number(e[2]):
                e = e[2]
            else:
                return e

    def say(self, e, whole=False):
        """The expression in one way; `whole`: it is an integer inside an address, so its sums may be put in order."""
        if self.over(self.type(e)) or (e[0] == 'un' and e[1] == '&' and self.placed(e[2])):
            s = self.pointer(e)
            return next(iter(s)) if list(s.values()) == [1] and '' not in s else '&(%s)' % self.terms(s)
        if self.placed(e):
            at = self.terms(self.address(e))
            return 'byte[%s]' % at if self.type(e) == U8 else '%s[%s]' % (self.type_text(self.type(e)), at)
        return self.plain(e, whole)

    def plain(self, e, whole=False):
        k = e[0]
        if k == 'num':
            return '%d%s' % (e[1], e[2])
        if k == 'text':
            return e[1]
        if k == 'id':
            v = self.names.get('enum', e[1]) if e[1] not in self.env else None
            d = self.names.get('opaque', e[1]) if v is None and e[1] not in self.env else None
            return str(v) if v is not None else '%s{%s}' % (e[1], d) if d else e[1]
        if k == 'mem':
            return '%s%s%s' % (self.say(e[1]), e[3], e[2])
        if k == 'idx' or (k == 'un' and e[1] == '*'):
            i = '0' if k == 'un' else self.terms(self.sum(e[2]))
            return '%s[%s]' % (self.say(e[1] if k == 'idx' else e[2]), i)
        if k == 'call':
            return '%s(%s)' % (self.say(e[1]), ', '.join(self.say(a) for a in e[2]))
        if k == 'size':
            n, t = self.size_of(e), e[1]
            return str(n) if n is not None else 'sizeof(%s)' % (self.say(t[1]) if t[0] == 'of' else self.type_text(t))
        if k == 'as':
            return self.say(e[2], whole) if self.whole_number(e[2]) else '(int)%s' % self.say(e[2])
        if k == 'cast':
            inner = e[2]
            if e[1] == U8:
                inner = self.low(inner)
                if self.is_byte(inner):
                    return self.say(inner)
            if e[1] == ('O', 'uint16_t') and self.word(inner):
                return self.say(inner)
            return '(%s)%s' % (self.type_text(e[1]), self.say(inner))
        if k == 'init':
            return '{%s}' % ', '.join(''.join('[%s]' % self.say(a[1]) if len(a) == 2 else '.' + a[1] for a in at) + ('=' if at else '') + self.say(v)
                                      for at, v in e[1])
        if k == 'un':
            v = self.constant(e) if e[1] in '-+' and e[2][0] != 'text' else None
            return str(v) if v is not None else '%s%s' % (e[1], self.say(e[2], whole))
        if k == 'post':
            return '%s%s' % (self.say(e[2]), e[1])
        if k == 'cond':
            return '(%s ? %s : %s)' % tuple(self.say(x, whole and n) for n, x in enumerate(e[1:]))
        if k == 'comma':
            return '(%s, %s)' % (self.say(e[1]), self.say(e[2]))
        if k == 'asg':
            if self.is_byte(e[2]) and not acts(e[2]):
                v = e[3] if e[1] == '=' else ('bin', e[1][:-1], e[2], e[3])
                return '%s = %s' % (self.say(e[2]), self.say(self.low(v)))
            return '%s %s %s' % (self.say(e[2]), e[1], self.say(e[3]))
        if k == 'bin':
            op = e[1]
            if whole and op in '+-*':
                return '(%s)' % self.terms(self.sum(e))
            if self.whole_number(e) and not any(n[0] == 'num' and n[2] for n in walk(e)):
                v = self.constant(e)
                if v is not None:
                    return str(v)
            if op == '&' and self.is_byte(e[2]) and self.constant(e[3]) == 0xFF:
                return self.say(e[2])
            parts = self.flat(op, e) if op in '|&^' else []
            if op == '+' and all(self.halves(x) for x in self.flat('+', e)) and self.word(('joined', self.flat('+', e))):
                op, parts = '|', self.flat('+', e)
            if parts:
                said = [self.say(x, whole) for x in parts]
                return '(%s)' % (' %s ' % op).join(said if any(acts(x) for x in parts) else sorted(said))
            whole = whole and op in ('<<', '>>', '%')
            return '(%s %s %s)' % (self.say(e[2], whole), op, self.say(e[3], whole))
        raise Unread(k)

    def word(self, e):
        """Whether e is bytes put side by side, each in a place of its own."""
        parts = e[1] if e[0] == 'joined' else self.flat('|', e)
        places = [0 if self.is_byte(x) else self.constant(x[3]) for x in parts if self.halves(x)]
        return len(places) == len(parts) and len(set(places)) == len(parts) and (e[0] == 'joined' or max(places) <= 8)

    # -- what a one-line function stands for
    def open(self, x, depth=0):
        """The tree with its calls of one-line functions replaced by what they return."""
        if not isinstance(x, (tuple, list)) or not x:
            return x
        x = type(x)(self.open(y, depth) if isinstance(y, (tuple, list)) else y for y in x)
        if x[0] != 'call' or x[1][0] != 'id' or x[1][1] in self.env or depth > 8:
            return x
        f = self.names.get('inline', x[1][1])
        if not f or f[1] == 'void' or (f[3] and not self.deep) or not self.fits(f, x[2], False):
            return x
        body = swap(f[2][0][1], self.given(f, x[2]))
        ret = f[1]
        if ret[0] == 'O' or ret == U8:
            body = ('as', ret, body) if ret == ('O', 'int') else ('cast', ret, body)
        return self.open(body, depth + 1)

    def given(self, f, args):
        """An argument as the parameter holds it: an int is the number, a narrower one is cut, a pointer points at its type."""
        return {n: ('as', t, a) if t == ('O', 'int') else ('cast', t, a) for (t, n), a in zip(f[0], args)}

    def fits(self, f, args, several):
        if len(args) != len(f[0]):
            return False
        uses = [n[1] for s in f[2] for n in walk(s) if n[0] == 'id']
        for (t, n), a in zip(f[0], args):
            if acts(a) and (several or uses.count(n) != 1 or len(args) > 1):
                return False
            if several and t[0] != 'P' and any(x[0] in ('mem', 'idx') or (x[0] == 'un' and x[1] == '*') for x in walk(a)):
                return False                                     # (a second store could read what the first has written)
        return True

    def open_statement(self, e, depth=0):
        """A call of a one-line function that returns nothing, as the statements it is; None for anything else."""
        if e[0] == 'call' and e[1][0] == 'id' and e[1][1] not in self.env and depth < 8:
            f, args = self.names.get('inline', e[1][1]), self.open(e[2])
            if f and f[1] == 'void' and (self.deep or not f[3]) and self.fits(f, args, len(f[2]) > 1):
                by = self.given(f, args)
                return [y for s in f[2] for y in (self.open_statement(swap(s[1], by), depth + 1) or [('expr', swap(s[1], by))])]
        return None

    # -- statements
    def lines(self, stmts):
        """The statements of a block in one way: a list of lines, and of (line, inner lists)."""
        keep, out, todo, named = dict(self.env), [], list(stmts), False
        while todo:
            s = todo.pop(0)
            k = s[0]
            if k == 'decl':
                init = self.open(s[4]) if s[4] else None
                if self.deep and self.stands_for(s, init, todo):
                    todo = swap(todo, {s[3]: ('as' if s[2] == ('O', 'int') else 'cast', s[2], init)})
                    continue
                self.env[s[3]], named = s[2], True
                out.append('%s %s %s%s' % (s[1], self.type_text(s[2]), s[3], ' = ' + self.say(init) if init else ''))
            elif k == 'expr':
                more = self.open_statement(s[1])
                if more:
                    todo[:0] = more
                else:
                    out.append(self.say(self.open(s[1])))
            elif k == 'block':
                inner = self.inside(s)
                out += [('{', inner)] if self.named else inner   # (a block with names of its own stays one)
            elif k == 'if':
                out.append(('if ' + self.say(self.open(s[1])), self.inside(s[2])))
                other = self.inside(s[3]) if s[3] else []
                if other:
                    out.append(('else', other))
            elif k == 'for':
                env = dict(self.env)
                first = self.lines(s[1][1]) if not any(x[0] == 'decl' for x in s[1][1]) else Reader.lines_keep(self, s[1][1])
                out.append(('for ' + ' ; '.join([', '.join(map(str, first))] + [self.say(self.open(x)) if x else '' for x in s[2:4]]), self.inside(s[4])))
                self.env = env
            elif k in ('while', 'switch'):
                out.append((k + ' ' + self.say(self.open(s[1])), self.inside(s[2])))
            elif k == 'do':
                out.append(('do while ' + self.say(self.open(s[2])), self.inside(s[1])))
            elif k == 'case':
                out.append('case ' + self.say(s[1]))
            elif k == 'return':
                out.append('return' + (' ' + self.say(self.open(s[1])) if s[1] else ''))
            else:
                out.append(s[1])
        self.env, self.named = keep, named
        return out

    def lines_keep(self, stmts):
        """The declarations in a for's head: their names stay known in its body."""
        out = []
        for s in stmts:
            init = self.open(s[4]) if s[4] else None
            self.env[s[3]] = s[2]
            out.append('%s %s%s' % (self.type_text(s[2]), s[3], ' = ' + self.say(init) if init else ''))
        return out

    def inside(self, s):
        return self.lines(s[1])

    def stands_for(self, decl, init, rest):
        """Whether a local only holds an address or a number worked out from names that keep their values while it lives."""
        t, name = decl[2], decl[3]
        if not init or decl[1] or not (self.over(t) and t[0] == 'P' or t == ('O', 'int')) or acts(init):
            return False
        moved = changed(rest) | self.taken
        if name in moved:
            return False
        # one statement left, which at most stores once: all it reads, it reads before
        once = len(rest) == 1 and rest[0][0] in ('expr', 'return') and not acts(rest[0][1][1:] if rest[0][1] and rest[0][1][0] == 'asg' else rest[0][1] or ())
        for n in walk(init):
            if n[0] == 'id' and (n[1] in moved or (n[1] not in self.env and self.names.get('enum', n[1]) is None)):
                return False
            if n[0] == 'mem' and not once and ('->' + n[2] in moved or self.type(n) != ('P', U8) or n[1][0] != 'id'):
                return False
            if n[0] == 'idx' or (n[0] == 'un' and n[1] in '*&') or n[0] in ('text', 'init', 'comma'):
                return False
        return True


# ---- The two trees ----------------------------------------------------------------------------------------------------------

def pieces(text):
    """A source's top-level pieces: ('fn', name, head tokens, body tokens), ('data', tokens) and ('if', directive)."""
    toks, out, cur, i = tokens(text), [], [], 0
    while i < len(toks):
        k, t = toks[i]
        if k == 'dir':
            if not cur and re.match(r'#\s*(if|el|endif)', t):
                out.append(('if', t))
            i += 1
            continue
        if t == 'extern' and toks[i + 1:i + 2] and toks[i + 1][0] == 'str':
            i += 3 if toks[i + 2][1] == '{' else 2
            continue
        if t == '}' and not cur:
            i += 1
            continue
        if t in ('{', '(', '['):
            j, d = i, 0
            while j < len(toks):
                d += toks[j][1] in ('{', '(', '[')
                d -= toks[j][1] in ('}', ')', ']')
                j += 1
                if not d:
                    break
            if t == '{' and cur and cur[-1][1] == ')' and not any(x[1] == '=' for x in cur):
                n = next(n for n in range(len(cur)) if cur[n][1] == '(')
                out.append(('fn', cur[n - 1][1], cur, toks[i:j]))
                cur, i = [], j
                continue
            cur += toks[i:j]
            i = j
            continue
        i += 1
        if t != ';':
            cur.append((k, t))
        elif cur:
            out.append(('data', cur))
            cur = []
    return out


class Tree:
    """A tree's sources: {path: pieces}, and the names each file sees."""
    def __init__(self, files):
        self.text = {f: clean(t) for f, t in files.items() if not f.startswith('src/tables/')}
        self.raw = {f: t.replace('\r', '') for f, t in files.items() if f.startswith('src/tables/')}
        self.shared, self.own = None, {}
        heads = sorted((f for f in self.text if f.endswith('.h')), key=lambda f: (not f.startswith(VIEWS), f))
        for _ in range(2):                                       # (twice: a name may stand for one of a header read later)
            self.shared = Names(self.shared)
            self.shared.read_types('\n'.join(t for f, t in self.raw.items() if f.endswith('.h')))
            for f in heads:
                self.shared.read(self.text[f])
        self.shared.read_views('\n'.join(self.text[f] for f in heads if f.startswith(VIEWS)))
        self.pieces = {f: pieces(t) for f, t in self.text.items()}
        for f in self.text:
            self.own[f] = Names(self.shared)
            if not f.endswith('.h'):
                self.own[f].read(self.text[f])
            for p in self.pieces[f]:
                if p[0] == 'fn' and 'static' in [t for _, t in p[2]]:
                    self.one_line(self.shared if f.endswith('.h') else self.own[f], f, p)

    def one_line(self, names, f, p):
        """A short static function: what it returns, or the few stores it makes."""
        if len(p[3]) > 160:
            return
        try:
            ret, params = head(p[2], self.own[f])
            body = Parser(expand(p[3], self.own[f]), self.own[f], [n for _, n in params]).statement()[0][1]
        except Unread:
            if f.startswith(VIEWS):
                names.opaque[p[1]] = ' '.join(t for _, t in p[3])
            return
        if ret == ('O', 'void') and body and all(s[0] == 'expr' for s in body):
            names.inline[p[1]] = (params, 'void', body, not f.startswith(VIEWS))
        elif len(body) == 1 and body[0][0] == 'return' and body[0][1] and not any(n[0] in ('asg', 'post') for n in walk(body)):
            names.inline[p[1]] = (params, ret, body, not f.startswith(VIEWS))
        elif f.startswith(VIEWS):
            names.opaque[p[1]] = ' '.join(t for _, t in p[3])


def head(toks, names):
    """(what it returns, [(type, name)]) of a function's first line."""
    toks = expand([x for x in toks if x[1] not in STORAGE], names)
    n = next(n for n in range(len(toks)) if toks[n][1] == '(')
    p = Parser(toks[:n - 1], names)
    ret, out = p.typename(), []
    p = Parser(toks[n + 1:-1], names)
    while p.peek() and p.peek() != 'void' or p.peek(1) == '*':
        t, name = p.declarator(p.typename())
        out.append((('P', t[1]) if t[0] == 'A' else t, name))
        if p.peek() != ',':
            break
        p.take()
    if p.peek() not in ('', 'void'):
        raise Unread('the parameters %r' % p.peek())
    return ret, out


def reading(tree, f, p, deep):
    """A function in one way, as lines."""
    names = tree.own[f]
    ret, params = head(p[2], names)
    body = Parser(expand(p[3], names), names, [n for _, n in params]).statement()[0][1]
    r = Reader(names, {n: t for t, n in params}, deep, [n[2][1] for n in walk(body) if n[:2] == ('un', '&') and n[2][0] == 'id'])
    first = '%s %s(%s)' % (r.type_text(ret), p[1], ', '.join('%s %s' % (r.type_text(t), n) for t, n in params))
    return [('static ' if 'static' in [t for _, t in p[2]] else '') + first] + show(r.lines(body))


def show(lines, pad='  '):
    out = []
    for x in lines:
        if isinstance(x, tuple):
            out += [pad + x[0]] + show(x[1], pad + '  ')
        else:
            out.append(pad + x)
    return out


def variables(tree, f, toks):
    """{name: its declaration in one way} of the variables a declaration makes; None when it makes none this reads."""
    names = tree.own[f]
    try:
        made = Parser(expand(toks, names) + [('op', ';')], names).declaration()
        said = Reader(names, {}).lines(made)
    except Unread:
        return None
    return None if not made or any('extern' in s[1] for s in made) else {s[3]: line for s, line in zip(made, said)}


def held(tree):
    """{(file, name): its declarations} of every variable of a file's own level."""
    out = {}
    for f in tree.pieces:
        for p in tree.pieces[f]:
            if p[0] == 'data' and not f.startswith(VIEWS):
                for name, line in (variables(tree, f, p[1]) or {}).items():
                    out.setdefault((f, name), []).append(line)
    return out


def moved_variables(x, y):
    """What is left of two held() without what is the same: in its own file, or gone from one file and new in another."""
    x, y = ({k: v for k, v in a.items() if b.get(k) != v} for a, b in ((x, y), (y, x)))
    gone, new = [k for k in x if k not in y], [k for k in y if k not in x]
    for k in gone:
        to = next((q for q in new if q[1] == k[1] and y[q] == x[k]), None)
        if to:
            new.remove(to)
            del x[k], y[to]
    return [{(f, line) for (f, _), lines in d.items() for line in lines} for d in (x, y)]


def declared(tree, f, toks):
    """A declaration in one way; its text when it is none this reads (a prototype, a struct)."""
    names = tree.own[f]
    try:
        r = Reader(names, {})
        return ' ; '.join(r.lines(Parser(expand(toks, names) + [('op', ';')], names).declaration()))
    except Unread:
        out = ['uint8_t' if names.get('struct', t) else t for _, t in toks if t not in ('const', 'inline')]
        return ' '.join(out + ['{%s}' % names.get('opaque', t) for _, t in toks if names.get('opaque', t)])


def compare(old, new, show_fn=None):
    """(counts, the lines to print) of two trees."""
    a, b = Tree(old), Tree(new)
    every = any(v != b.shared.struct.get(k, v) for k, v in a.shared.struct.items())     # a layout moved: a view may be used with no name of it
    shared = moved_names(a.shared.all(), b.shared.all())
    hot = {f: shared | (moved_names(a.own[f].all(), b.own[f].all()) if f in a.own and a.text[f] != b.text[f] else set()) for f in b.own}
    fns = lambda t: [(p[1], f, p) for f in sorted(t.pieces) for p in t.pieces[f] if p[0] == 'fn' and not f.startswith(VIEWS)]
    was, now = {}, {}
    for d, t in ((was, a), (now, b)):
        for n, f, p in fns(t):
            d.setdefault(n, []).append((f, p))
    n = dict.fromkeys(('total', 'text', 'bytes', 'differ', 'unread', 'gone', 'new', 'decls', 'decls_same', 'decls_differ'), 0)
    out, viewed = [], []
    plain = lambda p: [t for _, t in p[2] + p[3]]
    for name in sorted(set(was) | set(now)):
        x, y = list(was.get(name, [])), list(now.get(name, []))
        pairs = []
        for q in list(y):                                        # the same file first, then wherever it went
            o = next((o for o in x if o[0] == q[0]), None) or (x[0] if len(x) == 1 and len(y) == 1 else None)
            if o:
                x.remove(o); y.remove(q); pairs.append((o, q))
        for o, q in pairs:
            n['total'] += 1
            if not every and plain(o[1]) == plain(q[1]) and o[0] == q[0] and not set(plain(q[1])) & hot[q[0]]:
                n['text'] += 1
                continue
            try:
                for deep in (False, True):
                    r, s = reading(a, *o, deep), reading(b, *q, deep)
                    if r == s:
                        break
            except (Unread, StopIteration, RecursionError, TypeError, IndexError, KeyError) as why:
                n['unread'] += 1
                out.append('  UNREAD %s: %s: %s' % (name, q[0], why))
                continue
            n['bytes' if r == s else 'differ'] += 1
            viewed += [name] * (r == s)
            if r != s:
                out.append('  DIFFERS %s: %s' % (name, q[0]))
                out += ['    ' + l for l in list(difflib.unified_diff(r, s, lineterm='', n=0))[2:12]]
            if show_fn == name:
                out += ['---- before'] + r + ['---- after'] + s
        for f, p in x:
            inlined = a.own[f].get('inline', name) is not None
            n['gone'] += not inlined
            out.append('  %s %s: %s' % ('read where it was called:' if inlined else 'GONE', name, f))
        for f, p in y:
            n['new'] += 1
            out.append('  new %s: %s' % (name, f))
    data = lambda t: {(f if k == 'if' else '', x) for f in t.pieces if not f.startswith(VIEWS) for k, *r in t.pieces[f] if k in ('data', 'if')
                      if k == 'if' or variables(t, f, r[0]) is None for x in [declared(t, f, r[0]) if k == 'data' else r[0]]} | {(f, x) for f, x in t.raw.items()}
    x, y = data(a), data(b)
    hx, hy = held(a), held(b)
    less, more = moved_variables(hx, hy)
    n['decls_differ'] = len(x ^ y) + len(less) + len(more)
    n['decls_same'] = len(x & y) + sum(map(len, hx.values())) - len(less)
    n['decls'] = n['decls_same'] + n['decls_differ']
    for s, d in (('-', (x - y) | less), ('+', (y - x) | more)):
        out += ['  DECLARATION %s %s %s' % (s, f, t[:200]) for f, t in sorted(d)]
    return n, out, viewed


def tree_files(ref=None):
    """{path: text} of src/ without what the build makes."""
    if ref is None:
        return {f: open(os.path.join(ROOT, f), encoding='utf-8', errors='replace').read() for f in src_tree.files(ROOT)}
    import io
    import tarfile
    ar = subprocess.run(['git', 'archive', ref, 'src'], cwd=ROOT, capture_output=True)
    if ar.returncode:
        sys.exit('views-same: git archive %s failed' % ref)
    with tarfile.open(fileobj=io.BytesIO(ar.stdout)) as t:
        return {m.name: t.extractfile(m).read().decode('utf-8', 'replace') for m in t.getmembers()
                if m.isfile() and m.name.endswith(('.c', '.h')) and m.name.split('/')[1] not in src_tree.GENERATED}


def main():
    args = sys.argv[1:]
    fn = None
    if '--show' in args:
        i = args.index('--show'); fn = args[i + 1]; del args[i:i + 2]
    listed = '--list' in args
    args = [a for a in args if a != '--list']
    base = args[0] if args else 'origin/main'
    sys.setrecursionlimit(20000)
    n, out, viewed = compare(tree_files(base), tree_files(), fn)
    print('\n'.join(out + (['  through the views: ' + ', '.join(viewed)] if listed and viewed else [])))
    print('views-same: %d function(s) against %s: %d the same text, %d the same bytes, %d differ, %d unread, %d gone, %d new'
          % (n['total'], base, n['text'], n['bytes'], n['differ'], n['unread'], n['gone'], n['new']))
    print('views-same: %d declaration(s): %d the same, %d differ' % (n['decls'], n['decls_same'], n['decls_differ']))
    return 1 if n['differ'] + n['unread'] + n['gone'] + n['decls_differ'] else 0


if __name__ == '__main__':
    sys.exit(main())
