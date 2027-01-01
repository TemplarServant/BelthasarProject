# The field's BG tilemaps, scroll registers and scroll mask

Derived 2026-09-15 from the attract's loc 1B0 (the time vortex) and 0A5 (the moon), where the port drew the wrong part of a
layer. ROM listings via tools/romdis.py; oracle = build/ct.exe from saves/attract_cena_inicial.state.

## 1. Tilemap geometry

FD/C0D7 (the field's PPU init) writes BG1SC/BG2SC/BG3SC = `$69 / $71 / $79`: size bits `01`, so every field BG has a
**64x32** tilemap. LakeSnes (snes/ppu.c ppu_getPixelForBgLayer) addresses a 64-wide map as two 32x32 halves: words
`row*32 + col` for x < 256 and `+$400` for x >= 256. The height is 32 rows (256 px) for every layer.

## 2. The load's tilemap build (C0/0A50)

`$1D7C/$1D7E/$1D80/$1D82 = $6000/$6800/$7000/$7800`, then:

| layer | routine | condition | upload |
|---|---|---|---|
| BG1 | C0/75E9 | always | `$800` bytes (C0/7F62): the 32x32 chip window from the camera, rows `$1D0E..+31`, metatile columns `$1D0A..+15` (C0/7612: `LSR / AND $1F` row, `AND $1E` column, `$7E:3000,X` id, `$7E:30C0,X` bit 8, `$7E:B000 + id*8` the four words) |
| BG2 | C0/78EC | `$1D35 BIT #02` clear | the same camera window (C0/7913), or the half-camera window `$12..$18` when `$0BC9` bit 7 (C0/792F) |
| BG2 | C0/794E | `$1D35 BIT #02` set | `$1000` bytes (C0/7F77): metatiles (0..15, 0..15) into the first half; the second half gets columns 16..31 of rows 0..15 when `$0BCF != $10` (C0/7991), rows 16..31 of columns 0..15 when `$0BD1 != $10` (C0/79AE, `$85 = 2`), else the first block again (C0/7976) |
| BG3 | C0/7CB5 | `$0BCA & 1` and `$01BB == 0` | as BG2 with `$1D35 BIT #04`, `$0BD3/$0BD5` (C0/7CCD camera, C0/7CE7 map, 7D28 / 7D45 / 7D0D) -- no half-camera arm |

`$1D36` = detached (md[1] bit 5 -> BG3, bit 4 -> BG2, C0/A3A7-A3BF); `$1D35` = `$1D36` OR has-own-speed (A4A5 / A4F5 when
md[2] / md[3] is non-zero). Map sizes from the header (C0/A3C1-A408): `$0BCB/$0BCD` BG1, `$0BCF/$0BD1` BG2, `$0BD3/$0BD5` BG3.
The NMI streamer (C0/EB91: `$1D78-$1D7B` bits 1/2/4 -> C0/8445 .. C0/87BF, twelve row/column uploaders) is not derived here.

## 3. The scroll registers are the step counters

The field NMI's HDMA (FD/C1EE): channel 1 `$43` `$0D` (BG1 H/V), channel 2 `$0F` (BG2), channel 3 `$11` (BG3), tables in
bank $7F alternating by `$0153 & $0F` (`$0FD7/$102E/$1085` or `$128F/$12E6/$133D`), each entry indirect to four bytes. Loc 1B0
f8470: BG1 `h0 v65502` = `$1D89`, BG2 `v514 / v517` = `$1D8D` (the two buffers a frame apart); loc 0A5 likewise.
So a layer built from the camera shows map pixel `entry camera + counter`, a map-built layer map pixel `counter`.

## 4. The scroll mask (C0/7477-74A5)

`LDX $01FE / LDA $F6000A,X / BMI ->7495`: bit 7 of the location record's byte 10 selects the whole map (`$1A = $1C = 0`,
`$1B = $0BCB - 1`, `$1D = $0BCD - 1`); otherwise `$1A = byte 10`, `$1C = byte 11`, `$1B = byte 12`, `$1D = byte 13`, unclamped.
Loc 1B0: `00 0F 00 3F` on a 32x32 map; arrival (7, 27) -> C0/7553 `$1D0E = (27 - 8) * 2 = $26` (writer C0:7581). The port
clipped the far bounds to its canvas and pinned the camera to the bottom (`$24`).

## 5. What the port does

- ct_vm.c CtSceneLayerOffsets: the origin is chosen by `$1D35` (map-built -> counter - camera) instead of `$1D36`.
- scene.c draw_layer (`mapRing`): a map-built layer wraps at 256 px down and at the tilemap's two halves across.
- field.c: the mask exactly as C0/7477; the frame crop wraps (fieldBaseAt) instead of clamping to the canvas.

MEASURED: loc 1B0, port f8463 vs cartridge f8455 57144 / 57344 identical (22642 with the old selector); the port's camera and
six counters equal the cartridge's over the visit, 10 frames later. Checks: attract-1b0-vortex-bg2-vs-oracle,
field-scroll-mask-entry-camera-1b0.

## 6. The half-camera map mode (`$0BC9` bit 7) -- PORTED

md[1] bit 6 sets `$0BC9 = 80` (C0/A397). C0/74B1-74C5 give BG2 a window at half the entry camera (`$12 = ($0A >> 1) & FE`,
`$14 = $12 + 20`, `$16 = $0E >> 1`, `$18 = $16 + 1C`, chips) and C0/792F builds BG2 from it. 93F5 `LDA $0BC9 / BMI` swaps BG2's
committers for C0/95E3 (X+) / 9619 (X-) / 964D (Y+) / 9683 (Y-): a 32-step phase in `$94` / `$97`, the window moved a chip at the
0F/10 and 1F/00 crossings, and the counter `$8B` / `$8D` stepped only when the new phase is even -- half the camera. BG3's
committers (96B7..) are the ordinary ones in both modes.

Loc 0A5 (cartridge f3977): camera row 9 phase A, `$1D89 = FECA`, `$1D8D = FF65`. BG2 map pixel = (entry row 48 >> 1) * 8 + counter
= 192 - 155 = 37. Port f5394 vs cartridge f3979: 56654 / 57344 (the bats' phase). Check attract-0a5-halfcamera-bg2-vs-oracle.

(The NMI streamer, open here until 2026-11-12, is sec. 7.)

## 7. The tilemaps are kept, and the picture is theirs (2026-11-12) -- PORTED

The port composed every camera-built layer from the map. That is the tilemap only while a layer's own scroll is the
camera's: playthrough leg 86, loc 0A3 (Mystic Mountain's cutscene), is where it is not. Op 0xE6 drifts BG1 alone 80 px
right (leg frames 15860-16018), then the three layers go 16 px left and 31 up (16431-16462) with BG2 standing 80 px
behind BG1 -- hscroll -16, so the screen's left 16 px are columns 62-63 of BG2's tilemap. The cartridge shows there the
map's chip columns 9 and 8 (metatile 4: `5945 5944` on tilemap row 24); BG2's own neighbour, the wrap of a 16-metatile
layer, is metatile 15 (`5947 5946`). 269 px of the picture. All of it below is D = `$1D00`.

### 7.1 The camera's commit names the crossings (C0/93E1)

93E1 `STZ $76 / $77 / $74 / $75`, then each layer's committers step its counter and phase a pixel at a time and flag
the 8-px crossings: `$74` down, `$75` up, `$76` right, `$77` left; bit 0 BG1, bit 1 BG2, bit 2 BG3.

| layer | X+ | X- | Y- | Y+ | counters | phases | the flag |
|---|---|---|---|---|---|---|---|
| BG1 | 944B | 947D | 94DF | 94AD | `$87` / `$89` | `$93` / `$96` | `LDA #01 / STA` |
| BG2 | 950F | 9545 | 95AF | 9579 | `$8B` / `$8D` | `$94` / `$97` | `TSB #02` unless `$35 & 02` |
| BG2, half camera (`$0BC9` bit 7) | 95E3 | 9619 | 9683 | 964D | the same | the same (32 steps) | `TSB #02`, its window `$12-$18` moved |
| BG3 | 96B7 | 96ED | 975F | 9721 | `$8F` / `$91` | `$95` / `$98` | `TSB #04` unless `$35 & 04` |

### 7.2 The tail builds the rows and columns (C0/9420-9448)

9420 `STZ $78 / $79 / $7A / $7B`, then up (98C1, on `$75`), down (985F, `$74`), left (97FD, `$77`), right (979B, `$76`):
BG1's, BG2's and BG3's builder in each, the layer's tilemap origin (`$99,$9A` / `$9B,$9C` / `$9D,$9E`: column 0-63, row
0-31) stepped after it, and C0/7F9A at the end.

- A row (8243 / 8263 / 82A5 down, 82C5 / 82E5 / 8325 up): into `$7E:C800` / `D000` / `D800`, 18 metatiles from the chip
  left of the window (`$58 = $0A - 1`, `$5C = #12`) at the window's bottom row `$10` (down) or top row `$0E` (up); the
  flag is `$78` (down) / `$79` (up).
- A column (8345 / 8365 / 83A5 right, 83C5 / 83E5 / 8425 left): into the same buffers `+$80`, 15 metatiles from the
  chip row above the window (`$5A = $0E - 1`, `$5C = #0F`) at the window's right column `$0C` or left column `$0A`;
  `$7A` (right) / `$7B` (left).
- **BG2's and BG3's builders read the same `$0A-$10`: the camera's window**, each into its own tilemap. Only BG2's
  half-camera twins (8285 / 8305 / 8385 / 8405) read a window of its own (`$12-$18`). So a layer whose scroll is not
  the camera's is given the camera's rows and columns at its own edges: leg 86's columns 62-63.
- The readers (rows C0/7612 / 79CF / 7D66, columns 77E4 / 7BA9 / 7E60): the cell is `$7E:3000,X` with X = row << 8 |
  col, the layer's plane at +`$00` / +`$40` / +`$80`; BG1 and BG2 take a ninth bit from the plane at +`$C0` (bit 0 /
  bit 1) and index the records at `$7E:B000` (8 bytes: TL TR BL BR words), BG3 is 8 bits into `$7E:C000`. The masks
  `$1E,$1F` / `$20,$21` / `$22,$23` (columns, rows) are applied to the metatile index. A row from an odd chip column
  writes the first metatile's right chip, `DEC $5C`, the whole metatiles, and ends on the NEXT metatile's right chip
  again (C0/76DB `LDA $7EB002,X`; BG3 writes the right chip and all `$5C` metatiles, 7DBB). A column from an odd chip
  row writes the bottom chip and all `$5C` metatiles: 31 words, 30 from an even row.
- C0/7F9A, per layer: where this tick's uploads go. 813D: the row at the origin's row, from the column left of the
  origin, 34 words cut where the tilemap's 32-column halves meet (up to three runs: `$9F / $A1 / $A3` words, `$DB /
  $DD / $DF` bytes for BG1); 81A1 the same 28 rows down (`$A5 / $A7 / $A9`); 81D6 the column at the origin from the row
  above it, 32 words cut at the bottom (`$AB / $AD`, bytes `$E1 / $E3`); 8218 the same 32 columns on (`$AF / $B1`).
  BG2's cells are `$B3-$C5` / `$E5-$ED`, BG3's `$C7-$D9` / `$EF-$F7`.

### 7.3 The NMI uploads them and spends the flags (C0/EB91-EC07)

`$78`: 8445 / 84C1 / 8523 (down); `$79`: 8585 / 85E7 / 8649 (up); `$7A`: 86AB / 86F7 / 8729 (right); `$7B`: 875B / 878D
/ 87BF (left). A row is DMA'd with VMAIN `$80` (84A7), a column with `$81` (86DD): 32 words, more than its builder
wrote -- the last one or two are what the buffer held. Then `EC03 REP #20 / EC05 STZ $78 / EC07 STZ $7A`: the four
flag bytes are spent. An NMI that takes a `$46` arm (EAD1: a style's tilemap, the caption plane) `BRL`s past all of it.

### 7.4 The entry and op 0xE5's styles

- The entry (C0/0A50): 74A6 zeroes the three origins; 75E9 builds BG1 (32 chip rows of 16 metatiles from `$0A, $0E`)
  and 7F62 DMAs `$0800` bytes to `$1D7C`; 78EC BG2 (from the camera 7913, its half-camera window 792F, or the map
  794E with a second half, 7F77 `$1000` bytes) to `$1D7E`; 7CB5 BG3 to `$1D80` when the room has one (`$0BCA & 1`,
  `$01BB` = 0); then C0/87F1: the right columns (8345, 8365 / 8385 unless `$35 & 02`, 83A5 unless `$35 & 04`) and 7F9A
  -- the first NMI lays the 33rd column beside the window. A camera-built layer gets ONE 32x32 half: the other half of
  its tilemap keeps what VRAM held.
- The styles (C0/179A on `$45`; the main loop is inside the branch, so no camera tick runs): 1 = 75E9, 74D4 (the origin
  and counters zeroed, 7F9A), `$46 = 1`, then 87F1; 2 = 78EC, 74E8, `$46 = 2`, 87F1; 3 = 75E9 `$46 = 3` (to the back
  buffer `$1D82`), 78EC + the `$7C` <-> `$82` swap + 74D4 + 74E8 `$46 = 2`, 75E9 + the swap + 74D4 `$46 = 1`, 87F1;
  4 = 7CB5, 74F7, `$46 = 4`, 87F1. The NMI's arms (EAD8-EB43) DMA `$0800` bytes of `$7E:C800` to `$1D7C` / `$1D7E` /
  `$1D82` / `$1D80`.

### 7.5 What the port does

- room_bg.c: `CtVmBgBuildLayer` (75E9 / 78EC / 7CB5), `CtVmBgEntryFill` (0A96-0AF3 + 87F1), `CtVmBgRightCols87F1`,
  `CtVmBgEdgeStream` (9420-9448), `CtVmBgAddr7F9A`, `CtVmBgEdgeNmi` (EB91-EC07, the flags spent) -- on the VM's WRAM,
  the scratch written as the ROM leaves it, the DMAs through `g_ctVramSink`.
- ct_vm.c: `camCommit93E1` steps BG2's and BG3's phases and flags, then streams and uploads (the NMI that ends the
  frame; nothing else touches the buffers between); `ctXferStyleFrame` builds, uploads the `$46` arm's tilemap and, on
  the style's last frame, 87F1's columns.
- field.c: the VRAM image (`g_fieldVram`) takes the words and `g_ringKnown` marks the ones the port's uploads wrote.
  Not known: a column's leftover words (the scratch at `$7E:C800` is other routines' too); a word read from a cell
  outside the layer's own map (below); everything at a fill (the load's and the menu's return: what ran in between --
  the overworld, a menu -- wrote VRAM of its own), on a snapshot's restore, when a stage hands its VRAM back and while
  another program draws; BG1's cells of a door's block (C0/0D78..1454 write VRAM themselves through the IRQ's
  C0/ED24.., not ported).
- A chest (C0/16DC): `1700 INC A / STA $7E3000,X` bumps the WRAM cell, 1705-1767 put four tilemap words in `$09B2-$09B8`
  -- the cell at column (2 x col - `$0A` + `$99`) & 3F, row (2 x row - `$0E` + `$9A`) & 1F (C0/1B36), its right, below
  and below-right neighbours -- and `TSB $5F` bit 1 asks the IRQ's C0/EFD6 for the four words of `$7E:BFF8` (metatile
  `$1FF`, the `$FE` lid) or `$7E:BF08` (`$1E1`, the `$E0` lid). field.c fieldChestVram does both; the port used to bump
  only its picture's copy of the cell.
- Outside the layer's own map: the masks `$1E-$23` can reach past the map's own size (`$0BCB / $0BCD` BG1, `$0BCF /
  $0BD1` BG2, `$0BD3 / $0BD5` BG3, metatiles) -- a 48-wide BG1 has mask `$3F` -- and the cells of `$7E:3000` there are
  what earlier rooms and other routines left. The port's WRAM is not the cartridge's in them. MEASURED: loc 01C
  (playthrough leg 34's end; BG1 `$30` x `$40` under mask `$3F`): the right column C0/87F1 lays at chip column `$60` is
  31 words of another room on the cartridge (its own `$7E:3030,row`; 254-256 of those 1024 cells change from one visit
  of the room to the next), the port's are one metatile repeated. move.c marks such words as it builds them (gBgOut).
- scene.c `CtFieldSceneSetRing` (RingOv): every frame, the cells of each tilemap that are on the 256x224 screen, known,
  and whose word is not the one the map puts there (draw_layer's own law, the held chips included) are drawn from the
  word; the bake leaves the map's pixels out there. No such cell, no difference from before. The widescreen (a mod)
  takes them in its 256 columns when they stand inside the screen, not only at its edge (docs/WIDESCREEN.md); the frames between fall back to reprojection on such a frame.

MEASURED (tools/field_ring_cmp.py, checks `field-ring-camera-columns-vs-cartridge` and
`field-ring-half-camera-edge-vs-cartridge`): from the cartridge's state at f15100
of leg 86 (before the room's load at f15146), 1400 frames of the leg's pad on: BG1 1374 known words and BG2 1122, none
different from the cartridge's VRAM; the picture 0 px from the cartridge's (269 before), 38 cells of BG2 drawn from the
tilemap. Two more rooms the tilemaps put right, found by the sweep: loc 0EB (leg 54 f150; BG2 64x64 standing 560 px
below BG1, given the camera's rows) -- 240 px, the port with the tilemaps is the cartridge's in every one; loc 0DD (leg
40 f2846, BG2 in the half-camera mode) -- 73 px on one frame in every 16, the cartridge's in every one, the frame 0 px
from the cartridge's, with BG1 1958 / BG2 1505 / BG3 2048 known words and none different from its VRAM (the second
check); loc 0A9 (leg 92 f200; BG3 standing 288 px above BG1, given the camera's rows) -- 1888 px, the cartridge's in
every one; loc 0F3 (leg 109 f11950, the Epoch's launch: BG2 driven up 7 px a frame under a still camera, so every row
it crosses is built from the camera's bottom row -- 894 cells of BG2 at the most) -- 27,320 px for some 340 frames,
the cartridge's in every one, the frame 0 px from the cartridge's.

THE SWEEP (scratch `s14_cmpall2.py` / `s14_cmp_tee2.py`, build/_pt77/scratch_tools): every playthrough leg on both
sides with CT_RINGDBG and CT_SHOTS_RING -- the frames where a cell was drawn from a tilemap, and the port's tilemaps
at the leg's end against the cartridge's VRAM. 138 legs, 100 SAME as before, every leg's line as pinned (leg 93's
re-pinned, below); at the end of the 100 SAME legs 296,730 known words, none different from the cartridge's VRAM (a
DIFFERENT leg ends in another room or moment: its words say nothing). Every span of drawn cells was put beside the
cartridge (`s14_threeway.py`: where the builds with and without the cells differ, which one is the cartridge's): the
rooms above, or no visible difference -- the one frame of a load or of the overworld's entry, black, where the new
room's fill meets the camera of the frame before. (The whole sweep ran on the build before BG3's phases were zeroed at
the menu's return; legs 118 and 92 and the full suite again after it.)

Found on the way (leg 19, loc 078: 525 px with the first form): without the NMI's `STZ $78 / STZ $7A` a later upload
sent the same flags again, after a style's 75E9 had filled `$7E:C800` -- the build's first row landed on tilemap row 28.
And leg 33, loc 048 (118 px): with the chest's WRAM cell left closed, the row streamed over an open chest laid the
closed lid back.
And leg 118, loc 165 (34 px): BG3's phases `$95` / `$98` were not zeroed with the rest of the `$1D` page on the menu's
return (the port zeroed BG1's and BG2's only: nothing read BG3's before), so BG3's crossings came a few pixels off
the camera's and its origin stood a column and a row ahead.

What else moved, with the builders running on the VM's WRAM (their buffers `$7E:C800-$D7FF` held the port's zeros
before):

- Entry 3's hand-off VRAM (attract-entry3-stage-picture-vs-oracle, which listed "the streamer's column" as not
  modelled): BG1's map 2048 / 2048 words (was 2017), BG3's 2047 / 2048 (was 2016; the word left, `$77C0`, is the
  leftover 32nd word of BG3's column DMA).
- The battle's work RAM lies INSIDE the buffers (`$7E:CA1E` .. `$7E:CD37` and more: battle.c), so a cell a fight
  does not initialise starts with the words the field's builders left -- as on the cartridge. MEASURED:
  lavos-day-chain-in-the-port went onto the cartridge's frames (15A f5500, 1D3 f5931; the fight ended 83 frames
  late before), with `$7E:C800-$D7FF` the only WRAM difference at the loads before the fight (CT_LOADWALK_DUMP, the
  builds before and after). Playthrough leg 93, a fight-length leg (DIFFERENT before and after), ends on another
  moment of the same desynchronised run (its line re-pinned; the picture is the same with and without the
  tilemap's cells drawn). Which cell moves each fight is not singled out.

OPEN: the half of a tilemap no upload of the room wrote (after a load it is the room before's or the overworld's
words) is not known to the port and is drawn from the map; the `$7E:3000` cells outside a layer's own map (the
cartridge's leftovers, above); the doors' own VRAM writes (their cells are forgotten); an edge upload on a frame whose
NMI takes the caption plane's `$46` arm (the cartridge drops it, the port sends it).

### The cells past the screen's edge (2026-11-26)

A line whose scroll an HDMA record moves away from the staged view (a fight's line wave, a shake) shows tilemap pixels
the staged 256x224 window does not: the tilemap wraps (512 x 256), so they are the cells on its far side. MEASURED on
the rule's cartridge, the end's fight (loc 1DF, the era background a program ships to `$6800`, all 32 rows): BG2's
records `$210F/$2110` = (1022,1022) on lines 1-5 against a staged (0,0); the picture's rows 0-1 are tilemap rows
254-255 (`--hdma`, `--peek .vram`). The port laid the tilemap's own cells over the map inside the screen's window only
and read the map above it (496 px a picture with the wave at -2, 256 at -1). The overlay (scene.c RingOv `mx`, `my`)
now keeps the cells 16 px past each edge where the canvas has that room beside the screen, so each tilemap pixel still
has one place on the canvas.

**A tilemap 32 columns wide (2026-12-14).** How far the hidden columns reach depends on the layer's BGnSC size bits, and
a fight ships its own: HDMA channel 0 from `$BC85` (BG1SC BG2SC BG3SC BG4SC; CD/0CA1-0CBF copies `$2C56..$2C59`, and
`$2A21` bit 0 clears `$BC86`'s bit 0 -- a 32x32 BG2). MEASURED, the rule's cartridge, leg 159 at f76200 (the Lavos Core,
loc 1DF): `$BC85-$BC88` = `61 68 71 00` -- BG2SC `$68`, 32x32 -- where GATO's room has `61 69 71` (64x32). A 32-wide
tilemap wraps every 256 pixels across, so the wave's edge columns are its own columns 31 / 0, not the half at +`$400`
(which holds nothing BG2 reads: the cartridge's half 1 differs from half 0 in all 1024 words). The padded canvas
(`ringPad`, battle_dual_triple_techs.md) drew that half there: 71 px at x 0-1 / 254-255 from 3ff908e to this fix
(0.35.0-preview). The ring takes the sizes from the fight's records once its NMI has shipped them (field_frameloop.c
`ringSize`, scene.c `CtFieldSceneSetRingSize` / `ringNarrow`): a narrow layer reads only columns 0-31, and a cell
near one edge is drawn again in the margin past the other (`ring_cell_screens`). Outside a fight the field's FD/C0D7
sizes (64x32) stand. Check field-picture-core-wave-top-rows-and-face-vs-cartridge (its mutation drops the sizes).

### 7.6 The second half below: a map-built layer taller than 16 (2026-11-28)

C0/794E's second half for a map that is taller than 16 metatiles and not wider (`$0BCF` = `$10`, `$0BD1` != `$10`) is
C0/79AE: `$58 = 0`, `$5A = $20 .. $3F` (chip rows 32-63, the map's metatile rows 16-31), `$5C = $10` per row through
C0/79CF, then `LDA #02 / STA $85` (D = `$1D00`): `$1D85` = 2. BG3's twin is C0/7D45 (`STA $86`). The load's FD/C124 puts
`$1D7F | $1D85` into channel 0's BG2SC record (`$7F:14F1`; C134-C13C): size 2 is **32x64** -- the second half (+`$400`
words) is BELOW the first, and the layer is the map itself, 256 x 512 (0A8B-0A93 had set all three sizes to 1, 64x32).

MEASURED, the rule's cartridge, playthrough leg 119 (the Geno Dome's elevator, loaded at f15877; BG2 16x32 metatiles,
map-built, riding 4 lines a frame): f16100 `--hdma` channel 0 at `$7F:1238` (`64 F0 14 70 F0 14 00`), `$7F:14F0-14F3` =
`61 6A 71 00`, BG2 V = 604 on lines 1-224. The port's picture put the half to the right (64 x 32, the layer wrapping every
256 lines): the bottom of the screen, past the layer's 256th line, showed the shaft's rows 128 lines off -- 1110 px on
f16100 through the room's two holes; the tilemap words were the cartridge's all along (BG2 2048 known, none different).
scene.c mapRingDims / mapRingCell (draw_layer, the composer's layers, CtFieldSceneSetRing) and ring_cell_screen (`tall`:
a cell's columns 32-63 are the rows 32-63 of the same VRAM word) follow the three halves. Check field-ring-tall-tilemap-vs-cartridge.

### 7.7 A column's 32 words: the tail is the buffer's (2026-12-08)

The NMI's column uploaders ship 32 words whatever the builder wrote: C0/86DD sets VMAIN `$81` (increment 32) and DMA 7
from bank `$7E`; the left edge's C0/875B (BG1) / C0/878D (BG2) / C0/87BF (BG3) send `$E1` bytes from `$7E:C880` /
`$D080` / `$D880` to `$AB` (`$BF`, `$D3`) and `$E3` bytes from the same buffer `+ $E1` to `$AD` (`$C1`, `$D5`); the right
edge's C0/86AB / 86F7 / 8729 the same to `$AF` / `$B1`. C0/7F9A makes `$E1 + $E3` = 64 bytes. The column builders
(C0/77E4 / 7BA9 / 7E60, 15 metatiles from the row above the window) write 30 words from an even first chip row, 31 from
an odd one, so words 30-31 (or 31) are whatever `$7E:C8BC-C8BF` (`$D0BC..`, `$D8BC..`) held.

MEASURED, the rule's cartridge, playthrough leg 93 (loc 0B0, the tower's pan, f54634 / f54706 / f54722): BG1's words
30/31 are `00 09 80 80` at `$7E:C8BC-C8BF` -- the tail of the location's map image, which C0/A33B's `JSL C3/0002`
decompresses to `$7E:B500` (loc 0B0 = map `$60`, `$F2:4B34`, `$1488` bytes, to `$7E:C988`) on the load and again on every
fight's return (C0/0316 -> A33B: C3/07BB writes them at f49533, f51736, f53925). BG2's word 31 (`$7E:D0BE` = `1C00`) is
older: C0/7CB5's BG3 whole-layer build (its second half, C0/7D28) in the location's fill at f28682, kept through three
fights. The port's WRAM holds the same bytes (Belthasar, f54363 and f54634: `C8BC` = `00 09 80 80`, `D0BC` = `49 0F 00 1C`).

The port (move.c): a flag a word of `$7E:C800-$DFFF` (gBgKnownW, a static -- a CtScene member would break the saved
states) says the port's WRAM is the cartridge's there; bgNmiCol counts a word known by it, all 32 alike. Known: bgPutW
(every builder -- rows, columns, C0/75E9 / 78EC / 7CB5 with 7D28 / 7D45 -- for a cell inside the layer's map), the map
image (lz.c ct_lz_map_to_wram through g_ctLzMapImageHook, field.c's load and C0/0316's rebuild), the load's character
packets at `$7E:3000`, a `--loadwram` seed. Not known: after field.c fieldMapVouchForget (a fight's boot, a menu's open,
the overworld, a stage) and the caption plane's C0/75A0 (`$C800-$CFFF`) and C0/278F (`$D800..`). With it leg 93's BG1
words 30/31 are known and equal to the cartridge's VRAM (the ring at port f54720 against the cartridge's f54722: 0
known-but-different words); BG2's word 31 stays not known (the fights in between).

Not graded yet (2026-12-08): a build without g_ctLzMapImageHook leaves every count of field_ring_cmp's camera-columns,
half-camera-edge, tall-tilemap and menu-clear cases and leg 93's f54634 / f54706 / f54722 pictures (6 / 52 / 52 px, the
one-pixel column at x=0) as they are: those tail words are known with it, but no measured case draws a cell from them,
so no check kills its removal. A case whose screen shows a column's word 30/31 from the map image would pin it.

**The fights' writers -- a census, not a model.** `PEEK_WRITEWATCH=C800:1800` over leg 93 from f51600 (three fights and
the leg's rest): 346 writer PCs -- 192 in bank CD, 112 in D1, 39 in CE, 2 in C1 (C1/58E1 / 58E7, `$CFFF`), and C3/07BB
(the decompressor: C0/A33B's map image on each return, and the fights' own packets). Among them the effect load's fill
(CD/1052) and block build (CD/107D) and the battle's variables `$7E:C9xx-$CExx` (CD/0348.., CD/0B5A.., D1/E7AF ..).
The census cannot be complete: a write through WMDATA (`$2180`) or a DMA into WRAM is not a CPU store and the write
watch does not see it -- the field's own builders write that way and none of them appears in the list over frames where
the pan builds a column every 8 pixels. So not every writer of the fights maps to a port routine that writes the same
bytes, and the fight's boot keeps forgetting the whole range (fieldMapVouchForget); a per-writer forget would need the
fights' WMDATA / DMA writers measured first (an oracle hook on `$2180` and on DMA into bank `$7E`).

## Source notes (moved out of the source, 2026-12-10)

From `src/app/field.c` (the VRAM image and the ring's known flags).

* **`g_lowKnown`: BG1 / BG2's characters 0-255, VRAM $1000-$1FFF (FD/C0D7 `$210B` = 11).** The OBJ's second name table,
  which the field's sprite uploads, a fight's sheets (CC/E1B0, CD/3ED2), the menu (C2/94F4's clear, C2/869C's uploads)
  and the location's window (C0/286C: C0/6E5C's tiles at $1F00, C0/6EB0 / 6EF1's maps) write. 1: the image holds the
  cartridge's word a -- a seed's VRAM, or one of the port's own writers put it there since (the field's uploads through
  the VRAM sink, the tile machine's DMAs, a fight's sheets at its return, a stage's image handed back). 0: not known --
  from the start, after another program that wrote VRAM the image does not follow (the overworld, the menu, a stage that
  hands back no picture), or a WRAM seed without VRAM. The ring draws a tilemap word naming one of these characters from
  the image only when the character's 16 words are known (scene.c ring_low_decode); else the word is not known.
* **The image outlives a room's load.** A location's fill (C0/0A96-0AF3) writes each camera-built layer's first 32x32
  half (C0/7F62) and C0/87F1's one column; the other half keeps what VRAM held -- the room before's words. Only a program
  the image does not follow (a fight's boot, the overworld, a stage) makes the next fill forget it; the field menu's VRAM
  is the image's own (fieldRingMenuOpen). MEASURED on the rule's cartridge, playthrough leg 40: BG2's tilemap column 63
  ($6C1F + 32r, half b) keeps loc 0D6's 0100 words through 0D8's and 0DD's fills; the port forgot them at every fill and
  drew the map's cells in screen column 0 (f3075-f3275). Derived by a workflow (an RE agent, skeptics).
* **The field menu's VRAM in the image ($6000-$77FF; C2/8000 -> C2/8096).**
  - C2/80F0 JSR C2/940D: a fixed-source DMA (channel 0, $4300 = 09 -> $2118/9, source C2:9510 = 00, count FFFF) from
    VMADD 0000 (C2/9469): every word becomes 0000.
  - C2/8124 JSR C2/968D: C2/9542 DMAs FF/8E60 ($E00 bytes) to $7E:5000 and FF/C9FC ($100) to $7E:5100; the queue's first
    record C2:FC77 (MVN from C2:FC6F) = VRAM $7000 <- $7E:4E00, $1000 bytes, drained at C2/96EB JSR C2/8663: words
    $7100-$77FF = the menu font from tile 0x20 (menuFontC2Buf + 0x200: CT_ASSET_MENUFONT is FF/8C60 by char code, C9FC
    laid at tile 0x30); $7000-$70FF = $7E:4E00-$4FFF, which the port does not keep.
  - C2/8127 JSR C2/D156 (every entry): C2/D190 `LDX #D198` = VRAM $7000 <- $7E:6E00, $200 bytes (the slots' text): not
    kept.
  - The screens' records into $6000-$77FF (C2/8385 templates, C2/838E records; drained by C2/8663 from the menu's NMI):
    FBF8 $6000-$67FF, FBFF $6040-$637F, FC06 $6400-$67FF, FC0D $6040-$61BF (the menu's BG2 map, $7E:3E00..); FC1B
    $6800-$6B3F, FC29 $6860-$6A7F, C2/FB92's ($0DCC = $6840 / $6900 / $6A20 / $6AA0, at most $200 bytes); FC37
    $6FC0-$6FFF, FC3E $6F80-$6FFF, FC45 $6F40-$6FBF (the menu's BG3 map, $7E:4E00..) -- from many screens; the port's
    menu keeps none of these buffers, so those words are not known after any menu; FC14 $6800-$6FFF only at C2/CE90
    (C2/CE86 <- C2/C7C8, screen $07's substate 0) and C2/E839 (C2/E7C3 <- C2/E613, screen $0E's); CE96 $7000-$72FF <-
    $7E:B000 (screen $07, right after FF/F677 decompressed FF/E8DC there); E88A $7108-$7407 (C2/E87C, screen $0E's); FC4C
    $6E00-$6FFF (C2/C32E in C2/C2FF, the ribbon's panel for tab 3: C2/9B54 `JSR ($9B65,X)`, the table A051 AD50 B8DA C2FF
    C9E5 D065 -- the menu block's per-frame mark).
  - ($67 is written only at C2/807D (the mode's first screen, table C2/808F), C2/9A81 (the ribbon's pick + 1) and STZs:
    screen $07 comes only with mode 5, $0E only with mode 0.)
  - The census is a byte search of bank C2 (every LDX #rec + JSR/JMP C2/8385 and C2/838E caller). MEASURED (a workflow:
    an RE agent, two skeptics): playthrough legs 39, 40 (chained from 39), 54, 33, 82, 49, 73, 55 (the exchange) and 66
    and menu_audit's tour -- every known word equals the cartridge's VRAM; leg 40 f3075-f3300 141 -> 14 px -> 0 (the last:
    column 63 rows 26-28, FC45's words, known since 2026-12-04). The OBJ / BG character words of the clear are not
    modelled.
* **The menu's tilemap buffers ($7E:3E00-$4DFF BG2, $7E:4E00-$5DFF BG3; BG1's $2E00-$3DFF is not kept)** as C2's writers
  leave them, byte by byte with a known flag, and the four records that carry them into the field's second halves (the
  halves a location's fill does not rewrite):
  - C2:FBF8 `00 60 00 3E 7E 00 10` VRAM $6000 <- $7E:3E00, $1000 bytes -- its second half $6400-$67FF <- $4600-$4DFF
  - C2:FC06 `00 64 00 46 7E 00 08` VRAM $6400 <- $7E:4600, $800 bytes
  - C2:FC45 `40 6F 80 5C 7E 00 01` VRAM $6F40 <- $7E:5C80, $100 bytes (BG3 rows 58-61)
  - C2:FC3E `80 6F 00 5D 7E 00 01` VRAM $6F80 <- $7E:5D00, $100 bytes (BG3 rows 60-63)
  - C2/8385 queues a record into $0C00 ($0D11 += 8); the menu's NMI drains the list (C2/8663) last-queued first, so on
    an overlap the earliest-queued record's words stay -- each DMA with the buffer as it stands at that NMI (mbDrain, at
    the next frame's start). The records of the first halves (FBFF, FBE3, FBEA, FC0D, FC1B, FC29, C2/FB92's) do not reach
    a word the fill leaves; FC37 / FC4C / FC14 do ($6FC0-$6FFF, $6E00-$6FFF <- $7E:4E00 x $400, $6800-$6FFF) and are not
    modelled: every mbPoison forgets $6400-$67FF and $6E00-$6FFF (mbForgetRecordSpans), the menu block forgets FC4C's
    span on every frame of tab 3 / screen 4, FC14 comes only with the exchange and the loader (not this mode: the open
    forgets $6800-$6FFF for them), and FC37 only from the other tabs' builders (which poison); a word there is known
    again only when mbDrain's FBF8 / FC06 / FC45 / FC3E carry a word the model wrote.
  - The writers, a census of the cartridge's writes (PEEK_WRITEWATCH over $7E:3E00-$5DFF, playthrough leg 93's Equip
    visit f28102-f28659 and menu_audit's tour): C2/968D's zero fill (C2/9819, after the font build), C2/9AAD (the
    ribbon's box and marble), C2/ED31's programs (fills, copies, windows), C2/9E76's dim (C2/ECC2 on rows 2-19), and on
    BG3 rows 59 / 61 C2/A051 / A71E / A7B7 / A321 / A4AF / A518 / A64D / A85C / A970 / A2CD's direct stores. C2/ED31's
    ops 00 / 02 / 04 are followed in general (any program); the routine models cover the ribbon, the Equip tab's builder
    (tab 0) and the Equip screen; every other screen, tab and writer poisons (mbPoison: nothing known from there on). BG3
    rows 0-31 ($7E:4E00-$55FF) are never known -- a coverage boundary, conservative: the screens' text (C2/EF7E's
    strings, C2/FA67 / FB5E, the lists) writes there and the model does not follow it, and FC45 / FC3E read only from
    $5C80 up.

Detail that stood as comments in `src/app/field.c` (the menu-buffer model, the picture's streamed window, the load's
packets); the code keeps the ROM reference and points here.

* **`mbForgetRecordSpans` (a writer the model does not follow).** Nothing in the buffers is known from there, and
  neither are the words its own records may carry into the second halves. The field's second-half words a record a
  writer not followed may queue can reach (the record census): $6400-$67FF (FBF8's second half, FC06) and $6F40-$6FFF
  (FC45, FC3E, FC37). The rest of the second halves is not this forget's: $6E00-$6F3F is FC4C's alone (the menu block
  forgets it on every frame of tab 3 / screen 4) and $6B40-$6DFF FC14's (the exchange and the loader:
  fieldRingMenuOpen forgets it for them). MEASURED: forgetting all of $6E00-$6FFF here took
  field-ring-menu-buffer-column from 0 to 76 px and $6B40-$6FFF to 127 px (the 0000 C2/940D left there, the
  cartridge's VRAM, drawn from the map instead).
* **The bytes op 06's string can write (`MbStr`).** C2/EF48 points Y at $FF:(word $FF:C457[2 x idx]), X = $65 at the
  (x, y) cell, $88 = the op's byte 4 and $87 = its low 7 bits (0 = 256 characters); C2/EF7E then walks the codes
  (C2:EFD4): 00 ends; >= 10 a character (C2/EF97: X += 2, with the word at X - $40 for an FF while $88 bit 7 is clear;
  $87 counts down and ends the string at 0); 01 a newline ($65 += $40 with $88 bit 7, else $80); 02 X = $65 = $61 +
  word; 03 C2/F011 -> C2/F114's digits at X (n = ((byte ^ 80) >> 4) & 7 of the word's low byte, n + 1 cells: C2/F1DA
  `LDA $8E / LSR / TAX`, F202 one cell a pass, F1EC the high nibble's); 04 C2/F022 a substring at its 24-bit pointer;
  06 C2/F0A2 (a palette read, no write); 07 C2/F071 one word at X; 08 C2/F08D n FF characters; 09 / 0A $88 / $7E;
  0D-0F nothing. The model returns 0 for what it cannot bound (05, 0B, 0C, a substring in RAM, an 08 of 0 = 65536):
  the caller poisons.
* **The list's way out (`mbListClose`).** It runs on the press frame in the model: C2/A64D's A22F / A216 / A3E2
  (programs $FF:BE1C / BE0E and stores on BG1, not kept), its C2/821E yield, C2/A697 ($FF:BEBD and C2/A518's descent,
  a frame a step), C2/A45D (FC1B: the first half), then C2/A66A-A679 row 59 = 40FF. The descent's frames are collapsed
  onto the press frame: the cells it moves (mbListMoves) are forgotten, and its FC45 / row 59's 40FF land with the
  first drain. C2/A66A's row comes after the descent's last FC45, which carried the descent's own cells: g_mbStale59
  keeps that upload's row-59 words not known although the buffer holds 40FF.
* **The second halves in the model's mode.** They keep C2/940D's 0000 -- the cartridge's VRAM until a record lands
  there: FBF8 / FC06 / FC45 / FC3E land through mbDrain, FC4C is forgotten by the menu block on each frame of its tab,
  FC37 comes only from the builders that poison (mbPoison forgets $6400-$67FF and $6E00-$6FFF), FC14 never in this
  mode. MEASURED: forgetting $6B40-$6FFF there instead left BG2's column 33 rows 0-25 (0000 on the cartridge) to the
  map, playthrough leg 93 f54706: 52 -> 167 px. The last column of rows 26-28 ($6F5F / $6F7F / $6F9F) is known: FC45 /
  FC3E carry it from $7E:5CBE / 5CFE / 5D3E, which C2/968D's tail zero-fills on every entry (C2/9819 `LDX #2E00 / LDY
  #4000 / JSR C2/9512`: a fixed-source DMA through WMDATA over $7E:2E00-$6DFF, after the font's uploads --
  C2/968D-981F has no branch out) and no screen draws (a write watch over the menu tour's 50 drives and legs 33 39 40
  49 54 55 66 73 82: the buffer's only writers there are C2/9622, the font's build before that clear, and C2/ED77's
  op-00 fills of 0000; the cartridge's VRAM ends 0000 there after every drive, and after FC3E's uploads in a visit
  that reopened on the Config tab).
* **The picture follows the uploads (`fieldPicWindow`).** Op 0xE4 (C0/3D97) copies a rect in the WRAM map ($7E:3000..)
  and schedules no upload: the VRAM keeps what it had until the load's fill (C0/0A50), an op-0xE5 style rebuild
  (C0/179A), the camera streamer's edges or a door / chest handler rewrites it. The streamer (C0/93E1 -> C0/979B-9918
  -> the builders C0/8243-8442, the NMI's C0/EB91 DMAs) builds each chip line that enters the window (BG1 chip columns
  $1D0A..$1D0C = $1D0A + 32, rows $1D0E..$1D10 = $1D0E + 28; a column spans rows $1D0E-1..+29, a row columns
  $1D0A-1..+34) from the WRAM of that frame's camera tick, before the VM pass. BG2 and BG3 built from the camera use
  BG1's window (BG2's half-camera mode, `$0BC9` bit 7, its own $1D12-$1D18); a layer built from the map (`$1D35` bit
  1 / 2) is never streamed (C0/87F1, 8803 / 8814). A battle leaves the three tilemaps in VRAM as they were (the window
  is read from the battle's saved copy of the field page during a fight).
* **C0/0960's six character packets in WRAM (`fieldTilePacketsWram`).** C0/099E-09D5 call C0/6D2F for the tileset's
  list bytes 0-5 (`$F6:1C00` + 8 x the record's byte +1): `LDA [$D6] / CMP #FF / BEQ` skips an empty one; else
  `$0300-$0302` = the packet's address (`$F6:2220` + 3 x the byte), 6D49 `LDA #3000 / STA $0303`, 6D58 `LDA #7E / STA
  $0305`, `JSL C3/0002` and C0/2DC8's DMA of `$7E:3000` to VRAM. Every packet lands at $7E:3000 over the one before,
  and C0/A33B (A521..) then writes the map's own cells only: what is left of the packets stays in the cells past each
  layer's width, where a mask that reaches further reads them (room_bg.c bgRec). MEASURED on the rule's cartridge,
  playthrough leg 40 (the load of loc 0DD at f1957; BG1 and BG2 `$20` wide): PEEK_WRITEWATCH=3020:8 -- C3:0636 on
  f1957-f1958 and no C0:A54F after it; `$7E:3020..` = D1 2E C1 3E.. on f2910, where the port kept loc 0D8's cells
  (1346 bytes of $7E:3000-$3FFF).
* **The entry's tilemap fill, C0/0A50-0AC0.** After the load's object pass (C0/5709-58AA) and the camera entry
  (C0/74A6) the entry sets $1D7C/$1D7E/$1D80 = $6000/$6800/$7000, builds each layer's 32x32 tilemap in $7E:C800
  (C0/75E9, C0/78EC, C0/794E) and DMAs it to VRAM (C0/7F62 = one half, C0/7F77 = both when $1D35 bit 1). It runs
  before the main loop's first tick, so a stage that tick hands the PPU (06B's `FF 63`) gets the filled tilemaps. The
  fill's scratch -- $7E:C800.., the builders' direct page -- is the VM's WRAM, as on the cartridge. C0/74C7-74D1, the
  tail of the entry's C0/74A6 (after the camera's window): `REP #20 / STZ $99 / STZ $9B / STZ $9D / SEP #20 / BRL
  7F9A` -- each tilemap's origin back at column 0, row 0 (87F1's 7F9A names the addresses).

Detail that stood as comments in `src/core/room/ct_vm.c` (the scene tick and its services); the code keeps the ROM reference
and points here.

* **The half-camera map mode's BG2 committers** (`src/core/room/ct_vm.c`, above `if (i < 2 && (s[0x0BC9] & 0x80)) {`):

  ```
  The half-camera map mode steps BG2 on a 32 px phase. 93F5 `LDA $0BC9 / BMI ->9408` swaps BG2's four committers:
    C0/95E3 (X+) per pixel: old = $94; == 1F -> INC $12 / INC $14 / TSB $76 #02 / A = FF; == 0F -> the same, A = 0F;
         INC A / STA $94 / AND #01 / BNE -> skip / LDX $8B / INX / STX $8B
    C0/9619 (X-): old == 0 -> DEC $14 / DEC $12 / TSB $77 #02 / A = 20; == 10 -> the same, A = 10; DEC A / STA $94 /
         even -> DEX $8B        C0/964D / C0/9683: the same on $97, $16/$18, $74/$75 and $8D.
  So the counter moves on every other pixel of BG2's motion (half the camera). BG3 keeps its ordinary
  committers (96B7..), and no normal arm needs the phase for its counter.
  ```

* **C0/A385-A4FB, the layer-scroll setup, and C0/74AC-74C5** (`src/core/room/ct_vm.c`, above `static void layerHalfWindow74AC(uint8_t* s) {`):

  ```
  C0/A385-A4FB, the location load's layer-scroll setup from the decompressed map header at $7E:B500
  (md[0..5]). DP = $1D00. Three bytes decide whether BG2/BG3 scroll on their own:
    A385 LDA $7EB501 / STA $50                         ; md[1]
    A3A7 LDA $50 / BIT #20 / BNE -> LDA #04 / STA $36   ; bit $20 -> BG3 detached from the camera
         (else STZ $36) ; A3B5 BIT #10 / BEQ / ORA #02  ; bit $10 -> BG2 detached
    A459 LDA $36 / STA $35
    A45D LDA $7EB502 / BEQ ->A4AD                      ; md[2] -- BG2's own speed, when non-zero:
         AND #07 / BEQ / TAY / LDA #01 / (DEY/BEQ/ASL A/BRA) / STA $37   ; X = 1 << (code-1)
         BIT #08 / BEQ / LDA $37 / EOR #FF / INC A / STA $37              ; bit 3 = X negative
         AND #70 / BEQ / LSR*4 / (same) / STA $38                          ; Y code, bit 7 = Y negative
         A4A5 LDA $35 / ORA #02 / STA $35
    A4AD LDA $7EB503 ...                                ; md[3], the same encoding -> $39/$3A, $35 |= 4
  Speeds are signed 4.4 px per frame, consumed every frame by C0/9252/928E (camCommit93E1). Example:
  loc 0AD md[2] = $56 -> $1D37 = 20, $1D38 = 10, i.e. (+2,+1) px per frame.
  C0/74AC-74C5, run by the entry (74A6) after 7506/7553 when $0BC9 is negative: BG2's streamer window at half
  the camera, `$12 = ($0A >> 1) & FE`, `$14 = $12 + 20`, `$16 = $0E >> 1`, `$18 = $16 + 1C` (chip units).
  ```

Detail that stood as comments in `src/core/room/move.c`, verbatim; the code keeps the ROM reference and points here.

* `src/core/room/move.c`, above `static uint8_t* gBgW;                                    // $2180's cursor ($2181-$2183 = the buffer`:

  ```
  The field's BG tilemaps in VRAM: the entry's fill and the camera's edge streamer
  (disasm/notes/field_bg_tilemap.md sec. 7)
  ============================================================================================================
  Every field BG has a 64x32 tilemap (FD/C0D7), and the picture is what VRAM holds in it. The ROM never redraws a
  whole one while a room scrolls: the entry fills a 32x32 window at the camera (C0/75E9 / 78EC / 7CB5, DMA'd by
  C0/7F62), and from then on each layer that crosses an 8-pixel boundary gets ONE row or column built from the WRAM
  map into a buffer and DMA'd at the next NMI to its place in the layer's ring. The ring's place is the layer's own
  (its origin, $1D99-$1D9E, stepped with its own scroll); the map cells are the CAMERA window's ($1D0A / $0C / $0E /
  $10) for all three layers -- only the half-camera mode gives BG2 a window of its own ($12-$18). So a layer a script
  scrolls apart from the camera (op 0xE6's drift) takes the camera's edge into its own ring: MEASURED, the rule's
  cartridge, loc 0A3 (playthrough leg 86, f16431-f16446, the three layers drifting 16 px left after BG1 alone went
  80 px right): BG2's ring columns 63 and 62 take the map's chip columns 9 and 8 -- metatile 4, `5945 5944` on
  tilemap row 24 -- where BG2's own neighbour is metatile 15 (`5947 5946`).

  All of it is D = $1D00 (r + 0x1D00). The scratch is written as the ROM leaves it: $52 / $54 / $58 / $5A / $5C the
  builders', $5E / $62 / $64 / $6A / $6C / $6E C0/7F9A's.
    $74 / $75 / $76 / $77   this tick's crossings, down / up / right / left: bit 0 BG1, bit 1 BG2, bit 2 BG3
    $78 / $79 / $7A / $7B   the buffers built for the NMI: rows down / up, columns right / left
    $99,$9A / $9B,$9C / $9D,$9E   each layer's ring origin, column (0-63) and row (0-31)
    $9F-$D9                 the uploads' VRAM words, $DB-$F7 their byte counts (C0/7F9A, every tick)
    $7E:C800 / D000 / D800  the row buffers (BG1 / BG2 / BG3), +$80 the column buffers
  ```

* `src/core/room/move.c`, above `static uint8_t gBgOut[0x1800 / 2];                       // per word of $7E:C800-$DFFF`:

  ```
  A word read from a cell OUTSIDE the layer's own map -- past its width or height ($0BCB / $0BCD BG1, $0BCF / $0BD1
  BG2, $0BD3 / $0BD5 BG3, metatiles) under a mask that reaches further ($1D1E.., e.g. a 48-wide BG1 under mask $3F) --
  is whatever earlier rooms and other routines left in $7E:3000 there, and the port's WRAM is not the cartridge's in
  those cells (MEASURED: loc 01C, playthrough leg 34's end: the right column C0/87F1 lays at chip column $60 is 31
  words of another room on the cartridge). Such words go to the image marked (g_ctVramMapDma 2), one flag a buffer word.
  ```

* `src/core/room/move.c`, above `static uint8_t gBgKnownFight[0x1800 / 2], gBgWramFight[0x1800];`:

  ```
  A fight: field.c forgets every word at the boot (fieldMapVouchForget) and keeps, at the ack, those the fight left as
  they were. The port's battle writes this RAM as the cartridge's does (CD/1052's fill, CD/107D's blocks: battle.c), so
  a word whose bytes the fight did not change holds what it held before, the cartridge's when it was known then.
  MEASURED (the rule's cartridge, leg 93): `$7E:D0BE` = 1C00 from before f30000 to f54636 across the hall's fights,
  whose CPU stores there are only CD/1070 / 1159 / 1189 (the effect load, on fights that run it).
  ```

* `src/core/room/move.c`, above `static void bgNmiRow(const uint8_t* r, const uint8_t* d, int buf, int len, int adr) {`:

  ```
  The NMI's twelve uploaders, C0/EB91-EC13 -> C0/8445..87BF: a row is up to three DMAs a word apart (VMAIN $80, C0/84A7),
  a column two DMAs 32 words apart (VMAIN $81, C0/86DD: VRAM increment 32, BG1 $7E:C880 / BG2 D080 / BG3 D880, $E1 +
  $E3 bytes at $AB / $AD for the left edge, C0/875B 878D 87BF). A column's 32 words are more than its builder wrote (30
  or 31): the rest is what the buffer held, known by gBgKnownW like every word of it; a word the port does not vouch
  for goes to the image marked as such (g_ctVramMapDma 2: the host does not count it known).
  ```
