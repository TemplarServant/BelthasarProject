#!/usr/bin/env python3
r"""The ending's $C3 stage, native (src/core/stages/seq_ending.c: CtEndingStageOpen + one CtEndingStageFrame a frame) against the cartridge.

    python tools/ending_stage_cmp.py [-v]

From saves/ending_re/ending_pre_ff2b.state (Leene's Square, scene 81, the talk already made: obj10's `FF 2B` at f131): the
cartridge runs under the rule with no input (`--monitor` of the stage's logic bytes, on change); the port runs the native
stage (`ct.exe --seqstage`) from the cartridge's own state at the hand-off (f130, saves/ending_re/ending_handoff_f130.state):
its WRAM, and its sound processor seeded into the port's, which the scripts' `F5` waits read. The port's frame 0 is the state
after the setup (the cartridge's black frames): the port's frame k is the cartridge's k + SHIFT, and the SPC runs HOLD frames
before the port's first NMI, both taken from the cartridge (page A's first visit after the setup at f179; HOLD puts the port's
SPC on the cartridge's own frame). Every frame to the END is compared:

    endingstage: FF 2B <n> frames compared, <d> differing, END cartridge f<c> port f<p> (same|DIFFERENT)
    endingstage: FF 2B song markers cartridge <frames> port <frames>

The bytes graded are the stage's own: the END flag ($0000), the sequence shadows ($0380-$039B less the picture's: the credits
pointer $0382, which task $9B4F advances, and the RNG $039B, which only the shooting stars draw from), the task list
($0920-$093F) and both script pages' registers, IPs, loop counters and return ($0A00-$0A2F, $0B00-$0B2F). The picture's
tasks, hooks and inline calls are stage 2. Regression checks: ending-stage-logic-vs-oracle and the other *-stage-logic-*.
"""
import argparse
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CT = os.environ.get('CT_STAGE_CT') or os.path.join(ROOT, 'build', 'ct.exe')   # CT_STAGE_CT: another build's ct.exe
ROM = os.path.join(ROOT, 'Chrono_Trigger_USA_SNES.sfc')
STATE = os.path.join(ROOT, 'saves', 'ending_re', 'ending_pre_ff2b.state')
# Each drive: the operand, the state the cartridge runs from and the frame of the hand-off in it (the op runs on the next), the
# hand-off state the port starts from, SHIFT (the cartridge's frame of the port's frame 0: page A's first visit after the
# setup), HOLD (the SPC's frames from the hand-off to the port's first NMI: SHIFT - hand-off + 1), the frames run, and the song
# markers -- `past` addresses (the first frame page A is above one) or `wait` addresses (the frame page A leaves an `F5`).
DRIVES = {
    '2B': dict(state=STATE, handoff=130, hstate=os.path.join(ROOT, 'saves', 'ending_re', 'ending_handoff_f130.state'),
               shift=179, hold=50, total=5000, past=(0x94A7, 0x9526, 0x95A1, 0x95FE)),
    # `FF 2E` (scene 90, after `FF 2B`'s reboot: 02D -> 105 -> 059 -> 05A), from the cartridge at f6837 of the same run
    '2E': dict(state=os.path.join(ROOT, 'saves', 'ending_re', 'ending_handoff_f6837.state'), handoff=0,
               hstate=os.path.join(ROOT, 'saves', 'ending_re', 'ending_handoff_f6837.state'),
               shift=53, hold=54, total=11000, wait=(0x9669, 0x925E, 0x92C7, 0x92E2)),
    # `FF 2A` / `FF 2F` (entries 10 / 15; `glb[$6E]` the other way -- scene 052's obj0 stores 1-4 by `glb[$6D]` bit 7 and Crono
    # in the party): the same hand-offs with the op's operand byte in the scene's script changed (obj10's `FF 2B` at $7F:2982 ->
    # `2A`, scene 90's `FF 2E` at $7F:2267 -> `2F`), so the cartridge runs entry 10 / 15 from the same world and the same song
    '2A': dict(state=os.path.join(ROOT, 'saves', 'ending_re', 'ending_handoff_f130_ff2a.state'), handoff=0,
               hstate=os.path.join(ROOT, 'saves', 'ending_re', 'ending_handoff_f130_ff2a.state'),
               shift=45, hold=46, total=12000, wait=(0x9108, 0x910E, 0x918C, 0x925E)),
    '2F': dict(state=os.path.join(ROOT, 'saves', 'ending_re', 'ending_handoff_f6837_ff2f.state'), handoff=0,
               hstate=os.path.join(ROOT, 'saves', 'ending_re', 'ending_handoff_f6837_ff2f.state'),
               shift=53, hold=54, total=4100, wait=(0x9669, 0x925E)),
    # entry 3 from the story (`FF 23`, scenes 102-107 after the Blackbird) -- the attract's own hand-off with the story's two
    # bytes put back ($7F0057 bit 2 clear, the storyline D3): scene 107's controller then takes the story's arm, `DD F6 03
    # 91 35 / FF 23`, on the cartridge (the recipe lg_blackbird_story_poked: the attract's hand-off under the rule, power-on
    # + 8776, the two bytes poked; the hand-off at f25, FF 23 on f26). SHIFT 18: the opening's vblank wait ($7E:3010 ->
    # $31B0) is reached at v224 h898 and catches line 225, 17 frames from the jump
    '23': dict(state=os.path.join(ROOT, 'saves', 'blackbird_re', 'ff23_handoff_f25.state'), handoff=0,
               hstate=os.path.join(ROOT, 'saves', 'blackbird_re', 'ff23_handoff_f25.state'),
               shift=18, hold=19, total=650, tag='seqstage',
               # (palette records 0 and 1, which the moon's light chain waits on and arms -- FD/E39C's, task $37FA; records 2-11, the
               # field's own colour cycles, are a step behind in the port: open, sequence_table.md sec. 14)
               extra=[(0x0520, 0x18)]),
    # entry 4 (`FF 24`, scene 301 after the Black Tyranno: Lavos falls) -- Jackie's ch17 brought to 301 (`--teleport 301 8 30 0
    # --method req`), walked to the trigger row, the fight won (both enemies' HP poked to 1: saves/tyranno_re/s301_c1_hp1.state),
    # the talk advanced with A; the hand-off at f27 of ff24_pre_f3100 (FF 24 on its f28). The stars' RNG ($0386) and their
    # tables ($0C00-$0FFF) are graded too: the field inherits $0386.
    '24': dict(state=os.path.join(ROOT, 'saves', 'tyranno_re', 'ff24_handoff_f27.state'), handoff=0,
               hstate=os.path.join(ROOT, 'saves', 'tyranno_re', 'ff24_handoff_f27.state'),
               shift=24, hold=25, total=1800, tag='seqstage', extra=[(0x0386, 1), (0x0C00, 0x400)], unskip={0x0386},
               # (the rest of $0C00-$0FFF is the setup's first VRAM packet, decompressed there: the picture's)
               skip={a for a in range(0x0C00, 0x1000) if (a - 0x0C00) % 4 not in ((0, 1) if a < 0x0E00 else (0,))}),
    # entry 7 (`FF 07`, scene 476 = loc 1DC: the Day of Lavos after the lost final battle) -- Jackie's ch27 with glb[170] bit 5
    # set (saves/lavos_re/ch27_aa77.state), `ct.exe --teleport 476 7 8 0 --method jmp`, A every 32 frames to f1530
    # (ff07_pre_f1530.state): `FF 07` on its f10. The stage waits for a pad press after its text (task $63D5, f821): A at f900,
    # then 128 frames to the reset (`JML $00FF00`). The sparkles' records and the RNG they draw from are graded too.
    '07': dict(state=os.path.join(ROOT, 'saves', 'lavos_re', 'ff07_pre_f1530.state'), handoff=10,
               hstate=os.path.join(ROOT, 'saves', 'lavos_re', 'ff07_handoff_f10.state'),
               shift=34, hold=25, total=1150, tag='seqstage', press=[(900, 0x100, 2)],
               extra=[(0x0C00, 0xC0), (0x0360, 8), (0x0520, 0x0C)], unskip={0x039B}),
    # entry 6 (`FF 26`, scene 432 = loc 1B0: the Epoch into Lavos's shell) -- an Epoch capture (saves/epoch_re/
    # epoch_user.state: world 1F0, storyline D6), the time gauge (Y), 1999 A.D. (Up), A, then A every 32 frames through the
    # cockpit's question and the party's lines (ff26_pre_f2760.state): `FF 26` on its f10, the END 1643 frames later. Page B's
    # r5 and $0386-7 are the Epoch's shake and lightning (C3/02DD in 16 bits, on $2138 / $213E: stage 2) -- skipped.
    '26': dict(state=os.path.join(ROOT, 'saves', 'lavos_re', 'ff26_pre_f2760.state'), handoff=10,
               hstate=os.path.join(ROOT, 'saves', 'lavos_re', 'ff26_handoff_f10.state'),
               shift=42, hold=33, total=1700, tag='seqstage',
               extra=[(0x0520, 0x18), (0x0A30, 6), (0x0B38, 2)], skip={0x0B0A, 0x0B0B, 0x0387}),
    # entry 5 (C0/260E's `LDA #85 / JML C3:0000`, scene 0AC after Magus: the vortex) -- the playthrough's leg 95 at f83960
    # (made here from the leg's start state and its pad: tools/playthrough/route.txt; the leg's A at f6 closes the last line): obj9's `FF 9B` at f20 ($0139 = 0B), the jump on
    # f23-24; the hand-off state at f23. The task $737E draws from C3/02DD ($0386, the field's afterwards) for `$4D`; $7193's
    # counters `$4A` / `$4C` and page B's `$49` / `$4B` are graded with it.
    '85': dict(state=os.path.join(ROOT, 'build', '_stage', 'e5_pre_leg95_f83960.state'), handoff=23,
               hstate=os.path.join(ROOT, 'build', '_stage', 'e5_handoff_leg95_f83983.state'), leg=('95_', 83960),
               shift=26, hold=4, total=1250, tag='seqstage', press=[(6, 0x100, 2)], seedppu='7E7092', picframes=1160,
               extra=[(0x0386, 1), (0x0049, 5), (0x0051, 0x5A), (0x00A9, 2), (0x00F0, 6)], unskip={0x0386},
               # (the records' positions `$54` / `$55` and radius `$5D`, and the OAM cursors -- the picture's)
               skip={0x51 + k * 0x16 + o for k in range(4) for o in (3, 4, 0xC)}),
}
REGIONS = [(0x0000, 2), (0x0380, 0x1C), (0x0920, 0x20), (0x0A00, 0x30), (0x0B00, 0x30)]
# the picture's bytes inside them: the credits pointer (task $9B4F) and the overlay's RNG $039B ($7E:3448), which only the
# shooting stars draw from (the setup's $9BB8 and task $9BF9: their positions and timings, stage 2)
# and page A's r10-r15 ($0A14-$0A1F), the scratch of the picture's vblank hooks: $9AF3 (`LDA $0B0C / STA $0A1E`, then the
# mode-7 matrix from it) and $56C0 ($0A16 / $0A18 from the sine of r5) -- no script reads them (`r = rX` only reads r9)
# and page A's r3 / r4 ($0A06-$0A09), which the hook $9DBC writes once $7B is set (r1 / r2 + $80: the mode-7 centre)
# and $0386, what C3/02DD (the beam's RNG, the virtual beam under the rule) leaves for the stars of the last screens ($5777)
# and $038C, the HDMA channels' shadow (the NMI's `LDA $038C / STA $420C`), which the picture's hooks write too ($8D56)
SKIP = {0x0386, 0x038C, 0x039B} | set(range(0x0A14, 0x0A20)) | set(range(0x0A06, 0x0A0A))


def parse(out):
    rows = {}
    for line in out.splitlines():
        m = re.match(r'\s*f(\d+)\s+(.*)', line)
        if not m:
            continue
        vals = {}
        for a, v in re.findall(r'7E([0-9A-F]{4})=([0-9A-F]+)', m.group(2)):
            base = int(a, 16)
            for i in range(0, len(v), 2):
                vals[base + i // 2] = int(v[i:i + 2], 16)
        rows[int(m.group(1))] = vals
    return rows


def expand(rows, first, last):
    out, cur = {}, {}
    for f in range(min(rows), last + 1):
        if f in rows:
            cur = dict(cur); cur.update(rows[f])
        if f >= first:
            out[f] = cur
    return out


def marks(full, shift, d):
    ip = lambda f: full[f].get(0x0A20, 0) | full[f].get(0x0A21, 0) << 8
    res = []
    for a in d.get('past', ()):
        f = next((f for f in sorted(full) if a < ip(f) < 0x9700), None)
        res.append(None if f is None else f + shift)
    for a in d.get('wait', ()):
        f0 = next((f for f in sorted(full) if ip(f) == a), None)
        f = None if f0 is None else next((f for f in sorted(full) if f > f0 and ip(f) != a), None)
        res.append(None if f is None else f + shift)
    return res


def ensure_states(d, env):
    if d.get('leg') and not os.path.exists(d['state']):
        # a playthrough leg's frame (the route's own states and pads, from the ROM: tools/playthrough.py), cached under build/
        sys.path.insert(0, os.path.join(ROOT, 'tools'))
        import playthrough as P
        legs = P.route()
        i = next(k for k, lg in enumerate(legs) if lg['name'].startswith(d['leg'][0]))
        os.makedirs(os.path.dirname(d['state']), exist_ok=True)
        for path, upto in ((d['state'], d['leg'][1]), (d['hstate'], d['leg'][1] + d['handoff'])):
            pad, c = [], 0
            for b, k in legs[i]['pad']:
                if c >= upto:
                    break
                pad.append((b, min(k, upto - c))); c += min(k, upto - c)
            P.oracle_play(P.start_of(legs, i), pad, path)
    if not os.path.exists(d['hstate']):
        subprocess.run([CT, ROM, '--peek', d['state'], os.path.join(ROOT, 'build', '_ending_h.raw'), '--btnscript',
                        '0:%d' % d['handoff']], cwd=ROOT, env=dict(env, PEEK_SAVE=d['hstate']), capture_output=True)


def drive_pads(d, off, n):            # the drive's presses (cartridge frames) as a btnscript from frame `off`, `n` frames long
    parts, f = [], 0
    for at, m, hold in d.get('press', []):
        at -= off
        if at > f: parts.append('0:%d' % (at - f)); f = at
        parts.append('%x:%d' % (m, hold)); f += hold
    parts.append('0:%d' % max(1, n - f))
    return ','.join(parts)


def picture(op, d):
    """--picture: the stage's picture (its *pic.c) against the cartridge under the rule, ct.exe --racepiccmp from the drive's
    state -- the cartridge's PPU as the stage's setup begins (`seedppu`) for a stage that keeps the field's picture."""
    env = dict(os.environ, CT_ORACLE_LOGICAL='1')
    ensure_states(d, env)
    if d.get('seedppu'):
        env['RACEPICCMP_SEEDPPU'] = d['seedppu']
    n = d.get('picframes', d['total'])
    out = subprocess.run([CT, ROM, '--racepiccmp', d['state'], drive_pads(d, 0, d['handoff'] + n + 100), str(d['handoff']), op, str(n)],
                         cwd=ROOT, env=env, capture_output=True, text=True, errors='replace').stdout
    keep = [l for l in out.splitlines() if l.startswith(('racepiccmp: native stage ended', "racepiccmp: entry 5's", 'racepiccmp: f'))
            and ('open bus' in l or 'ended' in l or "entry 5's" in l)]
    for l in keep:
        print('stagepicture: FF %s %s' % (op, l[len('racepiccmp: '):]))
    if not keep:
        print('stagepicture: FF %s -- no output (%s)' % (op, ' '.join(out[-200:].split())))


def run(op, d, verbose):
    spec = ','.join('7E%04X:%d' % r for r in REGIONS + d.get('extra', []))
    skip = (SKIP - d.get('unskip', set())) | d.get('skip', set())
    env = dict(os.environ, CT_ORACLE_LOGICAL='1')
    ensure_states(d, env)
    total, shift = d['total'], d['shift']
    def pads(off, n):                 # the drive's presses (cartridge frames) as a btnscript from frame `off`, `n` frames long
        # (the port's: from shift - 1 -- the NMI reads the pad the frame after the cartridge's input frame, C3/0A99's $4218)
        return drive_pads(d, off, n)
    o = subprocess.run([CT, ROM, '--monitor', spec, '--from', d['state'], '--input', pads(0, total), '--diff'],
                       cwd=ROOT, env=env, capture_output=True, text=True, errors='replace').stdout
    p = subprocess.run([CT, '--seqstage', d['hstate'], op, str(total - shift), pads(shift - 1, total - shift), spec, str(d['hold'])],
                       cwd=ROOT, capture_output=True, text=True, errors='replace').stdout
    orows, prows = parse(o), parse(p)
    if not orows or not prows:
        print('endingstage: FF %s -- no output (cartridge %d rows, port %d rows)' % (op, len(orows), len(prows)))
        return
    oend = next((f for f in sorted(orows) if f >= shift and orows[f].get(0x0000) == 1), None)
    if oend is None:
        # the END and the teardown's reboot in one frame: $0000 never reads 1 at a frame's end, but the field's boot clears
        # both script IPs on that frame (C2/1DBD .. 1DCA)
        ipf = expand(orows, shift, total)
        oend = next((f for f in sorted(ipf) if f > shift and not any(ipf[f].get(k, 0) for k in (0x0A20, 0x0A21, 0x0B20, 0x0B21))
                     and any(ipf[f - 1].get(k, 0) for k in (0x0A20, 0x0A21, 0x0B20, 0x0B21))), None)
    pm = re.search(r'(?:END|soft reset) at frame (\d+)', p)
    pend = int(pm.group(1)) + shift if pm else None
    last = (oend - 1 if oend else total)   # (the END's own frame: the reboot may have cleared the cartridge's bytes)
    ofull = expand(orows, shift, last)
    pfull = expand(prows, 0, last - shift)
    n = bad = 0
    first = None
    for pf in sorted(pfull):
        of = pf + shift
        if of not in ofull:
            continue
        ov, pv = ofull[of], pfull[pf]
        dd = [k for k in sorted(set(ov) | set(pv)) if k not in skip and ov.get(k) != pv.get(k)]
        n += 1
        if dd:
            bad += 1
            if first is None:
                first = (of, dd)
            if verbose and bad <= 8:
                print('  f%d: %s' % (of, ' '.join('%04X o=%s p=%s' % (k, ov.get(k), pv.get(k)) for k in dd[:10])))
    tag = d.get('tag', 'endingstage')
    print('%s: FF %s %d frames compared, %d differing, END cartridge f%s port f%s (%s)'
          % (tag, op, n, bad, oend, pend, 'same' if oend == pend else 'DIFFERENT'))
    if d.get('past') or d.get('wait'):
        print('%s: FF %s song markers cartridge %s port %s'
              % (tag, op, ' '.join(map(str, marks(ofull, 0, d))), ' '.join(map(str, marks(pfull, shift, d)))))
    if first and not verbose:
        of, dd = first
        print('  first: f%d %s' % (of, ' '.join('%04X o=%s p=%s' % (k, ofull[of].get(k), pfull[of - shift].get(k)) for k in dd[:8])))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('-v', action='store_true')
    ap.add_argument('--drives', default='2B,2E,23,24')
    ap.add_argument('--picture', help='a drive whose stage picture to grade (racepiccmp): e.g. 85')
    a = ap.parse_args()
    if a.picture:
        for op in a.picture.split(','):
            picture(op, DRIVES[op])
        return 0
    for op in a.drives.split(','):
        run(op, DRIVES[op], a.v)
    return 0


if __name__ == '__main__':
    sys.exit(main())
