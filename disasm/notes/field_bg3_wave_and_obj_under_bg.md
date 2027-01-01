# BG3's wave a line at a time, and a sprite under a BG pixel that has the colour math (2026-11-11)

Found on playthrough legs 134 / 135 (Death Peak, loc 0F6): the port drew the snow as one flat layer over plain sprites,
19,770 of 57,344 pixels apart from the cartridge 40 idle frames after the cartridge's own state. Three mechanisms were
missing; a fourth case of the second one turned up at the End of Time (loc 1D0) while the first was being checked there.

Every picture below is `tools/field_picture_cmp.py` or its scratch twin: both sides start on ONE cartridge state (the
route's, `saves/playthrough/<leg>.state`), the pad is idle, and the port's picture is compared with the cartridge's at
the lag that fits best (the port's picture P is the cartridge's P+2).

## 1. BG3's scroll is HDMA channel 3's, one line at a time

- FD/C1EE programs channel 3 as DMAP 43 on `$2111` (BG3HOFS twice, BG3VOFS twice), indirect, bank $7F, the table at
  `$7F:1085` (set A) or `$7F:133D` (set B) by `$0153 & 0F`, as the other channels (field_hdma_tables.md).
- FD/C2C1 builds the table each frame (native: src/core/room/hdma_table.c). With the window wave on (`$1DF9`, a location
  property) channel 3's entries are thirteen `90 <wave>` runs of 16 lines over the wave's sixteen dwords, which the
  field tail C5E2 / C732 fills: `$1DFB` += 1, X = `$1DFB & 3E`, `LDA $C0FF30+4k,X / ADC $001D8F / STA wave+4k` and
  `$1D91` at wave+2+4k.
- **Measured, the rule's cartridge** (`ct.exe --hdma <state>` with `HDMA_TRACE_BG=1`, loc 0F6): BG3HOFS on lines 1.. =
  985 986 985 984 982 980 978 977 976 975 976 977 979 981 982 984 ..., BG3VOFS one value: +-5 px over 16 lines.
- **Rooms with `$1DF9` set among the route's 137 end states:** Death Peak 0F6 (legs 134, 135) and the End of Time 1D0
  (legs 54, 72, 83, 106, 130, 137); loc 1A7 (a cutscene room inside leg 130) has it too. `$1D35` is 04 in those end
  states (BG3 built from the map), but nothing in the channel depends on that.

**The port (field.c, the layer-offset block; scene.c `CtFieldSceneSetBg3Rows`, `draw_layer`'s `gDrawRowDx`).** With
channel 3 on (`$0128` bit 3) the field walks the table (`fieldHdmaWalk`, as it does channels 4 and 6). Where a line's
BG3HOFS differs from the first line's, BG3 takes the first line's words as its offset and each row its difference.

- **Row r shows transfer r - 1.** A scroll HDMA writes in a line's H-blank is the next line's. Measured: with row r on
  transfer r, 43 rows of 224 are the cartridge's; with r - 1, all of them.
- **The lines of an open text box are the box's.** Modes 1 / 2 put a plain entry (`$14FC` / `$1504`, another BG3VOFS) on
  the box's 2n lines: those rows are not the layer's and take no shift. Measured at loc 1A7 with the top box open
  (`$0126` = 01, `$0127` = 28; leg 130 f2531): the wave under and around the box is the cartridge's (12,179 -> 846 px,
  the 846 being sec. 4's disc).

## 2. The wave's phase rides BG3's vertical steps

`$1DFB` is not only the builder's: BG3's vertical committers move it four a pixel.

```
C0/9721  (BG3 down, $4C pixels)   per pixel: INC $FB x4, then LDX $91 / INX / STX $91
C0/975F  (BG3 up,   $4B pixels)   per pixel: DEC $FB x4, then LDX $91 / DEX / STX $91
```

The horizontal committers (C0/96B7 / 96ED) and BG2's leave it alone. So the wave is fixed to the layer's rows: as the
snow climbs two pixels a frame the phase goes -8, +1 from the builder.

- **Measured** (`PEEK_WRITEWATCH=1DFB:1`, loc 0F6): eight `DEC $FB` a frame (C0/9768..976E twice) and the builder's INC:
  DB -> D4 -> CD -> C6. The port stepped +1 a frame.
- **The port:** ct_vm.c `camCommit93E1`, the BG3-Y counter's arm adds `4 * w` to `$1DFB`.

## 3. A sprite under a BG pixel that has the colour math is that pixel's SUB pixel

The field's BGMODE is 09 on every frame (the NMI's C0/EA7B `LDA #09 / STA $2105`: mode 1 with BG3's priority bit), so
the order is

    BG3.1 > OBJ3 > BG1.1 > BG2.1 > OBJ2 > BG1.0 > BG2.0 > OBJ1 > BG3.0 > OBJ0

With OBJ on both screens (TM and TS), a sprite pixel that loses the main screen to a BG pixel can still win the sub
screen; if that BG's layer is in the math (CGADSUB) the PPU adds (subtracts, halves) the two: the sprite shows through.

- **Death Peak (loc 0F6):** TM 17, TS 13, CGWSEL 02, CGADSUB 44. The snow's priority-1 pixels are above every OBJ and
  are half-added to the sub screen -- the room, and the party and the Poyozos where they stand.
- **The End of Time (loc 1D0):** TM 17, TS 12, the math adds (the oracle's `--ppuregs`). A character inside a pillar of
  light is under the pillar's priority-1 pixels (OBJ priority 2) and wins the sub screen, so the pillar adds it. The
  port's foreground re-draw covered the character: the lead disappeared in the light.

**The port.**

- scene.c: each compose keeps, for the main screen and for the sub screen, the top BG pixel's *level* against the
  sprites (`BG_OBJ_LVL`, marked by `draw_layer` as each pixel is written, so the last layer drawn decides): the lowest
  OBJ priority that still wins the pixel -- BG3.1 4 (none), BG1.1 / BG2.1 3, BG1.0 / BG2.0 2, BG3.0 1, no BG pixel 0.
  `CtFieldSceneObjLevels` hands both maps out; `CtFieldSceneMainScreen` returns the main screen before the math for
  this setup too (`*objBoth`).
- field.c: `g_objSubMask` is the main level where the pixel's layer has the math (levels 3 and 4), `g_objSubTop` the sub
  level. `drawSprite` mixes a pixel of priority p when `p < mask && p >= top` (the PPU's 5-bit sum, as for a sprite on
  the sub screen alone) and marks it (`g_objSubDone`); the foreground's re-draw leaves marked pixels.
- **Not covered, no case measured:** a priority-0 BG pixel with the math over an OBJ of priority 0 / 1 (levels 2 and 1)
  stays the stencil's (the bake's pixel, unmixed); a sprite that loses BOTH screens under BG3.1 is drawn plain where no
  foreground tile re-draws over it; and the old path for OBJ on the sub screen alone (Manoria, loc 081) still mixes
  without asking the sub level.
- **A fight's boot (2026-11-28).** Through the song's upload the boot shows the field's last OAM, drawn by the OAM pass
  with the battle's priority stamp (`g_oamOvBattle`: `g_bObjSubPrio` = the entry's priority), so every pixel goes through
  plot(), which mixes a battle sprite's pixel itself. The draw mixed it first, and a sprite under BG3.1 took the main
  pixel twice -- (BG3 + (BG3 + OBJ) / 2) / 2. MEASURED on the rule's cartridge, playthrough leg 65 (loc 091's ambush, the
  upload f253-f312): the girl's cells (OAM 28 / 30, palette 6, priority 2) and Lucca's (OAM 39, priority 3) under the
  mist are (OBJ + BG3) / 2 -- (90, 41, 24) at (125, 150) from OBJ (132, 24, 0) and BG3 (49, 57, 57); the port drew
  (66, 49, 41), 342 px a picture. The draw now leaves the mix to plot() when `g_bObjSubPrio` is set
  (`field-picture-boot-sprite-under-the-mist-is-mixed-once-vs-cartridge`).

## 4. A main pixel no layer covers is the backdrop, and the backdrop is in the math only by CGADSUB bit 5

Seen while measuring sec. 1's text-box case: loc 1A7 (leg 130 f2531), the black disc in the middle of the plasma. The
cartridge draws it solid black; the port drew dimmed plasma, 846 px, before and after secs. 1-3.

- The screen: TM 13 (BG1, BG2, OBJ), TS 04 (BG3, the plasma), CGWSEL 02, CGADSUB 02 (the math on BG2 alone, adding),
  W12SEL 22 with TMW 17: window 1 takes BG1 and BG2 off the main screen inside the disc.
- Inside the disc no main layer is left, so the main pixel is the backdrop (CGRAM 0, black). The PPU mixes the sub
  pixel into it only when the backdrop is in the math -- CGADSUB bit 5 (`ppu_handlePixel`: layer 5's `mathEnabled`). It
  is clear here: black.
- **The port** showed the sub pixel wherever no main layer covered, whatever CGADSUB said (the right picture when bit
  5 is set, the backdrop is black and the math adds without halving). scene.c `CtComposeScene`: `back_en` = bit 5 of the
  live CGADSUB; with it the backdrop takes the sub pixel through the same 5-bit sum as a layer, without it the pixel is
  CGRAM 0. `CtSceneLayers.backEn` hands the same bit to the frames-between drawer (fieldnative.c).

## 5. Results

| state (idle pad) | before | after |
|---|---|---|
| leg 134's end, Death Peak 0F6 (+12, +40, +133) | 19,770 px | 0 |
| leg 106's end, End of Time, the lead in a pillar | 3,605 | 0 |
| leg 130's end, End of Time | 2,187 | 0 |
| legs 54, 72, 83, 137's ends, End of Time | -- | 0 |
| scene 200 (the oracle teleported there), sunbeams over three sprites | 428 | 0 |
| leg 130 f2531, loc 1A7, top box open: the wave | 12,179 | 846 |
| the same, with sec. 4's backdrop | 846 | 0 |

Checks (docs/TESTING.md, `tools/field_picture_cmp.py`): `field-picture-death-peak-snow-vs-cartridge`,
`field-picture-end-of-time-pillar-vs-cartridge`, `field-picture-backdrop-out-of-the-math-vs-cartridge`; nine mutations,
all killed. In the playthrough check ten legs' end pictures moved with secs. 1-3, all toward the cartridge.

## 6. The frames between (a mod), and what is left

- **The native drawer of the frames between** (fieldnative.c, the 60+ fps mod) composes the map's layers at their own
  scrolls and knows neither BG3's rows nor a sprite mixed in as a sub pixel. On a frame that has either (`g_bg3RowOn`,
  `g_objSubMixed`) the field hands it no layers, and that frame's in-betweens are the reprojection's (`CtMotRaster`),
  from the frame's own picture. Teaching the native drawer both is open.
- **A sprite's colour math in the frames between** (issue #422) is the frame's own, `fieldColWindowApply`: an OBJ pixel of palettes
  4-7 takes the sub screen's pixel where there is one, else the fixed colour, with or without a colour window. The native drawer used
  to add the fixed colour alone, and only inside a window, so with the frames between on the light of a sub screen was missing from the
  figures: loc 050 at the end of the game (`$0BE0` = 17), 08D, Frog's Burrow (52, halved), and 147, the Sun Keep of 65,000,000 B.C. (13).
- **The map under a colour window that adds the sub screen** (loc 051, the last talk: op FF 97's circle with `F1 9F 00`, CGWSEL 12, `$0BE0` = 17,
  BG3 on the sub screen): the native drawer added the sub screen past the circle too, and inside it the fixed colour on top. As in the frame, the
  math is now prevented past the window, and inside it a pixel takes the sub screen's pixel or, with none there, the fixed colour.
- **Death Peak's frame rate in the port:** a BG3 that moves every frame re-bakes the room every frame (about 20-30
  frames a second headless on a loaded efficiency core against 90-120 in other rooms). The picture is right; the cost
  is the bake's.

## 7. BG3's priority-1 pixels are above every sprite, math or not

Found by putting every end state of the route through this note's method (both sides from ONE cartridge state, an idle
pad): Magus's lair (loc 0A5, legs 87 / 88) is 299 px
away at EVERY lag -- a picture that stands still and still differs is the drawing, not a frame of lag. Both legs had been
filed as timing unseen.

- The room: TM 17, TS 00, CGADSUB 00 -- no colour math. The cartridge's OAM has the twelve bats at priority 3 (entries
  16-23 and 40-71).
- The dead trees' silhouettes are BG3 priority-1 tiles. Under BGMODE 09 (sec. 3: the field NMI's C0/EA7D, the only
  BGMODE write in bank C0) they are above OBJ3, so a bat shows only where a tree lets it: the cartridge has a pair of
  eyes here and there, the port drew every bat whole over the trees.
- **The port's foreground pass** re-drew BG1's and BG2's priority-1 pixels over sprites of priority 2 or less, and
  nothing of BG3's (the bake's own comment had BG3.1 "stay background"). Now it also re-draws every pixel whose main
  level is 4 (sec. 3's map), over the front sprites too, but for a pixel a sprite was mixed into. fieldnative.c (the
  frames between) skips a sprite pixel under BG3.1 the same way.

- **A mixed pixel is left alone, in either setup.** The first form of the pass skipped a pixel a sprite was mixed into
  only with OBJ on both screens (sec. 3). With OBJ on the sub screen alone -- the 2300 A.D. rooms' dust (loc 0D6: TM 04,
  TS 13, CGADSUB 44), Denadoro, Mt. Woe, Manoria -- the whole room is seen through BG3 and so are the sprites, mixed by
  the older path; the pass covered them with plain dust. The full run caught it: nine playthrough legs (38, 39, 41, 42,
  44, 49, 66, 111, 132; 415 px at loc 0D6) and the checks field-manoria-frog-blob and
  field-textbox-under-the-rule-vs-logical-oracle. The pass now skips `g_objSubDone` whenever a sprite was mixed; the
  frames-between drawer skips a sprite under BG3.1 only with OBJ on the main screen (`CtSceneLayers.objMain`).

Measured:

- legs 87's and 88's end states 299 -> 0 px; loc 0D6 (leg 38's end) 0 px before and after, 415 with the first form.
- **The attract's own visit to the room** (visit 10, port f5337-f6257 = cartridge f3270-f4190 by the audit): only
  f5505-f5710 change, the bats' stretch. Whole frames against the rule's cartridge (tools/frame_region_cmp.py, the
  lockstep vehicle): port f5540 = c3473, f5600 = c3534 and f5680 = c3614, 57344 / 57344 each; before, f5540 was 263 px
  away. The audit (tools/attract_divergence.py) has the same 25 events before and after, none in this visit.

Checks: `field-picture-bg3-above-every-sprite-vs-cartridge`,
`field-picture-sprites-on-the-sub-screen-under-bg3-vs-cartridge` (the guard of the first form's mistake) and
`attract-0a5-bats-behind-the-trees-vs-rule-cartridge`.

## 8. A fight's sprites are the same OBJ layer

The room's screens stand through a fight outside the HUD's lines. Measured on the rule's cartridge, Magus's castle
loc 1BF, the Vamps' fight of playthrough leg 95 -- `--ppuregs` in the field (f600) and in the fight (f730) reads the
same: mode 1, TM 1D (BG1 BG3 OBJ), TS 19 (BG1 OBJ), `addSub` 1, `half` 1. The mist is BG3's priority tiles: above
every sprite on the main screen, half-added to the sub screen, where the combatants are. So a Vamp or a head under
the mist is seen THROUGH it (sec. 3's rule), in the fight as in the field.

The port plotted its battle sprites over the composed room: the lone Vamp whole and bright, Marle's hair orange
(leg 95 f730: 408 px, the same at lags -2..+1; f900: 182 px of the Vamps' wings). `plot()` (field.c) now gives a
battle sprite's pixel sec. 3's rule against the frame's own g_objSubMask / g_objSubTop / g_objSubRgb (built with the
arena's row scroll): `g_bObjSubPrio` is the OBJ priority of the sprite being drawn -- a combatant's `$99B5 + cmb`
bits 4-5 (CF/EB1E), the shadow's `$A5E3 | $9F46`, the bracket's attribute -- and the pixel is the sub pixel where
that priority is below the mask and at or above the sub screen's own level. The foreground's re-draw leaves a mixed
pixel, as the field's does. After: f730 0 px, f900 the bracket's 52 px alone (open, below).

The other setup, OBJ on the sub screen alone: Manoria's cathedral (loc 081, TM BG3, TS BG1 BG2 OBJ, CGADSUB $24),
the Naga-ettes' fight from saves/field_re/m81_nuns_lake.state played idle. The combatants under the sunbeams are the
beams' sub pixels, brightened: the whole frame at the cartridge's f450 and f480 went from 90 px (at every lag at
f480) to 0. The frame canary `battle-obj-priority-3-over-priority-tiles` was re-pinned with it.

Open:

- **BG3's priority-1 pixels with no math** (sec. 7's case, Magus's lair's trees) under a fight's combatants: not
  measured in a fight; the port still draws the combatants over them.
- **The target hand, the popups and a program's sprite cloud** are plotted without a priority (never mixed).
- **A fight's picture is not one lag.** Leg 95 f900: the cartridge's bracket shows CGRAM `$233C` = 35AD, the word
  CF/E5AA wrote two frames before (rows f898 / f899 / f900 = 35AD / 318C / 2D6B on both sides), and the port's picture
  shows 318C: the pulse leads the cartridge's by one frame. The combatants and the room's tiles lead it by two to
  three (a Vamp's frames change on the cartridge's f888, f891 ... f912 and on the port's f885, f889 ... f909; f900
  itself is a frame both sides hold, which is why it reads the same at lag 0). So within the port's own picture the
  pulse -- and the message window, which leads by one too -- stands a frame or two behind the sprites. Not derived
  (disasm/notes/field_bg_anim.md, "The IRQ across a fight and a load", has the tiles' side).

Check: `field-picture-fight-sprites-through-the-mist-vs-cartridge`.

## 9. The levels of the frames between (a mod; 2026-12-26)

`CtMotRaster` moves the frame's own pixels, each by its owner (motion.h), and puts back what a sprite moving away
uncovers: every pixel the sprites put down, covered or not. Which of two owners stands in front has to be the PPU's
answer, or a covered sprite comes back over what covers it, on every frame in which anything in the room moves.

- **BG3's priority 1 has three levels there**, not one (`fieldFrontOwner`). With no colour math at the pixel it is over
  every sprite (sec. 7): BG3T. With math the sprite is its sub pixel (sec. 3) and must stay in sight as it moves: the
  plain BG3, behind every sprite. With math, but with the sub screen's own priority-1 pixel over the sprite, the mix has
  no sprite in it: BG3F, the foreground's level.
- **BG1's and BG2's priority 1 the same way:** where a sprite is seen through them, the plain owner. The End of Time
  (1D0) cut the edge of a moving figure in the light there.
- **Not one level for all of BG3.1.** With BG3T everywhere, halfway between two frames, the snow of 0F6 hid 998,482 of
  the 6,752,284 points of figures seen through it (4x, leg 135's first 1200 frames). This count is from a throwaway
  build and rests on the port's own owners, not on the cartridge.
- **OBJ is settled first.** The OBJ line is evaluated by the OAM order alone, and only the sprite that wins a pixel meets
  the layers, with its own priority. Pairwise the three do not agree: a priority-3 sprite A over the foreground F, a
  later priority-2 sprite B over A, F over B. The PPU shows F. So where pixels of both kinds land on one cell, the
  sprites have a plane of their own (`knotFind`), and its winner meets the map. Real: loc 082 at leg 24's f71, 17 px in
  two frames; small counts in 20 more legs of the route's first 100. What it costs, at 4x, on twelve legs' first 200 to 700
  frames (four of them in 256 and in 16:9, eight in 16:9; the fastest of 15 tries a frame): 0.00 to 0.04 ms a picture on
  average, at most 0.18 ms on one frame, where the same drawing timed twice is up to 0.16 ms apart.

Measured by CT_MOTSTILL=1: a frame redrawn with nothing moved must be the frame. Before, 804 frames of
`yakra_defeat_039.state`'s run in 0C6 differed, 206 of the attract's in 0A5, 608 of legs 134 / 135's in 0F1 / 0F2 / 0F6;
now none.

**An object is listed at one place a frame.** The list of a frame names an object once for each of its sprites, and the last
frame's is found by the object alone. The lead was listed first at the program's place (`fm->px` / `py`,
`fieldSpriteOwners`) and then, by his OAM entries, at the VM's (`CtSceneActor`, `fieldFrameObjsFill`). On the frame a script
puts him elsewhere the two part, and his sprites were moved by the distance between them: 36 frames in 16 of the route's 223
legs (loc 1B7 1 px, 1D9 7 and 12 px, 173 16 and 32 px, 171). He is listed at the VM's place now, and CT_MOTSTILL counts the
frames that hold an object at two.

Open: a pixel of a sprite seen through light carries the light of the place it was drawn at until the next frame. The
native drawer does not take these rooms (sec. 6). What a priority-3 sprite covers of the foreground is not in the frame,
so when a later sprite moves onto it the foreground cannot come back there before the next frame.

Check: `frames-between-put-each-layer-back-at-its-own-level`.

## Source notes (moved out of the source, 2026-12-10)

* **The BG3 wave under a fight's boot** (`src/app/field.c`). Under a fight's boot the tables are still the field's: the
  fight's NMI and IRQ come on the module's third tick (battle_nmi.c battleFightNmiOn; D1/F1B0), and until then the field's
  NMI C0/EA63 runs FD/C1EE on the set $0153 names -- the entry's build C0/1899-18A2 (FD/C2C1 under $53 bit 7: the
  battle tail, no wave step) is one of them. The page ($1D87-$1D92) is C0/0918's copy; $0128, $0153 and the tables in
  $7F are where they always are. MEASURED on the rule's cartridge, playthrough leg 136 (Death Peak's snow, the fight
  from f804): c805 is set A as f803 built it (the wave at $1DFB AD) and c806 set B, whose wave words are still f802's
  -- c804's picture to the pixel; the port drew the boot's pictures with no line wave at all (19240 px).
