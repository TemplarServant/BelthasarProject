#!/usr/bin/env python3
r"""Start's pause, on the field and in a fight: the port against the rule's cartridge (disasm/notes/start_pause.md).

    python tools/start_pause_cmp.py field|fight [--drive NAME ...] [-v]

Every drive presses Start, lets the pause stand with buttons pressed meanwhile, and presses Start again.

  field  C0/18D9. `walk`: from standing, left held as it ends; the music goes on. `press`: L pressed
         on the frame that ends it is not latched ($0150). `text`: while a box writes its text,
         Confirm pressed inside. `scene`: over the boxes of a scene that holds the control ($011F = 0), no pause. `door`: half
         way down the fade of an exit. `black`: on the exit's black frame, the one before the load.
  fight  D1/E80C and CD/3E44, on GATO's fight. `idle`: a cursor press inside is kept for the resume, and Party (the windows'
         side) is held across it. `action`: while a blow's damage number moves. `held`: Start held down pauses once. `boot`:
         Start pressed over and over from the fight's first frames: the band's arrival decides when it is first obeyed
         ($CE16). `demo`: a demo's flag (bit 5 of $CD27, poked on both sides) refuses it. `victory`: in the cheer, on the first
         box and after it (GATO's last hit point poked on both sides). `blow`, `blow2`: a pause inside a blow (two in the second),
         followed through the hit, the blow's end and the enemy's answer: hit points, roll cursors ($26, $B3E6), $A013. `wake`: a different key on every frame across the
         two ends of the stretch where the fight's NMI reads no pad ($7E = 0, CD/09F1): pad_readers.md. `side`: Party held from
         before that stretch to past its end; `tap`: let go inside it. Either way $F8 keeps it to the end and CD/092F moves the
         side on the first frame that hears it, f279, once (`side2`, `tap2`: the windows begin at the top). `sideL`, `sideR`,
         `nobody`, `nobody2`: L, R or no button held there, and the side stays.

The watched bytes are compared on every frame, the pictures on the frames named (the port's frame f is the cartridge's f + 2
on the field and f + 1 in a fight, paused or not).

    start-pause: <place> <drive>: paused f<a>-<b> .., <n> frames, 0 differ, <n> pictures, 0 differ[, music ..]
"""
import argparse
import os
import sys
from concurrent.futures import ThreadPoolExecutor

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import button_map_cmp as B  # noqa: E402  (the drive, on both sides)
from ctlib import lake  # noqa: E402  (a state's VRAM)

FIELD = [(0x0407, 1), (0x0400, 3), (0x0119, 1), (0x0111, 1), (0x011F, 1), (0x0126, 1), (0x0134, 2), (0x0150, 2), (0x0153, 1),
         (0x0158, 2), (0x01F8, 1), (0x00F0, 1), (0x1800, 8), (0x1880, 8), (0x1E00, 2)]
DOOR = [(0x0407, 1), (0x0400, 3), (0x0119, 1), (0x0100, 2)]   # (the load's own bytes are not this tool's)
FIGHT = [(0x0407, 1), (0x0400, 3), (0x01F8, 1), (0xCD02, 1), (0xCE16, 1), (0xBB00, 1), (0xCA24, 1), (0xCCEA, 4), (0x00EE, 2),
         (0x1E00, 2), (0x95DB, 4), (0x99CF, 1), (0xA013, 1), (0xCA21, 1), (0xCD27, 1), (0x007C, 2)]
BLOW = FIGHT + [(0x5E30 + 0x80 * c, 4) for c in range(11)] + [(0x0026, 1), (0xB3E6, 1)]   # every hit point, the two roll cursors

PARTY3 = ('saves/battle_re/party3_field.state', 'saves/battle_re/party3_field.lakewram', 130, {})
CHOICE = ('saves/field_re/s439_marle_choice_lake.state', 'saves/field_re/s439_marle_choice.lakewram', 439, {})
TALK = ('saves/field_re/scene7_talk_obj13.state', 'saves/field_re/scene7_talk_obj13.lakewram', 7, {})
STAIRS = ('saves/field_re/scene468_stairs_to_120.state', None, 468, {})
GATO = B.PLACES['fight']['attack'][1]
PAD = [(0x00F0, 2), (0x00F2, 2), (0x00F8, 2), (0xCC97, 2), (0xCC99, 2), (0xCC9B, 2), (0x00EE, 2), (0xCA21, 1), (0x00EC, 1), (0xCA23, 1),
       (0xCD02, 1), (0xCD03, 1), (0x0400, 3)]
KEYS = [(k, 1) for k in ('confirm', 'cancel', 'party', 'up', 'down', 'left', 'right', 'menu') * 2]
START = ('Start', 2)


def attack(wait):
    return [('confirm', 8), ('-', 640), ('confirm', 2), ('-', 24), ('confirm', 2), ('-', wait), START, ('-', 40), START, ('-', 40)]

POKES = {'demo': '400:CD27=20', 'victory': '600:6130=01',    # a demo fight's flag; GATO on his last hit point
         'side2': '219:2989=90', 'nobody2': '219:2989=90', 'tap2': '219:2989=90'}   # the windows at the top (bit 1 of $2989, before CF/FB7D reads it)

held = lambda key, n=100: [('confirm', 8), ('-', 200), (key, n), ('-', 160 - n)]
ARMED = (276, 279, 280, 282, 288, 292, 293, 294, 300, 340)   # (the windows come up from f279)

# place: {drive: (state, presses, watched, first frame, pictures)}
PLACES = {
    'field': {
        'walk': (PARTY3, [('-', 20), ('left', 8), START, ('-', 30), ('left', 10), ('-', 20), START, ('left', 20), ('-', 20)],
                 FIELD, 2, range(24, 108, 3)),
        'press': (PARTY3, [('-', 20), START, ('-', 20), ('L+Start', 2), ('-', 40)], FIELD, 2, ()),
        'scene': (CHOICE, [('-', 60), START, ('-', 30), ('confirm', 1), ('-', 20), START, ('-', 40), ('confirm', 1), ('-', 20)],
                FIELD, 2, range(56, 124, 3)),
        'text': (TALK, [('-', 2), ('A', 1), ('-', 37), START, ('-', 14), ('A', 2), ('-', 14), START, ('-', 40)],
                 FIELD, 2, range(36, 106, 3)),
        'door': (STAIRS, [('-', 4), ('left', 16), START, ('-', 30), START, ('-', 60)], DOOR, 2, range(8, 66, 3)),
        'black': (STAIRS, [('-', 4), ('left', 24), START, ('-', 30), START, ('-', 60)], DOOR, 2, ()),
    },
    'fight': {
        'idle': (GATO, [('confirm', 8), ('-', 660), START, ('-', 30), ('down', 2), ('-', 14), ('party', 14), ('party+Start', 2), ('party', 4), ('-', 40)],
                 FIGHT, 300, range(664, 744, 4)),
        'action': (GATO, attack(70), FIGHT, 300, range(742, 806, 4)),
        'blow': (GATO, attack(70)[:-1] + [('-', 420)], BLOW, 300, ()),
        'blow2': (GATO, attack(100)[:-1] + [('-', 12), START, ('-', 9), START, ('-', 420)], BLOW, 300, ()),
        'held': (GATO, [('confirm', 8), ('-', 660), ('Start', 60), ('-', 10), START, ('-', 20)], FIGHT, 300, ()),
        'boot': (GATO, [('confirm', 8), ('-', 260)] + [START, ('-', 19)] * 9, FIGHT, 310, ()),
        'wake': (GATO, [('confirm', 8), ('-', 206)] + KEYS[:14] + [('party', 8), ('-', 36)] + KEYS[:3] + [('Start', 2)] + KEYS[5:12] + [('party', 30), ('-', 60)],
                 PAD, 222, ()),
        'victory': (GATO, attack(125)[:5] + [('-', 162), START, ('-', 28), START, ('-', 40), START, ('-', 28), START, ('-', 153), START, ('-', 28), START, ('-', 60)],
                    FIGHT + [(0x6130, 2)], 610, range(836, 1010, 10)),
        'side': (GATO, held('party'), PAD, 222, ARMED),
        'tap': (GATO, held('party', 24), PAD, 222, ARMED),
        'tap2': (GATO, held('party', 24), PAD, 222, ARMED),
        'side2': (GATO, held('party'), PAD, 222, ARMED),
        'sideL': (GATO, held('L'), PAD, 222, ARMED),
        'sideR': (GATO, held('R'), PAD, 222, ARMED),
        'nobody': (GATO, held('-'), PAD, 222, ARMED),
        'nobody2': (GATO, held('-'), PAD, 222, ARMED),
        'demo': (GATO, [('confirm', 8), ('-', 480), START, ('-', 30), START, ('-', 20)], FIGHT, 310, ()),
    },
}


def picture(path):
    d = open(path, 'rb').read()
    if len(d) == 512 * 480 * 4:                             # the cartridge's: [pad, B, G, R], twice each way, 8 lines above
        return np.frombuffer(d, np.uint8).reshape(480, 512, 4)[::2, ::2, :0:-1][8:232].astype(int)
    w, h = (int.from_bytes(d[i:i + 4], 'little') for i in (0, 4))
    return np.frombuffer(d[8:], np.uint8).reshape(h, w, 3).astype(int)


def sound(path):
    a = np.fromfile(path, np.int16)
    return a[:len(a) // 1068 * 1068].reshape(-1, 1068)


def one(place, name, verbose):
    src, presses, watch, first, shots = PLACES[place][name]
    lag, tag = (1 if place == 'fight' else 2), 'pause_%s_%s' % (place, name)
    more = ({'PEEK_POKE_AT': POKES[name]}, {'CT_POKEWRAM_LIST': POKES[name]}) if name in POKES else ({}, {})
    if place == 'fight' and shots:                          # (the VRAM too: the fight's figures are drawn from it, battle_sim.py vram=1)
        more[1].update(lake.seed_vram_env(os.path.join(B.ROOT, src[0]), os.path.join(B.OUT, tag + '.vram')))
    c, p, _, end = B.drive('state', src, presses, watch, B.MAPS['factory'], tag, sorted({f + d for f in shots for d in (0, lag)}), more)
    s = 'start-pause: %s %s: ' % (place, name)
    if end - 1 not in c or end - 1 not in p:
        return s + 'NO DATA (cartridge %d frames, port %d)' % (len(c), len(p))
    # paused = the play clock stopped by this pause's own value (C0/18F1 FF, CD/3E52 F5), on the cartridge
    on = [f for f in range(first, end) if c[f].get(0x0407) == ('F5' if place == 'fight' else 'FF')]
    s += 'paused ' + (' '.join('f%d-%d' % (f, next(g for g in range(f, end + 1) if g not in on) - 1)
                               for f in on if f - 1 not in on) or 'never')
    bad = {a: [f for f in range(first, end - 1) if c[f].get(a) != p[f].get(a)] for a, _ in watch}
    s += ', %d frames, %d differ' % (end - 1 - first, len(set(f for b in bad.values() for f in b)))
    base = os.path.join(B.OUT, tag)
    if shots:
        px = {f: int((np.abs(picture('%s_c_f%d.raw' % (base, f + lag)) - picture('%s_f%d.raw' % (base, f))).max(2) > 8).sum()) for f in shots}
        s += ', %d pictures, %d differ' % (len(px), sum(1 for n in px.values() if n))
        if verbose:
            s += '\n  px ' + ' '.join('f%d:%d' % e for e in px.items())
    if name == 'walk':
        x, y = sound(base + '_c.pcm'), sound(base + '.pcm')
        rms = [np.sqrt((a.astype(float) ** 2).mean(1)) for a in (x, y)]   # (each side's voices start on their own sample)
        s += ', music in the pause: %d frames, %d off by 5%%' % (len(on), sum(1 for f in on if abs(rms[0][f] / max(rms[1][f], 1) - 1) > .05))
    for a, b in bad.items():
        if b:
            s += '\n  $%04X on %d from f%d: cartridge %s port %s' % (a, len(b), b[0], c[b[0]].get(a), p[b[0]].get(a))
    return s


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('place', choices=sorted(PLACES))
    ap.add_argument('--drive', nargs='+', help='only these drives')
    ap.add_argument('-v', action='store_true', help='the pixels that differ, picture by picture')
    a = ap.parse_args()
    os.chdir(B.ROOT)
    os.makedirs(B.OUT, exist_ok=True)
    if a.place == 'fight':
        os.environ['CT_WS_BATTLE_LEAD'] = '1'               # the script's word on the frame the cartridge's NMI reads it
    with ThreadPoolExecutor(3) as x:
        for s in x.map(lambda d: one(a.place, d, a.v), a.drive or PLACES[a.place]):
            print(s, flush=True)


if __name__ == '__main__':
    main()
