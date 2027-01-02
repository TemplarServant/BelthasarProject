#!/usr/bin/env python3
"""c_read.py -- the game's C as a tree: what tools/views_same.py compares.

Names holds what a file's names stand for (macros, enumerators, types, structs, one-line functions); expand() does what the
preprocessor does; Parser reads expressions and statements; Scope says what is known of one; walk(), swap(), changed() and
acts() look at the trees. It reads C as far as src/ goes (97 functions in 100) and raises Unread at anything else, so that
nothing is guessed. No compiler.
"""
import operator
import re

TOKEN = re.compile(r'''\s+|(?P<dir>\#[^\n]*)|(?P<str>L?"(?:\\.|[^"\\\n])*")|(?P<chr>'(?:\\.|[^'\\\n])+')'''
                   r'''|(?P<num>(?:0[xX][0-9A-Fa-f]+|\d+\.?\d*(?:[eE][-+]?\d+)?|\.\d+(?:[eE][-+]?\d+)?)[uUlLfF]*)|(?P<id>[A-Za-z_]\w*)'''
                   r'''|(?P<op>\.\.\.|<<=|>>=|->|\+\+|--|<<|>>|<=|>=|==|!=|&&|\|\||[-+*/%&|^]=|\#\#|.)''')
INTS = {'char', 'short', 'int', 'long', 'signed', 'unsigned', 'size_t', 'ptrdiff_t', 'int8_t', 'uint8_t', 'int16_t', 'uint16_t',
        'int32_t', 'uint32_t', 'int64_t', 'uint64_t', '_Bool', 'bool'}
TYPEWORDS = INTS | {'void', 'float', 'double', 'const', 'volatile', 'struct', 'union', 'enum', 'FILE', 'time_t', 'va_list', 'uintptr_t',
                    'Uint8', 'Uint16', 'Uint32', 'Uint64', 'Sint16', 'Sint32', 'Sint64'}
STORAGE = {'static', 'extern', 'register', 'inline', '__inline'}
U8 = ('u8',)
ASSIGN = {'=', '+=', '-=', '*=', '/=', '%=', '&=', '|=', '^=', '<<=', '>>='}
LONG = ('size_t', 'long', 'ptrdiff_t', 'long long')               # (an address: what these casts hold is what they are given)
COUNT = {'+': operator.add, '-': operator.sub, '*': operator.mul, '/': operator.floordiv, '%': operator.mod, '<<': operator.lshift,
         '>>': operator.rshift, '&': operator.and_, '|': operator.or_, '^': operator.xor, '==': operator.eq, '!=': operator.ne,
         '<': operator.lt, '>': operator.gt, '<=': operator.le, '>=': operator.ge}
LEVEL = {'||': 1, '&&': 2, '|': 3, '^': 4, '&': 5, '==': 6, '!=': 6, '<': 7, '>': 7, '<=': 7, '>=': 7, '<<': 8, '>>': 8,
         '+': 9, '-': 9, '*': 10, '/': 10, '%': 10}


class Unread(Exception):
    pass


def clean(text):
    """The source without its comments and with its continued lines joined (a comment is a space; strings stay whole)."""
    text = text.replace('\r', '').replace('\\\n', ' ')
    return re.sub(r'"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])+\'|//[^\n]*|/\*.*?\*/',
                  lambda m: m.group(0) if m.group(0)[0] in '"\'' else ' ' + '\n' * m.group(0).count('\n'), text, flags=re.S)


def tokens(text):
    return [(m.lastgroup, m.group(0).strip()) for m in TOKEN.finditer(text) if m.lastgroup]


def number(t):
    """The value of an integer constant, with its `u` if it has one; None for a float."""
    s = t.rstrip('uUlL')
    if re.fullmatch(r'0[xX][0-9A-Fa-f]+', s):
        return int(s, 16)
    return (int(s, 8) if len(s) > 1 and s[0] == '0' else int(s)) if s.isdigit() else None


# ---- What a tree's names stand for -----------------------------------------------------------------------------------------

class Names:
    """The macros, enumerators, types, views and one-line functions a file sees: the headers' (shared), then its own."""
    def __init__(self, parent=None):
        self.up = parent
        self.macro, self.enum, self.types, self.struct, self.inline = {}, {}, set(), {}, {}
        self.opaque = {}                      # {name: its definition}, for a name that could not be read: kept, with its text
        self.record = {}                      # {struct: its text, then {member: its type}}: the game's other structs

    def get(self, kind, name):
        here = getattr(self, kind)
        return here[name] if name in here else self.up.get(kind, name) if self.up else None

    def is_type(self, name):
        return name in self.types or name in TYPEWORDS or name in self.struct or (self.up.is_type(name) if self.up else name.startswith('SDL_') and not name.isupper())

    def read(self, text):
        """Take the definitions of a source: its text, comments out."""
        defs = {}
        for m in re.finditer(r'(?m)^[ \t]*#[ \t]*define[ \t]+(\w+)(\([^)\n]*\))?([^\n]*)', text):
            defs.setdefault(m[1], set()).add((m[2], ' '.join(t for _, t in tokens(m[3]))))
        for n, d in defs.items():
            params, body = next(iter(d))
            if len(d) > 1 or '...' in (params or '') or '#' in body or (n in self.macro and self.macro[n] != (params, body)):
                self.opaque[n] = repr(sorted(d, key=repr)) + repr(self.macro.pop(n, ''))
            elif n not in self.opaque:
                self.macro[n] = (params, body)
        self.read_types(text)
        for m in re.finditer(r'\benum\b\s*\w*\s*\{([^{}]*)\}', text):
            last, n = -1, 0
            for item in filter(None, (x.strip() for x in re.sub(r'(?m)^\s*#[^\n]*', '', m[1]).split(','))):
                name, _, value = (x.strip() for x in item.partition('='))
                if value:
                    last, n = self.value(value), 0
                    was = value
                else:
                    last, n = (last + 1 if last is not None else None), n + 1
                if last is None or (name in self.enum and self.enum[name] != last):
                    self.opaque[name] = '%s + %d %s' % (was if last is None else last, n, self.enum.pop(name, ''))
                else:
                    self.enum[name] = last
        for m in re.finditer(r'\b(typedef\s+)?struct\s*(\w*)\s*\{', text):
            i, d = m.end(), 1
            while d and i < len(text):
                d += {'{': 1, '}': -1}.get(text[i], 0)
                i += 1
            for name in {m[2], re.match(r'\s*(\w*)', text[i:])[1] if m[1] else ''} - {''}:
                self.record[name] = text[m.end():i - 1]

    def member(self, name, field):
        """The type of a struct's member, or None."""
        home = self
        while home and name not in home.record:
            home = home.up
        if not home:
            return None
        if isinstance(home.record[name], str):
            p, home.record[name] = Parser([x for x in tokens(home.record[name]) if x[0] != 'dir'], self), {}
            while p.peek():
                at = p.i
                try:
                    home.record[name].update({d[3]: d[2] for d in p.declaration()})
                except Unread:                                   # (a bit field, a union: its members stay unknown)
                    p.i = at
                    while p.peek() and p.take() != ';':
                        pass
        return home.record[name].get(field)

    def read_types(self, text):
        for m in re.finditer(r'\btypedef\b[^;{}(]*(?:\(\s*\*\s*(\w+)\s*\)|(\{)|\b(\w+)\s*(?:\[[^\]]*\]\s*)*;)', text):
            i, d = m.end(), 1
            while m[2] and d:
                d += {'{': 1, '}': -1}.get(text[i], 0)
                i += 1
            self.types.add(m[1] or m[3] or re.match(r'\s*(\w*)', text[i:])[1])

    def value(self, text):
        try:
            e = Parser(expand(tokens(text), self), self).whole()
            v = Scope(self).constant(e)
            return v
        except Unread:
            return None

    def read_views(self, text):
        left = re.findall(r'\btypedef\s+struct\s+(\w+)\s*\{([^{}]*)\}\s*\1\s*;', text)
        while left:                                              # (those made of none that is still to be read first)
            n = next((n for n, s in enumerate(left) if not any(re.search(r'\b%s\b' % o, s[1]) for o, _ in left if o != s[0])), 0)
            name, body = left.pop(n)
            self.struct[name] = self.layout(name, body)

    def layout(self, name, body):
        """({field: (offset, type)}, size) of a view: bytes, other views and arrays of them, so nothing is padded."""
        at, out = 0, {}
        for decl in filter(None, (x.strip() for x in body.split(';'))):
            m = re.match(r'(\w+)\s+(.*)$', decl, re.S)
            base = U8 if m and m[1] == 'uint8_t' else ('S', m[1]) if m and m[1] in self.struct else None
            if base is None:
                raise SystemExit('views-same: %s: a view holds bytes and views only, not `%s`' % (name, decl))
            for part in m[2].split(','):
                p = re.fullmatch(r'\s*(\w+)\s*((?:\[[^\]]*\]\s*)*)', part)
                t = base
                for dim in reversed(re.findall(r'\[([^\]]*)\]', p[2])):
                    t = ('A', t, self.value(dim))
                out[p[1]] = (at, t)
                at += self.size(t)
        return out, at

    def size(self, t):
        if t == U8:
            return 1
        if t and t[0] == 'A' and isinstance(t[2], int):
            return t[2] * self.size(t[1])
        if t and t[0] == 'S':
            return self.get('struct', t[1])[1]
        raise Unread('the size of %r' % (t,))

    def all(self):
        """{name: what it stands for}, to compare two trees."""
        out = self.up.all() if self.up else {}
        for kind in ('macro', 'enum', 'struct', 'opaque'):
            out.update({n: (kind, repr(v)) for n, v in getattr(self, kind).items()})
        out.update({n: ('inline', repr(v[:3])) for n, v in self.inline.items()})
        return out


def moved_names(x, y):
    """The names that stand for something else in y than in x, and those that stand for them."""
    out, todo = set(), {n for n in set(x) | set(y) if x.get(n) != y.get(n)}
    words = {n: set(re.findall(r'\w+', d[1])) for n, d in list(x.items()) + list(y.items()) if d[0] in ('macro', 'inline', 'opaque')}
    while todo:
        out |= todo
        todo = {n for n, w in words.items() if n not in out and w & todo}
    return out


def expand(toks, names, inside=()):
    """Macros replaced by their text, as the preprocessor does; one that could not be read keeps its name and its text."""
    out, i = [], 0
    while i < len(toks):
        k, t = toks[i]
        i += 1
        d = names.get('macro', t) if k == 'id' and t not in inside else None
        if d is None:
            out.append((k, t))
            continue
        params, body = d
        if params is None:
            out += expand(tokens(body), names, inside + (t,))
            continue
        if i >= len(toks) or toks[i][1] != '(':
            out.append((k, t))
            continue
        args, depth, i = [[]], 1, i + 1
        while i < len(toks):
            x = toks[i]
            i += 1
            depth += x[1] in ('(', '[', '{')
            depth -= x[1] in (')', ']', '}')
            if not depth:
                break
            if x[1] == ',' and depth == 1:
                args.append([])
            else:
                args[-1].append(x)
        want = [p.strip() for p in params[1:-1].split(',')] if params[1:-1].strip() else []
        if len(want) != len(args) and not (not want and args == [[]]):
            raise Unread('%s called with %d arguments' % (t, len(args)))
        by = {p: expand(a, names, inside) for p, a in zip(want, args)}
        text = []
        for x in tokens(body):
            text += by[x[1]] if x[0] == 'id' and x[1] in by else [x]
        out += expand(text, names, inside + (t,))
    return out


# ---- C, as far as the game's code goes --------------------------------------------------------------------------------------

class Parser:
    """Expressions: ('num', v, suffix) ('text', t) ('id', n) ('mem', a, field, op) ('idx', a, i) ('call', f, args) ('un', op, a)
    ('post', op, a) ('bin', op, a, b) ('cond', c, a, b) ('asg', op, a, b) ('cast', type, a) ('size', a or type) ('init', items)
    ('comma', a, b); types: U8, ('S', view), ('P', type), ('A', type, n), ('O', words). Statements: see statement()."""
    def __init__(self, toks, names, variables=()):
        self.t, self.i, self.names = toks, 0, names
        # a header's type may share its name with a variable here: what stands between a type and one of = ; , [ ) is a variable
        word = lambda n: n >= 0 and toks[n][0] == 'id' and toks[n][1] not in ('return', 'case', 'goto', 'else', 'sizeof', 'const')
        self.not_types = {toks[n][1] for n in range(1, len(toks)) if toks[n][0] == 'id' and (toks[n + 1:n + 2] or [(0, ')')])[0][1] in ('=', ';', ',', '[', ')')
                          and (word(n - 1) or (toks[n - 1][1] == '*' and word(n - 2) and names.is_type(toks[n - 2][1])))} | set(variables)

    def peek(self, k=0):
        return self.t[self.i + k][1] if self.i + k < len(self.t) else ''

    def kind(self, k=0):
        return self.t[self.i + k][0] if self.i + k < len(self.t) else ''

    def take(self, want=None):
        t = self.peek()
        if not t or (want and t != want):
            raise Unread('%r where %r is wanted' % (' '.join(x[1] for x in self.t[max(0, self.i - 6):self.i + 4]), want))
        self.i += 1
        return t

    def whole(self):
        e = self.expr()
        if self.i < len(self.t):
            raise Unread('%r after an expression' % self.peek())
        return e

    def type_here(self, k=0):
        return self.kind(k) == 'id' and self.names.is_type(self.peek(k)) and (self.peek(k) not in self.not_types or self.peek(k) in TYPEWORDS)

    def typename(self):
        """The words of a type, then its stars."""
        words = []
        while self.type_here() and not (words and words[-1] not in TYPEWORDS and self.peek() not in TYPEWORDS):
            w = self.take()
            if w in ('struct', 'union', 'enum'):
                words.append(w)
                w = self.take()
            if w not in ('const', 'volatile'):
                words.append(w)
        return self.stars(self.base(words))

    def base(self, words):
        if words in (['uint8_t'], ['unsigned', 'char']):
            return U8
        if len(words) == 1 and self.names.get('struct', words[0]):
            return ('S', words[0])
        if not words:
            raise Unread('no type')
        return ('O', ' '.join(words))

    def stars(self, t):
        while self.peek() in ('*', 'const', 'restrict', 'volatile'):
            t = ('P', t) if self.take() == '*' else t
        return t

    def expr(self):
        e = self.assign()
        while self.peek() == ',':
            self.take()
            e = ('comma', e, self.assign())
        return e

    def assign(self):
        a = self.cond()
        if self.peek() in ASSIGN:
            op = self.take()
            return ('asg', op, a, self.assign())
        return a

    def cond(self):
        c = self.binary(1)
        if self.peek() != '?':
            return c
        self.take()
        a = self.expr()
        self.take(':')
        return ('cond', c, a, self.cond())

    def binary(self, level):
        a = self.unary()
        while LEVEL.get(self.peek(), 0) >= level:
            op = self.take()
            a = ('bin', op, a, self.binary(LEVEL[op] + 1))
        return a

    def unary(self):
        t = self.peek()
        if t in ('++', '--', '+', '-', '!', '~', '*', '&'):
            self.take()
            return ('un', t, self.unary())
        if t == 'sizeof':
            self.take()
            if self.peek() == '(' and self.type_here(1):
                self.take()
                e = ('size', self.abstract())
                self.take(')')
                return e
            return ('size', ('of', self.unary()))
        if t == '(' and self.type_here(1):
            self.take()
            ty = self.abstract()
            self.take(')')
            if self.peek() == '{':
                return self.postfix(('cast', ty, self.braces()))
            return ('cast', ty, self.unary())
        return self.postfix(self.primary())

    def dims(self, t):
        """The [..] after a name, put around its type."""
        out = []
        while self.peek() == '[':
            self.take()
            e = None if self.peek() == ']' else self.expr()
            v = Scope(self.names).constant(e) if e else None
            out.append(v if v is not None or not e else repr(e))
            self.take(']')
        for d in reversed(out):
            t = ('A', t, d)
        return t

    def declarator(self, t):
        """(type, name or ''): `* name[4]`, `(*name)[4]`, `(*name)(..)` after a type's words."""
        t = self.stars(t)
        if self.peek() != '(' or self.peek(1) != '*':
            name = self.take() if self.kind() == 'id' else ''
            return self.dims(t), name
        self.take()
        self.take()
        name = self.take() if self.kind() == 'id' else ''
        many = self.dims(U8)
        self.take(')')
        if self.peek() == '[' and many == U8:
            return ('P', self.dims(t)), name
        d, text = 0, ''
        while not text or d:                                     # (a function: its parameters' text is enough to compare)
            d += {'(': 1, ')': -1}.get(self.peek(), 0)
            text += ' ' + self.take()
        return ('O', '%r (*)%s %r' % (t, text, many)), name

    def abstract(self):
        return self.declarator(self.typename())[0]

    def primary(self):
        k, t = self.kind(), self.take()
        if t == '(':
            e = self.expr()
            self.take(')')
            return e
        if k == 'num':
            v = number(t)
            return ('num', v, 'u' if 'u' in t.lower() else '') if v is not None else ('text', t)
        if k in ('str', 'chr'):
            while k == 'str' and self.kind() == 'str':
                t += self.take()
            return ('text', t)
        if k != 'id':
            raise Unread('%r in an expression' % t)
        if t == 'offsetof':
            self.take('(')
            ty = self.typename()
            self.take(',')
            at, e = 0, ('id', self.take())
            while self.peek() in ('.', '['):
                e = self.step(e)
            self.take(')')
            if ty[0] != 'S':
                return ('text', 'offsetof %r %r' % (ty, e))
            path = []
            while e[0] != 'id':
                path.insert(0, e)
                e = e[1]
            for step in [('mem', None, e[1])] + path:            # (from the record's field inwards)
                if step[0] == 'mem':
                    f = self.names.get('struct', ty[1])[0].get(step[2]) if ty[0] == 'S' else None
                    if not f:
                        raise Unread('offsetof a field there is not: %s' % step[2])
                    at, ty = at + f[0], f[1]
                else:
                    n = Scope(self.names).constant(step[2])
                    if ty[0] != 'A' or n is None:
                        raise Unread('offsetof an element that is not a number')
                    at, ty = at + n * self.names.size(ty[1]), ty[1]
            return ('num', at, '')
        return ('id', t)

    def step(self, e):
        t = self.take()
        if t == '[':
            e = ('idx', e, self.expr())
            self.take(']')
            return e
        return ('mem', e, self.take(), t)

    def postfix(self, e):
        while True:
            t = self.peek()
            if t in ('[', '.', '->'):
                e = self.step(e)
            elif t == '(':
                self.take()
                args = []
                while self.peek() != ')':
                    args.append(self.assign())
                    if self.peek() == ',':
                        self.take()
                self.take(')')
                e = ('call', e, tuple(args))
            elif t in ('++', '--'):
                e = ('post', self.take(), e)
            else:
                return e

    def braces(self):
        self.take('{')
        items = []
        while self.peek() != '}':
            at = []
            while self.peek() in ('.', '['):
                at.append(self.step(('id', ''))[1:])
            if at:
                self.take('=')
            items.append((tuple(at), self.braces() if self.peek() == '{' else self.assign()))
            if self.peek() == ',':
                self.take()
        self.take('}')
        return ('init', tuple(items))

    # ---- statements: ('decl', static, type, name, init) ('expr', e) ('block', [..]) ('if', c, a, b) ('for', a, c, b, body)
    # ('while', c, body) ('do', body, c) ('switch', c, body) ('case', e) ('word', text) ('return', e)
    def declares(self):
        if self.peek() in STORAGE or (self.type_here() and self.peek(1) != '('):
            return True
        k = 1
        while self.peek(k) == '*':
            k += 1
        return self.kind() == 'id' and self.kind(k) == 'id' and self.peek() not in ('return', 'goto', 'case', 'else', 'do') \
            and (k > 1 or self.peek(k + 1) in ('=', ';', ',', '[')) and self.peek(k + 1) in ('=', ';', ',', '[')

    def declaration(self):
        keep = []
        while self.peek() in STORAGE | {'const', 'volatile'}:
            w = self.take()
            if w in ('static', 'extern'):
                keep.append(w)
        if self.type_here():
            words = []
            while self.type_here() or self.peek() in STORAGE:
                if words and words[-1] not in TYPEWORDS and self.peek() not in TYPEWORDS:
                    break
                w = self.take()
                if w in ('struct', 'union', 'enum'):
                    words.append(w)
                    w = self.take() if self.peek() != '{' else ''
                    if self.peek() == '{':                       # (a struct made on the spot: its text is its name)
                        d = 0
                        while not w or d:
                            d += {'{': 1, '}': -1}.get(self.peek(), 0)
                            w += ' ' + self.take()
                if w in ('static', 'extern'):
                    keep.append(w)
                elif w not in ('const', 'volatile', 'inline', 'register'):
                    words.append(w)
        else:
            words = [self.take()]
        if self.peek() == ';':                                   # (an enum of its own: its names are read with the file's)
            self.take()
            return []
        base, out = self.base(words), []
        while True:
            t, name = self.declarator(base)
            if not name:
                raise Unread('a declaration of no name')
            init = None
            if self.peek() == '=':
                self.take()
                init = self.braces() if self.peek() == '{' else self.assign()
            out.append(('decl', ' '.join(keep), t, name, init))
            if self.peek() != ',':
                break
            self.take()
        self.take(';')
        return out

    def group(self):
        self.take('(')
        e = self.expr()
        self.take(')')
        return e

    def body(self):
        return ('block', self.statement())

    def statement(self):
        """A statement, as the list of those it is (a declaration of three names is three)."""
        t = self.peek()
        if self.kind() == 'dir':
            self.take()
            return [] if re.match(r'#\s*(define|undef|pragma)\b', t) else [('word', t)]
        if t == '{':
            self.take()
            out = []
            while self.peek() != '}':
                out += self.statement()
            self.take('}')
            return [('block', out)]
        if t == ';':
            self.take()
            return []
        if t == 'if':
            self.take()
            c, a, b = self.group(), self.body(), None
            if self.peek() == 'else':
                self.take()
                b = self.body()
            return [('if', c, a, b)]
        if t == 'for':
            self.take()
            self.take('(')
            first = self.statement() if self.peek() != ';' else self.statement()
            c = None if self.peek() == ';' else self.expr()
            self.take(';')
            step = None if self.peek() == ')' else self.expr()
            self.take(')')
            return [('for', ('block', first), c, step, self.body())]
        if t in ('while', 'switch'):
            self.take()
            return [(t, self.group(), self.body())]
        if t == 'do':
            self.take()
            b = self.body()
            self.take('while')
            c = self.group()
            self.take(';')
            return [('do', b, c)]
        if t == 'return':
            self.take()
            e = None if self.peek() == ';' else self.expr()
            self.take(';')
            return [('return', e)]
        if t == 'case':
            self.take()
            e = self.cond()
            self.take(':')
            return [('case', e)]
        if t in ('break', 'continue', 'goto') or (self.kind() == 'id' and self.peek(1) == ':'):
            words = [self.take()]
            while self.peek() not in (';', ':'):
                words.append(self.take())
            return [('word', ' '.join(words) + self.take())]
        if self.declares():
            return self.declaration()
        e = self.expr()
        self.take(';')
        return [('expr', e)]


def walk(x):
    """Every node of an expression or a statement."""
    if isinstance(x, tuple) and x and isinstance(x[0], str):
        yield x
    if isinstance(x, (tuple, list)):
        for y in x:
            if isinstance(y, (tuple, list)):
                yield from walk(y)


def swap(x, by):
    """The tree with the names of `by` replaced (a member's or a type's name is not a name)."""
    if isinstance(x, tuple) and x[:1] == ('id',):
        return by.get(x[1], x)
    if isinstance(x, (tuple, list)):
        return type(x)(swap(y, by) if isinstance(y, (tuple, list)) else y for y in x)
    return x


def changed(x):
    """The names a piece of code may give another value, those whose address it takes, and those it declares anew."""
    out = set()
    for n in walk(x):
        e = n[2] if n[0] in ('asg', 'post') or (n[0] == 'un' and n[1] in ('++', '--', '&')) else None
        while e and e[0] in ('mem', 'cast') and (e[0] == 'cast' or e[3] == '.'):
            e = e[2] if e[0] == 'cast' else e[1]
        if e and e[0] == 'id':
            out.add(e[1])
        if n[0] == 'asg' and n[2][0] == 'mem':
            out.add('->' + n[2][2])
        if n[0] == 'decl':
            out.add(n[3])
    return out


def acts(e):
    """Whether evaluating it does something: a call, an assignment."""
    return any(n[0] in ('call', 'asg', 'post') or (n[0] == 'un' and n[1] in ('++', '--')) for n in walk(e))


class Scope:
    """What is known of an expression without writing it: its type, and its number when it always has one.
    `env`: the types of the names in scope."""
    def __init__(self, names, env=None):
        self.names, self.env = names, env or {}

    def size_of(self, e):
        t = self.type(e[1][1]) if e[1][0] == 'of' else e[1]
        try:
            return self.names.size(t) if t and (t[0] in ('S', 'A') or t == U8) else None
        except Unread:
            return None

    def constant(self, e):
        """The number an expression always is, or None."""
        k = e[0]
        if k == 'num':
            return e[1]
        if k == 'id':
            return None if e[1] in self.env else self.names.get('enum', e[1])
        if k == 'size':
            return self.size_of(e)
        if k == 'as' or (k == 'cast' and e[1][0] == 'O' and e[1][1] in LONG + ('int',)):
            return self.constant(e[2])
        if k == 'un' and e[1] in '+-':
            v = self.constant(e[2])
            return v if v is None or e[1] == '+' else -v
        if k != 'bin':
            return None
        a = self.constant(e[2])
        b = self.constant(e[3]) if a is not None else None
        if b is None:
            return None
        if e[1] in ('/', '%') and (b <= 0 or a < 0) or e[1] in ('<<', '>>') and (not 0 <= b < 32 or a < 0) or e[1] not in COUNT:
            return None
        return int(COUNT[e[1]](a, b))

    # -- types
    def type(self, e):
        k = e[0]
        if k == 'id':
            return self.env.get(e[1])
        if k == 'cast':
            return e[1]
        if k == 'mem':
            t = self.type(e[1])
            t = t[1] if t and t[0] in 'PA' and e[3] == '->' else t if e[3] == '.' else None
            if t and t[0] == 'S':
                f = self.names.get('struct', t[1])[0].get(e[2])
                if not f:
                    raise Unread('%s has no %s' % (t[1], e[2]))
                return f[1]
            return self.names.member(t[1].split()[-1], e[2]) if t and t[0] == 'O' and t[1].split() else None
        if k == 'idx':
            t = self.type(e[1])
            return t[1] if t and t[0] in 'PA' else None
        if k == 'un' and e[1] == '*':
            return self.type(('idx', e[2], None))
        if k == 'un' and e[1] == '&':
            t = self.type(e[2])
            return ('P', t) if t else None
        if k == 'bin' and e[1] in '+-':
            a, b = self.type(e[2]), self.type(e[3])
            p = next((t for t in (a, b) if t and t[0] in 'PA'), None)
            return None if p is None or (a and b and a[0] in 'PA' and b[0] in 'PA') else ('P', p[1])
        if k == 'cond':
            a, b = self.type(e[2]), self.type(e[3])
            return a if a == b else None
        return None

    def over(self, t):
        """Whether t points at bytes or views, so that its sums are counted in bytes."""
        return bool(t) and t[0] in 'PA' and (t[1] == U8 or t[1][0] == 'S' or (t[1][0] == 'A' and self.over(t[1])))

    def whole_number(self, e):
        k = e[0]
        if k == 'num':
            return True
        if k == 'id':
            t = self.env.get(e[1])
            return self.names.get('enum', e[1]) is not None or t == U8 or bool(t and t[0] == 'O' and set(t[1].split()) <= INTS)
        if k in ('cast', 'as'):
            return e[1] == U8 or (e[1][0] == 'O' and set(e[1][1].split()) <= INTS)
        if k == 'bin':
            return e[1] in ('&', '|', '^', '<<', '>>', '%') or (self.whole_number(e[2]) and self.whole_number(e[3]))
        if k == 'un' and e[1] in '-+~!':
            return e[1] in '~!' or self.whole_number(e[2])
        return self.type(e) == U8
