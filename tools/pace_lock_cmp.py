#!/usr/bin/env python3
"""The host's pace against a screen a little off 60 Hz, on a virtual time line (a host check, not a ROM measure).

    python tools/pace_lock_cmp.py

Runs build/Belthasar.exe four times with CT_PACE_SIM (src/app/field.c: the host clock reads a counter that only the pace
moves, and each present waits for the next refresh of a virtual screen), 3600 frames of a still room each: a 59.94 Hz and
a 60.06 Hz screen, with the game's own 60 Hz clock and with the mod "follow the screen's refresh" (settings.h displaySync).
tools/pace_judder.py counts what each screen showed. The same numbers on any machine: nothing waits on real time.

Prints, per run:
    pace-lock: <clock> on a <hz> Hz screen: R repeat(s), D drop(s); locked L%
"""
import os, re, subprocess, sys, tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXE = os.path.join(ROOT, 'build', 'Belthasar.exe')


def run(hz, lock, tmp):
    log = os.path.join(tmp, 'pace.log')
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_PACE_SIM='%s%s' % (hz, ',lock' if lock else ''),
               CT_PACE_LOG=log, CT_SHOTS=os.path.join(tmp, 'shot'), CT_SHOTS_AT='3600', CT_SHOTS_EXIT='1')
    env.pop('CT_NOPACE', None)
    subprocess.run([EXE, '--assets', 'ct_assets.dat', '--scene', '2'], cwd=ROOT, env=env,
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=240)
    out = subprocess.run([sys.executable, os.path.join(ROOT, 'tools', 'pace_judder.py'), log, '--hz', hz, '--from', '120'],
                         capture_output=True, text=True).stdout
    m = re.search(r'(\d+) repeat\(s\), (\d+) drop\(s\).*locked (\d+)%', out)
    if not m:
        return 'pace-lock: no result (%s)' % out.strip()
    return 'pace-lock: %s on a %s Hz screen: %s repeat(s), %s drop(s); locked %s%%' % (
        "the screen's refresh" if lock else 'the own clock', hz, m.group(1), m.group(2), m.group(3))


def main():
    with tempfile.TemporaryDirectory() as tmp:
        for hz in ('59.94', '60.06'):
            for lock in (0, 1):
                print(run(hz, lock, tmp), flush=True)


if __name__ == '__main__':
    main()
