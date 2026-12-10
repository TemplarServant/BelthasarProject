# Source comments as they stood before the comment pass (2026-12-10)

Every comment block the pass shortened, verbatim, by file and by the code line under it. The topical notes hold
the same detail where it belongs; this file is the complete record.

## src/battle.c (rc_battle_1.py)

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
//   3            C1/30E1  arm $20, CC/F5FE, INC $A478; not modelled: its $2300 HUD-buffer write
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

## src/battle.c (rc_battle_2.py)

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
// (battleMenuPassTail) and the renderer (battle_draw.c battleTargetCursorRender).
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

## src/battle.c (rc_battle_3.py)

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

## src/battle.c (rc_battle_4.py)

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

## src/battle.c (rc_battle_5.py)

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

## src/battle_move.c (rc_battle_move.py)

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
