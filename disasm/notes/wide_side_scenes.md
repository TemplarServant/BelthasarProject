# The widescreen's adjustments scene by scene (issue #50, a mod)

`src/field_wide_scenes.c`. Outside the ROM mandate: it runs only with the widescreen on, changes the picture alone and writes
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
- **Waits.** Shown beside the view for what comes after the next fight: not drawn until that fight.

Two frames with the sides not drawn between them (a fight, a menu) end whatever was under way.

## 3. The scenes

| Loc | Object | Kind | The cue, and the frames from it until the object walks on |
|---|---|---|---|
| 015 the arrest (leg 30) | 31, 32 | enters, right | object 16's `AD 1E` at 0ED5; 66. Placed at f4645 on tile (13,34), walks at f4649, latched at f4674 |
| | 29, 30 | enters, left | object 16's `AD 1E` at 0EE6; 66. Tile (2B,34) |
| 02F Heckran's cave (leg 58) | 14 | enters, right | object 0's `D9 B9 35 BA 37 BA 32` at 03C7, the party's walk; 84 on that leg. The walk's length follows where the party stood, so the table says 68: early is a wait on the tile, late would be a jump |
| | 15, 16, 17 | enters, right | the `BA` before each call (03D1, 03D5, 03D9); 32. Tile (28,32), one every 32 frames |
| 070 the bird (leg 14) | 11 | stays | hidden from the load; shown on tile (0B,04) at f293, by the lead's place |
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

**What they do** (`objRowsStep`, `fieldWideObjRow`: src/field_flow.c; read by the sides and by `fieldTallSprites`). Every object is in one of
three states:

- *Its sheet's colours.* It has not been near the view, or it has been out of all that the mods draw since. They are the colours the ROM
  will give it as it latches.
- *The row it last had.* While it is latched the picture copies its row from the live page. Once the latch has fallen the copy stays as it
  is: the row is no longer the object's.
- *Its loop's colours*, for an object whose own script recolours it at every pass (`kTinted`, src/field_wide_scenes.c): near or far, computed from its sheet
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
