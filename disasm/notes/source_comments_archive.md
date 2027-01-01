# Source comments as they stood before the comment pass (2026-12-10)

Every comment block the pass shortened, verbatim, by file and by the code line under it. The topical notes hold
the same detail where it belongs; this file is the complete record.

## src/core/battle/battle.c (rc_battle_1.py)

Above `#include <stdio.h>`:

```
// battle.c -- the battle module: the field->battle staging (CF/FB65 -> C1/8000 -> FD/A982), the battle loop
// and its interpreters. It works directly on the engine's $7E image, so the staged blocks compare against
// the oracle's WRAM.
// Boot chain (battle_boot.md, battle_menu_synthesis.md 1.7/1.12):
//   FD/B274  party seats   $AEFF+seat <- $2980+slot (active party char-ids)
//   FD/B2A9  enemy ids     $AF02+slot / $AF0D+slot <- slot records $29BF+12k (+5 id, +6 bit 7 empty,
//                          +7 bit 7 hidden -> $AF02 = FF, $AF15 |= 0x80), count $AEC6
//   FD/AE52  PC blocks     $7E2600 + charid*0x50 -> FD/A80B {5E2D,5EAD,5F2D} (seats 0-2)
//   FD/B438  enemy blocks  CC/4700 + id*23 -> $5FAD + slot*0x80 (+0 id, +3 curHP, +5 maxHP, rec+2 -> +0x12,
//                          rec+3..7 -> +0x22, rec+8.. -> +0x37 stats)
// C1/8357 is the controller-2 debug end: every enemy curHP zeroed, $5FCA,Y = 0x80, outcome 0 in $7F01EC.
```

Above `#define ROM_GFX_SRC_TBL 0x242000u   /* E4/2000: 24-bit graphics-source pointers (PC/field/battle sheets) */`:

```
// ---------------------------------------------------------------- Enemy sheet
// The compressed battle-sprite sheet of enemy `gfxid` (the object enemy id $1101): E4:F600[id*10 + 0] = the
// battle-sheet index -> E4:2000[idx*3] = a 24-bit pointer to the LZ-compressed sheet (battle_sheet_decomp.md).
// Returns the HiROM file offset, or -1 if the ROM is absent or the entry is out of range. E4:2000 is the one
// graphics-source table shared with the field sprites.
```

Above `#define ROM_GFX_ASM_TBL  0x242300u   /* E4/2300: 24-bit E3-assembly base pointers (parallel to E4/2000, packet`:

```
// ---------------------------------------------------------------- Enemy pose staging
// The battle-entry staging CC/EAD2-EB60 as a function of the enemy id (battle_pose_staging.md sec. 2):
//   record +3 = initial animId $8E -> E4:2600[$8E*2] = ptrA ($1CA2), E4:2800[$8E*2] = ptrB ($1CC3), bank E4
//   record +1 = packet index       -> E4:2300[pkt*3]  = the 24-bit E3 assembly base ($1C78)
//   record +0 = battle-sheet index -> E4:2000[idx*3]  = the 24-bit compressed-sheet source
//   stride $9671 = (E4:2600[$8E+1] - E4:2600[$8E]) >> 2   (one animId's ptrA block / 4)
// Returns SNES 24-bit addresses, as the ROM stores them.
```

Above `#define ROM_STATUS_SCAN_TBL 0x0CF77Fu`:

```
// ---- Per-combatant status scan (C1/2F97, battle_status_render.md) ----
// One table-driven machine yields the pose class and the icon state for every status:
//   block = $5E2D + cmb*0x80        status byte 1 at block+0x1E (sleep = mask 0x04)
//   base  = $5E4A + cmb*0x80        the CC/F77F record offsets are relative to this
//   records at CC/F77F: {+0 offset (bit 7 = end), +1 mask, +2 iconState, +3 pose class}
//   first match wins; cls 0xFF -> 3; iconState bit 7 -> no icon.
```

Above `#define ROM_STATUS_ICON_TBL    0x0CF6D4u   // 32 x 4-byte OAM records`:

```
// ---- Status icon (C1/308C dispatch -> ($3216,X) handlers -> CC/F6D4 records) ----
// battle_status_render.md sec. 3.1/3.2/6. The dispatch runs for all 11 combatants every frame and, when a
// combatant's icon state changes, calls the state's handler through C1/3216. Each handler arms a group byte
// offset into CC/F6D4, a dwell period from CC/F5FD+k, and the visibility flag. A group is 4 consecutive
// {int8 dx, int8 dy, uint8 tile, uint8 attr} records that the cursor cycles. Sleep's icon keeps dx/dy
// constant and swaps two tiles (0x1A6 <-> 0x1C6); other statuses' groups (0x50-0x70) do move.
```

Above `#define ROM_BATTLE_SHADOW_TILE 0x115E82u   /* D1/5E82: names $02,$03 */`:

```
// The icon's 4bpp tile data, mirroring CtBattlePcSheetTile's shape. vramTile is the full 0x1xx name.
// The ground shadow (CF/EA8A, drawn while $A5D8,X is set and $9FF7,X is clear): one 16x16 OAM entry at
// ($1D0C-8, $1D23-4), name $02, attribute $A5E3 | $9F46 (priority 3, OBJ palette 1). VRAM names $02/$03 match
// D1/5E82 (32 bytes each), found by byte search on a capture; the upload routine is not derived. Names
// $12/$13 are blank. OBJ palette 1's colours 13-15 come from the boot's copy CC/E6D5 (FF:9E0A -> $213A).
```

Above `int CtBattleCmbSheetRaw(const uint8_t* mem, int cmb) {`:

```
// A combatant's sheet as the tile builder C1/1C4A reads it: through the 24-bit pointer `$1C57 + 3 * cmb`. The staging
// (CC/EAC4-EACF) gives an enemy the sheet its field object carried (`$29C8,X` / `$29CA,X`): the decompressed sheet in
// bank $7F for a compressed source -- or the ROM's own address when the object's sheet is a raw 4bpp one, as a PC's
// is. Magus as an enemy is that case (id F9: E4:F600 record `06 ..`, E4:2000[6] = D2:0000, his own sheet): measured on
// the rule's cartridge, playthrough leg 95 f10800, `$1C60..$1C62` = 00 00 D2 with `$990A` EB (the port's bytes too --
// which then LZ-decompressed that address by the id and drew nothing).
```

Above `#define ROM_POSE_ROWS_TBL      0x0CF3B6u   /* CC:F3B6: 14-byte row layouts (six offsets, words per row, rows) `:

```
// A combatant's cells, for every record type. Three ROM pieces decide which tile words a cell shows:
//  * the gather, C1/1C4A-1F3C (on a pose change): the record's words are copied row by row into the $7E OBJ
//    VRAM mirror, row r at CC:F941[cmb*2] + CC:F3B6[layout*14 + r*2], W words per row (+12), `rows` rows (+13).
//    The layout is the type, except type 2 outside combatant 3 takes layout 5 (C1/1CA9-1CB8). A word whose low
//    11 bits are 0 clears its tile; bit 14 flips it (C1/1DD3, C0:FD00).
//  * the upload, CF/E414 (NMI, one pair per frame): mirror CC:F957[k] -> VRAM word CC:F967[k], so mirror byte m
//    is VRAM tile (m - $63AD) / 32.
//  * the names, CF/EB94: combatant cmb's cells copy the OAM template from CC:F84D[(0x0C + cmb)*2] = $11B0 +
//    cmb*16 on, which CC/ED87 fills from CC:FAF3 (44 name/attribute pairs). A big enemy's cells run on into the
//    next combatants' entries. Cell c's 16x16 sprite is VRAM tiles N, N+1, N+16, N+17.
// A cell whose tile this combatant never wrote shows whatever VRAM holds on the cartridge; this returns word 0
// (blank) for it. A cell past the template's 44 entries is dropped.
```

Above `static int battlePcAtkRecord(const uint8_t* s, const uint8_t* rom, int atkCmb, int* type, int* pow) {`:

```
// The PC attack record, resolved per character id (battle_pc_damage_formulas.md sec. 1):
//   C1/BFF3  LDA $B18B / TAX / LDA $AEFF,X        ; seat -> charId (0xFF = empty seat)
//   C1/BFFF  LDA $CC2583,X / STA $B18C            ; charId -> the action id 0x75..0x7B
//   C1/D53A  $B2C3 = $B18C * 11                   ; the 11-byte action record
//   C1/D5CD  LDA $CC1BF0,X / STA $B2C8            ; = CC/1BEB[$B2C3 + 5 + $B2C7], bit 7 terminates
//   C1/D5EF  LDA $CC213F,X / STA $AEE6,Y          ; the 12-byte attack record -> $AEE6..$AEF1
// Record +5 = $16 = the formula type, +9 = $AEEF = the power. There is no weapon-class branch on the
// equipped item: the ranged/melee split is this chain alone. `type` and `pow` are always written; returns
// the record index (for tracing).
```

Above `static void battleStatBonusPair(uint8_t* s, const uint8_t* rom, long romLen, unsigned blk, int idx) {`:

```
// C1/FC00-FC7B -- the battle-boot equipment derive for one PC block (battle_pc_damage_formulas.md sec. 3).
// The block is a copy of the field sheet, whose +0x41..+0x4F ship as FF placeholders; the boot overwrites
// them from the equipped items' records:
//   1FC08 $06=$29 $08=$43 $0A=06 / JSR C1/CF15     weapon    -> block+0x43..+0x48
//   1FC17 $06=$27 $08=$70 $0A=03 / JSR C1/CF15     helmet    -> block+0x70..+0x72
//   1FC26 $06=$28 $08=$48 $0A=03 / JSR C1/CF15     armor     -> block+0x48..+0x4A  (over the
//   1FC35 $06=$2A $08=$4B $0A=04 / JSR C1/CF15     accessory -> block+0x4B..+0x4E   weapon's 6th)
//   1FC5D +0x3E = min(0xFF, +0x37 + +0x48 + +0x70)  = stamina + armor def + helmet def
// FD/B141 / FD/B14D -- apply one stat-bonus pair. B141 reads the index from the 6-byte equipment record
// (`LDA $CC0004,X / BNE`, zero = nothing); B14D is entered with it in A (the accessory pass). `ASL / ADC $0E`
// (= $29D7) indexes [flags, amount] pairs in bank CC; the flags are walked MSB first, each set bit adding
// the amount to one stat with its own ceiling:
//   bit7 +36 (<63)  bit6 +38 (<10)  bit5 +37 (<63)  bit4 +3A (<63)  bit3 +3B (carry -> FF)  bit2 +39 (<63)
//   bit1 +3C (<63)          -- `CMP #63 / BCC / LDA #63` tests the 8-bit sum, so a wrapped sum is kept.
```

Above `s[blk + 0x36] = s[blk + 0x0B]; s[blk + 0x38] = s[blk + 0x0D]; s[blk + 0x37] = s[blk + 0x0C];   // CE59-CE68`:

```
// C1/CE3A (for the three seats at C1/FBF3-FBFD, before the C1/FC00 copies below): the sheet's base stats
// +0B..+11 become the battle stats +36..+3C, then the weapon ($29), armor ($28-$5A) and helmet ($27-$7B)
// each add their 6-byte record's bonuses (CC/06A4, CC/08C0, CC/0986 + id*6): FD/B141 for +36..+3C and
// C1/CF69 for +3F..+42. This matters where the sheets come straight from CC:0000 (FD/B2DE, the demo
// battle), whose +36.. are FF placeholders.
```

Above `static int gBattleNmiLine = 0, gBattleNmiPad = 0;`:

```
// This frame's NMI as the main thread finds it (the post position for CtBattleSoundSink.postRule): the line
// the service's last raster wait releases (CD/09AA's `LDA #40 / JSR CD/3B82` in an action frame, or the
// background program's op C1, CD/1D93; max(b, L + 1) as in battleLineCut), and whether the service ran the
// pad latch (D1/E7DA `JSL CD/0C95` with `$7E` = 1/2 -> CD/091A / CD/09C6 `JSL C2/8002`; `$7E` = 0 in the
// boot is CD/09F1, no latch).
```

Above `static int battleSfxPostNoPan(CtBattleHost* h, uint8_t cmd, uint8_t id);   // (below)`:

```
// ...and the same post made by the ACTION SCRIPT's sound ops (78-7D, C1/619E / 61C1 / 61EB / 61F5). The script is the main
// thread's: an action's loops come back from their frame's wait into C1/10FA -- the menu pass, whose handlers blip
// (C1/1B55) -- and `JSL CD0009`, and only then go on with the script. The port steps the script with the frame's service
// (battleAdvanceAction), ahead of the pass, so on an action's frames the script's posts wait here for the pass
// (battleTickBody, the `wasFrozen` branch). MEASURED, the rule's cartridge, playthrough leg 42 f2249: `$1E00` = 19 by
// C1/1B5D (line 64), then `$1E00` = 18 / `$1E01` = 04 by C1/61B0 / C1/61A4 (line 68); the port posted the 04 first (ten
// legs of the route have the pair).
```

Above `static struct { uint8_t pan; } gDeathSfxQ[8];`:

```
// ...and a corpse's death sound the same way. CD/0043 is the death routine's wait: `JSR CD/3E75 / JSL CD/04AA` until `$CCEA`
// is 0, and CD/3E75 is the frame's wait WITH the menu pass (CD/3E78 `JSL C1/0012` -> C1/10E3 when `$993A` asks), so the
// `LDA #95 / JSR CD/3B71` that follows comes after that frame's pass and its blip. MEASURED on the rule's cartridge,
// route leg 100 (the Lair's grind, the fight of f28753): `19 00 80` and then `18 95 A1` in one frame; the port's death
// tick runs with the frame's service, ahead of the pass, and posted the 95 first.
```

Above `static void battleUiBlipDispatch(CtBattleHost* h, int aE, int bE, int upE, int dnE, int lE, int rE,`:

```
// The blip dispatch, C1/115F. Each of the 29 sites is a `JSR C1/1B55` right before the dispatcher's
// `JMP <handler>`, so the ROM blips on the button edge and the handler's own veto comes afterwards.
// Dispatch order, as C1/115F:
//   `LDA $9609 / BEQ / JMP C1/1561`   target-select first (even with a submenu open)
//   `LDA $95DB / BEQ / DEC A / BNE / JMP C1/1320` tech, `JMP C1/143D` item, else the command level C1/118F
// Called from battleMenuInput, the handler both passes (C1/10C6 and C1/10FA) run.
```

Above `static void battleStageEnemyNames(CtBattleHost* h) {`:

```
// ---- The strip's enemy-name list (CC/ECB2-CED86) ----
// The HUD's enemy-name field is built once, at battle staging, and never rewritten, so the names stay up
// after the enemies die (through the results screen). CC/ECB2 walks the 8 staged slots -- gates
// `LDA $96F8,X / BEQ` (the per-slot present flag, set at CC/EC23) and `LDA $9FFA,X / BMI` (= $9FF7[3+slot],
// the hidden flag from staged record +7 bit 7, CC/EAB5) -- dedupes the ids into the 3-entry list $98FF
// (2-byte stride, high byte 0xFF = unused), counts each type into $98CC[k], and copies each used entry's
// 11-byte name record $CC:6500 + id*11 into the strip's text buffer $7EACBC + k*24 (11 codes + 0xFF, then a
// 12-byte all-0xFF blank row).
```

Above `if (s[0x2989] & 0x20 && gRom && gRomLen >= 0x3DBA4AL) {`:

```
// (0) FD/B2DE, the demo battle's character sheets -- the first call of the boot's staging (C1/FA8F
// `JSL FDB2DE`, then C1/FA93 `JSL FDB22E` = (i)/(ii) below). `LDA $2989 / BIT #20 / BNE`: a battle whose
// flags byte has bit 5 (the attract's) does not fight with the party's own sheets:
//   FD/B33F  STZ $AF1D / LDA #03 / STA $AEC5 / copy CC:0000..022F -> $2600..$282F (the eight base sheets)
//            / $2400,X := X for X in 0..01FF (8-bit A: 00..FF twice)
//   FD/B2EC  X = FD:[B99C + $29AC*2]; for each of the 8 sheets (Y += $50): $260B,Y = $260E,Y = $23,
//            $260C,Y = $80, and four 16-bit words from FD:X -> $2603/$2605/$2607/$2609,Y (HP cur/max, MP cur/max)
// No writer of $29AC is known (read only, at C1/B743 and FD/B2EC); it reads 00 in the attract.
```

Above `s[0xA5E3] = (uint8_t)((s[0x2989] & 0x10) | 0x20);                        // CF/FBAE-FBB5`:

```
// The span includes $AE91..$AE9B, the action-command bytes CC/F156 turns into the script's roles. An
// item's roles 1/2 read this clear: no item path writes $AE97/$AE98 (the writers are C1/8D1F, C1/BFC8,
// C1/9A77/A086/A2CE and C1/C76F/D6C3), so they stay 00.
// The two bytes CF/EA8A ORs into the ground shadow's OAM attribute: CF/FBAE `LDA $2989 / AND #10 / ORA #20
// / STA $A5E3` (the OBJ priority) and CC/E37D `LDA #02 / STA $9F46` (palette 1). Not ported: CD/1B90's
// `EOR #08` that flips it to palette 5 inside an effect program.
```

Above `for (int seat = 0; seat < 3; seat++) {`:

```
// C1/FABE-FB03, after each seat's FD/AE52 copy of its sheet: `LDA $5E2D(,seat) / CMP #05 / BNE` -- Ayla's weapon is her
// level's: `LDA $5E3F / JSR C1/FDAE` (C1/C92A: level / 0x18) `CLC / ADC #44` / `STA $5E56` (+0x29), before C1/FC08
// derives the block from the weapon's record (its crit +0x45 among them). MEASURED, the rule's cartridge, playthrough
// leg 100 (12A): Ayla reaches level 0x18 at f81117; the next fight's boot (f82549) stages her weapon 45 (C1:FAEE) and
// crit 19 (C1:CF3B) from a sheet that still says 44 / 14, and its end writes them back (C1:B475, f86739). The port kept
// the sheet's weapon.
```

Above `for (int seat = 0; seat < 3; seat++) {`:

```
// (iii.b) The $1C48 equipped-weapon records (FD/AF04, battle_sfx_ops_inputs.md sec. 1.3): 3 entries of
// stride 5 over slots 0-2, per-slot base from FD/A80B (= kPcBlock). Byte +0 is `LDA $0029,X`, the block's
// equipped weapon id; `BEQ` at 3DAF18 leaves the record blank with no weapon; +2/+3 are the constants
// #80 / #01 (3DAF5F/3DAF64). $A4E7 indexes this. Not derived and not written: +4 (the 3DAF4D LSR loop's
// output).
```

Above `for (int seat = 0; seat < 3; seat++) s[(0x5E2Du + (unsigned)seat * 0x80u) + 0x1E] = 0;`:

```
// (v) C1/EA9D zeroes the status region at combat reset (battle_status_pipeline.md sec. 2/9): a battle
// starts without status. The block sources can carry stale bits in status byte +0x1E, which the C1/8660
// can't-act skip and the C1/DCAD wake would read as live sleep, so +0x1E is cleared here. EA9D also zeroes
// +0x1F..+0x26; the port leaves +0x1F to the source (no +0x1F status is modelled, and the heal_cure fixture
// presets a +0x1F bit the cure keeps) and keeps the immunity +0x22..+0x26 staged in (iv).
```

Above `#define CT_BATTLE_NAV_DELAY  6    // ticks before auto-repeat starts (~15 real frames)`:

```
// ---- The main loop's iteration: two frames (oracle_logical_frames.md sec. 4) ----
// One iteration of the battle main loop (C1/8120-8345) is the idle tick C1/106E, which waits twice (C1/109D and
// C1/10BD `JSR C1/007E`), then the tail (C1/812C JSL FD/ACFD, C1/8130 the dead-flag sweep, the end tests,
// C1/81CA's Wait gate, the timer pass C1/8231, the cursors C1/82A2, the handlers C1/8313) and the next head
// (C1/8120 INC $0027, C1/106E-109C). Under the timing rule (docs/DECISIONS.md) every iteration is two frames:
//   frame A  the NMI's upload service CF/E3F8 (`LDA $A013 / BNE / LDA $E5 / BEQ` -> CF/E477 INC $A4), then C1/109D's
//            wait returns: C1/10A4-10A9 the walk dispatch on $A4, C1/3714, C1/283D, C1/10BB STZ $E5
//   frame B  C1/10BD's wait returns: C1/10C4 INC $E5, C1/10C6 the $993A consumer, C1/3714, C1/283D, then the tail and
//            the next head, whose C1/109D wait ends the frame
// $E5 (s[0x00E5]) is 1 through wait 1, 0 through wait 2, and 0 from C1/4062 (the action's setup) to the next
// C1/10C4, so the first frame A after an action or the teardown INCs nothing. The head's frame (combat start,
// an action's end) is iterPh 0; the teardown, the death routine and the demo's C1/B967 call hold the clock.
// Menu-nav auto-repeat, in logic ticks (battle_hud addendum 2 sec. B). Not derived for the two-frame
// iteration: the menu's own cadence, C1/10C6's $993A consumer, is not ported.
```

Above `static int battleEnemyList(const uint8_t* s, int* list) {`:

```
// ---- Multi-enemy target-select nav (battle_scenario2.md T3) ----
// $960D is the cursor's own battle-object index (#$07), not the target. The selector is $9614, an index into
// the compacted list $99C0 that C1/20A9 -> C1/2045 rebuilds on every pass of the select
// (battle_target_nav_order.md sec. 5), not an enemy slot.
// C1/20A9 -> C1/2045, X = 3..0A: an enemy enters when present (`$96F5,X`), `$9FF7,X` bit 7 is clear,
// `$A0A8,X` is clear (group 04 skips that test) and `$A09B,X` is clear -- in combatant order into `$99C1,Y`;
// C1/27C5 shifts the list down because `$99C0` stayed FF (the caster `$960F`, a seat, never equals X here).
// Returns the count.
```

Above `void battleAtbRearm(uint8_t* s, int idx) {`:

```
// $B03A,X, the ATB's flag (array 12 of the thirteen at $AFB6, C1/B947): 0 = the timer is stopped (a dead or
// hidden combatant, C1/B2BB; a status, C1/B0C9), 1 = it runs, bit 7 = it ran out (C1/826F-8274), which the turn
// machinery reads (C1/82D0, C1/8511 `LDA $B03A,X / BMI`). Every reload re-arms it the same way: `STA $AFAB,X /
// .. / LDA $B03A,X / BEQ / LDA #01 / STA $B03A,X` (C1/BCEE, BE2D, BEAA, BF27), so a stopped timer stays stopped.
// The enemy's own turn writes the 1 outright (C1/84E4).
```

Above `void battleAtbLoad(uint8_t* s, int x) {`:

```
// The reload, `LDA $B158,X / STA $AFAB,X / JSR C1/BD6F`, the same at every reload the ROM makes (C1/84DE the
// enemy turn, C1/BCE8 the span end, C1/BDE9 / BE65 / BEE2 a PC's, C1/E658 a wake). C1/BD6F, Y = X * 0x80:
//   BD78-BD86  ($5E4D,Y | $5E52,Y) & 80 -> $AFAB >>= 1          block+0x20 | +0x25 bit 7: haste halves it
//   BD89-BD98  $5E4B,Y & 20 -> $AFAB <<= 1, a carry -> FF       block+0x1E bit 5: slow doubles it
//   BD9B-BDA1  0 -> 1
//   BDA4-BDAF  X < 3: $99DD,X = $9F22,X = $AFAB                  a PC's bar (an enemy's $9F22 is never written)
```

Above `static void battleQueueClear(uint8_t* s) {            // battle-start: every slot empty, no head cursor, count`:

```
// ---- PC ready queue, the ROM's fixed-slot model (battle_hud_render.md addendum 3 sec. C/F, addendum 4 sec. G;
// C1/0560 command builder, C1/1224 L/R handler). $A6D9[k], k = 0..2 = box slot k = seat k when enqueued, else
// 0xFF (box k shows iff $A6D9[k] != 0xFF). $A6DD = the head cursor (0..2), a direct index into that array:
// $95D5 = $A6D9[$A6DD], the current chooser. $A6DE = the pending-PC count. L/R cycles $A6DD (wrap 3, skip
// empty); dispatch or death clears the seat and advances the cursor. ----
// The boot's CC/E30B-E336 (A = FF): the three slots, `$A6DD` (no head cursor until C1/1B67 boxes the first seat), the
// strip's rebuild mark `$A6DF` and seat rotation `$A6E0` (C1/0C4E, C1/05BC). `$A6DE` is the boot wipe's 00 (CF/FB92).
```

Above `static void battleHdmaPreset(uint8_t* s, int idx) {`:

```
// ---- HUD strip band animator, CD/05B2 (battle_hud_band_anim.md) ----
// The strip irises open over 23 steps and shut over 23 more. One step changes the same three counts in each of
// the nine band tables at $7E:C867 (stride $2D, CD/053C's `CPX #$0195` loop):
//     DEC $C86A,X   the gap above  -1        -1 +2 -1 = 0, so the total span never changes:
//     $C86D,X += 2  the strip band +2          the band grows one line at the top and one at the
//     DEC $C870,X   the gap below  -1          bottom -- a centred iris
// The band's count runs 02, 04, ... up to $30 = 48 = CT_BHUD_H, so in strip rows the band is [23-s, 24+s] after
// s steps. The battle NMI calls it twice per frame (CD/08F5 and CD/08F8 `20 B2 05`), so 23 steps take 12 frames.
// The state is the ROM's own RAM, so CtBattleHudRender reads the band straight out of `mem`.
// ---- The battle's HDMA tables, in the ROM's own RAM (the NMI CD/09F1 + CD/0AEE point the eight channels at them) ----
//   ch0 $2107 x4 (indirect) $7E:C867   ch1 $210D x2.. $C894   ch2 $210F $C8C1   ch3 $2111 (BG3 scroll) $C8EE
//   ch4 $212C x4 (TM TS TMW TSW) $C91B   ch5 $2130 x4 (CGWSEL CGADSUB COLDATA SETINI) $C948   ch6 $2105 x2 $C975
//   ch7 $2126 x4 (the window positions) $C9A2 when `$7C & 1` is 0, else $C9CF   (CD/09F7-0AA8, CD/0AEE-0B12)
// CE/EE6E installs a preset: `ASL / TAX / LDA $CEF24E,X / TAX` gives the preset's base X2 into the CE:F58E word
// table, and nine `MVN $7E,$CE` of 0x1E bytes copy CE:[F58E+X2], [F590], [F592 -- or F5A0 when $2A21 bit 0], [F594],
// [F596], [F598], [F59A], [F59C], [F59E] into $C867, $C894, $C8C1, $C8EE, $C91B, $C948, $C975, $C9A2, $C9CF.
```

Above `static void battleHudBandRamps(uint8_t* s) {`:

```
// D1/F83D, JSL'd by the boot right after the preset (D1/F3FA): the HUD band's per-line COLDATA gradient, the blocks the
// presets' channel 5 points its band lines at (`python tools/romdis.py 11F83D 0xAE 1 0`). It clears $C02F..$C14E, then two
// ramps of one-line records -- `01 hi(a)` at $C030 and `81 hi(b)` at $C090, 24 of them, a = E8AB - 55k and b = E055 + 55k
// (COLDATA all three channels from 8 down to 0 and back), and 12 more at $C0F0 / $C120 with steps of AA -- and the ends.
// Note: the band's lines are not drawn by the effect compositor, but their COLDATA writes carry down the screen.
```

Above `static void battleHudChromeBase(uint8_t* s) {                    // C1/1C3A: 'LDA $D15800,X / STA $0B40,X', X `:

```
// ---- The strip's frame rows, $7E:0B40 (battle_hud_command_windows.md) ----
// In the strip's lines BG1 and BG3 read one tilemap (VRAM $7800, the HDMA block $BE9B = 78 78 78 78): BG3 the text rows
// 1..7 ($0CC0), BG1 the frame rows 16..21, whose WRAM image is $0B40 (6 rows x $40). The ROM writes the frames in two
// places: C1/1C3A (on every dequeue, C1/1C10; and CC/E4ED at the boot) copies the base $D1:5800 -- the enemy-name window
// and the party window -- and C1/081E -> C1/0929 lays each enqueued seat's command window $D1:59FC over it: seat s at cols
// 6s..6s+6, or only its last six cells at 6s+1..6s+6 when seat s-1 is enqueued too (so s-1 keeps its right edge).
// The battle writes $0B40 only where the ROM does (the strip's WRAM images, below: C1/1C3A, C1/0929, C1/0EA4, C1/1308,
// C1/1597).
```

Above `static int battleFightNmiOn(const CtBattleHost* h);`:

```
// The fight's V-IRQ, D1/FE97 (D1's NMI re-arms it every frame: D1/E792 `LDA #A1 / STA $4200`): `INC $7F`, the ack,
// `LDA #81 / STA $4200`, `STZ $420C` (no HDMA below its line), the H-blank wait D1/FEB8, `LDA #80 / STA $2100` (the
// picture's last lines are blanked), then
//     D1/FEC4  LDA $7C / AND #01 / BNE ->FED3
//     D1/FECA  (bank 7E) JSR D1/FE4C               an EVEN $7C: the preset service
//     D1/FED3  LDA $7E:CD02 / BNE / JSL FD/FFFD    an odd one: FD's service, not under the Start pause
// and `JSL D1/FE71`, `STZ $7F`, RTI. D1/FE4C whole: `LDA $CA21 / CMP $CA22 / BEQ ->FE59 / STA $CA22 / BRA ->FE5E`,
// `FE59 LDA $CA24 / BEQ RTS`, `FE5E LDA $CA25 / CLC / ADC $CA22 / CLC / ADC $CCEC / JSL CE:EE6E / STZ $CA24` -- a
// changed side or a pending request installs the preset. So an install waits for an even frame, and it is made at the
// bottom of the picture: the tables are on the screen from the NEXT frame (battlePresetKeepOld, CtBattlePictureTables).
// Measured on the rule's cartridge, the forest recipe (`$7C` equal on both sides in every row):
//   - the open's last step, the NMI's (CD/05C6), raises `$CA24` on row f242 with `$7C` = 43: not consumed; row f243
//     (`$7C` 44) has `$CA24` 00 and the settled tables (`$C8F5` 89BD), which are on picture f245 -- the open's last
//     ramp stands two pictures, f243 and f244;
//   - the "ran away" box: `$CCEC` 10 on row f851 with `$7C` = 2A4 and `$CA24` already 00 in that row -- raised and
//     consumed in one frame; the box's band is on picture f853.
// The port ran D1/FE4C at the head of every tick: a request always waited a frame (right by accident on an even
// frame, where the missing picture delay cancelled it) and an odd frame's install was on the screen a picture early.
```

Above `static int battleStatusScan2F97(CtBattleHost* h, int cmb) {`:

```
// C1/2F97's two stores: $A440 := the pose class, $A441,Y := the icon state (12FA6 LDA #FF / STA $A441,X first).
// C1/2F97, the status scan of one combatant ($94), whole (`python tools/romdis.py 012F97 200 1 0`). Both callers run all
// of it: a PC's visit in the walk (C1/2E28) and the action close's loop C1/305C (C1/3067), every present combatant.
//   2F99  $84 = $A09B,X ? 00 : 03 ; $A441,X = FF ; $A2 = CC/F8ED[2X] (the block) ; $80 = 0000
//   2FBD  doomed ($A119,X) or fallen ($5E4A,Y bit 7): $A0A8,X = 1, $968C,X = FF -- the byte the PC-side target lists
//         test (battlePcTargetList); C1/308C (battleIconDispatch) clears it on the next icon change
//   2FD3  the records CC/F77F (+0 the block offset, bit 7 the end; +1 the mask; +2 the icon state; +3 the class): the
//         first one whose bit is set -- record 0 also when $A119,X is -- gives $84 = the class (FF: 03, and with $A0A7
//         set the record is passed over) and, unless its icon state is negative, `$A441,Y = it / CMP $A44C,Y / BEQ /
//         LDA #FF / STA $968C,Y`: an icon that is not the latched one restarts the window. Nothing is compared when no
//         record holds ($A441 stays FF)
//   302C  no record: low HP ($5E2F,Y bit 0) without $A09B -> $A441,Y = 80, `LDA #12 / CMP $A44C,Y / BEQ` else (a PC:
//         `CPY #0003 / BCS`) $968C,Y = FF, and $A440 = 12 ($84 is not written)
//   3056  $A440 = $84
// MEASURED, the rule's cartridge, playthrough leg 119 f21445 (`$A013` = 1: the close of enemy tech 67, which left +1E
// bit 2 on the three PCs): `$A441-43` FF -> 04, `$968C-8E` 02 01 00 -> FF FF FF at C1:3024, `$A44C-4E` -> 04 at C1:309E.
// The port's close stored `$A440 / $A441` only, so the three windows went on from their old entries (f22045: 03 02 01
// for the cartridge's 00 00 00) and every PC pose after it came from another entry.
// Returns $A440.
```

Above `static void battleIconDispatch(CtBattleHost* h, int cmb) {`:

```
// C1/308C, per combatant: present ($96F5), and only when the icon state differs from the latch; then the latch,
// four clears, and the handler at C1/3216[state] (a negative state -- FF none, 8x -- dispatches as state 0):
//   0            C1/30B6  clears only                       6,7,11,12,13  C1/3185  clears + INC $A46D
//   1,2,10       C1/3191  arm group $10, period CC/F5FD     8             C1/31F4  arm $50, CC/F601
//   3            C1/30E1  arm $20, CC/F5FE, INC $A478; the seat's row in red since 2026-12-23 (battle_status_render.md)
//   4            C1/31B0  arm $30, CC/F5FF  (sleep)         9             C1/3163  arm $60, CC/F602
//   5            C1/31D2  arm $40, CC/F600                  14            C1/3141  arm $70, CC/F603
//   15           C1/419C  `BRL C1/4BC8` -- not an icon arm; a no-op here
// An arm is `INC $A48E,X / STZ $A499,X / LDA #FF / STA $A4DB,X / LDA #<grp> / STA $A4D0,X / LDA #01 / STA $A4BA,X /
// LDA CC/F5FD+k / STA $A4C5,X`: the cursor parks at $FF and the timer at 1, so the builder's next pass wraps the
// cursor to 0 and draws record 0.
```

Above `void battleOpen409C(CtBattleHost* h) {`:

```
// C1/4064-409C, the second frame of C1/4058: the three CF/FFFD-FFFF bytes (00 00 00 in the cartridge, so no $AE9B / $AE94
// override), then `LDA $AE94 / AND #40 / TAX / STX $A0B3` -- the script loader's choice of mask word (C1/4566 skips word 1's
// loads and C1/458F re-runs the loop over word 2 when it is set; C1/474E clears it) -- then CC/F102. X is 16-bit there
// (`P = nvMxdizc`), so the store also puts the accumulator's high byte in $A0B4, which nothing here reads. With
// $A0B3 = 40 a header such as CD/9751 (`90 C0 | 80 00 | 975F 97A9 97B2 97C3 97D4`) loads one track, not word 1's four.
```

Above `static unsigned battleHoldBtnMask(const CtBattleHost* h) {`:

```
// CF/E706-E73A, in the bank-CF frame-service pass (the same pass as the $A4 advance, CF/E470):
//     LDA $A013 / BNE ->E73B                              nothing during an action span
//     LDA $004218 / AND #30 / CMP #30 / BNE ->E732        L and R both held (the joypad auto-read, low byte)
//     REP #20 / INC $99CF / LDA $99CF / CMP #0078 / BCC ->E72D
//     LDA $2989 / AND #0080 / BNE ->E72D                  bit 7 = this fight cannot be fled
//     INC $99CD                                           16-bit: $99CD/$99CE, the flee trigger, +1 every frame past 120
//     E732: STZ $99D1 / STZ $99CF / STZ $99D0             released: the counter and the can't-flee latch
// The walk's window test C1/2E31 reads `$99CF | $99D0`: while the count is non-zero the PCs take window 0x2B (the
// run-away poses). In a fight that cannot be fled, the main loop's consumer clears the count every iteration; the
// count also stands still during an action ($A013).
// CT_HOLDBTN="mask@from:len,..." -- the field's headless button hook (a $00F2-layout mask, L = 0x20, R = 0x10),
// honoured here too because the headless battle runner (CtBattleRun) passes input = 0 and takes its buttons from
// env hooks inside the tick, like CT_BATTLE_SCRIPT. The window is counted in battle frames (h->frames).
```

Above `static void battleDemoAbortFrame(CtBattleHost* h, int live) {`:

```
// CF/E6D9-E705, the same frame-service pass, just ahead of the run-away counter -- the demo battle's button:
//     LDA $2989 / AND #20 / BEQ ->E706                    bit 5 = the attract's demo battle
//     LDA $004218 / ORA $004219 / BEQ ->E6EF              any bit of the auto-read pad (d-pad included)
//     LDA #01 / STA $A097                                 latched: one press is enough
//     E6EF: LDA $A097 / BEQ ->E706
//     LDA $BB00 / DEC A / STA $BB00 / BNE ->E706          the battle's INIDISP shadow walks down one step a frame
//     LDA #80 / STA $BB80 / JML C0:FF00                   at zero: reset (SEI / CLC / XCE / JML FD:C000 -> C0/000E)
// The pad is the auto-read's, so it is the host's controller of the frame before (h->joyAutoRead); headless,
// CT_HOLDBTN's mask in battle frames stands in for it, one frame late like the run-away counter's.
// `live`: the pass runs (from the band's arm on, as its CF/E5AD and CF/E73E: all three start the same frame on the
// cartridge, leg 85's fled fight f4869); the mask history follows every frame, as the auto-read does.
```

Above `unsigned maskNow = battleHoldBtnMask(h);`:

```
// $4218 is the auto-read joypad: the NMI that opens frame N latches the pad as it stood during frame N-1, so the
// service counts this frame what was held last frame. CF/E70B reads the register itself, as the demo button
// (CF/E6E0) does: h->joyAutoRead, the previous frame's word (on a route drive under CT_WS_BATTLE_LEAD the frame's
// own, which is the cartridge's previous one). CT_HOLDBTN (battle frames, headless) keeps its frame of history.
// The hold / release trace follows this frame's pad level; the count follows the register.
```

Above `#define ROM_STATUS_PALCYC_BASE 0x0CF754u   /* CC/F754[state]: the state's ramp offset into CE/0100 */`:

```
// CF/E7D7 (CF/E5A7, the same frame-service pass, just before the bracket's grey): the status colour cycle of the three
// seats. A status whose icon handler is a mark rather than an icon (C1/3185: states 6 Magic Wall, 7 Protect, C Haste,
// D Slow -- `INC $A46D,X`) has no OBJ over the head; instead, while $A46D,Y and not $A101, colours 1 and 12 of the seat's
// OBJ palette row ($993C,Y << 4: $2302/$2303 and $2318/$2319 of the live page) take the word CE/0100[CC/F754[state] +
// $A499,Y], and $A499,Y steps 2 a frame, wrapping at 7C: a 62-step ramp (Slow's is black -> white -> black), skipped on
// a frame the script lights the seat white ($993C = 08). The NMI uploads the page, so the picture follows.
// (The register the index is built in enters with a zero high byte.)
```

Above `#define ROM_BRACKET_OAM_TBL 0x0CF604u     /* CC:F604: 4 x [dx, dy, name, attribute] */`:

```
// C1/1115 (called by C1/1153 when a seat is choosing and no target is being picked, and again by C1/18AA): OAM
// entries 0-3 = CC:F604[k] = [dx, dy, name, attribute] at the chooser's live foot $1D0C/$1D23,$95D5, attribute
// (CC:F607[k] & F1) | $9F46, the high table $0900 = AA (four large sprites). C1/17DD then decides what entries 0-3
// carry: nobody choosing -> hidden (C1/1AFE: $0900 |= 55, Y = F0); a target being picked -> the hand (C1/1979);
// the tech list of a combo tech ($95DB = 1, $9EE3 >= 39, $9EE7 != FF) -> the partners' hands (C1/180F); the item
// list ($95DB = 2) draws its hand on BG3 (C1/18B0) and leaves the bracket.
```

Above `static void bsTechHead(CtBattleHost* h) {`:

```
// C1/0C83-0EB7, the Tech list's image (after C1/0EE1's grey attributes): $99E3 rebuilt (C1/0A88), its characters copied into
// $A6E1 keeping $A6E1's attributes, the MP window's column CC/FA95 (9 x 6) at column 21, each seat's MP (present) and the
// cost cells blank, the resolver C1/0D4D ($9EE3.. := the record under the cursor) with each paying seat's cost digits,
// the hand (C1/0EBA, then CC/FAE3[`$95DF,seat`] unless a target is being picked), the description, the post, and once per
// open (`$A86A`) the list's frames $D1:5A50.
```

Above `if (s[0xA6DD] != s[0xA6DF]) {`:

```
// C1/0C4E-0C5F: a head cursor that moved since the last rebuild (`$A6DD != $A6DF` -- an L/R, or the FE/FF marks of the
// enqueue C1/1B85, the confirm C1/1719, the dequeue C1/1BE8/1C0D and the cancels C1/1397/14E3) takes `$A6DF := $A6DD`,
// the frames' base C1/1C3A and the rebuild C1/0299, whose C1/0560 sets the chooser: so `$95D5` follows an L/R one pass
// late. Otherwise C1/05A7 refreshes one seat and C1/0872 redraws the hand when a key asked for it (`$A43F`, with a head
// cursor).
```

Above `static void battleTargetHandBuild(CtBattleHost* h) {`:

```
// C1/1979 past its `$9613` gate: the target hand in OAM entries 0-3 (disasm/notes/battle_multitarget_cursor.md secs. 2-3,
// 10-11). `$0900 |= 55` parks all four (C1/198A); a second lit actor (C1/19AC `LDA $A62E / BMI`) takes the multi arm C1/1A7B,
// whose sprite 0 is $A62D[0] and sprites 1-3 a page of $A62D starting at `$960B` (C1/1AA2-1AF8, 16-bit X):
//     LDY #0001 / STY $82 / LDA $960B / TAY / STY $80     sprite 1, the page's first entry
//     loop: (entry $A62D[$80] into sprite $82 unless FF) / INC $80 / LDA $80 / CMP #03 / BEQ / CMP #06 / BEQ
//           INC $82 / LDA $82 / CMP #04 / BNE loop
//     LDA $80 / CMP #06 / BNE / TDC / STA $960B             the next page: 3 after page 0, 0 after page 3
// (page 0 puts the primary in sprite 1 too -- the same cell twice); the single arm C1/19B4 shows sprite 0 alone, or nothing
// when $A62D[0] is FF. Only C1/1AF8 stores $960B; the battle's boot clears it with its page, and nothing else resets it --
// not the select's open C1/1F79, not the single arm -- so the page runs on across selects, once per menu pass (the $993A
// request, every 4th frame) that lights two or more. tools/target_hand_page_cmp.py compares it with the cartridge.
```

Above `if (s[0xA4EE]) {                                             // C1/1A53 LDA $A4EE / BEQ`:

```
// C1/1A53-1A76, the single arm's tail: a hand that has just been placed or moved (`$A4EE`, counted by the select's
// opens C1/12B3 / C1/1386 / C1/14D2 and its walk C1/15FF / C1/160E) in a one-hand list (`$960A`) moves the battle
// windows out of its way -- `LDA $EC / BNE ->1A6F / LDA $0701 / CMP #2D / BCS / INC $EC`: the strip at the top and
// the hand's OAM row above 2D, the strip goes to the bottom; `1A6F: LDA $0701 / CMP #9C / BCC / STZ $EC`: at the
// bottom and the hand at 9C or below, to the top. The NMI's CD/093A takes the new `$EC` (battleWindowSideFrame).
```

Above `static void battleMenuPassTail(CtBattleHost* h, const CtBattleOamEntry* b1115) {`:

```
// C1/17DD, after the key (C1/1153's own bracket write C1/1115 came before it -- `b1115`, NULL when C1/1153 took another arm).
// OAM entries 0-3 are one set of four sprites, the bracket's or the hand's, and the NMI ships whatever the pass left there:
//   C1/1153: `$95D5` bit 7 -> C1/179C (nothing); `$9609` -> C1/1561 (the select's key, no OAM); else C1/1115, the bracket,
//            `$0900 = AA` -- on the state before this pass's key;
//   C1/17DD: `$95D5` bit 7 -> C1/1AFE (all four parked); `$9609` -> C1/1979 (the hand; with `$9613` bit 7 C1/1AFB: entries
//            untouched); `$95DB` = 1 -> C1/17FE (the bracket again, C1/18AA, or the partners' hands); 2 -> C1/18B0 and
//            0 -> C1/1B14, neither of which writes an entry -- on the state after it.
// A select's cancel parks the four itself (C1/1577, battleTargetCancel). The confirm writes none and makes `$95D5` the next
// queued PC (C1/1725-1742): nobody queued -> C1/1AFE parks them; a PC waiting -> C1/17DD writes nothing (`$9609` 0, `$95DB`
// 0) and the hand stays a pass. Either way the bracket comes back on the next pass's C1/1115 (b1115 is NULL on the closing
// pass: C1/1153 took C1/1561). tools/target_hand_page_cmp.py ('Att, Marle queued') compares it with the cartridge.
```

Above `else if (s[0x9EE3] >= 0x39 && s[0x9EE7] != 0xFF) {`:

```
// C1/17FE-180D `LDA $9EE3 / CMP #39 / BCS` and `LDA $9EE7 / CMP #FF / BEQ`: the list's cursor is on a combo tech
// with its partners present -> C1/180F, the PARTNERS' HANDS. `$0900 |= 55`, Y = F0 on the four entries, name 00 and
// attribute 32 on entries 0-2; entry 0 on the chooser `$95D5`, entry 1 on `$9EE7 & 0F`, and entry 2 on `$9EE7 >> 4`
// (C1/011A) unless that nibble is F -- each at the target hand's own place, `$1D0C,X + $9708,X - 10` /
// `$1D23,X + $9713,X`, shown by `$0900 &= FE & FB` (and `& EF`). MEASURED on the rule's cartridge, playthrough leg
// 95 (Magus; Crono's Tech list): `$9EE3` 3A, `$9EE7` F2 on f11640 with `$0700..` 68 8F 00 32 / A0 8E 00 32 and
// `$0900` FA -- a hand on Crono (foot 78,9F) and one on seat 2 (B0,9E); `$9EE3` 42, `$9EE7` F1 on f11700 with the
// second hand at 2E 8E, seat 1 (3E,9E). The port left the entries empty: 267-274 px a picture, f11640-f11730.
```

Above `static uint8_t g_btMsg7F[0x201];`:

```
// CD/0027 -> CD/0310, the system message post (the menu-bank box, C2/0003, over table CC:3A09):
//     LDX $CD1D / BEQ / RTL                                a box teardown pending: refused
//     CMP $CD06 / BEQ ->D033F / STA $CD06                  the dedup latch (the same id twice is one box)
//     CMP #FF / BEQ ->D033F                                FF only resets the latch
//     LDX #3A09 / STX $020D / LDA #CC / STA $020F          the text table (16-bit X: $020D/$020E = $3A09)
//     JSR CD/025E                                         STA $020C (the id) / STZ $CCED / STZ $02A1 / $0212 / STZ $0214 /
//                                                         JSR CD/0239 (clears the box's tile buffer) / JSL C2/0003 (draws)
//     LDA #10 / STA $CCEC / INC $CA24 / LDA #01 / STA $CD05    the window band preset, the band request, the box tick armed
// The port's C2/0003 is the results-window renderer (battle_draw.c battleResultsRender) drawing the decoded string for $020C
// while $CCEC = $10.
// CD/025E, the post's common tail: `STA $020C / STZ $CCED / STZ $02A1 / $0210-12 := 7E:B400 / STZ $0214 / JSR CD/0239`
// (the box's tile buffer $B400-$B7FF cleared) / JSL C2/0003.
// C2/0003 and C2/0009 are the text engine itself (vwf.c), on the battle's WRAM: the glyphs go into the box's tile strip
// $7E:B400, which the window's BG3 rows show (tiles 100-11F and 130-14F, battleMsgWindowImage). The host keeps bank $7E
// alone; the one byte of bank $7F the engine reads here is $7F:0200, the item of the results line "Got 1x {1F}!" (C2/5B9B;
// FD/AD75 `STA $7F0200`), kept in g_btMsg7F.
```

Above `static void battleMsgWindowImageAt(uint8_t* b) {                 // b = the image's first byte ($7E:7FFD)`:

```
// The message window's tilemap rows, CC/E4FC-E563 (the boot, after C1/1C3A's copy of the strip's frames): a WRAM image
// of twelve rows at $7E:7FFD, the rows 24.. of the tilemap the band reads (VRAM $7800, the HDMA block $BE9B).
//   E4FC  `LDA #FF / STA $7FFD,X / LDA #29 / STA $7FFE,X`, X < $100      rows 0-3: the blank glyph tile 1FF, palette 2, priority
//   E50F  A = 00.., X = $40..$5F / A = 30.., X = $60..$7F               row 1: the strip's tiles 100-10F, 130-13F
//   E52B  A = 10.., X = $80..$9F / A = 40.., X = $A0..$BF               row 2: tiles 110-11F, 140-14F (the glyphs' lower halves)
//   E545  `LDA $D15D50,X / STA $80FD,X`, X < $C0                         rows 4-6: the window's frame
//   E554  `LDA #FF / STA $80FD,X / LDA #29 / STA $80FE,X`, X = $C0..$1FF  rows 7-11
// The frame's three rows are not in the data pack (D1:5D50, $C0 bytes); they are the field window's rows 0, 1 and 9 as
// C0/29F7 writes them (F0 (F1 F2)x15 F3 / F4 (FC FD 3FC 3FD)x7 FC FD F5 / F8 (F9 FA)x15 FB) without the priority bit,
// and are written here by that rule. The checks battle-message-window-* compare the image with the cartridge's bytes.
// The image is the boot's alone: once uploaded the fight takes its bytes for other work (C1/54A1 copies the arena's grid
// to $81FD and $7FFD during an action), and VRAM keeps the rows -- so the picture reads CtBattleMsgWindowRows, not WRAM.
```

Above `static int battleTypewriterHeld(const CtBattleHost* h, int opened) {`:

```
// The two frame services that carry a posted box, in the order the oracle's bytes show:
//   D1/E7EC-E80C (the HDMA band service): `LDA $CCED / BEQ / DEC $CCEB / BNE / LDA $CD1D / BEQ / #FF -> $CE17 /
//     STZ $CD1D / STZ $CCEC / STZ $CCED / INC $CA24` -- the dwell countdown, and the close when it hits 0.
//   CD/04DF-04FC (the battle frame service's box tick): while $CD05 != 0, `LDA #01 / STA $0213 / JSL C2/0009 /
//     LDA $0215 / STA $CD05`, and `JSR CD/01A5 / STA $CCEB / INC $CCED` arms the dwell from the message-speed
//     table ($CD019D[$2991 >> 3 & 7] = $A0 at the default).
// CD/04DF has two callers, and both are a wait's way back: CD/3E89, the tail of bank CD's own wait CD/3E7D (the sheet
// packets' CD/3E75, the effect load, the results), and CD/04DB, the end of the service CD/0009 that bank C1 calls after
// its wait C1/007E -- the main loop's C1/10A0 and C1/10C0, C1/10FA (after C1/40A0, 40B0, 40E1, 485B, 4864, 488D and
// 4943), C1/354D, 356D and 3689. A C1/007E that hands back to neither types nothing on the frame it returns in. Of an
// action's those are C1/405F (C1/4058 `INC $A0FD / JSL CC/F06B / JSR C1/007E`: the frame after `$A0FD` rises -- its
// only other writer is the main loop's C1/1073 `STZ` --, the one before C1/40A6's `INC $A013`), C1/4841 (after the sheets' eight packets: the
// rise + 9) and the close's C1/4116, C1/414B, C1/41B4 and C1/41B7 (from the frame after C1/40E4's service to `STZ
// $A013`); of the victory's, the three seat removals' C1/358E, C1/3596 and C1/359E (C1/3686's loop has C1/3689's
// service); and the module's exit CF/FBE5-FCE9 waits through its own CF/FCFB, which calls neither. Returns which (0: the
// step runs). disasm/notes/battle_message_window.md sec. 6; tools/battle_typewriter_cmp.py counts them on the cartridge.
```

Above `static int gTypeStepDue;`:

```
// ---- The step's place in the frame: before the menu pass, or after it ----
// CD/04DF comes back from a wait two ways (above), and the wait's menu pass is on the other side of it in each:
//   CD/3E75   `JSR CD/3E7D` (the NMI; its tail CD/3E89 `JSR CD/04DF`), then `JSL C1/0012` = C1/10E3   step, pass
//   C1/10C0   the main loop's frame B: `JSR C1/007E / JSL CD0009`, then C1/10C6's pass                 step, pass
//   C1/10FA   an action's loops, after their `JSR C1/007E`: `LDA $993A / BEQ ->11110 / STZ $993A / STZ $E5 / JSR
//             C1/1B67 / JSR C1/0C2D / JSR C1/1153 / JSR C1/17DD`, then 11110 `JSL CD0009 / RTS`         pass, step
// So a box the pass posts (C1/0E8D `LDA $A0DB / BPL / LDA $9EE3 / JSL CD0027`, a tech's description when the hand
// moves) gets its first character on the SAME frame in an action's loops, and on the next one everywhere else.
// MEASURED on the rule's cartridge, playthrough leg 59 (Heckran's cave, the Tech list open under an enemy's action):
// the hand moves and row f5982 has `$9EE3` 02 (C1:0DB8), `$CD06` 02 (CD:031E, the post) and `$CCED` 01 (CD:04FC, the
// step) together -- the trace of that frame is C1:10FA, C1:1B67, C1:0C2D, C1:0E8D, CD:0027, C1:1153, C1:17DD, CD:0009,
// CD:04DF, C1:007E -- where the frame before it is C1/4841's bare wait (no step) and f5980 the sheets' last CD/3E75
// (CD:3E89, CD:04DF, then C1:10E3). The port made the step first on every frame: its row f5982 had the post alone and
// the description was a character behind the cartridge's for as long as it was typed (27-50 px a picture).
// gTypeStepDue: this frame's step waits for the action loop's pass (battleTickBody, the `wasFrozen` branch).
```

Above `static int gTdSkipStep;        // this tick entered CD/0453 from the main loop: its service makes no step`:

```
// The step around the main loop's effect teardown. CD/0009 = CD/04AA: `JSR CD/3E44`, then CD/04B5-04C4 `JSR CD/0453` when a
// program is to be taken down, and only after it CD/04DB `JSR CD/04DF`. CD/0453 waits through CD/3E75, whose tail CD/3E89
// makes the step of every frame it comes back in. So the frame CD/0453 is ENTERED makes no step (its first wait comes
// before CD/04DB), and the frame its last wait returns in makes two: CD/3E89's, then CD/04DB's on the way out.
// MEASURED, the rule's cartridge, playthrough leg 65 (a description typed under a teardown): the trace of f43170 is
// C1:10A0, CD:04AA, CD:0453, CD:3E75, CD:3E7D -- no CD:04DF, `$CCED` stands at 02 -- and f43191's is CD:04DF, C1:10E3,
// CD:04DF, C1:007E, `$CCED` 09 -> 0B. The port stepped once on each: a glyph ahead for the first box, one behind after.
```

Above `static int gOpenStepF = -1;`:

```
// C1/4058's third frame: C1/40A0's bare wait returns into C1/40A3 `JSR C1/10FA` -- the menu pass on `$993A` (STZ $993A /
// STZ $E5), then C1/1110 `JSL CD0009` (the step, or CD/04C4's teardown entry) -- and only then C1/40A6 `INC $A013`. So a
// request raised over C1/405F / C1/40A0 is consumed on the frame `$A013` rises, before the INC, and a description the
// pass posts gets its first glyph on that frame. MEASURED on the rule's cartridge (hook rows, legs 65, 80, 100, 102, 109,
// 138: every action open behind a close is `C1/4116 -> C1/41BA + C1/405F -> C1/40A3 (C1:1102) + C1/40A6` on three
// frames; leg 138 f8868: C1:1102, CD:0027 A=32, CD:04DF, C1:40A6 in one stretch). gOpenStepF: the frame whose service
// leaves its step to this pass (C1/4058 ran two services ago); battleOpenPass40A3 is called at every C1/40A6 of the port.
```

Above `static void battleFleeConsumer(CtBattleHost* h) {`:

```
// C1/106E-1099, the main-loop head, right before the frame wait + the idle-walk dispatch (C1/109D-10A9):
//     LDA $A10E / BNE ->1109D                              the defeat teardown flag (C1/8148) -- this port ends there
//     STZ $A0FD                                            (the service's action-opened flag; not modelled)
//     LDA $99CF / ORA $99D0 / BEQ ->1109D                  no count: nothing
//     LDA $2989 / BPL ->1109D                              fleeable fight: the count stands (the service ends it)
//     STZ $99CF / STZ $99D0                                can't flee: the count is cleared every iteration
//     LDA $99D1 / BNE ->1109D / INC $99D1                  once per hold (the service zeroes $99D1 on release)
//     LDA #FF / JSL CD/0027 / LDA #75 / JSL CD/0027        reset the dedup, then "Can't run away" (CC:3A09[$75] -> CC:4386)
```

Above `static void battleVictoryTeardownFrame(CtBattleHost* h) {`:

```
// C1/356D's teardown as the frames it takes, one call per frame from the victory's frame V (victoryHold 1):
//   1358B-1359E  `STZ $A1 / JSR C1/1BAA / JSR C1/007E`, then `INC $A1 / JSR C1/1BAA / JSR C1/007E` twice: seat 0's removal
//                in V, seat 1's in V+1, seat 2's in V+2, each frame closed by C1/007E's wait;
//   135A1-135A6  in V+3: `$95D5 = FF`, `JSR C1/0C2D` (the strip repainted -- C1/0C4E's `$A6DD != $A6DF` takes the FE the
//                removals left), then C1/35A9's arm of the pose ladder (window +0x28 into $5DF1,Y) and the copier, whose
//                loop steps from V+4 (CtBattlePcLadderTick runs ahead of this call in the frame).
// C1/35A9's `LDA $2989 / AND #01 / BEQ` -- a fight with no celebration: with bit 0 the stager returns after C1/0C2D (35B0
// RTS), before the ladder's arm (35B1-35DD) and the 64-frame `$5DC9` hold (C1/3681-3693), and C1/818B goes on to C1/83BB's
// rewards and FD/AD17 at once. The writer is op D8's first operand (C0/3A91 -> $2989), e.g. the Day of Lavos's fights
// (`D8 91 E0`).
```

Above `{`:

```
// ---- Boot RNG block (battle_facing_engine.md session 9; C1/8040-80E6): two sampling-with-retry shuffles whose
// draws are the head of the $26 stream:
//   shuffle 1 (C1/8072, rand(0..$AEC7)): pool = [one entry per PC seat (seat index + 1, via the $AEFF -> $B1BE
//     indirection)] + [enemy entries 0x0B..0x04, all 8 slots, present or not]; picks (redrawn when consumed)
//     write $B163[k] = entry - 1, a combatant-space order ($AEC7 = PCs + 8 entries).
//   shuffle 2 (C1/80AD, rand(0..8)): pool = the per-slot enemy ids; $B23A cleared to FF, then picks of present
//     slots append $B23A[y] = slot until none remain (C1/80C6).
// The shuffled $B163 is the tie-break base for the later speed sort; firstActor above keeps the staged value.
```

Above `for (int x = 0; x < 8; x++) {`:

```
// C1/FD5E-FDA3, the last arithmetic of the setup (C1:8012 `JSR C1/FA8B`), and so what $2E holds when the first
// shuffle draw's C1/C92A reads it as its dividend's high word (see battleRngBase). Per enemy slot: $AE5D,X = 0;
// a present one ($AF02,X != FF) runs `STX $28 (id) / LDX #0007 / STX $2A / JSR C1/C90B` -- the reward record's
// offset id*7 -- and CC/5E05 (+5, the charm) != 0 sets bit 7, CC/5E04 (+4, the drop) != 0 ORs bit 6. The
// product of an 8-bit id and 7 has no high word, so every multiply leaves $2E = 0000, and nothing between here
// and C1/8072 multiplies or divides. The carry into C1/C90B is FD69's `CMP #FF` on an id < FF: clear.
```

Above `int atbMin = 0x100;`:

```
// The initial ATB, the ROM's normaliser FD/B8F8-B93A: `initial = $B158[i] - (MIN - 1)`, MIN the smallest $B158
// over the present, nonzero combatants, so the fastest starts one tick from ready and the others trail by their
// reload difference. The ROM's scan starts from slot 0's $B158 unconditionally (FD/B8FD, Y = 0), then over
// X = 1..0x0A keeps a candidate only if $B158,X < min, $B158,X != 0 and $AEFF,X != FF; FD/B923-B933 then subtracts
// (min-1) from every present, nonzero slot in place. $B158 is the reload (FD/B7EF..B85B, battleReload). Pinned by
// the check field-battle-atb-initial-load.
```

Above `for (int i = 0; i < 11; i++) {                          // MIN over present, nonzero $B158 (FD/B8FD scan)`:

```
// "Present" is the normaliser's own test, `$AEFF,X != FF` (FD/B90B / B923), for the PCs too: a seat the fight leaves
// out (its $AEFF = FF while the roster has it) keeps C1/FBDD's FF and never fills. MEASURED on the rule's cartridge,
// route leg 124 (the Blackbird's deck, f27191): `$AEFF` = FF FF 05 -- only seat 2 fights -- and `$AFAB` / `$AFAC` = FF
// from C1/FBE0 to the fight's end; the port loaded them 22 and the seat's turn order moved (an enemy's move 64 frames
// late, the swing 13 frames early, control back 14 early).
```

Above `static void battleItemTrace(CtBattleHost* h, const char* ev) {`:

```
// ---- Item-command trace (battle_item_slice.md; env CT_BATTLE_TRACE -> stderr), a line of its own: $95DB (submenu,
// 2), $95E5 (the global item cursor, sec. 2.3), $9609/$960D (target-select + group), $9F35 (item id at resolve),
// $9F36 (slot*5), the queue record $93EF/$93F4 (marker 0x40 + id), the filtered $1580 staging (5-byte records), the
// chosen slot's $1583 (consume count), $9877/$AE93 (anim selector / dispatch id), $A013 (freeze), seat 0's curHP
// $5E30 (the heal target), the item span and the staged heal delta. ----
```

Above `static int battleTechC82D(int group) {                                          // C1/C423-C437 / C1/C4E8-C506`:

```
// ---- The target-select confirm is an immediate commit (C1/1626-1735, battle_confirm_queue.md sec. C.2), on any
// frame, frozen or not. It does not animate: it closes target-select (DEC $9609), captures the target slot from
// $9614 at once (it may change once $95D5 advances), dequeues the confirming PC ($A6D9[atk] = FF, C1/1727) and
// advances $95D5 (C1/1732/1735), so the next chooser's command box opens during the current freeze; that chooser's
// cursor goes back to Att and {atk, slot} goes onto the schedule FIFO. battleDispatchScheduled runs the dispatch
// when the engine is free. ----
// ============================================================================
// The demo battle's turn -- $2989 bit 5 (sequence_table.md 9.28). A PC whose turn comes up in such a fight never
// reaches the menu enqueue C1/8562: C1/8555 `LDA $2989 / BIT #20 / BEQ` takes C1/B70E + C1/B725 instead, which load
// a ready-made command block for all three seats, and the same pass consumes it as it consumes a menu confirm
// (C1/8592 -> C1/B967).
// ============================================================================
// C1/C830-C8F6 for a PC actor ($B18B < 3): no enemy present -> $AF23 = 1 (C8F1); a target combatant $B2AE that
// is present -> keep it (C84E-C858); else `LDA $2989 / BIT #20` picks the first present combatant from index 3
// up (C883-C89B, the demo's deterministic arm) or a random 3..$0A with `LDX #0003 / LDA #0B / JSR C1/AF22`
// until one is present (C861-C876). Returns the combatant, or -1 for $AF23 = 1.
```

Above `static void battleSelectOneHand(uint8_t* s) {`:

```
// The radius around a party member, the select's side (C1/1F79 -> C1/1FF8[grp & 7F]): [11] = C1/224B `STZ $9604 / LDA
// $960F / STA $9605 / LDA #10 / STA $9607 / JSR C1/2701 / JMP C1/27E8` -- every enemy around the chooser ($960F = $95D5,
// C1/1F7D); [13] / [14] = C1/22A4 around the seat holding char 03 (`$2980,X = 03`), radius^2 10 (14: 19); [1B] = C1/22D3
// around the seat holding char 06, 19 (no such seat: RTS, the lists stay FF). C1/27E8 `$960C = 80` (no cursor: C1/15F4
// takes no Up / Down) and `$A62D := $99C0`. C1/1FCC-1FD9: no entry in $A62D -> `$9613 = FF`, which vetoes the open
// (C1/137C: `STZ $9614`, the list stays) and cancels a held select (C1/1564 -> C1/1577). The confirm's record takes
// `$93F1 := $A62D[0]` (C1/1703), the target C1/BB85 puts in $B2AE. Returns the count.
// C1/1F80 `STZ $9613`, then C1/1FCC-1FD9 after the group handler: no entry of `$A62D[0..0A]` lit -> `$9613 = FF`.
// ...and `$960A`, the one-hand flag the hand's side check reads (C1/1A5B): C1/1F86 `STZ $960A` at the pass's head, then
// the group's handler (C1/1FF8[$960D & 7F], 21 and up -> 20) -- `INC $960A` in the lists one hand walks: C1/203A ([00]
// and the table's default; C1/2042), C1/20E0 [03], C1/2136 / C1/2163 [05] [06] (C1/213A), C1/20A9 [07] (C1/20B1); and
// `STZ $960A` again in the handlers that build a set from C1/20A9's list ([0B] C1/216C, [0D] C1/21B2, [0C] C1/2206,
// [12] [1A] C1/2262, [0F] C1/22F8). No other handler counts it ([01] [04] C1/209A, [02] C1/20D6, [08] [0A] C1/20B6,
// [09] C1/20C6, [11] C1/224B, [13] [14] C1/22A4, [18] C1/2329, [1B] C1/22D3).
```

Above `static int battlePcTargetList(const uint8_t* s, int grp, int caster, int* out) {`:

```
// The PC-side target list (C1/1F79 -> C1/1FF8[grp & 7F], battle_target_select_pc_side.md sec. 0):
//   00/80 C1/203A, 01/81 C1/209A (04 too, without the $A0A8 test): a seat is eligible when present ($96F5), $9FF7 bit 7
//         clear, $A0A8 clear (the status scan's fallen/doomed mark) and $A09B clear; the caster ($960F = $95D5) first,
//         then the other eligible seats in seat order (C1/27C5 compacts).
//   03    C1/20E0: the fallen seats -- present, $A09B clear, +0x1D bit 7 set -- in seat order, no caster-first.
// Returns the count; the cursor $9614 indexes it.
```

## src/core/battle/battle.c (rc_battle_2.py)

Above `static void battleTargetCancel(CtBattleHost* h) {`:

```
// The PC-side select's tick (C1/1561 -> C1/1F79 again, C1/1564, C1/15F4-1786): the list is rebuilt from live RAM, an
// empty list or one that shrank under the cursor cancels silently (C1/1577: $9609 = 0, the submenu stays), a single
// group moves the index with Right/Down (+1) or Left/Up (-1), wrapping; an all-targets group has no cursor. Leaves the
// chosen seat in h->itemTgtSel. Returns 0 when it cancelled.
// C1/1577-158C, the target select's cancel tail (B at C1/156E; the emptied list at C1/1569): `STZ $9614 / $960E`,
// `DEC $9609`, and a stashed submenu comes back -- `$95DB := $A86B - 1`, `STZ $A09A / $A86B` (C1/1580-158C).
// The strip's part (C1/158F-15CD): the stashed list's window comes back -- the item list's frames $D1:5BD0, `$9920 := FF`
// and `INC $99E2` (C1/1595-15A9), or for the Tech list `STZ $A869 / INC $A86A` (C1/15AE-15B1, the next head) -- and back on
// the command row `INC $A43F` (C1/15C8-15CD: the next head draws the hand).
// C1/1577, the select's close by B (C1/156E) or by the veto of an empty set (C1/1564-156C): ... and C1/15D0-15E3
// `$0900 |= 55 / Y := F0` parks OAM entries 0-3 itself -- the hand goes on this pass's NMI, whatever C1/17DD does next (it
// writes nothing on the command row and the item list, C1/1B14 / C1/18B0; the bracket comes back on the next pass's
// C1/1115). tools/target_hand_page_cmp.py ('Att, cancelled') compares it with the cartridge.
```

Above `{ int g = s[0x960D] & 0x7F; if (g == 0x01 || g == 0x04) s[0x960C] = 0x80; }`:

```
// ...and the every-PC handler sets it again: C1/209A (groups 01 and 04) `LDX #0003 / STX $80 / LDX #0000 / LDA #80 / STA
// $960C / BRA C1/2045` -- no cursor to move, so C1/15F4 `LDA $960C / BMI` skips the navigation and its blip (C1/1602 /
// C1/1611). MEASURED on the rule's cartridge, route leg 122 (the Golem Twins, an item on the whole party, `$960D` = 81):
// `$960C` = 80 through the select, and the Down of f3369 (`$EF` = 04, the pass of f3371) posts nothing; the port kept
// 00 and blipped.
```

Above `#define ROM_TECH_TARGET_TBL 0x0C1ACBu   /* CC:1ACB[id*2] = group, [id*2+1] = flags (& 3F) */`:

```
// ---- Tech command (disasm/notes/battle_tech_slice.md) ----
// A tech's target group ($9EE4 -> $960D at confirm) and base flags ($9EE5, bit 7 = grey) come from CC:1ACB, two
// bytes per tech (0x75 techs). C1/C990 doubles the id, then C1/C9BC `LDA $CC1ACC,X / AND #3F` and C1/C9C9
// `LDA $CC1ACB,X` fill the menu record [id, group, flags, ...] at $9EE3.
// Not ported: C1/C264 reads CC:1BB5[id] & 7F instead when the actor record's bit 6 is set.
// Groups battleBuildHitSet does not know stay single-target.
```

Above `static int battleBuildHitSet(CtBattleHost* h, int group, int primary, int* out, int cap) {`:

```
// The hit set of a dispatched action from its target group and primary victim (battle_multitarget.md sec. 2, 4b).
// Single-target groups -> {primary}. Groups 0x12 (Cyclone) / 0x1A -> the radius set (C1/225F -> C1/2701): the primary
// plus every alive enemy whose squared distance from it is <= $9607 (0x09, or 0x19 for 0x1A). Positions are
// $1D0C,X / $1D23,X (mvLiveX/Y) >> 4 (C1/011A); the per-axis square is CC/FB6F[|d|], index 0..15. The loop skips the
// primary (C1/274D), which C1/27C0 puts first; the rest follow in slot order. Returns the count (>= 1, <= cap).
```

Above `if ((group == 0x0B || group == 0x0C) && primary >= 3 && primary < 11 && s[0x95D5] < 3 && cap > 0) {`:

```
// Band groups 0B (Slash, C1/2169) and 0C (Flame Toss, C1/2203): a single-enemy cursor (C1/20A9 + C1/1B55 / C1/27FA on
// the pad), then `STZ $9604 / LDA $960F / STA $9605` (the caster), $9606 = the cursor's $99C0[$9614], $9607 = 02, $9608 =
// 00 (0B) / 01 (0C), JSR C1/25A3 and C1/27E8 (`$960C = 80`, $99C0 -> $A62D): the hand lights every enemy in the band.
// The cursor's renderer calls this every frame, so the band's bytes are put back; the dispatch's own area pass
// (C1/C586, battleAreaC586) is the one that stages them.
```

Above `int CtBattleTargetHandSet(CtBattleHost* h, const uint8_t* mem, int* set, int cap) {`:

```
// The target hand's actors, C1/1979's `$A62D` (battle_multitarget_cursor.md sec. 2), shared by the menu pass's rebuild
// (battleMenuPassTail) and the renderer (fight_figures.c battleTargetCursorRender).
//   PC-side group (C1/1FF8[grp & 7F] = 00/01/03/04; bit 7 only picks the starting side): no side test; the hand sits
//   on the actors the group handler published in $A62D (battlePcTargetPublish: C1/203A, C1/209A, Revive's C1/20E0).
//   Radius around a party member (C1/224B / C1/22A4 / C1/22D3 -> C1/27E8): the select published the whole set.
//   Any other group: the whole hit set when the handler set `$960C = 80` (C1/207E), else the cursor's entry
//   (C1/208D) -- CtBattleHitSet around the cursor's slot `$9614`; an empty slot draws nothing.
```

Above `#define ROM_ENEMY_GFXREC 0x24F604u   /* E4/F604 + id*10 (flat file offset) */`:

```
// The per-actor cursor offset $9708,cmb / $9713,cmb (battle_multitarget_cursor.md sec. 1). The hand's origin is
// OAM.x = ($1D0C,A + $9708,A - 0x10) & 0xFF, OAM.y = ($1D23,A + $9713,A) & 0xFF (C1/19C0-19D4 single, C1/1ABA-1ACE
// multi). PCs (cmb 0..2) load (0x00, 0xF0) at CC/E3C7 / CC/E3CA; an enemy loads bytes +1/+2 of its 10-byte graphics
// record E4/F604 + id*10 (CC/EBB0 / CC/EBB7; the slot-indexed $970B/$9716 alias $9708/$9713 at cmb = slot+3).
// Returns 0 if the ROM record is unavailable (the caller draws nothing).
```

Above `#define ROM_TECH_LISTBASE 0x0CF38Cu   /* CC/F38C[seat] = 00 14 28 */`:

```
// ---- Tech records, list and menu: singles, duals, the triple (disasm/notes/battle_dual_triple_techs.md) ----
// The ROM builds every seat's records once at the battle's boot (C1/FB5D) and the display lists from them (CC/E755);
// the menu only moves a cursor over a seat's list, greys the three visible rows and copies the record under the
// cursor into $9EE3-9.
// Record areas FD/A84F = $1A80 / $1B0C / $1B98 (0x8C bytes = 20 slots x 7, CC/F395 = 0000 008C 0118): slots 0-7 the
// singles by position (tech FD/A89D[char] + k), 10-15 the duals packed (at most 6), 18 the triple (only one).
// Bytes: +0 id, +1 group CC/1ACB[id*2], +2 flags CC/1ACC[id*2] & 3F (bit 7 = grey, set by the grey pass), +3/+5/+6
// the MP seat 0/1/2 pays (FF = nothing), +4 the partner byte (FF single, F0|seat dual, (seatA<<4)|seatB triple).
// Lists: $94D0 / $9551 at CC/F38C[seat] = 00/14/28 (20 each), FC / FD the "Double/Triple Technique" headers,
// $A02A[seat] the entry count up to the first FF (headers included, 0x14 at most).
```

Above `for (int y = 0, x = 0; y < 3; y++, x += 5) {`:

```
// CE941-CE978 (Y = 0..2, X += 5), for every seat, present or not: $1D0C,Y = $96A4,X << 4 + $96A6,X and $1D23,Y =
// $96A5,X << 4 + $96A7,X (CE944-CE95D), $1D7F,Y := 0F (CE960), $A4DC,Y := $96A8,X (CE965), $96DB,Y := 0 (CE96B).
// Note: the bytes in $1D0C..$1D7F are not written here. They sit in the field's page $0920-$1DFF, which the ROM
// parks at $7F:2000 (C0/0918) during the battle, but the port's field still renders from the live $7E ($1D0C is its
// camera box). The port keeps a combatant's $1D0C/$1D23 in h->mvLiveX/Y; battleMoveInit stages every seat there
// (an absent seat's formation point included, which program op AF reads).
```

Above `static void battleTechGreyPass(CtBattleHost* h, int seat, int* rowGrey, int strip) {`:

```
// C1/0EE1 -- the grey pass over the chooser's three visible rows: a header FC is grey with fewer than 2 in the queue
// ($A6DE), FD with fewer than 3; a tech row is grey when a seat's MP is short of its byte (+3/+5/+6 against
// $5E34/$5EB4/$5F34, 16-bit), a partner nibble of +4 is unavailable (C1/103E), the chooser is tech-locked
// ($A0D1), or it is Grand Dream (74) and `$1C48[$A0FF] != 42`. Grey sets the record's +2 bit 7 (C1:100B), a clear
// row clears it (C1:0FFB); `$A099 = 1` after the three rows (C1:103D). Returns the rows' greys in *rowGrey (the HUD's
// palettes: 0x2D grey, 0x29 white). With `strip` (the pass head's run, C1/0C40) each row's attribute `$94` also goes into
// the list's image: 18 cells from column 3 on both of its rows, $A6E2 + CC/F39B[r] and $A722 + CC/F39B[r] (C1/100F-1029).
```

Above `static int battleEnemyGroupStep(const uint8_t* s, uint8_t ef, const char** site) {`:

```
// The enemy side of C1/1F79, the target select's group handler (disasm/notes/battle_target_nav_order.md sec. 2). It runs
// at the select's open (C1/12B0 Att, C1/1369 tech) and first on every pass (C1/1561), before B, A or the plain walk:
// `$960C = 0`, $99C0 / $A62D FF-filled, then C1/1FF8[$960D & 7F] (clamped 20). Groups 0B/0C/0D read their own pad
// (both directions -> the next entry, C1/27FA); 12/1A/0F walk next on Up|Right and previous on Down|Left (C1/2814).
// With `$960C = 80` C1/15F4 skips the pass's own walk. `$9614` indexes the list (battleEnemyList), not an enemy slot.
// No entry lit (C1/1FCC-1FD9) -> `$9613 = FF`, which vetoes a tech's open (C1/137C) and cancels a held select at its
// next pass (C1/1564 -> C1/1569 `STZ $9614`, C1/1577).
```

Above `static void battleTechSubmenu(CtBattleHost* h, int cur, int aE, int bE, int upE, int dnE, int lE, int rE, int `:

```
// The Tech submenu (battle_tech_slice.md sec. 2.3-2.6), shared by step F (tick edges) and the frozen menu pass (raw
// edges), like battleNav. `cur` = the choosing seat. While the list is up ($9609 == 0): nav skips the cap, A
// confirms (a greyed row blocks, sec. 2.4/2.5) and opens target select with the tech's group ($960D = $9EE4), B goes
// back to the command row. In target select ($9609 == 1): nav enemies, A commits (battleCommitPcAction carries the
// tech id and closes the submenu, sec. 2.6), B goes back to the list.
```

Above `static void battleItemBuildList(CtBattleHost* h) {`:

```
// ---- Item command (disasm/notes/battle_item_slice.md) ----
// The item staging, the Item submenu, the resolver and the count != 0 confirm gate. An item goes through the same
// confirm/dispatch split (battleCommitPcAction / battleDispatchScheduled) as an attack or a tech, with queue marker
// 0x40 (0x80 attack, 0x20 tech). Only the span (166f) is pinned per item (as the CT_SPAN_* copyFreeze spans are).
// Builds the battle item staging $1580 at battle entry (C1/CDFF-CE35 with FD/AF80 and FD/B01C; sec. 2.0). Runs once;
// the confirm's DEC $1583 changes this copy. C1/CDFF clears $1580..$1A7F (256 five-byte records), then C1/CE14 walks
// the 256 inventory slots ($2400,X / $2500,X): an empty slot gives an empty record (FD/B01C); a battle consumable
// (id >= BC, CC/0ABC[sub*3] bit 7) gives [id, CC/1BB5[sub] group, CC/0ABC[sub*3] & 7F kind, count, 0]; any other item
// takes no record (FD/B02B). So the list keeps the inventory's gaps and order.
```

Above `static void battleItemSubmenu(CtBattleHost* h, int cur, int aE, int bE, int upE, int dnE, int lE, int rE) {`:

```
// The Item submenu (battle_item_slice.md sec. 2.2-2.5), shared by step F and the frozen menu pass, like
// battleTechSubmenu. `cur` = the choosing seat. While the list is up ($9609 == 0): the cursor is the global $95E5
// (not per seat, sec. 2.3); A confirms an item with count != 0 (items have no grey rule, sec. 2.4), setting $9F35 (id),
// $960D (group $1581) and $9F36 (slot*5) and opening target select; B goes back to the command row. In target select
// ($9609 == 1): A commits (battleCommitPcAction consumes and queues), B goes back to the list.
```

Above `static int battleBootIntro(const CtBattleHost* h);`:

```
// ---- Pad latch and menu pass (disasm/notes/battle_menu_pass.md) ----
// The NMI, every frame: C2/84D2 decodes the held word $F8, then CD/0340 (battlePadLatch) ORs the new presses -- or,
// once the auto-repeat delay $CC9B runs out, the whole held word -- into $EE/$EF. The menu pass, every fourth frame
// ($993A, battleRebuildReqFrame): C1/1153's handlers take one key per pass by a fixed priority (battleMenuPassKey)
// and all leave through C1/179C `STZ $EE / STZ $EF`. So a press acts at the first pass after its NMI, once.
// The word C2/84D2 reads is the previous frame's auto-read (h->joyAutoRead, also read by the run-away counter).
// Headless: CT_BATTLE_SCRIPT's button and CT_HOLDBTN's mask of the previous frame ($00F2 layout: bits 7-4 = A X L R =
// the word's bits 7-4, bits 3-0 = B Y Select Start = its bits 15-12).
```

Above `battleTechOpen(h, cur);`:

```
// C1/12C3-12E7 and no more: `$9EE7` = FF, `STZ $A09A / STZ $A099`, C1/0A88, C1/0AD3, `$9615` = `$95DB` = 1, `STZ
// $A869 / INC $A86A`. The grey pass C1/0EE1 and the resolver C1/0D4D are the NEXT pass head's (C1/0C40 / C1/0C83),
// one `$993A` rebuild later: this pass's C1/17DD still reads the record the list held before (`$9EE7` FF: no
// partner's hand), and the hands of a combo's row come up with the list's image. MEASURED, the rule's cartridge:
// playthrough leg 115 f4500-f4503 (the Comb row opened on Dalton's Golem).
```

Above `static void battleMenuPass(CtBattleHost* h, int masha, const char* pass) {`:

```
// One pass: C1/0C2D (the tech list's grey pass, resolver and description), C1/1153 (the key), C1/17DD (the bracket and
// the target's name box). CT_BATTLE_MASHA, the headless masher, holds A for every idle pass that has a chooser.
// The waits' passes (C1/10E3 from CD/3E78's `JSL C1/0012`, C1/10FA in the action loops; pass "frozen" here) also
// `STZ $E5` after their `STZ $993A` (C1/10E8-10EB, C1/10FF-1102), which stops the NMI's `$A4` cycle (CF/E3FD) until
// the idle loop's next INC.
```

Above `int battleMul16(uint8_t* s, int c) {`:

```
// The physical to-hit roll (disasm/notes/battle_miss_evade.md sec. 1): the D306 executor's D174 -> DE9E -> DEF0 ->
// DC64 chain. hit = attacker block[$AEE9] (0x3A for a physical weapon), evade = target block[$AEEA] (0x3B). hit >= evade
// clamps to 99/100, a sure hit; else hitPct = hit*100/evade, and a miss when hitPct < rand(0..99) (C1/DC99).
// The roll is drawn on the main $26 stream every time, the clamped case included (C1/DC92). This is not the
// post-damage status roll C1/E9D5 (battle_crit.md sec. H), which is gated on $AE4D bit 1.
// ---- Software multiply and divide (C1/C90B, C1/C92A) ----
// Ported as routines, not C arithmetic: they leave five direct-page words changed and C1/DC64 chains them (the
// multiply's high word in $2E is the divide's middle word). Operands in $28/$2A, result in $2C. Traces:
// disasm/notes/battle_miss_evade.md, "The software multiply and divide".
// C1/C90B, 16-step shift-add multiply, $28 x $2A -> $2C (low) / $2E (high).
// Note: it destroys $2A (the accumulator's carries rotate in behind the multiplier), and the first `ROR $2A` shifts in
// the caller's carry; that never changes the product, only $2A. Returns the carry out.
```

Above `static void battleStageBase(uint8_t* s, int idx, int dst) {`:

```
// C1/E9A8 / C1/E9C5, the staged block bases: `$2A = index, $28 = 80, JSR C1/C90B`, the product stored in $B1F4
// (attacker) / $B1F6 (target), so a base is index * 0x80 and `$5E2D + base` is battleBlock(idx).
// Not ported: E9B8's lookup of the target in `$AD8E[$AD8D - 1]` (the list is not maintained live,
// battle_enemy_move_target.md I.4); the caller passes the index it has. Both bases are staged where C1/D174 reads
// them, not at the ROM's earlier points; the values agree there. disasm/notes/battle_miss_evade.md has the traces.
```

Above `static int battleHitScale(uint8_t* s, int v, int n) {`:

```
// C1/DE9E and C1/DEF0 -- the status terms of the physical hit roll, between C1/D174 and C1/DC64, on $16 (hit) and $18
// (evade) through the engine's multiply and divide. DE9E scales hit for the attacker's blind/chaos or poison; DEF0
// scales evade for the target's buffs and ailments, then DFD3's level term stores FF only on a carry. Each
// `x * n / 20 + 1` is C1/C90B then C1/C92A by 0x14, the divide entered with the multiply's carry.
// Full case list: disasm/notes/battle_miss_evade.md, "The status terms of the hit roll".
```

Above `static void battleStageAtkHeader(CtBattleHost* h, int atk) {`:

```
// ---- The 12-byte attack header ($AEE6..$AEF1) and the $AE4D it feeds ----
// The ROM stages a 12-byte record per action; every later stage reads it from WRAM. Two stagers, a plain 12-byte copy
// from different tables: C1/D5EF from CC/213F (the PC record), C1/D945 from CC/89C6 (the enemy record). C1/EB0E then
// mirrors byte +7 into the executor's flag (`LDA $AEED / STA $AE4D`), and the PC path ORs in the action's own flag byte
// (C1/D629 `ORA $B2CA`). Bytes used here: +3 the attacker stat offset (hit), +4 the target stat offset (evade),
// +7 the executor flag ($AE4D), +9 the attack power.
```

Above `tbl = ROM_PC_ATK_REC;`:

```
// C1/D523 on the PC's action CC/2583[charId] (techs 75-7B): `$B2C3 = $B18C * 11`, `$B2C7 = $B2C9 = $B2CA = 0`,
// record+1 bits 40 / 20 -> $B2CA |= 20 / 10 (D584-D5B0), then the first effect: the header CC/213F[record+5]
// (D5C0-D5FB; 3A / 3B / 39 by the character, battlePcAtkRecord), $B2CC = record+8 (D612-D623 -- 01 for all seven:
// CC:2A05[01] = `00 00 02`, the critical, C1/ED89), C1/EB0E and `$AE4D |= $B2CA` (D626-D62F), $B18E = record+2 |
// the seat, $B18F = the action, $B190 = record+3, $B191 = 0 (D691-D6AB).
```

Above `s[0xAE4D] = 0; s[0xAE4E] = 0;`:

```
// C1/8E03-8E15: `STA $AE4D / STA $AE4E` with A = 0, then `LDA $AEE3 / CMP #02`: 2 -> C1/D7C4 (CC/6FCA ->
// CC/7AC9, an enemy tech -- the Naga-ette's kiss, GATO's song), else C1/D8D1 (CC/88CA -> CC/89C6). The two are
// the same routine over their own tables (battle_status_pipeline.md S7.2):
//   D7CD-D7DD  $B2C3 = $B18C * 11            D7E0-D7E9  $B2C7 = $B2C9 = $B2CA = $AD9B = 0
//   D7EC-D7F9  record+0 & 40 -> $B2CA = 40   D816-D821  $B2C8 = record[4 + $B2C7]; FF -> no effect (JMP D8AA)
//   D838-D844  the 12-byte header -> $AEE6   D853-D857  $B2CC = record[7 + $B2C7]
//   D85A       C1/EB0E                       D85D-D871  $B2CA & C0 -> $AE4D |= 20 (cannot miss), $B2CA &= 7F
// and after the effect D8AA-D8AD step $B2C7 / $B2C9 to the next id. Not ported: a second id (a second effect);
// CT_BATTLE_TRACE reports one.
// $B18C: op 02's turn stores the tech (C1/9A4C-9A55 `STA $0E / STA $AEE4 / STA $B18C`); op 01's is 0, or the
// attacker's block+0x1B when its operand1 is 1 (C1/99BE).
```

Above `static int battleFormulaWake(CtBattleHost* h, int tgt) {`:

```
// ---- Formula stages every damage formula shares ----
// C1/E0F5's ladder: types 0/1/2/4/5/6 open with C1/E63B, all nine end in `JMP C1/E575`, then C1/D332 JSR C1/E65F and
// C1/D335 JSR C1/DCAD.
// C1/E63B -- a sleep-class target wakes: `LDX $B1F6 / LDA $5E4B,X / BIT #06 / BEQ`, else `AND #F9 / STA`, its run flag
// `$B03A,X = 1` and the reload (`LDA $B158,X / STA $AFAB,X / JSR C1/BD6F`). Returns the +0x1E it found.
```

Above `static unsigned battleE575(CtBattleHost* h, int atk, unsigned v) {`:

```
// C1/E575 -- the attacker's multipliers on $2C (the formula's base; the bonus $B2BE is added later, by DCAD):
//   E578-E58F  (+0x21 | +0x26) & 80 -> $2C += $2C >> 1, and straight to E632
//   E592-E5B4  else & 08 -> $2C / 2 * 3     E5B6-E5D5  else & 02 -> $2C / 4 * 5
//   E5D8-E5F7  +0x1E & 40 -> $2C * 8 / 10   E5FA-E619  +0x1E & 20 (SLOW) -> $2C * 8 / 10   E61C-E62F  +0x1E & 04 -> $2C / 4
// (C1/C90B / C1/C92A: 16-bit products and quotients.)
// C1/C90B leaves the 32-bit product in $2C/$2E and C1/C92A divides the 32-bit $2E:$28, so the two `* 8 / 10` divide the
// whole product. Note: the `/ 2 * 3`, `/ 4 * 5` and `/ 4` divide `$2E:$28` with the $2E the previous helper call left
// (after a C92A, that call's entry carry << 15). Not ported: that $2E is taken as 0 here (CT_BATTLE_TRACE reports it).
```

Above `static unsigned battleDefenceE65Fx(const uint8_t* s, int tgt, int defsel) {`:

```
// ...and the rest of C1/E65F, which the tech path runs whole: the target's status scales it (E6A9 `$0E = +0x1E`):
// bits 82 -> x16/20 and straight to E741 (E6B1-E6D3); else 40, then 05, then 20 -> x18/20 each (E6D5-E73F). Each
// scaling multiplies the defence's low byte (E6B5 `TDC / LDA $18` in 8 bits), so a x5/2 magic defence above 255
// enters it truncated. Then the header's $AE4E & 3 -> x n / 4 (E741-E75C), and the clamp: 0xFF or above, or
// negative, is 0xFF (E75F-E76B), so the cut (0x100 - def) never goes below 1/256. (The E741 multiply stages $28/$2A
// with 8-bit stores; their high bytes are taken as 0 here.)
```

Above `static unsigned battleFormulaE42F(CtBattleHost* h, int atk, int* bonus) {`:

```
// C1/E42F -- the ladder's default: every $16 that is not 1..8 (C1/E428 `CMP #08 / BNE`), type 0 in the tables (GATO's
// song, 70 class-2 records). After E63B:
//   E432-E43C  +0x36, `ASL` -- then `TDC`: discarded
//   E43D-E461  the attacker's +1/+2 as a word: bit 0080 -> the word at +0x3F, 0040 -> +0x40, 0020 -> +0x41, else +0x42
//   E464-E474  X = that word + $B1F8 (a byte bank $C1 only ever reads); $30 = the byte at $5E70 + X
//   E479-E49B  $2C = $AEEF (the power) * 1 * $30 / 18
//   E49E-E4B1  $B2BE = rand(0 .. C1/C063(+0x36)), C1/C063 = v * 77 >> 8
```

Above `static int battleD2DE(CtBattleHost* h, int atk, int tgt);`:

```
// The shared physical-attack pipeline (battle_loop.md sec. 5 and addendum sec. A), split into compute (at dispatch)
// and apply (at the strike frame) for the action window (battle_actionfx.md item 1). The coefficient $AEEF is a ROM
// attack-record byte; per-character variation comes from the block stats A[+0x36] / A[+0x43]. dmg = base * (256 - def)
// / 256 + bonus. Compute stages base, defence, the RNG bonus ($26 advances here, at dispatch) and $B328,Y, and returns
// the damage the strike frame applies.
```

Above `int etype = battleIsPc(atk) ? -1 : s[0xAEEB];`:

```
// The to-hit roll (C1/DC64) runs before the damage compute (battle_miss_evade.md sec. 1). A miss skips the whole
// pipeline (no base/def/bonus draw, no crit roll), so it spends one $26 draw; the strike frame then shows the "MISS"
// popup instead of the hit (sec. 2/3). The roll applies to PCs and enemies alike; its gate is $AE4D bit 5, "cannot
// miss" (C1/D306 `LDA $AE4D / AND #20 / BNE`). C1/EB0E seeds $AE4D from $AEED, the PC path ORs in $B2CA (C1/D629),
// and bit 5 is forced only in the tech stagers (C1/D864, C1/D971) for a record flag with bit 6 or 7.
// C1/E0F5's ladder on $16 = the header's +5 (C1/D1A4 stages it). Ported for an enemy: 3 (C1/E203), 4 (C1/E27A) and
// the default (C1/E42F: 0, and anything above 8). Not ported: an enemy tech ($AEE3 = 2) of another type deals 1 with
// no draw; an enemy attack of another type takes the type-4 sum. Both are traced.
```

Above `pcRec = battlePcAtkRecord(s, rom, atk, &pcType, &pcPow);`:

```
// C1/E0F5 `LDA $16 / CMP #01 / BEQ (type 1) / JMP C1/E184`, then C1/E184's own type ladder. The
// three shipped PC formulas, disassembled (X = $B1F4 = attacker*0x80, block base $5E2D, so
// $5E63,X = +0x36 Power, $5E67,X = +0x3A Hit, $5E70,X = +0x43 weapon, $5E3F,X = +0x12 Level):
//   type 1 MELEE  1E106 +0x36*12 -> $0A ; 1E11B +0x43*5 -> $30 ; 1E135 *POW ; 1E152 LDX #0012 (/18)
//   type 2 RANGED 1E18F +0x3A*8  -> $0A ; 1E1A4 +0x43*8 -> $30 ; 1E1BE *POW ; 1E1DB LDX #0012 (/18)
//   type 5 AYLA   1E2E1 +0x36*16 -> $0A ; 1E2F7 (+0x12)^2 /5 -> $30 ; 1E31A *POW ; 1E337 LDX #0014 (/20)
```

Above `if (battleIsPc(atk)) {`:

```
// The bonus range is per pipeline and per formula. PC tails: type 1 C1/E15E rand(0 .. +0x36/3); type 2 C1/E1E3
// rand(0 .. (+0x3A*77)>>8), C1/C063 being the shift chain v*77 >> 8; type 5 C1/E34D rand(0 .. +0x12/3). Enemy C1/E2B9:
// block+0x3D (the byte the type-4 base uses) through C1/C02A, `ADC #02` -> rand(0 .. scale+1). battleRng(n) is
// rand(0..n), the ROM's divisor n+1. Note: an enemy's block+0x36 is not staged (stageAll copies the record's stats
// to +0x37..0x45), so the PC tail must never serve an enemy.
```

Above `static int battleComputeTechDamage(CtBattleHost* h, int atk, int tgt, int techId) {`:

```
// Tech damage (battle_tech_slice.md sec. 4, sec. T4), by the formula type at CC/213F[techId] + 5:
//  (a)  type 1, a PC physical tech (Cyclone): the physical pipeline with the tech's own header power (+9).
//  (a2) type 3, a PC magic tech (Ice): C1/E203, base = pow * 12 * (level + magic) / 15 (block +0x12 / +0x39); the
//       target's magic defence (defsel 0x3C) is x5/2 (C1/E678) before the cut; + rand(0 .. magic*77/256), min-1 floor.
//  (a3) type 6 (Frog Squash) and (a4) type 5 (Ayla's kicks): below.
//  (b)  any other type: base 0, so the min-1 floor (C1/DCF0-DCF9) makes it 1. Traced as not ported.
```

Above `static int battleTechRec(const uint8_t* rom, int techId, int off) {`:

```
// ---- A tech is up to three effects, one per participant (C1/D523-D72B) ----
// The record is CC/1BEB[tech*11]:
//   +0 & 7F = the participant group n -> CC:249F[n*3 .. +2] = up to three character ids (FF = none)   (C1/D543-D570)
//   +3      = the element bits ($B190, C1/D6A4)                +5..+7 = effect k's CC/213F index (bit7 ends)
//   +8..+10 = effect k's extra-effect selector $B2CC (C1/D61F)
// and for each effect k the executor runs the CC/213F[+5+k] record as participant k (C1/D5FD-D60F: `LDA
// $B2EA,X / TAX / LDA $B1BE,X` = that character's seat; FF aborts the rest, C1/D60C). A single tech is the
// one-effect case of the same walk: Cyclone CC/1BEB[01] = `00 00 40 04 00 01 80 ..` -> group 0 = Crono, effect
// CC/213F[01], $B2CC = 00. X-Strike CC/1BEB[42] = `0A 41 40 04 00 01 40 80 03 03 00` -> group $0A = Crono + Frog,
// effects CC/213F[01] (Crono) and [40] (Frog), both $B2CC = 03.
```

Above `static int battleExtraEffect(CtBattleHost* h, int b2cc, int el, int tgt, int dmg);`:

```
// C1/EA6F -> C1/EB1C: an effect whose $B2CC is non-zero runs CC:2A05[$B2CC*3] = (routine, $1C, $1E) through
// the table C1/FA61 on the damage already in $AD89 (the element from $B190, the action's: a tech's CC/1BEE[id*11], C1/D6A4).
// For example:
//   2  C1/EDBA  $AD89 = $AD89 * $1C / $1E       (C1/C90B multiply, C1/C92A divide; X-Strike: 03 -> 02 05 04 = x5/4)
//   10 C1/EF39  the element: $B190 bit 7/6/5/4 picks resistance k, $B2CE = target block +3F+k: bit 7 -> $B1FC |= 40,
//               `AND #3F`, bit 6 -> -2, then $AD89 = $AD89 * 4 / $B2CE   (Ice: 07 -> 0A 00 00)
// The other ported routines are below. Not ported: any routine not handled here (traced, damage left as computed).
```

Above `CtMenuClockTick(s);                                                   // EE27 JSL C2/8002 -> C2/85AE`:

```
// `JSL C2/8002` = C2/84D2: the pad latch (C2/84EC + C2/8545, $F0-$FF: not kept by this host's battle, whose NMI
// decodes only $F8 -- CtJoypadHeldWord) and C2/85AE, the play clock, one tick more. It saves P and the whole A, so
// `LDA $0401 / TAX` takes the dispatcher's B = 0 (C1/EB1C TDC; C1/C90B ends TDC): `$28` = the seconds, `$2A = 10`,
// C1/C92A; by the remainder `$32`: 0 -> C1/C1B2 (about a tenth), 1-2 -> half, 3-4 -> as it is, 5-6 -> the word at
// $0000 halved + the damage (EE6C `LDA $0000`, the direct page's scratch), 7-8 -> double, 9 -> triple (16 bits).
```

Above `static void battleCombineEB68(uint8_t* s, int n);`:

```
// C1/D7C4 (an enemy tech, CC/6FCA -> CC/7AC9) / C1/D8D1 (an attack, CC/88CA -> CC/89C6) -- the enemy's command run
// through the effect kinds (D874-D893: `$AE55 = record+2`, `$AE4F = 0`, `$B29A[0..A] = 0`, `LDA $AEE6 / ASL / TAX /
// JSR ($D9D7,X)`), the PCs' own table: 00 heal, 01 cure, 02 status, 03 damage (C1/D2DE), 06 charm. One id (D816:
// record+4, $B2C7 = 0; no loop), then D896-D8C1 (a miss of a record+0 bit-7 command skips C1/EB68) and D8C4
// `$B18E..$B191 = 0`.
```

Above `#define CT_DEMO_STAGING_SPILL 1   // C1/B967's staging spill in the real-time model, used only without the rul`:

```
// The demo's command is decoded and run in the same call: C1/8588 -> C1/B725 -> C1/8592 pops the FIFO -> C1/85C2 ->
// C1/B967, which returns once the action has run (see battleDemoTurn). So it does not wait out the menu path's latency
// (CT_BATTLE_DISPATCH_LAT): it opens as C1/4058 does, at fixed distances from the turn. C1/4058 -> C1/40A6 is
// `JSL CC/F06B` (the ladder wipe) and two waits (`JSR C1/007E` at C1/405F and C1/40A0; C1/10FA between them waits for
// nothing). B725 -> C1/4058 is C1/BA33's staging, NMI-on CPU work: under the rule (CLAUDE.md, the infinitely fast CPU)
// it costs no frame, so the cursor find -> `$A013 = 1` is the two waits.
```

Above `void battleShowRecordsClear(uint8_t* s) {                  // FD/ACEE`:

```
// Item restore delta (battle_items_nonhp.md sec. 1/2): the HP heal (Tonic) and the MP restore (Ether) share one
// pipeline -- a negative delta staged into $B328 (writer C1/EC2F) and applied at the span end (curRes -= delta,
// clamped). HP amount = (b3 & 0x3F) * (b2 & 0x0F) from CC/05CC[sub*4] (C1/D1D3 + C1/DA46), MP amount 10 * (b2 & 0x0F)
// (C1/DAE3); (b2 & 0x0F) == 0x0F means full. The target resource is b1: bit 7 curHP, bit 6 curMP (h->actItemMp picks
// the span-end lane). The effect itself is chosen by b0 and runs at the dispatch (battleComputeItemEffect, C1/BF46).
// The ShowDamage records drawn by ops 0x50-0x55: one 4-byte record per combatant (value word, kind byte $AD9E: 1 HP
// restore C1/DAC9 + C1/DD9E, 2 MP restore C1/DB54, 3 damage C1/DE6A, 5 miss C1/E904) at C1/E89F's index
// `$B1FD * 4 + $AD9B * 0x2C`. $AD9B picks the set, the number a ShowDamage op shows (C1/5B33 `LDA $9895 / AND #07`,
// CC/F829 = 00 2C 58 84 B0 DC); an Elixir raises it (C1/DACC) so its MP lands in set 1, shown by its script's `51`.
// FD/ACEE zeroes $AD9B and all 0xB0 bytes at every command's dispatch (C1/BB29 item, C1/BC56 tech, C1/C01D physical,
// C1/8835/8948/8BB4/8E88 enemy) and on the frame the action closes (the frame $A013 falls).
```

Above `static void battleLastHitD508(uint8_t* s, int tgt);                // (the executor's, below)`:

```
// C1/BF46, the item's effect, chosen by CC/05CC[$B18C*4] byte 0 (C1/BF46-BF76). Every kind loops the victim list
// $AD8E / $AD8D that C1/C1DD built from the item's group (one PC, or every seat for group 01: Lapis, Megalixir), last
// victim first, each ending `DEC $AD8D / BNE`:
//   bit 7: C1/D490 restore  E9A3, then per victim E9B8, D1D3 ($16/$18/$1A := +3 & 3F, +2 & 0F, +1), DA37, D508
//   bit 2: C1/D4AD cure     E9A3, then per victim E9B8, D1F9 ($16 = +3; bit 7 un-deads), DB5E, and with bit 6
//                           D1D3 + DA37 (Revive's HP), D508
//   bit 6: C1/D4D6 status   E9A3, then per victim E9B8, D20A ($16 = +1 category, $18 = +2 mask), DBAA, $B200 := 0, D508
// The restore and cure kinds store $B200 := 0 after the loop. The restore runs C1/DA37 whole (battleRestoreDA37: the
// 999 cap, the mod-50 / mod-10 draw, the records, the slots). Per victim: actTgtVal = the HP change (negative =
// restored), actTgtMp = the MP restored; the span end applies them (battleApplyItemEffect).
```

Above `static void battleCounterArmROM(CtBattleHost* h, int n, const int* list) {`:

```
// The counter path's arm, as the ROM decides it (C1/8626-8704; the turn it then runs is battleOpenAction's reactive
// dispatch). After an action:
//   $B2C0  a PC's command, after its C1/AC57: `LDA $AECC / CMP #03 / BCC` -> 1 (C1/BB2D, BC4A, C011: the first victim an
//          enemy -- hit or miss, nothing reads the result); an enemy's turn, C1/8E8C-8EA3: the first victim an enemy (not
//          FF) and the action record's $AE55 bit 3 clear -> 1, `STZ $AE55`.
//   C1/8640  `$2989 & 20` (the demo) or $B2C0 = 0 -> no counter (C1/8650 JSL FD/AC6E, C1/881C).
//   C1/8657  the actor ($B3B7 = $B18B) an enemy with +1E bit 2 (chaos) -> nobody counters.
//   C1/8671-8704, for $B315 = 0..7 over $B3AC (the victim list $AD8E, C1/8629-8635): a PC or FF -> next; a fallen enemy
//          ($AEFF FF) only when its block 2 opens with condition 20 (C1/86A5-86C6: $AF02,X := $AF0D,X); a candidate whose
//          +1E & 8F (stop, lock, chaos, sleep, blind) -> next (C1/86FF-8704). Then its block 2's conditions (C1/8749) and,
//          when one section holds, C1/8780 JSR C1/8CF9 -- the counter's turn.
// So a miss can provoke a counter, and so can an always-true block 2 (enemy D9's `00 00 00 00 / 02 76 05`).
```

Above `} else {`:

```
// (No pose here: C1/ECDB-ED15 sets the dead flag and nothing else. The fallen pose D1:5F42[cid * 4 + facing] has
//  three readers in the ROM, C1/4163 / 4184 / 41A5 -- the action close's walk of the doomed seats (C1/414E-41AC,
//  below: CtBattlePcLadderFallen at the close). MEASURED on the rule's cartridge, playthrough leg 154 (Marle felled
//  in Spekkio's fight): `$9907` 4E by C1:1C69 on f24304, the close's; the port published it with the HP write on
//  f24281 and drew her down 22 pictures early (531 px on f24300; her scythe's tip 17 px on f25200, a pose apart
//  from there).)
// (The fallen PC's gauge goes empty in the dead-flag sweep's PC arm, C1/B392 `$9F22 = $99DD = $AFAB = $B158` --
//  battleDeadFlagOne -- which runs in the ATB handler's tail right after the action that killed him, C1/8626; a
//  lifeline revive takes that arm's place and leaves the gauge alone.)
```

Above `if (rec[4] != 0 && rec[4] != rec[5] && (s[0xAE5D + ((tgt - 3) & 7)] & 0x40))   // (a)+(b)+(c)`:

```
// The drop (battle_drop_charm.md; FD/AC08-AC4B) is granted when:
//  (a) rec+4 != 0, the enemy has a drop (FD/AC0C BEQ skip);
//  (b) rec+4 != rec+5 (drop != charm), else the guaranteed arm below (FD/AC10-14);
//  (c) $AE5D[slot] bit 6, the "has drop" flag (FD/AC16-AC1D `LDX $04 / LDA $AE5D,X / BIT #40 / BEQ`): the
//      boot sets it for the staged slots, and an enemy spawned mid-fight comes without it -- no roll, no drop
//      (leg 97: the 62 that joined a fight drew an RNG byte on the port and dropped a D0 the cartridge never had);
//  (d) rand(0..99) < 0x5A, a flat 90% roll on the main $26 stream (FD/AC21 `LDA #64 / JSL C1/FDCB / CMP #5A`).
// The ROM rolls (d) at each eligible death, before the dedup (FD/AC2D), and so does battleRollDrop.
```

Above `if (s[0x2989] & 0x20) { if (tgt >= 3 && tgt < 11) h->deadNoCmd[tgt - 3] = 1; }`:

```
// The death sound (disasm/notes/battle_enemy_anim_script.md 8.5): the enemy's death runs CD/0043 (vector #12,
// `JSL CD/0024` from CF/FE76) with A = the dying combatant (-> $CD00). It waits (`JSR CD/3E75 / JSL CD/04AA`)
// until $CCEA == 0, two frames after curHP reaches 0, then posts `LDA #95 / JSR CD/3B71` with X = $1D0C[$CD00]
// as the pan. Armed here, fired by battleDeathSfxTick.
// Not in a demo battle: the post-action death scan C1/AC75 (`LDA $2989 / BIT #20 / BNE ->AC81`, else C1/006D
// `JSL CF/FE20`, which runs CD/0024 for each dying enemy) skips it on $2989 bit 5. The HP, the dead flag, the
// delist and the rewards above stay.
```

Above `static int battleCharmRoll(CtBattleHost* h, int atk, int tgt, int chance) {`:

```
// The charm roll C1/E9D5 (battle_drop_charm.md), reached from the D306 hit tail (1D34C) when $AE4D bit 1 is set;
// only Ayla's Charm sets it (every weapon header CC/213F[rec]+7 is 0). CT_BATTLE_CHARMTEST forces it.
// chance = the status accuracy $16, x3 with the Charm signature block+0x2A == 0xA5 (1E9E2); roll = rand(0..99) on $26
// (1E9F0); success when roll <= chance (1E9F5). On success the target's charm item rec+5 (1EA2C..3A), else its drop
// rec+4 (1EA45..53), each granted once ($AE5A bit cleared, 1EA30/1EA49), via C1/D005 add-item ($2400/$2500 match or
// append, cap 99). Not ported: an id >= 0xBC, which the ROM routes to FD/B655. $B3BF: 0xFE missed, 0xFF no item,
// else incremented per granted item (1EA35/1EA4B).
```

Above `static void battleStatusTimerE006(uint8_t* s, int tgt, int cat, int mask) {`:

```
// The physical status rider (battle_status_pipeline.md O1), from the D306 hit tail:
//   C1/D338  LDA $AE4D / AND #04 / BEQ ->D345      the gate ($AE4D from the staged header, C1/EB0E)
//   C1/D33F  JSR C1/D14F                            `LDA $AEE7 / STA $16` (accuracy), `LDA $AEE8 / STA $18` (mask)
//   C1/D342  JSR C1/E976                            rand(0..99) on $26 (1E978); accuracy >= roll inflicts
//   C1/D345  LDA $AE4D / AND #02 -> JSR C1/E9D5     the charm rider (battleCharmRoll; reached only when forced)
// E976 forces category 1 (1E985 `LDA #01 / STA $16`, overwriting the accuracy byte) before `JSR C1/DBAA`, which reads
// $16 as the category. DBAA's immunity byte block+0x22+cat is staged from the enemy record (CC/4700[id*23]+3), so an
// immune target (GATO's +0x23 = FF) blocks the inflict. Sleep (mask 04) arms no timer in E006 (1E01D `$18 & F0` == 0).
// CT_BATTLE_STATUSTEST only overrides the gate.
// C1/E006 -- a landed status's timer, per category and mask bit (X = the target, Y = its block): cat 1 bit 80
// $AF27 = $B0D4 / $AFB6 = 1, 40 $AF32 = $B0DF + the target's +0x37 / $AFC1 = 1, 20 $AF3D = $B0EA / $AFCC = 1,
// 10 $AF7F = $B12C / $B00E = 1 (the first bit found); cat 2 arms nothing (E070-E078 `BIT #C0 / JMP E0F4`); cat 3
// bit 80 $AF48 = $B0F5 / $AFD7 = 1 (Haste), 40 $AF53 = $B100 / $AFE2 = 1; cat 4 bit 40 $AF5E = $B10B / $AFED = 1
// (Magic Wall), 20 $AF8A = $B137 / $B019 = 1. The ticker that counts them down is battleTimerPass (C1/8231), and what
// each expiry runs is battleStatusHandler (C1/B92D).
```

Above `static int battleStatusInflict(CtBattleHost* h, int tgt, int cat, int mask) {`:

```
// C1/DBAA -- inflict: category $16 (block +0x1D + cat), mask $18. Returns the $16 it leaves: 0 when inflicted or
// blocked, 1 on a category-1 immunity (which also sets $40 = 80, C1/DC5F), FF passed through untouched.
//   cat 0/1/2  immune if block[0x22+cat] & mask; else block[0x1D+cat] |= mask, E006, then the +0x1E bit 5 rule:
//              set and +0x25 bit 7 clear -> +0x20 &= 7F, else +0x1E &= DF             (DBC0-DC0A)
//   cat 3      mask bit 7 first clears +0x1E bit 5; +0x20 |= mask, E006                 (DC17-DC3F)
//   cat 4      +0x21 |= mask, E006                                                     (DC28-DC3F)
//   cat 5      +0x22 |= mask (no timer)                                                (DC42-DC57)
```

Above `static void battleApplySlotsEC7F(CtBattleHost* h);              // C1/EC7F (below)`:

```
// Item effects (battle_items_nonhp.md sec. 3/5b): the cure and un-dead run at the dispatch (battleComputeItemEffect ->
// battleCureDB5E, C1/DB5E); only the HP/MP restore lands at the span end (battleApplyDamage for HP, the C1/ED1D/ED55
// MP branch. A Revive clears the fallen ally's block+0x1D bit 7, so the ATB tick resumes her timer (C1:826B). A pure
// cure (Heal) applies no HP/MP.
// The item-effect trace after the span end's C1/EC7F.
```

Above `static void battleStageEBF8(uint8_t* s, int tgt, int value, int flag) {`:

```
// ---- Tech executor: C1/D523-D74E, one call per PC tech action (disasm/notes/battle_tech_effects_census.md) ----
// A tech is up to three effects, one per participant; the executor walks them in order and each runs its kind
// (the staged header's +0, `C1/D6FA JSR ($D9D7,X)`) over the whole target list, last victim first (C1/E9B8 takes
// `$AD8E[$AD8D-1]` and the kinds loop on `DEC $AD8D`).
//   D523  JSL FD/ACFD (the delta slots $B328..$B3AB := 0) ; $AE7B := 0 ; $B3BF := 0
//   D52F  $B2C3 = $B18C * 11 ; the participants $B2EA..EC = CC/249F[(CC/1BEB[$B2C3] & 7F) * 3 ..]
//   D584  $B2C7 = $B2C9 = $B2CA = $AD9B = 0 ; record +1 bit 6 -> $B2CA |= 20 (no hit roll), bit 5 -> |= 10 (no DE87)
//   D5B3  $B2ED = $AD8D (restored before every effect)
//   loop k = $B2C7:
//   D5CD    id = record +5+k -> $B2C8 ; bit 7 = skip: only $B2C7/$B2C9 advance (D71E) -- not an end, not a record set
//   D5DB    the 12-byte header CC/213F[id] -> $AEE6 ; the participant's seat = $B1BE[$B2EA[k]], FF aborts (D742)
//   D61F    $B2CC = record +8+k ; C1/EB0E ($AE4D = +7, $AE4E = +8) ; $AE4D |= $B2CA ; $B18B = the seat
//   D691    the "last hit by" record $B18E = record +2 | seat, $B18F = the tech, $B190 = record +3, $B191 = 0 ;
//           $AE97/$AE98 = the co-actors' seats ; $AE4F := 0, $B29A..$B2A4 := 0, $AEB2..$AEBA := 0
//   D6FA    the kind ; D707 INC $AD9B (the next effect's numbers are the next set)
//   D70A    `LDA $7EB1F5,X` (X = $B2C3) bit 7 and $B200 bit 7 -> abort the rest (sec. 10 #1: operand open, read as is)
//   D72E  record +1 & 7 -> $1A: nonzero -> C1/EB68 sums sets 1..$1A into set 0 (enemies, 9999 cap)
//   D742  $B18E..$B191 := 0
// The HP each victim takes is the sum of its slots; the port keeps it per victim in actTgtVal (a restore is
// negative) and actTgtApply says whether any slot was staged without the no-apply flag; the span end writes it
// (battleApplyDamage). Statuses, cures and charms land here, at the dispatch, as in the ROM.
// C1/EBF8 -- stage the delta: $B202 bit 7 negates $AD89 (a restore), then the word goes to $B328 + $B2C7*$2C + tgt*4
// and the flag byte to $B32B there.
```

Above `static void battleRestoreDA37(CtBattleHost* h, int tgt, int v16, int v18, int v1A, int* hp, int* mp) {`:

```
// C1/DA37 -- the restore, with the loader's $16/$18/$1A (a tech: C1/D132 = the attacker's magic, the header's +1 & 1F,
// its +2; an item: C1/D1D3 = the record's +3 & 3F, +2 & 0F, +1):
//   HP ($1A bit 7): $18 == 0F -> the target's maxHP (DA57) ; else $16 * $18 (C1/C90B), and a remainder mod 50
//          (C1/C92A) adds rand(0 .. $16-1) (AF22, base 0) ; a PC target is held to 999 (DA96-DAA7) ; staged as a
//          heal ($B202 = 80), the kind-1 record at the set $AD9B, then `$AD9B = 1` (DACC) ;
//   DAD1 INC $B2C7 ;
//   MP ($1A bit 6): $18 == 0F -> maxMP ; else 10 * $18 (C1/C90B), a remainder mod 10 adds rand(0 .. $16-1) ; staged
//          with $B202 = C0 into the next slot, the kind-2 record ;
//   DB57 STZ $AD9B / DEC $B2C7.
// The multiplies and divides run through battleMul16 / battleDiv32 so the direct page is left as the ROM leaves it
// (the next AF22 divides with the $2E these leave). Returns the HP change (negative) through *hp; the MP part is
// staged and recorded, and returned through *mp.
```

Above `static int battleDcfdTail(CtBattleHost* h, int atk, int tgt, int dmg, int* staged) {`:

```
// C1/DCFD -- one tail for every C1/D2DE (a PC's tech, a PC's physical attack, an enemy's command), after C1/DCAD's cut: the extra effects (C1/EA6F: the tech's
// $B2CC, then the weapon's when $AE4E bit 7 -- $B2CC = the attacker's +0x46, run if its +0x47 bit 0), the target's
// Protect / Magic Wall (DD00-DD70: +0x21|+0x26 bit 2 unless $AE4D bit 6, else bit 6 unless $AE4D bit 7 -> dmg / 10 * 7;
// skipped when $B1FC bit 0), the 9999 cap (DD75-DD80), the absorb ($B1FC bit 6 from the element routine: staged
// as a heal, a kind-1 record, $B1FC bit 6 cleared -- DD83-DDBC), a target at 0 HP takes nothing at all
// (DDC7-DDCC -> DE83), else the kind-3 record and the slot, and $AE7B += dmg (DE6F-DE7D). Returns the HP change;
// *staged = 0 when no slot was staged.
```

Above `static int battleTechCharmE9D5(CtBattleHost* h, int atk, int tgt, int chance) {`:

```
// C1/E9D5 -- the charm roll: chance $16 (x3 when the attacker's +0x2A is A5), rand(0..99) > chance -> $16 = $B3BF = FE;
// else the tech's $B2CC routine (C1/EB1C -- routine 12 C1/EFC3: $1A = rand(0..99) < $1C, Charm 50 / Twin Charm 64)
// picks the item: $1A and the enemy's $AE5A bit 7 (the charm item, CC/5E05[id*7]) else bit 6 (the drop, CC/5E04);
// the bit is cleared and $B3BF counts it; nothing to take -> $16 = $B3BF = FF. The item is granted through the port's
// add-item (battleCharmRoll's). Returns $16.
```

Above `static void battleTechCoReloadBDB3(CtBattleHost* h, int techId) {`:

```
// C1/BDB3's participants past the first (the actor's own reload is the caller's): each of $B2EB / $B2EC (CC/249F[group*3 +
// 1/2], FF ends the list) -- `$B188 = 0`, `$AFAB = $B158` + C1/BD6F, then a speed-up by the tech's factor f -- CC/2BDC[id]
// & 0F for k = 1, CC/2BEB[id] & 0F for k = 2 -- `$AFAB += $AFAB * f / 10` (cap FF) unless the timer is FF, mirrored to
// $9F22. (Participant 0's factor, CC/2BDC >> 4, divides by the $2A C1/C90B left -- `LDX #000A` has no `STX $2A` at C1/BE17
// -- which is 0, so it never applies: a single tech's reload is the plain one; battle_dual_triple_techs.md sec. 8.)
// Run at a tech's close and when C1/BBDC drops the tech (C1/BC5A JSR C1/BDB3, battleDispatchScheduled).
```

Above `static int battleTechFeasibleD74F(CtBattleHost* h, int techId) {`:

```
// C1/D74F (romdis.py 1D74F 0x75 1 0), from C1/D573 inside the formula C1/D523, after its prelude (FD/ACFD, `$AE7B / $AE7C /
// $B3BF := 0`, $B18C = the tech, $B2C3 = id * 11, the participants $B2EA-$B2EC): for k = 0..2 ($B2D0) and participant
// $B2EA[k] (a char id, FF skipped) at seat X = $B1BE[char] --
//   D764  `LDA $A0D1,X / BNE fail`   the seat's lock latch (C1/B0B6: alive with +1E bit 3) -- the ROM's third $A0D1 reader
//   D769  $AE5B = X * $80 (C1/C90B); the cost `JSR ($DA31,X)` = C1/CB48 / CB61 / CB7A (CC/253B[CC/1BF0 + k][id * 11] & 7F])
//         scaled by the seat's accessory (C1/CBF6 with $B3BA,X)
//   D78F  cost > curMP (+34, sixteen bits) -> fail; equal passes
//   D7A4  +1E bit 3 -> fail
// $B3C8 = FF on a failure (D7B8), 0 when all pass (D7BF). Returns 1 on a failure.
// With $B3C9 bit 7 clear (C1/D57A -- only FD/AB30's forced physical sets it, and it never reaches a tech) the formula is
// skipped (C1/D742: `STZ $B18E-$B191`) and C1/BBDC `LDA $B3C8 / BNE ->BC5A` drops the tech: C1/BDB3's reloads, C1/BCF8's
// record clears, no action, no MP.
```

Above `static void battleDrainE77B(CtBattleHost* h, int v1A) {`:

```
// C1/E77B -- one resource drained from the target ($B1F6, $B1FD) to the attacker ($B18B): $1A = 3 (HP) or 7 (MP).
//   E77B-E785  `LDA $B1F6 / ADC $1A` (16 bits) -> the target's max at $5E2F + that: +5 (maxHP) / +9 (maxMP)
//   E78D-E7A3  $30 = max * $18 / 20 (C1/C90B, C1/C92A; $18 = the header's +2, C1/D14F)
//   E7A5-E7C8  $2C = $30 / 10 (C1/C92A, the multiply's carry kept by the PLP), then `ADC #03 / JSR C1/AF22` (X = 0): the
//              amount = rand(0 .. $2C + 2) + $30, 0 -> 1
//   E7CE-E804  7: `$B202 = C0`, clamped to the target's curMP (+7); 3: `$B202 = 80`, to its curHP (+3)
//   E806-E81F  C1/E8C0 ($10 = $B18B * 4 + $AD9B * 2C): the attacker's record value; `$AD89 = amount`, C1/EBF8 on the
//              attacker (flag 80 / C0: a restore, negated)
//   E822-E84B  C1/E89F ($0E): the target's record value; `$B202 = 00` (HP) / `40` (MP), C1/EBF8 on the target
//   E84E-E88D  the kinds: target 3 / 4 (damage / MP damage), attacker 1 / 2 (restore / MP restore); E890 JSR C1/E63B
// Both sides are slots: the span end's C1/EC7F writes them.
```

Above `static void battleDeathPalCopy(CtBattleHost* h, int slot);       // CF/FE4F-FE72 (below, with the death sound)`:

```
// Advance the running dissolve one render frame (battle_dissolve.md part 2), paced by real frames like the action
// popups (through the $A013 span too), independent of the ATB tick gate.
// Deaths are serialized, one corpse at a time (disasm/notes/battle_death_dissolve_order.md): when one action kills
// several enemies the ROM runs one death routine after another, by descending combatant index (not hit-set order).
// A waiting corpse stays drawn undissolved: only the running slot's step advances.
// One routine, frame by frame (CD/0043): `JSR CD/3E75` until $CCEA reads 0, the #95 post, then CD/00BF `LDA #0A /
// JSR CD/3E3B` (ten frames) and CD/00C4-0107, 32 passes of `JSR CD/010A` x2 (the next dither level ANDed out of the
// corpse's tiles) and CD/3ED2's upload, one level a frame. The routine takes the delist + 43 frames, and the next
// corpse's CF/FE20 pass (its palette copy) runs on the frame it ends.
```

Above `static void battleRoleVictims(uint8_t* s);`:

```
// CD/0E05, the boss's death effect (D008E `LDA #38 / JMP CD/0E05`, and D0073 `LDA #40 / JSL CD0E05` after the dissolve):
//   CD/0E06 JSR CD/0DFA   `LDA $5D9B / BEQ` else a frame (CD/3E75): an action's program still running is waited out
//   CD/0E0B JSR CD/0EBD   the effect load of `A` (the action's own load, CD/0D28 minus its `STZ $5D9B`), on its frames
//   CD/0E0E JSR CD/0D33   the two program slots armed from D1:6240[fx*4]
//   CD/0E11 INC $5D9B     the programs run (CD/1609 in the frame service)
//   CD/0E14-0E20          `LDA $5D9B / BEQ ->RTL`, then `JSR CD/3E75 / JSL CD04AA` -- a frame, and CD/04AA's CD/0453 (the
//                         teardown, battleFxTeardown) once the runner's end raised `$CCEA`
// Returns 1 while CD/0E05 runs, 0 on the frame its RTL is reached.
```

Above `if (st >= 0 && st < CT_DISSOLVE_STEPS) gDissolveOwe = 1;`:

```
// D00FB `JSL CD04AA`, after the level's upload: CD/0009's service, whose CD/04DB `JSR CD/04DF` types one more character
// on the frame -- the box steps twice then, CD/3E89's (the packet's CD/3E75) and this one. MEASURED on the rule's
// cartridge, playthrough leg 114 (Giga Gaia's fight, a corpse dissolving under Haste's description): every frame of
// f65778-f65800 runs CD:3E89, CD:04DF, C1:10E3, CD:3F6A, CD:04AA, CD:04DB, CD:04DF (`--lifetrace`), `$CCED` +2 a frame;
// the port typed one a frame, and the description dwelt 18 frames past the cartridge's close (6114 px on f65995).
// The cartridge's level k ends a frame after the port's (its CD/3E3B waits start after D0046's $CCEA turn: levels on
// f65761-f65792 for the routine of f65749), so the step is owed to the next frame (gDissolveOwe, at the top).
```

Above `static void battleReactiveCounterTick(CtBattleHost* h, int decodeOnly);   // (below)`:

```
// The scan waits for the counters. The post-action death scan is C1/AC5E (`LDA $AEB2 / BEQ`, then `LDA #06 / JSR
// C1/0003` -> C1/006D `JSL CF/FE20`), and its caller is C1/881C -- the end of the counter loop C1/8671-8819, after every
// victim's counter turn C1/8780 `JSR C1/8CF9` has played its whole action. So a corpse's routine starts only once the
// counters the action provoked are over, the fallen enemy's own block-2 counter included (C1/8694-86C6).
// C1/863D `JSR C1/B762`, before the counter test C1/8640: every victim of the action ($B3AC, the $AD8E copy) that is an
// enemy now fallen (`$AEFF,X` = FF), not yet scanned (`$AE82,X`), without `$AF12,X` bit 7, and whose block 2 does NOT open
// with condition 20 (C1/B488, `$CC0000,X` != 20) is marked dying (`$AEB0,X` = `$AE82,X` = `$AEB2` = 1, `STZ $AE62,X`), and
// with any marked (and no demo) the death scan runs right there (C1/B7D5 `LDA #06 / JSR C1/0003` -> CF/FE20): each such
// corpse's whole CD/0043 -- the `$CCEA` wait, the 95, the dissolve -- holds the main thread before the counter loop
// starts. Only a corpse with a death counter (condition 20) waits for C1/881C's scan, after the counters. MEASURED on the
// rule's cartridge, route leg 116 (the Ocean Palace's last fight, f120987): CF/FE20 and CD/0043 on f120988, the `18 95`
// on f121011, the counter loop C1/8671 (`$26` D0 -> D2, `$B264` 00 -> 02) only on f121051; the port evaluated the counter
// on the kill's frame and never ran the death routine before the counter's own action.
```

Above `#define CT_PC_ACT_PREROLL     21  /* dispatch ($A013 <- 1) -> the first CE-script op advance (observed: 21, tw`:

```
// ---- Action feedback: the deferred action window (battle_actionfx.md item 1, part 2) ----
// On dispatch the damage is computed and a window opens ($95DB = 1, the S2 action gate); at the strike frame the
// damage applies, a damage-number popup spawns and the target's hurt flash starts; at the window end the actor's
// timer reloads (C1/BCEB) and $95DB clears. During the window the ATB timers keep counting and PCs keep enqueueing
// (CtBattleTick steps C/E), but no new turn dispatches ($95D5 reads FF). Offsets are render frames, not the 2.5 f/tick
// logic gate. F8 / CT_BATTLE_DEBUGEND still end the battle from any window state (step A runs first).
// The window timeline comes from the baked trajectories (battle_actionfx.md addendum A2/A3). Crono (A2.1, the 7-pose
// ladder ctCronoAttackTraj): the window opens at the swing's A1 approach (table index 7), so rel 0 plays A1;
// idx = rel + CT_CRONO_ATK_IDX0. Strike = the A4 onset, rel 29; the swing ends at the snap to idle, rel 79.
// ---- The arrival-anchored PC physical (disasm/notes/battle_pc_attack_sequencing.md sec. 4) ----
// Op 0x18 (walk to target) parks the CE script thread: while the walker lives, both the arm path (C1/54BE ->
// JMP C1/560C) and the per-segment path (C1/55FC -> BRA 1560C) land on `LDA #00 / JMP C1/75BB`, advancing the script
// cursor by zero; only the stop probe takes C1/55FE (`STZ $A15B,X`) -> C1/5603 (`LDA $A4F0,X`, the op's length) and
// lets the thread go on. So the constants below count from the arrival, except the first three (from dispatch).
// They are observed constants; the dossier has the captures.
```

## src/core/battle/battle.c (rc_battle_3.py)

Above `#define CT_CRONO_CRIT_STRIKE 20 // A -> beat-A strike (the screen wash peaks at A+22: this + the 2-frame rende`:

```
// ---- The crit is arrival-anchored too (disasm/notes/battle_crit_timeline.md sec. 5) ----
// Crono's crit runs the bank-CE base script CE/03CC (role-0 track CE/03DC), not CD/6E4A: `1E 2B` (CE/D795, the leap,
// `98 02 28`) | `03 31` (slash 1) | `36` | `03 32` (slash 2) | `20 0A` | `1E 2A` (CE/D776, the normal attack's return
// block: `98 02 19` home slide + `1B 19` snap). Everything after the leap is anchored to the leap arrival
// A = CT_CRONO_CRIT_LEAP0 + dom/4; R = the last return-travel frame.
// Note: two clocks. The arrival clock is rigid, but the mid-anim pose publications ride an anim clock that shifts +2
// per +3 of arrival and re-syncs at CE/03EB; only arrival-clock quantities may be written as A+N.
```

Above `#define CT_SPAN_PC_NORMAL  125  // $9877=0x00 (Crono melee, C1:4340 close) / 0x03 (Marle close melee,`:

```
// CT_GATO_WINDOW (rel: rear-up start -> return to idle, A3.1) is declared in battle.h: it is the shared length an
// enemy's action animates before it idles, also used by field.c's Hetake leap-arc render (battle_scenario2.md T1.4).
// ---- The $A013 action-freeze span (battle_loop.md sec. I; battle_span_emergence.md sec. 0.2) ----
// The freeze lasts the action's full animation in real render frames (the $993A clock is frozen during an action).
// It is a `$9876`-gated loop (C1/4090 loops while $9876 == 0) running the CD/5FF0 multi-track interpreter (C1/4CA2)
// once a frame; its length depends on the attack, held in `$9877` (set once at dispatch, indexes CD/5FF0; writers: PC
// C1:43FF, GATO C1/44AF). span = WINDUP + POPUP (58) + TAIL (5 PC / 7 enemy): WINDUP = freeze on -> op 50 ShowDamage,
// POPUP = the $A3D1 popup life (CT_FX_POPUP_LIFE), TAIL = the popup-gated EndTech -> freeze-off handshake
// (CT_ACT_TAIL_*). Not ported: the windup (the play one-shot durations, the enemy pre-strike and the PC approach --
// the stage 1-3 pose engine and mover residual, battle_anim_engine.md sec. B.1-B.3), so the totals below are observed
// and pinned per $9877 (as the copyFreeze spans are). mem[$9877] is written at dispatch and the span derived from it
// (battleActionSpan); the HP lands on the span's last frame (C1:ED1A), the visual strike at the anim's strike.
```

Above `#define CT_FX_FLASH_DUR    9    // hurt-flash render frames from the strike (P3: ~9 f)`:

```
// ---- Victory celebration (battle_loop.md sec. K) ----
// A fixed hold of about 200 real frames (death dissolve, victory poses, fanfare, results) before the A-skippable
// results hold, then a ~11 f field handoff (C0:18C1 -> C0:A730 -> C0:3AB1). Observed: the non-skippable minimum is
// ~203 f, pinned at 200. Not ported: its internal split (the victory render subsystem). CT_BATTLE_VICTORY_CELEBRATE
// lives in battle.h; field.c shows the results box after it.
```

Above `#define CT_FX_POPUP_LIFE  58   // the ShowDamage popup's $A3D1-nonzero lifetime (op-50 spawn -> C1/5CE9 reset)`:

```
// Completion model (battle_span_emergence.md sec. 0.2, sec. 5): span = WINDUP + POPUP (58) + TAIL, so the popup's birth
// follows from the span end: birth = span_end - CT_FX_POPUP_LIFE - TAIL.
//   - op 50 ShowDamage births the popup and sets $A3D1 = 1 (C1:5AE3); it stays set 58 frames, until an FX-track op at
//     C1/5CE9 clears it (CT_FX_POPUP_LIFE).
//   - op 01 EndTech (C1/4CF7) waits on `LDA $A3D1 / BEQ`, then `INC $9876` (C1:4D00) ends the C1/4090 loop's wait: HP
//     applies and STZ $A013. That handshake is the tail: 5 f (PC) / 7 f (enemy).
// The on-screen number ages over CT_FX_LIFETIME = 57 (rise 25 + hold 32; $A3D1 lives one frame longer), so it vanishes
// ~TAIL+1 frames before the span-end HP write.
```

Above `static int battlePopupStep(const CtBattleHost* h, int cmb, int i) {`:

```
// The rise, read from the ROM. The popup animator CF/E781 (battlePopupAnimator) adds one step a frame to every combatant's
// digit row: `D1/5E10[$A3D2]`, or `D1/5E49[$A3D2]` while that combatant's `$A0DC` is set (CF/E794 `LDA $A0DC,Y / BNE`),
// until D1/5E10's 0x80 terminator (CF/E78A). D1/5E10 = F8 F8 FA FD FE FF FF FF FF, sixteen 01, thirty-one 00: net -15;
// D1/5E49 = thirty-three FF, then 00: net -33. `restY` is the first curve's rest (the birth Y minus its net 15), so a
// popup's offset after `age + 1` steps (the birth frame's picture carries the first, battle_actionfx.md P1.4) is 15 plus
// the steps of the curve its row took -- the first curve's offsets are the baked ctBattleFxRiseDY entry for entry. The
// curve is chosen per step, as the animator chooses it; only CC/F06B's `STZ $A0DC,X` (CC/F097) ever clears the flag.
// (So an Elixir's MP number, on the second curve, ends 18 px above its HP number.)
```

Above `uint8_t* s = h->mem;`:

```
// C1/5B3B-5CD4: the ShowDamage op's second visit walks the eleven combatants' records of ITS set (CC/F829[set],
// the set = the op's low bits, battleShowRecordPut) and paints one number per nonzero kind: 5 = the "MISS"
// glyph (C1/5B7A; battle_miss_evade.md sec. 2, the same anchor, rise and 58 f life as a number), 1 and 2 = the
// restores in OAM attr 0x39 = OBJ palette 4, the green digits (C1/5B9D-5BAF), 3 = damage in attr 0x31. Every
// kind but 1/3/5 also sets $A0DC,Y (C1/5BA1). A combatant with no record shows nothing; a pure cure (Heal, no
// HP/MP component) stages none.
```

Above `static void battlePopupAnimator(CtBattleHost* h) {`:

```
// CF/E781, the popup animator -- the IRQ chain's, every frame an action is up (CF/E74B `LDA $A013 / BEQ` around CF/E759
// `JSR CF/E781`), ahead of the script. While `$AC5A` (ShowDamage's second visit, C1/5CD7): `LDX $A3D2 / LDA D1/5E10,X /
// CMP #80 / BEQ` ends it (CF/E7D3 `STZ $AC5A`); otherwise every combatant's step `$A0E7,Y` := D1/5E49,X where `$A0DC,Y` is
// set, else D1/5E10,X (CF/E792-E7AD), `INC $A3D2`, and each row's four OAM Y bytes `$922E + 16 * cmb + 4k` += its step
// (CF/E7B2-E7CF). ShowDamage's third visit waits on `$AC5A` alone (C1/5CE0), so the track is held to the terminator --
// 57 frames after the spawn -- whether the batch drew a number or not. The numbers the port draws (`popups`) take the
// same steps (battlePopupRise).
```

Above `#define ROM_PCWALK_FORBID 0x0CF414u  /* [track] -> next segment's forbidden probe dir (no-backtrack) */`:

```
// ---- PC attack route (battle_ai_interp.md sec. 11): the bank-CE engage choreography, on mvLive ----
//   dispatch -> the CE base command script's engage super: play run-anim + op `18 03` (walk to role 3, the victim)
//   + `72 0D` face -> sync -> the strike block `76 03 19 / 08 / A8 01 (1px nudge = 0px net) / ... / 98 02 19
//   (trig slide home, speed 4) / 1B 19 (snap home)`.
// Op 0x18's walker (handler C1/542D -> shared tail C1/5437 -> arm C1/5480 / controller C1/54C1):
//   * grid build (C1/4A71): $7CFD = the arena grid ($7BFD image: border 0xC0 + solids 0x40) + 0x40 stamped
//     at every `$96F5` combatant's cell, the party's only while `$2989` bit 2 is clear (CC/F110, battleGridF110);
//     self cell 0x20 (cleared after), goal cell (the victim's) 0xFF; BFS flood waves 1..0x1E from self; then the
//     path backtrace (C1/4B77) walks goal->self down the wave gradient ORing 0xE0 into each path cell.
//   * per segment (the op re-visits while parked): counter $A500 < 0 -> reload 7, probe the 4 neighbours
//     (order up/down/left/right, cell offsets -0x10/+0x10/-1/+1, skipping the no-backtrack dir $A548;
//     default right) for an 0xE0-class cell (the path; 0xFF is 0xE0-class too) -> dir; stop if the chosen
//     cell is 0xFF, or if the 2-ahead probe cur+CC/F454[dir*8] is 0xFF (the observed melee rest: one clear
//     cell from the victim), or a diag probe (CC/F455/F456[dir*8]) is 0xFF. Straight path 2-ahead 0xE0 ->
//     variant 0; else the diag probes pick curve variants 1/3 (left, side cell CC/F475) or 2/4 (right,
//     CC/F476) and the walker's cell advances to the diag cell. track = dir*8+variant -> $A517; the next
//     forbid $A548 = CC/F414[track]; facing $96DB = CC/F434[track]; cell $A53D = the chosen cell.
//   * per render frame (CF/EC78): while counter >= 0: live += CC/F494/F594[track*8 + (7-counter)] (2px/f
//     on the straight tracks), counter--. The stepper runs before the controller each frame.
```

Above `while (wave < 0x1F) {`:

```
// One pass per wave $94 = 1..1E (C1/4ABA-4B4A), then C1/4B4D: a pass that met the goal (`$92` != 0) goes to the
// backtrace with $94 still its wave -- tested before the frontier is swapped or $94 INCed, so a pass that both met
// the goal and wrote no new cell is still a path. Otherwise C1/4B66 `INC $94 / CMP #1F`: a dry frontier writes
// nothing more, and the flood runs out at 1F with `$92` := 80 (C1/4B71) -- no path: no backtrace, and the self
// mark 0x20 stays (C1/4B79 is the backtrace's). The arm (C1/5479-54A5) copies the grid whatever came out.
// Note: the goal test comes before the dry-frontier exit (a goal reached only from the last wave's cell).
```

Above `h->actPhysScript = 0;`:

```
// A PC physical runs its own script. C1/442C `LDA $CD5EC6,X` + `LDA $CE0000,X` load it as C1/4617 loads a tech's,
// and C1/4CA2 interprets it: the `1E 0A` super CE/D4C3 = `07 | 02 06 | 18 03 | 72 0D | 1F` walks to the victim
// (op 18, C1/542D), `7C` posts the weapon sound, `03 31` swings, `1E 2A` CE/D776 slides home, and the script's op 01
// ends the action. The route below (the op-18 walker outside the script, the arrival-anchored pose ladder, the sound
// and flash at observed offsets) runs only without a ROM. C1/4349 stages the weapon for op 7C/7D:
// $A4E7 = $1C48[CC/F83F[$AE91]] = $1C48[5 * seat].
```

Above `int gx = hx, gy = hy;`:

```
// Crit: the crit script's `1E 2B` super is CE/D795 = `0C | 02 26 | D0 | 98 02 28 | D1 | 1F` -- speed 4,
// loop the windup anim, hide the shadow, slide to resolver mode 0x28, show the shadow, pop. Mode 0x28
// is C1/780B's weighted point (2*self + 6*victim) >> 3 (CC/FB7F idx 4), and the slide is the same
// C1/6299 -> CF/F113 law every move op uses (battleSlideArmSteps). There is no box test in it (CF/F130-F193:
// the mm operand `02` only picks the Z-hop height, $A4AF).
```

Above `static int battleSlideArmSteps(int lx, int ly, int gx, int gy, int speed, int* stepX, int* stepY) {`:

```
// ---- The linear slide, shared by every move op (11/12/98/99/9A/9B; arm C1/6299 + C1/5135, apply CF/F113) ----
// The unit step is normalised on the dominant axis, not the Euclidean length (battle_tech_cyclone_choreography.md
// sec. 4.1/4.2), and the count truncates, so a slide can stop short (the script's `1B 19` snap then puts the
// combatant home):
//   C1/65BA  $DE = |dx|, $E0 = |dy| (8-bit, `EOR $D8 / SEC / SBC $D8`), sign flags $82/$83
//            dominant X: $A882 = (|dy| << 8) / |dx| (C1/00D7: 16-bit / 8-bit, x/0 = FFFF), $A880 = 0100
//            dominant Y: $A880 = (|dx| << 8) / |dy|, $A882 = 0100           then C1/664A negates per sign
//   C1/630C  count = dominant / speed (8-bit)          C1/6331  $A880/$A882 *= speed (C1/00A7, low 16 bits)
//   C1/63C9  $A8D4 = $A8FA = 0 -- the accumulators start at zero
//   CF/F04E  acc += step (16-bit) ; CF/F068 $1D0C = $A35D + acc-hi ; $1D23 = $A370 + acc-hi (8-bit adds)
// Returns the count; the steps are 16-bit two's complement, to be added to an accumulator seeded 0.
```

Above `int battleActStage3(CtBattleHost* h) {`:

```
// ---- The action pre-roll is the cost of the prologue's staging uploads (battle_enemy_anim_script.md) ----
// The action loop (C1/4090) runs a one-time prologue before its body reaches the script advance; `INC $A013` at C1/40A6
// heads it, so the $A013 0 -> 1 edge marks the dispatch. Both loaders converge on C1/4833:
//     C1/4836  LDA $987A / JSL CD0015      always      -> CD/1323: $CACF=0, $CAD0=4  \_ same body, CD/132E
//     C1/483D  LDA $987B / JSL CD002A      always      -> CD/1314: $CACF=4, $CAD0=6  /
//     C1/4850  LDA $987C / CMP #FF / BEQ ->C1/485B                 <-- the third upload is gated
//     C1/4857  JSL CD0018
// $987C is #FF from the dispatcher's `LDA #FF / STA $987C` (C1/431B) unless a config record fills it; the third upload
// adds about 12 frames (CT_ACT_PREROLL_ST3 against CT_PC_ACT_PREROLL). The pre-roll is 13 counted waits (every frame
// goes through `JSR C1/007E`) + U, the DMA packets the action's six sheets need (CD/3ED2 spins on $CA26, one packet a
// frame). Not ported: U per sheet; CT_PC_ACT_PREROLL stays 21 for the whole $987C == FF group, which is 3 frames early
// for the C0/C4 key (GATO's and most enemy physicals). Closing it needs the per-sheet packet count out of the walk at
// CD/3EFD..CD/3FAA.
// Returns the ROM's $987C for the action in flight.
```

Above `#define CT_FLEE_ACT_PREROLL   21`:

```
// The run-off action $79 (battle_flee.md 5.2 and sec. 8): its config CD/45A6[$79] carries $987C = $86, but the effect
// that index loads (D1:6240[$86] = two program ids, no sheet) has no wait in it: CD/0EF8 `JSR CD/0E9D / BCC ->CD/0F42`
// copies the four ids, `JSR CD/11B8` (a table copy) and returns at CD/0F8E; CD/0D33 then arms the slots (CD/15D5) in
// the frame C1/4841's wait returned in. So the pre-roll is the 13 counted frames + U = 8, a no-effect action's 21.
// The rule's cartridge, two scenes: the forest fixture's run-off opens ($A013) at f945, `$CA32` = 1 at f954 (open+9),
// `$5D9B` = 1 at f966 (open+21), `$A013` = 0 at f1151 (open+206); playthrough leg 107's at f11727 / f11736 / f11748 /
// f11933. (The 22 this was before is the cartridge off the rule: a lag frame in the load, the class the rule removes.)
```

Above `int battleActLoadWait(CtBattleHost* h) {`:

```
// U, counted (disasm/notes/sequence_table.md 11.10). Every frame is a CD/3E75 packet (one NMI each, CD/3E7D) or a
// C1/007E wait:
//   CD/0015 -> CD/1323: `$CACF = 0..3`, CD/132E `JSR CD/3E75` (1) then one $400 packet per sheet (4)  = 5
//   CD/002A -> CD/1314: `$CACF = 4..5`, the same for two sheets                                        = 3
//   CD/0018 -> CD/0D28 -> CD/0EBD, only with `$987C != FF` (C1/4850):
//     CD/0E9D: an id in {86, 7B..7F} carries clear -> CD/0F42 at once, no staging and no wait: CD/0D33's arm lands
//     in the frame the JSL was made in (measured for 86, the run-off, above; 7B..7F take the same branch)   = 0
//     else `$2A21 & 01` -> CD/0E79 + `LDA #1F / JSR CD/3E3B` (31), or `($2C66 | $2C67) & 04` -> CD/0E79 + `#0F` (15);
//     CD/0F33 and CD/0F3F one each (2); CD/0FD5 one per sheet (4); CD/0FF8 the $800 map (2)                     = 8 +
//     and CD/0D53's arm lands on the frame after the map's second wait -- the first of the twelve C1/007E waits to
//     the first op (CT_FX_LOAD_TO_FIRST_OP), not a frame of its own.
// The frames the builds spill over (CD/1368's 32-tile copies, CD/1001's blocks) are CPU work and not counted here
// (battle_fx_program_census.md sec. 8).
// The effect load's palette wait (CD/0EFD-0F25): with sheets (CD/0E9D set), `$2A21` bit 0 -> CD/0E79 + `LDA #1F / JSR
// CD/3E3B` (31 frames), else `($2C66 | $2C67) & 04` -> CD/0E79 + `LDA #0F` (15), else neither (0F28). 0 = no CD/0E79.
```

Above `static int battleWaitIsC110FA(CtBattleHost* h) {`:

```
// An action's frame whose wait is one of the C1/007E's that C1/10FA follows (C1/485B, 4864, 488D, the eight C1/4943,
// the script loop's C1/40B0 and the `$5D9B` wait's C1/40E1): from the first of the twelve waits to the first op
// (CT_FX_LOAD_TO_FIRST_OP) on. Before it the frames are CD/3E75's -- the sheets' eight packets and, with one, the
// effect load's -- and C1/4841's bare wait; the close's (C1/4116 on) are battleTypewriterHeld's. Not while a death
// routine runs (CD/0043's waits are CD/3E75).
```

Above `static int battleAnimOpLenRom(const uint8_t* rom, long romLen, int op) {`:

```
// ---- Anim-script interpreter: the action-timing layer (disasm/notes/battle_interp_verify.md T2, part 2 P2.B) ----
// At dispatch the anim selector $9877 (battleActionSpan, T1.C / sec. I) indexes the pointer tables CD/5FF0 (attack,
// C1/4535) / CD/61F0 (tech, C1/46EF) -> a multi-track bytecode in bank CD: two byte-swapped mask words, one 2-byte
// track pointer per set mask bit (loader C1/4562), then per-track opcode streams. The interpreter (C1/4CA2) dispatches
// each opcode through C1/7A6B (opcode*2) and advances the track by the opcode's length via C1/75BB (`E6 += A`, the
// `A9 len 4C BB 75` handler tail). The length and the handler address (the opcode's class) are read from the ROM.
// Not ported: the span's emergence. It is dominated by the 03/06/02 playAnim playback, whose per-frame duration is the
// sprite-anim/tile-streamer subsystem this project bakes (battle_anim.h); the derivable 20-pauses are a small part
// (0x34's PAUSE(80) + PAUSE(15) is why GATO-B outlasts GATO-A), and the per-anim playback durations are
// underdetermined. So the total span stays pinned per $9877; this parser makes the strike (1E) and ShowDamage (50)
// script-driven and checks that each attack script carries them. The interpreter drives when, the bakes drive what.
// Opcode length from the ROM handler's canonical advance tail (`A9 len 4C BB 75` = LDA #len / JMP
// C1/75BB). Returns len, or -1 if the handler uses a non-canonical advance (a few slide/move/palette ops
// that JMP to a shared helper -> resolved by handler address in battleAnimOpLen).
```

Above `switch (battleAnimOpHandler(rom, romLen, op)) {`:

```
// Handlers that branch into a neighbour's body, where the tail scan reads the neighbour's advance: op 5E (C1/5D12
// `LDA #80 / STA $8E / BRA ->C1/5CF3`) runs op 5D's body, whose own tail is C1/5D0D `LDA #01`, but the scan walks on
// over the BRA into op 5F (C1/5D18 `LDA #02`). 28 (C1/5840 -> 180A, tail C1/583B) and 2A (C1/5879 -> 1848, tail
// C1/5874) branch backwards the same way; their neighbours' 1 is right only by coincidence, so they are named here
// too (disasm/notes/battle_asc_ops_orbit_shake_offsets.md sec. 5.1).
```

Above `case 0x58DC: return 1;   // 2D        'LDA #01 / STA $CFFF / JMP C1/75BB' -- 0 operands`:

```
// ---- The PC-script set (bank CE, tables CD/5EC6 physicals + CD/5EF0 techs). Each length is the ROM's own
// advance (A at the handler's `JMP C1/75BB`), checked against the handler's `INY / LDA [$E6],Y` operand
// fetches (length == operands + 1). Several are invisible to the canonical `A9 nn 4C BB 75` scan above because
// an instruction sits between the LDA and the JMP (0x2D: `LDA #01 / STA $CFFF / JMP`) or the tail is reached by
// a branch.
```

Above `static int battleAnimOpLenAt(const uint8_t* rom, long romLen, long ip) {`:

```
// Opcode length at a site -- the only op whose advance depends on its own operand. C1/621B:
//     INY / LDA [$E6],Y / AND #0F / STA $80 / STA $81      ; n = operand & 0x0F
//     TDC / TAX
//   loop: LDA [$E6],Y / STA $53,X / INY / INX / DEC $80 / BNE loop     ; copy n bytes into $0053+
//     JSL CD/001B
//     CLC / LDA $81 / ADC #01 / JMP C1/75BB                ; advance = n + 1
// so `80` is a counted block: its first operand's low nibble is the byte count, and the whole opcode is
// 1 + n bytes. Every other opcode is fixed-width, so this wrapper just defers to battleAnimOpLen.
```

Above `static void ascCensusWalk(const uint8_t* rom, long romLen, long q, int depth, uint8_t* seen, char* order, int*`:

```
// ---- --asccensus (debug): the PC anim scripts' opcode census ----
// Every PC script the ROM can dispatch -- the techs (CD/45A6[tid*7] -> $9877 -> CD/5EF0), the consumables (CD/5C26[sub*7]
// -> CD/63F0) and the physical selectors (CD/5EC6) -- walked the way the interpreter walks them: the header's word-1
// mask (the $A0B3 = 0 dispatch) gives the tracks MSB-first, each track runs to its 00/01-class terminator, a `1E ss`
// descends into CE/0000[ss*2] and a `1F` returns (C1/56CC / C1/56FB). Lengths are battleAnimOpLenAt's -- the same
// function the live interpreter uses -- so an op it cannot size here stops the track there too. One line per distinct
// script: `asccensus <kind> <id> sel=<$9877> CE/<ptr> tracks=<n> ops=<hex,...> stop=<op@CE/addr|->`, the op list
// in first-seen order. tools/battle_asc_census.py classifies each op against battleAscTick's own cases.
```

Above `static int battleAnimParse(CtBattleHost* h, int sel, int isTech) {`:

```
// Walk the anim script for anim-selector `sel`=$9877 (isTech picks CD/61F0 else CD/5FF0), reading every
// byte from the ROM, and collect the structural facts the timing layer needs into h->anim*: hasStrike (a
// 1E), hasShowDmg (a 50), the derivable 20-pause frames on the span-determining (ShowDamage-terminated)
// track, the playAnim count, and -- for the V3 coverage report -- the set of opcodes each script uses.
// Returns 1 on a clean walk (every track hit a terminator / a known op), 0 if an unknown-length opcode
// stopped a track (traced; the pinned span + the current strike/popup behaviour are the safe fallback).
```

Above `int a0b3 = h->mem[0xAE94] & 0x40;`:

```
// $A0B3 selects between the two masks; they are alternatives, not additive (loader C1/4562-1459B,
// battle_span_emergence.md sec. 1.3): the `ASL $80` loop walks word 1 and `LDA $A0B3 / BNE` (C1:4566) skips each
// track load when A0B3 != 0, still advancing X past word 1's pointers (C1:4584 INX INX); then the tail (C1:458F
// `LDA $A0B3 / BEQ done`) runs the loop over word 2 only when A0B3 != 0. So the normal dispatch (A0B3 == 0) uses
// word 1 alone, and word 2's pointers follow word 1's in the header. (GATO's attack has no 1E on its word-1
// tracks; its hit is the claw pose and the 50 ShowDamage.)
// (This walk runs at the dispatch, ahead of C1/4099; the loader will see `$A0B3 = $AE94 & 40`, battleOpen409C.)
```

Above `else if ((op == 0xA9 || op == 0xA8) && role == 3) {`:

```
// The live-knock op (battle_ai_interp.md sec. 10d-e): a move-forward (A9/A8 dd, the shared arm C1/6AF0 /
// C1/69C3) on the victim role's track is the strike knock: the arm (writer C1:6B1D) walks the victim's live
// position (dd -> net dd-1 px, persistent) along the pre-aimed bearing ($A5AA, the `76 00 03 / 0C / A9 04`
// idiom). Only on the victim role's track: C1/69C3 / C1/6AF0 arm the mover of `$A014[$A010]`, the combatant of the
// role running the track (`LDA $A010 / TAX / LDA $A014,X / TAY` ... `STA $A639,Y`), so on role 0 it walks the
// attacker and on roles >= 4 (C1/6A2A, C1/6A99) an effect object (GATO's song has `A8 30` on all eight tracks and
// moves no PC). Role 3 = the confirmed primary victim ($A014[3]).
```

Above `static int battleTargetWalkable(CtBattleHost* h, int atk, int tgt) {`:

```
// The PC action span keyed on the resolved $9877 selector (battle_span_emergence.md sec. 2, battle_polish3.md
// sec. 3.1): each selector = one CD/5FF0 script with its own windup + 58 + tail. 0x00 Crono melee / 0x03 Marle close
// melee 125; 0x02 Marle ranged 137; 0x01 Crono crit 177; 0x0F Marle crit crossbow 146. Not measured: other selectors
// (Lucca 0x05/0x10, Frog 0x08/0x09, ...), which take the melee 125 (G7).
// C1/4A71's verdict for the physical anim selector C1/49FF: can the attacker walk to the target? The grid is CC/F110's,
// built just before (C1/4336 JSL): the arena image $7BFD copied to $7CFD, then 0x40 on the cell of every combatant whose
// $96F5,Y is set, Y = 0..10 (3..13 with $2989 bit 2). C1/4A71 then puts 0x20 on the attacker's cell and 0xFF on the
// target's (one row up when they share a cell, 4AA5-4AAD) and floods from the attacker: wave $94 = 1, 2, .. writes every
// free (0) neighbour -- up, down, left, right, the cell offsets F0 / 10 / FF / 01 with an 8-bit wrap -- and a neighbour
// holding 0xFF counts a touch in $92. A wave that touched ends the flood (C1/4B77 then traces the path, which this verdict
// does not need); one that did not starts the next, until $94 reaches 0x1F: `LDA #80 / STA $92` (4B71) -- unreachable, and
// C1/4A62 `LDA $92 / BPL` turns that into $9930 = 0. So the target must lie within 30 steps through free cells (e.g.
// the Dragon Tank's head and grinder take the far variant).
```

Above `const uint8_t* rom = CtBattleRom(NULL);`:

```
// battle_item_slice.md sec. 5: a PC item's selector = CD/5C26[(itemId-0xBC)*7][0] (the per-consumable config
// table, C1/475B); $AE93 = the item id. Tonic -> 0x01 -> CD/63F0[0x01*2] = 0x829C, the bank-CD/CE item script. Its
// playAnim playback is the sprite-streamer boundary (O3), so the span is pinned per item (battlePcItemSpan); it is
// not parsed as a CD/5FF0 attack script (Tonic's 0x01 would match Crono's crit there). The presentation (Crono
// raising the item) is not derived here.
```

Above `int cid = s[0x2980 + atk];`:

```
// battle_polish3.md item 3 / sec. 3: the PC physical anim selector is distance-gated. $AE92 = 1 -> C1/49FF
// ($9930 = 1 default melee; C1/2AE3 sets the threshold $9893 = 0x0640 = 40^2, then C1/2B49 computes dist^2 of
// the live foot positions -> $9872; out of range STZ $9930) -> selector C1/4340. The per-character weapon flag
// CC/F63C (01 00 00 01 01 01 01: Marle/Lucca ranged = 0, others melee = 1) decides what the walk test C1/4A71
// (battleTargetWalkable) adds: a melee weapon takes its answer whatever the distance said, a ranged one only
// when the distance said close. Selector: crit ($AE9B bit 7) -> CD/400E[cid]; else in range -> CD/4007[cid];
// far -> CD/4000[cid]. (Marle's 0x0F is her crit; her normal is 0x03 close / 0x02 far, the same damage.)
```

Above `BT_PCFACING(h, atk) = ctBattleFaceTab[battleAtan2Dp(s, d3, d4, d5, d6) & 0xFF];`:

```
// C1/4A31-4A3D `LDA $AE91 / TAY / JSR C1/0222 / TAX / LDA $C0F700,X / STA $96DB,Y`: the actor turns to its target
// as the action opens, whatever the verdict, a ranged weapon too. MEASURED, the rule's cartridge, playthrough leg
// 119 f20063: Lucca (C1,6F) shoots seat 3 (5B,39) -- `$96DB+2` 00 -> 02 at C1:4A40 on the frame `$A013` rises, and
// her poses are the facing-2 column's (B1 / B2 / B3 / EA; the port drew AB / AC / AD / E6, facing 0). The byte
// outlives the action: her next re-aim (C1/2F54, toward the nearest enemy) finds another facing, publishes, and the
// publish count `$9912` defers the next seat's visit -- the latch `$A098` and with it what C1/2986 leaves in `$9873`
// (resolver 17's stale read, an enemy's counter and its draw: disasm/notes/battle_pc_physical_script.md sec. 6).
```

Above `long arl = 0; const uint8_t* arom = CtBattleRom(&arl);`:

```
// Enemy attack: the $AE93 switch at C1/44AF, read from the ROM.
//   144AF: LDA $AE93 / BNE ->144E0
//   144B4: LDA $CD4926,X / STA $9877 ... (then $987A/$987B/$987E/$9881/$9884 -- a stride-6 record)
//   144E0: LDA $CD4F26,X / STA $9877 ... (the same six fields out of the other table)
// X is the enemy id * 6 (GATO 31 / 34, the Hetake 2D / 14, the Beetle 19 / 35). The enemy path goes through
// CD/5FF0 (writer C1:453C); the PC physical goes through CD/5EC6 into bank CE (battle_sfx_ops_inputs.md sec. 4.2).
```

Above `static int gPcTileHeld[3] = { -1, -1, -1 };`:

```
// C1/369A + C1/36A1 -- one tick every other render frame, then per seat:
//   136AC LDA $5DDE / BNE ->136BF          ; the defeat arm bypasses the dead check
//   136B4 LDA $5E4A,X / BMI ->13705        ; a dead PC has no ladder
//   136BF LDA $96F5,X / BEQ ->13705        ; an absent seat has none either
//   136C7 DEC $5DBD,X / BNE ->13705        ; the per-seat dwell countdown
//   136CC INC $5DC1,X / CMP #08 / BEQ      ; the cursor caps at 8
//   136E7 LDA $922D,Y / STA $5DBD,X        ; reload; 0 = terminator -> publish nothing, the pose holds
//   136F6 $967B = $9245,Y / JSR C1/1C4A    ; publish
// ---- A PC's cells are the tiles its seat has in VRAM, and the ladder's last pass is never uploaded ----
// C1/1C4A (the builder: `STA $9907,X`, the record's tiles into the seat's buffer at $7E:64AD..) does not reach VRAM:
// the NMI's CF/E3F8 does, `LDA $A013 / BNE skip / LDA $E5 / BNE upload` -- ONE group a call, by `$A4` (CC:F957 sources,
// CC:F967 VRAM words, CC:F977 sizes): group 0 is the three seats' tiles ($7E:64AD x $100 -> word $0080, $7E:66AD x $500
// -> word $0180). The ladder C1/3686 calls its stepper C1/369A 64 times (`LDA #40 / STA $5DC9`), alternately `INC $E5 /
// RTS` -- that frame's NMI uploads group 0 -- and the build pass, which ends `STZ $A4 / STZ $E5`; the 64th call is a
// build pass and the loop falls into C1/3695 `STZ $E5 / STZ $A4 / RTS`. A pose published on that last pass is in
// `$9907,X` and in the buffer, and on the screen only when group 0 is next uploaded. MEASURED on the rule's cartridge,
// playthrough leg 137 (the fight entered on Death Peak's summit, Magus on seat 1): his ready window publishes 5B on row
// f9133, 5C on f9153 and 00 on f9167 (C1:1C69), the ladder's last pass; `$E5` then reads 0 until row f10138 (CF:FCBC,
// the exit's CF/FBE5) and `$A4` steps on f10139 (CF:E479). VRAM words $0200-$02FF (his tiles 020-02F) are the same at
// f9160 and f9180, and his picture is the pose 5C's -- the cape spread -- for those 970 frames, where the port drew
// the record 00 at once (301 px a picture; legs 135 and 136 the same).
// gPcTileHeld[seat] is the pose the seat's tiles still are (-1: the published one), dropped by the next group-0 upload
// (the cartridge's picture f10140 is the first with the record 00, the upload on row f10139: the port's picture of that
// tick) or when a script publishes for the seat (its own upload, CF/E481 on `$A012`).
```

Above `memset(h->mem + 0x5D80, 0, 0x8D);                                 // CC/F06B-F073`:

```
// The WRAM the same routine clears (CC/F06B, M8/X8): `LDX #8C / STZ $5D80,X / DEX / BPL` = $5D80..$5E0C (the
// interpreter's $5D80 store file -- $5D9B is the background program's run flag -- and the ladder's own bytes),
// `LDX #0A / LDA #FF / STA $A014,X / STZ $A3D4,X / STZ $A4A4,X / STZ $A4AF,X / STZ $A0DC,X / DEX / BPL` (the
// eleven roles to FF; $A4A4/$A4AF/$A0DC are cleared below, $A3D4 is host state here), and `STZ $9876` (the
// script's end-action count).
```

Above `s[0x9853 + slot * 2] = (uint8_t)id; s[0x9854 + slot * 2] = r[6];   // $8C / $8D = the record's word (CC/EAD2)`:

```
// CC/EBE3-EBFA: the handler pass's reload $989F,Y = CC/F544[((period >> 1) << 2) + (step >> 1)] (`LSR / ASL /
// ASL / STA $82`, `LDA $98C2,Y / LSR / ADC $82 / TAX`), and the counter $9897,Y = it + $80 (the slot): GATO /
// Hetake 0x41 -> 0x20, Yakra 0x21 -> 0x10.
// CC/EBFD-EC0B: `LDA $80 / ASL / TAX / LDA $8C / STA $9853,X / LDA $8D / STA $9854,X` -- the enemy's id as a word
// (the loader's $8C, zero-extended), which C1/4497 indexes by.
```

Above `static void battleOpenAction(CtBattleHost* h, int atk, int reactive) {`:

```
// Open an action window: pick the target (a PC's target-selected slot; an enemy's AI decision,
// battle_interp_verify.md T1/P2.A), compute the deferred damage now (RNG draws at dispatch, keeping the draw order),
// and raise the action gate $95DB. $95D5 reads 0xFF through the whole action span for an enemy's window too, so
// no new turn opens while an action animates. The strike/apply and the timer reload happen in battleAdvanceAction;
// a no-target dispatch just reloads.
// `reactive` = 1: the when-hit counter dispatch (block 2, cond 1F gated by battleAiRunReactive). The counter is
// independent of the ATB (battle_counter_gating.md sec. 3), so a reactive no-op must not touch the timer.
```

Above `int isTech = 0, tgt;`:

```
// An enemy's chaos/berserk turn is an ordinary turn (battle_status_pipeline.md S9.5). C1/8657-866E's `BIT #04` is
// the counter path's test of the actor that just acted ($B3B7), not a turn gate (battleCounterGates). What changes
// an enemy's turn is its script: the eval's C1/B4AA swaps it -- (+21|+26) bit 7 (berserk) -> CC/8D08, else
// (+1E & ~+23) bit 2 (chaos, unless immune) -> CC/8D1E (aiB4AA) -- and a changed chaos bit makes C1/B0B6 put
// $B268,Y = FF, so the next turn's C1/8D34 finds no section chosen and only runs the eval (battleAiTurn).
```

Above `s[0xAD8E] = (uint8_t)tgt; s[0xAECC] = (uint8_t)tgt;               // (THE RE-DRAWN VICTIM)`:

```
// C1/8DF7-8DFF `TXA / STA $AD8E / TXA / STA $AECC / JSR C1/AD09`: the drawn PC is the victim list's first and the
// mask `$AE95` the animation's roles come from (CC/F186: `$A017`). MEASURED on the rule's cartridge, playthrough leg
// 29 (the fight from f778): the ball's turn chose Lucca (01) on f1422; she fell before it acted, and on f1686 the
// re-draw gives Marle (02): `$AD8E` 02 by C1:8DFB, `$AECC` 02 by C1:8DFF, `$AE95` 0020 by C1:AD31, so `$A017` is 02
// and the ball rolls to her. The port kept `$AECC` 01 and `$AE95` 0040 -- the script's target the fallen Lucca, the
// ball rolled the other way (up to 1378 px, f1724-f1800) though the hit landed on Marle.
```

Above `if (!battleIsPc(atk) && !reactive && h->mvPendAtk < 0) {`:

```
// Every non-reactive enemy action defers its window through the CT_BATTLE_ENEMY_THINK dispatch think, independent
// of position: no arrival gate and no walk are armed here (the movement program is battleSpanEndArm's cursor arm;
// battle_enemy_move_target.md, battle_facing_engine.md). The reactive counter has its own latency and opens below
// at once. PC actions dispatch immediately. One pending enemy dispatch at a time (mvPendAtk); the acting enemy's
// mode handler holds while pending (battleMoveTick).
```

Above `int areaRes = -1;`:

```
// C1/BB85 `STA $B2AE` / C1/BB88 JSR C1/C1DD -- the area pass runs before C1/BF79 (the MP, C1/D74F, the effect). A PC's
// C1/C1DD is the PC arm of battleEnemyVictimsC1DD's: `STZ $AF23`, C1/CB93's participants, $0C = the tech's area byte
// CC/1ACC[id * 2]; with one, C1/C586 (battleAreaC586, around participant 0's seat for C1/C78D). A pass that finds nobody
// (16-bit `$99C0` = FFFF, C1/C659-C668) with a PC attacker ($B18B < 3, C1/C66A) is C1/C66A-C6A6: `$AE91 = $B18B`, `$AE92
// = 02`, `$AE94 = $AE95 = 0`, `$AE96 = 10`, `$AE93 = 7D` with a third participant ($B2EC bit 7 clear), `7C` with a second
// ($B2EB != FF), else `7B`, then JSR C1/AC57 -- that action plays (CD/45A6[7B] = `7B 61 00 01 00 00 FF`) -- and C1/C72B
// `$AF23 = 1`, so C1/BB8B -> C1/BC5A after it: C1/BDB3's reloads, C1/BCF8's record clears. Nothing is spent (C1/BF79
// never runs). tools/caster_radius_dispatch_cmp.py compares it with the ROM.
```

Above `{ int area = (rom && techId < 0x75) ? CtRomByte(rom, 0x400000L, (long)(0x0C1ACC + techId * 2)) : 0;`:

```
// C1/C1DD's PC arm: the tech's area byte CC/1ACC[id * 2] ($0C) runs the area pass C1/C586 at the dispatch, on the
// positions of that frame (battleAreaC586): Flame Toss (group 0C, area 05) takes every enemy in the band from the
// caster toward the target. A shape the pass does not port leaves the group's own set.
// The radius techs (groups 12 / 1A, area 03) take the same pass: C1/C7A7 centres the radius C1/2701 on the
// action's target and rebuilds $99C0 before C1/C600 copies it, so the list the target select left is not used.
// The radius around the caster (groups 11 / 13 / 1B, areas 02 / 0A) is the same pass with C1/C78D: `$9605 = $00`,
// participant 0's seat, `$9607 = 10 / 19`.
```

Above `static void battleCounterLoopReturn(CtBattleHost* h) {`:

```
// Drain the reactive when-hit counter countdowns (disasm/notes/battle_counter_gating.md). On expiry the enemy's
// block 2 is dispatched via battleOpenAction(reactive = 1); a failed condition is a no-op that leaves his ATB alone
// (sec. 3). Held while the engine is busy (actActive), so the counter waits out any window in flight. One dispatch
// per hit. Only an enemy with a counter arms it (battleEnemyHasCounter).
// `decodeOnly`: the close's own pass (battleTickBody, right after battleAdvanceAction). The counters an action provoked
// are decided in its handler's tail, C1/8671-8819, before C1/881C's death scan (battleDeathScanNext), so a victim that
// does not counter does not hold a corpse's routine for a frame. Only the decode; the name box and the countdown are
// the frame's regular pass.
// battleCounterLoopReturn: the loop's last victim done with no action of its own, the handler returns into the loop --
// C1/8120's head on this frame, as after an action's end (the close deferred it while the counter loop ran).
```

Above `battleOpenWipe(h);`:

```
// ...and C1/4058 runs on this frame: `INC $A0FD / JSL CC/F06B` (CC/F0E6 restarts `$9931`, the phase of the
// counter's C1/10FA menu passes), then its two waits (C1/405F, C1/40A0) before C1/40A6. MEASURED, the rule's
// cartridge, playthrough leg 102 f6336: an action closes and enemy 4's counter decodes; `$9931` restarts on that
// frame (CC:F0E9) and `$A013` rises at f6338 (C1:40A9). The port wiped at the window's open, two frames late,
// and the counter's menu passes ran two frames early (a held Left switched the chooser at f6410, not f6412).
```

Above `#define ROM_ANIM_SPEED_TBL 0x0CF4BCu /* CC/F4BC[op-8]: the move SPEED ops 08-0F select (C1/4F54) */`:

```
// ---- Battle action script interpreter (C1/4CA2; disasm/notes/battle_enemy_anim_script.md) ----
// The machine that plays a battle action: up to 16 tracks, one opcode per track per frame unless the handler sets the
// continue flag $A00F (14CD7 `LDA $A00F / BNE 14CBF`). The frame cost is read from the ROM: battleAscOpFree scans
// the handler for `INC $A00F`, as battleAnimOpLenRom scans for the advance tail. The loader C1/4562 walks the header
// mask MSB-first (bit 15 = track 0). The track index is also the C1/762E resolver role `$A014,X`, filled by
// CC/F156-F1E6 (actor, co-actors, primary target, target list). Tracks >= 8 are effect objects ($A2B6/$AB5F), scratch
// points a script computes with; they never touch a combatant.
// It runs for enemy actions and for PC techs, items and physicals (bank CE scripts, C1/432C;
// battle_pc_physical_script.md), drives their foot, facing and pose, and where op 01 closes the action it sets the
// window's length. The pose engine (C1/423A + C1/424C) below gives each one-shot its duration.
```

Above `if (hd == 0x56CC || hd == 0x56FB || hd == 0x61EB || hd == 0x61F5) return 1;`:

```
// Note: the scan walks bytes, so an operand byte that reads as RTS/RTL/JMP misleads it. The handlers below are
// free, each checked by disassembly:
//   C1/56CC (op 1E)  `STA $A56B,Y` = 99 6B A5: the 6B stops the scan before the `INC $A00F` at C1/56F5.
//   C1/56FB (op 1F)  `LDA $A56B,Y` = B9 6B A5: the same; its INC is at C1/570E.
//   C1/61EB (op 7C) `LDA $CD6D4C,X` = BF 4C 6D CD, and C1/61F5 (op 7D) `LDA $CD6DAC,X`: the 4C reads as a JMP; the
//                    real `INC $A00F` is at C1/6213, after the JSL C7/0004.
// Every other handler is decided by the ROM walk.
```

Above `static void battleAscFootMark(const CtBattleHost* h, int c) {`:

```
// A teleport's write is the main loop's, after this frame's NMI movers: the compose read the foot as the movers left it,
// so that is what its copy keeps -- the foot just before the script's first write of the frame, not the frame's start.
// MEASURED on the rule's cartridge, playthrough leg 114 (Giga Gaia's hands): on f63099 the mover writes the left hand's
// `$1D2C` A0 -> 9F (CF/F07C) and the script 78 (C1:564D); OAM has the hand at 111 (9F's) on that picture, where the
// port's copy kept the frame's start, A0 (the whole hand a line low, 828 px).
```

Above `static uint8_t gFxPosScript;     // bit o: a script's teleport wrote effect object o's point this frame`:

```
// ...and an EFFECT OBJECT's point (C1/561F's other branch, a track >= 8: C1/5652 `LDA $A2B6 / ASL / TAX / LDA $80 / STA
// $A240,X / STZ $A241,X / LDA $81 / STA $A250,X / STZ $A251,X`). The teleport is the main loop's; the frame's compose
// ran before it, in the IRQ chain, right after the movers (CF/E750 .. CF/E8AF). So an object a script places is on the screen a picture after one its mover stepped. MEASURED on the
// rule's cartridge, the fair's recipe with A mashed, Marle's bolt (object 0): `$A240` A0 / 90 / 80 on rows f1906-08
// (CF:F4EA, the mover), B0 on f1909 (C1:565F, the script taking it back to the bow), A0 on f1911; the OAM's entry is at
// x 136 on picture f1909 (90: the row two before), 120 on f1910 AND f1911 (80), 168 on f1912 (B0: the row three
// before), 152 on f1913 (A0). The port showed the script's point with the mover's latency: B0 on f1911, the bolt at the
// bow a picture early (30 px; f830 the same in her first shot). battleFxPosScriptMark keeps the point of before the
// write for this frame's compose (the capture at the interpreter's end).
```

Above `static void battleAscFwdService(CtBattleHost* h, int t, int rel, int tr) {`:

```
// The move-forward mover, mode 2 of the per-frame service.
//   CF/F194 (a combatant; CF/F61F is the effect object's twin):
//     LDA $A19D,X / BNE done                       finished -> nothing
//     the foot's tile: $1D23>>4 == 0 or 0E, $1D0C>>4 == 0 or 0F -> finished (CF/F19B-F1B1, the arena's edge)
//     DEC $A639,X / BEQ finished                   the count -- and the tick that zeroes it moves nothing
//     $A311,X += $A324,X                           the accumulator += the speed (op 08..0F, CC/F4BC)
//     $1D23,X = $A370,X + trig($A34A,X, acc) ; $1D0C,X = $A35D,X + trig($A34A,X + 40, acc)   (CF/F9FB)
//   The service runs on the object's rate divider ($A2EB / $A2FE, CF/EFC9) and before the script's own visit
//   in the frame.
```

Above `static int battleAscA9Revisit(CtBattleHost* h, int t, int rel, int tr) {`:

```
// Op A9's own visit, C1/6B46-6B9A (a combatant role; C1/6C97 for an effect object, without the body test). A8
// has none of this: its visit (C1/6A1B) only waits for the service's finished flag. A9 re-visits every frame:
//     LDA $A19D,Y / BNE stop                        finished -> stop
//     $AE := 10; the point 16 px ahead along the bearing (C1/01F9 x2); its tile $7BFD[(y & F0) | (x >> 4)]
//     AND #C0 / BNE stop                            the grid, both bits, ungated
//     JSR C1/7C2B = C1/285A on the current foot, then C1/28B0: overlapping any body -> stop
//     DEC $A639,X / BNE stay                        the count again -- so an A9 04 walks one step
//     stop: TDC / STA $A337,Y ; advance (C1/6CEE)   the mover is off, the op is done (the frame is still spent)
// Called at the arm too (C1/6B43 BRA -> 6B46): an A9 01, or an A9 into a wall, moves nothing at all. Returns 1
// to stay parked, 0 to release.
// Op A2 (C1/6751, no operand) is the same walk with the count FF (C1/678F `TDC / ... / DEC A / STA $A639,Y`; the
// effect object's C1/68A5-68AD into $A644) and a visit that keeps only the first two tests -- finished, then the grid
// 16 px ahead (C1/679A-67D1; the effect object's C1/68BF-68FF on $A240/$A250) -- so it walks until the arena stops
// it. Blocked: `STZ $A337` / `STZ $A342` and C1/6916 `LDA #01` (its length); clear: `$A337` / `$A342` := 1 and
// C1/6911 `LDA #00` (park, the op re-runs next frame).
```

Above `static int battleAscCmbX(const CtBattleHost* h, int c) { return BT_LIVEX(h, c) & 0xFF; }   // $1D0C,c (the por`:

```
// C1/762E's mode table (`TAY / ASL / TAX / JSR ($79D3,X)`, 64 entries, `python tools/romdis.py 1762E 0x2E6 1 0`):
//   00-08 -> C1/7639  the live position of combatant $A014[mode]     (mode 0 = actor, 3 = primary victim)
//   09-11 -> C1/764A  that combatant's foot + its cursor offsets $9708/$9713 (its centre: `0C` = the victim's)
//   12    -> C1/767D  a bare RTS: $A2B0/$A2B2 keep the point the last resolve (or op) left there
//   13-15 -> C1/767E / 7686 / 768E  the midpoint of the actor ($A014) and role 3 / 1 / 2 ($A014,Y, Y = $84):
//                     `REP #21 / LDA $80 / ADC $84 / LSR` per axis, the positions zero-extended (16-bit, no wrap)
//   16    -> C1/76D8  the centroid of roles 0, 1, 2 ($A014-$A016): the 16-bit sum of the three $1D0C through C1/00D7
//                     (/ 3) into $A2B0 -- and $A2B2 := the same X sum / 3: C1/7739 reloads `LDA $80 / STA $B1 / LDA $81`,
//                     the X sum, where the Y sum sits in $82 (a ROM quirk, kept)
//   17    -> C1/774E  the point 0x18 px ahead of the running track's object: a combatant (`$A010 < 8`, X = $A014,X)
//                     `$AE = 18 / LDA $A34A,X / JSR C1/01F9` -> Y offset, `+40` -> X offset, added 8-bit to $1D23/$1D0C;
//                     an effect object (slot $A010 - 8) the same on $A355 and its $A250/$A240, the offsets zero-extended
//                     (`STZ $83 / STZ $85`) into a 16-bit add
//   18    -> C1/77D1  the literal (0x80, 0x80): `LDA #80 / STA $A2B0 / STA $A2B2` -- the arena's centre
//   19-1B -> C1/77DA  $99AF[mode-0x19] / $99B2[..] = that actor's dispatch position (its "home")
//   1C-23 -> C1/77EC  effect object mode-0x1C's position + its record's offsets
//   24-29, 32-3F -> C1/780B  the weighted point between two combatants (below)
//   2A-31 -> C1/7901  $5D80[(mode-0x2A)*2] pair    = a script-computed stored point
// Every mode but 12 stores its point into $A2B0/$A2B2 (battleAscResolve below does it for all of them); a combatant that
// is not there (a role of FF) returns 0 and the caller leaves the op inert.
```

Above `static void battleAscQuarterGoal(int lx, int ly, int* gx, int* gy) {`:

```
// C1/6549, ops 9C / 9D: the slide of 98 / 99 (their handlers C1/6299 / C1/672E are the same, and read the op back from $9895:
// `LDA $9895 / CMP #9C / BEQ / CMP #9D / BNE`, C1/62E4 for a combatant, C1/6425 for an effect object) toward a quarter of the
// way. Before C1/0222 (the bearing) and C1/65BA (the unit steps and the half-distance $84 the hop divides by), the goal
// ($D5, $D6) is replaced by the position ($D3, $D4) moved |d| >> 2 toward it on each axis -- the sign from the 8-bit
// subtraction's borrow, the distance `EOR $D8 / SEC / SBC $D8` then two LSRs -- and after C1/00D7's count
// (dominant / speed) comes `LDA $ABFE,Y / ASL / ASL / STA` (the effect object's $AC09): four quarters' worth of steps at
// the quarter's heading, and a hop whose half-distance is the quarter's, so the object bounces four times on the way
// (e.g. Frog's Water, tech 23: the drops `9C 00 0C` / `9D` on tracks 8-10, CE/2706, 2733, 2760).
```

Above `static uint8_t g_ascMvFree[16];`:

```
// Arm the linear slide every move op shares (C1/6299 -> CF/F113): count = dominantDist/speed, per-axis step =
// speed*delta/dominant, through an 8.8 accumulator seeded 0x80. Every move arm restarts the rate countdown at 1, so
// the first mover tick is the next frame: `LDA #01 / STA $A2EB,Y` (combatant, C1/6A04) or `STA $A2F6,Y` (effect
// object, C1/6AB5 / C1/6C73) right before setting the mode byte.
// A combatant's arm also turns it to face the way it is going: C1/51A6 (ops 11/12) and C1/6380 (98/99/9A/9B) both
// read `LDY $86|$80 / LDA $DB / TAX / LDA $C0F700,X / STA $96DB,Y` -- $DB is C1/0222's bearing from the foot to
// the goal, C0/F700 the facing table -- unconditionally, before the count is known (the effect-object bodies
// C1/5042 / C1/63FC have no such store).
// C1/5024-503F: on track 4 the slide ops arm the movers of every combatant of the list $A018 and leave by C1/512C (the op's
// length, no park): the track goes on while the mover runs (`$A337` is the other tracks' park, C1/5003-5013). 1 = this track's
// slide runs free. (A static: the host's struct is part of no state file, but this needs no member.)
```

Above `static void battleAscHopArm(CtBattleHost* h, int t, int lx, int ly, int gx, int gy, int mm, int down) {`:

```
// ---- The hop of a mode-1 slide (ops 98/99/9A/9B). Ops 11/12 arm mover mode 0 (C1/51C7 `STA $A86D,Y` = 0,
// CF/F03E: position only); C1/6299's arm sets mode 1 (C1/639D) and, for a combatant (C1/635F-63D5):
//     $AA04,X := $90 (the `mm` byte op 98/9A read into $90 at C1/629E; ops 99/9B read no operand, so it is
//               whatever $90 holds -- C1/4212, which the action loop calls every frame before the script
//               visits, exits with $90 = 06)
//     $B1 := mm == 2 ? 7FFF : FFFF ; $B3 := $84 = dominant distance >> 1 (C1/6605) ; C1/00D7 -> $B5
//     $A9B8 := $B5 ; $A920 := $AA3D := $B1 ; $A922 := $A96C := $A96E := $A9DE := 0 ; $AA2A := $8F
// and every service tick (CF/F0B3-F18E), `speed` times: rising -- $A920 -= $A9B8, a borrow zeroes it and turns
// to falling; falling -- $A920 += $A9B8, a carry reloads $AA3D and turns to rising; then the 32-bit height
// $A96C/$A96E += $A920 while rising, -= while falling. $04 = its third byte, and $A4AF := (mm ? h : 2h),
// negated unless $AA2A ($8F: ops 9A/9B) -- then on the count's last tick $A4AF := 0 (CF/F18B). (The 9B legs hop down.)
// An effect object hops too (C1/63FC's arm, CF/F503's tick): the same rule on its own arrays -- $AA1A (slot * 2) := $90, the
// decrement $A9CE, the velocity $A94C (slot * 4) and its reset $AA53, the height $A998/$A99A, the phase $A9F4, the
// direction $AA35 := $8F (C1/646E-651C) -- but the height is not a draw offset: CF/F5B1-F60B writes it straight into the
// object's point, $A250 = $A911 + $A37B (the slide's Y) - h, once when $AA1A is set and twice when it is 0, `+` when $AA35
// is set; the X is the plain slide's, and nothing zeroes the height on the last tick.
```

Above `static int battleAscAnimEntry(int id, int anim, int facing, int cursor, int* pose, int* dwell) {`:

```
// ---- Pose engine (C1/423A + C1/424C; disasm/notes/battle_enemy_anim_script.md) ----
// The playAnim opcodes only arm per-combatant state; this machine walks it:
//
//     C1/423A  for cmb in 0..10: if $A12F[cmb] != 0: DEC $A12F[cmb]      ; every entry's frame countdown
//     C1/424C  X = $A21F                                                  ; the round-robin cursor
//              scan 11 entries for the first with $A124[X] != 0 && $A12F[X] == 0 ; none -> RTS
//              if $A028 != 0 or $A012 != 0 -> RTS                         ; the per-frame publish gate
//              $A21F = X+1                                                ; one combatant advances per call
//              $A13A[X] += 1                                              ; the cursor
//              if $A150[X] != 0 { $A13A[X] = $A150[X]-1 ; $A124[X] = 0 }  ; the hold ops land here
//        loop: d = E4:[ptrB + cursor]
//              if d == 0 {                                                ; a zero dwell is the terminator,
//                 if $A124[X] == 2 { cursor = 0; goto loop }              ;   not a 0xFF pose
//                 $A124[X] = 0 ; RTS }                                    ;   one-shot ends here
//              $A12F[X] = d
//              $967B = E4:[ptrA + facing*stride + cursor] ; JSR C1/1C4A   ; publish
//              $A012 = 2                                                  ; block further publishes
//
// `$A012` is a countdown: `LDA #02 / STA $A012` on every publish (C1/430C), `DEC` once per frame in the frame
// handler (CF/E775; CF/E48D and C1/4133 clear it). So at most one pose is published every other frame, round-robin
// across all eleven combatants. `$A028` is the other gate (program op DE).
// A `03 aa` park lasts as long as its window: the op arms (mode 1, cursor 0xFF) and returns without advancing
// (C1/4D6F `CMP #01 / BEQ` -> RTS), so the track re-visits it every frame until `$A124` reads 0 (C1/4E41).
```

Above `battleAscPmBlockService(h);`:

```
// $A012's two steps down, once a frame each, the first in the NMI's tail, the second in the compose: CF/E481-E48D `LDA $A012
// / BEQ / CMP #01 / BEQ -> STZ $A012` -- no gate -- and CF/E764-E775 `LDA $A028 / BNE / LDA $A013 / BEQ / LDA $A012 / CMP #02 /
// BNE / DEC`. So a publish's 2 falls to 1 only with `$A028` clear and an action on, and from 1 to 0 regardless. MEASURED, the
// rule's cartridge, playthrough leg 114 (Giga Gaia's counter): the last publish f38848 (02), `$A028` rises at f38849 (01 by
// CF:E778), f38850 `$A012` = 00 (CF:E490) under `$A028` = 01, so the first publish after `$A028` falls (f39057) is on that
// frame. The port's one gated DEC left 1 through the gap and published a frame late, which turned the round-robin over.
```

Above `if (s[0x29BF + (cmb - 3) * 12 + 6] != 0) { h->ascPmMode[cmb] = 0; return; }   // no enemy staged in the slot`:

```
// The pose tables are the combatant's own, laid at the staging (C1/4283-42C9: the facing latch $96DB/$A214, $966E,
// $A2C8 and the pointer pair $A1FE,Y): nothing here reads the alive list $AF02. So a combatant off that list still
// plays its window -- playthrough leg 97, slot 6 (id 61) acts at f2382 with $AF02+6 = FF since f2359, and the
// cartridge publishes its anim 03 at f2386 (`$A21F` -> 0A), which takes the publish the victim's `06 03` then waits
// a frame for. Nor does it read the staged list $AF0D, which a script's removal clears too: playthrough leg 127, the
// Golem Boss's exit from the wing -- `$AF0D` = FF from f17042, then its exit action arms anim 01 and the cartridge
// publishes 00/01/02/01 from f17066 (`$A127` 02, the cursor `$A13D` 00-03), the boss rising with its arms spread; named by
// `$AF0D` the port stopped and drew its folded idle (1652-2057 px, f17069-f17125). So the tables are named by the id the
// staging wrote into the slot's stat block (block+0, FD/B438 -- the one battleEnemyGenRender draws with), and only a slot
// no enemy was staged into stops (its record `$29BF + 12k` +6, the renderer's own test).
```

Above `static void battleRoleVictims(uint8_t* s) {`:

```
// Load the dispatched script for the current action window: the C1/4541 header read + the C1/4562 MSB-first
// mask walk + the CC/F156 role/home filler.
// CC/F186-F1C9: the victims' roles from the dispatch's two masks (16-bit, bit 15 = combatant 0). $A017 = the index of
// $AE95's first set bit (0 when the mask is empty), closed by FF (`ORA #FF00 / STA $A017`); then every set bit of $AE99,
// combatants 0..0A in order, as `idx | FF00` at $A018,Y -- the list the track-4 ops walk, FF-closed by its own stores.
// $AC5C/$AC5D.. the same.
```

Above `h->ascRole[0] = h->actAttacker;`:

```
// Roles ($A014, CC/F156): 0 = the actor, 3 = the primary victim, 4.. = the rest of the target list, and
// 1/2 = the co-actors:
//     CF156  LDA $AE97 / STA $A015 / LDA $AE98 / STA $A016 / LDA $AE91 / STA $A014 / CMP #03 / BCS skip
//     CF16C  ASL / TAX / LDA $A015 / BPL +7 / LDA $CCFBC8,X / STA $A015     (and $A016 from CC:FBC9,X)
// A negative byte on a party actor becomes the other two seats (CC:FBC8 = 01 02 | 02 00 | 00 01); on an enemy
// it stays FF = unbound.
```

Above `{ uint8_t* s = h->mem;`:

```
// Role 3 is $A017 = the top bit of $AE95 (CF/F18A-F198), which C1/AD09 made from $AECC[0] -- the first of the dispatch's
// victim list (C1/C1DD -> $AD8E -> C1/BAEE $AECC), not the cursor's target: a group-01 heal's list is every seat in seat
// order (C1/C37B), so its role 3 is seat 0 whoever confirmed (battle_target_select_pc_side.md sec. 5.7).
// The ROM's own table (CC/F156-F1C9): $A014 = the actor, $A015/$A016 = the co-actors (a party actor's negative
// ones replaced from CC/FBC8), $A017 = the primary, $A018.. = the other targets, each list closed by FF -- the list the
// track-4 ops walk (op 25, the orbit/shake/offset ops on every target) and $AC5C, the same targets for the close's tail.
```

Above `static void battleAscTeleportList(CtBattleHost* h, int x, int y) {`:

```
// C1/561F with the track 4 (`CMP #04 / BEQ` -> C1/563B-564E): every combatant of the $A018 list, up to a byte with bit 7,
// takes the point -- `STA $1D0C,X / STA $1D23,X` each. Ops 19 / 1A / 1B all end there. The writes are the main loop's, so
// the compose's copy keeps each foot as it found it (gOamPosScript). MEASURED on the rule's cartridge, playthrough leg 114
// (Giga Gaia's hands): on f63099 CF/F07C (the NMI's mover) writes the left hand's `$1D2C` = 9F and C1:564D (this arm) 78;
// the port's ops 1A / 1B wrote and flagged `ascRole[4]` alone.
```

Above `static int battleFxSinScaled(const uint8_t* rom, long romLen, int ang, int r) {`:

```
// ---- CF/F9FB: r * sin(a), the $C0:F900 table --------------------------------------------------------------------------
// `REP #20 / ASL / ASL / AND #03FF / TAX / LDA $C0F900,X / AND #00FF` -- the table is read every 4th byte (256 entries, the
// magnitude 0..255 with 255 at a = $40); `CPX #0200 / BCC` -> negated for a >= $80 (a 16-bit two's complement). Then the
// hardware multiply: $00 = r, $02:$03 = the value; $04:$05 = r * low, $05 += r * high -- the 16-bit product's high byte
// is the answer (`LDA $05 / RTS`): (r * v) >> 8 in 8-bit two's complement (r = 12 gives +11 at a = $40, -12 at a = $C0).
```

Above `static int battleFxNear(int cx, int cy, int tx, int ty, int thr) {`:

```
// ---- CF/EFED-F01B: the effect-object mover, once a frame over the eight scratch objects -------------------------------
// `LDX #0007 / STX $C6` down to 0: `LDA $A342,X / BEQ` (the object is moving), `DEC $A2F6,X / BNE` (its rate countdown),
// reload `$A309,X`, then `LDA $A878,X / ASL / TAX / JSR ($F02E,X)` -- the mode the arm stored ($8F). Mode 3 (CF/F68D) is the
// orbit: unless done (`$A1E0,Y`), the angle `$AAA5,Y += $AADE,Y`, then $CC = r * sin(angle) and $CD = r * sin(angle + $40)
// (= cos) with r = `$AAF1,Y` (CF/F9FB above), `$A240,X = $AA7F,Y + $CD`, `$A250,X = $AA92,Y + $CC` (X = Y * 2, the
// object's screen X/Y, 8-bit adds), and the 16-bit count `$AAC3,X` -= 1 -> `$A1E0,Y = 1` at zero. The other seven modes
// are not driven from this table by the port (its FWD/slide ops keep their own state) -- a slot in one of them is named.
// The port mirrors the object's position into the track that owns it (slot Y = track - 8, C1/4C0F-4C92) so the scratch
// object draws where the cartridge's does.
// CF/F957: the movers' arrival test -- |$CC - $CE| < $D1 and |$CD - $CF| < $D1, each an 8-bit difference made absolute by
// `SBC / BPL / EOR #FF / INC A` (so a difference of exactly 0x80 stays 0x80 and never counts as near); $D0 = 1 when both hold.
```

Above `static void battleFxMode4(uint8_t* s, int y) {`:

```
// Mode 4 (CF/F6E2): op D2's hop-slide. Once the object is falling ($A9F4 at slot*2 != 0) it is tested against its goal
// $A38E/$A3A1 first -- within 0x18 px (then $AB0B is raised and the test tightens to 1 px), or within 1 px: $A1E0 is
// raised and the object stops for the frame. Otherwise the slide accumulators take their steps, and four sub-steps of
// the hop run: rising, the velocity $A94C (slot*4, seeded 7FFF) loses $A9CE (slot*2, = 7FFF / 80 = FF) each, a borrow
// zeroes it, sets the phase and raises $A1E0 (the apex is what op D6 waits on); falling, it regains $A9CE and a carry
// resets it to $AA53 and the phase to 0. Rising adds the velocity to the 32-bit height $A998, falling subtracts it. The
// position: X = $A8EB + $A368, Y = $A911 + $A37B minus the height's high word once ($AA1A set) or twice.
```

Above `static int battleMode7Turn(uint8_t* s, int headAt, int lockAt, int dirAt, int speed, int bearing) {`:

```
// ---- Mover mode 7: op 15's homing turn (combatant CF/F405, effect object CF/F884) ----
// Each tick (on the object's rate divider): first the arrival test CF/F957 against the goal the arm stored ($A383/$A396 |
// $A38E/$A3A1) with $D1 = 0x10 -- within 16 px on both axes the done flag ($A19D | $A1E0) is raised and nothing moves.
// Else CF/FA43 takes the bearing $AC52 from the object to the goal (C0/F300, C1/0222's: battleAtan2), and the heading
// ($AC11 | $AC1C) turns toward it one unit at a time, up to `speed` units ($A324 | $A32F) -- +1 per unit when the arm's
// direction byte ($AC37 | $AC42) is 0, -1 when it is 1; the unit that lands on the bearing raises the lock ($AC24 | $AC2F),
// and a locked heading is the bearing from then on. The facing follows the heading (C0/F700 -> $96DB | $A230), and
// the object steps `speed` px along it (CF/F9FB with r = speed): a combatant's $1D23/$1D0C 8-bit, an effect object's
// $A250/$A240 16-bit with the offsets sign-extended -- whose high byte, when negative, reads back as position 0 next tick
// (CF/F888-F8A3 `LDA $A241,Y / BPL / TDC`).
```

Above `static void battleCmbMode4Frame(CtBattleHost* h) {`:

```
// The combatant mover's mode 4 (CF/F23D, from CF/EFAF's loop over $A337-live combatants with the rate countdown $A2EB
// reloaded from $A2FE): the same machine on the combatant arrays -- phase $A9DE (cmb*2), goal $A383/$A396, arrival 0x10 px
// (and the draw offset $A4AF already back within 0x18 of the ground) then 1 px with $AB00, steps $A888/$A8AE into
// $A8D4/$A8FA, velocity $A920 (cmb*4) / decrement $A9B8 / reset $AA3D, height $A96C, done $A19D; the position $1D0C/$1D23
// = base $A35D/$A370 + the high bytes, and $A4AF = -height's high word once ($AA04 set) or twice. The port's own field
// movers (modes 0/1 of ops 11/12/98..) do not go through here; only a mode-4 arm does.
```

Above `if (!h->composeHeld && X < (int)sizeof h->fxObjMatCmp) h->fxObjMatCmp[X] = s[0xA3DF + X];   // (THE ORBIT'S DE`:

```
// The compose that follows in the same IRQ chain reads this byte as the mover just left it, like the point it
// moves (the tick's head latched the matrix before the movers). MEASURED on the rule's cartridge, playthrough leg
// 150 f27599-f27600 (two flames round Magus, objects 0 and 1): object 1's first step writes `$A3EB` = 41 and its
// OAM entry is behind Magus's cells on that picture (entry 13 at (111,63), after his 8-11; the picture before had
// it in front, entry 8 at (111,71)); the port drew it in front for one more picture (13 px).
```

## src/core/battle/battle.c (rc_battle_4.py)

Above `static void battleAscFlashOn(CtBattleHost* h, int t, int k, const uint8_t* rom, long romLen) {`:

```
// C1/5DDC (op 69 after its operand is read, and op 6C's ON arm): `$993C := 08` for the combatant of track t (< 4:
// `$A014,t`) or for every entry of the `$A018` list (t >= 4, up to its FF); then the colours: k picks D1:4D90[k*24],
// twelve words into the live page at $2382 (OBJ palette 4, colours 1-12) and colours 13-15 := FFFF (C1/5E1D-5E51).
// When a lit combatant is part of the arena (`$99D2` set and `$A08C,X` non-zero; on the track path only an enemy,
// C1/5DEA `CMP #03`), the same twelve words are also repeated over the live page from word `$99D3` up to word $80
// (C1/5E58-5E7A).
```

Above `void battleFxAnimTableLoad(CtBattleHost* h) {`:

```
// ---- Effect objects' animation: C1/48EC's table, CC/F278's service, CC/F1E7's palette cycle ----
// C1/48EC, at the effect load (C1/4861, after CD/0018): `$A280 = $9885` (the tech's animation set in bank CE, the config's
// word) and a walk of its 4-byte records: a record whose byte 0 has none of bits 7-5 is a frame; bit 6 alone closes a
// facing group -- `$A2A0[anim]` := the group's length counting that record; bit 7 closes the animation (bit 5 alone
// closes it too, with `$A2A0[anim] = 0`), and the record after it opens the next: `$A280[++anim*2]` (16 of them).
```

Above `static void battleFxObjFrame(CtBattleHost* h, int o) {`:

```
// CC/F2A9: object o's next record. X = cursor*4 + facing * (groupLength*4, 8-bit) + base (CC/F365 is the 8x8 product
// through $4202/$4203); the cursor wraps FF -> 0, and a latched object ($A1C8) is switched off at that wrap -- it shows
// its first record and stops. Record = [frame | end bits, dx, dy, dwell | bit 7 = the one-cell frames 32..47]: the
// dwell into $A1B0, dx/dy sign-extended into $A260/$A270, and an end record (any of bits 7-5) either restarts a loop
// (mode 2: cursor FF) or switches the object off and marks the frame 80.
```

Above `static void battleAscMoverFrame(CtBattleHost* h, int rel, int tr) {`:

```
// The tracks' own movers tick with the others, before the script. The slides (ops 10-12, 98-9D, D3: mover modes 0 / 1) and
// the move-forwards (A8 / A9 / A2: mode 2) keep their state in the port's per-track fields, but in the ROM they are the same
// CF/EFAF loops as every other mode: the NMI chain's CF/E748 `JSR CF/EFAF` -- the combatants 10..0 (CF/EFBD), then the
// effect objects 7..0 (CF/EFED), each gated only by its own moving flag ($A337 / $A342) and rate countdown ($A2EB / $A2F6)
// -- runs before the main loop's iteration, so C1/4212's bound points (C1/40C1), every resolve a track makes and every
// track's visit see this frame's step. The loops also ignore the tracks' own gates: an effect object keeps moving under a
// ShowDamage (C1/4C07 holds only the effect tracks), and its visit finds the done flag when the track runs again.
```

Above `static uint8_t gPassFeet[22]; static const CtBattleHost* gPassFeetHost; static int gPassFeetFrame = -1;`:

```
// The feet as the script loop's menu pass reads them. C1/40B0-40D1 is `JSR C1/007E` (the wait) / `JSR C1/423A` / `JSR
// C1/10FA` (the pass, C1/40B6) / CC/F278 / CC/F1E7 / C1/4212 / CC/F110 / C1/283D / `JSR C1/4BBE` (the tracks, C1/40CB):
// the pass runs BEFORE that iteration's script ops, so a foot a track writes ($1D0C,X / $1D23,X: op 19's C1/5631 and
// C1/5636, the orbit arm, ...) is first read by the next pass -- four frames on, CF/E73B's one request in four. The
// port runs the tracks first (battleAdvanceAction) and the pass after (battleTickBody's `wasFrozen` branch), so the
// pass takes the feet as they stood here, at the tracks' entry: after the NMI's slides (CF/EFAF, which the ROM's pass
// does see) and before the first op. MEASURED on the rule's cartridge, playthrough leg 119 f18059 ($9931 = 3C, a
// request frame): C1/1115 reads `$1D23` = 6F, C1/4BBE is entered with 6F, then C1/5636 stores 4E (track 3, Crono); the
// bracket moves on f18063's pass. Statics, keyed on the host and its frame (the raw savestates keep CtBattleHost's layout).
```

Above `int mvFree = g_ascMvFree[t];                                    // (a free slide never holds its track, its la`:

```
// A parked move op keeps its cursor. The arm (C1/5008 / C1/63E3: `$A337 := 1`, `$A3A9,X := $8E` = the op's own
// length) ends with `LDA #00 / JMP C1/75BB` -- the cursor stays on the op -- and every later visit re-tests
// the service's finished flag: clear, advance 0 (C1/653B); set, `STZ $A337` and advance by $A3A9 (C1/63F0 ->
// C1/6540). The finished flag is the service's (CF/F03E mode 0, CF/F087 mode 1; CF/F4B2 / CF/F503 for an
// effect object): each tick steps and decrements the count, and the tick that zeroes it sets $A19D. A count that
// is already zero steps nothing and sets $A19D on its first tick (CF/F045 `LDA $ABEB,X / BEQ ->F081`, CF/F091
// `LDA $ABFE,X / BNE / JMP CF/F18B` -- which also zeroes $A4AF) -- so a zero-step slide still parks one tick.
// (Slide-mid's arm, C1/7235, parks nothing: its count runs without $A337 and a later wait-move op holds the track.)
// The tick (the rate divider CF/EFC2 / CF/EFF2 and the step) is battleAscMoverFrame's; what runs here is the op's
// own visit, on the done flag the tick left.
```

Above `if (h->ascFwdOp[t] != 0xA8 ? battleAscA9Revisit(h, t, rel, tr) : !h->ascFwdDone[t]) continue;   // stay parked`:

```
// The service (mode 2, CF/F194 / CF/F61F) runs on the object's rate divider and moves the object (in
// battleAscMoverFrame, before the tracks); the op's own visit runs every frame after it -- A8's only waits for
// the finished flag, A9's re-tests the way ahead and counts down again, A2's re-tests the grid ahead
// (battleAscA9Revisit). A release costs the frame like every visit (C1/6CEE has no `INC $A00F`), so the next op
// runs next frame -- hence the `continue` either way.
```

Above `{ int y = t - 8, x2 = y * 2; uint8_t* s = h->mem;`:

```
// C1/6F31: $80/$82/$84 = a/b/c, $A2B0/$A2B2 = the stored point $5D9E/$5D9F, $8E = 4; C1/6D10 `$8F = 3`; a track
// >= 8 takes C1/6E8F with Y = $A2B6 = track - 8 (C1/4C0F-4C92). Arm (the object idle, `$A342,Y` = 0): b == FF ->
// b = $A5B5,Y; $AA7F/$AA92 = the centre; a bit 7 clear: angle $AAA5 = b - speed, step $AADE = speed; set: angle =
// b + speed, step = -speed (speed = $A32F,Y, the op-08..0F byte); $AAF1 = a & 7F (the radius); $A2F6 = 1; $A878 =
// $8F = 3 (the mover's mode); $A1E0 = 0; the count $AAC3 (16-bit at Y*2) = ($40 * c) / speed (C1/0089 multiply,
// C1/00D7 divide, x/0 = FFFF); $A342 = 1; then C1/6F27 `LDA #00`: the op stays. Revisit (`$A342,Y` set, C1/6F1A):
// `$A1E0,X` clear -> stay; set -> `STZ $A342,X` and C1/6F2C advances by $8E = 4. A combatant track (< 8) took
// C1/6D25 above (battleAscOrbitCmbArm: the same fields at the combatant's index, $A19D as the done flag).
```

Above `{ uint8_t* s = h->mem; int gx, gy;`:

```
// C1/705A: resolve(tt) -> $A2B0/$A2B2 (C1/762E); a track >= 8 takes C1/7138 (the scratch object $A2B6), track 4 nothing
// (C1/7135), else the combatant $A014[track]. Both: $D3/$D4 = the position (kept as the base $A35D/$A370 or $A368/$A37B),
// $D5/$D6 = the point; C1/0222 (the bearing $DB, kept by the scratch arm as $A355 + its facing $A230); C1/6671: $A880/$A882
// = 4 * the signed deltas, $AAF9/$AAFA = the midpoint with Y raised by 0x40 (floored at 0), $AAFC = 0x24; both steps
// scaled by the speed ($A324,cmb / $A32F,slot, C1/00A7's low 16 bits); $B5 = 7FFF / 80 = FF (C1/00D7) = the decrement;
// then the arm: goal, rate countdown 1, mode 4, done/phase flags 0, steps, velocity 7FFF (+ its reset copy), the
// accumulators and the height 0. C1/7209 `LDA #02`: advance 2.
```

Above `{ uint8_t* s = h->mem;`:

```
// C1/720E: $A2B0/$A2B2 = $AAF9/$AAFA; track 4 nothing (C1/7241); a combatant: C1/5135 (the 11/12 slide arm: base, C1/0222
// + facing, C1/65BA, count = dominant / speed, steps * speed) then `STZ $A337,X` and C1/7313 with $A324,X; a scratch
// object (C1/7244): $D3/$D4 = $A240/$A250, C1/0222 -> $DB, C1/65BA ($A880/$A882 = the 8.8 unit steps, $AAFE = the dominant
// distance), $ABF6 = dominant / $A32F,Y (C1/00D7), steps * $A32F,Y (C1/00A7), $A355 = $A5B5 = $DB, $A230 = its facing,
// goal, rate 1, mode 0, $A31C = 0, $A1E0 = 0, base = the position, steps and zeroed accumulators, then C1/7313 with
// `LDA $A32F,X` -- X is the slot * 2 there (C1/72E3 `TYA / ASL / TAX`), read as the ROM reads it. C1/730E: advance 1.
```

Above `{ uint8_t* s = h->mem;`:

```
// D4 first spends the 16-bit timer $AAFC (D5: $AAFE) -- `LDA / ORA / BEQ` then `SBC #01 / SBC #00`, park (C1/73A3
// `LDA #00`) -- and both fall into D6 at zero. D6: an effect track (`$A010 >= 8`, C1/738E) `LDA #01 / STA $A342,X`
// (the object stays live for the mover) then `LDA $A1E0,X / BEQ park`; done -> `STZ $A342,X / STZ $A1E0,X` and
// C1/73A8 `LDA #01 / JMP C1/75BB` (advance 1, the frame spent). A combatant track (C1/7373): `$A337,X = 1`,
// `LDA $A19D,X / BEQ park`, done -> both cleared, advance. The port keeps a combatant's mover state in its own
// fields (a slide's steps, a FWD's count, the hop): $A19D is set when those run out, so that is the test here.
```

Above `long sp = ROM_ANIM_SPEED_TBL + (long)(op - 8);`:

```
// The speed opcode sets two halves. C1/4F54 indexes `X = $9895 - 8` into both tables and stores both, on
// either arm of its track split:
//     track < 8 (a combatant, Y = $A014[track]):  $A2FE,Y = CC/F5BC[X]   $A324,Y = CC/F4BC[X]
//     track >= 8 (an effect object, Y = $A2B6):   $A309,Y = CC/F5BC[X]   $A32F,Y = CC/F4BC[X]
// (C1/4F6B..4F76 and C1/4FAC..4FB7; the `== 4` arm loops the same pair over every victim.)
// CC/F4BC is the step, CC/F5BC a per-object rate divider; for ops 08..0F:
//     step  01 01 01 02 04 08 10 20
//     rate  04 02 01 01 01 01 01 01     ->  0.25 0.5 1 2 4 8 16 32 px per frame
// The divider lives in the mover's own loops (CF/EFC2 for the 11 combatants, CF/EFF2 for the 8 effect
// objects: `DEC $A2EB,X / BNE skip / LDA $A2FE,X / STA $A2EB,X` then the mode dispatch), so it gates every
// mover mode, slides included.
```

Above `int c = (t < 8) ? h->ascRole[t] : -1;`:

```
// `$A324,X = $98BF,X / $A2FE,X = $973F,X` for the track's combatant ($A014[track]; track 4 loops its $A018
// list, an effect object is left alone), then `LDA #01 / JMP C1/75BB` -- the frame is spent. The pair is the
// staging's: a PC seat is speed 2 / rate 1 (CC/E3DE-E3EC), an enemy the E4/F600 record's byte +9 -- & 7 into
// $98C2,Y, >> 4 into $9742,Y (CC/EBCC-EBE0; $98BF + cmb / $973F + cmb for cmb 3..10), which the port holds as
// mvPhaseStep / mvSegPeriod. The PC physical's walk super CE/D4C3 opens with it.
```

Above `int cs[11], nc = battleAscCmbs(h, t, cs);`:

```
// C1/588D `STZ $A4A4,X / STZ $A4AF,X` (the list's twin C1/5895-58A0 on track 4): the main loop's stores, after
// the frame's compose (CF/E778, the NMI's service), so the zeros are on the picture a frame later -- held for
// the compose like ops C4 / C5's step. MEASURED on the rule's cartridge, playthrough leg 92 (the Flea's
// orbit, mode 3, around Frog): the orbit service CF/F211 / CF/F21D writes `$A4AF` / `$A4A4` 0C / 1D (Frog)
// and F3 / E2 (the Flea) on row f85773 and op 2B zeroes them on row f85774 (C1:5893); the cartridge's OAM
// keeps the f85773 offsets on pictures f85774 AND f85775 and has both at the centre on f85776. The port's
// compose took the zeros on f85774: both a picture early (1784 px).
```

Above `if (t == 4)`:

```
// ...and on track 4 the byte goes to EVERY entry of the target list: C1/6267 `CMP #04 / BNE` -> C1/627A
// `TDC / TAX / LDA $A018,X / BMI out / TAY / LDA $80 / STA $A5AA,Y / INX / BRA` (tracks 5-7 take their own
// entry, `$A014,X`). MEASURED on the rule's cartridge, playthrough leg 158 (the form past the shell, its
// action 38 on the whole party): C1/6287 stores C0 at `$A5AA`, `$A5AB` and `$A5AC` on f14564, and the hit's
// shudder (CF/F36x, a radius along the heading) lifts the three PCs 4 px together; the port stored the first
// entry's alone and the third PC shook along a stale heading (15: +3,+1 -- 484 px on the frames of the lift).
```

Above `int lx, ly; battleAscGetPos(h, t, &lx, &ly);`:

```
// The same move ops, taking their target from the stored point $5D9E/$5D9F instead of a resolved mode;
// the ROM shares the body:
//   C1/4FD1 (op 11) `LDA $5D9E / STA $A2B0 / LDA $5D9F / STA $A2B2 / LDA #01 / STA $8E`
//                   then BRA into C1/4FED, which is op 0x12's own body past its resolve.
//   C1/672E (op 99) the same two loads, `LDA #02 / STA $8E`, then JMP C1/62AA = op 0x98's body.
//   C1/674A (op 9B) `LDA #01 / STA $8F` then JMP C1/6730 = straight into op 0x99.
// (E.g. Cyclone's spin super CE/D61C: eight legs of `49 1E +-0x1E` / `49 1F +-0x1E` + one of these ops.)
// $8F (set by 0x9A/0x9B, cleared by 0x98/0x99) is the hop's direction (CF/F149 `LDA $AA2A,X`), and
// 99/9B's hop amplitude is the stale $90 -- both ported in battleAscHopArm; op 11 is mode 0, no hop.
```

Above `uint8_t* s = h->mem;`:

```
// Every visit runs the handler from the top: `$82 = hh`, resolve(tt) -> $A2B0/$A2B2 (C1/762E), `$8E = 3`; then the
// track split. Arm (the object not moving: $A337 | $A342 clear): the bearing $DB from the object to the point
// (C1/0222), the start heading $82 = hh, or the object's own heading ($A5AA | $A5B5) when hh = FF, kept in $AC11 |
// $AC1C; C1/53B0's turn direction into $AC37 | $AC42; the rate countdown 1, mode 7, the phase / done / lock bytes
// 0, the goal $A383/$A396 | $A38E/$A3A1 = the point, moving := 1 -- and the op parks (C1/53A6 `LDA #00`). An
// effect object's arm also zeroes its position's high bytes (C1/534B-534E). Revisit: done ($A19D | $A1E0) ->
// moving := 0 and C1/53AB advances by $8E = 3; else park. Every arm and visit costs the frame (no INC $A00F).
// Track 4 arms every member of the $A018 list and advances once none is still moving (C1/52A7-5330).
```

Above `int c = h->ascRole[t], fac = -1, sx, sy;`:

```
// `72 tt`: the track's combatant's $96DB := the latch $A2B4 after the C1/75CC mode table (C1/79A1) ran on tt:
//   00-09  C1/75D7  $A2B4 := role[tt]'s own facing ($96DB[$A014[tt]])
//   0A-13  C1/75E3  $A2B4 := faceTab[atan2(self, role[tt-0x0A])] -- `72 0D` = face the victim, `72 0A` the actor
//   14-17  C1/760A  $A2B4 := the literal facing tt-0x14
//   18     C1/7612  $A2B4 := faceTab[atan2(self, (0x80,0x70))]
//   19-21  C1/7639  a POINT only ($A2B0/$A2B2 = role[tt]'s place); 22-23 C1/764A the same plus $9708/$9713
// and C1/6006 / 6029 / 604E `LDA $A2B4` stores the latch whatever the mode: a point mode puts back the facing the last
// mode wrote. Those four routines are its only writers and op 72 its only reader (the ROM's every STA/LDA $A2B4), so
// the port keeps it in the WRAM image. MEASURED, playthrough leg 92 f49146-f49216 (the Flea fight): Frog turns LEFT
// on the cartridge on such a store; read as inert, the port left him facing right (mirrored, ~70 frames).
```

Above `case 0xA4: case 0xA5: {`:

```
// `A4 rr dd` (C1/691B) arms the afterimage, `A5` (C1/69BA) clears it: for the track's combatant ($A010 < 4:
// $A014,X) or every member of the $A018 list (4..7; 8 and up do nothing, C1/692E), $AB67 = rr (the record
// period), $AB7D = dd (the draw period), $AB72 = $AB88 = 1, the four x / y history slots = $1D0C / $1D23 now,
// $A192 = $8F (3 on, 0 off). A5 runs the same body with $8F = 0 and the $80/$81 an earlier op left (C1/69BA
// `STZ $8F / JMP C1/692B`) -- unobservable, the records it writes are only read while $A192 is set.
```

Above `case 0x02: {                                                 // loop (C1/4D04): arm and move on`:

```
// ---- playAnim. These arm the pose engine above; the displayed cells are its business, and the
// opcode's only other effect is whether it parks its track. Every variant is the same C1/4D08 body
// with a different mode and a different "already armed" latch:
//   02 aa       C1/4D04  mode 2 (loop)      -- no latch, advances immediately (no park)
//   03 aa       C1/4E22  mode 1 (one-shot)  -- latch $A145; re-visits until $A124 reads 0
//   04/05/06 aa C1/4EA2  mode 1 + $A150 = 1 -- so the tick forces cursor 0 and clears the mode:
//                                              one pose, then release
//   26 aa nn    C1/577D  mode 1 + $A150 = nn -- the same, holding entry nn-1
// The arm is C1/4D08's: tracks 0-3 arm their own combatant ($A014,X, C1/4D1B), track 4 arms every member
// of the $A018 list (C1/4D79 `LDX $8C / LDA $A018,X / BMI done ... INC $8C`) with the same mode. The body
// never writes $A150: the parking wrappers latch and hold $A018[0] alone, so the rest of the list plays
// the anim through (disasm/notes/battle_playanim_list.md).
```

Above `int c = h->ascRole[t];`:

```
// The latch, the hold and the 04-06 wait belong to one combatant: the track's own ($A014,X) on 0-3,
// $A018[0] on track 4 (C1/4E4F / C1/4ECF / C1/57B6 `LDA $A018 / TAX`). The arm walks the list (above).
// Track 4 differs in two more places, both read off the wrappers:
//   03 / 26 wait until every member's $A124 is 0 (C1/4E62-4E70 / C1/57CB-57D9 `LDA $A018,Y / BMI /
//     LDA $A124,X / BNE RTS / INY`); 04-06 wait on $A018[0] only (C1/4EE2-4EE9).
//   03 / 26 advance without clearing their latch (C1/4E72 / C1/57DB go straight to `LDA #n / JMP
//     C1/75BB`), so $A145 / $A150 of $A018[0] stay set; 04-06 clear it (C1/4EEB STZ $A150,X), as every
//     0-3 wrapper does (C1/4E46 / C1/4EC6 / C1/57AD).
```

Above `case 0x61: case 0x62: case 0x63: case 0x64: {`:

```
// ---- The victim's white flash. Both edges are opcodes, not a host timer.
// op 0x69 = C1/5DD3: `LDA $A010 / CMP #04 / BCS ->5E01`; track<4 -> `TAX / LDA $A014,X / TAX` then
// C1/5DFA `LDA #08 / STA $993C,X`; track>=4 walks the target list $A018,X storing the same 08 to
// $993C,Y. Free (C1/5E7F `INC $A00F` is on every path, the enemy-CGRAM half short-circuits at 5E54),
// len 2. op 0x6A = C1/5E87: same track split, C1/5EA8 `LDA $9888,X / STA $993C,X` -- the restore.
// It has no `INC $A00F`, so it costs one frame; `len`/`isFree` come from the ROM scan
// (battleAnimOpLenAt / battleAscOpFree).
// ---- The palette cycles (C1/5D93, ops 61-64 = cycle k): $A3C5 = the period, $A3C9 = the first record, $A3CD
// = the last, $A3C1 = 1, $A3B9 = 1 (live), $A3BD = FF; free, four bytes. Ops 65-68 (C1/5DC1): cycle k off, free.
```

Above `case 0x6C: {`:

```
// ---- The blink, op 0x6C = C1/5F13 (`6C k n`, three bytes). `$8E = 3`; with `$5D80 == 0` it is op 6A's body
// (C1/5E8B) and advances 3 -- the loop's exit. Otherwise an effect track (>= 8) just advances 3 (C1/5F95);
// track 4 walks the $A018 list and any other track takes its own combatant: per combatant X, a non-zero
// `$A17C,X` counts down (C1/5F3E); a zero one reloads to n, clears `$8E` and flips `$A187,X` -- to 1: op 69's
// body from C1/5DDC with k (free: INC $A00F, advance $8E = 0, so the same op runs again at once and counts
// the new n down); to 0: op 6A's (advance 0, the frame spent) -- and the walk ends there (the JMPs). A walk
// that toggles nothing ends at C1/5F91 `TDC`: stay, the frame spent. So `6C 00 04` is four frames white and
// five normal.
```

Above `case 0x50: case 0x51: case 0x52: case 0x53: case 0x54: case 0x55: {`:

```
// ---- The ground shadow. D0 = C1/6FFC `INC $A5D8,X`, D1 = C1/702B `STZ $A5D8,X`, both on the same split:
// track >= 8 (an effect object) does nothing; track 4 walks the roles from $A015 on (`LDA $A015,Y / BMI
// done`); any other track is its own combatant $A014[track]. Both advance 1 with no INC $A00F (they cost
// the frame). CF/EA8A draws the shadow while the byte is non-zero.
// ---- ShowDamage, op 0x50 = C1/5ADB: a three-visit machine on $A3D1, every visit costing the frame.
//   $A3D1 == 0  C1/5AE0 INC $A3D1, clears the digit OAM buffers, advances 0
//   $A3D1 == 1  C1/5B2D the digits of every combatant with a kind in $AD9E; $AC5A := 1, INC $A3D1, advance 0
//   else        C1/5CE0 `LDA $AC5A / BEQ` -- still set: advance 0; clear: STZ $A3D1, advance 1
// $AC5A is the popup animator's (CF/E781, battlePopupAnimator): it walks D1/5E10 one entry a frame and clears $AC5A
// at its 0x80 terminator, 57 frames after the spawn -- whether this op drew a number or not. The track stays
// parked on the op the whole time.
```

Above `battleLinkParts(h);                                              // CF/E75C: after this frame's movers (CF/E75`:

```
// The script's own end disarms the interpreter: op 0x00 kills one track (C1/4CF0 `LDX $A010 / STZ $5DAC,X`), op 0x01
// ends the action (C1/4CF7 -> C1/4D00 `INC $9876`), and C1/40CE `LDA $9876 / BEQ ->140B0` loops until it is set.
// Once every track has ended nothing of the script is live, so `ascOn` follows the tracks, not the action window
// (otherwise battleStanceRender would keep drawing the last published pose into the next action).
// CF/E753 JSR CF/ECC2 -- the links, after this frame's movement -- and then the compose (CF/E8AF) in the same IRQ chain:
// its points are the ones the movers and the links just wrote, while the animation state is still the previous
// iteration's. The port moves its combatants and effect objects inside the track loop above, so this is where the
// frame's movement is complete.
```

Above `if (gFxPosScript) {`:

```
// A script's teleport of an effect object (C1/5652-5664) is the main loop's, after this frame's IRQ chain: the links
// (CF/ECC2) copied the object's point as it stood BEFORE the teleport, so an object linked to it through bit 6 (CF/ECEF-
// ED0E) keeps that point until the next frame's links -- in the compose and in WRAM. MEASURED on the rule's cartridge,
// playthrough leg 143 (the Goon's Hurricane, f51224): `$A242 = 8F by CF/ECFF`, `$A252 = B0 by CF/ED0B`, then `$A240 =
// 90 by C1/565C`, `$A250 = B1 by C1/5664`; object 1's strand is drawn at 8F/B0 on f51225's picture and takes 90 on
// f51225's links. The port's links run after its track loop, so they saw the teleport.
```

Above `static int battleNameBoxPost(CtBattleHost* h, int id) {`:

```
// Drain the enemy think handshake (battle_pacing_v2.md fix B), the idle between ready and the action window opening;
// on expiry battleArrive opens the deferred dispatch. Held while another window animates.
// The enemy tech's name box: CD/0033 -> CD/0295, JSL'd by the op-02 turn (C1/9B35) and op 0F's (C1/9E63) with A = the id
// (disasm/notes/battle_yakra.md sec. 4). The whole routine runs inside the turn, before C1/4058:
//     INC $CD1D / $020D-$020F := CC:CBC9 / CMP $CE17 / BEQ -> RTL   the same name still up: nothing more
//     $CE18 := id / CD/025E ($020C, STZ $CCED $02A1 $0214, $0210 := 7E:B400, CD/0239 clears $B400-$B7FF, JSL C2/0003)
//     CD/027F: $0213 := 40, JSL C2/0009 (the render: C frames of CPU), JSR CD/3E7D x2, $CCEC := 10, INC $CA24
//     LDA #08 / JSR CD/3E3B (eight CD/3E75 waits) / $CCEB := CD/01A5's dwell / $CE17 := $CE18 / INC $CCED / JSR CD/3E75
// From the decision frame D: $CCEC = 10 at D + C + 2, $CCEB and $CE17 at D + C + 10, C1/4058 at D + C + 11, where C is
// the frames C2/0009's render takes. Returns the frames the turn is held.
// Not priced: C, the render's CPU time (oracle_logical_frames.md sec. 2); the box waits its 11 frames without it.
```

Above `static void battleKilledLatchAC5E(uint8_t* s) {`:

```
// The death-sound countdown (CD/0043's tail). The three branches, in the ROM's order:
//     D0052  LDA $99D2 / BEQ 0083 / CMP #02 / BEQ 0083      ; $99D2 in {0,2} -> the plain path
//     D005B  LDA $2A21 / AND #10 / BNE 0093                  ; staged flag bit4 -> the plain path
//     D0062  LDA $A08C,X / BEQ 0083                          ; per-combatant $A08C set -> the dissolve, then #40 via CD/0E05
//     D0083  LDA $A01D,X / AND #01 / BEQ 0093                ; per-combatant $A01D bit0 -> #38 via CD/0E05
//     D0093  LDA $1D0C,X / TAX / LDA #95 / JSR CD/3B71       ; the plain death: id #95, pan = screen X
// The two CD/0E05 arms are battleDeathFxFrame's (an effect load and its programs, no #95 post); the bytes they read are
// staged at the boot -- $A01D by FD/B121 (stageAll), $A08C and $99D2 by CC/EBA4 / CC/EC90 (battleMoveInit).
// disasm/notes/battle_boss_death_0e05.md.
// CF/FE2D-FE33, the scan's stores for each dying combatant it reaches with `$9FF7,X` clear, before the `$99B5` gate and its
// routine: `INC $A0A8,X / STZ $AEB0,X / STZ $98A4,X` -- the last is the corpse's own segment flag ($98A7 + slot), so the
// NMI's stepper (CF/F978) never moves it again and the corpse holds its foot through the dissolve.
// C1/AC5E-AC73, the death scan's head (C1/881C): with `$AEB2` set, every enemy slot X = 0..7 whose death byte `$AEB3,X`
// (= $AEB0 + combatant) is set gets `$AE85,X := 1` -- the battle's "killed" list that FD/AAB0 hands to the field at
// the end. Idempotent: called before each store that clears a death byte (CF/FE30) and at the module's end (a death the
// scan never routines -- $9FF7, a demo -- keeps its byte to there).
```

Above `static void battleDeathPalCopy(CtBattleHost* h, int slot) {`:

```
// CF/FE20 (C1/AC75 -> C1/006D `JSL CF/FE20`, the post-action death scan): for each dying combatant, X = 10 down to 3, it
// runs the death routine CD/0024 inside its loop -- so the corpses' routines are serial, highest index first, and each
// one's palette step comes right before its own routine (CD/0043: the $CCEA wait, the #95 post a frame later):
//   FE4F-FE59  `$993C,X := 08`: the corpse draws with OBJ palette 4 from here on
//   FE5C-FE72  its own palette's colours 1-12 ($2302 + old $993C * 16) into the live page at $2382 and at $2182
// Skipped (CF/FE28-FE4D) when `$9FF7,X` is set, when `$99B5,X` is 0, or when the record's byte +7 has bit 6.
// CD/00A5's record then turns those colours red (battleDeathSfxTick). Colours 0 and 13-15 keep what the live page had
// (the hurt flash's FFFF, C1/5E40).
```

Above `if (h->dissolveActive[slot] && h->dissolveRunning != slot) continue;`:

```
// The death sound belongs to the death routine, and the routines are serialized. CD/0043 is one corpse's whole death
// -- the $CCEA wait, then the `LDA #95 / JSR CD/3B71` post -- and battleAdvanceDissolves runs those routines one at a
// time, highest combatant index first (battle_death_dissolve_order.md). So a corpse that is still queued has not
// posted its sound: hold its countdown until its dissolve is the one running. A death with no dissolve (anim-set 2)
// never sets dissolveActive, so this gate is inert for it.
```

Above `if (h->dissolveActive[slot] && !s[0x99D2]) {`:

```
// CD/00A0 `$CD01 = 7`, then CD/00A5: with `$99D2 == 0` the death's fade record -- CE:EFE1-EFE9 into $CCD9..$CCE1
// (`40 C0 0F 10 00 01 01 00 FF`: mode 4 sub-mode 1 over CGRAM $C0 + 15, OBJ palette 4) and `$CCE5 |= 80`; the NMI's
// CD/0C4F makes it record 10 ($0598) the next frame and FD/E39C pulls every colour's red toward 31 over 16 frames
// (FD:E989).
```

Above `if (!h->actEndByScript && rel >= 0 && rel <= battleActPreroll(h)) {`:

```
// ---- The action's own script (battleAscArm/Tick above), armed on the frame the ROM's staging pre-roll ends
// (battleActPreroll) and ticked once per render frame after. When the interpreter drives the action, the script's
// own 0x69/0x6A opcodes own the victim flash; without a parsed script the fallback below keeps it.
// The effect load. C1/4850 `LDA $987C / CMP #FF / BEQ` gates C1/4857 `JSL CD0018` = CD/0F2C, which stages
// D1:6240[fx*4] and arms the action's two background programs (CD/0D53 -> CD/15D5), for every action whose
// config carries an effect id (battleFxProgramArm, CT_FX_LOAD_TO_FIRST_OP).
// C1/4833-48EB, one frame each (battleFxActionLoadFrame): the caster's sheets, CD/0018 when fx != FF, the frame table.
// Its rel 0 is the $A013 rise's own frame; the port's PC dispatch opens the action after this pass, so a frame it has
// not run yet runs on the next pass, before that pass's own.
```

Above `if ((h->actEndByScript || h->actScriptEnd) && h->actEndRel > 0) {`:

```
// ---- An action that ends when its script does (battle_flee.md 5.2). C1/40B0-40CE is the action loop -- one frame
// per iteration, `LDA $9876 / BEQ ->140B0` -- and its fall-through is C1/40D3's #FF post, then up to five frame waits
// to `STZ $A013` (C1/41BA): C1/40E1 (the `$5D9B` re-test), C1/4116 (before the CC/F06B wipe and the C1/411D scan-all
// at E+2), C1/414B, C1/41B4 and C1/41B7. The pinned-span actions keep their own close (below); this one's span is
// written on its end-action frame.
```

Above `battleStatusCloseService(h);`:

```
// ...and C1/411D-4131, the status loop, on the same frame -- BEFORE C1/4138's walk of
// the victims, whose PC entries wait three frames more (C1/414B, 41B4, 41B7). MEASURED on
// the rule's cartridge, playthrough leg 95 (Magus; a status lands on Marle): her mark
// `$A46F` is 01 on row f69395 with `$A013` still 01, and `$A013` clears on f69398; the
// port ran the loop with the `STZ $A013`, three rows late, and the mark's colour ramp
// (CF/E7D7, `$A49B` += 2 a frame) stayed three steps behind for the rest of the fight
// (142 px a picture).
```

Above `else if (rel == e2 + 2 && h->actCloseWiped && (s[0xA119] | s[0xA11A] | s[0xA11B])) {`:

```
// C1/414E-41AC, after that wait: each flagged seat's fallen pose D1:5F42[char * 4 + facing] through C1/1C4A, the
// flag cleared, then `LDA #02 / STA $A118` (the NMI's countdown to the seats' tile upload, CF/E510) and the two
// waits C1/41B4 / C1/41B7 to `STZ $A013` -- so a PC the action kills is down two rows before its HP is written.
// MEASURED on the rule's cartridge, playthrough leg 29 (the ball's hit on Lucca, 1 HP): `$9876` 01 on f1653, the
// wipe on f1655 (CC:F0EC), `$9908` 40 by C1:1C69 on f1656, `$5EB0` 0000 (C1:ED12) and `$A013` 00 on f1658; her
// fallen picture from f1659. The port published the pose with the HP write (two pictures late, 503 px each).
```

Above `h->ascOwnsFlash = ascDrives;`:

```
// Project $993C onto the render fields (flashTarget/fxFlashPal, read by the renderer as combatant and stance-palette
// number). $993C is the OAM attribute's palette field (bits 1-3, one frame later), so the number is $9888 >> 1:
// Crono 0x0A>>1 = 5, Marle 0x0C>>1 = 6, PC seat 2 0x0E>>1 = 7, and each enemy its own staged palette.
// The picture's $993C is the uploaded one (h->objPalShown, two frames after the script -- battleTickBody's compose),
// and every combatant carrying 08 is white: a target-list track's op 69 lights the whole list at once. The single
// flashTarget below is the older single-victim view.
```

Above `if (isPc && !h->actIsTech && h->actItemId == 0 && !h->actPhysScript && !h->actMiss && h->sfxAtkPosted < 2) {`:

```
// ---- The unscripted PC physical's weapon sounds (the fallback route; battle_sfx_ops_inputs.md sec. 4-7). The
// physical script's first sound op is 7C (C1/61EB): cmd $18, id `CD/6D4C[$A4E7]`, pan = the caster's screen X
// `$1D0C,$A014`. Without the interpreter it is placed on `rel` like the other pinned events:
//   melee, arrival-anchored: post = arrival + 2;   no-walk (ranged) route: post = dispatch + 24.
// Note: the +2 and the 24 are measured offsets, not derived from a ROM counter (dossier sec. 7.6).
// The crit's second slash: Crono's crit dispatches CE/03CC ($9877 = 0x01, CD/5EC6[01]), whose track 0 carries a
// second sound op 7D (C1/61F5) reading the other table, `CD/6DAC[$A4E7]`. Between the two ops there is only a
// facing set, one playAnim and two syncs, so the second post is anchored on the first (41 frames later, same pan).
// The gate is the anim selector `$9877 == 0x01`, the script that has a 7D in it.
// `h->actItemId == 0`: an item is not a physical; its sounds come from its own script, armed above.
```

Above `int wantStrike  = (!h->animParsed || h->animHasStrike || (h->animHasShowDmg && !h->actIsTech)) && h->actItemId`:

```
// The fallback route's strike. The parsed script decides whether it fires: a 1E super (the sword super-command,
// C1/56CC) or a 50 ShowDamage on a physical attack (GATO's has no 1E; battle_span_emergence.md sec. 3). A tech's
// 50 is its late damage, so a tech is excluded. The frame is the pinned CT_CRONO_STRIKE / CT_GATO_STRIKE. Without
// a parsed script (no ROM) the strike always fires.
// An item (a heal) has no strike on the ally (battle_item_slice.md sec. 5), and a miss has none either
// (battle_miss_evade.md sec. 2: no hurt flash, knockback or hurt pose; the swing still plays out the span).
// The damage popup spawns late, below (battle_hp_timing.md sec. c).
```

Above `if (!h->actStatusFx && !h->actEndByScript && !h->actCounter && !h->actDropTech)   // (C1/BC5A: no C1/BC4A, no `:

```
// A miss applies no HP (C1/EC39 zeros the 0x20-flagged stage before the EC99 HP write) and does not count as a
// landed attack (battle_miss_evade.md sec. 3). The turn is still consumed: the reload, latch, freeze clear and
// post-move below run unconditionally.
// A script-ended window (the run-off) applies nothing here: its script carries no ShowDamage and the ROM's
// flee end writes back through C1/8212's chain, not through an action's hit path.
// The counter path's arm (C1/8626-8704), for every action that reaches its tail -- a hit or a miss (C1/BB2D: nothing
// reads the result); a status timer's action 7F and a script-ended window (the run-off) do not.
```

Above `if (!wasCounter && !h->actEndByScript) {   // (NO RELOAD FOR THE RUN-OFF)`:

```
// ...but not a counter's. C1/BCE1 reloads `$B18B`'s timer at the close of a turn; a when-hit counter runs inside the
// provoking turn's C1/8706 loop and leaves through C1/882F (`$B18B := 00`) without reaching it -- the counter takes
// no turn of the counterer's, so his own countdown runs on through it.
// ...nor the run-off's: its script ends the window and the flee's end goes through C1/8212's chain, not the turn's
// close. MEASURED on the rule's cartridge, playthrough leg 110 (the fight from f20536, run away): the run-off's window
// ends on f20975 and seat 0's `$99DD` / `$9F22` stay 00 / 01 -- its gauge full on the exit's pictures; the port
// reloaded them to 42 / 42 and drew the gauge empty (224 px, f21000).
```

Above `if (isPc && h->actDropTech) {                              // C1/C72B '$AF23 = 1' -> C1/BB8B -> C1/BC5A: C1/BD`:

```
// C1/BDB3 -- a PC tech reloads every participant ($B2EA, $B2EB, $B2EC; FF ends the list), participant 0 being the
// actor above: `$AFAB = $B158` + C1/BD6F, then a speed-up by the tech's factor f -- CC/2BDC[id] & 0F for k = 1,
// CC/2BEB[id] & 0F for k = 2 -- `$AFAB += $AFAB * f / 10` (cap FF) unless the timer is FF, mirrored to $9F22.
// (Participant 0's factor, CC/2BDC >> 4, divides by the $2A C1/C90B left -- `LDX #000A` has no `STX $2A` at
// C1/BE17 -- which is 0, so it never applies: a single tech's reload is the plain one. battle_dual_triple_techs.md
// sec. 8.)
```

Above `int tailWaits = 0, tailRan = 0;`:

```
// The acting PC already left the queue at dispatch (battleOpenAction): no dequeue here.
// The enemy's turn returns into C1/84D9 (the reload above) and C1/84E9 JMP C1/860A: the disabled-seat sweep C1/883D,
// which is where a PC this very action stopped / slept / confused loses the turn it was waiting with.
// ...then the rest of that tail, C1/860D-8626: the $B186 bit and the dead-flag sweep C1/B223 -- which revives a fallen PC
// with a lifeline right here (battleH12Tail); its action and message come first, and the eval C1/881C after them.
// (The action's own FD/ACEE comes first -- C1/8E88 in the enemy turn's C1/8E78 tail, FD/AB30's after its C1/AC57 --
//  so the revive's records, staged by the sweep, are the ones its action 7A shows.)
// A PC's committed command (C1/85CE JSR C1/B967) returns into C1/85D1 -> C1/860D the same way, past C1/883D (h12TailPc).
```

Above `static uint16_t tpW(const uint8_t* s, int a) { return (uint16_t)(s[a] | (s[a + 1] << 8)); }`:

```
// ---- C1/F205: the victory's tech pass (single techs, then the dual and triple techs), on WRAM ----
// Called from C1/F9E3 after the level-ups, with $B2DB-$B2DD = the TP the battle earned (FD/ABF6 sums each defeated
// enemy's CC/5E06 into it; FD/B758 clears it at the boot). The routines (F205, F2DB party masks, F39A per seat, F45F
// spend, F4DF learn, F533 combinations over CC:2778) are described in disasm/notes/battle_tech_learn.md parts 1 and 7;
// `ct --sweeptechpass` checks the port against C1/F205.
// Note two ROM readings: F45F runs once more after a char's last tech (C1/F39A tests +$02 bit 4 only after it returns),
// so the countdown takes one more subtraction against a tech id past the char's range; and C1/F533 marks the seat $B1F4
// the seat loop left (the last present seat), not a member of the combination.
// $7F01E0 is passed in: the port's $7F page is the field's. Every direct-page word the ROM writes is written.
```

Above `static void battleRollDrop(CtBattleHost* h, int id) {`:

```
// Resolve the per-death drop candidates (h->dropPend[], one per drop-eligible death, in death order) into the granted
// list h->rewDrops[] (battle_drop_charm.md). FD/AC08's loop: per candidate a rand(0..99) on the $26 stream
// (C1/FDCB = AF22), taken iff < 0x5A (90); identical ids deduplicated (FD/AC32). Called once at victory entry
// (battleBuildResults).
// Note: the port draws at victory, not at each death as the ROM does, so the draws sit elsewhere on the $26 stream.
```

Above `{`:

```
// The seats' lines, FD/AD8C-AE4E -- one seat at a time, seat 0 to 2 (`$AEFF,X = FF` skips a seat, FD/AD96):
//   AD99  `$B2B0,X` bit 7: id 4 ("{name} level up!"), issued again after `DEC $B311,X` until the seat's
//         levels-gained count is 0 -- a line per level
//   ADBF  `$B2B3,X` bit 3: id 5 ("{name} learned {tech}!") for each tech in `$B3CE[seat*8 ..]` until FF
//   AE05 / AE2D  bits 2 / 1: ids 6 / 7, the dual and triple techs (C1/F2DB's list $B305 and $B310)
// So each seat's level lines come before its tech lines, seat by seat.
// The predictions are read-only (apply=0): the blocks are applied at fieldBattleFinish, from the same block+0x12 /
// +0x2B / +0x2D and $2830 / $2837, untouched between the victory and the battle's end, so predict and apply agree.
// glb = the $7F page for the magic-unlock gate.
```

Above `static void battleFbe5Begin(CtBattleHost* h) {`:

```
// ---- Results message machine (CD/01B3; disasm/notes/battle_results_box_timing.md 1.4) ----
// Ported as a phase counter because the host draws instead of blocking in JSR loops. Per line:
//   CD/01D2  JSR CD/025E / JSR CD/027F     build + open ($CCEC = 0x10, writer CD:0291)
//   CD/01D8  JSR CD/020A                   phase 0: 16 real frames, box up      (`LDA #10` + CD/3E75)
//   CD/01DB  JSR CD/01A5 / STA $53         load the dwell = CD/019D[($2991>>3)&7]
//   CD/01EE  JSR CD/3E75 / LDA $F8 / BPL   phase 1: dwell -- one frame is spent before the A test, so a
//                                          held A still costs 1 frame
//   CD/01FD  STZ $CCEC                     close
//   CD/0206  JSR CD/020A                   phase 2: 16 more real frames, box down
//   -> RTL back into FD/AD17, which issues the next message (phase 3, the build) or falls through to the
//      module teardown at C1/83F9.
// Lines auto-advance: there is no wait-for-A in this machine; A only cuts the dwell. Real-frame paced, like
// victoryHold itself -- CD/3E75 spins on the NMI's $CA20, not on $993A.
// CF/FBE5-FCE9, the module's exit after its records: `FCB5 STZ $E5 / JSR CF/FCFB (a frame) / INC $E5 / JSR CF/FCFB /
// LDA $A4 / CMP #03 / BNE ->FCB5` -- the NMI's CF/E477 steps $A4 on each frame $E5 is set, so the loop runs until $A4
// reads 3 --, then `STZ $E5 / LDA #FF / STA $0900 / JSR CF/FCFB`, and on the next frame CF/FCCF-FCE4 and FCE9
// `JSL CD/0006` -> CD/03B4.
```

Above `static void battleResultLinePost(CtBattleHost* h, int line) {`:

```
// One results line's text: FD/AD17 stages the line's arguments and `JSL CD/0021` (CD/01B3) builds it -- `$020D-F :=
// CE:EF11`, CD/025E (the id, the strip cleared, C2/0003) and CD/027F's `LDA #40 / STA $0213 / JSL C2/0009`.
//   id 0 (experience)  AD26 `STX $0200 / STZ $0202` ($B28C)            id 4 (level up)  ADA6 `LDA $AEFF,X / STA $0200`
//   id 1 (tech points) AD43 `STX $0200 / STA $0202` ($B2DB, $B2DD)     id 5 (learns)    ADE1 `$0200 := $AEFF,X`, ADEC `$0201 := $B3CE,X`
//   id 2 (gold)        AD5B `STX $0200 / STZ $0202` ($B2A5)            id 6 (dual)      AE14 `LDA $B305,X / STA $0200`
//   id 3 (an item)     AD75 `STA $7F0200` ($B2A7,Y)                    id 7 (triple)    AE37 `LDA $B310 / STA $0200`
// The line's kind is the ROM's id. The window's band request, CD/028C `$CCEC := 10 / INC $CA24`, follows CD/027F's two
// waits: battleResultsTick makes it two frames after this post, and CD/01FD's `STZ $CCEC / STZ $CCED / INC $CA24` at the
// dwell's end.
```

Above `if (h->resultPhase != 3 && s[0x993A]) { s[0x993A] = 0; s[0x00E5] = 0; battleMenuPass(h, 0, "frozen"); }`:

```
// Every frame of a line from here on is a CD/3E75 wait (CD/020A: `LDA #10` x `JSR CD/3E75`; the dwell CD/01EF): `JSR
// CD/3E7D` then `JSL C1/0012` = C1/10E3, the menu pass on the frame service's `$993A` -- the strip's seat refresh goes on
// through the results. Not on the next line's build (resultPhase 3): its frames are the returns of CD/027F's two waits
// CD/0286 and CD/0289, `JSR CD/3E7D` -- the step without the pass; a request raised there waits for CD/020A's first
// CD/3E75 (CD/020D, the frame after `$CCEC = 10`).
```

Above `static void battleLoaderPointers(uint8_t* s) {`:

```
// The loaders' pointers, CC/E97A-EA30 (the PC seats) and CC/EAC4-EB62 (each present enemy slot): where the gather C1/1C4A finds
// a combatant's sheet ($1C57,X), its assembly records ($1C78,X), and where the walks find its pose windows ($1C99,X, the poses)
// and dwells ($1CBA,X), X = cmb*3, plus the window stride $966E,cmb / $A2C8,cmb (the next character's pose pointer minus
// this one's, over 4). Staged here so the live gather reads them from WRAM.
//   PC seat Y = $80: A = $2980,Y; `ASL / PHA / CLC / ADC $2980,Y / TAX` (8-bit, X = 3*A); `$1C57,Y3 = E4:2000,X` and
//   `$1C78,Y3 = E4:2300,X` (three bytes each); `PLA / TAX` (X = 2*A): `$1C99,Y3 = E4:2600,X` and `$1CBA,Y3 = E4:2800,X` (two
//   bytes, bank E4), then the next character's words: `$966E,Y = (E4:2600,X+2 - E4:2600,X) >> 2`, `$A2C8,Y` its high byte.
//   Enemy slot $80 (record X = CC:F939[$80], Y = 3*$80): `$1C60,Y = $29C8,X` (16-bit) / `$1C62,Y = $29CA,X` -- the sheet the
//   field's staging copied from the object ($1280/$1281/$1200); with id = $29C4,X (16-bit) and T = 10*id: `$1C81,Y` =
//   E4:2300 + 3*E4:F601,T (three bytes), and with P = E4:F603,T: `$1CA2,Y = E4:2600 + 2P`, `$1CC3,Y = E4:2800 + 2P` (bank
//   E4), `$966E / $A2C8,($80+3)` = (E4:2600 + 2P+2 - E4:2600 + 2P) >> 2.
```

Above `#define ROM_CMD_REC_TBL 0x3DA849u   /* FD/A849[cmb*2]: the command record of a seat, $93EE + 7*seat (C1/B2E9, `:

```
// ---- Dead-flag refresh, C1/B223 -> C1/B279 (disasm/notes/battle_crit_beatb_flash.md, battle_status_pipeline.md) ----
// Re-derives each combatant's dead flag (block+0x1D bit 7) from its own curHP (block+0x03), every pass: the living
// path republishes the roster $AEFF (B28B), clears $24 (B291) and sets $B03A bit 0; a dead or hidden one takes
// B2B9-B2D6 ($AEFF := FF, the roster byte every C1/B8BB resolver gates on; the status bytes and block +$02 bit 0
// cleared), then the PC arm (B2E1: the command record's bit 4; B30F: the lifeline revive; B392: the gauge empty) or the
// enemy tail C1/B3A0. The lifeline's stores up to C1/AC57 are here (`ct --sweepdeadflag`); its action 7A and message 9
// are the host's (battleDeadFlagSweep / battleLifelineStage), and the sweep waits for them. With `lifeline` 0 (the
// boot's early sweep, C1/A452's resolver) the arm stops short of B30F and reports 5.
// The sweep runs from C1/8130 (every main-loop iteration), C1/8626 (the ATB handler's tail) and C1/8787 (after a counter).
// Returns which arm ran: 0 absent, 1 living, 2 dead-or-hidden PC (B392 included), 3 dead-or-hidden enemy (C1/B3A0
// included), 4 the lifeline's stores up to its action, 5 a lifeline left pending (`lifeline` 0).
```

Above `static void battleLifelineStage(CtBattleHost* h, int y, int cont);`:

```
// The sweep, C1/B223:
//   B223  $B2D3 = 0; for each Y (the cursor $B2D3): X = Y * $80, JSR C1/B279
//   B237  an enemy Y now off the roster ($AEFF = FF) whose move target $5E12,Y ($5E15 + slot) is off it too:
//         $B23F,Y = FF ($B242 + slot, the AI's re-eval mark) and $B2B3,Y = 0 ($B2B6 + slot, "evaluated")
//   B267  all three PCs' $AEFF bit 7 -> $24 = 1 (the all-fallen latch C1/8133 and C1/A455 read)
// `cont` names the caller, for the lifeline: when C1/B279 takes that arm (4) the sweep stops at Y and waits for the revive's
// action and message (battleLifelineStage); returns 1 then. `cont` 0 is the boot's early sweep: no revive there.
```

Above `static void battleH12TailRest(CtBattleHost* h, int slot) {`:

```
// The ATB handler's tail, C1/860D-883C: `$B186 &= FFFE` unless a PC command record is pending ($B188 | $B189 | $B18A),
// JSR C1/B223, and -- the counter path aside (C1/864B `LDA $B2C0`; battleReactiveCounterTick) -- C1/881C: `LDA $24 / BNE /
// JSR C1/8C09`, the eval of every enemy whose $B2B6 is 0, on every pass of the handler, not only after an enemy's turn.
// `slot` is the enemy whose turn the handler ran (its C1/8E4A step goes first: battleSpanEndArm), -1 for none. Returns 1
// when the sweep stopped on a lifeline revive: the eval then waits for it (battleLifelineResume).
```

Above `static void battleBootWipe(CtBattleHost* h) {`:

```
// The boot wipe, CF/FB92-FB9C:
//     REP #20 / LDX #7FEB / STZ $2D00,X / DEX / DEX / BPL      16-bit stores at X = 7FEB, 7FE9, ... 1
//     LDX #006A / STZ $80,X / DEX / DEX / BPL                    the DP scratch $80..$EB (host state here)
// X starts odd, so the pairs written are $2D01..$ACEC -- $2D00 itself is never touched and $ACEC is. It runs before
// any loader stages anything, so here it sits before stageAll; it clears the field's leftovers a pre-battle seed
// carries in that range. CT_BATTLE_WIPEAUDIT prints what the seed carried, as ranges, before the wipe.
```

Above `static void battleBootPalettes(CtBattleHost* h) {`:

```
// The boot's palette writes, in ROM order. They are the stager's (C1/0023 `JSL CC/E2E4`: CC/E6B7-E753) and C1/002D's
// `JSL CC/ED87` (CC/EF07-EF33), and the boot reaches C1/0023 only after CF/FB8E's `JSL CD/0000` returns -- that is, after
// the song's upload (C0/1BAB's `JSL C7/0004`) inside the module's init. Through the upload the pages are the field's:
// the fight's NMI keeps uploading the live page and FD/E39C keeps stepping the room's colour records on it.
//   E6B7  $2010..$2017 := $FF:9C68..6F      E6C6  $2018..$201F := $FF:9C70..77   (OBJ-less row 0, colours 8..15)
//   E6D5  $213A..$213F := $FF:9E0A..0F      (OBJ palette 1, colours 13..15)
//   E6EC  LDX #01FF / LDA $2000,X / STA $2200,X / DEX / BPL -- the whole base page onto the live page
// so a PC's battle row is the field's own row for that seat's slot (the loader's colours 1..12, and C2/8358's
// weapon colours on the base page), and the live page gets the weapon colours again from the ROM below. The
// palette is the seat's, not a per-character table.
// MEASURED on the rule's cartridge, playthrough leg 51 (the factory's fight; the module's init on f585 -- `$CA25` -- the
// band's seed `$CA1F` = 17 on f626): `$2010` 0000 630C C618 9C73, `$235A` 3C6B 343A D65A, `$237A` 9415 181E FF32 and
// `$999F` 80 80 80 80 -- the field's -- through f621, and the boot's values (0000 8314 514A FF7F / FF7F DF02 C90C /
// FF7F 2B7E 0310 / 47 19 FF 7F) from f622; the room's colour record steps `$229E` 0C02, F106, B607, F106, 0C02 every
// four frames through the upload and writes 4701 on f622, where the copy puts the base's B607 back (0C02 again on
// f626). The port made every one of these writes in CtBattleBegin, at the fight's entry: the record's 4701 stayed for four
// pictures (300 px each, the room's lights), and OBJ rows 2 and 3 had the fight's colours 13-15 under the field's
// sprites through the upload.
```

Above `if (gRom && gRomLen > 0x114100L) {`:

```
// CC/EE8C-EECB, in the same JSL CC/ED87, before its palettes: the fight's common OBJ sheet into the wiped mirror --
// sixteen 2bpp tiles `$D1:4C80` (16 bytes each, then 16 zeros: `LDA #10 / STA $80`, EE97 `LDA $D14C80,X / STA $2F00,Y`
// x 16, EEA8 `TDC / STA $2F00,Y` x 16) at $7E:2F00-$30FF, then `$D1:3900` x $800 (EEB7 `LDA #40 / STA $80`, 32 bytes a
// pass) at $7E:3100-$38FF. The boot NMI's step 3 (CC/E1B0, `$98CA`) ships $7E:2D00 x $0C00 to VRAM word $1800: OBJ
// tiles 180-1DF (field.c fieldBootObjSheet). MEASURED on the rule's cartridge, playthrough leg 111 (Mt. Woe, the fight
// booted on f8131: PEEK_WRITEWATCH=2D00:C00 -- CF:FB9A's clear, then CC:EE9E / CC:EEAC 256 stores each and CC:EEC6
// 2047 on that frame; `$98CA` 01 02 03 04 on f8131-f8134 and VRAM $1800-$1DFF = $7E:2D00.. from f8134).
```

Above `{ uint8_t* m = h->mem;`:

```
// D1/F210-F29E, the module's HDMA/window init at the field-to-battle transition (60 frames before the wipe): a
// pre-battle seed carries the field's leftovers in the bytes the system-message box reads. The bytes taken from that
// routine are the ones this port reads: `STZ $CCEA / STZ $CCEB / STX $CCEC` (16-bit: $CCEC/$CCED), `STX $CD02`,
// `STZ $CD05`, `STX $CD1D`, `LDA #FF / STA $CD06 / STA $CE16 / STA $CE17`. Its band/HDMA bytes ($CA25 := 8,
// $CD27 := $2989, $CE0C..$CE19) are the HUD band's own staging, elsewhere.
```

Above `m[0xCA25] = 0x08;                                               // (THE BOOT'S PRESET BASE)`:

```
// D1/F290 `LDA #08 / STA $CA25`: the preset base of the V-IRQ's service (D1/FE5E `LDA $CA25 / ADC $CA22 / ADC $CCEC /
// JSL CE:EE6E`), which runs whenever the request counter `$CA24` is not zero -- and the init leaves `$CA24` alone (D1/F1F7
// is `STZ $CA23`), so the field's leftover there is a request on the boot's first IRQ. MEASURED on the rule's cartridge,
// playthrough leg 51 (the fight from f585): `$CA24` / `$CA25` = 3A / 29 before it (the field's tilemap builders'),
// `$CA25` = 08 on f585 (D1:F295) and the service installs preset 09, the closed band's tables (`$C867` = 70 85 BC ..).
// Without the store the port installed preset 29 + 01 = 2A -- thirty bytes of something else as HDMA headers: the top 88
// lines of the room torn for the boot's 38 pictures (5774 px each).
```

Above `{ uint8_t* m = h->mem;`:

```
// D1/F2C2-F37A, the same routine's HDMA DATA blocks -- the bytes the nine preset tables point channels 4/5/7 at:
//   `LDX #7878 / STX $BE9B / STX $BE9D`, `STZ $C863 $C864 $C865`, `LDX #0000 / STX $BE9F $BEA3 $BEA7 $BEAB $CA02 $CA06
//   $CA0A $CA0E $CA12`, `LDX #FF00 / STX $C151 $C153 .. $C15F` (the top window records), `STZ $C861 $C862`,
//   `$2A21 bit 0 -> LDA #FD / STA $CD46`, `LDA #09 / STA $C14F / STZ $C150`, `LDX #0077 / STX $BEA1 $BEA9`,
//   `LDX #FFDF / STX $BEA5`, `LDX #FF27 / STX $CA04`, `LDX #00D7 / STX $CA08 $CA0C`, `LDX #000D / STX $CA10`,
//   `LDX #00BD / STX $CA14`, `LDX #0505 / STX $C02B $C02D`. (D1/F2D5 JSR D1/EA01 and D1/F2DD's objslot pass: below.)
```

Above `for (int k = 0; k < 12; k++) { m[0x2C70 + k] = m[0x1D87 + k]; m[0x2C5A + k] = m[0x1D87 + k]; }`:

```
// The per-line scroll buffers the HDMA channels 1-3 read:
//   C0/06CE-0712 (the field side of the transition): $2C70..$2C7B := the six scroll counters $1D87..$1D91
//   CD/0CC2-0CF0: for X < $80 step 4 -- $BC89/$BC8B := $2C70/$2C72 (BG1), $BD09/$BD0B := $2C74/$2C76 (BG2),
//                 $BD89/$BD8B := $2C78/$2C7A (BG3): the arena lines' scrolls
//   D1/F388-F3C2: for X < $C0 step 4 -- $BEAB := 0, $BF6B := 0, $BEAD := v, $BF6D := v - 0098; v = FFFC for 19
//                 lines, then +4 every 12: the HUD band's BG3 lines
// (C0/06CE-0712 stores each counter twice, `STA $7E2C5A / STA $7E2C70` .. `STA $7E2C64 / STA $7E2C7A`: the copy at
// $2C5A-$2C65 too. CD/0CA1-0CBF, the stager's head: the arena's map bases for channel 0, `$BC85 := $2C56`,
// `$BC86 := $2C57`, `$BC88 := $2C59`, and `$2A21` bit 0 clears $BC86's bit 0.)
```

Above `{ uint8_t* m = h->mem;`:

```
// ...and the same routine's HDMA staging:
//   D1/F1DF `LDA $EC / AND #01 / STA $CCA1 / STA $CA21 / STA $CA22`   the band layout (D1/FE4C compares the two)
//   D1/F1F1 `STZ $CA17`                                                 no tilemap upload pending
//   D1/F3C4 `LDA #00FF / STA $C161,X / STA $C4E1,X` for X < $380      both window buffers: every line empty
//   D1/F3D8 `STZ $BB05,X` for X < $180                                  the per-line colour-data records
//   D1/F3E2 `LDA $2030,X / STA $CCEE,X` for X < $10                    CGRAM words 24-31 saved (BG3 palettes 6-7)
//   D1/F3F4 `LDA #08 / JSL CE:EE6E`                                     the boot preset
```

Above `m[0xCA16] = 0; m[0xCA23] = 0; m[0xCD23] = 0; m[0xCCB0] = 0; m[0xCD29] = 0; m[0xCD2D] = 0; m[0xCCB8] = 0; m[0xC`:

```
// D1/F1EE-F244, the same run's effect-machine clears (TDC / TAX, then STZ / 16-bit STX 0000): $CA16 $CA23 $CD23
// $CCB0 $CD29 $CD2D $CCB8 $CCC0, $CCA4..$CCAF, $CD2E $CCE5, $CD07, $99D2/3, $CD0A/B, $BB01..$BB04, $CD0C $CE11,
// $CAD3, $7C/$7D (the NMI counter CD/0AEE and the window buffers' parity count from here), $CD44/5, $CDC7/8,
// $CD3C $CD43. (The HUD band's and the NMI's own bytes of the run -- $7E $7F $CA25 $CD27 $CE0A..$CE19 -- are not
// taken: the port's band keeps its own staging.)
```

Above `if (!(m[0x2A21] & 0x02))`:

```
// D1/F2DD-F2F6, the objslot pass: unless `$2A21` bit 1, each of the first eight palette-effect records whose range
// starts in the OBJ palettes (`LDA $0521,X / BPL`) is switched off (`STZ $0520,X`) -- a field effect on a sprite's
// colours does not run on into the fight; the BG records go on. MEASURED on the rule's cartridge, playthrough leg 117
// (Kajar, the fight from f18437): record 1 (`$052C` = 50 A0 0F 08 .., a mode-5 fade on OBJ palette 2) reads 00 from
// f18441 and the palette stays as it is; records 0, 2 and 3 (ranges 38, 28, 62) run on. The port faded the statue's
// palette to 18/31 and back (676 px a picture, f18441-f18496).
```

Above `{ const uint8_t* g7f = h->glb; uint8_t* s = h->mem;             // the $7F plane (hh.glb = w + 0x10000)`:

```
// (JSL FD/B223, the $AE6D identity, is C1/FDA5's: battleCombatStart, after FD/A982's clear in stageAll.)
// CF/FBB8-FBE1, between the wipe and the loaders' `JML C1/8000`:
//     LDA $7F00BA / AND #01 / STA $A0A6 / BEQ ->FBE1        the feature gate
//     LDY #0002 / loop: LDA $2980,Y / AND #07 / TAX / LDA $7F00B4,X / STA $A09B,Y / DEY / BPL loop
//     LDA $7F00BA / AND #02 / EOR #02 / STA $A0A7
// $A09B,seat = the per-character field flag $7F00B4[charId] (no presence test: an empty seat's 0x80 & 7 = 0
// reads Crono's). Its battle readers: the two pose-ladder arms (C1/34E4, C1/35B7: non-zero -> window 0), the
// status scan (C1/2F99: non-zero -> pose class 0, no icon), C1/3037, C1/FB13 and the command menu (C1/205F
// .. C1/2748). Its only writers outside this staging are the menu's zeroing (C2/9D11, a character < 6 while
// $0077 == 0); what raises it is not located in this image (the bank-F4 `TSB $A09B` hit is data). The port
// stages the bytes as the ROM does and gates on them.
```

Above `for (int i = 0; i < 3; i++) { BT_OBJPALDEF(h, i) = (uint8_t)(0x0A + 2 * i); BT_OBJPAL(h, i) = BT_OBJPALDEF(h, `:

```
// $9888/$993C boot fill (battle_hurt_flash_sync.md sec. 1.1, sec. A4).
// PCs: CC/E6F8 `LDA #0A / STA $9888 / STA $993C / INC A / INC A / STA $9889 / ... / STA $988A` -- three
// unrolled stores, seat-indexed and unconditional, so 0x0A/0x0C/0x0E regardless of who occupies the seat.
// ...and around it the boot's palettes (CC/E6B7-E753) and CC/ED87's (CC/EF07-EF33): battleBootPalettes, on the frame
// the boot's main thread is back from the song's upload -- not here.
```

Above `if (!absent) h->mem[0x967C + 3 + i] = (uint8_t)(r[7] & 7);`:

```
// ...and CC/EA70 `LDA $29C6,X / AND #07 / STA $967C,Y`: the cell-layout type, published once here.
// It has to be kept, because the record byte it comes from does not survive the fight: the
// end-of-battle survivor pass is `C1/B3E3 LDA $29C6,Y / AND #40 / ORA #40 / STA $29C6,Y`, after
// which `$29C6,X & 7` reads 0 for every enemy. Absent slots are skipped -- CC/EA66's `BMI ->CC/EC26`
// leaves $967C alone.
```

Above `{ static int wm = -1; if (wm < 0) { const char* e = getenv("CT_BATTLE_WAITMODE"); wm = (e && *e) ? 1 : 0; }`:

```
// ATB mode (Active/Wait) unpack (CC/E387, battle_atbmode.md sec. 1.6): $99E1 = ($2990 & 0x40) ^ 0x40. $2990 bit 6 is
// the persistent battle-mode bit (Active = 1 -> $99E1 = 0, never freezes; Wait = 0 -> $99E1 = 0x40). $99E0 (the live
// per-tick gate) starts cleared.
// Test hook CT_BATTLE_WAITMODE: force Wait by clearing $2990 bit 6 as the new-game ATB-mode selector does
// (C2/E24C `TRB $2990`, battle_atbmode.md sec. 1.4). Inert unset.
```

Above `for (int seat = 0; seat < 3; seat++) {`:

```
// The boot tail's first publish, C1/34A7: for every present combatant `$967B = $A4DC,X / JSR C1/1C55`, i.e.
// $9907,X := $A4DC,X, then $9689/A/B := 1/2/3 (the PC walk's timers, staged in battleMoveInit). $A4DC,X is
// the loaders' copy of the staging record's byte +4 -- CC/E93B copies $29B0 (15 bytes) to $96A4, CC/E965
// `LDA $96A8,X / STA $A4DC,Y` for a PC; CC/EA9E `LDA $29C3,X / STA $A4DC,Y` for an enemy (idlePub already
// carries that one, battleMoveInit). Byte +4 is what the field's staging C0/0495 wrote: `LDA $0F01,X`, the
// object's live assembly frame, so the PCs show their field poses until the ladder's first step. An absent seat's
// byte is never published ($96F5 = 0).
```

## src/core/battle/battle.c (rc_battle_5.py)

Above `static void battleUploadService(CtBattleHost* h) {`:

```
// One module frame (CtBattleTick / battleTickBody, further below). The battle plays on the live field scene
// (battle_entry.md sec. 1). The ROM's own debug/instant end (C1/8357) interrupts at any point (F8 endRequest, the
// CT_BATTLE_DEBUGEND auto-fire, the safety cap); otherwise the ATB scheduler runs after the intro and resolves on
// victory ($7F01EC = 0, C1/817A) or defeat ($7F01EC = 1, C1/813F). Returns 1 on the frame the battle ends.
// Scheduler model (battle_loop.md S1, battle_hud_render.md addendum 2 sec. B): every alive combatant's timer
// $AFAB+idx counts down 1 per tick (C1/8267) and stays at 0 = ready; a ready enemy opens an action window as soon as
// no window is open, whatever PC menu is up; a ready PC enqueues into $A6D9 (head $A6DD / tail $A6DE), and the queue
// head is the current actor $95D5, whose command window opens while no action animates.
// CtBattleTick also runs the HUD's ATB mirror, C1/8290: `LDA $AFAB / STA $99DD` (and $AFAC/$AFAD) -- the three PC
// seats' timers copied once per battle frame, after the frame's ATB decrement. The gauge builder C1/0700 reads only
// $99DD,X (the fill at C1/0703, the palette at C1/0754). It runs on every path out of the tick, because the ROM's
// copy sits in the main loop and none of the body's early returns skips it.
//
// ---- Idle-tick cursor walk, the per-combatant cursor $9841 (disasm/notes/battle_facing_engine.md, "THE `$A4` GROUP
// SCHEDULER" and the per-slot walk C1/333D-3489 after it) ----
// One pass does two things: (1) the $5E0D / $974A split (battle_enemy_move_modes.md V19): a requested move mode goes
// live, and its sprite assembly is rebuilt, only when the cursor reaches it; (2) the enemy idle animation: the dwell
// timer $9694 counts once per visit, and on expiry the window pose is published ($9907), the cursor advances and the
// timer reloads from the $9799 row (the next entry's dwell). The dispatch is C1/10A9 JSR C1/2D9F in the idle state
// C1/106E (A = $A4: 1..3 = enemy groups, 0 = PCs), two of every five frames; the action state has none.
// Note: the cadence is anchored, not priced: the upload-queue drain (CD/0009 -> CD/04AA -> CD/3E44) occasionally takes
// a frame more on the ROM, which the port does not model.
// Not ported here: the PC group (A4 == 0, C1/2DA9 -> C1/2F13), the PC idle machine ($9689 timers).
// ----
// CF/E3F8-E481, in every NMI: `LDA $A013 / BNE ->E401 / LDA $E5 / BNE ->E404` -- the group upload (DMA channel 7
// from the CC/F957 tables on $A4) and CF/E477 `INC $A4 / CMP #04 / BNE / STZ $A4`. The only net writer of $A4.
```

Above `if (battleCounterPhase(h)) return 0;`:

```
// ...or the handler is still in its counter loop C1/8671-881C: a victim's block 2 decoding, its name box (CD/0295,
// whose waits are CD/3E75 -> `JSL C1/0012` = C1/10E3, the menu pass alone) or its turn's C1/4058. The loop C1/8120
// has not come round, so there is no C1/106E and no dispatch C1/10A9. MEASURED, the rule's cartridge, playthrough leg
// 116 f88218-88228: `$A013` 0 and `$A0FD` 1 for the box's eleven frames, `$993B` / `$992D` / `$9912` and the enemies'
// poses still; the port visited group 1 on every one of them and its enemies' poses flickered.
```

Above `#define ROM_TIMER_FLAG_BASES 0x01B947u   /* C1/B947: the thirteen flag arrays' bases $AFB6 .. $B03A (C1/82C5) `:

```
// ---- One iteration of the battle main loop's turn machinery (C1/8120-8345) ----
// The loop head is `C1/8120 TDC / INC $0027 / STA $B2C7 / LDA #03 / JSR C1/0003` (the idle tick C1/106E and its frame
// waits -- one iteration is the port's logic tick), then C1/8130 JSR C1/B223, the end tests, and:
//   C1/81CA  LDA $99E0 / BEQ ->81EC      the Wait gate skips everything below (timers, cursors, handlers), not only the ATB
//   C1/8231  the timer pass: 143 timers $AF27 = thirteen arrays of eleven combatants, flags $AFB6 (bases C1/B947)
//   C1/82A2  on an odd $0027 only, the cursor pass: for each array Y its cursor $B179,Y walks $B163 (the turn order the
//            boot shuffled) from where it stands to the first combatant whose Y-flag has bit 7 -> `$B186 |= bit(Y)` and
//            the cursor = that index + 1; walking off the end (>= 11) puts it back to 0 and finds nothing
//   C1/8313  on an odd $0027, `JSR ($B92D,X)` for every Y whose $B186 bit is set; array 12 is the ATB and its handler is
//            C1/8461, whose C1/847E reads the combatant at `$B185 - 1` ($AEC7 - 1 when the cursor is 0).
// Arrays 0..11 are the STATUS TIMERS (disasm/notes/battle_status_pipeline.md, "THE TIMER MACHINE"): array k's timers at
// $AF27 + 11k, flags at $AFB6 + 11k (the C1/B947 bases), counts at $B045 + 11k, reload bases at $B0D4 + 11k (array 12's
// reload base is $B158, the ATB's). A flag's bit 0 is "the status is set" (C1/B0B6 re-derives it every iteration), its
// bit 7 "the timer ran out" (the pass below); the cursor pass finds bit 7 and the dispatch runs array k's handler.
```

Above `}`:

```
// ...for EVERY combatant, staged or not: ECD1 `CMP $5E32,X / BCC / LDA $5E32,X` follows the three subtractions
// whatever they took, so a curHP above its maximum comes down at the next action's close. MEASURED on the rule's
// cartridge, playthrough leg 138 (the Black Omen's 134, Incognito 40 / Peeping Doom 41): Incognito's op 07 turns
// into the hidden Peeping Doom, which takes the actor's curHP (110) over its own maximum (1, C1/9C36); at the
// action's close f29496 C1/ECA3-ECC7 rewrite `$60B0` with 110 and C1/ED1A with 1. The port clamped only a
// combatant with a staged delta: the Doom kept 110 HP and the fight ran 1400 frames longer (the leg DIFFERENT).
```

Above `if (x == 12 && (h->pcInTurn[0] || h->pcInTurn[1] || h->pcInTurn[2])) {`:

```
// ...and it is the WHOLE handler that runs then, its entry check included: C1/847E reads the combatant at the
// cursor - 1 again (`$AEC7 - 1` once the cursor pass has walked off the end), so an enemy that sat ready behind
// the arrival gate C1/84B8 takes its turn on the first odd pass after its walk's C1/3833 set `$9826,X` -- not
// twelve frames on, when the cursor comes round to it. MEASURED on the rule's cartridge, route leg 51's second
// fight (seat 0 ready, `$B188` = 81, from f7066): enemy 6 (`$B163[0A]`) refused on the pass of f7070 with
// `$982C` = 00, `INC $9829,X` by C1/3836 on f7072, and on the next odd pass, f7074 -- `$B185` = 00, the cursor
// wrapped -- `$982C` = 00 by C1/84C0 and C1/8D34, `$986F` = 06 by C1/A712: its turn. The port ran only the
// exit's sweep here and gave the turn at f7082.
```

Above `#define ROM_FLEE_MSG_SND_TBL   ROM_MSG_SND_TBL   /* D1:EE99[id]: the results-message sound, FF = none (CD/01C3`:

```
// ---- The run-away end, C1/81EC-821E (disasm/notes/battle_flee.md sec. 5, 5.1, 5.2) ----
// Reached from the turn/end check when $99CD is set and $2989 bit 5 is clear. It is one blocking routine in the ROM:
// every wait inside it runs only the frame service, so the turn machinery stands still until the module exits.
// The "Ran away!" box (CD/01B3 id 8) opens at T+3 and closes at T+79; at T+95 the run-off action $79 starts
// (C1/895B -> C1/4058), and its choreography is the background program D1:6796 (mosaic, palette fades, the enemy
// hide flags), decoded op by op in the dossier sec. 5.1. Then the end tails, FD/AAB0 and CF/FBE5 -> CD/03C9. The port
// hands back at E+35: the APU handshake after it (the battle song's fade-out) is the audio driver's clock.
// =====================================================================================================================
```

Above `static void battleModuleTail(CtBattleHost* h, int path);`:

```
// ---- The module's end tails (disasm/notes/battle_module_tail.md) ----
// The ROM runs them in the battle module, on its own frames, not at the field's ack:
//   victory (C1/83BB): the max-HP restore, the rewards unless a demo or $2880 (C1/D0A2 gold, C1/F93E XP/levels/
//     TP/techs), FD/AD17's results messages, then C1/EAE8, C1/B442 (blocks -> sheets), C1/B4E9, C1/D005 per drop;
//   defeat, demo, flee (C1/8423): the max-HP copy, C1/EA9D, C1/EAE8, C1/B442;
//   all, the debug end too (C1/8443): `$29AD = $26` (the RNG cursor the next boot reads), block +$29 from
//     $1C48.., FD/AAB0, then CF/FBE5 (the records, CtBattleStagerRecords) and the exit tail CD/03B4.
// No wait in between: under the rule all of it lands on one frame.
// Not modelled: the max-HP restore (no fight changes it), FD/B201 ($B3BD: $B2A5 += $B28C).
```

Above `if (h->glb[0x1EC] == 0 && h->endReason != 3 && !(s[0x2989] & 0x20) && s[0x2880] == 0) {`:

```
// A flee leaves $7F01EC = 0 as a victory does (C1/81F8), but its chain C1/8212-821E never calls the reward routine
// (endReason 3, battleFleeStageTick). A demo battle (C1/83D2, $2989 bit 5) takes no reward, and $2880 != 0 (C1/83D9)
// skips the items, gold, XP, TP and techs.
// No gate on the rewards themselves: C1/83E0-83F2 (`JSL FD/B201 / ... / JSR C1/F93E`) runs whatever they are, and a
// fight with no XP, gold, TP or drop still makes its tech pass. MEASURED, the ending's leg e13 (the 1D3 replicas, all
// rewards 0): the first fight's triple 69 sets `$2850` = 80 on the cartridge; the port skipped the routine, so the
// second fight learned it again (its results box, 115 frames, and every frame after it late).
```

Above `static int battleBootBandArm(const CtBattleHost* h);   // (below, with the boot)`:

```
// CD/064B-06AF, where CD/0607 ends on every NMI it runs (the block request or not): `LDX #0200 / STX $45 / INC $CE14`,
// then ONE HALF of the message window's text tiles, the half the count's bit 0 picks --
//   the window up (`LDA $CCEC / CMP #10 / BEQ ->0694`): odd `LDX #B400 / LDY #5800`, even `LDX #B600 / LDY #5980`,
//     `LDA #7E / JMP CD/3E8E` -- $200 bytes of the strip to VRAM (tiles 100-11F, or 130-14F);
//   the window down (CD/065A-0693): a fixed-source DMA of CD:06B2's zero word to $5800 (odd) or $5980 (even).
// So a line reaches the screen a half at a time: a box that opens shows one half of its text for a frame, a typed
// box grows two glyphs every other frame, and a closed window's tiles are blank within two frames. `$CE14` is never
// initialised (the count runs on from fight to fight).
```

Above `static void battleNmiHead(CtBattleHost* h) {`:

```
// The battle NMI's part the effect layer needs, in its order (D1/E780 -> CD/0C95 -> CD/088D):
//   D1/E7AF  the staging commit: $BE8D/$BE8F := $BE89/$BE8B, $BE95/$BE97 := $BE91/$BE93 (16-bit pairs), so a
//            program's TM/TS/TMW/TSW/CGWSEL/CGADSUB store reaches HDMA channels 4/5 one frame later
//   CD/08A4  CD/0607 while $CA1E == 0
//   CD/08B8  $2123 $2124 $2125 $212A $212B := $C861..$C865 (the host latch), $BE93 := $C866 (so COLDATA is two frames
//            behind the program), $C151/$C153 := $C155/$C157 (the top window record)
//   CD/08F1  CD/0AEE: channel 7 reads $C9CF when $7C is odd, $C9A2 when even
// The runner, the lock and the objslots follow in the same NMI (battleFleeProgramFrame..), then D1/E7DE's `$7C++`.
```

Above `static void battleFieldScrollAxis(uint8_t* f, uint8_t* s, int acc, int pos, int out) {`:

```
// C0/2C41: the field's layer scroll, still running under the battle (disasm/notes/battle_boot.md, "C0/2C41 is the
// field's layer scroll"). D1/E7E3 `JSL CD/0C89` -> `BRL C0/2C41` with DP = $0100, DB = $7F, on the copy of the field's
// $0920-$1DFF that C0/0918 left at $7F:2000: $7F:3415 bit 1 = BG2 drifts, bit 2 = BG3. Each axis: `ADC` the 4.4 speed
// into the fraction; the whole part (`LSR` x4, of its negation when negative) onto the 16-bit position, which also goes
// to the battle's scroll word $2C74/$2C76 (BG2) or $2C78/$2C7A (BG3); the fraction keeps its low nibble (sign-extended
// by `ORA #F0` when negative, 0 when it is 0). Only BG2's X has the `BEQ` that skips a zero fraction whole (2C70).
// The first step is the field's (C0/1895, right after C0/0918), which is the port's first battle tick.
```

Above `s[0x0153] |= 0x80; CtHdmaTableBuild(s); s[0x0153] &= 0x7F;`:

```
// C0/1899 `LDA #80 / TSB $53`, C0/189D JSR C0/00DE -> FD/C2C1, C0/18A0 `LDA #80 / TRB $53`: the build of the
// fight's entry runs with $53 bit 7 set, so mode 0 ends in the battle tail (FD/C401 / C95D: the scroll words of
// C0/0918's copy at $7F:3467) and NOT in FD/C5E2 / C732 -- the wave's phase $1DFB does not step and this set's
// wave words stay the ones its last field build wrote. MEASURED on the rule's cartridge, playthrough leg 136
// (Death Peak's snow, the fight from f804): $0153 00 -> 01 and $0158 78 -> 79 on f804 with $1DFB held AD; the
// port's plain build stepped it to AE and rewrote the set's wave (19240 px on the boot's two pictures).
```

Above `if (db0) memcpy(h->fxCgram, h->mem + 0x2200, sizeof h->fxCgram);   // the page $7E:2200 x 0200 to CGRAM 00`:

```
// D1/F4C0-F4DC: `STA $00420C` (long), `LDA $4210`, $4200 = A1, `STZ $47`, then D1/F4DE `JSL CD/09CE` -- and nothing of
// the fight's NMI service (no CD/0650 `INC $CE14`, no message-strip half, no CD/08A4 tilemap, no D1/E7AF / CD/08B8-08EA
// latches, no OAM DMA: the sprites stay as the last fight NMI shipped them). CD/09CE's stores are absolute (`STZ $4377 /
// STZ $2121 / ... / STA $4374 / LDA #80 / STA $420B`) and D1/F4C0 never sets DB, so they reach the PPU only when the
// interrupted code runs with DB = 0 -- inside C7 (the chain's uploads, `db0`). Under CD/0428-0436's fade poll and CD/044A's
// wait DB is $7E: the page stays the last one shipped and the stores land in WRAM. (picture-audit triage rank 2: legs 67,
// 51, 111, 100, 65 -- the extra INCs flipped $CE14's parity for every later typed box.)
```

Above `memcpy(gArenaFillWords, h->mem + 0x2C70, sizeof gArenaFillWords); gArenaFillMem = h->mem;`:

```
// D1/F4F5-F545: the six scroll registers take `$2C70..$2C7B` themselves -- no records any more -- with long stores, and
// BEFORE D1/F549's drift: the picture shows the counters as the last NMI left them, the fight's phase between the
// palette and the scroll kept into the tail (CtBattleArenaFillWords: these words). MEASURED on the rule's cartridge,
// playthrough leg 157 (both exits, f8920 on / f21247 on): the palette steps alone on f8930 / f21249 / f21257 and the
// scroll on the frame after; the port drew the tail from the drifted counters, a step ahead, and never made those
// pictures (31295 px each).
```

Above `static void battleFxPalRestore(uint8_t* s) {                      // CD/0E23: colours 24-31 back from $CCEE`:

```
// The effect teardown the main loop runs (C1/10A0 / C1/10BD `JSL CD/0009` -> CD/04AA). Every idle-state frame wait is
// followed by CD/0009, and CD/04B5-04C4 sends it into CD/0453 when `$CE11 == 0`, `$CCEA != 0` (the program service
// CD/1609 finished) and `$A013 == 0` (no action running). CD/0453 waits frames itself, so the main loop does not
// iterate while it runs (no timer pass, no cursor, no $A4):
//   t 0..3   CD/0453-0460  the effect VRAM put back, four $400 packets (VRAM $5000, the effect layer's BG3, fxBg3Chr)
//   t 4      CD/0463-0471  `STZ $CD0C / STZ $CA92`; `$99D2` bit 7 or `$CD07` -> the short path (CD/0497)
//            CD/0473-048C  CD/0E9D (`$CCA2` not 86 / 7B..7F) and (`$2A21` bit 0 or `$2C66|$2C67` bit 2) -> CD/0E61
//   t 5      CD/048C-048F  one frame, then CD/0CF6 (battleShadowStage)
//   t 5..19  CD/0492-0494  fifteen frames
//   t 20     CD/0497-04A2  `STX $CCA2` (0), `STZ $CCEA`, CD/0E23 (colours 24-31 back), one frame: CD/0009 returns at
//                          t 21 (the short path: t 4 -> t 5)
```

Above `static int battleFxTeardownAtOpen(CtBattleHost* h) {`:

```
// A counter's window, C1/4058: its two C1/007E waits, then C1/40A3 `JSR C1/10FA` reaches C1/1110 `JSL CD0009` before
// C1/40A6 `INC $A013`, so an effect program the provoking action left loaded (`$CCEA` set, CD/04B5-04C2) is torn down
// here, inside the open: CD/0453 runs its frames and the window opens after them. MEASURED on the rule's cartridge,
// playthrough leg 92 (Crono's tech, then Flea?'s counter "MP Buster"): the action ends on f33095, the counter's name box
// (CD/0295) takes f33095-f33106 (`$CCEC` 10 on f33097), CD/0453 is entered from C1:1110 on f33108 and its tail clears
// `$CCEA` / `$CCA2` on f33128, and `$A013` rises on f33129. The port had run the teardown from the main loop on the
// frame after the action, before the box (the box 21 frames late, f33100-f33120), which the main loop does not reach
// while the handler's tail runs the counters. Returns 1 when the teardown was entered (the open waits for it).
```

Above `if (t >= 1) {`:

```
// Every frame of CD/0453 after its first ends in CD/3E75: `JSR CD/3E7D` (the NMI) then `JSL C1/0012` = C1/10E3, the
// menu pass when the frame service raised `$993A`, so the strip's seat refresh and posts go on through it. The pass
// comes AFTER that frame's NMI: a request the service raises is consumed in the frame that raises it, as in every
// other blocking chain (the action's C1/10FA, the exit's waits, the death routine's). The main loop's CD/0009 is
// stepped at the head of the tick, ahead of its frame service (g_fxTeardownPreNmi), so its pass is owed
// (g_fxTdPassDue) and made where the action freeze makes its own (battleTickBody's `fxTd` branch); the exit's own
// CD/0453 is stepped past the service already. MEASURED on the rule's cartridge:
//  - the teardown after GATO's song (gato_wait): `$993A` 01 on row f1306 (CF:E748, the entry's frame: no pass), 00 on
//    f1307 (C1:10EB); the next requests, rows f1310 / f1314 / f1318 / f1322 / f1326, read 00 with the pass's post
//    flags up (`$A0` 80, `$99E2` 01), and the gauge tile `$0DAA` 78 -> 77 on row f1314 -- the port's on f1315, the
//    repaint a picture late (f1316: 33 px on the strip);
//  - playthrough leg 65, the teardown of rows f33318-f33338 with the cursor's key held: the blips `19 00` reach the
//    APU on f33322 and f33334, the frame after the rows their requests are raised on (`$9931` 04 / 10: f33321,
//    f33333). Every other blip of the leg (an action's passes: f33285, f33297, f33309 ..) is one frame number
//    ahead of the cartridge's in the port's trace (CT_SNDPOSTS); these six alone were on the cartridge's number --
//    a frame late (also f37959 / f37971, f43178 / f43190).
```

Above `if (h->fxTeardownLong && t == P + 1) { if (g_fxTeardownPreNmi) g_fxShadowStageDue = 1; else battleShadowStage(`:

```
// CD/048F JSR CD/0CF6, after CD/048C's `JSR CD/3E75` -- a wait, so the NMI that copies the staging into the live
// records (D1/E7AF) is the next frame's. A step run ahead of this tick's NMI head stages after it. MEASURED on the
// rule's cartridge, playthrough leg 159 (f64125, the Core): `$BE91 = 02 01 by CD/0D0E` with `$BE8D` still 11 00,
// then `$BE8D = 13 02 by D1/E7B5` on f64126; the port turned BG2 on a frame before the palette record blacked it
// (33912 px, the scene un-faded for one picture).
```

Above `if (t == (h->fxTeardownLong ? P + 16 : P)) { if (g_fxTeardownPreNmi) g_fxTdTailDue = 1; else battleFxTeardownT`:

```
// CD/0497-04A1 follow CD/0492-0494's wait (`JSR CD/3E75`), so on the main loop's CD/0453 they run after that frame's
// NMI: its CF/E3C0 uploads the page before CD/0E23 puts colours 24-31 back, and its CD/1609 still sees `$CCEA`.
// MEASURED on the rule's cartridge, playthrough leg 57 (the inn's fight, from the state cut on f2272): on f2275
// CD/088D -> CF/E3C3 (the upload), FD/E39C -> FD/E624's last copy, then `$2234 = 44 by CD/0E2E`; the port's step ran
// CD/0E23 ahead of its NMI head and showed colours 26-27's restored values a picture early (455 px of the room's light).
```

Above `static void battleObjSlotPark(CtBattleHost* h) {`:

```
// D1/F426 (JSL from CD/09BB, every frame): the effect lock. While $CFFF is set the first pass saves the eight objslot
// mode bytes ($0520 + 12k -> $CD2F + k, D1/F411) and parks every record whose mode has bit 7 or is 1x (mode := 0,
// D1/F43C-F453), once ($CE12); when it drops, the modes are restored from the save (D1/F457). The bit-7 modes are the
// scene's colour cycles (8B, 87: a lit floor's edge, a room's glow): they stand still while an effect holds the lock and
// go on from where they stood. MEASURED, playthrough leg 117 (loc 195's fight, an action with ops 2D / 2E): the floor's
// cycle holds one picture for 107 frames on the cartridge (f7378-f7485).
```

Above `static int battleFleeStageTick(CtBattleHost* h);`:

```
// The stage machine: one frame of C1/81EC-821E's blocked main loop.
// The defeat sequence, C1/813F-8164 (romdis.py 1813F 0x28), blocking like the flee's: from the check to the module's exit
// the main loop is inside it, so the turn machinery does not run; the frame service and the ladder copier do.
//   813F-814B  `$7F01EC = 1`, JSR C1/B7F2 (the queue teardown), `$A10E = 1`            (the check's frame, D)
//   814C-815A  eight C1/106E idle ticks, two frame waits each                          (D+1 .. D+16)
//   815C-8161  `STZ $A10E`, C1/354D: `JSL CD/0009`, `INC $A0FE` (D+16), a wait, `$5DF1/$5DF3/$5DF5 = 0020`, `$5DDD = 0`,
//              `$5DDE = 1` (the defeat arm of the pose ladder), and C1/35DD: the copier, 64 frames   (D+17 .. D+81)
//   8164       JMP C1/8423: the end tail (C1/EAE8, C1/B442's writeback, `$29AD`)      (D+81)
```

Above `static int battleExitLastForm(CtBattleHost* h) {`:

```
// CD/03EE-040A, in the exit after CD/03EB's wait: `$2A21 & 11` -- bit 0 with `$7F01EC` 0 -> CD/0DB1, the last form's
// end; either bit with `$7F01EC` set -> CD/0D93.
//   CD/0DB1  CD/039E (`81 10 00`, fifteen waits), a wait until `$2141` reads 0, `$CE13 = 03`, `$CE0E = 80`, CD/0DD8,
//            0x80 waits, `LDX #0084 / JSR CD/0D62`, and CD/0DD8 again.
//   CD/0D93  `STZ $99D2`, CD/039E, the `$2141` wait, `LDX #0087 / JSR CD/0D62`, a wait while `$5D9B`.
//   CD/0D62  `80 00 FF` posted, a wait, `10 3A` posted, CD/0EBD (the effect's load, on its frames), `STZ $5D9B`,
//            CD/0D33, `INC $5D9B`.
//   CD/0DD8  two waits, `JSL CD04AA`, again while `$CE0B >= 2` or `$CE0A | $CCEA | $A013 | $5D9B`.
// Returns 1 while it runs.
```

Above `else if (h->fxTeardownT) { gLastEnd.t--; battleFxTeardownStep(h); if (!h->fxTeardownT) gLastEnd.tdw = 1; retur`:

```
// CD/0453 ends `CD/0497-04A1 / CD/04A2 JSR CD/3E75 / RTS`: the frame of its tail ends in that wait, and CD/0DE2's
// test (and CD/040D's `$CA25` = 08, the exit tail's install) comes after it, on the next frame. MEASURED on the
// rule's cartridge, playthrough leg 159 (the Core's exit): `$CCEA` = 0 by CD/049C on f104670, `$CA25` = 08 on
// f104671; the port's on f104670 -- the tail's NMI a frame early, `$7C` stopped odd and `$051D` stepped 11 times
// there, the play clock a tick short: the tiles' parity and the fair's `$01F8` rolls apart to the leg's end.
```

Above `if (e == 5 && (s[0x2A21] & 0x80)) s[0x2A1F] &= 0xBF;`:

```
// CD/03B4's head: `LDA $2A21 / BPL ->03C1 / LDA $2A1F / AND #BF / STA $2A1F` -- a fight with $2A21 bit 7 gives up
// $2A1F bit 6 (the field's music kept through the fight) as it ends, so its exit posts CD/039E's fade, waits its
// fifteen frames and polls the driver's fade count (CD/042B) like any other. MEASURED: loc 188, playthrough leg 113's
// first fight ($2A1F = 40, $2A21 = 80 through the fight; $2A1F = 00 after): the cartridge posts `81 10 00` at f7976
// and leaves at f8012, the port, without this, posted nothing and left 12 frames early.
```

Above `if (e > b - 15 && e <= b && !(s[0x2A1F] & 0x40) && s[0x993A]) { s[0x993A] = 0; s[0x00E5] = 0; battleMenuPass(h`:

```
// CD/039E is the post and `LDA #0F / JMP CD/3E3B`: its fifteen waits are CD/3E75's, each the NMI and then `JSL
// C1/0012` = C1/10E3 -- the menu pass on the request the frame service goes on raising every fourth frame. CF/FBE5's
// waits before it (CF/FCFB) and CD/0516's after it (CD/3E7D) have none. MEASURED on the rule's cartridge, playthrough
// leg 65's fight ending at f68168 (CF/FCE9 `JSL CD/0006` on that frame, `--cputrace`): `$993A` 01 on row f68163 and
// 02 on f68167 (CF:E748, under CF/FBE5's waits), 00 on f68169 (C1:10EB, the first of the fifteen: a whole pass) and
// on every row to f68186 -- the requests of f68171 / 75 / 79 / 83 consumed on their own frames -- then 01 on f68187,
// 02, 03, 04 on f68199 (CD/0516's waits and the close). The port made no pass in the exit: 01 .. 0A, one every
// fourth frame.
```

Above `#define CT_BATTLE_BOOT_CPU 0      // C1/8030-8127, frames of CPU past the entrance loop: not derived (logical `:

```
// The boot's frames (disasm/notes/battle_boot_turns.md sec. 1; oracle_logical_frames.md). C1/0000 runs one frame after
// the field's D8; C0/1BAB's `JSL C7:0004` (the battle's sample set or the song) is the first thing that costs, then the
// setup, then C1/0038 -> CD/000C -> CD/04FD: the band's arm and the battle-start sound (#08 the frame before the seed,
// `$CA1E = FF`). After the seed: the band's 13 frames, C1/3681's 64-frame entrance loop (ended seed + 76), then
// C1/8030-8127 (the two sampling-with-retry shuffles and C1/8C09's AI init, no frame wait) and the main loop's first
// `C1/8120 INC $0027` at seed + 76 + k. The intro is that frame, the first head (iterPh 0); the first timer pass is its
// frame B, intro + 2. The first turn is whatever the first odd iteration's cursor pass finds (battleCursorPass12).
// Not derived: k, the CPU work of C1/8030-8127 (CT_BATTLE_BOOT_CPU takes the 0 of GATO and the 0AD).
// A --battletest fixture has the same structure from its pinned arm (CT_BHUD_ARM_FRAME; no field post measured).
```

Above `static CtBattleHost gOamCmpHost, gOamShownHost;`:

```
// The combatants' OAM, as the compose built it and as the NMI uploaded it (disasm/notes/battle_picture_lags.md). The
// frame service runs the walk stepper, then the part link, then the compose (CF/E748 `JSR CF/EFAF`, CF/E761 `JSR
// CF/F9D3`, CF/E778 `JSR CF/E83A` behind `$A028`), before the frame's main-loop iteration: the OAM mirror $0700 it fills
// holds the feet the stepper has just moved and everything else -- the cells, the poses, the offsets -- as the main
// loop of the frame BEFORE left it. The NMI at the head of the next frame ships the mirror (CF/E300-E330, behind
// CD/088D's gates). So a foot the stepper moves in frame F is on the screen in F + 1, and a pose the main loop sets in
// frame F in F + 2 (measured, the forest's Hetakes: a foot of row r in picture r + 2, a cell in r + 3).
// The port draws the combatants from their records, not from a mirror, so the mirror is the fight's state at the
// compose: the host and its WRAM page copied there (battleOamCompose) and that copy handed over at the next NMI head
// (battleOamUpload). CtBattleOamShown gives the
// picture the uploaded copy -- with the host's own "as uploaded" members (the palette rows, the dither level, the
// effect objects, the hand, the bracket, the cloud, CGRAM, the strip) taken from the live host, where the NMI head has
// already put this frame's. The afterimage's entries stay the copy's: the trail is drawn with the body it trails
// (the attract's Ice Sword: three whole frames 0 px with the copy's, 1100-1500 px with the live latch).
```

Above `static uint8_t gOamPrio[11]; static int gOamPrioF = -1; static const CtBattleHost* gOamPrioOwner;`:

```
// The cells' OBJ priority (`$99B5 + cmb`, CF/EB1E's `$9930,X | $99A9,X`) is written after the compose in the cartridge's
// frame by both of its writers -- a background program's op 0F (CD/2B5C `LDX $CD00 / STZ $99B5,X`, the runner CD/1609,
// later in the same service) and the anim-script's D9 / DA (the main loop) -- so the mirror of a frame holds the
// priority the frame before left. The port's compose comes after its runner and its main thread: the page's copy takes
// the bytes the tick began with (battleOamPrioBefore, at the tick's head). MEASURED on the rule's cartridge, playthrough
// leg 67 (Masa & Mune's tornado): `$99BB` 00 on row f32379 (CD:2B63), the same row in the port, and the picture changes
// on f32382 -- row + 3, a pose's distance -- where the port's changed a picture early.
// ...and the action gate the compose's per-combatant entry tests before the status icons (CF/EDB8-EDC0 `LDA $A013 / BNE /
// LDA $A0FE / BNE / JMP CF/EE2C`): the main loop's C1:40A9 `INC $A013` (an action's open) on row r is in the compose of
// the frame after, so the icons go from picture r + 3. MEASURED on the rule's cartridge, playthrough leg 92 (the Flea
// fight): `$A013` 00 -> 01 on row f80398 on both sides; the icons are on the cartridge's f80400 and gone from f80401, and
// the port, which read the frame's own value, took them off a picture early (181 px). The tick's head keeps the two bytes.
```

Above `static uint8_t gOamGateHid[11];`:

```
// ...and the hidden flags `$9FF7,X` the compose reads (CF/EAD7 `LDA $9FEB,X`, the shadow's CF/EA8F, the afterimage's
// CF/E9CB; X = cmb + $0C). Their writers all come after the compose in the cartridge's frame: a script's ops 29 / 2A /
// 5E / 5D (C1/5844, C1/5879, C1/5D12, C1/5CF1, the main loop) and the background program's op 80 1B (CD/2A8B `INC
// $9FFA..$A001`, the run-off's enemy hide), which the runner CD/1609 makes after the NMI's line-64 wait CD/09AA -- the
// compose is CD/0997's `JSL C1/000C`, ahead of both. So the mirror of a frame holds the flags the frame before left.
// MEASURED on the rule's cartridge, playthrough leg 107 (loc 0EC's run-off): `--hookpc CD2A8B` visits on f14760 at line 64
// and `--hookpc CFE83A` at line 225 of every frame; the three hidden enemies' cells (OAM 4-27) are in the cartridge's OAM
// to f14761 and gone on f14762. The port took the flag at its compose after the runner: the cells off a picture early
// (62 px in front of Crono on f14761). Leg 34 (a script's op 29, `$9FFB` 01 on row f15961, the enemy still on the
// cartridge's picture f15963) is the same law from the main loop's side.
```

Above `static uint8_t gOamPrePub[0x26]; static int gOamPreAscOn; static int gOamPreAscPose[11]; int gOamPreF = -1;`:

```
// battleAdvanceAction is both halves of an action's frame: the service's engines (CF/EC78's feet, the trail, the effect
// objects) and the main loop's script with its pose machine (C1/423A -> C1/42C4, whose C1/4307 `JSR C1/1C4A` publishes
// `$9907,X`). The poses that script sets are the main loop's: the mirror of this frame holds the ones the frame before
// left (the forest's Hetake: `$990A` 03 on row f439, the new cell on the cartridge's picture f442 -- a picture after
// a foot of that row would be). battleOamPosesBefore keeps them from ahead of the action's step and battleOamPosesKeep
// puts them back into the compose's copy.
// ...and so is the ground shadow's flag: the script's ops D0 / D1 write `$A5D8,X` (h->ascShadow), which the compose's
// CF/EA8A reads -- the Hetake's hop: the cell on picture f442 and its shadow under it on f443, a picture later. (The
// hop's offset `$A4AF` is the service's own, CF/F158-F18B: it stays the frame's -- but for a script's ops C4 / C5,
// battleOamPosesKeep's last lines.)
```

Above `for (int c = 0; c < 11; c++)`:

```
// ...and the foot a script's teleport writes (ops 19 / 1A / 1B end in C1/561F `STA $1D0C,X / STA $1D23,X`): the
// main loop's, where a slide's steps are the service's (CF/F13F / CF/F149) and stay the frame's. Measured, the
// forest's Hetake back from its hop: the slide's last step `$1D27` 5E on row f714 (CF:F149) and the script's snap
// to the goal, 5F, on row f715 (C1:5639), both sides; the cartridge's mirror has the step on row f714 and the snap
// on row f716 -- pictures f716 and f718, a held picture between them that the port did not have.
```

Above `for (int c = 0; c < 11; c++)`:

```
// ...and the offset `$A4AF` a script's op C4 / C5 steps (C1/6F9A: `LDA $A4AF,X / CMP $80 / BEQ / CLC / ADC $81 / STA
// $A4AF,X`, C1/6FC9 and its target-list twin C1/6FE1): the main loop's too, where a slide's hop is the service's
// (CF/F158-F18B) and stays the frame's. MEASURED on the rule's cartridge, playthrough leg 29 (the enemy's action
// `$9877` 36, its hop in place): `$A4B2` F0 E8 E4 E2 E1 E2 E4 E8 F0 00 by C1:6FCC on rows f3732-f3751, the same rows in
// the port, each step on the cartridge's picture row + 3 like a pose; the port's mirror took the step on its own
// frame, a picture early (294-676 px on the step's picture, ten of them a hop).
```

Above `static int battleBootResumeFrame(const CtBattleHost* h) {`:

```
// The frame the boot's main thread is back from the song's upload (CF/FB8E's `JSL CD/0000` returns) and runs on to its
// next wait: the WRAM clears, C1/8000, the stager C1/0023 `JSL CC/E2E4`, C1/0299, C1/283D, CC/ED87. Under the rule it is
// the frame after the upload's last, four before the band's arm (the arm's `2 + apu + 3 + 1`: the NMI's step machine
// `$98CA` reads 1, 2, 3, 4 on the four frames between -- leg 51, f622-f625, the seed on f626). Without the rule the
// eighteen setup passes are a frame each (sequence_table.md 11.10) and the stager's pass among them is CPU time: the
// first of them stands for it there.
```

Above `static const CtBattleHost* g_stripHost;`:

```
// The strip's NMI upload (disasm/notes/battle_hud_upload_pipeline.md sec. 1): D1/E77C -> CD/0C95 -> CD/088D with the
// fight's NMI (`$7E` = 1 / 2; 0 in the boot, CD/09F1, until C1/0034's JSL CD/0003, as the pad latch's gate in
// battleNmiTail), `$CE0F` = 0 and no Start pause (`$CD02`, CD/08AF): CD/08B4 JSL C1/0009 = JML CF/E300, whose
// CF/E334-E37D DMAs the posted text image (the one-slot record's source $9EF6/$9EFC/$9F02: $00:0CC0, $7E:A6E1 or
// $00:0E80) x $180 to VRAM $7820, `STZ $A0`, and CF/E37F-E3C0 with the flag `$99E2` $00:0B40 x $180 to $7A00. It copies
// the buffer as it is at the NMI, so the copy at the end of the tick is the same: a post of main-loop frame P is on
// the port's picture of frame P (the cartridge's thumbnail P + 2, sec. 3). Rows 0 and 7..8 keep the boot's image.
```

Above `int CtBattleRenderClock(const CtBattleHost* h) {`:

```
// The render layer's clock. field.c draws three things on a clock of the module's own frames, calibrated on the pinned
// fixture boot (arm CT_BHUD_ARM_FRAME): GATO's pose cursor (ctAnimengPoseIdx and the death latch deadStandFrame), the
// low-HP digits' blink (C1/0620's `$A110`, CF/E58A's 12-frame countdown) and the combat-live gate
// CT_BATTLE_COMBAT_LIVE_F. On the cartridge each of them is locked to the fight, not to the module's start (a shorter
// boot brings them all sooner by the same frames), so when a fixture's pinned boot moves (battleBootBandArm: 11 frames
// sooner under the rule) the clock moves with the fight. A boot whose upload is priced (bootApuFrames) keeps the
// module's frames: its arm is not the pinned one.
```

Above `if (battleSfxPost(h, 0x19, 0x42, 0x80) || !gBattleSndOn)`:

```
// The ready chime (disasm/notes/battle_ui_sfx_sites.md part 1/1.1). C1/856D `LDA #01 / JSR C1/0003` -> C1/0051
// entry [1] = C1/1B19, the ready-enqueue routine, whose `INC $95DA` (C1/1B3E) falls through into C1/1B41's chime
// post (`$1E01 = 42 / $1E00 = 19 / $1E02 = 80 / JSL C7/0004`). C1/1B41 has no caller of its own, so the chime is
// the enqueue's, not a "command window opened" hook: the ROM chimes again for a second PC while the first PC's
// window is open, and a submenu or target select cancelled back to the command window posts the blip (id 00).
// The enclosing `!battleQueued && !pcInTurn` is C1/854F's `LDA $93EE,X / BNE` edge, and battleEnqueue's own
// `$A6D9,X != 0xFF -> return` is C1/1B1C's re-entry bail.
```

Above `h->schedWalk = 0;`:

```
// ---- The $A4 group scheduler (battle_facing_engine.md). The counter is four instructions in bank CF:
//     CF/E477  INC $A4 / CF/E479 LDA $A4 / CMP #04 / BNE / CF/E47F STZ $A4     free-running 0->1->2->3->0
// Bank C1 only borrows it: C1/10A4 snapshots it into $993B, C1/10A9 dispatches the group (A = $A4, from C1/2DA2;
// C1/3234 is three copies of `DEC A / BNE / DEC $A4 / JMP <group>`, so the counter is both the credit and the group
// id), and C1/10B3 puts the value back. One extra bump exists, C1/34A4, gated on `$A4 != $993B` and `$A4 < 3`.
// The INC is the tail of the NMI's upload service CF/E3F8-E481 (`LDA $A013 / BNE skip / LDA $E5 / BNE upload`), so it
// runs on every NMI with no action open and $E5 set; $E5 is the idle tick's (1 through its first wait, 0 through its
// second and from C1/4062 to the next C1/10C4). Under the rule that is once per two-frame iteration, on its frame A.
// The walk dispatch C1/10A9 is frame A's (battleIterFrameA); the teardown frames hold it, because CD/0453 runs inside
// the CD/0009 that C1/10A0 calls between the wait and the dispatch.
```

Above `if (h->frames == 1) memcpy(h->mem + 0x2200, h->mem + 0x2000, 0x200);   // (THE STAGING'S PAGE)`:

```
// C0/0409, the tail of the field's staging C0/039B (C0/038F, in C0/024C): `LDX #2000 / LDY #2200 / LDA #01FF / MVN
// $7E,$7E` -- the whole base page onto the live page, in the iteration that ends at C0/18A4 (tick 1 here), before its
// C0/00DE steps the colour records. MEASURED on the rule's cartridge, playthrough leg 51 (`--monitor 7E229E:2 --writer`
// from f570): op D8's `$0117` = 21 on f581, `$229E` F106 (the record's, FD:E475) on f582 and B607 -- the base's -- on
// f584 by C0:0416, the frame before the module's init (`$7C` = 00 on f585); the record's next write is f586. The port had
// no such copy: the boot's own, CC/E6EC (battleBootPalettes), stood in for it at the entry.
```

Above `h->composeHeld = h->mem[0xA028];`:

```
// The OAM compose (CF/E8AF) runs in the V-IRQ chain that the NMI interrupts, at vPos 13 of the frame after the IRQ,
// so it reads $993C as the previous main loop's script left it and the next NMI uploads what it wrote (the picture
// shows a script's change two frames later).
// The compose is gated on $A028 (CF/E764 `LDA $A028 / BNE ->E77B` over CF/E775 `DEC $A012` and CF/E778 `JSR CF/E83A`):
// it runs in CD/0997's `JSL C1/000C` -> CF/E58A, ahead of the runner and CD/09B2's `$A028 := $CD29`, so it reads the
// value the previous frame left. While it is set (program op DE 01) nothing of the compose runs and the OAM shadow
// keeps what the last one wrote.
```

Above `if (!h->composeHeld) memcpy(h->presCmp, h->mem + 0x96F5, sizeof h->presCmp);`:

```
// ...and the presence bytes it gates each combatant on (CF/E845 `LDA $96E9,Y / BEQ`, Y = $0C + cmb: $96F5 + cmb). A
// combatant the main loop makes present is in the list of the next frame's compose and on the picture after its upload.
// MEASURED on the rule's cartridge, playthrough leg 114 (Giga Gaia's hands back): `$96F5` 7 / 9 rise on f63095 (the
// `--peek` series), their cells 80-8E / A0-AE are at y 240 in OAM to f63096 and at their feet from f63097; the port drew
// the hands as the byte rose (3116 px on f63096).
```

Above `if (bandSeed) { s[0xCA1F] = 0x17; s[0xCA1E] = 0xFF; }        // CD/0507-050F`:

```
// CD/04FD whole: `LDA #08 / LDX #0080 / JSR CD/3B71` (the post), `JSR CD/3E7D` (a frame's wait), `LDA #17 / STA $CA1F
// / LDA #FF / STA $CA1E` (the seed), `JSR CD/3E7D`, `RTL`. The seed is written by the main thread when its wait
// returns -- after the NMI of that frame has made its two animator calls on an idle band -- and the animator first
// meets it in the NEXT frame's NMI (FF -> 01 on the first call, one step on the second). Measured on the rule's
// cartridge, the forest recipe: `$1E01` 08 on row f229, `$CA1E/$CA1F` FF 17 on row f230, 01 16 on f231, 01 14 on
// f232 .. 01 00 on f242, 00 00 on f243, where `$E5` first reads 1 (the entrance loop). The port seeded ahead of the
// frame's animator: 01 16 on row f230, the band and the entrance loop a frame early and an idle frame before the
// main loop's first head (row f306 on both sides).
```

Above `if (h->pcLadderLoop > 0) battleOamPosesBefore(h);`:

```
// ---- The entrance pose ladder, the last thing the boot does ----
// C1/0023's boot ends `JSL CD/000C / JSL CD/0012 / BNE ->1003C / JMP C1/34DB`: the entry-fade loop blocks until the
// band's steps are done, and the fall-through arms the pose ladder with window 0x30 (C1/34F7 `LDA #30 /
// STA $5DF1,Y`). $5DF1 has exactly four writers in the image: C1/34EB/34F7 (#00/#30) and C1/35BE/35CA (#00/#28);
// window 0x20 is armed nowhere. Both arms gate per seat on `$A09B,X`: zero -> the window, non-zero -> window 0.
// The stepper runs before the arm in the frame: the copier's loop (the only caller of C1/369A) begins on the frame
// after the arm, so the arm frame itself does not tick. It is placed ahead of every gate below because the ROM's loop
// blocks the boot (pre-combat) or the end-of-fight code (the victory/defeat arms): nothing else runs while it steps.
// The stepper is the main thread's (C1/3686-3693: the loop's frame wait, then C1/369A, publishing through C1/1C66): its
// pose is in the NEXT frame's mirror like an action script's (battleOamPosesBefore / battleOamPosesKeep). Measured on
// the rule's cartridge, the forest recipe's entrance: `$9907` 30 on row f244 and Crono's ready cell on picture f247.
```

Above `for (int k = 0; k < 4; k++) {`:

```
// CF/E6AA-E6D3, every pass (both of E5AA's paths reach it, FE607 / FE60F / FE637 / the fall-through): OAM entries
// 0-3's attribute `LDA $0703 / AND #F1 / ORA $9F46 / STA $0703` (and $0707 / $070B / $070F) -- the palette field
// follows `$9F46` (op C9's EOR #08 sets palette 5) whatever the four entries hold, the bracket or the hand. The main
// loop's own writes (C1/1115's bracket, C1/1992's 32 for the hand) come after it in the frame. MEASURED on the
// rule's cartridge, playthrough leg 116 (f119154 `$9F46` 02 -> 0A): the hands ship 32 on the picture after a rebuild
// and 3A on the next three; the bracket turns 3A/7A/BA/FA on f119156 with no rebuild ($9931 = BE).
```

Above `if (!battleCounterPhase(h))                                   // (the counters' actions over: C1/881C)`:

```
// C1/881C -> C1/AC75 -> CF/FE20: the deaths with no routine, after the loop -- after each counter's whole action
// (C1/8780 `JSR C1/8CF9` plays it), not at its decode. MEASURED on the rule's cartridge, playthrough leg 157 (fight 2,
// Lavos's death counter, f8860-f8896): `$A0AB` stays 00 and `$AEB3` 01 until f8897 (`$A0AB = 02 by CF/FE30`, `$AEB3 =
// 00 by CF/FE33`), so Crono's Lightning2 confirmed at f8886 opens its target select on the dying Lavos; the port's
// stores at the decode had marked him (`$A0A8,X` != 0, C1/2051) and vetoed the select (404 px, f8888-f8904).
```

Above `if (!wasFrozen) battleMoveStepper(h);                            // CF/EFAF: the NMI's, whatever the main loop`:

```
// The death-routine freeze (battle_death_dissolve_order.md addendum): while a corpse is still running its routine the
// ROM holds the battle's whole simulation, so the enemy walk, the deferred think dispatch and the reactive counter
// stall with the ATB (the tick gate itself is held further down). The dissolve and the action-window FX go on.
// The idle tick's walk (C1/10A9 -> C1/2D9F): on a dispatch frame, visit the $A4 group (the $5E0D->$974A commits and
// the idle window ticks), gated like the mode machine below. Not while the demo's C1/B967 is between its turn and
// C1/40A6: the ROM is inside the call, not in the idle tick ($A4 still counts, but C1/10A9 is never reached).
// The NMI's stepper comes first: a frame is its NMI and then the main loop's iteration up to the next wait, so the
// walk dispatch below (C1/10A9, main-loop work) finds the feet this frame's CF/F978 wrote. A PC's re-aim reads them
// (C1/2F54 -> C1/2986 and C1/0222 over $1D0C / $1D23). MEASURED, the rule's cartridge, playthrough leg 119 f20016:
// seat 2 re-aims at enemy seat 6, whose foot the stepper moved (9B,97) -> (9C,96) on that frame (CF:F9CE / F9C5), and
// `$96DB+2` takes 02, the facing of the new foot (bearing 60); the old foot's is 01 (bearing 5C), which the port
// stored while its dispatch ran ahead of the stepper.
```

Above `#define BT_MV_FLUSH() do { if (mvDefer >= 0) { battleMoveTick(h, mvDefer); mvDefer = -1; } } while (0)`:

```
// C1/106E-1099 is the main loop's iteration head, and the head runs in the same frame as the previous iteration's
// tail, after that frame's service (the INC) and its walk dispatch, before `JSR C1/007E` waits for the next NMI. The
// port's iteration marker is schedWalk.
// The same stall holds while the main loop's CD/0009 is inside the effect teardown (battleFxTeardown): the mode machine
// C1/3714 that starts a walk runs from the idle state (C1/10B5 / C1/10DC), behind the CD/0009 that is holding it.
// The idle loop's two frames call C1/3714 at different places: frame A after the walk dispatch (C1/10A9 -> C1/10B5),
// frame B AFTER the menu pass (C1/10C4 INC $E5, C1/10C6-10DA, then C1/10DC). On frame B the pass can confirm a command
// -- $99E0 back to 0 (the Wait submenu's freeze, C1/3714's own `LDA $99E0 / BNE`) and the turn picked -- and the mode
// machine runs right after it in the same frame, before the turn's handler holds it from the next iteration on (leg 91,
// Flea: the cartridge's $9897 steps at the confirm f30969, the port's did not, so her next walk started a frame late,
// ended a step short, and every later Flea action slid from a point 2 px off). So a frame that will be a frame B
// (iterPh odd now: the gate below increments it) keeps its C1/3714 for after the menu pass; every return before that
// runs it where it stood (mvDefer), so no frame loses its pass. `handlers` is read here, before the confirm.
```

Above `if (wasFrozen) {`:

```
// ===== $A013 action freeze (battle_loop.md addendum sec. E-H and part 2). While an action animates ($A013 = 1) the
//       ROM's action routine C1/4090 owns the frame: CF/E745 does not run, so $993A is never produced and the battle
//       tick C1/10E3 (`LDA $993A / BEQ`) never fires, and the whole post-intro scheduler freezes. Returning here,
//       before the tick accumulator, holds the ATB, the enqueue, the dispatch, the end check, $95D5 and the HUD for
//       every combatant, in Active and Wait mode alike. The action window already advanced on this frame
//       (battleAdvanceAction), which clears $A013 at the span end. The debug end (step A) ran above this.
//       Note: the freeze halts only the scheduler, not the PC command menu: the action loops call the menu pass
//       themselves (C1/10FA from the pre-roll's C1/4943 x8, C1/40A3, the script loop's C1/40B6 and the $5D9B wait's
//       C1/40E4, each after its frame's wait), so a request raised in an action frame is consumed on that frame.
//       From C1/4116 on (the close's CC/F06B, C1/305C, the waits at C1/414B / 41B4 / 41B7) there is none: a request
//       raised there waits for the idle loop's frame B. A confirm made here is queued; the dispatch runs it after.
```

Above `else if (h->stResumeX < 0) { if (!battleCounterPhase(h) && !gEarlyScan) battleIterHead(h); }   // (a counter t`:

```
// (While C1/B762's scan runs the handler stands ahead of C1/8640: its counter loop and C1/881C are still to come, so the
// action's return into C1/8120 is too (leg 116 f118290's last fight: Gato's tech fells enemy 3 at f2697 and provokes two
// counters; the cartridge runs ONE head, after the second counter's end at f3876 -- the port ran the close's head, parked
// it behind the corpse's routine, and then the counter loop's own: `$0027` 3F -> 41 against 40, the ATB handler's parity
// flipped and the next enemy acted two frames early).
```

Above `memset(s + 0xB328, 0, 0x84);`:

```
// (C0) The Wait-mode freeze (battle_atbmode.md part 2, ROM C1/1167 -> C1/81CA): $99E0 = $99E1 while a PC Tech/Item
//   submenu is open ($95DB in {1,2}), else 0, and while $99E0 != 0 the timer pass below is skipped for every
//   combatant. Target select ($9609 = 1, $95DB = 0) does not freeze. In Active mode ($99E1 = 0) it never freezes.
//   ($99E0 itself is the menu pass's, battleMenuInput C1/116A-1187, not recomputed here.)
// (C) The iteration's timers and cursors (battleTimerPass / battleCursorPass12, C1/8130-8311). The parity the cursor
//     pass tests is the one `C1/8121 INC $0027` wrote at this iteration's head, two frames ago (the INC itself is the
//     next head's and runs after this tail, battleIterHead). C1/81CA's Wait gate skips the whole pass, cursors
//     included. The ATB counts on its flag, not on "alive, above 0, not FF": the demo's enemies, parked at FF by
//     C1/8106, read FE after the first pass. A dead combatant stops because its flag is 0 (C1/B2BB), which also keeps
//     a corpse's entry out of the cursor.
// C1/8130 JSR C1/B223: the dead-flag sweep runs on every iteration, right after the idle tick; this is where a
// combatant that died has its flag taken to 0 (C1/B2BB) and so leaves the timer pass and the cursor.
// ...and before it, C1/812C JSL FD/ACFD: the delta slots $B328..$B3AB := 0 at every iteration, so what a status
// handler stages below (C1/EBF8) is all C1/EC7F finds (the port's own actions stage their slots without applying them).
```

Above `if (s[0xCD05] && !(!s[0xCE11] && s[0xCCEA] && !s[0xA013])) battleTypewriterStep(h);`:

```
// C1/8186 #08 -> C1/356D opens with `JSL CD0009` (CD/04AA), before any wait: when no program is to be taken down
// (CD/04B5-04C2: `$CE11` = 0, `$CCEA` != 0 and `$A013` = 0 would enter CD/0453 first) it reaches CD/04DB `JSR
// CD/04DF`, one more typewriter step after the main loop's own this frame. MEASURED on the rule's cartridge,
// playthrough leg 157 (f21220, the victory's frame): CD04DB / CD04DF twice in the frame, `$CCED` 08 -> 0A; the port
// typed the box's last glyph a frame-step late (27 px over f21222-f21228).
```

Above `if (h->demoPass && !h->actActive && h->schedN == 0) { battleDemoEnd(h); return 0; }`:

```
// (F.5) The committed PC command is dispatched by the handler (C1/8461 -> C1/8570, battleTurnHandler12) on an odd
//     pass, then C1/4058's two waits (battleThinkTick).
// (G0) The demo pass returns. The pass that took C1/B725's commands only comes back to the main loop once the action
// it decoded has run (C1/B967 contains it), and its tail C1/83AE is `LDA $2989 / BIT #20 / BNE ->83B8` where every
// other fight `JMP C1/8120`s into the next pass. The demo ends instead: C1/83B8 JSR C1/B3D2 (each present, unhidden
// enemy slot's staging record +7 = `AND #40 / ORA #40`), and C1/83D2's second bit-5 test skips the victory block
// straight to the common exit C1/8423. No kill, no victory, no rewards.
// C1/83BB-83CF and C1/8425-8434 put back $5E32/$5EB2/$5F32 from $B316/$B318/$B31A (battleMaxHpRestore: the victory's
// in CtBattleVictoryRewards, the common exit's in battleModuleTail).
```

## src/core/battle/battle_move.c (rc_battle_move.py)

Above `BT_MVREQ(h, slot) = mode; (void)tgtCmb;`:

```
// The arm is a request. $5E0D,X (mvReq) is what every arm site writes -- C1/9833 / C1/9891 (the AI decode,
// mode 0 included), C1/3793 (class 0) -- and the live mode $974A,X (mvMode) has one writer, the idle-tick walk's
// commit C1/3364 (battle_enemy_move_modes.md V19), 1..6 frames later at the next visit of the slot's group.
// (mvTarget is not written here: $5E15 -> $9752 is copied by the mode machine's own pass, C1/3742-374A, before any
// handler reads it.)
// $5E15,X itself is kept too: the attack's turn reads its target there (C1/99CE, battleAiTurn).
// (Not `$9752,X` itself: the mode machine's own pass copies `$5E15` -> `$9752` (C1/3742-374A, battleModeMachine3714),
// and until then the byte keeps the last target. MEASURED on the rule's cartridge, route leg 124: enemy 1's arm at
// f27755 (`$5E16` = FF) leaves `$9753` = 02 until C1/374D's FF on f27762; the port wrote its lead-PC stand-in, 00.)
```

Above `static void battleMoveReacquire(CtBattleHost* h, int slot) {`:

```
// The projected step against every other body -- C1/28B0. Y walks all 11 combatants: Y == self skipped, $96F5,Y == 0
// (not present) skipped, $9FF7,Y bit 7 (hidden) skipped, $A5CD,Y bit 7 skipped (the anim script's flag, C1/5821/5835;
// an airborne Avian carries it and blocks nobody); the caller's box (C1/285A on the projected position: X +-$971E,
// Y -$9729..+8) vs Y's box; any overlap returns 0x80 (|1 when Y is an enemy), else 0. The verdict is the sign bit.
// Approach handler (mode 1, C1/379A): re-base to the live pos, bearing = atan2(self -> live target); each invocation
// first tests arrival (box overlap) -- overlap -> stop the mover and fire the deferred dispatch; else arm a fresh
// 8-phase segment along the bearing (it chases the live target, re-based every 32 f segment).
// Re-acquire handler (class 0, C1/3772 -- live modes 04 and 1A). It stands still while its condition is false:
//   C1/3772  LDX $9C
//   C1/3774  LDA $9829,X / BEQ ->RTS          no arrival latch -> nothing to re-acquire
//   C1/3779  STZ $A5FD,X                      (the sixth of class 6's re-capture clears)
//   C1/377C  LDA $9752,X / TAY                the move target
//   C1/377F  LDA $1D0C,Y / CMP $9831,X / BNE ->3790
//   C1/3788  LDA $1D23,Y / CMP $9839,X / BEQ ->RTS    victim still on the recorded foot -> nothing
//   C1/3790  LDA $5E1D,X / STA $5E0D,X        hand the saved mode back
//   C1/3796  STZ $9829,X                      and drop the arrival latch
//
// so an enemy that has arrived at its victim resumes its approach the moment that victim walks away. The other
// half is class 4's settle (C1/3B45-3B58), which saves the mode and records the foot. The restore is a request
// ($5E0D, mvReq), committed to the live mode $974A by C1/3364 (see battleMoveArm). Class 4 re-derives the settle on
// every pass (C1/3B24-3B3E); it writes nothing sticky.
```

Above `static void battleMoveApproach(CtBattleHost* h, int slot) {`:

```
// Class 1 -- the approach, C1/379A..38BE. Per handler pass:
//   C1/379C  STZ $A5FD,X
//   C1/379F  $9791,X set -> the stored bearing $9786,X; else re-base $98AF/$98B7 := self, bearing := atan2(self ->
//            target $9752,X) (C1/37AB-37C9)
//   C1/37CC  $AE := 8; $9786,X := bearing; $8C/$8E := trig(bearing)*8 (the step); $96DE,X := C0/F700[bearing]
//   C1/37F2  the live feet of target and self -> $A039/$A050
//   C1/3813  the arrival test, by mode: dist2(self, target) = |dx|^2+|dy|^2 (C1/2B49-2BA3, the hardware multiply)
//            against $9893: mode 1 -> 0x0400 (32 px, C1/2AEF), mode 2 -> 0x1000 (64 px, C1/2AFB), mode 3 ->
//            0x0010 (4 px, C1/2B07); any other mode of this class -> arrived outright (C1/3827 BNE ->13831).
//            <= arrives (C1/2BA5 CMP / BEQ / BCC).
//   C1/3831  arrived: INC $9829,X; $5E1D := $5E0D; $9831/$9839 := the target's foot; STZ $98A7,X. Done.
//   C1/3851  not arrived: the projected position self+step -> $A03C/$A053,X; its box (C1/285A); $9875 := (mode
//            == 3); the arena grid C1/2926 -> blocked?; else, unless mode 3, every other body C1/28B0 -> blocked?
//   C1/388D  blocked: bearing := ((bearing + 0x40) & 0xC0) -- quantized to the nearest axis; $9786,X := it;
//            INC $9791,X (next pass uses it as is); STZ $98A7,X -- no segment this pass.
//   C1/38AF  clear: STZ $9791,X; $98A7,X := 1 -- the segment starts (the phase is 0 from the last end, CF/F9A5).
// There is no ready-hold and no box-overlap arrival: the distance law decides (GATO holds at 26 px: dist2 <= 0x400).
```

Above `static void battleMoveReturn(CtBattleHost* h, int slot) {`:

```
// Return handler (mode 6, C1/3A3D; battle_ai_interp.md sec. 9):
//   fresh pass ($9791 latch clear): away = atan2(victim->self); ref = victim.live + trig(away)*$AE
//   ($AE = 0x40, or 0x80 when $A2B5 == 0x10) stored $A5E4/$A5EC; the per-quadrant crossed test on
//   sign(self-ref) (C1/3ABC matrix) -> crossed => bearing += 0x80 (the reverse oscillation).
//   latched pass: reuse the stored bearing (skip recompute/reverse).
//   Every pass: settle when dist^2(self, ref) <= 0x10 (the 2B13 threshold; 4px) -> park + face front +
//   the $9829 arrival latch. Else stage the 8px step; the arena grid test (C1/2926 over the step's box):
//   blocked -> bearing = ((bearing + 0x40) >> 6) << 6 (axis-quantize, C1/3B90) + set the latch + no move
//   this pass (the axis-pure dance segments); clear -> clear the latch + walk the segment.
```

Above `static void battleMoveWander(CtBattleHost* h, int slot) {`:

```
// Wander handler (class 5, C1/3BC2 -- modes 0D/0E/0F), the Hetakes' movement. Its head is class 4's: realigned at
// `JSR C1/0222` the two bodies agree for 0xA1 bytes (0x13ABC / 0x13C46, +0x3A), with the same operand setup ($D3/$D4
// <- the move target $9752,X through $1D0C/$1D23, $D5/$D6 <- self $1D0F/$1D26,X, also the segment base $98AF/$98B7).
// Three things differ:
//   1. The reference radius: C1/3BF2 `LDA #20 / STA $A5FC`, then C1/3BF7-3C01 `LDA $A2B5 / CMP #0E / BNE /
//      ASL $A5FC` -- 0x20, doubled to 0x40 for mode 0x0E only (class 4's is `#40`, doubled for mode 0x10). $A2B5 is
//      the mode being dispatched (stored by C1/3752 just before `JSR ($3760,X)`, its single writer).
//   2. The settle threshold: C1/3CBB calls C1/2B1F, not class 4's C1/2B13 -- entry stubs of one routine seeding
//      $9893/$9894 = 0x0100 vs 0x0010, compared at 0x12BA5. So class 5 settles at dist^2 <= 0x0100 (16 px).
//   3. Settled does not park: class 5 JMPs to C1/3D40, the orbit arm below. That is the wander.
// The far arm is class 4's tail (0x13B62 / 0x13CD4, +29) with two edits: class 5 inserts `LDA $A2B5 / CMP #0F /
// BNE +5 / LDA #01 / STA $9875` after the STZ $9875, and its second-probe skip compares #0F where class 4 compares
// #03. Plus the mode-0x0D park at C1/3CC6-3CD2.
```

Above `static void battleMoveFormation(CtBattleHost* h, int slot) {`:

```
// Formation handler (class 6, C1/3E33 -- modes 0A/0B/0C): the orbit family of class 5, with three differences:
//   1. It orbits a remembered centre, not the live target. On its first pass since any other class ran (C1/3E41
//      `LDA $A5FD,X / BNE`) it captures centre = (selfX, selfY + 0x10) into $A605/$A60D,X, seeds its angle $A615,X
//      to 0xC0 and its direction $A61D,X to 0. Six handlers clear $A5FD,X (classes 0-5, `STZ $A5FD,X` at
//      C1/3779/379C/38C1/395B/3A3F/3BC4) and only C1/3E46 sets it, so a pass of any other class makes it re-capture.
//   2. The orbit is an ellipse: C1/3E86 puts the radius in $AE for Y, C1/3E99 `LDA $A625 / ADC #20` radius+0x20 for
//      X. The radius is 0x20, halved to 0x10 for mode 0x0A (C1/3E80 `LSR $A625`; class 5 doubles for its special
//      mode), so mode 0x0A sweeps an ellipse of 0x10 by 0x30.
//   3. Blocked backs off first: C1/3F1A loads 0x58 (0x30 for mode 0x0A) and C1/3F30/3F38 subtracts it from the angle
//      when the direction is 0, adds it when 1, then C1/3F46 flips the direction (class 5's flip, C1/3E24, has no
//      rewind).
// The angle persists in $A615,X across passes (class 5 recomputes it from the target). In battle this handler is the
// only writer of $A605/$A60D/$A615/$A61D/$A625.
```

Above `// The tail classes 2, 3 and 7 share: commit the projected step into the C1/283D mirror, box it, and run`:

```
// ---- Classes 2, 3, 7 and 8 (C1/38BF, C1/3959, C1/3F5A, C1/4021; `ct.exe --sweepmoveclass` checks them) ----
// They are not parameters of class 1:
//   * class 1 keeps a stored bearing while $9791,X is set; 2, 3, 7 and 8 always re-base and re-aim.
//   * class 1 arms $98A7,X at the end, on the clear path; 2, 3, 7 and 8 arm it before the tests and only disarm it
//     on the stop path.
//   * class 1 stops on a distance threshold and deflects when blocked (bearing += $40 snapped to $C0, INC $9791,X).
//     Class 2 has no distance test: a block is its arrival. Class 3 stops on a block or when the quantised axis
//     coordinate matches. Class 7 stops on a block only.
//   * classes 7 and 8 do not `STZ $A5FD,X` (C1/3F5A opens `A6 9C BD 0F 1D`, with no `9E FD A5`), and class 8 has
//     no step, no box, no collision test and no arrival.
// The class table CC/FBAB[0x00..0x1F] (`python tools/romdis.py 0xCFBAB 32`): class 2 = modes 07/1B/1E/1F, class 3 =
// 08/09, class 7 = 11..18 and class 8 = 19 alone. Class 7's `else` arm is mode 0x18.
```

Above `static int battleNmiFootMarked(const CtBattleHost* h, int c) {`:

```
// CF/EFAF + CF/F978, the NMI's stepper: `LDA $A013 / BNE / LDA $A0FD / BEQ -> JMP CF/F978`, then per slot `LDA $98A7,X /
// BEQ next / DEC $9819,X / BNE next / reload from $9742,X / phase += $98C2,X` and the foot from the base. It reads the
// segment's flag and nothing else: no presence, no mode, no Wait submenu ($99E0 is C1/3714's), and it is not behind the
// main loop's CD/0009 -- an action's close tail and the effect teardown leave the walkers stepping (a return segment
// in flight steps on the frame after `$A013 = 0`, while C1/3714's counter $9897 is still frozen).
// CF/F9D3, the parts' link (the NMI chain's CF/E75C `LDA $AA63 / BEQ / JSR CF/F9D3`, every frame, after the stepper
// and the action's movers): `LDA $A002 / TAY`, then for X = 7..0 with `$96F8,X` set: `$1D0F,X = $1D0F,Y + $AA64,X`,
// `$1D26,X = $1D26,Y + $AA6C,X` -- a multi-part boss's pieces (e.g. Zombor's halves) stand where the master stands,
// plus their staged offsets.
// THE MAIN LOOP'S FOOT WRITES AGAINST THE NMI CHAIN. A frame is its NMI chain -- CF/E748 `JSR CF/EFAF` (the movers), CF/E753
// `JSR CF/ECC2` (the effect objects' links), CF/E761 `JSR CF/F9D3` (the parts' link), CF/E778 `JSR CF/E83A` (the compose)
// -- and then the main loop's iteration, whose script is the only main-loop writer of a foot inside an action: C1/5631-
// 564A (ops 19 / 1A / 1B, the teleport) and C1/6D43-6D4C / C1/6DEF-6DF8 (ops C0-C3 on a combatant, the orbit arm).
// So every consumer in the chain reads such a foot as it stood BEFORE the write and takes the new one on the next
// frame's pass. The port runs the script ahead of its links and its compose, so each script store marks the combatant
// (battleAscFootMark: gOamPosScript, the foot of before in gOamPreX / gOamPreY) and the chain's consumers read through
// battleNmiFootX / battleNmiFootY.
```

Above `for (int slot = 0; slot < 8; slot++) {`:

```
// The $9897 cadence clock (writer C1:3727): every counter decrements on the ROM's 4-of-5 frame pattern (~1.25 real
// f/count) from combat-live, free-running whatever the armed mode.
// The mover runs before the handler pass within a frame. CF/F978 is the per-frame service path's loop (JMP from
// CF/EFBA): `LDA $98A7,X / BEQ next / DEC $9819,X / BNE next / reload from $9742,X / phase += $98C2,X`. On the frame a
// handler starts a segment ($98A7,X := 1 at C1/3F52) the counter is not decremented, so the first step lands 4 frames
// later. So all slots' movers run first, then the passes.
// CF/EFAF-EFBA: with $A013 clear the walkers run unless C1/4058 has counted $A0FD up (the main loop's head C1/1073
// zeroes it) -- not for the whole turn: an enemy's name box (CD/0295, before C1/4058) leaves them walking.
```

Above `int battleCountersPending(const CtBattleHost* h) {`:

```
// The end of an enemy's turn: C1/8E4A's step (the action ran inside the turn, so the ROM steps the entry when it
// returns) and C1/881C's eval, which runs for him because the turn cleared his $B2B6 (battleAiTurn). Also the
// tail of a turn with no action (stepped in battleAiTurn) and of a reactive counter (C1/8780's C1/8CF9 clears
// $B2B6 too and skips the step). The eval walks the conditions with their RNG draws.
// C1/864B `LDA $B2C0 / BEQ`: a turn whose victims armed their counters goes to the counter loop (C1/8650-8814) and reaches
// C1/881C only at its end -- the eval (and its RNG draws) waits for every counter, decoded or acted (leg 109: enemy 9's
// eval drew before enemy 7's counter picked its target, and the counter hit Marle instead of Crono).
```

Above `if (!gEarlyScan) for (int k = 0; k < 8; k++) if (h->dissolveActive[k]) { gTailPend = 1; return; }`:

```
// C1/881C opens with `JSR C1/AC5E` -- the death scan, each corpse's whole CD/0043 holding the main thread -- and only
// then tests `$24` and evaluates: with a routine queued or running (and not C1/B762's early scan, whose corpses are
// gone before the counter loop) the tail waits for the last one's return (battleAdvanceDissolves). MEASURED, the
// ending's leg e13 (1D3, the fourth replica fight, f13782): C1/881C and C1/AC75 on the kill's close, C1/8C09 only on
// f13845, after the dissolve, with its draw on `$26`; the port evaluated on the close's frame.
```

## src/app/field.c (rc_field_1.py)

Above `#define HOST_FRAME_MS (1000.0 / 60.0)   // the frame the SPC's 17088 cycles are defined at (32040*32/60)`:

```
// ---- Host clock: one clock for the picture and the sound ----
// A host mechanism, not a ROM one, shaped like the vendored LakeSnes loop (_vendor_LakeSnes/main.c:278-297): frame k
// is due at T0 + k/60 s and the SPC runs one frame (17088 APU cycles) per engine frame, so sound and picture cannot
// drift apart. Ahead -> sleep to the deadline. Behind -> no sleep and no present (it would block on vsync) until
// caught up, so an oversleep (a minimised window's 15.6 ms timer) is paid back. A stall over HOST_STALL_MS (a window
// drag, a breakpoint) is dropped for both at once. disasm/notes/audio_output_pacing.md.
```

Above `static void seqCommonInitWram(uint8_t* w, uint8_t seq) {`:

```
// The sequence overlay's common init, its WRAM half. Every `JML $C3:0000` decompresses the overlay to $7E:3000, whose first
// instruction is `JSR $3063` (then `LDA $0384 / AND #1F / ... / JSR ($3043,X)`):
//   3063 LDA #04 / STA $038E / STA $038F / STZ $0380 $0381 $0390 $0392 $0394 $0391 $0393 $0395 $0396 $0388 $038D $038C $0366
//   3092 PEA $4300 / PLD / M7A = M7B = 0 (MPYL reads 0) / DMAP7 $80, BBAD7 $34, A1T7 $0000 bank 0, DAS7 $0100 / MDMAEN $80
//        -> $0000-$00FF zeroed
//   30BD LDA $0384 / BIT #80 / BEQ: set -> A1T7 $0920, DAS7 $14E0, fire, RTS      clear -> A1T7 $0900, DAS7 $1500, fire, and on:
//   30E9 BIT #20 / BNE: clear -> STZ $038A / JSR $3177 (the driver's reset commands $85 $89 $F2 $81; not made here)
//   30F6 JSR $3843: M7A = $0001, M7B = $E0 (MPYL reads E0), A1T7 $0700 bank 0, DAS7 $0200, fire -> $0700-$08FF = E0
//   30F9 LDX #0900 / STX $13, then the PPU reset through DP $2100
// The translated entries (the race, entry 3) run this themselves; this is the host image's copy for the native ones (the
// title, the credits). Among others it clears $1BF6, whose fade-out bit world 7's `28 00` leaves set (C2/20D1) and the
// next world's `29 01` fade-in object tests (C2/2116 `LDA $1BF6 / BNE`).
// Note: $3177's four sound commands belong to the title's sound model (title_intro.c, audio.c) and are not posted here.
```

Above `#ifndef CT_OW_2C93_REST`:

```
// C2/03EF + C2/2C93, the world rebuilt after a screen of its own (the time gauge's C2/2665, the world map's C2/25F0): C2/03EF's
// 7,338 cycles (`--callrom`), C2/2C93's decompressions by ct_lz_world_return_cost, and the rest of C2/2C93 as measured on
// world 0 (`--callrom C2/2C93`: 11,766,764 cycles less 345,080 of refresh and 9,688,210 of decompression), less C2/2D91's
// 303,976 (owBlackOmenArt's price): that state (saves/epoch_re/epoch_user.state) is 1F0 at story D6, so its rebuild ran the
// Black Omen's packets, which the callers now add for the worlds and stories that run them (owBlackOmenCyc).
```

Above `#ifndef OW_MAP_FIXLINE`:

```
// The world map's picture (C2/631F: BGMODE 7, OBSEL 63). BG1 is the mode-7 plane C2/63DF built (the map in the 32 x 32 corner,
// one pixel a cell), the matrix the controller's shadows $2C-$33 (no HDMA), the centre $34 / $36 and the scroll $20 / $26, the
// field repeating; BG1 under the mosaic of `$1F` (the zoom's C2:69F8 / 69FF). The markers and the label are OBJ (16 / 32, word
// $6000). The backdrop is CGRAM 0 (= 0) with the fixed colour added (CGWSEL 00, CGADSUB 20): channel 1 writes its blue a line at
// a time (DMAP 40 to $2132, C2/68F4's ramp), the red and green the NMI's $48 / $49.
```

Above `static int fieldCollFromWramRect(Coll* c, const uint8_t* s, int x0, int y0, int x1, int y1) {`:

```
// The planes as WRAM holds them: the ROM's collision reads prop0 at $7E:30C0, prop1 at $7E:7000 and prop2 at $7E:7040,
// tile (row << 8) | col, which the location load streams (C0/A630) and ops E4/E5 move (C0/AF4E: flag bit 3 = $30C0,
// bit 4 = $7000, bit 5 = $7040). The host keeps them packed per cell (pack_collision / maps.scene_props: shp =
// prop0 >> 2 & 1F; zb = prop2 & 3 | zflags << 2; mv = prop2 bit 7 | prop2 bit 4 >> 3), so a state whose map differs
// from the load (a door a script opened) and each scripted copy re-read the cells from WRAM.
// Returns the number of cells that changed.
```

Above `static int fieldNpcTileSolid(void* ctx, int tx, int ty) {`:

```
// NPC/mover map-collision hook for the VM (CtSceneSetTileSolid): the ROM's mover test at C0/ACFD (also C0/31E5 and
// op 0x96's C0/4FE0), `LDA $7E7040,X / BMI`: prop2 bit 7 = mover-solid. In the asset that is the mover plane c->mv
// (CT_ASSET_COLLISION's third plane, extract_assets.pack_collision). The player path (C0/9C5C) reads the shape plane
// instead, so a wall can block an NPC while the player still climbs the stairs beside it.
// Note: c->zb bit 7 is prop1 & 0x40 (an OAM priority flag), unrelated to this. An asset without the mover plane
// (mv == NULL) is never solid here.
```

Above `static int fieldMenuFadeT0(CtScene* vm, int inWorld) {`:

```
// C0/1943-1956 / C0/0CCE-0CE8, the menu entry's fade: `LDA $19 / BEQ / BMI -> the switch, else DEC $19` once a frame, so
// it runs from the brightness the field has (a script that already faded to black opens the screen at once: leg 97's
// exchange screen). menuT counts the fade as if from 15: its start is 15 - $0119. The world's fade is its own (0).
// The brightness is the scene's (CtSceneBright: $0119's low nibble as the VM keeps it, the value the picture shows) --
// a --scene seed may carry a stale $0119 byte under a lit field. --menutest (a battle capture opened straight into the
// menu, never faded in) keeps the whole 15-step fade it was pinned with: vm = NULL.
```

Above `static void fieldArrivalTileMode(const Coll* c, double px, double py, CtScene* vm) {`:

```
// C0/9DDE, the location-arrival tile evaluation: on every location load the ROM reads the tile from $0102 (C0/9AC8),
// pins the sub-tile probe at $66=$80 / $68=$FF (centre X, foot Y), runs the shape decode C0/9AD3 and copies $5E into
// $1D34 (9E20/9E22), so a tile mode such as a ladder's does not survive a door. Its other outputs, the plane $0155 and
// the three PCs' OAM priority pairs $0C00/$0C01 at $0197/$0199/$019B, go to the scene's WRAM through
// CtSceneArrivalPriorities (ct_vm.c). With no collision plane the ROM's off-map path (9AC8's solid sentinel) never
// reaches the 9E20 store, so $1D34 stays clear.
```

Above `{ const uint8_t* vw = vm ? CtSceneMem7E(vm) : NULL;`:

```
// The plane is the scene's $0155, not a host copy. The ROM has three writers: the location load (C0/0C4C
// `LDA #01 / STA $55`), the arrival-tile evaluation (C0/9DC3 -> 9DFE, the tile's plane or 1) and the step commit
// (C0/9D54-9D5A, unless the tile is IGNORE_Z). The VM's WRAM carries all three, so the probe reads that byte; `*pz`
// is only this host's mirror (the world map, with no scene, hands its own in). A plane re-derived from the tile
// under a script-moved lead is wrong: disasm/notes/field_plane_0155.md.
```

Above `int X = ((int)(*px * 16.0 + 0.5)) & 0xFFFF, Y = ((int)(*py * 16.0 + 0.5)) & 0xFFFF;`:

```
// The lead's own words: C0/8AB5.. load `$1800,X` / `$1880,X` into $62/$64, and C0/9C5E-9C85 build the step's
// destination cell and the door cell ($70/$72, C0/9D35) from them, so the probe must see the word itself.
// (px, py) is that word / 16, the storage this host shares with the VM (CtSceneSetActorPosF, the A810 commit,
// a --loadwram seed). No foot-anchor offset: a probe one sub-pixel off reaches a door's row a step early.
// disasm/notes/field_door_list.md sec. 5.
```

Above `if (applyMove && vm) {`:

```
// The touch, from the ROM's own scan: C0/9923 records the overlapped object in $01EB (0x80 = none) and the eight
// directional callers in C0/8A6D-C0/90BF re-arm it on every entry, so this is the last probe's verdict, which op
// 0xB0's lead branch (C0/3054 -> C0/3154) consumes. It runs before the `!vx && !vy` return below: pressing into a
// solid actor zeroes the velocity and must still fire the touch. The scan runs on the scene's own indices (above),
// so the object behind the latch is X / 2.
```

Above `static int g_objNoScreen;`:

```
// ...and OBJ on NO screen that reaches the picture: TM without OBJ (bit 4, as channel 4 ships it to this picture), and no
// sub screen OBJ the math can show -- TS without OBJ, CGWSEL not adding the sub screen, or CGADSUB with no layer in the math
// (the PPU's main pixel takes the sub pixel only where its own layer has the math: snes/ppu.c ppu_handlePixel). The sprites
// draw nothing then. MEASURED on the rule's cartridge, playthrough leg 137 (loc 1AD): the first picture of C0/2589 (f66667:
// TM 04 / TS 13, CGWSEL 02, CGADSUB 00 as channel 6 ships it) is all black, Crono's sprite too (406 px in the port).
// The PPU decides it a line at a time: TM / TS are channel 4's data and CGADSUB channel 6's, both per line in a text box's
// modes (FD/C2C1 modes 1 / 2: ch4 reads $1524 / $1528 on the box's lines, ch6 the box's gradient records $1538 / $1600 --
// CGADSUB 01 / 81, BG1's math -- field_hdma_tables.md), and CGWSEL ($0BDE) is the picture's. So the rule is kept per line
// (g_objNoScreenRow, from the tables the picture's set holds: fieldHdmaWalk); g_objNoScreen = some line has it.
```

Above `int g_bObjSubPrio = -1;`:

```
// ...and a fight's sprites are the same OBJ layer under the same screens (the field's TM / TS / CGADSUB stand through a
// fight outside the HUD's lines): g_bObjSubPrio is the OBJ priority of the battle sprite being drawn (its attribute's bits
// 4-5; -1: not one), and plot() makes its pixel the sub pixel of a main-screen BG pixel that beats it and has the math, as
// drawSprite does for the field's. MEASURED, the rule's cartridge, Magus's castle loc 1BF (playthrough leg 95: TM 1D, TS 19,
// half-add of the sub screen): the Vamps and Marle's head are seen THROUGH the mist, BG3's priority tiles.
```

Above `static struct { int16_t x, y; uint8_t size; } g_bCell[256];`:

```
// THE PPU'S PER-LINE OBJ LIMITS IN A FIGHT (snes/ppu.c ppu_evaluateSprites, the oracle's; the field's pass is
// fieldOamDraw's): on each line the first 32 entries in range from index 0 are kept, and their 8-pixel slivers are
// fetched from the last kept entry back to the first, at most 34 -- on a crowded line the lowest-index sprites, the
// ones in front, lose their slivers. The fight's painter draws its OAM entries back to front through five primitives
// (battleBlitCell, battleDissolveBlitCells, battleFxBlitTile, battleFxDrawOam, the target hand), so a first walk of the
// same calls only lists the entries (mode 1: the list's last is OAM's first), battleObjCellLimits works out the slivers
// each keeps, and the drawing walk (mode 2) plots those. MEASURED on the rule's cartridge, playthrough leg 153 f16200
// (the Black Omen, two Synchrites and a smoke over Magus): lines 50-61 hold 18 entries, 36 slivers; entry 12, the
// front enemy's first cell at x 207, loses both and the arena shows there (53 px the port drew; leg 139 f23100 the same).
```

Above `static int g_bgWinMask = 0;`:

```
// The layers it takes off the main screen there (BL1 1 / BL2 2): TMW's bits 0 / 1. The iris's set is both. C0/21E1's
// entry 0C (C0/264F, `FF 9E`; ct_vm.c ctEntry0CFrame) hands window 1 to both (W12SEL 22) and masks BG1 alone (TMW 11):
// inside the circle BG1 is gone and BG2 -- its wave -- stands, under the sprites as the map is everywhere else. For such
// a set the compose without the masked layer is kept for the frame: g_bgWinPic its pixels, g_bgWinPrio its own
// priority tiles' (both as the bake: f.W x f.H; NULL with both layers off -- nothing of BG1 / BG2 is left to order).
```

Above `static uint8_t g_bgWinLay[FIELD_WMAX * CAMH]; static int g_bgWinLayOn;`:

```
// ...and inside it the layer each pixel is with BG1 and BG2 gone -- BG3, or 0 for the backdrop -- for the colour math
// (fieldColWindowApply: the backdrop is in the math only with CGADSUB bit 5). MEASURED on the rule's cartridge,
// playthrough leg 160 (the fair's Gate, loc 055: TM 17, TMW 17, W12SEL 22, CGADSUB 17, the fixed colour (0,0,18)): the
// rim of the disc the swirl's sprite leaves bare is CGRAM 0, black (0,0,0); the port added the fixed colour as to the
// BG1 / BG2 pixel the map has there ((0,0,148): 82 px a picture).
```

Above `int g_fillBoxOn;`:

```
// Window 1's edges as HDMA channel 5 hands them out: the channel's table in the set FD/C2C1 built this frame -- `$0153` bit 0
// clear after it = set A ($7F:1133), set = set B ($7F:13EB) (field_hdma_tables.md: the builder flips the bit after each set,
// and the window routines write the buffer of the set built next: `LDA $53 / BEQ` -> $17C8 (set A) / $1AC8 (set B)). DMAP 41,
// indirect: `<count> <addr16>` entries, a count above $80 one word (WH0, WH1) a line for count - $80 lines, else one word
// held for count lines, 00 the end (the edges hold). Screen row y takes the table's line y (the window measured with the
// iris: the displayed window is the table written in the same frame). Mode 0's table is `E4 <buf> F0 <buf+C8*2> 00`, so
// this reads 212 lines of one buffer; a text box's modes 1 / 2 add their own runs.
// The bottom lines drawn (a mod, settings.h fillBottomLines; fillBoxBegin below): g_fillBoxOn this frame, Dy the box being
// drawn's (drawCtWindow's screen-fixed rows).
```

Above `static int g_bg3WinOn = 0;`:

```
// ...and window 1 on BG3 (W34SEL $0BDA's low nibble), C0/21E1's fixed circles (C0/2514 / 2589): it takes BG3 off the main
// screen where TMW ($7F:1522) has bit 2, inside the circle or -- inverted, W34SEL bit 0 -- outside it. Entry 7 (W34SEL 03,
// TM 17 / TS 00): BG3 stands only inside the circle; entry 9 (W34SEL 02, TM 04 / TS 13): inside it the main screen is the
// backdrop. The map there is the compose without BG3 (g_bgWinPic, as the partial iris's), per picture pixel g_bg3WinM.
// MEASURED on the rule's cartridge, playthrough leg 137 (loc 109 after `FF 99`, f60196: the moon only inside the circle,
// 2866 px; loc 1AD after `FF 9A`, f66667 on: the black disc over the sun, 2922 px).
```

Above `static int16_t g_colWinL[256], g_colWinR[256];`:

```
// ---- The colour window: window 1 as the colour math's window (C0/2409, ct_vm.c ctLineStep) ----
// C0/21E1's entry 6 builds a quad into window 1's table through C3/0EFA (the buffer $0350/$0352 names, written the same
// frame, as the iris's) and makes it the colour window: WOBJSEL $0BDB = $20 (window 1, not inverted), CGWSEL $0BDE = $12
// (math only inside it). The fixed colour is COLDATA $0121's channels at its intensity; with a sub screen (`FF 97`'s
// circle) the main layers inside take the sub pixel instead and the outside shows the main screen alone.
// disasm/notes/field_quad_window.md sec. 2 and "The colour window with a sub screen". The set this draws: window 1 for
// colour, math only inside, no clip; any other colour-window set is reported once and not drawn.
```

Above `static int g_colFixMap = 0;`:

```
// The map's own pixels against the FIXED colour, with no colour window. Channel 6's rows carry `$0BE0` / `$0121` on every
// map line (FD/C6E7 `LDA $21 / STA $152D / LDA $000BE0 / STA $152C / STA $1530`; the NMI's own write is `E0` then `$0121`,
// C0/EC3D-EC45), and the PPU's operand for a main pixel with its math bit set is the sub pixel only where CGWSEL adds the
// sub screen AND a sub layer covers it -- everywhere else the fixed colour (snes/ppu.c ppu_handlePixel: `secondLayer != 5`),
// halved only when CGWSEL does not add the sub screen. The bake does the pixels a sub layer covers; these are the others.
// MEASURED, the rule's cartridge, loc 19F (the Ocean Palace's throne room, playthrough leg 122 f61500 + 24): `$0BE0` = 97
// (subtract; BG1, BG2, BG3, OBJ), TS = 00, CGWSEL 02, `$0121` walking 23..21 / 61..64 (op 0xF1's fade, C0/1F5A) -- every
// BG pixel is its colour less the fixed (2, 2, 0), the sprites of palettes 0-3 untouched. The port drew no math there.
```

Above `static int g_colObjOnSub = 0;`:

```
// The OBJ on the sub screen too: with TS holding OBJ and no BG that TM does not hold, the layer that wins a main pixel wins
// the sub pixel as well -- an OBJ pixel of palettes 4-7 is its own operand (snes/ppu.c ppu_handlePixel: `secondLayer` = 4,
// not the backdrop, so CGADSUB's half applies). MEASURED on the rule's cartridge, playthrough leg 85 (loc 0CC, the orb at
// (188, 75): OAM 40 / 41, attribute 29): TM = TS = 13, CGWSEL 02, CGADSUB 17 -- every pixel is the palette colour doubled
// and clamped ((8, 8, 10) -> (16, 16, 20); white stays white, at the frame's brightness 13), where the port added the
// map's pixel under it (28-43 px, f21246-f21360).
```

Above `static uint8_t fieldShippedMath(const uint8_t* w128, uint8_t* fix) {`:

```
// The map lines' CGADSUB and fixed colour as the PPU takes them: channel 6's map run of the table set the NMI ships
// (FD/C1EE: `$0153 & 0F` clear -> set A, its data `$7F:152C` CGADSUB / `$152D` COLDATA; set -> set B, `$152E` / `$152F`),
// over the NMI's own COLDATA writes (`E0` then `$0121`, C0/EC3D-EC45). The builder FD/C2C1 copies `$0BE0` / `$0121` into
// those rows once a main-loop pass (C0/00C7, after the runner; FD/C6E5 / C835), so they are the live bytes except while
// the main loop is held: a song upload's `JSL C7/0004` inside a visit parks it for the frames the SPC needs and the NMI
// ships the last set built. MEASURED on the rule's cartridge, playthrough leg 104 (loc 12B's bridge): op 0xF1 sets
// `$0121` = 3F / `$0BE0` = 17 on f89490 (the screen goes red on f89492) and puts E0 / 00 back on f89506, in the visit
// whose song command parks the main loop in C7/09E3 until f89543 (no `$0153` flip f89506-89542); set B keeps 17 / 3F
// and the screen stays red until f89544 (53052 px a picture, f89525-89542). Channel 6 off: the NMI's registers.
```

Above `typedef struct { uint8_t b[4]; uint16_t adr; uint8_t live; } HdmaHeld;   // live: the table not yet ended`:

```
// The window's text is four VRAM line slots: slot k shows the first n[k] typed characters of the line that starts at
// string offset pos[k] (-1 = blank), on the window's k-th text row, clipped by the window band like the window itself.
// The field NMI is the slots' only writer (see the upload beside fieldPadNmi); the typewriter only fills the buffer.
// The text's lines are the ones HDMA channel 4 puts BG3 on. The window is BG1 (its gradient the fixed colour, channel 6)
// and the text BG3; FD/C2C1 builds channel 4's TM per line from $0127, and only the band's inner lines carry BG3 (TM 05,
// the edges 01), an inset the builder decides (disasm/notes/field_hdma_tables.md). So a line whose glyph rows sit in the
// band's edge vanishes while the window still stands. This walks channel 4 as dma_doHdma does -- the set FD/C1EE
// programs ($0153 & 0F: 0 -> $7F:10DC, else $7F:1394; DMAP 44, mode 4 indirect, bank $7F) -- and keeps, per fb row
// (PPU line row+1, after the transfers of lines 0..row, as btFxCompose reads its channels), whether BG3 is on.
// One INDIRECT HDMA channel over the visible lines, as dma_doHdma runs it -- the table and its data in bank $7F: per
// transfer k (fb row k, as below), the `unit` bytes the channel last wrote (held over the lines it writes nothing) and the
// address they came from.
```

Above `static int g_menuSfxPosts = 0, g_menuSfxMoves = 0;`:

```
// The new-game ATB battle-mode (Active/Wait) selector, before the Crono naming step (the same ROM mode-3 screen 0x0D,
// sequenced ATB-select -> naming; battle_atbmode.md S1.1). It has two static oracle-captured states (cursor row 0
// ACTIVE, row 1 WAIT) baked as indexed full frames (src/atbsel.h); row 1 = row 0 with a small override patch (the
// description text and the hand cursor). `row` selects which; `fade` (0..16) ramps the modal from/to black, like
// drawNameScreen.
// C2/EB03, the menu's sound-effect stager, whole:
//     EB03  LDX #18 / STX $1E00      cmd $18 = play SFX
//     EB08  STA $1E01                the id (A, from the caller)
//     EB0B  LDA $0D76 / BNE ->EB1E   throttle: non-zero -> operands written, post skipped
//     EB10  LDA #03 / STA $0D76      an accepted post re-arms it to 3
//     EB15  LDA #80 / STA $1E02      pan $80
//     EB1A  JSL $C7:0004             post
// $0D76 is decremented once per frame by the menu frame handler (C2/845E `LDA $0D76 / BEQ` +
// C2/8463 `DEC $0D76`), so at most one menu blip every 3 frames.
// The id is the caller's: C2/EAC2 (`LDA #00 / JSR EB03`, 89 call sites) is the generic cursor blip. On this screen the
// row change is the only sound; A-confirm only writes $2990 (C2:E256).
// Tallies for CT_MENUSFX_COUNT, printed as one summary line at the end of the run with both numbers (a running count
// per post would let a substring-matching check pass with the throttle removed).
```

Above `static int g_fieldSfxPosts = 0;`:

```
// ---- The field's own SFX poster: C0/1B90, and its one-instruction sibling C0/1BA7 ----
//    1B90 LDA $FC        (or 1BA7 LDA $FB / BRA ->1B92)   the sound id
//    1B92 STA $1E01
//    1B95 LDY $97        the lead PC's object offset, from the party-slot table $0197
//    1B97 LDA $0A00,Y    that object's screen X low byte = the pan
//    1B9A STA $1E02
//    1B9D LDA #19 / 1B9F STA $1E00       command byte last, as everywhere else
//    1BA2 JSL $C7:0004 / 1BA6 RTS
// Note: this is not the menu path. C0/1B90 is unthrottled and never touches $0D76 (C2/EAF9 clears it, C2/EB0E can
// swallow a post), so it does not go through fieldMenuSfx*.
// The two ids are the ones cold init seeds at C0/0C50-0C5A (ct_vm.c memBoot): $01FC = 0x53 (door), $01FB = 0x65
// (chest), read live from those addresses as the ROM does.
```

Above `typedef struct CtMenuRepeat { int prev, ctr, idx; } CtMenuRepeat;`:

```
// The menu d-pad repeats; all 37 `JSR C2/E984` sites share the machine. C2/84EC-C2/8544 builds three joypad words a
// frame: $00F0/$00F1 = the edge (held & ~prev), $00F2/$00F3 = held, and $00F4/$00F5 = that edge OR the whole held mask
// on the frames a countdown expires (`TSB $F4` at C2/853E). The countdown $FD reloads from $FC = C2/84D0[$19] =
// { 05, 20 }, and $19 (1 while nothing is held) is decremented (floor 0) each time $F4 fires (C2/8473). The cursor
// mover C2/E9E2 reads $F5 and the config cycle C2/C164 its copy $5A, so directions repeat; the action decode C2/E984
// reads $F0, so Confirm/Cancel do not. On the oracle: the press, the next step 32 frames later, then every 5.
```

Above `static int g_nameSfxPosts = 0, g_nameSfxEvents = 0, g_nameSfxSilent = 0, g_nameSfxSeen = 0;`:

```
// ---- The name-entry screen's sound (disasm/notes/naming_screen_sfx.md) ----
// The naming keyboard is sub-state $68=1 of the same ROM mode-3 screen $0D as the ATB selector (screen table C2/8292
// index $0D -> the sub-state table C2/E1E3), so it uses the same stager and the same $0D76 throttle. Four events reach
// C2/EAC2 (id $00) and one reaches C2/EACC (id $01); the accept is silent. Every call site carries its ROM address.
// The counters are separate from the ATB ones (`menusfx-count` is pinned by two checks whose wording is row-specific),
// and silent attempts are counted too, so a check that asserts "0 posts" also sees that the arm ran.
```

Above `static void menuEqSlideDp(uint8_t* m, int init, int climb) {`:

```
// The candidate list's slide keeps its offsets in the direct page: C2/A4AF (the climb) `$22 := 60FF, $24 := 402F,
// $26 := 0004`, C2/A697 (the descent) `$22 := 611F, $24 := 404F, $26 := FFFC`, and each pass C2/A518 `$22 += $26`,
// `$24 += $26` (16-bit). They stay there when the menu closes: `$27` is the battle's iteration counter (C1/8121
// `INC $0027`), so the next fight starts counting from the byte the last slide left (FF after a descent, 00 after a
// climb), and the parity the cursor pass tests (C1/82A2: the enqueue measured on an even `$0027` on both sides) puts
// its first PC's box on one menu pass or the next
// (playthrough leg 93: C2:A6CD left FF at f28546, the cartridge's first window came at f29431, the port's at f29427).
```

Above `static int g_strN = 0, g_strRun = 0, g_strKind = 0, g_strX = 24, g_strPer = 1;`:

```
// C2/F2F3 (the item description), C2/BE16 (the Tech tab name) and C2/BE33 (the tech description) -- one tail: the line
// is redrawn only when the id differs from the last one ($0D77) or a redraw is forced ($0D78 bit 7); then C2/FA49 clears
// it and starts the string task (C2/FAA5), whose C2/0009 step types $0DC9 decoded characters a frame (1 for the two
// descriptions, 10 for the tab name) from this frame on (g_strN, stepped after the handler). `kind` = the string table
// (0 = $CC:2EB1, 1 = $CC:3A09), `x` = where the line starts ($0DC5). The two bytes live in WRAM like the ROM's: C2/940D's
// fill zeroes them at the open, the ribbon's Item tab builder (C2/AD50) sets both to FF (C2:AD61), C2/AAB0 and C2/B39C
// DEC $0D78, C2/AA79 and C2/B98F store FF in it.
```

Above `#define MENU_PRELUDE_SPC_LEAD 263500L`:

```
// The mode-3 open prelude: C2/8096, the five mailbox commands the shell posts before any screen appears, in order:
//    C2/80AA  LDA #70 / STA $1E00 / STZ $1E01                / JSL  ($1E02 not written)
//    C2/80B6  LDA #18 / STA $1E00 / LDA #FF / STA $1E01 / LDA #80 / STA $1E02 / JSL
//    C2/80C9  LDA #19 / STA $1E00                            / JSL  (operands carried)
//    C2/80D2  LDA #82 / STA $1E00 / LDA #01 / STA $1E01 / LDA #FF / STA $1E02 / JSL
//    C2/80E5  LDA #83 / STA $1E00                            / JSL  (operands carried)
// None goes through C2/EB03, so none is throttled or arms $0D76: they are direct stores plus a JSL. The $70 is a music
// resume ($1E01 = 0), normally a no-op (C7/08ED CMP $11 / BEQ exits without touching $2140 when the pause shadow
// matches). $18 id $FF is stop-all-SFX (audio_commands.md). Not derived: what $82/$83 (raw Akao commands) do; they
// change no DSP master/echo volume and no voice count. The prelude belongs to the shell: the naming screen opens through
// the same `JSL $C2:8000` (op 0xC8 -> C0/0CF2 -> C2/8000), so both callers use this function.
// The prelude's place in SPC time. The shell opens with the NMI off (C0/0B5D, 4,126 master cycles into its frame) and
// works 251,806 cycles before C2/80AA's JSL reaches its first poll: the prelude's first store stands 263,564 master
// cycles past the vblank (line 156 h 312), not at the frame's start. And the open's frame is two of the SPC's: the
// cartridge's iteration there runs through two vblanks before it waits again -- MEASURED on the rule's cartridge, route
// leg 55 (the End of Time, an A on the save point at f2860; CT_ORACLE_LOGICAL_TRACE, PEEK_APUTRACE's END lines): the
// three iterations f2890-f2892 end on line 47, line 139 and line 225 and take 39,696 / 23,058 / 5,595 SPC cycles, four
// frames' worth, where the iterations before and after take 17,088 each. The port posted the prelude at its frame's
// start and gave the open three frames of SPC, so every sound after a menu came a frame early by the SPC's clock (and
// the driver's fade lattice stood a frame off for the rest of the room). menuPreludeSpc: the lead before the posts
// (owed by the frame's slice, CtAudioAdvance), one more frame of SPC after them.
```

Above `#define ATBSEL_LINE1_Y 161   // the band split, measured: line 0 inks y146..159, line 1 y162..173`:

```
// The description typewriter. `step` = drawn frames since the row changed; < 0 = settled (draw it all). The ROM
// redraws this text 2 characters per frame on every row change (C2/E5D3 stages it at C2/E239; $0DC9 = 2 is an
// immediate at C2/E5FB; the task yield C2/821E paces one frame per pair), and a line ends with one frame that draws
// nothing: the newline 0x05 and the terminator 0x00 both return early from C2/58B2 without spending the budget.
// The baked screen can do this because the reveal is a clean left-of-pen prefix: frame N is the settled bitmap where
// x < TEXT_X + pen and the empty box where x >= it. The pens are ROM data (the $C2:60E6 width table over the $FF:CF3B
// string, from the $0DD2 = 8 indent).
// Returns the number of drawn frames a full reveal takes, so the caller knows when it is over.
// Both in the bake's rows (the oracle frame's lines, NS_HEAD below the picture's):
```

Above `if (step >= 0 && x >= CT_ATBSEL_EMPTY_X && x < CT_ATBSEL_EMPTY_X + CT_ATBSEL_EMPTY_W &&`:

```
// mid-reveal: right of the write head the line still shows the empty box, inside the description window only.
// The typewriter's text is BG1 in that window ($FF:C429, C2/E576's display list: op 04 at tile (2,16), 28 x 10;
// BG1/BG2 V scroll 1023: the picture's lines 128-207, the bake's rows 136-215); the hand is a sprite above it,
// which the typewriter never touches. (The empty-box bake spans the patch rect y93-173 with the hand on WAIT, so
// it is used from row 128.)
```

Above `if (g_bObjSubPrio >= 0) { plot(fb, px, py, pal[v * 3], pal[v * 3 + 1], pal[v * 3 + 2]); }`:

```
// A fight's boot draw (fieldOamDraw's g_oamOvBattle: g_bObjSubPrio is the entry's priority) is a battle sprite's
// pixel to plot(), which makes it the sub pixel itself: the PPU mixes a pixel once. Mixed here too, the sprite
// under BG3's priority tiles took the main pixel twice -- (BG3 + (BG3 + OBJ) / 2) / 2. MEASURED on the rule's
// cartridge, playthrough leg 65 (loc 091's ambush, the upload f253-f312): the girl's cells (OAM 28 / 30, palette
// 6, priority 2) under the mist are (OBJ + BG3) / 2 -- (90, 41, 24) at (125, 150) from OBJ (132, 24, 0) and BG3
// (49, 57, 57) -- where the port drew (66, 49, 41); Lucca's cells the same (342 px a picture through the boot).
```

Above `int fromShadow = shadowRow != NULL;                // (A ZEROED ROW IS BLACK)`:

```
// The sprite's colours are its OBJ palette slot in the CGRAM shadow, not the asset's baked 48 bytes. The ROM draws
// OBJs with CGRAM, fed from the WRAM shadow (OBJ palette `slot` = 16 BGR555 words). Every writer meets there: the
// allocator's 24-byte claim/share upload (C0/71BC/724B/72E3, colours 1-12 = the $E4:0000 record the asset was baked
// from), op 0x88's inline blob (C0/49F8, any colour index: Manoria's flame blue at 2-6, Frog's weapon row at 13-15),
// the $C2 party epilogue's weapon rows (C2/8358 -> $21BA/$21DA/$21FA). The baked palette carries only the record's 12
// colours and pads 13-15 black. `shadowRow` = the 32-byte row for the object's slot ($0F81,X >> 1) on the live page
// $7E:2300 (+ slot*32), the one the NMI uploads: the per-frame effect records (FD/E39C, src/core/room/objslot.c: op 0x88's
// fades, scales and the FD/E532 rotation) write only that page; every other writer puts the same bytes on both pages
// (the allocator's two MVNs, the blob's two, C0/48C0's restore, C0/70E9's whole-page copy at the load). Colour 0 is
// transparent regardless.
// A ROW OF ZEROS IS THE ROW: fifteen black colours. A colour record's fade-in starts there -- MEASURED on the rule's
// cartridge, playthrough leg 127 (the Blackbird's wing, loc 16B, the Golem Boss, object $2A): the allocator uploads
// its row `$2340-$235F` on f406 (C0:730D), the record zeroes all of it on f410 (FD:E699) and takes its first step on
// f413 (`$2344` = 2104); the pictures show the black circle it stands on, and nothing of it, until then. The drawer
// used to keep the sheet's baked colours for a row with colours 1-15 all zero (`no image to upload from`): the boss in
// full colour for three pictures before its fade from black (1676 px each). Only a caller with no row keeps the sheet's.
```

Above `uint16_t g_fieldVram[0x8000];   // (defined below with the VRAM sink: the field's VRAM image)`:

```
// STAGE 2 of the OAM renderer (the user's decision, 2026-11-17; disasm/notes/oam.md): CT_OAMRENDER=1 draws the field's
// sprites from what the PPU draws them from -- the OAM mirror the draw pass builds ($7E:0700-$091F, move.c
// ctOamStage2Copy), the OBJ tiles in the VRAM image (g_fieldVram; OBSEL 00: 8 / 16 pixel sprites, names from word 0,
// tile t at word t * 16) and the OBJ palettes in CGRAM (g_fieldCgram, row 8 + the attribute's bits 1-3) -- instead of the
// sprite sheets' frames. Entries go from 127 to 0 (a lower index is in front); each pixel then meets the BG by its
// entry's priority (bits 4-5) through spritePixels, as drawSprite's do. Each entry's tag (move.c CtFieldOamTag) names
// the object, so the frames between keep their object (CtMotSprite) and the window clip its object's rule. On by
// default (2026-11-17); CT_OAMRENDER=0 draws from the sprite sheets instead.
// THE PER-LINE LIMITS (the PPU's sprite evaluation, snes/ppu.c ppu_evaluateSprites, the oracle's): on each line the
// first 32 entries in range from index 0 are kept (range over: the rest are not drawn there), and their 8-pixel slivers
// are fetched from the LAST kept entry back to the first, each entry's left to right, at most 34 -- so on a crowded
// line the lowest-index sprites lose their slivers first. MEASURED on the rule's cartridge, playthrough leg 12 (the
// Gate's room, the five sparkles): line 51 holds 18 entries and 36 slivers on f2100-f2101; entry 6's two are dropped
// and the sprite under it shows (the cartridge's OBJ layer alone: 212184 at (126,51) on f2101, EFE742 at (133,51) on
// f2102) -- 2 px the asset drawer and this pass drew from entry 6 before the limit.
```

Above `static uint8_t g_bootOam[0x220]; static uint16_t g_bootVram[0x8000]; static int g_bootHave;`:

```
// A FIGHT'S BOOT SHOWS THE FIELD'S LAST OAM UPLOAD. The boot's NMI uploads no OAM (`$7E` = 0, CD/09F1) until the band's
// seed (CF:EB60's first store of the battle's mirror), so the PPU keeps the OAM, the OBJ tiles and the OBJ palettes the field's
// NMI last shipped. The fight's entry keeps them (fieldBootOamSnapshot, at C0/0918's save -- after the queue's flush) and
// the boot's pictures draw them through this same pass (g_oamOv*): the objects in the poses the field last showed. MEASURED
// on the rule's cartridge, playthrough leg 35 (the Dragon Tank's fight): f1711-f1727 keep the field's picture of the tank's
// head (obj 14) and the Grinder wheel (obj 15), the first battle picture is f1728; the port drew the combatants' staged
// first fight poses through the boot (631 px a picture). A battle-boot draw stamps each entry's OBJ priority for the fight's
// own foreground pass (g_bObjSubPrio -> plot's g_bObjPrioMask) instead of the field's stencil.
```

Above `uint16_t g_fieldVram[0x8000];`:

```
// ...but the OBJ tiles 180-1DF: the boot NMI's step machine (`$98CA`, CC/E000) ships the fight's common OBJ sheet in its
// step 3, CC/E1B0 -- `$7E:2D00` x $0C00 to VRAM word $1800 (battle_boot.c battleBootPalettes: CC/EE8C fills the mirror) -- on
// the NMI at the head of the frame before the band's arm, while the field's OAM still stands. A field sprite on those
// names shows the sheet's tiles from there (blank ones, mostly), and after the fight too until the field's drain uploads
// its frame again (C0/CC78 -> C0/B1B2): the words stay in the field's VRAM. MEASURED on the rule's cartridge, playthrough
// leg 111 (Mt. Woe, loc 189's sparkle on tiles 18C / 18E; the fight booted on f8131): VRAM $1800-$1DFF takes $7E:2D00..
// on f8134, the sparkle is blank on c8134-c8135 (the boot's last two pictures) and on c10851-c10857 after the fight (its
// frame uploaded on f10858, words $18C0 / $18F0 / $1980); the port drew it on all nine (20 px).
```

Above `static uint8_t g_lowKnown[0x1000];`:

```
// BG1 / BG2's characters 0-255 are VRAM $1000-$1FFF (FD/C0D7 `$210B` = 11): the OBJ's second name table, which the field's
// sprite uploads, a fight's sheets (CC/E1B0, CD/3ED2), the menu (C2/94F4's clear, C2/869C's uploads) and the location's
// window (C0/286C: C0/6E5C's tiles at $1F00, C0/6EB0 / 6EF1's maps) write. g_lowKnown[a - $1000] = 1: the image holds the
// cartridge's word a -- a seed's VRAM, or one of the port's own writers put it there since (the field's uploads through
// the VRAM sink, the tile machine's DMAs, a fight's sheets at its return, a stage's image handed back). 0: not known --
// from the start, after another program that wrote VRAM the image does not follow (the overworld, the menu, a stage that
// hands back no picture), or a WRAM seed without VRAM. The ring draws a tilemap word naming one of these characters from
// the image only when the character's 16 words are known (scene.c ring_low_decode); else the word is not known.
```

Above `#define CT_SRAM_BYTES 0x2000`:

```
// ---- The cart's SRAM: 8 KB at $30:6000-7FFF, where the save files live ----
// CT is a HiROM cart with 8 KB of battery-backed SRAM mapped at $30-$3F:6000-7FFF, so the image offset of an address
// in that window is (addr - 0x6000): the slot bases $6000/$6A00/$7400 land at 0x0000/0x0A00/0x1400, and the
// signature/checksum tables $30:7FF8/$7FF0 at 0x1FF8/0x1FF0.
// Note: a fresh cart reads $FF, and the checksum FF/FBE7 spans the whole $0A00 slot, so the 0x1CC bytes of tail past
// the 0x834 payload are part of the sum (a ROM-made save has $FF there and in both unwritten slots).
// It persists to a file so a save survives the process, as the battery does. CT_SRAM overrides the path (a headless
// check saves into build/).
```

Above `static const struct { uint32_t off; const char* tag; int cleared; } kWramLifeProbe[] = {`:

```
// CT_WRAMLIFE=1 -- pins the lifetime rule itself. On the first location load it stamps a sentinel into probe addresses
// drawn from the write census; on every later load it reports, per address, whether the byte survived. The expected
// pattern is the derivation (wram_load_census.md sec. 1): dead inside the four windows the ROM clears, alive elsewhere.
// Note: every address here must also survive a world load, because the check's driver crosses the overworld, which
// writes the object array $0B30-$1B30 and the entry records from $7E:7E00 (past $8000). The survivors live in
// [$1BAB, $3000), between the $1B9B song table and the map grids.
```

Above `CtAudio* g_fieldAudio = NULL;`:

```
// ---- C0/1B53: the location song (disasm/notes/audio_commands.md sec. 7) ----
// The ROM's loader chain is C0/00F4 = 092B (X = loc*14) -> 1B53 (the song) -> 0960 (tileset/palette/map/script), so
// the song is committed before the scene script exists, and a scene whose init carries op 0xEA overrides it. This runs
// before CtSceneCreate and hands the result over as a carry the VM lays down ahead of its init pass.
// It does not depend on an APU: the ROM stages $1E00-$1E03 and stores $7E29AE with plain writes (C0/1B5F-1B86); only
// the JSL $C7:0004 is the sound hardware's side, so a run without audio writes the same WRAM.
// Returns the song id, or -1 when the record's bit7 is set: the location declines to set a song (C0/1B7D's BMI skips
// both the store and the play), as the bedroom (loc 2) does, whose $29AE comes from op $EA.
```

Above `static Snes*    g_lockOracle = NULL;`:

```
// The VM's `JSL $C7:0004` and its two APU out-port polls ($ED waits on $2141, $EE on $2143), routed to the sound
// module. ct_vm.c stages the mailbox in its own WRAM and knows nothing about audio; with no sink installed the polls
// read 0, so a headless run never waits on an absent APU.
// ---- CT_FIELDLOCK: the oracle, running inside Belthasar ----
// Both the oracle (the LakeSnes core) and the engine sit in one binary, which grades the WRAM --vmdiff cannot see: the
// battle staging ($019D/$01A3, field.c), the battle boot ($AEC6, battle.c) and field.c's own per-frame stores. The
// comparator is --vmdiff's write mask (ct_vm.h): every byte the port claims, taken as w8 stores union a per-frame
// shadow diff (field.c writes through the raw CtSceneMem7E pointer, which no w8 hook sees).
// The lead is synced from the oracle at the ROM's phase: the ROM's frame is velocity (C0/881E) -> event VM (C0/5A46)
// -> position commit (C0/A810 -> AAFD -> AB25; writer C0:AB28), so the VM reads $1801 as of the end of the previous
// frame. The oracle frame runs first, so its live $1800 is already this frame's: the previous frame's is injected.
```

Above `static int fieldSeedVramFromEnv(const char* tag) {`:

```
// CT_AUDIO_SEEDSTATE=<lake .state>: the SPC half of the lockstep alone. A run from a WRAM image carries no SPC (main, the
// audio bring-up); under the rule a harness whose image IS a state's WRAM hands the port that state's own SPC, DSP and
// ARAM here, without running the oracle beside it. Loads the state into a scratch oracle and returns it (its ->apu).
// TEST SURFACE (opt-in): CT_SEED_VRAM=<a cartridge's .vram, 64 KB, or the oracle state (CTLS) the WRAM image was cut
// from> -- the seed's VRAM, which a WRAM image does not carry, into the field's VRAM image: the tiles the sprites drawn
// from OAM (CT_OAMRENDER=1) take, so it is read only while that renderer is on. A state's VRAM is its payload's 0x10000
// bytes at 131537 (69 + the WRAM + the CPU's and the DMA's blocks; tools/ctlib/lake.py VRAM_OFF, byte-equal to the
// oracle's --peek .vram). No word is marked known (g_ringKnown), so the BG's picture is unchanged. --loadwram and
// --battletest (the two WRAM seeds) call it.
```

Above `static uint16_t g_padAutoRead = 0;   // the battle's $4218 | $4219 << 8: the previous frame's controller`:

```
// C2/84D2 (`JSL C2/8002`), the pad latch, called from all three modules' NMI (field C0/EC15, overworld C2/031B,
// battle CD/091A / CD/09C6). It is C2/84EC (auto-joypad $4218/$4219 -> held $F2/$F3, previous $FE/$FF, new presses
// $F0/$F4, autorepeat), C2/8545 (three passes through the button config $2993-$299A -> $F6-$FB) and C2/85AE (the play
// clock, ticked at its own call site, CtMenuClockTick). player.c CtJoypadPoll is the first two. Readers include field
// op 0x2D (C0/66A5) and overworld op 0x23 (C2/148B, the attract's "a button aborts the demo").
// Phase, a convention of this host: the console's input reaches the game one frame after the press, but the field and
// overworld ticks take the input of their own frame, and the lockstep compares around that. The pad latch follows the
// same convention (built from this frame's word, before the tick) so its readers stay in step with the other inputs.
// The battle keeps the previous frame's word (g_padAutoRead): it counts its frames against the cartridge's battle
// states, and its run-away counter reads $4218 a frame late (battle.c).
```

Above `static int fieldTapeNext(const char* env, int frame) {`:

```
// CT_LITTAPE=<file> (tools/playthrough.py cmp --clock): the cartridge's lit frames, one decimal a line, ascending.
// CT_CLKTAPE=<file> (the same harness mode): the frames the cartridge's play clock `$0400` ticks again after a pause of
// two frames or more -- where an NMI-off load ends. A room entered by op DE / DF / E1 (`$011E` = 1) runs no loader ramp
// and lights itself from its script, so its lit frame is not its load's end (route leg 122's reboot into 1A9: the
// cartridge's clock pauses f82353-82381, its `$0119` leaves 00 at f82387); the clock's resume is.
```

Above `#define STAGE_OPEN_RESET_LEAD (TITLE_OPEN_AT + TITLE_RESET_LEAD - LD_FRAME_MASTER)`:

```
// A $C3 stage's opening is one NMI-off stretch from C3:0014, and its driver reset ($7E:3177, the first $7E:377E) comes
// after the overlay's decompression and the common init: TITLE_RESET_LEAD master cycles from C3:0014, itself
// TITLE_OPEN_AT past the vblank -- the same code for every entry (the title's constants, measured there with --cputrace;
// MEASURED again on the rule's cartridge for the race, route leg 47: `$0384 = 00 by C3/003B` on f337 and the reset's
// first store `$2143 = FF at 7E/3789` on f353, 5,950,345 master past f337's vblank by the SPC's cycle count). The port
// makes the stage's posts when it opens it, with the iteration's SPC slice already run: the SPC first runs what is left
// of that lead (owed by the black frames that follow, CtAudioAdvance), so the song the field left plays on through the
// decompression and the new one starts where the cartridge's does -- it started sixteen frames early.
```

Above `static int g_ringForeign;`:

```
// THE IMAGE OUTLIVES A ROOM'S LOAD. A location's fill (C0/0A96-0AF3) writes each camera-built layer's first 32x32 half
// (C0/7F62) and C0/87F1's one column; the other half keeps what VRAM held -- the room before's words. Only a program
// the image does not follow (a fight's boot, the overworld, a stage) makes the next fill forget it; the field menu's
// VRAM is the image's own (fieldRingMenuOpen). MEASURED on the rule's cartridge, playthrough leg 40: BG2's tilemap column 63
// ($6C1F + 32r, half b) keeps loc 0D6's 0100 words through 0D8's and 0DD's fills; the port forgot them at every
// fill and drew the map's cells in screen column 0 (f3075-f3275). Derived by a workflow (an RE agent, skeptics).
```

Above `static void fieldRingSpan(int lo, int hi, int known) {          // words [lo, hi]: 0000 known, or not known`:

```
// THE FIELD MENU'S VRAM in the image ($6000-$77FF; C2/8000 -> C2/8096). C2/80F0 JSR C2/940D: a fixed-source DMA
//   (channel 0, $4300 = 09 -> $2118/9, source C2:9510 = 00, count FFFF) from VMADD 0000 (C2/9469): every word becomes 0000.
//   C2/8124 JSR C2/968D: C2/9542 DMAs FF/8E60 ($E00 bytes) to $7E:5000 and FF/C9FC ($100) to $7E:5100; the queue's first
//     record C2:FC77 (MVN from C2:FC6F) = VRAM $7000 <- $7E:4E00, $1000 bytes, drained at C2/96EB JSR C2/8663: words
//     $7100-$77FF = the menu font from tile 0x20 (menuFontC2Buf + 0x200: CT_ASSET_MENUFONT is FF/8C60 by char code,
//     C9FC laid at tile 0x30); $7000-$70FF = $7E:4E00-$4FFF, which the port does not keep.
//   C2/8127 JSR C2/D156 (every entry): C2/D190 `LDX #D198` = VRAM $7000 <- $7E:6E00, $200 bytes (the slots' text): not kept.
//   The screens' records into $6000-$77FF (C2/8385 templates, C2/838E records; drained by C2/8663 from the menu's NMI):
//     FBF8 $6000-$67FF, FBFF $6040-$637F, FC06 $6400-$67FF, FC0D $6040-$61BF (the menu's BG2 map, $7E:3E00..);
//     FC1B $6800-$6B3F, FC29 $6860-$6A7F, C2/FB92's ($0DCC = $6840 / $6900 / $6A20 / $6AA0, at most $200 bytes);
//     FC37 $6FC0-$6FFF, FC3E $6F80-$6FFF, FC45 $6F40-$6FBF (the menu's BG3 map, $7E:4E00..) -- from many screens; the
//     port's menu keeps none of these buffers, so those words are not known after any menu;
//     FC14 $6800-$6FFF only at C2/CE90 (C2/CE86 <- C2/C7C8, screen $07's substate 0) and C2/E839 (C2/E7C3 <- C2/E613,
//     screen $0E's); CE96 $7000-$72FF <- $7E:B000 (screen $07, right after FF/F677 decompressed FF/E8DC there);
//     E88A $7108-$7407 (C2/E87C, screen $0E's); FC4C $6E00-$6FFF (C2/C32E in C2/C2FF, the ribbon's panel for tab 3:
//     C2/9B54 `JSR ($9B65,X)`, the table A051 AD50 B8DA C2FF C9E5 D065 -- the menu block's per-frame mark).
//   ($67 is written only at C2/807D (the mode's first screen, table C2/808F), C2/9A81 (the ribbon's pick + 1) and STZs:
//     screen $07 comes only with mode 5, $0E only with mode 0.)
//   The census is a byte search of bank C2 (every LDX #rec + JSR/JMP C2/8385 and C2/838E caller). MEASURED (a workflow:
//   an RE agent, two skeptics): playthrough legs 39, 40 (chained from 39), 54, 33, 82, 49, 73, 55 (the exchange) and 66
//   and menu_audit's tour -- every known word equals the cartridge's VRAM; leg 40 f3075-f3300 141 -> 14 px -> 0 (the
//   last: column 63 rows 26-28, FC45's words, known since 2026-12-04, below). The OBJ / BG character words of the clear
//   are not modelled.
```

Above `#define MB_LO 0x3E00`:

```
// THE MENU'S TILEMAP BUFFERS ($7E:3E00-$4DFF BG2, $7E:4E00-$5DFF BG3; BG1's $2E00-$3DFF is not kept) as C2's writers
// leave them, byte by byte with a known flag, and the four records that carry them into the field's second halves
// (the halves a location's fill does not rewrite, above):
//   C2:FBF8 `00 60 00 3E 7E 00 10` VRAM $6000 <- $7E:3E00, $1000 bytes -- its second half $6400-$67FF <- $4600-$4DFF
//   C2:FC06 `00 64 00 46 7E 00 08` VRAM $6400 <- $7E:4600, $800 bytes
//   C2:FC45 `40 6F 80 5C 7E 00 01` VRAM $6F40 <- $7E:5C80, $100 bytes (BG3 rows 58-61)
//   C2:FC3E `80 6F 00 5D 7E 00 01` VRAM $6F80 <- $7E:5D00, $100 bytes (BG3 rows 60-63)
// C2/8385 queues a record into $0C00 ($0D11 += 8); the menu's NMI drains the list (C2/8663) last-queued first, so on
// an overlap the earliest-queued record's words stay -- each DMA with the buffer as it stands at that NMI (mbDrain,
// at the next frame's start). The records of the first halves (FBFF, FBE3, FBEA, FC0D, FC1B, FC29, C2/FB92's) do not
// reach a word the fill leaves; FC37 / FC4C / FC14 do ($6FC0-$6FFF, $6E00-$6FFF <- $7E:4E00 x $400, $6800-$6FFF) and
// are not modelled: every mbPoison forgets $6400-$67FF and $6E00-$6FFF (mbForgetRecordSpans), the menu block forgets
// FC4C's span on every frame of tab 3 / screen 4, FC14 comes only with the exchange and the loader (not this mode: the
// open forgets $6800-$6FFF for them), and FC37 only from the other tabs' builders (which poison); a word there is known
// again only when mbDrain's FBF8 / FC06 / FC45 / FC3E carry a word the model wrote.
// The writers, a census of the cartridge's writes (PEEK_WRITEWATCH over $7E:3E00-$5DFF, playthrough leg 93's Equip
// visit f28102-f28659 and menu_audit's tour): C2/968D's zero fill (C2/9819, after the font build), C2/9AAD (the ribbon's
// box and marble), C2/ED31's programs (fills, copies, windows), C2/9E76's dim (C2/ECC2 on rows 2-19), and on BG3 rows
// 59 / 61 C2/A051 / A71E / A7B7 / A321 / A4AF / A518 / A64D / A85C / A970 / A2CD's direct stores. C2/ED31's ops 00 / 02
// / 04 are followed in general (any program); the routine models cover the ribbon, the Equip tab's builder (tab 0) and
// the Equip screen; every other screen, tab and writer poisons (mbPoison: nothing known from there on). BG3 rows 0-31
// ($7E:4E00-$55FF) are never known -- a coverage boundary, conservative: the screens' text (C2/EF7E's strings, C2/FA67 /
// FB5E, the lists) writes there and the model does not follow it, and FC45 / FC3E read only from $5C80 up.
```

## src/app/field.c (rc_field_2.py)

Above `static void mbForgetRecordSpans(void) {`:

```
// A writer the model does not follow: nothing in the buffers is known from here, and neither are the words its own
// records may carry into the second halves.
// The field's second-half words a record a writer not followed may queue can reach (the record census above):
// $6400-$67FF (FBF8's second half, FC06) and $6F40-$6FFF (FC45, FC3E, FC37). The rest of the second halves is not
// this forget's: $6E00-$6F3F is FC4C's alone (the menu block forgets it on every frame of tab 3 / screen 4) and
// $6B40-$6DFF FC14's (the exchange and the loader: fieldRingMenuOpen forgets it for them).
// MEASURED: forgetting all of $6E00-$6FFF here took field-ring-menu-buffer-column from 0 to 76 px and $6B40-$6FFF to
// 127 px (the 0000 C2/940D left there, the cartridge's VRAM, drawn from the map instead).
```

Above `typedef struct { const uint8_t* rom; long rl; int base, x, line, c87, c88, lo, hi, steps; } MbStr;`:

```
// The bytes op 06's string can write, [*lo, *hi): C2/EF48 points Y at $FF:(word $FF:C457[2 x idx]), X = $65 at the
// (x, y) cell, $88 = the op's byte 4 and $87 = its low 7 bits (0 = 256 characters); C2/EF7E then walks the codes
// (C2:EFD4): 00 ends; >= 10 a character (C2/EF97: X += 2, with the word at X - $40 for an FF while $88 bit 7 is clear;
// $87 counts down and ends the string at 0); 01 a newline ($65 += $40 with $88 bit 7, else $80); 02 X = $65 = $61 +
// word; 03 C2/F011 -> C2/F114's digits at X (n = ((byte ^ 80) >> 4) & 7 of the word's low byte, n + 1 cells: C2/F1DA
// `LDA $8E / LSR / TAX`, F202 one cell a pass, F1EC the high nibble's); 04 C2/F022 a substring at its 24-bit pointer; 06 C2/F0A2 (a palette read, no write); 07 C2/F071 one
// word at X; 08 C2/F08D n FF characters; 09 / 0A $88 / $7E; 0D-0F nothing. Returns 0 for what it cannot bound (05, 0B,
// 0C, a substring in RAM, an 08 of 0 = 65536): the caller poisons.
```

Above `static void mbListClose(const uint8_t* s7) {`:

```
// The way out runs on the press frame here: C2/A64D's A22F / A216 / A3E2 (programs $FF:BE1C / BE0E and stores on BG1,
// not kept), its C2/821E yield, C2/A697 ($FF:BEBD and C2/A518's descent, a frame a step), C2/A45D (FC1B: the first
// half), then C2/A66A-A679 row 59 = 40FF. The descent's frames are collapsed onto the press frame: the cells it moves
// (mbListMoves) are forgotten, and its FC45 / row 59's 40FF land with the first drain.
// (C2/A66A's row comes after the descent's last FC45, which carried the descent's own cells: g_mbStale59 keeps that
// upload's row-59 words not known although the buffer holds 40FF.)
```

Above `for (int r = 26; r <= 28; r++) fieldRingSpan(0x6C1F + 32 * r, 0x6C1F + 32 * r, 1);`:

```
// (In the model's mode the second halves keep C2/940D's 0000 -- the cartridge's VRAM until a record lands there: FBF8 /
// FC06 / FC45 / FC3E land through mbDrain, FC4C is forgotten by the menu block on each frame of its tab, FC37 comes
// only from the builders that poison (mbPoison forgets $6400-$67FF and $6E00-$6FFF), FC14 never in this mode.
// MEASURED: forgetting $6B40-$6FFF here instead left BG2's column 33 rows 0-25 (0000 on the cartridge) to the map,
// playthrough leg 93 f54706: 52 -> 167 px.)
// ...but the last column of rows 26-28 ($6F5F / $6F7F / $6F9F) is known: FC45 / FC3E carry it from $7E:5CBE / 5CFE /
// 5D3E, which C2/968D's tail zero-fills on every entry (C2/9819 `LDX #2E00 / LDY #4000 / JSR C2/9512`: a fixed-source
// DMA through WMDATA over $7E:2E00-$6DFF, after the font's uploads -- C2/968D-981F has no branch out) and no screen
// draws (a write watch over the menu tour's 50 drives and legs 33 39 40 49 54 55 66 73 82: the buffer's only writers
// there are C2/9622, the font's build before that clear, and C2/ED77's op-00 fills of 0000; the cartridge's VRAM ends
// 0000 there after every drive, and after FC3E's uploads in a visit that reopened on the Config tab).
```

Above `static int fieldChestBump(uint8_t* w7, int ci) {`:

```
// The chest handler's own half, C0/16F0-176F, and the IRQ arm it requests (`$015F` bit 1, C0/EFD6-F05D):
//   16F0 LDA $7E3000,X / CMP #FE / BEQ / INC $61 / CMP #E0 / BEQ   ; the lid's family: $0161 = 0 ($FE) or 1 ($E0)
//   1700 INC A / STA $7E3000,X                                     ; the WRAM map's cell is the open lid's
//   1705-1767 four tilemap words into $09B2 / $09B4 / $09B6 / $09B8: the cell at column (2 x col - $1D0A + $1D99) & 3F,
//        row (2 x row - $1D0E + $1D9A) & 1F (C0/1B36: row x 32 + column, + $400 from column 32, + $1D7C), then the one
//        to its right, the one below, and the one below right; 176C `LDA #02 / TSB $5F`
//   EFD6 LDA $61 / BNE ->F01C: the four words of $7E:BFF8 (metatile $1FF) or $7E:BF08 ($1E1) to those addresses.
// The WRAM cell matters to the edge streamer, which builds from $7E:3000: with the cell left closed a row or column
// streamed over the chest laid the closed lid back into the tilemap (MEASURED: loc 048, playthrough leg 33 f1239 --
// 118 px, the cartridge shows the open one).
// The handler's half (16E5 `STZ $61`, 16F0-1701): the family into $0161 and the WRAM cell bumped. Returns the family, -1
// for a cell that is no lid (16FE BRA ->1770: no request).
```

Above `static int g_fieldVramFillPending = 0;`:

```
// One `JSL $C7:0004` of the battle's two field-side sound routines, C0/1BAB (enter) and C0/1BE6 (exit).
// CT_SNDTRACE=1 prints it like the VM's own posts, to read beside an oracle PEEK_WRITEWATCH=1E00:4 run.
// C0/A415-A456, in the map build: `LDA $7EB504 / STA $50` (byte 4 of the map image C0/A33B put at $7E:B500), then
// `$0BD7 = ($50 & 07) | (($50 & 08) << 1)` and `$0BD8 = (($50 & 70) >> 4) | (($50 & 80) >> 3)`, each `AND #13` when
// `$01BB` is set. The battle staging copies them to $2C66/$2C67 (C0/0691) and the effect load reads bit 2 of their OR
// to run a fifteen-packet clear (CD/0F16-0F25): loc 07D has it (byte 4 = 4B -> $0BD8 = 04), loc 0AD does not (0B -> 00).
// The field's VRAM image (sequence_table.md 11.11). The port's field draws from its own data, but a translated stage
// inherits the PPU as the field left it: entry 3 DMA-reads BG1's tilemap rows at $6140 and keeps the characters at
// $2000-$37FF. So the load writes what C0/0960/6D2F/6DCF upload (the tileset's packets, the BG3 tileset) into this image
// and keeps the assembly C0/09DD put at $7E:B000 (a tileset-less location, e.g. 1B1, keeps the previous one). The entry's
// tilemap fill (C0/794E and its twins) runs on the first field frame after the first VM tick, after the init scripts,
// so 06B's `FF 63` hands entry 3 a tilemap still holding 1B1's fill.
// Not modelled: the sprite sheets ($0000-$1FFF, $4FC0) and the streamer's rows; the stage rewrites what it draws with.
```

Above `static uint8_t g_fieldCgram[0x200];   // (defined below with its story: what C0/712E last uploaded)`:

```
// ---- Caption plane (disasm/notes/field_caption_plane.md) ----
// The endings' staff roll writes BG3 through WRAM, not through the map: ops 0x2A/0x2B have C0/274D zero $7E:C800 (C0/75A0)
// and the NMI upload it over BG3's tilemap halves (C0/7F5D VRAM $7000, C0/7F58 $7400); op 0x32 has C0/278F write a line
// of the ASCII credits $FD:A000 into $7E:D800 and the NMI's C0/EC77 upload it at $0BE5 (room_caption.c CtVmCaption274D /
// CtVmCaptionNmi); op 0x29 DMAs the caption font to the BG3 characters at $5000. From the first such upload into BG3's
// map the port's bake leaves BG3 out (CtFieldSceneSetVramLayers) and the compose draws it from this image
// (fieldBg3PlaneRow), until a build from the map replaces it (the entry fill C0/0AD8, fieldEntryTilemapFill; op 0xE5's
// style 4, the NMI's EB2F arm).
```

Above `static void fieldWin29F7(uint16_t* map) {`:

```
// The palette pages (C0/7084, C0/70E9). The load puts the location's BG palette (`$F6:24C0 + rec[3] * $D2`, seven rows
// of thirty bytes) at $7E:2022/2042/../20E2 (colours 1-15 of rows 1-7) by seven MVNs; C0/70E9 puts the text palette
// `$FF:B210 + ($2991 & 7) * 16 + 2` (thirty bytes) at $2002, the three fixed words $0C63 / $18C6 / $739C at
// $2012/$2014/$2016, and copies the base page $2000 onto the live page $2200 that the NMI uploads. A translated stage
// inherits this CGRAM (entry 3 keeps rows 0/1 and 8-12). Rows 8-15 (the sprite palettes) are the object pass's.
// The field window, from the ROM, in the saved colour v = $2991 & 7. C0/6E5C uploads the 20 tiles FF/(9E10 + v * 0x280)
// (the first 0x200 bytes to VRAM $1F00, tiles 0x0F0-0x0FF; the last 0x80 to $4FC0, tiles 0x3FC-0x3FF) with their plane 3
// as stored; C0/70E9 (fieldPaletteText) puts FF/B210 + v * 16 + 2 on CGRAM colours 1-15 of row 0; C0/29F7 writes the ten
// map rows through the WRAM port ($7E:F000, uploaded to $1D00 by C0/6EB0): a top border F0 (F1 F2)x15 F3, twice four
// weave rows (F4 / F6 edges round FC FD / FE FF pairs whose attribute alternates 20 and 23, F5 / F7) and a bottom border
// F8 (F9 FA)x15 FB. The band's colour math adds 8..1 over its first 40 lines and subtracts 0..7 over the next 39, five
// lines a step (FD/D52D), none on the last.
// C0/29F7's ten map rows (320 words through the WRAM port into $7E:F000), write for write.
```

Above `static void fieldWinMapUpload(uint8_t* s, int text) {`:

```
// The window's two map uploads of the field NMI, C0/EA92's `$47` bits: bit 0 -> C0/6EB0, `$7E:F000` x $0280 to VRAM
// word $1D00 (C0/29F7's rows); bit 1 -> C0/6EF1, `$7E:F000` x $0200 to VRAM word $1C00 (C0/2B78's text map). A fight's
// return makes both again (C0/031C `JSL C0/29F7` + `LDA #09 / TSB $47`, C0/0343 `JSL C0/2B78` + `LDA #02 / TSB $47`):
// the fight's boot wrote its OBJ sheet over those words (fieldBootObjSheet). MEASURED on the rule's cartridge,
// playthrough leg 111 (the return from f10850): VRAM $1D00-$1DFF rewritten on f10852 and $1C00-$1CFF on f10854, both
// to what they held before the fight; `$7E:F000` holds 29F7's rows on f10852-f10853 and 2B78's map from f10854.
```

Above `#define FR(o) CtRomByte(rom, rl, (long)(o))`:

```
// C0/7084 and C0/70E9 are two steps, and the location's scripts run between them. C0/7084 is the load's C0/00F4 leg
// (0100 JSR, and the menu reload's 01C9); C0/70E9 (the text palette, the fixed words and the copy to the live page) is
// C0/286C's (2887 JSR), after C0/008E's object init and obj0's slot 1. What those scripts write into the base page
// reaches the screen only through that copy: e.g. loc 071's obj0 fn1 `4E 3A 20 7E 08 00 FF 7F 50 7F AA 74` puts BG3's
// palette 7 (the gate's cloud colours) at $7E:203A.
// A byte of the location's ROM tables (records, palettes, exits, treasure): the container's named table when one covers
// it (CT_ASSET_TABLE, romview.h), else the ROM's. (Each user has `rom` / `rl` from CtBattleRom.)
```

Above `static struct { int vw, bytes; uint8_t buf[0x100]; } g_bTileQ[16];`:

```
// A fight's tile step, held a frame. The battle's IRQ makes these DMAs on line 211, under its forced blank: they are on
// the screen in the NEXT frame, like everything else a fight uploads (disasm/notes/battle_picture_lags.md). The DMAs are
// kept as issued (the bytes of that frame) and reach the port's VRAM image and the scene's characters at the head of the
// next battle frame (fieldTileDmaFlush). Holding only the re-bake did not do: a frame that re-bakes the arena for
// another reason -- a CGRAM step of a fade -- drew the stepped tiles at once. Measured on the rule's cartridge, GATO's
// song (gato_wait): the fair's pennants step on the frames the song's records fade the page, and each such step was a
// picture early (f1050, f1058, f1066, f1082 ..: 399-441 px).
```

Above `static int fieldPicWindow(const uint8_t* pg, int L, int win[4], int* cmx, int* cmy) {`:

```
// ---- The picture follows the ROM's tilemap uploads, not the WRAM map (disasm/notes/field_tile_copy_e4.md) ----
// Op 0xE4 (C0/3D97) copies a rect in the WRAM map ($7E:3000..) and schedules no upload: the VRAM keeps what it had until
// the load's fill (C0/0A50), an op-0xE5 style rebuild (C0/179A), the camera streamer's edges or a door / chest handler
// rewrites it. The streamer (C0/93E1 -> C0/979B-9918 -> the builders C0/8243-8442, the NMI's C0/EB91 DMAs) builds each
// chip line that enters the window (BG1 chip columns $1D0A..$1D0C = $1D0A + 32, rows $1D0E..$1D10 = $1D0E + 28; a column
// spans rows $1D0E-1..+29, a row columns $1D0A-1..+34) from the WRAM of that frame's camera tick, before the VM pass.
// BG2 and BG3 built from the camera use BG1's window (BG2's half-camera mode, `$0BC9` bit 7, its own $1D12-$1D18); a
// layer built from the map (`$1D35` bit 1 / 2) is never streamed (C0/87F1, 8803 / 8814). A battle leaves the three
// tilemaps in VRAM as they were.
// The layer's streamed window (chips, inclusive) from the field page `pg` (the battle's saved copy during a fight), and its
// map's chip masks ($1D1E.. are metatile masks: C0/7612 `LSR / AND $1E`); 0 = built from the map, nothing streams it.
```

Above `static int fieldTileAnimRun(void* sd, uint8_t* w, int frameNo);`:

```
// The field's IRQ, C0/ECCC: under its forced blank, on a frame whose main-loop work left $0153 bit 0 set, C0/ED08
// `JSL FD/FFFD` -> FD/E022 (else C0/ED15, the other uploads); nothing while $010F bit 7 is set (C0/ECD5, the C3
// sequences' C0/263F). It fires on every frame the field's interrupt runs, the main loop's and the synchronous fades'
// (C0/193E, C0/0CCE, C0/2824), so the tiles keep stepping under the menu's fades. Returns 1 when a character changed.
// CT_TILEANIMTRACE=1: one line per call.
```

Above `static int g_dlgHandRow = -1;`:

```
// The decision box's hand, C0/ED15's first job: `LDA $63 / BMI ->ED24 / JSR C0/F05E`. F05E (DP = $2100, VMAIN = 80) puts
// the pointing hand into BG3 at the window line $0163 names (0 -> F08B, 1 -> F0F0, 2 -> F0D0, 3 -> F0AB, each clearing
// the other lines' cells); any other value (C0/1AFE retires the confirmed cursor to 4) clears all four (F079-F082) and
// sets $0163 = 80 (F086-F088), after which the routine idles. It runs only on a frame whose $0153 bit 0 is clear
// (C0/ECFC-ED03). The renderer draws the hand from g_dlgHandRow, the line F05E last wrote (-1: none); the other lines'
// cells back to the text map are C0/F110 (line 3) / C0/F12B (line 2) / F142 / F159.
```

Above `static int g_irqDoorIdx = -1, g_irqChestIdx = -1, g_irqMapDirty;`:

```
// C0/ED15's map jobs, after the hand: `ED24 LDA $5F / BIT #10` -- a door's block, the words of the kind in $0160 to the
// addresses the handler left in $09CA.., then `EFCC LDA #10 / TRB $5F / RTS` -- else `EFD1 BIT #02` -- a chest's lid, the
// four words of EFD6 (above), `F059 LDA #02 / TRB $5F`. The main loop's handlers only ASK: each door handler ends `LDA #10
// / TSB $5F` (C0/0E58, 100D, 11C2, 144D, 16D8) and the chest's `176C LDA #02 / TSB $5F`. So the block is on the screen
// from the first IRQ at or after the request that finds $0153 bit 0 clear (C0/ECFC: the other parity is the tile
// animation's) -- the request's own frame or the next -- and a chest asked for with a door waits for the IRQ after.
// MEASURED on the rule's cartridge, playthrough leg 26 (the door before loc 0C6: column 07, row 26; from the state cut on
// f7200): the latch `$0117` = 10 on f7245 (C0:9D52), the metatiles `$7E:5607..` FA FC -> FB FD on f7246 (C0:11D8..1212)
// with `$0153` = 01 after that frame's flip, VRAM `$608F-$6131` (22 words) on f7247 (`$0153` = 00), the open door on
// picture f7249. The port released the block in the handler: open on its picture f7246, the cartridge's f7248 (568 px).
// The cells the two requests name are the port's (`$09CA..` / `$09B2..` are not kept); a state loaded between a request
// and its IRQ falls back on $015B / $015D.
```

Above `static int fieldBattleIrqTiles(void* sd, uint8_t* w, int frameNo) {`:

```
// The battle's IRQ, D1/FE97: D1/F1B0 installs it with the fight's NMI (D1/E77C), CD/0418 keeps it beside the exit tail's
// NMI (D1/F4C0), and the ack gives the field its own back. After the same H-blank force blank (FEB8-FEC1): `LDA $7C /
// AND #01 / BNE ->FED3` -- an even $7C runs D1/FE4C (the band's preset service), an odd one `LDA $7E:CD02 / BNE / JSL
// FD/FFFD`: the field's tile animation FD/E022, without the field IRQ's $0153 gate. $7C is the count the fight's NMI steps
// (D1/E7E7), zeroed at the install (D1/F253), so the arena animates on every other frame of the fight and, the tail's NMI
// leaving $7C alone, on every frame of the tail or none.
```

Above `static void fieldDoorListPrint(void) {`:

```
// C0/28E1 at one of its sites: C0/286C's first JSR (a location load's C0/2848; the menu's, the shop's and the naming
// screen's reload through C0/2824) and C0/18C4 after a battle. Each follows a fresh map in WRAM -- fieldMapHeaderStage
// here, C0/A33B there -- so the listed doors are closed in it until this runs. CT_DOORLIST=1: one line per call,
// `doorlist: f<N> C0/28E1 <site> list <words|-> reopened <n>` (the list as it stands; n = entries whose arm ran), and
// the door consumer's `doorlist: f<N> C0/28C0 tile <XXXX> list <words>` after each append.
```

Above `static void menuItemPanelPoses(const uint8_t* s7) {`:

```
// C2/AFED's panel loop, `B02B LDA $0D5D / BEQ / LDA #12 / B032 STA $1811,Y` (Y = C2/F626's block of the member; the member
// is C2/8820's `LDA $0D5F,X` with X = $71 the panel, the menu's compacted party (C2/8115), and the loop ends on an empty
// entry, C2/8839's `BMI` -> B000 `BNE ->B03D`): the member's sprite asks for the weak pose 12 when
// C2/A1EF set $0D5D -- `LDA $0D38,X / CMP $9A93 / BCC`: the HP bar's scale (C2/813C, max / 10) >= the current HP -- and
// for 00 otherwise. The Item overlay's build and C2/B34F's rebuild after a use run it. MEASURED, playthrough leg 93 (a Mid
// Tonic on Marle at 1/242 HP): `$1851` = 12 at f27720 (C2:B035), the kneeling pair on screen, 00 at f27909 after the use.
```

Above `static void menuTechPanelPoses(const uint8_t* s7) {`:

```
// C2/BEDC's panel loop (the Tech screen's target overlay), `BF11 LDA $0D38,X / CMP $9A93 / SEP #20 / LDA #00 / STA
// $1818,Y / BCC / LDA #12 / BF22 STA $1811,Y`: as C2/AFED's, except that X is still BEFE's `LDA $71 / ASL A / TAX` -- the
// PANEL's index, not the member's -- so the scale compared is the one of the character whose id equals the row (C2/A1EF
// reads $0D38 by $9A90 for the HP's colour; this loop does not). MEASURED, the ending route's e02 f13200 (Marle at
// 50/718 in row 0, $0D38[0] = Crono's 79): the kneeling Marle beside the hand.
```

Above `static void fieldTilePacketsWram(const uint8_t* rimg, long rl, int loc, uint8_t* s) {`:

```
// C0/0960's six character packets in WRAM. C0/099E-09D5 call C0/6D2F for the tileset's list bytes 0-5 (`$F6:1C00` + 8 x
// the record's byte +1): `LDA [$D6] / CMP #FF / BEQ` skips an empty one; else `$0300-$0302` = the packet's address
// (`$F6:2220` + 3 x the byte), 6D49 `LDA #3000 / STA $0303`, 6D58 `LDA #7E / STA $0305`, `JSL C3/0002` and C0/2DC8's DMA
// of `$7E:3000` to VRAM. Every packet lands at $7E:3000 over the one before, and C0/A33B (A521..) then writes the map's
// own cells only: what is left of the packets stays in the cells past each layer's width, where a mask that reaches
// further reads them (room_bg.c bgRec). MEASURED on the rule's cartridge, playthrough leg 40 (the load of loc 0DD at
// f1957; BG1 and BG2 `$20` wide): PEEK_WRITEWATCH=3020:8 -- C3:0636 on f1957-f1958 and no C0:A54F after it;
// `$7E:3020..` = D1 2E C1 3E.. on f2910, where the port kept loc 0D8's cells (1346 bytes of $7E:3000-$3FFF).
```

Above `static void fieldWindowGradientD52D(uint8_t* w7) {`:

```
// The entry's tilemap fill, C0/0A50-0AC0: after the load's object pass (C0/5709-58AA) and the camera entry (C0/74A6)
// the entry sets $1D7C/$1D7E/$1D80 = $6000/$6800/$7000, builds each layer's 32x32 tilemap in $7E:C800 (C0/75E9,
// C0/78EC, C0/794E) and DMAs it to VRAM (C0/7F62 = one half, C0/7F77 = both when $1D35 bit 1). It runs before the main
// loop's first tick, so a stage that tick hands the PPU (06B's `FF 63`) gets the filled tilemaps.
// FD/C124's tail, `STZ $27 / JSR FD/D52D`, D = $0100, B = $7F: the window's gradient records, two bytes a line (CGADSUB
// then COLDATA), which HDMA channel 6 (DMAP 41 -> $2131/$2132, FD/C1EE) reads for the box's lines. $28 / 8 through the
// divider ($4204-$4206): five lines a step, remainder 0. Add ($01, BG1) at E8..E1 (intensity 8..1 on all three
// channels), five lines each, then subtract ($81) at E0..E9; 90 records, $7F:1538..$15EB. Then `MVN $7F,$7F` copies
// $1538..$1637 onto $1600..$16FF ascending, so the source's last $38 bytes are read after the copy rewrote them. The
// scratch $DB/$DD/$DF/$E1 (direct page, $7E:01DB..) is left as the routine leaves it.
```

Above `w7[0x1D99] = w7[0x1D9A] = w7[0x1D9B] = w7[0x1D9C] = w7[0x1D9D] = w7[0x1D9E] = 0;`:

```
// C0/0A96-0AF3, the ROM's own fill from the WRAM map (room_bg.c CtVmBgEntryFill): each layer's 32x32 window at the
// camera -- both halves for a layer built from the map -- DMA'd through fieldVramSink, then C0/87F1's right columns.
// (Its scratch -- $7E:C800.., the builders' direct page -- is the VM's WRAM, as on the cartridge.)
// C0/74C7-74D1, the tail of the entry's C0/74A6 (after the camera's window): `REP #20 / STZ $99 / STZ $9B / STZ $9D /
// SEP #20 / BRL 7F9A` -- each tilemap's origin back at column 0, row 0 (87F1's 7F9A below names the addresses).
```

Above `w7[0x114F0]= (uint8_t)(s7[0x1D7D] | s7[0x1D84]);            // C129-C131 BG1SC`:

```
// C0/286C's tail, the same straight-line run after this fill (no script between): C0/28A1 JSR C0/0B28 -> JSL FD/C124,
// the HDMA tables' records. The caption plane draws with FD/C13F-C147 `$7F:14F2 = $1D81 | $1D86` (BG3SC, channel 0's
// $2109) and FD/C1AD-C1B8 `$7F:1520 = $0BD7 / $1521 = $0BD8` (TM / TS, channel 4's $212C/$212D), so a script's TM
// written before the load ends counts (e.g. 05C's obj0 slot 1 `4A D7 0B 7E 14`).
// ...and every other record FD/C124 writes there (B = $7F), the text box's among them: channel 4's two window blocks
// `$1524` = 05 00 00 00 (BG1 + BG3: the text's lines) and `$1528` = 01 00 00 00 (BG1 alone: the band's edges), which
// the tables FD/C2C1 builds point the box's lines at. The tail `STZ $27 / JSR FD/D52D` is fieldWindowGradientD52D.
```

Above `static void fieldStageExit(int sceneNo, int idx) {`:

```
// C0/9CF5-9D29: the lead steps onto an exit tile. The ROM calls no change-location routine: it stages the destination
// into $0112..$0116 and sets the $0117 bit 7 latch, and the generic commit (C0/0C9A, in CtSceneTick) copies the staged
// trio into $0100/$0102/$0104 once the $0119 counter drains.
// The bytes come from the ROM's own table (@0x250000: 512 u16 local pointers, then 7-byte records), not from the baked
// exit asset, whose derived fields cannot rebuild $0114-$0116. Record layout (assets/maps.py): +3/+4 = dest |
// facing<<9 | shift bits, +5/+6 = the arrival cell raw (8 px cells for a world exit, tiles for a door; the loader scales).
```

Above `#define CT_TREAS_TAB   0x35F000L          /* $F5:F000 -- 513 u16 local pointers, then the records */`:

```
// ---- Treasure chests (disasm/notes/field_treasure_chests.md) ----
// A chest is not an event object but its own engine subsystem (DP = $0100 in the ROM):
//  1. The data: $F5:F000, 513 u16 local pointers (ptr[0] is also the global record base $1D06), then four-byte records:
//     u16 tile = (tileY << 8) | tileX, u16 payload (bit 15: gold = payload << 1; else bit 14: nothing; else item =
//     payload & 0x1FF). A record with word0 == 0 is an alias: word1 names the location whose records to use.
//  2. The plane, C0/A712: at every load $7E:70C0 is filled with $80 and each record's slot is stored at its tile, which
//     C0/9AA1 then treats as solid. C0/A782 pre-bumps an already opened chest's metatile.
//  3. The probe, C0/1DF4, the A-button handler's fall-through (C0/1ADC), so it runs on every A press after the object
//     probe. Gates: $0129 == 0 and $011F != 0. It dispatches on the facing through ($1E92,X); up probes two tiles ahead,
//     the other facings one.
//  4. The award, C0/1E0C: the opened bit is $7F:0001 + (idx >> 3), bit idx & 7. Already set -> result 2. Else it sets
//     the bit, raises $0117 bit 1 with the tile in $015D (the C0/16DC bump) and awards through JSL C1/8003 (A=1 item,
//     A=4 gold), the leaf the script ops 0xCA/0xCD use.
// The box is C0/1F87's machine with $0154 bit 5 set; its strings are the $DE:FF00 table ("Got 1 {item}!", "Found
// {num}G!", "Empty!"), drawn through the field's own window. Not ported: the C2/0003 message-box renderer. The box takes
// no control lock: the player can walk while it is up.
```

Above `static void fieldExitPlaneWram(uint8_t* s, int loc) {`:

```
// C0/A66B-A70F, the exit plane, the last leg of C0/A33B's map build (on a load and on C0/0304's rebuild after a battle):
// `$7E:7080` filled with $80 (64 rows of $40 at stride $100, A66B-A693), then each of the location's exit records ($E5:0000,
// the table fieldStageExit reads, seven bytes each) stores its index ($54, from 0) into its cells: the tile word & `$1E`
// (`$1D1E`/`$1D1F`, C0/7399's masks) and `+2`'s count. Bit 7 clear: a row of count + 1 cells (A6BE-A6DA: the first AND
// 16-bit, then `INX / TXA / AND $1E` with an 8-bit A, so the column wraps inside the row); set: a column of
// (count & 7F) + 1 (A6DC-A6FF: `+$100` and the 16-bit AND every step).
```

Above `static int fieldChestPrebumpWram(uint8_t* s, const uint8_t* glb, int loc, int cw, int ch) {`:

```
// C0/A712-A7A8, inside C0/A712's walk of the location's $F5:F000 records (it runs right after C0/A33B's map build, on a
// load and on every reload). First the plane in the WRAM image (A712-A77E): `$7E:70C0` filled with $80 (64 rows of $40
// at stride $100: the first row by STA, then 63 MVNs) and each record's slot (the walk's count $54) at `$7E:70C0 +
// (tile & $1E)`. The port's collision keeps its own copy (fieldLoad's g_collRam); this is the image the ROM's readers
// and a battle's return see. Then the pre-bump of an opened chest (A782-A7A8): `A782 JSR C0/A7BC / BCC` (the record's
// bit in the live $7F:0001+), `A787 LDA $7E30C0,X / BIT #01 / BEQ`, then `A78F LDA $7E3000,X / CMP #FE / BEQ -> LDA #FF`
// or `CMP #E0 / BNE -> LDA #E1`, `STA $7E3000,X`. X = the record's tile & the map's masks $1D1E/$1D1F (C0/7399).
// The render's copy of the map takes the same bump in fieldLoad. The ROM's order is C0/286C's: `JSR C0/28E1` (the
// opened doors), then C0/0A50 -> C0/A712, so the port runs it right after fieldDoorListApply at those sites.
```

Above `#define CT_TREAS_MSGTAB 0x1EFF00L                                  /* $DE:FF00 */`:

```
// ---- Treasure message ----
// $DE:FF00 is a 5-entry u16 pointer table into bank $DE; C0/20F2 hands C2/0003 the result code $012A as the index
// ($020C) with that table ($020D = $FF00, $020F = $DE, selected by the $0154 bit 5 set at C0/1F0E). Entry 0 = "Got 1
// {item}!", 1 = "Found {num}G!", 2 = "Empty!", decoded with the dialogue's token rules (assets/text.py): 0x06 = newline
// + 3 spaces, 0xEF = space, 0x21-0x9F = a dictionary substring ($DE:FA00, 128 u16 pointers then [len][tokens]), 0xA0+ =
// a character, 0x1F = the item name, 0x0E = the number. The leading spaces are the ROM's centring, and the leading 0x06
// puts the text on the window's second line.
```

Above `const uint8_t* tflags = gmem ? gmem : CtWramGlb(fieldWram());`:

```
// C0/A782-A7A8: the plane builder bumps an already opened chest's metatile as it walks this location's records. It
// runs before the bake here, as before the map upload there: the bumped id is what the tiles are drawn from.
// Note: its one gate is not portable. A78B tests $7E30C0,X bit 0, which the packed collision asset drops (b0 is kept
// as `shp << 2`). Every shipped chest tile has it set, so the id test C0/16F4 alone selects the same tiles; re-derive
// from a b0 plane if one is ever packed.
// The flags are the live $7F:0001+ (C0/A7BC), not a copy: a door or exit hands fieldLoad no flags image.
```

Above `f->mx0 = 0; f->my0 = 0; f->mx1 = f->W; f->my1 = f->H;`:

```
// Camera bounds = the scroll mask (header bytes 10-13, metatiles, inclusive): cam = clamp(pos-(128,112), mask), pinned
// at the mask origin on axes where the room is one screen or smaller (--checkfieldcam). As C0/7477-74A5 sets them,
// nothing clamped: `LDA $F6000A,X / BMI` -- bit 7 of byte 10 selects the whole map, $1A = $1C = 0 and $1B / $1D =
// $0BCB - 1 / $0BCD - 1 (BG1's size); otherwise bytes 10, 12, 11, 13 go to $1A, $1B, $1C, $1D as they are. A record
// may name rows past the map (loc 1B0: y1 = $3F on a 32-row map); they are the map again (C0/7612 `AND $1F`), and the
// frame crop below wraps instead of clamping.
```

Above `fieldMaskBounds7477(f, CtWramSys(fieldWram()));`:

```
// field_camera_unification.md: seed the scroll-mask bounds into the VM ($1D1A-$1D1D, 16 px tiles) so the
// unified camera tick's 99DE edge test + the C0/7506 entry law can read them. A WRAM/state seed overwrites
// the whole $1D page afterwards (its live mask == this one); the entry init (field main) reads these.
// Before the init, as C0/7477 is: fn0's ops may write the page (loc 1A0's `4A 1C 1D 7E 05 / 4A 1D 1D 7E 10`, its camera's rows
// 05-10; MEASURED, leg 119: written after the init, the 00-1F of the record undid them and the pan `E7` started 6 rows off).
```

Above `if (f->vm) {`:

```
// Character-sheet init ($7E2600). The ROM seeds the 8 char records once at new game (C2/956E: `LDX #0; LDY #2600;
// LDA #027F; MVN $7E,$CC` copies $CC:0000..0280 -> $7E:2600); they then live in $2600 across every scene and battle
// (the battle writes post-fight HP/MP back at C1/B442; see fieldBattleFinish). The source is the baked ctCharBase
// table (tools/_gen_charbase.py), so no runtime ROM is needed. Seeded once: a location load does not touch $2600, and
// re-seeding per load would wipe live HP. A --loadwram/--menutest seed or a state load still overwrites $2600 after.
```

Above `if (getenv("CT_ITEMDEMO") || g_itemDemo) {   // debug: a testable item-menu scenario, overlaid on a normal`:

```
// No name or gold seed. The eight name records ($7E:2C23, 6 bytes each) and the starting gold ($7E:2C53 = 400) are
// written by the new-game event script's own `4E 23 2C 7E 32 00 <48 bytes>` and `4E 53 2C 7E 05 00 90 01 00` (op
// 0x4E), by each naming screen (C2/E489 over $2C23 + id * 6) and by a save load. C2/956E, the boot wipe, leaves both
// alone, so a machine that never started a game holds zeros there (the attract's demo battle HUD draws an empty name
// column), and a `--scene` entry that skips the new game starts with those zeros too.
```

Above `if (getenv("CT_TECHDEMO")) {`:

```
// CT_EQUIPDEMO: the same for the equip screen, which needs spare gear no shipped state carries. The ids are those of
// saves/eq_spare.state (spliced into com_jogo_salvo): Crono-only swords, armours, helms and accessories, all with
// $7A00 masks that let Crono wear them.
// CT_TECHDEMO: the tech screen's counterpart, the only way to see a Dual list. It mirrors saves/tech_double.state:
// party Crono+Marle+Lucca, $7E:2837[1] bit 7 = Marle knows Aura (one of FF/F82E's nine field-usable techs) and
// $2837[7] bit 7 = the Crono+Marle pair knows Aura Whirl (CC/2963[7] = 0xC0), plus MP for Marle to cast with.
```

Above `static int g_battleObjSaved = 0;          // C0/0918 copied $0920..$1DFF to $7F:2000 at the entry (see the sta`:

```
// The battle tail: the C0/18B9 ack (TRB $17 bit 0 + TSB $18 bit 0) and the C0/0283 outcome dispatch on $7F01EC. It runs
// on the frame the battle ends: headless right after the synchronous CtBattleRun, interactive at the consumer call site
// the instant CtBattleTick reports the end (so the parked op 0xD8 sees the $0118 ack on its next VM visit with no VM
// tick between). `outcome` comes from the host's $7F01EC.
```

Above `static uint8_t g_battleEndFeet[0x1D2E - 0x1D0C];`:

```
// The fight's last feet, $1D0C-$1D2D as the module left them at the ack. The page is the field's again from C0/0905 on
// (the field's camera and collision cells live at $1D0A-$1D34 too), but what the screen shows after the ack (C0/02A0's
// defeat wait, the headless fight's post-resolve compositions) is the battle's last OAM, which the cartridge keeps
// uploading without recomputing it (C0/02A0 runs no draw pass). The port composes that picture from the battle's state,
// so it reads these feet. Valid from the ack to the next battle's entry.
```

Above `static void fieldEpilogueFrame(uint8_t* s, int X, const uint8_t* r) {`:

```
// C0/0837-086E (a surviving enemy) and C0/08CB-0902 (a PC), after the position: the field object takes the frame the
// battle last showed and goes back on the draw list.
//   LDA +4 / STA $0F01,Y        the record's pose -- $9907 as the battle's exit left it (CF/FC2D / CF/FC63)
//   (+0 << 4 | +2) -> $0A00,Y   the screen position; $0A80 picks the draw list's bucket
//   (+1 << 4 | +3) -> $0A80,Y
//   STZ $1601,Y                 the anim timer restarts
//   STY $6D / JSR C0/A9CD       LINK (the caller unlinked it with C0/A98A under the old $0A80)
//   BRL C0/CB0A                 the drain's twin: its gates, then CDC8 / D124 / DD28 rebuild the OAM records of this $0F01
//                               into $7F4BC0 + $1700,X and stamp $1B00,X = $80 (anim_drain_cad9.md; obj_load.c CtObjRebuildLive)
```

Above `for (int slot = 0; slot < 8; slot++) {                     // 1B3C6 CPX #0008`:

```
// ---- C1/B3BB: the end-of-battle staging teardown, unconditional (battle_end_teardown_survivor.md) ----
//   1B3BB TDC / TAX / TAY
//   1B3BE LDA $29C6,Y / AND #40 / STA $29C6,Y
//   1B3C6 TYA / CLC / ADC #000C / TAY / INX / CPX #0008 / BCC ->1B3BE
// Its four call sites (C1/813A defeat, C1/8176 victory, C1/821B and C1/83A3 flee) are every exit that hands control
// back to the field. Its twin C1/B3D2 (the `$2989` bit 5 scripted branch, reached only from C1/83B8) forces `| 0x40`
// instead. Bit 6 of $29C6 + 12*slot is set at staging by C0/05B2-05C2 (`LDA $1100,Y / CMP #06 / BNE / ... ORA #40`):
// the field object's move mode is 6. After this clear the byte is 0x40 for a mode-6 object and 0x00 for every other,
// and the field epilogue below keeps exactly the former.
```

Above `const int cont0304 = outcome == 0 || (outcome == 1 && (s[0x2A1F] & 0x20));`:

```
// ---- Module epilogue (battle_forest_return.md AD.5) ----
// On a victory return (outcome 0), the epilogue (C0/07C3, the ack frame): per bound enemy slot, the survivor byte
// ($7E29C6,X, masked above) either removes the field object ($1000,obj |= bit 7) or restores its field position from
// the staging ($29BF+X + the arena origin $F0/$F1). The slot -> object back-map is $01A3+slot (set at staging,
// C0/0557). Then each present PC seat's field position is re-derived from its staging tile ($29B0+5*seat, C0/08A0).
// The regroup (C0/0330 -> C0/5B1F) is fieldBattleResume's.
// EVERY outcome that reaches C0/0304 runs it: C0/0289-029E send `$7F01EC` = 0 there and = 1 (the party fell) too when
// `$2A1F` bit 5 says the fight is one the story loses (`BIT #20 / BNE ->0304`); C0/0313 `JSR C0/0715` is the tail's first
// call either way, and its own outcome test comes after the three (C0/072E). MEASURED, the rule's cartridge: Dalton's
// Golem on the Blackbird (playthrough leg 105 f43200): the Golem's object dead-marked and the party back on its battle
// cells in its last battle frames, where the port (the epilogue on a win only) kept the Golem and the field's poses.
```

Above `s[0x017B] = 0xA0; s[0x017C] = 0x08; s[0x017D] = 0x00; s[0x017E] = 0x09; s[0x017F] = 0x70; s[0x0180] = 0x07;`:

```
// C0/0304-0311 (`LDX #0900 / STX $7D`, `#0770 / $7F`, `#08A0 / $7B`): the draw pass's three stale marks set to their
// groups' ends, so the pass hides every entry the fight left in the OAM mirror; and C0/072B `JSR C0/B271`, the pass
// itself, after the two epilogues (C0/0715 = 0723 JSR C0/076B / 0726 JSR C0/0871 / 072B JSR C0/B271): the mirror is the
// field's again from the return's first frame, the objects on the frames the epilogue gave them. MEASURED on the rule's
// cartridge, the attract after its 07D fight (the oracle's f5087): the mirror's default group holds the field's Hench
// and party (tiles 40-4E, attribute 24); the port's still held the fight's own (tiles C0-CE, attribute 30) until its main
// loop's first pass. (THE RETURN'S DRAW PASS)
```

Above `printf("battle: GAME OVER (party defeated, $2A1F bit5 clear) -- C0/02A0 defeat sequence\n");`:

```
// Game over: the defeat path C0/02A0 (disasm/notes/battle_gameover_reboot.md). The ROM keeps ticking the world one
// frame at a time (JSR C0/00EB = JSR C0/881E + JSR C0/00DE) while waiting for any button edge on $00F6/$00F0; then
// it ramps the screen brightness down one step per frame (DEC $19 + JSR C0/881E + JSL FD/FFF7 + JSR C0/EC60; the
// player controller still runs); then C0/0B4E quiesces the PPU/IRQ, SP := $06FF, and BRL ->000E reboots into the
// reset-time init. Stages (a) and (b) are ported in the main loop below (goPhase); (c)'s gap is noted there.
```

Above `static int g_resumeRebuildLoc = -1;`:

```
// ---- C0/0304-038C: the field resume tail every continuing outcome reaches (after fieldBattleFinish) ----
// The dispatch C0/0289-0295: `$7F01EC` 0 -> BRL 0304; 1 -> 0298 `BIT #20` of $2A1F, SET -> BNE 0304 (the
// scripted-loss continue), clear -> the game over; 2 -> 02CD (vestigial, not modelled); >= 3 -> BRL 0304.
// The tail: 0313 C0/0715, A33B, 00EB, 29F7, 09DD, 00EB, 0A14, 56D4 (the script image re-decompressed), then
//   0330 JSR C0/595C       obj0's slot 1 to its terminator (CtSceneRunObj0Slot1)
//   0333 PHD / DP=$1D00 / JSR C0/A712 / PLD / JSR C0/00EB / JSL C0/2B78 / TSB $47#02
//   034B the regroup: C0/5B1F on each follower, or $011F = 1 directly (CtSceneBattleReturn)
// obj0's slot 1 re-applies the location's song, HIDE/SHOW and E4 copies over the rebuilt field. It is called after the
// host's C0/1BE6 sound chain so the mailbox keeps the cartridge's order.
// Under the rule the tail runs on the chain's own waits (`stage` = the C0/00EB the frame follows, battleReturnWait;
// -1 = the whole tail at once): 0 the ack's frame -- C0/0316 C0/A33B; 1 after C0/0319 -- C0/031C-0324 (C0/09DD); 2 after
// C0/0327 -- C0/032A-033F (C0/0A14, C0/56D4, C0/595C, C0/A712); 3 after C0/0340 -- C0/0343-0365/038C (the regroup); 4 after
// the gate's `BRL C0/00EB` -- C0/18C4 C0/28E1 (the doors).
// For stage -1 (a headless fight, which resolves inside one field frame) the tail's WRAM half (C0/A33B's cells and exit
// plane, C0/09DD / C0/0A14's assemblies, C0/A712's plane and bump, C0/18C4's doors) runs at the start of the next field
// frame (fieldResumeRebuildRun), after this frame's post-resolve test compositions (--battletest's CT_BATTLESHOT /
// pcblit / battlehud, which read the fight's staging from WRAM) and before the VM's first tick.
```

Above `int loc = (s[0x0100] | (s[0x0101] << 8)) & 0x1FF;`:

```
// The map in WRAM, built again (the fight used $7E:3000-$CFFF for its own). C0/0316 JSR C0/A33B: the cells (C0/A521)
// and the exit plane (C0/A66B; its masks `$1D1E/$1D1F` are the field page C0/0905 restored); C0/0324 JSR C0/09DD and
// C0/032A JSR C0/0A14: the two assemblies at $7E:B000 / $7E:C000; and C0/0333 JSR C0/A712: the treasure plane and the
// opened chests' bump. (A33B's header staging writes what the restored page already holds; its decompressed image at
// $7E:B500 is overwritten by C0/09DD's and C0/0A14's on the way, as on a load -- not kept.)
```

Above `typedef struct { CtScene* vm; CtBattleHost* h; int target, fired; const char* path;`:

```
// ---- CT_BATTLESHOT_AT=<frame> (battle_actionfx.md V2/V3) ----
// A --battletest fight (CT_BATTLE_MASHA/SCRIPT) runs the whole battle inside one CtBattleRun call, so the plain
// CT_BATTLESHOT captures only the post-resolve frame. This rides the host's per-module-frame h->frame callback to
// snapshot the combatant and action-feedback layers (no field BG) at a chosen liveHost.frames value, in the same
// [u32 w][u32 h][RGB] CT_BATTLESHOT format. Inert unless both CT_BATTLESHOT and CT_BATTLESHOT_AT (or _ON) are set.
```

Above `static int battleShotOnDue(BattleShotAtCtx* c) {`:

```
// CT_BATTLESHOT_ON=<event>[#N][+F]: take the shot F frames after the Nth occurrence of a named battleTrace event
// (default N=1, F=0) instead of at a fixed frame, so the shot follows the moment when a fight's timing moves.
//   CT_BATTLESHOT_ON=strike+18     18f after the first strike
//   CT_BATTLESHOT_ON=act-end#3     the third action's end
// The vocabulary is battleTrace's own: strike, act-end, death, enemy-arrive, enemy-think, victory, target-select,
// end-teardown, ... N counts occurrences, and battleTrace counts them itself (h->watchSeen): one frame may fire several
// events, so polling the last event once per frame would miss some.
```

Above `static int fieldEnemyList0617(CtScene* vm, uint8_t list[13]) {`:

```
// The $0117 transfer-request consumer, C0/1770-18D6, run once per frame right after the VM pass (the ROM polls it in
// the field main loop after C0/00BF). Op 0xD8 (ct_vm.c) sets bits 0 and 5: bit 5 = the screen-effect / battle-intro
// pulse, bit 0 = the battle handoff (C0/024C staging -> JSL C1/0000 -> ack + C0/0283 outcome dispatch). Inert unless
// the VM set $0117.
// `interactive` = drive the battle one frame per outer-loop iteration (CtBattleBegin here; the main loop runs
// CtBattleTick + fieldBattleFinish, field frozen). Headless (0) = the synchronous CtBattleRun + fieldBattleFinish. On
// interactive entry *entered is set to 1.
// C0/0617 (C0/024C's first call): the eligible-enemy list at $019D. Returns its length; `list` takes it (12 at most).
```

Above `if (CtSceneXferFrame(vm) != CT_XF_NORMAL || (s[0x117] & 0xC0)) return;`:

```
// C0/1770-188B's bit-5 half (the align loop, C0/1790's AF4E, the style branch) is the VM's own machine (ct_vm.c, the
// $0117 bit-5 service at the top of CtSceneTick), shared with op 0xE5. What is left here is C0/188C: bit 0 is reached
// only by a dispatch that finds bit 5 clear, i.e. at the start of a normal frame -- not the frame after op D8 (C0/1770
// takes bit 5 first), not the frame the style branch returns into (C0/00A7 on, no C0/0C76), and never behind bit 7 or
// bit 6 (0C8F / 0CC7 dispatch first). This consumer runs at the end of a frame, so it asks what the next frame is.
```

Above `{ int nsol = 0;`:

```
// The collision-plane windows (battle_ai_interp.md sec. 9, C0/03A4-0407): the field transfer copies the 16x16 camera
// window of the field's collision planes into $2A23 ($7E7000 plane) and $2B23 ($7E7040, the mover-solid plane); the
// battle boot merges them into the arena grid $7BFD (bit 7 of $2B23 >> 1 = the grid's solid bit 6; $7E7000's bit 7
// walls become 0x80 cells). C0/039B-03A2 / C0/03A4-03AB: the window's origin is `($1D0A >> 1) & $1D1E` /
// `($1D0E >> 1) & $1D1F` (8-bit), and C0/03AD-03D7 / C0/03DB-0407 copy 16 rows of 16 bytes with MVN from $7E:7000 /
// $7E:7040 + (row << 8 | col), the row stepping +$100: the planes as the load and the scripted copies left them.
// (C0/0409, the same routine's tail -- the base palette page onto the live page -- is on the module's tick 1, where the
//  cartridge's staging iteration is: battle.c CtBattleTick.)
```

Above `if (CtSceneFrameLegsOn()) CtAnimUploadFlush(s, NULL);`:

```
// ---- C0/0268 JSR C0/0918: `LDX #0920 / LDY #2000 / LDA #14DF / MVN $7F,$00` saves the whole object page
// $0920..$1DFF (14E0 bytes) to $7F:2000 before the module runs, and C0/0283's `JSR C0/0905` (the reverse MVN) puts it
// back on the return. The battle clobbers that page (C1/CE04 clears $1580 for its item list, battleItemBuildList).
// The copy overwrites the script image, which C0/0304's C0/56D4 writes back (fieldBattleResume, CtSceneScriptImage).
// The battle's NMI reads the copy at $7F:2000: D1/E7E3 `JSL CD/0C89` -> C0/0002 -> C0/2C41 (battle.c
// battleFieldScrollTick) keeps the field's layer scroll running under the fight from the copied $1D35/$1D37-$1D40/
// $1D8B-$1D92.
// ...and before it, C0/038F's C0/EC60 frame waits (not ported above): the field NMI they wait on ships the OBJ upload
// queue the last drain filled (C0/EB8C JSR C0/B1B2, `B201 STZ $A0`), so the page C0/0918 saves holds `$09A0 = 0` and
// C0/0905 puts back no stale upload on the return. MEASURED (the attract's 087 fight, cartridge f7201-f7202): the drain
// appends `[0200<-7F:3800 | 0300<-7F:3900]`, the NMI's B203 zeroes the queue, then C0/0927's MVN saves `$7F:2080 = 00`;
// the port saved 01 and its return uploaded the pre-fight pose over the fight's last one (Lucca, 11 frames, 575 px).
```

Above `memset(h, 0, sizeof *h);`:

```
// ---- JSL C1/0000 (C0/18A7): the battle module ----
// The module starts from its own init on every fight (its work state cleared -- CtBattleBegin's clears stand in for
// the parts of that init the WRAM staging lacks); the host is the port's half of that per-fight state, so it starts
// fresh here too. Kept from one fight to the next, the Dragon Tank's script interpreter ($asc*, anim*, the pending
// targets) froze the next fight of the same process (Lab 16: no command window after the first, leg 38 played from
// leg 35) while a fresh process won it. (The main loop sets the frame's pad and the boot's post after this call.)
```

Above `typedef struct {`:

```
// ---- X-menu resume snapshot (--menutest): everything the menu must not perturb ----
// menu_entry.md sec. 4: after B the field resumes with the 3 PC positions and the camera restored and the NPC/event-VM
// state kept live. The engine freezes the whole field across the menu (the ROM's entry fade C0/193E and resume fade
// C0/2824 are synchronous EC60 loops; the field main loop does not run), so the state at the press must equal the
// state at the resume: player, camera, every actor's position/facing, every VM IP, party.
```

Above `static int fieldWipeWindow(const uint8_t* wram, const uint8_t* tab, int setA, int line, int* l, int* r) {`:

```
// ---- the window wipe's per-line window 2 (field_window_wipe.md sec. 5) ---------------------------------------------------
// The edge HDMA channel 7 hands line `line` (1..224) while a wipe's shadows are armed, from the host's 128 KB WRAM:
// FD/C477 builds the channel's table as `E4 <T> F0 <T+64> 00` (indirect repeat, 100 lines then 112, then the channel ends
// and the register keeps its last value) with T = $7F:17C8 when `$0351` bit 0 is clear, $7F:18A8 when set; the data bytes
// are what C3/01E4 wrote. Returns the window's [l, r] on that line and 1, or 0 when nothing is masked: TMW ($7F:1522)
// clear, or no wipe ($0350 = 0).
```

Above `if (!wram || !(CtVmHdmaAhead(wram, 0x1522) & 0x17)) return 0;   // (TMW as this picture's lines read it: ct_vm`:

```
// The mask outlives the wipe. The window registers keep the last value HDMA channel 7 gave them when the channel stops,
// and TMW ($7F:1522) decides whether the layers are windowed at all. The opening wipes tear it down themselves
// (`C0/406C` (op 92) / `C0/40FE` (93): `STZ $39`, `$7F1522 = $7F1523 = 0`, `$0BD9/DA/DB/DD = 0`; C0/2307 does the same
// from C0/22D8's else arm, only for `$013C < 2`). The closing ones (94/95, `$013C` 3 and 2) do not: their completion
// writes `$19 = 0` and `$0139 = 0` and leaves TMW at $17 with the edge fully closed, so the screen stays black after
// the curtain shuts.
```

Above `const uint8_t* t = tab + 0x10000 + (setA ? 0x18A8 : 0x17C8);`:

```
// Which table the channel reads this frame. The NMI before the frame's call (FD/C1EE) programmed the set $0153 bit 0
// named then (clear -> set A $11E1, set -> set B $1499), and C2C1 flipped the bit after building; read here after this
// frame's C0/00C7 (ct_vm_tick.c CtSceneTick), the bit is flipped once more, so bit set -> set A. The sets' pointers never
// move (`$7F:11E1 = E4 A8 18 F0 0C 19`: $18A8, then $190C; `$7F:1499 = E4 C8 17 F0 2C 18`: $17C8, then $182C), while
// the calls write their window into $17C8 (odd $0351) and $18A8 (even) and $0153 flips every frame, so the channel
// shows each call's table one frame later, a new step every frame.
```

Above `static uint8_t g_wipeNext[0x20000];`:

```
// What the frame after this one's NMI shows: the picture the port presents for this frame (the field's logic frame P is
// the cartridge's picture P+2). That NMI programs channel 7 with the set $0153 names now (C2C1 flipped it this frame:
// clear -> set A, data $18A8; set -> set B, $17C8), and the channel reads the set's data live while the next iteration
// runs. C0/00B1's C0/22D8 call is at its head, before the lines are drawn, so the data is the buffer after the next call
// (which writes $17C8 on an odd $0351, $18A8 on an even one). The shadows the gates read (TMW, $0BD9, the fixed edges)
// are the ones that NMI uploads: this frame's. field_window_wipe.md; gate_warp_fd_family.md sec. 10.
```

Above `static const struct { int dbf, dc0; unsigned cur; } kCase[] = {`:

```
// --techtest: print C2/8ECC's amount for a fixed sweep of ($0DBF, $0DC0, $7E:0D00). The regression check
// holds the expected numbers, taken from the cartridge (`--callrom C2/8ECC`, menu2_tech_effect.md AV.1).
// Cases: the ordinary Aura shape, two cursors 1 apart (the six rolls are consumed in reverse, so a cursor
// step shifts the window), the 99-magic ceiling, and cursors 0xFB..0xFF, where the ROM's unmasked index
// reads past the 256-byte table.
```

Above `int files = 0, sheets = 0, okSheets = 0, badBytes = 0;`:

```
// --equiptest <wram> [<wram2> ...]: compare the equip recompute with the ROM's output. Each argument is a
// 128 KB oracle WRAM image, so every char sheet holds the derived block C2/916E/C2/9137 wrote at +0x36..+0x40;
// the port recomputes it from the same sheet. That covers the four equipment passes, the $7B00 bonus sets
// (walked from bit 7), the per-k caps (indexed by k, not by stat offset), the per-class attack divide,
// Def = Stamina + armour, the accessory max-HP scaling and the Third Eye evade doubling.
```

Above `int vehicleFrameBase = 0;`:

```
// ---- `--scene 433` from cold: the attract as the power-on reaches it ----
// A cold `--scene` start (no seed, snapshot, placement or test harness) into the attract (loc 1B1) plays the
// power-on that enters it: a blank cart's reset (C0/000E) with its driver upload, scene 0's boot script (whose
// 0x001B arm, glb[0x60] == 0, routes there) and 1B1's load with its sound posts (C0/1B73 / C0/1B8B), so the SPC
// driver's phase is the cartridge's. Frames are numbered from the title's first tick: the 91 before it (reset,
// scene 0, 1B1's load, the title's opening) are -91..-1. The cart is blank (as CT_SRAM_FRESH), whatever ct.srm holds.
```

Above `if (bootNatural) {`:

```
// ---- --boot: the game's own cold entry (disasm/notes/boot_loader.md sec. 1) ----
// After the sound driver is up, the reset (C0/000E) runs C0/0057 `LDA #09 / JSL $C2:8004`, the SRAM scan C2/8D6A
// (FF/F9C4 over slots 0..2): a valid slot -> the light wipe C2/95BB and $7F0061 = 2, none -> the new-game wipe
// C2/956E and $7F0061 = 0. $0100 is zero on a cold cart, so scene 0's boot script runs and routes on those values.
// `--newgame` pre-answers it with glb[0x61] = 1.
```

Above `{ const char* rw = getenv("CT_BATTLE_RENDERWRAM");`:

```
// ---- CT_BATTLE_RENDERWRAM=<128KB wram>: render the three-PC battle surface (idle stances, active-PC bracket,
// HUD strip) from a mid-battle WRAM seed, print a signature line and dump the frame. Mid-command captures
// (battle_3pc_lucca_frog.md sec. 7) have no D8 to re-fire for --battletest, so they render here through the same
// battleStanceRender / battleBracketRender / CtBattleHudRender the interactive compose calls, with the seed's
// WRAM and a synthetic host (frames past every render gate). Env: CT_BATTLEHUD_PHASE overrides the phase;
// CT_BATTLE_RENDER_SETACT=<seat> patches $95D5/$95DC/$A6D9 to make that seat active and queued (in play,
// battle.c's L/R cycle reaches that state); CT_BATTLE_RENDEROUT=<raw> dumps the [u32 w][u32 h][RGB] frame.
```

Above `if (getenv("CT_BATTLE_IDLETRACE")) {`:

```
// CT_BATTLE_IDLETRACE: before the render, run the idle-tick cursor walk (battle.c battleIdleWalk) from the
// seed's own walk state ($A4, $9694, $969C, $9907, $9925, the $97D9/$9799 rows, $974A/$5E0D, $96DE/$96E9)
// for CT_BATTLE_IDLESWEEP frames (default 682); CT_BATTLE_WALKTRACE prints every commit/tick/defer. The seed
// is the oracle's f0, so the output compares line by line with the oracle's $9907/$969C/$9694 diff on the
// same capture, up to the first mover-driven facing change (this host runs no mover). The phase is the
// seed's $E5 (1 = the CPU in the idle tick's first wait, 0 = its second).
```

## src/app/field.c (rc_field_3.py)

Above `for (int slot = 0; slot < 8; slot++) {`:

```
// Enemy staging (battle_3pc_lucca_frog.md sec. 3): dump each staged slot's record ($29BF + 12*slot: rel, prio,
// id) and its id-indexed ROM facts (CC/4700 stats and HP, CC/5E00 reward, CC/8B08 AI, CC/6500 name, E4/F600
// anim set). The enemy pose staging is ROM-derived (battle_pose_staging.md, CtBattleEnemyPoseStage/IdleRest;
// check field-battle-enemy-stage-idle): $9907 can hold the built cache mid-action, while the pose script $97D9
// carries the idle. The enemy pose is not drawn into this frame. Anim-set byte +4 = the stand/dissolve class
// (0x00 = wild -> dissolve; fieldBattleFinish gates on it). AI first bytes = the FD/BA4A melee template.
```

Above `{ uint8_t* w0 = CtWramSys(fieldWram());`:

```
// Seed $0100..$0104 for a debug entry. In the ROM only the location-change commit C0/0C9D-0CBE
// (CtWramCommitLocation) writes these five bytes, so in play they name the running location. A cold `--scene N`
// (or --battletest/--menutest) start skips the commit and would leave them zero, yet they are record 3 of a save
// (boot_loader.md S6), so a save taken then would load into scene 0. This writes what the commit would: the
// location asked for and the lead's spawn tile. A real transition overwrites them.
```

Above `if (f.sd && fieldTileAnimSeedShown(f.sd, CtSceneMem7E(f.vm))) {`:

```
// The arena is the field's BG as the IRQ last left it: a battle keeps the tile machine's records, its step tables
// and the $7F:6000 characters (gato_t0: loc 006, acc FA00, $7F:6000-7FFF equal to the fair's), so what each
// animated record shows is read from them as for a --loadwram seed. (The map at $7E:3000 is not taken: nothing
// has checked it survives a battle.)
```

Above `int arrTX = (int)px / 16, arrTY = (int)py / 16;`:

```
// The ROM's order (objpal_allocator.md sec 8): the scene load (C0/56B0) places every object through its
// script-init runner C0/5709, and only then does the location entry (C0/286C) set the camera (0A50 -> 74A6 ->
// 7506/7553) and sweep the palette slots (2881 -> C0/B0E6). Script-placed objects are positioned when
// CtSceneCreate returns, but the lead is not, so it is placed here first, as C0/5709 does...
// ...unless the lead's own fn0 placed it after that arm: C0/42B8 writes the arrival into $1800/$1880 when the
// load op runs, and a later `8B`/`8D` in the same fn0 writes over it (ct_vm.c pcLeadInitArm). The camera
// below still takes the arrival tile (C0/7553 reads $0103); only the lead moves.
```

Above `if (getenv("CT_DUMPOBJROW") && f.vm && !getenv("CT_DUMPOBJROW_AT")) fieldDumpObjRow(f.vm, atoi(getenv("CT_DUMP`:

```
// CT_DUMPOBJROW: the object row for oracle fresh-load comparison, sampled after the location entry: the palette
// slots are claimed at C0/2881, not by the scene load (C0/56B0 runs C0/7155 and the placement runner C0/5709 but
// not the sweep). A settled loc 6 reads $0B80 = 80 10 80 80 80 02 04 80 with GATO's $0F81 = 0x02.
// CT_DUMPOBJROW_AT=<frame>: print the row at that field frame instead, for ops that run later (scene 5's fair
// racers set their solidity with op 0x84, C0/4867 `STA $1B01,X`, in a runtime function).
```

Above `if (getenv("CT_OWBOOTSTRAP") && haveWorld) {`:

```
// headless verify: CT_OWBOAT_SHOT=<out.raw> -> enter the overworld next to the coastal boat,
// run the ambient VM a couple of seconds, and write the composed 256x224 view (the boat renders and
// bobs). Player is placed offset from the boat so it doesn't sit on top of it.
// CT_OWBOOTSTRAP=<world>: diagnostic for sequence_table.md 9.4. On an overworld entry the ROM spawns one object
// (class $0F63, script $7F:0400; `--monitor 7E0C37:3 --writer` shows C2/04F7 install pointer $0400 first) and
// that script's op $09s spawn the rest (`09 DB 04 7F / 09 00 05 7F / 09 C3 04 7F` at the head of the blob). This
// runs the bootstrap on the port's VM and compares what it builds with the capture.
```

Above `#define OWBOOT_CYCLE(c) ((c) == 0x1DD4 || (c) == 0x1E38)`:

```
// Compared with the oracle: objSnap is the capture the world asset was packed from (`ct.exe --owforce` +
// `--peek`), so its class per slot is what the cartridge built for the same entry. The bootstrap slot $0C30 is
// skipped: in the capture it already holds what the bootstrap object turned into.
// The palette-row classes $1DD4 (alive two frames in eight or ten, op 0x04 in a looping script) and $1E38
// (thirty-two steps) depend on where in their cycle the capture was taken, so they print as `cycle` and stay
// out of the counts and the set; CT_OWPALTRACE checks them against the oracle.
```

Above `int wramSeeded = (loadWramPath || btWram || loadStatePath) ? 1 : 0;`:

```
// CT_AUDIO_FORCE=1 brings audio up even under --selftest (headless checks are silent by default so CI never depends
// on a sound device), so a check can exercise the audio path across a scene change.
// Under the rule (CtAudioRuleOn: CT_ORACLE_NMION_HOLD=1 + CT_ORACLE_IFAST=1, CLAUDE.md "The SPC under the rule") the
// SPC is part of the game's timing (every `JSL C7/0004` costs the frames its SPC needs), so it runs headless too: no
// device means no output, not no SPC (`ruleSpc` below). A run that starts from a WRAM image (--loadwram,
// --battletest, --menutest, --loadstate) carries no SPC, and a cold port driver does not stand for the cartridge's
// (the driver's state at a post is part of its price; oracle_logical_frames.md, the boot's song upload in a WRAM
// run). Such a run brings its SPC up only when the lockstep oracle (CT_FIELDLOCK) hands it the state's SPC, DSP and
// ARAM (CtAudioSeedFromApu, as --vmdiff does, keeping the image's driver page), or when the harness names the state
// the image came from (CT_AUDIO_SEEDSTATE, fieldSeedStateLoad); otherwise it stays silent.
```

Above `int owMainStall = 0, owExit3Pend = 0;`:

```
// The world's MAIN LOOP inside C2/0462's `JSL C7/0004` (a song the request queue uploads): the NMIs go on -- the object
// pass, the lead -- but nothing of the main loop does: `$1BEC` stands at FF (C2/045D), so C2/2ED9 refuses every request
// (C2/2EDE BMI), and a `$027C` = 3 the pass sets (C2/35E5) is taken up, with its fade object and its eighteen NMIs, only
// when the JSL returns. MEASURED, the rule's cartridge, playthrough leg 72 (1F0, the walk into loc 024): `10 3C` posted
// on f577 and `$1E00` cleared on f599; the script's next request `81 00 FF FF` staged on f600 (C2/2EEE) and never
// posted; the exit's `82` / `83` on f618 = f600 + 18. The port posted `81 00` on f578 and left on f603.
```

Above `int battlePhase = 0; CtBattleHost liveHost; memset(&liveHost, 0, sizeof liveHost);`:

```
// ---- Battle phase (op-0xD8 handoff -> JSL C1/0000) ----
// While battlePhase != 0 the field is frozen: the per-frame field pipeline is skipped (player input, CtSceneTick,
// CtMenuClockTick, camera/scroll, door/exit, the X-menu check). Unlike the menu, compose/present still runs every
// frame over the frozen field, because the ROM battle plays on the live field map. The battle advances one
// CtBattleTick per frame at the consumer call site; on the end frame fieldBattleFinish runs there (ack + C0/0283),
// so the parked op 0xD8 sees $0118 with no VM tick in between. Closing the window (SDL_QUIT) during a battle just
// quits (no ack/outcome); F8 = the ROM's controller-2 debug instant end (C1/8357).
```

Above `int menuPhase = 0, menuT = 0, prevXBtn = 0, prevBBtn = 0;`:

```
// ---- X-button menu (C0/1920 X edge -> C0/192F gates -> JSL C2/8000 A=1 at C0/1960; exit C2/82B4 RTL -> resume
// C0/1964-1984) ----
// menuPhase: 0 off; 1 = entry fade (15 frames, C0/1949 DEC $19 1/frame: the ROM fades the music $0119 while the
// screen hard-cuts at force-blank; the same 15-step ramp drives the screen brightness here, as op 0xF0's fade);
// 2 = the menu screen (the module owns the frame); 3 = resume fade-in (C0/2824, 15 frames). During phases 1 and
// 3 the field is frozen (both ROM fades are synchronous EC60 loops), so the frozen pre-menu frame (menuFb) is
// re-presented under the ramp.
```

Above `int menuShellF = 0, menuShellP = 0, menuBri = 15, menuBriPic = 15, menuReloadW = 0, menuReloadT = 0;`:

```
// The menu shell's clock (disasm/notes/menu_shell_timing.md). menuShellF counts the frames since the switch C
// (C0/1960 / C0/0D18 / C2/2552 `JSL $C2:8000`, the black frame the caller's fade ends on): C..C+15 are the init chain
// with the NMI off (black, no clock, no input -- C2/800E..808C, C2/940D's VRAM clear is the bulk), S0 = C+16 is the
// first scheduler scan (substate 0 builds the screen), P = S0 + the screen's own yields is where C2/83B2 spawns the
// fade-in, the screen's input handler first runs at P+1, and $0D10 climbs 2,4..14,15 over P+2..P+9 (C2/83D0). The
// close is phases 4 (C2/83CA's fade-out over the frozen image, -2 a frame, RTL the frame after it reaches 0) and 5
// (the field's reload, C0/01A5 .. C0/286C, black). menuBri = $0D10; the picture shows the previous frame's value
// (the NMI writes it to INIDISP at the start of the next frame, C2/8455), menuBriPic.
```

Above `static const struct { uint16_t at, len; } kOwStash[6] = {`:

```
// The caller's RAM, put aside for the menu and put back after it. The menu program owns WRAM while it runs (its init
// fills $0C00-1DFF / $2E00-FFFF / $0000-00FF, its screens keep their variables in $0Dxx, $10xx, $18xx ...), so both
// callers save their own first and restore it on the way back:
//   the field  C0/011B (C0/195B / C0/0CEA) `$7E:0920-1DFF -> $7F:2000` (0x14E0 bytes), C0/01A5 -> C0/0905 the reverse,
//              before the reload's legs and the party reconcile C0/1A03;
//   the overworld C2/2E23 six blocks -- $0000-00EF, $0700-1DFF, $B000-B507, $4000-6FFF, $7200-7DFF, $7E00-85FF --
//              and C2/2E72 the reverse, right after the RTL.
// The copies live here, not at the ROM's $7F addresses: the field's $7F:2000 is its event script, which the cartridge
// decompresses again on the way back (C0/56D4) and this port keeps live.
```

Above `int menuClockKept = 0;`:

```
// 1 = this frame's handler reaches no C2/F28D (the clock into the tilemap, $7E:3390): the TIME cells on screen are the
// last build's. C2/F28D has four callers in bank C2 (9A3A, A0B7, A238, D3AA): the ribbon's Equip hover runs 9A3A only
// on a frame with no A (9A26 BMI), no B (9A28 BVS) and no move (9A2F BNE); the member select reaches C2/A22F (A238)
// only through C2/9D17-9D58, i.e. not on its A / Right frame (9C4C), its B frame (9C6D JMP C2/9A98, whose C2/9B71
// rebuild is C2/A101) or inside C2/9DAF's loop; the screen's build frame C2/9C31 -> C2/A11A runs none.
```

Above `static uint8_t menuSaveShowSram[0x2000];`:

```
// C2/CF37 = the write, `JSR C2/821E` (a frame), C2/D19F, `JMP C2/821E` (another); then C2/CF21 queues the rows' BG2 /
// BG3 uploads and C2/D32C redraws the summary panel (a frame later on screen). So after a save the screen shows the
// old rows for two more frames and the old panel for three, and a Yes keeps the prompt up through the two yields
// (C2/CF7B -> C2/CF37, then C2/D4D5).
```

Above `#define CT_LOAD_FRAME_CYCLES 346888`:

```
// scene-transition fade (SNES INIDISP model, like op 0xF0): 0 = none, 1 = fading out, 2 = fading in,
// 3 = the load's own black window (see loadHold); fadeBri 0..15 scales the final frame. A door captures its
// destination, fades to black, swaps the scene at brightness 0, then fades back in. FADE_STEP = brightness
// levels per frame (1 -> ~15 frames each way).
// A frame of the load hands the CPU 357368 - 10480 (DRAM refresh) master cycles, as the oracle's buckets
// show over a load window (nmi=0, hdma=0, main=346894).
```

Above `int loadRamp = 0;`:

```
// Whose fade-in `fade == 2` is. C0/2848's ramp belongs to the location load and is clocked by the ROM's $0119;
// the naming screen and the ATB selector also fade the field back in when they close, through a different routine
// with no $0119 ramp behind it (mid-game $0119 is already $0F, so reading it would leave the screen black).
// (The brightness is this frame's $0119, as the sprites and the palette are: the NMI after the frame uploads
// INIDISP, OAM and CGRAM together. The wipe's first frame also takes the window the next C0/22D8 call writes,
// which the channel reads live: fieldWipeMask.)
```

Above `{ const char* sl = getenv("CT_SEED_LOADFADE");`:

```
// A WRAM seed taken INSIDE that ramp (`--loadwram` of a cartridge state whose CPU stands in the loop C0/284D-2864,
// `$0119` between 01 and 0E): no byte of WRAM says so -- the loop is the program counter -- so the harness that made
// the seed says it, CT_SEED_LOADFADE=1 (tools/playthrough.py asks the cartridge: the state's first frame writes
// `$0119` at C0:284F). The ramp goes on from the seed's `$0119`: one INC a frame, the input dead, the scheduler
// under C0/00BF, the main loop back on the frame after the $0F iteration. Without it the port's main loop ran from
// the seed's first frame at the seed's brightness (playthrough legs 119 and 121: eleven frames ahead, the screen at
// 4/15 until the next load).
```

Above `uint8_t nmCt[6] = {0};`:

```
// nmCt = the ROM's working buffer $0F00..$0F05 in its own encoding: prefilled by a 6-byte MVN of the character's
// name record (C2/E489-E49A); a typed key stores the raw grid byte (C2/E33D), a backspace the sentinel $FF
// (C2/E302). The commit's trim and the duplicate validator read this, not the ASCII display copy: they compare CT
// glyph codes with the $7E:2C23 records, and the trim treats $FF (erased) and $EF (a typed space) differently.
```

Above `if (loadWramPath && g_owObjFromCapture && haveWorld && f.vm) {`:

```
// ---- A world-map capture as the start: `--loadwram` of a state whose $0100 is a world (>= 0x1F0) ----
// The capture is the world in progress: its party at $0283/$0285, its camera ($20 / $26 = the position less
// (128,112), CtWorldEnter's entry law), its object blocks, its direct page, its song on the seeded SPC. The world
// loads (worldInit: maps, chars, tables), the loader's placement runs on the capture's position (worldEnterAt, for
// the host's C-side mirrors: mover, camera, streaming, sprites in VRAM) without the entry's song post, and the
// capture's WRAM goes back over what the placement rebuilt. No fade: the capture's screen is lit. Harness only.
```

Above `g_owObjFromCapture = 0;`:

```
// The capture's objects are its entry's only. Its world runs the cartridge's own object blocks (the scripts that
// raise $027C and light $1C/$1D, which the blob snapshot's bridges stand in for in owBootstrapObjects' callers),
// and every later world entry is the ROM's (C2/2C1D's clear and the bootstrap script). Note: left set, the bridges
// would hold $1C/$1D lit under the exit's fade-out object, which then never reaches C2/2103 (`STZ $1BF6`), and the
// next world's fade-in dies on the bit (C2/2116).
```

Above `{ static int mt = -1; if (mt < 0) { const char* e = getenv("CT_MAILTRACE"); mt = (e && *e) ? 1 : 0; }`:

```
// The mailbox is serviced unconditionally, scene or no scene: $7E belongs to the host for the whole run
// (fieldWram), as it belongs to the CPU in the ROM, where a location change never wipes the page
// (wram_lifetime.md 1-2). The overworld's own song change (C2/2F25 -> $02AE, C2/3009's region compare) is
// world.c's (overworld_music.md).
// CT_MAILTRACE: the mailbox at the moment it is serviced (the other half of the world.c/worldEnterSong
// traces). A staged command that never appears here was overwritten between staging and the service.
```

Above `if (!gwN && !menuPhase)`:

```
// C2/0454: the overworld post is gated on $1BEC:
//     20458: LDA $1BEC / BEQ ->20469     nothing pending -> do not post
//     2045D: LDA #FF / STA $1BEC         mark "being posted"
//     20462: JSL C7/0004                 the post
//     20466: STZ $1BEC                   clear the pending flag
// CtWorldSoundRequest (C2/2ED9) sets $1BEC = 1. Off the overworld there is no such queue (the field VM's ops and
// the scene-load staging each do their own JSL; this per-frame call is the catch-all), so the gate applies only
// while inWorld.
// Not while a stage program owns the SPC (gwN, the gate warp): as in the ROM, no field code runs to post.
// Nor while the menu program runs (menuPhase: the shell, its screens, the shop, the naming, the loader, their
// fades; C0/0CEA's `JSL $C2:8000` holds the field main loop). Its posts are inline (C2/EB03 ships with its own
// `JSL C7/0004`, C2/EB1A) and its NMI only drains the throttle (C2/845E DEC $0D76); nothing services the mailbox
// once a frame, so a throttled post (C2/EB0E BNE) leaves `18 <id>` staged in $1E00/$1E01 and ships nothing (a
// shop trade's tail blip `18 00` stays unconsumed and the trade's sample keys twice).
```

Above `{ static long paceTicks = 0, paceQueued = 0, paceSkipped = 0, paceMaxQ = 0, paceIrregular = 0;`:

```
// ---- how many SPC frames this pass runs ----
// Note: a host mechanism, not a ROM one (the host clock at the top of the file). The SPC runs one frame per
// engine frame, as on the console and in the LakeSnes reference (playAudio after each snes_runFrame). On a paced
// host hostPace paces the engine's frames to real time and pays late passes back, so the picture and the song
// are one counter and cannot drift apart, whatever the refresh rate. An unpaced run (CT_NOPACE, --selftest with
// CT_AUDIO_FORCE) runs the same, so nothing depends on the machine's speed. The level gate below bounds the
// queue. (Which posts are priced is separate: a paced host, the rule's audio or CT_AUDIO_LOCKSTEP --
// fieldBattleSndPost.)
```

Above `{ static int owed = 0;`:

```
// The load's sound posts come before this frame's SPC (field_load_cost.md sec. 11). The cartridge's load (NMI
// off, phase 0) reaches C0/1B73's `JSL C7/0004` (the $81, then C0/1B8B's $10) about 8,800 master cycles past
// the vblank after its commit, and the driver answers by where it stands in its own loop. So the iteration that
// loads a location runs its slice after the load: the posts start where the cartridge's do (CtAudioAdvance, the
// CPU work before the JSL) and the slice is owed to the next iteration. A change C0/0C9A commits ($0117 bit 7)
// leads by LOAD_SPC_LEAD from the vblank; a load from the world (pendKind 3: C2's $82/$83, owExitSoundPosts,
// then C0:0000, whose load reaches C0/1B73 3,868 master cycles past the $83's RTL) and ops DF / E1's reboot
// (REBOOT_SPC_LEAD) the same. C3's `JML C0:0000` and a world-to-world exit (pendKind 2) are not measured and
// keep the plain order.
```

Above `{ static int paceAt = -2, paceDone = 0, paceWarm = 0;`:

```
// CT_AUDIO_PACE=<iterations>: the pacing signature over the window from pass 60 (past the boot's loads) to
// <iterations>. A crackle or a song that ends early is clock drift, measurable in one run:
//   frames    engine frames in the window, against expect = the 1/60 s of wall clock that passed (less any
//             stall hostPace dropped, reported as `reanchors`/`droppedMs`);
//   ticks     SPC frames in the window, which must equal frames, and `irregular` the passes that ran other
//             than one.
// verdict=OK iff |frames - expect| < 2, ticks == frames and irregular == 0.
```

Above `int romFade = 0;`:

```
// ---- Scene-transition fade machine (runs in both field and overworld modes) ----
// A door/entry captures its destination (pendKind) and sets fade=1. Here the frame brightness ramps out, the
// transition runs at black, then the brightness ramps in. fadeBri is MIN'd with the scene brightness at render so
// the two fades never compound. Input is frozen while fade != 0.
// One clock: $0119 is the ROM's INIDISP brightness shadow (C0/EC55 `LDA $0119 / BNE +2 / LDA #$80 / STA $2100`:
// 0x0F is full brightness, 0 forces blank), and the pending-change drain (C0/0C91-0C9A, in CtSceneTick) fades it
// one step per frame and commits at 0. The fade and the commit are one counter, so while a change is latched the
// host reads the ROM's instead of running its own. Gated !inWorld: the latch is never cleared (nor in the ROM)
// and CtSceneTick does not run on the overworld.
```

Above `{ uint8_t* rl2 = CtWramSys(fieldWram());`:

```
// Apply the ROM's pending location change (C0/0C9A's commit). This block is C0/0C76's head for the change: the
// frame on which it reads $0119 = 0 is the iteration whose `0C91 LDA $19 / BEQ ->0C9A` commits (the drain's DECs
// ran in the ticks before, from the frame after the stage). It commits once, through the VM's C0/0C9A
// (CtSceneExitCommit); the frame's tick then returns at once, as the ROM's main loop is left (a second commit's
// `$0105 = $0100` would file the destination as the place the party came from). The load follows on the next
// frame (see the load's price below).
// Guarded on the staged change not having landed ($0100 != $0112), and not when the transition leaves the
// overworld: the world exit is C2/1100, which writes $0100-$0104 and the return $0105-$0108 itself and reboots
// into the field, so the latch here is the stale one from the hop into the world (the ROM never clears $0117).
```

Above `if (f.vm) { int L = CtScenePlayerObj(f.vm);`:

```
// The lead starts where its fn0 last wrote $1800/$1880: C0/42B8's arrival, or a later `8B`/`8D` in the same
// fn0 (ct_vm.c pcLeadInitArm). The plane and $1D34 above stay the arrival tile's (C0/9DDE reads $0102/$0103).
// When the fn0 did not place it, the arrival is its position: C0/42B8 stores it into $1800/$1880 as the load
// op runs (pcLeadInitArm leaves that write to the host), as the fresh-entry path above does with
// `CtSceneSetActorPosF` (C0/5709). In a cutscene no explore-mode sync would place it.
```

Above `entrySweepPend = f.vm != NULL;`:

```
// ...and C0/2881 -> C0/B0E6, the entry's sweep: every location load runs C0/286C, so the objects in the
// window are latched ($0F00,X = 80, C0:B175) before any script's first visit; an object that dies on its
// first visit then gets C0/A910's falling edge and its box is cancelled. It runs where C0/286C does, C0/2848's
// first JSR, on the first frame of the entry ramp (fade 2, the first scheduler pass): the port builds the
// location at the commit and holds the black after it.
```

Above `#define CT_OW_LOAD_REST  3087224L   /* 8.90 load frames, measured on world 0 */`:

```
// Arrive only once a destination has been captured: the commit lands at black and the destination is known only
// after the poll further down, so this block re-enters next frame (fadeBri stays 0) and loads then.
// Arrived -> the load's own fade-in. This frame is C0/2848's entry frame (`JSR C0/286C`, one pipeline frame at
// brightness 0 with no C0/00BF in it), so the ramp's first INC lands on the next frame and this one runs no VM
// tick (loadFadeEntry).
// The load costs time. C0/000E's load runs force-blanked with nothing else (no main loop, no scheduler, nmi=0
// hdma=0), so a frame of it gives the CPU 357368 - 10480 (DRAM refresh) = 346888 cycles. The port loads at once
// and owes those frames back, priced from the ROM's work for this location (disasm/notes/field_load_cost.md;
// sec. 7 names what is not charged). The overworld loader (bank C2, 24 `JSL C3/0002` calls) is priced the same
// way (sec. 10, ct_lz_world_load_cycles); CT_OW_LOAD_REST is only the fallback for the rest of C2's window
// (setup, DMA, palettes), measured on world 0.
```

Above `const int fromReset = coldResetCyc != 0;      // this load is the reset's C0:0066`:

```
// Rounded up, as the ROM's arithmetic is: the window ends inside C0/286C at `JSR C0/EC60`, a wait for the
// next vblank, so the leftover fraction of a frame is spent waiting (scene 468: the load starts at f20 line 242
// and the ramp's first INC lands at f52 line 242).
// Two kinds of time: lcCyc/lcDma are CPU and DMA work, of which a load frame hands 346888 cycles; the JSLs are
// priced on the loader clock, which already walked the raster through the DRAM refresh (wall time, 357368 a
// frame), so they must not be divided by the CPU share.
```

Above `long W = lcCyc + (long)((double)lcWall * (double)CT_LOAD_FRAME_CYCLES / 357368.0);`:

```
// The ROM's frames (CLAUDE.md, NMI-off loads): the stretch from C0/0B5A starts at phase 0, so its CPU work W
// crosses floor(W / F) boundaries before C0/0B38's `LDA $4210 / BPL` -- which falls through inside the vblank's
// first 37 lines and waits a frame more past them (ct_nmi_wait_frames) -- and C0/0B3F's NMI is followed by
// C0/EC60's wait: the first `INC $19` is ct_nmi_wait_frames(W) + 1 frames after the commit. The port loads one
// iteration after the commit and ramps the frame after its last black one: loadHold + 2 frames.
```

Above `if (powerOnLoad) loadHold++;`:

```
// A load's window begins on the frame the load runs (scene 468: load f20 line 242, first ramp INC f52 = the
// 31 black frames plus the load frame). A reset's window begins on the reset's frame (C0/000E at f35 line 255),
// and the port loads one iteration after it -- that iteration is the window's second frame, not its first.
// The power-on's stretch starts on frame 0 at c 0 and the port loads in that same iteration -- where a load's hold
// (ct_nmi_wait_frames - 1) counts from the iteration after the cartridge's stretch began: one frame more.
```

Above `const char* owWhy = NULL;`:

```
// Walked (ct_lz_world_load_cycles): the whole stretch from C0/0B5A to C2/23CC's `STA $4200`, priced over the
// world's packets and the camera's cells ($E3/$E7 = the camera >> 3, as world.c seeds them). It starts at
// phase 0 (CLAUDE.md, NMI-off loads) and C2/23CC turns the NMI on: inside the vblank's 37 lines RDNMI is still
// up and the NMI is taken at once, past them at the next vblank (the same edge as the field's C0/0B38 poll),
// so the first world NMI is ct_nmi_wait_frames(W) frames after the commit's and the port's black frames are
// one less. The measured remainder (CT_OW_LOAD_REST) stays only for a world the walk refuses.
```

Above `if (fieldRuleNmiOnHold() && loadHold > 0) loadHold--;`:

```
// Under the rule (NMI-on work never costs frames; CLAUDE.md, see docs/DECISIONS.md) the window's last frame
// is not the load's: C2's loader turns the NMI on at C2/23CC (`LDA #81 / STA $4200`) and waits (C2/23CF JSR
// C2/046E -> C2/0346), and the first NMI's object pass builds the screen's tilemap (C2/0A5A / C2/0A8D), NMI-on
// work the rule holds. CT_OW_LOAD_REST was measured without the rule (the one-frame valve), so it carries
// that frame.
```

Above `owEnterCd = 20; pendKind = 0; loadFadeF0 = frameNo;`:

```
// ...and the port loads one iteration after the commit. C0/0C9A commits and then `LDX #06FF / TXS / BRL
// C0/0000`, so the cartridge's window starts in the commit's iteration; the port learns the destination from the
// tick's poll and loads on the next. A load the walk covers (`walked` above) counts its frames from the commit,
// the ROM's way. A load the walk refuses, and the world, keep the one-iteration-late accounting, whose price
// leaves the object/script load (C0/0A14, 56D4, B192, 56A6, 28AA) unpriced: field_load_cost.md sections 7 and 9.
```

Above `if (loadRamp && !inWorld && f.vm && (CtSceneSequence(f.vm) >= 0 || CtSceneGateWarp(f.vm) >= 0)) {`:

```
// C0/2848, the load's own ramp, is a loop inside the loader, not a state of the main loop. C0/0094 calls it
// once, between the location load and the first C0/0097 frame:
//     2848 JSR C0/286C / BNE ->2866        ; one pipeline frame; $011E != 0 skips the whole ramp
//     284D INC $19                          ; brightness, one step per frame
//          LDA $1F / PHA / STZ $1F / JSR C0/881E / PLA / STA $1F      ; controller, input dead
//          JSR C0/00BF / JSR C0/EC60                                  ; scheduler+anim, vblank
//     2860 LDA $19 / CMP #0F / BMI ->284D    ; loop while $0119 < $0F
//     2866 STZ $1E / STZ $0407
// So the counter is $0119 itself (the byte the fade-out drain counts down), the iteration that reaches $0F runs
// in full, and the main loop resumes on the frame after it (scene 468: $0119 = 01..0F over f52-f66 with C0/59D9
// running in each, first main-loop frame f67).
// ...unless the scripts it ran met op 0xFF < $90 (C0/3FAF): that op's own fade loop runs inside the C0/00BF call,
// so the ramp never gets back to 284D / 2860 and its tail 2866 never runs -- $0119 is the op's from its frame on
// (see ffPro). A `DE` staged by the same scripts keeps $011E = 1 for the location the target reboots into.
```

Above `else if (CtSceneMainLoopParked(f.vm)) { }       // (still inside that iteration's C0/00BF: no INC)`:

```
// The loop's C0/00BF can make a script's `JSL $C7:0004` whose handshake holds the CPU in C7's poll for frames: the
// iteration has not come back round to 284D. MEASURED, route leg 00 (power-on, the title's exit into loc 000): the
// ramp's first pass re-posts song `10 00` (C0/3C3C-3C41) while the SPC still takes the load's own, and the CPU sits
// in C7/0A74-0A77 three frames -- `$0119` 01 at f324, 02 at f328. The port stepped every frame.
// ...and on the frame it returns C0/EC60 still waits (`INC $0152`, the NMI clears it): 284D is the next frame's.
```

Above `if (loadFadeEntry && !inWorld && f.vm) { uint8_t* rw = CtWramSys(fieldWram()); if (rw) CtHdmaTableBuild(rw); }`:

```
// This frame belongs to C0/2848, not to C0/0097: no joypad reaches the controller (the ramp calls
// C0/881E with $011F forced to 0), no box machine, no menu check, no C0/0C76. The entry frame runs
// no C0/00BF either. Everything else -- the scheduler, the anim drain, the camera, the draw -- runs.
// C0/2848's entry frame flips the table-set bit once. Its `JSR C0/286C` (one pipeline frame, run before the $011E
// test, so also on a skipped ramp) ends in C0/0B28: `JSL FD/C124 / JSL FD/C2C1 / JSL FD/C1EE` and a vblank wait,
// and FD/C2C1 is the builder that flips $0153 bit 0 (C2CE TSB / C2DA TRB). The loop then goes back to C0/284D, so
// the entry is the only such call; every later flip is the main loop's C0/00C7. On the oracle the first flip after
// each load (C0:0BD4 zeroes the bit) comes with $0119 still 00 (FD:C2D2).
```

Above `if (f.vm && CtSceneLoadPostsPending() && fade == 3 && loadW > 0 && g_loadSpcBaseOn && audio) {`:

```
// The load's last JSLs (its init runner's and obj0's slot 1's sound commands, ct_vm.c gLoadPost) reach the SPC where
// the cartridge's CPU reaches them: as many frames before the load's last one (the one C0/2848 begins in) as the
// object pass's work after each takes (the later objects' sprite loads, CT_LOAD_FRAME_CYCLES a frame). The port runs
// the load in its first frame and holds the black after.
// On a walked field load each one lands inside its frame: the SPC runs up to the cycle where the cartridge's CPU
// reaches the JSL (the vblank, LOAD_NMIOFF_AT, then the walk's work before it, W less the work after it, on the wall
// clock) and the post goes there, since the driver answers by the state it is in (field_load_cost.md sec. 17).
```

Above `int fieldResume = (menuPhase == 3 && !inWorld && f.vm != NULL);`:

```
// C0/2824, the field's fade-in after a menu, is drawn from the reloaded field, not the frame the menu froze at its
// open: C0/01A5 rebuilt the map, C0/7506/7553 the camera from the arrival tile $0102/$0103, and C0/286C drew every
// object again; each iteration (`INC $19 / JSR C0/881E / JSR C0/00DE / JSR C0/EC60`) lets the NMI show that state.
// So these frames run the field's own frame with what C0/2824 does not run frozen (no scheduler, no C0/59D9; no
// movement, as C0/881E with $1F = 0 passes no d-pad; no input) and the ramp as the brightness.
```

Above `int fieldEntry = (menuPhase == 1 && menuT < 15 && !inWorld && f.vm != NULL);`:

```
// ...and the entry fade into a menu the same way (C0/0CCE's `DEC $19 / JSR C0/881E / JSL FD/FFF7 / JSR C0/EC60` for
// op C8's shop, exchange, save point, loader and naming; C0/1949's `DEC $19 / JSL FD/C2C1 / JSR C0/EC60` for X and Y):
// the main loop halts in that loop, but the field's NMI goes on shipping the live page `$7E:2200` to CGRAM and its
// IRQ steps the tiles on `$0153`, so the picture is the field's own frame with the objects standing and the ramp as the
// brightness -- not the frame the open froze. MEASURED on the rule's cartridge: playthrough leg 156 (loc 1AA, the
// `C8 00` exchange, f41922-f41936): the colour records step palettes 1-3 at f41922 / f41924 / f41932 and the PPU shows
// them two frames later; leg 144 (f46466-f46481, a shop): CGRAM follows `$7E:2200` a frame later, VRAM and OAM stand.
// The port had scaled the frozen frame (5101-7016 px a picture). The edge frame (menuT's first) joins them after
// the arms below, which only learn of the open there.
```

Above `static int wsEv = -1;`:

```
// Scripted per-frame input: u/d/l/r walk, a = talk. Not gated on --selftest: a scripted walk is just input, and
// the checks that walk into a scene's own battle trigger (the engine's full battle entry) run in the
// interactive/probe path. Without --walkscript this block is inert.
// An event-anchored script (tools/playthrough_events.py): `W<addr>=<val>` / `W<addr>!<val>` (hex; a $7F byte as
// 1xxxx) holds the script until the byte reads (or no longer reads) the value -- the fight's WRAM in a battle, the
// scene's otherwise -- and the tokens after it run from that frame. A cartridge pad replayed so stays on the game's
// own moments (a command window, the control handed back) when the port reaches them a frame or two off. A script
// with no `W` keeps the absolute frames below.
```

Above `if (inLoadFade || fieldHeld) {`:

```
// C0/284F/2858 -- the ramp calls the player controller as `LDA $1F / PHA / STZ $1F / JSR C0/881E /
// PLA / STA $1F`, so C0/8838's d-pad gate (`LDA $011F / BEQ`) fails and C0/88EE never runs: no lead
// velocity, no camera scroll request. The ramp is not in the main loop at all, so the A/B/Start/X
// edges the main loop consumes (C0/0097's latch, C0/18D9's menu poll, C0/1F87's box) get no frame
// either. One place, because every consumer below reads these. (The restore lands before C0/00BF,
// so a script op-0xE3 running in the ramp's own scheduler still takes effect -- that is why this
// zeroes the host's input and not the scene's $011F.)
```

Above `uint8_t* s7 = CtWramSys(fieldWram());`:

```
// ---- X-button menu entry: two polls, one menu program (`JSL $C2:8000` with A = 1; C2/808F[mode] picks the
// opening screen) ----
//   Field (disasm/notes/menu_entry.md): C0/1920 `LDA $00F6 BIT #40`, the X edge, -> C0/192F-193D gates $011F != 0
//     (explore, CtSceneExplore), $0162 == 0 (the cutscene lock) and $0110 == 0 (meaning not derived; 00 in every
//     test state) -> C0/1946 $0407=FF -> C0/1949 fade. The gate also refuses during a fade, where the ROM's loader
//     never polls the handler; gameOver mirrors the C0/02A0 freeze. C0/00A1 is the only `JSR C0/18D9`, so the poll
//     runs only inside the main loop C0/0097..00BD, which a parked op 0xC8, op 0xFF < $90 or op 0xDF/0xE1 has left
//     (CtSceneOffMainLoop).
//   Overworld (disasm/notes/menu2_overworld_entry.md): the player-object handler's substate 1, C2/3567, gated on
//     `$027C == 1`, reads the held word $00F8 (`BIT #$0040`) -> C2/35F3 `STA $027C` = 5 -> C2/251E's `JSL C2/8000`.
//     Held, so a held X re-opens the menu one frame after the close; the field's edge poll does not.
// The $7E image is the host's on both sides (worldInit does `w->wram = keepWram`), so s7/glb below serve the
// overworld too (f.vm is NULL out there).
```

Above `if (menuTest) mtSnapshot(f.vm, px, py, pz, pfac, &mtPre);`:

```
// The overworld fade is not synchronous -- its 17
// frames (C2/252F `LDX #0011 / JSR C2/0454`) run the
// object array live, so that path keeps rendering
// the world instead of replaying a frozen frame.
```

Above `if (inWorld && s7[0x027C] == 9 && menuPhase == 0 && !battlePhase && !gameOver && menuFb && !fade && !pendKind)`:

```
// ---- The Y button: the party exchange (C0/18D9's C0/1916 `LDA $00F6 / BIT #01` -> C0/1985) ----
// With a message window up C0/1985 only moves it to the other side (the flip below, at C0/1916's slot in the field
// tick); with none, C0/198E-19A5's gates (the storyline $7F0000 >= 0x49 (SBC #49 / BCS), $011F != 0, $0162 == 0,
// $0110 == 0), then C0/19A7-19BF, the X path's own fade (`$0407 = FF`, DEC $19 / JSL FD/C2C1 / C0/EC60), C0/19C1 JSR
// C0/0B4E, C0/19C4 JSR C0/011B and C0/19C7-19CE `LDX #0000 / TDC / XBA / LDA #05 / JSL C2/8000`: mode 5, screen $07,
// with the X path's conventions (the press on its own frame, the fade's first DEC on it).
// On the overworld the lead's poll writes `$027C = 9` instead (C2/3605-3614, in the world's frame below), and the main
// loop's dispatch C2/23DB sends 9 to C2/251E, the X menu's own block, whose C2/2545-2552 picks mode 5 for it
// (`$027C == 5 ? 1 : 5`): the overworld's fade and stash, no C0/011B and no $0407 (menuExchOn 3).
```

Above `if (menuPhase == 0 && !battlePhase && !inWorld && !gameOver && menuFb && f.vm && CtSceneShop(f.vm) >= 0`:

```
// ---- The shop (op 0xC8 $80-$BF, parked by the VM: C0/3757 armed $0117 bit 6) ----
// The main loop's C0/0CC7 arm fades (C0/0CCE: DEC $19 per frame with only C0/881E ($1F = 0), FD/E39C and the NMI
// wait; the field picture is frozen, as under the X menu's C0/193E), then C0/0CEA saves the field state (C0/011B)
// and C0/0D18 `JSL $C2:8000` with A = 2 (mode 2 -> screen $0C, C2/808F) and X = operand & $3F. Unlike the X path
// there is no $0407 = FF write. Both C8 arms are C0/0C76's, a call of the main loop (C0/00A4), so neither runs on
// a C0/2848 ramp frame (whose loop calls C0/00BF alone): an op parked inside a fade-in waits for its end.
```

Above `if (menuPhase == 0 && !battlePhase && !inWorld && !gameOver && menuFb && f.vm && CtSceneSavePoint(f.vm) >= 0`:

```
// ---- The save point's save (op 0xC8, an even operand: C0/0CFC `LDA #06` -> mode 6 -> screen $0B, C2/808F) ----
// The shop's launcher: C0/0CC7's fade, C0/0CEA's save, C0/0D18's JSL, C0/0D1C's reload, C0/0D33's handshake.
// Screen $0B (C2/D4F0) is the Save screen without the ribbon: substate 0 C2/D4F8 `JSR C2/9AAD / JSR C2/D065 / JSR
// C2/D0E5 / INC $68 / JMP C2/83B2` (no C2/CEDC gate: on the save tile the save is allowed), substate 1 C2/D506 the
// Save screen's loop with B -> C2/82B2 (the menu closes, back to the field) where screen 6's goes to the ribbon
// (C2/9A98), substates 2/3 the Save screen's own C2/CF61 / C2/CF92.
```

Above `if (!fieldHeld && menuPhase == 1 && menuT < 15 && !inWorld && f.vm != NULL) { fieldEntry = 1; fieldHeld = 1; }`:

```
// ...and the arm's own frame is the fade's first iteration: C0/0C76 -> C0/0CCE (op C8) and C0/1946 -> C0/1949 (X, Y) run
// their first `DEC $19` and FD/FFF7 / FD/C2C1 at this frame's head, and the field's NMI ships the live page $7E:2200 at
// its end, so its picture is the field's own frame as the fade's later ones (fieldEntry), not the frame the open froze.
// MEASURED on the rule's cartridge, playthrough leg 138 (loc 1AA, a shop): the colour records' mode-8 step FD/E4D8 writes
// colours 33-37 / 49-53 at f6499, the frame of the first DEC ($0119 0F -> 0E), CGRAM has them at f6500 and the PPU
// shows them on that frame; the port drew the frozen frame there (5101 px).
```

Above `if (!selftest && !f.vm) {`:

```
// ...and the same keys with no scene. On the overworld fieldFree() has run, so `f.vm` is NULL and there is no
// CtScene to serialize; F5 writes the 128 KB WRAM image in the format --menutest / --loadwram read (64 KB of $7E,
// then 64 KB whose head is the $7F:0000 story page), plus the 8 KB SRAM the save screen's slot rows are drawn
// from. Reproduce a captured save screen with
//   build/Belthasar.exe --assets ct_assets.dat --menutest ct_debug.wram   (CT_MENUSCREEN=6)
// and CT_SRAM=ct_debug.srm for the slots.
```

Above `if (inWorld && menuPhase != 2 && menuPhase != 4 && menuPhase != 5) {`:

```
// ---- Overworld mode: the M3 engine drives until a location entry ----
// menuPhase != 2: the menu is one machine for both modules (one C2/8000 program). On the overworld only the menu
// screen itself (phase 2) takes the frame away from the world. The field's fades are a synchronous C0/EC60 loop
// with the field halted (that path replays a frozen menuFb); the overworld's are `LDX #0011 / JSR C2/0454` at
// C2/252F (entry) and C2/257F (exit) = 17 real frames with the NMI and the object array C2/0333 running, so
// phases 1 and 3 run the world live under a brightness ramp here.
// (Phase 5 -- the return's C2/2E72 restore and C2/2C93 rebuild -- is NMI-off work with the world stopped: the menu
//  block below keeps it black and counts it, and hands the next frame's phase 3 to this block's fade-in.)
```

Above `int owPassFrozen = 0;`:

```
// The world's frame is its NMI (C2/0318-0344): the pad latch (C2/031B), INIDISP = `$1C | $1D` (C2/031F), the draw
// list and the object pass (C2/032B-0333), the OAM build (C2/0336). Bank C2's loader runs with NMITIMEN = 0, so
// while its window is held (fade 3) none of it happens -- the objects, the scripts and the fades start on the
// first NMI after it, as the cartridge's do. INIDISP is taken before this frame's pass, in the NMI's own order.
// ...and while its pass stands in an inline JSL (world.c obNative, C2/2F0F): every NMI meanwhile is C2/0178's
// `INC $4B / RTI`, nothing of the world runs, the picture holds. The frame the JSL returns runs the rest of that
// pass (owPassResume): no pad latch, no draw-list reset -- the NMI that began it already did those -- and the lead's
// visit only if the pass had not reached its slot (owLeadSlotVisit, with the pad that NMI latched).
```

Above `if (!owLoading && wd.wram) {`:

```
// The NMI's CGRAM half, in the same order: C2/0172 `LDA $4C / BIT #01` (the last pass completed) takes the full path,
// where C2/01A6 `BIT #02` DMAs the shadow $7E:0920 to CGRAM -- the palette rows' request (world.c obPalRow) -- and
// C2/01CC `STZ $4C`; C2/033B `LDA #01 / TSB $4C` closes the pass below. The palette composed this frame is the upload.
// ...and its scroll half, which comes first in the same NMI: C2/01DA-0211 `LDA $20 / STA $210D / LDA $21 / STA
// $210D` and on through $2112, the BG1/BG2/BG3 offsets from the shadows the last pass wrote. So the picture's
// camera is one pass behind the WRAM camera, like its brightness, its OAM and its palette (tools/attract_bg_cmp.py
// compares it with the cartridge). The lead's position rides with it: its OAM is built in the same pass.
```

Above `CtWorldStreamFrame(&wd.stm, &wd.cam, wd.wram, 0, 0);`:

```
// The cutscene's own scripts move the camera: on the cartridge the pan is object code (the C2/066C / C2/0568
// steppers, op 0x32, world.c obScroll), and the script itself asks for loc $10F at the pan's frame 1533
// (C2/1100, `$0100 = 010F` C2:1150, `$027C = 02` C2:1163), the frame NG_PAN_END names. This branch does the
// NMI's part per frame: CtWorldStreamFrame flushes the columns/rows the steppers staged and runs the BG3
// tick (C2/75C3).
```

Above `if (owEventModule && wd.wram) {              // ...and after an event the mover restarts where its script left`:

```
// (No lead block: a cutscene world, the frame before the bootstrap spawns the lead -- whose visit is then the
// pass's, in the slot -- or a replayed snapshot, whose lead is this branch's.)
// Stepping out of a vehicle: the frame `$027E` comes back to 0 the lead's phase is 0 (C2/34AD, and C2/340E's compare
// against `$027F`), so its handler runs the init C2/34F8 from the spot C2/34AD left in `$0283` / `$0285`. The host's
// mover is that handler's module 0: it restarts there, at rest, on the cell boundary.
```

Above `if (ph0 == 1 && wd.wram[0x027C] == 1 && !fade && !menuPhase && !owExitWait) {`:

```
// C2/3567's other arms (disasm/notes/menu2_overworld_entry.md sec. 2.3): on the input frame (the mover's phase 1)
// of free roam the lead reads the held remapped word $00F8 -- A (0x0080, unless `$1B32` is negative: C2/35E5) and
// X (0x0040, C2/35F3: the menu poll above) first, then Y (0x0001) with the storyline >= 0x49 -> `$027C = 9`
// (C2/3605-3614, the exchange), then Select (0x0004) -> `$027C = 6` (C2/35FC, the world map), then the d-pad.
// Both stores branch to the idle path C2/35B3, so the lead takes no step that frame.
```

Above `if (aArm) owEnterReq = 1;`:

```
// C2/35EA-35F1 `LDA #03 / STA $027C`: the entrance is taken HERE, on the lead's input frame, with A HELD in $00F8
// (the level, not a fresh press). MEASURED, the rule's cartridge, playthrough leg 105 (Zeal, world 1F5): A held
// from f8783 while the lead walks up onto the skyway's cell (C2:3742, arrives f8785); the input frame after the
// step takes it (state 3's eighteen NMIs, `$0100` = 185 at f8804, C2:24AF). The port entered on A's first frame
// only, which fell inside the step, and walked on: the third skyway was taken 800 frames later.
```

Above `{ uint8_t* wr = wd.wram;`:

```
// ---- Feed the music-zone object (C2/2F94) the state it reads, then run the object array ----
// It is dispatched inside CtWorldAmbientFrame on its class word, but reads state the port keeps elsewhere.
// $0283/$0285 are the player's world position mirrored into WRAM, as the ROM does (they track $0D84/$0D88 frame
// for frame); this runs after the mover above, so the position is this frame's. $027C = 0 (C2/2C20, the world
// load) and 1 (the init script's op $13, C2/12C8) are both inside the handler's {0,1,7} gate.
```

Above `wr[0x0102] = (uint8_t)(wd.mv.posX >> 3);`:

```
// ...and C2/3ACB, the other half of that mirror, which the save reads. All five of the world mover's commit
// arms (C2/34F3, 352D, 3742, 384F, 38EF) store the live position into $0283/$0285 as the two lines above do,
// then `JSR C2/3ACB`:
//     3ACB REP #20 / LDA $0283 / LSR A x3 / STA $0102
//     3AD6 LDA $0285 / LSR A x3 / SEP #20 / STA $0103 / RTS
// i.e. the position in 8-pixel cells (the 16-bit STA covers $0102-$0103 and the 8-bit one overwrites $0103,
// so one byte per axis). $0102/$0103 are in the save record {$0100, bank 00, 16 bytes} (menu.c
// CT_SAVE_RECS), and the load's overworld arm is the inverse (`pendWX = rtx * 8`).
```

Above `if (!menuPhase && !owBootstrapObjects()) wr[0x027C] = (uint8_t)(g_owNoMarker ? 0 : 1);`:

```
// ...but not $0104. Walking writes no $0104 on the cartridge: its thirteen C2 writers are all transitions (the
// exits' `AND #FC / ORA $0028,X`, 44B4 4596 464F 4EAB 4F13 480C; the special arrivals' `LDA #01`, 34F0 478F 47B9;
// the scripts', 1141 24B6). It is the arrival byte C2/3533 reads into +28 at the lead's init, so a save on the
// map keeps the arrival byte, as the ROM does.
// $027C is the overworld module state, and the menu's entry gate reads it (C2/356A CMP #01). Under the bootstrap
// (the cartridge's model) the world load zeroes it (C2/2C1D's `STZ $027C / $027D / $47 / $48 / $49 /
// $0280..$0282`) and the world's own script raises it with op $13 (`13 7C 02 01`; world 0's at $7F:0468, the
// store at C2/12C8): cutscene is the default and interactivity is opted into, so the attract's flyover never
// runs that op. A replayed snapshot (no bootstrap) would never raise it, so this writes the settled value:
// 1 = free roam, 0 = cutscene (what g_owNoMarker tracks). Not written while the menu owns the module (C2/35F3
// set it to 5). Both values are inside the music object's {0,1,7} gate (C2/2FDA).
```

Above `{ static uint8_t f1c = 0xFF, f1d = 0xFF, fb6 = 0xFF;   // CT_OWFADETRACE: the fade objects' three bytes, on ch`:

```
// ($027E is the lead's module -- C2/3404's table -- and the boarding manager $309E moves it: no pin.)
// $29AE, $02AE, $7F01ED and the mailbox all live in this one image, as in the ROM. The mailbox is not cleared
// here: the ROM gates the overworld post on $1BEC (C2/0454, at the CtAudioService call above), which makes a
// stale $1E00 harmless, while a clear would eat a command staged after this frame's service (worldEnterSong
// stages the entry song from the transition handler).
```

Above `#ifndef CT_OW_631F_REST`:

```
// C2/25A4-25CF, NMI off: HDMA off (`$4A = 0`), $0000-00EF and the object array $0B30-1B2F stashed in $7F (MVN), C2/631F
// up to its NMI on. Priced as the ROM's: the MVNs' 0x10F0 bytes at 46 master cycles, C2/27DE's seven decompressions by
// the decompressor's model (owMapLzCycles), and the rest of C2/631F measured (`--callrom C2/631F` from
// build/_epoch/map_s32.state, 1F0, to the wait loop's entry: 25,345,038 cycles, 743,280 of them refresh, less world
// 0's 4,235,520 of decompression).
```

Above `if (owBootstrapObjects()) {`:

```
// (The ambient pass includes the spawner -- natives 754D/7598 + RNG -- and the music object.)
// ...and one of its opcodes can ask to leave: C2/1100 (object-VM op $05) writes the destination into
// $0100-$0104 and then `LDA #02 / STA $027C`. That is how the attract advances (its overworld leg is a flyover
// with no player, mover or input; sequence_table.md 9). Polled below, right after the VM ran and before the
// next frame's `$027C = 0/1` housekeeping, it feeds the same transition the A-press path builds.
// A script can also move the camera: on the cartridge $00E3/$00E7 are the camera (the attract's flyover jumps
// from tile (185,123) to (96,42) with a plain `13 E3 00 60`, stored at C2/12C8). Note: read back here, right
// after the VM ran (the mirror further down writes these cells from wd.cam), on change only and only the tile
// part (wd.cam carries sub-tile pixels the cells do not).
```

Above `if (!(wd.wram && CtWorldHasObjClass(wd.wram, OWOBJ_CLASS_ENTRYSCAN))) wd.entryLatch = 0xFFFF;`:

```
// $1B32 has one per-frame writer, the entrance scanner (class $3264, C2/3264: the cell of $0283/$0285 through
// C2/32CD, forced to $FFFF while $0282 bit 1 is clear), and the bootstrap spawns it on the interactive branch
// only. With no scanner the latch keeps the world load's value (C2/2C44 `LDX #FFFF / STX $1B32`), and so does
// $1B58, the name the banner object shows (C2/2C32 `STZ $1B58`; C2/3349 -> C2/6263 is its only writer).
// With one, C2/35E5 reads what it wrote: the latch is `$1B32`. (A stand-in here re-scanned the mover's cell on every
// boundary frame from its top pair's bit 2; the scanner only looks when `$0282` bit 0 says the lead arrived -- C2/3550's
// lead init or C2/375F's step, CtWorldLeadArrive -- so a lead set down on an entrance another way, the Epoch's party off
// at Death Peak (props 8 / 0 above it, `$0282` = 02, `$1B32` = 007E), kept the cartridge's latch and lost the port's.)
```

Above `CtWorldEntry en;`:

```
// The request is the lead's alone (C2/3577 -> C2/35E5, on his input frame, phase 1: owLeadSlotVisit / the host-run
// arm). C2/35EC is the only `LDA #03 / STA $027C` of bank C2, and the step C2/36ED reads no pad: an A whose first
// frame is a step's arrival is taken on the next visit. MEASURED on the rule's cartridge, playthrough leg 107 (world
// 1F2): the lead's `$0DF2` 02 -> 01 and `$00F8` = 0080 on f13456, `$027C` = 03 on f13457, `$1BF6` 02 on f13458, `$1D`
// 0E on f13459. An arm on the harness's A edge took it on the arrival frame: the exit's fade a frame early.
// C2/35E5 `$027C = 3`, and the main loop's state 3 is the whole exit (C2/2402):
//   2452 LDA #C2 / LDX #2EC1 / JSR C2/04D9     a VM object on $C2:2EC1 = `28 01 52` (fade out at rate 1, die)
//   245C NMITIMEN $81 / LDX #0012 / JSR C2/0346 x18   eighteen NMIs -- the object pass runs the fade in them
//   246C .. 24D2  $0105/$04FC, $0107/$04FE, $0108/$04FF, $0100/$0104/$0102/$0103 from the entrance record,
//                 $0109 -- C2/1100's body over `$7E:7E03,X`   ...and on into state 2 (C2/24D5, JML $C0:0000)
// (The record's `$1FF` arm, which re-arms free roam, is not taken here.)
```

Above `{`:

```
// ---- The era placard (disasm/notes/ow_era_placard.md) ----
// An ordinary ambient-VM object (class $0F63, attr $31) parked at (8,192) in screen space, whose per-world script
// does `op 0x30 <era id>`; op 0x30 indexes $C3:E000, whose entry points at a one-op `04 <descriptor> 00` anim
// script whose descriptor is the piece list. So the port reads the id the object's own script selected, out of
// its anim pointer, through the ROM's table. Worlds 1 and 2 carry two arms (`30 7B`, the "?" placard, then a
// WRAM-gated `30 76` / `30 77`), so 600 A.D. shows "?" until the story opens it.
```

Above `if (!CtWorldObjShown(b)) continue;`:

```
// The show gate is the placard script's counter, not the anim pointer. The script loops (world 0, $7F:0699;
// world 1's is the same shape at $06DF):
//     0699  4C F7 1B 78 0A            if $1BF7 < $78 -> pc += 10  (to the hide arm)
//     069E  39 01 / 1A 98 06          show arm: wait 1 with the C2/0E1D tick, loop
//     06A3  38 01 / 11 F7 1B / 1A 98 06   hide arm: wait 1 without it, INC $1BF7, loop
// C2/36E7 zeroes $1BF7 on every player move. Only the show arm reaches the anim sub-VM's op 4, so only it
// enqueues the object onto the frame's draw list (C2/0B53); the hide arm emits no OAM, with the same anim
// pointer.
```

Above `int lo = 9999, hi = -9999, np = 0, pdx, pdy, pnm, pfl;`:

```
// Note: the baked stamp (CT_OW_ATLAS, below) draws after worldCompose, outside the world's colour math, so on
// a world whose math touches the OBJ layer (world 1, cgadsub=04) its colours differ (ow_era_placard.md).
// Geometry from the ROM: walk the descriptor's piece list and take the span it covers. Base is the object's
// own X ($0008 = 8, screen space) and every shipped piece has dY = 0. A piece at dX -12 puts the strip at
// screen -4, which the PPU clips, so the left edge is clamped as the hardware does. The baked row carries the
// same numbers and is checked against these below, so a descriptor that disagrees with its bake is caught.
```

Above `owBri = (menuPhase == 1) ? (16 - menuT) : (menuT - 1);`:

```
// The two fade objects. Entry = script C2/2EC1 (`28 01 52`) -> op 0x28 -> native handler C2/20A2: it claims
// $1BF6 bit 1, then DECs $001D (brightness) one step per frame from 0x0F and, at 0, sets $001C = 0x80 = force
// blank (C2/20FA). Exit = C2/2EC4 (`29 01 52`) -> op 0x29 -> C2/2105: state 1 clears $001C and sets $001D = 1
// (C2/2152), state 2 INCs $001D each frame until 0x0F (C2/216F). Both sit inside a `LDX #0011 / JSR C2/0454`
// wait = 17 frames (menu2_overworld_entry.md sec. 4.4): relative to menuT = 1 (the frame after the poll fired)
// the entry shows 16 - menuT and the exit menuT - 1.
```

Above `{ static const char* od = (const char*)1; static int odAt, odTo;`:

```
// CT_OWDUMP=<path> + CT_OWDUMP_AT=<frame>: the world's own state at that presented frame -- 128 KB
// wram, 64 KB vram, both 64x32 streamed tilemaps (little-endian words) and the eight scroll words
// ($20 $22 $26 $28 $24 $2A order) -- so the composer's inputs can be set beside an oracle --peek
// (.wram/.vram). CT_DUMPWRAM cannot do this: it reads the field's view, where the world tables are 0.
// CT_OWDUMP_AT=<a>-<b>: every frame of the range, each to <path>_f<frame>.
```

Above `printf("selftest-ow-placard: era=$%02X x=%d w=%d px=%d\n", g_placardEra & 0xFF, g_placardX, g_placardW, g_plac`:

```
// cgadsub + a whole-frame fnv: the world colour math is per-world state ($0046, blob fmt 5). menu/$027C are
// the overworld module state: $027C is the byte the menu poll gates on (C2/356A) and C2/2585 restores to 1
// after the menu; menuPhase 0 = free roam, 1/3 = the two 17-frame menu fades. Fields are appended, never
// inserted, so the older `selftest-ow: world 0 ...` substring checks keep matching.
// The era placard, named rather than hashed: which era id the object script selected (op 0x30's operand),
// where the descriptor put it, and how many pixels it plotted.
```

Above `if (menuLoaderOn && ((menuPhase == 1 && menuT == 15 && !glb[0x61]) || (menuPhase == 4 && menuBri <= 0))) {`:

```
// ---- the menu phase machine (field frozen throughout - see the menuPhase state comment) ----
// The load shell's exits are reboots, and the frame of the reboot is the field path's: C2/832F (`$2100 = 80`, NMI
// off, `JML $C0:0000`) runs in the frame C2/8000 decides (C on a blank cart: 2803D / 28042 / 28048 .. 28061, after
// C0/0CCE's fifteenth DEC) or the frame after C2/83CA reached 0 on the list (C2/8320; menu_shell_timing.md 3.1).
// The shell is left before its own frame work, and the field path's consumer (ldrRebootPend) raises the reboot in
// this same frame; nothing of the caller comes back.
```

Above `CtSceneSyncBright(f.vm);                               // (C0/2829's byte is the scene's brightness)`:

```
// The byte is the scene's brightness from here (sc->bright, which the next menu's entry fade starts from:
// fieldMenuFadeT0). MEASURED on the rule's cartridge, playthrough leg 130: Magus's naming closes and its resume
// lights the field 01 .. 0F (f11288-f11302); the `C8 00` exchange after it fades 0E .. 00 over f11307-f11321 and
// switches on f11322. The port's sc->bright had stayed 0, so the exchange opened at once, fifteen frames early
// (its wave fifteen frames ahead, 7000 px a picture).
```

Above `if (menuExchOn && (menuPhase == 2 || menuPhase == 4) && menuExchWaveP >= 0 && frameNo > menuExchWaveP && !((fr`:

```
// The exchange's BG3 wave task (C2/CECE -> FF/F716): every second frame from P, through the close's fade and its `$2141`
// wait, until the `11` post's JSLs hold the CPU.
// (On the frame the close posts `11` -- the fade done, the driver free -- its JSLs come first: no step there.)
// The task is the menu's (bank C2's scheduler): after C2/82B2's RTL nothing steps it. Every frame after the RTL is
// the caller's -- the reload (menuPhase 5) and the resume's fade-in (menuPhase 3: C0/2824 on the field, C2/2566's
// on the overworld, where this block still runs and menuExchOn stays set until the fade ends) -- and `$0D0C` /
// `$0D0E` / `$0F10` / `$0F11` are the caller's again by then (C0/0905's restore on the field: object 6's OBJ tile
// base, object 7's, object 8's frame). MEASURED, playthrough leg 156 (the exchange at loc 1D0, no song to put
// back): the cartridge's last FF:F729 at f37912, C0:0914's restore at f37918 and `$0D0C` = 28 from there; the port
// stepped on through the reload, 28 -> 2C by f37944, and Ayla drew her frames four tiles off (60-160 px,
// f38033-f38342).
```

Above `menuT++;`:

```
// menuT = k on the frame of the k-th `DEC $19` ($0119 = 15 - k): the X path's first DEC is the edge frame
// itself (C0/193E), the shop's is the next main-loop iteration (C0/0C76 -> C0/0CCE). The field NMI writes $0119
// to INIDISP after the frame's logic, with every other change of that frame, so the frame's picture is $0119 =
// 15 - k, like its tiles (a frame's picture is the cartridge's display of the next frame; tools/menu_audit_cmp.py
// aligns at P+2). The switch C (C0/1958 force blank + `JSL $C2:8000`) is the frame after the 15th DEC, k = 16
// (menu_shell_timing.md sec. 4.1/4.2).
```

Above `if (f.vm && menuT >= 1 && menuT <= 15) {`:

```
// ...and the fade's own frame work, which is not nothing: the X path's iteration is `DEC $19 / JSL FD/C2C1 /
// JSR C0/EC60` (C0/1949-1953, $0153 flips), the shop's `DEC $19 / JSR C0/881E / JSL FD/FFF7 / JSR C0/EC60`
// (C0/0CD4-0CE5, the colour records tick), and under both the field's IRQ steps the tiles. Only the switch's
// frame comes here on the field (the fade's own frames, the edge's included, are fieldEntry's: the field's own picture), and
// they draw the frozen frame below; the machines' state is what the field comes back to.
```

Above `if (f.vm && s7[0x0129]) { s7[0x0129] = 1; s7[0x0126] = 0; s7[0x0127] = 0; tbLastIdx = -1; }`:

```
// C0/011B field-state save at black: $0102-4 lead tile/facing + the $7F1D09-26 block mirrored on the live
// values (PC pixel pos + $0C00 prio pairs + camera; see the mSave declaration).
// Its head re-requests an open message box: `011B LDA $29 / BEQ ->0129 | LDA #01 / STA $29 | LDA #00 / STA $26 |
// STZ $27`. The window is gone ($0126 = 0, height 0) and the machine is back at state 1, so after the menu
// C0/1F87 walks 1..5 again and C0/1FCD creates the window anew: the side re-resolved by the speaker rule (a Y
// flip is undone) and C0/1FF4 JSR C0/20F2 -> JSL C2/0003 restarts the string's decoder at its first character.
// The host's typewriter is C2/0003's model, so a re-requested box is laid out again from its start.
```

Above `for (int x = 0; x < 6; x += 2) {`:

```
// C0/013D-01A4, the rest of the save, into the WRAM where C0/01A5's reload reads it back: each party slot's
// ($0197,X >= 0) position words $1800 / $1880 and its $0C00 word to $7F:1D09 / 1D0F / 1D15 + X, $01AB-$01AD to
// $7F:1D1B-1D1D, the four words $7F:3728 / 3748 / 3768 / 3781 to $7F:1D1E-1D25 and the window wave's $1DF9 to
// $7F:1D26 (C0/01FF puts it back; the reload walk reads it). (C0/0918's MVN of the page $0920-$1DFF to $7F:2000
// is not made: the port keeps the field's page live under the menu.)
```

Above `{ long rl = 0; const uint8_t* rom = CtBattleRom(&rl);`:

```
// P = S0 + the screen's substate 0 (menu_shell_timing.md sec. 2.3, on the logical oracle): the ribbon's tab
// builder yields twice on tabs 0/1/4/5 and once on 2/3 (C2/A0AC / A0BD); the shop's C2/DACA is CPU work the
// logical oracle without the rule rolls into 4 frames.
// S0 = C + the boundaries the init's NMI-off stretch crosses (menu_cost.h): C0/011B over the PC slots, the
// caller's arm, C2/8000's mode test, C2/D156 over the battery (a save's title and checksum are 0.83 of a
// frame), C2/816A over the roster: 16 with no save, 17 with one, 19 with three.
```

## src/app/field.c (rc_field_4.py)

Above `memcpy(menuStash, s7 + 0x0920, 0x14E0); menuStashOw = 0;   // C0/011B, before C0/1960 'JSL $C2:8000'`:

```
// The mode-3 shell is up: C0/1958 -> C0/1960 JSL $C2:8000 -> C2/8040 BNE -> C2/8064 -> C2/8068 JSR C2/8096,
// the five-command prelude, all in one frame. The C0/1943 fade before it is silent (bank $FD holds no
// JSL $C7:0004 site), so this is the open's first sound.
// C2/8133, inside the mode-1 open: the packed config $2990-92 is unpacked into the twelve working bytes
// $0D86..$0D91, and the screen build C2/C3B5 / C2/C43A lays the 21-cell nav table at $7E:9380 plus the
// checkbox mirror (both menu-lifetime state).
```

Above `if (menuShellF == menuShellP) menuFadeLive = 1;   // C2/83B2: the fade-in task, spawned at P`:

```
// The init chain's RAM, in its own order (menu_shell_timing.md section 2.2): C2/940D's WRAM fill zeroes
// $0C00-1DFF on C+1; C2/8133 unpacks the config and C2/8139 -> C2/9875 cleans the bag and rewrites the seven
// sheets at C+15; the shop's substate 0, C2/D52B -> C2/DACA, runs at S0. $0C00-1DFF is safe to fill because
// both callers put their own block back at the RTL (menuStash).
// The same fill zeroes the direct page (C2/9503 `LDX #0000 / LDY #0100 / JSR C2/9512`), and nothing puts it
// back for the field: the field program never writes $0000-$00FF (its direct page is elsewhere) and its
// stash is $0920-$1DFF only, so the menu's leftovers stay there until the next menu, battle or overworld
// module writes them. The battle reads one without initialising it: $0027, its main loop's iteration count
// (C1/8121 INC $0027), whose parity picks the iterations of the cursor pass and the handlers (C1/82A2,
// C1/8313). The overworld gets $0000-$00EF back from its own stash (C2/2E72, kOwStash[0]).
// Not modelled: the pad block $00F0-$00FF, which the fill zeroes too and the menu's NMI (C2/8473) rebuilds
// from S0 with its own repeat reload $FC -- the port's latch runs through the chain and keeps its bytes;
// and the fill's last range ($2E00-FFFF), which the cartridge's reload rebuilds and the port keeps live.
```

Above `memcpy(nmCt, s7 + 0x2C23 + menuNameId * 6, 6);`:

```
// C2/E201 -> C2/E40E's RAM as it stands when the build returns: the character's record prefilled into $0F00
// (C2/E47B-E49A: $0F0C = $2C23 + $71 x 6, MVN six bytes), $0F06 = 0 (the cursor home), the grid cursor $0F08/09
// from $51 (the fill's zero), and the prompt's gate: C2/E528 `LDA #1D / LDX $299F / BNE ->E534`, zero (the
// selector's flow: the game's first naming) -> `DEC $0D9A / LDA #7F` -- the prompt's windows -- then
// C2/E534 $0D13 := it and $299F := it. Then C2/E204 `INC $68` (0 -> 1 the keyboard, 3 -> 4 the prompt) and
// C2/83B2's fade-in spawn (P).
```

Above `const int menuHdmaOff = g_ruleAudio && g_fieldAudio && !(s7[0x0D13] & 0x7F);`:

```
// The background the two JSLs meet is the menu's, not the field's: the menu NMI C2/8420 writes $420C = $0D13 &
// 7F on a frame the main thread finished ($0D01 >= 0, C2/843C-8446) and nothing when it did not ($0D01 = FF:
// C2/8436 BPL not taken, as inside a JSL), so the upload runs with the HDMA the last full NMI left. MEASURED on
// the rule's cartridge (recipe gato_wait, Y at f20: --monitor 7E0D13 / 7E0D01): $0D13 = 00 from C2/940D's fill
// (f37) to C2/CE86 at P (f86, 11), $0D01 = FF f52-f83 -- no HDMA through the upload, where the field's mean
// (14,310 master a frame) made it 14,746 SPC cycles longer than the cartridge's 552,353. Not derived: the
// cost of a menu's own channels ($0D13 != 0); the field's mean stands for them.
```

Above `{ CtMenuHost sh; memset(&sh, 0, sizeof sh); sh.mem = s7;`:

```
// The build's C2/CB74 JSR C2/C805 -> C2/C973 asks the cursor's member to walk, and C2/F643's task -- spawned by
// the init chain, a walk of the blocks every frame -- plays the request in this same frame's scan. MEASURED on
// the rule's cartridge, playthrough leg 130 (the exchange after Magus's naming): Marle's block `$1851` = 01 01
// with its count 06 on P (f11363), the first step on f11370, every seventh frame from there. The port played
// it from P + 1 (the main screen's first frame, where the blocks were also built), a frame behind on every
// step: one picture in seven differed (Marle's pose, 233-297 px).
```

Above `if (menuOpt != optWas && !s7[0x0D88])          // C2/9A48: unless $0D88, the move forgets every screen's`:

```
// C2/9A2F BNE ->9A45 / C2/9A45 STA $0411 / C2/9A73 JSR C2/EAC2: the blip belongs to the tab changing,
// not to the press. Up/Down are silent here by data: the ROM's 6-byte nav records at $7E:9382 name the
// record itself as its own up/down neighbour, so $54 never differs from $0411.
// C2/9A70 JSR C2/9B54 builds the new tab's hover with yields (2 for tabs 0/1/4/5, 1 for 2/3, the shell's
// own P, menu_shell_timing.md), and the picture keeps the old hover until it completes. The blip follows
// the builder.
```

Above `int down = dHeld && !prevDBtn, rows = tn < 8 ? tn : 8, smax = tn > 8 ? tn - 8 : 0;`:

```
// C2/BB66-BB70: `STZ $0DDB / LDA #08 / STA $00 / LDY $0F49 / JSR C2/EA81` -- a page of 8 rows, so `$57` =
// max(0, n - 8) and `$0DDC` = min(n, 8) - 1. The cell `$54` steps over rows 0-7 (the ends an edge), then
// C2/B70A JSR C2/EA53: with no scroll range an edge wraps (Down -> `$0DDB`, Up -> `$0DDC`) and a cell past
// `$0DDC` returns to `$0DDB`; with one, C2/B72F scrolls `$0F4A` by a row and stops at its ends. MEASURED on
// the rule's cartridge, playthrough leg 144 (f34134, Marle's 8 techs, cursor on the last): Down -> `$54` =
// 00, the blip on f34136. The port had clamped there.
```

Above `if (menuTechOvFirst && g_strRun) g_strWait++;`:

```
// C2/BE79's second half, after its yield (C2/BE98): C2/BEDC lays the party's panels with the HP/MP they
// hold now and places the sprites (C2:BF2F), $0D75 = 3 (C2/BEAF), and queues BECE/BED5/FC3E. No input.
// This is the frame after the list's A or the popup's end.
// The list's A alone goes on to C2/B48B `INC $C1` when C2/BE79 returns, i.e. here: the string task's
// count (slot $10, after this handler's slot 8 in the pass) goes 1 -> 2, so the pass skips it once and
// the bar's line holds a frame. (A finished task's count is dead: C2/8249 rewrites it at the next spawn.)
```

Above `menuStrF2F3(s7, s7[0x0F25], 0, 24, 1);`:

```
// C2/A44D-A45A, the climb's end: `INC $00C1 / LDA #DF / STA
// $0D13 / LDA #04 / STA $54 / PLP / JMP C2/EAC2` -- the list
// is live and blips (the cartridge's second `18 00` of every
// list opened, seven frames after C2/9C90's)
// Before them C2/A441-A44D: `LDX #0025 / STX $9698 / LDA
// $0F00,X / JSR C2/F2F3 / INC $00C1` -- the bar takes the
// list's byte $25 (0 past a short list's end: a blank
// line unless $0D77 is that already), and the string
// task, if one runs, waits a pass more.
```

Above `if (menuItemScroll > 232) menuItemScroll = 232;`:

```
// Interactive item menu (see ct-field-item-menu-use). The $54 cursor is unified: list rows
// (menuItemRow/Scroll), the Use/Move & Organize labels (menuItemLabel) and the Use target members
// (menuItemTgt). The list is direct-indexed (holes kept, C2/AE43): a fixed 10-row window over all 242
// slots (ROM C2/ADF6 LDY #$00F2), so the cursor can traverse empty slots past the last item; scroll
// $0416 clamps to [0..232], row $54 to [0..9].
```

Above `int dir = ((rHeld && !prevRBtn) ? 1 : 0) | ((lHeld && !prevLBtn) ? 2 : 0)`:

```
// C2/E984 decodes A and B on their edge ($00F0); C2/E9E2 walks the graph on $F5, the d-pad's repeat byte (R, L,
// D, U: the first set bit). The picker C2/C7E0: A -> C2/C7F7 (refused on a locked entry) -> C2/C674, the first
// pick, `INC $68`; B -> C2/C7FF `JSR C2/CC0E / JMP C2/82B2`, the menu closes (no ribbon in mode 5); else C2/C805
// and the blip when $54 moved. The second pick C2/C6B9 (the Form's): A -> C2/C6D0 (the swap, unless locked), B ->
// the cancel, both C2/C6DE's one blip and `DEC $68`; else the same move.
```

Above `if (!(fpan[menuFormSlot] & 0x40) && menuFormPick != menuFormSlot)`:

```
// C2/C6D0 `BIT $0F0D / BVS` refuses the second pick on a locked panel (bit 6), not on slot
// equality; either way C2/C6DE falls through into C2/C6E7, which clears the picks, stays in the
// picker and blips once. C2/C70C swaps the two picked entries, not the cursor cells: C2/C6A8 and
// C2/C6D5 store $0F0D (the panel entry under the cursor) into $0F00/$0F01, and C2/C70F loads X/Y
// from them. After C2/CD2B's compaction a cell and its roster slot differ once a slot ahead is empty.
```

Above `printf("savewrite: slot=%d %s bytes=0x%04X sig=%04X save#=%u loc=%03X cell=(%d,%d) fac=%d play#=%02X snap=%02X`:

```
// The arrival trio from the same record: +0x05F5/+0x05F6 = $0102/$0103 and +0x05F7 = $0104.
// On the overworld they are the live position in 8-px cells and the facing (C2/3ACB, from
// the world mover); the load reboot turns them back into `pendWX = tile * 8`.
// `play#`/`snap` are FF/FA6B's pair: $30:7FE1 is a playthrough counter and $299E the
// snapshot the loader's New Game row took of it; the save advances the counter only while
// the two match. A second save tells the guard apart (check field-menu-save-overwrite-yes).
```

Above `if (menuScreen == 4 && g_cfgPhase) {              // C2/F9B2's task: one C2/0009 step a frame`:

```
// C2/8BB8, the scrollbar task (slot 4): after the handler, every frame it lives -- `$0D96 &= 7 / DEC`, and on the
// wrap `$0D97 ^= 1` -- its arrows show while $0D97 bit0 is set (and $0D9A is 0). It is spawned by C2/8B93 from
// the gear panel's list build (C2/A45D / A463), the Item build (C2/AE02) and the Tech build (C2/B9DA) -- also by
// C2/A170 when $0FC4 (a roster over three, not modelled here) and by the Form build when $0F0C >= 5 (never in
// the X menu: $0D36 skips the reserve scan) -- and killed by the $74 masks of the back-to-ribbon C2/9A98 and the
// tab change C2/9A45, and by C2/9CF7 (#10). The two bytes start at 0 (C2/940D's fill) and hold while no task
// runs, so the Item screen's blink carries over every frame the Equip panel ran it.
```

Above `CtMenuConfigBarStr(s7[0x0D78], cv2, sizeof cv2);`:

```
// The value run types the id it latched at its start (C2/FA08 `LDA $0DCF / STA $020C / STA $0D78`), not
// the setting's value of this frame: a toggle under a running task changes $0DCF alone, the old string
// goes on to its terminator, and C2/F988's `LDA $00C0 / BNE` lets the restart in on the pass after.
// MEASURED, playthrough leg 82 f163-168 (A on Battle Mode, 'Activ' typed): the cartridge shows Activ /
// Active / Active / W / Wa; the live string gave Activ / Wait (whole) / W / Wa, a picture the cartridge
// never draws and a frame fewer.
```

Above `{ static uint8_t fpd[9]; CtMenuFormPanels(s7, glb, fpd);`:

```
// ---- Menu sprite animator (C2/F643's task): one tick per menu frame over all seven blocks; only
// the Form screen asks anyone to move (C2/C973), so the other screens keep the standing pose.
// C2/CC4F: the Form views' per-panel dim follows the live roster, not the one the chrome tilemap was
// captured on. The ribbon tests the hover on screen: while the next tab's builder yields, the Form
// hover stays up with C2/CC4F's map.
```

Above `{ const char* mg = getenv("CT_MENUGEOM");`:

```
// Debug/check: CT_MENUGEOM=1 profiles the composed equip frame with two scans, matched against the
// oracle's renders (disasm/notes/menu2_equip_change.md F.3):
//   `rules` = the horizontal chrome edges in x118..132, a column no list name or count reaches. It
//     does not depend on the save's data and shows what the two substates differ in: the gear-row
//     hand (y82-86, substate 2 only), the EXP/NEXT rows (y184-198, masked in substate 3) and the
//     description bar (y176-179, substate 3 only).
//   `rows` = the first scanline of every text band in the left box (x22..112, y64..176): the
//     slot-type label + the candidate rows. Substate 2: 80,108,120,132. Substate 3: 76,88,100.
```

Above `if (menuT == 84) menuOpt = CtMenuRibbonStep(menuOpt, +1);   // Right: opt 4 -> 5 (Save)`:

```
// Scripted Save drive (menu_open_items.md 4.1). On a field map without a save point the ROM refuses
// screen 6: its substate-0 handler C2/CEDC tests bit 6 of ($0D34|$0294|$0299|$029E), and C2/9875 set
// $0D34 = 0xFFFF at the open because $0100 < 0x1F0 and $7F01CE bit 15 is clear. The drive asserts
// the refusal through the A-handler's gate and tests the slot reader CtMenuSaveSlot (FF/F9C4
// signature + C2/D19F summary) as a direct call. The opened screen is pinned on saves/ow_w0.state.
```

Above `if (menuExchOn && menuExchMhOk) {`:

```
// Screen $07's close is C2/CC0E's own fade (C2/83CA), not C2/82B2's: no task is killed until the song is back,
// so BG3's wave (FF/F716, stepped above) and C2/F643's sprite blocks go on under the fade. MEASURED on the
// rule's cartridge, playthrough leg 130 (B on f11752): `$0D10` 0D .. 00 over f11753-f11760 while `$0F10/$0F11`
// step every second frame and Lucca's block `$1891` counts on (its frame wrapping on f11754). The port faded
// the frozen image: the wave stood still under the fade (818-1797 px, f11756-f11761).
```

Above `menuExchTail = 1;`:

```
// Screen $07's close with no song to put back ($0F0F = 0): C2/C7FF `JSR C2/CC0E / JMP C2/82B2`. C2/CC0E's
// C2/83CA ended on 0 (C2/8403 JMP C2/821E, the frame before this one), C2/CC23 finds $0F0F = 0 and returns, and
// C2/82B2 runs C2/83CA again on $0D10 = 0: 0 + FE is negative, C2/8403 -> C2/821E, one more NMI-on frame before
// C2/82C1's $2100 = 80 and the RTL. (The song path has the same wait: its RTL is the frame after the posts'.)
// MEASURED, playthrough leg 55 (loc 1D0, `C8 00`): $0D10 0D .. 00 over f2944-f2951 on both sides, C0/0905's
// restore at f2953 on the cartridge, f2952 in the port without this frame.
```

Above `CtHdmaTableBuild(s7);`:

```
// C0/01A5's rebuild legs before its C0/0206: `01C3 JSR C0/0960 / 01C6 C0/6DCF / 01C9 C0/7084 / 01CF C0/A33B
// (the map decompressed into $7E:3000..) / 01D2 C0/09DD / 01D5 C0/0A14`: the palettes, the tiles, the WRAM
// map and the two assemblies (fieldMapHeaderStage), all ahead of the slot-1 run below, so a tile copy that
// run makes lands on the fresh map and stays.
// Between the rows and the map, `01CC JSR C0/7F7E`: $14B = $1D00, $14E = $0100, $14D = 0, then C0/7F95's
// C0/2DF1 zeroes M7A / M7B and DMAs channel 7 from B-bus $2134 (the product, 0) into $00:1D00 for $0100 bytes:
// the whole $1D page, as the location load's C0/0103 clears it. Everything the page held before the menu goes,
// the BG3 wave's phase $1DFB with it (the reload's builds count it again from 0; MEASURED, playthrough leg 55 at
// loc 1D0: the cartridge's $1DFB reads 0F, 00 at the clear, 01 at C0/0B28's build, the port's kept the stash's 12).
// Then C0/A33B's layer-scroll decode (A385-A4FB) over the cleared page, and `01FF LDA $7F1D26 / STA $1DF9`: the
// wave's switch the open stashed (C0/0138), back before the slot-1 run, whose ops may write the page again.
// (Before them, right after C0/0905's restore: `01AA JSL FD/C2C1` -- a table build, the set bit flipped, the wave's
// phase stepped; C0/0B28's tail makes the second. MEASURED, the X menu on party3_field (loc 082): `$0153` 00 by
// FD:C2DE at the RTL frame f69, 01 by FD:C2D2 at f107, the first INC $19 at f109.)
```

Above `if (f.sd) { static uint8_t vb[0x6000];`:

```
// 01C3 C0/0960 -> C0/6D2F: the location's BG1/BG2 characters DMA'd to VRAM $2000 again (the menu wrote over
// them), the animated records' slots with them: until each record's next step (FD/E022) the picture shows the
// tileset's own graphics there, not the frame the anim stood on at the open. The scene's characters are the
// VRAM image's again. MEASURED, playthrough leg 07 (the shop on loc 005): VRAM $30C0/$3290/$3390/$4600 hold
// the anim's frame at the open (f876), the tileset's at f1050 after the reload; the fountain changes at f1077.
```

Above `int changed = (s7[0x0194] != s7[0x2980] || s7[0x0195] != s7[0x2981] || s7[0x0196] != s7[0x2982]);`:

```
// The party reconcile, C0/1A03. C0/1A1B compares $2980-82 with the shadow $0194-0196. Equal: only
// the positions are put back. Changed: every PC object is respawned (its fn0 re-run, C0/597D) so its
// PC loader re-reads $2980 and picks its slot and sprite; then the saved positions go by slot into
// the objects the new $0197/$0199/$019B name. This is the general post-menu / post-battle
// reconcile, so a Form exchange shows without a scene reload. The shadow is the one the location's
// load wrote (C0/0C34-0C44) and the last reconcile refreshed (C0/1A5D-1A6D), not the party at the
// menu's open: a scene that changed the party before the menu leaves it for the menu's exit.
```

Above `for (int x = 0; x < 6; x += 2) {`:

```
// C0/1A6F-1A97, by slot X = 0, 2, 4: `LDA $97,X / BMI skip / TAY`, then the three WORDS the open stashed go
// into the object the table names NOW: $7F1D09,X -> $1800,Y, $7F1D0F,X -> $1880,Y, $7F1D15,X -> $0C00,Y. The
// whole 1/16 px word comes back, its sub-pixel nibble with it: a respawned object (placed by its arrival arm)
// takes the slot's old position exactly, 0x0DFF and not 0x0DF0. An object whose words still read the stash
// (no exchange: the menu moves nobody) is left as it stands -- the store writes the words it has -- unless it
// has no position of its own yet (a respawned object whose arrival arm wrote the same words).
```

Above `{ uint8_t a = s7[0x12000], y = 0;`:

```
// Then C0/B192 (`197B` / `19F9` / the shop's `0D30 JSR C0/B192`, each right before its C0/2824): D = $1B00,
// `LDA $7F2000 / LDX #00 / LDY #00 / STX $00,Y / INY / INY / DEC A / BNE` -- every object's staging counter
// $1B00,X := 0, the 8-bit count and index as the ROM's -- and `BRL C0/E935` (the arena owners $0BC0-0BC7 :=
// 80). The sweep below (C0/B0E6) zeroes the counter only of an object it admits; one the respawn hid
// (C0/4293, $1100,X := 80) kept the 80 of before the menu and passed the draw gate. MEASURED, playthrough leg
// 156 (the Form screen at loc 1D0): `$1B0E` 80 -> 00 by C0:B1A7 at f37942, the port's stayed 80.
```

Above `#define CT_OW_RETURN_REST 964078L`:

```
// The overworld's return (C2/2556 -> C2/2E72 -> C2/03EF -> C2/2C93 -> C2/2566, menu_shell_timing.md 3.3), NMI
// off: C2/2E72 MVNs the six blocks back (0x60F8 bytes at 46 master cycles, as the stash), C2/2C93 rebuilds
// the world (ct_lz_world_return_cost prices its twenty decompressions), and the rest of that window (setup,
// DMA, palettes) is the measured remainder CT_OW_RETURN_REST (derived like CT_OW_LOAD_REST: on world 0 the
// whole window minus the priced cycles); then C2/2566's fade-in object.
```

Above `long rl = 0; const uint8_t* rimg = CtBattleRom(&rl);`:

```
// The field's reload (C0/01A5 .. C0/286C, menu_shell_timing.md section 10): one NMI-off stretch from
// C0/0B4E's C0/0B5D to C0/0B28's vblank wait C0/0B38, priced over the state just restored (field_cost.c:
// the location's packets, C0/01A5's legs, the obj0 slot-1 run, C0/286C's pass with its per-object draw).
// Under the NMI-off rule the stretch starts at phase 0, so W = floor(C / F) black frames follow the RTL's,
// + 1 when the wait's `LDA $4210` lands past that vblank's 37 lines (ct_nmi_wait_frames); C0/2824's first
// `INC $19` is the frame after. Not ported: a leg the walk does not cover (a layer or HDMA configuration
// no trace ran; obj0's slot-1 run is the VM's own, priced op by op as it ran) falls back to the location-load estimate
// and says so.
```

Above `{ static const char* pl; static int plRead; if (!plRead) { plRead = 1; pl = getenv("CT_POKEWRAM_LIST"); }`:

```
// CT_POKEWRAM="ADDR=HH,...": WRAM bytes written once, on the first frame of a run (--selftest or the interactive path
// a battle drive needs) -- ct.exe's PEEK_POKE grammar (flat offsets, a 7E/7F bank folded). The port's side of a state
// no drive reaches cheaply: e.g. $7F01EC, the lost-battle byte scene 0AC's `48 EC 01 7F 19` reads before its op FF 96,
// or a learned-tech seed $2837+char before a fight boots. CT_POKEWRAM_AT=<frame> writes them on that frame instead.
// CT_POKEWRAM_LIST="N:ADDR=HH,...[;M:ADDR=HH,...]": the same pokes on several frames (ct.exe PEEK_POKE_AT's grammar).
```

Above `if (!(seqOpen > 0 && (raceOn || endOn)))`:

```
// C0/EC15's pad latch: after the compare, before the field's tick -- the field's NMI. A native $C3 stage has its own
// (C3/08D0: the pad into `$02` alone, C3/0A99), so while one is open the field's latch does not run and `$00F0-$00FF`
// are the stage's scratch: entry 5's RNG C3/02DD folds `$F0` / `$F2` / `$F4` in, which its records' step $77E7 and its
// setup's $5872 leave there. MEASURED on the rule's cartridge, playthrough leg 95: `$F0-$F5` 00 00 F0 00 B0 AF on row
// f84226, where the port's latch had zeroed them every frame and the vortex's flashes were other draws.
```

Above `int xferKind = f.vm ? CtSceneXferFrame(f.vm) : CT_XF_NORMAL;`:

```
// The $0117 bit-5 service (ct_vm.c, CtSceneXferFrame): while C0/1770 holds the main loop -- the frame after an op 0xE5
// or D8 (ENTER), the align loop (ALIGN), the style branch (STYLE) -- the legs C0/00A7-00B4 do not run: no player
// controller (881E, and the exits and doors it reaches), no A handler (1AAC), no box machine (1F87, whose state 6 is
// the typewriter). C0/0097-00A4 (the decision cursor's C0/1927 slot inside 18D9) run on the dispatch's own frame but
// not on the one the branch returns into (RESUME: C0/00A7 on). The kind is known before the frame's legs because the
// ROM dispatches $0117 at C0/00A4, ahead of 881E.
```

Above `if (battleReturnHold > 0) { mlHead = 0; mlBody = 0; }`:

```
// ...and on the waits of a battle's return (C0/0304's chain, battleReturnHold below): each is `JSR C0/00EB` --
// C0/881E, C0/00DE, the NMI wait -- inside C0/0283, so none of the loop's legs C0/0097-00B4 runs and no event pass
// either: the lead's B0 (C0/3040 -> 9E29 -> 9E84, his walk and its step) waits for the iteration after the last.
// MEASURED on the rule's cartridge, playthrough leg 14 (Truce Canyon, after a fight, the d-pad held left): the regroup
// stores `$011F` = 01 on f1598 (C0/035B), C0/00EB runs on f1598 and f1599, and the runner C0/5A93 first on f1600, where
// 9E84 starts the walk (`$1682` 01, C0/A181); the port walked from f1599, a step ahead to the walk's end (275-359 px,
// f1605-f1705).
```

Above `const int held881E = fieldResume || (fieldEntry && MENU_VIA_C8());`:

```
// ...and on the frames a fade into or out of a menu holds the loop (fieldHeld: C0/0CCE for op C8's screens, C0/1949 for X
// and Y, C0/2824's resume): the iteration is the fade's own, so the box machine's typewriter (C0/1F87 state 6) types
// nothing. MEASURED on the rule's cartridge, playthrough leg 113 (`Got 1 Lapis!` and a shop): C0/00C7 has no visit on
// f47022-f47036 and the box stands at `Got 1 La` through the fade; the port typed on (140 px at f47030).
// Of the body only C0/881E is in two of the loops, with `$1F` zeroed (C0/0CDB, C0/2830; C0/1949 has none): its head's
// `LDA #80 / STA $01EB` and its momentum controller (held881E below). The head C0/0097-00A4 -- the latches, C0/18D9's Y
// flip C0/1916 and decision slot C0/1927, C0/0C76 -- ran once, on the iteration that entered the loop (the only `JSR
// C0/18D9` is C0/00A1, the only `JSR C0/0C76` C0/00A4), so the loop's later frames have no head either.
```

Above `if (gameOver) {`:

```
// ---- The defeat sequence, C0/02A0 (disasm/notes/battle_gameover_reboot.md) ----
//   (a) C0/02A0-02AD  LDA $00F6 / BNE ; LDA $00F0 / BNE ; JSR C0/00EB ; BRA: spin on any button edge (the
//       pad latch's decoded and raw new-press bytes; the d-pad is in neither), one full game frame per pass.
//   (b) C0/02AF-02C1  LDA $19 / BEQ / BMI / DEC $19 ; JSR C0/881E ; JSL FD/FFF7 ; JSR C0/EC60: the brightness
//       down one step per frame, controller still running; the edge's own pass takes the first step (02A3).
//   (c) C0/02C3-02CA  JSR C0/0B4E (quiesce) ; LDX #$06FF / TXS ; BRL ->000E: the cold init, the same the
//       demo battle's reset reaches (boot_loader.md 8); performed below the battle block.
// It runs after the pad latch because (a) reads the bytes this frame's NMI wrote.
```

Above `int ldrArg = f.vm ? CtSceneLoader(f.vm) : -1;`:

```
// ---- The load / new-game shell, menu mode 0 (disasm/notes/boot_loader.md) ----
// Scene 0's boot script reaches `C8 41` and the launcher's odd-operand arm (C0/0CF8 -> C0/0D00) opens menu
// mode 0. C2/8000's prologue decides (2803D-28061): mode != 0 or a game exists ($7F0061) -> run the menu
// (screen $0E, the load list); otherwise the new-game wipe C2/956E, $7F0061 = 1, $30:7FE2/7FE1 = 0, $29AD =
// $0D00, and the reboot C2/832F. So on a blank cart the loader draws nothing, and scene 0's 0x0014 test takes
// the new-game arm: the title goes straight to the Battle Mode selector.
// The load shell itself is the menu's (screen $0E); what reaches here is its exit, C2/832F's `JML $C0:0000`,
// handed over by the shell (ldrRebootPend). The interrupted script is gone, so the loader request is never
// cleared: it keeps the VM parked and the pending-change poll gated until the transition frees the scene
// (otherwise scene 0's staged `DD 00 00 00 00` would commit first).
```

Above `if (f.vm && CtSceneReboot(f.vm) && !rebootReq) {`:

```
// ---- The $C3 special sequences (event op 0xFF, operand < $90; disasm/notes/sequence_table.md) ----
// C0/3FBB fades to black, C0/3FD6 resets the stack and C0/3FE0 `JML $C3:0000` hands the operand over:
// $C3:0038 stores it at $0384, $C3:0056-306F LZ-decompresses $C3:1313 (34175 bytes) into $7E:3000 and
// jumps there, and $7E:3003 dispatches `$0384 & 1F` through the table at $7E:3043 (entry 2 = $7E:5978, the
// title; the attract's `FF 60`, `FF 61` are other entries). Every sequence ends with $7E:303B `LDX #06FF /
// TXS / JML $C0:0000`, so the field re-enters at C0/0066 and the location's script runs from the top.
// ---- op 0xFF operand $80-$8F: the gate warp (bank $FD; disasm/notes/gate_warp_fd_family.md) ----
// C0/3FAF's `< $90` half never returns: 3FBB ramps $0119 to black one step per frame, 3FD3 quiesces (JSR
// C0/0B4E), 3FD6 drops the stack, and 3FE8/3FF0/3FF8/3FFC JML into FD/DA00 / DA5F / DABE / DB1D. All four:
//   JSR FD/DB97    setup with NMI off: mode 7, VRAM cleared, three graphics sets decompressed, and FD/EAA6
//                  saves the 0x200 story flags to $7F74B3 ($7F0000 is scratch); GW_SETUP frames, black
//   loop           one NMI per iteration, counter $1B (DP $0500 -> $7E051B) running 0 .. END:
//                  #02FF DA00 / #00FF DA5F / #009F DABE / #02FF DB1D  (767 / 255 / 159 / 767)
//   JSR FD/EAC8    force blank + NMI off;   JSR FD/EAB7  flags restored from $7F74B3
//   JML $C0:0000   the reboot: C0/0066 `LDX $0100` loads what the preceding DD/DE staged
// The native program (src/core/stages/seq_gwarp.c, below) draws the tunnel; CT_GWARP_FLOWONLY=1 keeps the flow-only
// machine here, black for the ROM's duration.
// ---- The DF/E1 reboot (event op 0xDF = C0/3B98, 0xE1 = C0/3B4B) ----
// The op staged $0112/$0114/$0116 on an earlier tick and then spun on `LDA $4210 / BPL`, a flag the vblank
// sets and the field NMI's read (C0/EA70) clears. On the cartridge whether the spin sees the next vblank is
// a race on the CPU's cycle phase; under the rule (see docs/DECISIONS.md, disasm/notes/oracle_rdnmi_rule.md)
// the vblank that rises while the spin waits is seen, so $0100 is stored one frame after the visit: this
// block, at the head of the next iteration. (The vblank that began the visit's own iteration was acked by
// C0/EA70 before the op ran.) Then C0/0B4E (force blank), the location being left into $0105..$0109, the
// staged one into $0100..$0104, and `LDX #06FF / TXS / BRL ->0000`, the reboot a sequence exit takes.
```

Above `int ffGo = 1;`:

```
// ---- op 0xFF < $90's own fade, ahead of either target (C0/3FBB-3FD1; the $C3 sequence and the $FD warp split
// after it, at 3FDC; disasm/notes/attract_leg_clock.md sec. 6). The op took its first `DEC $19` in its own frame
// (CtSceneFfFading) when $0119 was lit; the loop then runs at the head of each frame, where C0/EC60 returns:
// `3FCD LDA $19 / CMP #01 / BPL ->3FC1`, `3FC1 DEC $19 / JSR C0/881E / JSL FD/FFF7 / JSR C0/EC60`: a DEC and the
// colour records only (the scheduler is inside the op's visit, so no script, drain or camera). The frame whose
// head finds $19 = 0 is the jump's own (3FD3 `JSR C0/0B4E`, force blank), and the target opens on the frame
// after it, as when the op found the screen already black and jumped inside its own frame.
```

Above `long xrl = 0; const uint8_t* xrb = CtBattleRom(&xrl);`:

```
// The warp runs native (src/core/stages/seq_gwarp.c, gate_warp_fd_family.md sec. 11): C0/3FD3's quiesce and `LDX #06FF / TXS`,
// then C0/3FE8.. `JML $FD:FFF1..` -- FD/DB97's setup, the mode-7 tunnel, its own NMI, the flags' save and restore, and
// the `JML $C0:0000` that ends it -- over a copy of the field's WRAM (the program owns the machine until the reboot:
// nothing of the field touches it, and its image is what the reboot gets), its picture through the native compositor
// (g_stagePic: the field's VRAM, the CGRAM its $7E:2200 shadow -- the console's do not change hands). It never talks to
// the SPC: the music plays on. CT_GWARP_FLOWONLY=1 keeps the flow-only machine below (black for the ROM's duration).
```

Above `if (loadRamp) { loadRamp = 0; fade = 0; }`:

```
// C0/3FD6 `LDX #06FF / TXS` throws away whatever the field was inside, and the op can run inside C0/2848's
// ramp (its C0/00BF runs the scripts every iteration). The loop never resumes, so its tail `2866 STZ $1E / STZ
// $0407` never runs, and a `DE` staged by the same scripts leaves $011E = 1 for the location the sequence reboots
// into, whose load skips its ramp (284B) and stays at $0119 = 0 until its own wipe (disasm/notes/load_ramp_gate.md).
// The ramp stops itself on the frame after the op (C0/2848's branch above); this is the same stop for a request
// that meets no ramp.
```

Above `{ static int ls = -1; if (ls < 0) ls = getenv("CT_AUDIO_LOCKSTEP") ? 1 : 0;`:

```
// ...and the hold is the setup's own waits, not a constant. $3775 `JSL $C7:0004` is synchronous (the loader
// keeps the CPU until the driver has the song, song_load_freeze.md) and $5AAA then spins on $2143, both with the
// NMI off, so the animation starts U + S frames after the post; U depends on what the driver already holds (at
// power-on far more than after the demo; title_intro.md). The loader clock prices them where the SPC's state at
// the post is the console's (lockstep or a paced host, fieldBattleSndPost's gate); an unpaced run keeps the
// power-on figure.
```

Above `if (seqId != 2 && !seqOpen && (seqEntry == 0 || seqEntry == 9)) {`:

```
// The race. `FF 00` / `FF 09` (entries 0 and 9 are one routine, $7E:3B48) and the attract's `FF 60` ($0384 bit 6: the
// setup's 3C54 arm, a fixed camera's two runs in turn, the curtain task $3D72, the button $424D): seq_race.c runs the
// whole stage over the host's WRAM (C3:0000's overlay, the common init, the setup, the NMI with the player's pad) and
// ends in the teardown's reboot into the location the script staged (Johnny's `CHANGELOC 10F`). Its opening is priced
// like the other entries': the overlay's C3/0557 cycles, the init's DMAs and the setup's own (CtRaceStageSetupCycles,
// by arm; sequence_table.md sec. 12). Its picture (stage 2) is drawn from g_stagePic (check race-picture-native-vs-oracle).
```

Above `if (seqId != 2 && !seqOpen && CtEndingStageHas((uint8_t)seqId)) {`:

```
// The ending (stage 1: its logic). Entries 10, 11, 14, 15 (`FF 2A` / `FF 2B` in scene 81, `FF 2E` / `FF 2F` in scene 90)
// are one setup, $7E:8538: seq_ending.c runs the stage over the host's WRAM, its scripts keeping time with the song the
// field left playing (bit 5: no driver reset). `FF 2B` ends on its own fade and the teardown reboots into the location
// obj10 staged (`CHANGELOC 02D`); `FF 2E` / `FF 2F` stay on "The End" until the soft reset. The opening is priced like
// the race's, per entry (CtEndingStageSetupCycles; sequence_table.md sec. 13).
// Its picture is native (seq_endingpic.c) for entries 11, 14 and 15. Not ported: entry 10's picture (black).
```

Above `if (seqId != 2 && !seqOpen && CtEntry3StageHas((uint8_t)seqId)) {`:

```
// Entry 3 from the story (stage 1: its logic). `FF 23` in scenes 102-107, after the Blackbird (their controller's
// story arm, storyline D3: `DD F6 03 91 35 / FF 23`): the night panorama's two scripts run to their end and the
// teardown reboots into the Epoch's world 1F6. The attract's `FF 63` (bit 6) is the same stage on its other arm (the
// curtain task $6844, the button $424D, the chain's patched operands). Priced like the others: the overlay's C3/0557
// cycles, the init's DMAs, the setup's own (sequence_table.md sec. 14).
```

Above `if (seqId != 2 && !seqOpen && CtEntry5StageHas((uint8_t)seqId)) {`:

```
// Entry 5 (stage 1: its logic). Not an `FF` op: scene 0AC's `FF 9B` after Magus's fight sets `$0139 = 0B`, C0/21E1's
// entry 0B (C0/260E, ct_vm.c) requests A = 85 -- the vortex: the two scripts to their END, the teardown's reboot into the
// 10F the script's `DD` staged. Its picture is seq_entry5pic.c's. Its opening is NOT the others' NMI-off load: C3:003B
// `BIT #80` (A = 85) turns the NMI back on before the overlay's C3/0557 (`$4200 = A1`, INIDISP 0F, CLI), so the
// decompression and the setup cost no frames (CLAUDE.md, NMI-on work); the frames are the waits alone: C0/260E's two
// C0/EC60 before its JML, the setup's and the common init's `JSR $31B0` (sequence_table.md sec. 17).
```

Above `seqHold = 2 + (e5Enemies == 0 ? 1 : 0) + 2;`:

```
// 260E's two EC60, then 710F and 3010 JSR $31B0 -- and between the two EC60, C0/2628 `JSR C0/024C`: C0/0617
// finds no enemy (`$019D` = 80), so 0253 `LDA $9D / BMI` takes C0/034B, the regroup, whose tail `BRL C0/00EB`
// waits a frame. MEASURED on the rule's cartridge, playthrough leg 95: C0/2628 -> 262B spans a frame (406878
// master cycles, 027E -> 0281 404532 of them), `$46 = 1` on row f83981 and the stage's `$08 = 2` on f83987; the
// port's was on f83986. (With an enemy the call stages the fight and returns at once: 0257-027D.)
```

Above `if (seqOpen > 0) { long orl = 0; const uint8_t* orb = CtBattleRom(&orl);`:

```
// ...and its opening costs frames. C3/0014 sets the vectors, `LDA #01 / STA $4200` (no NMI), and C3/0056-006F
// decompress the overlay from `$C3:[$FE:0003]` into $7E:3000 (JSL C3/0557) before `JML $7E:3000` runs the common
// init ($3063), the entry's setup ($3043 table) and enables the NMI, all of it black. The price: the
// decompression's cycles (ct_lz_rom_cycles), the setup's (CtTitleIntroStageSetupCycles) and the common init's
// three DMAs at eight cycles a byte, over a frame of the quiesced CPU (CT_LOAD_FRAME_CYCLES), the clock the
// location loads are priced on.
```

Above `int nameId = -1, atbGate = 0;                      // (the field's own gates: the screen never shares their fr`:

```
// ---- The naming screen is the shell's: op 0xC8 $C0-$FF opens screen $0D through C0/0CC7, like the shop (the menu
// block). Test-harness bypass for headless runs that do not grade the screen: CT_NAMEAS under --selftest commits the
// name at the park and steps over the screen with the RAM it would have left (the router's selector, $2990 bit 6
// from CT_ATBSEL, 0 = Active, when $299F | id is zero; C2/E40E's $299F; the record). Nothing is drawn and no time
// passes (tools/naming_cmp.py grades the real screen).
```

Above `if (f.vm) CtSceneHeadLatch(f.vm);                // the same head's $0117 for the tick's exit drain (C0/0C8A)`:

```
// ---- C0/0C76, the main loop's request consumer (C0/00A4): its door and chest arms. The loop is C0/0097
// `18D9 / 0C76 / 881E / 1AAC / ..`: C0/0C76 runs at the head of an iteration, before the player controller C0/881E
// (whose collision commit raises the door request, C0/9D35) and the A handler C0/1AAC (whose treasure probe raises
// the chest request, C0/1E4C), so a request is consumed by the next iteration, never by the one that raised it.
// The chain's guards, `0C8A LDA $17 / BNE / RTS` then `0C8F BPL ->0CC7`: while bit 7 is up (a staged exit) the
// iteration takes the exit arm and never reaches 0D3E, and C0/0B96's `STZ $17` on the load drops the request
// (fieldLoad); bit 6 (the shop, parked as CtSceneShop) goes to 0CC7's fade instead. The main loop does not run in a
// battle, on the overworld, under a menu or on a C0/2848 ramp frame (it calls C0/00BF alone), and C0/00A4 not while
// C0/1770 holds the loop (mlHead: the ALIGN and STYLE frames, and the RESUME frame that re-enters at C0/00A7). On
// the ENTER frame it does run, and 0D3E's door arm sits ahead of 16DC -> 1770.
```

Above `if (g_collRam[0x0117] & 0x10) {`:

```
// The door machine, C0/0D3E. The player-collision commit raises $0117 bit 4 with the tile index in
// $015B when the tile being stepped into has prop1 bit 4 (C0/9D35, collision.c). The consumer clears
// the bit, looks the L1 metatile up and bumps the door's block (CtWramDoorOpen = the five
// C0/0D78..1454 handlers). The re-bake is shared with the scripted tile copies. `dirty` only when the
// metatile was a door, so a second step onto an open door re-bakes nothing (the ROM's 16DC fall-through).
```

Above `const uint8_t* bx = f.vm ? CtSceneMem7E(f.vm) : NULL;`:

```
// ---- The A press is the box's only in its wait state ($0129 == 7 / $0134 == $FFFF) ----
// disasm/notes/field_textbox_a_press.md. C0/1AAC, the A handler, runs every frame at C0/00AA, before the box
// machine C0/1F87 at 00AD, and has one box-shaped gate:
//   1AB4 LDX $34 / BEQ ->1AC1        ; $0134 == 0    -> fall through to the probe
//   1AB8 CPX #FFFF / BNE ->1AC1      ; a countdown   -> fall through to the probe
//   1ABD INX / STX $34 / RTS         ; $0134 == FFFF -> $0134 = 0 and return (press spent)
// $0134's only reader is state 7 (C0/201C -> 2056 -> 20A5 `LDX $34 / BEQ ->2058` = advance now). Every
// other state ignores the buttons (state 6, the typewriter, is all of `2018 JSR C0/2126 / RTL`), so A does
// not skip the typewriter. The wait state is the machine's bytes: state 7 with $0134 = FFFF (C0/21D8 + 21C2).
```

Above `int pressSpent = !battlePhase && bx && bx[0x0134] == 0xFF && bx[0x0135] == 0xFF;`:

```
// 1ABD `INX / STX $34`: spent, and not gated on $0162 (C0/1AAC is a different routine from the cursor
// arm's caller C0/1927). With $0162 == 2 state 7 never reads the latch (C0/20A4 RTL), but the byte is
// the ROM's and is zeroed on the confirm frame too.
// The spend is not the box's: 1AB4 tests $0134 alone, so a latch a box left at FFFF when it closed without
// its press swallows the next A wherever it falls -- no object probe, no chest probe (1AC0 RTS). Leg 100's
// 12F lever: the cartridge's first A (f12394) is spent this way and only the second one pulls it.
// (Only from the field's main loop: in a fight the cartridge runs bank CD, not C0/0097, and the latch stands.)
```

Above `int nact = CtSceneActorCount(f.vm);`:

```
// C0/1AC1 `LDA $1F / BNE ->1AC6 / RTS`: with $011F == 0 (op 0xE3 00, a cutscene's control lock) the
// handler returns here, before the object probe and the treasure probe.
// With $0134 == 0 the press was never the box's (1AB4/1AB8): the handler probes even with a box on
// screen (the box takes no control lock). What stops the dialogue restarting is C0/5AC5's `LDA $1C00,X /
// CMP #02 / BCC ->5B1E`: the object running the box is at priority 1 and declines the invoke.
// The action probe is C0/1CFC (ct_vm_actors.c CtSceneActionProbe): a directional, asymmetric box (28 px along
// the faced axis, 12 px to either side: #01C0 / #00C0 in 12.4), scanning objects from the highest index
// down and taking the first hit, not the nearest. 28 px reaches across a counter.
```

## src/app/field.c (rc_field_5.py)

Above `if (f.vm && nameId < 0 && !atbGate && !gameOver && mlHead) {`:

```
// C0/1927's slot: `LDA $62 / BEQ ->192E / JSR C0/1ADF / RTS`. While $0162 != 0 the decision box's cursor arm
// is the input frame (the ordinary path bails on the same byte at C0/1934), so it runs every frame: its
// $0162 == 3 leg (C0/1AFE) publishes the confirmed line into $0166 and retires $0163 on the frame after the confirm.
// Note: it runs after the press block. Its 1B0C leg spends $0134, which the host's page turn above still reads
// (state 7's own $0134 reader, C0/2056 -> 20A5, is not ported; the host owns the page/close decision).
// C0/1916's slot, one leg ahead of 1927 in the same C0/18D9: `LDA $00F6 / BIT #01 / BEQ ->1923 / JSR C0/1985`.
// $00F6 bit 0 is the pad latch's config-remapped new press of the button in $2998 (C2/8555) -- Y on the default
// config `80 08 40 08 02 04 10 20` at $2993. C0/1985:
//   1985 LDA $26 / BEQ ->198E        ; a window exists (1 = top, 2 = bottom) ...
//   1989 EOR #03 / STA $26 / RTS      ; ... -> it moves to the other side. No other gate: not $011F, not $0162,
//                                     ;     not the box state -- C0/18D9 runs on every main-loop iteration.
//   198E LDA $7F0000 / SBC #49 / BCS  ; no window: storyline >= 0x49 -> $011F/$0162/$0110 gates, the fade and
//                                     ;     C0/19CE `LDA #05 / JSL C2/8000` (the exchange screen). Not ported here.
// The window is drawn from $0126 (tbTop below), so the flip is what the screen shows.
```

Above `tbAnim = bx ? bx[0x0127] : 40;`:

```
// ---- The window ramp, both directions (C0/1FF8 open, C0/2032 close; counter $0127, target 0x28).
// Each ROM block is four steps with an early-exit compare between them: `[CMP $27 / BEQ / INC $27] x4`
// opening and `[DEC $27 / BEQ] x4` closing, so 4 per frame. The A press sets $0129 = 0x0D (C0/2085), the
// closing state, and only when $0127 reaches 0 does C0/204D clear $0129/$0126 and TRB $54 bit 5.
// Both ramps are the machine's own $0127 (tbMachineTick, ct_vm.c): 0..$28 is the half-band height in the
// renderer's units, and $0129 = 0D is the close in flight.
```

Above `int leadBusy = f.vm && CtSceneActorScripted(f.vm, pObj);`:

```
// Field movement gate (player controller C0/8833): the d-pad moves the lead iff $0162 == 0 && $011F != 0
// (`LDA $0162 / BNE skip / LDA $011F / BEQ skip / JSR $88EE`). It does not test the textbox flag, so a box
// alone does not lock the player. $0162 is a cutscene lock set only outside the field banks (C4/D9), so in
// the field the gate is $011F (op 0xE3, handler C0/3C05; CtSceneExplore mirrors it). A script that locks the
// player during its dialogue wraps it in E3 00 ... E3 01; an ambient barker's box (bare BB ops) leaves the
// player walking. A decision box still holds, since the field reads up/down for its cursor.
// The controller (C0/8833 -> 88EE) runs inside the lead PC's control-loop function; while the lead runs its
// own event function (a scripted move or knockdown) that loop is not reached, so input is ignored until the
// function returns, even after $011F unlocks. An idle lead (addr < 0, ip = FFFF) is not scripted and walks.
```

Above `{ const uint8_t* pl = CtSceneMem7E(f.vm); crun = pl && (pl[0x00F8] & 0x02) != 0; }`:

```
// The run is the Dash row of the button map, read from the latch. C0/8925 `LDA $00F8 / BIT #02` (the d-pad
// dispatch's run test, delta 0x20 instead of 0x10): $00F8 is the held byte C2/8545's second pass decodes from
// $00F2 through the map, and its bit 1 is C2/8555's `AND $2996 / CMP $2996 / ROR`, the Dash row (C2/C2E8;
// factory map C2/FCA9 = B, the same button as Cancel). fieldPadNmi wrote it this frame from the controller
// word, so the keyboard and a drive's held B (CT_RUN) arrive through whatever Config mapped Dash to.
```

Above `int camReqX = 0, camReqY = 0, leadStartX = (int)px, leadStartY = (int)py;`:

```
// field_camera_unification.md G.1.2: the lead's start-of-frame foot and this frame's post-collision scroll
// request, both handed to the VM camera tick (CtSceneCameraInput) before CtSceneTick. The request flows even
// while the lead is script-locked (the knockdown fall-pan); the move stays gated on !ctlLocked. leadStart is
// px/py, synced to the lead actor every frame (the actor's $1800 lags a frame and is (0,0) before the first
// SetActorPos).
```

Above `if (f.vm && !CtSceneMainLoopParked(f.vm)) { uint8_t* lw0 = CtSceneMem7E(f.vm); lw0[0x1D32] = lw0[0x1D33] = 0; `:

```
// The party ring's input (disasm/notes/party_follower_ring.md). C0/9E3F pushes the lead's velocity
// $1D32/$1D33, and C0/A26B tests those two bytes to decide whether the lead is moving. Only the player
// controller C0/881E writes them, so a frame without it (a cutscene lock, a textbox, a battle) must show
// zero. Clear first; the movement branch below writes the real bytes back. Not while a script's `JSL C7/0004` holds
// the loop (CtSceneMainLoopParked): C0/881E does not run there and the bytes keep what it last wrote -- which the
// lead's B0 pushed before the wait and what the followers test after it (playthrough leg 95, 1BF: $1D32 stays F0
// from f38 to f48 on the cartridge through a ten-frame song wait). (The other frames without C0/881E -- a load's,
// the $0117 transfer's -- keep the clear: not measured, and this host moves the lead itself; leg 113 parted when they
// kept the bytes too.)
```

Above `{ static int leadSeqSeen = 0; const int q = CtSceneLeadPlaceSeq();`:

```
// C0/881E -> C0/8A6D steps from the lead's own words $1800/$1880,X, the only place the ROM keeps his position, so a
// script op that placed him since the last step (8B / 8C / 8D, CtSceneLeadPlaceSeq) is where this step starts --
// (px, py) is their copy, read back as the explore-off arm below does. MEASURED on the rule's cartridge, playthrough
// leg 131 (loc 1D9, the Epoch's dock after the time trip): Marle's fn0 `8D` puts her on the pilot seat, $1804/$1884 =
// 07F0/09B0 (C0:4C34 / 4C40) on C0/2848's first ramp frame f3784, and she stays there; the port stepped from its copy,
// the arrival 0780/08FF, and wrote it back a frame later (485 px a picture, f3786-f4651). (--at is the harness's
// placement and keeps winning.)
```

Above `int leadRan9E84 = 1;`:

```
// The lead's facing is C0/9E84's arm, not an axis priority. C0/9E84 is reached from op 0xB0's state-0 arm
// through C0/9E29's opening `JSR C0/9E84`, right after C0/881E published the intent pair. It folds
// $1D2C/$1D2D into an even index and dispatches `JSR ($9FF7,X)`. The cardinal slots ($A079-$A0C8, stride
// $0A) store a facing unconditionally; the diagonal slots ($A0C9-$A170, stride $15) are `LDA $1600,X / CMP #a
// / BEQ / CMP #b / BEQ / LDA #a / STA $1600,X`: they keep a facing that already matches either axis of the
// diagonal and force the horizontal one otherwise. Walking takes $A0C9 (deltas +-$10), running $A11D (+-$20).
// CtPlayerAnimSelect is C0/9E84 (move.c, checked by --sweepanim), reading the handler operands from the ROM.
// It runs on the page C0/881E just wrote ($1D2C/$1D2D/$1D32/$1D33/$1D34 and the slot index $0197 live in
// g_collRam, this host's player-controller RAM); its `LDA $1600,X` input is seeded from the host's mirror.
// Only a visit of the lead's B0 runs 9E84 (C0/3040): a lead whose script is elsewhere (a called function's loop)
// keeps his facing however the d-pad points. MEASURED on the rule's cartridge, playthrough leg 107 (the gate,
// loc 0E3): the pilot's 90 pad f3968-f3979 publishes the intent 10F0 (C0/881E, `$011F` = 01) while the lead runs
// ops 11 / 12 at priority 7; no 3040 visit (`$1A03` not written f3955-f3996), `$1602` stays 01. The port took
// the routine's facing 03 for 28 frames (353 px).
```

Above `if (f.vm) pfac = CtSceneMem7E(f.vm)[0x1600 + pObj * 2] & 3;`:

```
// X = $0197 = 02, this host's player slot. The facing the routine starts from is the lead's own `$1600,X` (the
// diagonal arms keep it when it is one of their two: C0/A108 `LDA $1600,X / CMP #03 / BEQ / CMP #00 / BEQ`),
// which a script may have turned since the host last took it. MEASURED on the rule's cartridge, playthrough
// leg 106 (f11601, the pad 90 from a lead the arrival's script turned down, `$1602` = 01): A108 stores 03; the
// port's mirror still held 00 and the arm kept it (349-417 px over f11603-f11651).
```

Above `uint8_t* ls = (f.vm && CtSceneActorAtB0(f.vm, pObj)) ? CtSceneMem7E(f.vm) : NULL;`:

```
// ...and its animation, on the lead's own bytes. The same routine's tails pick the lead's anim mode (A171 walk,
// A18C run / head-shake, A1E9 idle and blink, A254 ladder) into $1680,X and zero $1681,X / $1601,X when it
// changes (A175): the bytes the anim drain (C0/C98A, C0/CA76 -> CAD9) steps into the $0F01,X the lead is drawn
// from. They are the VM's WRAM, so they are seeded into this page and copied back, and only on a visit that
// reaches 9E84 (op 0xB0's, C0/3002 -> 3040 -> 9E29): a lead whose script is still running its own ops (e.g.
// an arrival's `AA 2A` hold) keeps its mode.
```

Above `{ const uint8_t lead97 = g_collRam[0x0197]; g_collRam[0x0197] = 2;`:

```
// ...and `$0197`: 9E84 runs with Y = the lead's own index and its tails test `CPY $97` (A19A the run's head-shake,
// A1E9 the idle's decision pose), so on this page, where the lead is slot 2, `$97` is 02 for the call (the page
// holds the scene's for C0/9923's collision). MEASURED on the rule's cartridge, playthrough leg 134 (Death Peak's
// wind, loc 0F4): with Ayla leading (`$0197` = 06) the wind stops her and she plays the head-shake, `$1686` 17
// 01/02/03/00 f13733-f13802; the scene's 06 never matched Y = 2 here and the port kept the run (anim 06, 411 px).
```

Above `if (f.vm && fade) CtSceneSetTouchHit(f.vm, -1);`:

```
// Touch: the scan is C0/9923, run inside fieldPlayerCollide by CtPlayerControl; it records the object
// in $01EB, which op 0xB0's lead branch (C0/3054 -> C0/3154) consumes in the VM.
// Note: the fade suppression is the port's, not a ROM mechanism: the player may walk during a
// transition, but it should not start a battle.
```

Above `if (!fieldHeld) {`:

```
// Camera pan while the lead is script-locked (leadBusy): the request is computed without moving the lead
// (the knockdown fall-pan). The VM camera tick's 99DE deadzone decides whether the d-pad scrolls, from the
// lead's on-screen foot.
// ...and the step, handed to his B0. C0/881E runs whatever the lead's script is doing; only his op B0 publishes the
// step (C0/3040 -> 9E29), and his running function may return onto it within the pass (ct_vm_party.c, CtSceneLeadDeferStep).
// So the step is computed as the free branch computes it, on copies, with the collision's WRAM bytes (the commit's
// plane and the intent C0/881E leaves, $1D2C-$1D34) published as there; the VM takes it at his B0 or drops it.
```

Above `CtSceneLeadAnimPend(f.vm);`:

```
// ...and his animation: 3040's `JSR C0/9E29` opens with 9E84 on every B0 visit of the lead, so a function that
// returns onto his B0 this pass runs the facing / anim arm there, d-pad or not. MEASURED on the rule's cartridge,
// playthrough leg 130 (the End of Time, f19518; derived by a subagent): obj 0's `65 00 D8` clears loc[6], the
// lead's fn4 loop (`12 06 00 01 04 / B1 / 11 07`) sees it and returns onto his B0 (C0/5FA3, `$1C04` 5 -> 7), and in
// that visit 9E84's idle tail (A211: A21C / A221 / A226) zeroes `$1684` / `$1685` / `$1605` -- the port reset them
// a pass later, so the lead's 5-frame animation ran a frame behind and the anim drain's two visits a pass (C0/CA76)
// took another object first: obj 13's sparkles a step apart one frame in 40 (25-53 px, f19600-f20840).
```

Above `{ const uint8_t* lw = CtSceneMem7E(f.vm);`:

```
// C0/881E runs with explore off. `8833 LDA $0162 / BNE / LDA $011F / BEQ ->8840` skips only the d-pad (C0/88EE);
// `8840 LDA $0120 / BEQ ->884C / JSR C0/8A6D` runs the collision on $0120 alone, and its head C0/88E5 copies the
// momentum $1D2A/$1D2B into the scroll request $2E/$30 every frame. A conveyor tile keeps that momentum up (C0/9DB1
// `$1D2B = 20` on loc 083's stairs), so the camera follows a fall the script runs with $011F = 0.
// The lead takes the controller's velocity only through its own script's op B0: C0/9E3F-9E60 copies $1D32/$1D33
// into $1900/$1980 of the lead, which the object mover C0/AB10-AB42 integrates.
// C0/8A6D works on the lead's own words $1800/$1880,X, and (px, py) is their copy, which a script op that places
// the lead (8B, C0/5709's family) does not update, so read them back first (e.g. Last Village 182's obj1 loop
// `16 6A 01 06 04 / 8B FF FF / B0` with $011F = 0 parks the lead off-map).
```

Above `double dpx = px, dpy = py;`:

```
// A lead not on his B0 when the frame starts (a called function still running) may return onto it within this pass:
// C0/881E (C0/00A7) runs before the runner (C0/00C4) with no gate on the lead's script, and his op 00's return
// (C0/5F74, SEC: the runner goes on with the same visit) reaches B0 -> C0/3040 -> 9E29, whose 9E53/9E5D copy this
// frame's `$1D32/$1D33` into `$1900/$1980,X`. So the step is computed on copies and handed to his B0 (the ticket,
// CtSceneLeadDeferStep), as the explore-on busy branch above does. MEASURED on the rule's cartridge, playthrough leg
// 93 (f26684: `$1182` 0435 and `$1882` 0C77 -> 0C57 in the same frame); the port stepped a frame later.
```

Above `{ uint8_t* lw = CtSceneMem7E(f.vm);`:

```
// ...and C0/881E's bytes are the scene's here too: the momentum's velocity C0/9175 leaves in $1D32/$1D33 (and the
// intent and shape bytes) is what the lead's B0 pushes into the ring and what the followers' gap test reads (A275
// `LDA $1D32 / ORA $1D33`: 0x18 behind a moving lead, 0x10 behind a standing one). MEASURED on the rule's cartridge,
// playthrough leg 125 (171, the Blackbird): on f183147 a script takes the control and the lead goes on 2 px down on
// his momentum, `$1D33` 20 and the head `$01AB` 75 -> 76; Lucca's cursor `$01AC` holds and she stands a frame. The
// port moved the lead with `$1D33` left 00: no push, the 0x10 gap, Lucca took an entry a frame early -- and the
// followers stopped 2-3 px short (Lucca 1B0E for 1B30), Marle drawn in front where Lucca is (419 px to f195000).
```

Above `pRng = pRng * 1103515245u + 12345u;`:

```
// Field idle-blink timer (C0/A1F7): the idle counter ($58) climbs while the player stands still; from
// 0x2FF on, the routine re-rolls at every 0x80-frame boundary ((ctr & 0x7F) == 0x7F): C0/A232 reads
// $FE00[$F8++], < 8 arms the blink anim 0x21 (C0/A246), >= 8 stops it (C0/A211 clears $1680 to static
// idle). So a blink runs ~128 frames and usually ends. Any input (or a cutscene/textbox/fade) resets it.
// The PRNG advances every frame, so the timing varies with play history.
```

Above `{ const uint8_t* w17 = f.vm ? CtSceneMem7E(f.vm) : NULL;`:

```
// doors: walk onto an exit -> a scene exit reloads the dest (flags carried forward);
// a world exit (kind 0) switches to the overworld engine at the exit's world pixels.
// The guard is C0/9CA1's (disasm/notes/field_exit_scan_guard.md). In the ROM the door test is not a per-frame
// scan: C0/9C5C computes the step's destination cell and only an accepted step reaches the test (`9C93 JSR
// C0/9C37 / 9C96 BCC ->9CA1`; the blocked arm at 9C98 zeroes the velocity and returns). 9CA1's one guard is the
// pending-transfer latch: `LDA $0117 / BIT #80 / BEQ ->9CAB / BRL ->9D2C`.
// The port scans the foot tile on a frame the player's own step moved the lead (C0/8A6D dispatches on the velocity and
// reaches 9C5C only on an accepted step): a lead the load set down on an exit tile tests nothing until it steps, and a
// move that is not the player's (a script's, the load ramp's, which runs C0/881E with $1F = 0) never tests (leg 134:
// 0F4's gust lands the party on 0F5's arrival tile above exit 0, and a 1-px settle in the ramp sent the port back to
// 0F4). Not ported: the test against the step's destination cell rather than the foot's. The latch stops the
// re-trigger. (--worldtest starts the lead ON the house's door, so its script steps off it: stage 0's walk below.)
```

Above `if (!battlePhase && !ctlLocked && seqOpen <= 0 && !(w17 && (w17[0x0117] & 0x80)) && mlBody && (dx || dy) && (p`:

```
// A textbox does not block the door: C0/9CA1 tests only the latch, and a plain box never touches the d-pad
// gate ($0162 stays 0 for op 0xBB; only a decision raises it), so the player can walk out while an NPC talks.
// `battlePhase` stands in for "the field main loop is not running" (C0/9C5C is unreachable during a fight),
// and `ctlLocked` for "the player controller is not running": C0/9C5C is reached from the player's own step
// (C0/881E -> 8A6D -> 9C5C), closed whenever the d-pad gate is ($011F / $0162 / $0138, or the lead's own fn
// running). A lead the script walks is moved by the VM mover (op 0x96 -> C0/A810), which never tests a door.
// (...and no $C3 stage: a stage runs instead of the field's main loop -- the race's bikes cross 10F's exit cells, MEASURED
// on route leg 47b, and the cartridge stays in the race.)
```

Above `{ uint8_t* s7x = CtWramSys(fieldWram()); long rl = 0; const uint8_t* rom = CtBattleRom(&rl);`:

```
// 9CAB-9CE3: the step's cell in the exit plane C0/A66B built ($7E:7080, the tile word & the map's masks $1D1E/$1D1F),
// bit 7 = no exit; then the record ($E5, seven bytes) is taken when its x is the cell's x (and its y within 3F,
// 9CE5-9CF3) or else its y is the cell's y (9CDB-9CE1). The compares are against the UNMASKED cell, the plane's index
// against the masked one: on a map narrower than the record's coordinate (loc 134, 16 wide, the bottom exit at
// record x 27 = masked 07-08) only the y compare takes it. MEASURED, the ending's route (e10, loc 134 -> 1C1): the
// lead steps into row 2F on f9713 and the cartridge's `$0117` rises there; the port compared the asset's unmasked
// span (tiles 39-40) and never left.
```

Above `const int e5Tick = e5FieldWaits > 0 && seqOpen > 0;`:

```
// The play clock, C2/85AE: the third routine of the pad latch C2/84D2 (`JSR 84EC / JSR 8545 / JSR 85AE`), run by
// every NMI that reaches `JSL C2/8002`: the field's (C0/EC15), the world's (C2/031B) and the fight's (CD/091A /
// CD/09C6 inside CD/088D, battle_nmi.c battleNmiTail). A frame with no NMI has no tick, and neither does a stage with an
// NMI of its own (disasm/notes/field_f8_cursor_play_clock.md). The tick here is the vblank at the head of this frame
// (the NMI that ended the previous one), and two heads have none although the gates above read open:
//  - C0/2848's entry frame (loadFadeEntry). C0/286C ends in `JSR C0/0B28` = `LDA $4210 / BPL ->0B38` (the NMI still
//    disabled from the load) and only then `LDA #81 / STA $4200`, `JSR C0/EC60`, so the first tick after a load is
//    the one before the ramp's first INC.
//  - the reboot out of a $C3 stage or a gate warp (stageExit). The stage's last frame ended in its own NMI (no
//    C2/8002), and `JML $C0:0000` -> C0/005D `JSR C0/0B4E` (`SEI / STZ $4200`) leaves the NMI off until 286C's.
//    seqOpen / gwPhase are already cleared on this frame, so they cannot say it.
// (The warp opens on the jump's own frame -- C0/3FD3's quiesce and FD/DB97 run in the frame whose head found `$19` at
// 0 -- and that head's NMI was the field's: it ticks. MEASURED on the rule's cartridge, route leg 84 (the End of Time's
// Gate, `--monitor 7E0400:1,7E0119:1,7F74B3:1`): `$0119` = 00 at f372 with `$0400` = 38, `$0400` = 39 at f373, the
// frame FD/EAA6 saves the flags in. The port stopped at 38, the next load's C0/0C70 seeded `$01F8` one short and the
// lead's idle blink (C0/A22A's roll) fell to another PC 8,500 frames later.)
// (...and C0/260E's waits before entry 5's JML -- two C0/EC60 and C0/024C's regroup C0/00EB -- are the field's frames:
// its NMI and so its tick, the port's first seqHold frames. MEASURED on the rule's cartridge, route leg 95 (scene 0AC's
// `FF 9B` after Magus): `$0400` 11 -> 12 / 13 / 14 on f83982-f83984, `$010F` = 80 and `$0384` = 85 on f83984; the port's
// clock stopped at 11 on the open and every later load seeded `$01F8` three short (the leg's last picture, a blink).)
```

Above `if (audio) CtAudioSetEngineMode(audio, battlePhase ? 1 : 0);   // the loader clock's per-frame background: fie`:

```
// The field's legs do not run on the overworld (the CPU spends the frame in bank $C2, the world's engine).
// The VM tick below is gated rather than the world relocated: the overworld owns $7E:0B30..$1B2F (its 64
// object blocks), which contains the field's $0E00..$0EFF draw list, and the ROM never runs the field engine
// while the world owns that RAM. (During a field->world fade inWorld is still 0; worldInit writes the
// blocks at worldEnterAt, as the ROM does, one frame after the location flip.)
```

Above `if (fieldRuleNmiOnHold() && f.vm && battleReturnWait >= 0) {`:

```
// (under the rule each of these frames is one of the chain's C0/00EB waits: CtSceneReturnWaitFrame, see the ack)
// A segment whose sound post waits on the SPC (C0/0330's C0/595C: obj0's slot 1 re-posts the room's song, `EC 11 ..`,
// C7/0A5A's counted poll) holds the chain there: no C0/00EB ends those frames, so no leg advances and no wait's work
// (C0/881E, C0/00DE's flip) runs. MEASURED on the rule's cartridge, playthrough leg 58 (Heckran's cave, the return
// from fight 1): the ack and `$051D`'s step at f3010, C0/032D / C0/0330 and the JSL C7/0004 (cmd 11) at f3012, the poll
// to f3014 and the next tile step there -- the port ran the rest of the chain two frames early (the torches a step off,
// then obj0's ambush and the fight's places 1-2 px). The poll is INSIDE the segment, before its C0/00EB: the
// cartridge's `$0153` stays 00 on f3012-f3013 (no C0/00DE flip, no tile step) and the wait ends the segment on f3014.
```

Above `if (f.vm && !battlePhase && !inWorld && !menuPhase && (!CtSceneMainLoopParked(f.vm) || CtSceneEntry0CHold(f.vm`:

```
// C0/EC60, the field frame's wait, opens with `REP #20 / LDA $0158 / INC A / AND #83FF / STA $0158`: every loop of the
// field (the main loop's C0/00BA, the fades', the return's, the styles') ends its frame there, so $0158 counts the
// field's frames. C0/0C1A zeroes it at a load and the lead's walk / run arms C0/A171 / A18C on every step; the idle
// chain C0/A1FD reads it (the blink at 2FF, C0/A22A's TSB #8000 and the $FE00 roll every 128 frames after). A frame
// parked in a sound upload never reaches the wait.
// (...but a frame inside C0/21E1's entry 0C does: C0/264F's loops are `JSR C0/00DE / JSR C0/EC60`, ct_vm.c ctEntry0CFrame)
```

Above `if (tbActive && f.vm && tbStr && tbReveal <= tbLimit && mlBody) {`:

```
// The typewriter, C0/2126 (disasm/notes/textbox.md): one iteration per frame while the machine is in state 6
// (C0/2018), the first in the frame the open ramp completes (2045 `LDA #06 / STA $29 / JSR C0/2126`) or a page ramp
// does (1FC5), and every iteration renders (216D JSL $C2:0009); the first character is typed on that frame. A break
// costs its own iteration: the render returns the code and draws nothing, and the next iteration's head (215B) steps
// $0131 and clears the line buffer before it types. The end of a window costs one too: the render meets the code
// that ends it (0 / a page code / a line code on a full window) and 21C2-21D8 leave for state 7.
```

Above `if (f.vm) {                                       // (the NMI does it whatever the frame holds -- unless a sty`:

```
// C0/EB79, the field NMI's text upload: `LDA $36 / BEQ` skip; `BPL` -> JSR C0/6ECB; bit 7 (21D8's $81) -> EB7F
// STZ $36 first. C0/6ECB DMAs $400 bytes of the line buffer $7E:F000 to VRAM $5800 + $31 * $200 (channel 7, C0/2DC8),
// the window line the typewriter is on. It is the NMI that ends this frame, so it runs here, after the box machine
// and the typewriter: it uploads this frame's picture, like the OAM and CGRAM the same NMI ships (the picture of
// logic frame P is the logical cartridge's peek P+2). A page's old lines leave one per frame, as the ramp walks
// $31 0..3 with a cleared buffer (1FB4 / 1FC0).
```

Above `const uint16_t bkp = (uint16_t)(fieldKeyPad() | wsMask);`:

```
// ---- subsequent battle frame: field frozen above, compose still runs below. Advance the live
// host one module frame; battleEndReq = F8 (C1/8357 controller-2 debug instant-end). SDL_QUIT
// never reaches here as an end (it only sets running=0), so closing the window can't resolve the battle.
// The A key (Z/Space) is the command edge into the loop; the field talk/menu pipeline is frozen in
// battle, so A only feeds the battle here (CT_BATTLE_MASHA also auto-A's inside).
// A route's raw pad (the walkscript's `H` token) also reaches the fight, so a playthrough route drives it as it
// drives the field. The letter tokens stay field-only (headless fights use CT_BATTLE_MASHA / CT_BATTLE_SCRIPT).
```

Above `{ long rl = 0; const uint8_t* rimg = CtBattleRom(&rl); uint8_t* bs = CtSceneMem7E(f.vm);`:

```
// ...and the reload is not free (sequence_table.md 11.10): C0/18C1 -> C0/0283 -> C0/0304: C0/A33B (the map,
// decompressed and built again), C0/00EB, C0/09DD, C0/00EB, C0/0A14, C0/56D4, C0/0330 (C0/595C), C0/A712,
// C0/00EB. The work is priced on the load's clock (ct_lz_return_cost) and the four counted frames (three
// C0/00EB, C0/0330's own) are added; the event VM does not tick until it is paid. Not ported on this
// (non-rule) path: the camera steps of the C0/00EB ticks inside it.
```

Above `int ruleReturn = fieldRuleNmiOnHold() &&`:

```
// Under the rule (NMI-on work never costs frames; see docs/DECISIONS.md): C0/0304's reload is CPU work with
// the NMI on, and what is left of the return is the chain's own waits. C0/18B9 (the ack) `JSR C0/0283` ->
// C0/0304 calls C0/00EB four times (C0/0319, C0/0327, C0/0340 and the gate's `BRL C0/00EB`: C0/0365 for a
// scripted battle, C0/038C after the regroup; C0/5B1F has no wait) and C0/18C1's tail a fifth (C0/18CA,
// after C0/28E1 and C0/E935); each is `JSR C0/881E / JSR C0/00DE / BRL C0/EC60`: the camera's step,
// FD/C2C1's $0153 flip and FD/E39C, then the NMI wait. Its RTS returns into C0/00A7, so the runner C0/5A46
// runs in the iteration after the fifth wait: the ack's frame carries the first C0/00EB and the VM stands
// still four frames. (C0/0283's other arms, the game over C0/0298 and the run-off's reload C0/02CD, do not
// reach C0/0304 and keep the count above.)
```

Above `if (ruleReturn) { battleReturnHold = 5 - 1; battleReturnWait = 0; fieldIrqPreFlip = !fieldRuleIfast();`:

```
// ...and the field's IRQ (C0/ECCC at line 211: FD/E022's tile step when $0153 bit 0 is set) lands before a
// wait's C0/00DE flip in the three segments that carry the reload's heavy work (the ack's: C0/0905, C0/A33B;
// C0/0327's: C0/09DD; C0/0340's: C0/56D4 + C0/595C + C0/A712), each past line 211's ~288k cycles from its
// frame's start, and after it in the gate's (C0/2B78) and C0/18CA's (C0/28E1 + C0/E935): the cycles of
// sequence_table.md 11.10.
// (That is the CPU's time against the beam. Under the infinitely fast CPU the segments cost none: every
// flip lands before line 211 and the IRQ steps the tiles on each wait whose flip sets the bit. MEASURED,
// leg 95's return: `$0153` 01 / 00 / 01 / 00 / 01 on f1315-f1319 and `$051D` stepping on f1315, f1317, f1319.)
// The ack frame's C0/00EB ends in `BRL C0/EC60` like the others, so it counts the idle counter $0158 too (MEASURED,
// leg 125: 5D -> 5E at f1675, the $0117 ack's frame; the port counted from the frame after).
```

Above `{ uint8_t* bs = CtSceneMem7E(f.vm);`:

```
// The driver mode back to field: C0/1BE6's three arms. The restore chain opens with `81 00 00 FF`
// (master volume to 0) and later `81 40 FF FF` (a fade back up); a location with $2A1F bit 6 (the
// attract's demo battle) skips it. The dispatch:
//   1BF2  LDA $7F01EC / BEQ ->1C09 / DEC A / BEQ ->1BFE / DEC A / BRA ->1C09
//   1BFE  LDA $7E2A1F / BIT #20 / BNE ->1C09 / BRL ->1C90       ; $7F01EC == 1, bit5 clear
//   1C09  LDA $7E2A1F / BIT #40 / BNE ->1C7F                     ; bit6: only `70 00` (C0/1C7F)
//   1C11  the restore chain below                                ; otherwise
//   1C90  $1E10 = 0; 81(00,00,FF); 14 26; 81(80,FF,FF); 82(00,FF); 83(00,FF)
```

Above `if (g_ruleAudio) CtAudioSetRuleHdma(audio, bs, 1, 0, 1, FIGHT_IRQ_LINE);`:

```
// The tail's HDMA. D1/F4C0 clears HDMA with `STA $00420C` and, after C0/0005 (C0/0AFF: the field's tables built,
// FD/C1EE's channels), writes `$0128` with `STA $420C`, absolute, through the interrupted code's bank: the
// battle's exit poll runs with DB = $7E, so before the chain the write lands in WRAM $7E:420C and HDMA stays off;
// an NMI that comes while the CPU is inside C7 (DB = 0) turns the field's channels on, and the fight's V-IRQ
// D1/FE97 (`TDC / PHA / PLB / STA $420C`) turns them off at line 211 (battle_ai_interp.md sec. 25.3).
```

Above `battlePhase = 0; liveHost.resetReq = 0;`:

```
// CF/E702 `JML C0:FF00`: SEI / CLC / XCE / JML FD:C000 (the hardware registers: $4200 = 0 -- no NMI, no
// auto-read -- $420C = 0, INIDISP $80) / JML C0:000E, the cold init the power-on runs:
//   C0/0012-0020  JSR C0/0B64 / C0/0B75 / TCD $0100 / C0/0B4E        the PPU and IRQ quiesced
//   C0/0023-0050  C0/2DF1 x3: a fixed-source DMA out of MPYL (C0/2DF1 writes 0 to both multiplier
//                 operands) over $7E:0000 x $0500, $7E:0700 x $E900 and $7F:5080 x $5080 -- the stack
//                 page $0500-$06FF, the story flags and the script locals ($7F:0000-507F) survive
//   C0/0053       JSL C7:0000 -- the whole driver again, on the running SPC (CtAudioColdBoot)
//   C0/0057       LDA #09 / JSL C2:8004 -- the SRAM scan, $7F0061
//   C0/005D-0066  JSR C0/0B4E / 0B64 / 0B75 ; LDX $0100 (now 0) -> the location load
// After the demo battle's reset, loc 1B1 reads $7F0062 = 0 (cleared by the scan's wipe) as "the title".
```

Above `battlePhase = 1;`:

```
// Entry cut (battle_stance.md addendum 7, T3a): the field->battle position change is an instantaneous
// cut, not a walk: the module rebuilds the OAM from the battle-formation staging (field arrays cleared
// C1:CE04) at entry, as this call does (stageAll + CtBattleBegin upstream). In the game the jump is
// masked by the CD/0000 boot transition (swirl/mosaic) before the first HUD pixels (battle_hud_render.md
// Q6). Not ported: that masking visual.
```

Above `if (fieldRuleNmiOnHold()) { battleBootPostAt = frameNo + 2; liveHost.bootPostPending = 1; liveHost.bootApuFram`:

```
// The SPC driver mode (disasm/notes/audio_driver_mode.md; C0/1BAB, reached from the battle-intro path the D8
// handler arms via $0117 bit 5): $1E10 and the battle sample set C7_SFXSET_B (uploaded by CtAudioLoadSong's
// $C7:04C0 swap). Gated on $2A1F bit 6 as C0/1BB7 gates it (D8's operand 2): bit 6 set takes C0/1BD5 instead,
// `70 01`, the battle SFX set with no battle song (C7/08E3), so the attract's demo battle keeps its song.
// Under the rule the post is C1/0000's, two frames on: the consumer C0/177D (the align loop) waits, C0/1790-1797
// waits, C0/179A's transition dispatch returns, and C0/188C (C0/024C, C0/2C41, C0/00DE) waits once more before
// C0/18A7 `JSL C1:0000` -> C0/1BAB. The boot's arm already counts them (battleBootBandArm's `2 + apu + 3 + 1`).
```

Above `for (int slot = 0; slot < 3; slot++) {`:

```
// Byte +4 is excluded from the compare. It is $0F01,X, the animation frame (the stager's
// `r[4] = ... : s[0x0F01 + X]`), committed by a FIFO pop in C0/CA76's drain, which the port runs
// to completion where the ROM's raster deadline stops it; the one-frame lead is an
// accepted scope limit (frame_wiring.md). The other eleven bytes are compared, and +4's values are
// printed below so the byte stays pinned.
// (+0..+4 from the staging snapshot: the exit's CF/FC08 has rewritten them by now -- see g_stagedRecs.)
```

Above `int want = kSlot3[bi], got = (bi < 5) ? g_stagedRecs[0x29E3 - 0x29B0 + bi] : s[0x29E3 + bi];`:

```
// +7 has two correct values, and this harness samples after the run: the staging holds 0x42
// (bit 6 = the field object's move-mode 6, bit 1 = $1201 & 3) and C1/B3BB masks it to 0x40 at
// every battle exit (writer C1:B3C6). So a pre-combat end (CT_BATTLE_DEBUGEND) reads 0x42 and a
// fought-out victory reads 0x40.
// (+0..+4 from the staging snapshot: the exit's CF/FC08 rewrites them before this samples.)
```

Above `if (f.vm && (!fade || fadeBri <= 0) &&`:

```
// Reachable at black as well as when idle: a deferred change commits when the screen reaches 0,
// and this is the frame that must hear about it.
// ...but not while an op-0xC8 menu request or an op-0xFF sequence is parked. Both leave the field main
// loop in the ROM (C0/0CEA `JSR C0/0B4E` + `LDX #06FF / TXS` before `JSL $C2:8000`, and C0/3FD3-3FE0 the
// same before `JML $C3:0000`), so the pending change's drain never runs again, and whatever the shell or
// sequence leaves in $0100 is what the C0/0000 reboot reads. (Op 0xDD only writes $0100-$0104, as C0/3B1B
// does; the poll hears the commit alone.)
```

Above `{ const uint8_t* w7e = CtWramSys(fieldWram()); int la = w7e[0x0104];`:

```
// Arrival placement = C0/42B8-430F, the lead PC's slot-0 arm of the location loader. The arrival tile
// is the high byte of each 16-bit coordinate ($1801/$1881) and the low byte is picked from two flag
// bits of $0104, the same byte whose bits 0-1 are the facing:
//   C0/42EA BIT #08 -> $1880 = $7F (bit set, y = tile*16 + 7.9375) else $FF (+15.9375)
//   C0/42FC BIT #04 -> $1800 = $00 (bit set, x = tile*16 + 0)      else $80 (+8)
// (This differs from op 0x8B's SETCOORD convention, a different routine.) (px, py) = the words / 16
// on both axes, the one storage the host shares with the VM.
```

Above `int layerMoved = 0;`:

```
// ---- The BG animation, the ROM's machines in WRAM (disasm/notes/field_bg_anim.md). Tiles: the field's IRQ (C0/ECCC)
// blanks the screen and, on a frame the main loop left $0153 bit 0 set (FD/C2C1 flips it every iteration, the VM
// pass above), calls FD/E022 (C0/ED08 `JSL FD/FFFD`): half the records step their accumulators and DMA their
// frame's characters out of $7F:6000.., unless $010F bit 7 (C0/263F, on the way to the C3 sequences). Colours:
// FD/E39C already ran in the VM pass and wrote the live page $7E:2200, which the NMI uploads to CGRAM; the bake reads
// the BG rows from it. Re-bake only when a character or a colour changed. CT_NOANIM stops the tiles (debug). ----
// ---- BG2/BG3 own scroll (C0/9252/928E, driven by the map header's md[1..3]): the VM steps each layer's counter
// every frame beside the camera's; a layer that has moved away from BG1 is re-baked sampled at its offset, because
// the field crops one canvas at the camera (e.g. the Blackbird's parallax clouds, loc 16E; Zeal's starfield, 0AD).
```

Above `if (f.vm && inLoadFade && fade == 2 && loadRamp) {`:

```
// The shared indirect HDMA bytes this picture's lines read ($7F:1520-1523, $7F:14F0-14F3): the next pass, run on a copy
// of this WRAM and scene (ct_vm_ahead.c CtSceneHdmaAheadFrame; CtVmHdmaAhead reads them). The field's frames only, as fieldNmi
// below, and only after a frame whose main loop ran (g_vmTickedFrame): a frame the field stands still in (a fight's
// return, a menu over the field, a stage, a load) has no pass the next one would go on from.
// The copy runs the NEXT pass, so it takes the next frame's C0/2848 test, not this one's: the ramp's 2860 `CMP #0F` (and
// its other ends above: a sequence or a gate warp staged, the $011E skip) reads what this pass left, and the frame that
// finds the ramp done is a main-loop frame -- C0/21E1 runs on it. MEASURED, playthrough leg 86 (the cartridge's f15185,
// the first C0:2439 store of `$7F:1522` = 17 on the frame after the ramp's $0F iteration): a copy that kept this
// frame's ramp skipped C0/21E1 and saw 00.
```

Above `g_bg3RowOn = 0;`:

```
// BG3's scroll is HDMA channel 3's, a line at a time (FD/C1EE programs it DMAP 43 on $2111: BG3HOFS twice, BG3VOFS
// twice, bank $7F, the table $7F:1085 or $7F:133D with $0153 as the other channels; FD/C2C1 builds it). A room
// with the window wave ($1DF9, a location property: Death Peak's snow, loc 0F6, and the End of Time's sky, loc
// 1D0) swings BG3 +-5 px over 16 lines (the rule's cartridge, `--hdma` with HDMA_TRACE_BG, loc 0F6: lines 1.. =
// 985 986 985 984 982 980 978 977 976 975 976 977 979 981 982 984 ..., BG3VOFS one value). Where the lines differ
// the layer takes the table's words: the first line's as its offset, the others' differences from it row by row.
// A scroll written in a line's H-blank is the next line's: picture row r shows transfer r - 1 (row 0 the first
// one's too). The lines of an open text box are the box's (the plain entry at $14FC / $1504, another BG3VOFS):
// they are not the layer's and take no shift. MEASURED: from the cartridge's state at the end of playthrough leg
// 134, idle, the port's picture is the cartridge's two frames on to the pixel (0 of 57344 differing at +12, +40
// and +133 frames; with row r on transfer r, 43 rows of 224 equal); the End of Time's (leg 130's end) the same.
```

Above `const uint8_t* rw = CtSceneMem7E(f.vm);`:

```
// Under a fight's boot the tables are still the field's: the fight's NMI and IRQ come on the module's third tick
// (battle_nmi.c battleFightNmiOn; D1/F1B0), and until then the field's NMI C0/EA63 runs FD/C1EE on the set $0153 names --
// the entry's build C0/1899-18A2 (FD/C2C1 under $53 bit 7: the battle tail, no wave step) is one of them. The page
// ($1D87-$1D92) is C0/0918's copy; $0128, $0153 and the tables in $7F are where they always are. MEASURED on the
// rule's cartridge, playthrough leg 136 (Death Peak's snow, the fight from f804): c805 is set A as f803 built it
// (the wave at $1DFB AD) and c806 set B, whose wave words are still f802's -- c804's picture to the pixel; the port
// drew the boot's pictures with no line wave at all (19240 px).
```

Above `{ static int16_t l2h[CAMH], l2v[CAMH]; int lines = 0;`:

```
// BG2's scroll is HDMA channel 2's (FD/C1EE: DMAP 43 on $210F, BG2HOFS twice and BG2VOFS twice a line, the table
// $7F:102E or $7F:12E6 by `$0153` as the other channels'). FD/C2C1 gives it one entry for the screen, or -- `$1DFD`
// set, C0/21E1's entry 0C alone (C0/2675) -- the window wave's thirteen runs of sixteen lines (hdma_table.c ch2):
// then each line has its own scroll, and the layer is its tilemap's words at it (scene.c CtFieldSceneSetBg2Lines:
// the entry uploads BG1's picture to BG2's tilemap and clears BG2SC's size bits, `$7F:14F1`: 32x32). Picture row r
// shows the table's line r, and the tilemap's line under it is VOFS + 1 + r. MEASURED on the rule's cartridge,
// playthrough leg 95 (loc 0AC, f82904-f83009): with these the wave's 106 pictures are the cartridge's to the pixel;
// with the line before (BG3's law above) 569-725 px a picture, with the other set 354-361 on every second one.
// NOT DRAWN: the same table over a tilemap 64 rows tall (BG2SC bit 1). That is no condition of the ROM's -- the
// PPU scrolls any size a line at a time -- but a limit of the line mode's drawer (scene.c draw_ring wraps at 32
// rows): such a picture keeps one scroll for the screen and says so once. No room in hand has it (`$1DFD`'s one
// writer is entry 0C, C0/2675, which stores BG2SC = `$1D7F` on the same frame). disasm/notes/field_hdma_tables.md, Open.
```

Above `if (battlePhase && !CtBattleFightNmiOn(&liveHost)) memcpy(liveHost.fxCgram, liveHost.frames ? cgBefore : g_fie`:

```
// ...and the frames of a fight's entry before the module's own NMI is installed (battle_nmi.c battleFightNmiOn: the
// frame op D8 ran in, C0/1895-18A4's, C1/0000's first) end in that same NMI, C0/EA63 -> EB86 `JSR C0/712E`: the
// page as each frame's main thread left it -- a colour record's step (FD/E39C: the main loop's C0/00CD, and
// C0/00E6 inside the entry's C0/189D `JSR C0/00DE`) is on the screen from the frame after its store. The frame
// op D8 ran in is still a field picture (this frame's page, like any field frame's); the two after it are
// drawn a frame nearer the cartridge's (a fight's pictures are), so they take the page the NMI BEFORE this
// frame shipped. MEASURED on the rule's cartridge. Playthrough leg 137 (Death Peak; op D8 on f20897, C0/189D's
// build on f20898): FD:E563 turns `$2254-$225D` on f20897 and c20898 shows them; the port's boot kept the copy
// of the frame before for one more picture (168 px of the snow's cycling colours). Leg 125 (the Blackbird, loc
// 170; C0/189D's build on f90636: `$0153` 01 -> 00, `$0158` 14 -> 15): `$229A` 386A -> 7C1F on f90636 itself,
// c90636 still shows 386A and c90637 the new colour (27 px with this frame's page on both pictures).
```

Above `const int irqLoad = (fade == 3) || fieldIrqCommit;`:

```
// The line-211 IRQ is the NMI's to arm -- C0/EA70 re-arms it on every field NMI -- and a location load runs with
// both off (C0/00F4): none fires on a frame of the load, the commit's included (under the infinitely fast CPU the
// load's `STZ $4200` lands before line 211), nor on the first frame after it, whose vblank has armed none yet.
// MEASURED, the rule's cartridge: leg 130's load at f1108 (`$0153` 01 on f1107 with `$051D` B0 -> B1; no step on
// f1108, nor on f1147 with the bit set again; B2 on f1149), leg 95's at f1766 (3A to f1791, 3B on f1792).
```

Above `const int irqStage = (seqOpen > 0 && e5TickFrame != frameNo) || gwPhase == 3 || ffPro == 2 || stageExit;`:

```
// (Not while a $C3 program or the warp owns the machine: their vectors are their own, and the field's C0/ECCC never
// runs -- `$051D` stands still on the cartridge through the attract's stages. Until op 0xFF's own fade kept `$0153`
// as the frame before left it, the bit was 0 there and the question never came up. C0/260E's waits before entry 5's
// JML are the field's frames.)
// The jump's own frame (ffPro 2: C0/3FD3's C0/0B4E and the JML land before line 211) and a stage's reboot frame
// (`JML $C0:0000` -> C0/005D's C0/0B4E) have none either. MEASURED from power-on on the rule's cartridge: the title's
// `FF 02` fades f61-f65 with `$051D` 0B..0F one a frame, and 0F stands from f66 through the title.)
```

Above `if (!dbg.noAnim) {`:

```
// ...with the field's tiles still animating: the battle's IRQ D1/FE97 runs FD/E022 on an odd $7C (fieldBattleIrqTiles).
// Except on the module's tick 1 under the infinitely fast CPU: that frame is still the field's (C0/1895-18A4, its NMI
// and its IRQ C0/ECCC; battle_nmi.c battleNmiTail), and C0:18A4's $0153 flip, free CPU after the frame's last wait, lands
// before line 211, so the field's IRQ finds bit 0 set and steps the tiles (C0/ECDB `LDA $0153 / AND #01 / BNE` ->
// C0/ED08 JSL FD/FFFD).
```

Above `bgDirty |= fieldTileDmaFlush(f.sd);`:

```
// ...and the frame the fight is called in (the module's tick 0: op D8 ran in this frame's VM pass) is the field's
// whole: its main loop's C0/00C7 flip, its NMI and its IRQ. MEASURED, the rule's cartridge, playthrough leg 95
// (loc 1BF, the transfer at f641): `$0153` 01 and `$051D` 11 -> 12 on f641, 00 and no step on f642.
// The step's tiles are DMA'd by the IRQ on line 211 and are on the screen in the next frame, like everything else a
// fight uploads (disasm/notes/battle_picture_lags.md): the DMAs of the frame before reach the scene now, this
// frame's are held (fieldTileDmaHoldCb).
```

Above `if (liveHost.frames > 0) { const uint8_t* bm = CtSceneMem7E(f.vm);`:

```
// ...and with the battle's colour math, not the map header's: the arena's lines take CGWSEL/CGADSUB from the shadow
// block the battle's NMI ships ($BE95 CGWSEL CGADSUB COLDATA SETINI, D1/E7BB: HDMA channel 3, CtBattleFxLayerCompose).
// They are the field's until an effect changes them: e.g. the Frog Squash's load clears CGWSEL (CD:0F3F -> 00, the
// sub screen no longer added) and CD/0CF6 puts 02 03 back at its teardown, so a sub-screen glow vanishes through
// the tech. Only once the battle's NMI has shipped them (its first frame still has the field's registers).
// ...and the layer designations: TM/TS from the same HDMA's channel 4 ($BE8D TM TS TMW TSW, D1/E7AF's commit of
// $BE89) and BG3's tilemap from channel 0 ($BC85: BG1SC BG2SC BG3SC BG4SC). An effect's load can rewrite both (Fire
// Whirl, 3C: `$BE8D` 04 13 -> 13 13, `$BC87` 71 -> 7C, CD/0F42..: BG3 to the effect's map), so BG1/BG2 move from
// the sub screen to the main one. BG3 on the effect's tilemap ($7C00 on: battleFxBg3PixelP's window) is the
// compositor's, so the bake leaves it out.
```

Above `if (fieldNmi && f.sd && f.vm)`:

```
// ...and screens: TM / TS as channel 4 ships them every frame, `$7F:1520` / `$7F:1521` -- FD/C1AD copies $0BD7 / $0BD8
// there only inside FD/C124 (the load's C0/28A1), so a later write of the shadows alone is not on the screen. MEASURED
// on the rule's cartridge, playthrough leg 114 (Mt. Woe's summit after Giga Gaia): the fight's return re-decodes the
// header into $0BD7 / $0BD8 = 13 / 00 (C0/0914, C0/A429-A459, f67797) while `$7F:1520` keeps 12 -- TM 12 on every
// line (`ct.exe --hdma`): BG1, the boss's body, is off the screen; the port drew it from $0BD7 (38436 px on f67950).
```

Above `int camx = 0, camy = 0;`:

```
// ---- compose: camera crop + Y-sorted live NPCs (animated) + the player ----
// field_camera_unification.md part G.2: the render camera is a read of the one VM camera, every frame, in
// every mode: camPx = $1D0A*8 + ($1D93&7), camPy = $1D0E*8 + ($1D96&7). The VM (CtSceneCameraTick) maintains
// it (walk with the one-sided deadzone (128,136) + camera edges, the C0/7506 entry rule, the op-0xE7 seek
// at 1 px/f, op-0xE6 drift) from the post-collision request field.c hands it (CtSceneCameraInput). During
// battle the field VM is frozen, so the camera holds at the D8 origin and the terrain and the arena-relative
// combatants share one camera (dossier A.5). The ROM camera never follows a scripted lead move: a scene that
// seems to need it is missing its op-0xE6/E7 effect.
```

Above `int sprDX = 0, sprDY = 0;`:

```
// (No clamp to the canvas: the VM's camera is the ROM's, bounded by the scroll mask the location record gives, and a
//  mask may run past the map -- loc 1B0's record says 64 rows on a 32-row map. What shows there is the map again;
//  fieldBaseAt wraps every canvas read below.)
// The picture's scroll is the HDMA table's word, not the live camera: BG1's HOFS / VOFS reach the PPU through channels
// 1 / 2, whose data FD/C2C1's tail (C5A7 / C6F7) copies from $1D87 / $1D89 into the set it builds ($7F:1508 / 150A, set
// B +4; `$0153` bit 0 set after it = set B built last). A frame whose main loop never reaches C0/00C7 (e.g. a sound
// post holding the CPU in C7/09E5) keeps the last set on screen while the camera code before it already stepped.
// The camera is drawn where the shown word puts it.
```

Above `int fillHold = 0;                                 // (the lines the picture's origin moved up)`:

```
// The bottom lines drawn (a mod, settings.h fillBottomLines): with the ROM's camera at a room's bottom, the last
// line would show the map row just past the room (the next room, or the map wrapping to its top); the SNES never
// shows it (its V-IRQ blanks 211-223). The mod holds the picture's origin instead: the room's last row stays on the
// last line, and the camera's last step down moves the picture no further (the objects, drawn from the same origin,
// move on the screen instead). Only when that row would be one of the mod's lines, and never above the room's top.
// Fights too: their arena is this picture at the camera the fight began on, so the fight draws its screen-placed
// sprites, effects and cursors over the arena raised by the same lines and lowers it back (bRaise, below).
```

Above `{ int be = 0, so = 0, hf = 0, both = 0, mt = 0, st = 0, me = 0;`:

```
// ...unless the room is BG1 over BG2 with BG1's math against a sub screen of BG2 alone (the one setup measured): then a
// row is BG2's pixel at BG2's place and BG1's own pixel (the main screen before its math) at BG1's, mixed here
// (the base draw below). MEASURED on the rule's cartridge, the ending route's e17 f62999 (loc 1DF, Lavos's
// Core): TM 13 TS 02 CGADSUB 01, BG1 at (0,0) on every line while BG2's records wave by -2..2 in both axes
// (`--hdma`); the port kept such rows still (3771 px a picture). BG2 on the sub screen alone (TM 11) is the same mix:
// a layer is scrolled by its own line records whichever screen it is on, and it is the sub pixel of BG1's math.
// MEASURED on the rule's cartridge, playthrough leg 159 (the Core's collapse, f103960-f104360): TM 11 TS 02 CGADSUB
// 01, BG1 the vortex at (0,0), BG2's records the effect program's sines; the port drew BG2 unwaved (6851 px).
```

Above `if (both) { if (mlvl[bi] < (battlePhase ? 1 : 3)) continue; g_objSubMask[i] = mlvl[bi]; g_objSubTop[i] = slvl[`:

```
// (OBJ on both screens: the priority-1 pixels -- BG3's, above every OBJ, and BG1's / BG2's, above an OBJ of
// priority 2 or less. A priority-0 pixel over an OBJ of priority 0 / 1 stays the stencil's, drawSprite --
// on the field. A fight's sprites are plot()'s, each with its cells' own priority (`$99B5 + cmb`), and every
// BG pixel that beats one is in the mask. MEASURED on the rule's cartridge, playthrough leg 67 (Masa & Mune's
// tornado, f32382 on): TM 13, TS 10, CGWSEL 02, CGADSUB 07 on the arena's lines, and the enemy's twelve OAM
// entries go from attribute 38 to 08 -- priority 0, under BG1 and BG2 at either priority; it shows as the sub
// pixel added to the cave's, where the port drew it opaque on top (1474-2066 px a picture).)
```

Above `int bg3Plane = 0, bg3H = 0, bg3V = 0;`:

```
// The caption plane (fieldVramSink, fieldBg3PlaneRow): BG3 from the VRAM image while its tilemap is the WRAM the NMI
// uploaded. Its scroll is the one the bake samples BG3 at (CtSceneLayerOffsets: canvas pixel p shows BG3 pixel p + o3,
// so HOFS = camx + o3x -- for a detached BG3, which op 0x29 makes it, the step counter $1D8F itself). The field runs mode
// 1 with BG3's priority bit ($2105 = 09, `--hdma` bg3prio=1 in scene 05B): priority-0 cells are the back layer, drawn
// here where the bake left the backdrop; priority-1 cells are the front of everything, drawn after the sprites below.
```

Above `if (CtSceneFrameLegsOn() && i != pObj && (CtSceneMem7E(f.vm)[0x1201 + i * 2] & 3) == 3) { actorAf[i] = 0; cont`:

```
// Render from $0F01,X. The ROM's anim drain (C0/CA76 -> C0/CAD9, in CtSceneTick's frame legs) writes each
// object's current OAM assembly frame to $0F01,X every tick, and the OAM builder (oam.c
// CtDecodeSpriteAssembly) reads that byte. With the legs live the NPC frame is the drain's; the host ticker
// (animTickActor, a C model of C0/C98A/CA0F) is the fallback for hosts without the ROM image. (The lead PC is
// drawn from the same byte in its own block below.) $FF is CAD9's "no frame yet" sentinel.
// Class 3 shows what C0/E12A staged: frame 0. A sprite of 24 pieces ($1201,X & 3 = 3) never goes through the
// drain (C0/CAD9's class dispatch rejects it, and so does the CB0A twin at CB2F). Its picture is staged once, when
// op 0x83 loads it (C0/47DC `LDA $1201,X / AND #03 / CMP #03` -> 47E9 JSR C0/E12A, and the reload chain's
// C0/0212): E12A stages the assembly's first frame (`LDA #00 / STA $0F01,X` at E14A, the 0x60 chips from
// `[$1380,X]` at Y = 0 into the $7F:3800 slot and VRAM, the live OAM records $7F:4BC2.. from the offsets at
// Y = $C0, E1CF). The camera-window latch C0/A88D later writes its $FF sentinel to $0F01,X (A902) without
// re-staging, so the cartridge keeps drawing frame 0 under that $FF (e.g. the Dragon Tank's body, loc 01C).
```

Above `if (CtSceneFrameLegsOn() && i != pObj && !(CtSceneMem7E(f.vm)[0x1B00 + i * 2] & 0x80)) { actorAf[i] = -1; cont`:

```
// THE DRAW GATE. The draw pass draws an object on C0/B701's carry alone (C0/B309 `JSR C0/B701 / BCC -> draw / RTS`):
// with n = `$1B00,X` and T = the class's arity, `(n & 7F) < T` with bit 7 clear is SEC -- nothing staged since the
// latch C0/A88D zeroed the counter (A8FD) -- and every drawing arm leaves bit 7 set (the instantiate arm stores 80,
// the reposition arm needs it). So after the tick's draw pass (obj_draw.c CtAnimDrawPass) bit 7 is "on the screen".
// `$0F01,X` is the drain's own byte (its $FF is the latch's "no frame yet", which the commit's equality guard
// CC04 / CF24 / D54C reads, and the battle's staging C0/05E4 copies): the host writes nothing there.
```

Above `const uint8_t* w7o = CtSceneMem7E(f.vm);`:

```
// An occluder is an ordinary OBJ that loses to the BG; it keeps its place in the OAM order. On hardware
// OBJ-vs-OBJ is settled first, by OAM index, and only the winning pixel's priority is weighed against the
// BGs. So a $0F80 prio-0/1 sprite blanks a sprite pixel only where it is in front of it, by the same
// (group, Y) key the draw list is sorted by: it cuts at its own turn in that list; everything painted
// before it is behind it (and gets cut), everything after paints back over the hole.
// The test reads the stored pair, as the anim drain does (C0/CD47..: each unit's attr ORs $0C00,X or $0C01,X), not
// the op-0x8E byte: both bytes below priority 2, and a sprite whose class reads them at all (class 3 takes a fixed
// 2, C0/E4D1). An object with only one such half is drawn below and drawSprite stencils that half's units.
```

Above `if (pl) { order[n] = i; oy[n] = ay; lay[n] = fieldPrioLayer(pv); sten[n] = 0; n++; }`:

```
// `pl` is already the ROM's camera-window test; do not add a second one. CtSceneActor's `placed` is
// $0F00,X, the latch C0/A810 maintains through C0/A88D (and C0/A947 for class 7), and C0/B127, the
// draw-list gate, runs the same four compares: $C3 = $1D0A-4, $C4 = $1D0C+4, $C5 = $1D0E, $C6 = $1D10+5,
// against the object's tile doubled. In pixels: camX-32..camX+CAMW+31 and camY-16..camY+CAMH+47, so an
// NPC entering from below shows its head first.
```

Above `if (f.vm && !CtScenePlayerLoaded(f.vm)) { /* $0197 == 0x80: none */ }`:

```
// The player (lead PC) is drawn unless a script hides him (op 0x91, e.g. the Telepod demo hides Crono as the
// sparkles appear). Use CtSceneActorHidden (a positioned sprite with draw != 0), not placed: scene 1's sleeping
// Crono is drawn by the field engine at px/py while its VM proxy obj2 has hasPos=0 (placed=0).
// A scene with no PC loaded draws no player: the ROM leaves the 0x80 "none" sentinel in $0197 when nothing loads
// a PC (e.g. the pure LOADMON cutscene maps 92 and 240, and scenes 0, 11, 82).
// Note: the gate must not carry an object-count term (`CtSceneActorCount(f.vm) > 1`, used elsewhere in this
// file): scene 0, the boot script, has a single object, and the New Game exit reboots into it.
```

Above `if (CtSceneFrameLegsOn() && f.vm && n > 1 && !(dbg.drawListOff && *dbg.drawListOff == '0')) {   // CT_DRAWLIST`:

```
// The depth is the ROM's draw list, not a Y sort (disasm/notes/field_draw_list_order.md). C0/B2A5-B2C0 walks the
// bucket heads $0E00,Y from $7E down and each chain through $0E81,X, and C0/B334 streams every object into its
// priority group's OAM run, so inside a group the first object walked takes the lowest slot and is in front. The
// bucket is `($0A80,X >> 1) & FE` (C0/A9D6), a four-scanline band of the screen Y, and inside a band the order is
// the chain's: C0/A9CD links at the head, and C0/A810 relinks every live object in index order (A832-A83B) and then
// the party tail, $0199 then $0197 (A846-A867); the last relinked is in front, whatever its exact Y. The VM keeps
// that list while the frame legs run (ct_vm.c, C0/A810's legs), so the key below is the list's own walk. An object
// the list does not hold is not drawn (below). A port-side guard, not the ROM: a malformed chain keeps the frame on
// the Y sort (CT_DRAWLISTDBG names both).
```

Above `int defeatHold = gameOver && !battlePhase && f.vm;`:

```
// Battle compose: in battle the field object layer is replaced by the combatant stance; the module wipes the field
// object arrays at boot (C1:CE04), so no field sprite survives in battle (battle_stance.md addendum (1)). So skip the
// field sprite draw and the occluder stencil pass and draw the stance instead (below). True in the interactive
// battlePhase and on the headless --battletest CT_BATTLESHOT frame (battlePhase is 0 there; btBattleFrame == the
// resolve/shot frame). The map/BG is unaffected.
// The defeat sequence C0/02A0 shows the fight's last sprites. Its passes draw nothing of the field's (no C0/00BF: no
// C0/A810, no drain, no draw pass), so the OAM the NMI keeps uploading is the battle's last, less the four entries
// C0/18C1's C0/B262 hides: the fallen party and the enemy as the fight left them, over the field C0/0905 restored.
// So in the wait the port draws the combatants and none of the field's objects, effect layers, cursors, numbers or HUD.
```

Above `if (wideW > CAMW && f.vm && !battleCompose)`:

```
// The widescreen's own objects (a mod). The ROM latches an object ($0F00, C0/A88D) only inside the camera's window
// plus two tiles each side; one outside it is not drawn, not animated and holds no palette or OBJ slot. Wider sides
// would have objects pop in at the window's edge, so an object that is live ($1100 bit 7 clear, $1A81 shown: A88D's
// two gates) and stands only in the extra columns is drawn here, behind the ROM's own, in the sprite's own colours
// (no slot to read). It animates by the port's model of the ROM's ticker (animTickActor) on a play state of its
// own. Picture only: nothing is written (no $0F01, no "anim finished"). Gated on the wide picture, not on the
// view's place in it (at a room's edge the camera clamp stands the view at x 0).
```

Above `if (sx > wideX - 24 && sx < wideX + CAMW + 24 && !shown) continue;`:

```
// The window's own band is the ROM's decision, but by its latch, not this pixel test: C0/B127 latches by tiles
// and a frame after an object walking in from the sides crosses into the band, so one the sides drew last frame
// stays theirs until the ROM latches it. An object the ROM has not latched, whose sprite cannot reach the 256
// view (24 px either side of its foot), is the sides' whatever the band says (the ROM's two tiles end short of
// 32 px).
```

Above `if (!winOn) continue;`:

```
// An occluder only loses where BG1/BG2 are on screen, and a window can take them off it. The PPU's
// layer order is a list of (layer, priority) slots; the field's is mode 1 with BG3's priority bit (BGMODE 09,
// C0/EA7D; snes/ppu.c's actMode 8): BG3.1, OBJ3, BG1.1, BG2.1, OBJ2, BG1.0, BG2.0, OBJ1, BG3.0, OBJ0,
// backdrop, so an OBJ priority-0 pixel is beaten by BG1/BG2 at either priority and by BG3 at either too
// (BG3.1 by the foreground pass; under BG3.0 it is still drawn here -- no case measured). A layer a window
// masks off this pixel is not in the list at all, so inside the Telepod iris (W12SEL=0x22 hands window 1
// to BG1 and BG2) the priority-0 swirl wins and the gate shows. So: stencil the pixels the BG still owns
// (above), and draw the ones the window took from it; the clip below is that same window, which is why
// the occluder falls through into the ordinary sprite path.
```

Above `int am = 0, ai = 0, ail = 0, alp = 0, ast = 0, agen = 0, pfa = pfac, pmv = (dx != 0 || dy != 0);`:

```
// Player field anim mode (the ROM's $1680 anim mode for the lead PC). The collision clamp C0/8A6D
// only zeroes the velocity accumulator ($1D2E/$1D30) on a wall; it never touches the anim state,
// and the phase advance C0/C98A cycles on the state class $1100 + timer $1601, not on whether the
// position changed. The mode:
//   0    idle (static)                            -- no input
//   1    walk          (C0/5614)                  -- a direction held (moving or blocked: a
//                                                     walk into a wall keeps the walk cycle)
//   6    run           (C0/5614, $00F8 bit1 set)  -- a direction held + run, moving
//   0x17 run-into-wall head-shake (C0/A246 0x17)  -- run held but blocked
//   0x21 idle blink    (C0/A1F7 0x21)             -- idle past the random idle timer
// These anim indices live in the sprite's anim-set (sprites.py: 0/1/6/0x17/0x21 all present);
// mode 1 below plays the chosen anim by index (its real ROM frames + delays).
```

Above `if (f.vm && ctlLocked && CtSceneActorCount(f.vm) > 1) {`:

```
// Use the script's anim for the lead PC whenever control is locked (a cutscene). The ROM's rule is
// $011F alone: the player controller (C0/8833) drives the lead's $1680 anim only when control is
// active; while locked it does not run, so the script's last-set anim mode/frame holds, even between
// script beats (no fn executing; e.g. a pose set by a fn that returns at once). Unlocking (E3 01)
// hands the anim back to the controller.
```

Above `int d34 = g_collRam[0x1D34];                    // 9E88 LDA $1D34 / 9E8B BEQ ->9EAF`:

```
// C0/9E84's first arm (9E88-9EA3), ahead of the $9FF7 direction table: the tile-mode override
// (disasm/notes/field_ladder_anim.md). `$1D34` is the tile side-channel the collision commit hands out
// (C0/9D6A `LDA $5E / STA $34`, DP=$1D00): C0/9BDD sets `$5E = 4` for collision shape 30, the ladder
// (and clamps that frame's step to +/-$10), and C0/9D8C ORs in `$08` for a conveyor tile.
// `LDA $1D34 / BEQ ->9EAF` skips the arm on a plain tile; `BIT #04 / BNE ->9E95` splits it:
//   bit 2 set (ladder) -> `LDA $1D2D / BEQ ->9EA4`. With vertical intent the BRL at 9EA1 takes the
//     A254 tail = anim mode $1B, the climb. Without, 9EA4 zeroes the phase $1681,Y and timer $1601,Y
//     and leaves $1680 alone, so the ticker re-advances to step 1 every frame and the pose pins there.
//   bit 2 clear (conveyor) -> `INC $E5` (9E91) and fall into the table; $E5 is the term the run tail
//     C0/A18C reads to pick run over the head-shake. Not reachable in this host: fieldTileFetch
//     rebuilds prop1 from the packed collision plane with bits 4 and 6 only, so 9D6E's conveyor
//     selector `$5A & 0x0C` is always 0 and $1D34 never gets bit 3 (an asset gap).
```

Above `int leadSpr = 0;`:

```
// The sleeping player draws as his animated sprite (the toss anim AA 17);
// the blanket/headboard BG hides his body per-pixel via foreground priority (the
// SNES Mode-1 rule: BG1/BG2 prio-1 tiles draw over OBJ-priority-2 sprites), and
// the hair shows through the BG gap. No display override -- that froze the toss.
// The lead is the object $0197 names, an object like any other: the ROM draws it with the graphics its own
// character's load put in its record (the sheet of $1101,X), not with Crono's. After his fall the lead is
// another character's object -- playthrough legs 123-136, Marle's object 2 -- and the sheet and the anim set
// are hers (the cartridge's end pictures of legs 132 and 136; the port drew Crono's frames in her palette).
```

Above `int tf, bf, tp, bp;                               // tp/bp = the OBJ priority 0-3 of each byte`:

```
// The lead's OAM priority is its stored pair, $0C00/$0C01,X (X = the lead's obj * 2), as the OAM builder reads it
// (C0/CE84 / CE8F; src/render/oam.c). Its writers are the ROM's: the loader's 2020 (C0/453B), op 0x8E (C0/4C74: its
// nibbles, or the tile when auto), the placement ops (C0/4B98..), C0/9DC3 at the load (the arrival tile, for all
// three PCs), the step commit C0/9D62 (the tile each step lands on), the mover's tile change (C0/ADB6) and the
// restores (C0/A2BD). The top half comes from bits 0-1 of op 0x8E's byte (C0/4CB7-4CC8). Priority 3 ($30) = in
// front of the BG priority-1 foreground; below it, behind.
```

Above `{ uint8_t lp0, lp1;`:

```
// ...as the lead's template took them, like every object's below (obj_anim.c CtAnimShownPrio): the step commit's
// store (C0/9D62) is on the screen only from his next template. MEASURED on the rule's cartridge, playthrough
// leg 26 (walking up into a door; from the state cut on f7200): `$0C02` / `$0C03` = 20 20 on f7270 while his
// four pieces, OAM 36-39, still carry attribute 3A -- priority 3, in front of the door frame's priority tiles
// (words 71xx / 31xx) -- on pictures f7272-f7275; the port put him behind them (23 px each).
```

Above `int pPv = (f.vm && CtSceneActorCount(f.vm) > 1) ? CtSceneActorPrio(f.vm, pObj) : 0x80;`:

```
// The lead PC is not exempt from his own priority pair: the ROM parks the PC at OBJ priority 0 and lets the
// window decide, as it does for the swirl (the occluder rule at the draw list). Around the Telepod, the
// departing and the arriving lead are set to $0F80 = 00 / $0C00/$0C01 = 00/00, so the iris reveals the
// arriving PC as it opens, and the script promotes him to priority 3 ($0F80 33, pair 30/30) after.
// The pair is read per unit: drawSprite stencils a priority-0/1 pixel back to the map wherever the window has
// not taken BG1/BG2 off it. pOccl is the trace's "both halves".
```

Above `double dpx = px, dpy = py;`:

```
// A frame whose main loop stops in a sound upload never reaches its integrate: C0/881E (the controller, the
// camera's step) runs before the event pass, the lead's `$1800/$1880 += velocity` (C0/AAFD, from C0/A810 at
// C0/00D3) after it, and a script's `JSL C7/0004` inside the pass holds the CPU until the upload ends (then
// FD/C2C1, then A810). The host's (px, py) takes the step on the first frame and the VM commits it on the
// resume, so the picture is drawn from the words.
```

Above `int tp, bp;                                            // each byte's OBJ priority 0-3 (drawSprite, per unit)`:

```
// The op-0x8E byte is the auto switch: $0F80 bit 7 chooses which of two sources fills $0C00/$0C01, in each of
// the three routines that write the pair:
//   C0/4C74 (the op-0x8E handler itself)  `STA $0F80,X / BIT #80 / BEQ ->4CB7`
//   C0/4C42 (the loader's re-derive)      `LDA $0F80,X / BPL ->4C6F` (skip = keep the byte's)
//   C0/AD90 + C0/ADFA (the mover's)       `LDA $0F80,Y / BPL ->ADD7`
// bit 7 set   -> auto: the foot tile's prop1/prop2 bit 6 (C0/4C8B-4CA8: 0x20 | (prop & 0x40) >> 2).
// bit 7 clear -> fixed, from the byte's own nibbles (C0/4CB7-4CC8, C0/ADD7-ADE8):
//     $0C01 (bottom half) = pv & 0x30        $0C00 (top half) = (pv << 4) & 0x30
//   i.e. the low nibble is the top half's priority and the high nibble the bottom half's;
//   value 3 (-> 0x30) = OAM priority 3 = in front of BG prio-1 foreground tiles, 2 = behind.
// The render reads the stored pair ($0C00 top, $0C01 bottom), as the lead's does above, since other writers
// (C0/9DC3, the restores) can change it after these.
```

Above `int fgSkipped = 0;`:

```
// (In a fight the pixel under a screen position is the map's at that row's scroll records -- arenaD, the shake: the
//  map above is drawn through it, and the priority tiles are the same layers' on the same lines. MEASURED on the
//  rule's cartridge, playthrough leg 102 (the Tyrano Lair's hall, loc 12A, a fight whose arena shakes: the records
//  `$BC89..` / `$BD09..` are (00B0, 0040 + 0..7), a new amount every two to four frames): the skull door at the top of the
//  hall, priority tiles, moves with the floor on every picture; the port's stood still -- 132-624 px a picture.)
```

Above `{ int lw = 0, lh = 0; const uint8_t* ml = NULL; const uint8_t* sl = NULL;`:

```
// BG3's priority-1 pixels are above EVERY sprite: the field's BGMODE is 09 on every frame (the NMI's C0/EA7D `LDA
// #09 / STA $2105`, the only BGMODE write in bank C0: mode 1 with BG3's priority bit), so BG3.1 > OBJ3. They are
// re-drawn from the base over the sprites, the front (priority-3) ones too -- but for a pixel a sprite was mixed
// into as its sub pixel (g_objSubDone), in either setup: OBJ on both screens, or on the sub screen alone (the
// 2300 A.D. rooms' dust, TM 04 / TS 13 / CGADSUB 44, and Manoria: the whole room is seen through BG3, and the
// sprites with it). MEASURED, the rule's cartridge, Magus's lair (loc 0A5, playthrough legs 87
// / 88: TM 17, TS 00, CGADSUB 00): the bats are OBJ of priority 3 (OAM 16-23, 40-71) behind the dead trees'
// silhouettes, BG3 priority-1 tiles, and show only where a tree lets them; the port drew them whole over the trees
// (299 px from either leg's end state, at every lag).
```

Above `if (f.vm) tbAnim = CtSceneMem7E(f.vm)[0x0127];`:

```
// ---- dialogue box overlay: decision box (cursor) or line-scrolled text (typewriter) ----
// The band is this iteration's $0127. The window is HDMA (textbox.md, "Window geometry"), and the tables are built
// by C0/00C7's `JSL FD/C2C1` (FD/CFCF or FD/D27E by $0153's table set, both `LDA $0127`) after C0/00A4's box machine
// has stepped the ramp in the same main-loop iteration (C0/1FFF `INC $27`, C0/2036 `DEC $27`). tbAnim was read above,
// before CtSceneTick ran this frame's machine, so it is read again here.
```

Above `uint8_t endFeetField[sizeof g_battleEndFeet];`:

```
// ---- Battle combatant stance: draw the combatant OBJs over the frozen field BG, replacing the suppressed
// field sprite layer (battle_stance.md part 2). Drawn after the brightness fade so the pixels are emitted
// as they are; the HUD strip (below) then draws over its bottom region. Same $7E image the shot/HUD read.
// Present for the whole battle (the strip's 82-frame settle gate is its own slide-in, not the stance's).
// Not ported here: the entrance morph and attack anims (S5). liveHost carries the action-feedback state
// (battle_actionfx.md): the attacker skeleton offset and the target hurt-flash swap (read inside
// battleStanceRender); the damage-number popups (battleFxPopupsRender) draw above the stance and below the HUD.
// After the ack the page is the field's: the composition reads the fight's last feet (g_battleEndFeet) for its span.
```

Above `if (g_objSubOn && f.sd) {`:

```
// ...and the BG pixel a sprite is the sub pixel of (g_objSubMask, built above from each pixel's own place) is
// the block's too: the PPU applies the mosaic per BG before priority, so the pixel on top of a block's every
// column is its first column's on the anchored row -- its layer, its priority, its colour. MEASURED on the
// rule's cartridge, playthrough leg 65 (Denadoro, loc 092: a room under BG3's mist, TM 17, TS 13, CGWSEL 02,
// CGADSUB 64 on the arena's lines; the party runs from a fight): from f28120 the block over Marle's back is
// BG3's priority pixel and she is its sub pixel, half the colour -- (110,56) 16,3,0 -> 8,1,0 with the mist faded
// to black -- where her own place has no mist and the port drew her whole (101-400 px a picture, f28060-f28229).
```

Above `if (g_objSubBoth && g_objSubDone[(size_t)y * g_fw + x]) continue;`:

```
// (the sprite under it is its sub pixel, mixed -- with OBJ on BOTH screens: the tile is the main screen's and
//  the sprite showed through it. With OBJ on the sub screen ALONE the tile is on the sub screen with the
//  sprite and beats it there like anywhere: the sub pixel is the tile's. MEASURED on the rule's cartridge,
//  playthrough leg 43 (Arris Dome's info centre: TM 04, TS 13, CGWSEL 02, CGADSUB 44, the room seen through
//  BG3): Marle fallen, OAM 4-7 at y 159, attribute 2E, over BG1 tiles of priority 1 -- not on the picture,
//  where the port showed her whole: 391 px on f600, 231 on f620.)
```

Above `memcpy(fb + ((size_t)y * CAMW + x) * 3, bArenaFb + ((size_t)y * CAMW + x) * 3, 3);`:

```
// The tile's pixel is the arena's as composed, not the raw tile: a priority tile is a BG1 / BG2 pixel
// like any other to the rows' colour math. Measured on the rule's cartridge, GATO's song (gato_wait,
// f1049-f1230): the beam -- BG3 on the sub screen added to BG1 / BG2, CGADSUB 03 -- tints the tree's
// canopy and the tent's edge at the top of the cone, where the raw tiles left 443 px a picture
// (lines 0-14, x 150-185) untinted. The port's BG3 map and tiles are the cartridge's VRAM word for word.
```

Above `{ int lw = 0, lh = 0; const uint8_t* lcov = (f.sd && !dbg.noFg) ? CtFieldSceneCoverage(f.sd, &lw, &lh) : NULL;`:

```
// ...and a cell of OBJ priority 0 or 1 is behind EVERY BG1 / BG2 pixel, the low-priority tiles' too (mode 1: OBJ3 >
// BG1H > BG2H > OBJ2 > BG1L > BG2L > OBJ1 > BG3H > OBJ0 > BG3L): it shows only where the main screen has neither --
// the backdrop, BG3, or where a window took the layers away. MEASURED on the rule's cartridge, playthrough leg 159
// (the Lavos Core calls its bits back): `$99B8` / `$99BC` 00 from f65310 -- the two enemies' attribute 08, OBJ
// priority 0 -- with TM 11 and no window until f65408: they are not on the picture until the discs open on the
// backdrop; the port drew them over BG1 (1822 px on f65400).
// With OBJ on the sub screen ALONE (TM without OBJ, the math on) the cell is a sub-screen pixel, so it is the SUB
// screen's BG pixel that beats it: an OBJ of priority p loses where the sub screen's top BG pixel is above it
// (CtFieldSceneObjLevels' level > p). MEASURED on the rule's cartridge, playthrough leg 22 (Manoria's cathedral,
// the fight's boot f1143-f1195: the field's last OAM): TM 04, TS 13, CGWSEL 02, CGADSUB 24 -- object 10's cells
// (OAM 104 / 106, attribute 03: priority 0, the Naga-ette parked under the right-hand nun) are under BG1's carpet
// on the sub screen and not on the picture; the main screen has only BG3 there, and the port drew them (34 px).
```

Above `if (battlePhase) {`:

```
// ---- Battle HUD strip overlay (interactive): drawn over the composed (frozen) field from the frame the strip's
// iris arms (battle_hud_band_anim.md): CtBattleHudRender clips to the band $CA1E/$CA1F describe; the ROM shrinks
// the gap above and the gap below by one line each per step, so the strip irises about its centre. Before the
// arm installs the animator's preset, the boot's preset 08 has no strip entry and CtBattleHudRender draws nothing.
// Phase 1 (command) is state-driven below; CT_BATTLEHUD_PHASE overrides. Never drawn outside battlePhase.
```

Above `{ const char* fp = getenv("CT_BATTLESHOT_FIELD");`:

```
// battle_entry_camera.md D.1 test surface (opt-in): a plain --battletest run resolves the whole fight
// synchronously (CtBattleRun, battlePhase stays 0; fieldBattleConsumer's `interactive` branch), so it never
// exercises the arena-origin camera above; only an interactive entry (no --battletest/--selftest, e.g.
// --loadwram at a pre-D8 frame) sets battlePhase=1 and reaches here. `fb` is the normal per-frame compose
// (field bg at camx/camy, then the combatants). Independent of the headless battleShotAtCb/CT_BATTLESHOT_AT
// hook. CT_BATTLESHOT_FIELD=<path> [+ CT_BATTLESHOT_FIELD_AT=<frame>, default: every armed frame, last write
// wins] dumps this composed frame.
```

Above `{ const char* rp = getenv("CT_RETURN_PROBE_AT");   // frames after the battle resolves (robust to fight length`:

```
// ---- Post-victory return probe (battle_forest_return.md AD.5 step 6): after an interactive battle hands
// back (battleResolved) and the field has resumed and the follower regroup has run, snapshot the return
// state CT_RETURN_PROBE_AT frames past the resolve: control restored (CtSceneExplore = $011F), enemies gone
// (placed actors counted), clean exit (reaching here = no hang). Env-gated and exits (the interactive mode
// has no --frames cap); the --battletest path does not see the interactive resume.
```

Above `if (battleTest && btBattleFrame && btBattleFrame == frameNo) {`:

```
// ---- --battletest: CT_BATTLESHOT=<out.raw> dumps the composed battle-mode frame (CT_MENUSHOT's
// [u32 w][u32 h][RGB] format) on the frame the battle resolves (the staged WRAM at $29BF/$2980/$5E2D+ is
// still valid after the module). Phase from CT_BATTLEHUD_PHASE (default 0). Gated on the env being set;
// frameNo is monotonic, so this fires once. btBattleFrame's "not yet" sentinel is 0, so frame 0 is
// excluded explicitly (as the site that sets it does with `frameNo ? frameNo : 1`).
```

Above `uint8_t* bs3 = CtSceneMem7E(f.vm);`:

```
// State-driven phase, keyed on $95D5 != 0xFF (battle_hud_render.md addendum 3 sec. D + addendum 4 sec. H:
// neither gate references $A013, and the layout is the command 3-box including during target-select), as
// the live-overlay site above. At the DEBUGEND=60 resolve the intro (80) has not finished, so $95D5=0xFF ->
// phase 0; a real HP-kill victory also leaves $95D5=0xFF -> phase 0; a held no-input command leaves $95D5 =
// a PC -> phase 1. CT_BATTLEHUD_PHASE overrides.
```

Above `if (!inWorld && (seqId < 0 || !seqOpen) && ldrCur < 0 && nameId < 0 && !atbGate &&`:

```
// ...and so is the load screen (menu mode 0 / screen $0E): the ROM's shell blanks the field and runs its own
// program (C2/8000 forces INIDISP $80 at 28023 before it draws anything), so it is a full-frame modal, not an
// overlay. A parked $C3 sequence is a full-screen modal too: C0/3FBB has already ramped the field to black and
// C0/3FD6 reset the stack before the overlay took over, so nothing of the field shows behind it.
// ---- The field's V-IRQ force blank: scanlines 211..223 are black on hardware ----
// C0/0B44 `LDA #00D3 / STA $4209` sets VTIME = 211 at the field's init and every NMI re-arms the V-IRQ
// (C0/EA78 `LDA #A1 / STA $4200`). The handler C0/ECCC waits for that line's H-blank (`LDA $4212 / BIT
// #40 / BEQ`) and writes INIDISP := $80 (ECF2-ECF4), force blank, unless $010F bit 7 is set (ECD5
// `LDA $00010F / BMI ->ED0C`); the NMI restores the brightness $0119 at vblank (EC4E-EC55). The battle's
// own IRQ D1/FE97 does the same (FEB8 waits for H-blank, FEC1 `STA $2100` with #80; VTIME is never
// rewritten). The ROM uses those 13 blanked lines for its VRAM work (ED15 / FD:FFFD). The overworld and the
// C2 program's screens (naming, the ATB selector, the menu) have no such IRQ and show all 224 lines.
// Applied after the whole composition and before the overlays that replace the buffer (the $FD sequences,
// the loader screen), so the selftest hash and the on-screen frame carry it alike.
// (A mod, settings.h fillBottomLines: the player may have those lines drawn like the rest. Interactive runs
//  only: the suite never reads the settings.)
// (A $C3 sequence's op 0xFF ramps $0119 down inside the field's program first, C0/3FC1 `DEC $19 / ... / JSR C0/EC60`:
// the NMI re-arms the V-IRQ on each of those frames, so the blank stands until the sequence opens. MEASURED on the
// rule's cartridge, playthrough leg 47 (Lab 32, f321-f335): lines 211-223 black under the ramp; the port drew them.)
```

Above `const uint8_t* v = fb + (size_t)y * CAMW * 3; const uint8_t* wv = g_bWorld + (size_t)y * CAMW * 3;`:

```
// (the camera stopped at the room's edge: the world -- the arena, the fighters -- where it stands, the boxes and
//  the HUD at the middle; under a box the world is the view before the boxes)
// (the HUD band's rows: the view drew its arena there unmoved -- the HUD covers it in the 256 picture -- but beside
//  the HUD it shows, so where nothing was drawn over that arena (the world still the canvas before the combatants)
//  the world is the wide arena's, which moves with the shake: g_bwBand)
```

Above `if (f.vm && getenv("CT_OBJDUMP")) {`:

```
// CT_BAGDUMP: the shared inventory + the purse, the output of the seven script opcodes that call
// $C1:8003 (0xC7/0xC9/0xCA/0xCB items, 0xCC/0xCD/0xCE gold; vm_ops_vars.c CtVmItemFamily). $7E:2400 is the
// id array and $7E:2500 the parallel counts (C1/D005), $7E:2C53 the 24-bit LE gold (C1/D0A2). A
// script's item grant has no other headless signature; famops counts the ops that ran.
// CT_OBJDUMP=<n>: the per-object facing + tile from the ROM's arrays: $7E:1600,X (facing),
// $7E:1801,X / $7E:1881,X (tile x/y), obj*2 strided. This is what the face-toward ops 0xA8/0xA9 and
// the party-slot table $0197 produce; a facing is not in the frame fnv unless the sprite is on screen,
// and `selftest: playeranim` reports the lead only.
```

## src/core/room/ct_vm.c (rc_vm_2.py)

Above `for (int n = 0; n < count; n++) {`:

```
// $7E image mirror: $1100,X move mode and the party-slot -> object table $0197/$0199/$019B (written by the
// PC loader C0/426A; read by C0/024C's lead-cell record, C0/0715's defeat-pose staging and field.c's
// C0/1770 battle transfer). CtSceneSeedFromWram overwrites it when used.
// A later object's fn0 may kill an earlier one (C0/6254 `STA $1100,X = 80` after that object's own fn0
// ran), so the kill is carried over here rather than writing the earlier mode back.
```

Above `for (int n = 0; n < count; n++) {`:

```
// Op 0x88 colour-effect visibility gating. Effect sprites (e.g. the Telepod vortex, 94/95) load and
// position at init with no palette; op 0x88 (C0/4892) paints them during the cutscene. The port skips
// op 0x88's palette load and bakes the colours into the sprite, so it marks the emitter and any
// positioned object on its init tile as colorGated, and CtSceneActor draws them only while the effect
// is active (colorFx starts 0). Stand-in for the palette load (not ported).
// The emitter is an object whose script loads a full palette with an op 0x88 blob (cmd 0x80-0x8F). The
// ref form (cmd 0x20-0x5F) tints a normally visible sprite and is not gated; PC sprites (0-6) never are.
```

Above `gLoadPostObjsLeft = 0;`:

```
// Scene-entry hook: the load runs obj 0's function 1 (flag-gated E4 room states: opened doors, ...)
// through C0/595C, called at C0/56C8 right after the init runner C0/5709:
//   595C REP / STZ $6D / LDA $7F2003 / TAX         obj0's slot-1 pointer, $6D = 0
//   5967 LDA $7F2001,X / BEQ ->597C                the 00 terminator ends it (not executed)
//   596D TXY / ... / JSR ($5D6E,X) / BRA ->5967    every other op, whatever carry it returns
// It ignores the carry, so an op that ends a visit (CLC) does not end this run. A handler that parks
// (IP unchanged) would spin C0/595C forever; the port stops there instead. The runner is
// CtSceneRunObj0Slot1, also called by the menu exit and the battle return.
```

Above `{ int ty = w[0x1100 + x], id = w[0x1101 + x];`:

```
// The sprite's identity, likewise from the seed: every loader keeps its id operand in `$1101,X` -- C0/448A (op 0x81,
// `$1100,X` = 3), C0/4564 (ops 0x82 / 0x83 through C0/4557: 4, and 5 -- 6 when the second operand's bit 7 is set,
// C0/47F0). The prescan ran fn0 on a fresh cartridge's `$7E`, so a scene that picks its sprite from the party's
// levels took another arm: the End of Time's master (loc 1D1, object 10: `83 E0` up to level 9, `83 E1` to 19, ..)
// was drawn as E0 from a state that says `$1114` / `$1115` = 06 E1 (playthrough leg 56: 505-623 px on every picture).
```

Above `{ static int drwOn = -1; if (drwOn < 0) { const char* e = getenv("VMDIFF_DRAW"); drwOn = e && *e != '0'; }`:

```
// VMDIFF_DRAW=1: compare the `draw` field against the ROM's predicate (off by default, like VMDIFF_ACT):
//   C0/B0F1  STX $6D / LDA $1100,X / BMI ->B11A / CMP #07 / BEQ ->B11A   ; class skip
//   C0/B0FC  JSR C0/B127 / BCC ->B11A                                    ; carry clear = not drawn
//   C0/B127  LDA $1A81,X / BEQ ->B190 / BMI ->B190                       ; hidden / removed
//            ...then the camera-window test; B190 = CLC / RTS
// The same head gates the drain visit (C0/CAE2, C0/CB12) and the activation pass (C0/A894). `draw`
// encodes $1A81,X: 0 shown -> $01, 1 hidden -> $00, 2 removed -> $80 (C0/4CD5 / 4CE0 / 4CE6 -> C0/4CD9).
// The field is compared, not the mirrored byte, which the write-mask compare already covers.
// The guard is the ROM's class skip: $1A81 is never cleared by a load (wram_load_census.md), so an
// unloaded slot ($1100 bit 7) keeps the previous scene's value and is not graded.
```

Above `static int wmIsStack(uint32_t a) { return a >= 0x7E0508u && a < 0x7E0700u; }`:

```
// The byte census: lists the unmodelled bytes (the oracle changed them, the port never claims them) on the
// same condition CtVmWmaskStats counts, folded into runs. Excluded (harness-injected) bytes are listed with a
// label rather than filtered. Runs break on a gap or on a change of the excluded flag. Callable from both
// ct.exe's --vmdiff (field VM alone) and CT_FIELDLOCK (the live engine's $7E image).
// $0508-$06FF is the 65816 stack (also excluded by --bootcheck): the port has no hardware stack.
```

Above `static int camS8(uint8_t v) { return (v >= 0x80) ? (int)v - 256 : v; }               // signed byte`:

```
// ---- Field camera (disasm/notes/field_camera_unification.md) ----
// The ROM has one field camera: the DP=$1D00 scroll ($1D0A/$1D0E coarse 8 px units, $1D93/$1D96 phase 0..15;
// rendered scroll camPx = $1D0A*8 + ($1D93&7)), updated per frame by the player-controller chain C0/881E and
// read by battle staging and the PPU. field.c/player.c own the collision half (88E5 -> 88EE -> 8A6D -> 9175,
// leaving the request in $1D2E/$1D30); this tick owns the camera tail: C0/99DE gate (deadzone, edges) ->
// C0/91AC seek/auto -> C0/93E1 accumulate and commit. All state lives in mem.s[$1D..].
```

Above `uint8_t bgF[4] = { 0, 0, 0, 0 };                     // BG2's and BG3's crossings: $74 (down), $75 (up), $76 (`:

```
// C0/9252-92C8: BG2 and BG3, the same accumulate. A layer whose bit is set in $1D36 is detached: it takes
// its own speed ($37..$3A, from the map header) and its op 0xE6 drift ($26..$29) but not the camera terms
// $2E/$30 and $4E/$4F.
//   9252 LDA $36 / BIT #02 / BEQ ->926E
//   9258 $3D = $37 + $3D + $26         ; 9262 $3E = $38 + $3E + $27        (detached)
//   926E $3D = $2E + $37 + $3D + $26 + $4E ; 927E $3E = $30 + $38 + $3E + $27 + $4F
//   928E LDA $36 / BIT #04 ... the same for BG3 into $3F/$40 from $39/$3A and $28/$29
// Every add is an 8-bit `CLC / ADC`, so the sum wraps (the uint8_t cast).
```

Above `static const int acc[4] = { 0x1D3D, 0x1D3E, 0x1D3F, 0x1D40 };`:

```
// 9312-93D0: extract whole pixels exactly like BG1 below (>>4 of the magnitude, the signed nibble
// kept), then C0/9579-977x step each layer's counter one per pixel: `LDX $8D / INX / STX $8D`.
// The phases those loops keep ($94 / $97, $95 / $98) are stepped below, with the crossings they flag.
// ...and its phase ($94 / $97 BG2, $95 / $98 BG3: X / Y), which names the layer's crossings to the edge streamer:
//   950F (BG2 X+) LDA $94 / CMP #0F / BNE / LDA $35 / BIT #02 / BNE / LDA #02 / TSB $76 / LDA #FF / CMP #07 / (the
//        same) / LDA #07 / INC A / STA $94             9545 (X-): at 00 and 08, TSB $77, DEC A
//   9579 / 95AF (BG2 Y+ / Y-): $97, $74 / $75          96B7 / 96ED / 9721 / 975F (BG3): $95 / $98, bit #04
// A layer built from the map ($1D35's bit) steps its phase and flags nothing. BG1's committers below STORE their
// flag (`LDA #01 / STA $76`) and run first in the ROM, so these bits are OR'ed in after them (bg74..bg77).
```

Above `if (i < 2 && (s[0x0BC9] & 0x80)) {`:

```
// The half-camera map mode steps BG2 on a 32 px phase. 93F5 `LDA $0BC9 / BMI ->9408` swaps BG2's four committers:
//   C0/95E3 (X+) per pixel: old = $94; == 1F -> INC $12 / INC $14 / TSB $76 #02 / A = FF; == 0F -> the same, A = 0F;
//        INC A / STA $94 / AND #01 / BNE -> skip / LDX $8B / INX / STX $8B
//   C0/9619 (X-): old == 0 -> DEC $14 / DEC $12 / TSB $77 #02 / A = 20; == 10 -> the same, A = 10; DEC A / STA $94 /
//        even -> DEX $8B        C0/964D / C0/9683: the same on $97, $16/$18, $74/$75 and $8D.
// So the counter moves on every other pixel of BG2's motion (half the camera). BG3 keeps its ordinary
// committers (96B7..), and no normal arm needs the phase for its counter.
```

Above `if (i == 3) s[0x1DFB] = (uint8_t)(s[0x1DFB] + 4 * w);`:

```
// BG3's vertical committers also move the window wave's phase: C0/9721 (down, $4C pixels) `INC $FB` x4 and
// C0/975F (up, $4B pixels) `DEC $FB` x4, per pixel, ahead of `LDX $91 / INX|DEX / STX $91` -- the wave rides the
// layer's rows (the horizontal ones, C0/96B7 / 96ED, and BG2's leave it alone). FD/C5E2's own step comes on top.
// MEASURED, the rule's cartridge, Death Peak's snow (loc 0F6, BG3 two pixels up a frame; PEEK_WRITEWATCH=1DFB:1):
// eight `DEC $FB` a frame (C0/9768..976E twice) and the builder's INC, DB -> D4 -> CD -> C6; the port stepped +1.
```

Above `static void layerHalfWindow74AC(uint8_t* s) {`:

```
// C0/A385-A4FB, the location load's layer-scroll setup from the decompressed map header at $7E:B500
// (md[0..5]). DP = $1D00. Three bytes decide whether BG2/BG3 scroll on their own:
//   A385 LDA $7EB501 / STA $50                         ; md[1]
//   A3A7 LDA $50 / BIT #20 / BNE -> LDA #04 / STA $36   ; bit $20 -> BG3 detached from the camera
//        (else STZ $36) ; A3B5 BIT #10 / BEQ / ORA #02  ; bit $10 -> BG2 detached
//   A459 LDA $36 / STA $35
//   A45D LDA $7EB502 / BEQ ->A4AD                      ; md[2] -- BG2's own speed, when non-zero:
//        AND #07 / BEQ / TAY / LDA #01 / (DEY/BEQ/ASL A/BRA) / STA $37   ; X = 1 << (code-1)
//        BIT #08 / BEQ / LDA $37 / EOR #FF / INC A / STA $37              ; bit 3 = X negative
//        AND #70 / BEQ / LSR*4 / (same) / STA $38                          ; Y code, bit 7 = Y negative
//        A4A5 LDA $35 / ORA #02 / STA $35
//   A4AD LDA $7EB503 ...                                ; md[3], the same encoding -> $39/$3A, $35 |= 4
// Speeds are signed 4.4 px per frame, consumed every frame by C0/9252/928E (camCommit93E1). Example:
// loc 0AD md[2] = $56 -> $1D37 = 20, $1D38 = 10, i.e. (+2,+1) px per frame.
// C0/74AC-74C5, run by the entry (74A6) after 7506/7553 when $0BC9 is negative: BG2's streamer window at half
// the camera, `$12 = ($0A >> 1) & FE`, `$14 = $12 + 20`, `$16 = $0E >> 1`, `$18 = $16 + 1C` (chip units).
```

Above `void CtSceneLayerOffsets(const CtScene* sc, int* bg2x, int* bg2y, int* bg3x, int* bg3y) {`:

```
// BG2/BG3 sample offsets relative to the camera, in pixels (disasm/notes/field_bg_tilemap.md). All step counters
// start at 0 on a load. The load's tilemap build decides a layer's origin by $1D35 (C0/78EC BG2 / C0/7CB5 BG3,
// `BIT #02` / `BIT #04`): set, the map itself is uploaded from metatile (0,0), so map pixel = counter; clear, the
// 32x32 window at the entry camera, so map pixel = entry camera + counter. The HDMA scroll tables hold the step
// counters themselves (FD/C1EE channels $0F/$11). $1D35 = $1D36 (detached) OR has-own-speed (A4A5/A4F5).
// The field crops one canvas at the camera, so a map-built layer's offset is counter - camera.
```

Above `static int ctPubCounter(const CtScene* sc, const uint8_t* s, int live, int tab, int bg1, int waveOwner) {`:

```
// The same read of a page kept elsewhere: during a battle the field's $0920-$1DFF is C0/0918's copy at $7F:2000
// (`page` = that copy - $0920, so page[$1D8B] is $7F:346B), which C0/2C41 keeps scrolling.
// THE PUBLISHED COUNTERS. The screen's BG2 / BG3 scroll is HDMA channels 2 and 3, whose one-entry tables point at four
// words a set -- BG2 $7F:1510 (set A) / $7F:1514 (set B), BG3 $7F:1518 / $7F:151C: H, V -- that FD/C2C1's tail fills from
// `$1D8B..$1D92` when it builds the set, AFTER the runner; the NMI's FD/C1EE programs the set `$0153` names (`AND #0F /
// BEQ` -> set A). So the picture shows the counters as of the last build, not the live ones. They are the same on every
// ordinary frame; they part when an iteration's head has stepped a layer and its build has not come: a song's upload
// parking the loop inside the runner. MEASURED on the rule's cartridge, playthrough leg 127 (the Blackbird's wing, the
// clouds on BG2; legs 126 + 127 played through): `$1D8D` F988 on f713 and F987 on f714, the frame op `EA 29` parks the
// loop; `$7F:1514` -- the set `$0153` = 01 shows -- stays F988 to f754 (the same bytes in the port), and the cartridge's
// pictures f716-f755 hold that step. The port read `$1D8D` live: the clouds a line on for the whole park (4013-4207 px
// on 38 pictures). Not for a channel the window wave owns (`$1DFD` BG2, `$1DF9` BG3: its table is the wave's lines,
// field.c), nor for a page kept elsewhere (a fight's copy), nor under the battle exit tail's `$0153` bit 7, nor before a
// builder has written the tables.
// The offsets below are against BG1's camera, and the host draws BG1 at ITS shown word too (field.c: `camx -= sprDX`,
// `$7F:1508` / `150A` + set), so a shown layer is taken against BG1's shown word: its counter is returned as the shown
// word plus BG1's live-minus-shown difference. MEASURED, the chest walk of loc 031 (`10 45` parks the loop f203-f244 with
// the camera on its way: `$1D87` / `$1D8B` = 7200 live, `$7F:150C` / `1514` = 7100 shown, both layers one shown step
// back): BG2 measured against the live BG1 sat a pixel off for the 42 pictures (8388 px each).
```

Above `int CtSceneShownCounter(const CtScene* sc, const uint8_t* s, int L, int v, int* out) {`:

```
// A layer's own shown word (L = 1 BG2, 2 BG3; v = 0 H, 1 V), for a reader that places the layer by its counter alone (the
// tilemap ring, field.c): 1 and the word of the set on screen, or 0 where the live counter is the picture's (the gates
// above). Each layer has ITS lag: a park that caught BG1 / BG2 a step behind their counters leaves a BG3 that did not move
// where it is. MEASURED, the rule's cartridge: playthrough leg 110 f26097-f26100 (Mt. Woe's summit, the fog on BG3 under
// `10 45`'s park: BG1 / BG2 shown 61 for a live 62, BG3 shown 0 = live 0 -- taken back by BG1's step, the fog stood a
// pixel off for the four pictures, 8864 px each).
```

Above `static int ctWipeOp(CtScene* sc, int sub) {        // 1 = complete (advance 2), 0 = park`:

```
// ---- Message box machine, C0/1F87 (dispatch on $0129; D = $0100; disasm/notes/textbox.md,
//      field_textbox_a_press.md). Not modelled here: the C2 text engine's buffers (the host's).
//   1, 8      1FB4  decode the page (JSR C0/20B2) / INC $29 / STZ $31 / $36 := 1
//   2-4, 9-B  1FC0  INC $29 / INC $31          C  1FC5  $29 := 6 / JSR C0/2126 (typewriter, new page)
//   5         1FCD  create the window ($0126 = $0130, or by the speaker's screen half when auto), then the
//                   open ramp 1FF8: $0127 += 4 a frame up to $28, then 2045 $29 := 6 the same frame
//   6         2018  the typewriter, one character per frame; the host reveals its decoded string at that rate
//                   and reports the end (CtSceneTextboxRevealDone: 21D8 / 21C2)
//   7         201C  waiting: $0134 == FFFF until the A handler spends it (C0/1ABD); 0 advances (2058)
//   D         2032  the close ramp: four DECs, the last untested; at 0, 204D `STZ $29 / STZ $26 / TRB $54 #20`
// ---- Window wipe: op 0xFF 0x92-0x95 (C0/405D, C0/40EF, C0/40B3, C0/4145) and its frame, C0/21E1 -> C0/22D8 -> C3/01E4 ----
// (disasm/notes/field_window_wipe.md.) The op arms it and parks (C0/400C's CLC ends the visit) until the effect is over:
//   $0139 = 0:   `$0350` busy -> park; else $0351 = 0, $0350 = mode, $0352/$0354 = $7F:17C8, $0139 = 3, $013C = kind; park
//   $0139 = 3:   `$0350` still set -> park; else complete and INX INX
//   92 ($0350 = 1, $013C = 0) / 93 ($0350 = 2, $013C = 1): complete = $0139 = 0, $7F1522/23 = 0, $0BD9/DA/DB/DD = 0, TRB $28 #80
//   94 ($0350 = 1, $013C = 3) / 95 ($0350 = 2, $013C = 2): complete = STZ $19 (black), $0139 = 0
// C3:0237 counts $0351 01..1F over 31 frames; when C3:023F clears $0350, the same frame's visit completes.
```

Above `static void ctWipeFrame(CtScene* sc) {`:

```
// C0/00B1 JSR C0/21E1: `LDA $39 / BEQ / DEC / ASL / TAX / JSR ($21EE,X)`; entry 3 is C0/22D8, once per main-loop
// frame before the object pass (C0/00B7). While $0350 is set it arms the window shadows, steps C3/01E4 (DP $0300)
// and holds `$19 = 0F`; after, with $013C < 2 (92/93), it clears them (C0/2307).
// C3/01E4 runs natively (wipe.c CtWipeRoutine). Its seed C3/02DD reads the virtual beam ($213C = $0351, $213D = 00;
// see CLAUDE.md, the zelda3 model). field.c draws the window from the routine's tables, through the HDMA programs
// of FD/C1EE ($2128/$2129 by $013C bit 0) and the shadows C0/22D8 sets.
```

Above `// C3/0077 (entered through 'JSL C3/0008' with A = the argument; both field callers load #00). DP = $0300: $03`:

```
// ---- Iris: C0/21E1's entries 1 and 2 (disasm/notes/field_iris_window.md) ----
// Op 0xFF 90 (C0/4036) stores the centre and the target radius ($013A/$013B/$013D), zeroes $013C and sets $0139 = 1; op
// 0xFF 91 (C0/4055) sets $0139 = 2. Every main-loop frame C0/21E1 dispatches on $0139 (table C0/21EE: 220E, 2269, 22D8, 232A):
// the open steps the radius $013C up by one a frame until it reaches $013D, the close down to 0, and each step rebuilds
// the window 1 table through C3/0077 into the buffer $0153 names ($7F:17C8 set, $7F:1AC8 clear), which HDMA channel 5
// feeds to WH0/WH1; the frame shows the buffer written in that frame. W12SEL $0BD9 = $22 (BG1, BG2); TMW $7F:1522 = $17.
```

Above `static uint16_t irisD16(Mem* m, int o) { return (uint16_t)r16(m, 0x7E0300u + (uint32_t)o); }`:

```
// C3/0077 (entered through `JSL C3/0008` with A = the argument; both field callers load #00). DP = $0300: $0350 the
// centre X, $0352 the centre Y, $0354 the radius (their high bytes zeroed first), $0356/$0358 the table's address and
// bank. A midpoint circle writes each line's (left, right) pair for the top half, the bottom half is copied from it
// mirrored, and the lines above and below are filled with the empty pair (01, 00) by an overlapping MVN. Ported per
// instruction with the carry: several ADC/SBC have no CLC/SEC, which makes the top rows' right edge one pixel wider.
```

Above `static void ctColCircleBuild(Mem* m) {`:

```
// ---- The circle as the colour window: C0/21E1's entries 4 and 5 (`FF 97` / `FF 98`) ----
// C0/232A (entry 4) is the iris's opening (C0/220E) with the window made the colour window: 2330-234A TMW $7F:1522/1523 =
// 17, W12SEL / W34SEL $0BD9 / $0BDA = 00, WOBJSEL $0BDB = 20 (window 1, not inverted), CGWSEL $0BDE = 12 (math only inside
// it, the sub screen added); the centre $3A / $3B and the radius $3C into $0350 / $0352 / $0354, `TSB $28` #20 (HDMA channel
// 5 on), the buffer by $53 ($7F:17C8 set, $7F:1AC8 clear) into $0356 / $0358, and `LDA #01 / JSL C3/0008`: C3/0077 with
// argument 1: each pair of lines copied once, the circle half as tall (an ellipse). C0/238A (entry 5) steps the radius
// down first and ends, at 0, in C0/23E2 (ctLineClose). The fixed colour is the one op 0xF1 left in $0121 (the scripts put
// `F1 9F 00` after `FF 97`: blue at 31).
```

Above `static void ctFixedCircleFrame(CtScene* sc) {`:

```
// ---- Fixed circles: C0/21E1's entries 7 / 8 (`FF 99`) and 9 / 0A (`FF 9A`) ----
// Each is two frames of set-up (`LDA $39 / CMP #07|#09 / BNE / INC $39`, else `STZ $39`): the same routine runs at 7 and
// at 8 (9 and 0A), so the circle lands in both buffers of the $53 pair, and the window then stays (nothing in them
// clears $28 bit 5; a later `FF 9C` -> C0/23E2 does). A circle round (7C, 06), above the picture's top, through C3/0077
// with argument 0 into the buffer $53 picks.
//   C0/2514 (7/8): TMW / TSW $7F:1522/1523 = 17 / 00, W12SEL $0BD9 = 00, WOBJSEL $0BDB = 00, W34SEL $0BDA = 03 (BG3 in
//     window 1, inverted: BG3 kept only inside it), CGWSEL $0BDE = 22 (math prevented inside, the sub screen added), the
//     radius 29, `TSB $28` #20, and the words $1D8D = 0100, $1D8F = F01D, $1D91 = 01C0 (DP $1D00's, C0/75E9's).
//   C0/2589 (9/0A): TMW / TSW 17 / 00, W12SEL 20 (BG2 in window 1), WOBJSEL 00, W34SEL 02 (BG3 in window 1), CGWSEL 22,
//     CGADSUB $0BDF = $0BE0 = 04 (BG3), TM $0BD7 = $7F:1520 = 04, TS $0BD8 = $7F:1521 = 13, $1D8D = 0100, the radius 27.
```

Above `// C3/0EFA ('JSL C3/0011', DP $0300): the vertices are ($60,$61) ($62,$63) ($64,$65) ($66,$67); the walk start`:

```
// ---- Quad window: C0/21E1's entries 6 and 0E (disasm/notes/field_quad_window.md) ----
// Op 0xFE (C0/3F26, vm_ops_screen.c CtVmScreenFxOp) seeds eight 8.8 channels at $7F:1CE9.. (deltas at $7F:1CF9.., countdown $7F:1CE8)
// and sets $0139 = 6; `FF 9C` (C0/41C4) sets it to 0E. Entry 6 (C0/2409) is one frame of the line: the channels' high bytes
// become four vertices at $0360-$0367, C3/0EFA fills window 1's table with the quad between them, and the channels step.
// The window is the colour window (WOBJSEL $0BDB = $20, CGWSEL $0BDE = $12: math only inside it) and the colour is the
// fixed one op 0xF1 put in $0121 (FD/C6F6 copies $0BE0 / $0121 into channel 6's CGADSUB / COLDATA rows); e.g. `F1 7F 00`
// adds (31, 31, 0), the tutorial's yellow line.
```

Above `static uint16_t polyD16(Mem* m, int o) { return (uint16_t)r16(m, 0x7E0300u + (uint32_t)o); }`:

```
// C3/0EFA (`JSL C3/0011`, DP $0300): the vertices are ($60,$61) ($62,$63) ($64,$65) ($66,$67); the walk starts at the one
// with the least Y (a tie goes to the later one: `CMP / BCC`) and rasterizes the four edges in order through C3/1025, each
// writing one byte a line into the (left, right) pairs of the table [$50]: the edges going down into the first byte, and
// from the first edge going up (`INC $50`, $6A = its top) into the second. Then line 0 takes the empty pair 01 00, an MVN
// carries it from the bottom line $6A to line $FF and another from line 0 down over line $68, so the top vertex's own line
// is emptied too. The loops keep the carry (C3/1076 / 109F enter their ADC on the borrow of the SBC before); checked by
// ct.exe --sweeppoly.
```

Above `int d = r8(m, 0x7E0162);`:

```
// C0/201C: state 7 branches on $0162 before it looks at the press latch:
//   201C LDA $62 / 201E BEQ ->2056        ; 0 -> the plain box path (2056 -> 20A5 reads $0134)
//   2020 CMP #01 / 2022 BNE ->20A0
//   2024 LDA $0215 / 2027 BNE ->2056      ; a control code still pending = not the last page
//   2029 LDA $64 / STA $63                ; arm the cursor on the first option line
//   202D LDA #02 / STA $62                ; cursor live
//   20A0 CMP #03 / BEQ ->2058             ; 3 = confirmed -> 2058 -> 2081 `$29 = 0D` (close)
//   20A4 RTL                              ; 2 = live but not confirmed -> nothing
// So on a decision box ($0162 >= 1) the press is never the $0134 latch. On a non-final page the pending
// page-break code is still in $0215, so only the last page arms the cursor. The host writes $0215 when
// its reveal finishes (0 = string exhausted, else the pending break code; field.c).
```

Above `int CtSceneXferFrame(const CtScene* sc) {`:

```
// ---- The $0117 bit 5 service, C0/1770-188B (disasm/notes/field_tile_copy_e5.md) ----
// The main loop is C0/0097 `TSB $51 / JSR 18D9 / JSR 0C76 / JSR 881E / JSR 1AAC / JSL 1F87 / JSR 21E1 / JSR 274D /
// JSR 00BF / JSR EC60`. C0/0C76 fades (1F24/1F5A) and then dispatches $0117: bit 7 (0C8F, the location change), bit 6
// (0CC7, the menu), bit 4 (0D3E, a door, which ends in `BRL 16DC`), bit 1 (16DC, a chest) and then C0/1770:
//   1770 LDA $17 / BIT #20 / BNE / BRL 188C       bit 5 clear: on to bit 0 (the battle)
//   1779 LDA #20 / TRB $17 / LDA #01 / STA $38
//   1781 JSR 885A / JSR 00BF / LDA $38 / BEQ 1790 / JSR EC60 / BRA 1781      the camera aligns, a whole event frame per step
//   1790 JSR AF4E / JSL FD:FFF7 / JSR EC60                                   the copy, on the operands op 0xE5 staged
//   179A LDA $45 -> the style branch below, which waits in C0/EC60 with only C0/00DE (FD:C2C1 + FD:FFF7) per frame and
//   returns (RTS, or BRL EC60's) into C0/00A7 -- that frame runs 881E .. 00BF but not 0097, 18D9 or 0C76.
```

Above `static const int kXferStyleFrames[8] = { 0, 2, 2, 4, 2, 0, 0, 0 };`:

```
// C0/179A's styles, on $0145 = the low three bits of op 0xE5's mask, i.e. which of BG1/BG2/BG3 the copy touched. The
// frames each spends (every one ends in C0/EC60) and the one whose NMI upload puts the new tiles on screen:
//   1  17A0 75E9(BG1) 74D4 00DE $46=1 STZ $45 EC60 | 17BC 00DE 87F1 BRL EC60                    2, shown on the 1st
//   2  17C9 78EC(BG2) 74E8 00DE $46=2 STZ $45 EC60 | 17E5 00DE 87F1 BRL EC60                    2, shown on the 1st
//   3  17F5 75E9 00DE $46=3 STZ $45 EC60 | 180E 78EC, $7C<->$82, 74D4 74E8 00DE $46=2 EC60 |
//      1835 75E9, $7C<->$82, 74D4 00DE $46=1 EC60 | 1859 00DE 87F1 BRL EC60                     4, shown on the 2nd
//   4  1866 7CB5(BG3) 74F7 00DE $46=4 STZ $45 EC60 | 1882 00DE 87F1 EC60 RTS                    2, shown on the 1st
//   0, 5-7  1862 `CMP #04 / BNE ->188B` RTS                                                     none, no upload
// The NMI (C0/EAD1) uploads the built tilemap to $1D7C (1) / $1D7E (2) / $1D82 (3) / $1D80 (4), STZ $46, and for 1 and 2
// re-points BG1 at $1D7D: style 3 builds BG1 into the back buffer $1D82, swaps it in with BG2's upload (the 2nd frame,
// the one change the picture shows), then rebuilds the front one and swaps back. Styles 1/2/4 show on the 1st.
```

Above `static void ctObjSlotFrame(CtScene* sc);`:

```
// ---- C0/21E1's entry 0C (C0/264F): the warp circle `FF 9E` waits for ----
// A routine that does not return for 106 frames: the main loop is INSIDE it, and each of its frames is `JSR C0/00DE`
// (FD/C2C1, FD/FFF7) and `JSR C0/EC60` (the NMI's wait) -- no head, no runner, no object pass, no drain, no draw.
//   264F  D = $1D00 / JSR C0/75E9   BG1's tilemap built at the camera into $7E:C800
//   265C  JSR C0/74E8 / JSR C0/74F7 BG2's and BG3's origins and counters zeroed
//   2662  JSR C0/00DE
//   2665  $46 = 02                  the NMI of the first wait uploads the buffer to BG2's word $1D7E (C0/EAFC): BG2 is now
//                                   BG1's picture
//   2669  $7F:1520 = 13 (TM: BG3 off), $7F:1522 = 11 (TMW: BG1, OBJ), $1DFD = 11 (FD/C2C1's channel 2: BG2 on the window
//         wave), $7F:14F1 = $7F:1523 = $1D7F (BG2SC without its size bits $1D85: a 32x32 tilemap; TSW takes the same byte)
//   2683  $1DFF = 20 / JSR C0/EC60                                                    wait 1
//   268B  JSR C0/00DE / JSR C0/EC60 / DEC $1DFF / BNE ->268B                          32 waits: the wave alone
//   2696  $0BD9 = 22 (W12SEL: window 1 on BG1 and BG2; TMW masks BG1 only), $0BDA = $0BDB = 00, $0350 = 78, $0352 = 20,
//         $3C = 01, TSB $28 #20 (HDMA channel 5), $1DFF = 14
//   26BA  JSR C0/2725 / INC $3C / INC $3C / JSR C0/00DE / JSR C0/EC60 / DEC / BNE     20 waits: the circle opens, 2 a frame
//   26CC  $1DFF = 20
//   26D1  JSR C0/2725 / JSR C0/00DE / JSR C0/EC60 / DEC / BNE                          32 waits: it stands
//   26DF  $1DFF = 14
//   26E4  JSR C0/2725 / DEC $3C / DEC $3C / JSR C0/00DE / JSR C0/EC60 / DEC / BNE     20 waits: it closes
//   26F6  $39 = 0D, $1DFD = $7F:1522 = $7F:1523 = $0BD9 = $0BDA = $0BDB = 00, TRB $28 #20, $7F:14F1 = $1D7F | $1D85
//   271F  JSR C0/00DE / BRL C0/EC60                                                   wait 106, whose RTS is C0/00B4's
//   2725  $0354 = $3C, $0356 = $53 ? 17C8 : 1AC8, $0358 = 7F, LDA #80 / JSL C3/0008   the circle (C3/0077, no outside fill)
// MEASURED on the rule's cartridge, playthrough leg 95 (loc 0AC, Magus's hall): `$1DFF` 20 on the first frame, 14 / 20 /
// 14 at the 34th / 54th / 86th, `$013C` 03..29 and 27..01, `$0139` = 0D and `$1DFD` = 00 on the 106th, the script's
// next op on the 107th. gE0CWait = the wait the CPU stands in (0 none; 1 = 2688, 2 = 268E, 3 = 26C4, 4 = 26D7, 5 = 26EE,
// 6 = 2722). Not in CtScene: a savestate's layout stays (the hold is not kept across one).
// THE PICTURE'S LIVE BYTES: CtVmHdmaAhead / CtSceneHdmaAheadFrame, below CtSceneTick.
```

Above `int CtFieldNmiTilemapArm(uint8_t v46) {`:

```
// The NMI of a style frame that hands a tilemap. The field NMI starts `EAD1 LDA $46 / BNE ->EAD8`: `CMP #01` / `#02` /
// `#03` / `#04` upload $1D7C / $1D7E / $1D82 / $1D80 (C0/7F62), bit 3 C0/7F5D, bit 4 C0/7F58, and each ends `JSL FD:C1EE /
// STZ $52 / BRL EC15`, past C0/EB79-EC13, so that NMI skips 6ECB (the text line), 712E (the CGRAM, $7E:2200 x $200 over
// channel 7), ECA3 (the OAM), B1B2 (the VRAM queue, $09A0's clear) and the edge columns ($1D78-$1D7B). Bit 5 (C0/EC77)
// and any other value fall into EB79.
```

Above `void CtSceneExitCommit(CtScene* sc) {`:

```
// C0/0C9A-0CC4, the pending change's commit: C0/0C9D-0CB2 file where the party was ($0100 -> $0105/6, the lead's tile
// $1801/$1881 -> $0107/$0108, its facing ^ 1 -> $0109), 0CB4-0CBE copy the staged $0112/$0114/$0116 into $0100-$0104,
// and 0CC0 `LDX #06FF / TXS / BRL C0/0000` leaves the main loop; nothing after C0/0C76 runs in the old scene again, so a
// committed scene's CtSceneTick returns at once. Called by the tick's drain or by a host that runs C0/0C76's head itself
// (field.c), once only: run twice, C0/0C9D's `$0105 = $0100` would file the destination as the origin.
```

Above `const int e0cHold = gE0CWait != 0;`:

```
// C0/0097, the first instruction of the field frame: `LDA $00F0 / TSB $51`. $00F0 is the newly pressed
// button byte; $0151 accumulates it and ops 0x3F-0x44 consume bits with `TRB $51`.
// Note: the VM reads $00F0 but never writes it. The input bytes belong to the joypad routine (C2/84D2),
// which is the host's (field.c fieldPadNmi; --vmdiff uses CtSceneSetButtons).
// Only on a main-loop frame: C0/2848's ramp (see loadFadeIn) never reaches C0/0097.
// THE PARK. While a script's `JSL $C7:0004` waits inside the runner (C0/00C4 JSR C0/5A46) nothing of the loop runs, and
// on the frame it returns the iteration goes on from the visit: the head -- C0/0097's latches, C0/0C76 (the `$0117`
// drain and the two fades), C0/881E, C0/1F87, C0/21E1, C0/274D -- ran before the call and does not run again.
// MEASURED on the rule's cartridge (leg 11's `EA 1F`, f1569-f1609, with C0/1F24's fade armed by a poke: `$0118` bit 1,
// target 05, rate 01): `$0119` 0E .. 0A to f1568, 0A on every frame of the park and on f1609, 09 on f1610, 05 on
// f1618. The port's fade went on through the park (05 on f1578). song_load_freeze.md sec. 9.
// ...and so is a frame the main loop spends inside C0/21E1's entry 0C (C0/264F, ctEntry0CFrame): its 105 frames of
// `JSR C0/00DE / JSR C0/EC60` and the one its RTS returns into, which goes on from C0/00B4.
```

Above `if (legsOn() && !nmiTilemap) CtAnimUploadFlush(sc->mem->s, NULL);`:

```
// C0/EB8C, the NMI's upload flush, first. C0/CA76's prologue `LDA $09A0 / BEQ / RTS` refuses the whole drain
// while the VRAM upload queue holds work, and only C0/B1B2 clears $09A0. It runs from the NMI, at the top of the
// frame; flushing at the end of the tick would refuse the drain on every frame after an upload. `vram = NULL`
// walks the queue and clears the gate without copying (the copy is the renderer's half).
// Not after a frame whose NMI a style tilemap took: that NMI `BRL EC15`s past B1B2 (CtFieldNmiTilemapArm).
```

Above `if (!sc->sndFrozenTick && !sndResuming && !e0cHold) CtSceneCameraTick(sc);   // (THE RESUMED ITERATION HAS NO `:

```
// ...and once per ITERATION: the JSL parks inside the runner (C0/00C4 JSR C0/5A46), after the iteration's own camera
// leg (C0/00A7 JSR C0/881E), and on the return frame the iteration goes on from the visit -- FD/C2C1, the legs, the
// draw -- with no head: the camera and the layers' drift do not step again. MEASURED on the rule's cartridge,
// playthrough leg 11 (loc 008, `EA 1F` posted on f1569, back on f1609): BG3's drift remainders `$1D3F` / `$1D40` read
// 0C 0C from f1569 to f1609 and step on f1610 (01 02); `$0153` flips on f1609 (the builder, after the runner).
```

Above `uint8_t d117 = sc->head117Set ? sc->head117 : (uint8_t)r8(sc->mem, 0x7E0117);`:

```
// Op 0xE0 fade-change drain (C0/0C8A, before the script scheduler): while $0117 bit 7 is latched, DEC the
// $0119 fade counter once per frame; at 0 (or negative, the ROM's BMI) commit (CtSceneExitCommit) and raise
// locChange for the host; the new scene's memInit models the load's `STZ $17` (C0/0B96). An op 0xE0 in frame N
// leaves $0119 at 0x0F, so the first DEC lands on N+1 and the reload on N+16.
// Parked during the load's fade-in (C0/2848's loop does not call C0/0C76).
// It reads the $0117 of the frame's head: C0/0C76 runs at C0/00A4, before the player controller C0/881E, whose
// step stages a positional exit (C0/9D24 `ORA #80 / STA $0117`), so the first DEC is the next iteration's. A
// host whose controller runs before this tick latches the head's byte first (CtSceneHeadLatch).
```

Above `if (head && !parked && !sc->loadFadeIn && (r8(sc->mem, 0x7E0118) & 0x02)) {`:

```
// The armed fade, C0/0C76 -> C0/1F24, once per main-loop frame (C0/00A4), gated on $0118 bit 1:
//   1F24 LDA $19 / AND #0F / CMP $1B / BEQ ->1F55          at the target: 1F55 `LDA #02 / TRB $18`
//   1F2C BCS ->1F40                                        above it: the darkening arm
//   1F2E/1F40 LDA $1D / BEQ / DEC $1D / RTS                 the countdown: no step while $1D != 0
//   1F35/1F47 LDA $1C / STA $1D                             reload it from the rate, then step:
//   1F39 INC $19 / RTS                                      brighten (the bit clears on the next call)
//   1F4B LDA $19 / DEC A / BEQ ->1F53 / STA $19 / RTS       darken; reaching 0 stores and clears the bit
// So rate r steps every r+1 frames. sc->bright stands for $0119's low nibble. It is part of C0/0C76, so it
// waits out the $0117 bit 5 service with the rest of the head (`head`).
```

Above `if (head && !parked && !sc->loadFadeIn && (r8(sc->mem, 0x7E0118) & 0x08)) {`:

```
// C0/0C81 LDA $18 / BIT #08 / BEQ / JSR C0/1F5A, right after the brightness: the colour-math fade that op 0xF1's
// transition arm requests (3D3D `LDA #18 / TSB $18`). It walks COLDATA's shadow $0121 one step toward $0122 every
// $0123 + 1 frames ($0124 the countdown) and, on reaching it, clears bit 3, the bit op 0xF3 waits on:
//   1F5A LDA $21 / CMP $22 / BEQ ->1F82                   1F82 LDA #08 / TRB $18 / RTS
//   1F60 BCS ->1F72 (above: down)                         below: up
//   1F62/1F72 LDA $24 / BEQ / DEC $24 / RTS               the countdown, then
//   1F69/1F79 LDA $23 / STA $24 / INC $21 (DEC $21)       reload it and step
```

Above `if (e0cHold) {`:

```
// C0/00B1 JSR C0/21E1, before the pass: `LDA $39 / BEQ / DEC / ASL / TAX / JSR ($21EE,X)`: 1 the iris opening (C0/220E),
// 2 closing (C0/2269), 3 the window wipe (C0/22D8), 4 / 5 the circle as the colour window (C0/232A / 238A), 6 the quad
// window (C0/2409) and 0E its teardown (C0/23E2), 7-0A the fixed circles (C0/2514 / 2589).
// 0B is C0/260E: its screen work (C0/75E9 with D = $1D00, C0/74D4, C0/00DE, C0/024C: the camera's and the HDMA's, which the
// stage's common init clears from $0920 on), `$46 = 1`, two C0/EC60 waits, NMI on, `$010F = 80`, then `LDA #85 / JML
// C3:0000`: $C3 entry 5 (seq_entry5.c; sequence_table.md sec. 17). The stage is requested here; the host prices the two
// waits into its opening (field.c). 0C is C0/264F, a routine of 106 frames (ctEntry0CBegin / ctEntry0CFrame: the tick
// ends there on each of them); 0D is the bare RTS C0/2329.
```

Above `ctXferBuild(sc->mem->s, 0);                                            // 2617 JSR C0/75E9`:

```
// 260E-2625: BG1's tilemap rebuilt at the camera into $7E:C800 (`D = $1D00 / JSR C0/75E9`), re-origined (C0/74D4) and,
// `$46 = 1`, uploaded by the NMI of 2625's wait to BG1's word $1D7C (C0/EADC) -- op 0xE5's style 1 (C0/17A0). The
// buffer is what the vortex shows: its setup copies $7E:C800 to $0C00 (the warp's source) and $1400, and $0C00 on to
// BG2's map $6800. MEASURED on the rule's cartridge, playthrough leg 95: $7E:C800-$CFFF is BG1's window on f83979,
// and the port's held another build's scratch (2019 bytes differ) -- the vortex drew no room.
```

Above `uint8_t elig[64];`:

```
// Frame routine C0/00BF: queue build (C0/59D9), then run (C0/5A46), as two passes.
// Pass 1 (queue build): decrement every live object's cadence ($1001); when it expires, reload it from
// $1000 and enqueue the object. The cadence cycles even for idle objects (prio 7, no addr), so one that
// is activated resumes on its own cadence phase. The queue is fixed here: an object activated during
// pass 2 and not already enqueued first runs on a later frame.
```

Above `if (sc->mode[n] & 0x80) continue;`:

```
// C0/5A06 `LDA $1100,X / BMI ->59F8`: an object whose move mode has bit 7 set is skipped after the DEC, so
// its countdown reaches 0 and stays there (the reload is only in the enqueue arms 5A1F / 5A2B / 5A40).
// $1100 = 0x80 is a removed object (op 0x0A) or a PC slot for a character not in the active party.
// Read from sc->mode[], not WRAM: the live load ops (0x80-0x83) update the mirror and not $1100, so the
// WRAM byte is reliable only on a seeded scene (C0/5BD5's scan reads the WRAM copy).
```

Above `uint8_t order[64]; int nq = 0;`:

```
// Pass 2 (runner): run the queue from its head (C0/5A66 `LDA $74`, the link `$1080,X`). The queue is built in
// index order, but C0/5A01 `LDA $1100,X / BEQ ->5A31` prepends the object whose move mode is 0, the lead PC
// (5A3B `STA $80,X`, 5A3D `STX $0174`); every other object is appended at the tail $0175 (5A11-5A1B). So the
// lead runs first and the rest in ascending order. A low-index orchestrator (obj0) runs before the callees it
// requests, so a callee enqueued this frame runs its first op the same frame; but a lead that obj0 repoints
// (op 0xD9's release) has already had its visit and runs the new code next frame.
```

Above `for (int k = 0; k < 5; k++)`:

```
// The per-visit op budget, C0/5A93:
//   5A93: LDA $68 / STA $67          ; $67 = the budget
//   5AB1: JSR ($5D6E,X)              ; dispatch
//   5AB4: BCC ->5ABA                 ; carry clear -> end the visit
//   5AB6: DEC $67 / 5AB8: BNE ->5AA3 ; carry set -> spend one, next opcode
// $0168's only writer is C0/0BCA `LDA #05 / STA $68`, so five dispatches. The DEC is unconditional on the
// SEC path, control-flow ops included (op 0x10 -> C0/62B5, op 0x11 -> C0/62CB, tail 62C6 `... SEC / RTS`).
// The raster gate lives in the outer scheduler C0/5A46 (5A5D `CMP $69`), between objects, never in a visit.
```

Above `if (gFfFadeBegan) { ctObjSlotFrame(sc); return; }`:

```
// A visit that began op 0xFF's own fade (C0/3FBB, `< $90`: a $C3 sequence or the $FD warp) never returns: its loop
// `3FC1 DEC $19 / JSR C0/881E / JSL FD/FFF7 / JSR C0/EC60` holds the CPU until the jump, so nothing after the runner
// runs in that iteration -- not C0/00C7's FD/C2C1 (the table set and its `$0153` flip), not the drain, not the draw --
// only the loop's FD/FFF7. With `$0153` left as the frame before set it, the field IRQ (C0/ECDB) steps the tile
// animation on every frame of the fade. MEASURED on the rule's cartridge, route leg 54 (the Proto Dome's Gate, op FF 8x
// at f30829): `$0153` = 01 from f30828 to the jump and `$051D` BD -> CC one a frame f30829-f30843; the port flipped
// `$0153` in the op's frame and the tiles stood still -- `$051D` 15 steps behind for the rest of the route, the End of
// Time's pillar flame on another frame (133 px).
```

Above `vmLeadStepAtA810(sc, 0);`:

```
// The party trail, in the ROM's slot: it is the PCs' op 0xB0 (C0/3002 -> 9E29 / A26B / A2CE), part of the runner
// above; its $1900/$1980/$1600/$1680 stores are consumed by C0/A810 below (AAFD integrate, the C98A anim leg)
// and by the drain.
// The lead's step, at C0/A810 (AB06 `LDA $1A01,X / BEQ`): the host moved him before the pass (field.c, C0/881E's
// step); it stands only on a ticket his B0 armed this pass (vmLeadStepAtA810). A song upload that parks the pass
// after his B0 keeps the ticket to the return frame (CtSceneMainLoopParked).
```

Above `for (int n = 1; n < sc->nobj; n++) {`:

```
// C0/A810's object loop is unconditional: A819 walks every index every frame, dispatching on $1100,X (A81E
// CMP #03 / A822 CMP #08 / A826 CMP #07), with no movement-ticket gate. Mode 7 goes to A86B `JSR C0/A947`,
// the only writer of a mode-7 object's activation latch (the A88D pass skips modes 7/8), so an object that
// never moves still gets it (disasm/notes/field_trigger_latch_a947.md).
// C0/A947 is A88D's camera-window test without the clamps: $C3 = $1D0A-4, $C4 = $1D0C+4, $C5 = $1D0E (no -2),
// $C6 = $1D10+5; A97E `LDA #80 / STA $0F00,X` inside, A985 `STZ $0F00,X` outside.
// Note: from obj1. obj0's slot $0F00 is aliased with the draw list (C0/A9C1 writes it as `$0E81,X`, X = $7F),
// and the activate scan never probes obj0 (C0/1D21 `DEX / DEX / BNE`; field_action_probe.md).
```

Above `#define CT_S8(v) ((int)(int8_t)(uint8_t)(v))`:

```
// A947's four compares are signed, and unlike A88D it does not clamp the edges:
//   A96A CMP $C3 / A96C BMI ->A985      A96E CMP $C4 / A970 BPL ->A985
//   A976 CMP $C5 / A978 BMI ->A985      A97A CMP $C6 / A97C BPL ->A985
// BMI/BPL read the N flag of the 8-bit difference. A88D's test (A8D3-A8E3) is BCC/BCS, unsigned, which is
// correct only because A8A3-A8C7 saturate its edges first. With the camera at the map origin `$1D0A - 4`
// wraps to 0xFC, which the signed test still handles.
```

Above `int ntx = vmTileByte(nfx), nty = vmTileByte(nfy);`:

```
// The tile the step would move into, as the BYTE the ROM's clamp carries into (vmTileByte): AA7E-AAC3 add the
// velocity to the position's low byte (`ADC $1800,X`, or `SBC $D9` for a negative one) and a carry or borrow holds
// the axis. Past the coordinate's wrap the port's double is negative and a truncation puts the tile's edge a pixel
// off. MEASURED, playthrough leg 118 (loc 199): object 11 at $1816 = F6F4 with $1900 = C2 (F4 - 3E, no borrow)
// moved on the cartridge and was held on the port, which lost 3 frames to the re-issue.
```

Above `int st = sc->mode[n];`:

```
// Per-frame dispatch C0/A819 on the move mode $1100,X (sc->mode[n]), four arms (A81E-A82A):
//   mode < 3        -> C0/AAFD: plain 16-bit add of the velocity, always smooth, never reads
//                      $7F0B00, crosses tiles freely (lead PC 0, follower PCs 1/2).
//   mode 3..6       -> C0/AA07: the $7F0B00 (b00) clamp/free lifecycle below (NPCs, sparkles).
//   A822  CMP #08 / BEQ ->A83E   mode 8 -> skipped entirely, no integrate
//   A826  CMP #07 / BEQ ->A86B   mode 7 -> JSR C0/A947 only, no integrate (even with a live ticket)
// No mover gets a per-frame map test: the map collision and AE27 random bounce are in C0/ACFD, run once
// per op-move visit (moveOp).
```

Above `for (int n = 0; n < sc->nobj; n++) {`:

```
// ---- Position commit (C0/AB25 inside AAFD, aa07Axis inside AA07) ----
// The ROM has one position storage: $1800/$1880,X, written by the integrate arm before A88D and the legs read it
// (C0/AB45 computes the screen position the draw list is keyed on). The port keeps the live value in sc->fx/fy
// and commits every positioned object here. Committing all before the legs is equivalent to the ROM's
// per-object interleave: the integrate touches only per-object tables, never the draw list or the camera.
```

Above `CtHdmaTableBuild(sc->mem->s);`:

```
// THE ORDER is C0/00BF's: 00C4 `JSR C0/5A46` (the runner, above), 00C7 `JSL FD/C2C1`, 00CD `JSL FD/FFF7`, and only
// then 00D3 `JSR C0/A810` (the activation pass, whose rising edge A905 `JSR C0/7170` uploads an object's base palette
// to both pages), 00D6 the drain, 00DB the draw pass. So a palette claimed under a running op 0x88 record is shown as
// uploaded for one picture: the record's next frame is the next iteration's. MEASURED, the rule's cartridge,
// playthrough leg 122 f2346 (loc 19E) and f63122 (loc 19F): the figures in their base colours for one frame where the
// port, with the records last in the tick, showed them already whitened (1966 / 726 px).
// C0/00C7 `JSL FD/C2C1`, after the runner: builds one of the two HDMA table sets ($0153 bit 0 clear -> set B,
// $7F:1238-14F0, through ($C2E5,X); set -> set A, $7F:0F80-11E1, through ($C2DF,X)) and flips the bit (C2CE
// TSB / C2DA TRB), so $0153 alternates every frame. The NMI's FD/C1EE programs the set the bit names (`AND #0F
// / BEQ` -> set A); the window wipe's picture depends on it (field.c fieldWipeWindow).
```

Above `{`:

```
// (The iris is WRAM: $0139..$013D and the window tables, stepped by C0/21E1 before the pass: ctIrisFrame.)
// ---- $0F00 activation pass (C0/A810 + C0/A88D) ----
// $0F00,X is the per-frame camera-window activation latch, not a script hide flag. The activate scan C0/1CFC
// and the touch scan C0/9923 skip an object whose $0F00,X is 0. Script visibility is $1A81 (ops 0x90/0x91/0x7E).
// Class filter, C0/A81B:  CMP #03 BCC ->A870 (classes 0-2, the PCs: AAFD then the same A88D test)
//                         CMP #08 BEQ ->A83E (class 8: skipped, $0F00 untouched)
//                         CMP #07 BEQ ->A86B (class 7: JSR C0/A947 only, no window test here)
//                         otherwise A82A: AA07 then A88D.
// Window test, C0/A88D:   deactivate if $1100,X bit 7, or $1A81,X == 0, or $1A81,X bit 7;
//                         else $C3 = $1D0A-4, $C4 = $1D0C+4, $C5 = $1D0E-2, $C6 = $1D10+5, each
//                         saturating (0 on borrow at A8A3/A8BB, 0xFF on carry at A8AF/A8C7); then
//                         `LDA $1801,X / ASL A` (the tile, doubled into camera units) must be >= $C3 and
//                         < $C4, and the same for $1881,X vs $C5/$C6.
// A8E5's "already live" check (BMI ->A90E) only skips the one-shot setup ($0E80/$0E81, $0F01 = 0xFF, the
// palette/list calls), so the latch is a pure function of the state above, with no hysteresis.
```

Above `if (R[0x10B01 + idx] != 0) R[0x10B01 + idx] = 0x02;`:

```
// A934 `LDA $7F0B01,X / BEQ ->A940 / LDA #02 / STA $7F0B01,X`: the blocking-anim busy byte (op
// 0xAB/0xB7). An off-camera object's "playing" state is forced back to 2, so it never reaches the
// completion C0/2EA3 reads. Runs on both A910 arms.
// Note: on the flat image, not r8/w8, which stop at $7F:03FF (WM_LEN); CtAnimTimerTick's CA4F arm
// writes the same buffer.
```

Above `{ static const uint32_t kSlot[2] = { 0x7E0199, 0x7E0197 };   // A846 then A858, in that order`:

```
// A846-A867, the party re-link tail, run once after the loop's closing `BMI ->A819`. `LDA $99` / `LDA $97`
// read the party-slot table ($0199 = member 2, $0197 = the lead; 0x80 = empty), `TAX` makes the byte the
// obj*2 index, and each is unlinked and relinked if its activation latch is non-zero, re-seating the PCs in
// their bucket chain every frame. Slot 3 ($019B) is not in the tail (the ROM's own asymmetry).
// The tail is the fall-through of A844's closing branch alone. A party object's arm (A81E `CMP #03 / BCC ->A870`)
// has a closing branch of its own, A884 `LDX $6D / INX / INX / CPX $BD / BMI ->A819`, and ends on `A88C RTS`: when
// the room's LAST object is a party member the routine returns there, without the tail, and the party keeps the
// loop's order (the highest index in front).
// MEASURED, the rule's cartridge, the end of playthrough leg 125 (loc 1DE, `$7F:2000` = 6, object 5 the third
// member, `$1100` = 02): the three members stand on one pixel and bucket $66's chain is 5, 2, 1 frame after frame
// -- Ayla in front; the port's tail made it 1, 2, 5 and drew Marle (312 px).
```

Above `if (legsOn()) {`:

```
// ---- C0/00D6 `JSR C0/CA76`: the drain, once per frame ----
// C0/CA76 is called only from 00D6 (not per object; the per-object visit C0/CAD9 is inside it).
// The pass's deadline is the virtual beam (scanline -1; obj_anim.c CtAnimDrainPass, src/core/room/ct_vbeam.h; see CLAUDE.md,
// the zelda3 model, and disasm/notes/anim_drain_cad9.md sec. 16): the V the ROM reads at CA88/CA8C advances with
// the pass's visits and CA99 stops it at line $6B, two visits a pass. The oracle reads the same V under
// CT_ORACLE_VIRTUAL_BEAM.
// CT_DRAINQTRACE=1: one `drainq` line per pass on stderr -- the location, the queue (object numbers, $76 through
// the $1081,X links) before and after, and the visits; CT_DRAINQTRACE_ADDR=<hex>:<hexlen>,... appends WRAM bytes.
```

Above `static Mem gAheadMem;                 // the copy the next pass ran on`:

```
// THE PICTURE'S LIVE BYTES. The field's HDMA tables are double-buffered (FD/C2C1 writes the set `$0153` names, and the NMI
// after the pass, FD/C1EE, points the channels at it), but the DATA an indirect entry points at is read by the PPU line by
// line while the picture is drawn. Every set's channel 4 reads `$7F:1520-1523` (TM / TS / TMW / TSW, DMAP 44 on $212C) and
// channel 0 `$7F:14F0-14F3` (BG1SC-BG4SC, DMAP 44 on $2107) -- the same bytes for both sets (field_hdma_tables.md), unlike
// the per-set data ($1508-$151F, $152C-$1537, the window buffers), which the next pass writes in the OTHER set. Under the
// rule's infinitely fast CPU the main loop's next pass runs whole at the top of vblank, before the picture's lines, so the
// picture that shows pass N's tables and shadows (the port's picture of tick N) reads those shared bytes as pass N+1 leaves
// them. Pass N+1 writes them in the ROM's order: C0/21E1's entries at C0/00B1 (C0/2216-271B), then the event runner at
// C0/00C4 -- the window wipe's completion C0/4070 / C0/4102 (op FF 92 / 93), and any script op that stores to them; nothing
// after the runner does (FD/C2C1, FD/FFF7, C0/A810, the drain and the draw store none of them). The wipe's completion is
// NOT preceded by a clear of its own: in the pass of C3/01E4's 32nd call C0/22D8 still takes its 22DD arm (TMW / TSW 17),
// C3/023F clears `$0350` inside that call, and the op's visit then stores 00 -- MEASURED on the rule's cartridge, the
// attract's loc 01C (`ct.exe --monitor 7F1522:2,7E0350:1,7E0139:1 --from saves/attract_cena_inicial_rule.state --diff
// --writer`): `$7F:1522` = 1717 by C0:22E7 from f767, 0000 by C0:410A on f798, the frame C3:023F clears `$0350` and C0:4100
// `$0139`. So the picture takes the bytes from the next pass itself: CtSceneTick run on a copy of this WRAM and scene, from
// its head to the runner's end. What the copy cannot run is the host's: the joypad latch (C2/84EC, the NMI's) is taken with
// the held pad unchanged, so `$00F0`/`$00F1` (`(held ^ previous) & held`) and their mapped `$00F6`/`$00F7` (C2/8555) read 0
// -- the next frame's pad is not known when this picture is composed; no VRAM DMA (g_ctVramSink); and no SPC: a staged
// `JSL C7:0004` is not posted, and the copy's pass ends with that visit (only the host's SPC can price it, and a post that
// parks the cartridge's CPU is where the picture's lines begin). The module state the tick keeps outside the WRAM is put back
// afterwards (ctAheadStatics, vm_runner.c CtVmMoveStatics), so the live tick never sees the copy's. The host's own legs before
// the next tick (C0/881E's step and touch scan, the camera's request) are this frame's on the copy. MEASURED on the rule's
// cartridge: playthrough leg 95 (loc 0AC, Magus's hall), the picture of the frame `$0139` turns 0D (f83008 there) shows BG1
// whole -- 26FA-271B's TMW 00 over the last circle's tables (479 px at lag -1 when the port kept the circle a picture
// longer); leg 137 (loc 1AD), the first picture of C0/2589 (f66667) is BG3 alone on black -- 25B1-25BF's TM 04 / TS 13 and
// TMW 17 / TSW 00 while that picture's CGADSUB (channel 6's data, the set the pass built) is still 00; the attract's five
// wipe completions (op 93 at cartridge f798 / f5399, op 92 at f2458 / f3468 / f7028): the next picture shows no window
// column (211 px each, x 0 or 255, without the look-ahead; f2459 / f3469 / f5400 also when the copy stops before the runner).
```

Above `static void ctFollowerAnimArm(CtScene* sc, int o, int cur, int advanced) {`:

```
// ---- Party followers: the ROM's velocity ring (disasm/notes/party_follower_ring.md sec. 2, 8) ----
// C0/9E3F, the push, once per frame the lead moves: the head $01AB steps (0x80 entries, AND #7F) and the entry takes
// the lead's velocity $1D32/$1D33 ($7F0C00/0C80), the pre-adjust pair $1D2C/$1D2D ($7F0D00/0D80), both priority
// flags ($7F0E00/0E80) and the shape byte $1D34 ($7F0F00).
// C0/A26B (member 2, cursor $AC) / C0/A2CE (member 3, cursor $AD, gap measured against $AC): no velocity by default;
// when the gap to the one in front is >= 0x18 (lead moving) or >= 0x10 (lead stopped), A29D advances the cursor one
// entry and copies its velocity and priority flags. The follower's position is never written: the integrator
// (C0/AAFD) moves it, so its subpixel fraction survives the walk.
// The facing and animation arm: C0/9ED1 / 9F20 after an advance, C0/9F6F on a hold, all ending in `JSR ($9FF7,X)`,
// the lead's C0/9E84 table (obj_anim.c CtAnimDispatch9FF7), with the index from the entry's pre-adjust pair (advance)
// or (pre-adjust - adj(velocity)) per axis (hold; 0 for an ordinary entry -> the idle chain A1E9).
// Open question (dossier sec. 6): what makes $1D32|$1D33 nonzero on a frame a script, not input, moves the lead;
// the push's `leadStepped` term below stands in for part of it.
```

Above `#define CT_FOL_ON_B0(o) (sc->st[o].addr >= 0 && sc->st[o].addr < sc->blen && (sc->body[sc->st[o].addr] == 0xB0`:

```
// The gate is the follower's own script op. C0/A26B and C0/A2CE have one caller each, C0/3037 and C0/3027 inside
// C0/3002, which is op 0xB0 (and, through C0/2FFD `JSR 3002 / INX`, op 0xAF):
//   3002  LDA $38 / BEQ ->3009 / TYX / CLC / RTS      ; $0138 != 0 (the camera align machine, C0/885A)
//                                                      ;   -> nothing at all, for the lead and the followers
//   300F  LDA $1100,X / BEQ ->3040 (lead: $1A01:=1, JSR 9E29) / DEC A / BEQ ->3030 ($1A01:=1, JSR A26B)
//         / DEC A / BEQ ->3020 ($1A01:=1, JSR A2CE) / else CLC RTS
// A PC's fn0 is `5C 00 B0`: the init Return at prio 7 does `TYX / CLC` (C0/5FB3), so the object sits on the B0
// and runs it every visit. A follower whose ip a call or op 0xD9 (C0/32F4) moved elsewhere gets nothing, nor
// does one parked on 0xB2 (C0/3543, a bare yield). Op 0xAF leaves the ip one byte past itself, so a follower
// whose visit last ran it (atB0) sits right after an 0xAF.
// Not modelled: a visit the runner's raster budget skipped (C0/5A5D); this pass runs once per frame.
```

Above `int lp0 = (int)(sc->fx[lead] * 16.0), lp1 = (int)(sc->fy[lead] * 16.0);`:

```
// The push's gate, decoded: C0/3040 (the lead's op B0: `LDA #01 / STA $1A01,X / JSR C0/9E29`) -> 9E29 `JSR C0/9E84`,
// 9E2C `LDA $1D32 / BNE ->9E3F`, 9E31 `LDA $1D33 / BNE ->9E42`, else `STZ $1900,X / STZ $1980,X / RTS`. So the push is
// the velocity at the lead's B0 visit -- not whether his position moved this frame: the integrate C0/AA07 comes later
// in the iteration, and a wait between them splits the two across frames (playthrough leg 95, 1BF f38: the push at the
// B0, a ten-frame song wait inside a later object's visit, the step at f49). The lead's B0 this pass = g_leadTk.
```

Above `int ranThenCalled = g_ranB0[o] && !CT_FOL_ON_B0(o);`:

```
// C0/3002 runs when the op is dispatched. A follower whose visit ended on its B0 without dispatching it (a Return
// onto the B0 with the five-op budget spent, C0/5AB6) gets no conga that frame; its next visit runs it (landedB0).
// One that ran its B0 keeps the conga even if a later object in the pass calls it off: A26B / A2CE ran in that
// visit (cursor, velocity, the 9ED1 arm), and only the step is gone, since the call's accept arm `STZ $1A80,X /
// STZ $1A01,X` (C0/6031-6034) leaves A810 nothing to integrate.
```

Above `if (sc->folRoamPrev[o] && !roaming && sc->cycles[o] == 0) {   // script/cutscene takes over: release the walk `:

```
// ...but not a ticket the new function has already issued. On the frame a follower leaves its B0 its new
// function has had its visit: the request that moved it (op 0x02-0x07's preempt arm, C0/6031+6034) cleared
// $1A80/$1A01 before that visit, and a move op in it armed a fresh pair, which C0/A810 integrates this same
// frame. The conga never arms a ticket itself (`hasTask` only drives the walk cycle), so a live `cycles` here
// is the new function's.
```

Above `static void ctFolInline(CtScene* sc, int n) {`:

```
// The party trail in the runner's order. C0/3002 is the PCs' op B0: the lead's 3040 -> 9E29 pushes the ring inside his
// visit, a follower's A26B / A2CE takes its cursor, its velocity and its facing and animation arm (C0/9ED1 / 9F20 / 9F6F)
// inside its own -- the arm's idle chain rolls the random cursor (A231 `INC $F8`), which every later object of the pass
// shares. MEASURED on the rule's cartridge, playthrough leg 134 (Death Peak, f40306): the lead (obj 2) and the followers
// (objs 6, 7) roll $01F8 BD / BE / BF in their visits, then obj 11's op 7F (C0/6D09) draws C0 and stays; the port ran the
// followers after the pass, obj 11 drew BE and walked off (45-216 px at the screen's edge, f40455-f40575). So the push
// is made at the end of the lead's visit and a follower's conga at the end of its own; C0/A810's integrate stays after
// the pass (CtSceneUpdateFollowers). A follower the pass did not visit on its B0 keeps the trail's own pass.
```

Above `void CtSceneSetButtons(CtScene* sc, uint16_t heldF2) {`:

```
// --vmdiff's stand-in for the joypad routine (C2/8500), button byte pair only. Belthasar does not call it: its
// host runs the NMI's whole pad latch (field.c fieldPadNmi -> player.c CtJoypadPoll, $00F0-$00FB).
// $00F2 = held buttons, $00F0 = newly pressed, same layout (A=0x80 X=0x40 L=0x20 R=0x10 B=0x08 Y=0x04
// Sel=0x02 St=0x01). C0/0097 latches $00F0 into $0151 for the poll ops 0x3F-0x44.
// Note: the d-pad pair $00F1/$00F3 is not written. --vmdiff forwards the direction to the oracle and syncs the
// lead from it rather than running the player controller.
```

Above `void CtSceneReinitObj(CtScene* sc, int obj) {`:

```
// C0/597D, the PC-object respawn the post-menu reconcile C0/1A03 runs when $7E:2980-82 changed: re-run one
// object's init function (fn0) and reset its script state, so the PC loader inside it (op 0x80 / 0x57)
// re-reads the party and re-derives its slot and sprite. The body is the init pass's per-object body.
// The caller owns the positions: the ROM restores the snapshotted X/Y/prio into the objects the new
// $0197/$0199/$019B name.
```

Above `s->wait = 0; s->waitObj = -1; s->waitPrio = 0;           // (C0/597D: no $1001 write)`:

```
// (The visit countdown $1001,X is left as it is: C0/597D-59D8 writes $1180, $7F:0580-0900 and $1C00 and nothing else,
//  and fn0's ops write the reload $1000 only. MEASURED, playthrough leg 85 (the exchange after Frog joins, loc 08D):
//  C0/0914 restores $1004 / $1008 = 02 02 / 03 02 on f27354, the respawns write $1004 = 01 (C0/4409) and $1008 = 01
//  (C0/4356) but not $1005 / $1009; on f27396 the countdown C0/59F6 takes them 02 -> 01, obj0's `C8 00` resumes and
//  its next op zeroes them (C0/34DC, C0/352F), and objects 2 and 4 run their fn0 tail on f27397. The port reloaded the
//  countdown here and ran them a frame early: Marle and Frog a pose apart, 43-621 px at f27399-f27442.)
```

Above `int CtSceneReconcileParty(CtScene* sc) {`:

```
// C0/1A03's party reconcile: when $7E:2980-82 differ from the shadow $0194-0196, it walks the per-character object
// table $018D..$0193 in the order 0,1,2,4,3,5,6 (`LDA $8D / BMI / STA $6D / JSR C0/597D`, then $8E, $8F, $91, $90,
// $92, $93) and respawns every character's object, not just slots 0..2, since a re-ordered party can bring on a
// character who had no slot. The table is the PC loaders' own store (pcLoaderIdStores: 41E4-4268 `LDA $6D / STA
// $8D+id`, made before their party test, so it holds a character's object whatever mode the test gave it).
// Returns the number of objects respawned. Positions are the caller's (see CtSceneReinitObj).
```

Above `void CtSceneBattleRemoveObj(CtScene* sc, int obj) {`:

```
// battle_forest_return.md AD.3c: the battle epilogue's dead mark. Marks a battle enemy's field object removed: the
// ROM's two bytes below, `$1A81` = 0 (C0/A88D's latch falls: not drawn, not activated, not touched) and the `$1000`
// bit 7 pause (C0/59EC: not scheduled). draw = 2 tags it removed (not hidden). Not the port's `dead`, which is `$1100`
// bit 7 (op 0x0A's kill, C0/625F): a script undoes the mark -- op 0x0C (C0/6282) clears the pause and op 0x90 (C0/4CD5)
// shows it again -- and the cartridge then draws it. MEASURED, playthrough leg 94: Ozzie's barrier's statues (objs 16
// and 17, removed by the first fight's epilogue) are called at priority 4 on f18861, `$1A81` 01 by C0/4CDC on f18867,
// `$0F00` 80 by C0/A8F5, and they rise on the screen; with `dead` set they stayed off it (1199 px on f18900).
```

Above `w8(sc->mem, 0x7E1A81 + (uint32_t)obj * 2, 0x00);                       // C0/0809`:

```
// ...and the ROM's own dead mark, two bytes. C0/07ED-080C (m=1/x=0), the enemy epilogue:
//   07ED: LDA $7E29C6,X / BNE ->080D      ; survivor -> restore field position instead
//   07F3: LDA $1000,Y / ORA #80 / STA $1000,Y     (the store's PC reports as C0:07FB)
//   07FB: LDA $1A81,Y / BPL ->0807 / (JSR C0/734C)
//   0807: LDA #00 / STA $1A81,Y                   (reports as C0:080C)
// So $1A81 := 0x00, not 0x80, plus the $1000 bit 7 cadence pause (the bit op 0x0B writes). The value matters:
// the next battle's eligibility scan C0/0623-0635 reads `LDA $1A81,X / BMI ->063F` (mirrored in field.c), so
// 0x80 would make a defeated enemy eligible again. Derived from the scan; not yet checked on a two-battle capture.
```

Above `static long gSlot1Cyc = -1; static const char* gSlot1Why = NULL;`:

```
// ---- C0/595C: obj0's slot 1, run to its terminator (disasm/notes/obj0_slot1_runner.md) ----
//   595C REP #20 / STZ $6D / LDA $7F2003 / TAX / SEP #20    obj0's slot-1 pointer ($7F2001 + 0*32 + 1*2)
//   5967 LDA $7F2001,X / BEQ ->597C                           the 00 terminator ends it (not executed)
//   596D TXY / REP / AND #00FF / ASL / TAX / SEP
//   5977 JSR ($5D6E,X) / BRA ->5967                           every other op, whatever carry it returns
//   597C RTS
// It writes none of obj0's own script state ($1180, $1C00, $1001, the $7F0580 return rows), so obj0 comes out
// where it was, which the saved CtSS below restores. Three callers in bank C0, each after the $7F:2000 image is built:
//   C0/56C8  the location load (C0/56B0, after the init runner C0/5709)
//   C0/0206  the menu-exit reload chain C0/01A5-0206 (C0/1975; after C0/56D4 re-decompresses the script)
//   C0/0330  the battle-return tail C0/0304-038C (after C0/56D4; before C0/A712 and the regroup C0/5B1F)
// A handler that parks (IP unchanged) would spin C0/595C forever; the port stops there instead.
// Returns the frames its sound posts cost (step's priced JSL C7/0004: `sndFreezeFrames`): the CPU sits in C7's poll for them
// inside the caller's segment, which an NMI-on caller (C0/0330, the battle return) has to wait out before it goes on.
// Its CPU time, op by op as the run takes them: C0/595C's own runner (head 116, a fetch and BEQ 32 per op and at the
// terminator, the ASL / TAX / JSR dispatch 154, the BRA back 18, the terminator's tail 58 -- field_cost.c vm595C's
// constants) around each handler priced on the WRAM it is about to read (ct_vm_op_cycles). The menus' reload prices its
// C0/0206 run with it (field_cost.c ct_field_reload_cycles_slot1). -1 when no ROM image is attached; *why names a path the
// pricing does not walk.
```

Above `if (sc->st[0].addr == at && (op == 0xAD || op == 0xB9 || op == 0xBA || op == 0xBC || op == 0xBD)) continue;`:

```
// 597A BRA ->5967 whatever the handler returned: an op that left X on itself is dispatched again at once. The wait
// ops (C0/2F96, C0/2FC6-2FF9) count one more on each dispatch and leave when the count is N, so a wait inside fn1
// costs no frame -- it spins here. MEASURED, playthrough leg 122 (loc 19E, the Golems' room): fn1 is `E4 06 00 09 0F
// 16 00 04 / AD 02 / E4 00 00 03 0F 06 00 04` -- the light column's BG3 tiles moved aside, then blank ones put in
// their place. Stopped at the wait, the second copy never ran and the column stood in the room.
```

Above `void CtSceneBattleReturn(CtScene* sc) {`:

```
// battle_forest_return.md AD.3b/AD.5 step 3: the post-victory field resume (C0/0330 -> C0/5B1F). Seeds the arrival
// barrier loc[0xFF] ($7F03FE) to 3 - nFollowers, then calls the regroup block (sc->rgBase, ct_regroup.h) on each
// follower PC at priority 0, as C0/5B1F does: push the current IP under the current priority (CtSS ret[]), IP :=
// the block, prio := 0, stop mover/ticket/cadence. The block's `95 00` walks the follower to the lead, `71 FF` +
// `12` counts arrivals, and the last arriver's `E3 01` restores control. No followers: control directly (C0/0359).
// The lead is never called. The enemy removal and PC snap are the caller's (field.c). No-op without rgBase.
```

Above `int CtVmActBoxAt(int mx, int my, int cx, int cy, int carry0, int facing) {`:

```
// ---- C0/1CFC: the action-button probe (disasm/notes/field_action_probe.md sec. 2-3) ----
// The scan starts at the object count and walks down (1D16-1D21; obj0 is never probed), skipping $0F00,X == 0,
// $1100,X bit 7 and the player (1D36 CPX $97; class 7 skips this test), and the first object accepted by the
// per-facing range test (1D3A `JSR ($1D56,X)`) wins: carry set, $EB = the target. Not the nearest.
// The four handlers (C0/1D5E up, 1D84 down, 1DAB left, 1DD1 right) have the shape of the NPC-solid box C0/5BFA:
// signed primary-axis delta (BPL/BMI reject), one's-complement absolute value, `CMP #01C0`, then the cross axis
// `CMP #00C0`. In 12.4 units that is 28 px along the faced axis and 12 px to either side.
// Note: the first SBC has no `SEC`. On the normal path it inherits `1D36 CPX $97`'s carry, C = (obj > playerObj)
// (equality already removed by its BEQ), the rule C0/5BD7's `CPX $6D` gives the solid box; the `$1100,X == 7`
// arm at 1D48 inherits `CMP #07`'s equality, C = 1. So a lower-index object measures one subpixel further. The
// second SBC always runs with C = 0 (after `CMP #01C0` with BCS not taken), so the cross delta is always -1.
```

Above `int CtVmInvokeGate(const uint8_t* w, int obj, int prio, int minPrio) {`:

```
// ---- Invoke prologue (C0/5AC5 activate, C0/3154 touch) ----
// The two invokes are the same seven instructions with one immediate different (`python tools/romdis.py 3154 24`,
// `romdis.py 5AC5 24`): LDX $EB, then four tests that each take the shared bail:
//   +02  LDA $1C01,X / BNE      ; (1) a pending cross-object wait (op 0x08 sets, op 0x09 clears)
//   +07  LDA $1100,X / BMI      ; (2) deactivated (op 0x0A, C0/6254: $1100,X := $80)
//   +0C  LDA $1000,X / BMI      ; (3) paused      (op 0x0B, C0/6269: $1000,X |= $80)
//   +11  LDA $1C00,X / CMP #imm / BCC   ; (4) busy: #02 for the activate, #03 for the touch
// (3) matters: the probe C0/1CFC never tests $1000,X and the activation pass C0/A88D does not either, so a
// paused object stays drawn and probed, and only this prologue refuses it.
// Stand-in: `prio` for $1C00,X, which the port does not maintain in WRAM (it reads it only to seed). The live
// priority is st->prio (7 when idle; the Return handler C0/5F74's `INC $1C00,X` at C0/5FA0 walks it back up),
// and --vmdiff compares it against the oracle's $1C00. $1C01,X is maintained by ops 0x08/0x09 (C0/6240 /
// C0/624B, its only writers). Checked by `ct.exe --sweepact`.
```

Above `static void vmTouchPush(CtScene* sc, int obj) {`:

```
// C0/31B1, the push: C0/3154's tail (31AD `JSR C0/31B1`), run whether or not the touch installed fn2. A touched object
// whose $1B01,X has bit 1 is shoved one tile the way the lead faces, by the engine's own program: C0/5D68's six
// bytes at $7F3780 (C0/5D26's MVN), `96 tx ty / FF 9D / 00` (move to the tile, clear the latch, Return).
//   31B1 LDA $54 / BIT #02 / BNE -> RTS            one push at a time: the latch FF 9D (C0/41DC `LDA #02 / TRB $54`) clears
//   31BC LDA $1C00,X / BEQ -> RTS                  an object already at priority 0 (being pushed) is not pushed again
//   31C4 LDY $EB / LDA $1B01,Y / BIT #02 / BEQ     not pushable
//   31CD LDX $97 / LDA $1600,X                     the lead's facing: 0 up (3202), 1 down (3217), 2 left (31ED), else right
//                                                  (31DA) -- the tile word (Y << 8 | X) of the object's tile bytes, +-1 on
//                                                  that axis in 8 bits; up from row 0 or left from column 0 refuses
//   LDA $7E7040,X / BMI -> RTS                     the tile there mover-solid: refused (the word is not masked)
//   3228 STA $7F3781 (the program's operands); `$7F0580[$1C00 * 80 + $EB]` := `$1180,X` (the running IP, saved at its
//   own priority); `$1180,X` := 177F, `$1C00,X` := 0, STZ $1A80 / $1A01 / $1001; `LDA #02 / TSB $54`.
```

Above `void CtSceneAdvance(CtScene* sc) {`:

```
// ---- Textbox unpark: the box machine's own $0129 (disasm/notes/field_textbox_unpark.md) ----
// The textbox family is six two-visit blocking ops, 0xBB/0xC1/0xC2 (plain) and 0xC0/0xC3/0xC4 (decision), all
// parked on the same byte. Op 0xC2, C0/35FC:
//   3606 LDA $29 / BNE ->3640        ; $0129 != 0 -> TYX / CLC / RTS: the IP does not advance
//   3612 LDA #01 / STA $7F0A00,X ... LDA #01 / STA $29 ... CLC / RTS   ; first visit: open, park
//   3635 LDA #00 / STA $7F0A00,X / TYX / INX / INX / SEC / RTS         ; a later visit: advance
// The only other reader of $0129 is C0/1DF4, the A-button treasure probe.
// The script resumes on the first scheduler visit at which $0129 == 0; the box machine clears it at the end of
// its close ramp C0/2032 (four DECs, the last untested, so with $0127 = 0x28 C0/204F STZ $29 fires on frame 11).
// The resume therefore depends on the object's own visit phase, not a fixed count. The op sets $0129 = 1 when it
// opens the box, the host's dismiss sets $0129 = 0x0D (C0/2081) and re-arms $0127 = 0x28 (C0/1FF8's immediate),
// and the ramp drains in CtSceneTick. The VM reads only zero vs non-zero.
```

Above `void CtSceneTextboxPause(CtScene* sc, int n) {`:

```
// The typewriter met an in-string pause (`03 n`, C2/5945: $0215 = 03, $0216 = n): C0/2176 -> 21A8.
//   n != 0: `STA $4202 / LDA #0F / STA $4203` -> $0134 = n * 15, `LDA #07 / STA $29`, then 21A3 `LDA #01 / STA $36`
//   n == 0: 21AB `BEQ ->21D8`: `$29 = 7 / $36 = $81`, $0134 left as it stands (0 after a pause ran out: the box closes
//           on the next frame, 2096 -> 2081; FFFF if the last thing was a press-wait: the press spends it and closes)
// The countdown and what follows it are state 7's (the box machine, above).
```

Above `int CtSceneTextboxUnparking(const CtScene* sc) {`:

```
// The host's view: the box is dismissed (draw it ramping out) while the VM is still parked.
// The window belongs to the box machine, not to the op's park latch. C0/1FCD (state 5) is the only place a
// window is created (`LDA $26 / BNE ->1FF8` takes the open ramp if one exists; otherwise it sets $0126 =
// 1 top / 2 bottom, zeroes the height $0127 and calls C0/20F2), and the close ramp's tail clears both:
//   204D STZ $29 / 204F STZ $26 / 2051 LDA #20 / 2053 TRB $54 / 2055 RTL
// The op's later visit (C0/3635) only clears the per-object latch and advances the IP. So both post-dismiss
// states, 0x0D (ramping out) and 0 (gone), are "not an open box", including the frames between the ramp
// draining and the op's next visit.
```

Above `int  CtSceneMainLoopParked(const CtScene* sc) { return sc ? (sc->sndPostResumeFreeze || sc->sndWait > 0 || gE0`:

```
// The main loop is parked; asked before this frame's tick (the host's legs run ahead of it). A sound op whose
// `JSL C7/0004` crosses N frames holds the CPU inside the main loop's VM visit, and until it returns no leg of the
// loop runs: not the player controller C0/8833 (inside the lead's visit, already spent), the A handler or the box
// machine. That is every frame the tick loses (sndWait > 1, or the overrun's window) and the return frame
// (sndWait == 1: the iteration resumes after the VM, at C0/A810).
// ...and a frame inside C0/21E1's entry 0C (C0/264F, the main loop's C0/00B1), or the one its RTS returns into.
```

Above `static char g_ctName[8][8] = {`:

```
// The character name variables: the field engine's copy of the RAM name buffers at $7E:2C23 (6-byte records,
// 5 chars + $00, by char-id; record 7 = Epoch at $7E:2C4D; token handler C2/5B15, pointer table C2/5FD8).
// New-game defaults, stored as ASCII, which the field font's cGlyph renders like the CT-charset bytes the ROM
// holds. Char-id order: Crono Marle Lucca Robo Frog Ayla Magus (0-6), Epoch (7).
//   0 Crono = A2 CB C8 C7 C8   1 Marle = AC BA CB C5 BE   2 Lucca = AB CE BC BC BA
//   3 Robo  = B1 C8 BB C8      4 Frog  = A5 CB C8 C0      5 Ayla  = A0 D2 C5 BA
//   6 Magus = AC BA C0 CE CC   7 Epoch = A4 C9 C8 BC C1
// Mutable, so the name-entry screen (op 0xC8) can rewrite a name. Max 5 chars.
```

Above `if (!sc || !sc->mem || !gRomImg) { const char* t = "{item}"; for (; *t && o < cap - 1; t++) out[o++] = *t; con`:

```
// `LDA $7F0200 / AND #00FF`: the item id is the script's local 0 (the item ops' `4F id 00` put it there),
// times 11 (`$4202/$4203`) + `$0B5E` + 1 in bank $CC: an item record is its icon byte, then the name. C2/5D23
// takes up to 10 bytes, ending at the first 0xEF (padding). The bytes are the CT charset the renderer draws
// (cGlyph takes 0xA0-0xF3 raw); 0xFF, the space inside a name, is the font's blank glyph of advance 4, the
// renderer's ' '. Without a scene there is no RAM to read: keep the tag.
```

Above `void CtSceneDecisionInput(CtScene* sc, int aPressed, int upPressed, int downPressed) {`:

```
// C0/1ADF, the decision box's cursor arm. While $0162 != 0 it owns the whole input frame (C0/1927 `LDA $62 /
// BEQ ->192E / JSR C0/1ADF / RTS`; the ordinary input path bails on the same byte at C0/1934). $0162: 1 =
// requested, not armed (1ADF: the press is only eaten, 1B0C); 2 = live (1AE7 down / 1AEE up move the cursor
// $0163, wrapping between $0164 and $0165 (1B19 / 1B29); 1AF9 A confirms, $0162 := 3); 3 = confirmed (1AFE:
// $0166 := $0163, the line the completion arm stores as `result`, and $0163 := 4). The host calls this every
// frame from its input block, in C0/1927's slot.
```

Above `void CtSceneArrivalPriorities(CtScene* sc, int onMap, uint8_t z6a, uint8_t p6e, uint8_t p6f) {`:

```
// C0/9DC3 (BRL from C0/5926, the end of the load's object pass): its WRAM half. The host (field.c
// fieldArrivalTileMode) runs the tile half -- C0/9AC8 on the arrival tile $0102/$0103, $66 = 80 / $68 = FF, C0/9AD3 --
// and hands in its $6A/$6E/$6F. `onMap` = 0 when the fetch fell off the map (none of 9DEA-9E22 then).
//   9DC3-9DC9  STZ $01AB / $01AC / $01AD          9DCC-9DDA  $7F0C00 / 0C80 / 0D00 / 0D80 = 0
//   9DF8-9DFE  $0155 = $6A, or 1 when it is 0
//   9E01-9E0B  the lead ($0197): $0C00,X = $6E, $0C01,X = $6F
//   9E0E-9E1D  the other two ($0199, $019B): both halves = $6F
```

Above `w8(mem, 0x7E1E00, 0x00);                     // C7/0192-0194`:

```
// ...and the callee's teardown, which is unconditional. C7/0150 does `LDX #1E00 / PHX / PLD`, so `$00` in
// bank $C7 is $7E1E00, and the routine's one exit C7/0192 `SEP #20` / C7/0194 `STZ $00` is reached from every
// path, including the early ones (C7/0157 `LDA $05 / BPL`, C7/015B `LDA $00 / BEQ`). So the command byte is
// zero after the JSL returns, sink or no sink.
// Note: through w8, not a raw store: a raw stage-and-clear XORs to zero within one tick and would drop the
// byte out of the write mask.
```

## src/core/room/move.c (rc_move.py)

Above `void CtBuildVelocityPriority(uint8_t* r, const uint8_t* rom, int idx) {`:

```
// ---- C0/ACFD: field velocity + priority builder ----
// Twelve callers in bank $C0 (4EBD 4F03 4F5A 4FE0 507A 511F 518A 520E 52B6 5343 5406 54EB); op 0x92 calls it
// at 4EBD and op 0x96 at 4FE0. Includes the $1C80,Y bit-0 gate, the bounce retry and the DP staging bytes
// $01D9/$01DB-$01E1/$01E5.
// ACFD SEP #10 makes X/Y 8-bit for the body and ADF7/AF24 REP #10 restores them (op 0x92's 4EC3 LDX $C7 relies
// on it). The body exists twice: ACFD..ADF9, and a near-copy AE37..AF26 re-entered after a bounce; the
// differences are marked below.
// The cell index is built in the accumulator (AD8D-AD97): the tentative Y's high byte stays in B while
// LDA $E0 loads the tentative X's high byte, and REP #30 joins them as tileY*256 + tileX before AND $1D1E.
// C0/AF30 is not part of this routine: it has no static caller in the ROM and only branches into the second
// copy (AF46/AF4B -> AE97).
```

Above `static int ctArriveSnap305D(uint8_t* r, int idx) {`:

```
// C0/305D: the arrival snap, reached from C0/515F when the move has reached its target tile and $1C81,X bit 0 is
// set. Zeroes both velocities and moves the object one pixel per frame toward the tile's X centre and Y bottom,
// arming $1A01 = 1. `$1800,X & $F0` is the pixel within the tile << 4 ($80 = centre, $F0 = bottom); #10/#F0 are
// +/-1 px. Both axes can be armed in one call (307B/3082 fall through to the Y test).
// Returns 1 = SEC (still snapping, the caller yields), 0 = CLC (in place, the move is done).
```

Above `static void ctMoveStepAnim5614(uint8_t* r, int idx);`:

```
// C0/5614: the scripted mover's anim-mode selector, run at step issue by the move opcodes (op 0x96 at 4FA5 and
// 4FE3); the counterpart of the player's C0/9E84, keyed on the velocity just built.
//   cfg = $1780,X: 0 -> the speed test; 3 -> if $1680,X != $FF, $1780,X = 1 and return, else $1780,X = 0 and
//   fall through (562D); any other value returns.
//   5630 speed = |$1900,X| + |$1980,X| in 8 bits (0x80 + 0x80 wraps to 0, standing); 5638 STA $D9 leaves |velX|
//   in $01D9. speed 0 -> mode 0 (idle); < 0x20 -> mode 1 (walk); else $1100,X >= 4 ? mode 1 : mode 6.
// Every arm ends in C0/9E84's CMP-guarded tail: an unchanged mode resets neither phase nor timer.
```

Above `void CtVmTileCopyE4(uint8_t* r, const uint8_t* script, int ip) {`:

```
// C0/3D97: op 0xE4, the immediate scripted tile copy. Eight bytes, CLC. It stages the same operands as op 0xE5
// but runs JSR C0/AF4E itself, so the copy is done when the op returns. It does not write $0145 (0xE5 only, a BG
// re-upload selector); both ops pass the full $0144 to AF4E.
// `script` is the image the IP indexes ($7F:2001 in the ROM): CtFieldRunnerOne passes WRAM, the live VM its own
// buffer, so `ip` is the live IP either way.
```

Above `static int ctVmSoundPost(uint8_t* r) {`:

```
// $C7:0004 sound-mailbox post, closed-gate case only. $C7:0004 = JMP $C7:0140, whose first test (70157 LDA $05 /
// BPL) skips to the epilogue when $1E05 bit 7 is clear; only the epilogue's 70194 STZ $00 runs, so $1E00 is
// cleared and $1E01-$1E03 stay (which keeps $1E03 sticky between ops). $1E05 is the driver's latch: $E0 when
// uploaded and idle ($C7:013B, $C7:0614), the song id during a load ($C7:01B3).
// Not ported: the open-gate path ($C7:061C writes $2140-$2143 and waits for the SPC's echo). It returns 0 and
// the caller traps; the driver itself is src/audio/audio.c.
```

Above `int ctVmC1Gate(uint8_t* r, int leaf, int y) {          // declared in move.h; ct_vm.c calls this body too`:

```
// ---- The $C1 call gate, C1/CFC2 ($C1:8003 = JMP C1/CFC2) ----
// A prologue, an indexed JSR through the six-entry table at $C1:D126, and an epilogue; no hardware, no waits,
// every loop bounded by CPX #0100. The prologue sets DB = $7E, DP = $0000 and A = 0 (LDA #0000 / SEP #20); Y is
// the argument. PHP/PLP bracket the call, so only A reaches the caller.
// It owns $7E:2400-24FF (item ids), $7E:2500-25FF (counts), $7E:2C53-2C55 (24-bit gold) and the scratch
// $AEF7/$AEF9 (16-bit) + $AEFB.
```

Above `int CtVmItemFamily(uint8_t* r, const uint8_t* script, int ip, int* outIp) {`:

```
// ---- The $C1 item and gold ops: C0/3780 (0xC9), 37B1 (0xCA), 37C7 (0xC7), 37E3 (0xCB), 3827 (0xCC),
// 385B (0xCD), 3874 (0xCE) ----
// Each stages an argument in Y and a leaf index in A and calls JSL $C1:8003. Lengths and operand widths differ:
//   0xCA/0xCB/0xC7 ip+2 (LDX $C7 / SEC / RTS, no INX); 0xCD/0xCE ip+3 (16-bit operand);
//   0xC9 ip+3 or branch; 0xCC ip+4 or branch. Carry is set on every exit.
// 0xC7 is 0xCA with the id read from the locals (37DD LDA $7F0200,X, X = operand*2), then 37E1 BRA ->37BC.
// The script comes in as a pointer: CtFieldRunnerOne passes ram + 0x12001 (the ROM's $7F:2001); the live VM
// (ct_vm.c) passes its own body, since it does not model $7F:2000. Every other address is WRAM and the same for
// both (ct_wram_layout_assert). Returns 1 if `op` is in the family (new IP in *outIp), else 0.
```

Above `// C2/8CBE -- the reserve insert loop, shared by leaves 1 and 2. Pushes 'a' into slot 3 and walks the`:

```
// ---- The $C2 party gate, C2/8C36 ($C2:8004 = BRA -> JSR C2/8C36) ----
// Used by 0xD2 (489 sites), 0xD3 (127), 0xD4 (127), 0xD0 (66), 0xCF (44), 0xF8 (25), 0xD7 (12), 0xD1 (4), and
// 0xF9/0xFA (1 each), 0xD5 (leaf 10, equip: the Blackbird's confiscation). No hardware or waits; the only long accesses
// are three ROM table reads and two MVN blocks.
// The prologue sets DB = $7E and DP = $0400 ($C0 = $7E:04C0); SEP #30 makes A/X/Y 8-bit, so STY $C0 / STX $C9
// truncate.
// PHP (8C38) / PLP (8C57) bracket the call, so no leaf's carry reaches the caller: each op exits with its entry
// carry, which is 0 (5AAD ASL A is 16-bit on a value below $100). Ops 0xD0/0xD1/0xD3/0xF8/0xF9/0xFA therefore
// end the visit; 0xCF/0xD2/0xD7 set carry after the call, and 0xD4's carry is its last CMP $D9.
// The gate does not preserve X: C2/82E1 always ends at X = $2830 and C2/834D's PLP narrows it to $30, which op
// 0xF8's second STX $C9 shows.
```

Above `static int ctVmC2Leaf10(uint8_t* r, const uint8_t* rom, int romLen) {`:

```
// C2/8D8F (leaf 10, op 0xD5 `D5 pc item`): equip. Item 0 puts the PC's four slots back to the empty ids, C2:8DDF
// 00/5A/7B/94 into the record's +29/+28/+27/+2A (C2:894F), Ayla's record ($2790) keeping her weapon (8DB3 CMP #2790
// -> INC $CC); any other item goes to the slot C2/8881 finds for it (the bounds C2:88A8 5A/7B/94/BC: weapon, armor,
// helmet, accessory; past BC nothing), the slot's old item into the bag (C2/8791) and the new one out of it (C2/87D5).
// Both arms end in C2/8D1C (max HP) with REP #30 left on, so the gate's STA $C1 is 16-bit: `wide`.
```

Above `int CtVmMoveSnap30B3(uint8_t* r, int idx) {`:

```
// C0/30B3: the $1C81 bit-1 alignment snap (sibling of C0/305D), shared with the live VM's move family (ct_vm.c
// moveOp). The target index is in $01E9/$01EA (the caller's 16-bit STX $E9). Both compares use the 16-bit
// position masked to $FFF0 (whole pixels); $01D9/$01DA holds the self side and ends holding sy past the X test.
// Returns 1 = SEC (still aligning, the caller yields), 0 = CLC (aligned).
// Note: tools/romdis.py desyncs inside this routine at 313C; decode it from the raw bytes.
```

Above `void CtAnimTimerTick(uint8_t* r, const uint8_t* rom, int romLen, int idx) {`:

```
// C0/C98A: the enqueue (C98A-CA06) and the reload (CA09-CA75).
// $76/$77 are the head and tail of a FIFO of objects waiting for the sprite assembler; the next pointer is $1081,X
// and any value >= $80 is null. C0/CA76 pops from the head under a raster budget, so an object can still be queued
// when its timer fires again; the phase INC happens only on an accepted enqueue, so the animation advances at the
// rate the assembler drains.
// $1100,X picks the end: >= 3 appends at the tail (C9A6), 0 pushes at the head (C9D0), 1/2 append (C9E2) unless the
// one-shot $78 == 2 sends it to the front (and clears it); bit 7 never enqueues. `ct.exe --sweepc98a` covers it.
```

Above `{ int v = r[0x10B01 + idx];                               // $7F0B01,X ($7F is at +0x10000)`:

```
// CA4F-CA69, the mode-2 ping-pong. $7F0B01,X is the direction/repeat state, read with two chained DECs:
//   v == 1 -> DEC $1681,X only (CA54 -> CA66): the phase walks backward
//   v == 2 -> $7F0B01 = 1, then DEC $1681,X (CA57 -> CA61/CA62 -> CA66)
//   else   -> $7F0B01 = v - 2, $1681 = 0 (CA59/CA5D)
// So the sequence plays forward to its $FF sentinel and then reverses instead of restarting.
```

Above `static void ct9E29Apply(uint8_t* r, int idx) {`:

```
// C0/9E29: the PC controller's apply, reached from C0/3040.
//  1. The velocity: $1D32/$1D33 (from C0/881E) go to $1900,Y/$1980,Y; when both are zero the ROM branches to
//     9E36 and STZs them instead.
//  2. The party path-history ring: seven arrays at $7F0C00, $0C80, $0D00, $0D80, $0E00, $0E80 and $0F00, indexed
//     by the 7-bit cursor $AB (INC A / AND #7F, 128 entries). Followers walk this trail. Written only on the
//     non-zero arm: a stationary frame records nothing.
// 9E29 calls C0/9E84 first (CtPlayerAnimSelect); it does not touch the velocity, so it is not called here.
```

Above `int CtObjActiveGate(uint8_t* r, int idx) {`:

```
// ---- C0/A88D: the object activation gate ----
// A predicate recomputed on each call, not a stored flag. Both arms of C0/A810's per-object dispatch reach it
// (A82D for state >= 3, A873 for state < 3), and on its carry (BCC) both skip C98A (anim), A98A (unlink), AB45
// (screen position) and A9CD (relink). Only state 7 (-> C0/A947) and state 8 (skipped) bypass it. The latch
// $0F00,X is a pure function of the predicate ($80 or $00): A8E5 and A913 only skip the edge work.
// Not included (separate mechanisms): the rising-edge one-shot A8EA-A904 ($0E80/$0E81 = $80, $1681/$1601/$1B00 = 0,
// $0F01 = $FF) with its sub-calls C0/7170 and C0/734C (the OBJ palette allocator, in ct_vm.c, see
// disasm/notes/objpal_allocator.md) and C0/6F9A / A9CD / EA42 / 7056 / A98A (ported in this file); the falling-edge
// tails A924-A932 ($0129 = $0D when $7F0A00,X and $0130 allow) and A934-A93C ($7F0B01,X = 2 when non-zero).
// `ct.exe --sweepa88d` checks the carry, the window bytes and the latch.
// ct_vm.c has an equivalent predicate for the live VM, which reads the position from sc->fx[] floats instead of
// $1801/$1881.
```

Above `void CtVmTouchRedirect(uint8_t* r) {`:

```
// ---- C0/3154: the player's touch redirect ----
// Op 0xB0's state-0 arm ends 304A LDX $6D / 304C LDA $1600,X / 304F JSR C0/5B8D / 3052 BCC / 3054 JSR C0/3154.
// C0/5B8D sets carry iff $01EB bit 7 is clear, i.e. the touch latch holds an object index rather than the $80
// that C0/881E re-arms each frame (304C's LDA is dead: 5B8D overwrites A). This is how a walking NPC's script is
// preempted into its encounter.
// C0/3154 is op 0x02's call arm with the target taken from $01EB and both priority and function slot fixed at 2;
// its guard LDA $1C00,X / CMP #03 / BCC is op 0x02's newp < cur with newp = 2.
// Not ported: the tail C0/31B1 (called at 31AD on both non-reject paths), gated on $0154 bit 1: a tile-based shove
// of the touched object through $7E7040 with four facing arms. `ct.exe --sweeptouch` sets that bit so the ROM's
// BIT #02 / BNE ->31BB skips it.
```

Above `static int ctVmCall02(uint8_t* r, int ip, int tgt, int* carry) {`:

```
// C0/5FB6 op 0x02, the priority call, and C0/5FBE its body, entered with the target index in A. Op 0x02 reads the
// index from the script (5FBA); op 0x05 joins at 5FBE (BRL) with it taken from the party-slot table. Y is ip+1 at
// the join for both. Three bytes: operand 1 = the target object, operand 2 = the new priority (high nibble) and
// the script-function slot (low nibble). Every arm exits at ip+3 with carry set (the rejects reach 6039, which adds
// the INY they skipped). $7F0580 holds a 128-byte row per priority level, indexed by object (the multiplier: x128).
// `ct.exe --sweepop02` checks it.
```

Above `static int ctVmCall04(uint8_t* r, int idx, int ip, int tgt, int* carry) {`:

```
// C0/6109: op 0x04, the blocking priority call. Unlike 0x02 (issue, exit SEC at ip+3), it issues the call and then
// parks on its own opcode byte until the target finishes. The caller's $7F0980 latch splits the visits: 6109 LDX
// $6D / LDA $7F0980,X / BEQ ->611A (fresh) / BRL ->61A7 (poll); 61A0 sets it on issue, 61DC clears it on
// completion. Three bytes (opcode, target, priority<<4 | fn slot), but it never executes INY; the exits are
//   6114 TYX/INX/INX/INX/SEC -> ip+3 (fresh: target not runnable)   61A4 TYX/CLC -> ip (fresh: issued or wait)
//   61E0 TYX/INX/INX/INX/SEC -> ip+3 (poll: call completed)          61E6 TYX/CLC -> ip (poll: still running)
// Differences from op 0x02: a busy target ($1C01,X, 6127) parks instead of skipping; there is no defer arm
// (614C/614E park on both equal and greater); the poll arm does not re-test $1C01,X (61B4/61B9 test only $1100,X
// and $1000,X).
// C0/6122 (fresh) and C0/61AF (poll) are the joins, entered with the target resolved: op 0x04 reads it at
// 611E/61AB, op 0x07 BRLs here with it taken from the party-slot table. Y = ip at both.
```

Above `static void ctVmCall03(uint8_t* r, int ip, int tgt, CtHRet* hp) {`:

```
// C0/6086: op 0x03's body. Op 0x02 never parks and op 0x04 blocks until the callee finishes; op 0x03 parks while
// the target is unavailable (busy, or running something at least as urgent) and continues once it has issued. No
// defer arm (60B0/60B2 send equal and greater to 6106, which parks the script) and no $7F0980 latch.
// Y is ip at the join (607E TYX/INX, no INY): operand 2 is at ip+2; the exits are 6100 TYX/INX/INX/INX/SEC
// -> ip+3 and 6106 TYX/CLC -> ip.
```

Above `static void ctVmMoveActorOp(uint8_t* r, const uint8_t* rom, int idx, int ip,`:

```
// C0/5228, C0/52D3 and C0/536B: one move-toward-an-actor body in three variants (the same 152-byte shape).
//   `anim`   writes the facing $1600 and calls C0/5614 / C0/568B: ops 0x94/0x95 (5228) and 0x98/0x99 (536B);
//            not ops 0x9E/0x9F (52D3), which run the collision test on the old facing as op 0xA1 does.
//   `legged` keeps the $1A80 leg counter and takes its ticket from the script byte at ip+2 instead of $1000:
//            ops 0x98/0x99 only, which is why they are three bytes.
// Note: C0/568B reloads X = $6D itself, so every arm that calls it acts on self whatever X held.
```

Above `static void ctVmPartyRelease(uint8_t* r, int dp, int xr, int lit) {`:

```
// C0/32C8 and its four copies: release one party slot's object. Ops 0xD9 and 0xDA hold five near-identical copies,
// differing in the DP slot pair and the literal parked in $1180.
//   `xr`  the index the reads use. Op 0xD9's first copy loads it with a 16-bit LDX $97 (32CA); the other four use
//         TAX (3350, 33D7, 34A3, 34F6) on an 8-bit A with a zeroed high half. They differ only when $0198/$019A/
//         $019C is non-zero.
//   `lit` $171F / $173F / $175F for 0xD9's three slots, $16FF for both of 0xDA's.
```

Above `struct { int len, sw; } K;`:

```
// Nine handlers, all INY-driven, SEC and straight-line, varying in source, destination and store width:
//
//   op  len  source                       destination            store
//   50   4   immediate word  @ip+1        local[byte @ip+3]      16-bit
//   51   3   local[byte @ip+1]            local[byte @ip+2]       8-bit
//   52   3   local[byte @ip+1]            local[byte @ip+2]      16-bit
//   53   4   global[word @ip+1]           local[byte @ip+3]       8-bit
//   54   4   global[word @ip+1]           local[byte @ip+3]      16-bit
//   55   2   global[0], read 8-bit        local[byte @ip+1]       8-bit
//   56   4   immediate byte  @ip+1        global[word @ip+2]      8-bit
//   58   4   local[byte @ip+1]            global[word @ip+2]      8-bit
//   59   4   local[byte @ip+1]            global[word @ip+2]     16-bit
//
// A local index is a byte and is doubled (ASL A, stride 2, the array of ops 0x12 and 0x71..0x77); a global
// index is a word used raw. The 8/16-bit pairs (0x51/0x52, 0x53/0x54, 0x58/0x59) differ only in where SEP #20
// sits relative to the store.
```

Above `static int ctVmOp00(uint8_t* r, int idx, int ip, int* carry) {`:

```
// C0/5F74: op 0x00, the return that partners op 0x02's call.
//   prio == 7 -> 5FB3 TYX / CLC: no writes, IP unchanged; the object parks on the op (priority 7 = nothing to
//                return to, the idle terminator).
//   prio <  7 -> clear our own $7F0580 slot (16-bit), then walk down in urgency (slot += 0x80, INC $1C00,X per
//                step) until a non-zero slot appears, and return that word as the new IP. It is an absolute script
//                address and can be behind the entry IP.
// Note: the ROM writes each intermediate $1C00 value (prio+1, prio+2, ...).
```

Above `static int ctVmCompare(const uint8_t* r, int mode) {`:

```
// C0/6467: the comparison predicate table the conditional branches dispatch through (6307 / 6433 JSR ($6467,X),
// X = mode*2). Each handler exits CLC when the predicate holds (the shared exits C0/64B3, C0/651F) and SEC when
// not, so the branch ops jump on SEC ("jump if not").
// Sixteen modes: 0-7 compare the 8-bit $01D9 with $01DB; 8-15 are the same predicates on the 16-bit pairs
// $01D9/$01DA vs $01DB/$01DC (each opens with REP #20: C0/64CF, 64DB, 64E7, 64F5, 6503, 6511, 6523, 652F).
// Note: src/core/room/ct_vm.c's cmp_ masks the mode with & 7.
```

Above `static void ctVmBranchTakenAt(uint8_t* r, int base, CtHRet* h) {`:

```
// C0/6349: the taken-branch tail shared by ops 0x12 (630A BCS ->6349) and 0x16 (6436 BCC ->643B / 6438 BRL ->6349):
//   6349 REP #10 / LDX $C3 (the spilled base) / 634D LDA $7F2001,X (the displacement) / 6351-6356 STA $D9 (16-bit,
//   overwriting the compared value) / 6358 TXA / CLC / ADC $D9 / TAX / 635F SEC.
// The base is whatever the op spilled to $01C3, the displacement's own address: ip+4 for ops 0x12, 0x14, 0x15 and
// 0x16, ip+5 for op 0x13 (a two-byte immediate comparand).
```

Above `if (r[0x012D] == 0) { h.ip = ip; h.carry = 0; h.ok = 0; *hp = h; return; }`:

```
// C0/3570: arm a dialogue/text request and wait on it (3207 static sites in the 504 scenes). Four arms;
// only one consumes the op's two bytes.
// Arm 1: 3570 LDA $2D / 3572 BNE ->357A continues when $012D is non-zero. With $012D == 0 it falls into
// 3574 LDX #$7FE0 (16-bit immediate) / 3577 BRL C0/2E1E: forced blank, NMI and IRQ off, CGRAM painted from
// X, then BRA -2 forever, a fatal-error hang. $012D is a required precondition; the port traps.
```

Above `void CtVmChangeLocVars(uint8_t* r, const uint8_t* script, int ip, CtHRet* out) {`:

```
// Op 0xE2, ROM C0/3B9E: stage a location change from four locals: op 0xE0's fade variant (C0/3AB7: the same $0117
// latch, the same $0119 counter C0/0C8A drains, the same park), with every operand the index of a local. D = $0100:
//   3B9E LDA $17 / BMI ->3C02                    a change already pending: 3C02 TYX / CLC -- park
//   3BA2 STY $C7                                 the entry IP (16-bit)
//   3BA4 INY / TYX / LDA $7F2001,X / REP #20 / AND #00FF / ASL / TAX / LDA $7F0200,X / STA $12
//                                                the location = the local's whole word (no AND #01FF, unlike 3AC5)
//   3BB7 .. SEP #20 / LDA $7F0200,X / STA $14    tile X  = the second local's low byte
//   3BCA .. STA $15                              tile Y  = the third's
//   3BDF .. STA $16                              the facing byte = the fourth's, as it is (no 3AD4 LSR / TSB build)
//   3BF4 LDA $17 / ORA #80 / STA $17 / LDA #0F / STA $19
//   3BFE LDX $C7 / CLC / RTS                     X = the entry IP: the object parks on the op
// Example: the inn at loc 00C leaves the way back in $7F0166..016C; loc 10F's obj0 copies it into locals 0A-0D and
// leaves with `E2 0C 0A 0B 0D`. Shared with the live VM (ct_vm.c step()). `script` = the $7F:2001 base.
```

Above `void CtVmColorFx(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* o`:

```
// C0/4892: op 0x88, the per-object colour/palette effect, shared with the live VM in ct_vm.c like CtVmItemFamily
// (the blob's MVN source is the script too). `idx` = obj*2. Always handles the op (out->ok = 1).
//   operand == $00              -> 48C0  restore: free the slot and re-upload the palette
//   operand == $20 or $30       -> 4919  a 4-byte effect (whole values, tested before the mask)
//   (operand & $F0) == $40/$50  -> 4970  a 5-byte effect
//   (operand & $F0) == $80      -> 49F8  a variable-length direct palette upload
//   anything else               -> 48BD  ip+2, SEC, no writes
// 4892 STY $C7 spills the op's own IP (no INY) and every arm advances from it. The slots are C0/4B2C's
// (ctVmOp88Alloc); on a full table the allocating arms still consume their operands and exit CLC.
```

Above `int CtVmPartyGateFamily(uint8_t* r, const uint8_t* rom, int romLen,`:

```
// ---- The $C2 party / roster / inventory-count family: C0/388D (0xCF), 38BE (0xD0), 38D3 (0xD1), 38E8 (0xD2),
// 37F9 (0xD7), 3919 (0xD3), 394E (0xD4), 3A68 (0xD5), 3E5C/3E6E/3E75 (0xF8/0xF9/0xFA) ----
// Ten ops over 896 static sites, all reaching JSL $C2:8004 with a leaf index. Shared with the live VM (ct_vm.c),
// see disasm/notes/vm_two_implementations.md.
// The carry varies: 0xD0/0xD1/0xD3 end the visit (no SEC/CLC, entry carry 0), 0xD4's is its last CMP $D9, the rest
// set it; so it comes back in `out`. The branch polarity is the opposite of the $C1 side's: 0xCF/0xD2 jump when the
// leaf returns non-zero (PC absent). `script` + `ip` as in CtVmItemFamily. Returns 1 if `script[ip]` is in it.
```

Above `int arg = script[(ip + 1) & 0xFFFF];                   // 38EC / 37FD`:

```
// The simple half: C0/388D (0xCF), 38BE (0xD0), 38D3 (0xD1), 38E8 (0xD2), 37F9 (0xD7). One prologue:
//   TYX / INX / TDC / XBA / LDA $7F2001,X / INX / STX $C7 / <stage> / LDA #leaf / JSL $C2:8004
// so the operand is at ip+1 and $01C7 (16-bit) gets ip+2. The staging decides what the gate's STY $C0 /
// STX $C9 record: 0xCF/0xD0/0xD1/0xD2 TAY (Y = operand, X = ip+2); 0xD7 TAX (X = the item id, which leaf 12
// reads from $04C9, and Y = the runner's raw IP into $04C0).
```

Above `int arg = script[(ip + 1) & 0xFFFF];`:

```
// C0/394E: leave. The only member that works before the gate: it scans the party object slots
// $0197/$0199/$019B and compares each one's $1101,X (char id) with the operand.
// The scan stops at the first empty slot, and 3998 BMI ->39B1 jumps into the compaction, so an empty
// slot 1 still shifts $019B up and runs the palette shift without comparing slot 2.
// The carry is the last CMP $D9 that ran (or the entry 0): the gate's PHP/PLP keeps it and 39DE LDX $C7 /
// RTS follows. The found path therefore continues (CMP sets carry on equality).
```

Above `int lo = script[(ip + 1) & 0xFFFF];         // 67A4 / 67A8`:

```
// C0/6792 / C0/67C7: read a byte (0x48) or word (0x49) through the pointer the shared prologue C0/67A2 stages at
// $01CD-$01CF (op 0x4A writes through $01D0-$01D2). They differ only in where SEP #20 sits: 6795 before the load
// (0x48, one byte), 67D0 after the store (0x49, two). Five bytes, SEC.
// 67BD STX $D9 is 16-bit (REP #20 comes after, at 67BF): ip+4 spills to $01D9/$01DA, and the exit advances from
// 679D LDX $D9 (ip+4, then INX).
```

Above `int CtVmLocalIncFamily(uint8_t* r, const uint8_t* script, int ip, int* outIp) {`:

```
// The local inc / dec / set: ops 0x71/0x72/0x73/0x75/0x76/0x77, ROM C0/6C69 / 6C85 / 6CA1 / 6CBD / 6CD6 / 6CF0, on
// the scene-local array $7F0200 + var*2 (stride 2, as op 0x12). Shared with the live VM. One skeleton: INY / TYX /
// LDA $7F2001,X / REP #20 / AND #00FF / ASL A / TAX, the operation, INY / TYX / SEC / RTS: two bytes, SEC.
// SEP #20 sits before the access in 0x71 (6C76), 0x73 (6CAE), 0x75 (6CCA) and 0x77 (6CFD), but after it in 0x72
// (6C9B) and 0x76 (6CEA), so those two are 16-bit and also touch the byte above the variable.
```

Above `int o1 = script[(ip + 1) & 0xFFFF];`:

```
// Eleven read-modify-write handlers on $7F0200 + index*2, all SEC, all three bytes except 0x60 (four):
//
//   op  source                          op    width
//   5B  immediate byte  @ip+1           +=     8
//   5E  local[byte @ip+1]               +=    16
//   5F  immediate byte  @ip+1           -=     8
//   60  immediate word  @ip+1           -=    16   (four bytes; dst index at ip+3)
//   61  local[byte @ip+1]               -=     8
//   63  C0:$FF20[byte @ip+1]            |=     8
//   64  C0:$FF28[byte @ip+1]            &=     8
//   67  immediate byte  @ip+1           &=     8
//   69  immediate byte  @ip+1           |=     8
//   6B  immediate byte  @ip+1           ^=     8
//   6F  immediate byte  @ip+1           >>=    8   (a loop: `LSR A / DEC $D9 / BNE`)
//
// 0x63 and 0x64 read the bit-mask tables of ops 0x65/0x66 without their AND #0F, so the full operand byte
// indexes them and can run past the sixteen entries; 0x69 and 0x67 use the operand raw.
// 0x6F's count is a do-while (6C5B LSR A / 6C5C DEC $D9 / 6C5E BNE): a count of 0 shifts 256 times.
```

Above `int CtVmFacingFamily(uint8_t* r, const uint8_t* script, int ip, int idx, int* outIp, int* outTgt) {`:

```
// The facing family: ten ops sharing the tail C0/554B-5556 (LDX $6D / STA $1600,X / STZ $1601,X / TYX / INX / CLC /
// RTS). They differ in where the value comes from and which object X names when the tail runs:
//   0x0F / 0x17 / 0x1B / 0x1D   C0/5535 / 5539 / 553D / 5541   `LDA #imm / BRA ->554B`   facing 0/1/2/3, self, 1 byte
//   0xA6                        C0/5545   `INY / TYX / LDA $7F2001,X` -> 554B              the operand, self, 2 bytes
//   0xA7                        C0/5557   the operand indexes the local array $7F0200 (stride 2) -> 554B, self, 2 bytes
//   0x1E / 0x1F / 0x25 / 0x26   C0/556C / 5579 / 5586 / 5593 `INY / TYX / TDC / XBA / LDA $7F2001,X / TAX / LDA #imm /
//                               BRA ->554D`: facing 0/1/2/3 on the object the operand names, 2 bytes
// The tail zeroes the walk-anim timer ($1601,X, the countdown C0/C98A decrements), so the object re-enqueues on its
// next anim leg instead of when its old countdown runs out; with the drain's deadline (src/core/room/ct_vbeam.h) the queue
// order decides which objects are served. Shared with the live VM (applyEffect / init pass). `*outTgt` = the X index
// written. Carry always clear. Returns 1 if `script[ip]` is in it.
```

Above `int o1 = script[((ip + 1) & 0xFFFF)];                    // 3D09`:

```
// C0/3D07: stage a colour-math transition. $0BDF is the shadow of $2131 (CGADSUB; read only at C0/A515), so
// the operand splits as CGADSUB does: top three bits subtract/half/backdrop (#E0), low five the layer mask
// (#1F). #17 = add and #97 = subtract on the same layers. It only stages: $0118 |= 0x18 requests the transition
// and the main loop runs it; op 0xF3 waits on bit 3.
// Five arms; the INX at 3D0F onto the second operand is skipped when the first is zero, so that arm takes two
// bytes and the others three.
```

Above `if (r[0x1A80 + idx] != 0) {                        // 4D08`:

```
// Four bytes: target tile X, target tile Y, and a third operand that is both a fallback ticket and a scale.
// Three arms on $1A80,X (the progress flag of ops 0x92/0x9C):
//   armed, ticket running -> ip+0, CLC
//   armed, ticket drained -> clear $1A80 and $1B80, ip+4, SEC
//   not armed             -> arm (below) and park at ip+0, CLC
// The arm aims with C0/ABA2, builds a velocity with C0/AC69, then divides the distance by the velocity for the
// leg's ticks (|delta| << 8 into $4204, |velocity| into $4206, the quotient's low byte from $4214). It tries X
// first (4D53 BEQ dx == 0, 4D67 BEQ velX == 0 -> 4DA1), then Y, then the literal (4DF4), so no axis is used as a
// zero divisor.
// All three arms adjust $1980 (the Y velocity): 4D97, 4DEA and 4E11 are the same ADC $1980,X.
```

Above `int CtVmObjEnableFamily(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, Ct`:

```
// ---- Families shared with the live VM ----
// The families below are also run by the live event VM (ct_vm.c step() and its init pass runFunc), so both runners
// call the body --sweepops checks (disasm/notes/live_vm_op_gaps.md). One signature: `script` = the $7F:2001 image the
// IP indexes, `idx` = the object's X; returns 1 if `script[ip]` is in the family (IP + carry in *out).
//
// 0x0A/0x0B/0x0C (C0/6254 / 6269 / 6282) -- an object's kill and its cadence pause.
```

Above `if (getenv("PORTRUN_CLAIMS")) printf("  OP0A  self=%02X tgt=%02X\n", idx, script[ip + 1]);`:

```
// C0/6254: despawn. Writes another object's state (C0/A88D then deactivates it on the bit-7 reject).
//   6254 INY / TYX / TDC / XBA        (zeroes C's high byte for the 16-bit TAX)
//   6258 LDA $7F2001,X                operand 1 = the target object index
//   625D LDA #80 / 625F STA $1100,X   state = $80 (bit 7 = inactive)
//   6262 LDA #00 / 6264 STA $1A81,X   visibility = 0, the byte op 0x91 clears
//   6267 BRA ->6247 = TYX / INX / SEC / RTS
// Two bytes, ip+2, carry set. Both stores are plain assignments.
```

Above `int tgt = script[ip + 1];        // 626D`:

```
// C0/6269: disable an object: set bit 7 of $1000,X for the target the operand names.
//   6269 INY / TYX / TDC / XBA / LDA $7F2001,X / TAX
//   6272 LDA $1000,X / ORA #80 / STA $1000,X
//   627A CPX $6D / 627C BNE ->6247    -> TYX / INX / SEC / RTS   (ip+2, continue)
//   627E TYX / INX / CLC / RTS                                   (ip+2, yield)
// Disabling another object continues; disabling self yields the visit.
```

Above `int val;`:

```
// C0/653B and C0/654E: load this object's result word $7F0A80,X, joining at C0/655C LDX $6D / STA
// $7F0A80,X / SEP #20 / TYX / INX / SEC.
//   0x19: operand = a local index; 6548 LDA $7F0200,X after ASL A (stride 2), 16-bit (REP #20 from 6541), so
//         it takes the whole word, unlike op 0x4F's 8-bit store into the same array.
//   0x1C: a 16-bit index read at 6552 and used raw against the global page $7F0000; one more INY (6556), so
//         three bytes.
// The store at 655E is 16-bit either way ($7F0A80+idx and +idx+1).
```

Above `if (op == 0x47) {`:

```
// C0/66B2..6790: the button-branch family, seventeen slots and two shared tails, each testing one bit of one
// byte:
//   bit clear -> 66D0: read the displacement at ip+1 and jump to ip+1+disp (SEC)
//   bit set   -> 6701 / 6784 (both INY / TYX / SEC / RTS): fall through to ip+2
// Ops 0x30-0x39 use LDA $00F8 (absolute, DB = $00): $7E:00F2 / $7E:00F8, the live pad. Ops 0x3B-0x44 use
// LDA $51 (direct page, DP = $0100): $7E:0150 / $0151, the latched edge, and only they consume their bit (TRB
// on the taken path, hence AND instead of BIT).
// 0x47 is not a branch: C0/6788 stores the operand to $016B and falls into the 6784 tail.
```

Above `int CtVmCaptionNmi(uint8_t* r) {`:

```
// The field NMI's caption arms, C0/EAD1-EB77, after the four `CMP #01..#04` style arms (ct_vm.c):
//   EB46 BIT #08 / BEQ / JSR C0/7F5D (VRAM $7000 <- $7E:C800, $0800 bytes: C0/7F62) / LDA #08 / TRB $46 / ... BRL EC15
//   EB5A BIT #10 / BEQ / JSR C0/7F58 (VRAM $7400 <- the same)                       / LDA #10 / TRB $46 / ... BRL EC15
//   EB6E BIT #20 / BEQ / JSR C0/EC77 (VRAM $0BE5 <- $7E:D800, $0BE7 bytes, VMAIN $80) / LDA #20 / TRB $46, into EB79
// One arm per NMI ($46 = 18 takes two NMIs). The 08/10 arms skip C0/EB79-EC13 (no CGRAM, OAM, text line or VRAM
// queue: ct_vm.c CtFieldNmiTilemapArm); 20 falls into it. Returns the arm (8, 0x10, 0x20) or 0.
```

Above `static uint8_t* gBgW;                                    // $2180's cursor ($2181-$2183 = the buffer, bank $7E`:

```
// The field's BG tilemaps in VRAM: the entry's fill and the camera's edge streamer
// (disasm/notes/field_bg_tilemap.md sec. 7)
// ============================================================================================================
// Every field BG has a 64x32 tilemap (FD/C0D7), and the picture is what VRAM holds in it. The ROM never redraws a
// whole one while a room scrolls: the entry fills a 32x32 window at the camera (C0/75E9 / 78EC / 7CB5, DMA'd by
// C0/7F62), and from then on each layer that crosses an 8-pixel boundary gets ONE row or column built from the WRAM
// map into a buffer and DMA'd at the next NMI to its place in the layer's ring. The ring's place is the layer's own
// (its origin, $1D99-$1D9E, stepped with its own scroll); the map cells are the CAMERA window's ($1D0A / $0C / $0E /
// $10) for all three layers -- only the half-camera mode gives BG2 a window of its own ($12-$18). So a layer a script
// scrolls apart from the camera (op 0xE6's drift) takes the camera's edge into its own ring: MEASURED, the rule's
// cartridge, loc 0A3 (playthrough leg 86, f16431-f16446, the three layers drifting 16 px left after BG1 alone went
// 80 px right): BG2's ring columns 63 and 62 take the map's chip columns 9 and 8 -- metatile 4, `5945 5944` on
// tilemap row 24 -- where BG2's own neighbour is metatile 15 (`5947 5946`).
//
// All of it is D = $1D00 (r + 0x1D00). The scratch is written as the ROM leaves it: $52 / $54 / $58 / $5A / $5C the
// builders', $5E / $62 / $64 / $6A / $6C / $6E C0/7F9A's.
//   $74 / $75 / $76 / $77   this tick's crossings, down / up / right / left: bit 0 BG1, bit 1 BG2, bit 2 BG3
//   $78 / $79 / $7A / $7B   the buffers built for the NMI: rows down / up, columns right / left
//   $99,$9A / $9B,$9C / $9D,$9E   each layer's ring origin, column (0-63) and row (0-31)
//   $9F-$D9                 the uploads' VRAM words, $DB-$F7 their byte counts (C0/7F9A, every tick)
//   $7E:C800 / D000 / D800  the row buffers (BG1 / BG2 / BG3), +$80 the column buffers
```

Above `static uint8_t gBgOut[0x1800 / 2];                       // per word of $7E:C800-$DFFF`:

```
// A word read from a cell OUTSIDE the layer's own map -- past its width or height ($0BCB / $0BCD BG1, $0BCF / $0BD1
// BG2, $0BD3 / $0BD5 BG3, metatiles) under a mask that reaches further ($1D1E.., e.g. a 48-wide BG1 under mask $3F) --
// is whatever earlier rooms and other routines left in $7E:3000 there, and the port's WRAM is not the cartridge's in
// those cells (MEASURED: loc 01C, playthrough leg 34's end: the right column C0/87F1 lays at chip column $60 is 31
// words of another room on the cartridge). Such words go to the image marked (g_ctVramMapDma 2), one flag a buffer word.
```

Above `static uint8_t gBgKnownW[0x1800 / 2];`:

```
// Which words of $7E:C800-$DFFF the port's WRAM holds as the cartridge's (one flag a word, kept across rooms, fights and
// menus -- a static, not the scene's: a CtScene member would break every saved state): 1 where the last writer was one
// the port follows -- the field's builders (bgPutW: the rows, the columns, the whole layers C0/75E9 / 78EC / 7CB5, a
// word read from a cell inside the layer's map), the map image C0/A33B decompresses to $7E:B500 (lz.c, through
// field.c), the load's character packets at $7E:3000 -- and 0 where it was not: a fight, a menu, the overworld, a
// stage, the caption plane's C0/75A0 / C0/278F (field.c fieldMapVouchForget, and below). A column's DMA ships 32
// words, more than its builder wrote (30 or 31, by the first chip row's parity): the rest are what the buffer held
// (MEASURED, the rule's cartridge, playthrough leg 93 f54634: BG1's words 30-31 at $7E:C8BC-C8BF are the tail of the
// location's map image, laid again by C0/0316's C0/A33B after each fight), known exactly when this flag says so.
```

Above `static uint8_t gBgKnownFight[0x1800 / 2], gBgWramFight[0x1800];`:

```
// A fight: field.c forgets every word at the boot (fieldMapVouchForget) and keeps, at the ack, those the fight left as
// they were. The port's battle writes this RAM as the cartridge's does (CD/1052's fill, CD/107D's blocks: battle.c), so
// a word whose bytes the fight did not change holds what it held before, the cartridge's when it was known then.
// MEASURED (the rule's cartridge, leg 93): `$7E:D0BE` = 1C00 from before f30000 to f54636 across the hall's fights,
// whose CPU stores there are only CD/1070 / 1159 / 1189 (the effect load, on fights that run it).
```

Above `static void bgRow(uint8_t* r, int L) {`:

```
// C0/7612 (BG1) / C0/79CF (BG2) / C0/7D66 (BG3) -- one chip row: $5A the chip row, $58 the first chip column, $5C the
// metatiles. The masks are the layer's ($1E,$1F / $20,$21 / $22,$23: columns, rows), applied to the metatile index.
// From an even column: $5C metatiles, two words each. From an odd one BG1 and BG2 write the first metatile's right
// chip, `DEC $5C`, the whole metatiles, and end on the next metatile's RIGHT chip again (C0/76DB `LDA $7EB002,X`, as
// the ROM has it) -- 2 x $5C words either way; BG3 writes the right chip and goes on with all $5C metatiles (7DBB).
```

Above `static void bgAddr(uint8_t* d, int org, int base, int up, int rowLen, int down, int left, int colLen, int righ`:

```
// C0/7F9A -- where this tick's rows and columns go, for the three layers alike (BG1's cells named). A = 16 bits.
//   813D  the row at the origin's row, from the column left of the origin: 34 words, cut where the ring's 32-column
//         halves meet -- $9F / $A1 / $A3 the three runs' words, $DB / $DD / $DF their bytes (the third only when the
//         first is a single word; $5E, its word, is left as it was otherwise)
//   81A1  the same run 28 rows down: $A5 / $A7 / $A9
//   81D6  the column at the origin, from the row above it: 32 words, cut at the ring's bottom -- $AB / $AD, $E1 / $E3
//   C0/8218  the same 32 columns on: $AF / $B1
```

Above `static void bgNmiRow(const uint8_t* r, const uint8_t* d, int buf, int len, int adr) {`:

```
// The NMI's twelve uploaders, C0/EB91-EC13 -> C0/8445..87BF: a row is up to three DMAs a word apart (VMAIN $80, C0/84A7),
// a column two DMAs 32 words apart (VMAIN $81, C0/86DD: VRAM increment 32, BG1 $7E:C880 / BG2 D080 / BG3 D880, $E1 +
// $E3 bytes at $AB / $AD for the left edge, C0/875B 878D 87BF). A column's 32 words are more than its builder wrote (30
// or 31): the rest is what the buffer held, known by gBgKnownW like every word of it; a word the port does not vouch
// for goes to the image marked as such (g_ctVramMapDma 2: the host does not count it known).
```

Above `int CtVmBgBuildLayer(uint8_t* r, int L) {`:

```
// A layer's whole tilemap into $7E:C800: C0/75E9 (BG1), C0/78EC (BG2), C0/7CB5 (BG3). From the camera, 32 chip rows of
// 16 metatiles from the window's top-left ($0A, $0E); BG2 in the half-camera mode its own window's rows $16..$18
// (C0/792F); a layer built from the map ($1D35 bit 1 / 2) rows 0-31 from column 0, then the second half -- columns
// 32.. when the layer is wider than 16 metatiles (C0/7991 / 7D28), else rows 32-63 when it is taller (C0/79AE / 7D45,
// which also sets $85 / $86 = 2), else the first half again (C0/7976 / 7D0D). Returns the bytes the entry DMAs.
```

Above `r[0x1D36] = (uint8_t)(r[0x1D36] | 0x04);         // 3E87 TSB -- test-and-set, not an assign`:

```
// C0/3E84: arm the BG3 caption/credits plane, then point $0BE1 at record N of the ASCII table at $FD:A000.
// Length 2, carry set, one exit. It calls C0/6E27 (decompress the caption font through JSL $C3:0002, i.e.
// ct_lz_decompress, then queue its DMA through C0/2DC8, which writes no WRAM) and C0/75A0 (zero the staging
// buffer). The $FD:A000 reads are LDA long,X, which does not wrap at the bank boundary, so no masking.
// DB is $00 throughout: $1D35/$1D36/$0BE1/$0BE9 are the bank-$00 mirror of $7E.
```

Above `r[0x0154] = (uint8_t)(r[0x0154] | (op == 0x2A ? 0x04 : op == 0x2B ? 0x08 : 0x10));   // 3ED8`:

```
// C0/3ED6 / 3EDE / 3EE2: set a bit in $0154. Three entries into one tail:
//   3ED6 A9 04        (0x2A, falls into 3ED8)
//   3EDE A9 08 80 F6  (0x2B)      3EE2 A9 10 80 F2  (0x32)
//   3ED8 TSB $54 / TYX / INX / CLC / RTS
// TSB ORs, so the bits are independent. Y never moves, so these are one-byte ops; the tail exits CLC (yield).
// Op 0xDA tests bit 0 of the same latch and TRBs it on completion.
```

Above `r[0x0154] = (uint8_t)(r[0x0154] | 0x80);                       // 3711 LDA #80 / TSB $54`:

```
// C0/3711: assign this object's palette slot from the operand, then upload it. Straight-line (3711..3756),
// one exit, SEC. It opens with the same LDA #80 / TSB $54 as ops 0x2A/0x2B/0x32 (a fourth bit of that latch).
// The upload is op 0x88's restore tail (48DE-490B): dest $2102 + pal*16, the 16-bit ROM offset from $1400,X,
// bank $E4, 24 bytes written twice (dest and dest + $200). Op 0x88 reads pal from $0F81,X; 0x33 computes and
// writes it.
// The operand is not the slot: 371E ASL A / 371F AND #0E gives pal = (operand & 7) * 2, so only the even
// slots 0..14 are reachable.
// 371C STX $C7 spills ip+2 with X 16-bit ($01C7 and $01C8) and 3753 reloads it, so the length is 2. X is
// 16-bit on entry from the runner, so idx is a full index for $0F81,X and $1400,X.
```

Above `int d = r[0x12001 + ((ip + 1) & 0xFFFF)];`:

```
// C0/62B5: jump forward. 62C2 TXA takes X = ip+1 (the operand's own address) and 62C4 ADC $D9 adds the
// operand, so the target is ip + 1 + operand.
//   62B5 C8 INY / 62B6 BB TYX / 62B7 BF 01 20 7F LDA $7F2001,X
//   62BB C2 20 REP #20 / 62BD 29 FF 00 AND #00FF / 62C0 85 D9 STA $D9
//   62C2 8A TXA / 62C3 18 CLC / 62C4 65 D9 ADC $D9
//   62C6 AA TAX / 62C7 E2 20 SEP #20 / 62C9 38 SEC / 62CA 60 RTS
```

Above `h.ip = CtObjLoad(r, rom, romLen, idx, ip, 4) & 0xFFFF;`:

```
// C0/4590: load an NPC. The handler is LDA #04 / JSR C0/4557, and the rest is the object loader CtObjLoad (the
// $E4:F023 descriptor walk, the C0/5C90 graphics dedup, the JSL C3/0002 decompression, the $71 heap cursor;
// `ct.exe --sweeploader` checks it). #04 is the $1100,X state C0/4557 stamps at 4559 (CtObjLoad's `state`).
// Two bytes: 459A STY $C7 spills Y after C0/4557's two INYs (455C, 458D) and both exits restore it (4667,
// 46DB LDX $C7), so the result is ip+2, which is also what CtObjLoad returns. Carry is always set (4669 and
// 46DD SEC / RTS); the only other paths are the diagnostic halts (LDX #imm / BRL C0/2E1E).
// Op 0x83 is not this routine with state = 5: C0/46DF is a separate handler (stride $0A, descriptors at
// $E4:F600, three bytes, an inline OBJ-slot allocation, a CMP #F8 early-out at 477A, JSR C0/E12A).
```

Above `int vxi = r[0x12001 + ((ip + 1) & 0xFFFF)];       // 4BC3 INY / 4BC5`:

```
// C0/4BC3: op 0x8B's indirect twin. Same three bytes, one exit, always SEC, and its own copy of the
// tile-attribute block (4C03-4C22, the same as op 0x8B's and op 0x8D's), hence ctVmTileAttr.
// Both operands index the scene-local array at $7F0200 (stride 2, as op 0x8A). The ASL A at 4BCE is 16-bit
// (REP #20 at 4BC9), so an index of $80 reaches offset $100; only the low byte of each slot is used.
// Note: it does not write $1800,X. Op 0x8B has LDA #80 / STA $1800,X there; op 0x8C goes straight to the INY
// at 4BDD. $1880,X still gets $FF.
```

Above `int px = r[0x12001 + ((ip + 1) & 0xFFFF)] | (r[0x12001 + ((ip + 2) & 0xFFFF)] << 8);`:

```
// C0/4C27: place at an absolute pixel position. Five bytes; both coordinates are 16-bit reads:
//   4C27 INY / TYX / 4C29 REP #20 / 4C2B LDA $7F2001,X   -- 16-bit, from ip+1
//   4C31 STA $1800,X                                      -- 16-bit: sub-pixel and tile
//   4C34 INY / 4C35 INY / 4C37 LDA $7F2001,X              -- 16-bit, from ip+3
//   4C3D STA $1880,X
// The low byte of each store is the sub-tile offset and the high byte the tile index (op 0x8B writes
// $1801/$1881 directly and fills $1800/$1880 with its literals).
```

Above `int lim = (op == 0xB9) ? 0x04 : (op == 0xBA) ? 0x08 : (op == 0xBC) ? 0x10 : 0x20;`:

```
// C0/2FC6, C0/2FCA, C0/2FD2 and C0/2FCE: wait a fixed number of visits. Four one-byte entries into the tail at
// C0/2FD4:
//   2FC6 LDA #04 / BRA ->2FD4   (0xB9)     2FCA LDA #08 / BRA ->2FD4   (0xBA)
//   2FCE LDA #20 / BRA ->2FD4   (0xBD)     2FD2 LDA #10   (0xBC, falls straight in)
// The tail compares the limit with op 0xAD's counter $7F0A01,X:
//   limit == counter -> 2FE7: clear the counter, ip+1, SEC   (done; the only arm that consumes the byte)
//   limit >  counter -> 2FF1: INC the counter, ip+0, CLC     (keep waiting)
//   limit <  counter -> 2FDE: clear the counter, ip+0, SEC   (restart: the runner re-enters this op at once
//                             with the counter zeroed)
```

Above `if (r[0x012D] == 0) {                                  // 3643 / 3645 BNE -- non-zero continues`:

```
// C0/3643 / 36AA / 36DD: the decision-box request and wait. Four arms over one issue tail at C0/3674, entered
// at its first instruction. The three differ only in the value put in $0130 (0, 1 or 2: STZ $30 vs LDA #0n /
// STA $30, with the branch displacements shifted to match).
// Not the 0xBB/0xC1/0xC2 family (ctVmTextRequest): this one is three bytes, reads a second operand, writes
// $0130 in the prologue, and writes two more bytes on completion.
```

Above `int slot = r[0x12001 + ((ip + 1) & 0xFFFF)];                    // 61ED / 6202 / 6220`:

```
// C0/61E9 / 61FE / 6214: the party-slot calls, each its parent op with the target from $0197 + slot and a
// skip arm for an empty slot:
//   0x05 -> BRL ->5FBE, op 0x02's body      0x06 -> BRL ->6086, op 0x03's body
//   0x07 -> BRL ->6122 (fresh) and ->61AF (poll), op 0x04's two arms
// Y matches the parent: 0x05 opens with 61E9 INY (Y = ip+1, like 5FB6), 0x06/0x07 with TYX / INX (Y = ip), so
// the shared bodies need no IP fixup.
```

Above `if (r[0x0117] & 0x01) { h.ip = ip; h.carry = 0; h.ok = 1; break; }          // 3A87 -> 3AAA`:

```
// C0/3A83: a request/ack rendezvous on $0117/$0118 bit 0. Three bytes, always CLC; only one arm moves the IP:
//   $0117 bit 0 set -> 3AAA: park on this byte, no writes (the request is in flight).
//   $0118 bit 0 set -> 3AAD: LDA #01 / TRB $18 clears the ack and advances ip+3 (CLC / TYX / INX x3).
//   otherwise       -> 3A8F: issue: stage both operands, ORA #21 into $0117 (bits 0 and 5), STZ $011F, then
//                      fall into 3AAA and park.
// The ack is raised inside bank $C0 (LDA #01 / TSB $18 at C0/18BF and C0/18D4).
```

Above `int tgt;`:

```
// C0/55A0 and C0/5605: turn to face another object. Two bytes each. 0xA8 takes an object index; 0xA9 a party
// slot, resolved by 560E LDA $97,X before BRL ->55A9 into 0xA8's body (Y still the op's IP: ip+2 for both).
// 0xA9 does not test the slot for empty (unlike ops 0x05/0x06/0x07): an empty slot ($80) is used as object
// index $80.
// The carry differs by arm: an inactive target exits SEC at 5603 (keep running); the turn exits CLC at 55FE.
```

Above `int v = r[0x12001 + ((ip + 1) & 0xFFFF)];          // 3CD2`:

```
// C0/3CD0: screen fade / brightness. Two bytes, CLC on both arms, selected on the operand's low nibble:
//   low != 0 -> $011C = $011D = low, $011B = high, and LDA #02 / TSB $18 arms the wait op 0xF2 spins on
//               (a timed fade).
//   low == 0 -> $0119 = high only: an immediate set of the brightness byte.
// Both exits are ip+2 (3CD6 INX runs before the split). $0119 is the screen brightness.
```

Above `int o1 = r[0x12001 + ((ip + 1) & 0xFFFF)];         // 6B7A`:

```
// C0/6B76 and C0/6BA4: set and clear a bit in the global flag page. Three bytes: operand 1 selects the bit,
// operand 2 is the byte index.
//   mask = C0:$FF20[operand1 & $0F]   (0x65, an OR mask)
//   mask = C0:$FF28[operand1 & $0F]   (0x66, an AND mask)
//   page = bit 7 of operand 1: 6B88-6B8C LDA $DB / ROL A / ROL A / AND #01 puts the original bit 7 in bit 0
//     whatever the incoming carry. 6B8E XBA parks it in B, so the 8-bit LDA of operand 2 and the 16-bit TAX at
//     6B95 give X = page*256 + operand2; the address is $7F0000 + X.
// The index is the whole low nibble. $FF20 is `01 02 04 08 10 20 40 80 FE FD FB F7 EF DF BF 7F` and $FF28
// starts at its ninth byte, so $FF28[8..15] runs into `00 00 01 00 02 00 03 00`: a low nibble >= 8 makes 0x65
// OR with an AND mask and 0x66 AND with 0-3, as in the ROM. Both tables are read from `rom`.
```

Above `r[0x1B01 + idx] = r[0x12001 + ((ip + 1) & 0xFFFF)];   // 4869 / 486F`:

```
// C0/4867: set the solidity byte $1B01,X from the operand. Two INYs (4867, 4872) and a bare TYX / SEC exit:
// ip+2.
//   4867 INY / TYX / LDA $7F2001,X / 486D LDX $6D / 486F STA $1B01,X
//   4872 INY / 4873 TYX / SEC / RTS
// $1B01 is what C0/5B95's actor-collision scan tests at 5BDB; the object loaders set it to 1.
```

Above `r[0x01C7] = (uint8_t)ip; r[0x01C8] = (uint8_t)(ip >> 8);      // 326C STY $C7 (16-bit)`:

```
// C0/326C: scatter the party. Seven bytes (three slots x two coordinates), driven by the phase counter
// $7F03FC, which it reads and writes, so it re-enters on later frames:
//   phase 0      -> the first visit: release each occupied slot and stash its destination
//   phase 1..3   -> park at ip
//   phase >= 4   -> the completion check, the only path that consumes the seven bytes
// The phase reaches 4 elsewhere (the drain that finishes the walk-off).
```

Above `int sc = r[0x12001 + ((ip + 1) & 0xFFFF)];        // 3FB1`:

```
// C0/3FAF: the screen-mode op. 3FB7 CMP #90 / 3FB9 BCS ->4000 splits it:
//   subcmd <  $90  the mode switch: a fade loop with JSL $FD:FFF7, then 3FD6 LDX #06FF / TXS resets the stack
//                  and it never returns to the runner (JML $C3:0000 or one of four JML $FD:xxxx stubs).
//                  Not ported: the port traps.
//   subcmd >= $90  4000..400D: indexes the 16-entry table at C0/400E and ends 400C CLC / RTS, so every
//                  returning sub-handler yields, with the IP the sub-handler left in X.
// $01DF = subcmd is written first on every call, so the trapped arms commit it too.
```

Above `if (r[0x1D00] == 0) {`:

```
// C0/3E30: a three-state op on the counter $1D00, each arm with its own IP:
//   $1D00 == 0 -> 3E41: arm: both operands doubled (ASL A) into $1D02/$1D03, INC the counter, clear $011F,
//                 then 3E59 TYX / CLC parks on this byte.
//   $1D00 == 1 -> 3E36 BEQ ->3E59: park, no writes (the wait).
//   otherwise  -> 3E38: clear the counter and advance three bytes, SEC.
```

Above `r[0x1C80 + idx] = r[0x12001 + ((ip + 1) & 0xFFFF)];`:

```
// C0/6295: set the per-object collision gate $1C80,X. Two bytes, ip+2, carry set.
//   6295 INY / TYX / TDC / XBA   (TDC / XBA zeroes A's high byte; no memory access)
//   6299 LDA $7F2001,X / 629D LDX $6D / 629F STA $1C80,X
//   62A2 BRA ->62B1 = TYX / INX / SEC / RTS
// $1C80 bit 0 is what C0/ACFD tests (ADA1-ADA6) to decide whether the bounce arm exists.
```

Above `r[0x1A81 + r[0x12001 + ((ip + 1) & 0xFFFF)]] = (uint8_t)(op == 0x7C ? 0x01 : 0x00);`:

```
// C0/4CEC and C0/4CF9: the other-object entries into the 4CD9 tail. They TAX an operand, so the store lands
// on that object's $1A81:
//   4CEC INY / TYX / TDC / XBA / LDA $7F2001,X / 4CF4 TAX / LDA #01 / BRA ->4CD9
//   4CF9 the same with #00
// Two bytes each (the extra INY), and the tail's CLC yields the visit as for self.
```

Above `h.ip = ((g_ctApuPort3 & 0x0F) == 0) ? ((ip + 1) & 0xFFFF) : ip;`:

```
// C0/3CC5: wait on the sound driver, the only field op that reads outside WRAM.
//   3CC5 BB          TYX          X = the IP of this op
//   3CC6 AD 43 21    LDA $2143    the SPC's output mailbox port 3
//   3CC9 29 0F       AND #0F
//   3CCB D0 01       BNE ->3CCE   low nibble non-zero -> X stays parked on the op
//   3CCD E8          INX          zero -> consume the byte
//   3CCE 18 60       CLC / RTS    both arms yield; only the IP differs
// $2143 reads the SPC's output port 3 (CPU writes to $2140-$2143 go to its input ports); the bank-$C7 driver
// writes it and the field engine reads it only here, a CPU<->APU handshake the host supplies (g_ctApuPort3 in
// move.h). C2/CBE0 (LDA $00:2143 / AND #0F / BEQ back) spins on the same nibble.
// Note: src/core/room/ct_vm.c has the same test for the live VM (vmSoundPort(3) & 0x0F, park on non-zero); change both
// together.
```

Above `if (r[0x1A01 + idx] != 0) {                       // 4F63 LDA $1A01,X / 4F66 BEQ ->4F6B`:

```
// C0/4F61: move to an absolute tile. Park-on-op: it consumes its three bytes only on the visit that declares
// arrival; every other visit re-parks on the op. Five paths, one of them SEC.
// C0/5084 (op 0x97) is the same routine with each operand fetch replaced by REP #20 / AND #00FF / ASL A /
// TAX / SEP #20 / LDA $7F0200,X (an 8-bit read of the scene-var array, stride 2). From 50B9 on its bytes
// equal op 0x96's from 4F7A.
```

Above `r[0x1100 + idx] = 0x03;                             // 4476 LDA #03 / 4478 LDX $6D / 447A`:

```
// C0/4476: the always-NPC object loader. Straight-line (no branch or call in C0/4476..4556): one exit, ip+2,
// carry set. It falls through into the descriptor walk at C0/448D, the body op 0x80's in-party arms JSR to
// (ctPcLoad: record base $E4:F000, unbiased; op 0x82's copy at C0/45A3 reads $E4:F024, entry id+7), so it
// adds only a four-store prologue.
// $1100,X = 3 is the always-NPC marker (op 0x82 writes 4, op 0x83 5). Unlike op 0x80, nothing overwrites
// $1600,X afterwards: ctPcLoad leaves it at 1.
```

Above `int dst = r[0x12001 + ((ip + 1) & 0xFFFF)] | (r[0x12001 + ((ip + 2) & 0xFFFF)] << 8);  // 684A`:

```
// C0/6846: copy an inline script blob to WRAM. Two arms differing in one byte (6872 MVN $7F,$7F vs 6897 MVN
// $7E,$7F), chosen by a destination-bank operand tested CMP #7E: only the literal $7E takes the second.
// Layout: `4E <dst16> <dstbank> <len16> <data...>`. The data is inline, so the returned IP is ip+6+count,
// which the ROM recovers as TXA / SEC / SBC #2001 after the MVN.
// The count is len - 3 (three 16-bit DEC A at 685F-6864) and MVN moves count+1, so len-2 bytes; a len below 3
// wraps and moves most of a bank, as in the ROM.
```

Above `if (r[0x0117] & 0x40) { h.ip = ip; h.carry = 0; h.ok = 1; break; }   // 375B / 377D TYX / CLC`:

```
// C0/3757: request / ack / park, the shape of op 0x04's call-and-wait, all in bank $C0:
//   $0117 bit 6 set  -- a request of ours is outstanding: park on the op.
//   $0118 bit 6 set  -- the service answered: clear it and step over the operand.
//   neither          -- issue: publish the operand and latch $0117, then park.
// The outstanding test comes first, so the service must clear $0117 before setting $0118 for the 3774 arm
// to be reached.
```

Above `if (op == 0xDE) r[0x011E] = 0x01;                             // 3B45 LDA #01 / 3B47 STA $1E`:

```
// C0/3B1B (0xDD) and C0/3B45 (0xDE): stage a location change. 0xDE is 0xDD with LDA #01 / STA $1E in front and
// a BRA into the same body. These are the returning members of the 0xDD-0xE1 family.
// Not ported: 0xDF and 0xE1, which stage the same fields into $0112/$0114/$0116, spin on LDA $4210 / BPL, then
// 3B91 LDX #06FF / TXS / BRL ->0000 (a stack reset that never returns); they have no case, so they trap.
// Five bytes: a 16-bit destination, a 16-bit coordinate pair, and a field built from the first operand's high
// byte in two passes.
```

Above `{`:

```
// The sound-mailbox family: C0/3C11, C0/3C2F, C0/3C4C, C0/3C98. Each stages bytes into the $1E00 mailbox and
// calls JSL $C7:0004; all exit CLC (yield). The handlers (staging, $01C7 spill, length, carry) are ported; the
// driver is not modelled here (see ctVmSoundPost): with $1E05 bit 7 clear its only WRAM effect is $1E00 = 0.
// The command byte ($18, $10, $81/$82/$83, 0xEC's script byte) is wiped by that STZ $00 before the handler
// returns, so no WRAM sweep can check it; src/core/room/ct_vm.c's live path exercises it (--vmdiff, --audiotest).
// $1E03 is sticky: only 0xEB writes it, and $C7:061C sends whatever the previous command left there.
```

Above `r[0x01E3] = (uint8_t)ip; r[0x01E4] = (uint8_t)(ip >> 8);      // 3546 / 354F STY $E3`:

```
// C0/3546 and C0/354F: perpetual wrappers around op 0x94 / op 0x95:
//   3546 STY $E3 / JSR C0/5215 / LDX $E3 / CLC / RTS
//   354F STY $E3 / JSR C0/5410 / LDX $E3 /       RTS
// STY $E3 is 16-bit ($01E3 and $01E4). LDX $E3 discards the inner handler's IP (hence perpetual), but its
// writes stand. 0xB5 has a CLC before its RTS and always yields; 0xB6 passes the inner carry through.
```

Above `int st = r[0x1100 + idx];`:

```
// The IP pairing mirrors B1/B2: 3002 returns with the IP unchanged (0xB0 is the perpetual player-control op
// a PC's script sits on), and 2FFD's INX advances it by one.
//   3004  $0138 non-zero -> CLC, nothing applied
//   3012  $1100,X == 0 -> 3040: arm $1A01 = 1, then JSR C0/9E29
//   3015  == 1 -> C0/A26B ; 3018 == 2 -> C0/A2CE. Not ported: both trap (arming the ticket without the
//         handler would move the object with a stale velocity).
//   301A  >= 3 -> nothing
```

Above `int CtArenaAlloc(uint8_t* r, int idx, int n) {`:

```
// ---- C0/E952 - C0/EA62: the four-slot sprite-assembly arena; C0/CAD9: the drain's per-object visit ----
// disasm/notes/anim_drain_cad9.md. $0BC0..$0BC3 is a byte owner table: bit 7 set = free (every release writes $80),
// else the owner's $6D (obj*2, at most $7E). A grant writes $3800 + slot*$200 into $0D80,X (a word; an offset into
// the $7F staging bank, 512 bytes = 16 4bpp tiles per slot).
// The pool is not frame-scoped: C0/CA76 skips the pass while the VRAM upload queue is non-empty (CA76 LDA $09A0 /
// BEQ / RTS), and its raster budget can cut between a class-1/2 object's passes, so a partly staged object can keep
// its slots into the next frame (C0/B701 then returns SEC without freeing).
```

Above `typedef struct { int dOff; int wOff; int n; int wIdx; } CtBlitSeg;`:

```
// C0/CC3F-CC76: the pixel copy and its two copiers (disasm/notes/anim_drain_cad9.md sec. 11). Each tile is a word of
// the frame record: bits 0-10 the tile index (source $CF:($CD + index*32)), bit 14 the copier; the rest is masked
// off (AND #07FF).
// C0/E534 (bit 14 set) pushes 32 bytes through the auto-incrementing $2180 port, every byte through the bit-reversal
// table $C0:FD00: the horizontal flip, baked into VRAM. C0/E687 (bit 14 clear) stores directly with DB = $7F and
// Y = $D0, then resyncs the port (E72E-E735); the caller adds $20 to $D0 per tile (CC55), so both land tile t at
// $7F:($0D80,X + t*$20).
// E687 reads its own bank only for $7F (E8C2), $D2 (E7BC), $D3 (E83F) and $D4 (E739); any other $CF falls through to
// C0/E6B6, which reads bank $D5. E534 honours $CF for every bank.
// CtBlitSeg: one staging run of `n` tiles from tile-word offset `wOff`, written at the arena base + `dOff`. `wIdx` =
// the run reads $0D80,X with the word $6D/$6E: every two-segment leg does REP #30 between its runs (D58C, D68B, D738,
// DA69), so the second run is word-indexed:
//   byte: CC1B CC94 CF3B CFB4 D2A7 D30F D38C D563 D625 D68F D73C D7E7 D864 DA6B DB23
//   word: D5C4 D6F4 D7A1 DACE
```

Above `static int ctAnimRec(const uint8_t* r, int idx, int stride) {`:

```
// C0/CC17-CDBE, the tile half, shared by the three classes (piece count, record stride and transfer length differ):
//   CC17-CC3B  the frame record pointer (ctAnimRec)
//   CC3F-CC76  the 16-tile pixel copy (ctAnimBlit)
//   CC78-CCB4  the VRAM upload queue append (ctAnimAppend)
//   CCB6-CDBE  the OBJ template at $7F4802 + $1700,X (ctAnimTemplate)
// ctAnimRec: $D3/$D4 = $1380,X + frame*stride through the hardware multiplier ($4202 = frame, $4203 = stride), bank
// $1300,X; the stride is $28 / $50 / $78 by class.
```

Above `static void ctAnimAppend(uint8_t* r, int idx, int dstBOff, int srcBOff, int lenA, int lenB) {`:

```
// CC78-CCB4: the upload-queue append, once per sprite by the pass that returns CLC (STA $0950,X appears only at CCA8,
// CFA8, D380, D858 and DB17). Seven 16-bit tables ($0940 srcA, $0950 dstA, $0960 srcB, $0970 dstB, $0980 lenA, $0990
// lenB, $09A0 used), cursor $79 by 2, a 16-bit STZ ending the next slot. INC $09A0,X and that STZ are 16-bit, but
// C0/CA76 reads $09A0 8-bit, so $09A1 collects stale values.
// The B offsets differ per class: class 0 +$100/+$100, class 1 +$100/+$200, class 2 +$300/+$500 (non-$68) or
// +$100/+$100 ($68), with the lengths $500/$100 swapped between the two.
```

Above `static uint8_t g_ctAnimShown[64];`:

```
// CCB6-CDBE: the OBJ template at $7F4802 + $1700,X, once per sprite. `pieces` 8-byte entries, five bytes written:
// +2/+3 the record's X displacement sign-extended, +4 its Y displacement, +6 ($0D00,Y & $FF) + e*2, +7 the attribute;
// +0/+1 (the on-screen X) and +5 are left alone. `recOff` = past the tile words: $20 / $40 / $60 by class.
// The priority rule differs: class 0 tests each piece's +4 against #E8 (CD4F/CD6B/...); classes 1 and 2 have no
// CMP #E8 and split by piece index, pieces 0-3 taking $0C00,Y and the rest $0C01,Y (D4C6/D4DB; DA23/DA38/DA4D).
// The frame an object's template holds: `$0F01,X` as it stood when the template was last written -- what the draw pass's
// emitters (C0/B788..) put on the screen. A class-0 sprite commits, appends and writes its template in one visit; a
// class-1 one commits in pass 1 (D28A) and appends / writes the template in pass 2 (D30D), a class-2 one commits in p0 and
// does so in p2: between the two the cartridge still shows the frame before (CtAnimShownFrame, the field's actor loop).
// FF = no template since the scene's init.
```

Above `static int ctAnimClass1(uint8_t* r, const uint8_t* rom, int romLen, int idx) {`:

```
// C0/CEF5: class 1 (8 OBJ pieces, a $50-byte record, two consecutive arena slots); anim_drain_cad9.md sec. 8.
// CF0B-CF1E dispatches three ways:
//   $1780,X == 3            -> CF21: one visit stages the whole two-slot run (32 tiles, CF6B LDA #0020), adds 2 to
//                             $1B00,X and returns CLC; it never reads $1B00,X.
//   ($1B00,X & $7F) == 0    -> D28A, pass 1: resolve, guard, allocate two slots (C0/E97A), commit $0F01,X, stage 16
//                             tiles, INC $1B00,X, return SEC (keep this object at the FIFO head).
//   otherwise               -> D30D, pass 2: no lookup or commit; stage the other 16 tiles at $0D80,X + $200, INC,
//                             CLC.
// The three INC $1B00,X differ in index width: D308 (pass 1) runs after D304 SEP #30 (byte $6D); D4F0 (pass 2) and
// D11A/D11D (mode 3) run with X 16-bit (word $6D/$6E).
```

Above `static int ctAnimClass2(uint8_t* r, const uint8_t* rom, int romLen, int idx) {`:

```
// C0/D4F7: class 2 (12 OBJ pieces, a $78-byte record, three consecutive arena slots); anim_drain_cad9.md sec. 9.
// D50D-D514 LDA $1780,X / CMP #03 / BNE / RTS: in anim mode 3 the CMP leaves carry set, so the object returns SEC
// having done nothing and C0/CA76 keeps calling it until the raster deadline (see CtAnimDrainPass).
// $1B00,X & $7F picks the pass (D515-D51E) and $0D00,X == $68 one of two staging geometries (D520/D52D/D539):
//     phase 0 -> D546 (non-$68) / D608 ($68)      SEC, D603 / D686
//     phase 1 -> D68B            / D738            SEC, D733 / D7E0
//     phase 2 -> D7E5            / DA69            CLC, DA62 / DD21
// The lookup, guard, allocation and commit live in phase 0 only; phases 1 and 2 only stage. Every SEC tail runs
// after SEP #30 and is byte-indexed; every CLC tail runs with X 16-bit and is word-indexed.
```

Above `// C0/B788 (reposition) and C0/B8CA (instantiate): class 0's two OAM emitters; anim_drain_cad9.md sec. 13-14 h`:

```
// ---- C0/B701 (the release) and C0/CA76 (the FIFO drain) ----
// With the enqueue (C0/C98A) and the visit (C0/CAD9) they close the arena's lifecycle within one frame:
//   C0/00D3 JSR C0/A810   the movement loop -> C0/C98A per object = the enqueue
//   C0/00D6 JSR C0/CA76   the drain         -> C0/CAD9 per pop    = the grant (E952/E97A/E9AA)
//   C0/00DB BRL C0/B271   the draw pass     -> B2AF/B2BB JSR C0/B309 -> B309 JSR C0/B701 = the free
// C0/B701's three JSR E9E2 / E9FF / EA1F are the only callers of the 1/2/3-slot frees.
```

Above `static int ctOamClamp(int cls, int mode, int isRep, int d, int sy) {`:

```
// C0/B788 (reposition) and C0/B8CA (instantiate): class 0's two OAM emitters; anim_drain_cad9.md sec. 13-14 has the
// full trace. The instantiate one also copies the staged record ($7F:4802 + $1700,X) into the live one ($7F:4BC0 +
// $1700,X), which is why C0/B701 may free the slot then. The emitters write +0/+1 (the on-screen X low byte and Y);
// the template wrote +2..+4, +6, +7; +5 is written by neither.
// B796 STA $C5 is 16-bit (REP #20 at B78D), so $C6 is the screen Y's bit 8, and B7D9/B836 classify the screen Y:
// path A Y >= $100 (B7DD / B922), path B $80..$FF (B83A / B9A5), path C <= $7F (B882 / B9F7).
// ctOamClamp: the Y clamp is a separate hand-written rule per class and path; `d` = the record's Y displacement,
// `sy` = the screen Y.
```

Above `static int ctOamEmitClass3(uint8_t* r) {`:

```
// ---- C0/C73A: class 3's emitter and its whole release (anim_drain_cad9.md sec. 15) ----
// B701 reaches it as a tail call (B712 BNE ->B785 / B785 BRL C73A), so C73A's RTS (C7FA/C81F/C989) returns to B309's
// BCC draw gate. There is one emitter only: C0/C6E7 reads $4BC2,X (live) and never $4802,X, and C73A never tests
// $1B00,X, frees nothing and never stamps $80, which is why B701's T = (class & 3) + 1 law stops at class 2.
// Class 3 is six groups of four pieces (24): C0/C6E7 runs six times, X += $20 between calls, and the six high-table
// bytes go to $4F00 / $4F01 / $4B40 / $4B41 / $4F80 / $4F81 (as the draw arm C0/B5CB pushes them). The Y half counts
// LDA #18 = 24 on every path.
// C0/C6E7 walks its four pieces forward: it keeps pieces 0/1/2's X bit 8 in $E5/$E6/$E7 and piece 3's in A, then
// folds them (C728-C737); the byte matches B788's layout but the DP bytes left behind differ, so it is separate.
// The carry: path A (C820, 24 unrolled records) returns the carry of the last record's ADC $C5 (C97D); paths B and
// C return the carry of the final 16-bit ADC #0008 on X (C7EF / C814), set only when the record base is within
// eight bytes of wrapping bank $7F.
```

Above `int T = (r[0x1201 + idx] & 3) + 1;                       // B703-B714 (class 3 falls out below)`:

```
// C0/B701. Its only caller is C0/B309 (JSR B701 / B30C BCC ->B30F / B30E RTS), so the carry is the draw gate:
// SEC = no OAM this frame, CLC = draw. The class arms at B716 / B737 / B75E are the same sequence with a different
// threshold, emitters and free:
//     T = (class & 3) + 1                 == the arena arity in slots (1 / 2 / 3)
//     n = $1B00,X                         == the staged-pass counter
//     if ((n & 0x7F) < T) { bit7 set -> reposition-emit, CLC ; else -> SEC }
//     else                { instantiate-emit, free T slots, $1B00,X = 0x80, CLC }
// Bit 7 = already released: the reposition emitters (B788/BA65/BFF2) re-derive OAM X/Y from the live records; the
// instantiate emitters (B8CA/BCDC/C2BF) first copy the staged template out of $7F:4802 + $1700,X into $7F:4BC0 +
// $1700,X, which is why the slot may be freed then. The seven emitters touch none of $0BC0..$0BC3, $0D80, $1B00,
// $0F01 or $0F00.
```

Above `int gCtDrawSkipped;   // objects the B701 gate refused (SEC) on the last pass -- see --sweepdraw`:

```
// ---- C0/B271: the draw pass, ported for the arena lifecycle ----
// Its per-object body C0/B309 opens JSR C0/B701 / B30C BCC ->B30F / B30E RTS, and C0/B701 is the engine's only arena
// release (and the only stamp of $1B00,X = 0x80), so a host that runs the movement and the drain without this pass
// exhausts the pool.
// Ported: the per-group cursor init (B271-B2A3), the bucket walk high to low (B2A5-B2C2), the B701 gate, stage 2's
// cursor bookkeeping (B341 / B397 / B3BB; the group by $0F80,X & 0x0C: 0 -> $0181/$01DB, bit 2 -> $0185/$01DD,
// else $0189/$01DF), and the three hide-the-stale-tail loops (B2C4-B306).
// Not ported here: the OAM bytes. Stage 2 copies them through $2180 from the $7F:4Bxx and $7F:4F00 records;
// src/render/oam.c's CtBuildFieldOAM models that copy (`ct.exe --checkoam`), so the buffer is not written here.
// `unresolved` (may be NULL) counts objects whose B701 gate could not be decided; every class returns a derived
// carry, so it stays 0 unless a new undecidable case appears.
```

Above `static int16_t g_ctOamTagObj[128]; static uint8_t g_ctOamTagFrame[128], g_ctOamTagPiece[128];`:

```
// C0/B309's stage 2, the copy (oam.md "C0/B309's stage 2 is a copy"): for an object the B701 gate accepted, its records
// at $7F:4BC0 + $1700,X go to the OAM mirror at the group's main cursor through the WRAM port -- B36E `LDA $7F4BC0,X` (the
// placed X), B374 `LDA $7F4BC1,X` (the clamped Y), B37A `LDA $7F4BC6,X` (the tile), B380 `LDA $7F4BC7,X` (the attribute),
// 4 / 8 / 12 / 24 pieces by class (B369 / B42D / B510 / B625) -- and one high byte a group of four to the high cursor
// (B341 $7F:4F00,X; B3FB + $4F01; B4D4 + $4B40; B5CB + $4B41 / $4F80 / $4F81). The same bytes src/render/oam.c's model writes
// (`--checkoam`, `--sweepstage2`), but in the walk that releases: an object B701 refuses emits nothing and the next one
// takes its cursor, which the model's second walk could not see. Each main entry written is tagged with the object, the
// frame its template holds and the piece (CtFieldOamTag): what a renderer that draws the mirror needs to hand a piece to
// a mod (the frames between, other art) as the object it belongs to.
```

Above `static const int ENT[4] = { 1, 2, 3, 6 };               // B341 / B3FB / B4D4 / B5CB`:

```
// The stride is per class: B309 dispatches on the class first (B316 BEQ ->B329 / B31C BRL ->B3DF / B323 BRL
// ->B4B8) and each class body has its own priority arms. Group-0 arms: class 0 (B341) writes one high byte
// ($7F4F00) and advances by $10 (B35D); class 1 (B3FB) two ($4F00/$4F01) and $20 (B421); class 2 (B4D4) three
// ($4F00/$4F01/$4B40) and $30; class 3 (B5CB) six ($4F00/$4F01/$4B40/$4B41/$4F80/$4F81, as C0/C73A) and $60
// on all three priority arms (B619 / B6A1 / B6F8). So the entry count is 1/2/3/6 by class.
```

Above `int v = scanline < 0 ? CT_DRAIN_VBEAM_ENTRY + visits * CT_DRAIN_VBEAM_STEP : (scanline & 0x1FF);`:

```
// CA85-CA9B, the raster deadline. CA88-CA91 assemble the 9-bit V counter from two $213D reads; CA94 CMP #00F0
// / BPL is signed (>= 240 = vblank, no limit) and CA99 CMP $6B / BCS is unsigned against the word $6B/$6C
// (0x0078 = line 120 in the states measured; op C0/678E can set it from a script).
// The clock is the virtual beam of the zelda3 model (scanline < 0, the live VM's call; see CLAUDE.md and
// disasm/notes/anim_drain_cad9.md sec. 16): V = CT_DRAIN_VBEAM_ENTRY + visits * CT_DRAIN_VBEAM_STEP
// (src/core/room/ct_vbeam.h), the same V the oracle reads under CT_ORACLE_VIRTUAL_BEAM. At $6B = 0x78 a pass makes two
// visits. A fixed `scanline` (the harnesses' 0xF0 = vblank) drains the queue fully.
```

Above `static int ctLoaderWalk(uint8_t* r, const uint8_t* rom, int romLen, int idx, int id, int recBase,`:

```
// The descriptor walk, shared by the NPC loader (C0/45A3-4620), the PC loader (C0/449B-4518) and op 0x83 (C0/46E4).
// The copies are the same instructions apart from the table offsets and, for op 0x83, the stride (5 vs 10); the NPC
// and PC copies also reorder DEY DEY SEC / SEC DEY DEY, which has no effect. So the record base and the stride are
// the only parameters: $E4:F023 for NPCs (past the seven PC records), $E4:F000 for PCs, $E4:F600 for op 0x83.
// Returns the record's flat ROM offset (the NPC tail's dedup key).
```

Above `static int ctPcLoad(uint8_t* r, const uint8_t* rom, int romLen, int idx, int id, int yIn) {`:

```
// C0/448D: the PC descriptor loader, op 0x80's worker: the walk above with record base $E4:F000 and a different
// tail: it reads the graphics pointer from the packet table [$AF] and stops (no dedup, no decompression; a PC's
// sheet is resident). It does not write $1B01,X (448D has three NOPs at 4498-449A where C0/4590 stores it).
// `yIn` is Y at the JSR. 4490 does one INY and 4496 STY $C7 spills it; 4552 LDY $C7 restores it, so op 0x80's arms
// end TYX / SEC. Op 0x80 arrives with yIn = ip+1 (421E INY: two bytes), its seven siblings with yIn = ip (one byte).
```

Above `// One STA $420B with channel 7 set as above. Mode 1 alternates the two data ports and VMAIN $80 advances the `:

```
// ---- C0/B1B2: the VRAM upload ----
// The consumer of the queue C0/CAD9 fills (ctAnimAppend) and the only clear of $09A0, C0/CA76's whole-pass gate.
// Called from C0/B111 (the scene-entry sweep C0/B0E6) and C0/EB8C (the NMI). DP = $0900; DMA channel 7 is set once:
//   $2115 = $80    VMAIN: increment after the $2119 (high) write, step 1 word
//   $4370 = $01    DMAP7 mode 1: $2118 then $2119, alternately
//   $4371 = $18    BBAD7 = $2118 (VMDATAL)
//   $4374 = $7F    A1B7, the source bank (the staging bank)
// then per entry X (by two) it fires pair A ($0950 dst / $0940 src / $0980 len) and pair B ($0970 / $0960 / $0990).
// $09A0,X is read 8-bit and a zero ends the walk (ctAnimAppend writes it 16-bit).
// `vram` is a 64 KB VRAM image, or NULL to walk the queue and clear the gate without copying.
```

Above `void CtObjRebuildLive(uint8_t* r, const uint8_t* rom, int romLen, int idx) {`:

```
// C0/CB0A, the drain's twin, reached only by the two BRLs that end the battle epilogue (C0/086E, C0/0902;
// anim_drain_cad9.md sec. 2): the drain's four gates (CB0C-CB1C: `$1100,X` BPL, `$1A81,X` neither 0 nor negative,
// `$0F00,X`), then by class CDC8 / D124 / DD28 -- the object's record set for its CURRENT `$0F01,X` (the record at
// `$1380,X + frame * $28 / $50 / $78`, bank `$1300,X`) written straight into the LIVE buffer `$7F:4BC0 + $1700,X`, and
// `$1B00,X = $80`; class 3 `CLC / RTS` (CB2F). It selects no frame, allocates nothing, uploads nothing. The port's
// epilogue stamped `$1B00` only (its asset drawer draws `$0F01` itself); the OAM mirror the draw pass copies these
// records into needs them. `$6D` is the caller's (C0/0868 / C0/08FC STY $6D).
```

Above `void CtObjFightPoseTiles(uint8_t* r, const uint8_t* rom, int romLen, int idx) {`:

```
// A MODEL, not a ROM routine: the OBJ tiles a fight leaves in an object's VRAM slot. The battle's animator uploads each
// combatant's pose into the slot the field gave it, and the field draws from there after the return (C0/CB0A uploads
// nothing; the drain only on its next commit), so after the fight the slot holds the chips of the last pose -- the
// `$9907` the epilogue copies into `$0F01,X` (C0/0837 / C0/08CB). The port's fight draws from the sprite sheets and
// writes no VRAM, so the epilogue puts those chips there: the class-0 tile half's blit and its two $0100-byte uploads
// (CC17-CC76, CC78-CCB4, C0/B1B2), into the VRAM image only -- the WRAM staging is left as it was. Classes 1 and 2 the
// same way, with their own drain's staging of the frame (every pass's runs: class 1 CF21's mode-3 run of 32 tiles,
// class 2 phases 0-2 by its $0D00 geometry) and its upload (CFA8; D848 / DB07). Graded by tools/field_objdata_cmp.py on
// the field right after a fight (class 0: leg 26; class 1: the attract's bridge, loc 0AD, after its fight).
```

Above `void CtObjStageBig(uint8_t* r, const uint8_t* rom, int romLen, int idx) {`:

```
// C0/E12A, a 24-piece sprite's (class 3) staging, called by the enemy loader (C0/47E5) and the reload chain (C0/0212):
//   E12A-E13A  $CF = $1200,X (the sheet's bank), $CD = $1280,X, $D2 = 7F
//   E13E-E14C  $0D80,X = $D0 = $3800; $0F01,X = 0 (frame 0, the one it stages: the drain never takes this class)
//   E14F-E194  $D3 = $1380,X / $D5 = $1300,X (frame 0's record); the 0x60 tile words [$D3],Y (Y = 0..BE) through the WRAM
//              port from $7F:3800, each by C0/E687 or C0/E534 on bit 14 -- the drain's own blit
//   E196-E1C0  DMA: VMAIN 80, $7F:3800 x $0C00 bytes to VRAM word $0400 (tiles 40-9F)
//   E1C3-E52F  the live records at $7F:4BC0 + $1700,X: piece k's +2 / +3 X offset (sign-extended) and +4 Y offset from
//              [$D3],Y at Y = $C0 + 2k / + 1; +6 the tile 40 + 2k (rows of eight: 40-4E, 60-6E, 80-8E); +7 attribute 22
// The port's loader stopped at this JSR (the sweep traps; the asset drawer drew the class from the sheets). MEASURED: the
// attract's Dragon Tank (loc 01C, op 0x83 with record byte 4 = $23) -- with the OAM renderer its tail was not the
// cartridge's (723 px, tools/frame_region_cmp.py's attract-01c) until its tiles reached the VRAM image.
```

Above `// C0/A98A. Removes the object from its bucket. Returns 1 if it did work, 0 if it was already out`:

```
// ---- C0/A98A / C0/A9CD: the Y-sorted sprite list's unlink and link ----
// They bracket C0/AB45 in the movement pass (A832 C98A / A835 A98A / A838 AB45 / A83B A9CD, again at A878-A881): an
// object leaves the bucket of its old screen Y before AB45 recomputes it, and re-enters by the new one. Layout:
//   $0E00,Y  (Y even, 0..$7E)  = the bucket heads; bucket = ($0A80,X >> 1) & $FE (the screen Y's low byte only)
//   $0E01,X  (X even)          = the per-object out-of-the-list flag; bit 7 set = unlinked
//   $0E80,X / $0E81,X          = the per-object prev / next links
// $80 = "none" on every link. The draw pass walks $0E00 from bucket $7E down along $0E81 (C0/B2A0-B2C0), as
// CtBuildFieldOAM in oam.c does. The chain order depends on insertion history, so the list has to be maintained
// incrementally; a per-frame rebuild does not match (`ct.exe --checksort`).
```

Above `void CtObjScreenPos(uint8_t* r, int idx) {`:

```
// C0/AB45: the per-object screen position, called from the movement pass (C0/A838 and C0/A87E, in C0/A810) and from
// C0/B101. The camera is the low byte of $1D0A/$1D0E * 8 plus the sub-tile phase $1D87/$1D89 & 7; the object's
// position is $1800/$1880 >> 4 (the low nibble is sub-pixel), and the difference is kept to nine bits with bit 8
// forced on a borrow. Bit 8 is the >= $100 arm the OAM emitters' Y clamps take, so an object left of or above the
// camera clamps as off-screen.
```

Above `int CtVmAnimFamily(uint8_t* r, const uint8_t* script, int ip, int idx, CtHRet* out) {`:

```
// ---- The animation family: C0/2E67 (0xAA), 2E8F (0xAE), 2E87 (0xB3), 2E8B (0xB4), 2E9A (0xAB), 2F01 (0xB7),
// 2F71 (0xAC) ----
// Shared with the live VM (ct_vm.c step()). The blocking ops complete on $7F0B01,X, the byte C0/2E9C branches on,
// which the frame legs (CtAnimTimerTick's CA4F ping-pong and CtFieldFrameLookup's CBA4 arm) drive 2 -> 1. Operands
// are read through `script` as in CtVmItemFamily. Returns 1 if `script[ip]` is in the family (and fills *out).
```

Above `r[0x1680 + idx] = 0x00;                               // 2E93`:

```
// C0/2E8F: a fourth entry into the same tail. Unlike 0xB3/0xB4 (LDA #imm / BRA ->2E6D) it stores $1680,X
// itself and branches to 2E74, past 2E72 LDA #01, so $1780,X receives the 0 still in A:
//     0xB3 -> $1680=0, $1780=1     0xB4 -> $1680=1, $1780=1     0xAE -> $1680=0, $1780=0
//   2E8F A6 6D       LDX $6D
//   2E91 A9 00       LDA #00
//   2E93 9D 80 16    STA $1680,X
//   2E96 A9 00       LDA #00
//   2E98 80 DA       BRA -38 -> 2E74
// $1780 is the anim mode the drain tree branches on (and op 0xAC gates on).
```

Above `r[0x1680 + idx] = 0x01;                               // 2E6F with A = 1`:

```
// The third entry into the shared tail:
//   2E6D A6 6D       LDX $6D
//   2E6F 9D 80 16    STA $1680,X   <- the only thing the three entries differ in (A)
//   2E72 A9 01       LDA #01
//   2E74 9D 80 17    STA $1780,X
//   2E77 9E 01 16    STZ $1601,X
//   2E7A A9 00       LDA #00
//   2E7C 9F 01 0B 7F STA $7F0B01,X
//   2E80 9E 81 16    STZ $1681,X
//   2E83 BB E8 38 60 TYX / INX / SEC / RTS
// The tail exits TYX / INX (one INX), so the IP delta depends on whether the entry moved Y: 0xAA (2E67) opens
// with INY for its operand (ip+2); 0xB3 (2E87) and 0xB4 (2E8B) leave Y alone (ip+1, carry set). 2E8D `80 DE`
// targets 2E6D. No operand.
```

Above `void CtObjSceneDefaults(uint8_t* r, const uint8_t* body16, int nobj) {`:

```
// ---- C0/571A-58AA: the per-object default fill of a location load ----
// It sits between the DMA clears (5717 JSR C0/2DF1 = $7F:0200; 58B9/58CA = $7E:1900 and $7F:0580-1B3F) and writes
// through the WRAM port (PHD / LDA #2100 / TCD: $81-$83 = WMADD, $80 = WMDATA), so neither a DMA census nor a grep
// for STA $1000,X finds it. `$1000,X = 4` clears bit 7, the object pause (op 0x0B) that the activate guard C0/5AD1
// refuses on; many scripts never clear it themselves, so without this fill it would carry over between scenes.
// `$1080` is the anim FIFO's link pair, whose bit-7 marker C0/5A0F reads (LDA $1080,X / BPL = already queued).
// The count is $7F2000 (the object count) for every array but `$1100`, which is first filled with 63 (80,00) pairs
// (the whole array unused) and then (07,00) per object. Each pair is the ROM's LDX #a / LDY #b / STX $80 / STY $80.
// Not ported: 5876 ($7F:0B00,X = 00,00) and 5892 ($7F:0B80,X = FF,FF). 58BC-58CA then DMA-clear $7F:0580-1B3F, which
// covers both, so their net effect is none; the port applies that clear earlier (memLocationLoad), so writing them
// here would leave $7F:0B80 = FF where the ROM leaves 0.
```

## src/core/menu/menu.c (rc_menu.py)

Above `static const uint8_t* g_charSelMem = NULL;`:

```
// ---- BG2 chrome (menu_chrome.h) ----
// The menu background is the mode-1 BG2 layer: a grey marble desktop, dark-blue 9-slice window panels and the
// ribbon box, captured from the oracle (tiles 0x300-0x3EF, CGRAM palettes, the per-screen tilemaps) and replayed.
// mode: 0 = marble + panels without the ribbon-box tiles (content draws between, the box goes on top later);
//       1 = only the ribbon box; 2 = everything.
// Char-select context: the party ($2980) and the selected char, so the chrome tones the party boxes by selection
// (C2/9E76, mChromeApplyCharSel). (NULL, -1) = no toning.
```

Above `static void mWinRamp(const uint8_t* lst, int8_t* d5) {`:

```
// ---- The window gradient (C2/86DD; disasm/notes/menu2_window_gradient.md) ----
// The dark windows are shaded by an HDMA channel over $2131/$2132 (CGADSUB + COLDATA): a grey fixed colour added on
// the way down each window and subtracted on the way out, one 16-step ramp +8..-7 in 5-bit colour, restarted and
// height-normalised per window (the status screen: one 192 px window, 12 lines a step; the Form screen: four 48 px
// windows, 3 lines a step from lines 16/64/112/160).
// C2/86DD walks a window list of [kind, height] pairs (0x80 = end; kind 0 = a flat band, 1 = a ramp) and emits the
// HDMA line counts: $A019 = height * 16; per step $A01B += $A019, lines = hi($A01B), $A01C = 0, so the remainder is
// carried. The lists are ROM data at $FF:BBF2 (ctMenuWinList, per ribbon option).
```

Above `static const uint8_t* g_formPanelDim = 0;   /* C2/CD2B's $7E:0F02 array, or NULL = leave the map alone */`:

```
// C2/CC4F's per-panel dim, applied to the captured chrome:
//     2CC78  LDA $0F02,X / AND #00C0 / BEQ ->next     ; locked (0x40) or empty (0x80)
//     2CC80  TXA / JSR C2/CCB3 / LDX $04 / STX $61
//     2CC88  LDX #0006 / LDA $02 / JSR C2/EC93        ; six tile rows (C2/EC93 adds 0x40 per pass)
//     2CC90  LDA $04 / ADC #1000 / STA $61 / (again)  ; the map's other 32x32 page, not modelled
//     2CCA0  LDA $04 / ADC #0180 / STA $04            ; 0x180 bytes = 6 rows = the next panel
// C2/ECC2 writes only the attribute byte, so a dim panel differs from a bright one by the palette nibble alone. Panel
// r covers tile rows 2 + 6r .. 7 + 6r, columns 8..23. The ribbon capture came from a two-member party (panel 2 dim),
// so the live array decides instead. Only the Form views run it (C2/CA3F, the screen and its ribbon hover);
// Equip/Status tones its panels through the char select, and Tech dims nothing.
```

Above `static int mRibbonW2On;`:

```
// The ribbon's colour window 2. The ribbon's builder (C2/9B92: $FF:BD2E programs HDMA channel 1, mode 4, onto
// $2126-$2129 from $9080; the NMI thunk copies $9750 there) keeps colour math off inside window 2 -- the command box,
// x 64..191 on lines 96..143 -- through the table at FF/BAAA ([lines, WH0, WH1, WH2, WH3] from line 0; the colour
// window is W1 XOR W2). A screen whose build leaves $0D13 alone keeps that channel for its build frame (Config: C2/BF3D
// -> C2/C3B5; $0D13 is first written by substate 1, C2/BF47), so its window tiles under the box draw without the ramp
// that one frame. disasm/notes/menu2_config_toggles.md.
```

Above `static int mWinLoaded, mWinColour = -1, mWinDim = -1;   // tiles 0x3DC-0x3EF + row 0's colours 8-15 = the ROM'`:

```
// The window colour (Config's cell 6, and every open: C2/983F `LDA $2991 / AND #07 / STA $0D8C / JMP C2/C511`).
// C2/C511 MVNs 0x281 bytes from FF/(9E10 + v * 0x280) to $7E:8800; C2/962E makes plane 3 of each of the 20 tiles the
// OR of planes 0-2 (every inked pixel takes colours 8-15); the display list C2/C548 (`C0 3D 00 88 7E 80 02`) uploads
// them to VRAM word 3DC0 -- tiles 0x3DC-0x3EF, the window's frame and fill. C2/ED08 then MVNs FF/(B210 + v * 16) onto
// CGRAM row ($0D48 & 1C) / 4, colours 8-15, and C2/9839 `LDX #0010 / STX $0D47` makes that row 0. The captures are
// colour 0.
// The dim row is separate: C2/A0E7 (`LDA $9480,X / LSR A / AND #3DEF / STA $0000,Y`, X = 0..0x30, Y = $9500) halves
// CGRAM row 0 and colours 0-7 of row 1 into row 4 / the first half of row 5. Only four builders run it: Equip
// (C2/A0E2), the Form tab (C2/CA27), the Form screen (C2/CB71) and the shop (C2/DB46), the views whose maps use
// palette 4. So row 4's colours 8-15 are half of the colour of the last A0E7 (`dimV`, tracked by the caller); its
// colours 0-7 and row 5's are halves of fixed colours, already in the captures. disasm/notes/menu2_config_toggles.md.
```

Above `static int mSlotColour[3];`:

```
// The Save slots in their own colours. The open's graphics build lays all eight colour sets as tiles 0x300-0x39F
// (C2/9724: FF/9E10, 0x1400 bytes, C2/962E's plane 3 over 0xA4 tiles); C2/D266 reads each valid save's window colour
// (`LDA $300591,X / AND #07 / STA $0D79,Y`, the save's own $2991); C2/D329 draws the slot with `$0D8C` = that colour:
// C2/ECDB -> C2/EDF6's tile base `$0D47` = colour * 20 (C2/ECE4), palette row slot + 1 (`$0D48` = ($79 + 1) * 4 | 3),
// and C2/ED08 puts FF/B210 + colour * 16 on that row's colours 8-15. An empty slot keeps 0. So a slot's buttons are
// tiles 0x300 + 20 v and row (slot + 1)'s colours 8-15 of colour v.
```

Above `#define CT_MENU_EQUIP_MARBLE_Y  (26 * 8)   /* top of the bottom marble strip */`:

```
// The candidate-list chrome (substate 3, C2/9CA5), a different BG2 layout from the gear panel's. Entering it,
// C2/A41A runs $FF:BEA4 (through C2/A4AF) and $FF:BEEC; both set `$61 = $3E00` (the BG2 buffer) and issue the
// interpreter's `02` block copy (C2/EF05):
//     $FF:BEA4   (col 2, row 12) 12w x 14h -> (col 2, row  8)   the item-list box climbs 4 tile rows
//     $FF:BEEC   (col 2, row 32) 28w x  4h -> (col 2, row 22)   the description bar, from the backup
// so the [slot type] box is swallowed and the right box shortens with it (no EXP/NEXT). The 32 px is the same delta
// the ROM writes into the list scrollbar's Y base $0D93 (0x62 in substate 2 -> 0x42 in substate 3, read by C2/8BE9).
// Captured at word 0x6000 (_gen_menuchrome_equiplist.py).
// The gear panel's window runs from line 16 to 207: its bottom tile rows 26-27 (y >= 208) are the marble desktop.
```

Above `static int mEqPrevOn = 0;`:

```
// ---- C2/A5C3 / C2/A5E7: the candidate list's live preview (menu2_equip_change.md sec. 2.16) ----
// While the list's cursor is on a candidate, the ROM patches that id into the sheet copy's gear byte ($9A90 + $0D26;
// the live sheet is untouched until the commit), recomputes it (C2/916E; the Third Eye's `ASL $9B21`) and compares
// every row of C2/A642 -- Atk +3D, Def +3E, Power +36, Speed +38, Evade +3B, Magic +39, Stamina +37, Hit +3A, M.Def
// +3C (and the max-HP word into $0D57) -- with the current value: $0D4D+row = 00 unchanged / 08 higher (BG palette 2)
// / 1C lower (palette 7). The rows are redrawn with the new values in those palettes.
```

Above `static const uint8_t kStatCap[7] = { 0, 2, 1, 5, 3, 4, 6 };`:

```
// C2/F0D1, the menu string's code 0C [cap, addr16]: the byte in two digits (C2/F114 fmt 11), or, once it reaches
// FF:CF33[cap], tile 2F twice (two stars) in the same attr. The strings name the cap per field: LV (FF:C4ED string 01,
// FF:C535 string 04, FF:C7DF string 17) cap 7; the seven stats of strings 04 / 05 / 09 -- Power +0x36 cap 0, Stamina
// +0x37 cap 2, Speed +0x38 cap 1, Magic +0x39 cap 5, Hit +0x3A cap 3, Evade +0x3B cap 4, M.Def +0x3C cap 6 (kStatCap,
// by offset - 0x36). FF:CF33 = 63 10 63 63 63 63 63 63: Speed stars at 16, the rest and the level at 99.
```

Above `#define ROM_ITEM_NAMES 0x0C0B5Eu   /* SNES $CC/0B5E, the item-name table (menu_open_items.md 2): the pointer-t`:

```
// ---------------------------------------------------------- Item screen
// The item-name table: ROM $CC/0B5E (file offset 0x0C0B5E), fixed 11-byte records, name(id) = the 11 bytes at
// 0x0C0B5E + id*11. CT encoding (assets/text.py _font8): 0xA0-0xB9 'A'-'Z', 0xBA-0xD3 'a'-'z', 0xD4-0xDD '0'-'9',
// 0xE7 '\'', 0xE8 '.', 0xEF and 0xFF space, 0x20-0x2F an equip-type icon (no menu-font glyph -> a space). Records are
// space-padded with no terminator (a consumable's leading byte is 0xFF, the tail 0xEF), so all 11 are decoded and
// leading and trailing spaces stripped.
```

Above `#define ROM_ITEM_NAV 0x3FB53Eu                              /* FF/B53E -> $7E:9380 (menu_romdata.h) */`:

```
// The item list is direct-indexed (C2/AE43): visible row r = inventory slot ($0416 scroll + r) for 10 rows, and an
// empty slot (id 0) draws a blank row (C2/B04B `BEQ`), so a used-up item leaves a gap until Organize. Returns the
// extent = 1 + the highest non-empty slot (the cursor clamps to the last real item); ids[]/cnts[] are the raw
// $2400/$2500 slots.
// The Item screen's cursor graph: the build copies FF/B53E -> $7E:9380 (the Config screen fills the same place from
// FF/B5A0), and C2/E964 `LDA $9380,X / STA $0770` places the hand sprite at record[cell]'s first two bytes. The
// hand's ink starts 3 px inside the sprite, so record 0 (24, 87) inks at y90.
```

Above `static int mItemDesc(int id, char* out, int cap) {`:

```
// The item description shown in the second box is stored in the ROM. C2/F2F3, the description stager:
//    2F308 STA $020C                      the item id
//    2F317 LDX #2EB1 / STX $020D
//    2F31D LDA #CC   / STA $020F          -> the 24-bit source $CC:2EB1
//    2F32D JSR C2/FA49                    -> render
// so $CC:2EB1 is a table of 16-bit pointers into bank $CC indexed by item id; src/data/menu_desc.h is that table
// decoded (tools/_gen_menudesc.py). An empty entry means the item has no description (137 of the 242 ids, e.g.
// the Pendant). disasm/notes/menu_item_descriptions.md. Returns 1 if a description was written.
```

Above `if (barBlinkOn && cell >= 0) CtMenuRenderScrollbar(h, fb);`:

```
// The scrollbar (C2/8BB8, task slot 4): two sprites that move -- the up and down arrows are the thumb. Both sit
// at X $0D92 = 0xE8 (232), 8 px apart, and the pair's Y is an 8.8 ramp $0D93 + (($0D95 * $0D98.w) >> 8): C2/ADD0
// writes Ybase $0D93 = 0x50, and C2/EA81 derives the scroll max $0D94 = 0xE8 (242 slots - 10 visible) and the step
// $0D98 = 0x0072 (0x6800 / 0xE8, a 104 px track). The up arrow hides at scroll 0, the down arrow at the max. They
// blink together, 8 frames on / 8 off ($0D96 toggling $0D97 bit 0), apart from the pinned hand's 4/4. The tile is
// the ribbon arrow's (0x22, a 16x16 OBJ; attr 30 = up, B0 = down, vflipped), and OBJ pal 0 has pal 7's three inks.
// C2/8C0B parks both sprites when $0D94 is zero, as on the ribbon's hover; the port does not stage $0D92..$0D9A,
// so `cell < 0` (the preview marker) stands in for that gate. disasm/notes/menu2_item_rest.md.
```

Above `static void mItemPopDigits(const CtMenuHost* h, uint8_t* fb, int value, int positions, int cx, int y, long pal`:

```
// ---- The target overlay (C2/B17F -> C2/AF42), offset-per-tile ----
// C2/AFB5 writes BG3 buffer rows 0-1 from column 15 -- 0x6090 (H: BG1 and BG2 + 144) and 0x60AF (V: + 175) -- and FC37
// uploads them to map rows 62-63, the rows BG3 V 496 (channel 5, FF/B8F4) fetches on the lines channel 2 (FF/BAD8)
// puts in mode 2: 80-207. So screen columns 16-28 (x 128..231) there show BG1/BG2 at (x + 144, y + 176): the window
// $FF:C0A6 built at (2,32) 14 x 16 (menu_itemoverlay.h) and the three member panels C2/AFED writes into BG1 from row
// 30, five rows apart (text x 136, name rows y 88 + 40k), all bright. Column 29 stays the list box's border. The
// party's sprites stand at C2:B045's words (centre E4, feet 78/A0/C8, the Form's convention, C2/CE6E). `shown` = the
// HP/MP C2/AFED last drew (it redraws on the build's second frame and in C2/B31C, not when C2/8E2D changes the
// sheet); `pop*` = C2/9016's digits (below). disasm/notes/menu2_item_rest.md.
```

Above `for (int k = 0; k < 3; k++) {`:

```
// An all-party item: C2/8AD5's task (slot 6, in place of the pinned hand's) and no nav hand. Every frame C2/8AFD
// steps three 2-bit counters $0DA3 / $0DA4 / $0DA5 (seeded 3 / 1 / 2) and toggles bit k of $0DA0 (seeded 02) when
// counter k wraps; a hand (tile 20, attr 30) is drawn for each member whose bit is clear, at its nav cell's x + 2
// and the same y: C2/8B85 runs with A 16-bit, so its `LDA $9381,X / DEC A / XBA` is overwritten by the following
// `LDA $9380,X` (the pinned hand's C2/89FA, in 8-bit, keeps its y - 1). The nav hand ($0770) is still up on the
// task's first frame and gone after ($0D9B, above).
```

Above `void CtMenuRenderItemInfo(const CtMenuHost* h, uint8_t* fb, int itemId) {`:

```
// The equipment info panel (Item substate 5: C2/AB2F -> C2/AE91 on A over a picked weapon / helm / armour /
// accessory). C2/AE91 = C2/AFB5 (the overlay's window) + C2/AEB6 + C2/AF0B + the list $FF:C0D5: string $22 of
// $FF:C457 (FF:C880) at (4, 2): "Can be used" / "by" + tile 2D, then at row 6 the 6-byte names C2/AEB6 copied
// ($7A00[id] & $29AF, bit 7 = character 0; two to a row), at (12, 12) the value $7E:0D4D (C2/AF0B: $7C00[id], built
// for ids below 0x94 only, so an accessory reads 0; three digits, leading blanks) and at (4, 12) the label from
// C2:AF3A[type] (C2/8881: thresholds 5A / 7B / 94 / BC -> "Attack", "Defense", "Defense", blanks). Map (col, row)
// shows at x = 8 col - 144, y = 8 row - 176 (mod 256). disasm/notes/menu2_item_rest.md sec. 7.
```

Above `static void mItemPopDigits(const CtMenuHost* h, uint8_t* fb, int value, int positions, int cx, int y, long pal`:

```
// C2/9093: one member's number as OBJ digits -- positions `positions`..0 of its BCD value (C2/F13F), leading zeros
// skipped (position 0 always drawn), the first drawn at the centre + C2:90F8[position] (FC F8 F4 F0), then 8 px apart;
// tile 0x174 + digit (FF/F7D9 laid FF/9390's 2bpp digits there as 4bpp with plane 2 = plane 0 | plane 1, so a pixel
// is colour 4 + (p0 + 2 * p1): OBJ palette 0's colours 5-7, which the caller loads -- `palOff` = the ROM offset of
// its four-colour MVN into $9588: C2/8F55 (a restore) FF/CB9C, C2/B2A7 (a Tab) FF/CBAC), attr 31.
```

Above `void CtMenuFormSwap(uint8_t* mem, int a, int b) {`:

```
// The party-exchange swap, C2/C70C. $0F00/$0F01 = the two picked roster slots; the two bytes are swapped in place.
//   C2/C70F  LDX $0F00 ;  C2/C712  LDA $2980,X ;  C2/C715  STA $00        (tmp = party[a])
//   C2/C717  LDY $0F01 ;  C2/C71A  LDA $2980,Y ;  C2/C71D  STA $2980,X    (party[a] = party[b])
//   C2/C720  LDA $00   ;  C2/C722  STA $2980,Y                            (party[b] = tmp)
// X and Y are 8-bit and index $2980..$2988 uniformly, so a reserve <-> active exchange is the same swap (screen 5
// never selects a reserve: $0D36 = 0xFF in the X menu, so cells 3..5 hold 0x80).
```

Above `#define MFORM_LOCKMASK(id) ((uint8_t)(0x80u >> ((id) & 7)))   // FF/F9BB[id]`:

```
// ---- The Form screen's entry gate (C2/C627) and the roster builder behind it (C2/CD2B) ----
// disasm/notes/menu_open_items.md sec. 3.1/3.2. Screen 5's substate-0 handler decides whether the screen opens:
//   C2/C62B  LDA $0F0B / CLC / ADC $0F0C / CMP #$02
//   C2/C634  BCS ->C2/C63D      ; ($0F0B + $0F0C) >= 2 -> open (picker init C2/C649)
//   C2/C636  STZ $67            ; else refuse: screen back to 0 ...
//   C2/C638  INC $68            ;   ... and $0068 = 1, the ribbon's idle substate
// On a refusal $0067 goes 05 (C2:9A83, the A handler) and back to 00 (C2:C638) on the next frame.
// The two counts come from C2/CD2B:
//   $0F0B = active members not locked: per slot, skip if $2980+i has bit 7 (empty); else count it, and un-count it
//           when $7F01DF & $FF/F9BB[charId] (the party-lock bitfield; FF/F9BB = 80 40 20 10 08 04 02 01).
//   $0F0C = non-empty reserve slots $2983..$2988, scanned only when $0D36 == 0 (C2/CD72 `LDA $0D36 / BNE`).
// Example, storyline 08 (Crono + Marle): Crono is counted then locked by $7F01DF = 0x80; Marle is free; slot 2 is
// empty. $0F0B = 1, $0F0C = 0, sum 1 < 2 -> refuse.
```

Above `void CtMenuFormPanels(const uint8_t* mem, const uint8_t* glb, uint8_t* panel9) {`:

```
// C2/CD2B's output: the 9-entry panel array $7E:0F02..$0F0A. 0x80 = an empty slot, 0x40|i = a member locked by the
// story ($7F:01DF & (0x80 >> charId)), i = selectable. The picker skips locked members too.
// $0D36 is 0xFF for the whole X menu (C2/989E `LDA #FF / STA $0D36` at the open), so C2/CD72 skips the reserve scan
// and entries 3..8 stay 0x80. Reserves belong to menu mode 5 / screen $07 (C2/C7A6), which the field opens on Y from
// storyline 0x49 (C0/1985 -> C0/19CE `LDA #05 / JSL C2/8000`).
```

Above `int CtMenuSaveCanOpen(const uint8_t* mem, const uint8_t* glb) {`:

```
// The Save screen's entry gate (C2/CEDC + C2/9875, menu_open_items.md 4.1). At the menu open C2/9875 computes the
// save flag $0D34 from the location word $0100:
//   $0100 >= 0x1F0 (the overworld)      -> $0D34 = 0      (save allowed; C2/98A4 CMP #$01F0 / BCS)
//   field map with $7F01CE bit15 set    -> $0D34 = 0      (a save point; C2/98AC LDA $7F01CE / BMI)
//   field map otherwise                 -> $0D34 = 0xFFFF (C2/98B2 DEC $0D34, from the STZ)
// C2/CEDC then refuses (STZ $67 / $68 = 1, back to the ribbon) when bit 6 of the 8-bit OR ($0D34 | $0294 | $0299 |
// $029E) is set. $0D34 is computed here rather than read, since C2/9875 rewrites it at every open and the location
// cannot change while the field is frozen.
```

Above `static int g_mItemShelterGate = 0;                       // 1 = $0D34 == 0 at the last menu open`:

```
// ---- Item screen Use / Move / Organize (the ct-field-item-menu-use notes) ----
// Field-menu usable gate (C2/AB14): $7E7700[id] bit 1 (0x02). Consumables only (id >= 0xBC); the rest (equipment, key
// items, the battle-only Heal/Revive/Shelter) make the A press do nothing.
// C2/9969, the last step of C2/9875's $7700 build at every open: `LDA $0D34 / BEQ / LDA #02 / TRB $77C8` -- off a
// save point ($0D34 != 0, CtMenuSaveCanOpen's rule) the Shelter (C8) loses its field-usable bit. ctItemProp holds
// the table before that step (tools/gen/menu_itemuse.py takes C8's bit from $CC), so the step is applied here.
```

Above `int CtMenuItemTabIndex(int id) {`:

```
// ---- The Tabs (C2/B200 -> C2/B228's loop -> C2/B2A7 -> C2/B2E0 -> C2/B31C) ----
// C2/B0E9 dispatches on the item's effect type; the sixth entry, C2/B200, is the Tabs': `$0DBD` = 1 for id CD (Power
// Tab), 6 for CE (Magic Tab), 2 for anything else there (CF, Speed Tab), then C2/AF42's overlay and C2/B228's loop --
// its own, not C2/B1A5's: the validity is C2/B275, the A runs C2/B2A7 (the pop-up) then C2/B2E0 (the stat) then C2/B31C.
// Returns that X, 0 = not a Tab.
```

Above `void CtMenuItemPick(uint8_t* mem, int id) {`:

```
// The pick's store of $0DBF, the first operand of C2/8ECC (C2/B0AB's dispatch, `JSR ($B0EE,X)`): the restore handler
// C2/B17F stores the constant B2 for an item with the HP bit and 8A without (`LDA #B2 / BIT $0DBD / BMI / LDA #8A /
// STA $0DBF`), the Power Meal's C2/B107 jumps there, and the Shelter's C2/B1F8 enters past the store (`JMP C2/B18B`),
// so its use runs C2/8ECC on whatever the visit's last pick left -- zero after C2/940D's fill. The Tabs' C2/B200 has
// its own loop and never reaches C2/8ECC.
```

Above `static int mInvFind(uint8_t* mem, int id) {`:

```
// C2/87FA: find the slot holding `id` with a non-zero count. Returns the slot or -1.
//   87FA LDX #00 / 87FC CMP $2400,X / BNE / 8801 LDA $2500,X / BNE found / 8806 LDA $04C9 / 8809 INX / BNE loop
//   880C SEC / RTS                      -- X is 8-bit (both callers SEP #30): all 256 slots, not the bag's $F2
//   880E STX $04C7 / 8811 STZ $04C8 / 8814 CLC / RTS
// The found arm records the slot: $04C7 = the slot, $04C8 = 0.
```

Above `for (int a = 0; a < n; a++) {`:

```
// C2/899C's selection sort, as the ROM's two loops run:
//   outer  289A2: LDY $0F00,X / BEQ done            -- a zero id ends the list
//          289A7: LDA $7C00,Y / STA $00             -- the running key
//   inner  289AA: INX / LDY $0F00,X / LDA $7C00,Y
//          289B1: BEQ ->289D6                       -- a zero key ends the inner scan
//          289B3: CMP $00 / BCC ->289AA             -- smaller: skip
//          289B7: STA $00 + swap                    -- >= : it becomes the running key
// Each pass leaves the maximum of the tail at the front, so the sort is descending (the strongest piece is row 0).
// Note: $7C00 is built only for ids 0x00..0x93 (C2/994C -> C2/88D8 stops at #94), so every accessory key is 0 and the inner
// scan stops at once: accessory rows keep bag order. The key is read as 0 for those ids (ctEqPower has 148 entries).
```

Above `void CtMenuOpenFlags(uint8_t* mem, const uint8_t* glb) {`:

```
// The menu open's bag and sheet pass: C2/8139 `JSR C2/9875`, in the shell's init chain (menu_shell_timing.md
// sec. 2.2):
//   C2/9878 JSR C2/9988: every bag slot whose count is 0, or whose id is 0, $5A, $7B, $94 (the three "none"
//            sentinels) or >= $F2, is zeroed, id and count;
//   C2/9977 JSR C2/99B2: for charId 0..6, C2/8816 (the sheet -> the $9A90 working copy, $6F = the sheet) and C2/9137
//            (C2/916E's recalc, then `$9A93 -> +$03` and the 11 derived bytes $9B1C -> +$36..+$40).
// So every menu opens with each sheet's derived block recomputed, including +$3F/+$40, the effective max HP the item
// appliers clamp to (C2/8E9E `CMP $003F,Y`); outside the menu that word can hold something else.
// C2/9895-98B2, the head of C2/9875 (A 16-bit): `STZ $0D32 / STZ $0D34`, `$0D36 = FFFF`, then on a field map ($0100 <
// $01F0) `DEC $0D32` -- FFFF -- and, off a save point ($7F01CE bit 15 clear), `DEC $0D34` too. $0D32 picks the song
// screen $07's C2/CB96 keeps (the field's $29AE, the overworld's $02AE); $0D36 is the Form's reserve gate (screen $07
// sets it to $71).
```

Above `int CtMenuItemTargetMask(const uint8_t* mem, int absSlot, int tgtSlot) {`:

```
// C2/B870: $7E:0DBC, the target validity mask the Item overlay recomputes every frame: bit 1 = this target's HP can be
// restored, bit 0 = its MP can. A with the mask zero is refused (C2/B1B5 `LDA $0DBC / BNE` -> C2/B1BA `JSR C2/EACC`,
// the buzz) and nothing is consumed. Note the ROM's asymmetry: the HP test is a 16-bit compare of +3 against the
// effective max +0x3F, the MP test an 8-bit compare of +7 against +9. The HP/MP/all-party bits come from the baked
// effect tables CtMenuItemUse applies (the ROM reads them from $0DBD, rebuilt by C2/B31C from the item record).
```

Above `void CtMenuRestoreAmounts(int amtSrc, int nib, unsigned cur, int* out6) {`:

```
// C2/8ECC, the amount: six words ($22/$24/$26 = HP for party index 0/1/2, $28/$2A/$2C = MP). $0DBF bit 7 picks the arm:
//   set   (every item: $0DBF is the constant $B2 for an HP item / $8A for an MP item, C2/B17F)
//         -> flat, the same for all six: ($0DBF & 0x7F) * ($0DC0 & 0x0F)            <- four bits here
//   clear (every tech: $0DBF is the caster's derived Magic, sheet +0x39, C2/B469)
//         -> magic-scaled with a per-target spread, the six rolls taken in reverse:
//            amount[k] = ((($0DBF + 1) & 0xFF) * rnd[cur + (5 - k)]) >> 8  +  $0DBF * ($0DC0 & 0x1F)
//            rnd = the 256-byte permutation at C0/FE00, cursor $7E:0D00; the index is not masked, so at
//            cursor >= 0xFB the ROM reads on into C0/FF00 (the baked table carries that tail).  <- five bits here
// $0DC0 bit 7 negates every amount (C2/8F41's BIT is 16-bit, so it tests $0DC0, not $0DBF): the damage arm, which no
// field tech or item reaches.
```

Above `static void mRestoreAmountsDp(uint8_t* mem, int amtSrc, int nib, unsigned cur, int* out6) {`:

```
// C2/8ECC with its store: the six amount words land on the menu's direct page (D = 0: `STA $0022,Y`, Y = 10..0), and
// they outlive the menu -- the field takes $0920-$1DFF back at the RTL (C0/011B) and nothing below, and its own direct
// page is elsewhere. $0027, the high byte of the third word, is the battle main loop's iteration count (C1/8121
// `INC $0027`, never initialised), whose parity picks the iterations of the cursor pass and the handlers (C1/82A2,
// C1/8313). (The routine's other direct-page stores -- the rolls at $02-$07, the base product at $08/$09 -- are scratch
// the menu's next frames reuse, as they do $0022-$0025 on some screens: MEASURED, the rule's cartridge at the end of
// tools/menu_audit_cmp.py's techcast and itemuse drives, where $0026-$002D still hold these words.)
// Not modelled: $0022-$0025 after the pass. Their writers are the menu's draw scratch -- C2/BB97 `LDX $71 / STX $22` (a
// row's pointer), C2/906B-908F (the number printer's digits), C2/8F4D, and outside the menu the battle's C1/8491 and
// D1/E888's MVN -- so the port's two words there are the amounts' and the cartridge's are whatever was drawn last
// (playthrough leg 116, the fight at cart f87971: $22/$23 differ there). Whether the battle reads any of them before
// writing is not measured: a read-before-write census of the battle's direct page is open.
```

Above `#define MP_SPR_CX_TECH 28   /* Tech-screen sprite centre x */`:

```
// ---- The party-panel standing sprite (disasm/notes/menu2_party_sprites.md) ----
// It is the character's own field sprite: the menu's OBJ tiles decode to the same colour index at every pixel as
// CT_ASSET_SPRITE[charId] composed by CtComposeSprite, and the OBJ palette equals the asset's at the twelve indices the
// frames use. The host composes the frame into h->partySpr[charId]. The standing frame (charId -> frame: Crono 0,
// Marle 1, Lucca 1, Robo 0, Frog 1, Ayla 2, Magus 0) is CT_ASSET_SPRITEANIM[charId] byte 3.
// Anchoring is by the sprite's opaque box against two numbers the ROM gives per screen, a centre x and a feet y,
// because the frame shape varies (Crono assembles as a 16x64 column of 16x16 sprites, Lucca and Frog as a 2x2) and the
// assembler (C2/F657 over the $7E:1800 records) is not ported. Tech: centre x 28, feet 56 + 48*panel; Form: centre
// 168, feet 56 / 104 / 152 (CtMenuFormGeom). A locked or empty panel's sprite is dim: its palette halved in 5-bit.
```

Above `static int g_menuWpnOn = 0; static uint16_t g_menuWpnPal[7][3];`:

```
// ...and the X menu's screens that run C2/F5A7 in their build -- the Item screen (C2/AE0A), the Tech screen (C2/B8EF), the
// Form screen (C2/CA21 / CB0A) -- load them for all seven characters; the menu's init leaves them black again.
// CtMenuWeaponPal(h, 1) is that second loop of C2/F5A7 (the weapon = the sheet's +0x29 now), (h, 0) the init. MEASURED on
// the rule's cartridge, the ending route's e02 f13199 (the Tech target overlay, Marle kneeling): CGRAM A0-AF's colours
// 13-15 are D1:4B06's three words (her crossbow: CD:6CEC[12] = 1), where the port drew the bow's stock black (17 px).
```

Above `#define ROM_TECH_TM_F 0x3FBBDAL`:

```
// THE TECH SCREEN'S LINES WITHOUT OBJ. HDMA channel 2 writes TM a band at a time from $7E:9100, which the menu's
// copier C2/F362 (`MVN $7E,$FF`) fills with the record at FF/BBDA -- length 0B, body FF/BBDB: [lines, TM] pairs, 00 the
// end: `10 02 | 70 17 | 20 17 | 30 06 | 10 02 | 00`. TM is 02 on lines 1-16, 17 to line 160, 06 to 208, 02 below -- a
// sprite's rows above the windows or under the list are not on the main screen. MEASURED on the rule's cartridge,
// playthrough leg 155 (the Tech screen entered on f28555, `$9100..$910A` written by C2:F376; `--hdma` on f28800 reads
// those bands): the target overlay of Marle's `Heal`, her cast pose (block 7, OAM 93 at (16,8) attribute 24) -- the
// six rows of her hair above line 16 are not on the picture (20 px the port drew).
// mSprRowsOn = the rows a party sprite is plotted on (NULL: every row).
```

Above `typedef struct { uint8_t want, cur, count, frame, pose, shown, loop; int chr; } CtMenuSprBlk;   // shown = on `:

```
// ---- The menu sprite animator (disasm/notes/menu2_party_sprites.md, "The menu sprite animator") ----
// C2/F643 spawns one task (slot 0x28, C2/F657) that walks the nine sprite blocks at $1800 + 0x40*n once a frame;
// C2/F69B advances a block: a changed request ($11 != $12) restarts at frame 0 and re-points the pose / duration tables,
// a zero duration ends the animation (restart at +0x21 when the request has bit 7, else at 0), and both exits
// decrement the countdown again, so a pose lasts `duration` frames. The tables are the character's ordinary sprite
// animation set (CT_ASSET_SPRITEANIM): the menu plays the walk cycle facing down, so block+0x03 is the field
// composer's assembly frame and anim 0 frame 0 is the standing frame.
// The state is kept here (g_mspr) instead of at $7E:1800, which is the field's per-object array in this engine
// (CtObjSceneDefaults writes $1800,X) and must resume unchanged after the menu.
// Not modelled: the VRAM DMA at 2F707 (the host composes the frame instead).
```

Above `void CtMenuSprFormAnims(const CtMenuHost* h, int cursorCell, int pickedCell) {`:

```
// C2/C973: everyone still, the cursor's member walking, the picked member on anim 0x0B.
//   2C975  LDA #08 / STA $00 / LDY #00 / (loop) LDX $00 / JSR C2/C997 / DEC $00 / BPL
//   2C984  LDY #01 / LDX $0F0D / JSR C2/C997          ; $0F0D = the cursor cell
//   2C98C  LDA $0F00 / BPL / LDY #0B / LDX $0F00 / JSR C2/C997   ; $0F00 = the picked cell, FF = none
// Indexed by the cell, not the panel row: C2/C997 reads $2980 with the cell, while the panel row shows C2/CD2B's
// compacted entry, so on a party with a leading hole the two differ (not checked against the oracle).
```

Above `int spent = 0, budget = (h && h->mem) ? h->mem[0x0D75] : 1;`:

```
// The upload budget (2F65D STZ $0D73 / 2F678 CMP $0D75 / BCS): a block advances only while $0D73 < $0D75, and a new
// pose's tile upload (C2/F75C, reached when the frame byte differs, 2F701) adds the block's $1802 byte to $0D73
// (2F820 LDA $02 / 2F826 ADC $0D73), 01 for every PC block. $0D75 is the screen's: 7 in the shop's build (C2/DC26)
// and 1 on every frame of its Buy/Sell substate (C2/D548), 2 from the Form tab's builder (C2/CA39), 1 / 2 in the
// Item overlay (C2/AF64 / AF72 / B86B / B34F), 2 for the Tech list (C2/B9E6), 0 after the open's fill. So $0D75 new
// poses a frame, in block (charId) order; a blocked block keeps the count it already decremented and retries next
// frame.
```

Above `static void mBlitPartySprPose(const CtMenuHost* h, uint8_t* fb, int charId, int pose, int cx, int feetY, int d`:

```
// Draw a party sprite at its current animation pose. mSprPlace anchors a blob by its own ink box (centre at cx, bottom
// at feetY-1), which suits the standing frame; the ROM anchors the OBJ block to the compose canvas and lets the art
// move inside it, so re-centring every frame on its own ink would make the character jitter. The pose's blob is
// placed with the standing frame's anchor plus the difference of the two crops:
//     dx = (cropX + w/2)   - (standCropX + standW/2)        [ink centres, mSprPlace's rounding]
//     dy = (cropY + h)     - (standCropY + standH)          [ink bottoms]
// With no animator hook, or at the standing frame, this is the plain anchored blit.
```

Above `static void mTechMpUsedOne(const CtMenuHost* h, uint8_t* fb, int panel, int mpUsed, int curMp) {`:

```
// One panel's "MP Used" row (Tech): the label and, when mpUsed >= 0, that participant's own cost; a Dual list draws two
// with different numbers (C2/BC22 recomputes $9890 per panel). String 0x20's last row, `MP Used <PAL $0D5E><NUM $9890
// f19>`: C2/BA2F sets `$0D5E` = 4 (BG1 palette 1, red) when the member's current MP (`LDA $9A97 / CMP $9890`, 8-bit) is
// below the cost (C2/BB1F, the row); C2/BBB9 runs it for every participant of a Dual / Triple with its own cost (C2/BC22), the builds
// (C2/B5E6, C2/BA88) with `$9890` = 0.
```

Above `static int mClockKept = -1;`:

```
// The TIME / G box (bottom left of the main screen), as C2/F28E: HH:MM from the digit pairs $0404-05 / $0402-03
// (tens*10+units, C2/F2CC), capped at 99:59 when $0406 != 0.
// The clock's five cells are tilemap ($7E:3390 on, BG1): they read what the LAST C2/F28D wrote. C2/F28D has four callers
// in bank C2 (`20 8D F2`: C2/9A3A, A0B7, A238, D3AA; no JMP): the ribbon's Equip hover (C2/9A3A, a frame with no A, no B
// and no move), the Equip tab's builder (C2/A0B7) and C2/A22F (A238: the builder's tail and the member select's own
// frames through C2/9D58). Every other frame leaves the cells as they stand: the gear panel's way in (C2/9C4C's A frame
// and C2/A71E's steps), its way back (C2/A85C, whose buffer build is string list BE5B and C2/A1B2, and C2/A2CD's
// landing), the member window's scroll C2/9DAF (its loop yields inside the handler, before C2/9D58), a ribbon hover kept
// up while the next tab builds. mClockKept = the pair the last build drew (hh * 100 + mm, -1 = none yet); `kept` draws
// it instead of the play clock of this frame. (The port's menu keeps no BG1 tilemap: this pair stands for the cells.)
```

Above `int selCh = (g_charSelChar >= 0) ? g_charSelChar : lead;`:

```
// opt0 (Equip/Status) is a full sub-screen behind the ribbon, and it follows the kept cursor member: after Marle's
// Equip and B back to the ribbon, her box stays bright and her detail stays on the right. The caller sets
// g_charSelChar to that member.
```

Above `case 2: mPartyPanels(h, fb, 24, -1); mPartySprites(h, fb);`:

```
// entered yet), the list at its kept scroll $0416 (C2/9A4D zeroes it on a ribbon move unless $0D88, the
// cursor memory, is set: the ending route's e17 f29700, the list at MaidenSuit under the ribbon). The
// zeroing rebuilds nothing: the hover that stays up while the next tab builds is the list as it was BUILT
// (the caller draws it over the cells of before the move, field.c menuHoverCells; playthrough leg 100
// f23352, the list still at 'Bike Key', row 8, after the move).
```

Above `static void mRomTiles4(uint8_t* fb, const CtMenuHost* h, long src, int cols, int rows, int x0, int y0, long pa`:

```
// C2/EC38 + C2/A273: the detail's portrait and element plaque, from the ROM. The menu's BG1 characters hold the seven
// portraits from tile 0x201 (FF/0000 on, 36 tiles = 0x480 bytes a character) and the four plaques from tile 0x100
// (FF/D5E4 on, 12 tiles = 0x180 each). C2/EC38 lays the portrait as tile 0x200 + FF:CE70[id], 6x6 in row order from
// BG1 (15,3) = (120,24), palette 3 = the 16 colours at the FF:CE78[id] pointer; C2/A273 takes x = C2:A2C6[id] and lays
// the word at FF:CE88+x (the tile, palette 6) 6x2 from (22,3) = (176,24), palette 6 = the colours at the FF:CE92+x
// pointer. Robo, Ayla and id 7 get word 0000: tiles 0-11, which are blank, so no plaque. Colour 0 is BG1's transparent.
```

Above `static void mSlotLabel(const CtMenuHost* h, uint8_t* fb, int slot, int y) {`:

```
// ---------------------------------------------------- Equip screen (A on a party member, C2/9C29 slot select)
// After picking a character the other party panels collapse, a slot-type label panel (Weapon/Helmet/Armor/Accessory)
// rises into the second left panel, and the hand moves right onto the cursor slot's equipped item (that item bright,
// the other three dim).
// C2/A38B: the slot's label = the 10-byte record C2/A3BA + slot*10, written by C2/EF65 (the 8x8 menu font, not the
// VWF) from BG1 cell $3086 = column 3 (x 24) of the label row; the records carry their own spaces ("  Weapon  ",
// "  Helmet  ", "  Armor   ", "Accessory"), so Weapon/Helmet/Armor start at x 40 and Accessory at x 24.
```

Above `#define CT_MENU_EQ_LIST_Y     76   /* substate-3 row 0 (the list box top, tile row 8, + 12) */`:

```
// ---- The candidate list, drawn by the ROM in both gear substates ----
// C2/A569 writes the 8 rows into the BG1 buffer at `$7E:4FC6 + row*0x80` and neither substate rewrites them; what
// moves is the window. $7E:4FC6 is BG1 map row 7 col 3 ($7E:4E00 -> VRAM word $6800, descriptor $C2:FC1B) = x24, and
// the list's box climbs 32 px when substate 3 opens (the $FF:BEA4 block copy and the $0D93 scrollbar-Y delta):
//     substate 2 (gear select)   rows at y = 108 + row*12
//     substate 3 (candidate list) rows at y =  76 + row*12
// Row pitch 12 = the nav graph's list cells 4..11 ($7E:9380: y 75,87,...,159), where the hand sits in substate 3.
```

Above `void CtMenuRenderEquip(const CtMenuHost* h, uint8_t* fb, int charId, int slot, int stage,`:

```
// `stage` = where the panel's build stands. 0: the gear select (substate 2). 1: C2/A321's frame, the last of the entry
// slide -- the left column built (BE6D's copies, uploaded by FBE3/FBFF), the right detail still the member select's
// (all four rows bright), no hand (the loop's INC $0D9B still holds it) and no list yet. 2: the next frame, C2/9C5E-9C67
// -- the list drawn (C2/A569, FC1B) and the hand on cell 0 of the nav graph BE6D loaded; the rows dim on the frame
// after, when substate 2's C2/A3E2 first runs.
```

Above `if (stage == 0) mEquipCandRows(h, fb, cand, cnt, n, -1, 0, CT_MENU_EQ_LIST_RISE, 0);`:

```
// C2/9C61 builds (C2/8953) and draws (C2/A569) the candidate list while the cursor is still on the gear rows (nav
// cells 0..3), so no hand here. The list is BG3, which shows on lines 73-200 only through HDMA channel 3 (the TM
// table at $9180: 72 lines TM 13, then TM 17); C2/9ECD turns it on every frame of the gear select (`LDA #4D / STA
// $0D13`, C2/9EE6), while C2/A321's build left $0D13 = C5. So on C2/9C5E's frame (stage 2) the rows are in VRAM but
// their layer is off; they show with the dims, from C2/9ECD's first frame.
```

Above `static uint8_t mSlideTxt[MH * MW * 3];                  // the BG1 layer the slides move and cut per line (bel`:

```
// The list box's climb, substate 2 -> 3 (C2/A41A -> C2/A4AF). On A over a gear row the ROM clears the list rows and
// runs one pass per frame (C2/A518 then `JSR C2/821E` while `$96A3 < 0x20`): each adds 4 to the two offset-per-tile
// tables it laid (`$5CC2` = the left column's 11 columns from $60FF, `$5D42` = 27 columns from $402F) and to `$96A3`,
// and takes 4 off the band's line `$96A0` (0x70). Eight passes of 4 px: the [slot label][list] column climbs 32 px in
// under the picked member's box (which stays on top: what passes y64 is hidden), and the description bar climbs behind
// it from the window's bottom; then C2/A463 draws the list (C2/A569) with the hand. The right-hand detail does not
// move. `s` = the pass count * 4 (4..28); the background is the gear panel's chrome.
```

Above `#define CT_MENU_EQ_LIST_BAND0 72       /* the list's first band line (the channel-6 table: 72 lines at 1F0 fir`:

```
// The candidate list with the cursor in it (substate 3): the same rows risen 32 px, the hand on the highlighted row,
// and the bottom bar with its line (C2/A44A -> C2/F2F3). The right-hand detail is clipped to the shortened right box:
// the ROM leaves "EXP"/"NEXT" in the BG1 buffer and the window masks them.
// The one-row slide (C2/EB9B + C2/EB1F, the list's own copy of the channel-6 BG3-V table): the list is a BG3 buffer of
// 16 px slots -- the eight rows at slots 0-7, the incoming row at slot 8 ($53C6) -- shown 12 lines of each slot per
// 12-line band (V + 4 a band). C2/EB9B copies the bands with one more below (V + 4) and one above (mapped to slot 8
// too), and each step C2/EB1F rebuilds the live table with every V + $0DAB and the first band $0DAB lines shorter, so
// the rows, the incoming one included, move $0DAB px as one strip, cut to the list's lines 72-167.
```

Above `static void mSlideTxtClear(void) {                      // (1,2,3) cannot be a PPU colour: (v<<3)|(v>>2) is 0 `:

```
// ---- C2/A71E + C2/A7B7: the gear panel's entry slide (disasm/notes/menu2_shell_exit.md, "The gear panel's entry
// slide") ----
// C2/A71E builds the gear panel's left column off-screen and uploads it; BG mode 2's offset-per-tile brings it in:
// each of 24 steps C2/A7B7 adds 6 to $5CC2 (row 59, the new column) and $0DAB to $5D42 (row 61, the party column) and
// rewrites the channel-6 BG3-V table, so the new column rises 6 px a frame over the TIME box and the lower panels;
// after $0D25 = (3 - $0412) * 8 steps the party column scrolls up with it. The cursor is off for the whole loop.
// `k` = the steps done (1..23), `selSlot` = $0412, `dimSlot` = the member C2/9E76 last left bright. The caller lays the
// member select's chrome (CtMenuChrome screen 1).
// mSlideTxt: a BG1 layer drawn apart, so it can be moved and cut per line (declared above CtMenuRenderEquipListRise).
```

Above `void CtMenuRenderEquipMemberSlide(const CtMenuHost* h, uint8_t* fb, int oldScroll, int dir, int o, int dimRow,`:

```
// C2/9DAF: C2/A216 writes the incoming member's panel into the off-screen slot, C2/9EB0 tones its box dim (Y = 100C),
// the column is block-copied (C2/EF05, BG1 and BG2) so that it and the new box form one strip, and each of twelve steps
// adds $0D22 (+-4) to the column's offset-per-tile V ($5D42, row 61: screen columns 2-13) and yields: the column slides
// 4 px a frame, rigid, cut to lines 16-159 (the TIME box below is row 63's, still). The dim, $0412 / $71, the blip and
// the right-hand detail (C2/A22F) wait for the twelfth step.
```

Above `void CtMenuRenderEquipExit(const CtMenuHost* h, uint8_t* fb, int charId, int slot, int selSlot, int j) {`:

```
// ---- C2/A85C: the way back, the entry slide's machine run the other way (disasm/notes/menu2_shell_exit.md, "The gear
// panel's way back") ----
// B (or Left) on the gear select yields at once; the next frame builds in the buffers only; the frame after is the setup
// ($5CC2 = 0x60FF, $5D42 = 0x6000 | (48 * $0412 - 1), C2/9E76's tone, the hand suppressed). Then 24 steps (C2/A970):
// $5CC2 -= 6, $5D42 -= $0DAB (6 for $0D25 = 8 * $0412 steps, 0 for the lead), and the channel-6 table rewritten with
// $22 = 0x30 + 6 per step: the gear column sinks 6 px a frame, cut at line 207, while the party column opens above it.
// The right side keeps the gear panel's detail.
// `j` = the steps done (0 = the setup frame .. 23; the 24th is also C2/A2CD's rebuild, drawn as the member select).
```

Above `int CtMenuFormEntryCell(const uint8_t* mem, const uint8_t* glb) {`:

```
// ---------------------------------------------------- Screen 5 = Form / party exchange (C2/C621)
// The three active-party panels and the exchange picker. `cursor` = the slot the hand rests on ($0054); `picked` = the
// first-picked slot (-1 = none). See CtMenuRenderForm in menu.h and CtMenuFormSwap.
// C2/C649, where the Form picker's cursor starts:
//     2C649  LDA $0F02,X / AND #C0 / BNE ->loop / STX $54
// over C2/CD2B's compacted panel array: skip every cell that is locked (0x40) or empty (0x80). With Crono locked by
// $7F01DF the screen opens with the hand on cell 1 (cursor OAM $0770 = (0x38, 0x53) = nav record 1).
```

Above `// C2/CD2B: '$0F02..$0F0A = 80', 'STZ $0F0B'; the actives compacted from $0F02 ('slot | 40' when $7F01DF & FF/`:

```
// ---------------------------------------------------- Screen 7 = the exchange with reserves (C2/C7A6)
// Menu mode 5 (C2/808F[5] = $07), opened by the field's Y button at storyline >= 0x49 (C0/1985 -> C0/19CE) and by the
// script op `C8 00` (C0/0D04 -> C0/19C7), both with $71 = 0. It is the Form screen's machinery (C2/C6B9, C2/C805,
// C2/C70C are shared) run with $0D36 = $71 = 0, so C2/CD2B scans the reserves and the graph is the two-column one.
// These run on the menu's WRAM, as the ROM does (disasm/notes/menu2_form_screen.md 2.3-2.11).
```

Above `void CtMenuExchWaveInit(uint8_t* m, const uint8_t* rom, long romLen) {`:

```
// The exchange's BG3 wave. C2/C7AC's C2/CE86 (at P) runs `JSL FF/F677` and queues two VRAM DMAs through C2/8385
// (C2/CE96: $7E:B000 -> VRAM $7000, $600 bytes, BG3's characters; $FF:FC14: $7E:4E00 -> VRAM $6800, $1000 bytes, BG3's
// map); its C2/CE9D sets BG3SC = $68, clears $0F10-$0F11, copies $FF:D57A (12 bytes) to $0F12 and spawns the task
// C2/CECE: `$0D13 |= 10`, two frames, `JSL FF/F716`, again. BG3 scrolls at VOFS $0D0E, HOFS by HDMA through an indirect
// table at $9200 -- fourteen `90 40 92` (16 lines each, repeat) -- so line y reads the word at $9240 + 2 * (y & 15).
// FF/F716 runs at P and then every second frame through the close's fade and `$2141` wait, none from the `11` post's
// JSLs on (disasm/notes/menu2_form_screen.md 2.11).
// FF/F677: C3/0002 decompresses $FF:E8DC to $7E:B000; `$0D0E = 01FF`; the map at $7E:4E00: six rows of 32, each 16
// words from $FF:F6F2[k] counting up and the same 16 again (`MVN` of the row's first $20 bytes), then `MVN` $4E00 ->
// $4F80, $680 bytes -- a forward copy over itself, so the six rows repeat to the map's end; $FF:F706 (16 bytes) to
// $94B0 (CGRAM 24-31, BG3's palettes 6 and 7) and $FF:F6FE (8 bytes) to $9100.
```

Above `#define MEXCH_FIG_SPR 0x4F`:

```
// The prompt's text (C2/C9E5, substate 0 at S0: C2/CA6D-CAD5). The string -- 4, "Who'll you" 05 "replace?", or 5 when
// `$0D7C` (16-bit) is set, "Can't" 05 "do that." -- from the table $FF:CF3B, drawn by C2/F905 into the 4bpp strip
// $7E:5E00: `$0214 = 81`, `$0210-$0212 = $0DC5 / 7E`, JSL C2/57DF, then JSL C2/5823 with `$0213 = 20` again while it
// stops on the line break `05` (`$0215`), each time 4 added to `$0211` (the next line $400 bytes on, C2/F923-F93F).
// C2/FBB4 lays each line's tiles in BG1's map buffer ($7E:2E00 = VRAM $5800): at (6, 21) eight from $0100 over eight
// from $0110, at (6, 23) from $0121 / $0131 (`AND #33EF`, the lower row `ORA #10`) -- the strip's tiles, VRAM $1000 on
// (C2/CAD9's DMA).
// The prompt's figure (C2/C9E5: C2/CA9E-CAB7 with D = $19C0, block 7): C2/F422 with `$00 = 48`, `$01 = 01` -- the
// type-1 table's record 0x48 (C2/F55C[1] = $E4:F023, 5 bytes a record: the $E4:F000 header index 7 + 48 = 0x4F) --
// `$0E-$0F = CA 20` (y 202, x 32), `$1A = 20` (attr: priority 2, palette 0). C2/F871 places each 16 x 16 unit at
// (x + dx, y + dy) of the assembly's offsets ($19E2.. = 15 D6 / F8 E4 / F8 D4 / F8 F4), the frame the block's +3 names
// (0); the tiles go up at P (the task C2/F657).
```

Above `static int mExchWaveNext;`:

```
// The table the picture reads. A frame shows what its NMI uploaded -- the OAM, BG3's VOFS ($0D0E), INIDISP, the colour
// math's double-buffered tables: the main thread's work of the frame before -- but the HDMA reads $9240 while the frame
// is drawn, after this frame's main thread (the rule's CPU runs before line 0) has stepped the task. So the port's
// picture of a frame takes BG3's HOFS from the step the next frame makes when one is due (CtMenuExchWaveNext, from
// field.c's schedule of the task).
```

Above `int CtMenuExchMove(uint8_t* m, int dir) {`:

```
// C2/E9E2 + C2/C805, one call per input frame: `dir` is the pad latch's auto-repeat byte $F5 (bit 0 R, 1 L, 2 D, 3 U).
// E9E2: $81 = $54; the first set bit picks the neighbour (R, L, D, U in that order: 2E9F4's LSR loop); a neighbour with
// bit 7 sets $5A bit 7 (scroll) and lands on its low bits. C805: the reserve scroll C2/C85B (only with five reserves or
// more), then the validity loop -- C2/C819: `$0F0B | $0F0C` both 0 -> $54 = 0 and the entry is 40; else the entry under
// the cursor ($0F02 + $54, + the scroll $80 on the reserve column) re-drives (C2/C9AE) while it is locked or empty --
// and finally $0F0D = the entry, $7F = $54, $56 = 1 on the reserve column. Returns 1 when the cursor moved ($81 != $54:
// the blip C2/EAC2 of C2/C7EA / C2/C6C6).
```

Above `void CtMenuRenderExchange(const CtMenuHost* h, uint8_t* fb, int pickBlink) {`:

```
// Screen $07's picture, from the menu's WRAM:
//   BG2  the captured chrome (ctMenuChromeExchTM: the two columns and the prompt box), the window ramp of list 0 (one
//        192-line ramp from line 17, 12 lines a step, as the status screen's), and C2/CC4F's dim re-applied over the
//        three active panels' rows (2 + 6r .. 7 + 6r, tile columns 2-15; C2/CC4F walks $0F02..$0F04 only, so the
//        reserve column never dims);
//   BG1  each panel at C2/C784's (column, row): column 3 for the actives, 0x13 for the reserves, row (index & 7) * 6 + 2,
//        the Form's rows. A first pick's C2/C688-C6A5 does not blank the reserve panel: C2/EF05 is a rectangle copy
//        (`MVN` row by row from the panel at (0x13, row) to (2, 0x20), off screen), and the panel stays;
//   OBJ  the members at C2/CDE3's places, C2/CE6E[$02]: the actives from index 0 (x 116, feet 56 + 48r), the reserves
//        from 6 (x 140) for the window's four rows from the scroll $80; the hand at the graph's cell $54 ($7E:9380), and
//        the picked cell's second hand ($0D9C, +2 / -1) on the blink's visible half, as on the Form screen;
//   BG3  the wave (CtMenuExchWaveInit / Tick); BG1 the prompt's text (CtMenuExchPrompt); OBJ the prompt's figure (block
//        7, CtMenuExchFigure). tools/menu_exchange_pic_cmp.py compares the picture with the oracle's.
```

Above `if (m[0x0F00] != 0xFF && pickBlink) {`:

```
// The hand: the graph's (x, y), its attribute $58-$59 with bit 6 (H flip) set when C2/C805 left $56 != 0 -- the
// reserve column (C2/E964-E977 `LDA $56 / BEQ / LDA #40 / TSB $0773`): it points left there. The picked cell's second
// hand takes the word the first had at the pick (C2/8A31 `LDA $0772 / STA $0DA1`, C2/8A8B `LDX $0DA1 / STX $0776`):
// flipped when the pick was on the reserve column.
// The second hand is the OAM entry after the cursor's ($0774 behind $0770), so where the two overlap -- the cursor
// still on the picked cell -- the cursor's is in front: the second is drawn first here, as on the Form and Item
// screens. MEASURED on the rule's cartridge, playthrough leg 130 (Lucca picked, f11634): on the blink's visible half
// (`$0DA0` bit 0 clear, C2/8A45 `JSR C2/8B6E / BCS`) the cursor's hand shows whole over the second; the port drew the
// second on top (70 px a picture, four frames in eight, f11641-f11668).
```

Above `{ uint8_t local[9]; const uint8_t* pan = panel9;`:

```
// The entered-Form BG1 tilemap equals the ribbon's opt-4 hover, and the BG2 map differs only in rows 12-17 x cols
// 8-23, where the ribbon icon box was: the Form frame is the opt-4 frame minus the box.
// The panel text starts at x = 72 (tile col 9) on every panel (inset 56); the hand (x 56..71, the $7E:9380 nav
// column) sits left of it.
// The dim is per panel: C2/CC4F loops $0F02,X for X = 0..2 and acts only where `AND #00C0` is non-zero, locked
// (bit 6) or empty (bit 7). The panel array is compacted (C2/CD2B), so row r shows roster slot panel9[r] & 0x3F.
```

Above `// FF/F863 + FF/F876 + C2/B979: the menu's tech bitfield $7E:7F00[37], built at the open from the persistent $`:

```
// ---------------------------------------------------------- Screen 3 = Tech (menu2_tech_screen.md)
// One list machine over a 37-entry tech-group space. C2/BD40 is a 38-byte cumulative id boundary: groups 0-6 = the
// seven characters' 8 single techs (ids $01..$38), 7-21 = the fifteen character pairs with 3 double techs each
// ($39..$65), 22-36 = the fifteen triples with 1 each ($66..$74). The tabs "1 2 3" are Single/Double/Triple, and
// C2/BD65 is the (firstGroup, count) window each one selects. Names come from $CC/15C4, single costs from $CC/253B.
```

Above `mDim = dim[k] ? 2 : (h->mem && h->mem[0x0071] < h->mem[0x0073]                     // 2BDCF BIT $78 / BMI`:

```
// C2/BDB2 picks the row's text attribute from the per-tech flag byte $7E7700 + techId and hands it to the C2/EF65
// blitter in DP $7E:
//     2BDC0 LDX #0C / LDA $7700,Y / BIT #40 / BNE ->store      ; bit6 = the next-to-learn tech
//     2BDC9 LDX #00 / BIT #80 / BEQ ->store                    ; bit7 = usable outside battle
//     2BDCF BIT $78 / BMI ->store / LDX #08
// 0x0C / 0x08 / 0x00 are BG tilemap palette bits (attr bits 2-3), three brightnesses. Bit 6 is set by FF/F8AE (`LDA
// $7701,X / AND #1E / ORA #40`) on the tech CtMenuTechBits computes as the preview (FF/F876), so `dim[k]` is that
// gate; it draws in drawGlyphDim2's tones. Attr 0x08: the nine techs FF/F830-F84B marks usable outside battle (ids
// 09 0C 0F 1A 1D 21 24 27 29) draw the third, bright way while DP $78 bit 7 is clear ($78 = FF only for a reserve
// caster, which the X menu's three-member column never loads).
```

Above `if (!fresh && barN > 0 && barId >= 0 && barId < (int)(sizeof ctTechDesc / sizeof ctTechDesc[0])) {`:

```
// The description bar (C2/BE16 / C2/BE33): the highlighted tech's string, text top y180; 0x76..0x78 are the tab
// names, which the bar shows with no row highlighted. Both paths render through the VWF, staging the run into the
// buffer at $7E:5340 and calling C2/FA49 -> JSL C2:0003:
//     C2/BE33 (description): LDX #5344 / STX $0DC5 ; LDA #01 / STA $0DC9 ; LDA $0F4C
//     C2/BE16 (tab name):    LDX #5356 / STX $0DC5 ; LDA #0A / STA $0DC9 ; LDA $0418 / ADC #76
// $0DC5 is a byte offset into that buffer, two bytes per 8 px cell, and C2/FA81 starts the pen at $0DD2 = 8, so the
// ink lands at x = ($0DC5 - ($0DC5 & FFC0)) * 4 + 8: the description at 24, the tab name at 96 (menu_phase2.md,
// menu2_tech_screen.md). `barId` = $0D77 (a tech id from C2/BE33 at x 24, one character a step, or $76 + tab from
// C2/BE16 at x 96, ten a step: $0DC9), `barN` = the characters typed so far.
```

Above `void CtMenuRenderTechTarget(const CtMenuHost* h, uint8_t* fb, int charId, int tab, int row, int tgt,`:

```
// The tech target overlay (substate 4, C2/B48E), as C2/BE79 builds it: the caster's panel on the left (C2/BA2F at
// $2ECA, his "MP Used", his sprite in block 7 at C2/BAFC's (0x1C, 0x38)), and in the list's window the whole party --
// C2/BEDC: C2/A1EF's panel at $3662 + 0x100 k (name/LV, HP, MP: text rows 64/72/80 + 32 k), the member's sprite at
// C2:BF2F[k] (feet 58/78/98, centre E4). The hand is nav cell 8 + tgt of $FF:B7A5 ((120, 71 + 32 tgt)); the list rows
// are not drawn. `shown` = the HP/MP C2/BEDC last drew (the redraw after a cast is C2/BE79's, not the heal's frame);
// `casterMp` likewise the caster panel's MP. `castPose` >= 0 = block 7's fixed frame ($19D1 = 90, $19E1 =
// C2:B519[charId]); the popup = C2/9016's number at each member's anchor ($0F57 = the block's $180E = C2:BF2F[k])
// minus FF/CEBA[popCurve].
```

Above `#define ROM_CFG_CELLRAM  0x02C4F9u   /* C2/C4F9, per-cell offset into the unpacked config bytes (12) */`:

```
// ---------------------------------------------------------- Screen 4 = Config (menu2_config_toggles.md)
// C2/BF35 draws a grid of icon toggles and a bottom bar with the highlighted setting's name and value, computed by
// C2/C4BC:
//   name string    = masterTable[cursor]                       (the first 12 entries are the names)
//   value string   = masterTable[ $0D86[cellRam[cursor]] + cellBase[cursor] ]   (-> $0DCF)
// masterTable = the 16-bit LE pointer table at FF/D3FE (bank-FF pointers into FF/D462+), cellRam = C2/C4F9 (per-cell
// offset into the $0D86 config bytes), cellBase = C2/C505 (per-cell value-string base). The port draws the settings
// as a text list rather than the ROM's icon grid.
```

Above `void CtMenuConfigUnpack(uint8_t* mem) {                 // C2/92F4, from the menu open C2/8133`:

```
// ---- Config (screen 4), the toggle machine (disasm/notes/menu2_config_toggles.md) ----
// A 21-cell cursor machine over 12 settings packed into three saved bytes. Every frame substate 1 (C2/BF45) runs the
// cursor mover C2/E9E2, decodes A/B (C2/E984), and calls C2/BFD4: `LDA $54 / STA $0417 / ASL A / TAX / JSR
// ($BFFF,X)`, a 12-entry jump table, one routine per cell 0-11. Nine cells are `INC A / AND #01` two-state toggles;
// $0D8B/$0D8C/$0D90 are 8-step wrapping cycles driven by Left/Right through the shared C2/C164 (`AND #07`); $0D8A is
// a 3-option row reached through a sub-cursor (substate 3); $0D87 opens the Control-Pad button editor (substate 2).
```

Above `void CtMenuRenderScrollbar(const CtMenuHost* h, uint8_t* fb) {`:

```
// C2/8BB8: the scrollbar task (slot 4) draws two OBJ sprites, the up and the down triangle (tile 22, attr 30 and B0 =
// V-flipped), both at X = $0D92, the up one at Y = $0D93 + hi($0D95 x $0D98) + lo($0D95 x $0D99) (8-bit adds, the
// carry kept) and the down one 8 below; only in the blink's on phase ($0D97 bit 0, stepped by the task), with $0D9A
// clear and a range ($0D94 != 0); no up arrow at scroll 0, no down arrow once $0D95 >= $0D94. Each screen seeds the
// bytes (C2/ADD0, C2/A45D, C2/A41A, C2/BA4F, C2/BB50 through C2/EA81); the caller draws this while the task lives.
```

Above `static const uint8_t ctMenuVwfYellow[4][3] = { {0,0,0}, {33,33,0}, {140,74,0}, {255,255,0} };`:

```
// Config (opt3): the two-panel layout. Left = a 2-col x 5-row grid of 16x16 setting icons, each with a checkbox; right =
// a value panel (number strips with the current step bright, Fast/Slow, Off/1/2, and the Control-Pad button map). The
// 12 settings' names and values come from CtMenuConfigItem.
// The bottom bar's two runs: C2/C4BC stages the cell into $0DCE and the value index into $0DCF and calls C2/F943,
// which renders the name through the VWF (`JSL C2:0003`) and places the value on a tile boundary past it:
//     2F9ED  LDA $0DD2 / AND #F8 / LSR A / LSR A / INC A / INC A / STA $0DC1
// i.e. the pen the name left, rounded down to a tile, plus two tiles (menu_phase2.md). The name is the plain menu
// ramp (ctLoaderVwfTone) and the value yellow (drawMenuGlyphYellow's ramp: body 255,255,0 / shadow 33,33,0 / mid
// 140,74,0).
```

Above `static const unsigned CT_SAVE_SLOT_BASE[CT_MENU_SAVE_SLOTS] = { 0x0000u, 0x0A00u, 0x1400u };`:

```
// -------------------------------------------------------------- Screen 6 = Save (disasm/notes/save_write.md)
// The validity test is FF/F9C4 and the summary reader C2/D19F, both with DB = $30 (PEA $3030/PLB/PLB at FF/F9C9), the
// 8 KB SRAM at $30:6000-7FFF (bank $30 wraps every 0x2000, so $30:7FF8 is image offset 0x1FF8).
//   Validity: X = (slot & 3)*2; signature word $30:7FF8,X == 0xE41B (FF/F9D8) and checksum word $30:7FF0,X == FF/FBE7's
//     sum. $00 := 0x0000 valid / 0x8080 bad signature / 0x4040 bad checksum; C2/D171 `LDA $00 / BEQ ->D17F` reads the
//     summary on 0 (sets $0D49,X, C2/D19F), else draws the no-data marker (LDA #1A / STA $020C / JSR C2/D296).
//   Summary (C2/D19F, slot base $7B): party $+0x0580 (bit 7 = empty member); level at +0x0200+id*0x50+0x12 (C2/D1D3
//     `LDA #$0200 / ADC $7B / ADC $4216`, C2/D1DD `LDA $300012,X`); leader name +0x05B0+id*6 (C2/D1F4); the save
//     number +0x059C (C2/D21B, capped at 0x3E7); location +0x05F3 & 0x1FF (C2/D22C); play time +0x05E0 (C2/D23F). Not
//     modelled in CtMenuSaveSummary: the words +0x059E (C2/D247) and +0x0793 (C2/D24E) the ROM also copies.
// The slot bases are a ROM table: FF/FBD3 `LDA $79 / AND #0003 / ASL A / TAX / LDA $FFFBE1,X / STA $7B / RTS`, and
// $FF:FBE1 = `00 60 00 6A 00 74` = $30:6000 / $6A00 / $7400, a stride of $0A00 (the span FF/FBE7's LDY #$09FE sums).
```

Above `static const struct { unsigned short addr; unsigned char bank; unsigned short len; }`:

```
// The pack: the record table at $FF:FA7B, 8 x {srcAddr:2, srcBank:1, len:2}, raw bytes
//   00 24 7E B0 05 | 23 2C 7E 33 00 | 00 04 7E 10 00 | 00 01 00 10 00 |
//   00 00 7F 00 02 | 7E 02 00 02 00 | 90 02 00 11 00 | 7C 2C 7E 1E 00
// copied into $7E:9890 by FF/FA1A and walked five bytes at a time (FF/FA4B `ADC #0005`, FF/FA4F `CMP #0028` = 8
// records). Each record patches the source bank into a `MVN $30,$xx / RTL` trampoline the routine builds at $7E:9690
// (FF/FA0E `LDA #3054` / FF/FA14 `LDA #6B7E`) and MVNs len bytes to the slot, Y running on consecutively, so record k
// lands at base + the sum of the preceding lengths. Bank $00's low addresses are the $7E mirror: every source is WRAM.
```

Above `static unsigned ctSaveChecksum(const unsigned char* slot) {`:

```
// FF/FBE7:
//     PHP / PHB / REP #30 / PEA $3030 / PLB / PLB      ; DB = $30
//     LDA $7B / STA $00                                 ; the slot base
//     LDY #09FE / LDA #0000
//     CLC                                               ; once, outside the loop
//     ADC ($00),Y / DEY / DEY / BPL -> the ADC          ; so the carry propagates between words
// Note: the CLC is outside the loop and the walk goes downward, from $09FE to 0, with the carry kept.
```

Above `int CtMenuSaveSlotValid(const unsigned char* sram, long sramLen, int slot) {`:

```
// ---- FF/F9C4, the slot validity gate ----
//   PHX/PHB/PHP / REP #30 / PEA $3030 / PLB / PLB      ; DB = $30 (the SRAM window)
//   JSR FF/FBD3                                        ; $7B = the slot base
//   LDA $79 / AND #0003 / ASL A / TAX
//   LDA $7FF8,X / CMP #E41B / BNE -> A = $8080         ; bad signature
//   JSR FF/FBE7 / CMP $7FF0,X / BNE -> A = $4040       ; bad checksum
//   -> A = $0000                                       ; used
// This is the full gate, signature and checksum; CtMenuSaveSlot (the summary view) stops at the signature. The 8 KB
// cart mirrors bank $30 every 0x2000, so $7FF8/$7FF0 land at 0x1FF8/0x1FF0.
```

Above `int CtMenuSaveLoad(const unsigned char* sram, long sramLen, int slot, unsigned char* wram) {`:

```
// ---- FF/FAA3, the load, the inverse of FF/F9FB ----
// It walks the same table: FF/FAB2 copies $FF:FA7B (8 x {addr:2, bank:1, len:2}) to $7E:9890, FF/FABE `JSR FF/FBD3`
// puts the slot base in A and `TAX` makes it the MVN source index, and the trampoline it builds at $7E:9690 is `LDA
// #3054 / STA $9690` + `LDA #6B30 / STA $9692` = `54 30 30 6B` = `MVN $30,$30 / RTL`. Per record FF/FAC6 `LDA
// $9892,Y / STA $9691` patches only the destination bank, so the source bank stays $30 = SRAM; Y = the record's
// destination address (FF/FACE), A = len-1 (FF/FAD3 `DEC A`). X runs on across the records as in the writer, so record
// k reads from base + the sum of the preceding lengths. The cursor advances by 5 to 0x28 (FF/FAE2/FAE6) = 8 records.
// Note: FF/FAA3 does not validate (FF/F9C4 is the caller's: the load screen lets the cursor rest only on an occupied
// row, C2/E743, before its `JSL FF/FAA3` at C2/E657), and it does not reboot (C2/E694's tail `JMP C2/8320` ends `JML
// $C0:0000`, the field engine's re-entry, which re-reads the $0100 this load overwrote).
```

Above `wram[0x9690] = 0x54; wram[0x9692] = 0x30; wram[0x9693] = 0x6B;`:

```
// The scratch it leaves (its one caller, C2/E657, runs with D = 0): D1/E7A1's `MVN $7E,$7E` copies $0000-$002A to
// $CC65 in the next fight, so the $00 this load leaves reaches the battle.
//   FF/FAA6-FAB0  $9690 = 54 30 / $9692 = 30 6B         the `MVN $30,$dd / RTL` trampoline ($9691 patched per record)
//   FF/FAB2-FABB  MVN FF:FA7B -> $9890, $28 bytes      the 8-record table, five bytes each: addr, bank, len
//   FF/FBD3-FBDE  $7B = FF/FBE1[slot] = $6000 + base   the slot's base in the battery RAM's bank $30
//   FF/FAC6-FAD1  $9691 = the record's bank, $00 = its address -- the last record's stand
```

Above `static const unsigned char CT_WIPE_FCA6[12] = { 0x84,0xA0,0x01,0x80,0x08,0x40,0x08,0x02,0x04,0x10,0x20,0x40 };`:

```
// ---- C2/95BB, the light wipe (flags + clock + the $2990 config block) ----
// Run by both boot-scan arms:
//   $7F:0000-01FF = 0                         (the story flags; 95BF-95CF)
//   $7E:0400-04FF = 0                         (the play-clock page; 95D3-95DF)
//   $7E:2990-29AF = 0                         (95E2-95EE)
//   $7E:2990 += 12 bytes from $C2:FCA6        (95F1-95FA) = 84 A0 01 80 08 40 08 02 04 10 20 40
//   $7E:0408 +=  9 bytes from $C2:FCA9        (95FD-9606) = 80 08 40 08 02 04 10 20 40
// $2990 = 0x84 has bit 6 clear until the Battle-Mode screen sets it.
```

Above `void CtMenuNewGameWipe(unsigned char* wram, const unsigned char* charBase, long charBaseLen) {`:

```
// ---- C2/956E, the full new-game wipe ----
//   JSR C2/95BB                                       (the light wipe above)
//   $7E:2400-25FF = 0                                 (9574-9580)
//   $7E:2600     += 0x280 bytes from $CC:0000         (9583-958C) -- the char-sheet template
//   $7E:2C53/2C54 = 0                                 (958F-9592) -- gold
//   $7E:2980-2988 = 0x80, $7E:29AF = 0x80             (9595-95A7)
//   $7E:2C7C-2C99 = 0                                 (95AA-95B6)
// `charBase` is the caller's baked $CC:0000 image (field.c's ctCharBase); NULL leaves $2600 alone, for a host that
// seeds the sheets itself.
```

Above `int CtMenuSaveBootScan(const unsigned char* sram, long sramLen,`:

```
// ---- C2/8D6A, the boot SRAM scan, leaf 9 of the $C2 gate ----
// Run right after the sound driver is up: `C0/0057 LDA #09 / JSL $C2:8004`; leaf 9 of the table at $C2:8C5B:
//   STZ $79 ; loop: JSL FF/F9C4 / ORA #00 / BEQ -> 8D85 ; INC $79 / CMP #03 / BCC loop
//   all three invalid:  JSR C2/956E ; A = 0x00
//   at least one valid: JSR C2/95BB ; A = 0x02
//   STA $7F0061
// So $7F0061 is the cart's verdict: 0 = blank cart, 2 = at least one valid save (1, written later by C2/804B /
// C2/E662, means a new game was started). Scene 0's boot script branches on it, and it decides whether the mode-0
// shell draws the load screen or goes straight into a new game.
```

Above `int CtMenuWindowOp04(const uint8_t* rom, long romLen, const uint8_t* a, int d8C,`:

```
// The Save screen's overwrite prompt (screen 6 sub-state 2; disasm/notes/menu2_save_rest.md). The display-list
// interpreter C2/ED31 runs $FF:C16F to open it (back up the 28x12-tile BG2 chrome region, draw an 8x10-tile window at
// tile (22,2) = px (176,16), re-arm three HDMA channels) and $FF:C191 to close it. The text is written into the BG1
// buffer when the slot list is built (C2/D0E5 -> $FF:C138) and kept invisible by a per-line $212C HDMA that holds BG1
// off for lines 0..128; the prompt frame stops running that channel. $FF:C787 is five lines:
//     0A 20 "Erase" 01 "old" 01 "save?" 01 FF FF "Yes" 01 FF FF "No" 0A 00
// (01 breaks the line; the answers are indented), inked at "Erase" (188, 28), "old" (188, 40), "save?" (188, 52),
// "Yes" (200, 64), "No" (200, 80). The hand is on records 3 and 4 of the slot list's $7E:9380 graph, (184, 63) and
// (184, 79) (`B8 3F 04 04 03 03` / `B8 4F 03 03 04 04`). The window is C2/ED31's op 04 from $FF:C16F
// (mRomWindowCells), in the window colour's tiles and out of the colour math under its own W2.
// `sel` is $54: 3 = Yes, 4 = No, anything else = the prompt is not up.
// A menu window as C2/ED31's op 04 lays it (C2/EDAA = C2/EDB0 + C2/EE7F), into a BG map of CT_MENU_CHROME_TMW cells a
// row. `a` = the op's six bytes: C2/EDD3 turns the first into the tile base `$0D47` -- bit 7 set: ((a << 2) & FF) * 5
// with the ASLs' carry (0x8B -> 0xDC: the window colour's own tiles 0x3DC-0x3EF), clear: `$0D8C` & 7 times 20 (a Save
// slot's colour set) -- and the second is its high byte `$0D48`; then x, y, w, h in cells. C2/EDF6's frame: the top
// row t, (t+1, t+2) repeated, t | 3; the sides t' / t'+1 with t' ^= 3 each row (from (t | 3) + 1); the bottom row like
// the top from (t' | 3) + 1. C2/EE7F's fill: C2:EEF5[4 (r & 3) + (c & 3)] + the base's low byte, the pattern of four
// rows repeated (C2/EF2B's MVN).
// The op's cells, each handed to put(ctx, column, row, word) -- the column and row counted from the window's corner
// (x, y), the op's own bytes 2 and 3 -- in the order C2/EDF6 and C2/EE7F write them. Returns 0 when it writes nothing.
// (field.c's model of the menu's tilemap buffers runs it on $7E:3E00.., C2/ED31's own target.)
```

Above `static void svVwf(const CtMenuHost* h, uint8_t* fb, const char* s, int x0, int y) {`:

```
// The Save screen's VWF fields. `C2/D296` (slot rows) and `C2/D3AD` (the era caption) render through the ROM's
// variable-width font: C2/F90C -> the C2/5DC4 glyph emitter, whose per-glyph advance is the byte at C2/60E6 + (code -
// 0xA0):
//     25E21 SEC / LDA $35 / SBC #A0 / TAX / 25E27 CLC / LDA $C260E6,X / ADC $34 / STA $34
// over the 24-byte 12 px glyphs at C2/2060 + code*24 (CT_ASSET_FONT carries the same table). The strings from
// CtMenuLoaderChapter / CtMenuLoaderEra are the ROM's pre-padded ones, and the padding is the centring, so they are
// drawn left-aligned at the field (spaces advance 4 px).
```

Above `if (h->sramPanel && panelSlot >= 0) {       // the panel C2/D32C last drew: after a save it is a frame behind `:

```
// The two bottom panels: the fields the boot Load screen renders (CtMenuRenderLoader), from the same save-file
// offsets and x, nine pixels higher:
//            era      TIME     gold     Save #   party row 0/1/2
//   Load     149      169      185      201      145 / 169 / 193
//   Save     140      160      176      192      136 / 160 / 184
// The era caption is C2/D3AD: $98C2 = savefile+0x05F3 & 0x1FF -> the FF/D296 nibble table -> FF/D396[era]
// (CtMenuLoaderEra), pre-padded for the x[32,104) field.
```

Above `// C2/E7C3's occupancy scan, as the four bytes the ROM keeps at $0D49..$0D4C. Returns the number of occupied s`:

```
// ---- The load screen: menu mode 0, screen $0E (C2/E60B, builder C2/E7C3; disasm/notes/boot_loader.md) ----
//   rows            cursor $0054 = 0..2 the three slot buttons, 3 = "New Game". The buttons are BG2 tile rows 2-5 /
//                   6-9 / 10-13 (y16/48/80, 32 px each) and "New Game" is the BG3 text row above them; the two
//                   bottom windows are rows 16-25.
//   occupancy       $0D49+row: nonzero = the row may hold the cursor. Slots come from the FF/F9C4 gate (C2/D10D's
//                   per-slot scan); $0D4C, the New Game row, is 0xFF except on the New-Game+ path (C2/E67A `STZ
//                   $0D4C`). Not ported: the New-Game+ path.
//   cursor settle   C2/E743: while the row under $0054 is empty, step (DEX, or INX INX DEX = +1 when $005A bit 3
//                   says the press was Up) and AND #03, so the cursor skips empty slots.
//   default row     C2/E7CF: $79 = $30:7FE0, the last slot saved; if all three slots are empty ($0D49|$0D4A|$0D4B ==
//                   0) $79 = 3 = New Game. Then $0054 = $79.
//   chapter / era   the two ROM string tables baked in menu_loader.h (citations there).
```

Above `static const unsigned char CT_LOADER_NODE[4][6] = {`:

```
// ---- The screen's node graph ($7E:9380) ----
// C2/EA27 turns the row into the node offset (`AND #00FF / ASL / PHA / ASL / ADC $01,S / TAX` = row*6), so nodes are
// six bytes: +0 the hand's OAM X, +1 its OAM Y, then the four neighbours the direction dispatch reads (C2/EA36 `LDA
// $9382,Y` (+2), EA3B (+3), EA40 (+4), EA45 (+5)). C2/E9E5 picks the direction from the lowest set bit of $F5 (the
// new-press d-pad byte) -- Right 0x01 -> 0, Left 0x02 -> 1, Down 0x04 -> 2, Up 0x08 -> 3 -- and the jump table at
// $C2:EA1F (`45 EA 40 EA 3B EA 36 EA`) maps 0->+5, 1->+4, 2->+3, 3->+2. So +2 is Up and +3 is Down:
//   node0  slot 0     X 8  Y  53   Up 3  Dn 1  Lf 0  Rt 0
//   node1  slot 1     X 8  Y  85   Up 0  Dn 2  Lf 1  Rt 1
//   node2  slot 2     X 8  Y 117   Up 1  Dn 3  Lf 2  Rt 2
//   node3  New Game   X 8  Y  21   Up 2  Dn 0  Lf 3  Rt 3
//   (nodes 4/5 are the New-Game+ prompt pair, (184,87)/(184,103), not ported)
// A four-node vertical ring: New Game is the row above slot 0, and Up/Down wrap through it. Left/Right stay put.
```

Above `int CtMenuLoaderStep(const CtMenuHost* h, int row, int up) {`:

```
// C2/E743, the cursor settle: it runs after the graph move and walks off any empty row.
//     E746 LDX $54 / LDA $0D49,X / BNE -> done
//     E74D LDA $5A / AND #08 / BNE ->E755      ; the press was Up -> skip the INX INX
//     E753 INX / INX
//     E755 DEX / TXA / AND #03 / STA $54 / BRA ->E746
// So the step is -1 on Up and +1 otherwise; `up` is $5A bit 3, the byte C2/E9F2 latched from $F5.
```

Above `static uint8_t ldrSnap[MW * MH * 3];   /* the chrome as composed, so the text's halve can be told apart */`:

```
// ---- The per-line chrome composer (disasm/notes/boot_loader.md) ----
// The other menu screens replay their BG2 plane flat (tile row R at y = R*8). This screen drives BG2VOFS ($2110) per
// line in three bands, so the map line a scanline shows is `(y + vofs(y)) & 0x1FF` over the 32x64 map, and four bars
// come out of three button blocks:
//   band 1  y   0.. 39  vofs 0x00FF  -> the second screen's rows 1-4 = the "New Game" bar, y9..40
//   band 2  y  40..135  vofs 0x01E7  -> first-screen rows 2-5 / 6-9 / 10-13 = the three save slots
//                                       at y41..72 / y73..104 / y105..136
//   band 3  y 136..215  vofs 0x01F7  -> rows 16-25 = the two bottom windows, y137..216
// The colour math is the window-gradient law (C2/86DD: +8 at a window's top down to -7 at its bottom, 16 steps,
// normalised per window) over this screen's partition, not the X menu's ribbon list:
//   lines   0..  8   math=00                     no colour math
//   lines   9.. 40   fixed 8,7,6..0 then 1..7     one step every 2 lines   (the New Game row)
//   lines  41.. 72 / 73..104 / 105..136           the same ramp            (slots 0, 1, 2)
//   lines 137..216   the same ramp in 5-line steps                         (the two bottom windows)
// The non-cursor rows run `math=07 half=1` (the same gradient with the halve, BG1/BG3 also in the mask), the cursor's
// row and the bottom windows `math=02 half=0`. So the gradient is composed here and the halve applied over the whole
// band afterwards, where the text (BG1/BG3) picks it up too.
```

Above `void CtMenuRenderLoader(const CtMenuHost* h, uint8_t* fb, int cursor) {`:

```
// Draw the load screen. `cursor` 0..2 = a save slot, 3 = New Game.
// Every y below is a BG map row put through its layer's own band table; the text layers are scrolled too, by other
// amounts than BG2 ($210E BG1VOFS: 40 lines @ $FFFF then $01F7; $2112 BG3VOFS: 40 @ $01F1, 96 @ $01E7, 80 @ $01F7).
// Inverting `map_line = (y + vofs) & 0x1FF` for the row a field sits on gives:
//   BG3 row  1  ("New Game")      band 1, vofs 497 -> y  23
//   BG3 rows 3+4i / 4+4i (slots)  band 2, vofs 487 -> y  49 + 32i  and +8
//   BG3 rows 17,18 (era)          band 3, vofs 503 -> y 145, 153
//   BG1 rows 20 / 22 / 24         band 3, vofs 503 -> y 169 / 185 / 201   (TIME / gold / Save #)
//   BG1 rows 17,18 / 20,21 / 23,24 (party)          -> y 145,153 / 169,177 / 193,201
// The slot descriptions and the era go through the VWF (C2/EF65 in the ROM; ldrVwf here).
```

Above `static const uint8_t kShopClassLim[4]   = { 0x5A, 0x7B, 0x94, 0xBC };           // C2/88A8`:

```
// ---- The shop: menu mode 2, screen $0C (disasm/notes/shop_screen.md) ----
// Opened by event op 0xC8 $80-$BF (C0/0D09: X = operand & $3F -> $0A01 -> $71 = the shop number). The substate table
// C2/D519 is { D52B build, D546 Buy/Sell, D58B buy list, D645 sell list, D690 sell qty, D618 buy qty, D6C3/D715/D778
// the equip sub-mode }. Field names are the ROM's RAM (see CtMenuShop in menu.h). The item data the ROM builds at
// every menu open (C2/98B7: $7700 flags, $7800 price, $7A00 equip mask, for ids 0..$F1) is read from the record it
// copies (C2/88AD).
```

Above `static int mShopGraphStep(CtMenuShop* s, const CtMenuShopIn* in) {`:

```
// C2/E9E2 (inside C2/E984, the head of every handler): $81 = $54, then one step over the node graph $9380 (s->nav, 6
// bytes per cell: x, y, up, dn, lf, rt). The lowest set bit of the d-pad's new presses picks the byte (Right, Left,
// Down, Up = +5, +4, +3, +2); $54 = that byte & 0x7F, and bit 7 marks an edge ($5A bit 7: the byte names the cell
// itself). The shop's graph ($FF:B63E): cells 0-7 the list rows (0x80 / 0x87 at the ends), 8/9 Buy/Sell, 10 the
// quantity, 11 the down arrow, 12-18 the party row; the equip sub-mode's ($FF:B6B1): 0-3 the gear rows (wrapping),
// 4-11 the candidate list (0x84 / 0x8B). Returns 1 on an edge.
```

Above `#define SHOP_DESC_X 24`:

```
// ---- The shop's picture (disasm/notes/shop_screen.md) ----
// BG2 = the captured window chrome (menu_shop.h) under the window-gradient list FF/BC53. BG1 = the ROM's text buffer
// $7E:2E00 (32x64 words, VRAM $5800), written at the ROM's addresses and composed line by line as the PPU shows it
// (L = the 1-based scanline, our row y = L - 1). The per-line registers come from the six HDMA tables C2:C213 installs
// (`0C` sets a channel, `0E` copies its table, count byte first); the NMI enables $0D13 & 7F of them (C2/8442): $2F =
// channels 0/1/2/3/5 on every screen but the equip sub-mode, $55 = channels 0/2/4/6 there (C2/E0D7):
//   * BG1 V scroll: ch1 $FF:B8A4 (L1-48 207, 49-60 499, 61-72 503, 73-84 507, 85-96 -1, 97-108 3, ..., 133-144 15,
//     145-160 63, 161-176 367, 177- -1 -- the list's 16-line row pairs at a 12-line pitch) or ch4 $FF:B9CA (215, 219,
//     223, 227, 227, 231, 235, 239 over the same bands: buffer rows 33-47, the gear and stat rows);
//   * BG1 H scroll: ch2, 252 from L193 in both sets (the panel's two number rows sit 4 px right);
//   * BG3 V scroll: ch3 $FF:B8CA (-1 to L40, 480, 255 from L153) or ch6 $FF:B9F0 (-1 to L48, then 3, 7, ... 31 at the
//     12-line pitch: the candidate list's rows 7-21, then 255);
//   * BG mode 2 on L41-152 (ch5 $FF:BB33, main set only), whose offset-per-tile row (BG3 at V 480 = $5D40..) gives
//     screen column c the entry c-1: entries 1-11 = 61FF (C2/DB49: STA $5D42 + a 20-byte MVN; the left column shows
//     buffer line y), entries 13-28 = 216F (C2/DF8C: STA $5D5A + a 30-byte MVN) while the quantity window is up
//     (C2/DF76; C2/DFCF zeroes them): the window is buffer rows 55-61 brought over the list.
```

## src/core/world/world.c (rc_world.py)

Above `int CtWorldSoundRequest(uint8_t* ram) {`:

```
// C2/2ED9 -- the shared sound-request commit and its phase gate. A caller stages the four mailbox bytes in
// $1BE8-$1BEB and a priority in $1BED; this copies them into the mailbox $1E00-$1E03 and marks one pending.
//   $1BEC  0 = idle, 1 = staged and not yet posted, $FF = being posted (C2/045D)
//   $1BED  the incoming request's priority
//   $1BEE  the pending request's priority
// Returns 1 for the ROM's CLC (accepted), 0 for SEC (refused).
```

Above `int CtWorldMusicObj(uint8_t* ram, int b) {`:

```
// C2/2F94 -- the overworld music-zone object: the ambient block whose class word is $2F94 (block 14,
// $7E:0EB0, on world 0; the dispatcher C2/0535 jumps to the class word). C2/054E bumps the block's 16-bit
// counter (+3) each frame the handler returns CLC; SEC kills it (C2/0547). States at +2 (table C2/2F9D):
//   0 -> C2/2FA5   arm ($EB = FF), state := 1, fall through into 1
//   1 -> C2/2FAE   compare the player's region against $02AE; on a change start the fade
//   2 -> C2/303C   wait 60 frames, then play the new song, state := 3
//   3 -> C2/304F   send the stop/prepare, state := 1
// (states 4 and 5 point at C2/4EA6 / C2/02FE, outside the music cycle). disasm/notes/overworld_music.md sec. 5.
// `b` = the block base ($4E in the ROM). Returns 1 = keep the object (CLC), 0 = kill (SEC).
```

Above `static int owBg3AnimatorBlock(const uint8_t* ram) {`:

```
// The BG3 drift is an object's handler, not a free-running tick: it (and the consume of the camera deltas)
// runs only while the world carries one of these classes. World 0: $75C3 (`DEC $24` every 4th frame, `INC $2A`
// every 8th); world 1: $75FD (both every 4th); worlds 2 and 4: the 16.16 drifts C2/7702 / C2/77F2 (the same
// routine, different velocity, armed on the first visit); worlds 3, 6 and 7: none, BG3 never drifts. All
// skip the visit while `$0294 & 10` is set (C2/75C6 / C2/7600). disasm/notes/ow_bg3_animator.md secs. 2 and 6.
```

Above `static void owBg3WaveTick(CtWorldCam* c, const uint8_t* ram, uint8_t* wr) {`:

```
// The per-line BG3 H scroll: HDMA channel 1 to $2111 (DMAP $42, indirect, bank $7E), rebuilt each frame by two
// objects after the drift has moved `$24` (their blocks follow the drift's in the object pass):
//   C2/7759 (world 2, block 0CF0 in the attract's 1F2): table `$7E:8A35` = F0 ->$8B56, F0 ->$8C36, 00 -- scanline L
//     reads the word at $8B56 + 2L; the even lines get `$24` (77B5-77C5), line 2k+1 gets `$24 + S(p + k)`, k = 0..111
//     (77D3-77EE), p = the word at $0022,X with X left at $01C0 by the loop -- i.e. $7E:01E2 -- which 77CC-77D0
//     advances by 4.
//   C2/7652 (world 1, block 0D70): table `$7E:A918` = C0 / C0 / C0 / A0 (64 + 64 + 64 + 32 lines), each entry's
//     address rewritten to $A925 by the NMI (C2/030A-0316), so scanline L reads word L & 63; word k = `$24 +
//     (S(p + 16k) >> 2)` with the sign kept (76DB-76E4 `ORA #C000`), p = the block's +22, advanced by 1.
// Both clear the channel ($4A bit 1, `TRB`) while `$1C` bit 7 (forced blank) is set and change nothing while
// `$0294 & 10`. disasm/notes/ow_bg3_animator.md sec. 6.
// C2/7759's phase is WRAM: 77C7 `LDA $0022,X` (X = $01C0, so the word $7E:01E2) / 77CC-77D0 `CLC / ADC #0004 / STA
// $0022,X` -- read there on every visit and stored back there, so the word outlives the world: the field between two
// stays rewrites $01E3 alone (C0/4620's sheet id) and the second stay begins at that byte over the low byte the first
// stay left. `wr` = the host's $7E to store it in (the object pass); NULL = a read-only caller (the validators' one-call
// frame), which steps the camera's own copy. MEASURED, the rule's cartridge, playthrough leg 134: `$01E2`/`$01E3` 18 36
// then 18 1A on loc 0F1 (the first stay's low byte), 18 A8 on the map's first rows and 1C A8, 20 A8 .. from its first
// visit; the port's word stayed 00 A8 (the phase in the struct, never stored), 1300-1500 px of dust for the stay.
```

Above `uint16_t H = bg ? c->bg2h : c->bg1h, V = bg ? c->bg2v : c->bg1v;`:

```
// C2/09C5's own extent: 18 blocks across (`LDA #0012 / STA $02`, C2/0A41) by 16 down (C2/0A6C `LDA #0010`), from
// the block that holds the cell left of / above the cursor -- `$0C` = (`$E3` * 8 - 8 or - 16) & 01FF by the cell's
// parity (C2/0A15-0A29), `$0E` the same on `$E7` (C2/0A2B-0A3F). 36 of the 64 columns: the others keep what VRAM
// held (zeros after the loader's C2/26A8). MEASURED, the rule's cartridge: playthrough leg 44 f2400 (1F7, `$E3` 44,
// `$E7` 27) -- columns 2..37 written, the rest 0000, row 5 = the world's row 45.
```

Above `static unsigned owRomW(unsigned bankC2off);        // (with g_owRom, below)`:

```
// The streaming's RAM as the ROM leaves it. The steppers (C2/0568 / C2/066C), the writers (C2/0773 / 07C2 / 0843 /
// 088F with C2/0811 / 08DB) and the queues (C2/090D / 0961) work through the direct page, stage words through
// `STA ($06),Y` with $06 = $E0 (bank $7E) and append DMA records to the NMI queue at $60 + $5F (shared with anim op 6,
// C2/0F00; drained by C2/0405, CtWorldNmiVramQueue). The port delivers the maps through st->pend and also keeps
// those RAM bytes: C3/02DD (the seed) folds $0008 into $0386 when the world's window object calls it later in the
// same pass (disasm/notes/sequence_table.md 11.13).
```

Above `// ---- The per-frame draw list (C2/0C4D -> C2/0B53 -> C2/0CEA) ----`:

```
// C2/0E1D -- the anim sub-VM. $52/$54 = a long pointer from the object's +0B/+0C (script) and +0D (bank);
// each opcode dispatches through the 8-entry table at C2/0E4A and the handler returns the bytes to advance.
// A return of 0 parks the pointer on that opcode (how a frame is held); the pointer is written back to +0B.
//   0 (0E5A) len 2: object byte at [operand] := 0;  1 (0E6B) += 1;  2 (0E7E) -= 1
//   3 (0E91) len = the operand sign-extended: a relative jump (negative loops the sequence)
//   4 (0EA3) len 4: show a frame (the descriptor at +1). +0F bit 6 = hold (park). Else a zero dwell +0E is
//            loaded from +3 and the op parks; later visits DEC it and park; the DEC that reaches 0 advances.
//   5 (0EDC) len 2: wait, the same dwell protocol without a frame.
//   6 (0F00) len 8: queue a VRAM upload for the NMI.  7 (0F35): unreached by the C3:E000 sequences; parks.
// disasm/notes/ow_objvm.md has the table.
```

Above `#define OW_DRAWLIST_N  ((OWOBJ_END - OWOBJ_BASE) / OWOBJ_STRIDE)`:

```
// ---- The per-frame draw list (C2/0C4D -> C2/0B53 -> C2/0CEA) ----
// The ROM draws whatever is on the frame's draw list, and only op 4 puts an object there: every path that
// parks at C2/0EC9 calls C2/0B53 (enqueue); the expiring DEC (C2/0EC2) does not. C2/0B53 copies the object's
// X (+14), Y (+18), attr (+0F), tile base (+10) and descriptor into a free node and sorts it in (C2/0B98);
// C2/032B empties the list every frame and C2/0336 drains it into the OAM shadow (C2/0CEA -> decoder C2/0D08).
// So an object is visible iff its anim sub-VM ran this frame (op 0x38 waits without the C2/0E1D tick, op 0x39
// with it). disasm/notes/ow_placard_draw_list.md.
// The port keeps both the per-block result (g_owShown, the visibility gate) and the list itself in WRAM,
// since its order is the OAM order (which sprite is in front).
```

Above `static void owW16s(uint8_t* ram, int a, unsigned v) { ram[a] = (uint8_t)v; ram[a + 1] = (uint8_t)(v >> 8); }`:

```
// ---- The OAM shadow (C2/034D, C2/0CEA -> C2/0D08) ----
// C2/032E `STZ $4D` and C2/0330 `JSR C2/034D` park every OAM entry (Y = $E0, high table 0); after the object pass
// C2/0336 `JSR C2/0CEA` walks the list and C2/0D08 decodes each node's descriptor into entries at $7E:0700 + 4*$4D.
// A descriptor is [count] then count x {s8 dX, s8 dY, word2}; the sprite is at the node's X/Y plus dX/dY, minus the
// BG2 scroll ($22/$28, wrapped into -$300..$2FF / -$200..$1FF) when attr bit 7 marks world coordinates, and is dropped
// outside x -15..255, y -15..223. The OAM word is word2 + the tile base, OR the attr's bits 1-5 (palette, priority) in
// the high byte; the high table gets X bit 8 and the size (the tile base's high byte, bit 6).
// The next NMI DMAs the $0220 bytes to OAM (C2/0184), so the screen shows the previous frame's build.
// The decoder's direct-page words are written as the ROM writes them (16-bit except $00/$13/$16/$57, in its order):
// C3/02DD (the seed) folds $0008 into $0386 when the field's window wipe runs after the world (16E, the attract).
```

Above `int CtWorldAnimDesc(const uint8_t* B) {`:

```
// The current frame of an object's anim sub-VM, decoded from the ROM descriptor its +0B parks on.
// The format is C2/0D08's: [u8 pieceCount] then pieceCount x { s8 dX, s8 dY, u16 word2 }; word2 bits 0-8
// are the tile name (added to the tile base +10 by C2/0DBE), bits 9-13 palette/priority (zero in ROM data,
// OR'd from the attr +0F), bit 14 H-flip, bit 15 V-flip. Returns the piece count (0 = not parked on op 4)
// and fills piece 0.
```

Above `static const uint8_t kLeadStandId[4] = { 0x03, 0x00, 0x06, 0x09 };                        // C2:39AA`:

```
// ---- The lead block's animation (C2/3404 -> C2/1CDA -> C2/0E1D) ----
// The player's pose is carried by the lead block (handler word $3404; $0D70 on world 0, $0DF0 on world 1)
// through the same +0B/+0C/+0D anim pointer every ambient object has, installed by C2/1CDA ($C3:E000[id],
// bank $C3, dwell 0) from five sites of the interactive lead path ($0280 == 0):
//   C2/3549  init (phase 0, C2/34F8): +0F := $A8 (or $B8 when $0100 == $01F5), +10 := 0, +26 := 0,
//            +28 := $0104 & 3 (the arrival facing), then the stand id;
//   C2/35D7  every no-input frame while $02B1 < $F0: the stand id again (a single `04 desc 00`, held);
//   C2/35CD  once, when $02B1 reaches $F0 (240 idle frames): id $A2, the fidget; $02B1 then parks at $FE;
//   C2/3694  a d-pad press at an 8 px boundary, unless already walking that way ((+28 & $7F) == dir and
//            +28 bit 7, C2/362A-3630): +28 := $80 | dir, the walk id;
//   C2/36DF  the same frame, when the step is blocked (C2/39C3): +28 &= $7F and the stand id again.
// Stand id = C2:39AA[facing] = {Up 03, Down 00, Left 06, Right 09}; walk id = C2:397F[facing*2 + (+26 & 1)];
// both +$0C when the lead character $7E2980 is 6 (Magus). The walk scripts toggle +26 around their two legs, so
// the next walk starts on the other leg. The tick (C2/0E1D, obAnimTick) runs once per frame on every path;
// a non-interactive module state ($027C != 1, C2/356A) runs only the tick. disasm/notes/ow_player_sprite.md.
```

Above `static void folStand(uint8_t* ram, uint8_t* B) {                       // C2/416C -> C2/3987`:

```
// ---- The party followers (class $3AE2, C2/3AE2) ----
// Party members 2 and 3 are objects of their own: the bootstrap allocates two blocks of class $3AE2 with +24 = the
// party slot (1, 2). Each walks the lead's trail ring (C2/3934 above), slot 1 one entry behind the newest, slot 2 two.
// The handler, for mode `$0280 == 0` and module `$027E == 0` (the only ones the port reaches; it pins $027E to 0):
//   3AE2  `LDA $0024,X / TAX / LDA $7E2980,X / BPL`: an empty slot returns CLC (nothing drawn)
//   3AEF  $027E != $027F or $0280 != $0281 -> phase := 0;  3B07 `JMP ($3B0F,X)` on $027E (0 -> 3B1B; 1-3 -> CLC)
//   3B1B  $027C not 0/1 (a fade, the menu, a ride) -> +28 &= $7F, the stand id (C2/3987), the tick (C2/0E1D), CLC
//   3B44  `JMP ($3B58,X)` on $0280 * 8 + phase * 2: 3BC2 init / 3C39 decide / 3CDA horizontal / 3D3B vertical
// The anim ids are the lead's (C2/3987 stand, C2/3953 walk, +$0C for Magus); the block's own +10 tile base ($20 slot
// 1, $40 slot 2) and palette ($0A / $0C) make them that member. Dossier: disasm/notes/ow_party_followers.md.
```

Above `static uint8_t obRnd(uint8_t* ram) {               // C2/2336`:

```
// Op 34 natives (obNative). 78A1 = on-screen visibility -> $00 (margin +16 px, view 288x272).
// 754D/7598 = the bird spawner's aiming pair: a random X inside the view at camY+256 (just below the screen)
// and a launch velocity from the 16-entry 16.16 ROM table. RNG = ROM byte table C0:FE00 indexed by the
// free-running $1B30 (C2/2336). The loaders stage the tables at $7F:E000 (RNG) / $7F:E100 (velocities).
// A target the port does not have is reported once on stderr and skipped.
```

Above `static CtWorldStream* g_obStream;`:

```
// C2/0568 (H) / C2/066C (V), called by an object: `$00 & 3` picks the layer (1 = BG1 -> X=0, 2 = BG2
// -> X=2) and `$01` is the signed pixel step; each pixel is C2/0607 / C2/059D (H) or C2/070B / C2/06A1
// (V), which move $20,X / $26,X, keep the tile cell $E3,X / $E7,X, and stream the entering column/row.
// Those are owStepH/owStepV, the player camera's steppers; the cells are written back to WRAM as the ROM
// stores them. With no stream (the --checkowobj harness) only the scroll word moves.
```

Above `static CtWorldJslFn g_owJsl = NULL;`:

```
// The pass's own JSL C7/0004. The object pass runs inside the NMI (C2/0333 JSR C2/051D), and a native that posts to the
// sound driver inline -- C2/2F0F, the loader script's zoning arm (`34 0F 2F`, C2/2F49 `JSL C7/0004`) -- stays in bank C7
// for as long as the SPC needs (a song upload). Every NMI met meanwhile finds the pass incomplete (`$4C` bit 0) and takes
// C2/0178 `JMP C2/033D` = `INC $4B` and RTI. When the JSL returns, the same pass goes on from the next op, then C2/0336's
// OAM build. The host prices the JSL on its own SPC (g_owJsl: NMIs crossed) and holds the world that many frames
// (field.c). disasm/notes/ow_party_followers.md sec. 6.
```

Above `uint8_t song;`:

```
// C2/2F0F -- the zoning arm of the loader script: the world's song for the arrival cell, posted inline.
//   2F0F LDA $7F01ED / BNE ->2F30            a field song held across ($7F01ED) -> 2F30 LDA $7E29AE
//   2F15 LDA $0102 / LSR A / STA $00 / LDA $0103 / LSR A / STA $01 / JSR C2/62ED / TAX / LDA $1B9B,X
//   2F28 STA $1E01 / STA $02AE / ... 2F3A LDA #10 / STA $1E00 / LDA #FF / STA $1E02 / LDA #80 / STA $1E03
//   2F49 JSL C7/0004 / RTS
```

Above `ram[0x8A35] = 0xF0; ram[0x8A38] = 0xF0; ram[0x8A3B] = 0x00;`:

```
// C2/7A56 -- the record's static (1F7): BG1's and BG2's H scroll a line at a time from one indirect table.
//   7A56 LDA #F0 / STA $7E8A35 / STA $7E8A38 / TDC / STA $7E8A3B
//   7A65 LDY #0D42 / STY $4310 / LDY #0F42 / STY $4320 / LDY #8A35 / STY $4312 / STY $4322 / bank 7E x 4
//   7A88 LDA #06 / TSB $4A
//   7A8C REP #20 / PHB / LDX #0000 / LDY #8B56 / LDA #01BF / MVN $7E,$C0        buffer A = ROM C0:0000-01BF
//   7A9B LDA $20 / STA $7E8DF6 / LDX #8DF6 / LDY #8DF8 / LDA #01BE / MVN $7E,$7E / PLB / RTS
//                                                                              buffer B = the word $20 down 0x1C0 bytes
```

Above `unsigned buf = (B[0x24] & 1) ? 0x8DF6 : 0x8B56;`:

```
// C2/7911 -- a window circle a frame into the double buffer (1F3's Magic Cave: the pulsing disc):
//   7911 LDX $4E / LDA $0024,X / LSR A / REP #20 / BCC ->7923
//   791B LDA #8DF6 / LDY #8ED6 / BRA    7923 LDA #8B56 / LDY #8C36
//   7929 STA $7E8A21 / STA $0356 / TYA / STA $7E8A23 / SEP #20 / INC $0024,X
//   793A LDA $0014,X / STA $0350 / LDA $0018,X / STA $0352 / LDA $0022,X / STA $0354     (8-bit stores)
//   794C LDA #7E / STA $0358 / TDC / JSL C3/0008 / RTS
```

Above `B[0x24]++;`:

```
// C2/7981 -- its circle a frame into channel 2's double buffer:
//   7981 LDX $4E / INC $0024,X / LDA $0024,X / LSR A / BCS ->7991 / LDY #9176 / BRA    7991 LDY #9416
//   7994 STY $0356 / LDA #7E / STA $0358 / LDA $0014,X / STA $0350 / LDA $0018,X / STA $0352 / LDA $0022,X /
//        STA $0354 (8-bit stores) / LDA #01 / JSL C3/0008
//   79B4 REP #20 / LDA $0356 / STA $7E8A25 / CLC / ADC #00E0 / STA $7E8A27 / RTS
```

Above `uint16_t CtWorldAnimPtrForId(unsigned id) {                   // C2/1CDA's 'LDA $C3E000,X'`:

```
// Op 0x30 (C2/160F -> C2/1CDA) sets the anim sub-script pointer +0B/+0C, the class the renderer reads:
//     C2/1CDC  AND #$00FF / ASL A / TAX / LDA $C3E000,X / STA $000B,X / LDA #C3 / STA $000D,X
// -- a direct 8-bit index into the word table at $C3:E000 (ids $00..$A5), with no range check. The mask is
// eight bits (`AND #$00FF` truncates the 16-bit operand read). ctOwAnimC3 is ROM $C3:E000..FFFF, so its first
// 0x14C bytes are the pointer table.
```

Above `void CtWorldLocationStores(uint8_t* ram, const uint8_t* op) {`:

```
// ---- C2/1100: object-VM op $05, enter a location ----
// This drives the attract demo off the overworld: its flyover has no player or input (disasm/notes/
// sequence_table.md 9.1), so only this op changes $0100. `ct.exe --callrom C21100 --writes` lists the writes.
// Note: operand byte 2 is read twice -- 16-bit as the destination's high byte (masked to $01FF) and 8-bit,
// shifted right, as the arrival flags. $0107/$04FE take a 16-bit store and $0108/$04FF an 8-bit one right
// after, so the column's high byte is overwritten by the row; both stores are kept.
// The stores are also the main loop's state 3 (C2/2470-24D2), over the entrance record `$7E:7E03,X` instead of
// the operands, without C2/115E's request: state 3 falls into state 2's code, so $027C stays 3.
```

Above `static const uint8_t* g_owRom = NULL;   // the host's ROM image (CtWorldSetRom, below)`:

```
// Op 0x4E -- C2/181C: an indirect far call. The three operand bytes are a 24-bit address loaded into $5B/$5D;
// `JSL $C21836` (`JML [$005B]`) runs it and it returns with RTL. The handler then returns a literal 4, and no
// target reports anything back to the script, so the script's control flow does not depend on the target:
// an unported target is reported and advanced over (disasm/notes/sequence_table.md 9.17).
// The window object's two targets go through the host's hook (field.c installs wipe.h CtOwWindowObject; a host
// without one, ct_world or the oracle, reports the call and advances).
```

Above `case 0xC6E000:                                                 // (C6/E000-E027: the same bytes; 1F3's Magic C`:

```
// $C6:E241 (install + the first C3/01E4 call) and $C6:E27E (a call a frame): native (wipe.h CtOwWindowObject, through the
// host's hook) over this WRAM, as C2/181C's far call runs them. E241: HDMA channel 2 over $2127 (DMAP $40, table
// $7E:8A42, bank $7E -- the registers here), `TSB $4A` #04, the object's +$22 -> $0350 and +$24 -> $0352 (bank $7E),
// JSL C3/000E; both: $7E:8A25 / $8A27 = the table half C3/01E4 wrote (+0 or +$E0 by $0351) and +$70. The routine's
// seed reads the rule's virtual beam (disasm/notes/field_window_wipe.md, "The virtual beam").
// $C6:E595 / E5C5 -- the wave over BG1, and $C6:E448 / E470 / E498 / E4BE -- the light's windows (world 1F5 after
// the Ocean Palace): disasm/notes/ocean_palace_aftermath.md sec. 2.1.
// E448 / E470, the window installs: the indirect table $7E:8A35 (E470: $8A42) = `F0 .. .. F0 .. .. 00`, HDMA channel
// 1 (2) = DMAP 41 over $2126 WH0/WH1 ($2128 WH2/WH3), `TSB $4A` #02 (#04). The entries' pointers are the NMI's copies
// of $8A21 / $8A23 ($8A25 / $8A27, C2/02B2-02DE).
```

Above `case 0xC6E072: {`:

```
// $C6:E072 / E568 -- the dark sky's ramp over world 1F3 after the Black Tyrano (playthrough leg 104, the cartridge's
// f91441 on: C6/E0DE's writes): E072 installs HDMA channel 1 as DMAP 40 over $2132 COLDATA, the indirect table $7E:8A35
// = `F0 .. .. F0 .. .. 00` (E074-E082, the bank 7E E08F-E094), `TSB $4A` #02, `$8A21 = 8B56`, `$8A23 = 8BC6`
// (E09D-E0A7); then fills $8B56-$8C35 with FF (E0AC-E0BC: a word FF 00 and an overlapping MVN of DF bytes), thirty
// runs of eight lines FE, FD .. E1 from $8C36 (E0BF-E0EA) and $8D26-$8E05 with E0 (E0EC-E0FC). E568 (a call a frame)
// moves both entries' pointers down eight lines: `$8A21 += 8`, `$8A23 += 8` (E568-E582). The NMI copies them into the
// table (C2/02BA / C2/02C2), so the fixed colour that the main screen's BG1-4 subtract falls from 15 at the top to 0.
```

Above `case 0xC6E101: {`:

```
// $C6:E101 -- a random place on a table (the cartridge's chain from the Tyranno lair onto world 1F3): SEP #10, two
// bytes of C0/FE00 at the 8-bit cursor $1B30 (E103-E112: `$00` = the second, A = the first; the cursor two on);
// A * the object's +22 (8-bit, `$4202` / `$4203`), the product's high byte rounded up when its low byte has bit 7
// (E125-E132) and lowered by one when it reaches +22 (E133-E138); +18 = it + 88 (16-bit); the byte at [$10] +
// (+18 - 8) * 2 -- the high one when `$00` has bit 7, else the low one -- is +14 (E145-E16F).
```

Above `case 0xC6E170: case 0xC6E1FF: {`:

```
// $C6:E170 / E1FF / E237 -- the fixed colour's ramp (1F4, the Blackbird's flight after Dalton):
//   E170 LDA #F0 / STA $7E8A42 / STA $7E8A45 / TDC / STA $7E8A48          the table `F0 .. .. F0 .. .. 00`
//   E17F LDY #3240 / STY $4320 / LDY #8A42 / STY $4322 / bank 7E / LDA #04 / TSB $4A     channel 2 = DMAP 40 to $2132
//   E197 $7E8A25 = 9176, $7E8A27 = 91E6
//   E1A8 $9176 = 00FF, MVN 9176 -> 9177 x $70 (FF down $9176-$91E6); $91E6 = 00E0, MVN 91E6 -> 91E7 x $70 (E0 down
//        $91E6-$9256)
//   E1CF WMADD = 7E:91E6; eight values F0 down to E9 twice each, then eight (E8 down to E1) four times each (E1DC-E1FC)
// E1FF: the same 48 bytes at $7E:9176 + the caller's +$22. E237: `$00 = ($1BA9 & 3C) >> 2`.
```

Above `case 0xC6E028: owFarLz(ram, 0x9000, 0xFDF0, 0x06); break;`:

```
// The picture loaders -- four routines of one shape, the whole family in bank C6:
//   LDX #dst / STX $0303 / LDA #7F / STA $0305 / LDX #x / REP #20 / LDA tbl,X / STA $0300 / SEP #20 / LDA tbl+2,X /
//   STA $0302 / JSL C3/0002 / RTL
// -- the packet named by the three-byte record at tbl + x, decompressed by C3/0002 (= C3/0557, the LZ routine; its
// $0308-$0316 workspace is not kept, as everywhere else in the port). Lavos's rising (overworld
// 1F4) runs E028 (the picture, then op 0x03 sends it to VRAM) and E04D (its palettes: the three op-0x04 rows after it
// read $7F:8C00/8C20/8C40).
```

Above `void CtWorldSetRom(const uint8_t* rom, long len) { g_owRom = rom; g_owRomLen = len; }`:

```
// The script's bank. C2/0F63 loads `$5A = $0009,X` over the pc and reads `[$58]` long, so a VM object runs from whatever
// bank its +09 names: the world's own scripts are the $7F:0400 blob, but the menu's two fades and the location entry's
// fade-out are scripts in bank $C2 ($C2:2EC1 `28 01 52`, $C2:2EC4 `29 01 52`, spawned by C2/04D9 with A = $C2).
// The ROM image is the host's (CtWorldSetRom); without one, and for any bank that is neither $7E nor a ROM bank, the
// read is from $7F.
```

Above `uint8_t* C = NULL;`:

```
// C2/048A (C2/04CD for op 43: 4 blocks from $0B30) returns X = the block + $40 (04C8 TYX after the MVN), or the
// block past the searched ones when every one is taken (04A2, nothing written); C2/04E3-04F7 / 0507-051B then
// store the pc, the bank and the wait at X - $40 either way. A full table restarts its LAST block on the new
// script: $1AF0 (op 09) or $0BF0 (op 43). C2/04AA's `STZ $0003,X` is 16-bit (048C REP #20): +3 and +4.
// MEASURED on the rule's cartridge, playthrough leg 44 (the Day of Lavos record, 1F7): the bracket's four corners
// spawn a trail clone a frame each (7F:0751 `09 D4 07 7F`), the table is full on f1514-f1516 and the failed
// spawns rewrite block 63's pc (`$1AF7`, C2/04F0) -- the bottom-left clone there restarts its blink (`0D 22 08`)
// and lives to f1531; the port's ran on and was gone two frames early, its blink in the opposite phase (23 px).
```

Above `case 0x3E:`:

```
// C2/1947 -- `LDA [$58],Y / STA $00 / JSR $09C5`, length 2. C2/09C5 rebuilds one BG's whole tilemap
// (`$00 & 3`: 1 = BG1, 2 = BG2) and re-derives its camera word from the cells (09D8-09E7: $20,X = $E3,X << 3,
// $26,X = $E7,X << 3) inside the object pass, so an object later in the same pass scrolls from the new place
// (the attract's flyover driver: `13 E3 00 60 / ... / 3E 01 / 3E 02`). Here: the camera set, the layer
// rebuilt (owTilemapBuildBg) and a column already queued for it dropped. sequence_table.md (C2/1947).
// Not ported: `$00` = 0 (C2/0A6A) only advances.
```

Above `{ int d;`:

```
// The position words are only an accumulator here (zeroed on entry, normalised by C2/1759 every frame);
// the whole pixels scroll the camera:
//   167F JSR C2/1784 / BCC / $00 = 1: JSR C2/0568 / $00 = 2: JSR C2/0568      BG1 and BG2 by $01
//   1694 unless $1BA7 bit4 / $1BAA bit5 / $1BAF bit1: `$24 += $01` (sign-extended)   BG3
//   16BC JSR C2/17AB / BCC / $00 = 1,2: JSR C2/066C / same gates: `$2A += $01`      the Y twin
```

Above `case 0x51: {`:

```
// C2/16FA -- one layer's pan, op 0x32's twin for the layer the script names: `51 <layer> <frames>`. The timer is
// operand 2 (16FA-1708: +0A, the four accumulators zeroed, on into the step the same visit; 171B DEC +0A / BNE, and
// 0 -> LDA #0003), the step is op 0x32's (1726 JSR C2/1759 / JSR C2/0F38), and the whole pixels go to that layer
// alone: 172E JSR C2/1784 / BCC / `$00 = operand 1 / JSR C2/0568`, 1743 JSR C2/17AB / BCC / `$00 = operand 1 / JSR
// C2/066C` -- no BG3 arm, no gates. 1754 TDC / CLC / RTS: it yields. C2/0568 / 066C take the layer as `$00 & 3`
// (1 = BG1, 2 = BG2, 0 = nothing). Lavos's rising pans BG2 with it (`51 02 01` at pc 0721 / 0774).
```

Above `case 0x16: ram[op[2] | (op[3] << 8)] = B[op[1]]; adv = 4; break;`:

```
// The byte-copy family C2/1302-1369 (16-bit A, `LDA [$58],Y` reads the op's own bytes, ($4E) = this block):
//   16 off lo hi   C2/1302  `LDA ($4E),Y / STA $0000,X`   -- $7E:hilo := block[off]           4 bytes
//   17 off lo hi   C2/131C  `LDA $0000,X / STA ($4E),Y`   -- block[off] := $7E:hilo           4 bytes
//   18 dst src     C2/1336  `LDA ($4E),Y / STA ($4E),Y`   -- block[dst] := block[src]         3 bytes
//   19 dlo dhi slo shi  C2/1350  `LDA $0000,X / STA $0000,Y` -- $7E:dst := $7E:src           5 bytes
// The attract's 2300 A.D. walkers (world 2, blocks 11-13) read the party through op 17.
```

Above `case 0x1C: if (B[op[1]] == 0) { pc = (uint16_t)(pc + (int8_t)op[2]); obPutW(B + OWOBJ_OPSTATE, 0); continue; }`:

```
// ...and their block-byte branches C2/1398-141D, the $22/$23/$25 family's twins on the object's own block:
// the taken arm returns the sign-extended displacement (`BPL / ORA #FF00 / CLC`), the other the length.
//   1C off d      C2/1398  `LDA ($4E),Y / BNE ->len`      -- branch if block[off] == 0      3 bytes
//   1D off d      C2/13B8  `LDA ($4E),Y / BEQ ->len`      -- branch if block[off] != 0      3 bytes
//   1E off v d    C2/13D8  `CMP ($4E),Y / BEQ ->len`      -- branch if block[off] != v      4 bytes
//   1F off v d    C2/13FC  `CMP ($4E),Y / BNE ->len`      -- branch if block[off] == v      4 bytes
```

Above `static int obFade(uint8_t* ram, uint8_t* B, uint16_t cls) {`:

```
// The two fade objects (classes $20A2 and $2105, ops 0x28/0x29) own the overworld's brightness: the NMI writes `$1C | $1D`
// to INIDISP (C2/031F) and nothing else in bank C2 steps $1D. $1BF6 is their mutex (bit 1 = fade-out running, bit 0 =
// fade-in). The rate is the spawning op's operand (read through the copied pc); 0 is a cut. A step waits until the
// block's +3 (bumped by C2/054E after every CLC) reaches the rate, then clears it. M is 8-bit in both handlers (C2/053A
// `SEP #20`), so +3 is one byte. Returns 1 = SEC, 0 = CLC. disasm/notes/ow_objvm.md, "The FADE objects".
```

Above `static uint8_t obFadeDesc(int cur, int tgt) {                          // C2/1F11's three arms, one channel`:

```
// Class $1E38, the row fade: the shadow row walks to the op's 16 target colours in 32 steps, one step every +09 (the
// op's +34) frames. `JMP ($1E41,X)`: 1E47 (set up; C2/1EC0/1F11 store one descriptor per channel and colour into
// +10/+20/+30 + k: 0 equal, the rise, or $80 | (fall + $1F)) / 1E86 (step; leave if another object took the row) /
// 1EB5 (DEC $0B20 + row, SEC). C2/1FCC moves a channel when `$C2:2062,d` is set (32 zeroes then 32 ones, so a rise
// of n moves in the last n steps, a fall in the first n). disasm/notes/ow_objvm.md, "The PALETTE ROWS".
```

Above `static int obOmenMarker(uint8_t* ram) {`:

```
// Class $49CF -- the Black Omen's marker (an object of the world's, every pass; CLC either way): with the party riding
// (`$027E` = 2) and no time gauge (`$0294` bit 4), the Epoch's box (C2:4946 at $0290/$0292) against the Omen's (C2:4956 at
// $02A2/$02A4), C2/2345: inside, `$0294` |= 08 (A lands on it: C2/4510's arm, the Omen's entry C2/4C8F), `$1B58` = 4C
// (its name) and `$0282` |= 02; outside, the three cleared. MEASURED, the ending's route (e01): the cartridge flew in at
// f3453 and the port, with no handler for the class, never set the bit and flew on.
```

Above `void CtWorldMapEnter(uint8_t* ram, uint8_t* vram) {`:

```
// C2/631F's NMI-off half (the world stashed by C2/258D before it): BGMODE 7, OBSEL 63, CGWSEL 00 / CGADSUB 20 (the fixed colour
// added to the backdrop), VRAM cleared (C2/26A8), C2/03EF, C2/0471; C2/6965 the era's label (its text through the
// proportional-text engine C2/57DF / 5823, vwf.c, into a 4 bpp strip at $7E:8621 for OBJ tiles $6200); C2/68F4 the backdrop's blue ramp (HDMA
// channel 1 to $2132, 16 shades x 7 lines, twice); C2/63DF the map; the markers' tiles C6:F500 / F520 to VRAM $6000 / $6020,
// CGRAM 0 = 0, C6:F540 to $0A20; the controller and script C2:69F8.
```

Above `static unsigned owEraWorld(const uint8_t* ram, int i) {                // C2/745A`:

```
// ---- The time gauge ($027C = 8: C2/261D -> C2/6A34) ----
// disasm/notes/ow_time_gauge.md. The gauge is a screen of the overworld's own engine: its objects run in the same pass,
// the controller $6AC8, the swirl $6F85 (the mode-7 matrix per line), seven era markers $7143 and three palette / fade
// scripts. `+22` of the controller is the era (0..6) over the table C2:6C97 -- or C2:6CA5 once the storyline ($1BA6)
// reaches CC: 1D9 (the End of Time), 1F2, 1F7, 1F0, 1F1, 1F4 / 1F6, 1F3.
```

Above `int b0 = OWOBJ_BASE;`:

```
// C2/02C2-02D1, in the NMI before every object pass: the indirect HDMA entries ($7E:8A36.., 8A43.., 8A50..) are
// refreshed from their pointers ($8A21-$8A2C), where e.g. $C6:E28F/E2A2 leave the half C3/01E4 wrote last frame,
// so a frame's window comes from the previous call's table (host_world.c owWin1Line reads the entries).
// The NMI also pushes HDMAEN ($4A) and WH0/WH1 ($3B/$3C, C2/025F-0266) before the pass, so a change the pass makes
// (E241's `TSB $4A` #04) reaches the registers at the next NMI.
// A pass the last frame's inline JSL suspended (obNative) resumes here, from the suspended block, without the
// NMI's front half.
```

Above `if (cls == 0x3404 && (ram[0x027E] != 0 || ram[0x0280] != 0)) {   // (THE EVENT'S LAST FRAME IS THE WALK'S FIRS`:

```
// In a vehicle's modules ($027E != 0) or an event the lead's handler is obLeadModule, not the host's mover, and it
// runs here in its slot like any block.
// (Not on the frame an event hands the walk back: `$0280` is 0 again and `$0281` still 1, so 3419 zeroes the phase and
// the dispatch -- on `$0280` and the phase, C2/3449 -- is the free roam's row 0: the init C2/34F8, which FALLS INTO the
// input frame. The lead reads the pad and takes its first pixel on that frame. MEASURED on the rule's cartridge,
// playthrough leg 68, Down held: `$0280` 01 -> 00 on f23, `$0281` on f24, and the lead's Y `$0E08` / `$0285` 0250 ->
// 0251 on f24 -- where the followers' own init (C2/3BC2, the same compare) takes their spot from it.)
```

Above `if (cls == 0x3404) {`:

```
// Free roam (module 0, `$0280` = 0: C2/3439 -> C2:345D's first row). The lead's handler runs HERE, in its slot,
// after the blocks before it -- the world's script among them:
//     3439 LDA $027C / CMP #01 / BEQ ->3449 / CMP #00 / BEQ ->3449 / JSR C2/0E1D / CLC / RTS
//     3449 LDA $0280 / ASL x3 / STA $00 / LDX $4E / LDA $0002,X / ASL / ADC $00 / TAX / JMP ($345D,X)
//     34F8 SEP #20 / LDX $4E / INC $0002,X / ... / 3515 LDA $0283 / STA $0014,X / LDA $0285 / STA $0018,X
//     3521 STZ $001A,X .. $0020,X / 352D JSR C2/3ACB / ... / 355A JSR C2/39D5 / JSR C2/39AE / BCC ->3567
//     3562 LDA #03 / TSB $0282 / 3567 LDA $027C / CMP #01 / BNE ->35E0 / ... / 35E0 JSR C2/0E1D / CLC / RTS
// Phase 0, the init C2/34F8: a lead the bootstrap's script spawned in this pass (its block comes after the script's)
// is initialised in the pass that made it, so the scanner (class $3264, a later block) reads `$0282` -- the arrival
// cell's `TSB #03` -- in that same pass and an event cell's script starts there (the cartridge's first frame with the
// blocks has the lead's +02 / +03 = 01 01 and `$0280` = 01). The init falls into the input frame. Phases 1 and 2,
// the input frame C2/3567 and the step C2/36ED, are the host's mover, called in this slot: the frame the script
// opens free roam (`13 7C 02 01`, an earlier block) the lead already reads the pad. Every visit ends on the frame
// counter (C2/054C INC $0003,X).
```

Above `if (c) { c->pendDx = (int16_t)obW(ram + 0x1BF1); c->pendDy = (int16_t)obW(ram + 0x1BF3); }`:

```
// The deltas the visit consumes are the WRAM words `$1BF1` / `$1BF3`, whoever stored them, and the visit zeroes
// them there (C2/75E5-75F8, 7617-7646, 7737-7754: `ADC $1BF1` ... `STZ $1BF1 / STZ $1BF3`); a visit `$0294 & 10`
// skips leaves them standing for the next one. MEASURED, the rule's cartridge, playthrough leg 131 (the Epoch
// setting down on the 2300 A.D. map, world 1F2): `$1BF1` / `$1BF3` are 0001 / 0001 all through the descent
// (`$0294` = F3), and the first visit after it (f4879) puts `$24` / `$2A` at FFFD / 0003 -- the 16.16 step plus
// (1, 1) -- and clears both words. The port's camera copy was 0 there: FFFC / 0002, the dust a pixel off
// diagonally for the whole stay, and the WRAM words left at 1.
```

Above `static void owScanTable(uint8_t* ram, uint16_t base, uint8_t count, unsigned rec, uint16_t cell, uint16_t out)`:

```
// The scanner, class $3264 (C2/3264). `$0281 = $0280`, then by `$0280` (C2:3275):
//   0 (3279): on a cell the lead has just reached (`$0282` bit 0, set with bit 1 by C2/34F8 and C2/3766 when C2/39AE finds
//     bit 2 on the cell's top pair), its 16 x 16 cell into the three tables (C2/32CD: the first record armed -- bit 7 -- whose
//     cell word & 3F7F is it; `$1B32` / `$1B34` / `$1B36`, FFFF for none) and C2/3349 acts on what it found; off such a cell
//     (bit 1 clear) `$1B58 = 0` and the three FFFF.
//   1 (32B7): an event is running -- once its script sets `$1B43`, `$0280 = 0` and the three FFFF.
```

Above `static void owBannerClear(uint8_t* ram) { memset(ram + 0x8621, 0, 0x400); }   // C2/5798: 'STA $8621' + MVN $3`:

```
// The place-name banner, class $5628 (C2/5628, states C2:5637 = 563F / 5663 / 5699 / 56F9; every one falls into the next and
// every exit is CLC). It writes the name `$1B58` (the scanner's, C2/6263) one glyph a frame into the strip `$7E:8621` with the
// proportional-text engine (vwf.c), queues the strip's two rows to VRAM `$1E00` / `$1F00` (OBJ tiles $1E0-$1EB / $1F0-$1FB) and
// then shows itself every frame through the anim sub-VM: its script is `04 8604 00` at `$7E:8600` (C2/5775), the frame
// `$7E:8604` six 16 x 16 pieces 16 px apart, 48 px above the block. disasm/notes/vwf_engine.md sec. 5.
```

Above `size_t CtWorldLoadTriggers(uint8_t* ram, int world) {`:

```
// C2/2A44 -- the world's trigger tables: the packet C6:FFC0[header +15] decompressed into `$7F:0400` holds, each list a count
// byte and its records, the entrances ($7E:7E00, 7 bytes, `$1B38`), the event cells ($7E:8300, 3 bytes: the cell word -- bit 7
// of its low byte arms it -- and the script's index, `$1B39`), the transition cells ($7E:8180, 3 bytes, `$1B3A`) and the event
// scripts' pointers ($7E:8480, words). The entrances come with the world's own blob (worldInit); the rest is read here. The ROM
// copies each list with `DEY / BNE`, so a count of 0 would copy 65536 records: no world has one (all eight read 1 or more).
// The packet itself stays at $7F:0400 (2A44-2A6D: $0303 = 0400, $0305 = 7F, JSL C3/0002): its tail holds the event scripts
// the pointers name (world 4's skyway, $7F:1A0D, leg 105). Returns the packet's length (0: none written).
```

Above `void CtWorldLoadMaps(uint8_t* ram, int world) {`:

```
// C2/295E / 298C / 29BA / 29E8 (C2/2C62-2C6B, the loader's first four): the world's map packets, each named by a byte of
// its header and decompressed by C3/0002 into $7E -- the block definitions C6:FF00[header +10] to $3000, the two block
// grids C6:FF20[+11] to $4000 ($4000 BG1, $5800 BG2), C6:FF80[+12] to $7000 and C6:FFA0[+13] to $7200; a set bit 7 = none
// (`LDA [$ED],Y / BMI`). The maps are the ROM's at every load: a world script then edits them by the story (1F4's
// Blackbird stands in BG1's packet, blocks 71-C4 at cells (41..48, 19..24), until its script takes it out -- playthrough
// leg 115 f10200; the asset's capture had been taken with it gone).
```

Above `void CtWorldNmiVramQueue(uint8_t* ram, uint8_t* vram) {`:

```
// C2/0405 -- the NMI's VRAM queue: `LDA $5E / BEQ / RTS` (an object is writing it), `LDA $5F / BNE / RTS` (empty), then per
// 8-byte entry at $60+X: DMA channel 0, `$4300 = 01` (two registers, $2118/$2119), `$4302 = $60,X` (source), `$4304 = $62,X`
// (bank), `$4305 = $65,X` (bytes), `$2116 = $63,X` (VRAM word), `$2115 = $67,X` (VMAIN) and `$420B = 01`; X += 8 until X ==
// $5F; `STZ $5F`. `vram` is the world's byte image (word w at byte 2w). The port's tilemap streaming keeps its own queue
// (CtWorldStream.pend); this is the rest of the ROM's, the anim op 6 entries.
```

## src/core/room/ct_vm.c (rc_vm_1.py)

Above `static int gLoadPostMode = 0, gLoadPostOn = 0, gLoadPostN = 0, gLoadPostDone = 0;`:

```
// The load's last sound JSLs. A location load runs its scripts' init (C0/5709) and obj0's slot 1 (C0/56C8 -> C0/595C)
// at its end with the NMI off, so their sound commands reach the SPC in the load's last frame. The port runs the load in
// its first frame; with CtSceneLoadPostsMode on, those JSLs are queued here (the mailbox as each left it, $1E03
// included) and CtSceneLoadPostsFlush posts them later. Each keeps the object pass's cycles priced so far, so the host
// can post it as many frames before the load's end as the work after it takes (CtSceneLoadPostCycles). The load's own
// song post (C0/1B8B) is not queued. disasm/notes/overworld_entry_sound.md, field_load_cost.md.
```

Above `typedef struct CtWram {`:

```
// Script memory: global $7F0000, local $7F0200, system $7E0000. The WRAM lives for the whole process (a
// location change never wipes it, disasm/notes/wram_lifetime.md sec. 1), so the host owns one CtWram and
// hands it to each CtScene.
// Note: the field order matters. The struct is a flat 128 KB WRAM image ($7E at [0, 0x10000), $7F at
// [0x10000, 0x20000)), the index wmIndex() uses; the overworld (world.c) reads bank $7F as `ram + 0x10000 + pc`.
```

Above `static void memLoadInit0B86(Mem* m) {`:

```
// What a location load clears (disasm/notes/wram_load_census.md sec. 1): four DMA channel 7 transfers, B->A,
// from $2134 with the multiplier forced to 0 (a hardware zero source), set up by C0/2DF1.
//
//   C0/7F87 -> C0/7F95   $7E:1D00-1DFF    256 B
//   C0/5709 -> C0/5717   $7F:0200-03FF    512 B   the script locals
//   C0/58AB -> C0/58B9   $7E:1900-19FF    256 B
//   C0/58BC -> C0/58CA   $7F:0580-1B3F   5568 B   outside the modelled image -- see below
//
// Everything else in $7E survives the load.
// C0/0B86-0C75: the location load's constant-init pass over the direct page (D = $0100) and a few absolutes
// (wram_load_census.md sec. 8). Read with `romdis.py 0B86 <len> 1 0` and checked with `--loadcensus --censusat`.
```

Above `m->s[0x71] = 0x00; m->s[0x72] = 0x80;              // C0/58D7 (see the address caveat above)`:

```
// The load's own constant fills: $0920-092F = 0xFF (C0/5929), $0B80-0B87 = 0x80 (C0/7155).
// Note: the heap cursor below is at the wrong address. `58DA STX $71` is direct page with D = $0100
// (C0/58AA PLD), so the ROM writes $7E:0171/0172. The port is self-consistent at $0071/$0072; moving it
// is a separate change.
```

Above `#include <windows.h>`:

```
// ---- CT_WATCH: a write watch on one WRAM byte (hex offset into the flat image) ----
// The byte's page is set read-only; a vectored exception handler lets each store through with a single
// step and reports the ones that change the byte, with function + file:line (dbghelp) and the callers.
// Inert unless CT_WATCH is set (the WRAM is then page-aligned). Note: single-threaded; a store from another
// thread during the step window is missed. Example: `CT_WATCH=0E81 Belthasar --scene 1 --worldtest`.
```

Above `void CtWramCommitLocation(CtWram* w, int leadOff2) {`:

```
// C0/0C9D-0CBE: the commit half of the pending-location change. Saves where we came from (the location
// word -> $0105/6, the lead's tile X/Y and facing^1 -> $0107/8/9), then copies the staged destination into
// the loader slots: $0112 -> $0100 and $0114 -> $0102 (16-bit), $0116 -> $0104 (8-bit).
// A WRAM operation, not a scene one: its two callers (the $0119 drain, a positional exit) need not have a
// live CtScene.
```

Above `#define DOORLIST 0x7F1CC8u`:

```
// ---- Opened-door list, $7F:1CC8 (disasm/notes/field_door_list.md) ----
// Sixteen 16-bit tile indices into the $7E:3000 map ((row << 8) | col, the door request's $015B), $8080 = empty;
// packed, so a walk ends at the first negative word. Owners: C0/28AA reset (in memLocationLoad), C0/28C0 append
// (CtWramDoorListAppend), C0/28E1 re-apply after the map is decompressed afresh (CtWramDoorListApply).
// `$7E3000,X` is long-indexed with a 16-bit X, so the address can run past $7EFFFF into bank $7F.
```

Above `int CtWramDoorOpen(CtWram* w, int tileIndex) {`:

```
// C0/0D4C: the five door handlers, their $7E:3000 half. `0D4C LDX $5B / LDA $7E3000,X` dispatches on the
// metatile's value and each handler INCs a fixed block (H below). Every INC is 8-bit except the E6 handler's
// second cell (0D7D-0D8E), a 16-bit increment of the word at (r-1,c) that carries into (r-1,c+1).
// Returns 1 when a handler ran, 0 for any other id (C0/0D75 BRL ->16DC). This bumps the WRAM copy the ROM's readers
// see; the render's copy takes the bumped cells from it (field.c, CtFieldSceneMapFromWramRect after the call).
```

Above `static int pcSprite(uint8_t op) {`:

```
// The seven one-byte PC loaders that hardwire their char id instead of taking an operand. From the C0:5D6E
// jump table and each handler's immediate. Note: the mapping is not monotonic in the opcode (0x68 is Frog,
// 0x6A is Robo):
//   op 57 -> C0/41E4  LDA $6D / STA $8D / LDA #00      id 0  Crono
//   op 5C -> C0/41EC  ...     / STA $8E / LDA #01      id 1  Marle
//   op 62 -> C0/41F4  ...     / STA $8F / LDA #02      id 2  Lucca
//   op 6A -> C0/4204  ...     / STA $90 / LDA #03      id 3  Robo
//   op 68 -> C0/41FC  ...     / STA $91 / LDA #04      id 4  Frog
//   op 6C -> C0/420C  ...     / STA $92 / LDA #05      id 5  Ayla
//   op 6D -> C0/4214  ...     / STA $93 / LDA #06      id 6  Magus
```

Above `static const uint8_t* gEnemyRecTab; static int gEnemyRecLen;`:

```
// ---- Ops 0x81/0x82/0x83: the per-object WRAM the loaders write (C0/4476 / C0/4590 / C0/46DF, shared
// C0/4557) and the sprite gfx/palette allocators they feed. The battle staging (C0/0557) reads these bytes
// from the $7E image:
//   $1101,X = enemy id (C0/4564)          $1200,X = 0x7F constant (C0/4579; gfx bank)
//   $1201,X = header size byte (C0/476A)  $0C00/$0C01,X = 0x20 (C0/4571, word 0x2020)
//   $1B01,X = 1 solid marker (C0/46EF)    $1100,X = operand2 bit7 ? 6 : 5 (C0/47EC-47F4)
//   $0D00,X = ((slot&0xFE)<<4)|((slot&1)<<3), slot = (operand2&0x7F)+1 (C0/47AC-47C6), a 16-bit store; the low
//             byte is what C0/0557's screen-Y slot formula reads.
// All three consume a 5-byte sprite header [gfx, assembly, palette, anim, size]: op 0x81 -> $E4:F000 + id*5,
// op 0x82 -> $E4:F000 + (id+7)*5, op 0x83 -> the field enemy record $E4:F600 + id*10, bytes 0-4. From it:
//   $1380/$1381,X + $1300,X = asmPtrTable[byte1], addr16 + bank (C0/470C-4715)
//   $1400,X (word)          = byte2 * 24, the $E4-bank palette offset (C0/471A-4734; the CGRAM upload source)
//   $1480/$1500/$1580,X     = anim set byte3: (fp[i+1]-fp[i])>>2 / fp[i] / dp[i] (C0/473B-475D)
//   $1201,X                 = byte4 (size flags)
// Gfx allocator (C0/5C90 over $0920 set id / $0930 owner objX, heap cursor $71 from 0x8000): a slot already
// holding byte0 shares the owner's $1280 word (C0/478F); otherwise the first 0xFF slot is claimed, $1280,X
// keeps the cursor before the decompress (C0/4557), and the cursor advances by the LZ size of
// gfxPtrTable[byte0] (C0/47FE-4831). Monster ids >= 0xF8 skip the allocator and read $1280/$1200 straight from
// the gfx table (C0/477A -> C0/4845). Palette allocator: palAlloc7170 / palRelease734C below.
// Without a ROM image (CtSceneSetRomImage) fresh loads leave these bytes 0.
```

Above `static int gLegs = -1;`:

```
// ---- Frame legs switch (disasm/notes/frame_wiring.md) ----
// C0/A810's four per-object legs (C98A / A98A / AB45 / A9CD), the A88D edges' setup and teardown, C0/CA76's
// drain and C0/B271's draw pass are wired in CtSceneTick and gated here. They are one chain (the legs stage a
// frame into the four-slot arena, the drain commits it, C0/B701 in the draw pass frees the slot), so they go
// on together or not at all. On by default; `CT_FRAMELEGS=0` turns them off (`vmdiff-wmask-party3` grades
// that baseline). The field frame does not run while the overworld owns $7E:0B30-1B2F (`!inWorld`).
// The drain's raster deadline and the --vmdiff residual families (pinned by `vmdiff-framelegs-party3`) are
// in frame_wiring.md.
```

Above `static const struct { int kind, a, b; } kPalDispatch[12] = {   // kind 0 = fixed slot a; 1 = scan [a,b)`:

```
// ---- OBJ palette allocator, C0/7170 / C0/734C (disasm/notes/objpal_allocator.md) ----
// RAM map (obj-indexed tables are obj*2 strided):
//   $0B80..$0B87  8 slot owners; 0x80 = free, else the newest chain member's obj*2 (init C0/7155).
//   $0B00,X       sharer link PREV (toward the original claimer); 0x80 = nil. Never initialised
//   $0B01,X       sharer link NEXT (toward the newest joiner);    0x80 = nil. by the ROM.
//   $0F81,X       OAM palette attribute = (slot<<1)&0x0E. Not cleared on release: the release reads the
//                 slot back from it (C0/7361, C0/7373).
//   $1400,X       16-bit share key = paletteId*24.
//   $0154 bit7    the script owns the palette table: aborts both allocate and release. Cleared by C0/0BF2 on
//                 every location entry; set by op 0x33 (C0/3711), which the port does not implement.
// The dispatch is the 12-entry table at $7181..$7198:
//   99 71 | 12 72 | 17 72 | 1C 72 | 1C 72 | B4 72 | B4 72 | 1C 72 | 1C 72 | 1C 72 | 1C 72 | 1C 72
// The ROM has no bounds check (C0/717B ASL/TAX/JSR); class >= 12 would dispatch through the word at $7199.
// The port only emits {0..7, 0x80}, so that case is a tripwire below rather than a clamp.
```

Above `{ uint8_t* heap = (uint8_t*)m + 0x10000;`:

```
// ...and the sheet itself, where the JSL writes it (`$0303` = the cursor, `$0305` = 7F): the drain's blit reads the
// object's chips from `$1200,X` : `$1280,X` (C0/E687 for bank $7F), so a heap left empty hands the OBJ upload queue
// zeros or another room's bytes. MEASURED on the rule's cartridge, playthrough leg 63 (loc 087 after the overworld):
// `$7F:8020-E9BF` holds the room's sheets on the cartridge and was all zero in the port; the chips the drain staged
// at `$7F:3800` and the tiles C0/B1B2 uploaded from them (VRAM words 1400-17FF) differed accordingly
// (tools/field_objdata_cmp.py). The ROM's heap ends at $FFFF (C0/46CA: past it the machine halts). (THE SHEET IN THE HEAP)
```

Above `static void vmPosWordsMirror(Mem* m, int obj, int px16, int py16) {`:

```
// Ops 0x81/0x82, the NPC loaders: the same header consumption over the NPC header table. The claims matter for
// a later monster load (NPC palette slots 0..4 overlap the monster range 1..3; op-0x82 gfx sets take $0920
// slots and heap). 0x81 (C0/4476) is always ROM-direct: $1280/$1200 = the gfx table entry (C0/4518-4536; raw
// banks D2/D3, no allocator). 0x82 (C0/4590) allocates (JSR C0/5C90 at C0/4626 and the $71 advance).
// The position words a placement op stores ($1800/$1801 = X sub-pixel/tile, $1880/$1881 = Y): C0/4B74 (op 0x8B,
// X := tile*256 + $80, Y := tile*256 + $FF), C0/4C27 (op 0x8D, the script's raw words), op 0x8C (two locals).
// The init runner C0/5709 runs these ops at the load, so C0/B0E6's palette sweep (`LDA $1801,X / ASL`) sees
// every placed object's tile byte. Written here at the prescan, once, as the handlers do.
```

Above `static void vmPlacePrio(Mem* m, int obj, int tx, int ty) {`:

```
// Op 0x8C = C0/4BC3, op 0x8B's indirect twin: both operands index the locals $7F0200 (stride 2) and the low byte
// of each slot is the tile (`SEP #20 / LDA $7F0200,X`). It stores $1801,X / $1881,X and `$1880,X = FF`; $1800,X
// is not written, so X keeps its sub-position (tile*256 + the old $1800). No zero guard: tile (0,0) is placed.
// The placement ops' OAM priority pair (C0/4B98-4BBC op 0x8B, C0/4BFC-4C20 op 0x8C, C0/4C42-4C6C op 0x8D): with
// $0F80,X bit 7 (AUTO) the new tile's property planes give it (`LDA $7E7000,X / AND #40 / LSR / LSR / ORA #20`
// -> $D9 -> $0C01, the $7E7040 one -> $0C00; X = (y << 8) | x); without it the pair is left as it was.
```

Above `uint32_t X = 0x7E0000u + (uint32_t)obj * 2;`:

```
// The loader tail's four constant stores. Op 0x81 (C0/4476) falls into the shared descriptor walk whose tail
// is C0/453B-454F; op 0x82 (C0/4559), which op 0x83 enters at C0/4557, repeats them at C0/4571-458A:
//   453B/4571  LDA #2020 / STA $0C00,X     the OAM priority pair
//   4543/4583  LDA #00   / STA $1680,X     no anim mode
//   4548/4588  LDA #00   / STA $1681,X     no phase
//   454D/457E  LDA #01   / STA $1600,X     facing 1 = down (an NPC with no FACE op faces down)
```

Above `if (mode == 4 && gRomImg && gRomImgLen >= 0x250000) w8(m, 0x7E01E3, CtRomByte(gRomImg, gRomImgLen, 0x24F000 + `:

```
// ...and the sheet's id the arm hands C0/5C90 in the direct page: C0/4620 `LDA $E4F023,X / STA $E3 / JSR C0/5C90` (op
// 0x82's arm; D = $0100, so $7E:01E3). It outlives the load -- and the ROM reads it back: the overworld's dust wave
// C2/7759 takes its phase from the word at `$0022,X` with X left at $01C0, i.e. $7E:01E2 (world.c owBg3WaveTick), so
// 2300 A.D.'s dust begins where the last sheet loaded on the field left it. MEASURED on the rule's cartridge,
// playthrough leg 48: `$01E2` 03 25 on row f6181 and 03 61 on f6183 (C0:4626), the world entered on f6444 and the
// wave stepping the word by 4 from 6103; the port's page kept 8003 and its dust never met the cartridge's (1351 px a
// picture; leg 132, seeded on the world, the same).
```

Above `static void pcSlotArmCommon(Mem* m, int obj, CtVmActor* a) {`:

```
// The PC loader C0/448D (ops 0x57/0x5C/0x62/0x6A/0x68/0x6C/0x6D via C0/41E4-4214, and op 0x80's three in-party
// arms C0/42B5 / 4329 / 43DC): the same descriptor walk as the NPC loader over the seven PC records at
// $E4:F000 + id*5 (obj_load.c's ctPcLoad shares ctLoaderWalk with CtObjLoad), then its own tail: the graphics
// pointer comes straight from the 3-byte table ([$AF],Y at C0/4529; a PC's sheet is resident, so no C0/5C90 and
// no decompress), and C0/453B-454D store $0C00/$0C01 = $20, $1680 = 0, $1681 = 0, $1600 = 1. It does not write
// $1B01 (three NOPs at 4498-449A); the party arms set that byte. The frame legs read these tables.
// C0/42A1-42AD (slot 0) / C0/4315-4321 (slot 1) / C0/43C8-43D4 (slot 2): the three party arms' common prologue,
// the same three stores, run before the shared `JSR C0/448D` tail on every PC load:
//   42A1 STZ  $1C80,X            object (bit1) and map (bit0) collision off for a party member
//   42A6 LDA #01 / STA $1A81,X   the script visibility byte
//   42AB LDA #01 / STA $1B01,X   solid = 1 (a PC blocks other movers' C0/5B95 scan)
```

Above `static void pcLoaderIdStores(Mem* m, int obj, int id) {`:

```
// The two stores every PC load makes before its party test (vm_ops_party.c's ctVmPcLoad has both):
//   41E4/41EC/.../4214 `LDA $6D / STA $8D+id` (the fixed-char ops) and 422A-4268 the same through op 0x80's
//   seven-way `CMP #n` chain (no default arm: an id > 6 stores nowhere)
//     -> $018D+id = this object's X, the char -> object table op 0xD3 reads (C0/3933 `LDX $D9 / LDA $8D,X`);
//   4295 (not in the party) / 42B0 / 4324 / 43D7 (slots 0-2) `LDA $D9 / STA $1101,X`
//     -> the object's char id, which op 0xD4 (C0/394E) compares for each party-object slot.
```

Above `static void pcPlaceDefault(Mem* m, int obj, CtVmActor* a) {`:

```
// C0/42B8-430F: the lead PC's arrival arm, run by the slot-0 branch of the PC loader after the C0/448D tables.
// It places the lead on the location loader's arrival bytes and finally overwrites the tail's `$1600 = 1`
// with the arrival facing:
//   42B8 LDX $6D / LDA $02 / STA $1801,X / LDA $03 / STA $1881,X   the arrival tile ($0102/$0103)
//   42C4 STX $0B89                                                    the lead's object offset
//   42C7 REP / LDA #0008 / STA $0D00,X / LDA #0000 / STA $1700,X
//   42D7 LDA $1000,X / AND #80 / ORA #01 / STA $1000,X               cadence 1, pause bit kept
//   42E1 LDA $04 / AND #03 / STA $1600,X                             facing = $0104 bits 0-1
//   42E8 LDA $04 / BIT #08 / BNE -> $1880,X = $7F  else $FF           Y half-tile
//   42FA LDA $04 / BIT #04 / BNE -> $1800,X = $00  else $80           X half-tile
// The host derives the arrival pixel from the same $0104 bits (field.c, the pendKind path).
// pcPlaceDefault: the five stores of the default placement from the arrival bytes. The ROM has them twice: in
// the lead's arm (C0/42BA/42C1/42E1/42E8/42FA) and in the follower arm's no-leader branch (C0/438A-43BD).
// $0102/$0103 are the arrival tile (the high bytes of the 12.4 words), $0104 bits 0-1 the facing, bit 3 the
// Y half-tile and bit 2 the X.
```

Above `static void pcFollowerSlotArm(Mem* m, int obj, CtVmActor* a) {`:

```
// C0/4356-4386: the follower arm's tail of the PC loader, run by the slot-1 (C0/4310) and slot-2 (C0/43C3)
// branches after the C0/448D tables, where the lead's branch runs its arrival arm:
//   4356 STZ $AB / 4358 STZ $AC / 435A STZ $AD      the three party ring cursors ($01AB head, $01AC and
//                                                   $01AD the two follower reads): the velocity ring
//                                                   restarts empty on every PC load
//   435C LDA $97 / 435E BMI ->438A                  no leader ($0197 bit7) -> the default placement arm
//   4360 REP #20 / AND #00FF / TAX / 4366 LDA $1800,X / 4369 LDX $99 / 436B STA $1800,X
//   436E LDX $97 / 4370 LDA $1880,X / 4373 LDX $99 / 4375 STA $1880,X
//   4378 STZ $1900,X                                 (16-bit: $1900 AND $1901)
//   437D LDX $97 / 437F LDA $1600,X / 4382 LDX $99 / 4384 STA $1600,X    the lead's facing, 8-bit
// So a follower is loaded on the leader's tile, facing the leader's way, with no velocity and an empty trail.
// The 16-bit `LDX $97` reads at 436E/437D are taken as the byte $0197 (as move.c ctPcLoadSlot does): $0198 is
// 0 in every state the engine can produce.
// Before that tail, between C0/448D's tables and 4356, the slot's own block; the two slots differ only in their
// constants (vm_ops_party.c ctVmPcLoad's PS[] table is the --sweepops-graded copy):
//   432C LDX $6D / LDA $78 / BEQ / LDA #02 / STA $78 / STZ $1601,X          (43DF, the same)
//   4339 STX $0B8A                        slot 2: 43EC STX $0B8B (16-bit: the next byte is zeroed too)
//   433C REP / LDA #0020 / STA $0D00,X / LDA #0020 / STA $1700,X            slot 2: 0028 / 0040
//   434C LDA $1000,X / AND #80 / ORA #01 / STA $1000,X                      the period 1, the pause bit kept
```

Above `static void vmOpF0Arm(Mem* m, uint8_t v) {`:

```
// C0/3CD0: op 0xF0's timed arm (operand low nibble != 0):
//   3CDD STA $1C / 3CDF STA $1D     rate and countdown = the low nibble
//   3CE1..3CE9 LSR x4 / STA $1B     target brightness = the high nibble
//   3CEB LDA #02 / TSB $18          arm the ramp (the bit C0/0C76 tests and op 0xF2 waits on)
// (The immediate arm, low nibble 0, is `STA $19` alone and touches none of these.)
```

Above `w16(m, X + 0x0D00, (uint16_t)(((slot & 0xFE) << 4) | ((slot & 1) << 3)));`:

```
// 47AD REP #20 .. 47C6 STA $0D00,X: a WORD -- `$0D01,X` is the attribute half the template ORs into every piece (C0/CD47
// `$0F81,Y | $0D01,Y`): the name table bit and the flips. MEASURED on the rule's cartridge, playthrough leg 45 (loc 0D9,
// objects 18 and 19 after the load on f50): `$0D25` / `$0D27` read 00 on the cartridge; the port stored the low byte
// only and kept the last room's 80 / 7E -- object 18 drawn upside down in the OAM mirror (attribute B2 for 32,
// tools/field_objdata_cmp.py). (THE SLOT IS A WORD)
```

Above `static void ctAnimSyncActor(CtVmActor* a, const uint8_t* w, int x) {`:

```
// The renderer's view of an object's scripted animation, derived from the bytes the anim family writes
// ($1780/$1781/$1680/$1681/$1301,X and $7F0B01,X); used by the WRAM seed and after every anim op, so the C
// fields always agree with the image. The mode is $1780,X alone, as the ROM's consumers branch: C0/CB3A picks
// $1781 when it is 2, else $1680; C0/CBF2 short-circuits mode 3 to $1301 (anim_drain_cad9.md sec. 4).
// $1680 = $FF is the 'no anim' marker C0/2F87 writes, surfaced as -1. animBusy is for C-side readers only; the
// VM's completion test is the byte, in CtVmAnimFamily (C0/2EA2).
```

Above `static void vmOp8E(Mem* m, CtVmActor* a, int obj, uint8_t v) {`:

```
// Op 0x8E (C0/4C74): the sprite-priority byte. `4C7C STA $0F80,X` stores the operand, then BIT #80 picks the
// arm. AUTO (bit 7, C0/4C83-4CB6): X = ($1881,X << 8) | $1801,X, the foot tile's index into the property planes;
// $0C01,X := (($7E7000,X & #40) >> 2) | #20 (via $D9, 4CA8) and $0C00,X := (($7E7040,X & #40) >> 2) | #20 (4CA3).
// FIXED (C0/4CB7-4CD4): $0C01,X := op & #30 (4CBB); $0C00,X := (op << 4) & #30 (4CC6). Both arms end
// `$0F01,X := #FF / STZ $1601,X`. $0F80 bits 2-3 pick the OAM write group (C0/B334), $0C00/$0C01 the two halves'
// OBJ priority (C0/CE84/CE8F); src/render/oam.c reads those bytes.
```

Above `static int vmSharedOp(Mem* m, const uint8_t* B, int hdr, int addr, int obj, CtHRet* h) {`:

```
// The shared bodies with no C mirror, one dispatch for both runners of this file (step() and the init pass runFunc).
// Each is move.c's body (CtFieldRunnerOne calls the same function; --sweepops checks it against the ROM). The init
// runner C0/58ED dispatches through the same table C0/5D6E as the event runner and ignores the carry, so runFunc
// takes the same bodies (disasm/notes/live_vm_op_gaps.md). `B` is the body, `hdr` its header length (the ROM's IP
// is body offset + header). Returns 1 if the op was one of them (*h = IP, carry).
```

Above `static int gOpCostOn = 0, gOpCostMode = 0;`:

```
// The object pass's CPU time. While a location load runs its scripts' init (C0/5709) and obj0's slot 1 (C0/595C),
// every op they dispatch is priced as the ROM runs it -- the runner's dispatch (CT_VM_DISPATCH) and the handler's arm
// on the WRAM it reads (field_cost.c ct_vm_op_cycles) -- into g_ctLzSpriteCycles, the load's object-pass clock.
// gOpCostWhy names the first op priced on a path the walk does not decide. The host turns pricing on
// (CtSceneLoadOpsPriced), independently of the sound sink: the ops are CPU work whether or not an SPC listens.
```

Above `else if (op == 0x16) { int li = B[addr + 1]; if (B[addr + 3] & 0x80) li += 0x100; if (!cmp_(r8(mem, GLB + li),`:

```
// Op 0x16 = C0/63E6, five bytes `16 [idx] [val] [mode] [skip]`:
//   63E8 LDA $7F2001,X -> $D9   the flag index          63EF -> $DB   the value/mask
//   63F6 operand 3 = the mode; 63FA BPL picks the arm, and bit 7 set does 640A ORA #0100, so the flag
//        comes from $7F:0100+idx instead of $7F:0000+idx.
//   6433 JSR ($6467,X) with X = mode*2: eight comparators, CLC = holds / SEC = jump --
//        6487 ==, 648F !=, 6497 >, 64A1 <, 64A9 >=, 64B5 <=, 64BF AND, 64C7 OR (C0/64B3 = CLC).
//   6349, the jump arm, counts the skip from the skip byte: the target is addr+4+skip.
```

Above `else if (op == 0x81) { a->sprite = B[addr + 1]; a->defined = 1; a->solid = 1; a->moveMode = 3; a->dead = 0;   `:

```
// Note: the NPC/monster loaders (C0/4476, C0/4559+4590, C0/46DF) do not touch the visibility byte $1A81;
// its only indexed writers are the PC loader's in-party arms (C0/42A6/431A/43CD), C0/4CD9 (the
// 0x90/0x91/0x7E/0x7C/0x7D tail) and C0/6264 (op 0x0A). So a preceding hide (op 0x91) stands.
// They do rewrite $1100, which is all op 0x0A's kill changes besides $1A81 (C0/6254: $1100 = 80, $1A81 = 00),
// so a load op after a kill puts the object back in the queue, still hidden. `dead` is the port's name for
// that $1100 bit 7, so every load op clears it.
```

Above `int off = (op == 0xA8) ? B[addr + 1] : vmSlotTarget(mem, op, B[addr + 1]);   // 55A4-55A8 / 5609-5610`:

```
// The ROM's body, as step() runs it -- the load's init pass calls the same handler. One decline only, the target's
// `$1100,X` bit 7 (55A9 `LDA $1100,X / BMI ->5600`); no test that either object has been placed: the heading comes
// from the tile bytes `$1801/$1881` as they stand (the load fill's, C0/571A, on an object its fn0 has not placed
// yet), or on the same tile from the low bytes `$1800/$1880`, through C0/ABA2 and 55F0 `LDA $F700,X / STA $1600,X
// / STZ $1601,X`. MEASURED, the rule's cartridge, playthrough leg 137 (loc 1A7, object 12, fn0 `A8 14` before its
// `8C`): `$1618` = 00 two frames after the load made the object; a placed-objects test left the default 01 here and
// the frozen figure faced the camera for the whole scene (268 px, 2838 frames).
```

Above `static int ssParked(const CtSS* s) { return s->waitObj >= 0 && s->callAddr >= 0 && s->addr == s->callAddr + 3;`:

```
// The caller's wait latch is $7F0980,X, one byte per object, read only by op 0x04/0x07 (C0/6109 `LDX $6D / LDA
// $7F0980,X / BEQ ->611A` the fresh arm, else BRL ->61A7 the poll arm). The install parks $1180 on the call's own
// byte (61A4 `TYX / CLC`), so the poll runs only while the IP sits there. A higher-priority call that pre-empts the
// waiter (C0/6168-616D: `$7F0580,X` := $1180) runs its function with the latch still 1; the RETURN lands back on the
// 04, which polls again. waitObj is the port's latch; "parked" = the IP is just past the call (the port advances
// past it), so a pre-empted waiter runs its new function and polls only after coming back.
```

Above `int camReqX, camReqY, camLeadX, camLeadY, camHaveLead;`:

```
// The camera (field_camera_unification.md part G). The VM keeps the DP=$1D00 scroll ($1D0A/$1D0E coarse +
// $1D93/$1D96 phase = camPx) every frame via CtSceneCameraTick (99DE gate -> 91AC seek/auto -> 93E1 commit).
// These are this frame's input from field.c, set via CtSceneCameraInput before CtSceneTick: camReqX/Y = the
// post-collision scroll request (1/16 px signed, 881E's $1D2E/$1D30 after 88EE+8A6D), 0 when not exploring or
// blocked; camLeadX/Y = the lead's foot world position (px) at the start of the frame, before the host moves
// it (the 99DE deadzone reads these).
```

Above `int folLeadP[2], folLeadSeen;               // the lead's last-pushed 12.4 position: the push is gated on the`:

```
// Party conga line: the ROM's velocity ring (disasm/notes/party_follower_ring.md), kept at the ROM's addresses:
// $7F:0C00 (velX) / 0C80 (velY) / 0D00 + 0D80 (the pre-adjust velocity pair, which picks the facing) / 0E00 +
// 0E80 (the two OAM priority flags) / 0F00 (the terrain-shape byte), 0x80 entries. Write head $7E:01AB, read
// cursors $7E:01AC (member 2) and $7E:01AD (member 3), chained: member 3's gap is measured against member 2's
// cursor. The PC loader clears all three. The host fields below are what the ROM keeps elsewhere or render state:
```

Above `int sndWait;                 // frames still to lose before the resume tick`:

```
// The song-upload freeze (song_load_freeze.md sec. 6). A sound op's `JSL $C7:0004` is synchronous: the main
// loop parks until the SPC has echoed the last unit, while the NMI keeps counting frames. The sink prices the
// JSL; the tick then suspends after the posting visit and resumes in the frame the JSL returns in, with the same
// queue (the ROM's queue was built before the JSL). The runner's raster gate C0/5A5D (`CMP $69`) reads the fixed
// virtual beam V = 0 (see docs/DECISIONS.md, the zelda3 model), so the return frame runs the rest of the queue.
```

Above `int xfer, xferStyle, xferStep;`:

```
// The $0117 bit-5 service, C0/1770-188B (disasm/notes/field_tile_copy_e5.md). C0/0C76 -> C0/16DC -> C0/1770 takes
// a bit-5 request (op 0xE5's, or op 0xD8's with bit 0) at the start of the frame after the op and holds the main
// loop for several frames in its own EC60 waits, so no WRAM byte records where it is; the port keeps it here:
// 1 = the align loop C0/1781-178E (885A + a whole event frame per step until $0138 clears; that frame then runs
// `1790 JSR C0/AF4E` and FD/FFF7), 2 = the style branch's frames (C0/179A on $0145: only C0/00DE runs), 3 = the
// frame the branch returns into (C0/00A7 on: 881E .. 00BF, without C0/0097, C0/18D9 and C0/0C76).
```

Above `int locChange;               // the pending change committed (C0/0C9A, CtSceneExitCommit): the main loop`:

```
// from C0/0094, between the load and the first main-loop frame). Its body is
// `INC $19 / [STZ $1F] C0/881E / C0/00BF / C0/EC60`: it runs the 00BF legs
// (scheduler C0/59D9, C0/5A46, camera C0/A810, anim drain C0/CA76) and none of
// the main loop's own: no joypad latch (C0/0097), no box machine (C0/1F87),
// no C0/0C76 (so no $0119 fade ramp and no $0117 drain).
```

Above `static void ctSetDc(CtScene* sc, int obj, int v) {`:

```
// $1001,X, the cadence countdown. The queue build tests and decrements it (C0/59F0-59F6), every enqueue arm
// reloads it from the period $1000,X (C0/5A1F / 5A2B / 5A40), op 0x87 re-arms it (C0/488B) and nine routines
// STZ it (C0/31AA, 3264, 3301, 3386, 340D, 34D9, 352C, 5B1B, 5B5F) to mean "eligible next build". `st[].dc`
// shadows it.
// Not closed: the period lives in `moveAnim`, not in $1000; the fresh-spawn default 4 is never stored, so
// $1000 is authoritative only on a WRAM-seeded scene.
```

Above `if (op == 0x87) {`:

```
// Op 0x87, script speed, C0/4876 (m=1 x=0):
//   4876: INY / TYX / LDA $7F2001,X      ; the operand
//   487C: LDX $6D / INC A / STA $D9      ; $D9 = operand + 1, in 8-bit (0xFF wraps to 0)
//   4881: LDA $1000,X / AND #80          ; keep only the pause bit
//   4886: ORA $D9 / STA $1000,X / STA $1001,X
//   488E: TYX / INX / SEC / RTS          ; IP +2, SEC = the runner keeps going
// The second store (C0/488B) re-arms the live countdown: the queue build (C0/00C1) runs before the runner
// (C0/00C4), so the countdown was already reloaded from the old period this frame and the new one must
// replace it. A carries the pause bit into both stores, unmasked, as in the ROM.
```

Above `int po = vmSlotTarget(m, op, B[addr + 1]) / 2;            // tile x/y -> op2/op3`:

```
// The operand is a party slot into $0197. C0/65EB is op 0x21's handler with one instruction inserted:
// `65EF LDA $7F2001,X / 65F3 TAX / 65F4 LDA $97,X / 65F6 BRA ->65B2`, where 65B2 is 0x21's `TAX / LDA
// $1801,X`. So 0x21 takes a raw object offset and 0x22 the offset at $0197 + operand (DP = $0100); the
// party objects need not be consecutive. The operand is the already-doubled slot index.
// The tile is the high byte of the words as the pass finds them (C0/65B2-65BA), i.e. last frame's commit:
// the frame's own step lands later, at C0/A810 (C0/00D3). The host's new position goes to fx/fy before the
// tick and reaches the WRAM words only at the tick's A810 mirror, so these bytes match the ROM's.
```

Above `else if (op == 0x90 || op == 0x91 || op == 0x7E) {`:

```
// SHOW / HIDE / REMOVE share one tail, C0/4CD9, which writes $1A81,X:
//   op 0x90 SHOW   C0/4CD5: LDX $6D / LDA #01 / STA $1A81,X / TYX / INX / CLC / RTS
//   op 0x91 HIDE   C0/4CE0: LDX $6D / LDA #00 / BRA ->4CD9
//   op 0x7E REMOVE C0/4CE6: LDX $6D / LDA #80 / BRA ->4CD9
// $1A81 is the script visibility flag that the activation pass tests (C0/A894 `LDA $1A81,X / BEQ ->A910 /
// BMI ->A910`: hidden or removed -> not activated). $0F00 is the per-frame latch A810 derives from it and the
// camera window. The port's `draw` holds the same three states (0 shown / 1 hidden / 2 removed).
```

Above `int start = c & 0x0F, len = B[addr + 2] | (B[addr + 3] << 8), nbytes = len - 2;`:

```
// The blob is a CGRAM-shadow write per palette slot, for any object. C0/49F8: $DB = 0x80 + ($0F81,X >> 1) * 16
// (the slot's first CGRAM entry), $DD = 2 * ($DB | (cmd & 0x0F)); the script word at ip+2 minus 2 = the byte
// count; MVN copies the bytes from the script (ip+4) to $7E:2200+$DD (4A25-4A34) and again to $7E:2000+$DD
// (4A35-4A43). Every object sharing the slot sees the colours. The two MVNs are the shared body's (move.c
// CtVmColorFx); this arm keeps the C mirror.
```

Above `static const uint8_t* mvTab;                       // [0x400 atan32x32][0x100 face][0x140 sin]`:

```
// ---- Mover (C0/4E73-5215 handlers, C0/ABA2 angle, C0/ACFD step) ----
// Position units: 1/256 tile (16 units = 1 px). A step lasts $1A01 frames (the ticket), each frame adding
// (mspd * comp[angle]) / 256 units per axis, comp = the C0/F800 sine table (signed, |127|; X reads
// sin[(angle+0x40) & 0xFF], see mvComp). Target-tile ops re-aim and start a new step each script visit with
// ticket = the actor's $1000 script speed; 92/9C take the ticket from the operand.
```

Above `static int mvAngle(int dx, int dy) {               // C0/ABA2: quadrant split + 32x32 atan`:

```
// Note: a second port of C0/ABA2. The other, CtMoveDirAngle (src/render/oam.c), is what move.c calls and what
// --sweepaba2 checks: it reads the bytes the callers stage at $01F0-$01F3, models the routine's WRAM side
// effects and branches on an unsigned borrow. This one takes deltas already computed in the tile domain
// (`tgtTile - curTile`, see the op-0xA0 arm). The suite covers it indirectly; no check compares the two ports.
// The deltas must be differences of the tile BYTES (vmTileByte): ABA2 subtracts 8-bit values and branches on the
// borrow (`LDA $F3 / SEC / SBC $F1 / BCC`, `LDA $F2 / SEC / SBC $F0 / BCC`), so an object past the coordinate's wrap
// (tile FC) aims at tile 03 the long way round -- 03 - FC borrows, |dx| = F9 -- and not 7 tiles to the right.
```

Above `static void vmTicketPublish(CtScene* sc, int obj) {`:

```
// The step ticket's byte. The live ticket is `sc->cycles`; the ROM's is `$1A01,X`, stored by the arms (4FD2 / 5113 /
// 52AD ... `STA $1A01,X`, C0/305D's 3092 / 30A2), the stops (`STZ $1A01,X`: 3529, 32FE, 5B5C, 6034 ...) and C0/A810's
// integrators (AA18 / AB0D the decremented ticket, AACE the jump's, AA90 / AAA0 / AAB5 / AAC3 the clamp's zero). The port's
// logic reads `sc->cycles`, never the byte (the ROM's readers 4D0D, 4FF1, 5217, AA11, AB06 ... are ported on it); the byte
// is published at the same stores so the WRAM holds the ROM's value on every frame. MEASURED, playthrough leg 121 (loc
// 196, f2735-): Lucca's `95` toward a party slot snaps through C0/30B3 (`$1A07` := 01, 314B) and C0/AAFD takes it back to
// 00 on the same frame (writer C0/AB10 on the cartridge); the port's integrate left the 01 in WRAM to the next load.
```

Above `static void mvIssuePrio(CtScene* sc, int obj, int vx, int vy) {`:

```
// The step issue's registers, committed once on the velocity ACFD finally publishes (not per attempt): $1900/$1980
// (C0/AF1F/AF24; a walled step stores zero), then the op's `JSR C0/5614`, the idle/walk/run selector on
// |$1900|+|$1980| that every move op runs after ACFD (13 sites: 4EC0 4FA5 4FE3 5037 507D 50E4 5122 527B 52B9
// 53C4 5409 54B0 54EE). It writes $1680 = 1 (walk) with $1681 = $1601 = 0 unless already walking, or $1680 = 0
// when the velocity is zero. `anim` = 0 for op 0xA0, whose issue path has no 5614.
// mvIssuePrio: ACFD's OAM priority pair (AD85-ADE8 / AE06-AE25 / AED5-AF15) on the published velocity: the cell of
// the tentative position ($1800 + $DD, $1880 + $DB, the high bytes, `AND $1D1E` 16-bit), then with $0F80 bit 7 (AUTO)
// the two property planes -- not crossed like the placement ops': $0C01 from $7E7040, $0C00 from $7E7000
// (ADBD-ADD2) -- else the byte's nibbles ($0C01 = p & 30, $0C00 = (p << 4) & 30, ADD7-ADE8). A zero velocity never
// reaches the block (AD73 BEQ ->ADEB) and a walled one stores zero past it (AF27).
```

Above `static int mvRandAngle(Mem* m) {`:

```
// C0/FE00 (all 256 bytes): the random angle table ACFD reads when a mover hits a solid map tile, its random
// bounce off walls (AE27). AE2B `LDX $F8` under SEP #$10 indexes all 256 entries.
// The cursor `$F8` is $7E01F8 (DP = $0100 in the field engine, as for $0168 and $0171):
//   AE27  SEP #10
//   AE29  INC $F8          <- the cursor advances first
//   AE2B  LDX $F8
//   AE2D  LDA $FE00,X      <- so the index is the post-increment value
// A never-reset global shared by the C0/ACFD wall bounce and op 0x7F (C0/6D09), seeded at each load from the
// play clock (C0/0C70), so it lives in the WRAM image.
```

Above `int CtVmSolidMoverGate(const uint8_t* ram, int mover2) {`:

```
// ---- C0/5B95, the object-solid test (objects only; it reads no map tile) ----
// A mover with collision enabled ($1C80 bit1) is blocked when another solid object sits in the box ahead.
// The gates are exported because --sweepsolid checks C0/5B95 against these functions.
//   5B95: STZ $EA / LDX $6D
//   5B99: LDA $0F00,X / BNE ->5BA0      the mover's activation latch; 0 -> 5B9E CLC / RTS
//   5BA0: LDA $1C80,X / BIT #02 / BEQ   the object-collision bit; clear -> the same CLC / RTS
//   5BA9: LDA $1600,X / ASL A / STA $D9 the heading, from the facing byte
//   5BBD: LDA $7F2000 / ASL A / TAX     the scan starts at the last object and walks down
//   5BC3: LDA $0F00,X / BNE ->5BD2      the candidate's activation latch
//   5BD5: LDA $1100,X / BMI ->5BC8      class bit7 = an unloaded slot
//   5BD7: CPX $6D / BEQ ->5BC8          itself
//   5BDB: LDA $1B01,X / BIT #01 / BEQ   not solid
//   5BE6: JSR ($5BF2,X)                 the per-heading distance box; carry set = blocked
```

Above `int CtVmSolidBoxAt(int mx, int my, int cx, int cy, int carry0, int heading) {`:

```
// C0/5BFA / 5C20 / 5C47 / 5C6D, the per-heading distance box. `5BE6 JSR ($5BF2,X)` picks one of the four by
// `$1600,X * 2` (the facing byte, not the move angle). `$DB`/`$DD` hold the mover's $1800/$1880, latched
// 16-bit at 5BB1/5BB6.
//
//   5BFA up     LDA $1880,X / SBC $DD / BPL rej / EOR #FFFF / CMP #0100 / BCS rej   then the X axis
//   5C20 down   LDA $1880,X / SBC $DD / BMI rej /             CMP #0100 / BCS rej   then the X axis
//   5C47 left   LDA $1800,X / SBC $DB / BPL rej / EOR #FFFF / CMP #0100 / BCS rej   then the Y axis
//   5C6D right  LDA $1800,X / SBC $DB / BMI rej /             CMP #0100 / BCS rej   then the Y axis
//   cross axis  LDA .. / SBC .. / BPL +3 / EOR #FFFF / CMP #0100 / BCS rej
//   5C43 rej    SEP #20 / CLC / RTS        accept: SEP #20 / SEC / RTS
//
// Three asymmetries, kept as the ROM has them:
//  (1) The primary axis is half-open and the two halves differ by one. On the up/left arms the reject is
//      `EOR #FFFF` -> `CMP #0100`, and ~A = |A|-1, so it accepts |d| <= 0x100; on down/right there is no EOR
//      and it accepts d <= 0x00FF. The cross axis has the same split from its own `BPL +3 / EOR`.
//  (2) The first SBC runs on the carry left by `5BD7 CPX $6D` (nothing between touches C), so C = (cand >
//      mover): a lower-index candidate measures one subpixel further away.
//  (3) The second SBC always runs with C = 0 (the last flag-setter is the primary axis's `CMP #0100` with its
//      BCS not taken), so the cross-axis delta is always -1.
// $1800/$1880 are 12.4 fixed point: #0100 = 16.0 px. The core takes the coordinates and the carry, so the live
// mover can pass its own position and --sweepsolid the ROM's $1800/$1880, through one copy of the rule.
```

Above `int CtVmSolidScan(const uint8_t* ram, int nobj, int mover2, int heading,`:

```
// ---- C0/5B95's scan loop ----
//   5BBD: LDA $7F2000 / ASL A / TAX      X starts at nobj*2, one past the last object
//   5BC3: LDA $0F00,X / BNE ->5BD2       the candidate gates (CtVmSolidCandGate)
//   5BC8: DEX / DEX / BNE ->5BC3         ...and the loop exits at zero
//   5BCC: REP #10 / LDY $C7 / CLC / RTS  nothing blocks
// So the ROM probes the slot one past the array (a real read of live WRAM) and never tests index 0 (the
// controller object), which can never block a mover.
// `pos` supplies positions; NULL reads the ROM's $1800/$1880 (what --sweepsolid and npcSolidTile use).
```

Above `static int npcSolidTile(const CtScene* sc, int obj, int heading) {`:

```
// Note: the positions are the committed $1800/$1880, not the live sc->fx/fy. The ROM's nine `JSR C0/5B95`
// sites sit in the move-op bodies, inside the event VM at C0/00C4, while $1800/$1880 are written only by
// C0/A810's integrate arms, later, at C0/00D3 (C0/ACFD writes velocity and the ticket, never the position).
// So the test reads the previous frame's committed positions for every object. CtSceneTick runs the scheduler
// before the integrate and the commit, so the bytes hold what the ROM has there.
```

Above `static int mvCrossesSolid(const CtScene* sc, int obj, double staleX) {`:

```
// Does the current step land on a solid map tile (ACFD's $7E7040 bit-7 test)? C0/AD81-ADB4: `$DF = $1800,X + $DD`,
// `$1880,X + $DB`, the position the step would reach, and the tile under it, `(Y high << 8 | $E0) & $1D1E`, read
// `LDA $7E7040,X / BMI ->AE27`; the random angle's retry tests its own landing the same way (AEB7-AEE1 -> AF27). The
// test runs on every issue, the object's own tile included (no "did the step change tiles" gate). Only a step with
// no velocity skips it (AD5F-AD73: $DD = 0 and $DB = 0 -> ADEB).
// Note the retry's stale high byte: the first test sign-extends dx into $DE on both arms (AD63-AD6F), the retry only
// for a nonzero dx (AE97-AEA5). A zero dx goes AEA7 `LDA $DB / BEQ` -> AEAB with $DE untouched, and AEBF's 16-bit
// `ADC $DD` adds the first heading's sign: FF00 when that dx was negative, so the probe lands a whole tile left of
// the step. `staleX` carries it (-16 px or 0).
// The cell is the landing position's two tile bytes under the map's masks, AD93-AD9E: `SEP #20 / LDA $E0 / REP #30 /
// AND $1D1E / SEP #20 / TAX` -- A's low byte the new X's tile, its high byte still the new Y's, the 16-bit AND with $1D1E
// (the columns' mask) and $1D1F (the rows'). So a mover outside the map tests the cell its coordinates wrap to: the
// kitchen's hidden cat stands at tile (FF, FF), which is the 64x64 map's solid corner (3F, 3F) -- every visit of its chase
// walls, draws a random angle (AE27 `INC $F8`) and stalls, four frames apart, and the room's other movers get later
// entries of the noise table for it. MEASURED, playthrough leg 03 (loc 001): `$01F8` 1D 1F 20 21 .. on the cartridge.
// (An image with no masks -- a host that never ran the load -- keeps the cell as it is.)
```

Above `static void mvForceIdle(CtScene* sc, int obj) {`:

```
// C0/568B, the move-op family's arrival / decline exit, forces the auto anim idle:
//   568B LDX $6D / LDA $1780,X / BEQ ->5693 / RTS      mode != 0: the script owns the anim, nothing
//   5693 LDA $1680,X / CMP #00 / BEQ ->56A5             already idle: nothing
//   569A LDA #00 / STA $1680,X / STZ $1681,X / STZ $1601,X   idle (anim 0) + step/timer reset
// Called from the seven move-op exits C0/4E85 4F9C 502D 50DB 5273 53BB 54A8 (anim_rate_c98a_5614.md).
```

Above `static int mvArriveSnap305D(CtScene* sc, int obj, int anim) {`:

```
// C0/5265-5271 + C0/527B: the `$1C81,X` bit-1 arm of the move-toward-actor body (C0/5228), shared by ops
// 0x94/0x95 and, through C0/354F/5410, by 0xB5/0xB6. Reached only once the mover is adjacent: instead of
// stopping a tile short (the 5273 `JSR C0/568B` arrive path) the ROM calls C0/30B3, which steps one pixel on
// both axes at once toward the target's exact pixel and arms `$1A01` = `$7F0B00` = 1, and on its SEC return
// runs `527B JSR C0/5614` (the idle/walk/run selector) before yielding with the IP unchanged.
// Returns 1 = still snapping (yield, IP unchanged), 0 = aligned (the caller takes the 5273 arrive arm).
// Note: the live ticket is `sc->cycles`; the $1A01,X that 30B3 stores is read back here and not maintained
// afterwards.
// C0/305D, the $1C81 bit-0 arrival snap. One gate, five handlers: `LDA $1C81,X / BIT #01 / BEQ / JSR C0/305D / BCS`
// at C0/4F90 (0x96), C0/50CF (0x97), C0/501E (0x9A), C0/5158 (0xA0) and C0/51DC (0xA1). It tests the sub-tile nibbles
// and sets both velocities in one call:
//   305F STZ $1900,X / STZ $1980,X          ; clear both
//   3065 LDA $1800,X / AND #F0 / CMP #80    ; X sub-tile at the centre?
//   306E   (yes) LDA $1880,X / AND #F0 / CMP #F0 -> equal: CLC RTS = snap complete
//   3079   (no)  BCS -> 3082 LDA #F0 (-1px) else 307B LDA #10 (+1px) -> $1900,X
//   3089        then the same Y test -- 309B $1980,X = +10 / 30A7 = -10
//   3092/30A2   LDA #01 / STA $1A01,X / SEC RTS   ; ticket 1, carry set = keep snapping
// So the step is diagonal: X and Y correct together on one visit. Returns 1 = stepped (the handler yields, IP
// parked), 0 = on the tile's centre-bottom (the handler completes). After the SEC, 0x96/0x97 re-anim (JSR C0/5614)
// before `TYX / CLC`; 0xA0 goes straight to `516A TYX / CLC / RTS`.
```

Above `static uint8_t gUnplMover[64];`:

```
// An object no script placed still has the position its init gave it -- `$1800,X` / `$1880,X` = FF00 (C0/57CE's fill) --
// and the ROM's movers have no "not placed" exit: the chase ops B5 / B6 (C0/3546 / 354F, perpetual: `CLC` after the
// call) run C0/5215 on it like on any other. MEASURED, the rule's cartridge: Crono's kitchen (loc 001, playthrough leg
// 133 from f44864), object 10 -- a cat not yet won, `B5 12`, cadence `$1000` = 04, at (FF00, FF00) for the whole visit:
// every fourth frame its issue finds a wall both ways at tile (FF, FF), C0/AE27 draws (`INC $F8`, C0:AE2B writes `$01F8`
// 14 on f44902, 15 on f44906, ..) and the step stalls. The port completed the op at once and drew nothing, so every
// later roll of the room came from another place of the table. gUnplMover marks such a mover for the integrator (the
// ticket's countdown); it is drawn, touched and collided as before: not at all.
```

Above `int off = (op == 0xB6 || op == 0x95 || op == 0x9F || op == 0x99 || op == 0x8F) ? vmSlotTarget(m, op, B[addr + `:

```
// Target resolution, as vm_ops_move.c's ctVmMoveActorOp has it (field_party_slot_table.md); the operand is the
// already-doubled slot index:
//   0x94 / 0xB5  (C0/5215): 5223 LDA $7F2001,X / TAX -- the operand is the target's object offset.
//   0x95 / 0xB6  (C0/5410): 5423 LDA $97,X -- through the party-slot table $0197 + operand, which
//                holds an object offset, or 0x80 when the slot is empty.
```

Above `int atx = vmTileByte(sc->fx[obj]), aty = vmTileByte(sc->fy[obj]);`:

```
// 4F7C `LDA $1801,X / STA $F0 / LDA $1881,X / STA $F1` (0x96; the same in 50B9, 5006, 5144, 51C8 and the pair's
// 5237): the mover's own tile BYTES. Arrival (`CMP $F3` / `CMP $F2`), the adjacency and ABA2's heading all work on
// them. MEASURED, playthrough leg 118 (loc 199, cart f39461 on): objects 11 and 12 fly past the left edge on a paused
// ticket ($1816 = FF2B), and their next issue of `97 11 12` toward tile (03, 4C) takes the heading 03 - FB -> left;
// they cross the whole 256-tile coordinate before arriving (about 880 frames, the fight's script waits on them).
```

Above `if (adj) { sc->hasTask[obj] = 0; mvForceIdle(sc, obj); return 0; }`:

```
// C0/5429: toward a party member until adjacent or inside the camera window (as move.c has it).
// The only member with no $1C81 test and no snap: 5462-547A the same wrap-exact adjacency, then 547C-5486 the
// camera's low bytes halved into tiles and the asymmetric box op 0x28 uses (548D-54A4); either ends in 54A6/54A8
// `LDX $6D / JSR C0/568B` and IP += 2. Otherwise 54B6-54EE issue a step like 0x94's: heading, facing, the solid
// test with its second facing write, $1000 into $1A01 and $7F0B00, ACFD, C0/5614.
```

Above `double cx = dtx * 16 + 8, cy = dty * 16 + 8;`:

```
// Arrival is tile-index equality (C0/5129, disasm/notes/field_touch_preempt.md sec. 2):
//   5144: LDA $1801,X -> $F0 / 5149: LDA $1881,X -> $F1     ; the high bytes of the 1/16-px
//   514E: CMP $F3 / BNE ->516D / 5152: LDA $F0 / CMP $F2     ; position, i.e. the tile index
//   5158: LDA $1C81,X / BIT #01 / BEQ ->5164                 ; bit0 clear (the default) ->
//   5164: TYX / INX / INX / INX / SEC / RTS                  ;   complete, IP += 3
// `dxr`/`dyr` above are that compare (`fx >> 4` is the high byte the ROM reads). With $1C81 bit 0 the arrival
// does not complete at once: 515F JSR C0/305D steps the object onto the tile's centre-bottom a visit at a time
// (`5162 BCS ->516A TYX / CLC / RTS`, no re-anim), and only the aligned object takes 5164's `INX x3 / SEC`.
```

Above `if ((op == 0x96 || op == 0x97 || op == 0x9A) && !sc->hasTask[obj]) {`:

```
// Op 0x96/0x97 (C0/4F61), first visit of a move: the not-arrived path sets the facing, arms and issues on the
// same visit:
//   4FAB: JSR C0/ABA2            ; heading -> $EE
//   4FB5: LDA $F700,X / STA $1600,X   ; facing, from the heading
//   4FBD: JSR C0/5B95 / (+0x30 sidestep at 4FC2-4FCF)
//   4FD2: LDA $1000,X / STA $1A01,X / STA $7F0B00,X   ; arm the ticket
//   4FE0: JSR C0/ACFD            ; issue the velocity, same visit
//   4FE3: JSR C0/5614            ; re-anim (walk)
//   4FE8: CLC / RTS              ; yield, IP parked (X = Y = the entry IP)
// The integration loop runs after the runner in the same CtSceneTick (C0/00C4 -> C0/00D3), so the first step
// integrates this frame. hasTask == 0 marks the first visit of this move.
```

Above `int _ang;`:

```
// ACFD's per-step velocity decision: aim at the target; if that crosses into a wall, try one random angle (AE27,
// $FE00 via $F8); if that also walls, stall this step (AF27). The direct heading is retried first every step
// (object collision's +0x30 nudge, C0/5281, applies to it).
// Op 0x96 re-aims on every step issue, from the tile delta; C0/4F61 caches no heading:
//   4F7C LDA $1801,X -> $F0 / 4F81 LDA $1881,X -> $F1     ; the actor's current tile (position high byte)
//   4F6D/4F74 the two operands -> $F2/$F3                 ; the target tile
//   4F86 CMP $F3 / 4F8C CMP $F2 -> equal = arrived (snap/finish), else
//   4FAB JSR C0/ABA2                                       ; heading from ($F2-$F0, $F3-$F1)
//   4FD2 LDA $1000,X / STA $1A01,X / 4FE0 JSR C0/ACFD      ; ticket + issue the velocity
// and the block runs on every visit whose ticket has expired.
```

Above `sc->mx[obj] = 0; sc->my[obj] = 0;`:

```
// $1600 write). AF27 stall: `STZ $DB / STZ $DD` -> AF18, zero velocity published, then 5614 -> idle. That is all it
// writes: the ticket the op stored before ACFD (4FD2 / 5113 / 52AD / 53FA `STA $1A01,X`, $7F0B00 with it, and 0x98's
// 5401 `INC $1A80,X`) stands, so the step is the ticket's frames at zero velocity -- C0/A810 counts it down (AA18 /
// AB0D) and the op's next visit parks on it (4FF1 / 5217 / 5354 `LDA $1A01,X / BNE`). MEASURED, saves/battle_re/
// party3_field.state held right (CT_BTN=200): object 27's `96` walls both ways on f64, `$1836` stays 36FF while
// `$1A37` = 0C, 0B, .. 00 (writer C0:AA1B) and the next issue is on f77.
```

Above `sc->b00[obj] = (op == 0x94 || op == 0x95 || op == 0x96 || op == 0x97 || op == 0xA0 || op == 0xA1 || op == 0xB5`:

```
// The step issue arms $7F0B00 with the ticket: op 0x96 C0/4FDA, op 0x97 C0/5071 (fresh, the script operand) /
// C0/5119 (re-issue, $1000,X), op 0x94 (shared body), the chase ops 0xB5/0xB6 C0/52B0/54E5 -- all load $1000,X
// into both $1A01 and $7F0B00. Positive = AA07 free-integrates the issue frame (crossing at most one tile), then
// clears $7F0B00 to 0, so the following frames clamp at the next tile edge: the mover advances tile by tile and
// rests on the sub-tile where its velocity lands (the centre snap is the separate $1C81 path). Whether the clamp
// applies is the object's $1100 move mode (sc->mode[], dispatched in run_tasks), not who issued the move.
```

Above `static void reqScratch(CtScene* sc, int op, int tgt, int pr) {`:

```
// The call ops' direct-page scratch (D = $0100). Every body that installs or queues a call computes the target's
// $7F0580 slot with the hardware multiplier and leaves it in $E1, and the function's pointer index in $E3:
//   op 02 / 05 (C0/5FB6): the accept arm (new priority $DF < the target's $1C00 = $D9) C0/5FEB-6015 `$E1 = $D9 * $80 + $DB`,
//     `$E3 = $DB << 4`; the defer arm ($DF > $D9) C0/603E-6062 `$E1 = $DF * $80 + $DB`, and `$E3` only when that slot is
//     free (C0/6053 `LDA $7F0580,X / BNE`);
//   op 03 / 06 (C0/607E) and 04 / 07 (C0/611A): the accept arm alone (C0/60B4-60DE, C0/6150-617A); their wait arms
//     (equal or less urgent) write nothing.
// Every body exits first, writing nothing, on `$1C01,X` (op 08's wait), `$1100,X` bit 7 or `$1000,X` bit 7, and on an
// equal priority. $DB = the target * 2. Nothing in the field reads them back, but the overworld does: the 2300 A.D.
// fog's class $7759 takes its wave phase from the word at $01E2 (world.c owBg3WaveTick).
```

Above `static int g_leadTk = -1;                  // -1 = the lead's 3040 arm has not run this pass, 1 = armed, 0 = d`:

```
// ---- The lead's step ticket (C0/3040 arms it; a later `STZ $1A01,X` in the same pass drops it) ----
// The ROM moves the lead in C0/A810's integrate (AB06 `LDA $1A01,X / BEQ` -> AB10-AB3F `$1800 += $1900`), after the event
// pass: C0/881E computes the step ($1D32/$1D33) before the VM, the lead's own op B0 arms it (3040 `LDA #01 / STA $1A01,X`,
// 9E29 -> 9E53/9E5D copy the velocity into $1900/$1980), and any invoke later in the same pass that installs a function on
// the lead ends `STZ $1A01,X` (op 0x02-0x07 C0/6034 / 60FD / 6199, op D9 32FE, ...), so A810 does not move him that
// frame. The host (field.c) moves the lead before the tick; it hands the step's origin here (CtSceneLeadStepFrom) and
// the integrate leg takes it back when no ticket stands (vmLeadStepAtA810: never armed, or dropped). Transient per-frame
// state: statics, not CtScene members (a member breaks every --loadstate .state).
```

Above `static int g_daObj = -1;                   // the object whose op 0xDA reset the ring in this pass (-1: none)`:

```
// ...and the follower side of the same order. A follower's conga (C0/A26B / A2CE) runs inside its own B0 visit, and the
// runner visits by object index, so a follower below the DA's object reads the cursors and the ring as they stood BEFORE
// the reset, advances on them, and the reset overwrites its cursor afterwards (playthrough leg 93, 0A7 f25869: obj 2's
// A2CE advanced $01AD 48 -> 49 and took that entry's step, C0:A31D, then the DA set $01AC/$01AD := 77). This port runs the
// followers after the runner, so CtSceneUpdateFollowers puts the pre-reset bytes back for a follower below g_daObj and
// re-applies the reset behind it.
```

Above `static void ctRingReset(Mem* m, int obj) {`:

```
// The ring reset itself, op 0xDA's C0/347D-3496 and op 0xD9's C0/327D-3296 (the same bytes): both cursors := the head
// $AB, and the head's entry zeroed in the velX / pre-adjust-X / shape rows (each `STA` twice, raw `9F 00 0C 7F`: the
// 0C80 / 0D80 rows are left). `obj` is the object whose visit runs it: the pass's first reset is recorded for the
// followers below it (g_daObj), and the head it copies includes this frame's push when the lead's B0 came first
// (g_daRingPend). Playthrough leg 100, 12A f115613: op D9's reset in a later object's visit, after obj 2's A26B advanced
// $01AC 3F -> 40 and took that entry's step (y -1 px, C0:AB42) -- the port's follower saw the reset and stood, and the
// party entered the fight 1 px lower (`$29B0` fineY 0E for 0D: every effect aimed at Marle or Lucca 1 px off).
```

Above `static int g_leadAnimPend, g_leadAnimPendTick;`:

```
// The busy lead's step. C0/881E runs every frame (C0/00A7) whatever the lead's script is doing; what moves him is his op
// B0 (C0/3040 `STA $1A01,X` / 9E29), wherever in the pass his visit reaches it. A lead whose own function is running when
// the frame starts (a call another object made on him) may return onto his B0 in this very pass and walk this frame.
// The host does not move such a lead (field.c's leadBusy); it hands the step's destination here, and his B0 visit takes
// it (op B0) or the pass ends without it.
// The host's C0/9E84 of a frame whose lead was not on his B0 when it ran (field.c keeps that result only for a lead
// parked there): the cartridge runs 9E84 on every visit of the lead's B0 (C0/3002 -> 3040 -> 9E29 -> 9E84), so when his
// running function returns onto the B0 within this pass, that visit selects his animation from the intent C0/881E
// published this frame -- the walk's first frame included. MEASURED on the rule's cartridge, playthrough leg 107 (loc
// 0E3, f4041): the lead's loop (ops 12 / 11) ends on its B0 in the frame the d-pad starts the walk; `$1682` = 01 and
// `$1603` = 07 (C0/C9CE / CA75) that frame, where the port's walk animation began a frame later (247-322 px, every
// seventh picture of the walk).
```

Above `static int g_vmBodyLeg = 1;`:

```
// Whether this tick's frame runs C0/00A7's leg (C0/881E among it): set by CtSceneTick before its event pass. The align
// loop of the $0117 bit-5 service (C0/1781 `JSR 885A / JSR 00BF`) runs the pass with no 881E, so op B0's lead visit there
// reads the intent the last 881E left in $1D2C/$1D2D. MEASURED on the rule's cartridge: playthrough leg 100 (f105660-
// f105674, $0138 = 02 then 88D8's STZ; `$1D2C/$1D2D` stay 00 F0 until C0/8831 on f105675, and the lead's B0 visit on
// f105672 keeps the walk, `$1682` = 01) and leg 93 (f88250, the same: the stand one frame later, and with it the anim
// drain's budget, so the Roly's tiles stay in the FIFO when the fight boots).
```

Above `static int g_leadAnimRanTick = -2, g_leadHostTick = -2, g_leadHostGateOff;`:

```
// The host's C0/9E84 of a frame whose lead was on his B0 when it ran (field.c keeps that result): that is this pass's one
// run of the arm, and his B0 visit does not run it again. Every other visit runs it, whatever $011F / $0162 read by then:
// C0/3040 -> 9E29 -> 9E84 has no gate but `$0138` / `$1100` (C0/3047 is 9E29's only caller, 9E29 is 9E84's). MEASURED on
// the rule's cartridge, playthrough leg 54 (loc 0E6, the R-series scene, f5941): the lead's fn5 ends its `AD 10`, `E3 01`
// sets `$011F` = 01 (C0/3C0D) and returns onto his B0, whose visit runs 9E84's idle tail the same frame (`$1686` / `$1687`
// / `$1607` := 00, C0/A21F-A229). The port's host had read `$011F` = 00 (no 9E84, no pend) and its B0 then read 01: no
// run that frame, the host's a frame later, so the lead's 5-frame idle strip ran a frame behind and the anim drain's two
// visits a pass (C0/CA76) took other robots first -- R-series frames a step apart (124-855 px, f6268-f6284).
// ...and only where a host runs the player layer (field.c marks each frame it reads C0/881E's gate, and whether that gate was
// shut: `$011F` = 0 or `$0162` != 0). Without one (ct.exe's --vmdiff, which injects the layer's results) the B0 runs 9E84
// on the gate the VM reads itself, as before.
```

Above `static void vmLeadStepAtA810(CtScene* sc, int dropped) {`:

```
// C0/A810 for the lead's host step, at the integrate leg (CtSceneTick, around the party trail).
//   unarmed  (-1): the lead's op B0 did not run this pass -- he sat on B2 (C0/3543 `TYX / CLC`) or another op, or the
//                  queue build left him out (C0/59F0: his countdown $1001 not expired) -- so $1A01 is 0 and AB06's BEQ
//                  skips him. Taken back before the party trail: with no 9E29 there is no ring push either.
//   dropped   (0): an invoke after his B0 zeroed $1A01 (vmTicketStop). Taken back after the trail: 9E29 pushed.
```

Above `static void palSweepB0E6(CtScene* sc) {`:

```
// The scene-entry sweep, C0/B0E6 -> C0/B127. Not the per-frame pass, and not to be unified with it: the two
// boxes differ on three terms. C0/B127 does
//   $C3 = $1D0A - 4, clamped to 0 on a negative result   (B12E-B138, same as A88D)
//   $C4 = $1D0C + 4, with NO 0xFF clamp                  (B13A-B140; A88D clamps)
//   $C5 = $1D0E,     with NO -2 at all                   (B142-B149; A88D subtracts 2)
//   $C6 = $1D10 + 5, with no clamp                       (B14B-B151; A88D clamps)
// and its caller admits class 8, which the per-frame loop skips (B0F8 tests only #07, where A822/A826 test both),
// so a class-8 object can hold a slot from scene entry until the next C0/7155.
// On a pass (B16D-B18F) the ROM makes the per-frame pass's rising edge (A8EA-A90B) for that object: `$0E80 / $0E81 /
// $0F00 := 80`, `$1681 / $1601 / $1B00 := 0`, `$0F01 := FF`, C0/7170 (the palette) and C0/6F9A (the OBJ slot); back in
// the loop (B101-B117) C0/AB45 (its screen position), C0/A9CD (the draw list), `STZ $79`, C0/CAD9 until it pops it,
// C0/B1B2 (the upload) and C0/EA42 (the arena run); the sweep ends `BRL C0/B271`, the draw pass. On a fail nothing
// (B190 CLC). With the legs off (legsOn) the port keeps the latch and the palette only, as the per-frame pass does.
// Call site (objpal_allocator.md sec. 8): the ROM runs the load first (C0/56B0; C0/5709 places every object), then the
// location entry (C0/286C), which sets the camera (0A50 -> 74A6 -> 7506/7553) and then sweeps (2881). So this needs both
// the camera and the placed objects; field.c calls it from its fresh-entry branch, after both.
```

Above `void CtSceneOamHideLow(CtScene* sc) {`:

```
// C0/B262, in C0/286C after the sweep (289B JSR C0/B262): `LDA #E0 / STA $0701 / $0705 / $0709 / $070D` -- OAM entries 0-3
// off the screen. The field's draw pass never writes them (its group cursors start at $0710 / $0770 / $08A0); the
// overworld's (C2/0DD3) and a fight's do. MEASURED on the rule's cartridge, playthrough leg 63 (`--monitor 7E0701:1
// --writer`): the overworld writes `$0701` from f74 (5F / 5E); the location load into loc 087 hides it on f586 (C0:B267);
// the port left the overworld's entry 0 in its mirror (tools/field_objdata_cmp.py: f700 on). (THE LOAD HIDES ENTRIES 0-3)
```

Above `void CtSceneMenuReloadObjects(CtScene* sc) {`:

```
// The menu's reload runs C0/286C whole. Its object legs after the camera (C0/0A50) and the OBJ slots (C0/6F79, the
// host's fieldPassObjSlots) are `2875 JSR C0/7155` (the eight palette owners $0B80-0B87 := 80), `2878 JSR C0/E935` (the
// arena owners $0BC0-0BC7), `287B JSR C0/B204` (the draw-list page $0E00-0EFF := 80), `287E JSR C0/A7E9` (one (00, FF)
// pair per object from $0F00) and `2881 JSR C0/B0E6`: the sweep relinks every object in the camera's box in index
// order, with no party tail, replacing the list the C0/01A5 MVN restored (field_draw_list_order.md sec. 4).
```

Above `static int ssCallBusy(const CtScene* sc, int tgt, int pr) {`:

```
// The poll's verdict (C0/61B4-61D6, see step()): 1 = keep waiting on `tgt` for a call made at priority `pr`, 0 =
// released. One body for the parked poll and for a 04/07 met with the latch already set. The release tests are the
// ROM's two bytes, not the port's `dead`: `61B4 LDA $1100,X / BMI` (op 0x0A's kill) and `61B9 LDA $1000,X / BMI` (the
// cadence pause: op 0x0B, a battle's dead-mark C0/07F3). A defeated enemy stays `dead` in the port, but op 0x0C
// (C0/6282) clears its $1000 bit 7 and the ROM then calls and waits on it like any other.
```

Above `if (s->prio == 7) { s->addr = -1; sc->hasTask[obj] = 0; sc->cycles[obj] = 0;`:

```
// A RETURN to idle clears the object's move state (hasTask/cycles), so its next function starts its moves
// fresh. A RETURN that resumes a lower priority keeps it.
// It leaves the animation alone. A PC's RETURN onto its op 0xB0 / 0xAF goes on in the same visit (5FB1 SEC) to
// C0/3002, whose arms decide the pose: the lead's 3040 -> 9E29 -> 9E84 (CtPlayerAnimSelect), the followers'
// A26B / A2CE -> 9ED1 / 9F20 / 9F6F -> ($9FF7) (ctFolInline). On a hold the followers' arm is the idle chain
// C0/A1E9: with `$011F` set, A211's CMP-guarded `$1680 := 0` (and $1681 / $1601) while `$0158` < 02FF, the
// blink roll A22A at 02FF and on every `& 7F` = 7F past it, nothing on the other frames past it. None of it
// writes $1780, so a looping animeset's mode 1 stays. MEASURED on the rule's cartridge, playthrough leg 121
// (loc 19C): Marle's and Lucca's `AA 00` (C0/2E74, f48678) return to their B0 on f48736 with `$1784` / `$1786`
// = 01 and their timers `$1605` / `$1607` counting on (05 -> 04) to the leg's end; a reset to auto here put
// their idle clocks a frame late, and the walk the trail starts at f48873 lost its first step to the anim
// queue (C0/C9A6: the object already the tail), one frame behind for the rest of the leg (95-200 px every 7).
```

Above `int leadDefer = op != 0xB2 && r8(sc->mem, 0x7E0138) == 0 && CtSceneActorMode((const CtScene*)sc, obj) == 0`:

```
// The touch pre-empt (C0/3002, disasm/notes/field_touch_preempt.md sec. 3): op 0xB0 is where a walked-into
// object is pulled out of its own script (a pacing NPC's closed loop never reaches its touch function).
//   3002: LDA $38 / BEQ ->3009 / TYX / CLC / RTS      ; global early-out while $0138 != 0
//   300F: LDA $1100,X / BEQ ->3040 (lead) / DEC BEQ ->3030 / DEC BEQ ->3020 (followers)
//   3040: LDA #01 / STA $1A01,X / JSR C0/9E29         ; lead body
//   304C: LDA $1600,X / JSR C0/5B8D                   ; carry set iff $01EB bit7 clear
//   3052: BCC ->3057
//   3054: JSR C0/3154                                 ; <-- the only touch invoke in the ROM
//
// Only the state-0 (lead PC) branch carries the probe (C0/3054 is C0/3154's sole caller), so a follower or an NPC
// on op 0xB0 fires nothing. `$01EB` is the hit latch: C0/881E resets it to 0x80 every frame and the proximity scan
// C0/9923 stores the hit actor's index; the main loop runs the player (00A7) before the event VM (00C4), so the VM
// reads an index produced earlier the same frame. The host supplies it via CtSceneSetTouchHit; -1 = 0x80.
// The lead's animation: 3040's `JSR C0/9E29` opens with `JSR C0/9E84`, the facing/anim arm, on every visit of the
// parked lead. Free, the host's controller runs it (field.c, CtPlayerAnimSelect after C0/881E); every other visit runs
// it here (CtSceneLeadAnimRan, below). C0/8833 `LDA $0162 / BNE ->8840 / LDA $011F / BEQ ->8840 / JSR C0/88EE`: with $011F = 0
// or a decision box up ($0162 = 1..3) C0/881E zeroes the intent ($1D2C/$1D2D, 882F/8831) and skips the d-pad, so
// 9E84 takes slot 0 -> the idle chain C0/A1E9: `LDA $1F / BEQ ->A211` puts $1680 back to 0 (with $1681, $1601),
// and the `LDA $62 / CMP #02 / CPY $97` arm (A1E9-A1F5 -> A1D2) sets the decision pose $1680 = 19.
// (C0/9E29's tail, the trail push and 3040's `STA $1A01,X`, is not part of this.)
// Op 0xAF is the same body: C0/2FFD is `JSR C0/3002 / INX / RTS`, so everything 3002 does runs for 0xAF too and
// the INX steps past it (a control op with an exit).
// A busy lead's step (CtSceneLeadDeferStep) lands here if his function returns onto his B0 within this pass.
```

Above `CtSceneTouch(sc, sc->touchHit);`:

```
// The latch is not consumed: `$01EB` keeps the scan's verdict until C0/881E's head writes 80 again (C0/881E `LDA
// #80 / STA $01EB`), and that head does not run on every frame -- while the camera aligns for a tile copy
// (`$0138` != 0, C0/1781's loop calls the align entry C0/885A, not C0/881E) the hit of the last free frame stands,
// and on the frame C0/88D8 clears `$0138` the lead's op 0xB0 passes C0/3002's test and C0/3054 calls the touch
// with it. MEASURED on the rule's cartridge, route leg 55 (the End of Time, obj24's fn2): `$01EB` = 30 by C0/99A4
// on f202, no write of it to f218 (`$0138` = 01 by C0/1781 and 02 by C0/88C2 on f203, 00 by C0/88DB on f213); the
// lead reaches C0/3154 on f212 -- `$11B0` = 10CA, `$1031` = 00 -- and the copy's four frames follow. The host
// writes the latch whenever its C0/881E runs (CtSceneSetTouchHit: the hit, or none).
```

Above `if (op == 0xAD || op == 0xB9 || op == 0xBA || op == 0xBC || op == 0xBD) {`:

```
// The pad branches 0x30/0x31/0x34-0x39/0x3B/0x3C/0x3F-0x44 (C0/66B2..6782) and 0x47 (C0/6788) run move.c's
// CtVmPadBranchFamily through vmSharedOp above: the held pair $00F2 (34=A 35=B 36=X 37=Y 38=L 39=R), the dash byte
// $00F8 (30 bit 1, 31 bit 7), and the edge latches $0150 (3B/3C) / $0151 (3F-44, the same masks as 34-39), which
// C0/0097 `LDA $00F0 / TSB $51` accumulates every frame and only a taken branch's TRB clears. Not taken = jump by
// the operand from its own address (66D0).
```

Above `int N = (op == 0xAD) ? B[addr + 1] : (op == 0xB9) ? 4 : (op == 0xBA) ? 8`:

```
// wait ops (ROM C0/2F96, and C0/2FC6-2FF9 for the four fixed lengths): the per-actor counter $7F0A01 against N.
//   2F9E  CMP $7F0A01,X / BEQ ->2FAF     the count IS N: zero it, IP past the op, SEC (the visit goes on)
//   2FA4  BCS ->2FBA                     N above it: INC, `TYX / CLC` (the visit ends on the op)
//   2FA6  LDA #00 / STA $7F0A01,X / TYX / SEC / RTS     the count ABOVE N: zeroed, and the op again in the same visit
// The third arm is a count a longer wait left when a call took the object away from it (the counter is the
// object's, not the op's): the shorter wait starts over from zero, it does not end. MEASURED, playthrough leg 78
// (loc 11C, the holes' controller object 13): its `AD 20` is cut by the fall's call, and the `AD 06` after the first
// `06 00 13` runs its full six visits on the cartridge (f671-f699 at a period of 4); ended at once, the three falls
// and the room's exit came 24 frames early.
```

Above `if (sc->tbChoice) {`:

```
// ...and their request writes the cursor machine's three bytes, C0/3683-3697 `LDA $7F2001,X /
// STA $D9 / AND #03 / STA $65 / LDA $D9 / LSR / LSR / AND #03 / STA $64 / LDA #01 / STA $62`:
//   $0165 = last option line = operand2 & 3
//   $0164 = first option line = (operand2 >> 2) & 3
//   $0162 = 1 = a decision is up, cursor not yet armed
// The input frame turns on $0162 while a decision box is open (C0/1927, C0/201C;
// disasm/notes/textbox.md).
```

Above `if (B[addr + 1] < 0x90 && !sc->seqHas && !sc->warpReq) {`:

```
// The operand splits the opcode at $90 (C0/3FB7 `CMP #90 / BCS ->4000`). Only the >= $90 half is the
// screen-effect jump table below. The < $90 half leaves the field engine: C0/3FBB ramps $19 (the INIDISP
// shadow) to black, C0/3FD3 quiesces (JSR C0/0B4E), C0/3FD6 resets the stack (`LDX #06FF / TXS`), and C0/3FDC
// `LDA $DF / BMI ->3FE4` splits it again: < $80 does C0/3FE0 `JML $C3:0000` with the operand in A (the $C3
// special sequences, sequence_table.md: $C3:0000 stores A at $0384 and runs the overlay; entry 2 is the title; a sequence
// ends with `JML $C0:0000`, so the field re-enters at C0/0066 with $0100 unchanged); >= $80 JMLs through
// $FD:FFF1 / FFEB / FFE8 / FFE5 into FD/DA00 / DA5F / DABE / DB1D, the time-travel effect, which reboots into the
// $0100 the preceding DD/DE staged (disasm/notes/gate_warp_fd_family.md). Both park the visit here and the host
// runs them; the script never resumes.
// The fade before the jump is the op's own, and its first pass runs here, in the op's frame: `3FBB LDA $19 / BEQ
// ->3FD3 / BMI ->3FD3` (black already: jump now), else `3FC1 DEC $19 / JSR C0/881E / JSL FD/FFF7 / JSR C0/EC60`
// and `3FCD LDA $19 / CMP #01 / BPL ->3FC1`, one DEC a frame until $19 is 0, the jump on the frame after. Nothing
// else of the field runs meanwhile (the scheduler is inside this visit). Only the op's first visit takes the DEC.
```

Above `sc->rebootReq = 3;`:

```
// C0/4181, the table's sub 6: `LDA $4210 / BPL ->4181` (the vblank-flag spin, NMI on), `JSR C0/0B4E` (SEI,
// force blank, NMI and HDMA off), `LDX #06FF / TXS`, `JML FD/C000`, the reset vector's target ($00:FF00
// `SEI / CLC / XCE / JML FD:C000`): a cold reboot. It never returns to the runner. (One site: scene 0AC's obj9
// fn1, taken when $7F01EC is non-zero, the byte C1:8143 sets when the party loses.) The visit parks on the op
// and the host performs the spin and the cold init at the vblank, as for 0xDF/0xE1 (field.c).
```

Above `return 1;`:

```
// ...and it ends the visit: C0/3FAF's half is `4000 ... 4009 JSR ($400E,X) / 400C CLC / 400D RTS`, and that CLC
// is unconditional, so the runner's `5AB4 BCC` closes the visit and the next ops wait for the next frame. (opLen
// gives 5 for 0x90/0x97 and 2 otherwise, C0/4036's four INXs and C0/41BA's two; the parking subs 0x92-0x95 run
// above, ctWipeOp; 0x9E parks on C0/21E1's entry 0C.) src/core/room/vm_runner.c's CtFieldRunnerOne has the whole ladder
// (--sweepops FF:60).
```

Above `if (arg >= 0xC0 && arg <= 0xC7) {               // mode 3 -> screen $0D: the ATB selector, then the`:

```
//   0CF4  BEQ ->0D04        operand $00        -> mode 5   (BRL C0/19C7)
//   0CF6  BMI ->0D09        operand >= $80     -> mode = (operand ROL x3) & 3  ($C0+id = 3)
//   0CF8  BIT #01 / BNE     operand odd        -> C0/0D00 `LDA #00` = mode 0, the loader
//   0CFC  LDA #06           operand even       -> mode 6 (screen $0B, the save point's save: its substate
//                                                  table C2/D4F0 reuses the Save screen's CF61/CF92; `C8 40`)
//   (a >= $80 operand below $C0 is mode 2 = screen $0C, the shop; see the arm further down)
```

Above `if (arg >= 0x80 && arg < 0xC0) {`:

```
// Mode 2 = the shop (screen $0C; C2/808F[2]). C0/0D09: X = operand & $3F -> $0A01 = the shop number, which the
// screen's init C2/DACA indexes the list table $CC:2C6D with. The op is C0/3757's handshake: the first visit stores
// the operand in $0125 and arms $0117 bit6 (park, CLC); the main loop fades (C0/0CCE) and launches; on the menu's
// return C0/0D33-0D39 clears $0117 bit6 and sets $0118 bit6, and the next visit consumes that (`3774 TRB $18`),
// steps over the operand and continues (SEC). The host clears sc->shop when the shop has closed.
```

Above `if (!(arg & 1) && arg < 0x80) {`:

```
// Mode 6 = the save point's save (screen $0B; C2/808F[6]): an even operand (`C8 40`, C0/0CFC `LDA #06`) in the
// save-point object of every location with one. The same C0/3757 handshake as the shop's, so it parks in the
// shop's fields (CtSceneShop; the host tells them apart by the operand's bit 7, CtSceneSavePoint).
// Mode 5 = the party exchange (operand $00: C0/0CF4 `BEQ ->0D04`, `LDA #05 / BRL C0/19C7`, the Y button's own
// `LDX #0000 / ... / JSL C2/8000`, so screen $07 with $71 = 0, and the Y path's return C0/19D2, whose `$0117 bit6 ->
// $0118 bit6` is this op's handshake). Parked in the shop's fields with operand 0 (CtSceneExchange); the host clears
// sc->shop when the screen has closed.
```

Above `int ni = addr + sc->header;`:

```
// ---- The $C1 item + gold family: C0/3780 (0xC9 has-item), C0/37B1 (0xCA add-item), C0/37C7 (0xC7 add-item,
// id from the locals), C0/37E3 (0xCB remove-item), C0/3827 (0xCC has-gold), C0/385B (0xCD add-gold), C0/3874
// (0xCE sub-gold). All seven share one shape:
//   TYX / INX / TDC / XBA / LDA $7F2001,X / INX / STX $C7 / TAY / LDA #leaf / JSL $C1:8003
// i.e. the operand in Y, a leaf index in A, and the gate, which is vm_menu_calls.c's ctVmC1Gate (shared body,
// disasm/notes/vm_two_implementations.md). `mem->s` is the flat 128 KB image it indexes.
// Carry is set on every exit of all seven, so the visit continues. Lengths and branch arms live in the body.
// The IP is the ROM's, counted from $7F:2001 (pointer table included), as runFunc passes it: `STX $C7` spills it.
```

Above `uint32_t X = (uint32_t)obj * 2;`:

```
// ---- Op 0x7A, C0/4D06: the jump toward a tile; vm_ops_move.c's CtVmOp7A. Its two mirrors are this runner's mover pair:
// $1A80,X = hasTask (the 4D08 armed test) and $1A01,X = cycles (the 4D0D ticket). Armed and running -> park (4D12
// CLC); armed and spent -> `STZ $1A80 / STZ $1B80`, ip + 4, SEC (4D15-4D20); not armed -> the arm on the WRAM bytes
// ($1A00 the speed, $1801/$1881 the tile, the committed position) and park (4E21 LDX $C7 / CLC). The motion is
// C0/AAC7's, in the integration pass (the $1B80 arm there).
```

Above `CtHRet cf; cf.ip = nxt + sc->header; cf.carry = 1; cf.ok = 0;`:

```
// ---- C0/4892, the per-object colour effect: vm_ops_screen.c's CtVmColorFx. The record lands in $0520 and the VM pass
// ticks it (CtObjSlotService, src/core/room/objslot.c, the battle's body: `88 4x` fade to white FD/E82C, `88 5x` scale
// FD/E5A4). The C mirrors stay (applyEffect below): the renderer draws the rotation (modes 2/3, FD/E532, not
// ported into the page) from palRot. Carry: the two allocating arms exit CLC when the eight slots are taken
// (C0/491E / C0/4975): the op is consumed and the visit ends.
// The IP is the ROM's: `4892 STY $C7` spills it into $01C7/$01C8, counted from $7F:2001, i.e. including the
// pointer table (sc->header bytes), so the shared body gets `B - header` and `addr + header`.
```

Above `CtHRet pg; pg.ip = addr + sc->header; pg.carry = 1; pg.ok = 0;     // the ROM's IP, as runFunc passes it`:

```
// ---- The $C2 party / roster family: C0/388D (0xCF has-character; jumps when the leaf returns nonzero),
// C0/38BE (0xD0 add to the reserve roster), C0/38D3 (0xD1 remove from it), C0/3919 (0xD3 join), C0/394E (0xD4
// leave), C0/3A68 (0xD5 equip, leaf 10), C0/37F9 (0xD7 count an item into a local), C0/3E5C/3E6E/3E75 (0xF8/0xF9/0xFA heal the party); move.c's
// CtVmPartyGateFamily. With no ROM image every ROM read inside the gate is bounds-checked, so it takes the
// routine's own zero-fill arm.
// 0xD3 is leaf 1 (C2/8C79) whole: `JSR C2/8CF7` first (the joiner's reserve entry marked empty, `| 80`), eviction
// into the reserve when the three slots are full (8C88-8CCC), and C0/392F-3949 ($78, the object into $0199/$019B).
// 0xD4 compares `$1101,X` for X = $0197/$0199/$019B (the objects, not the roster $2980), and the carry that
// decides the visit is the last `CMP $D9` that ran; with every slot empty (`3998 BMI ->39B1`) it stays the entry
// 0 and each D4 ends its visit.
// 0xD2 is not routed here: it has its own arm below.
```

Above `for (int n = 0; n < sc->nobj && n < 64; n++)`:

```
// ...and the C mirror of `$1100,X` follows every move mode the family wrote: 0xD4 / 0xD6's leaver (C0/39CA and C0/3A07s arm,
// `LDA #03 / STA $1100,X`) is no longer a follower to the conga (CtSceneUpdateFollowers picks members by sc->mode),
// as C0/3002 sees it (`300F LDA $1100,X`: 3 and up return). MEASURED on the rule's cartridge, playthrough leg 104
// (the dactyls' flight, loc 12D): object 6 leaves the party on f89037 (`$110C` 01 -> 03) and keeps the static
// pose `AC 6A` gives it (`$168C` = FF); the port ran the follower's hold arm on it (C0/9F6F -> A1E9 -> A211: 00), its
// animation timer a frame behind from f89263 -- the carried dactyl's wings another frame (1411 px on f91200).
```

Above `if ((op == 0x04 || op == 0x07) && s->waitObj >= 0) {`:

```
// 0x05-0x07 (C0/61E9 / 61FE / 6214) are 0x02-0x04 with the target read from the party-slot table: `LDA
// $7F2001,X (the slot byte) / TAX / LDA $97,X` = $0197 + slot, the object hosting that member (obj * 2), then
// `BRL` into the parent's body. An empty slot (`BMI`, 0x80) skips the op: ip + 3, SEC.
// A 04/07 met with the latch already set polls on its own operands and installs nothing. The latch $7F0980,X
// (s->waitObj >= 0) is read first: C0/6109 `LDX $6D / LDA $7F0980,X / BEQ ->611A (install) / BRL ->61A7`, and
// 0x07's C0/6214 `BNE ->6232` -> 6236 `LDA $7F2001,X / TAX / LDA $97,X` (no empty-slot test) -> `BRL 61AF`. The
// poll (61A7-61E8) waits (61E6 `TYX / CLC`, the IP on the op) while the op's priority >= the target's $1C00, and
// on release clears the latch (61D8-61DC) and steps past the op (61E0 `INX x3 / SEC`). The latch is still set
// here when a higher-priority function pre-empted a parked waiter and this op belongs to the new function
// (disasm/notes/call_wait_latch_preempt.md sec. 4).
```

Above `if (op == 0x03 || op == 0x04 || op == 0x06 || op == 0x07) {`:

```
// 0x03/0x04 (and 0x06/0x07, which BRL into their bodies) retry until the target takes the call; only 0x02/0x05
// queue or drop it (reqOp). Both bodies refuse the same way, C0/6086-60B2 and C0/6122-614E:
//   LDA $1C01,X / BNE      -> 6106 / 61A4  `TYX / CLC`  the IP stays ON the op and the visit ends
//   LDA $1100,X / BMI      -> 6100 / 6114  `INX x3 / SEC`  skipped (an inactive target)
//   LDA $1000,X / BMI      -> the same skip (a paused cadence)
//   new prio CMP $1C00,X / BEQ / BCS  -> 6106 / 61A4: equal or less urgent than what the target runs now = wait
// and op 0x02 (C0/5FB6) is the one that skips an equal priority (5FE7 BEQ ->603A) or queues a lesser one in
// $7F0580 (5FE9 BCS ->603E).
```

Above `if (r8(sc->mem, 0x7E00F8) || r8(sc->mem, 0x7E00F9)) s->addr = nxt;    // 6701`:

```
// C0/66A5: skip unless something is held. $00F8 is the button latch, $00F9 the direction
// latch; either one non-zero falls through into the guarded block, both zero takes the jump.
//   66A6 LDA $00F8 / 66A9 BNE ->6701     (6701: INY / TYX / SEC / RTS -- fall through)
//   66AB LDA $00F9 / 66AE BEQ ->66D0     (66D0: TYX / LDA $7F2001,X / TXA / CLC / ADC -- jump)
//   66B0 BRA ->6701
// Note: the jump base is addr+1, not addr+2: C0/66D0 is a bare `BB TYX` with no `E8 INX` (ops 0x27/0x28 do
// `TYX / INX`), which is also why this op is two bytes where they are three. (The attract's demo-abort
// handler is guarded by this op.)
```

Above `Mem* m = sc->mem;`:

```
// Op 0xDA = C0/345A, "hand back to the player": a blocking, follower-releasing op
// (disasm/notes/scene439_control_release.md). Its latch is $7E0154 bit0, its own re-entry flag:
//   345F: LDA $99  / BPL       -- no follower in party slot 1 -> IP+1, wholly inert
//   3466: LDA $54  / BIT #01   -- the re-entry latch
//   346C: LDA $7F03FE / CMP #03 / BCC -> TYX/CLC/RTS   -- phase < 3: park, IP unchanged
//   3477: TRB $54  ... 349A LDX $C7 / INX / SEC        -- phase >= 3: drop the latch, IP += 1
//   349F: release slot 1 (C0/32C8 copy), 34E2 slot 2 if present
//   34E6/3533: $7F03FE := 2 (slot 2 absent) or 1 (both) ; 34F0/353B TSB $54 ; CLC/RTS = park
//
// The released follower's IP is set to $16FF, the shared block C0/5CEC copies to $7F3700 (sc->rgBase,
// ct_regroup.h). It walks the follower back to the lead (`95 00`), counts arrivals (`71 FF` + the `12 FF 03 04 04`
// barrier), and the last arriver's `E3 01` restores control. The barrier seed is `3 - nFollowers`, as in
// CtSceneBattleReturn.
```

Above `ctRingReset(m, obj);`:

```
// 347D-3496 reset the party velocity ring ($7F:0C00/0D00/0F00 = velX / pre-adjust-X / shape rows, $AB/$AC/$AD
// its head and two cursors; party_follower_ring.md):
//   347D  LDA $AB / STA $AC / STA $AD        both cursors := the head  -> every gap is 0
//   3483  TAX / LDA #00                      (TDC/XBA above cleared the high byte: X = $AB, 8-bit)
//   3486  STA $7F0C00,X / 348A STA $7F0C00,X  raw bytes 9F 00 0C 7F twice: the velX row, not 0C80
//   348E  STA $7F0D00,X / 3492 STA $7F0D00,X  raw bytes 9F 00 0D 7F twice: the preX row, not 0D80
//   3496  STA $7F0F00,X                      the shape row
```

Above `uint8_t* W = (uint8_t*)sc->mem; int X = obj * 2;`:

```
// ---- The animation family: C0/2E67 (0xAA), 2E9A (0xAB), 2F71 (0xAC), 2E8F (0xAE), 2E87 (0xB3), 2E8B (0xB4),
// 2F01 (0xB7); vm_ops_anim.c's CtVmAnimFamily. A blocking 0xAB/0xB7 ends on one byte: C0/2E9C `LDA $7F0B01,X` / 2EA2
// `DEC A / BEQ` (2 while the step ticker plays, 1 = complete on the next visit), driven 2 -> 1 by the frame legs
// (CtAnimTimerTick's CA4F arm, CtFieldFrameLookup's CBA4 arm) and forced back to 2 off camera by A934.
// The renderer's C fields are derived from the bytes (ctAnimSyncActor). The carry is the handler's: set for the
// animeset family (continue), clear for 0xAC (2F94) and for the arm/park visits of 0xAB/0xB7.
```

Above `Mem* m = sc->mem;`:

```
// The ROM does not walk the party itself. The first visit ($7F03FC == 0, 32C8) releases each party slot onto
// the walk program C0/5CEC copied to $7F3720 / 3740 / 3760 -- the C0/32C8 release op 0xDA also uses:
//   32C8  STZ $1F                                        control off
//   32CA  LDX $97 (16-bit) / $1C00,X * $80 + X /         the slot's IP pushed at its OWN priority level
//         STA $7F0580,X ; $1180,X := 171F ; $1C00,X := 0  and repointed to its walk program, priority 0
//   32FB  STZ $1A80,X / STZ $1A01,X / STZ $1001,X        no velocity, no ticket, eligible at once
//   3306  the pair -> $7F3728/29 (& 7F), its sign bits -> $7F372B  = the program's `96 x y` / `A6 f`
// Slot 0 unconditionally; slot 1 ($0199, 3344 BPL) and slot 2 ($019B, 33CB) only when present -- an absent one
// ends the op with $7F03FC = 3 / 2, all three with 1. Each program is `E3 00 / 89 40 / 0D 00 / AE / 96 x y /
// A6 f / 71 FE / 12 FE 04 04 04 ... 11 09 / E3 00 / 00`: walk (op 0x96, the MOVETO every script uses), face,
// count the arrival in var FE = $7F03FC, wait for 4, RETURN to the pushed IP. The op parks (`LDX $C7 / CLC`);
// a later visit (326E) parks while $7F03FC < 4, resets the party ring (327B-3296), parks while a present slot
// still runs at priority 0 (329A-32B6), then $7F03FC := 0 and `INY x7 / TYX / CLC`: IP += 7, visit over
// (disasm/notes/field_op8c_place_from_vars.md sec. 7).
```

Above `Mem* me = sc->mem;`:

```
// (the scroll target, 8 px units); the camera then seeks $1D0A/$1D0E toward it while the op blocks on $1D00
// (the pre-battle pan, battle_entry_camera.md A.2). Handler C0/3E30 (DP = $1D00):
//   $1D00==0 -> arm (3E41): $1D02=op1<<1, $1D03=op2<<1, INC $1D00 (=1), STZ $1F ($011F control off),
//               then 3E59 CLC RTS = block this visit (the seek has not started yet).
//   $1D00==1 -> re-entry (3E35 DEC A / BEQ 3E59): CLC RTS = still blocking (IP parked here).
//   $1D00==2 -> seek done (3E38): STZ $1D00, SEC RTS = advance (IP += 3, run the next op).
// The stepper that drives $1D0A/$1D0E and flips $1D00 1->2 is CtSceneCameraSeekTick (C0/91AC), run once per
// frame at the top of CtSceneTick, so every host that ticks the VM (headless ones included) advances it.
```

Above `if (!(r8(sc->mem, 0x7E0117) & 0x80)) {`:

```
// ChangeLocation with fade (C0/3AB7, D = $0100). `LDA $17 / BMI park`: $0117 bit7 = a fade-change is already
// pending. Fire path: the loc word -> $0112/$0113 (&0x1FF), tile x/y -> $0114/$0115, facing ((hi>>1)&0x0F |
// hi&0x80 via TSB) -> $0116, $0117 |= 0x80, the fade counter $0119 = 0x0F, then TYX/CLC/RTS: the visit ends with
// the IP on this op. The skip path (C0/3AEE) parks the same way, so the object revisits the op every frame until
// the load tears the scene down; that park is the ROM's replay guard. The commit is the field frame's (C0/0C8A,
// top of CtSceneTick): it drains $0119 one per frame while $0117 bit7 is set and reloads at 0; the load's init
// clears the latch (C0/0B96 STZ $17, memLoadInit0B86).
```

Above `if (sc->rebootReq) return 1;                    // (a dead main loop never gets back here: no second staging)`:

```
// The non-returning half of the family. 0xE1 = C0/3B4B, 0xDF = C0/3B98 (`LDA #01 / STA $1E / BRA ->3B4B`):
//   3B4D REP #20 / LDA $7F2001,X / STA $D9 / AND #01FF / STA $12     the word, and the location into $0112
//   3B5C LDA $7F2001,X / STA $14                                      the tile pair into $0114
//   3B62 SEP #20 / LDA $DA / LSR / AND #0F / STA $16 / LDA $DA / AND #80 / TSB $16
//   3B71 LDA $4210 / BPL ->3B71                                       spin until the vblank's NMI flag
//   3B76 JSR C0/0B4E                                                  SEI, INIDISP $80, NMITIMEN/HDMAEN 0
//   3B79 LDX $00 / STX $05 / LDX $02 / STX $07 / LDA $04 / STA $09    the location being left -> $0105..$0109
//   3B85 LDX $12 / STX $00 / LDX $14 / STX $02 / LDA $16 / STA $04    the staged one -> $0100..$0104
//   3B91 LDX #06FF / TXS / BRL ->0000                                 the stack thrown away: the reboot
// It never returns to the runner, so nothing after it runs (not the rest of this visit, not the next object, not
// the next frame's main loop). Here the stores are made, the visit parks on the op, and the host performs the
// rest at the vblank (field.c, 'THE DF/E1 REBOOT').
```

Above `int word = B[addr + 1] | (B[addr + 2] << 8);`:

```
// Unconditional ChangeLocation, the returning members: 0xDD C0/3B1B, 0xDE C0/3B45 (`LDA #01 / STA $1E / BRA
// ->3B1B`). Operands: the location word (bits 0-8 = loc id; the high byte carries the facing and the arrival
// flags), then tile X, tile Y. The handler is these stores and `SEC / RTS`; it moves nobody. No latch ($0117 is
// op 0xE0's), no fade, no load: C0/0066 reads $0100 only when something reboots the field, which in the shipped
// scripts always follows (a gate warp `FF 80-83`, a $C3 sequence, the loader, or a later `DF`).
```

Above `if (op == 0x90 || op == 0x91 || op == 0x7C || op == 0x7D || op == 0x7E ||   // C0/4CD9 tail`:

```
// The CLC-only ops: they advance the IP and end the visit. Each handler below was traced from its C0/5D6E entry
// to its RTS and ends CLC with no SEC verdict (an arithmetic SEC, as in 0xFE's 3F54 `SEC / SBC $F0`, is not one).
// Confirm a new op the same way before adding it. Ops with their own earlier returns (the parks, the chase,
// 0xD8/0xE0/0xE2, 0xD9, 0xEB) keep their own semantics. The list:
//   0x7C C0/4CEC  0x7D C0/4CF9  0x7E C0/4CE6  0x90 C0/4CD5  0x91 C0/4CE0   (the shared 4CD9 tail)
//   0x2A C0/3ED6  0x2C C0/3EE6  0xA6 C0/5545  0xAC C0/2F71
//   0xE4 C0/3D97  0xE5 C0/3DC5  0xE8 C0/3C11  0xEA C0/3C2F  0xEC C0/3C98
//   0xED C0/3CBC  0xEE C0/3CC5  0xF0 C0/3CD0  0xF2 C0/3CFD  0xF3 C0/3D7A
//   and below: 0x2B / 0x32 / 0xFE, and the ten ops of the C0/554B tail.
```

Above `op == 0x0F || op == 0x17 || op == 0x1B || op == 0x1D ||`:

```
// The C0/554B family, all ten, one ROM mechanism; every one exits through the same tail:
//     5545: INY / TYX / LDA $7F2001,X          <- 0xA6 enters here
//     554B: LDX $6D                            <- 0x0F/0x17/0x1B/0x1D/0xA7 BRA here (self)
//     554D: STA $1600,X / STZ $1601,X          <- 0x1E/0x1F/0x25/0x26 BRA here (cross-object:
//     5553: TYX / INX / CLC / RTS                 X is still the operand, so the write targets
//                                                 another object)
// IP deltas +1 (0x0F/0x17/0x1B/0x1D) and +2 (the rest), as in OPLEN. The effect is vm_ops_move.c's CtVmFacingFamily
// (applyEffect and the init pass call it): the facing and the tail's `STZ $1601,X`, the walk-anim timer.
```

Above `if (s->addr == addr && getenv("CT_VM_UNHANDLED"))`:

```
// The runner's carry is not "did the handler advance the IP" (C0/5ABC-5ABF writes X back into $1180,X on both
// paths) but "may the visit keep spending its op budget": C0/5AB4 `BCC ->5ABA` ends the visit on CLC, `DEC $67 /
// BNE ->5AA3` loops on SEC. So a handler can advance and yield, as the list above does.
// CT_VM_UNHANDLED=1: an op that gets here without moving the IP has no case in this runner: the visit re-runs it
// until the five-op budget is spent, every visit, and the object's script stops there.
```

Above `size_t sysHi = 0x1786, cap = ((size_t)rawLen + 8 > sysHi ? (size_t)rawLen + 8 : sysHi) + 8;`:

```
// The engine's own programs in the script image at their ROM addresses. After the script is decompressed
// to $7F:2000 (C0/56D4), C0/5CEC copies templates in with MVN (disasm/notes/battle_forest_return.md AD.3a):
//   5CEE  C0:5D37 -> $7F3700, $20 bytes   the battle-return regroup (IP 16FF: op 0xDA / C0/5B1F)
//   5CFC  C0:5D50 -> $7F3720, $20 bytes   op 0xD9's walk program, party slot 0 (IP 171F)
//   5D0A  C0:5D50 -> $7F3740, $20 bytes   ... slot 1 (IP 173F)
//   5D18  C0:5D50 -> $7F3760, $20 bytes   ... slot 2 (IP 175F)
//   5D26  C0:5D68 -> $7F3780, $06 bytes
// $7F2000 + k is raw[k] (an IP is an offset from $7F2001), so they land at raw[0x1700..0x1785]. The largest
// shipped script is 0x16FA bytes. rawLen stays the script's own length. The gap reads 0 (op 0x00, Return),
// which also covers opLen's over-read of up to b[o+5] past a truncated script.
```

Above `g_loadSongPrice = -1;`:

```
// The location song, staged before the init pass (see g_carrySong; audio_commands.md sec. 7). C0/1B5F-1B73
// stages the $81 (00,FF,FF) stop in $1E00-$1E03; C0/1B7F-1B86 commits the shadow and the $10 play command.
// This is plain WRAM and runs with or without an APU, so a CT_NOAUDIO run has the same WRAM.
// A held song: C0/1B53 `LDA $7F01ED / BEQ`; non-zero takes C0/1B59 (`LDA $7E29AE / BRA ->1B83`): no stop,
// no $F6 record, and the current song is re-posted. C2/2F0F and C2/18F1 test the same byte. The attract
// sets it with its first op (`56 01 ED 01`) and never clears it, so all its scenes keep song $18.
```
