#!/usr/bin/env python3
"""The field sprites' ids across a debug snapshot (F5, a walk, F9) -- a check.

    python tools/field_ids_f9.py <scene> [<play script> <F5 frame> <F9 frame>]

Runs build/Belthasar.exe with CT_IDCHECK=1 (docs/DEBUG_SURFACE.md) and CT_DEBUG_KEYS: F5 on field frame 200, the lead
walks right, F9 on frame 300, on to frame 600 (or as given). The run stands in a folder of its own, because F5 writes its files
(`ct_debug.state` among them, the one F9 reads) into the current one. Prints `field-ids-f9: loaded` once the snapshot was
read back, and the `idcheck:` lines.
"""
import os
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def main():
    play, f5, f9 = sys.argv[2:5] if len(sys.argv) > 4 else ('w:210;r:40;w:400', '200', '300')
    exe, assets = (os.path.join(ROOT, *p) for p in (('build', 'Belthasar.exe'), ('ct_assets.dat',)))
    with tempfile.TemporaryDirectory() as d:
        env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', CT_IDCHECK='1',
                   CT_DEBUG_KEYS='f5@%s,f9@%s' % (f5, f9), CT_SHOTS_LUMA='1', CT_SHOTS='s', CT_SHOTS_AT='600', CT_SHOTS_EXIT='1',
                   CT_ROM=os.environ.get('CT_ROM') or os.path.join(ROOT, 'Chrono_Trigger_USA_SNES.sfc'))
        r = subprocess.run([exe, '--assets', assets, '--scene', sys.argv[1], '--play', play], cwd=d, env=env,
                           capture_output=True, text=True, errors='replace', timeout=100)
    print('field-ids-f9: ' + ('loaded' if '[debug] F9: loaded ct_debug.state' in r.stderr else 'the snapshot was not read back'))
    print('\n'.join(l for l in r.stdout.splitlines() if l.startswith('idcheck:')))


main()
