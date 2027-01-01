# The widescreen's adjustments scene by scene (issue #50, a mod)

`src/app/field_wide_scenes.c`. Outside the ROM mandate: it runs only with the widescreen on, changes the picture alone and writes
nothing to the game (the object's words, its latch `$0F00,X` and every collision stay the ROM's). The owner's decision
(2026-12-22): adjust the scenes one by one, as the Steam release does, instead of fading every object that pops.

## 1. Why objects pop

A script knows that the SNES shows 256 columns. It places an object one or two tiles past them, shows it (`$1A81,X`), waits and
walks it in; or walks it out and hides it there. The ROM latches and draws an object only from two tiles past the view on
(C0/A88D), so nobody saw it. At 16:9 the picture has 71 more columns on each side, and the place is in it.

`CT_WIDEPOP=1` lists what pops (docs/DEBUG_SURFACE.md). The table's numbers are measured on the port with that census and a trace of
the objects' words, frame by frame, over the route's legs (tools/playthrough); script addresses are the running script's
(`$1180,X`, header included).

## 2. The five kinds

- **Enters.** The picture walks from past the frame's edge to the tile the script will place the object on, so that it reaches it
  when the object walks on; from there the object's own state is its picture. It needs a cue before the script's placement: an op of the
  script that calls the object, a fixed number of frames earlier. At 2 px a frame, and faster only when the frame's edge is farther
  than that covers (21:9). When the picture is early it stands on the tile and waits.
- **Leaves.** Hidden beside the view while walking out: the picture walks on at its pace until it is out of the frame.
- **Goes.** Set farther along the same side after walking there: the picture walks to the new place.
- **Stays.** Hidden from the load until the lead comes near, then always shown on one tile: the picture stands there from the load.
  Not once the 256 view has shown that tile with the object hidden, and not when the object whose script shows it is gone (sec. 8).
- **Waits.** Shown beside the view for what comes after the next fight: not drawn until that fight.

Two frames with the sides not drawn between them (a fight, a menu) end whatever was under way.

## 3. The scenes

| Loc | Object | Kind | The cue, and the frames from it until the object walks on |
|---|---|---|---|
| 015 the arrest (leg 30) | 31, 32 | enters, right | object 16's `AD 1E` at 0ED5; 66. Placed at f4645 on tile (13,34), walks at f4649, latched at f4674 |
| | 29, 30 | enters, left | object 16's `AD 1E` at 0EE6; 66. Tile (2B,34) |
| 02F Heckran's cave (leg 58) | 14 | enters, right | object 0's `D9 B9 35 BA 37 BA 32` at 03C7, the party's walk; 84 on that leg. The walk's length follows where the party stood, so the table says 68: early is a wait on the tile, late would be a jump |
| | 15, 16, 17 | enters, right | the `BA` before each call (03D1, 03D5, 03D9); 32. Tile (28,32), one every 32 frames |
| 070 the bird (leg 14) | 11 | stays | hidden from the load; shown on tile (0B,04) at f293, by the lead's place (object 10's loop, 008D-00C6: calls fn4 / fn5) |
| 087 Zenan Bridge, the first visit (leg 61) | 21, a knight | goes, left | its script walks it to tile (2B,09) and sets it on (26,08) in the same visit (09F8, 09FB): 83 px at f18820, out of the picture (the view stands at its column 142) |
| 087, the second (leg 63) | 21, 22, 23 | waits | the fallen knights: they blink out in the view, then are shown aside at f1715 (0A39, 0ADC, 0B72), two of them in the left side; the fight begins at f2021 |
| | 25 | enters, left | object 1's `E7 04 01` at 0493, the camera's move; 68. Tile (16,08) |
| | 28, 26, 27 | enters, left | object 1's `AD 09` at 0499 (36), `BA` at 04AA and 04AE (32) |
| | 10, Ozzie | leaves, left | walks to tile (0,8), the room's left edge, and object 1 removes him (`0A 14` at 04C7; the cue is the next op, 04C9), f21804 |
| 091 Denadoro (leg 65) | 9 | leaves, left | hidden by its own script at 0308, 22 px left of the view, at f3588 |

Looked at and left as they are:

- **0D4, Lab 16's rat (leg 38)**: hidden at f2129, 35 px before the frame's edge. A row that walked it on changed no pixel of 29
  pictures: the room's front covers the place.
- **083 (leg 25)**, objects 8, 9, 11 and 12: kept on tile (30,30) while the lead is far, set at the doors (96,559) and (608,559) as
  the lead comes. They stand behind the wall (OBJ priority 0): the 40 x 48 pixels round the place are the same before and after.
- **096 (leg 65)**, object 12: shown at f45776 14 px under the picture's last line, behind a bush, and walks up from there. Nothing of
  it shows on that frame.
- **07A (leg 27)**, object 16, a light at 5 px a frame: shown 8 px inside the frame's edge.

Measured at 16:9 on 2026-12-22 over 20 legs of the route: 13, 14, 17, 24, 25, 27, 28, 30, 36, 38, 46, 58, 59, 61, 62, 63, 64, 65, 71 and 85.
The other legs were not run again since October's census (23 pops over 75 legs, de625d2); an idle object it had in 077 did not come up in these. The rows were tried in 21:9 and in the display's picture too.

## 4. The version of October (06cf078)

It had three rooms (070, 087, 091) and was reverted the same day, by the owner's decision, to be done later (de625d2). What differs now:

- 070: the bird was held where it stood hidden, and slid 3 px a frame to its place when shown; now it stands on that place.
- 091: the figure stood where it was hidden for the rest of the visit; now it walks out.
- 087: the same rule for the fallen knights; the bones, Ozzie and the first visit's knight are new.
- 015 and 02F are new. The rules are in a file of their own, not in the sides' loop.

## 5. What is graded

`tools/wide_side_scenes_cmp.py` (checks `wide-side-scenes-short`, `-cave`, `-bones`, `-first-bridge`): each scene at 16:9 and with the option
off. No pop in the location; the game's own 256 columns stand whole in every wide picture; the cells the playthrough grades are the
same on every frame of both runs. Before the table: 1 pop in 070, 2 on the bridge, 1 in 091, 4 in 015, 4 in 02F, 4 of the bones, 1 for Ozzie, 1 on the first visit.

## 6. Colours past the picture (issue #404)

**The ROM.** An object has an OBJ palette row only near the picture. The window is C0/A88D's (about 32 px past the 256 columns, 16
above, 40 below). As the latch `$0F00,X` rises, C0/7170 claims a row (`$0F81,X`; the owners are `$0B80[row]`, bit 7 = free) and uploads the
object's own 12 colours; objects of the same key `$1400,X` share one (C0/7324). As it falls, C0/734C frees the row and leaves its colours
there. A script recolours the row, not the object: op 0x88 arms the record at `$7E:0520` that FD/E39C ticks (`CtObjSlotService`), so
an object that comes back has its own colours until its script runs the op again.

**What the mods did.** They drew an object outside the window from its sprite sheet. One the script had recoloured changed colour as it left
the window, in the sides or in the extra lines, where it is seen.

**What they do** (`objRowsStep`, `fieldWideObjRow`: src/app/field_flow.c; read by the sides and by `fieldTallSprites`). Every object is in one of
three states:

- *Its sheet's colours.* It has not been near the view, or it has been out of all that the mods draw since. They are the colours the ROM
  will give it as it latches.
- *The row it last had.* While it is latched the picture copies its row from the live page. Once the latch has fallen the copy stays as it
  is: the row is no longer the object's.
- *Its loop's colours*, for an object whose own script recolours it at every pass (`kTinted`, src/app/field_wide_scenes.c): near or far, computed from its sheet
  by the ROM's own service. Of the loops in the scripts, those that can be seen to cross the view's edge are Mt. Woe's two sparkles, 188 object 15 (0219-0242)
  and 189 object 12 (011D-0146), both `88 44 0F FF 01`, blue at full; and the Sun Keep's stone, object 8 of 040, 0BF, 0FD and 0FF, which goes up and down (`88 40 0F 0F 08`,
  then `88 40 0F F0 08`).

A ramp's level (`objRowRamp`) comes from the records the op arms at `$7E:0520`, known by their operands, as the object keeps no reference to them. In 040 and 0FF,
and for 6 frames of the cycle in 0FD, the loop arms the next one while the last still runs. The row then has what the last one to tick wrote (FD/E82C, in the records' order), and its own colours, level 0,
where a fall ran out (FD/E8AC). So the records are compared with the last frame's to see which one ticked.

The op recolours the row the object has at that moment (`$0F81,X`). If the ROM gives the object another one as it latches, that one has the sheet's
colours until the op comes round, up to 96 frames later. So the picture has the loop's colours only while the ramp is on the row the object has, or would get now, as
C0/721C chooses it (`objRowNext`): 0BF's stone, first time up, as the sparkle of what lies there (object 10, three tiles to its left and one row lower) latches first and takes row 0; and after that sparkle is taken,
when row 0 is free and the fade is on row 1. In sight, the picture goes from the one to the other at level 0, where they are the same. If the object latches
before that, the change is still seen. So is one that is the ROM's own: the latch gives the row its sheet's colours until a record ticks, and in 0BF none does for 31 frames
between a rise and the next fall (7 in 0FD). A party that comes up a second time just then sees the stone go dark at the line and light up again.

Another sprite in the object, a location load, a state restored (F9) or both options turned off drops the copy.

As the ROM gives an object of the third kind its row, the row has the sheet's colours until the loop comes round to the op, or the record to its period:
1 to 4 frames for the sparkle of 189 by where the loop stands (f23 with the lead started at x 262-264, f24-f27 at 265, f25-f27 at 267 and 268). It is 32 px past the
view then (16 above it) and in the open. The picture's CGRAM (`g_fieldCgram`, never `$7E:2200`) takes the op's colours until the live row has them, and never while the object
can reach the ROM's view.

**Tried and dropped.** Review found four faults in the versions before this one, and the game showed each. The first followed the row after the latch had
fallen, so that a fade under way would go on; the next never dropped the copy; the third took a loop's level whatever row it was on, and
from the last record that ran:

- A row that is free again has the colours of whoever used it last. With the row allocator modelled over the standing objects of 332 rooms: 12E object 15 (lead at
  400,216 walks left, then back right) turned teal from brown in the right side, 745 pixels; 087 object 19, a bridge skeleton, 469 pixels. A fight
  leaves its own colours in the page too (legs 65 and 66: 091 objects 9, 12, 13; 097 objects 12, 13).
- A copy kept for good is wrong on the way back: the castle's sparkle came in white and turned green at the latch, at 1BF f522.
- A fade on a row that will not be the object's is not its colours: 0BF's stone pulsed in the extra lines and went dark at the view's top line.
- With two records running, the last that runs is not the last to tick: 0FF's stone was up to half a fade (80 of FF) off the row in 15 frames of each cycle of 264 (f391-f398, f400-f406).

What the fade costs now: an object that leaves the view in the middle of a fade that is not a loop of `kTinted` stands at the level it left with. None was seen.

**Seen changing** (measured on the port with a probe that compares the row and the sheet at both edges of the window):

| Loc | Object | Where | Before |
|---|---|---|---|
| 1BF Magus's castle (leg 95) | 8, a sparkle left white | right side, f159 | 34 of its 42 pixels turn greenish |
| 189 Mt. Woe | 12, a sparkle | right side, coming and going | green <-> blue. The chain it stands by is on the way through |
| 188 Mt. Woe | 15, a sparkle | left side and right side | the same |
| 0FF Sun Keep (and 040, 0BF, 0FD: the same script shape) | 8, the stone, pulsing white | the extra lines above, up to 10 rows of it | the stone goes dark at the line; coming up to it, it is dark until the record's next step after the latch (0FF: f142-f150) |

The castle's party is whitened on arrival, over OBJ row 0, which is the sparkle's: no op of its own. Its stairs can be climbed again only in part, on the
cartridge too, and far enough to bring the sparkle back.

How it was looked for: the scripts of the 55 rooms whose camera is free, or can move by a picture or more, that have a recolour that stays, read one by one; and the
probe over some thirty legs or parts of legs. Not looked at: the rooms one picture wide with a camera that moves less than that, for the extra lines (01F's
statue was tried: it stays grey), op 0x2E's recolours of the whole OBJ half of CGRAM (194, 18E), and the weapon colours 13-15 (C2/8358),
which the kept row now carries too.

**Graded** by `tools/wide_side_colours_cmp.py` (check `wide-side-colours`): 163 pictures in twelve runs, each with the object in the colours it has in the view and none in others.
The recoloured objects as they leave or come (castle, chain, chain-back, island, stone): 74 pictures, before all in the sheet's colours; the stone on the way in (near): 5 of 10 before; on the way out in 0BF (item-out): 1 of 6.
Every frame over the overlap of two fades is compared with the row in the game's memory (pulse: 29 of 29); the same by hand over 190 frames in 040, 0BF and 0FD, and 280 in 0FF.
The traps above (taken, back, near-600 and item, pulse): 16 of 16, 8 of 13, 9 of 9 and 6 of 6, and 15 of 29 pictures wrong with the versions dropped. The leg's graded cells are
the same with the option on and off, and so are the 128 KB of the game's memory on one of the frames in which the picture's CGRAM is written (189 f26).

## 7. The light over the figures, and their order (issues #421 and #423)

**The light.** The PPU does its colour math on an OBJ pixel only when its palette is 4-7. The port keeps each sprite pixel's palette as it is
drawn (`g_bObjPalCur`, FF where the pixel is the map's), and `fieldColWindowApply` reads it. The figures the mods draw past the view were
drawn without one, so their pixels passed for the map's:

- they never took the light. Loc 050 at the end of the game (leg 160): `$0BE0` = 17, the coloured lights on the sub screen;
- where the map has a light, the map's pixel was drawn over the figure. This needs no math on the sprites: 050 opened by itself has `$0BE0` = 03.

Now they have the number of the row the object last had, or, when it has not been near the view, the one it would get as it latches
(`fieldWideObjPal`, src/app/field_flow.c). There are two ways to a row:

- *The allocator's.* `objRowNext` follows C0/7170's dispatch: classes 0-2 have a row of their own, 5-7 (C0/7199); 5 and 6 take one of rows 1-3
  (C0/72B4); the others, of rows 0-4 (C0/721C). With none free the object keeps the number it had (C0/72B2 writes nothing).
- *The script's.* Op 0x33 (C0/3711) writes `$0F81,X` itself, uploads the object's colours to that row and sets `$0154` bit 7, with which C0/7170 and C0/734C do nothing. The object's row is then its own near
  and far, so the picture has its number and its live colours wherever it stands (`objRowsStep`). The scripts of 026, 050 and the End
  of Time (1D0) use it: in 050 nearly every figure is on row 7, where the allocator would have given it a row that takes no light.

Compared as each object latched, over 65 legs of the route (1500 frames each) and 515 objects, before the script's rows were read: the row foreseen was the one given in 442, and
on the same side of 4 in 504. The rows differ where several objects latch on one frame, each foreseen alone.

**The order.** The ROM paints by its draw list (field_draw_list_order.md): the OAM priority group; then the band of four lines the foot is on (`$0A80,X` >> 2,
C0/A9D6); inside a band, the object linked last in front, by number and then the party's `$0199` and `$0197` (C0/A846), these two only where the
room's last object is not a party member (C0/A870). The sides painted by object number: in 050 a man's legs were drawn over the head of
the girl who stands before him. The extra lines painted by group and exact Y, which is wrong inside a band. Both now paint in the list's
order (`fieldWidePaintKey`). Its screen Y is C0/AB45's, from `$1D0E` and `$1D89`: in most rooms one more than the port's `ay - camy`. Compared
with the walk of the list itself (`$0E00` / `$0E81`), 162858 pairs of latched objects of one group in ten legs, 18588 of them in one band (35 without
the party's tail, 1DE): the same order, but for the first two to six frames of a room, whose list is still the entry sweep's
(C0/B0E6, no tail). The order inside a band has not been seen on a picture: none of 1724 pictures of 050, four walks, changes with it.
The figures of the sides are still painted behind those the ROM draws.

**Measured.** Leg 160's start walked four ways in the display's picture (the leg's own pad, left, down, none), 431 frames each. A place past the view
in one walk is in the view of another on the same frame, so the picture can be held against the one with the options off. The fix changed 68208
pixels past the view. 31828 of them are in another walk's view with the figure in the same pose, and all now have the colour they have there.
At 16:9, frames 200-700: 126 of 501 pictures had wrong pixels, 2504 in all. In the view itself nothing changes, in either format.

**Graded** by `tools/wide_side_light_cmp.py` (check `wide-side-light`): the same pixels round a figure, past the view and in it, in six cases. Before: 156 px over
twelve pictures of a figure of the left side; 13 and 12 for two of the taller picture's; 312 over eight pictures of figures the view never comes near; 123
over eight of the lines above the view; 121 for the pair in 050 opened by itself. Not graded: the row foreseen for a figure that was never near the view where the ROM
gives out the rows. No such room of the route lights one.

## 8. Four pictures put right (2026-12-30)

- **070, the way back (leg 29).** The party comes from the west: the bird's tile is in the 256 view, and the bird hidden, long before
  the lead is near. The row drew it there (f600-760), and again after the fight, which removes object 10 (`$1114` = 80 at f8011): nothing
  shows the bird any more. The row now names object 10, and a tile the view has shown empty keeps no picture until the ROM shows
  the bird. The first visit (leg 14) is as before: it stands from the load.
- **01C, the Dragon Tank (leg 35).** Objects 13 (body, class 3), 14 (wheel) and 15 (head). The body walks on from f1028, unlatched, and its
  walk begins on frame 1, which is empty; the ROM never steps a class 3. At f1046 the ROM latches 13 and 15, at f1047 14: the wheel
  was painted behind the body on f1046. The grey head of f1046-1048 is the cartridge's own and stands in the 256 columns: left.
- **0F3, the Epoch's launch (leg 109).** BG2 is driven 7 px a frame under a still camera, each row built from the camera's bottom one
  (field_bg_tilemap.md sec. 7). The widescreen drew the map. Now 0 px of its 256 columns differ from the picture with the option off but on
  the launch's first two frames, 8 lines at the bottom: rows at the edge are taken for late ones. In 0EB (leg 54) they are the cartridge's
  too, but for some 240 px on the frames with 16 cells or fewer inside. Such a frame's in-betweens are the reprojection's, as in the 256
  picture. The sides are black, or the hangar's grey with the Steam margins.
- **1D9, the winged Epoch (leg 140).** BG1 is 512 wide: the ship, and at 262-378 another pair of wings. BG2 (flat) and BG3 (the waves, on
  the sub screen) are 256 wide. The camera stands at 0 on every frame of legs 131 and 140.

## 9. The Dragon Tank waits with its head clear of the tower (2026-12-30, with `scene_adjustments`)

The owner, with the widescreen on: the tank should start farther right, "so that there are no overlapped sprites on the door". Art
direction, not a pop, so it is the option's; the other rows are the widescreen's.

- **The ROM.** Objects 13, 14 and 15 load at tile (4,9), x 72 (04A8, 04E1, 0525), and object 5's fn4 (02AF) calls their fn3, `96 0A 09`:
  to x 168. On leg 35 the lead stops at x 235 (f959), the shake begins, the tank walks from f1027 at 7/16 px a frame, the last 8 px at a
  pixel, and stands at f1237 (13 and 15; f1238 for 14, called a frame later). The fight's op (D8, 02F1) comes after. The attract's branch
  (`$7F0057` bit 2, 0486) loads them at tile (8,9), x 136, and never rolls them: the row leaves that visit alone by the same bit.
- **The place.** At x the tank's pixels are the columns x - 61 to x + 48. The tower's last column is 96 (the parapet's post); the hook
  over the bridge hangs above the tank's lines. The owner chose 100 from pictures: the head, whose horn begins 7 columns past x,
  stands clear of the tower's wall (its last dark column is 82), the snout ends at 148, and the body still comes out of the door. That
  the tail and the body are over the door, and the Chancellor behind them at first, he accepted. The horn's tip crosses the hook's end.
  159, the first place with no pixel over the tower, was tried and refused: too far right.
- **The roll.** Each part goes through one function of its own 12.4 word: 100 + (x - 72) * 68 / 96. It never goes back, needs no
  clock, and is the ROM's place at 168. 68 px are what is left of the 96; the wheel turns as the ROM turns it. The words so moved are
  what the frames between take (`sprWx`).
- **One drawer.** The parts cover one another by the draw list's order, so all three are the sides' until the last has arrived
  (`who`, 14). With each handed back at its own arrival, the head went behind the neck on f1237.
- **What is seen besides.** The Chancellor (object 10, tile (4,9)) stands in the door from the load, behind the ROM's tank until it has
  rolled away; now he comes into sight sooner. The snout enters the picture's edge at f850 at 16:9 and at f788 at 21:9.
- **From a snapshot (2026-12-30).** The picture is told from the frame alone (the place, the last part's place, the attract's bit), so F9
  or `--loadstate` in the wait or in the roll shows what the run shows: 0 pixels apart at f450, 650, 1000, 1100, 1180 and 1236. The
  first version remembered having seen the tank on its tile and lost it in the roll. `--loadstate` had an older defect, in every room:
  the location's entry (C0/7506's camera from the lead's tile, C0/0A73's tilemaps) ran over the restored WRAM, so the room started up to
  a tile off (8 px here: the snout of the tank at the picture's left edge) and later timings with it. It runs no more, as after F9.
  Left open: the rows that follow a script's moment (the arrest's soldiers, the bones) remember it, and a snapshot does not hold that:
  loaded in the middle of such a walk, a figure beside the view may miss until the game's own shows (loc 015 at f4650: 170 px apart).

**Graded** by case `door` of `tools/wide_side_scenes_cmp.py` (check `wide-scenes-stand-whole`): f960-1245, 0 pictures with the head over the
tower's wall (100 with the option off), no step back, 68 px in all, 0 pictures unlike the option's off from f1237, the same run, and
the first 20 pictures from a snapshot at f1000 and at f1100 the run's own.
