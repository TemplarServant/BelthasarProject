# A mover's wall test reads the cell under the map's masks

Derived 2026-11-12 from the ROM and the oracle. Found by the whole-run sound audit: in playthrough leg 03 (Crono's
kitchen, loc 001) the port posted the cat's meow `18 4E` at frame 793 and the cartridge posted nothing in the leg.

## 1. What the cartridge does

Every step a script move issues goes through C0/ACFD, which turns the heading into a velocity and tests the tile the
step lands on (`romdis.py 00AD75`):

```
AD81  LDX $6D / REP #20
AD85  LDA $1800,X / CLC / ADC $DD / STA $DF        the new X (16 bits: $E0 its tile byte)
AD8D  LDA $1880,X / CLC / ADC $DB                  the new Y (A's high byte its tile byte)
AD93  SEP #20 / LDA $E0                            A = (new Y's tile) << 8 | (new X's tile)
AD97  REP #30 / AND $1D1E / SEP #20 / TAX          under the map's masks: $1D1E the columns', $1D1F the rows'
AD9F  LDY $6D / LDA $1C80,Y / BIT #01 / BEQ ->ADFA the object's "collides with the map" bit
ADA8  LDA $7E7000,X / STA $E1
ADAE  LDA $7E7040,X / STA $E5 / BMI ->AE27         the mover plane's bit 7: a wall
AE27  SEP #10 / INC $F8 / LDX $F8 / LDA $FE00,X / STA $EE      a random heading from the noise table, cursor $01F8
...   the same test on that heading's landing (AEB7-AEE1); a second wall zeroes the velocity (AF27)
```

The cell is the two tile BYTES under the masks, not the tile: a mover outside the map tests the cell its coordinates
wrap to.

## 2. The kitchen

The room's cats run `B6 00` (C0/354F -> C0/5410 -> 5228: chase party slot 0) for ever. Object 9 visits every 17 frames
(`$1012` = 11); object 10 is hidden and stands at `$1814` / `$1894` = FF00 / FF00, visited every 4 frames. The map is
64x64 with masks 3F / 3F (`$1D1E` / `$1D1F`), and the mover plane's cell (3F, 3F) is 81 on both sides.

So on the cartridge the hidden cat's step always lands on a wall: each visit draws a random heading (`INC $F8`), finds
that one walled too and stalls. `--monitor 7E01F8:1` from the leg's start: 1D, 1F at frame 3 (both cats), then +1 on
frames 7, 11, 15, 19 .. and one more on the visible cat's visits (20, 37, 54). The visible cat's own direct heading
(DA, up and right toward the lead) lands on a wall too, so ITS velocity is the random heading's: nothing on frames 3 and
20, and on frame 37 the noise entry 80 -- left -- which is free: `$1912` = FFE9, ten frames to the tile's edge
(`--cputrace` at frame 36: 5410, 5228-5252, 5281, ABA2, 5B95, 52A8, ACFD .. AE27-AE88 with X = 80, AF18-AF26).

The port asked its host for tile (255, 255), outside every map, never solid: the hidden cat took its direct heading
and flew off across the 256-tile coordinate (`$1814` FFE8, FFC8 ..), the cursor moved on the visible cat's visits alone
(1E for the cartridge's 29 at frame 37), and the visible cat drew other entries: it first moved at frame 54, on another
vector. By frame 757 it stood at (188, 144) for the cartridge's (223, 128), inside the reach of the lead's A press at
frame 758 -- its function 1 ran (`AB 03 / E8 4E`) and it meowed.

## 3. The port

The test is `CtBuildVelocityPriority`'s (src/core/room/move.c), which masks the landing cell with `$1D1E` / `$1D1F` and reads the
image's `$7E7000` / `$7E7040` there, as C0/ACFD does; no host is asked (live_vm_op_gaps.md "The movers"). An image with no
masks reads cell 0. Measured when the masks went in, 2026-11-12 (then ct_vm.c `mvCrossesSolid`, asking a host's hook), leg 03
from frame 2, 236 frames: `$01F8` and the two cats' position words are the cartridge's step for step (112 steps, 0
differing; 111 before), and the leg's sound posts are the cartridge's.

Check `leg-window-offmap-mover-walls-under-the-masks-vs-cartridge` (two mutations: the unmasked cell, the columns' mask
alone).

## 4. Open

- A cell inside the masks' range but outside the map's own size (a 48-wide map under mask 3F) is read from WRAM on both
  sides, whatever the loads left there. That the port's loads leave the cartridge's bytes outside the map is not measured.
- The room's reload at leg frame 245 leaves the object arrays zero in the port for two frames (257-258) where the
  cartridge has the new values.

## Source notes (moved out of the source, 2026-12-10)

Detail that stood as comments in `src/core/room/ct_vm.c`; the code keeps the ROM reference and points here.

* **ACFD's solid-tile test (mvCrossesSolid)** (`src/core/room/ct_vm.c`, above `static int mvCrossesSolid(const CtScene* sc, int obj, double staleX) {`):

  ```
  Does the current step land on a solid map tile (ACFD's $7E7040 bit-7 test)? C0/AD81-ADB4: `$DF = $1800,X + $DD`,
  `$1880,X + $DB`, the position the step would reach, and the tile under it, `(Y high << 8 | $E0) & $1D1E`, read
  `LDA $7E7040,X / BMI ->AE27`; the random angle's retry tests its own landing the same way (AEB7-AEE1 -> AF27). The
  test runs on every issue, the object's own tile included (no "did the step change tiles" gate). Only a step with
  no velocity skips it (AD5F-AD73: $DD = 0 and $DB = 0 -> ADEB).
  Note the retry's stale high byte: the first test sign-extends dx into $DE on both arms (AD63-AD6F), the retry only
  for a nonzero dx (AE97-AEA5). A zero dx goes AEA7 `LDA $DB / BEQ` -> AEAB with $DE untouched, and AEBF's 16-bit
  `ADC $DD` adds the first heading's sign: FF00 when that dx was negative, so the probe lands a whole tile left of
  the step. `staleX` carries it (-16 px or 0).
  The cell is the landing position's two tile bytes under the map's masks, AD93-AD9E: `SEP #20 / LDA $E0 / REP #30 /
  AND $1D1E / SEP #20 / TAX` -- A's low byte the new X's tile, its high byte still the new Y's, the 16-bit AND with $1D1E
  (the columns' mask) and $1D1F (the rows'). So a mover outside the map tests the cell its coordinates wrap to: the
  kitchen's hidden cat stands at tile (FF, FF), which is the 64x64 map's solid corner (3F, 3F) -- every visit of its chase
  walls, draws a random angle (AE27 `INC $F8`) and stalls, four frames apart, and the room's other movers get later
  entries of the noise table for it. MEASURED, playthrough leg 03 (loc 001): `$01F8` 1D 1F 20 21 .. on the cartridge.
  (An image with no masks -- a host that never ran the load -- keeps the cell as it is.)
  ```

* **The unplaced mover (gUnplMover)** (`src/core/room/ct_vm.c`, above `static uint8_t gUnplMover[64];`):

  ```
  An object no script placed still has the position its init gave it -- `$1800,X` / `$1880,X` = FF00 (C0/57CE's fill) --
  and the ROM's movers have no "not placed" exit: the chase ops B5 / B6 (C0/3546 / 354F, perpetual: `CLC` after the
  call) run C0/5215 on it like on any other. MEASURED, the rule's cartridge: Crono's kitchen (loc 001, playthrough leg
  133 from f44864), object 10 -- a cat not yet won, `B5 12`, cadence `$1000` = 04, at (FF00, FF00) for the whole visit:
  every fourth frame its issue finds a wall both ways at tile (FF, FF), C0/AE27 draws (`INC $F8`, C0:AE2B writes `$01F8`
  14 on f44902, 15 on f44906, ..) and the step stalls. The port completed the op at once and drew nothing, so every
  later roll of the room came from another place of the table. gUnplMover marks such a mover for the integrator (the
  ticket's countdown); it is drawn, touched and collided as before: not at all.
  ```

* **The AF27 stall keeps the ticket** (`src/core/room/move.c`, `CtBuildVelocityPriority`'s AF29 line):

  ```
  $1600 write). AF27 stall: `STZ $DB / STZ $DD` -> AF18, zero velocity published, then 5614 -> idle. That is all it
  writes: the ticket the op stored before ACFD (4FD2 / 5113 / 52AD / 53FA `STA $1A01,X`, $7F0B00 with it, and 0x98's
  5401 `INC $1A80,X`) stands, so the step is the ticket's frames at zero velocity -- C0/A810 counts it down (AA18 /
  AB0D) and the op's next visit parks on it (4FF1 / 5217 / 5354 `LDA $1A01,X / BNE`). MEASURED, saves/battle_re/
  party3_field.state held right (CT_BTN=200): object 27's `96` walls both ways on f64, `$1836` stays 36FF while
  `$1A37` = 0C, 0B, .. 00 (writer C0:AA1B) and the next issue is on f77.
  ```
