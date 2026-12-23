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
into native C in `src/boot.c`, replacing the copy-stub one routine at a time and
keeping WRAM parity against the oracle after every frame.

## L+R+Select+Start: which NMI tests it

Exactly `$4218` = `$3030` resets the machine. Two routines test it, and only from an NMI:

| Program on the screen | Its NMI | The test |
|---|---|---|
| field | C0/EC15 `JSL C2/8002` | C2/84D2: `2851B LDA $4218 / CMP #3030 / JML C0FF00` |
| overworld | C2/031B | the same |
| menus, shop, naming, Load | C2/8420 -> C2/8473 | the same |
| fight | CD/091A and CD/09C6 (`$7E` = 1, 2) | the same |
| fight's boot | CD/09F1 (`$7E` = 0) | none, until C1/0034 `JSL CD/0003` sets `$7E` = 1 |
| fight's exit tail | D1/F4C0 | none |
| gate warp (op FF 80-8F) | FD/DE15 | none |
| bank C3's stages (title, race, endings) | C3/08D0 -> C3/0A8E | C3/0A9E-0AB5: only with `$0396` = 0, `JML $00FF00` |
| any load, a menu's init or its caller's reload | off | none |

`$0396`: the title's script sets it (7E:5B11 `F1 0396 01`) and the copyright's task clears it with `$72` = 3C (7E:5D4A), so the
title resets from its 51st frame on; the endings hold it (7E:8709), "The End" gives it back (sequence_table.md). Bank C3's
`JML $00FF00` is the same reset as C2's, not the overlay's own end 7E:303F `JML $C0:0000`, which goes to `$0100`'s location.

Measured on the rule's cartridge, a 3-frame tap (`tools/soft_reset_cmp.py visits`): the title ignores it at f68-185 of a
power-on and takes it from f186; GATO's fight ignores it at f222-275 (A at f0) and takes it from f276; its exit tail ignores it
at f2190-2196 of the mashed win and takes it from f2199; a gate warp ignores it from f117; the race's op (FF 0x,
C0/3FD3 `JSR C0/0B4E`) ignores it from the frame after its jump; "The End" (FF 2E) takes it from
f15465 of the story ending, both sides on the title's scene at f15535. The port keeps the same table in
`fieldPadFrame`, and `fieldVisitsAbandon` ends whatever was on the screen, a room change committed by that very frame's pass
included: the NMI jumps out before the main loop runs. (The port resets below the frame's work, so on the one frame that posts
a fight's song, C0/18A7, that upload still goes out and the boot comes 3 frames late: SPC time, a timing artefact.)

The title's way out is not this test. 7E:5B99 leaves on any button of `$02` and, with L or R held (`BIT #$30`), without
`$7F0060`: L+R+Start there goes to the demo, not to a new game. The port hands it the whole word (`g_padNow`).

## Source notes (moved out of the source, 2026-12-10)

* **The cold init from a running game** (`src/field.c`). CF/E702 `JML C0:FF00`: SEI / CLC / XCE / JML FD:C000 (the
  hardware registers: $4200 = 0 -- no NMI, no auto-read -- $420C = 0, INIDISP $80) / JML C0:000E, the cold init the
  power-on runs: C0/0012-0020  JSR C0/0B64 / C0/0B75 / TCD $0100 / C0/0B4E        the PPU and IRQ quiesced
  C0/0023-0050  C0/2DF1 x3: a fixed-source DMA out of MPYL (C0/2DF1 writes 0 to both multiplier operands) over
  $7E:0000 x $0500, $7E:0700 x $E900 and $7F:5080 x $5080 -- the stack page $0500-$06FF, the story flags and the
  script locals ($7F:0000-507F) survive C0/0053       JSL C7:0000 -- the whole driver again, on the running SPC
  (CtAudioColdBoot) C0/0057       LDA #09 / JSL C2:8004 -- the SRAM scan, $7F0061 C0/005D-0066  JSR C0/0B4E / 0B64 /
  0B75 ; LDX $0100 (now 0) -> the location load After the demo battle's reset, loc 1B1 reads $7F0062 = 0 (cleared by
  the scan's wipe) as "the title".
