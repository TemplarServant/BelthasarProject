# Every ending: what picks it, what it runs, and how to reach it by playing

2026-12-23. A reading pass (issue #36, ROADMAP G1) over the ROM's event scripts: every instruction of the 512 scenes'
scripts walked in line from offset 0 (op lengths of `assets/script.py`). What the oracle has confirmed is marked
**MEASURED**; what only the script says is **READ**; what neither has shown yet is **HYPOTHESIS**. The pictures already
compared are in `other_endings_picture.md` (its runs start in 052 with `$7F0000` poked).

Audited 2026-12-23 with a control-flow walk (both arms of every branch, no overlapping decode in the scenes named here),
each claim then re-read by a second pass. Nothing in the audit was run. **What it changed**: 1D3's won and lost arms were
swapped (sec. 2); the chain at 8A is the story's, not an ending (sec. 4); the telepod meets one fight, not ten (sec. 6);
157 is behind a gate (sec. 2); two more ways to Lavos, one of which the port could not run (secs. 6 and 7; fixed since).

Condition op: `16 aa vv cc nn` tests `$7F00aa` (`$7F01aa` when cc bit 7) against vv -- cc 0 `==`, 1 `!=`, 2 `>`, 3 `<`,
4 `>=`, 6 `&` (`sequence_table.md` sec. 9.18) -- and jumps nn when it is false. `CF pc nn` (C0/388D, `C2/8004` A = 3)
goes on when the member is in the roster, the reserves too (nine entries from `$2980`); `D2 pc nn` (A = 0) looks at the
three active ones.

## 1. The way in

`1DF` (the Lavos Core, script 298) obj0: `D8 93 E0`, the fight. Lost (`$7F01EC` not 0): `DF F7`, world 1F7, the Day of
Lavos (1DC, `FF 07`; `sequence_table.md` sec. 16). Won: `16 A8 80 86 03 / FF 9F` -- with `$7F01A8` bit 7, set only by
scene 1A6 (@0042), the cart's `$30:7FE2` becomes FF and the title offers New Game + -- then `DF 52`: scene 052.

052 (script 9) obj0 @0008 chooses. Scene 00B carries the same script; no exit or op leads to it.

| # | condition (in the script's order) | first scene | the scenes |
|---|---|---|---|
| A | `$7F00DD` & 02 (@0008) | 17B, `FF 81` | sec. 2 |
| B | `$7F0000` >= D4 (@0018) | 10F or 054 | sec. 3: four variants |
| C | 99-A1, AB-D3 (@0093) | 190 | 0CB 14E 09B 192 194 18E 1A0 18F 19E 190 |
| D | A2-AA (@009D) | 0EF | 0EF alone |
| E | 8A-98 (@00C2) | 10F, `$7F015C` = 1 | sec. 4 (8A is the story, not an ending) |
| F | 84-89 (@00DF) | 159 | 1CC between 0A5 0A9 0AD 0B0 0AE 1BF 0AC, then 0A5 |
| G | 75-83 (@0109) | 05B | 05C 05D 05E 05F |
| H | 66-74 (@0118) | 025, `$7F01AA` = 1 | 024 11A 03F 026 02B, 025 between them |
| I | 54-65 (@012F) | 025, `$7F01AB` = 1 | 02C 02D 026 03C 02E, 025 between them |
| J | 2D-53 (@0148) | 0F0 | 0F0 alone |
| K | 27-2C (@0157) | 008, `FF 81`, `$7F006E` = 5 | sec. 5: the player walks |
| L | < 27 (@0170) | 17B, `FF 81` | as A |

C, D, F-J end inside their last scene (a jump to itself or a wait for ever) and hold until the console is reset. None of
C-L but L runs a `$C3` stage. F's 0AD has an `FF 61` @01B4, but behind `16 57 04 06` @0165, the demo's bit (set only by 1AF
and 1B1); F leaves by obj12 @0207-0255. F's 0AC has `FF 96` / `9E` / `9B` in obj9's talk; the ending's arm
(`$7F00DF` & 01, @0212) takes control away and leaves @0343.

What 052 sets for the scenes that follow: C `$7F00F7` bit 7 (@00BA; 190 @0011 then sets `$7F00F8` bit 7, which the other
scenes test); F `$7F01ED` = 1, `$7F00DF` bit 0, `$7F00E0` = 0 (@00E9-00F0), the last its scene counter.

**No ending reaches an op the port has no arm for, nor a `$C3` operand that holds** (READ). The held operands are entries 8 and
12, indices 16-31, entry 2 with bit 5 or 6 set, and the bit-6 forms of 4-7, 10, 11 and 13-15; no script walked uses one.
Not covered: scenes 1C0, 1C4-1C7 and 1CD-1CF, which the walker cannot parse, and stops decided at run time.

## 2. A and L: the developers' room, and `$C3` entry 13 (ported 2026-12-23: entry13_fast_credits.md)

17B is a room the player walks. Its exits lead to 152-156, 17A, 186, 187 and **157** (READ, the exit table; 157's own exit
leads back). 157 is shut until seven people have been talked to, each setting a bit of `$7F0078`: 187 obj8, 152 obj10, 17B
obj14, 17A obj12, 155 obj12, 156 obj8, 154 obj11 (bits 0-6). With 7F there, 17B obj8's talk opens the gate (bit 7). 153 and
186 are not needed. 17B obj14 stands apart: obj15 at tile (8,8) carries the party to him (that it fires by touch is
HYPOTHESIS). 155 has one optional fight (`D8 02 00` @00A7). A and L run the same script; only the op that loads 17B differs. In 157 (script 61) five objects talk, each setting a bit of `$7F0077` (@003F, @0050, @0061, @0077, @008F),
and obj0 waits for all of them:

    0005: 16 77 1F 00 0A     $7F0077 == 1F ?
    000A: E3 00              no control
    000C: BB 01              "Cheers! You made it to one of the endings! ... we have adjusted the credits to suit your style!"
    000E: F0 04              the fade
    0010: FF 2D              $C3 entry 13

`sequence_table.md` had entry 13 as uncalled: its census missed scene 343 (= 157) and its `FF 2D` in scene 261 is operand
bytes. The setup is `$7E:8EA8` (it shares `$7E:8EBE` on with entry 12, `$7E:8E95`, for which no call site was found): `$1E00 =
F6 01`, page B r0 = FFF9, the stars `$5777`, page A `$93E3`, the rolling text's pointer `$4A = $AB1A`, `$48 = $FFE0`. Page A:

    93E3  tasks 3749 579B 37FA; hooks 380B 3843 8C05 388B      9403  task 347A (fade in), 60 frames
    940B  task 9E7B (the rolling text, as FF 2E's), hook 9EFC   9411  call 996F, yield, again (it moves the script on)
    9417  page B r0 = FFFE; sound 81 80; $2133 = 0, $212C = 15; call 9FA9; 256 frames
    942F  task 9897; sounds F0, 81 (80), F6
    9441  $0396 = 0 (the soft reset allowed), $0384 = 0, $038A = 3 (song 3), then a jump to itself: "The End" held

- **MEASURED, the cartridge** (rule): scene 343 by `--teleport 343 7 12 0 --method jmp --frames 120` from the recipe
  `fair_entrance`, `$7F0077` poked to 1F, A pressed every 40 frames: `$0384` = 2D and the credits rolling at f400, "The End" at
  f600, `$0384` = 0 and `$038A` = 3 by f900, the same screen at f4000.
- **MEASURED, the port before 2026-12-23** from the same state: `sequence: op-0xFF 2D -> JML $C3:0000 ($0384=45) -- overlay not ported:
  holding. (at f253)`. The game could not reach this ending's credits or "The End". `CtEndingStageHas` (`src/seq_ending.c`) took
  10, 11, 14, 15; `ctSeqEntry` (`src/title_intro.c`) 1.
- Both are forced states: they show the op and the stage, not the walk that leads there.

It plays now, 0 px from the cartridge: `entry13_fast_credits.md`.

`$7F00DD` bit 1 has one script writer: 1D3 obj0 @0088, when the fight `D8 91 E0` (@0076) is won with `$7F00CE` = 3, i.e. on
the way from the Ocean Palace (19F @05C1). **Won** goes on through obj8 fn4 to 1DA (@0935), then 1DB, 1DF and 052, which
tests the bit before any storyline. **Lost** is the story's own way, 1A7 (@00F3). 1A7's arm for the bit (@020D) is a short
scene with no exit; no way found reaches it with the bit set. With the bit, 1DA hides its gate back (obj12) and its save
point (obj13). The enemy here is EB, 30000 HP; every other way meets EC, 10000 HP.

## 3. B: the last ending's four variants

    001D  $7F006D & 80 (the Epoch flown into Lavos: 1B0 obj11 fn3 @0BC3, before FF 26)  and Crono in the roster?

| `$7F006E` | Epoch lost | Crono | first scene | the stages, READ |
|---|---|---|---|---|
| 1 | yes | yes | 10F 002 04F 050 051 (055) | 051 obj0 fn3 `FF 2A` (@00AA), "The End" |
| 2 | yes | no | 054 050 051 (055) | 051 -> 056 (@00A3), which holds; no `$C3` stage |
| 3 | no | yes | 10F 002 04F 050 051 (055) | `FF 2B` (@0521), 02D 105 059 05A, `FF 2E` (@0126) |
| 4 | no | no | 054 050 051 (055) | `FF 2B`, 02D 105 059 05A, `FF 2F` (@012F), 056, 058, which holds |

Variant 3 is the route's (legs 159-160). The stages of all four are native, and entries 10 and 15 were graded from a hand-off
with the operand changed (`ending-ff2a-picture-native-vs-oracle`, `ending-ff2f-picture-native-vs-oracle`); no graded run has
played the field around them. Scenes no graded leg has entered: 054, 056, 058, and variant 1's and 2's arms of 050 / 051 / 055.

- **Magus.** In variants 3 and 4, 105 @0070 asks for member 6 in the roster: with him 059, without him **08E** (@007A), then
  05A (08E @0056). 105's ending arm needs `$7F0076` bit 1, set only by 051 @0519; clear is the ordinary story, to 1F3.
- The order is 050, 051, 055, 051: the last talk (051 obj9) waits for `$7F006D` bit 3, which 055 sets.
- Variant 2 needs `$7F006F` = 0F: each friend sent into the gate in 051 (Magus counts as sent when absent, @05D7).
- 05A @0121 takes `FF 2E` for `$7F006E` = 3 only; any other value `DE 56 / FF 2F`.

## 4. E: one ending, and a piece of the story

002 @03B0 reads the storyline copied into loc[6]. **8A** goes to 113 (@03BD): this is the story after Magus's castle (8A is
written as 0AC leaves for 10F, and 113 writes 8D @0614). No point where the player could go and fight Lavos was found between
them, so 8A at 052 comes only from a poke; the chain measured in `other_endings_picture.md` is that one.

**8B-98**, the ending, sets `$7F015C` = 2 (@0403) and plays 002 10F 001 10F 00C 10F 0FC 10F 10E 10F 10F: 10F reads the byte (2
to 7), and at 7 obj7 loops on song 49 with the picture lit. The scripts write no 8B or 8C, so a played file has 8D-98.

`$7F006E` = 1 or 3 is tested first (10F @0683 / @06A3, 002 @034D / @0362) and would divert the chain; only 052 and 00B write it.

## 5. K: the walk through the fair

`$7F006E` = 5 changes the lines of the fair's people (005, 1B7, 008) and leaves the player in control. In 005 obj27 / obj28
(@0637, @0655) lead to 04F, whose arm for 5 (@0027) runs a scene and goes on to **057** (@00C9), the captions over a lit
rectangle that PR 410 is about; 057 fades to black and parks. Either person will do, with no other condition (Lucca is
added @0643). The picture runs of 008 had no pad, so they saw 008 alone.

## 6. How to reach each by playing

| way | open when | `$7F00CE` | fights before 1DA |
|---|---|---|---|
| the bucket, 1D0 to 1D2 | storyline >= 4D and `$7F00AB` bit 4 (the first talk sets it, @07EB); from CB shut while `$7F00D8` bit 0 is set and bit 1 clear (1D0 @0754) | 4 | ten |
| the right telepod, 008 obj26 | New Game + (`$7F01CF` bit 4), `$7F006E` not 5; 1B7's two guards (@0496, @04AB) gone, `$7F0055` bit 7, which 005 sets with Marle in the party | 7 | one |
| the Epoch with wings, 1B0 | the gauge at 1999 | 5 | none (`FF 26`) |
| the Epoch without wings, 1D8 | the gauge at 1999 | 2 | ten |
| the Black Omen, 066 / 06B, 1F6 | storyline >= D4 and the era's bit in `$7F01F7` | 6 | ten |
| the Ocean Palace, 19F | the story's own moment | 3 | one (EB) |

Ten = nine forms (15B 15A 15C 15D 15E 1C8 1C9 1CA 1CB, `$7F00DE` = 1-9) and the shell's own. `$7F00AA` bit 6, set when the shell
is beaten, skips them, except in the Ocean Palace. No test of the storyline was found in 1D2, 1D3, 1DA, 1DB or 1DF. A winged
Epoch never lands at the shell, so variant 4 of B needs the bucket.

**No counter has to be poked.** The public saves (`tools/third_party_saves.json`) hold New Game + files in almost every band.
Read from the slots (record offsets of `save_write.md` sec. 1.4); New Game + is `$7F01CF` bit 4, written by FF/FBBB.

| ending | save, slot (from 0) | storyline, place | party | what is left to play |
|---|---|---|---|---|
| L (17B) | Jackie's ch27, slot 2 | 08, 1000 A.D. | all level 99 | the fair, the right telepod, Lavos; then 17B's rooms and 157 |
| L | zophar chrono-6, slot 0 | 03, 1000 A.D. | 99 | the same (Crono alone) |
| K (008) | technoplaza ct-state17, slot 1 | 27, 1000 A.D. | 49-51 | the telepod, Lavos; then the walk of sec. 5 |
| J (0F0) | ct-state18, slot 1 | 4D, 1D0 | 49-51 | the bucket |
| I (025b) | ct-state19, slot 1 | 5D, 1D0 | 49-51 | the bucket |
| H (025a) | ct-state20, slot 1 | 69, 1D0, bucket asked | 49-51 | the bucket |
| G (05B) | ct-state21, slot 1 | 7E, 1D0, bucket asked | 49-51 | the bucket |
| F (159) | ct-state22, slot 1 | 87, 1D0, bucket asked | 49-51 | the bucket |
| E (8D-98) | ct-state23, slot 1 | 8E, 1D0, bucket asked | 50-51 | the bucket |
| C (190) | ct-state24, slot 1 | 9F, 1D0, bucket asked | 50-52 | the bucket |
| D (0EF) | ct-state25, slot 1 | A2, 1D0, bucket asked | 50-52 | the bucket |
| B, variant 4 | ct-state26, slot 1; or chrono-6 slot 1 (D2, 99) | D4, 1000 A.D., no Crono | 51-55 | the End of Time, the bucket |
| B, variant 2 | the same | the same | | the Epoch into Lavos (`FF 26`): no shell |
| B, variant 1 | Jackie's ch27, slot 0 (D6, in 1DA, Crono, 99); or chrono-6 slot 2 | D6 | 99 | back to the End of Time (`lg_epoch_eot`), the Epoch into Lavos: no shell |
| A | fantasyanime ctsave10, slot 2 | C6, 19D | 31-35 | 19F, and its Lavos won: hard at these levels (sec. 2) |

- The route (`tools/playthrough/route.txt`) serves B only: before leg 130 its party cannot win. Variant 1 branches from leg 156
  (the End of Time, the party of level 54): the gauge to 1999 in place of the bucket.
- The parties of 49-55 need the fights played (`tools/battle_pilot.py`); legs 157-159 are the measure of it, about 160,000
  frames for the shell alone at level 54. The level 99 files are far cheaper: `lg_end_inner_lavos` goes from 1DA to 1DB with A
  held; `lg_end_core_defeated` finishes the fights, setting HP four times.
- HYPOTHESIS: that a New Game + file at each storyline is let through 1D2 / 1D3 as the scripts read. No run has done it.

## 7. The Black Omen's way was broken in the port, and is fixed (MEASURED)

World 6's script (loc 1F6) stores the story's next step in `$7F00DA` and the way in, `$7F00CE`, through two natives the port did not have
(C2/7C4F, C2/7C48), and queues tiles with an op it had no arm for (33). A player who beat Queen Zeal's last form met it again, and
further on a black screen for ever. Fixed on 2026-12-23: twelve steps and 2341 pictures of 1F6 are the cartridge's, 06B to the shell's
first form in 15B (black_omen_after_zeal.md). Every op and routine the eight worlds' scripts reach is now in the port
(tools/world_script_census.py); the last were those of world 0 after a defeat by Lavos (lavos_defeat_map.md).

**Still seeded**: both runs begin in 06B with the won fight's writes poked. The played proof is sec. 9's first line:

- Start: the end of leg 155 (scene 135, storyline D5; Marle 54, Magus 54, Ayla 54, Crono 50; 21 Revives, 32 Full Tonics, 52 of item C3).
  A branch leg, so the route itself does not move.
- The way, walked once on the cartridge in 2026-11 with a party of level 43 (its states are gone, its order is known): 136 137 138, the
  pillar 061 062 063 by its left orb, 139 13A 13B 13C 13D 13E 13F, 13C again, 140 141 142 143 (a save point; the Giga Mutant), 061 062
  063 by its right orb, 144 145 (the Terra Mutant), 146, 060 (the Lavos Spawn: the head, no magic), 1C2 (a save point), 1C3.
- The three fights: Queen Zeal (12000), the Mammon Machine (18000), Queen Zeal's last form (the head 20000, no magic on it, hands left
  alone). The level 43 party won all three.
- Then nothing is pressed but the text: 066, 1F6, 06B, 1F6, 1D3, 1F6, 1D3, 15B. The leg ends inside 15B.
- What it has to show: `$7F00DA` 01 02 03 04 05 06 and `$7F00CE` 06 written by the two sides themselves, and the same places in the same order.

## 8. What no graded run covers

- 054 and 058, the 08E arm of 105, and variants 1, 2 and 4 as played. `FF 2A` and `FF 2F` are graded from forced hand-offs only.
- 17B and its rooms; 157's end is graded from a poked state. 008 with `$7F006E` = 5, and 057. 0F0 has 24 frames in a caption check.
- `FF 9F` run by a script: it needs `$7F01A8` bit 7 (1A6), and no leg's expected line has 1A6.
- 002, 0AC, 024, 02C and 02E are run by the ending checks but left out of their expected lines (`other_endings_picture.md`).

## 9. Cost and order

Frames. **Measured**: the bucket's walk to 1D3 6330; legs 157 (the nine forms, level 54, the bucket included) 159480, 158 (the last
form, to 1DB) 62520, 159 up to the Core's exit about 104670: about **326670** from the bucket to the Core won. At level 99 with A
held and four HP pokes, 1DA to the Core won is 41460. The rest are **estimates**; the fights' cost for other parties is a guess.

| order | what | start | frames, estimated | what it would prove |
|---|---|---|---|---|
| 1 | the Black Omen's way, 066 1F6 06B 1F6 1D3 | the end of leg 155 | not estimated | that a played win over Queen Zeal leads to Lavos (sec. 7), with nothing poked |
| 2 | L | ch27 slot 2 | 55000-80000 | the telepod, `$7F00CE` = 7, 17B's rooms, 157, `FF 2D` by the story |
| 3 | B1 | ch27 slot 0 | 90000 | `FF 26` then `FF 2A` by the story |
| 4 | B2 | ct-state26 or chrono-6 slot 1 | 110000-140000 | 054, 051's sending, 056's hold |
| 5 | K | ct-state17 slot 1 | 180000-250000 | the walk to 04F and 057; two members only |
| 6 | B4 | chrono-6 slot 1 or ct-state26 | 200000-380000 | `FF 2F` by the story, 056, 058 |
| 7 | E | ct-state23 slot 1 | 350000 | 001, 00C, 0FC, 10E: no picture compared yet |
| 8 | C, D, F, G, H, I, J | sec. 6 | 340000-350000 each | the way in and a real file's flags; the pictures are compared |
| 9 | A | ch22 slot 0, ctsave10 slot 2 or chrono-5 | 250000 or more | `$7F00DD`; whether a party can win is not settled |

- 7 and 8 share one cost: the same shell and Core with another save. Only the last 12000-25000 frames differ.
- A cheap step before any of them: each ending's scenes from a poked counter, as `tools/endings_cmp.py` does, for those no
  check has (17B, K's walk, 054 / 056 / 058, E at 8D). `$7F006E` has to be 0 for E. It proves the scenes, not the way in.
- No recipe loads slot 1 or 2 of a battery yet (Jackie's press A on slot 0); L, K and most others need one.

## 10. Open questions

- Whether the Ocean Palace's Lavos, then 1DB and 1DF, can be won by a party a recipe can make.
- Whether a New Game + file at each storyline is let through as the scripts read (HYPOTHESIS; no run has done it).
- Entries 8 and 12: no call site in any script walked.
- `$7F00DA` stays 6 after the Black Omen's way and `$7F00CE` is written by only some of the ways in; what a later visit to 1D3
  does with the stale values was not run.
- Flags of a real file that could divert 10F at `$7F015C` = 1 or in B: `$7F0152`, `$7F016E`, `$7F0154`, `$7F00D2` with `$7F0144`.
- The title's New Game + arm (`C2/E66D`, `C2/E841`) is not in the port: it writes `$30:7FE2` and never reads it, so New Game + is
  entered only with a file that carries the flag. The Load screen's erase prompt (`C2/E61B`, `E705`, `E8B7`) is missing too.
