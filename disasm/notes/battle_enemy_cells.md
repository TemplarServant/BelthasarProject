# A combatant's cells for every record type, and the always-front entry (2026-09-17)

Survey item: in the attract's 087 (Zenan Bridge) the port drew Zombor without its legs. The legs are enemy `B3`
(slot 0, combatant 3) with a type-2 pose record (twelve cells); the port's generic enemy renderer handled types 0 and
1 only. Porting the ROM's law for all four types also showed that the upper body (`B4`, combatant 9) is drawn in
front of the legs although its foot is higher, through the render list's always-front entry.

## 1. The gather, C1/1C4A (on a pose change)

For combatant `cmb` (`$9679`) with record type `t = $967C,cmb` (the staged record's +7 & 7) and pose `p = $967B`:

* the record is `$1C78,cmb*3 + p * CC:F40A[t*2]` (strides 28 / 50 / 78 / F0 = 4 / 8 / 12 / 24 cells of 10 bytes:
  4 words per cell, then one dx,dy pair per cell);
* the row layout is `CC:F3B6[L*14]`, `L = t`, except a type 2 outside combatant 3, which takes `L = 5`
  (C1/1CA6-1CB8: `CMP #02 / BNE / LDA $9679 / CMP #03 / BEQ / LDA #05`). Each layout is six row offsets (words),
  then +12 = words per row, +13 = rows:

| layout | row offsets | words x rows |
|---|---|---|
| 0 | 0000 0200 | 8 x 2 |
| 1 | 0000 0200 | 16 x 2 |
| 2 | 0000 0200 0100 0300 0400 0600 | 8 x 6 |
| 3 | 0000 | 96 x 1 |
| 5 | 0000 0200 0300 0500 0400 0600 | 8 x 6 |

* the words are copied in order, row r at `$7E:(CC:F941[cmb*2] + offset[r]) + i*32` (C1/1CE7-1F39). A word whose
  low 11 bits are 0 clears its 32 bytes; otherwise it copies sheet tile `w & 7FF` (32 bytes of 4bpp planes from the
  combatant's sheet `$1C57,cmb*3`), bit-reversed through C0:FD00 when bit 14 is set (C1/1DD3).

* the tail (C1/1F3D-1F75) writes the record's dx,dy bytes after the cell words, sign-extended, into the cell offsets
  `$9F47 + CC:F917[cmb*2]` (16 bytes a combatant: dx word, dy word per cell; the compose adds the foot, CF/EB37), and
  `INC $9912`.

**Who calls it** (2026-12-18, battle_oam_build.md sec. 5 item 3; on the rule's cartridge every write of `$9F47` in a
fight is `C1:1F6E` but for the boot wipe `CF:FB9A`): the PC walk C1/2F10, the enemy walk C1/345D, the pose machine
C1/4307, the entrance / victory / defeat ladder C1/3702, the doomed seats' fallen poses C1/416A / 418B / 41AC, and
the boot's first publish C1/34A7 (X = 0..10, present ones, `$967B = $A4DC,X`), which enters at C1/1C55, past the
type-3 test. Each caller stores `$9679` and `$967B` first. The port runs the one gather from all of them
(src/core/battle/battle_walk.c `CtBattleCellGather`).

## 2. The upload, CF/E414 (the NMI, one pair per frame, `$A4` = 0..3)

| k | source (CC:F957) | VRAM word (CC:F967) | length (CC:F977) | source 2 (CC:F95F) | VRAM word 2 (CC:F96F) | length 2 (CC:F97F) |
|---|---|---|---|---|---|---|
| 0 | 64AD | 0080 | 0100 | 66AD | 0180 | 0500 |
| 1 | 6BAD | 0400 | 0500 | 71AD | 0700 | 0100 |
| 2 | 70AD | 0680 | 0100 | 72AD | 0780 | 0500 |
| 3 | 77AD | 0A00 | 0400 | 7DAD | 0D00 | 0000 |

Every pair satisfies `source - 2 * VRAM word = $63AD`: mirror byte `m` is VRAM byte `m - $63AD`, i.e. OBJ tile
`(m - $63AD) / 32`. So `CC:F941` puts combatant 0 at tile 08, 1 at 20, 2 at 28, 3 at 40, 4 at 48, 5 at 60, 6 at 68,
7 at 80, 8 at 88, 9 at A0, 10 at A8.

## 3. The names, CC/ED87 and CF/EB94

CC/ED87 fills the OAM template `$11B0` with 44 entries `[00 00 name attribute]` from CC:FAF3 (`CPY #00B0`); CC/EDEB
then sets the enemies' attributes. Names, four per combatant: 08-0E, 20-26, 28-2E, 40-46, 48-4E, 60-66, 68-6E, 80-86,
88-8E, A0-A6, A8-AE. The compose (CF/E8E3) points at `CC:F84D[(0x0C + cmb)*2] = $11B0 + cmb*16` and CF/EB94 copies
the name and attribute of four entries per group for `($73,obj + 1) >> 4` groups -- a big enemy runs on into the
next combatants' entries. Cell `c` is then the 16x16 sprite of VRAM tiles `N, N+1, N+16, N+17`.

For layouts 0 and 1 in the slots the formations use, this is the old "cell c = words {2c, 2c+1, W+2c, W+2c+1}" law.

## 4. The render list, CF/E83A-E8A0, and the always-front entry

DP = `$1D00`, objects `$0C-$16` = combatants 0-10:

```
FE845  LDA $96E9,Y / BEQ skip        present ($96F5,cmb)
FE84A  LDA $1D17,Y / STA $8A,X        key = the foot Y ($1D23,cmb)
FE84F  TYA / ORA #40 / STA $A1,X      the body entry
FE855  LDA $A5C1,Y / STA $1D39,Y / BEQ skip
FE85D  LDA #01 / STA $1D39,Y          ... a flagged combatant ($A5CD,cmb) gets
FE862  LDA #FE / STA $8A,X            a second entry, key FE (in front of everything),
FE866  TYA / STA $A1,X                id without bit 6
FE87B  selection sort, descending (skip when key[Y] >= key[X+1])
```

The compose walks the list front first (CF/E8B4): `LDA $39,X / BPL` -- the FE entry draws the cells (and the effect
objects before and after them, CF/EDB8 / CF/EDF7), then `LDA #80 / STA $39,X / BRA` (FE8FA-FE904) marks the object
drawn and skips the shadow; the body entry finds `$1D39 = 80`, jumps to CF/E906 and draws only the shadow (CF/EA8A),
then, having bit 6, the afterimages (FE912-FE91E).

`$A5CD,cmb` is bit 7 of the enemy's E4:F600 record byte +4 (CC/EB75-EB86). Oracle, the attract Zombor
(build/_z_f7085.state, f330): `$A5CD[9] = 80`, keys `FE A0 7F 7F 7E 5F`, ids `15 4E 4F 4D 4C 55` -- the upper body
(foot Y 95) in OAM 4-11, the legs (Y 127) at 16-27. bat2's Avian Chaos (`19`, byte +4 = C0) is the other flagged
enemy in the captures.

## 5. The port

* src/core/battle/battle_art.c `CtBattleEnemyCells` (sections 1-3), `CtBattleEnemyE3Rec` now holds 24 cells.
* src/app/field.c `battleEnemyPoseBlitT` draws its cells; `battleEnemyGenRender` takes types 0-3 (GATO in slot 3 keeps
  its dedicated renderer); `battleObjOrder` lists present combatants only and adds the front entry;
  `battleCombatantsRender` skips a flagged body entry's cells and the front entry's shadow.
* The WRAM render host (`CT_BATTLE_RENDERWRAM`) places enemies at the seed's live foot `$1D0C/$1D23` (CF/EAF2), no
  longer at the staged record's.
* `CT_BATTLE_CELLTRACE=1` prints each enemy's drawn cells when they change; `CT_BATTLE_ZTRACE` prints the front
  entry as `n(front)`.

GRADED by tools/enemy_cells_cmp.py (the port renders the cartridge's own WRAM; every on-screen cell of every staged
enemy against the cartridge's isolated OBJ layer; since the bracket port the tool compares rows y..y+15 of a sprite at
OAM y -- it compared y+1..y+16 -- and grades the selection bracket on its own line, battle_bracket.md):

| capture | frame | result |
|---|---|---|
| the attract Zombor (legs type 2 + upper body type 1, front entry) | 330 | 5040/5040 |
| bat2 (two Beetles, the airborne Avian Chaos) | 60 | 2947/2947 |
| bat9 (three Diablos, one walking) | 60 | 3057/3057 |
| bat8 (four Naga-ettes) | 60 | 4032/4032 |

Checks: battle-enemy-cells-zombor-vs-oracle, -bat9-, -bat2-. Before this work: legs absent, 2860/3040 with the legs
but without the front entry; bat9 2524/3072 and bat2 2078/3040 with the staged feet.

## 6. Open

* **The legs' pose in the live battle** -- RESOLVED 2026-09-27 by the anim drain's deadline on the zelda3 model's
  virtual beam (anim_drain_cad9.md sec. 16): the legs commit pose 00 before the staging, as on the cartridge. The staging copies the field object's current frame (`$0F01,X`) into the
  record's +4 byte, the boot's first published pose. The cartridge's field animation moves the legs (object 12) from
  frame 01 to 00 at f245 (C0/D55F), four frames before the staging at f249. Measured with `--hookpc C0CAD9` from
  build/_z_f7085.state (its frame labels run one ahead of `--monitor`'s): at f244 the drain visits object 11 twice
  (class 1, entry vPos 46 and 87) and the raster deadline (`$6B` = line 120) ends the pass with object 12 still
  queued; at f245 object 12's two visits (vPos 73 and 103) claim its three arena slots and change the frame, and the
  deadline holds its third pass to f246. The port's drain has no raster clock, visits object 12 at f244 right after
  object 11, fails the three-slot claim and pops it, so the frame stays 01 and the battle draws pose 01. This is the
  CPU-clock class (move.c's stated approximation).
* **GATO.** With the dedicated renderer switched off, this law draws bat1's GATO (type 2, combatant 6, layout 5)
  3024/3024 at f60, where the dedicated renderer gives 858/3024. Retiring that renderer needs its hurt pose, flash
  and dissolve paths checked against the generic ones.
* bat4 f60 keeps 5 pixels of Crono's sword inside an enemy cell: his published pose changes on that very frame
  (`$9907` CA -> 37 at f60) and the cartridge still shows the old pose's tiles -- the upload lag below.
* The VRAM upload lag (one pair per NMI, section 2) is not modelled: a pose change is drawn at once.

## Flea, and the two things that were wrong with her (2026-09-17)

User item, from an F5 savestate in loc 0AD and then a snes9x frame of the same fight
(`aux crono decompile/flea_frame.state`, spliced with tools/s9x_to_lake.py): *"flea has a different sprite
from what it should"*.

### 1. FIXED -- the cell layout is the PUBLISHED type, not the record byte

`CC/EA70 LDA $29C6,X / AND #07 / STA $967C,Y` reads the type ONCE, at the staging. The record byte it comes from
does not survive the fight: the end-of-battle survivor pass is `C1/B3E3 LDA $29C6,Y / AND #40 / ORA #40 /
STA $29C6,Y`, after which `$29C6,X & 7` reads 0 for every enemy.

MEASURED (`--monitor 7E29F6:1,7E9683:1 --diff --writer` on saves/attract_cena_inicial.state): Flea's `$29F6` is
`01` at f1744 (C0:05D8) and `40` at f2127 (C1:B3ED), while her `$9683` is `01` from f1773 (CC:EA78) and holds
until the field takes the page back at f2190 (C0:A689).

The port read the record byte live, so the moment the fight ended Flea collapsed from her eight type-1 cells to
four type-0 ones at the wrong offsets -- two fragments off the throne's left. It also never published `$967C` at
all. Both are ported now (the staging writes it, `battleEnemyGenRender` and the idle walk read it), and her box
against the cartridge's f2160 improves at every sampled frame.

### 2. OPEN -- the port gives her an idle animation the ROM does not

On the user's own frame the port's cells are **exactly** the cartridge's OAM shadow:

```
cartridge $7E:0700  (120,63)=80 (104,63)=82 (120,79)=84 (104,79)=86 (88,79)=88 (120,95)=8A (104,95)=8C (88,95)=8E
port                (78,3F)=80  (68,3F)=82  (78,4F)=84  (68,4F)=86  (58,4F)=88 (78,5F)=8A  (68,5F)=8C  (58,5F)=8E
```

-- the same eight, for `type=1 pose=00 foot=(120,111)`. What differs is WHICH POSE the port publishes. Measured
on the cartridge across the whole fight:

* `$990E` (Flea's `$9907`) reads only **00**, then **0F** at f1970 and **04** at f2012 (all by C1:1C69, the
  gather's own publish), back to 00 at f2189. The port also publishes **0B**, which the cartridge never does.
* Her idle-window rows `$9811` (`$97D9 + 7*8`) and `$97D1` (`$9799 + 7*8`) are **all zero** for the whole battle.
* Her committed mode `$974E` (`$974A + 4`) is **FF** from the staging (CC:E351) and never changes, although the
  request `$5E11` becomes 04 at f1855 (C1:9891).
* **The enemy idle walk barely runs at all.** `--hookpc` from build/_orc/s1850.state over 150 frames, with a
  positive control so a silent hook cannot be mistaken for a silent routine:

  | PC | what it is | visits in 150 frames |
  |---|---|---|
  | C1/1C4A | the gather (the control) | **13** |
  | C1/2DA2 | `LDA $A4`, the walk's head | **1** |
  | C1/3234 | the walk's ENEMY arm | 0 |
  | C1/333D | the enemy roster walk | 0 |
  | C1/3349 | its per-slot body | 0 |
  | C1/3364 | the window-row commit | 0 |

  So the head is reached ONCE in 150 frames and takes the PC branch (`C1/2DA4 BEQ`), and the enemy arm is never
  entered -- even though `--monitor 7E00A4:1` shows `$A4` itself cycling 0, 1, 2, 3 (CF:E479). The rosters are
  not the gate: group 2's arm (C1/32A5) always ends by writing `$992D..$992F` = 3, 4, 5 and falling into
  C1/333D, so had it been entered the body would have run.

The port instead calls `battleIdleWalk` with `h->schedA4` cycling 1..3, walks the enemies every dispatch and
gives Flea a window she does not have. Next step is the SCHEDULER, not the walk: find what reaches C1/2DA2 on
the cartridge and how rarely, and drive the port's dispatch from that. Same family as the other clock items
(the anim drain's raster deadline, the 087 pre-roll).

### 3. MEASURED 2026-09-18 -- the scheduler is not the fault either: the MAIN LOOP barely exists in this fight

User item, a second F5 in 0AD during the dual tech: *"she has a different sprite from the original ROM's"*. At
cartridge f1900 / port f3981 the cartridge draws her facing front (pose 00) and the port pose 0B -- the same
item as section 2. Hooks from a state at f1740 (`PEEK_SAVE`), 400 frames, positive control included:

| PC | visits | frames |
|---|---|---|
| C1/1C4A the gather (control) | 38 | f1793 .. f2082 |
| C1/106E the idle tick (C1/0051 entry 3) | **1** | f1856 |
| C1/2DA2 the walk's head | **1** | f1857, `$A4 = 0` -> the PC arm |
| C1/3234 the enemy arm | 0 | -- |
| C1/4058 the action (entry 4) | 1 | f1860 |

The main loop (C1/8127 `LDA #03 / JSR C1/0003`) is reached only after the boot's tail, and the boot BLOCKS twice:
`#08` battle-start post f1777 (CD:3B7D) -> the band f1778..f1791 (CD:0512/05C4/05FE, C1/003C spins on CD/0012) ->
the entrance ladder armed f1790 (C1:34FF) and stepped f1791..f1854 (`$E5` toggled by C1:36A0/3713, ended C1:3697)
-> the first idle tick f1856 -> `$A013 := 1` f1862 (C1:40A9). `$A4` does not move at all from the staging to f1858
(its INC rides the idle tick's frame waits). So in this battle the idle loop runs ONE iteration, it dispatches the PC
group, and no enemy walk ever runs -- Flea's rows stay zero because the walk never reached her, not because anything
gates her out.

The port (CT_BATTLE_WALKTRACE, battle frames): ladder f44..f80, `#08` at f116, combat start f116, the demo tech
committed f125, `$A013` f137 -- and the idle walk runs from f117: group 2 (Flea's) at f117 (commit + rows), f130
(publishes 0B), f137. Its boot order is inverted against the ROM's (ladder BEFORE `#08`), its scheduler advances
from `mvInited` (the boot) instead of from the first idle tick, and the window between combat start and the action
is 21 frames against the cartridge's 6. That is the battle boot/clock (the "battle's CPU clock" item and
the 0AD timing drift of the divergence assistant's triage), and the pose follows from it. Not changed here.

## 7. The demo pass never returns to the idle tick (2026-09-27)

The user, an F5 in the attract's 07D battle: *"one bat has a different animation from the other, that does not happen on the
cartridge"*. After the Frog Squash the right Vamp (slot 3) raised its wings for the ~36 frames of the teardown
(cartridge c5140-5176) while the left one, and both on the cartridge, kept the tech's closing pose 01.

The published pose `$9907+cmb` has two writers: the anim script's gather and the idle tick's walk (C1/10A9 ->
C1/2D9F -> C1/3407). On the cartridge the walk dispatch runs ONCE in the whole 07D battle (`--hookpc C12D9F` from
c4500: c4614, the first iteration's, before the demo's turn), and `$9694` holds 01 01 01 01 02 02 02 02 from staging to
the end. A demo battle is one pass: the ATB handler takes the demo's turn (C1/8461 -> C1/B725 -> C1/B967), C1/B967
returns only once the action has run, and the loop tail C1/83AE `LDA $2989 / BIT #20 / BNE ->83B8` ENDS the fight
instead of `JMP C1/8120`. Measured from c5100: the action ends c5133 (C1:40D3), C1/B223 c5136, C1/8345 / 83AE / EA9D
c5137; C1/8120 and C1/106E are never reached.

The port's frame-A gate (`battleIterFrameA`) knew the pre-dispatch half of that (`demoDispatchAt`) but not the rest:
between the action's end and its demo end it ran one more frame A in every demo battle (0AD f366, 07D f619, 087 f523).
At the 07D that dispatch committed slot 3's idle window (mode FF -> 00) and published its first pose, 00. The gate is
closed now while `h->demoPass` is set (from the demo's turn to its end, the span the ROM spends inside C1/B967): one
walk per demo battle, the cartridge's. Check `attract-demo-battles-walk-once-vs-cartridge`
(tools/attract_demo_walk_cmp.py).

## A sheet may hold 0x800 tiles (2026-11-26)

The gather's source is `(w & 7FF) << 5` past the combatant's sheet (C1/1D4A-1D52): eleven bits, so a sheet may run to
0x10000 bytes. The Lavos Core (id `CE`, sheet at `$7F:8000`, the bits' at `$7F:DCE0`) is 0x5CE0 bytes = 0x2E7 tiles;
its face cell (name 42) takes tiles `2E1 2E2 / 02C 02D` in pose 2B and `2E5 2E6` in 2C (record `E1:E000 + pose * 78`).
The port's drawer kept each slot's decompressed sheet in a 0x4000-byte buffer (0x200 tiles) and drew a tile past it as
blank: the Core's face was a 16x16 hole on every picture of those poses (256 px; found with CT_BATTLE_RENDERWRAM on the
cartridge's WRAM of the frame). The buffer is 0x10000 bytes now (src/app/field.c `ctEnemyShCache`).

## The shadow's attribute is the compose's (2026-11-26)

CF/EA8A writes a combatant's ground shadow as the last entry of its group: tile 02, attribute `$A5E3 | $9F46`. Program
op C9 (CD/1B78) flips bit 3 of `$9F46` and of the eleven `$993C` bytes; E1 (CD/1B9A -> D1/E70A) swaps the palette rows
1-3 with 5-7 on the next frame. The compose runs before the program in a frame (vPos 13 against the line-64 service),
so the OAM with the flipped attribute is the one uploaded with the swapped page -- the colours never change on the
screen. MEASURED on the rule's cartridge, a Lavos replica fight (the end's route, f1198-f1200): `$9F46` 0A from f1199
(CD/1B93), `$23BE` 14A5 from f1200 (D1/E72E), OAM 16 attribute 32 on f1199 and 3A on f1200, the shadow (5,5,5) on both.
The port read `$9F46` when it drew and showed the flipped attribute with the unswapped row for a frame (36 px). It
keeps the attribute the compose read now, beside the cells' (`shadowAttrCmp` / `shadowAttrShown`, as `objPalCmp`).

## A corpse's dissolve follows the combatant's own raster (2026-11-27)

CD/3ED2 ships a dissolve level in $400-byte packets from the combatant's tile base, one an NMI. Which packet a cell's
tiles are in is sec. 3's naming law: cell c's tiles are N, N+1, N+16, N+17 for its OAM name N, and a big enemy's cells
run on into the next combatants' names. For a type 2 outside combatant 3 (layout 5) the names are +00..+06, +18..+1E,
+20..+26 from its own first, so cells 4-7 have their top halves in tiles 24-31 -- the first packet -- and their bottom
halves in 40-47, the second, with cells 8-11 (32-39, 48-55). MEASURED on the rule's cartridge, playthrough leg 143 (a
corpse at combatant 6, `$CCFE` a level every two frames, `$CA27` at the base and at +$400 on alternate frames): the VRAM
tiles whose pixels change are 3 5 7 19 21 23 24-27 31 on f12598, 34 36 37 39 40-43 45 47 50-53 55 on f12599, 0 2 4 16
18 20 24 28-31 on f12600, and so on. The port laid every corpse's cells in combatant 3's raster -- cell c at (c % 8) *
2 + 0x20 * (c / 8) -- so cells 4-7 were whole in the first packet and a level ahead on the frame between the two
(9-10 px a picture). fight_sprites_fx.c battleDissolveRender takes the tile from the cell's name now.


## The PPU's line limits (2026-11-27)

A fight's OBJ are under the PPU's per-line limits like the field's (snes/ppu.c ppu_evaluateSprites): the first 32
entries in range from index 0, then their slivers from the last kept entry back to the first, at most 34. With every
cell 16 px wide a line holds 17 cells; the eighteenth, counted from the back, is the front one's. MEASURED on the
rule's cartridge, playthrough leg 153 f16200 (the Black Omen: two Synchrites, a smoke over Magus): lines 50-61 hold
entries 12 15 16 19 | 24 27 28 31 | 36 37 | 40 41 44 45 48 49 | 54 55 -- 18 entries, 36 slivers -- and entry 12 (x 207,
the front Synchrite's first cell) is not drawn there: the arena shows through its right leg, 53 px. Leg 139 f23100 is
the same picture; f2700, 4 px of a sparkle.

The painter draws back to front through five primitives (battleBlitCell, battleDissolveBlitCells, battleFxBlitTile,
battleFxDrawOam, the target hand), one OAM entry a call. A first walk of the same calls lists the entries
(battleObjCellBegin, mode 1; the list's last is OAM's first: the combatants' walk, then the cloud 4-19, then the bracket
or the hand 0-3), battleObjCellLimits applies the rule and the drawing walk plots the slivers kept.
`CT_BATTLE_OBJLINETRACE=1` prints the list. The WRAM render hosts (`CT_BATTLE_RENDERWRAM`) draw without it.

**A number row's own order (2026-12-22).** The rule reads the list's order as OAM's, so the walk has to lay every row back
to front. It laid a number row's glyphs from left to right, and the row's LAST digit counted as its lowest entry. The ROM's
row goes up from left to right: C1/5BFF-5CAB writes glyph k (k = 0-3: thousands, hundreds, tens, units; MISS is 90 90 9A 9B,
so its two tiles are k = 2 and 3) to `$922D + 16 * cmb + 4k` with the X offset CC:F5C4[blanks * 4 + k], and CF/EEC3-EEE6
copies the four entries into the OAM in that order. MEASURED on the rule's cartridge, playthrough leg 137v (the Mother
Brain, three Displays), f6321, f8112 and f9892: rows 80-85 hold 35 slivers with a three-digit number at x 116-139 the
lowest entries in range, and the one lost is the first digit's (x 116-123); the port drew it and lost the third's (x
132-139), 78, 77 and 71 px. `battleFxPopupRender` lays both kinds of row from the last glyph to the first now. No fixture
has a MISS on a full line: its order is the same writer's (C1/5BFF-5CAB), read and not measured.

**Zombor's thigh (2026-12-24).** The owner saw a piece of Zombor's leg blink in the README's clip. MEASURED on the rule's
cartridge, `saves/attract_087_leg_rule.state` + 521 frames (the demo's f9632): Marle's star comes up beside Zombor, rows 88
and 89 of the picture hold 20 entries in range, 40 slivers, and the last six are not drawn: the picture's columns 120-155 on
those two rows show the bridge, 50 px of the thigh. The port's picture is the cartridge's, 0 px of 256x224 apart. One frame
before and after, no row holds more than 34. Over the demo (11,592 pictures) the limits cut two, f9632 and f9635.

**The mod "No sprite limits"** (`no_sprite_limits`, src/render/obj_limits.h; off by default) draws every entry and sliver in the six
places that apply the rule: the fight (`battleObjCellLimits`), the field (`fieldOamDraw`), the world map (`worldObjLine`), the
title and its wide renderer (title_pic.c, title_intro_mods.c) and the $C3 stages (seq_pic.c `sprites`, whose
STAT77 flags stay the PPU's: entry 6's random numbers read them). tools/sprite_limits_check.py: at f9632 the pixels it gives
back are those of f9631 and f9633, where nothing is cut.

## Host drawing notes (moved out of the source, 2026-12-10)

Comment blocks that stood in `src/render/battle_draw.c`, verbatim; the code keeps the ROM reference and points here.

* **The general enemy render (`ctEnemyShCache`)**

  ```
  General enemy idle render (battle_facing_engine.md sec. 5): the ROM-driven render for every staged enemy id (GATO
  0x92 too: his own renderer, battleGatoRender, was removed on 2026-12-10). Per staged slot: the pose (the idle window's cursor-0
  rest, ptrA[classbase(CC/FB91[$5E0D mode]) + facing*stride], the oracle-staged $97D9[slot*8] law) -> the E3 record
  (type = staged rec +7 & 7: 0 = 4-cell, 2 = 12-cell, staging CEA70-75) -> tiles gathered from the enemy's CT-LZ ROM
  sheet (battle_sheet_decomp.md) -> blit at the live foot with the ROM palette E4:0000 + rec[+2]*24 (colours 1-12).
  Open in the dossier: the window's cycling (ptrB dwells). Draw order inside a slot: high cell first (SNES low oidx on
  top). Below: blit one enemy E3 pose at the live foot from the per-slot decompressed ROM sheet.
  (A cell word names a sheet tile in 11 bits, C1/1D4A: a sheet may hold 0x800 tiles = 0x10000 bytes. The Lavos Core's
  is 0x5CE0 bytes; with room for 0x200 tiles only, its face cell -- tiles 2DF-2E6 -- was drawn blank.)
  ```

* **The tile raster per type / `battleEnemySheetTile`**

  ```
  The tile raster is per type: C1/1CBE `JSR C1/0089` = type * $0E indexes a 14-byte block at CC:F3B6 (six row offsets,
  then +$0C = the words per row ($80) and +$0D = the rows ($85)); C1/1CE7 copies the record's words row by row into the
  combatant's tile buffer. Type 0 = `.. 08 02` (two rows of 8), type 1 = `.. 10 02` (two rows of 16); a cell c covers
  tiles (2c, 2c+1) on both rows, words {2c, 2c+1, W+2c, W+2c+1} with W = words/row. The cells come from
  CtBattleEnemyCells, the ROM's own gather / upload / OAM-template law, which also draws types 2 and 3.
  The tile `src` of the enemy in `slot`: through the combatant's own sheet pointer when it names the ROM (battle.c
  CtBattleCmbRawSheetTile), else from the id's decompressed sheet. NULL: blank, or past the sheet.
  ```

* **`g_bObjVram`: an enemy's tiles are what VRAM holds**

  ```
  AN ENEMY'S TILES ARE WHAT VRAM HOLDS. The gather C1/1C4A builds a pose's tiles into the $7E OBJ mirror; only the NMI
  puts them into VRAM -- CF/E3F8 one group a call on `$A4` (two runs, CC:F957 / F967 / F977) and CF/E481 the combatant
  `$9679` an anim script published (`$A012` 1) -- and the sprites show VRAM's tiles by their OAM names. The fight's boot
  uploads none of the enemies' (CD/09F1's NMI ships no OBJ; the entrance ladder C1/3686 keeps `$A4` at 0, group 0 alone),
  so until a group is first shipped its enemies show what the field and the fights before it left in those words.
  MEASURED on the rule's cartridge, playthrough leg 107 (the Keepers' Dome's mutants, the fight booted on f9823): the boot
  gathers six poses on f9825 (C1:1C66, cmb 0-2, 3, 7, 9 -- `$9912` counts them to 06, and no walk's C1/2DA2 resets it),
  the ladder uploads group 0 on every other frame from f9840, the walks start on f9904; over f9818-f9845 the VRAM of the
  enemies' cells (bytes $0800-$1BFF) does not change, and cmb 7's tiles 6 and 29 (the eye) are not the gather's on f9854:
  the mutant's eye is shut on the cartridge to f9904 where the port drew the pose's (25 px, f9832-f9904). This image is
  those words (VRAM $0000-$0FFF) for the fight: the field's at the entry (C0/0918's save), each upload writing the tiles
  the shipped combatants' published poses ($9907,X) gather to, and the field's again at the return. Types 0-2 only (a
  type-3 combatant never gathers: its tiles are the staging's). CT_BATTLE_OBJVRAM=0 draws from the sheets instead.
  ...and up to word $17FF: the effect's six OBJ sheets, CD/3ED2 shipping each from `$7E:2D00` ($400 bytes) to CD:1308's
  word ($0C00-$1600; battle_effects.c battleFxObjSheetPack, CD/1344). They stay in VRAM after the fight too: the field's BG1 / BG2
  characters 0-255 are $1000-$1FFF (FD/C0D7 `$210B` = 11), so a tilemap word naming one shows the fight's last sheets.
  MEASURED on the rule's cartridge, playthrough leg 93 (loc 0B0, the fight f50533-f51736): VRAM $1000 takes CD/3ED2's
  sheet 2 on each action's staging (a write probe on the DMA: CD:3EB3, `$7E:2D00` -> $0C00 / $0E00 / ... / $1600, 269 sets
  over f0-f54725) and holds the last one after the return; BG2's stale left column (word 0000, f54706 / f54722) shows its
  character 0 at x = 0 (52 px each), where the port kept the field's pre-fight words.
  ```

* **The OBJ VRAM image: a group upload ships the whole run**

  ```
  CF/E3F8 ships its runs WHOLE from the mirror, and the fight's boot zeroed the mirror (CF/FB92-FB9C `STZ $2D00,X` over
  $7E:2D01-$ACEC): a word no gather wrote since goes out as 0 -- the slots of combatants this fight has not got
  included. Groups 1-3 are the enemies' runs alone ($0400-$0BFF, combatants 3-10 at CE:F17C); group 0 is the PC seats',
  whose gathers this image does not keep, so its words stay as they were; and a staged type-3 combatant's tiles are the
  staging's, not modelled here either -- with one in the fight the runs are left as they were. MEASURED on the rule's
  cartridge, playthrough leg 125 (the Blackbird, a fight of two enemies from f90640): CF:FB9A zeroes the mirror of tiles
  88-9F on f90647, group 2's run B ($72AD -> words $0780-$09FF) ships those zeros every 8 frames (CF:E479, from f90734);
  after the fight the wing's robot (OAM 28-31, tiles 88-8E) is blank on the cartridge's pictures until the field drain
  uploads its next frame (C0/CC78 -> C0/B1B2, f92253), where the port drew its pre-fight tiles (286-290 px, f92237-f92252).
  ```

* **`battleEnemyGenRender`, present but off the alive list**

  ```
  A corpse is the dissolve's (battleDissolveRender, from the kill to CF/FE7B's `STZ $96F5,X`). Anything else that is
  PRESENT is drawn, on the alive list or off it: the compose's gate is the presence byte alone (FE845 `LDA $96E9,Y /
  BEQ`, the sorted walk's), and `$AF02` is the target lists'. MEASURED on the rule's cartridge, playthrough leg 34 (the
  prison's fight, ids 3E 3E 3F 3F): slot 1 leaves the list on f15935 (`$AF03` = FF, `$96F9` still 01), runs action 7D
  from f15937 and is on every picture to f15962; the port dropped it with the list (595 px, 25 pictures). A corpse
  that stands (the fight's last kill) or died with no death command has no dissolve and is drawn here as before.
  ```

* **`battleEnemyGenRender`, the published pose**

  ```
  The pose on screen is the published one, $9907+cmb (C1/1C66). Its writers are the idle-tick cursor walk (battle.c
  battleIdleWalk: C1/3407-3489, one enemy group per dispatch, the dwell timer $9694 decremented once per visit,
  cursor $969C, the window rows $97D9/$9799 rebuilt at the $5E0D->$974A commit) and the boot publish (C1/34BA, $A4DC
  = record +4). A live battle reads the host's walk state; a raw WRAM seed render (mvInited = 0) reads the seed's
  own $9907.
  A type-3 combatant never changes pose: the builder's first test is `C1/1C4A LDX $9679 / LDA $967C,X / CMP #03 /
  BEQ RTS`, ahead of the $9907 publish (1C66), the tile upload and the dx,dy template (1F3C), so neither the idle
  walk (C1/345D) nor an anim script's pose (C1/2F10 / 3702 / 4307) reaches the picture: it stays the pose the staging
  published (CC:E366, $9907,X = 00).
  ```

* **`battleDissolveRender`, the scratch sheet's raster**

  ```
  scratch sheet in the combatant's own VRAM raster: cell c's tiles are N, N+1, N+0x10, N+0x11 for its OAM name N
  (CC:FAF3 through CF/EB94), counted from the combatant's first name -- its tile base, CC:F941. A big enemy's
  cells run on into the next combatants' names, so for a type 2 outside combatant 3 (names +00..+06, +18..+1E,
  +20..+26) cells 4-7 have their top halves in tiles 24-31 and their bottom halves in 40-47: the SECOND $400
  packet of a level. MEASURED on the rule's cartridge, playthrough leg 143 (a type-2 corpse at combatant 6,
  `$CCFE` a level every two frames): the VRAM tiles that change are 0-31 on one frame and 32-55 on the next
  (f12598 3 5 7 19 21 23 24-27 31; f12599 34 36 37 39 40-43 45 47 50-53 55). The port laid cell c at
  (c % 8) * 2 + 0x20 * (c / 8) -- combatant 3's raster -- and showed cells 4-7 whole a level ahead on the frames
  between the two packets (9-10 px a picture).
  ```

## A pose past the end of its records wraps inside the bank (2026-12-26)

C1/1C7A-1C9B: the record is `$967B` x stride (C1/00A7) added to the 16-bit address `$1C78,X` (`REP #21 / ADC $A9 / STA $BA`); the bank
byte `$BC` is copied from `$1C7A,X` and takes no carry. A script can publish pose FF: technique AA of id C2 brings DC and DD back,
and for 15 frames `$9907` = FF for the one at combatant 7 (records of 40 bytes at E3:DF98). The record is then E3:0770, whose four
cells stand at (-114, 64), (-115, 64), (-115, 0), (-114, 0): off the picture. The port added the pose in a straight line and read
E4:0770, whose cells fell on the screen. (The OAM it builds was right: `$9F47` holds the offsets of the cartridge's record.) `poseRecAt`
(src/core/battle/battle.c) reads a character's records the same way.

MEASURED on the rule's cartridge, @1D3:14 with C2 revived into AA, 7000 frames: 15 pictures of f2419-f2433 differed, OBJ VRAM tiles 082-097
with them; now 0. Check `battle-pose-ff-record-wraps-in-its-bank-vs-rule-cartridge`.
