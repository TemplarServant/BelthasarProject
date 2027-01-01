# The battle exit's SPC poll (CD/0428-0436) and the fade it waits for (2026-10-29)

The residual named on route leg 20 (check `playthrough-legs-vs-rule-cartridge`): the port's CD/0432 `LDA $002141 / BNE`
let go a frame or two off the rule's cartridge on some fights. **Measured: the poll is not the cause.** On every exit
measured, the port reads the SPC at the cartridge's instant. Where the release moves, the fade it waits for already runs
on another lattice. The lattice moved during an earlier song upload: the upload's pace in bank C7 is not the cartridge's.

## 1. What the poll reads -- the driver's fade count

CD/039E posts `81 10 00` (command $81: fade the music to volume 0 over $10 x 7 ticks; the driver's $0E2F stores the
count in ARAM `$F166`). Timer 0's tick ($02A0) writes port 1 with that count on every tick (`$02DB`: `$F4 := 00`, `$F5 :=
$F166`). The fades run every 7th tick (`$02E5 DEC $BD / BNE`, `$BD` reloaded with 7). So port 1 counts 10, 0F, .. 01, 00,
one step per 7 ticks (~37,600 APU cycles, ~2.2 frames). CD/0432 reads it each frame, after the exit NMI D1/F4C0, at line 225 under the
rule (the beam held from the vblank).

During an upload's kind-5 blocks the driver runs `$0415` (uploadTick) between bytes when timer 0 reads due. It runs the
fades and decrements `$BD` too. Every other block leaves timer 0 unread, and the upload's end drops the count (`$0CF1 MOV
A,$FD`). **So how many times `$BD` steps during an upload depends on how long the upload's kind-5 stretch lasts against the
timer**, i.e. on the CPU side's pace in C7.

## 2. Measured, leg 20 (the three forest ambushes), both sides from the leg's state

Cartridge: `ct.exe --peek` with `PEEK_APUTRACE=1:12124 PEEK_ARAMBYTE=BD` (the SPC's `$F5` stores, `$BD` at each frame's
end). Port: `CT_AUDIO_PORTTRACE=1 CT_AUDIO_SPC=ref CT_AUDIO_ARAMBYTE=BD`, with the walkscript and seed of `tools/playthrough.py cmp`.

| exit | `81 10 00` (apuc) | `$F5 := 00` port - cart | first post after the release, port - cart |
|---|---|---|---|
| 1 (f3263) | 946,411,411, port -1 | +3 | -5 APU (same frame) |
| 2 (f8627) | 1,038,070,927, port +2 | -1 | -1 APU (same frame) |
| 3 (f10947) | 1,077,714,869, port -4 | **+26,878** | **+34,179 APU = 2 frames late** |

On exit 3 the fade's first step comes 2 ticks after the post on the cartridge (10 at 1,077,718,094, 0F at 1,077,728,839)
and 7 ticks after it on the port (0F at 1,077,755,715). `$BD` is one tick apart. Per frame, `$BD` agrees on both sides
from the leg's start to f8704 (except for one-frame blips where a JSL ran the port's SPC ahead inside the frame). It stays
apart from **f8705**, the frame after exit 2's restore chain uploads its song (C0/1BE6's `11 00 FF 05`, f8662-f8703).

## 3. The upload's pace

The uploads' last token (`$2141 = E0 / $2140 = E0`, C7/0609-060C) on leg 20, port - cartridge in APU cycles. The starts
agree within 8 cycles.

| upload | cart frames | end, port - cart |
|---|---|---|
| battle 1's set (`14`) | f1001-f1052 | +205 |
| exit 1's restore (`11`) | f3299-f3340 | -1,537 |
| battle 2's set | f6217-f6259 | +1,049 |
| exit 2's restore | f8662-f8703 | -1,471 |
| battle 3's set | f9531-f9573 | +122 |

Exit 1's restore and exit 2's restore drift alike, about -37 APU (~-720 master) cycles a frame. Exit 1's happened to cost
no tick, exit 2's cost one.

The frame's budget, cartridge (`--hookpc C709E5 CT_HOOK_CYCLES=1`, f3300-f3324) against the port (`CT_AUDIO_LDFRAMES=1`):

| | cartridge | port |
|---|---|---|
| C7 main + poll | 331,316 - 331,644 | 331,720 |
| HDMA | 14,088 - 14,560 (mean ~14,273) | 14,112 |
| refresh | 10,480 | 10,440 (the one inside the IRQ's wait is not charged: it steals nothing) |
| units a frame | 275.0 | 275.6 |

The port's restore upload charges FD/C1EE's six channels 64 master cycles a line (`CT_AUDIO_HDMALINES=1`): six count
bytes, 8 of overhead and `LD_HDMA_SYNC` = 8 for snes_syncCycles' two alignments (160 / 240 on the two entry lines). The cartridge's average works out to an alignment of
~8.76 here (8.03 and 8.33 in the two contexts `LD_HDMA_SYNC` was measured on). In LakeSnes the run starts at the first
CPU access after h 1104 (dma_handleDma before the access). It aligns to the absolute clock (`8 - cycles % 8`: 2-8),
transfers, then re-aligns to the access it interrupted (`cpuCycles - elapsed % cpuCycles`). With this 56-cycle run, a
6-cycle access (ROM, B-bus, internal: the whole poll loop) totals 4 or 10, and an 8-cycle WRAM access 8 or 16. The port
also inserts the run at h 1104 itself, inside an instruction, not at the next access.

**The phase is not the port's to know.** Under the rule the hold advances `snes->cycles` (snes/snes.c, `snes->cycles += 2`
while the CPU works), so each frame's held NMI work moves the 8-cycle phase by an amount no beam position or listing
gives. EXPERIMENT (not a fix): a mean of 8.76 a run in the port (`CT_AUDIO_HDMASYNC=8.76`, a measurement switch) puts all
three of leg 20's releases on the cartridge's APU cycle (within 7). The restore uploads' ends come to -809 / -586, but the
battle sets' to +786 / +852. The mean is the code mix's, not a constant.

## 4. The vblank lines too

Units in the vblank lines (no HDMA) are 1.6 master cycles shorter on the port on average (1,262.4 against 1,264.0). The
same spacings occur on both sides (1142 / 1184 / 1226 / 1310 / 1322 + the 1144 / 1270 / 1280 variants), with other
frequencies. The poll's phase against the SPC enters each vblank from different visible lines. Not separated yet from §3.

## 5. The other legs: the same class

Each leg's first battle exit, the same two traces (later exits come after the leg has already parted):

| leg | release, port - cart | `$BD` apart from | what came just before |
|---|---|---|---|
| 24 (sanctum hall) | -2 frames | f2471 | inside the first fight, no CPU post near it (the battle set's upload f621-f665 ended +789) |
| 43 (Info Center) | +1 frame | f1798 | inside the first fight. All 26 command posts before it agree within 20 APU cycles. The driver was busy at `$0903-$0906` across the frame's tick on both sides, and on the port it ran past a second tick, so one tick dropped (the main loop's `$029C MOV A,$FD` steps once whatever the count). The set's upload f173-f218 ended +793. |
| 51 (security) | -2 frames | f627 | right after the battle set's upload (f586-f623, end +686) |

So the divider also parts outside uploads, where the driver's own busy stretch ends within a few cycles of a tick. That
needs an SPC whose state is already a little off. The likeliest source is the same upload drift (the song's sequencer
started against another phase), but that is not shown: `ct.exe --aram --from <state>` did not give the state's ARAM, so
the two ARAMs were not compared.

Leg 73 (the case the brief measured, the first Reptite fight) was not measured in this container. From the leg's
state, made here by `tools/playthrough.py play all`, the port never leaves 110's arrival scene: with the stock `cmp` too,
every graded chain stays at its f0 value, where the pinned line has 110 -> 111 and storyline 6C / 6F. That is a separate
problem, not this one. Two other things in this container: `attract-07d-frog-squash-colours-vs-oracle` fails the same
way on a clean tree (1108 / 12320 pixels at port f6820), and 27 Jackie saves did not fetch (`fantasyanime.com` refused),
so `fixtures.py make all` stops early.

## Open

The release frame follows the fade lattice. The lattice follows the uploads' pace in C7 to well under a timer tick
(~5,370 APU cycles: a few hundred cycles of drift over a 41-frame upload flip a tick on some uploads). Matching it needs
the HDMA's alignment run by run. On the rule's oracle that depends on held cycles. Either the rule's oracle aligns
HDMA/DMA on the beam's clock (the master cycles minus the held ones, so a hold moves nothing against the beam), and the
port prices C7 access by access with LakeSnes's alignment from that clock; or the class stays open. A rule decision
(CLAUDE.md, the zelda3 model): asked, not taken.

**DECIDED (user, 2026-11-07): timing, not reproduced** (CLAUDE.md, "Random rolls moved by a timing artefact are timing").
What the continuous playthrough measured on leg 51 (both sides from the leg's state): the first fight's exit releases at
f3933 on the cartridge and f3931 on the port, so the play clock's battle stall is 37 frames against 35
(f3897-f3933 / -f3931); at the 0E5 load C0/0C75 seeds `$01F8` = 17 (clock 2D17) against 19 (2D19), robot 0B
(X = 16) takes another direction at f4956 (C0:AE2B draws), the robots block the lead at other frames (cart: a 4-frame
stop f5085-5088), the lead ends 1 px off, the camera align C0/885A glides 14 frames against 1 (`$1D96` 0D -> 00), the
battle song posts 14 frames apart and the enemies' AI evaluates in another order -- another fight. The game is the
same game with other rolls; the playthrough harness puts the cartridge's `$0400` / `$01F8` back (build/_pt77/chain5.py).

## 6. Not every early exit was the lattice: CD/03B4's head (2026-11-12)

The 4-18 frame early exits of playthrough legs 109, 113 and 114 (sec. 5's class in the ledger, "noted for a look") were
a port bug. The exit routine begins (tools/romdis.py D03B4):

    CD/03B4 LDA $2A21 / BPL ->03C1
    CD/03B9 LDA $2A1F / AND #BF / STA $2A1F        ; $2A21 bit 7: give up $2A1F bit 6
    CD/03C1 LDA $CD0C / BEQ / JSR CD/0453          ; the effect layer's teardown
    CD/03C9 STZ $CD23
    CD/03CC LDA $2A1F / AND #40 / BNE ->03D6       ; bit 6 = the field's music plays through the fight: no fade...
    CD/03D3 JSR CD/039E                            ; ...else `81 10 00` and fifteen frames
    ...
    CD/042B LDA $2A1F / AND #40 / BNE ->0438 / CD/0432 LDA $002141 / BNE ->0428      ; the poll, on the same bit

A fight that keeps the room's music (`$2A1F` bit 6) but carries `$2A21` bit 7 loses the bit as it ends, and its exit
is the ordinary one: fade, fifteen frames, poll. The port's exit started at the `$CD0C` test.

MEASURED, loc 188 (Mt. Woe), leg 113's first fight (`$2A1F` = 40 and `$2A21` = 80 through it, `$2A1F` = 00 after): the
cartridge posts `81 10 00` at f7976, the fade count on port 1 runs 10 .. 00 to f8011, C0/1BE6's `81 00 FF` / `11 45 B0
04` come at f8012 and `$95D5` = 80 at f8023, control at f8071. The port posted nothing and left at f8011 / f8059, 12
frames early. With the head (battle.c, the exit's `e == 5`): f8022 / f8070 from the leg's start, and the cartridge's
frame from its state at f250 (`leg-window-fight-exit-kept-music-vs-cartridge`: the port +0). The leg's five exits go
from 12 / 10 / 7 / 4 / 16 frames early to -1 / +2 / +2 / -2 and on: the lattice of sec. 1-5, nothing more.

## 7. Enemy 36's defeat: the same class, one poll of the driver's loop (2026-12-24)

The census of the 255 staged fights (`tools/battle_sim.py`) has one that differs: enemy 36, where the party falls. The
fight's memory goes back to the field (`$AE93` = 80) at f1459 on the cartridge and f1461 on the port. Up to there both
are equal: `$A013` = 00 at f1304, `$CD0C` = 00 at f1309, and the SPC's `$BD` at every frame's end up to the fade's post.

Measured with `--peek PEEK_APUTRACE PEEK_ARAMBYTE=BD` against `CT_AUDIO_PORTTRACE=1 CT_AUDIO_SPC=ref
CT_AUDIO_ARAMBYTE=BD`, in APU cycles from each side's own store of `$2140` = 81 (CD/039E's `81 10 00`):

| | cartridge | port |
|---|---|---|
| the store of 81 | 433,688,843 | 433,688,836 (7 earlier) |
| the driver reads 81 | +3, at its main loop's poll ($0B98) | +565, at timer 0's tick ($02DD): the loop's last poll had just gone by |
| that tick's port 1 | +839: 10, the fade already taken | +567: 00, not yet; the fade is taken at +1,004 |
| 0F | +5,941 | +43,579 |
| 00 | +570,413 | +608,052 |

`$BD` stood at 1. On the cartridge the fade is in before that tick, whose step is its first. On the port the tick reloads
`$BD` with 7 first, so the whole count runs one step, 7 ticks = 37,638 cycles = 2.2 frames, later. Port 1 falls by the
same steps on both sides, and CD/0432 lets go on its 00. Before the post the timer's 685 ticks compared are within 20
cycles of each other. Nothing else is in the two frames: not the wait's code, not the copy back to the field.

So this is sec. 1-5's class, *timing, not reproduced*. The party's defeat is the cartridge's.

## Source notes (moved out of the source, 2026-12-10)

Detail that stood as comments in `src/core/battle/battle.c`; the code keeps the ROM reference and points here.

* **The exit tail's NMI D1/F4C0-F4DC: no fight service, CD/09CE only with DB = 0.** D1/F4C0-F4DC: `STA $00420C`
  (long), `LDA $4210`, $4200 = A1, `STZ $47`, then D1/F4DE `JSL CD/09CE` -- and nothing of the fight's NMI service (no
  CD/0650 `INC $CE14`, no message-strip half, no CD/08A4 tilemap, no D1/E7AF / CD/08B8-08EA latches, no OAM DMA: the
  sprites stay as the last fight NMI shipped them). CD/09CE's stores are absolute (`STZ $4377 / STZ $2121 / ... / STA
  $4374 / LDA #80 / STA $420B`) and D1/F4C0 never sets DB, so they reach the PPU only when the interrupted code runs
  with DB = 0 -- inside C7 (the chain's uploads, `db0`). Under CD/0428-0436's fade poll and CD/044A's wait DB is $7E:
  the page stays the last one shipped and the stores land in WRAM. (picture-audit triage rank 2: legs 67, 51, 111,
  100, 65 -- the extra INCs flipped $CE14's parity for every later typed box.)
