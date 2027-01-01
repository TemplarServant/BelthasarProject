# The field's iris (the gate's circle) -- C0/21E1 entries 1/2, C3/0077, window 1

User request 2026-09-29: "Has the time flow (the post-portal animation) after scene 8 been ported yet? If not, port it". (translated from Portuguese)
The time tunnel itself (op 0xFF 80, FD/DA00) was already a translated program, 880/880 frames against the cartridge
(tools/gwarp_cmp.py). What followed it -- the gate opening in the 600 A.D. forest (loc 071), Crono falling out, the gate
closing -- ran on a model: a sqrt circle of radius 31 round a centre taken from the swirl's emitter, filled with a capture
of scene 8's BG3 scrolled by the host's frame counter. This is the ROM's mechanism.

## 1. The ops and the machine

Field DP is $0100, so the disassembly's $39..$3D are $0139..$013D.

* `FF 90 cx cy r` = C0/4036: `$3A = cx`, `$3B = cy`, `$3D = r` (the target), `STZ $3C`, `$39 = 1`.
* `FF 91` = C0/4055: `$39 = 2`.
* C0/00B1 `JSR C0/21E1`, at the HEAD of every main-loop iteration (before the object pass): `LDA $39 / BEQ / DEC / ASL /
  TAX / JSR ($21EE,X)` -- table 220E (open), 2269 (close), 22D8 (the window wipe, already ported), 232A (not ported).
* C0/220E: `LDA $3C / CMP $3D / BCS ->2263`; C0/2214 arms the shadows -- `$7F1522/1523 = 17` (TMW/TSW), `$0BD9 = 22`
  (W12SEL: window 1 on BG1 and BG2), `$0BDA = $0BDB = 00`, `$0350/$0352/$0354 = $3A/$3B/$3C`, `TSB $28 #20` (HDMA channel 5
  on), `$0356 = $0153 ? 17C8 : 1AC8`, `$0358 = 7F` -- then `LDA #00 / JSL C3/0008` and `2260 INC $3C`. At the target,
  2263 `STZ $39 / DEC $3C / BRA ->2214`: one last build at target-1 and the INC back.
* C0/2269: `LDA $3C / BEQ ->22BC`, `DEC $3C`, the same arming and build (no INC). 22BC: `STZ $39`, the shadows back to 0,
  `TRB $28 #20`.

MEASURED (the Telepod warp's far end, `--monitor 7E0139:5 --writer`, the rule): open `01 87 67 00 20` at c965 (C0:4053),
$3C 01..20 over c966-c997 (C0:2262), $39 = 0 at c998; close `02` at c1117 (C0:405C), $3C 1F..00 over c1118-c1149 (C0:226F),
$39 = 0 at c1150 (C0:22BE-ish). The port's run: open f3421, full f3454, close f3573, off f3606 -- the same 33/33 frames.

## 2. C3/0077, the circle

DP = $0300. $0350 centre X, $0352 centre Y, $0354 radius (their high bytes zeroed first), $0356/$0358 the table (bank
$7F if $0358 bit 0). A midpoint circle writes each line's (left, right) word for the top half, copies it mirrored to the
bottom half, and fills the lines above and below with the empty pair (01, 00) through an overlapping MVN; radius 0 fills
the whole $1C1-byte table empty. Several ADC/SBC run on whatever carry the instruction before left. Two of them shape the
table: 00B0's SBC borrows (00AD's ASL leaves the carry clear), so the decision variable starts at 2 - 2r, not 3 - 2r; and
00DD's ADC adds the carry of 00D3's `cx - Y` (set whenever cx >= Y), so the top rows' right edge is one pixel wider than
the left is narrow (the oracle's line 72 at radius 31 round x 135 is 130..141). Two are never observable: 00D3's (00CC's
ASL of `$F6 - X`, and $F6 = cy + base/2 is far above any radius) and 0134's (set only when `Y - X` is -1 or -2, where the
extra 1 cannot flip $F2's sign) -- removing either keeps a sweep over all 256 radii (43008 calls) byte-exact. The first
iteration also writes a width-0 line one row above the circle that the top fill then clears. Ported one instruction at a
time with the carry (ct_vm.c ctIrisCircle), graded by `ct.exe --sweepiris`: the real routine micro-executed over 7 centres
X (0..FF), 8 centres Y (0..DF), 12 radii (0..40) and three tables (both banks) from a poisoned image, for each of
the arguments 00, 01, 80, 81, 02 since 2026-12-12 -- 10080/10080 byte-exact (check sweepiris-c3-0077-byte-exact; its
mutations take 00B0, 00DD, 01B0's row-1 skip, 015B's four DEX and 0185's bit-7 exit).

## 3. What is on the screen

HDMA channel 5 (`$7F:1133 = E4 <buf> F0 <buf+200> 00`: 212 lines, then held) hands WH0/WH1 line by line; output row y is
table entry y. The frame shows the table the same iteration wrote: `--hdma` from states at c979..c983, the traced frame's
window top = the newest buffer's (the one $0356 names) at the end of that frame -- 91, 90, 89, 88, 87. (A "the window is
one iteration ahead" reading came from mixing the port's CT_SHOTS numbering with its thumbnails', which run one higher;
full-resolution frames settle it: the objects AND the window line up at port = peek + 2454.)

W12SEL $22 masks BG1 and BG2 with window 1 on the main and sub screens (TMW = TSW = $17): inside it the pixel is what BG3,
the OBJs and the backdrop make. `PEEK_ISOBG` at c1000: BG3 is the loc's own layer (a white cloud texture, palette 7) at
its own scroll (36,18), unchanged in VRAM since before the open; the OBJ layer is the swirl disc (obj9/obj10, sprites
95/94, priority 0) and Crono. The rim the gate shows is BG3 where the window reaches past the swirl.

## 4. Two things the port got wrong on the way

* BG3's palette 7 (colours 29-31: 7FFF 7F50 74AA) is not loc 071's palette record (6489 x3): obj0 fn1 writes it with
  `4E 3A 20 7E 08 00 FF 7F 50 7F AA 74` (op 0x4E, C0/6846 MVN) into the base page $7E:2000, and it reaches the live page
  $7E:2200 only through C0/70E9's copy -- which is C0/286C's (2887 JSR), AFTER the object init. The port did C0/7084 and
  C0/70E9 together at the load. MEASURED (`--monitor 7E203A:6 --writer`): C0:70A9 writes 6489 at f907, C0:689A the three
  colours at f922, C0:712A copies at f927. Now field.c fieldPaletteRows (C0/7084, the C0/00F4 leg) and fieldPaletteText
  (C0/70E9, at each C0/286C site: load, transition, the menu's reload).
* The window wipe's mask (field.c fieldWipeWindow) keyed on TMW alone, which the iris sets too; it read the iris's word
  table as its byte-per-line table and blacked column 0 on every other row. It now requires window 2 ($0BD9 & $88,
  C0/22D8's $88), which the iris never enables.

## 5. The lead after the fall

obj2 (the lead, $0197 = 04) ends its fall with `96 08 0B / A6 00` (C0/5545: facing 0, `STZ $1601`). Its script then parks
on its fn0's `B0`, and op 0xB0 (C0/3002) with `$1100,X = 0` and `$0138 = 0` runs `STA $1A01,X / JSR C0/9E29`, whose head
is `JSR C0/9E84` -- the facing/anim arm -- locked or not. C0/881E zeroes the intent ($1D2C/$1D2D, 882F/8831) every frame
and skips the d-pad (C0/88EE) while $011F = 0, so 9E84's index is 0 -> slot 0 -> the idle chain C0/A1E9 -> `LDA $1F /
BEQ ->A211`: $1680 back to 0. MEASURED: $1684 24 -> 00 at c1113 by C0:A21F with $011F = 00. The port ran 9E84 only in free
control and kept cycling anim 36; ct_vm.c op 0xB0 now runs it for the parked lead while the pad is locked.

## 6. Result and what is left

`python tools/gate_arrival_cmp.py` (check `field-gate-arrival-vs-rule-cartridge`): from the cartridge's first lit
loc-071 frame, 300 frames, 0 differ. (At this dossier's first commit 34 differed by at most 5 px, all during the open, in
Crono's face: the lead was drawn from the host's walk/idle ticker, pPlay. Since 2026-09-29 it is drawn from $0F01,X,
the drain's commit -- C0:CC17 writes the lead's $0F05 = 02/00/03/01 every five frames through the fall exactly as an
NPC's -- and the free-roam C0/9E84 keeps the lead's mode on the VM's own bytes on op 0xB0's visits only: sec. 7.)
The arrival lines up one frame before the warp (+2454 against +2455), and under the project's one alignment that is
one frame LATE (the field's logic P is the cartridge's thumbnail P+2, the stage's frames are the cartridge's own):
the iris's $0139 = 1 comes at the port's label 1065 against 1064 from the same WRAM -- the loc's load is one frame
long (the field load clock). An earlier version of this line said "a frame short"; it read the relation backwards.
The C0/9E29 tail (the trail push on a nonzero $1D32/$1D33, `STA $1A01,X`) is not part of the locked arm.

## 7. The lead is drawn from $0F01,X (2026-09-29)

The ROM draws the lead like every object: the anim drain (C0/C98A steps $1681,X/$1601,X; C0/CA76 -> CAD9 -> CBDC/CC17
commits $0F01,X) and the OAM builder reads $0F01,X. The port drew NPCs from it (field.c, "RENDER FROM $0F01,X") but the lead
from pPlay, its own walk/idle ticker, and kept the lead's $1680,X in the VM only as scripts left it. Measured differences:
the arrival above (34 frames), the tent's decision (scene 434: at $0162 = 2 C0/A1E9 -> A1D2 puts $1682 = 19 and the
drain commits $0F03 = A5 -- the port drew the idle frame), and the first locked frame at the curtain (loc 002: the seeded
$1682 = 0B had stayed through a whole free walk). Now: the lead is drawn from $0F01,X; the host's free-roam C0/9E84
(CtPlayerAnimSelect after C0/881E) runs on the lead's own $1680/$1681/$1601 -- seeded into its page and answered back --
on a frame whose visit ran op 0xB0 (ct_vm.c CtSceneActorAtB0; C0/3002 -> 3040 -> 9E29 is the routine's only caller);
locked, op 0xB0 runs it in the VM (sec. 5). The two debug entries (--reentertest, CT_CHANGELOC) stage their facing in
$0104 as C0/0CBC does, since the lead's facing is now the one the loader's C0/42B8 read from it. pPlay still runs for
its `done` (the lead's anime-once completion).


## 8. The iris has no sound of its own (user question 2026-09-29, and defect #1 of 2026-09-26)

"when the portal (iris) opens the game makes no sound". MEASURED on the rule's cartridge (saves/field_re/scene8_gate_cutscene.state,
the cutscene's own A mash `0:15,100:3,0:27,...`, `PEEK_WRITEWATCH=1E00:4` + `--monitor 7E0139:1`): the scene posts six
SFX, all `18 <id> 80` by op 0xE8 (C0/3C1C-3C26): 52 at c833, 86 at c853, 6C at c1562, 78 at c1818, 88 at c1994, 51 at
c2162. `FF 90` (C0/4053, $0139 = 1) is at c1745 and posts nothing -- no mailbox write in c1563..c1817. The sound the
portal has is 6C, posted 183 frames BEFORE the circle, which keys voices 6/7 (srcn 02/05) and re-keys voice 6 every 120
frames (c1682, c1802: `CT_DSP_KONTRACE`), so it is sounding, never silent (voices 6/7 alone: no frame with an RMS under 20
from its key-on to +255), when the circle opens; 78 (srcn 07/05) follows 73 frames after the open, and 51 four frames
before the close (`FF 91` at c2165).

The port, seeded from the cartridge's WRAM at c1500 and run INTERACTIVELY (paced, the SDL output path, no --selftest):
6C at +61 (c1561's monitor label), the open at +245 (c1745), 78 at +317, 88 at +493 -- the cartridge's frames; its DSP
keys 6C on voices 6/7 with srcn 02/05, re-keys voice 6 at +120 and +240, and 78 with 07/05. Under --selftest with
CT_AUDIO_LOCKSTEP the same, and voices 6/7 alone sound on every frame from the key-on to +255 on both sides (RMS 996-2496 at the
sampled offsets, within a quarter of each other). So the silent open is the ROM's: the circle's op writes $0139-$013D and nothing else (C0/4036).

## 9. The circle as the COLOUR window: C0/21E1's entries 4 and 5 (2026-10-18)

`FF 97` (C0/4191) is `FF 90`'s stores -- centre `$013A / $013B`, target `$013D`, `$013C = 0` -- with `$0139 = 04`; `FF 98`
(C0/41B0) sets `$0139 = 05`. Script sites (byte scan of the 489 scene scripts, checked by context): scene 051's script $055
at 0x093C (`FF 97 87 98 60 / F1 9F 00 / AD 0A / FF 98`), scene 055's $057 at 0x072A and 0x0923 (`FF 97 BD 52 1C`), scene
0A3's $025 at 0x0583 (`FF 97 87 9A 61 / F1 9F 00`).

```
C0/232A  LDA $3C / CMP $3D / BCS 2384          (2384 STZ $39 / DEC $3C / BRA 2330)
         TMW $7F:1522/1523 = 17, W12SEL / W34SEL $0BD9/$0BDA = 00, WOBJSEL $0BDB = 20, CGWSEL $0BDE = 12
         $0350 = $3A, $0352 = $3B, $0354 = $3C, TSB $28 #20, $0356 = $53 ? 17C8 : 1AC8, $0358 = 7F
         LDA #01 / JSL C3/0008 / INC $3C / RTS
C0/238A  LDA $3C / BEQ 23E2 / DEC $3C, then the same stores and call / RTS
```

So the iris's circle (C3/0077, here with ARGUMENT 1: each pair of lines copied once, the circle half as tall) made the
colour window -- window 1 for colour, math only inside it, the sub screen added -- with the colour `F1 9F 00` leaves
(`$0121 = $0122 = 9F`, `$0BE0 = 17`: blue 31). Ported in ct_vm.c (ctColCircleFrame); graded by
tools/field_colcircle_cmp.py (check field-colour-circle-c0-232a-238a-vs-rule-cartridge): scene 051's operands poked on both
sides into a quiet room (loc 005) at frame 150, then every frame's `$0139 / $013C / $0153 / $0128`, the shadows and both
448-byte buffers equal to the cartridge's for 120 frames, opening to radius 60 and closing to C0/23E2's teardown.

**The renderers read channel 5's table** (field.c fieldCh5Rows): the set FD/C2C1 built this frame (`$0153` bit 0 clear
after it = set A `$7F:1133`, set = set B `$7F:13EB`), its `<count> <addr>` entries walked line by line -- instead of a
buffer pointer each effect leaves ($0356 for the iris, $0350 for the quad), which entry 4 would have read as its centre.
The iris and the quad checks hold unchanged.

**The picture in these rooms (2026-10-18, drawn).** Loc 051 (like loc 005, the graded room) keeps BG3 on the sub screen
(TM 13 / TS 04, CGWSEL 02 -- the bake adds it everywhere); entry 4's CGWSEL 12 limits that sum to the circle, and inside
it the sub screen's transparent pixels take the fixed blue (the PPU does not halve that case). The bake now keeps its two
screens (scene.c CtFieldSceneScreens: the sub screen's pixels and layer bits, the main screen before the math), and
fieldColWindowApply redoes the map's pixels under a window: inside, main +- (sub or COLDATA); outside, the main screen alone
(prevent 1). Two more things the cartridge showed, both general:
* **The field's CGADSUB is `$0BE0`**, not the map header's byte: the load copies byte 5 there (C0/A40B-A412) and op 0xF1
  (C0/3D2C-3D74) and entry 9 (C0/25AE) rewrite it -- `F1 9F 00` leaves 17 after the circle is gone. The bake follows it
  (CtFieldSceneSetEffect, a re-bake when it changes).
* **Sprites take the math too**: a main-screen OBJ pixel of palettes 4-7 with CGADSUB bit 4 adds the sub pixel (or the
  fixed colour) -- gated by the colour window when one is up, by CGWSEL's prevent mode always (g_colObjMath). After the
  teardown the lead's palette-4+ pixels take BG3's sub pixel on the cartridge (102 px the port had plain).
Graded at the field's P + 2 by field_colcircle_cmp.py: six pictures, opening, closing and after the teardown, 0 px.
MEASURED too (loc 084, TM 04 / TS 13): outside the window the cartridge shows the main screen alone -- there BG3 over the
backdrop, black.

## 10. The fixed circles: entries 7 / 8 (`FF 99`) and 9 / 0A (`FF 9A`) (2026-10-18)

**Where C0/21E1's table stands (2026-12-12, ROADMAP F19 closed).** Every entry has a port and a check:

| entry | routine | op | port | graded by |
|---|---|---|---|---|
| 1, 2 | C0/220E, 2269 | `FF 90` / `FF 91` | ctIrisStep | the iris checks of sec. 6, `sweepiris-c3-0077-byte-exact` |
| 4, 5 | C0/232A, 238A | `FF 97` / `FF 98` | sec. 9 | `field-colour-circle-c0-232a-238a-vs-rule-cartridge` |
| 7, 8 | C0/2514 | `FF 99` | ctFixedCircleFrame | state: field_colcircle_cmp.py `fixed7`; picture: `field-picture-fixed-circle-masks-bg3-vs-cartridge` (leg 137) |
| 9, 0A | C0/2589 | `FF 9A` | ctFixedCircleFrame | state: `fixed9`; picture: `field-picture-ff9a-first-picture-reads-the-next-pass-vs-cartridge` (leg 137) |
| 0B | C0/260E | `FF 9B` | the `$C3` entry 5, native (sequence_table.md) | `magus-vortex-entry5-stage-logic-vs-oracle`, `seq-entry5-vortex-picture-vs-rule-cartridge`, `leg-window-vortex-opens-after-three-field-frames-vs-cartridge` |
| 0C, 0D | C0/264F, 2329 | `FF 9E`'s park | ctEntry0CBegin / ctEntry0CFrame | `field-picture-ff9e-wave-and-window-circle-vs-cartridge` (leg 95) |

The live indirect HDMA bytes (TM / TS / TMW / TSW at `$7F:1520-1523`) are read one pass ahead for every picture
(ct_vm_ahead.c CtSceneHdmaAheadFrame), not at 26F6 alone as the paragraph below still says for its date. `--sweepiris` runs
C3/0077 on its five argument values: 00 (entries 1, 2, 7-0A), 01 (entries 4, 5: the half-height copy 0153-0172), 80
(entry 0C: no outside fill), 81, and 02 (014E's early exit) -- 10080 calls byte-exact.
The text below is the record as it stood on 2026-10-18 and 2026-12-07.

Sites: `FF 99` in loc 109's script $033 (obj1, offset 0x03B5, after a run of `E6` ops: `AD 10 / FF 99`) and loc 100's $163
(obj9, 0x08E0); `FF 9A` in loc 001's $043 (obj0 fn0, 0x012C, inside a sequence of `2E 50` colour ops: `AD 40 / 04 02 33 /
FF 9A / AD 20`). None is reached by a capture here (the port's loc 001 / 109 / 100 entries take other branches).

```
C0/2514 (7, 8)  TMW/TSW $7F:1522/1523 = 17/00, $0BD9 = 00, $0BDB = 00, $0BDA = 03, CGWSEL $0BDE = 22,
                $0350/$0352/$0354 = 7C/06/29, TSB $28 #20, (16-bit) $1D8D = 0100, $1D8F = F01D, $1D91 = 01C0,
                $0356 = $53 ? 17C8 : 1AC8, $0358 = 7F, LDA #00 / JSL C3/0008, then $39 = 7 ? 8 : 0
C0/2589 (9, A)  TMW/TSW 17/00, $0BD9 = 20, $0BDB = 00, $0BDA = 02, CGWSEL 22, CGADSUB $0BDF = $0BE0 = 04,
                TM $0BD7 = $7F:1520 = 04, TS $0BD8 = $7F:1521 = 13, (16-bit) $1D8D = 0100, radius 27, the same tail
```

Two frames each (the routine runs at 7 and 8, so both buffers of the pair hold the circle); the window then stays until a
teardown (`FF 9C` -> C0/23E2). Ported in ct_vm.c (ctFixedCircleFrame); graded on their state by field_colcircle_cmp.py's
`fixed7` / `fixed9` runs (the pokes $0139 = 07 / 09 in loc 005): 120 frames each, equal. NOT DRAWN: their picture needs the
field's bake to follow the live TM / TS ($7F:1520-1521; it follows CGADSUB $0BE0 already), per-layer window masks (W12SEL /
W34SEL with TMW), and what the words $1D8D-$1D92 drive (DP $1D00, the layer scroll engine C0/75E9). MEASURED in loc 005: the
cartridge's entry 9 leaves the picture black but for BG3's pixels with the sub screen added; entry 7 rearranges the layers.
Entry 0B (C0/260E, `FF 9B`) is a frame loop of its own that ends in `JML C3:0000` with sequence 85: not ported.
Entry 0C (C0/264F) and `FF 9E`'s park (C0/41C8, loc 0AC) ARE ported (2026-12-07): ct_vm.c ctEntry0CBegin / ctEntry0CFrame,
one frame of the routine a tick from the wait the CPU stood in (C0/264F holds the main loop for 106 `JSR C0/00DE / JSR
C0/EC60` waits: 32 standing, 20 growing the circle of C0/2725 -- centre $0350 = 78 / $0352 = 20, radius $013C +2 a frame,
`LDA #80 / JSL C3/0008` -- 32 standing, 20 shrinking, then 26F6 sets $0139 = 0D and takes the window down). Entry 0D is
C0/2329, an `RTS`. The picture: window 1 takes BG1 alone off the main screen (TMW $7F:1522 = 11, W12SEL $0BD9 = 22;
field.c fieldBgWindowRows with a partial mask, the inside drawn from a bake without the masked layers), and BG2 -- to
which the entry uploads BG1's picture, BG2SC's size bits cleared -- is scrolled a line at a time by HDMA channel 2's
wave table (`$1DFD` = 11; field_hdma_tables.md). MEASURED on the rule's cartridge, playthrough leg 95 (f82904-f83009):
the 106 pictures are the cartridge's to the pixel at lag -2. OPEN (docs/ROADMAP.md F19): TMW / TSW / BG2SC are indirect
HDMA data read live, one pass ahead of the tables -- modelled at 26F6-271B alone (ct_vm_ahead.c CtVmHdmaAhead: the routine's
last picture has no window over the last circle's tables), not on the entry's first frame, and nowhere else.

## 11. Inside the iris the backdrop is out of the colour math (2026-11-27)

The Gate's rooms add a fixed colour to everything but the backdrop (loc 055, the fair at night: CGADSUB 17, CGWSEL 02,
TS 00, COLDATA (0,0,18)). Inside window 1 BG1 and BG2 are off the main screen (W12SEL 22, TMW 17); what is left is the
swirl's sprite, BG3, or CGRAM 0. The backdrop is layer 5 and CGADSUB bit 5 is clear: it stays black. MEASURED on the
rule's cartridge, playthrough leg 160 f10800: the rim of the disc the sprite leaves bare is (0,0,0) -- rows 28-42 on
the left, 44-82 on the right, 82 px -- where the port had (0,0,148): its colour pass asked the map's coverage, which has
a BG1 / BG2 pixel there. The pass now takes the layer of the compose with BG1 / BG2 off
(scene.c CtFieldSceneBakeLayersOffCov, field.c g_bgWinLay). Legs 11 f3300 and 12 f2100, "the Gate's window edge" of the
first audit (3-31 px), are this rim: 0 px.

## 12. The circle as an intent (2026-12-24)

The frame says what window 1 is beside the lines it is drawn from (src/core/frame.h `CtFrameCircle`, docs/DECOUPLING_PLAN.md P3).
Nothing draws from it yet.

* **Where it comes from.** The request itself, at the five sites that make it: `$0350` / `$0352` / `$0354` (centre, radius) and
  the argument in A of `JSL C3/0008`. Kept per buffer ($7F:17C8 and $7F:1AC8, `$0153` picks), because the picture shows the
  buffer of the set FD/C2C1 built last and a circle that stands (`$0139` back to 0) alternates between the two, while
  `$0350`-`$0354` are one request, and the wipe's and the quad's bytes too. The port keeps it in a variable of its own
  (ct_vm_window.c `gWin1Ask`, the quad's too: not in CtScene, no `.state` holds it) with the 448 bytes the build left, and it answers only while
  the buffer still is those bytes. So a buffer the quad (C3/0EFA), the wipe (C3/01E4: $17C8-$1987, set A's) or a direct store
  wrote has no circle, and neither has one of another WRAM -- a location or a `.state` just loaded: there the frame has lines
  and no intent until C0/21E1 builds again, on the next frame of a circle that moves; one that stands stays lines. MEASURED
  with `.state` files the build before this one wrote inside an iris that opens, one that closes, a colour circle and a
  standing one: the same 151 pictures each, on to the circle's end.
* **What it says.** Centre, radius, `half` (the argument's low bits 1: the colour circle's lower half takes every other line),
  `bare` (bit 7), and what channel 5's table lays over the circle: `lines` it hands out (212; 219 with the box above; 211 with it below,
  212 fully open: mode 2's last run is then `80`, line 211's word for 128 lines; the last one stays; `CtFrameWin1Table`) and the text box's band and window ($7F:1534 / 1536), from `$0126` / `$0127` (field_hdma_tables.md).
* **What it cannot say.** C3/0077 leaves some lines as they were, and what they hold is an earlier build's:
  - `bare` (entry 0C, the warp's circle, `LDA #80`): every line outside it. MEASURED in loc 0F6 with the entry started by hand:
    none of them is an empty window (00 00, a pixel wide, where the buffer was never written); as the circle closes, 2 a frame and each buffer every other frame, the rim's lines of the
    larger circle stay. Those lines stay lines: only the circle's own are described.
  - line 0 under a circle whose top is line 1 (01B0 `CMP #0001 / BMI / BEQ` skips the fill).
  `ctFrameCircleKeeps` names them.
  The quad (entry 6) is no circle and has a form of its own (field_quad_window.md), and the wipe (entry 3) is window 2's.
* **The proof.** `ctFrameCircleRows` makes the 256 lines from the intent alone; `CT_CIRCLECHECK=1` compares them with the
  picture's, and `tools/iris_intent_check.py` runs every entry, the box at both sides, the gate as the game opens it, and all
  the entries in each of the 512 locations.

## 13. The gate of 0E3 and the frames between (2026-12-30, the owner's F5: "is the portal's iris the right size?")

The disc is the cartridge's. MEASURED on the rule's cartridge against the port, the hash of the whole 256x224 picture on
every frame, port P = cartridge P + 2: the arrival in 0E3 (leg 107, `$013A` = 7E 47, open f3904, close f3992-f4025), the story's
departure (leg 54, f30200-f30840: the close at f30491 is cut by a second open at f30499), the plain departure (the pillar's
question answered from leg 107 f4060: open +120, close +168), 008 and 071 (leg 12), 014 and 0D0 (leg 37), 024 (leg 56), 110 (leg
73): 0 pictures differ. 1D0 and 1D1 run no circle: `$0139` stays 0 through legs 55, 56 and 73 there.

* `$013D` = 20, but the largest circle built is radius 1F (C0/2263 builds target - 1): 63 columns on the centre's row.
* The rim at the largest radii, white at the top and the bottom and black on the left, is on the cartridge too: the window
  reaches past the swirl's sprite there (sec. 3, sec. 11).
* The party is cut by the disc while its OBJ priority is 0 (`8E`): the map hides what is outside.
* 0E3 at f3904: `$013C` stays 0 for 11 frames before it grows. The port's does too.

With the player's options the middle 256 columns are the same picture (a line lower with *Fill the bottom lines*, disc and room
alike). The frames between (a mod) had this frame's circle from t = 0 on. Now each row goes from the last frame's edges to this
one's (src/mods/fieldnative.c, `was`): same centre, radii at most 2 apart, the same text box run. A sprite pixel BG1 / BG2
beats is recorded with its colour (motion.h `low`; an art pack's: hdraster.h) and shown where the circle of that moment is. Check
`frames-between-the-gates-disc-glides`.

## Source notes (moved out of the source, 2026-12-10)

From `src/app/field.c` (the window rows).

* **A partial iris (entry 0C).** C0/21E1's entry 0C (C0/264F, `FF 9E`; ct_vm.c ctEntry0CFrame) hands window 1 to both
  layers (W12SEL 22) and masks BG1 alone (TMW 11): inside the circle BG1 is gone and BG2 -- its wave -- stands, under the
  sprites as the map is everywhere else. The host keeps the compose without the masked layer for the frame: `g_bgWinPic`
  its pixels, `g_bgWinPrio` its own priority tiles' (both as the bake: f.W x f.H; NULL with both layers off -- nothing of
  BG1 / BG2 is left to order).
  The frames between (a mod, src/mods/fieldnative.c) take the same mask (`CtFieldNativeFx.irisOff`, TMW's bits 0 and 1). They
  took both layers off until issue #438. It shows in the widescreen only: at 256 columns BG2's line scroll goes through the
  tilemap ring, where that drawer is not used. Loc 0AC itself shows nothing of it (BG2 has the backdrop's colour under the
  circle, and the text box covers most of it); `$0139` = 0C poked in loc 005 does. Case `circle` of
  `field-native-frames-between-under-bg3s-window`.
* **Window 1 on BG3 (W34SEL $0BDA's low nibble), C0/21E1's fixed circles (C0/2514 / 2589).** Entry 7 (W34SEL 03, TM 17 /
  TS 00): BG3 stands only inside the circle; entry 9 (W34SEL 02, TM 04 / TS 13): inside it the main screen is the
  backdrop. MEASURED on the rule's cartridge, playthrough leg 137 (loc 109 after `FF 99`, f60196: the moon only inside
  the circle, 2866 px; loc 1AD after `FF 9A`, f66667 on: the black disc over the sun, 2922 px).
  The frames between (a mod, src/mods/fieldnative.c) take the same mask (`CtFieldNativeFx.bg3M`): BG3 leaves the layers there, and
  where the main screen has no OBJ and keeps its backdrop alone, no sprite of the sub screen shows, as in the frame. Before
  issue #429 the moon and the sun stood whole in every picture the option drew: the port's f60193-62418 of leg 137 (loc 109)
  and f66868-69272 (loc 1AD), 4631 frames, 10236606 px. Check `field-native-frames-between-under-bg3s-window`.

Detail that stood as comments in `src/core/room/ct_vm.c` (the scene tick and its services); the code keeps the ROM reference
and points here.

* **C0/264F, entry 0C: the listing** (`src/core/room/ct_vm.c`, above `static void ctObjSlotFrame(CtScene* sc);`):

  ```
  ---- C0/21E1's entry 0C (C0/264F): the warp circle `FF 9E` waits for ----
  A routine that does not return for 106 frames: the main loop is INSIDE it, and each of its frames is `JSR C0/00DE`
  (FD/C2C1, FD/FFF7) and `JSR C0/EC60` (the NMI's wait) -- no head, no runner, no object pass, no drain, no draw.
    264F  D = $1D00 / JSR C0/75E9   BG1's tilemap built at the camera into $7E:C800
    265C  JSR C0/74E8 / JSR C0/74F7 BG2's and BG3's origins and counters zeroed
    2662  JSR C0/00DE
    2665  $46 = 02                  the NMI of the first wait uploads the buffer to BG2's word $1D7E (C0/EAFC): BG2 is now
                                    BG1's picture
    2669  $7F:1520 = 13 (TM: BG3 off), $7F:1522 = 11 (TMW: BG1, OBJ), $1DFD = 11 (FD/C2C1's channel 2: BG2 on the window
          wave), $7F:14F1 = $7F:1523 = $1D7F (BG2SC without its size bits $1D85: a 32x32 tilemap; TSW takes the same byte)
    2683  $1DFF = 20 / JSR C0/EC60                                                    wait 1
    268B  JSR C0/00DE / JSR C0/EC60 / DEC $1DFF / BNE ->268B                          32 waits: the wave alone
    2696  $0BD9 = 22 (W12SEL: window 1 on BG1 and BG2; TMW masks BG1 only), $0BDA = $0BDB = 00, $0350 = 78, $0352 = 20,
          $3C = 01, TSB $28 #20 (HDMA channel 5), $1DFF = 14
    26BA  JSR C0/2725 / INC $3C / INC $3C / JSR C0/00DE / JSR C0/EC60 / DEC / BNE     20 waits: the circle opens, 2 a frame
    26CC  $1DFF = 20
    26D1  JSR C0/2725 / JSR C0/00DE / JSR C0/EC60 / DEC / BNE                          32 waits: it stands
    26DF  $1DFF = 14
    26E4  JSR C0/2725 / DEC $3C / DEC $3C / JSR C0/00DE / JSR C0/EC60 / DEC / BNE     20 waits: it closes
    26F6  $39 = 0D, $1DFD = $7F:1522 = $7F:1523 = $0BD9 = $0BDA = $0BDB = 00, TRB $28 #20, $7F:14F1 = $1D7F | $1D85
    271F  JSR C0/00DE / BRL C0/EC60                                                   wait 106, whose RTS is C0/00B4's
    2725  $0354 = $3C, $0356 = $53 ? 17C8 : 1AC8, $0358 = 7F, LDA #80 / JSL C3/0008   the circle (C3/0077, no outside fill)
  MEASURED on the rule's cartridge, playthrough leg 95 (loc 0AC, Magus's hall): `$1DFF` 20 on the first frame, 14 / 20 /
  14 at the 34th / 54th / 86th, `$013C` 03..29 and 27..01, `$0139` = 0D and `$1DFD` = 00 on the 106th, the script's
  next op on the 107th. gE0CWait = the wait the CPU stands in (0 none; 1 = 2688, 2 = 268E, 3 = 26C4, 4 = 26D7, 5 = 26EE,
  6 = 2722). Not in CtScene: a savestate's layout stays (the hold is not kept across one).
  THE PICTURE'S LIVE BYTES: CtVmHdmaAhead / CtSceneHdmaAheadFrame, below CtSceneTick.
  ```

* **C0/21E1's dispatch in the tick** (`src/core/room/ct_vm.c`, above `if (e0cHold) {`):

  ```
  C0/00B1 JSR C0/21E1, before the pass: `LDA $39 / BEQ / DEC / ASL / TAX / JSR ($21EE,X)`: 1 the iris opening (C0/220E),
  2 closing (C0/2269), 3 the window wipe (C0/22D8), 4 / 5 the circle as the colour window (C0/232A / 238A), 6 the quad
  window (C0/2409) and 0E its teardown (C0/23E2), 7-0A the fixed circles (C0/2514 / 2589).
  0B is C0/260E: its screen work (C0/75E9 with D = $1D00, C0/74D4, C0/00DE, C0/024C: the camera's and the HDMA's, which the
  stage's common init clears from $0920 on), `$46 = 1`, two C0/EC60 waits, NMI on, `$010F = 80`, then `LDA #85 / JML
  C3:0000`: $C3 entry 5 (seq_entry5.c; sequence_table.md sec. 17). The stage is requested here; the host prices the two
  waits into its opening (field.c). 0C is C0/264F, a routine of 106 frames (ctEntry0CBegin / ctEntry0CFrame: the tick
  ends there on each of them); 0D is the bare RTS C0/2329.
  ```
