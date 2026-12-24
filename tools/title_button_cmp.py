"""title_button_cmp.py -- the title screen's exit, one button at a time, on the rule's cartridge and on the port.

Power-on on both sides, an erased cartridge, one button (or none, or two directions) held for 40 frames from f300, on the title.
$7E:5BA1 `LDA $02 / BEQ` leaves on ANY button of the raw pad word; 5BAF `BIT #$30` sends L or R to the demo, every other one to a
new game (disasm/notes/title_intro.md sec. 6.6). Compared: the locations and the frame each begins on, the port's one frame late
at most (its keys are the cartridge's of the frame before: tools/playthrough.py port_timeline).

  python tools/title_button_cmp.py            every button
  python tools/title_button_cmp.py Down L     some of them
"""
import concurrent.futures as cf
import os
import shutil
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import playthrough as P                                      # noqa: E402

PADS = {'none': 0, 'A': 0x100, 'B': 0x1, 'X': 0x200, 'Y': 0x2, 'L': 0x400, 'R': 0x800, 'Start': 0x8, 'Select': 0x4,
        'Up': 0x10, 'Down': 0x20, 'Left': 0x40, 'Right': 0x80, 'Down+Left': 0x60}
SCRATCH = os.path.join(P.ROOT, 'build', '_titlebutton')


def side(which, name):
    P.TMP = os.path.join(SCRATCH, '%s_%s' % (which, name.replace('+', '_')))
    os.makedirs(P.TMP, exist_ok=True)
    pad = [(0, 300), (PADS[name], 40), (0, 560)] if PADS[name] else [(0, 900)]
    tl = P.oracle_timeline('boot', pad) if which == 'cartridge' else P.port_timeline('boot', pad)[0]
    print('chain ' + ' '.join('%s@%d' % (v, f) for f, v in P.chains(tl)['loc']))


def run(job):
    r = subprocess.run([sys.executable, os.path.abspath(__file__), '--side'] + list(job), capture_output=True, text=True,
                       errors='replace', timeout=600)
    line = next((ln for ln in r.stdout.splitlines() if ln.startswith('chain ')), None)
    if line is None:
        sys.exit('title-button: %s %s gave no timeline: %s' % (job[0], job[1], r.stderr[-300:]))
    return [(v.split('@')[0], int(v.split('@')[1])) for v in line.split()[1:]]


def main(argv):
    if argv[:1] == ['--side']:
        return side(argv[1], argv[2])
    names = argv or list(PADS)
    bad = [n for n in names if n not in PADS]
    if bad:
        sys.exit('title-button: no such button: %s' % ' '.join(bad))
    jobs = [(w, n) for n in names for w in ('cartridge', 'port')]
    with cf.ThreadPoolExecutor(2) as ex:
        res = dict(zip(jobs, ex.map(run, jobs)))
    good = 0
    for n in names:
        c, p = res[('cartridge', n)], res[('port', n)]
        ok = [v for v, _ in c] == [v for v, _ in p] and all(0 <= b - a <= 1 for (_, a), (_, b) in zip(c, p))
        good += ok
        print('title-button: %-9s %s -- cartridge %s | port %s' % (n, 'SAME' if ok else 'DIFFERENT', *(
            ' '.join('%s@%d' % x for x in s) for s in (c, p))))
    print("title-button: %d of %d leave the title as on the cartridge" % (good, len(names)))
    shutil.rmtree(SCRATCH, ignore_errors=True)


if __name__ == '__main__':
    main(sys.argv[1:])
