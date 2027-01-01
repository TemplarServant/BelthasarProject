# BG3's characters past the end of the room's file

A room's BG3 tilemap can name characters its BG3 file does not hold. The cartridge draws whatever VRAM has there. The port
drew nothing: its BG3 characters ended with the file. Seen in loc 1B6 (playthrough leg 137af, the stained glass over the
throne): 115 px on every second picture of f5002-f5068, and 98 px at f2420.

BG3's characters are 2bpp at VRAM word `$5000`, eight words each: character n is `$5000 + 8n`.

## 1. Who writes `$5000`-`$5FFF` in the field

| words | characters | writer | contents |
| --- | --- | --- | --- |
| `$5000-$57FF` | 000-0FF | C0/6DCF, the location load (C0/00F4) and the menu's return (C0/01C3-01D8) | the packet of record byte +2 decompressed to `$7F:5080`, then a DMA of `$1000` bytes, always (C0/6E19), whatever the file's length |
| `$57E0-$57FF` | 0FC-0FF | C0/6F5E, from C0/289E and the NMI's C0/EAC8 | `$FF:9260`, `$40` bytes |
| `$5800 + $31 * $200` | 100-1FF | C0/6ECB, from the NMI's C0/EB79 while `$0136` is set | the window line's buffer `$7E:F000`, `$400` bytes |
| from `$5000` | 000-03F | op 29 (C0/6E27) | the font, `$400` bytes through `$7F:5080` |

Record byte +2 = FF: no packet and no DMA (`$01BB` = 1). The fight's return (C0/0304) does not run 6DCF.

**The tail of the load's DMA is work RAM.** With a file of N bytes the characters from N / 16 on are `$7F:5080 + N` up to
`$7F:607F` as they stood:

- `$7F:5800` on is the overworld's map (C2/645C, 96 cells a row), so `$7F:5C80-$5FFF` (characters 0C0-0F7) holds the map
  of the last world visited;
- `$7F:6000` is animation packet 6, which C0/0960 decompresses before 6DCF runs (characters 0F8-0FF).

The bytes depend on the way to the room, so there is no table of them: the port decompresses the packet to the same place
in its work RAM (`ct_lz_load_bg3_chars`) and ships the same `$1000` bytes (src/app/field_scene.c, `fieldMapHeaderStage`).

**The window's text.** C0/20B2 clears the line buffer (zeros), C2/5823 draws into it. The strip is 256 x 16: characters
00-0F are the left half's upper row, 10-1F its lower one, 20-2F and 30-3F the right half's. A line stays in VRAM after its
window closes, until another line takes its slot. The port draws its text from the string, so it now also writes the line
into its VRAM image where the NMI ships it (`CtTextLineChars`, src/render/host_text.c).

Characters 200 and up are the tilemaps themselves (`$6000` on), which the port's image already follows.

## 2. What the port draws

`CtFieldSceneBg3Chars` (src/render/scene.c) takes every character, 000 to 3FF, from the VRAM image before the frame's bake (until
2026-12-24 only those from the file's end on: sec. 5). `SceneData.nfile3` keeps how many the file has.

A character's eight words may not be known (`g_bg3CharKnown`, or the tilemaps' own flags): then the file's is drawn, and past
the file none. Not known:

- after a menu, all of them: C2/94F4 clears VRAM and the menu loads its own. `$5000-$57FF` is known again after the return;
- after a fight begins, `$5800-$5FFF`: the boot ships `$FF:8C60` x `$1000` there (CC/E047) and the message box its strips.
  The next line of dialogue makes its own words known again.

## 3. The rooms

Read from the ROM: every location's BG3 map and assembly against the length of its file. 257 rooms have a BG3 map; three
name characters past the file.

| loc | characters in the file | past it |
| --- | --- | --- |
| 01B | 192 | 0F4, 0F5 (the load's tail), 104, 105 (text) |
| 1B6 | 192 | the same: one BG3 set, 04 |
| 08D | 248 | 30C: word `$6860`, inside BG2's tilemap |

**The limit of this count**: it reads the maps as the ROM stores them. A script that copies map cells, writes tilemap words
(ops E4/E5, a DMA of its own) can name others, and no script was read for those. Op 29: sec. 5.

## 4. Measured

The rule's cartridge against the port, on the cartridge's clock:

- Leg 137af (loc 1B6) at f2420 and f5040: VRAM `$5000-$5FFF` and `$7F:5080-$607F` are the cartridge's, every byte. The
  pictures: 0 px (98 and 115 px before). Every 10th frame of f500-f5400, through the scene's lines of dialogue: 0 px.
- Legs 30 and 31 (loc 01B, leg 30 comes in from the overworld), 70 and 71 (loc 08D): 0 px on 380, 381, 125 and 277
  pictures, before the change as well. Leg 30 at f1500 and f3700, outside the room: `$7F:5080-$607F` is the cartridge's.
- **A save loaded with no world visited.** A public battery's save moved into loc 1B6, and into 01B, then loaded from the
  title's list: `$7F:5C80-$5FFF` is all zero on the cartridge, so 0F4 and 0F5 are blank there. The port's `$7F:5080-$607F`
  is the same, every byte, and the picture is 0 px in both rooms. (Not tried: the title's demo watched first.)
- Leg 137af seeded with `$5000-$5FFF` blank, so that only the load can bring 0F4 and 0F5: 0 px at f5040; 69 px with the
  copy cut at the file's end.

**Not seen on a screen**: 08D's 30C. No sampled picture of legs 70 and 71 changed with it.

The regression checks `field-picture-glass-shows-the-text-line-in-vram-vs-cartridge` and
`field-picture-glass-shows-the-loads-tail-vs-cartridge` pin the two pictures. Characters 0F4 and 0F5 stand in the leg's own
starting VRAM too, so a load that ships nothing passes the second one; its planted fault ships zeros past the file.

## 5. A character of the file that VRAM holds no more: op 29 (2026-12-24)

C0/3E84 -> C0/6E27: `LDX #0000 / STX $0300`, bank FD, `JSL C3/0002` decompresses $FD:0000 to `$7F:5080`, and `$48` = 5000, `$4B` =
7F:5080, `$4E` = 0400 go to C0/2DC8. So the font lies over characters 000-03F whatever the room's file, and nothing brings the
file's back. BG3's tilemap stands until ops 2A / 2B (or the captions' first line) write it: until then the map shows letters. In 002
with the counter at 8A the cartridge does so through the fade in (`endings_cmp.py 10f`, f1366-f1398, 896 px, 31 frames).

The port had the characters right in its VRAM image and drew the file's. Now a known character is VRAM's in the file's range too.
No room, op or counter is named: the comparison is the character's words. What follows from it:

- **Art packs**: such a character has no id (`CtTileIds.bg3`), so no picture of the old one is drawn there; the id comes back
  with the character. `tile_ids_check.py`, case `font` (scene 10E): 126 cells, "never loaded".
- **The frames between and the widescreen** read the same decoded characters (`CtMapLayers.chr`): the native drawer equals the
  composed frame through 002 (1,300 frames, 256 and 16:9), and the sides' cells equal the canvas in the fourteen other rooms below.

**The rooms.** Every script read, an op at a time by the interpreter's own lengths, for op 29 (32 locations have it), against the room's
BG3 map and file:

| | locations |
|---|---|
| the map names characters the font changes | 001 002 00C (35 each) 024 (4) 02E (13) 03C (7) 056 (4) 09B (7) 0AC (4) 0FC (19) 10E (42) 14E (9) 18E (42) 18F (35) 192 (6) |
| none of those named | 057 0CB 11A |
| no BG3 map, or no file for it | 025 026 02B 02C 02D 03F 04F 05B-05F 0F0 10F 159 190 194 1A0 1CC |

All fifteen are scenes of the endings, and the player reaches them there. Every frame of each against
the cartridge: 002 (10F at 8A, 6000 of 6000), 09B 14E 18E 18F 192 (190, 13500 of 13500), 024 (025a, 13000), 02E 03C (025b), 0AC (159),
001 00C 0FC 10E (E at 8D, 17500) and 056 (B, 15900 and 10000). 025b, 159, E and B were measured with the endings' own fixes
(ending_scenes_forced.md) in the same build; without them 025b's 02C keeps 53 frames of a cause of its own.

C0/6F5E's characters 0FC-0FF (`$FF:9260`) go over the file's the same way: no room's map names one that it changes.

Over the 512 scenes entered cold, 40 frames each, five of those rooms already show such a character: 02E, 03C, 056, 0FC and 10E,
9790 cells of 2,623,708. They lose the file's id (`never loaded`, from 287 to 10077), and no other cell's id moves.
