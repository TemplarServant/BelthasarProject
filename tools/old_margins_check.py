#!/usr/bin/env python3
"""A ct_wide.dat this version does not read is said over the picture, once, and only when the player asked for the margins.

    python tools/old_margins_check.py

Belthasar with no visible window (CT_OVERLAY_SHOT) at the title, with a margins file made here (a header, no Steam data) and
options of its own: which runs say it, and that the picture then has the notice. (How a notice is drawn:
tools/touch_draw_check.py.) Needs third_party/imgui.
"""
import os
import re
import struct
import subprocess
import sys
import tempfile

import src_tree

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXE = os.path.join(ROOT, 'build', 'Belthasar.exe' if os.name == 'nt' else 'Belthasar')


def main():
    src = open(os.path.join(ROOT, src_tree.find('widext.c')), encoding='utf-8').read()
    version = int(re.search(r'rd32\(d \+ 4\) != (\d+)\)', src).group(1))
    head = lambda v: b'CTWD' + struct.pack('<IIII', v, 0, 0, 0)
    on = 'widescreen=16:9\nsteam_margins=1\n'
    cases = [('an older file', head(version - 1), on, 'was made by another version of Belthasar'),
             ('a newer file', head(version + 1), on, 'was made by another version of Belthasar'),
             ('a damaged file', b'CTWD', on, 'is damaged'),
             ("this version's file", head(version), on, None),
             ('no file', None, on, None),
             ('an older file, the margins off', head(version - 1), 'widescreen=16:9\nsteam_margins=0\n', None),
             ('an older file, the widescreen off', head(version - 1), 'widescreen=off\nsteam_margins=1\n', None)]
    bad, pics = 0, {}
    with tempfile.TemporaryDirectory(prefix='old_margins_') as tmp:
        for name, data, options, expect in cases:
            wide, ini, shot = (os.path.join(tmp, n) for n in ('ct_wide.dat', 's.ini', 'shot.bmp'))
            for p in (wide, shot):
                if os.path.exists(p):
                    os.remove(p)
            if data is not None:
                open(wide, 'wb').write(data)
            open(ini, 'w').write('[video]\nvsync=0\n' + options)
            env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', CT_SRAM_FRESH='1',
                       CT_SRAM=os.path.join(tmp, 's.srm'), CT_SETTINGS=ini, CT_WIDE_DAT=wide, CT_OVERLAY_SHOT=shot + '@40:9')
            r = subprocess.run([EXE, '--assets', 'ct_assets.dat', '--boot'], cwd=ROOT, env=env, capture_output=True, text=True,
                               errors='replace', timeout=120)
            said = re.findall(r'^steam margins: ct_wide\.dat (.*)$', r.stdout, re.M)
            pics[name] = open(shot, 'rb').read() if os.path.exists(shot) else None
            ok = said == ([expect] if expect else []) and pics[name] is not None
            bad += not ok
            print('old-margins: %s: %s%s' % (name, 'said once, it ' + said[0] if len(said) == 1 else 'nothing said' if not said else said, '' if ok else '  WRONG'))
    seen = pics['an older file'] != pics['no file'] and pics["this version's file"] == pics['no file']
    bad += not seen
    print('old-margins: the notice is on the picture, and only then: %s' % ('yes' if seen else 'NO'))
    print('old-margins: ' + ('OK' if not bad else 'FAIL (%d)' % bad))
    return bad != 0


if __name__ == '__main__':
    sys.exit(main())
