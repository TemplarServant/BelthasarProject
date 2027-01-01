# Crono's crit flash — the crit script's own palette fades (records 8/9), not a render effect

Closes `battle_crit.md` OPEN "the exact BG-palette-add opcode + the per-frame fade curve". Every claim cites a ROM
address (`tools/romdis.py`, ROM bytes) or an oracle value read under the rule (`CT_ORACLE_LOGICAL=1` +
`CT_ORACLE_VIRTUAL_BEAM=1`). Measured 2026-12-19.

## HEADLINE

The two whole-screen white washes of Crono's crit (`$9877 = 01`) come from **two `80 12 xx` ops on the crit's effect
track** (role 8, `CE/0400`). Each stages a pair of palette-effect records that **FD/E39C** runs on the live CGRAM page
`$7E:2200` from the base page `$7E:2000`: mode 4 (toward white), sub-mode 0 (all three components), BG words
`$10-$7F`. Nothing is drawn over the picture: the colours themselves change, which is why `battle_crit.md` §C.1 saw
112 of the 128 BG palette entries brighter in stored CGRAM and the OBJ palettes unchanged.

The port already ran this exact path (`battleAscTick` op 0x80 -> `battleFxPalStage` -> `battleFxPalCommit` ->
`CtObjSlotService`), byte-identical with the oracle (§4). The hand-tuned framebuffer lerp `battleCritFlashRenderN`
(`CT_CRIT_FLASH_PEAK = 28`, a fit to the frame's mean brightness) was **dead code**: its trigger `actCritFlash` could
never be 1 (§5). It was removed.

## 1 — The effect track `CE/0400` (role 8)

`battle_crit_timeline.md` §2.1: the crit base script `CE/03CC` has track pointers `DC03 F203 0004` (roles 0, 3, 8).
ROM bytes at `CE/0400` (file offset `0x0E0400`):

```
CE/0400  73 03 | 60 00 | 24 01 | 1B 00 | 72 00 | 20 0D
CE/040C  2D             $CFFF := 1                                   (C1/58DC)
CE/040D  80 12 A0       palette-fade request, slash 1                (C1/621B)  <-- WASH 1
CE/0410  03 00          play anim 0 on the effect object
CE/0412  24 02 | 20 0D
CE/0416  2D             $CFFF := 1
CE/0417  80 12 A8       palette-fade request, slash 2                (C1/621B)  <-- WASH 2
CE/041A  03 01 | 36 | 00
```

## 2 — Op 80: the request (C1/621B -> CD/001B -> CD/003E -> D1/F67A)

`C1/621B`: `INY / LDA [$E6],Y / AND #0F / STA $80 / STA $81`, then `LDA [$E6],Y / STA $53,X / INY / INX / DEC $80 / BNE`
copies `n = operand & 0F` bytes, the count byte included, to `$53..`; `JSL CD/001B` (= `JMP CD/003E`), advance `n + 1`.
For `80 12 A0`: `$53 = 12`, `$54 = A0`.

`D1/F67A`: `LDA $53 / AND #F0 / LSR x3 / TAX / JSR ($F686,X)`. `D1:F686` = `F74D F74D F74D F74D F6B4 F692`: high
nibble 1 -> **D1/F74D**, the fade-record staging.

## 3 — D1/F74D: the two records, from the ROM's tables

```
D1/F74D  X = $53 & F0 (= 10); 8 bytes CE:F0E6+X -> $CCC2..  (record A bytes 1-8)
                              8 bytes CE:F0EE+X -> $CCCE..  (record B bytes 1-8)
         CE:F0F6 = 10 38 08 00 01 00 FF 00     A: first word $10, $38 words
         CE:F0FE = 48 38 08 00 01 00 FF 00     B: first word $48, $38 words   -> together BG words $10-$7F (112)
D1/F769  $CCC1 = $CCCD = 40 | ($54 bit 6 ? 10 : 0)           -> 40: mode 4 (FD/E82C, toward white)
D1/F779  $CCC7 = $CCD3 = $54 & 07                            -> 0: sub-mode 0 = FD/E8D7, all three components
D1/F783  tick/period = CE:F126[($54 & 38) >> 1]              -> 00 01 / 00 01 (every frame)
D1/F7A5  step        = CE:F146[($54 & 38) >> 2]              -> A0: 10 10   A8: 08 08
D1/F7BA  $54 bit 7 set, bit 6 clear (D1/F7C4-F7EC): each nonzero acc/limit byte := 80
D1/F839  INC $CCE5                                           -> CD/0C48 (the NMI) moves $CCC1 x18 to $0580 (records 8/9)
```

FD/E39C then steps each record's accumulator down by its step every frame and writes, for every word `w` in range,
each 5-bit component `c` of the base page as `c + ((acc * (31 - c)) >> 8)` (FD/E8DB-E929; `src/core/room/objslot.c`). From
0x80 the A0 wash lasts 0x80 / 0x10 = **8 frames**, the A8 wash 0x80 / 0x08 = **16 frames**; at 0 the record copies
the base back and turns off.

## 4 — Oracle against port, frame by frame

`python tools/crit_flash_cmp.py` (check `battle-crit-flash-palette-records-vs-logical-oracle`). The scenario is
`battle-pc-crit-vs-logical-oracle`'s: the rule's cartridge from `saves/battle_re/bat3crit.state` (A 8 of every 16
frames), the port from `forest_pre.raw.wram` on scene 19 with `CT_BATTLE_CRITRATE=255`, each aligned on its own
`$A013` rise (cartridge f21, port f170). `--monitor 7EA013:1,7EA014:1,7E0580:24,7E2200:256` against
`CT_BATTLE_MEMMON=A013:1,A014:1,0580:18,2200:100` (the oracle's lengths are decimal, the port's hex).

```
critflash: records 8/9 rel 0-200: 201 / 201 frames identical
critflash: records live rel 50-57,87-102 cartridge
critflash: records live rel 50-57,87-102 port
critflash: wash at rel 50: BG words 10-7F (112 words) cartridge, 10-7F (112 words) port
critflash: BG page on the cartridge's 24 live frames: 24 / 24 identical
```

Records at the arms, both sides: rel 50 `40 10 38 10 00 01 00 70 | 40 48 38 10 00 01 00 70` (acc 70, step 10), rel
87 `40 10 38 08 00 01 00 78 | 40 48 38 08 00 01 00 78` (acc 78, step 8); rel 58 / 103 mode byte 00.

Outside the live frames the two pages differ only in words 17-19: the forest's own colour animation (records 0-5),
which the two different fights run at phases 2 frames apart. That is why the check grades the page on the live frames.

## 5 — Why the lerp never ran

`battleCritFlashRenderN` drew only while `critFlashLeft > 0`, which was armed only under `actCritFlash`, set in
`battleActionSpan` (`battle_timing.c`) as `(csel != normalSel) && csel != 0x0F && !actPhysScript`:

- With any ROM image (the dump, or the ROM-free runtime's empty image, `CtBattleUseEmptyRom`) `battlePcAtkArm` sets
  `actPhysScript = 1` for every PC physical before `battleActionSpan` runs, so `actCritFlash = 0`.
- With no image at all `csel = normalSel`, so `csel != normalSel` is false.

Measured: with the lerp's body replaced by a trace, no `critFlashLeft > 0` frame occurred on the GATO
(`gato_t0`) or forest (`forest_pre`, dump and `CT_ROM=` absent) crit, and `field-battle-crit-flash1`,
`-flash2`, `-beatB-flash-hetake`, `-x2`, `-leap-mid` and `battle-pc-crit-vs-logical-oracle` kept their pinned
signatures. Removed with it: `CT_CRIT_FLASH_PEAK`, `CT_CRIT_FLASH_DUR`, `CT_CRIT_FLASH_DUR1`, `CT_CRONO_CRIT_STRIKE2`,
the host fields `actCritFlash`, `critFlashLeft`, `critFlashDur` and `critFlash2Done`, the never-entered second-slash
block in `battleAdvanceAction`, and the four render call sites (`field_bcompose.c` x2, `field_battle.c`, `field_tall.c`).

## Open questions

- **The other PCs' crits** (Lucca 0x10, Robo 0x07, Frog 0x09, Ayla 0x0B, Magus 0x0D): whether their crit scripts carry
  an `80 1x ..` is a read of their CD/5EC6 scripts, not done here. The port needs no per-character rule either way:
  whatever script `$9877` selects runs on the interpreter with its own ops.
- **Marle** (`$9877 = 0F`, her ordinary crossbow script) — `battle_crit.md` §C.3 measured no wash; consistent with a
  script that has no `80 1x`, not re-read here.
