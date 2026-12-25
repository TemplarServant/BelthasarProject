#!/usr/bin/env python3
"""A place with no lead character ($0197 = 80) runs no lead's animation -- a check.

    python tools/no_lead_check.py

The boot's own drive, New Game picked on the Load screen: every place it stands in loads no character (`nopc: visit`), so the
lead's animation (field_nmi.c fieldLeadAnimFrame, one `[p f<N>]` line a frame under CT_PDBG) has to run on no frame. It would
write $0F01,X of an object that is not there. The picture cannot say so: the sprites on it are the ROM's OAM, which has none.
Scene 1, which has a lead, is the control: there it runs.
"""
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXE = os.path.join(ROOT, 'build', 'Belthasar.exe')
SRM = os.path.join(ROOT, 'saves', 'ct_real_save.srm')
BOOT = ['--boot', '--frames', '544', '--walkscript', 'n:198,s:1,n:125,u:1,n:19,a:1,n:199']


def run(args):
    env = dict(os.environ, CT_SRAM=SRM, CT_NAMEAS='Crono', CT_PDBG='1', SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy')
    r = subprocess.run([EXE, '--assets', 'ct_assets.dat', '--selftest'] + args, cwd=ROOT, env=env, capture_output=True, text=True,
                       errors='replace', timeout=120)
    o = r.stdout + r.stderr
    return r.returncode, len(re.findall(r'^nopc: visit', o, re.M)), len(re.findall(r'^\[p f\d+\]', o, re.M))


def main():
    rc, visits, frames = run(BOOT)
    print('no-lead: the boot, exit %d: %d place(s) with no lead, the lead\'s animation on %d frame(s)' % (rc, visits, frames))
    rc, visits, frames = run(['--scene', '1', '--frames', '60'])
    print('no-lead: scene 1, exit %d: %d place(s) with no lead, the lead\'s animation %s' % (rc, visits, 'runs' if frames else 'does not run'))


if __name__ == '__main__':
    sys.exit(main())
