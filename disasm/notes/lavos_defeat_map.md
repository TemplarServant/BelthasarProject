# World 0's map in perspective: the party has fallen to Lavos (2026-12-23)

After a lost final battle, scene 1DC sets $7F01F4 bit 0 (@0091) and leaves for world 1F0. The world's script does not run the
ordinary world: it makes the whole map one mode-7 plane, turns it in perspective with its markers and goes back to 1DC. The port
drew the ordinary map with its clouds there: eight routines the script calls were missing, and each was stepped over.

## The script ($7F:0400 of world 0)

- Bootstrap $7F:0434, `27 AB 1B 01 08`: $1BAB bit 0 (a copy of $7F01F4 bit 0) spawns the object at $7F:159E (from 04A3).
- $7F:159E: `$1E = 07` (BGMODE 7), OBSEL 63 (`13 01 21 63`: op 13 on the register itself, DB 00), CGWSEL / CGADSUB $45 = 00 / $46 = 20,
  the scroll and the centre $20 / $26 / $34 / $36. Then op 34: 26A8, 68F4, 27DE, 6400; the four pointers $10 = 5800, $13 = 4000,
  $16 = 3800, $19 = 3000; op 4E C6/E7FA; op 34 65B2; op 4E C6/E90F; the markers' tiles and colours.
- The movement loops add to the object's fields and call C6/E9F5 each frame. 196C: `15 AB 1B 01`, and the exit to 1DC.

## The ROM

- **C2/26A8** clears the 64 KB of VRAM. **C2/68F4** the backdrop's blue ramp on HDMA channel 1. **C2/27DE** the world's seven char
  packets to $7F:9000. **C2/6400** one colour a tile at $7E:AB25. **C2/65B2** the plane's tiles 1..C0, 12 x 16 at column 2, row 6.
  The world map screen (ow_world_map.md) calls the same five; the port has them once (src/world_map.c).
- **C6/E7FA**: C2/645C's cells to pixels, all 60 x 40 cells at once: zero 3000 bytes at $7F:9000; each cell's block definition through
  ($10) with $16, then ($13) with $19 over it, two pixels a layer (C6/E8C7: the tile words +2 and +6, colour from $7E:AB25 OR
  (attr & 1C) << 2, written when the colour is not 0). C2/658E's filter of the sea's and the lava's colours is NOT applied. Then
  one DMA to the chars' high bytes from VRAM $0040.
- **C6/E90F**: HDMA channels 2-5, DMAP 42, on $211B-$211E from $8A42 / $8A4F / $8A5C / $8A69 (`F0 p F0 p 00`); the object's fields
  +22 = 0, +24 = 80, +26 = A0, +28 = 60, +2A = 40, +2C = 70, +2E = 0, +30 = 70, +1A = 0; and it falls into C6/E9F5.
- **C6/E9F5**, a call a frame. cos and sin of +22 (C2/225A, 225E) as magnitudes times the zoom +24; `INC $1BF5`, whose bit 0 picks the
  buffers ($9176 / $9796 / $9DB6 / $A3D6, or + 2A0). Then 0x70 line pairs: the distances +26 (across) and +28 (down) as 8.8 numbers less
  0x38 steps, plus a step a pair, the step from C6:EB23[+1A]; C6/EDE1 divides ($4204 / $4206) by their high bytes: A = cos / across,
  B = sin / across, C = -(sin / down), D = cos / down, then the quadrant's signs (C6/EB1B). The centre: the matrix once more at +26 / +28,
  and B and D times +30, over 256, rounded on bit 7 (C6/ED04-EDBC): M7X = +2A + B', M7Y = +2C + D', $20 = M7X - 80, $26 = M7Y - E0.
  +2E is loaded into $08 (C6/ED44) and never used.
- **C6:EB23**, 24 bytes, the only new table (assets/rom_closure.py).
- The NMI refreshes the tables' pointers of channels 4 and 5 too (C2/02E2-02FE).

## Measured (tools/defeat_map_cmp.py, the port with no ROM image)

1DC leaves on f120 and has the party back on f962 on both sides. All 842 frames of the visit are the cartridge's, 256 x 224: port f
= cartridge f + 1, and the first one, which still shows the field's black, f + 2. On the frame before the visit the cartridge blanks
the screen part of the way down (cartridge f121: 19712 px of the field left); the port shows it black. It is the
last frame of 1DC, not one of this visit, and is not graded here.

**Seeded, not played**: both sides start in 1DC by the ROM's own loader, with the story's bytes poked. The played losses (legs 158 and
159) reach the same scene. lavos-lost-final-battle-reaches-1dc-in-the-port grades the locations alone; that is why it never saw this.

## The mods

The rule is the screen's, not the scene's: whenever the overworld shows a mode-7 picture (the time gauge, the world map screen, or
BGMODE's shadow $1E = 7 from a script).

- **Widescreen**: the sides are the same plane, drawn wider (worldComposeMap / worldComposeGauge take the width). They were the tile
  maps' composition over the plane's VRAM: noise. A sprite cut by the 256 columns in the OAM stays cut.
- **A taller picture**: the extra lines stay black.
- **Frames between**: none, the frame itself is shown (the visit's first frame, black, comes before the script's $1E = 7 and still has them). They were drawn from the tile maps, so every second picture was noise. What real
  ones need: the matrix, centre and scroll of the previous frame kept with the frame's part (CtFrameWorldM7 has the plane alone);
  a drawer that mixes them line by line at `t`, better from the object's angle, zoom and distances than from A-D, whose
  quotients are whole numbers; the two frames' planes proven the same; and the sprites moved by their own keys, as
  owRasterNative does. The markers follow the plane on whole pixels, so they may tremble against it.

Check: world-0-defeat-map-vs-cartridge.
