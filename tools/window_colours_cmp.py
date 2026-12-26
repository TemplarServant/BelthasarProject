#!/usr/bin/env python3
r"""The eight windows of Config with no ROM file beside the game: every place that draws one, against the cartridge.

    python tools/window_colours_cmp.py [COLOUR ...]          # 0-7 (default: all)

$2991 & 7 is the window. Its tiles are FF/9E10 + v * 0x280 and its colours FF/B210 + v * 16. A location's load copies $1E bytes
of colours from FF/B212 + v * 16 (C0/70E9-7107): two records, so the last window reads to FF/B29F, past the eight. The port runs
with CT_NO_ROM=1, as a player's does, so a byte ct_assets.dat lacks is missing here too. Each colour:

  load    a sound save with that window, picked on the Load screen: the page's row 0 and its copy ($7E:2000, $7E:2200)
  box     the menu's Config changes the window and closes (the field's reload), then the tent keeper talks: the box's frame
  menu    the menu opened and every tab passed in that window
  shop    the fair merchant's shop: the main window, the buy list, the quantity, the sell list
  naming  Marle's naming screen (tools/naming_cmp.py)
  fight   the Dragon Tank's fight after the ROM's own load in that window: the strip (tools/battle_hud_strip_cmp.py)

    window 7: load 0 byte(s), box 0 px, menu 0 frame(s), shop 0 px, naming 0 frame(s), fight 0 px differ
    window-colours: 8 window(s), 0 differ, 0 read(s) ct_assets.dat has no table for

disasm/notes/textbox.md, "Window colour schemes".
"""
import glob
import os
import re
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import battle_hud_strip_cmp as hud  # noqa: E402
import boot_loader_cmp as boot  # noqa: E402
import dragon_tank_cmp as tank  # noqa: E402
import menu_audit_cmp as menu  # noqa: E402
import shop_screen_cmp as shop  # noqa: E402
from ctlib import fb  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CT = os.path.join(ROOT, 'build', 'ct.exe')
WORK = os.path.join('build', '_wincolours')
SAVE = 'saves/public/fantasyanime/ctsave05-prehistoric.srm'
TELE = 'saves/field_re/tank/tele01c.state'
QUIET = dict(stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=600)


def load(v, d):
    walk = ['a'] + ['n'] * 14
    os.makedirs(boot.DIR, exist_ok=True)
    srm = boot.edited(SAVE, ['2:591=A%d' % v], None)
    own = os.path.join(d, 'load%d.srm' % v)
    os.replace(srm, own)
    os.rmdir(boot.DIR)
    end = boot.P0 + boot.STEP * (len(walk) + 1)
    pw, st = os.path.join(d, 'load_p.wram'), os.path.join(d, 'load_o.state')
    subprocess.run([menu.FIELD, '--assets', 'ct_assets.dat', '--boot', '--selftest', os.path.join(d, 'load_p.raw'), '--frames', str(end),
                    '--walkscript', 'n:198,s:1,n:%d,a:1,n:%d' % (boot.P0 - 199 + boot.STEP, end)],
                   env=dict(os.environ, CT_SRAM=own, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1',
                            CT_DUMPWRAM=pw, CT_DUMPWRAM_AT=str(end - 1)), **QUIET)
    env = dict(os.environ, CT_ORACLE_LOGICAL='1', CT_ORACLE_SRAM=own)
    subprocess.run([CT, '--fb', os.path.join(d, 'load_b.raw'), '--frames', '120'], env=dict(env, PEEK_SAVE=st), **QUIET)
    raw = os.path.join(d, 'load_o.raw')
    subprocess.run([CT, '--peek', st, raw, '--btnscript', '0:13,8:2,0:100,8:2,0:100,8:2,0:50,100:2,0:%d' % (boot.STEP * len(walk))],
                   env=env, **QUIET)
    o, p = (open(f, 'rb').read() for f in (raw + '.wram', pw))
    assert o[0x2991] & 7 == p[0x2991] & 7 == v, 'the save was not loaded: $2991 = %02X, port %02X' % (o[0x2991], p[0x2991])
    return sum(o[a + i] != p[a + i] for a in (0x2000, 0x2200) for i in range(32))


def px(of, pf, inside):
    (ow, _, o), (pw, ph, p) = fb.load(of), fb.load(pf)
    return sum(o[((y + 8) * ow + x) * 3:((y + 8) * ow + x) * 3 + 3] != p[(y * pw + x) * 3:(y * pw + x) * 3 + 3]
               for y in range(224) for x in range(256) if inside(x, y))


def box(v, d):
    s = 20 * v                                                       # (menu_audit_cmp's tbcolour, one Right a colour)
    presses = menu.P((0x200, 4), (0x80, 50), (0x80, 60), (0x80, 70), (0x100, 100), (0x20, 130), (0x80, 155), (0x100, 180),
                     *[(0x80, 205 + 20 * i) for i in range(v)], (0x1, 210 + s), (0x1, 235 + s), (0x1, 270 + s), (0x100, 380 + s))
    drive = ('saves/field_re/tent_keeper_lake.state', 'saves/field_re/tent_keeper.lakewram', 5, {}, presses, 20, 400, 540 + s)
    f = 500 + s
    menu.run_port(drive, d, os.path.join(d, 'box.thumbs'), [f], name='tbcolour')
    of = os.path.join(d, 'box_o.raw')
    menu.run_oracle(drive, of, None, f + menu.SHIFT)
    w = open(of + '.wram', 'rb').read()
    assert w[0x2991] & 7 == v, 'the Config drive left window %d' % (w[0x2991] & 7)
    return px(of, os.path.join(d, '_p_f%d.raw' % f), lambda x, y: 131 <= y < 211 and (y < 141 or y >= 203 or x < 8 or x >= 248))


def tabs(v, d):
    state, seed, scene, _, presses, f0, f1, end = menu.DRIVES['wincolour']
    drive = (state, seed, scene, {0x2991: 0xA0 | v}, presses, f0, f1, end)
    ot, pt = os.path.join(d, 'menu_o.thumbs'), os.path.join(d, 'menu_p.thumbs')
    menu.run_oracle(drive, os.path.join(d, 'menu_o.raw'), ot)
    menu.run_port(drive, d, pt, name='wincolour')
    o, p = menu.load_thumbs(ot), menu.load_thumbs(pt)
    return sum(f not in p or p[f] != o.get(f + menu.SHIFT) for f in range(f0, f1 + 1))


def trade(v, d):
    shop.OUT = os.path.abspath(os.path.join(d, 'shop'))
    at = [f for n, f in shop.MOMENTS if n in ('main', 'buy-list', 'buy-qty', 'sell-list')]
    poke = '7E2991=A%d' % v
    env = dict(os.environ, PEEK_POKE=poke, CT_ORACLE_VIRTUAL_BEAM='1')
    got = shop.port_frames([f - shop.SHIFT for f in at], extra_env={'CT_POKEWRAM': poke})
    return sum(shop.diff(shop.oracle_frame(f, env=env), got[f - shop.SHIFT]) for f in at)


def naming(v, d):
    r = subprocess.run([sys.executable, 'tools/naming_cmp.py', 'marle', '--colour', str(v)], capture_output=True, text=True, timeout=600)
    m = re.search(r': (\d+) of \d+ frame\(s\) differ', r.stdout)
    return int(m[1]) if m else -1


def fight(v, d):
    env, t, st = dict(os.environ, CT_ORACLE_LOGICAL='1'), os.path.join(d, 'tele.state'), os.path.join(d, 'tank.state')
    subprocess.run([CT, '--teleport', '28', '44', '9', '2', '--from', TELE, '--method', 'jmp', '--frames', '60', '--out', t],
                   env=dict(env, PEEK_POKE='2991=8%d' % v), **QUIET)
    left, script = 3000, []
    for part in tank.drive().split(','):
        key, n = part.split(':')
        n = min(int(n), left)
        if n:
            script.append('%s:%d' % (key, n))
        left -= n
    subprocess.run([CT, '--peek', t, os.path.join(d, 'tank.raw'), '--frames', '3000', '--btnscript', ','.join(script)],
                   env=dict(env, PEEK_SAVE=st), **QUIET)
    m = re.search(r'px (\d+)/(\d+) identical', '\n'.join(hud.compare(st, 2, None, 'window%d' % v)))
    return int(m[2]) - int(m[1]) if m else -1


PLACES = [('load', load, 'byte(s)'), ('box', box, 'px'), ('menu', tabs, 'frame(s)'), ('shop', trade, 'px'), ('naming', naming, 'frame(s)'),
          ('fight', fight, 'px')]


def one(v):
    d = os.path.join(WORK, 'c%d' % v)
    os.makedirs(d, exist_ok=True)
    said = []
    for name, run, unit in PLACES:
        for f in glob.glob(os.path.join(d, '*')):                    # (a run that writes nothing is not graded on another's files)
            if os.path.isfile(f):
                os.remove(f)
        said.append('%s %d %s' % (name, run(v, d), unit))
    print('window %d: %s differ' % (v, ', '.join(said)))


def main():
    os.chdir(ROOT)
    os.makedirs(WORK, exist_ok=True)
    os.environ['CT_NO_ROM'] = '1'
    if sys.argv[1:2] == ['--one']:
        return one(int(sys.argv[2]))
    for f in glob.glob(os.path.join(WORK, 'miss_*.txt')):
        os.remove(f)
    colours = [int(a) & 7 for a in sys.argv[1:]] or list(range(8))

    def run(v):
        env = {'CT_%s_MISSLOG' % k: os.path.abspath(os.path.join(WORK, 'miss_%s_%d_%%d.txt' % (k, v))) for k in ('ROMVIEW', 'LZ')}
        r = subprocess.run([sys.executable, os.path.abspath(__file__), '--one', str(v)], env=dict(os.environ, **env), capture_output=True, text=True,
                           timeout=1500)
        return r.stdout.strip() or 'window %d: WRONG: %s' % (v, (r.stderr.strip().splitlines() or ['nothing said'])[-1])
    bad = 0
    with ThreadPoolExecutor(4) as ex:
        for line in ex.map(run, colours):
            bad += any(n != '0' for n in re.findall(r' (-?\d+) (?:byte|px|frame)', line)) or 'WRONG' in line
            print(line, flush=True)
    reads = [(os.path.basename(f), line) for f in sorted(glob.glob(os.path.join(WORK, 'miss_*.txt'))) for line in open(f).read().splitlines()
             if 'Belthasar' in line]
    for f, line in reads[:8]:
        print('  %s: %s' % (f, line))
    print('window-colours: %d window(s), %d differ, %d read(s) ct_assets.dat has no table for' % (len(colours), bad, len(reads)))


if __name__ == '__main__':
    sys.exit(main())
