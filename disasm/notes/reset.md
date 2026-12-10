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
