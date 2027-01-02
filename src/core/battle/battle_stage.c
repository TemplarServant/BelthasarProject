// battle_stage.c - who is in a fight: the party's gear and stats, the enemies' staging, the combat's start.
#include "battle_ram.h"
#include "romview.h"
#include <stdlib.h>
#include <string.h>
#include "battle_core_priv.h"

// ------------------------------------------------------------------- Staging
// PC battle-block destinations, ROM ptr table FD/A80B (seats 0-2 = PCs; 0x5FAD+ = the enemy slots).
const uint16_t kPcBlock[3] = { 0x5E2D, 0x5EAD, 0x5F2D };

// FD/B033: an item id -> the byte offset of its stat record inside bank $CC. Returns -1 for an id
// with no record (FD/B0B5 `CMP #F2 / BCS ->B0D4` returns with X untouched).
static int battleItemRecOff(int id) {
  if (id < 0x5A) return (int)ROM_EQ_WEAPON + id * 5;
  if (id < 0x7B) return (int)ROM_EQ_ARMOR  + (id - 0x5A) * 3;
  if (id < 0x94) return (int)ROM_EQ_HELMET + (id - 0x7B) * 3;
  if (id < 0xBC) return (int)ROM_EQ_ACCESS + (id - 0x94) * 4;
  if (id < 0xF2) return (int)(ROM_ITEM_AMOUNT_TBL - 0x0C0000u) + (id - 0xBC) * 4;
  return -1;
}
// One C1/CF15 pass (a 3-seat loop over FD/A80B; the caller passes source offset $06, destination $08 and
// count $0A): block[dst .. dst+n-1] = $CC:0000[FD_B033(block[src]) .. +n-1] (1CF2D-1CF35).
static void battleEquipCopy(uint8_t* s, const uint8_t* rom, long romLen,
                            unsigned blk, int srcOff, int dstOff, int n) {
  if (!s || !rom) return;
  int off = battleItemRecOff(s[blk + srcOff]);
  if (off < 0) return;
  for (int i = 0; i < n; i++) {
    long a = 0x0C0000L + off + i;
    if (a >= romLen) break;
    s[blk + dstOff + i] = CtRomByte(rom, 0x400000L, (long)(a));
  }
}
// The PC attack record per character id: C1/BFF3 seat -> charId, C1/BFFF CC/2583 -> the action id, C1/D53A / D5CD
// CC/1BEB, C1/D5EF CC/213F -> $AEE6..$AEF1 (+5 = the formula type, +9 = the power); no weapon-class branch. `type` and
// `pow` are always written; returns the record index. battle_pc_damage_formulas.md sec. 1.
int battlePcAtkRecord(const uint8_t* s, const uint8_t* rom, int atkCmb, int* type, int* pow) {
  int rec = 0x3A;                                            // the ROM's own value for 4 of 7 charIds
  int cid = (s && atkCmb >= 0 && atkCmb < 3) ? s[BR_ROSTER_ID + atkCmb] : 0xFF;
  if (rom && cid < 8) {
    int act = CtRomByte(rom, 0x400000L, (long)(ROM_PC_ACTION_SEL + cid));                  // C1/BFFF
    int r   = CtRomByte(rom, 0x400000L, (long)(ROM_PC_ACT_REC + act * 11 + 5));            // C1/D5CD ($B2C7 = 0: the first entry)
    if (!(r & 0x80)) rec = r;                                // C1/D5D4 BIT #80 = list terminator
  }
  if (type) *type = rom ? CtRomByte(rom, 0x400000L, (long)(ROM_PC_ATK_REC + rec * 12 + 5)) : 1;
  if (pow)  *pow  = rom ? CtRomByte(rom, 0x400000L, (long)(ROM_PC_ATK_REC + rec * 12 + 9)) : 8;
  return rec;
}

// C1/FC00-FC7B, the boot's equipment derive for one PC block: C1/CF15 copies the weapon / helmet / armor / accessory
// records over the sheet's FF placeholders, +0x3E = min(0xFF, +0x37 + +0x48 + +0x70). FD/B141 / FD/B14D apply one
// stat-bonus pair ([flags, amount] in bank CC, MSB first). battle_pc_damage_formulas.md sec. 3.
static void battleStatBonusPair(uint8_t* s, const uint8_t* rom, long romLen, unsigned blk, int idx) {
  long x = 0x0C0000L + 0x29D7L + (long)idx * 2;                  // B14D-B157: A*2 + $0E
  if (x + 1 >= romLen) return;
  int amt = CtRomByte(rom, 0x400000L, (long)(x + 1)), f = CtRomByte(rom, 0x400000L, (long)(x));                              // B159 $0A / B15F $04
  static const struct { int off, cap; } st[7] = { {0x36,0x63}, {0x38,0x10}, {0x37,0x63}, {0x3A,0x63},
                                                  {0x3B,-1}, {0x39,0x63}, {0x3C,0x63} };
  for (int k = 0; k < 7; k++, f = (f << 1) & 0xFF) {             // BPL / ASL $04, seven times
    if (!(f & 0x80)) continue;
    int v = s[blk + st[k].off] + amt;
    if (st[k].cap < 0) v = (v > 0xFF) ? 0xFF : v;                // B1CB BCC / LDA #FF
    else { v &= 0xFF; if (v >= st[k].cap) v = st[k].cap; }       // CMP #cap / BCC / LDA #cap
    s[blk + st[k].off] = (uint8_t)v;
  }
}
// C1/CF69 -- the record's +5 byte: low nibble = amount, high four bits = which of +3F/+40/+41/+42 get it
// (MSB first, plain 8-bit adds, no ceiling).
static void battleStatBonusRes(uint8_t* s, const uint8_t* rom, long romLen, unsigned blk, long rec) {
  if (rec + 5 >= romLen) return;
  int f = CtRomByte(rom, 0x400000L, (long)(rec + 5));                                          // CF6C LDA $CC0005,X / BNE
  if (!f) return;
  int amt = f & 0x0F;
  for (int k = 0; k < 4; k++, f = (f << 1) & 0xFF)
    if (f & 0x80) s[blk + 0x3F + k] = (uint8_t)(s[blk + 0x3F + k] + amt);
}
static void battlePcEquipDerive(uint8_t* s, const uint8_t* rom, long romLen, unsigned blk, int aeff) {
  if (!s || !rom) return;
  // C1/CE40 `LDA $AEFF,X / CMP #FF / BNE / JMP C1/CF14`: the base-stat copy and the equipment bonuses skip a seat
  // C1/FB06 emptied ($A09B), whose block keeps the sheet's own +36..+42; the C1/CF15 copies and C1/FC5D-FCEC below run
  // on all three seats.
  if (aeff != 0xFF) {
    // C1/CE3A (the three seats, C1/FBF3-FBFD): the sheet's +0B..+11 become the battle stats +36..+3C, then the weapon,
    // armor and helmet records add their bonuses (FD/B141, C1/CF69). battle_pc_damage_formulas.md, "Source notes".
    s[blk + 0x36] = s[blk + 0x0B]; s[blk + 0x38] = s[blk + 0x0D]; s[blk + 0x37] = s[blk + 0x0C];   // CE59-CE68
    s[blk + 0x3A] = s[blk + 0x0F]; s[blk + 0x3B] = s[blk + 0x10];                                   // CE6B-CE74
    s[blk + 0x39] = s[blk + 0x0E]; s[blk + 0x3C] = s[blk + 0x11];                                   // CE77-CE80
    static const struct { int field, sub, base; } eq[3] = { {0x29, 0x00, 0x06A4}, {0x28, 0x5A, 0x08C0},
                                                            {0x27, 0x7B, 0x0986} };
    for (int k = 0; k < 3; k++) {                                  // CE83 / CEB0 / CEE2
      int id = (s[blk + eq[k].field] - eq[k].sub) & 0xFF;          // `SEC / SBC #sub` in 8 bits (TDC above)
      long rec = (long)ROM_BANK_CC + eq[k].base + (long)id * 6;            // C1/C90B: id * 6, `ADC #base`
      if (rec + 5 >= romLen) continue;
      if (CtRomByte(rom, 0x400000L, (long)(rec + 4))) battleStatBonusPair(s, rom, romLen, blk, CtRomByte(rom, 0x400000L, (long)(rec + 4)));   // JSL FD/B141 ($0E = $29D7)
      battleStatBonusRes(s, rom, romLen, blk, rec);                                // JSR C1/CF69
    }
  }
  battleEquipCopy(s, rom, romLen, blk, 0x29, 0x43, 6);         // 1FC08: weapon
  battleEquipCopy(s, rom, romLen, blk, 0x27, 0x70, 3);         // 1FC17: helmet
  battleEquipCopy(s, rom, romLen, blk, 0x28, 0x48, 3);         // 1FC26: armor
  battleEquipCopy(s, rom, romLen, blk, 0x2A, 0x4B, 4);         // 1FC35: accessory
  int def = (int)s[blk + 0x37] + (int)s[blk + 0x48] + (int)s[blk + 0x70];   // 1FC5D-1FC7B
  s[blk + 0x3E] = (uint8_t)(def > 0xFF ? 0xFF : def);          // 1FC71 CMP #00FF / BCC
  // 1FC7F: the accessory's stat pair -- `LDA $004C,Y / BIT #40 / BEQ / LDA $004D,Y / BEQ`, then JSL FD/B14D
  // with that byte in A ($0E = $29D7): the same walk as the equipment's.
  if ((s[blk + 0x4C] & 0x40) && s[blk + 0x4D]) battleStatBonusPair(s, rom, romLen, blk, s[blk + 0x4D]);
  // 1FC98-1FCEC: +3D, the attack. `LDA $AEFF,Y / CMP #01|#02` picks +3A (Marle, Lucca) else +36 as the stat.
  // Note: the other term is `LDA $CC0000,X` read after 1FCC8/1FCD1 `LDX $12` reloaded X with the block
  // address, so it is the ROM byte at CC:[block]; the weapon-record index 1FCB1 put in X is discarded. The
  // 16-bit `ADC / BCC` cannot carry for two bytes, so the low byte is stored.
  { int cid = aeff;                                              // 1FCBD LDA $AEFF,Y (FF once C1/FB06 emptied it)
    int stat = (cid == 1 || cid == 2) ? s[blk + 0x3A] : s[blk + 0x36];
    long rb = 0x0C0000L + (long)blk;
    if (rb < romLen) s[blk + 0x3D] = (uint8_t)(stat + CtRomByte(rom, 0x400000L, (long)(rb))); }
}
// ---- The strip's enemy-name list (CC/ECB2-CED86) ----
// Built once at staging: CC/ECB2 walks the 8 slots (`$96F8,X` present, `$9FFA,X` hidden), dedupes the ids into $98FF,
// counts into $98CC[k] and copies CC:6500 + id*11 to $7EACBC + k*24. battle_hud_enemy_names.md.
static void battleStageEnemyNames(CtBattleHost* h) {
  uint8_t* s = h->mem;
  int ids[3] = { -1, -1, -1 }, cnt[3] = { 0, 0, 0 };
  for (int slot = 0; slot < 8; slot++) {
    const uint8_t* rec = s + BR_ENEMY_STAGE_REC + slot * 12;
    if (rec[6] & 0x80) continue;                       // CC/ECC0 `LDA $96F8,X / BEQ`  -- slot empty
    if (rec[7] & 0x80) continue;                       // CC/ECC5 `LDA $9FFA,X / BMI`  -- slot hidden
    int id = rec[5], k = 0;
    while (k < 3 && ids[k] >= 0 && ids[k] != id) k++;  // CC/ECCE-ECDB: already in the list?
    if (k >= 3) continue;                              // (a 4th distinct type: the ROM runs its cursor off
    if (ids[k] < 0) ids[k] = id;                       //  the end of the 3-entry list -- see the dossier)
    cnt[k]++;                                          // CC/ECE6 `INC $80,X`
  }
  for (int k = 0; k < 3; k++) {
    s[BR_ENEMY_TYPE_ID + k * 2] = (uint8_t)(ids[k] < 0 ? 0xFF : ids[k]);      // the distinct-id list  (CC/ECDF)
    s[BR_ENEMY_TYPE_ID + 1 + k * 2] = (uint8_t)(ids[k] < 0 ? 0xFF : 0x00);        //   high byte 0xFF = unused (CC/ED09)
    s[BR_ENEMY_TYPE_COUNT + k] = (uint8_t)cnt[k];                                // per-type count (CC/ECF4-ED00)
    if (ids[k] < 0) continue;                                       // CC/ED0C BMI: no row written
    uint8_t* dst = s + BR_ENEMY_NAMES + k * 24;                             // CC/ED53: dest = $ACBC + $80*12,
    memset(dst, 0xFF, 24);                                          //   $80 = k*2 -> 24-byte stride
    if (gRom && gRomLen >= (long)(ROM_ENEMY_NAMES + 256 * 11))
      CtRomCopy(dst, gRom, gRomLen, ROM_ENEMY_NAMES + (long)ids[k] * 11, 11);   // CC/ED20-ED47 + the ED60 copy
  }
  // CT_BATTLE_STAGEDBG: the built list, one line per row.
  if (getenv("CT_BATTLE_STAGEDBG")) {
    for (int k = 0; k < 3; k++) {
      if (ids[k] < 0) continue;
      char nm[16] = ""; CtBattleEnemyName(ids[k], nm, sizeof nm);
      fprintf(stderr, "enemynames: row%d id=%02X x%d '%s'\n", k, ids[k], cnt[k], nm);
    }
  }
}
uint8_t gDeathScanPend[11];                              // a death with no routine whose CF/FE20 stores wait for C1/881C
void stageAll(CtBattleHost* h) {
  uint8_t* s = h->mem;
  // (0) FD/B2DE, the demo battle's character sheets (C1/FA8F `JSL FDB2DE`, then C1/FA93 `JSL FDB22E`): with `$2989` bit
  // 5, FD/B33F copies CC:0000..022F -> $2600..$282F and FD/B2EC sets each sheet's level bytes and HP/MP from FD:[B99C +
  // $29AC*2]. battle_boot.md, "Source notes".
  if (s[BR_BATTLE_FLAGS] & 0x20 && gRom && gRomLen >= ROM_AI_ACTION_LEN) {
    s[0xAF1D] = 0; s[BR_PC_COUNT] = 3;                                         // FD/B33F-B344
    CtRomCopy(s + BR_CHAR_SHEET, gRom, gRomLen, ROM_BANK_CC, 0x230);                           // FD/B347-B354
    for (int x = 0; x < 0x200; x++) s[BR_INVENTORY_ID + x] = (uint8_t)x;           // FD/B356-B360
    int ti = s[BR_DEMO_BATTLE_INDEX] * 2;                                               // FD/B2EC-B2F3
    long src = 0x3D0000L | (CtRomByte(gRom, 0x400000L, (long)(ROM_DEMO_HPMP_PTRS + ti)) | (CtRomByte(gRom, 0x400000L, (long)(ROM_DEMO_HPMP_PTRS + ti + 1)) << 8));
    for (int y = 0; y < 0x280 && src + 8 <= gRomLen; y += 0x50, src += 8) {
      s[BR_CHAR_SHEET + 11 + y] = 0x23; s[BR_CHAR_SHEET + 14 + y] = 0x23; s[BR_CHAR_SHEET + 12 + y] = 0x80;   // FD/B2FD-B307
      CtRomCopy(s + BR_CHAR_SHEET + y + 3, gRom, gRomLen, src, 8);                              // FD/B30C-B32B (four LE words)
    }
  }
  // (0b) The command-block / confirm-FIFO state a battle starts from. CF/FB94 zero-fills the battle page
  // ($2D00..$ACEB), FD/A989 a second span, then FD/B7E1-B7E7 `STA $93F3 / $93FA / $9401` (A = FF: each
  // seat's command record +5) and CC/E30F-E318 `STA $99D4..$99D7` (A = FF: the confirm FIFO empty).
  // Note: only these bytes are written here; the engine keeps state of its own in the page CF/FB94 clears.
  memset(s + BR_CMD_RECORD, 0, 21);                                               // CF/FB94 (this span)
  memset(s + BR_CURSOR_OFFSET_X, 0, 0x16); memset(s + BR_POPUP_AT_CURSOR_OFFSET, 0, 11);                  // CF/FB94: the offsets and the flag the enemy
                                                                           //   loader's CC/EB95-EBBE set (PEEK_POKE'd 55 at
                                                                           //   $A00A: 00 by CF/FB9A, then CC/EBA0's INC)
  s[BR_CMD_RECORD + 5] = s[BR_CMD_RECORD + 12] = s[BR_CMD_RECORD + 19] = 0xFF;                                // FD/B7E1-B7E7
  // FD/B758-B767 (A = X = 0, FD/B732's `TDC / TAX`): the TP pool $B2DB-$B2DD that FD/ABF6 sums each kill into, $B2AF,
  // and $B2B0..$B2B5 -- the per-seat result flags (bit 7 a level-up, 08 / 04 / 02 a single / dual / triple tech,
  // C1/F205) the results sequencer FD/AD8C reads.
  s[BR_TP_POOL] = s[BR_TP_POOL + 1] = s[BR_TP_POOL + 2] = 0; s[BR_RESULT_LINE_FLAGS] = 0;
  for (int k = 0; k < 6; k++) s[BR_RESULT_SEAT_LEVELUP + k] = 0;
  // FD/B732-B73F `STX $16 / $18 / $1A / $1C / $1E / $20` (X = 0, sixteen bits): the direct page $16..$21 the effect
  // routines use as scratch. The field leaves its own values there; C1/E77B's `LDA $B1F6 / ADC $1A` reads $1B as the
  // high byte, so a stale one sent Zombor's MP drain to $6036 (leg 63: 1 MP instead of Crono's 10).
  memset(s + 0x16, 0, 0x0C);
  // FD/B79C-B7B4 (A = 0): `$AEB2` and, for X = 0..7, the death bytes `$AEB3,X` and the killed list `$AE85,X`.
  s[BR_DEATH_SCAN_REQ] = 0;
  for (int k = 0; k < 8; k++) s[BR_DYING_MARK + 3 + k] = s[BR_DEATH_LATCHED + 3 + k] = 0;
  memset(gDeathScanPend, 0, sizeof gDeathScanPend);
  s[BR_CONFIRM_FIFO] = s[BR_CONFIRM_FIFO + 1] = s[BR_CONFIRM_FIFO + 2] = s[BR_CONFIRM_FIFO + 3] = 0xFF; s[BR_CONFIRM_FIFO_DEPTH] = 0;     // CC/E30F-E318 / CF/FB94
  // CC/E321, the same run of `STA` with A = FF: the bracket pulse's counter $A4EF, so the frame service's
  // first INC (CF/E5AA, on the band's arm frame) reads 00.
  s[BR_BRACKET_PULSE_STEP] = 0xFF;
  // FD/A982: `TDC / LDX #AD89 / STA $0000,X / INX / CPX #B3F5 / BCC` -- the whole AI / command page,
  // $AD89..$B3F4, zeroed at staging. Note: stale bytes here matter, e.g. $AF15 bit 6 marks a slot hidden to
  // the alive test (C1/8158).
  memset(s + BR_STAGE_AMOUNT, 0, 0xB3F5 - BR_STAGE_AMOUNT);                                  // FD/A982-A98F
  // The span includes $AE91..$AE9B, the action-command bytes CC/F156 turns into the script's roles ($AE97/$AE98 stay 00
  // for an item). Then the ground shadow's attribute bytes: CF/FBAE -> $A5E3, CC/E37D `LDA #02 / STA $9F46`.
  // battle_boot.md, "Source notes".
  s[BR_OBJ_PRIORITY_BASE] = (uint8_t)((s[BR_BATTLE_FLAGS] & 0x10) | 0x20);                        // CF/FBAE-FBB5
  for (int k = 0; k < 11; k++) s[BR_OBJ_PRIORITY + k] = s[BR_OBJ_PRIORITY_DEFAULT + k] = s[BR_OBJ_PRIORITY_BASE];  // CC/E3F9-E406: the OAM priorities' defaults
  for (int k = 0; k < 8; k++) s[BR_FX_OBJ_PRIORITY + k] = s[BR_FX_OBJ_PRIORITY_DEFAULT + k] = s[BR_OBJ_PRIORITY_BASE];   // CC/E408-E412 (the effect objects')
  s[BR_OAM_PALETTE_BITS] = 0x02;                                                        // CC/E37D-E37F
  // (i) party seats: $AEFF+seat <- $2980 (FD/B26C-B277). Bit 7 set = empty slot -> 0xFF.
  int pcs = 0;
  for (int k = 0; k < 3; k++) {
    uint8_t id = s[BR_PARTY_CHAR_ID + k];
    s[BR_ROSTER_ID + k] = (id & 0x80) ? 0xFF : id;
    // ...and the staged roster $AF0A,Y, the gate C1/B279 reads before touching a combatant
    // (`LDA $AF0A,Y / CMP #FF`); C1/B28B/B28E copies it into $AEFF, so at staging the two are the same byte.
    s[BR_STAGED_ID + k] = s[BR_ROSTER_ID + k];
    if (!(id & 0x80)) pcs++;
  }
  s[BR_PC_COUNT] = (uint8_t)pcs;                          // PC count (FD/B27x; battle-side actor loop bound)
  s[BR_PARTY_ALL_DEAD] = 0;                                     // FD/B280 STZ $24 (the all-fallen flag C1/8133 tests)
  // FD/B280-B2A1: the character -> seat map $B1BE,charId (`LDA #FF` into $B1BE..$B1C4, then for each present
  // seat X `LDA $AEFF,X / TAY / TXA / STA $B1BE,Y`). A tech names its participants by character (CC:249F)
  // and the executor turns them into seats through this map (C1/D605, C1/CC76).
  for (int c = 0; c < 7; c++) s[BR_CHAR_SEAT + c] = 0xFF;
  for (int k = 0; k < 3; k++) if (s[BR_ROSTER_ID + k] != 0xFF && s[BR_ROSTER_ID + k] < 7) s[BR_CHAR_SEAT + s[BR_ROSTER_ID + k]] = (uint8_t)k;
  // (ii) enemy ids from the staged slot records $29BF+12k (FD/B2A9-B2D8: +5 = id, +6 bit 7 = empty,
  // +7 bit 7 = hidden -> not alive and $AF15 |= 0x80).
  for (int slot = 0; slot < 8; slot++) {
    const uint8_t* rec = s + BR_ENEMY_STAGE_REC + slot * 12;
    if (rec[6] & 0x80) { s[BR_ENEMY_ALIVE_ID + slot] = 0xFF; s[BR_ENEMY_ID + slot] = 0xFF; continue; }
    s[BR_ENEMY_ALIVE_ID + slot] = rec[5];
    s[BR_ENEMY_ID + slot] = rec[5];
    if (rec[7] & 0x80) { s[BR_ENEMY_ALIVE_ID + slot] = 0xFF; s[BR_ENEMY_HIDDEN_FLAGS + slot] |= 0x80; }   // hidden (FD/B2C1-C6)
  }
  // Note: $AEC6 is the slot count, not the enemy count. FD/B2C9 `INC $AEC6` is the branch target of both
  // the empty test (B2AC BMI) and the hidden test (B2BA BPL), so it runs on all 8 passes of the loop.
  s[BR_ENEMY_SLOT_COUNT] = 8;
  // (iii) PC battle blocks: 0x50-byte copy of the char sheet $7E2600 + charid*0x50 (FD/AE7D-AE8B).
  int copied[3] = { 0, 0, 0 };
  for (int seat = 0; seat < 3; seat++) {
    uint8_t id = s[BR_ROSTER_ID + seat];
    if (id == 0xFF || id >= 8) continue;
    memcpy(s + kPcBlock[seat], s + BR_CHAR_SHEET + (size_t)id * 0x50, 0x50);
    copied[seat] = 1;
  }
  // C1/FB06-FB33: the seats again, `$AEFF,X = $AF0A,X = FF`, then the party's id only where `$A09B,X` is clear (the
  // per-character flag the boot staged from $7F00B4, CF/FBB8) -- `INC $AEC5` per seat kept, `$AEC7 = $AEC5 + $AEC6`.
  // A character the scene keeps out of the fight (the Blackbird's guards fight Ayla alone) is copied above, keeps
  // its block and its $96F5 / $B1BE entries, and takes no seat: no ATB (FD/B7F1), no base stats (C1/CE40).
  { int n = 0;
    for (int x = 0; x < 3; x++) {
      s[BR_ROSTER_ID + x] = s[BR_STAGED_ID + x] = 0xFF;                                                // FB0B-FB10
      if (s[BR_EQUIP_STOLEN + x] || (s[BR_PARTY_CHAR_ID + x] & 0x80)) continue;                               // FB13 / FB1B
      s[BR_ROSTER_ID + x] = s[BR_STAGED_ID + x] = s[BR_PARTY_CHAR_ID + x]; n++;                                  // FB1D-FB23
    }
    s[BR_PC_COUNT] = (uint8_t)n;
    s[BR_TURN_ORDER_COUNT] = (uint8_t)(s[BR_PC_COUNT] + s[BR_ENEMY_SLOT_COUNT]); }                                       // FB2C-FB33
  // C1/FABE-FB03, after each seat's FD/AE52 copy: `LDA $5E2D(,seat) / CMP #05 / BNE` -- Ayla's weapon is her level's,
  // `LDA $5E3F / JSR C1/FDAE` (level / 0x18) `CLC / ADC #44` / `STA $5E56` (+0x29), before C1/FC08 derives the block.
  // battle_pc_damage_formulas.md.
  for (int seat = 0; seat < 3; seat++) {
    unsigned b = kPcBlock[seat];
    if (s[b] == 0x05) s[b + 0x29] = (uint8_t)(0x44 + s[b + 0x12] / 0x18);
  }
  for (int seat = 0; seat < 3; seat++) {
    if (!copied[seat]) continue;
    uint8_t id = s[BR_PARTY_CHAR_ID + seat];
    // FD/B3FE -- the four resistance bytes +3F..+42 (`LDA $AEFF,X / CMP #FF / BEQ`: a seated character only): `LDA #04`
    // into all four, then the sheet's +01 picks one of them for 05 (`BIT #80/#40/#20/#10` -> +3F/+40/+41/+42; none set
    // -> all stay 04). C1/CF69 later adds the equipment's nibbles on top.
    if (s[BR_ROSTER_ID + seat] != 0xFF) {
      unsigned b = kPcBlock[seat]; uint8_t e = s[b + 0x01];
      for (int k = 0; k < 4; k++) s[b + 0x3F + k] = 0x04;                                  // FD/B405-B410
      int k = (e & 0x80) ? 0 : (e & 0x40) ? 1 : (e & 0x20) ? 2 : (e & 0x10) ? 3 : -1;     // FD/B413-B431
      if (k >= 0) s[b + 0x3F + k] = 0x05; }                                                // FD/B432
    battlePcEquipDerive(s, gRom, gRomLen, kPcBlock[seat], s[BR_ROSTER_ID + seat]);   // C1/CE3A + C1/FC00-FCEC
    if (getenv("CT_BATTLE_TRACE")) {   // the derived block, per boot
      const uint8_t* b = s + kPcBlock[seat];
      fprintf(stderr, "pcblock seat=%d cid=%d eq=%02X/%02X/%02X/%02X +36=%02X +37=%02X +3A=%02X"
                      " +3E=%02X +43=%02X +45=%02X +48=%02X +70=%02X\n",
              seat, id, b[0x27], b[0x28], b[0x29], b[0x2A], b[0x36], b[0x37], b[0x3A],
              b[0x3E], b[0x43], b[0x45], b[0x48], b[0x70]);
    }
  }
  // (iii.a) FD/AE9E-AEC3: each seat's accessory id (block +0x2A) into $B3BA/$B3BB/$B3BC, counting the $A9s
  // into $B3BD. C1/CBF6 reads it to scale a tech's MP cost (A2 halves, A3 quarters).
  s[BR_ACCESSORY_A9_COUNT] = 0;                                     // (inside FD/A982's `STA $0000,X` clear of $AD89..$B3F4)
  for (int seat = 0; seat < 3; seat++) {
    s[BR_SEAT_ACCESSORY + seat] = s[kPcBlock[seat] + 0x2A];
    if (s[BR_SEAT_ACCESSORY + seat] == 0xA9) s[BR_ACCESSORY_A9_COUNT]++;
  }
  // (iii.b) The $1C48 equipped-weapon records (FD/AF04): 3 entries of stride 5; +0 = `LDA $0029,X` (the weapon id, `BEQ`
  // at 3DAF18 leaves the record blank), +2/+3 = #80 / #01 (3DAF5F/3DAF64). +4 (the 3DAF4D LSR loop) is not derived and
  // not written. battle_sfx_ops_inputs.md sec. 1.3.
  for (int seat = 0; seat < 3; seat++) {
    uint8_t* rec = s + BR_PC_WEAPON + (size_t)seat * 5;                // stride 5 (3DAF6C `ADC #0005`)
    uint8_t w = s[kPcBlock[seat] + 0x29];                        // 3DAF13 `LDA $0029,X`
    rec[0] = w;                                                   // 3DAF2E `STA $001C48,X`
    if (w) { rec[2] = 0x80; rec[3] = 0x01; }                     // 3DAF5F / 3DAF64 (skipped by 3DAF18 BEQ)
  }
  // (iv) enemy stat blocks from ROM CC/4700 + id*23 (FD/B438-B4D0, block = $5FAD + slot*0x80), eight of
  // them: FD/B438 derives Y = slot*0x80 with no bound of its own, and C1/8357's sweep runs `CPY #0400` =
  // 8 passes.
  for (int slot = 0; slot < 8; slot++) {
    uint8_t id = s[BR_ENEMY_ID + slot];
    uint32_t b = ENEMY_BLOCK(slot);
    if (id == 0xFF) {                                // empty slot: id FF, HP 1/1 (battle_boot.md sec. 2)
      s[b + 0] = 0xFF;
      s[b + 3] = 1; s[b + 4] = 0; s[b + 5] = 1; s[b + 6] = 0;
      continue;
    }
    s[b + 0] = id;
    if (gRom && gRomLen >= (long)(ROM_ENEMY_STATS + 256 * 23)) {
      const uint8_t* rec = CtRomPtr(gRom, gRomLen, ROM_ENEMY_STATS + (long)id * 23, 23);
      s[b + 3] = rec[0]; s[b + 4] = rec[1];          // curHP  (FD/B460 writer; GATO $6130 = 0x004C)
      s[b + 5] = rec[0]; s[b + 6] = rec[1];          // maxHP  (FD/B475; the rec HP word duplicated)
      s[b + 0x12] = rec[2];                          // rec+2 -> $5FBF,Y
      memcpy(s + b + 0x22, rec + 3, 5);              // rec+3..7 -> $5FCF+,Y
      s[b + 0x20] = s[b + 0x25]; s[b + 0x21] = s[b + 0x26];   // FD/B49F-B4A8: +25 -> $5FCD,Y, +26 -> $5FCE,Y
      // FD/B438's tail is two copies: FD/B4AF-B4BE moves 12 bytes (`CMP #0C`) to block+0x37 and FD/B4C4-B4D3
      // moves 3 more (`CMP #03`) to `$5FC6,Y` = block+0x19 (+0x1B is read by the enemy attack-record law).
      memcpy(s + b + 0x37, rec + 8, 12);             // rec+8..19  -> block+0x37
      memcpy(s + b + 0x19, rec + 20, 3);             // rec+20..22 -> block+0x19 ($5FC6,Y)
    }
  }
  // C1/FAB9 `JSL FDB121`, right after the FD/B438 loop: `LDA $5E47,X / AND #03 / STA $A020,Y` eight times,
  // X += $80 -- block +0x1A & 3 into `$A01D,cmb` for the eight enemy slots. CD/0043's D0087 reads bit 0
  // (the boss death, CD/0E05 #38).
  for (int slot = 0; slot < 8; slot++) s[BR_ENEMY_DEATH_BITS + slot] = (uint8_t)(s[ENEMY_BLOCK(slot) + 0x1A] & 0x03);
  // (v) C1/EA9D zeroes the status region at combat reset: +0x1E is cleared here (stale bits would read as live sleep at
  // C1/8660 and C1/DCAD). +0x1F is left to the source and +0x22..+0x26 stay as staged in (iv). battle_status_pipeline.md
  // sec. 2/9 and "Source notes".
  for (int seat = 0; seat < 3; seat++) s[BR_COMBATANT_BLOCK + seat * 0x80 + 0x1E] = 0;
  for (int slot = 0; slot < 8; slot++) s[ENEMY_BLOCK(slot) + 0x1E] = 0;   // all eight blocks (iv)
  // (vi) the strip's enemy-name list, built once here (CC/ECB2, above).
  battleStageEnemyNames(h);
}

void battleCombatStart(CtBattleHost* h) {
  uint8_t* s = h->mem;
  // (The entrance ladder is left alone here: CC/F06B's wipe belongs to the action open (CtBattlePcLadderWipe), and
  //  what $9907,X holds when the idle loop starts is what the ladder itself published, stepped by the copier's own
  //  64-frame loop before combat (CtBattlePcLadderArm).)
  int firstActor = s[BR_TURN_ORDER];                           // $B163[0] = fastest present combatant (C1/808B)
  // ---- Boot RNG block (C1/8040-80E6): two sampling-with-retry shuffles, the head of the $26 stream. Shuffle 1
  // (C1/8072, rand(0..$AEC7)) writes the order $B163[k]; shuffle 2 (C1/80AD, rand(0..8)) fills $B23A with the present
  // slots (C1/80C6). battle_facing_engine.md session 9 and "Source notes".
  {
    const uint8_t* rom = CtBattleRom(NULL);
    // The RNG cursor is seeded from $29AD: C1/800A-8011 `LDA $29AD / STA $26 / STA $B3E6`, one load and two stores,
    // so the main and the crit stream start at the same persistent cursor. The fight's end hands the final $26
    // back (C1/8443 `LDA $26 / STA $29AD`). $29AD's only other accessors are the menu's C2/805E and C2/E6A8
    // (`LDA $0D00 / STA $29AD`); bank C0 never touches it, so it persists in WRAM between fights.
    s[0x26] = s[BR_RNG_CURSOR_KEPT];                                // C1/800A-800D
    // C1/FD5E-FDA3, the last arithmetic of the setup (C1:8012 `JSR C1/FA8B`): per enemy slot $AE5D,X = 0, then for a
    // present one bit 7 when CC/5E05 (+5, the charm) != 0 and bit 6 when CC/5E04 (+4, the drop) != 0 (offset id*7 by
    // C1/C90B). It leaves $2E = 0000 for the first shuffle draw's C1/C92A. battle_boot_turns.md, "Source notes".
    for (int x = 0; x < 8; x++) {
      s[0x00] = (uint8_t)x; s[0x01] = 0x00;             // C1/FD5E STX $00 / FD9D INC $00
      s[BR_ENEMY_LOOT_FLAGS + x] = 0x00;                             // C1/FD60-FD63 TDC / STA $AE5D,X
      uint8_t id = s[BR_ENEMY_ALIVE_ID + x];                       // C1/FD66
      if (id == 0xFF) continue;                         // C1/FD69-FD6B CMP #FF / BEQ
      s[0x28] = id; s[0x29] = 0x00;                     // C1/FD6D-FD6E TAX / STX $28
      s[0x2A] = 0x07; s[0x2B] = 0x00;                   // C1/FD70-FD73 LDX #0007 / STX $2A
      battleMul16(s, 0);                                // C1/FD75 JSR C1/C90B
      s[0x02] = s[0x2C]; s[0x03] = s[0x2D];             // C1/FD78-FD7A LDX $2C / STX $02
      if (rom) {
        long off = ROM_REWARD_TBL + (s[0x2C] | (s[0x2D] << 8));
        if (CtRomByte(rom, 0x400000L, (long)(off + 5))) s[BR_ENEMY_LOOT_FLAGS + x] = 0x80;         // C1/FD7E-FD88
        if (CtRomByte(rom, 0x400000L, (long)(off + 4))) s[BR_ENEMY_LOOT_FLAGS + x] |= 0x40;        // C1/FD8D-FD9A
      }
    }
    s[0x00] = 0x08;                                     // C1/FD9D-FDA3: the loop leaves $00 = 8
    // C1/FDA5 JSL FD/B223: $AE6D[i] = i over the eleven seats. Note: this must come after FD/A982's clear of
    // $AD89..$B3F4 (C1/8000's staging), which covers $AE6D.
    battleRedirectInit(s);
    // C1/FDA9 JSL FD/AEC4: a PC whose accessory (+2A, $5E57/$5ED7/$5F57) is AB gets +23 bit 2 ($5E50 |= 04) -- the bit
    // C1/B4AA's chaos swap masks out (`($5E4B ^ $5E50) & $5E4B & 04`).
    for (int k = 0; k < 3; k++)
      if (s[BR_COMBATANT_BLOCK + 42 + k * 0x80] == 0xAB) s[BR_COMBATANT_BLOCK + 35 + k * 0x80] |= 0x04;   // FD/AEC4-AEF1
    // C1/8019-8029: `STZ $B31F / LDA $2989 / AND #20 / STA $B31F / LDA $2989 / AND #DF / STA $2989` -- the demo bit is
    // saved and cleared before the two shuffles, because C1/AF22's `BIT #20 / TXA` would otherwise answer X (0) to
    // every draw without advancing $26. C1/80EB puts the bit back (below).
    s[BR_DEMO_FLAG_SAVED] = (uint8_t)(s[BR_BATTLE_FLAGS] & 0x20); s[BR_BATTLE_FLAGS] &= (uint8_t)~0x20;
    if (rom) {
      uint8_t pool[16]; int n = 0;
      // C1/8048-8060: `LDA $AEFF,X / BMI / TAX / LDA $B1BE,X / INC A / STA $B16E,Y` -- every seat the staging put in
      // $AEFF, dead or not (the dead are taken out of $AEFF only later, C1/B2C3).
      for (int seat = 0; seat < 3; seat++) {
        uint8_t ch = s[BR_ROSTER_ID + seat];
        if (ch & 0x80) continue;                        // 1804D BMI
        pool[n++] = (uint8_t)(s[BR_CHAR_SEAT + ch] + 1);     // 18050-18056
      }
      for (int e = 8 + 3; e >= 4; e--) pool[n++] = (uint8_t)e;   // 0x0B..0x04 (C1/8063-8070)
      int total = n;                                    // $AEC7
      h->scanTotal = total;                             // the ready scanner's reload count (C1/847E)
      s[BR_TURN_ORDER_COUNT] = (uint8_t)total;                       // ...a WRAM byte: C1/847E reads it when the cursor is 0
      h->scanCur = 0;                                   // cursor $B185 seed (first tick DECs -> wraps to count-1)
      int filled = 0; int guard = 0;
      while (filled < total && guard++ < 4096) {
        int r = battleRng(s, rom, total - 1);           // table % $AEC7 (C1/807B; divisor = A)
        if (r >= total || pool[r] == 0xFF) continue;    // consumed -> redraw
        if (0xB163 + filled <= 0xB16D) s[BR_TURN_ORDER + filled] = (uint8_t)(pool[r] - 1);
        filled++; pool[r] = 0xFF;
      }
      // C1/8099-80A8: `LDA #FF / STA $B23A,X / LDA $AF0D,X / STA $B16E,X` -- the staged ids ($AF0D), not the present
      // ones ($AF02): a hidden slot (FD/B2B1: $AF02 = FF, $AF0D = its id, $AF15 bit 7) is shuffled too.
      for (int k = 0; k < 8; k++) { s[BR_AI_SLOT_RING + k] = 0xFF; pool[k] = s[BR_ENEMY_ID + k]; }
      int y = 0; guard = 0;
      for (;;) {
        int remain = 0;
        for (int k = 0; k < 8; k++) if (pool[k] != 0xFF) { remain = 1; break; }
        if (!remain || guard++ >= 4096) break;
        int r = battleRng(s, rom, 7);                   // table % 8 (C1/80B1; divisor = #08)
        if (r >= 8 || pool[r] == 0xFF) continue;
        s[BR_AI_SLOT_RING + (y++)] = (uint8_t)r;
        pool[r] = 0xFF;
      }
    }
  }
  // The initial ATB, the ROM's normaliser FD/B8F8-B93A: `initial = $B158[i] - (MIN - 1)`, MIN the smallest $B158 over
  // the present, nonzero combatants (the scan starts from slot 0's unconditionally, FD/B8FD). $B158 is the reload
  // (FD/B7EF..B85B, battleReload). battle_atb_reload.md; check field-battle-atb-initial-load.
  int atbMin = 0x100;
  // "Present" is the normaliser's own test, `$AEFF,X != FF` (FD/B90B / B923), for the PCs too: a seat the fight leaves
  // out keeps C1/FBDD's FF and never fills. battle_atb_reload.md, "Source notes".
  for (int i = 0; i < 11; i++) {                          // MIN over present, nonzero $B158 (FD/B8FD scan)
    if (!battlePresent(s, i) || s[BR_ROSTER_ID + i] == 0xFF) continue;
    int rel = s[BR_ATB_RELOAD + i];
    if (rel != 0 && rel < atbMin) atbMin = rel;
  }
  int atbBase = (atbMin >= 0x100) ? 0 : atbMin - 1;       // (min-1); no present combatant -> nothing to load
  for (int i = 0; i < 11; i++) {
    if (!battlePresent(s, i)) continue;
    if (s[BR_ROSTER_ID + i] == 0xFF) { s[BR_ATB_TIMER + i] = 0xFF; continue; }   // (left out: C1/FBDD's FF)
    int rel  = s[BR_ATB_RELOAD + i];
    int load = (rel > atbBase) ? rel - atbBase : 0;        // FD/B92F `SEC / SBC $00` -- clamp keeps it >= 0
    s[BR_ATB_TIMER + i] = (uint8_t)load;
  }
  // FD/B93B-B953: the three seats' gauges start empty, `$99DD,X` (the HUD's copy) and `$9F22,X` (the bar's max) := `$AFAB,X`.
  for (int i = 0; i < 3; i++) s[BR_ATB_GAUGE_TIMER + i] = s[BR_ATB_BAR_MAX + i] = s[BR_ATB_TIMER + i];
  // The AI's initial eval is C1/80E8 `JSR C1/8C09`, after the two shuffles and before C1/80EB puts the demo bit
  // back, so its draws run with bit 5 still clear and every one advances $26 (AF22's `BIT #20` exit is not taken).
  // C1/8C09 walks $B252 = 0..7: an enemy that is present ($AF02,X != FF, or $AF15,X bit 7) and not yet evaluated
  // ($B2B6,X = 0) goes through C1/AFD2.
  battleAiEvalAll(h);                                    // C1/80E8 JSR C1/8C09: conds with draws + target resolve +
                                                         //   movement arm ($5E0D/$5E15, C1/988E; the idle-tick walk
                                                         //   commits it)
  // C1/80EB-811D, the demo's arm: `LDA $2989 / ORA $B31F / STA $2989 / BIT #20 / BEQ` -- with bit 5,
  // `$AFAB/$AFAC/$AFAD = 01` (every PC one tick from ready) and `$AFAE..$AFB5 = FF` (no enemy ever acts). It runs
  // after the normaliser above and after the boot's entrance loop.
  s[BR_BATTLE_FLAGS] |= s[BR_DEMO_FLAG_SAVED];                                  // C1/80EB-80F1: the saved bit 5 back
  if (s[BR_BATTLE_FLAGS] & 0x20) {
    s[BR_ATB_TIMER] = s[BR_ATB_TIMER + 1] = s[BR_ATB_TIMER + 2] = 0x01;              // C1/80FB-8103
    for (int i = 0; i < 8; i++) s[BR_ATB_TIMER + 3 + i] = 0xFF;      // C1/8106-811D
  }
  if (getenv("CT_BATTLE_ATBTRACE")) {                   // the initial load, before any tick (FD/B935 image)
    fprintf(stderr, "atbload min=%02X base=%02X B158=", atbMin & 0xFF, atbBase & 0xFF);
    for (int i = 0; i < 11; i++) if (battlePresent(s, i)) fprintf(stderr, "%02X ", s[BR_ATB_RELOAD + i]);
    fprintf(stderr, "AFAB=");
    for (int i = 0; i < 11; i++) if (battlePresent(s, i)) fprintf(stderr, "%02X ", s[BR_ATB_TIMER + i]);
    fprintf(stderr, "\n");
  }
  // The same demo arm (C1/80EB-811D), applied over all eleven timers; $9F22 is left untouched.
  // Note: the ROM's tick then DECs a present enemy's FF to FE; this engine reads a timer of FF as "no ATB" and
  // leaves it. Both are hundreds of ticks from ready, and the demo's only action ends the fight.
  if (s[BR_BATTLE_FLAGS] & 0x20) {
    for (int i = 0; i < 3; i++)  s[BR_ATB_TIMER + i] = 0x01;
    for (int i = 3; i < 11; i++) s[BR_ATB_TIMER + i] = 0xFF;
  }
  battleQueueClear(s);                                  // ready-queue empty (per-seat $A6D9=FF, cursor/count 0)
  s[BR_CURRENT_CHOOSER] = 0xFF; s[BR_MENU_SUBMODE] = 0; s[BR_TARGET_SELECT_OPEN] = 0;               // no current actor (S2/sec. B)
  s[BR_CMD_CURSOR] = s[BR_CMD_CURSOR + 1] = s[BR_CMD_CURSOR + 2] = 0;                          // every seat's command row (CF/FB97's clear of $2D00..)
  h->iterPh = 0;                                         // this frame is the first head: C1/8120 INC $0027 and C1/106E
  s[BR_GROUP_UPLOAD_REQ] = 0; BT_SCHEDA4(h) = 0; s[BR_SCHED_GROUP] = 0;         // C1/3711 `STZ $E5 / STZ $A4`, the entrance loop's tail
}
