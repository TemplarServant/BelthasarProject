#!/usr/bin/env python3
"""Count the repeated and the dropped frames of a paced run from its pace log (a host probe, not a ROM measure).

    python tools/pace_judder.py <log> [--hz RATE] [--from FRAME] [--own-work]

<log> is what `CT_PACE_LOG=<path>` writes (src/app/field.c hostPaceLog): a line per paced engine frame,
`frame ms presented locked queue ratio work present`. Under VSync a present comes back at a refresh of the screen, so
the presents' times on the screen's timeline say what it showed: a present that came back a refresh after the last = a new
frame at the next refresh; one that took another refresh or more = the frame before stood for that many (a REPEAT: the
scroll stops for a refresh); a frame that was not presented is a DROP (the scroll jumps two steps). --hz gives the screen's rate; without it the period is the median time between
presents. --from skips the frames before FRAME (the boot's loads). --own-work (a log made with CT_FAKE_VSYNC_HZ only)
tells apart the events a pass's own work caused -- its work and its present took more than a refresh -- from the clock's.

Prints one line:
    pace-judder: N frames over S s on a H Hz screen: R repeat(s), D drop(s) = J judder event(s), one every T s;
                 locked L%; sound queue min..max B, ratio min..max
"""
import argparse, statistics, sys


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('log')
    ap.add_argument('--hz', type=float, default=0.0)
    ap.add_argument('--from', dest='frm', type=int, default=0)
    ap.add_argument('--own-work', action='store_true')
    a = ap.parse_args()
    rows = []
    for ln in open(a.log):
        p = ln.split()
        if len(p) >= 6 and int(p[0]) >= a.frm:
            rows.append((int(p[0]), float(p[1]), int(p[2]), int(p[3]), int(p[4]), float(p[5]),
                         float(p[6]) if len(p) > 7 else 0.0, float(p[7]) if len(p) > 7 else 0.0))
    if len(rows) < 3:
        sys.exit('pace-judder: the log has no frames (%s)' % a.log)
    iv = [b[1] - a_[1] for a_, b in zip(rows, rows[1:]) if a_[2] and b[2]]
    per = 1000.0 / a.hz if a.hz > 0 else statistics.median(iv)
    # Each present on the screen's timeline: `due` is when it was to come back, a refresh after the last one and pulled a
    # tenth toward each present that comes back near it; a present more than three quarters of a refresh late took the
    # next refresh (a late wake of the thread is not a missed refresh).
    repeats = stall = 0
    due = None
    for i, r in enumerate(rows):
        if not r[2]:
            continue
        if due is None or r[1] - due > 250.0:
            due = r[1]
            continue
        due += per
        missed = max(0, int(((r[1] - due) / per) + 0.25))
        if missed:
            repeats += missed
            due += missed * per
            # --own-work: the pass's own work and present ran over the refresh -- the machine's stall, which no clock
            # avoids -- and the drops that pay it back
            if a.own_work and r[6] + r[7] > per - 1.0:
                stall += missed
                j = i + 1
                while j < len(rows) and not rows[j][2] and j - i <= 3:
                    stall += 1
                    j += 1
        due += (r[1] - due) * 0.1
    drops = sum(1 for r in rows if not r[2])
    secs = (rows[-1][1] - rows[0][1]) / 1000.0
    j = repeats + drops
    locked = 100.0 * sum(r[3] for r in rows) / len(rows)
    lk = [r for r in rows if r[3]]
    snd = ('; sound queue %d..%d B, ratio %.4f..%.4f' % (min(r[4] for r in lk), max(r[4] for r in lk),
                                                        min(r[5] for r in lk), max(r[5] for r in lk))) if lk else ''
    own = (' (%d the machine\'s own stalls and their pay-back, %d the clock\'s)' % (stall, j - stall)) if a.own_work else ''
    print('pace-judder: %d frames over %.1f s on a %.2f Hz screen: %d repeat(s), %d drop(s) = %d judder event(s)%s%s; locked %.0f%%%s'
          % (len(rows), secs, 1000.0 / per, repeats, drops, j, own, ', one every %.1f s' % (secs / j) if j else '', locked, snd))


if __name__ == '__main__':
    main()
