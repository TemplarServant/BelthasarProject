# Reset / boot entry — Chrono Trigger (USA)

ROM: HiROM + FastROM, 4 MB, no copier header. SHA-1
`DE5822F4F2F7A55ACB8926D4C0EAA63D5D989312`. Interrupt vectors live in bank `$00`
(`$00:FFE0..FFFF` = file `0xFFE0`). Verified by reading the ROM directly.

## Emulation-mode vectors (`$00:FFF4..FFFF`)
| Vector | Addr     | Target  |
|--------|----------|---------|
| RESET  | `$00:FFFC` | **`$FF00`** |
| NMI    | `$00:FFFA` | `$FFFF` (unused in emulation mode) |
| IRQ    | `$00:FFFE` | `$FFFF` |

## Native-mode vectors (`$00:FFE4..FFEF`)
| Vector | Addr     | Target  |
|--------|----------|---------|
| NMI | `$00:FFEA` | `$FF10` |
| IRQ | `$00:FFEE` | `$FF14` |
| BRK | `$00:FFE6` | `$FF18` |
| COP | `$00:FFE4` | `$FFFF` |

## Reset stub @ `$00:FF00` (file `0xFF00`)
```
FF00  78           SEI               ; mask IRQ
FF01  18           CLC
FF02  FB           XCE               ; carry<->emulation: enter NATIVE mode
FF03  5C 00 C0 FD  JML $FD:C000      ; -> main init  (ROM file offset 0x3DC000)
```

## Native interrupt trampolines
```
FF10  5C 00 05 00  JML $00:0500      ; NMI handler (relocated into low RAM $0500)
FF14  5C 04 05 00  JML $00:0504      ; IRQ handler (relocated into low RAM $0504)
FF18  AF EF CD AB  LDA $ABCDEF       ; BRK path
```

## Next porting target
Main initialization begins at **`$FD:C000`** (ROM file offset **`0x3DC000`**).

M1 task: trace + disassemble from `$FDC000`, then translate the init sequence
(WRAM clear, PPU/DMA/register setup, initial data load, jump to the main loop)
into native C in `src/core/boot.c`, replacing the copy-stub one routine at a time and
keeping WRAM parity against the oracle after every frame.

## Who hears the soft reset (2026-12-23)

L+R+Select+Start is read by the NMI, and the NMI is whoever wrote `$0500`. Every writer in the ROM:

| NMI | installed by | the combo |
|---|---|---|
| C0/EA63 field | C0/0B64 | C2/84D2 -> C2/851B: resets |
| C2/015E overworld, and the menus' own | C2/0110 | the same latch: resets |
| D1/E77C fight | CD/0000 -> D1/F1D7 | resets once `$7E` = 1 (CD/088D's CD/09C6; CD/091A in the pause); **deaf** before the band's arm (`$7E` = 0, CD/09F1) |
| C3/0548 a $C3 stage's opening | C3/0018 | **deaf**: the brightness and an RTI, until the stage's `STA $4200 = A1` |
| C3/08B3 a $C3 stage | C3/0941 | C3/0A9E: `JML $00FF00` unless `$0396` is set |
| FD/DE15 the gate warp | FD/EAF4 | **deaf**: no pad at all |
| D1/F4C0 the fight's exit tail | CD/0418-0420 (`$0501` = F4C0, `$0503` = D1) | **deaf**: 11F4C0 to its RTI at 11F558 calls CD/09CE, C0/0005, CD/0C89 and FD/FFF7, and reads no pad |
| none | C0/3FD3 `JSR C0/0B4E` (op FF's jump: 0B5A `STA $4200` = 0) | nothing looks until the stage's opening |
| C0/EA63, still the field's | C0/260E's two C0/EC60 waits (2625, 262E), before `JML C3/0000` with `$DF` = 85 | the field's latch: resets |

`$0396` is 0 from the common init ($7E:3063) and set in two places: the title's script (`5B11 F1 0396 01`, before its first NMI)
until its task 5D4A clears it on `$72` = 3C, with START, 50 frames in; and the ending (870B) until "The End" (9303, 9441). The
race, the panorama, the fall and the dives never set it. A stage's reset is the console's (`$00:FF00` -> FD:C000 -> C0/000E):
no teardown, the WRAM cleared, the title. The port took it for the stage's own end and loaded the location it was called from;
it also reset inside the gate warp and in the title's opening.

Measured with the combo held from inside each stretch, so the first frame that hears it resets (`tools/soft_reset_cmp.py`): the
title f231 and f231, the race's opening f53 and f53, mid-race f201 and f201, the ending, the gate warp and the fight's boot none
and none. Not driven: the panorama, the fall, the Epoch's dives and "The End" (the same C3/0A9E code in the port, seq_stage.c).

The port keeps the table in `fieldPadFrame`, by the NMI that is installed. The reset ends whatever was on the screen
(`fieldMenuAbandon`, `fieldWorldAbandon`, `fieldVisitsAbandon`), a change of room committed by that very frame's pass included: the
NMI jumps out before the main loop takes it. Where a tap resets and where none looks: `tools/soft_reset_visits.py`, 19 places.
The first derivation of these rows is commit 3d966e63's (2026-12-23); the addresses above were read again in the ROM on 2026-12-25.

The first frame of a room's load hears nothing either (C0/0B86 has the NMI off from the commit C0/0C9A of the frame before): the
port latched the pad there, and a Start held through it paused the next room.

## The F1 options' "Restart the game" (2026-12-25)

An option of the port. The console's RESET button runs the same `$00:FF00` the combo jumps to, so the option goes through the
combo's path: `fieldResetAsk` puts the request up, and the first NMI that hears the combo by the table above takes it. When none
has heard within RESET_ASK_FRAMES the machine is reset all the same, since the button of the console asks no program. That limit is the port's
own number, 120 frames, above the deaf stretches that end soon (a race's opening 43, a fight's 55, the title's first frames 111);
it is met only where nothing would hear for long: a gate warp, `$0396` in the ending, a boot that stopped (C0/2E1E, C2/0021). A location's load is never cut. A line on the picture says the request was taken.
The combo itself is as on the cartridge: where nothing hears it, it does nothing and is not kept.

A save is written whole inside one frame and the options open between frames, so none is cut. RESET in the middle of a save, which
the cartridge can lose a slot to, is not reproduced. The real RESET line also resets the sound processor; here the driver is
uploaded again (C0/0053), as after the combo.

## Source notes (moved out of the source, 2026-12-10)

* **The cold init from a running game** (`src/app/field.c`). CF/E702 `JML C0:FF00`: SEI / CLC / XCE / JML FD:C000 (the
  hardware registers: $4200 = 0 -- no NMI, no auto-read -- $420C = 0, INIDISP $80) / JML C0:000E, the cold init the
  power-on runs: C0/0012-0020  JSR C0/0B64 / C0/0B75 / TCD $0100 / C0/0B4E        the PPU and IRQ quiesced
  C0/0023-0050  C0/2DF1 x3: a fixed-source DMA out of MPYL (C0/2DF1 writes 0 to both multiplier operands) over
  $7E:0000 x $0500, $7E:0700 x $E900 and $7F:5080 x $5080 -- the stack page $0500-$06FF, the story flags and the
  script locals ($7F:0000-507F) survive C0/0053       JSL C7:0000 -- the whole driver again, on the running SPC
  (CtAudioColdBoot) C0/0057       LDA #09 / JSL C2:8004 -- the SRAM scan, $7F0061 C0/005D-0066  JSR C0/0B4E / 0B64 /
  0B75 ; LDX $0100 (now 0) -> the location load After the demo battle's reset, loc 1B1 reads $7F0062 = 0 (cleared by
  the scan's wipe) as "the title".
