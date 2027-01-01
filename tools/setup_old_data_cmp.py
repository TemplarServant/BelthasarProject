#!/usr/bin/env python3
r"""The setup screen says why the game's data is made again (src/platform/launcher_ui.cpp, src/platform/launcher.c CtLauncherOldData).

    python tools/setup_old_data_cmp.py [--png]

Opens the real screen (CT_LAUNCHER_SHOT, no CT_LAUNCHER_DEMO: a hidden window, four frames, one picture) at the
smallest size the window takes, on data folders of its own, each with a save in it:

    old          data another version made, no ROM: the first page, with the reason
    old+rom      the same with the ROM beside it: the setup starts by itself, with the reason
    none         no data (a first start): the first page, no reason to give
    none+rom     no data, the ROM there (an unfinished setup): the setup starts, no reason to give
    cut          another version's data cut short: not known to be another version's, no reason given
    noise        a file that is no container: the same
    renewed      another version's data and the ROM; the setup makes the data new and then fails: the last page no longer
                 says that the data is another version's

"Data another version made" is a container with nothing but a revision stamp that is not this build's. The setup it
starts is a stand-in (CT_SETUP_KIT) that prints one step and waits: no data is made, and the screen stops it as it
closes. For each folder: the page, the reason (`why`), whether the page ends above the buttons, and whether the save and
the old data are still the bytes that were put there. Every case runs in a folder of the same name, which the screen
shows, so the pictures of `old` and `none` can differ by the reason alone. No display is needed (SDL's dummy driver).
--png keeps the pictures in build/_setup_old/.
"""
import os
import re
import shutil
import struct
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BUILD = os.environ.get('CT_BUILD_DIR') or 'build'
OUT = os.path.join(ROOT, BUILD, '_setup_old')
ROM = 'Chrono_Trigger_USA_SNES.sfc'
T_REVISION = 38
SAVE = bytes((i * 7 + 3) & 0xFF for i in range(0x2000))
KIT = "import time\nprint('setup: progress 1/4', flush=True)\nprint('setup: a stand-in', flush=True)\ntime.sleep(20)\n"

RENEW = "open(%r, 'wb').write(%r)\nprint('setup: a stand-in that fails', flush=True)\nraise SystemExit(1)\n"


def revision():
    with open(os.path.join(ROOT, 'src', 'data_revision.h'), encoding='utf-8') as f:
        return int(re.search(r'#define\s+CT_DATA_REVISION\s+(0x[0-9A-Fa-f]+)', f.read()).group(1), 16)


def container(stamp):
    """ct_assets.dat with one entry: the revision stamp (assets.h)."""
    with open(os.path.join(ROOT, 'ct_assets.dat'), 'rb') as f:
        head = f.read(8)                                    # the magic and the format's version
    return head + struct.pack('<I', 1) + struct.pack('<IIII', T_REVISION, 0, 28, 8) + struct.pack('<Q', stamp)


def shot(name, data, rom, renew=None):
    d = os.path.join(OUT, 'data')
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(d)
    files = {'ct_sram.srm': SAVE}
    if data:
        files['ct_assets.dat'] = data
    for n, b in files.items():
        with open(os.path.join(d, n), 'wb') as f:
            f.write(b)
    if rom:
        shutil.copyfile(os.path.join(ROOT, ROM), os.path.join(d, ROM))
    bmp = os.path.join(OUT, name.replace('+', '_') + '.bmp')
    kit = os.path.join(OUT, 'kit')
    env = {k: v for k, v in os.environ.items() if k not in ('CT_NOPACE', 'CT_LAUNCHER_DEMO', 'CT_LAUNCHER_ENDED')}
    env.update(CT_DATA_DIR=d, CT_LAUNCHER_SHOT=bmp, CT_LAUNCHER_SMALL='1', CT_SETUP_KIT=kit, CT_PYTHON=sys.executable,
               SDL_AUDIODRIVER='dummy', SDL_VIDEODRIVER='dummy',
               CT_SETUP_ORACLE=os.path.join(kit, 'tools', 'setup.py'),
               APPDATA=os.path.join(OUT, 'home'), XDG_DATA_HOME=os.path.join(OUT, 'home'))    # (no older version's folder)
    with open(os.path.join(kit, 'tools', 'setup.py'), 'w', encoding='utf-8') as f:
        f.write(KIT if renew is None else RENEW % (os.path.join(d, 'ct_assets.dat'), renew))
    if renew is not None:
        env['CT_LAUNCHER_ENDED'] = '1'
        files['ct_assets.dat'] = renew
    r = subprocess.run([os.path.join(ROOT, BUILD, 'Belthasar.exe')], cwd=OUT, env=env, capture_output=True, text=True,
                       encoding='utf-8', errors='replace', timeout=60)
    m = re.search(r'^launcher: page (\w+), why (.*), room (-?\d+) px$', r.stdout, re.M)
    if not m:
        return 'no picture (exit %d) %s' % (r.returncode, (r.stdout + r.stderr)[-300:].strip()), b''
    kept = all(open(os.path.join(d, n), 'rb').read() == b for n, b in files.items())
    pic = open(bmp, 'rb').read() if os.path.exists(bmp) else b''
    return 'page %s, %s, %s, %s' % (m.group(1), 'says why' if m.group(2) != '-' else 'nothing to say',
                                    'fits' if int(m.group(3)) >= 0 else 'under the buttons',
                                    'files kept' if kept else 'FILES CHANGED'), pic


def main():
    shutil.rmtree(OUT, ignore_errors=True)
    os.makedirs(os.path.join(OUT, 'kit', 'tools'))
    os.makedirs(os.path.join(OUT, 'home'))
    want = {'old': 'page choose, says why, fits, files kept', 'old+rom': 'page running, says why, fits, files kept',
            'none': 'page choose, nothing to say, fits, files kept',
            'none+rom': 'page running, nothing to say, fits, files kept',
            'cut': 'page choose, nothing to say, fits, files kept',
            'noise': 'page choose, nothing to say, fits, files kept',
            'renewed': 'page failed, nothing to say, fits, files kept'}
    old = container(0x0123456789ABCDEF)
    data = {'old': old, 'old+rom': old, 'cut': old[:-3], 'noise': b'not a container ' * 64,
            'renewed': old}
    bad, pics = 0, {}
    for name in want:
        got, pics[name] = shot(name, data.get(name), name.endswith('+rom') or name == 'renewed',
                               container(revision()) if name == 'renewed' else None)
        bad += got != want[name]
        print('setupold: %-9s %s%s' % (name, got, '' if got == want[name] else '   (wanted: %s)' % want[name]))
    drawn = bool(pics['old']) and bool(pics['none']) and pics['old'] != pics['none']
    bad += not drawn
    print('setupold: the reason is in the picture: %s' % ('yes' if drawn else 'NO'))
    print('setupold: %d wrong' % bad)
    if '--png' in sys.argv:
        shutil.rmtree(os.path.join(OUT, 'data'), ignore_errors=True)     # (the ROM's copy goes)
    else:
        shutil.rmtree(OUT, ignore_errors=True)              # (the ROM's copy goes)
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
