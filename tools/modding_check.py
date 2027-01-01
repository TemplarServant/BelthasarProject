#!/usr/bin/env python3
r"""docs/MODDING.md names places of the code: every one must still be there (docs/DECOUPLING_PLAN.md, step 13).

Read from the sources, no build. Three rules:
  - a link [`name`](../src/file) is to a file that defines `name`: a function with its body, a table or a variable, a
    `#define`, a value of an enum, a type or a field;
  - a name between backticks with no link is somewhere in src/;
  - each question has the line that says who decides it or who shows it.

    python tools/modding_check.py
"""
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import layer_check   # noqa: E402
import size_check    # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DOC = os.path.join(ROOT, 'docs', 'MODDING.md')
LINK = re.compile(r'\[`(\w+)`\]\(\.\./(src/[^)]+)\)')


def read(path):
    with open(path, encoding='utf-8', errors='replace') as f:
        return f.read()


def defines(text, name):
    """Does this source define `name`? A prototype, an extern or a use is not a definition."""
    if name in (f[0] for f in size_check.functions(text)):
        return True
    src = layer_check.strip_strings(layer_check.strip_comments(text))
    n = re.escape(name)
    if re.search(r'^[ \t]*#[ \t]*define[ \t]+%s\b' % n, src, re.M):
        return True
    if re.search(r'(?:[{,]\s*|^\s+)%s\s*(?:=[^=;]*?)?[,}]' % n, src, re.M) and re.search(r'\benum\b', src):
        return True
    if re.search(r'\b(?:struct|enum|union)\s+%s\s*\{|\}\s*%s\s*;' % (n, n), src):
        return True
    if re.search(r'(?:^|\})[ \t]*%s[ \t]*(?:\[[^;{]*?\]\s*)*[=;]' % n, src, re.M):
        return True
    for m in re.finditer(r'^([^\n;(]*?[\w\]*}&,][ \t*]+)%s\s*(?:\[[^;{]*?\]\s*)*[=;,]' % n, src, re.M):
        if not re.search(r'\b(?:extern|return|goto|case)\b|=', m.group(1)):
            return True
    return False


def problems(doc, root=ROOT):
    out, texts = [], {}
    for name, path in sorted(set(LINK.findall(doc))):
        full = os.path.join(root, path)
        if not os.path.exists(full):
            out.append('%s: no such file (for `%s`)' % (path, name))
            continue
        texts.setdefault(path, read(full))
        if not defines(texts[path], name):
            out.append('%s does not define `%s`' % (path, name))
    words = set()
    for base, _, files in os.walk(os.path.join(root, 'src')):
        for f in files:
            if f.endswith(('.c', '.h')):
                words.update(re.findall(r'\w+', read(os.path.join(base, f))))
    for name in sorted(set(re.findall(r'(?<!\[)`([A-Za-z_]\w*)`', doc))):
        if name not in words:
            out.append('`%s` is nowhere in src/' % name)
    for block in re.split(r'^### ', doc, flags=re.M)[1:]:
        if not re.search(r'\n- (?:Decided|Shown or played) by: \[`', block):
            out.append('no function under: %s' % block.split('\n')[0])
    return out


def main():
    doc = read(DOC)
    bad = problems(doc)
    for b in bad:
        print('  ' + b)
    print('modding-check: %d questions, %d places in the code' % (len(re.findall(r'^### ', doc, re.M)), len(set(LINK.findall(doc)))))
    print('modding-check: %s' % ('FAIL' if bad else 'OK'))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
