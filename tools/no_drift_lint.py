#!/usr/bin/env python3
r"""The game's simulation reads no clock and no random source of the host.
    python tools/no_drift_lint.py
The port's logic is the cartridge's: every frame is a frame of the ROM's machines, and every roll is a draw from the
ROM's own RNG cursors in WRAM (C1/AF22's $26 stream, the field's $01F8 cursor, C3/02DD's seed...). A call to the host's
wall clock (time, clock, gettimeofday, SDL_GetTicks, QueryPerformanceCounter...) or to its random source (rand, srand,
random) inside the simulation would make a run depend on when and where it ran -- a drift no picture check is sure to
catch. The host does need its clock in a few places that never feed the game's state: the presentation's pacing, a debug
log's timestamp, a benchmark. They are listed here by file and enclosing function; anything else fails.
    nodrift: <n> host clock / RNG calls in src/, all in the <k> allowed host places
A failure names the call: file:line, the function, the token.
Regression check: no-host-clock-or-rng-in-the-game.
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, 'src')
CALLS = re.compile(r'\b(time|clock|rand|srand|random|drand48|rand_r|gettimeofday|clock_gettime|timespec_get|'
                   r'GetTickCount|GetTickCount64|QueryPerformanceCounter|timeGetTime|GetSystemTimeAsFileTime|'
                   r'SDL_GetTicks|SDL_GetTicks64|SDL_GetPerformanceCounter|mach_absolute_time)\s*\(')
# (file relative to src/, enclosing function, token): the host's own clock, never the game's state.
ALLOWED = {
    ('app/host_pace.c', 'hostNowMs', 'SDL_GetPerformanceCounter'),     # the presentation's pacing (hostPace): frame k due at T0 + k/60 s
    ('app/field_load.c', 'fieldDebugLogCapture', 'time'),         # the debug log's timestamp (ct_debug_log.txt)
    ('platform/crash_report.c', 'reportHead', 'time'),                 # the crash report's timestamp (ct_crash.txt, after a fault)
    ('verify/harness_seq.c', 'runRacePicCmp', 'clock'),               # RACEPICCMP_BENCH: the compositor's time a frame (a harness)
    ('app/host_screen.c', 'hostCursorEvent', 'SDL_GetTicks'),            # the mouse cursor's idle hide (the window, not the game)
    ('app/host_screen.c', 'hostCursorUpdate', 'SDL_GetTicks'),
    ('app/frame_input.c', 'fieldOptionsModal', 'SDL_GetTicks'),          # the F1 overlay's close restarts the cursor's idle time
    ('platform/launcher_ui.cpp', 'saveShot', 'SDL_GetTicks'),           # the launcher's own screen (no game running)
    ('verify/ct_world.c', 'main', 'SDL_GetTicks'),                    # ct_world, the world viewer (its own program)
    ('verify/viewer.c', 'main', 'SDL_GetTicks'),                      # ct_viewer (its own program)
}
FUNC = re.compile(r'^[A-Za-z_][\w \*\t]*?\b([A-Za-z_]\w*)\s*\([^;{}]*\)\s*\{?\s*$')


def strip(text):
    """C source with comments and string / char literals blanked, line structure kept."""
    out, i, n = [], 0, len(text)
    while i < n:
        c = text[i]
        if text.startswith('//', i):
            j = text.find('\n', i)
            j = n if j < 0 else j
            out.append(' ' * (j - i)); i = j
        elif text.startswith('/*', i):
            j = text.find('*/', i + 2)
            j = n if j < 0 else j + 2
            out.append(re.sub(r'[^\n]', ' ', text[i:j])); i = j
        elif c in '"\'':
            j = i + 1
            while j < n and text[j] != c:
                j += 2 if text[j] == '\\' else 1
            j = min(n, j + 1)
            out.append(c + re.sub(r'[^\n]', ' ', text[i + 1:j - 1]) + c if j - i >= 2 else text[i:j]); i = j
        else:
            out.append(c); i += 1
    return ''.join(out)


def main():
    found, bad = 0, []
    used = set()
    for dp, _, fns in os.walk(SRC):
        for fn in sorted(fns):
            if not fn.endswith(('.c', '.h', '.cpp')):
                continue
            path = os.path.join(dp, fn)
            rel = os.path.relpath(path, SRC).replace(os.sep, '/')
            code = strip(open(path, encoding='utf-8', errors='replace').read())
            func = '?'
            for ln, line in enumerate(code.split('\n'), 1):
                m = FUNC.match(line)
                if m and not line.startswith((' ', '\t')) and m.group(1) not in ('if', 'for', 'while', 'switch', 'return'):
                    func = m.group(1)
                for c in CALLS.finditer(line):
                    tok = c.group(1)
                    if c.start() > 0 and line[c.start() - 1] in '.>':      # a member (x.time(...)), not the libc call
                        continue
                    found += 1
                    key = next((k for k in ALLOWED if k[0] == rel and k[2] == tok and k[1] in (func, '*')), None)
                    if key:
                        used.add(key)
                    else:
                        bad.append('%s:%d %s() calls %s' % (rel, ln, func, tok))
    for b in bad:
        print('nodrift: NOT ALLOWED  ' + b)
    if bad:
        print('nodrift: %d host clock / RNG call(s) in src/, %d outside the allowed host places' % (found, len(bad)))
        return 1
    print('nodrift: %d host clock / RNG calls in src/, all in the %d allowed host places' % (found, len(used)))
    return 0


if __name__ == '__main__':
    sys.exit(main())
