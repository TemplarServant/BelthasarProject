#!/usr/bin/env python3
"""The changelog's released sections do not change: a new line goes under [Unreleased].

    python tools/changelog_released.py      the newest release's heading and the hash of the text from it down

A merge can put a line written before a release inside the section that release has already published, with no conflict.
The check `changelog-released-text-stands` pins the hash; a release (or a correction of old text) re-pins it.
"""
import hashlib
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def main():
    with open(os.path.join(ROOT, 'CHANGELOG.md'), encoding='utf-8') as f:   # (a CRLF checkout reads the same)
        text = f.read()
    head, sep, rest = text.partition('\n## [Unreleased]\n')
    start = rest.find('\n## [')
    if not sep or start < 0 or '\n## [' in head:
        print('changelog: [Unreleased] must come first, with the released versions below it')
        return 1
    released = rest[start + 1:]
    print('changelog: released text from %s down: %s' % (released[3:released.index(']') + 1],
                                                         hashlib.sha256(released.encode('utf-8')).hexdigest()[:16]))
    return 0


if __name__ == '__main__':
    sys.exit(main())
