# The other endings: which scenes play, and their picture against the cartridge

2026-12-22. Read-only pass (issue #36, ROADMAP G1): the picture of every ending the story reaches before the last one,
port against the rule's cartridge (`CT_ORACLE_LOGICAL=1`), every frame, the whole 256x224. Tool: `tools/endings_cmp.py`.
The port measured was PR #410's head (its caption fix is what makes 05F match), since merged; nothing in `src/` was changed
here.

## 1. The dispatcher: scene 052, object 0 (script 9)

After Lavos falls (1DF) the game loads 052, a black room. Its object 0 tests the story's counter `$7F0000` with op 16
(`16 00 vv cc`) and leaves through `CHANGELOC` or a gate op:

| `$7F0000` | first scene | the chain seen |
|---|---|---|
| >= D4 | 10F / 054 (`$7F006E` = 1..4) | the last ending: 002, 04F, 050 ... (its own checks) |
| A2..AA | 0EF | 0EF alone (its talk waits for A) |
| 99..A1, AB..D3 | 190 | 0CB 14E 09B 192 194 18E 1A0 18F 19E 190 |
| 8A..98 | 10F (`$7F015C` = 1) | 002 113 |
| 84..89 | 159 | 1CC 0A5 1CC 0A9 1CC 0AD 1CC 0B0 1CC 0AE 1CC 1BF 1CC 0AC 1CC 0A5 |
| 75..83 | 05B | the staff roll: 05C 05D 05E 05F |
| 66..74 | 025 (`$7F01AA` = 1) | 024 025 11A 025 03F 025 026 025 02B 025 |
| 54..65 | 025 (`$7F01AB` = 1) | 02C 025 02D 025 026 025 03C 025 02E 025 |
| 2D..53 | 0F0 | 0F0 alone |
| 27..2C | 008, by `FF 81` | 008 alone |
| < 27, or `$7F00DD` & 02 | 17B, by `FF 81` | 17B alone |

The chains are what both sides play from saves/ending_re/ending_052_f1745.state with only `$7F0000` changed; a flag of the
story that a real save would carry (`$7F0057`, `$7F00DF` ...) is that state's. 10F's scenes 001, 00C, 0FC and 10E were
not reached from it.

## 2. How both sides start

ending_052_f1745 (recipe lg_end_core_defeated) is inside 052's load. The tool takes the cartridge three frames further with
the byte poked -- the loader's `$011E` is not carried by a WRAM image, and a port seeded at f1745 kept the skip of C0/2848
for good -- and seeds the port with that state's WRAM, VRAM and SPC. From there each side chooses, exits, loads and plays
alone. Frames below are the port's, from that cut; the cartridge's is f + 2 + d.

## 3. The result

| ending | frames | identical | what differs |
|---|---|---|---|
| 0EF (A every 60 frames) | 12000 | 12000 | |
| 190 | 22000 | 22000 | (d +1 at 192, +3 at 18E, +4 at 1A0: sec. 5) |
| 05B, the staff roll | 14000 | 14000 | |
| 10F | 20000 | 19967 | 002 f1366-1398: sec. 4 C, A |
| 159 | 22000 | 20390 | 0AC from f11012: sec. 4 D |
| 025, `$7F01AA` | 16000 | 15998 | 024 f2246, f2706: sec. 4 A |
| 025, `$7F01AB` | 16000 | 15944 | 02C f1561-f2427: B; f2369, f2657 and 02E f10228: A |
| 0F0 | 14000 | 13973 | 27 single frames: A |
| 008 | 9000 | 8317 | from f1852: B |
| 17B | 9000 | 8088 | from f1847: B |

**2026-12-24.** B and D are closed (gate_warp_fd_family.md, "A gate op that finds the screen black"; song_load_freeze.md sec. 12),
and A had been before. Run again, every frame is the cartridge's in 159 (16500, 0AC included), 025's two chains (13000 and 12100), 0F0
(14000), 008 and 17B (9000 each). 10F (6000) keeps 31 frames of 002 at `$7F0000` = 8A: cause C, open. With the counter at
8D the same scene is identical (ending_scenes_forced.md, case `e`). The table above is the measure of 2026-12-22.

Identical from end to end: 0EF, 190, 0CB, 14E, 09B, 192, 194, 18E, 1A0, 18F, 19E, 05B-05F, 10F, 113, 159, 1CC, 0A5, 0A9,
0AD, 0B0, 0AE, 1BF, 025, 11A, 03F, 026, 02B, 02D, 03C.

## 4. The four causes

**A. The frame whose NMI clears the captions keeps the old sprites.** C0/EB46 (`$46` bit 3: C0/7F5D, VRAM $7000) and C0/EB5A
(bit 4: C0/7F58, VRAM $7400) end in `BRL $EC15`, past C0/EB79-EC13: no C0/712E (CGRAM), no C0/ECA3 (OAM) and no C0/EB8C ->
C0/B1B2 (the OBJ tiles). The screen shows the sprites of the frame before once more. The port holds the CGRAM and the
uploads there (`CtFieldNmiTilemapArm`) and draws the new pose. Every one of the 34 frames has `$0146` & 18 set on it: 0F0
f821 889 1769 2153 2401 2717 3417 3665 3733 4297 4613 5245 5313 5561 5877 5945 6261 6893 7141 8089 8405 8721 9081 9285 9421
9957 10181, 024 f2246 f2706, 02C f2369 f2657, 02E f10228, 002 f1397 f1398 (18, then 10: two arms, two frames). The other
caption frames have no sprite that changes pose.

**B. A gate op that finds the screen black jumps in its own frame.** `3FBB LDA $19 / 3FBD BEQ ->3FD3`: with `$0119` = 00 the op
runs C0/3FD3 and the JML at once, and the $FD program opens on the op's frame (`--hookpc 3FD3` on 052's `FF 81`: f7, the
frame of its C0/00BF). The port opens it on the next frame, after one more iteration of the main loop, which ticks the play
clock `$0400`. (With the op's own fade it already opens on the jump's frame.) Two consequences, both of that one tick:

- C0/0C70 seeds `$01F8` from `$0400` at the load: 008 / 17B draw another idle pose for Crono (C0/A22F's roll: cartridge
  `$01F8` 34, port 35);
- op F4's shake (C0/91F8-9238) takes its sign and axis from `$0400` bits 0-2: 02C shakes a frame out of phase.

Proved: with the port's clock seeded one lower, 17B is 9000 / 9000, 008 is 2400 / 2400, and 025's chain to f2600 keeps only
f2369 (cause A). The whole passage and what follows it also stay a frame late (d -2 -> -1).

**C. Op 29 writes its font over the map's BG3 characters.** C0/3E84 -> C0/6E27 decompresses $FD:0000 and DMAs $0400 bytes to VRAM
$5000, where the location's BG3 tileset is; the map's BG3 tilemap still names those tiles until ops 2A / 2B clear it. In 002
the cartridge shows letters where the map has glows, through the fade in (f1366-f1398, 896 px). The port draws BG3 from the
VRAM image only once the tilemap at $7000 has been written (`g_bg3Plane`), so until then it draws the art.
Closed 2026-12-24: field_bg3_chars_past_file.md sec. 5; `10f` 6000 / 6000.

**D. 0AC's flames are a step out of phase.** `EA 41` uploads a song inside the op (C7/0004, 22 frames). On the cartridge it hands
back on line 215 (`--hookpc FDC2C1`): the field's IRQ of line 211 has already read `$0153` = 1 at C0/ECDB and stepped the tiles
(FD/E022, `$051D` = 37), and only then does FD/C2C1 flip it. The port flips it before its IRQ, so it has 36 there, and the two
flames stay out of phase until the scene ends (about 1,610 frames that no shift can match). It turns on a few lines of the
sound driver's time: the timing class of the 2026-10-09 decision, or the same rule `fieldIrqPreFlip` keeps for the battle's
return.

## 5. Time only: three loads of 190's chain

The picture is the cartridge's; the port's black is shorter by 1 frame (192), 2 (18E) and 1 (1A0).

- 18E: `loadwalk: ... NOT WALKED: palette: C0/7283` (field_load_cost.md, still refused), so the load is priced by the
  fallback: 12,981,300 + 228,520 DMA against the cartridge's 14,231,602.
- 192, 1A0: the CPU's price is the cartridge's (11,381,057 against 11,381,064 in 192); what is short is the wait at C7/0A71,
  the handshake of the load's second `JSL C7/0004`, which turns on the SPC's phase.

## 6. Checks

`other-endings-<name>-picture-vs-rule-cartridge`: 0ef, 190, 05b, 10f, 159, 025a, 025b. Each grades the scenes that match, by name;
10F's leaves 002 out (sec. 4 C). 008 and 17B are walked by `ending-scenes-k` and `ending-scenes-17b` (ending_scenes_forced.md); 0F0
has no check.
