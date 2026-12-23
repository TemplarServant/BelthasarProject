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
