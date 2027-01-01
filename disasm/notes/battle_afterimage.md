# THE BATTLE AFTERIMAGE — anim op A4/A5, the recorder CF/ED18, the draw CF/E92C

2026-09-27, the user's list item #3: *"in the skill on zombor, crono is not leaving a 'trail'"* (translated from Portuguese) (the attract's Ice Sword
at loc 087; located by the attract-divergence agent, `build/_divergence/user_2026-09-27.md` §3).

## The ROM

* **A4 rr dd = C1/691B** (A5 = C1/69BA, the same body with `$8F` = 0): for the track's combatant (`$A010` < 4:
  `$A014,X`; 4..7: each member of the `$A018` list; 8 and up: nothing) `$AB67` = rr (the record period), `$AB7D` = dd
  (the draw period), `$AB72` = `$AB88` = 1, the four history points x `$AB93/$ABA9/$ABBF/$ABD5` = `$1D0C` and y
  `$AB9E/$ABB4/$ABCA/$ABE0` = `$1D23`, `$A192` = 3 (on) / 0. Advance 3 (A4) / 1 (A5).
* **CF/ED18, the recorder** (CF/E756, in the IRQ chain while `$A013`, after the stepper CF/EC78 and the links CF/ECC2):
  combatants 10..0 with `$A192`: `DEC $AB72`; at zero reload from `$AB67`, shift the four points back one (their high
  bytes `$AC64..$ACA6` / `$AC6F..$ACB1` too) and put the newest = `$1D0C + $A4A4`, `$1D23 + $A4AF` (signed).
* **CF/E92C, the draw**, from the compose's combatant entry (CF/E909-E91E: `$A013`, and `$A186,X` with X = cmb + $0C =
  `$A192` + cmb): `DEC $AB88`; at zero reload from `$AB7D` and put the combatant's current cells down four more times
  (CF/E99C → CF/EB94, OAM after the body's, so behind it), newest first.

MEASURED (the agent's c7632 state, `--monitor`): A4 at c7634 (`$A192` = 03 by C1:6973), records c7635 / 7640 / 7645 ..
(`$AB93/$AB9E` = 51/65 at c7640 = `$1D0C` + 0, `$1D23` 6F + `$A4AF` F6), copies on c7643, 7646, .. 7679 (OAM #45-60,
CF:EA56).

## The port

`h->ascRole[t]` is the port's `$A014,X` (roles 0-2 the actors, 3 the target `$A017`, 4.. the rest of `$A018`) — the
first cut read WRAM `$A014`, which the port never stages (all FF), and armed nothing. The recorder runs at the start of
`battleAscTick` right after the movers (the ROM's IRQ-chain order): run after the tracks it recorded the arm frame's
point and every later one a frame early (copies a frame's motion off, f9637 5843 / 7000). The draw's countdown runs in
the compose step and is published at the NMI (`trailCmp` → `trailShown`); `battleStanceRender` blits the PC's current
pose at the four points before the body, oldest first. Only the PCs' renderer draws it (no measured enemy afterimage).

After: 13 trail frames, the dash's box (40,0)-(110,130): 8 exact, 4 within 2-32 px, f9646 / c7667 372 px (the copies:
the record phase against the cartridge — the tech's own timing residual, the ~18 frames the port reaches the dash early).
`$A4A4`'s ROM writers (CF/F21D, F37F, F401) are not ported; it is 0 through this dash on the cartridge too.

## An enemy's afterimage (2026-11-15)

"No measured enemy afterimage" is gone: MEASURED on the rule's cartridge, playthrough leg 91 (loc 0A9's fight from
f42586), the enemy's action `$9877` 7B (script CD/8D1F) arms the afterimage on cmb 3 (record period `$AB6A` 3, draw period
`$AB80` 2): on f69901 OAM 24-55 are four more copies of its cells 40-4E at (128,13), (122,25), (116,38), (110,53) behind
the body's 16-23 at (130,10), every other frame, through the jump (f69882-f69960). The history `$AB96..` / `$ABA1..` is the
port's frame for frame. fight_enemies.c battleEnemyTrail draws them for the generic enemy renderer as battleStanceRender does for
the PCs (before the body, oldest first). Check field-picture-enemy-afterimage-is-drawn-vs-cartridge.

Open, the same for both: on the frames where a record and a draw land together (every sixth frame here, `rr` 3 and `dd`
2) the cartridge's copies stand at the point just recorded and the port's a record behind (up to 415 px). The draw
countdown `$AB8B` runs on the other parity in the port (the compose at the tick's end sees the arm of the same tick, the
cartridge's compose -- CF/E778 in the frame service, after CF/E756's record -- sees it a frame later); moving the record
to the compose (both at the tick's end) makes the jump's ascent exact but its descent and the Ice Sword's graded frames
wrong, so neither placement is the cartridge's. Not resolved. (2026-11-30: the third placement, the compose's countdown
right after the record and before the script -- the ROM's order, the history alone being its points -- is worse: 5 of
78 pictures of the jump at 0 px against 67 with the compose at the tick's end; reverted.)

## RESOLVED 2026-12-01: the draw reads the points after its frame's record

The countdowns were never the problem: with the compose at the tick's end the port's draw lands on the cartridge's
pictures (a fourth try, skipping the arm's own tick so `$AB8B` steps on the cartridge's WRAM frames, put every copy
on the wrong picture: up to 585 px). What was off is WHICH history the draw reads. In the ROM the recorder (CF/E756)
and the compose (CF/E778) are one IRQ chain, the record first, so a draw that shares its frame with a record puts the
copies at the point just recorded. The port's compose at the end of tick N is the cartridge's compose of N + 1 on the
picture, and its draw is published at tick N + 1's NMI head (`trailCmp` -> `trailShown`), before tick N + 1's record --
so it showed the history a record old. battleTrailRecord now re-reads `trailXShown` / `trailYShown` from the history
after it records, for a combatant whose draw is on the picture: the ROM's order, with the record's own frame and the
draw's parity unchanged.

MEASURED on the rule's cartridge: playthrough leg 91 (the Flea's jump, cmb 3, `A4 03 02`), f69876-f69961 every frame on
the cartridge's clock: 86 of 86 pictures at 0 px (11 of 78 before; the coincidence frames 16-585 px). The attract's
Ice Sword (Crono, `A4 05 03`), c7490-c7545 every frame: 56 of 56 identical in the dash's box (c7504 372 px and c7519
278 px before). Checks attract-087-ice-sword-afterimage-vs-oracle (the two frames added, with a mutation) and
field-picture-enemy-afterimage-is-drawn-vs-cartridge.

## 2026-12-19: the countdown at the compose's place (battle_oam_build.md sec. 5 item 9)

The port's `$AB88` now steps where the cartridge's does: battleTrailCompose runs right after battleTrailRecord, before
the script (the cartridge: the arm C1:6950 at f7471 leaves 01, CF:E939 reloads at f7472; the port stepped after its
script and had 03 on its arm frame). It publishes trailShown / trailXShown itself, from the points it read after the
record, so the picture is the one of 2026-12-01 (its verdict and points are those the old step at the tick's end plus
the re-read in the recorder gave; tools/port_ab.py over the attract: 11492 pictures, 0 differ). The re-read is gone.
The OAM builder (src/render/battle_oam.c) reads the same verdict and points (h->trailCmp / trailXCmp).

## Host drawing notes (moved out of the source, 2026-12-10)

Comment blocks that stood in `src/render/battle_draw.c`, verbatim; the code keeps the ROM reference and points here.

* **`g_bTrailMode`**

  ```
  The afterimage's copies are the LAST OAM of their combatant's entry: the compose runs CF/EDB8 (the objects in front),
  CF/EAC5 (the cells), CF/EDF7 (the objects behind), CF/EA8A (the shadow) and then CF/E909 -> CF/E92C (the copies). The
  combatant pass paints them first, in a pass of their own (g_bTrailMode 1: the copies alone; 2: everything but them;
  0: both, for a caller outside that pass). MEASURED on the rule's cartridge, playthrough leg 159 (the Core's fight,
  f82350): a front enemy's body at OAM 4-7 (its FE entry), three other entries at 8-19 (the last, attribute 38, white)
  and its copies at 20-35 -- its own entry's, behind the white; the port painted the copies over it (24 px).
  ```

* **`battleEnemyTrail`**

  ```
  The afterimage of an enemy (CF/E92C, battle.c battleTrailCompose), as the PCs' (battleStanceRender): on the frames its
  countdown lands the compose puts the combatant's current cells down four more times at the recorded points (the foot +
  `$A4A4` / `$A4AF` as CF/ED18 kept them), in OAM after the body -- behind it -- newest first, so painted oldest first.
  The arm `A4 rr dd` (C1/691B) serves any combatant. MEASURED on the rule's cartridge, playthrough leg 91 (loc 0A9's
  fight), the enemy's action `$9877` 7B: on f69901 OAM 24-55 are four more copies of cmb 3's cells 40-4E at (128,13),
  (122,25), (116,38), (110,53) behind the body's 16-23 at (130,10), every other frame (`$AB7D` 2) -- a column of the
  jumper's images the port did not draw (up to 1457 px a picture, f69882-f69960).
  ```
