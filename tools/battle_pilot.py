#!/usr/bin/env python3
r"""A battle pilot for route authoring: plays a fight on the rule's cartridge from a state, deciding each command from the
WRAM when a PC's command window opens, and prints the pad it pressed (the playthrough's grammar).

    python tools/battle_pilot.py <start.state> <out.state> [--heal PCT] [--max FRAMES] [--wall SECONDS]

Each step reads the cartridge's WRAM and, when a PC's window is open and idle -- `$95D5` the seat (0..2; 80 off the
fight), `$95DB` = 0 (the command row, not a submenu), `$9609` = 0 (no target select) -- picks:
  * an item (a Tonic, or a Mid Tonic for a deficit over 100 or when no Tonic is left) on the living PC with the lowest
    HP ratio, when that ratio is under --heal (default 35%) and the bag holds one: the command row `$95DC + seat`
    walked to row 2 (Item), A; then, on the next steps, the menus' own cursors: the list's (`$95E6 + $95E5` over the
    records `$1580`, five bytes each -- remembered between turns when the Config's `$A0D5` says so: the prison's guards
    met it at row 2) walked to the item, A, and the ally select's `$9614` (an index into `$99C0`) walked to that PC, A;
  * otherwise attack: row 0, A, A (the default target) -- or, with PILOT_TARGETS (enemy ids in hex, in order), row 0, A
    and the target select walked to the first living one. Options:
      PILOT_TECH (seats, `0,1`): the seat's first tech instead of the attack while its MP holds 2;
      PILOT_TECHROW (`seat:row`): another row of the seat's list, walked down from its top;
      PILOT_TECHON (enemy ids in hex): the tech only on those targets, an attack on the others;
      PILOT_DUAL (`a:b:row:mpA:mpB`, comma-separated): a double tech from seat a's window when seat b is ready (gauge 0,
        no command given) and both MPs hold -- Tech, the list `row` rows from its top -- idling the window (at most 400
        frames) while b's gauge still runs;
      PILOT_HEAL (percent): moves the heal threshold;
      PILOT_HEALTECH (`seat:row`): heals the lowest PC under it with that row of the seat's tech list (Aura) before any
        item;
      PILOT_ETHER (MP): an Ether to the PC whose MP falls under it;
      PILOT_HEALITEMS (item ids in hex, in order, `BF,C3`): one of these to the lowest PC under the heal threshold, the
        first the bag still holds, before the Tonics (a late party carries Full Tonics and Elixirs, no Tonic);
      PILOT_ONLY: with PILOT_TARGETS, no attack while none of them lives -- the window idles instead of taking the
        game's default target (a boss's hands); heals still go;
      PILOT_HOLD (`addr:val`, hex): holds every attack while that WRAM byte reads the value (a counter stance); heals
        still go;
      PILOT_PRIO (`seat:row:addr:val`, addr/val hex): the seat takes that tech row on the target while the byte reads the
        value, before the heals;
      PILOT_SOFT (`seat:row:off:val`, off/val hex): the seat takes that tech row on the target while the byte at `off`
        of the target's own block is not the value, before the heals;
      PILOT_BUFF (`seat:row:ally`, comma-separated): the seat's tech row on that ally, once each, after the softening;
      PILOT_HOLDHEAL (percent): turns the hold into a heal threshold while the byte reads the value (a window with nobody
        under it attacks: an idled window keeps the next seat's from opening);
      PILOT_HOLDITEM (item id, hex): spends such a window on that item on its own PC instead;
      PILOT_RUN: holds L+R the whole fight (the party runs away) and picks nothing -- in a fight that allows it ($2989
        bit 7 clear; otherwise it is fought).
Presses are 2 frames with 10-frame gaps (the menu reads one key per 4-frame pass). A submenu or target select still open
after 12 steps (a press that missed its pass) is backed out with B. Between decisions it idles 4 frames; it stops when
control is back on the field ($011F != 0), after --max frames, or after --wall seconds of wall clock (default 1200: one
try at a fight is 20 minutes at most; playthrough.py's walk keeps each fight's first state in
build/_playthrough/fight_start.state to try it again from). Combatant blocks: `$5E2D + c * 0x80`, the current HP at
+3, the max at +5. The bag: `$2400` ids / `$2500` counts; the battle's list shows the usable items in bag order (the
Pendant is not one).

This is an authoring tool: the route it writes is the cartridge's own play, compared with the port like any other leg.
playthrough.py's route_walk uses Pilot for the fights it meets.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

TONIC = 0xBD
MIDTONIC = 0xBE
REVIVE = 0xC7
ETHER = 0xC0
MIDETHER = 0xC1
FROG = 4                                 # the character id at $2980 + seat
USABLE = set(range(0xBD, 0xD0))           # the battle's item list: the consumables (Tonic BD .. ), not the Pendant D6


def rd16(w, a):
    return w[a] | (w[a + 1] << 8)


def press(seq):
    out = []
    for k in seq:
        out += [(k, 2), (0, 10)]
    return out


def walk(cur, want):
    return [0x20] * (want - cur) if want > cur else [0x10] * (cur - want)


def in_fight(w):
    return w[0x95D5] != 0x80


class Pilot:
    def __init__(self, heal=0.35):
        self.heal, self.spent, self.stuck, self.revived = heal, 0, 0, 0
        self.spentMid, self.goal, self.pending = 0, None, {}
        self.spentEther, self.pendingMp = 0, set()
        h = os.environ.get('PILOT_HOLD', '')
        self.hold = tuple(int(v, 16) for v in h.split(':')) if h else None
        self.prefer = [int(x, 16) for x in os.environ.get('PILOT_TARGETS', '').split(',') if x]
        self.techs = [int(x) for x in os.environ.get('PILOT_TECH', '').split(',') if x]
        self.duals = [[int(x) for x in d.split(':')] for d in os.environ.get('PILOT_DUAL', '').split(',') if d]
        self.healtech = dict((int(a), int(b)) for a, b in (d.split(':') for d in os.environ.get('PILOT_HEALTECH', '').split(',') if d))
        self.techrow = dict((int(a), int(b)) for a, b in (d.split(':') for d in os.environ.get('PILOT_TECHROW', '').split(',') if d))
        self.prio = [[int(x, 16) if i >= 2 else int(x) for i, x in enumerate(d.split(':'))]
                     for d in os.environ.get('PILOT_PRIO', '').split(',') if d]
        self.soft = [[int(x, 16) if i >= 2 else int(x) for i, x in enumerate(d.split(':'))]
                     for d in os.environ.get('PILOT_SOFT', '').split(',') if d]
        self.buff = [[int(x) for x in d.split(':')] for d in os.environ.get('PILOT_BUFF', '').split(',') if d]
        self.waited = 0                                           # frames a window has idled for its partner's gauge
        self.busy = set()                                         # seats given a command whose gauge has not reloaded yet
        self.healitems = [int(x, 16) for x in os.environ.get('PILOT_HEALITEMS', '').split(',') if x]
        self.stock = {}                                          # PILOT_HEALITEMS: an item's count at first sight less those chosen
        if os.environ.get('PILOT_HEAL'):                          # (route_walk's pilot takes the default threshold)
            self.heal = float(os.environ['PILOT_HEAL']) / 100

    def decide(self, w):
        seat = w[0x95D5]
        heal = self.heal
        if self.hold and w[self.hold[0]] == self.hold[1] and os.environ.get('PILOT_HOLDHEAL'):
            heal = max(heal, float(os.environ['PILOT_HOLDHEAL']) / 100)
        pcs = [s for s in range(3) if w[0x2980 + s] < 0x80]
        lives = []
        for s in pcs:
            b = 0x5E2D + s * 0x80
            hp, mx = rd16(w, b + 3), rd16(w, b + 5)
            if hp > 0 and mx > 0:
                lives.append((hp / mx, s))
        row = w[0x95DC + seat]
        # PILOT_SOFT (`seat:row:off:val`, off/val hex): the seat's tech row on the chosen enemy while the byte at `off` of
        # that enemy's own block is NOT val -- Retinite's parts take blows only while a water spell holds $3E at 7F
        for sf in self.soft:
            tg = self.target(w)
            if seat == sf[0] and tg is not None and w[0x5E2D + tg * 0x80 + sf[2]] != sf[3] and rd16(w, 0x5E2D + seat * 0x80 + 7) >= 2:
                self.goal = ('tech', tg, sf[1])
                return 'soften->%d' % tg, press(walk(row, 1) + [0x100])
        # PILOT_BUFF (`seat:row:ally`, comma-separated, in order): the seat's tech row on that ally's seat, once each (Haste)
        for bf in self.buff:
            if seat == bf[0] and rd16(w, 0x5E2D + bf[2] * 0x80 + 3) > 0 and rd16(w, 0x5E2D + seat * 0x80 + 7) >= 6:
                self.buff.remove(bf)
                self.goal = ('tech', bf[2], bf[1])
                return 'buff->%d' % bf[2], press(walk(row, 1) + [0x100])
        for pr in self.prio:
            # PILOT_PRIO (`seat:row:addr:val`, comma-separated; addr and val hex): while that WRAM byte reads the value, the
            # seat takes that row of its tech list on the chosen enemy (its MP holding 2) before anything else
            # -- MasaMune's charge ($37 of its block = 1 after an attack: its next turn is the Tornado unless Slash hits it)
            if seat == pr[0] and self.target(w) is not None and w[pr[2]] == pr[3] and rd16(w, 0x5E2D + seat * 0x80 + 7) >= 2:
                self.goal = ('tech', self.target(w), pr[1])
                return 'prio->%d' % self.target(w), press(walk(row, 1) + [0x100])
        bag = [(w[0x2400 + i], w[0x2500 + i]) for i in range(0x100) if w[0x2400 + i] in USABLE and w[0x2500 + i]]
        row = w[0x95DC + seat]
        tonics = sum(n for iid, n in bag if iid == TONIC) - self.spent      # chosen ones the bag may not show yet
        order = [seat] + [s for _, s in sorted(lives, key=lambda t: t[1]) if s != seat]
        dead = [s for s in pcs if rd16(w, 0x5E2D + s * 0x80 + 3) == 0 and s != seat and s not in self.pending]
        revives = [i for i, (iid, _) in enumerate(bag) if iid == REVIVE]
        if dead and revives and self.revived < sum(n for iid, n in bag if iid == REVIVE):
            # a fallen ally: a Revive (the ally list holds every party member, the user first, then seat order)
            allord = [seat] + [s for s in pcs if s != seat]
            self.revived += 1
            self.goal = (REVIVE, dead[0])
            self.pending[dead[0]] = 0                             # (another window does not revive the same PC)
            return 'revive->%d' % dead[0], press(walk(row, 2) + [0x100])
        hd = [int(x) for x in os.environ.get('PILOT_HEALDUAL', '').split(':') if x]
        if len(hd) == 4 and lives and seat == hd[0] and min(lives)[0] < hd[3] / 100:
            # PILOT_HEALDUAL (`a:b:row:pct`): a party-wide double heal (Crono and Marle's Aura Whirl) from seat a's window
            # while anyone is under pct -- seat b alive and ready (gauge 0, no command yet), the MPs 2 and 1: Tech, the
            # list's top and `row` rows down, A, and A on the party-wide target; b still charging: the window idles
            b = hd[1]
            if b in [s for _, s in lives] and rd16(w, 0x5E2D + seat * 0x80 + 7) >= 2 and rd16(w, 0x5E2D + b * 0x80 + 7) >= 1:
                if w[0xAFAB + b] == 0 and b not in self.busy:
                    self.waited = 0
                    return 'healdual', press(walk(row, 1) + [0x100]) + [(0, 6)] + \
                        press([0x10] * 8 + [0x20] * hd[2] + [0x100]) + [(0, 6)] + press([0x100])
                if self.waited < 400:
                    self.waited += 4
                    return 'wait', [(0, 4)]
        ef = os.environ.get('PILOT_ELEMFIRST')
        if ef and lives and min(lives)[0] >= float(ef) / 100:
            # PILOT_ELEMFIRST (percent): a seat of PILOT_TECHELEM whose element the target leaves open casts before any heal
            # while nobody is under that ratio (Magus's barrier is open to one element at a time, for a few turns)
            tgt = self.target(w)
            k = dict((int(a), int(b)) for a, b in (d.split(':') for d in os.environ.get('PILOT_TECHELEM', '').split(',') if d))
            if tgt is not None and seat in self.techs and seat in k and rd16(w, 0x5E2D + seat * 0x80 + 7) >= 2 and \
                    not (w[0x5E2D + tgt * 0x80 + 0x3F + k[seat]] & 0x80):
                self.goal = ('tech', tgt, self.techrow.get(seat, 0))
                return 'elem->%d' % tgt, press(walk(row, 1) + [0x100])
        if lives and w[0x2980 + seat] == FROG and rd16(w, 0x5E2D + seat * 0x80 + 7) >= 2:
            ratio, who = min(lives)
            if ratio < heal and who in order:
                # Frog's first tech, Slurp (one ally): row 1 (Tech), A, the list's row 0, A, the ally, A
                return 'slurp->%d' % who, press(walk(row, 1) + [0x100]) + [(0, 6)] + press([0x100]) + [(0, 6)] + \
                    press(walk(0, order.index(who)) + [0x100])
        # a heal already chosen for a PC whose HP has not moved since is still on its way (the queue's other seat): not twice
        for s in list(self.pending):
            if rd16(w, 0x5E2D + s * 0x80 + 3) != self.pending[s]:
                del self.pending[s]
        lives = [(r, s) for r, s in lives if s not in self.pending]
        if lives and seat in self.healtech and rd16(w, 0x5E2D + seat * 0x80 + 7) >= 2:
            ratio, who = min(lives)
            if ratio < heal:
                # PILOT_HEALTECH (`seat:row`): a one-ally healing tech (Marle's Aura) on the lowest-ratio PC -- Tech, the
                # list walked to the row, A (step), the ally select walked to that PC, A
                self.goal = ('tech', who, self.healtech[seat])
                self.pending[who] = rd16(w, 0x5E2D + who * 0x80 + 3)
                return 'healtech->%d' % who, press(walk(row, 1) + [0x100])
        if lives and self.healitems and min(lives)[0] < heal:
            who = min(lives)[1]
            for iid in self.healitems:
                have = sum(n for i, n in bag if i == iid)
                if min(have, self.stock.setdefault(iid, have)) > 0:       # (the bag may not show a chosen one yet)
                    self.stock[iid] -= 1
                    self.goal = (iid, who)
                    self.pending[who] = rd16(w, 0x5E2D + who * 0x80 + 3)
                    return 'item %02X->%d' % (iid, who), press(walk(row, 2) + [0x100])
        if lives:
            ratio, who = min(lives)
            mids = sum(n for iid, n in bag if iid == MIDTONIC) - self.spentMid
            if ratio < heal and (tonics > 0 or mids > 0):
                b = 0x5E2D + who * 0x80
                big = rd16(w, b + 5) - rd16(w, b + 3) > 100          # a Mid Tonic (200) for a deficit a Tonic (50) leaves
                use = MIDTONIC if (mids > 0 and (big or tonics <= 0)) else TONIC
                if use == TONIC: self.spent += 1
                else: self.spentMid += 1
                self.goal = (use, who)
                self.pending[who] = rd16(w, 0x5E2D + who * 0x80 + 3)
                return '%s->%d' % ('midtonic' if use == MIDTONIC else 'tonic', who), press(walk(row, 2) + [0x100])
        eid = MIDETHER if any(iid == MIDETHER for iid, _ in bag) else ETHER      # a Mid Ether when the bag has one
        if os.environ.get('PILOT_ETHER') and lives and self.spentEther < sum(n for iid, n in bag if iid in (ETHER, MIDETHER)):
            # PILOT_ETHER (MP): an Ether on the living PC whose MP has fallen under it (the casters first: the lowest MP)
            low = sorted((rd16(w, 0x5E2D + s * 0x80 + 7), s) for _, s in lives if s not in self.pendingMp)
            if low and low[0][0] < int(os.environ['PILOT_ETHER']):
                who = low[0][1]
                self.spentEther += 1
                self.pendingMp.add(who)
                self.goal = (eid, who)
                return 'ether->%d' % who, press(walk(row, 2) + [0x100])
        self.pendingMp = {s for s in self.pendingMp if rd16(w, 0x5E2D + s * 0x80 + 7) < int(os.environ.get('PILOT_ETHER') or 0)}
        tgt = self.target(w)
        hi = int(os.environ.get('PILOT_HOLDITEM') or '0', 16)
        if self.hold and w[self.hold[0]] == self.hold[1] and hi and any(iid == hi for iid, _ in bag):
            # PILOT_HOLDITEM (an item id, hex): while the hold byte reads its value, a window with no heal to give spends the
            # turn on that item on its own PC (a Heal on a PC with no status: nothing happens) -- no hit to counter, and
            # the queue moves on to the next seat's window
            self.goal = (hi, seat)
            return 'holditem', press(walk(row, 2) + [0x100])
        if self.hold and w[self.hold[0]] == self.hold[1] and not os.environ.get('PILOT_HOLDHEAL'):
            # PILOT_HOLD (`addr:val`, hex): while that WRAM byte holds the value -- an enemy's counter stance (Heckran's
            # challenge to attack: $B1D0 = 11 from that message until the one that ends the stance) -- no attack:
            # the window idles (the battle runs on, Active)
            return 'wait', [(0, 4)]
        if tgt is None and self.prefer and os.environ.get('PILOT_ONLY'):
            return 'wait', [(0, 4)]
        for d in self.duals:
            # PILOT_DUAL (`a:b:row:mpA:mpB`, comma-separated): seat a's window with seat b alive and both MPs held -- b ready
            # (its gauge `$AFAB + b` at 0) and given no command yet: row 1 (Tech), A, the list's cursor up to its top and down
            # `row` rows (past a's single techs and the header onto the double), A, the target select next as an attack's;
            # b still charging: the window idles (the battle runs on, Active), at most 400 frames
            if seat != d[0]:
                continue
            dualon = [int(x, 16) for x in os.environ.get('PILOT_DUALON', '').split(',') if x]
            if dualon and (tgt is None or w[0xAEFF + tgt] not in dualon):
                # PILOT_DUALON (enemy ids, hex): the double tech only on those targets -- Slash's bare-handed opening
                # (F0) is fought with attacks, the MP kept for him with the sword (9F)
                continue
            b, drow, ma, mb = d[1], d[2], d[3], d[4]
            if b not in [s for _, s in lives] or rd16(w, 0x5E2D + seat * 0x80 + 7) < ma or rd16(w, 0x5E2D + b * 0x80 + 7) < mb:
                continue
            if w[0xAFAB + b] == 0 and b not in self.busy:
                self.waited = 0
                self.goal = ('attack', tgt) if tgt is not None else None
                pad = press(walk(row, 1) + [0x100]) + [(0, 6)] + press([0x10] * 8 + [0x20] * drow + [0x100])
                return 'dual->%s' % tgt, pad + ([] if tgt is not None else [(0, 6)] + press([0x100]))
            if w[0xAFAB + b] != 0 and self.waited < 400:
                self.waited += 4
                return 'wait', [(0, 4)]
        self.waited = 0
        techon = [int(x, 16) for x in os.environ.get('PILOT_TECHON', '').split(',') if x]
        # PILOT_TECHELEM (`seat:k`, comma-separated): the seat's tech only while the target's element defence k (its block
        # +0x3F + k: 0 Lightning, 1 Shadow, 2 Water, 3 Fire) has bit 7 clear -- Magus's Barrier Change opens one element
        techelem = dict((int(a), int(b)) for a, b in (d.split(':') for d in os.environ.get('PILOT_TECHELEM', '').split(',') if d))
        if tgt is not None and seat in self.techs and rd16(w, 0x5E2D + seat * 0x80 + 7) >= 2 and \
                (not techon or w[0xAEFF + tgt] in techon) and \
                (seat not in techelem or not (w[0x5E2D + tgt * 0x80 + 0x3F + techelem[seat]] & 0x80)):
            # PILOT_TECH (seats): the seat's first tech on the chosen enemy -- row 1 (Tech), A; then (step) the list's row
            # 0 (or the row PILOT_TECHROW gives the seat, `seat:row`), A; the target select comes next, as an attack's
            self.goal = ('tech', tgt, self.techrow.get(seat, 0))
            return 'tech->%d' % tgt, press(walk(row, 1) + [0x100])
        if tgt is not None:                                       # a chosen enemy: the target select comes next
            self.goal = ('attack', tgt)
            return 'attack->%d' % tgt, press(walk(row, 0) + [0x100])
        return 'attack', press(walk(row, 0) + [0x100]) + [(0, 6)] + press([0x100])

    def target(self, w):
        """The first living enemy of the preference order (PILOT_TARGETS: enemy ids in hex, `AD,94`), else with PILOT_ANY
        the first living one, or None."""
        for want in self.prefer:
            for c in range(3, 11):
                b = 0x5E2D + c * 0x80
                if w[0xAEFF + c] == want and rd16(w, b + 3) > 0:
                    return c
        if os.environ.get('PILOT_ANY'):                           # PILOT_ANY: else the first living enemy
            for c in range(3, 11):
                if w[0xAEFF + c] != 0xFF and rd16(w, 0x5E2D + c * 0x80 + 3) > 0:
                    return c
        return None

    def step(self, w):
        """The pad for the next stretch of a fight (and a note when it decided something)."""
        wf = [int(x, 16) for x in os.environ.get('PILOT_WAITFOR', '').split(',') if x]
        if wf and not any(w[0xAEFF + c] in wf and rd16(w, 0x5E2D + c * 0x80 + 3) > 0 for c in range(3, 11)):
            # PILOT_WAITFOR (enemy ids, hex): no command until one of them stands in the fight -- a boss's opening (Slash's
            # talk before he draws) offers a window whose double tech spends the MP on no one
            return [(0, 4)], None
        if os.environ.get('PILOT_RUN') and not (w[0x2989] & 0x80):
            # PILOT_RUN: hold L+R (the run away) and press nothing -- unless the fight forbids it ($2989 bit 7: a boss, a
            # scripted fight), which is then fought
            return [(0xC00, 8)], None
        self.stuck = self.stuck + 1 if w[0x95D5] < 3 and (w[0x95DB] or w[0x9609]) else 0
        if self.stuck > 12:
            self.stuck = 0
            return press([0x01]), 'B (a menu left open)'
        if w[0x95D5] < 3 and self.goal and w[0x95DB] == 2 and w[0x9609] == 0:
            # the Item list: the battle's records $1580 (five bytes, the bag's usable items in order), its cursor the row
            # $95E5 in the three-row window over $95E6 -- remembered between turns when the Config says so ($A0D5)
            ids = [w[0x1580 + i * 5] for i in range(0x40)]
            want = ids.index(self.goal[0]) if self.goal[0] in ids else 0
            self.stuck = 0
            # counted only while the cursor already sits on the item (an A it did not take); walking a long list to the
            # row takes several steps and is not a refusal (2026-10-31: the Mid Tonics deep in the list were never used)
            at = w[0x95E6] + w[0x95E5] == want
            self.itemTries = getattr(self, 'itemTries', 0) + 1 if at else 0
            if self.itemTries > 6:
                # an A the list does not take (a row it greys: an item the bag has run out of) -- the list stays open and,
                # in Wait mode, the fight with it: back out and let the window decide again
                self.itemTries, self.goal = 0, None
                return press([0x01]), 'B (the item list refused the A)'
            return press(walk(w[0x95E6] + w[0x95E5], want) + [0x100]), None
        if w[0x95D5] < 3 and self.goal and self.goal[0] == 'tech' and w[0x95DB] == 1 and w[0x9609] == 0:
            # the Tech list: its cursor is remembered between turns and the list scrolls past three rows (the doubles), so
            # Up to the top (it does not wrap: eight presses cover the longest list) and Down to the row, A
            want, self.goal, self.stuck = self.goal[2], ('attack', self.goal[1]), 0
            return press([0x10] * 8 + [0x20] * want + [0x100]), None
        if w[0x95D5] < 3 and self.goal and w[0x9609]:
            # the ally select: $9614 indexes the compacted list $99C0 (C1/20A9)
            lst = []
            for i in range(11):
                if w[0x99C0 + i] == 0xFF: break
                lst.append(w[0x99C0 + i])
            want = lst.index(self.goal[1]) if self.goal[1] in lst else w[0x9614]
            self.goal, self.stuck, self.itemTries = None, 0, 0
            return press(walk(w[0x9614], want) + [0x100]), None
        self.busy = {s for s in self.busy if w[0xAFAB + s] == 0}    # a reloaded gauge: that seat's command has run
        if w[0x95D5] < 3 and w[0x95DB] == 0 and w[0x9609] == 0:
            self.goal = None
            what, pad = self.decide(w)
            if what == 'wait':
                return pad, None
            self.busy.add(w[0x95D5])
            hp = ' '.join('%d/%d' % (rd16(w, 0x5E30 + s * 0x80), rd16(w, 0x5E32 + s * 0x80)) for s in range(3))
            return pad, 'seat %d %s (hp %s)' % (w[0x95D5], what, hp)
        return [(0, 4)], None


def main():
    sys.stdout.reconfigure(line_buffering=True)      # a watched run shows each line as it is made
    import playthrough as P
    a = sys.argv[1:]
    if len(a) < 2:
        sys.exit(__doc__)
    pilot = Pilot(float(a[a.index('--heal') + 1]) / 100 if '--heal' in a else 0.35)
    cap = int(a[a.index('--max') + 1]) if '--max' in a else 12000
    wall = float(a[a.index('--wall') + 1]) if '--wall' in a else 1200.0
    import time
    t0 = time.time()
    cur = a[1]
    P.oracle_play(a[0], [(0, 1)], cur)
    open(cur + '.pad', 'w').write('0:1,')
    pad, t, stood = [(0, 1)], 1, 0
    while t < cap:
        w = P.wram_of(cur)
        if w[0x011F]:
            print('pilot: control back at +%d' % t)
            break
        if any(w[0x5E30 + s * 0x80] | w[0x5E31 + s * 0x80] for s in range(3)):
            stood = 1
        elif stood and in_fight(w):
            print('pilot: fight LOST at +%d (the party is down)' % t)
            break
        if time.time() - t0 > wall:
            print('pilot: STOPPED at +%d after %d s (--wall)' % (t, wall))
            break
        step, note = pilot.step(w)
        if note:
            foes = ' '.join('%02X:%d' % (w[0xAEFF + c], rd16(w, 0x5E30 + c * 0x80)) for c in range(3, 11) if w[0xAEFF + c] != 0xFF)
            print('pilot: +%d %s [%s]' % (t, note, foes))
        nxt = cur + '.n'
        P.oracle_play(cur, step, nxt)
        os.replace(nxt, cur)
        pad += step
        with open(cur + '.pad', 'a') as fh:                   # the pad so far, kept as it grows: a run cut short loses nothing
            fh.write(''.join('%X:%d,' % (mk, n) for mk, n in step))
        t += sum(n for _, n in step)
    merged = []
    for mk, n in pad:
        if merged and merged[-1][0] == mk and mk == 0:
            merged[-1][1] += n
        else:
            merged.append([mk, n])
    print('pad: %s' % P.btnscript([tuple(x) for x in merged]))


if __name__ == '__main__':
    main()
