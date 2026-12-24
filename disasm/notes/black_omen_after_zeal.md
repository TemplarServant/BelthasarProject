# The Black Omen after Queen Zeal: world 1F6's three passages (2026-12-23)

The way from Queen Zeal's last form to Lavos goes through world 1F6 (world script 6) three times. The port ran that script with
two stores and an op missing (and a second op of the picture), so nobody could get past it: after the first passage Zeal's last form was fought again, and
the second passage stood on a black screen for ever.

## The flow (field scripts and world 6's script, by address)

| from | writes | world 1F6 ($1BAD <- $7F01F6) | leaves for | which tests |
|---|---|---|---|---|
| 066 @039F-03A6, the last form beaten | DA = 01, 01F6 bit 3 | bit 08 -> $7F:0A1D: DA = 02 | 06B | @002F DA == 02 |
| 06B | DA = 03, 01F6 bit 4 | bit 10 -> $7F:0BB3: DA = 04, CE = 06 | 1D3 | @0B92 DA == 04 |
| 1D3 | DA = 05, 01F6 bit 5 | bit 20 -> $7F:0DC2: DA = 06 | 1D3 | @0BBB DA == 06 |
| 1D3 | | | 15B, the shell's first form | |

DA = $7F00DA, CE = $7F00CE (how the party comes to Lavos).

## The ROM

- **C2/7C48** `LDA $00 / STA $7F00CE / RTS` and **C2/7C4F** `LDA $00 / STA $7F00DA / RTS` (M = 8), op 34 targets: the byte op 13
  staged in $00. Sites: 7C48 once, 7C4F three times, all in world 6.
- **Op 33, C2/17D2**, eight bytes: `INC $5E`, one record on the NMI's upload queue at $60 + $5F, `$5F += 8`, `STZ $5E`. The body of
  the anim op 06 (C2/0F00), read through [$58]. World 6, $7F:0C10-0C38, six times.
- **Op 48, C2/1AFB**, four bytes: `mem[op1 | op2 << 8] += op3`, 8-bit, CLC first. The twin of op 49 (C2/1B15). World 6, $7F:0B28, in a
  child that brightens the fixed colour $47: picture only, the story's object does not wait for it.
- **C2/7BD8**, op 34: the light's tiles. $7F:9000 = 0x100 of 00, $7F:9100 = 0x40 of FF; then the 32 bytes of C2:7C28 (in the pack,
  assets/rom_closure.py), each at Y and Y + 20, Y += 2, and + 30 at every sixteenth, from $7F:9000.
- **C6/E318**, **C6/E340**, op 4E: byte for byte C6/E448 and C6/E470 (window 1 on HDMA channel 1, window 2 on channel 2).
- **C6/E368** (channel 1) and **C6/E391** (channel 2), op 4E, a call a frame: `INC $0024,X`, and bit 0 of the NEW count picks the buffer
  (8B56 / 8DF6; 9176 / 9416; the second pointer + E0). C6/E3B8: `$0350` / `$0352` / `$0354` = the low bytes of +14 / +18 / +22, C3/0008's
  circle; then the lines are drawn again at half height: from the centre's word ($19 = +18 * 2 + `$0356`) down, line k = line
  2k + 1; from the word before it up, the same; +22 / 2 lines each way, then +22 / 2 + 1 lines of 0001 (no window).

An op with no `case` parks its object for ever (src/world.c obRun); a missing op 34 / 4E routine is stepped over. The second
passage's object stood at $7F:0C10, the first op 33.

## Measured: the port against the rule's cartridge

`tools/black_omen_cmp.py`, changes of location / DA / CE / storyline / 01F6 by frame.

| step | cartridge | port before (c941bdac) | port now |
|---|---|---|---|
| 06B after passage 1 | f1342, DA 02 | f1342, DA 01: the last form's fight starts again | f1342, DA 02 |
| 1D3 after passage 2 | f2472, DA 04, CE 06 | never: black, parked at $7F:0C10 | f2472, DA 04, CE 06 |
| 1D3 after passage 3 | f3593, DA 06 | DA 05, stays in 1D3 | f3593, DA 06 |
| 15B, back in 1D3 | f3975, f4357 | never | f3975, f4357 |

The "before" column is three separate runs, each seeded at the start of its passage.

The picture: all 2341 frames of the three visits are the cartridge's, the whole 256x224, the port with no ROM image. The port's
frame f is the cartridge's f + 1 in the overworld; the first frame of a visit still shows the field's last picture, f + 2.

**Seeded, not played**: both sides start in 06B, reached by the ROM's own loader from saves/ending_re/ending_052_f1745 (recipe
lg_end_core_defeated) with DA = 02, CE = 00, 01F6 = 00, 01ED = 01, 00AA = 00, 00DD = 00 and the storyline D4 poked; on f441, the frame
06B leaves for 1F6, both get what the won fight writes (DA = 01, 01F6 = 08). Everything after is each side's own.

**Not measured**: a win over Queen Zeal's last form, and the three passages with nothing seeded. A played leg from the Black
Omen legs has to show it.

## Every world's script (tools/world_script_census.py)

A walk by control flow of the eight scripts, 7719 instructions: no reached op is without a `case` now. The ROM's ops 06, 2D, 3A,
41, 42 and 50 have handlers and no `case`; no reached script uses them, so they are not ported.

Still missing:

- World 0, $7F:159E-1970, picture only: C2/26A8, 27DE, 6400, 65B2, 68F4 and C6/E7FA, E90F, E9F5. It is the first defeat by Lavos: 1DC
  @0091 sets $7F01F4 bit 0 and leaves for 1F0, whose bootstrap ($7F:0434, $1BAB bit 0) runs the block and returns to 1DC. The port
  leaves and returns on the cartridge's frames (f120, f962), with the ordinary map in place of the turning Mode 7 one.

Checks: world-scripts-reach-nothing-the-port-lacks, black-omen-after-zeal-vs-cartridge.
