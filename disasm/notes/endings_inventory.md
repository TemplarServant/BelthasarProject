# Every ending: what picks it, what it runs, and how to reach it by playing

2026-12-23. A reading pass (issue #36, ROADMAP G1) over the ROM's event scripts: every instruction of the 512 scenes'
scripts walked in line from offset 0 (op lengths of `assets/script.py`). What the oracle has confirmed is marked
**MEASURED**; what only the script says is **READ**; what neither has shown yet is **HYPOTHESIS**. The pictures already
compared are in `other_endings_picture.md` (branch of #36; its runs start in 052 with `$7F0000` poked).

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
| E | 8A-98 (@00C2) | 10F, `$7F015C` = 1 | sec. 4: two chains |
| F | 84-89 (@00DF) | 159 | 1CC between 0A5 0A9 0AD 0B0 0AE 1BF 0AC, then 0A5 |
| G | 75-83 (@0109) | 05B | 05C 05D 05E 05F |
| H | 66-74 (@0118) | 025, `$7F01AA` = 1 | 024 11A 03F 026 02B, 025 between them |
| I | 54-65 (@012F) | 025, `$7F01AB` = 1 | 02C 02D 026 03C 02E, 025 between them |
| J | 2D-53 (@0148) | 0F0 | 0F0 alone |
| K | 27-2C (@0157) | 008, `FF 81`, `$7F006E` = 5 | sec. 5: the player walks |
| L | < 27 (@0170) | 17B, `FF 81` | as A |

C, D, F-J end inside their last scene (a jump to itself or a wait for ever) and hold until the console is reset. None of
C-L but L runs a `$C3` stage (F's 0AD has an `FF 61` @01B4, the staff credits; whether F reaches it was not read -- its
measured chain goes on to 1CC, so it does not there).

## 2. A and L: the developers' room, and `$C3` entry 13 -- NOT PORTED

17B is a room the player walks. Its exits lead to 152-156, 17A, 186, 187 and **157** (READ, the exit table; 157's own exit
leads back). In 157 (script 61) five objects talk, each setting a bit of `$7F0077` (@003F, @0050, @0061, @0077, @008F),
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
- **MEASURED, the port** from the same state: `sequence: op-0xFF 2D -> JML $C3:0000 ($0384=45) -- overlay not ported:
  holding. (at f253)`. The game cannot reach this ending's credits or "The End". `CtEndingStageHas` (`src/seq_ending.c`) takes
  10, 11, 14, 15; `ctSeqEntry` (`src/title_intro.c`) takes 1.
- Both are forced states: they show the op and the stage, not the walk that leads there.

What is new for a port of it: the setup's order, tasks `$579B` `$9897`, hooks `$8C05` `$3843`, calls `$996F` `$9FA9`
(`tools/race_task_census.py`'s "no scene calls" list, now called). `$9E7B`, `$9EFC`, `$347A`, `$37FA`, `$380B`, `$388B` serve
other entries already (READ; not checked one by one).

`$7F00DD` bit 1 is set by 1D3 obj0 @0088 when the fight `D8 91 E0` is won with `$7F00CE` = 3, i.e. on the way from the Ocean
Palace (19F @05C1). 1D3 then goes to 1A7 (@00F3), whose obj0 @020D has a scene of its own for that bit. What leads from there
to 052 was not read to its end.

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
105 has a second way out, `DF 8E` (@007A), to 08E and from there 05A (08E @0056); its condition was not read.

## 4. E: two chains, not one

002 @03B0 reads the storyline copied into loc[6]: **8A only** goes to 113 (@03BD), the chain measured so far. **8B-98** sets
`$7F015C` = 2 (@0403) and plays 10F 001 10F 00C 10F 0FC 10F 10E 10F, each scene raising the byte, until 10F sees 7 and holds.
That is why 001, 00C, 0FC and 10E "were not reached" with the counter at 8A.

## 5. K: the walk through the fair

`$7F006E` = 5 changes the lines of the fair's people (005, 1B7, 008) and leaves the player in control. In 005 obj27 / obj28
(@0637, @0655) lead to 04F, whose arm for 5 (@0027) runs a scene and goes on to **057** (@00C9), the captions over a lit
rectangle that PR 410 is about; 057 ends in a wait. The picture runs of 008 had no pad, so they saw 008 alone.

## 6. How to reach each by playing

Three ways to Lavos before the Black Omen (READ): the bucket in 1D0 (its question asks for `$7F00AB` bit 4, which the first
talk sets, @07EB), `FF 83` to 1D2; the right telepod in 008 (obj26: only with `$7F01CF` bit 4, New Game +), 1D3 with `$7F00CE`
= 7; the Epoch's gauge at 1999, 1B0. The bucket and the telepod meet the shell's fights in 1D3 (leg 157's chain); the Epoch
flown in (`FF 26`) goes straight to 1DA, past them.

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
| E, long (8B-98) | ct-state23, slot 1 | 8E, 1D0, bucket asked | 50-51 | the bucket |
| C (190) | ct-state24, slot 1 | 9F, 1D0, bucket asked | 50-52 | the bucket |
| D (0EF) | ct-state25, slot 1 | A2, 1D0, bucket asked | 50-52 | the bucket |
| B, variant 4 | ct-state26, slot 1 | D4, 1000 A.D., no Crono | 51-55 | the Epoch to the End of Time, the bucket |
| B, variant 2 | the same | the same | | the Epoch into Lavos (`FF 26`): no shell |
| B, variant 1 | route leg 137 on, or zophar chrono-6 slot 2 (D5, Crono, 99) | D5 | | the Epoch into Lavos: no shell |
| A | fantasyanime ctsave10, slot 2 | C6, 19D | 31-35 | 19F, and its Lavos won: hard at these levels (sec. 2) |
| E, short (8A) | none found | | | no save stands at 8A, a moment inside 0AC: a poke until a route is played there |

- The route (`tools/playthrough/route.txt`) serves B only: before leg 130 its party cannot win. Variant 1 branches from leg 156
  (the End of Time, the party of level 54): the gauge to 1999 in place of the bucket.
- The parties of 49-55 need the fights played (`tools/battle_pilot.py`); legs 157-159 are the measure of it, about 160,000
  frames for the shell alone at level 54. The level 99 files are far cheaper: `lg_end_inner_lavos` won with A held, though
  `lg_end_core_defeated` still sets HP four times.
- HYPOTHESIS: that a New Game + file at each storyline is let through 1D2 / 1D3 as the scripts read. No run has done it.

## 7. The order, by what each would prove

1. **L, the developers' room** (ch27 slot 2, level 99): an engine gap the player meets, entry 13; New Game +'s telepod;
   17B and its nine rooms; 1D3 with `$7F00CE` = 7. The stage can be ported and graded first from the forced state of sec. 2.
2. **B, variant 1** (the Epoch into Lavos, D5): `FF 26` then `FF 2A` played by the story, no shell fights: the cheapest played
   ending with stages no run has reached that way.
3. **B, variant 4**: 054, `FF 2F` by the story, 056, 058. **Variant 2** with it, 056's other arm.
4. **E, the long chain** (ct-state23): 001, 00C, 0FC, 10E as an ending -- no picture of it compared yet.
5. **K** (ct-state17): the player's walk to 04F and 057.
6. C, D, F, G, H, I, J: their pictures are compared from a poked counter already; a played run would prove the way in and
   what a real file's flags change.

## 8. Open questions

- What leads from 1A7's `$7F00DD` arm to 052 (ending A), and whether the Ocean Palace's Lavos can be won by a party a recipe
  can make.
- Entry 12 (`$7E:8E95`): no call site in any script walked. A walk in line from offset 0 can still lose its step after data, so
  this is "none found".
- The port writes `$30:7FE2` (`src/move.c`, op `FF 9F`) and no C source reads it: the title's New Game + arm (`C2/E66D`,
  `C2/E841`) is listed as open in `boot_loader.md`. A New Game + file loads as any other save (HYPOTHESIS); starting one in the
  port is not possible.
- 105's way to 08E, and who sets the flag it tests.
- Whether 17B's visit needs every room or only 157's five talks: READ says 157 only; `$7F0078` counts the others' (17B
  @00DF-00F1) for lines of dialogue.
