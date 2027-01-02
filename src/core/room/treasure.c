// The location's treasure chests: the records, the opened bits, the chest plane, the award and the message (treasure.h).
#include "rom_tables.h"
#include "treasure.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "romview.h"     // CtRomByte
#include "battle.h"      // CtBattleRom
#include "move.h"        // ctVmC1Gate
#include "menu.h"        // CtMenuItemName
#include "field_ram.h"
#include "battle_ram.h"
#include "field_vm.h"
#include "menu_ram.h"
#include "bank7f_ram.h"
#include "state_word.h"
#include "lead_collide.h"

// A byte of the ROM's tables (as the host's FR).
#define FR(o) CtRomByte(rom, rl, (long)(o))

// ---- Treasure chests (disasm/notes/field_treasure_chests.md) ----
// Its own engine subsystem: the records at $F5:F000, the plane C0/A712 ($7E:70C0), the probe C0/1DF4 (the A handler's
// fall-through C0/1ADC), the award C0/1E0C (opened bit $7F:0001 + (idx >> 3); JSL C1/8003) and the box, C0/1F87's
// machine with $0154 bit 5 and the $DE:FF00 strings.
#define CT_TREAS_TAB   ROM_TREASURE_PTRS          /* $F5:F000 -- 513 u16 local pointers, then the records */
#define CT_TREAS_BANK  0x350000L          /* file base of bank $F5                                */


// C0/A742-A76B (+ the alias re-index C0/A75D-A767): this location's treasure records.
int fieldTreasureList(int loc, CtTreasure* out, int cap) {
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom || loc < 0 || loc > 511 || rl < CT_TREAS_TAB + 514 * 2) return 0;
#define CT_TP(i) ((int)(FR(CT_TREAS_TAB + (long)(i) * 2) | (FR(CT_TREAS_TAB + (long)(i) * 2 + 1) << 8)))
  int base = CT_TP(0);                                       // A73C LDA $F5F000 / STA $1D06
  int beg = CT_TP(loc), end = CT_TP(loc + 1);                // A74A/A750  ($1D08 = beg, $1D56 = end)
  if (end <= beg) return 0;                                  // A754 CMP $56 / BEQ -> no treasure here
  for (int guard = 0; guard < 4; guard++) {                  // A75D: word0 == 0 -> word1 IS a location
    long r0 = CT_TREAS_BANK + beg;
    if (r0 + 4 > rl || FR(r0) || FR(r0 + 1)) break;
    int alias = FR(r0 + 2) | (FR(r0 + 3) << 8);
    if (alias < 0 || alias > 511) return 0;
    beg = CT_TP(alias); end = CT_TP(alias + 1);              // A767 BRA ->A748 (re-enter at ASL A / TAX)
    if (end <= beg) return 0;
  }
  int n = 0;
  for (int off = beg; off + 4 <= end && n < cap; off += 4) { // A76D CPX $56 / BCS -> done
    long a = CT_TREAS_BANK + off;
    if (a + 4 > rl) break;
    out[n].tile    = FR(a) | (FR(a + 1) << 8);
    out[n].payload = FR(a + 2) | (FR(a + 3) << 8);
    out[n].idx     = (off - base) / 4;                       // 1E24 SBC $1D06 / LSR / LSR
    n++;
  }
  return n;
#undef CT_TP
}
// The OPENED flag bank $7F:0001 + ((idx>>3) & 0x3F), bit table C0/FF20 = 01 02 04 08 10 20 40 80
// (C0/1E29-1E4C to set, C0/A7BC to test).
int fieldTreasureOpened(const uint8_t* glb, int idx) {
  if (!glb || idx < 0) return 0;
  return (glb[1 + ((idx >> 3) & 0x3F)] >> (idx & 7)) & 1;
}
void fieldTreasureSetOpened(uint8_t* glb, int idx) {
  if (!glb || idx < 0) return;
  glb[1 + ((idx >> 3) & 0x3F)] |= (uint8_t)(1 << (idx & 7));  // 1E46 ORA $D9 / STA $7F0001,X
}
// C0/A712-A7A8, the walk of the location's $F5:F000 records (after C0/A33B's map build, on every load and reload):
// the plane `$7E:70C0` filled with $80 and each record's slot at its tile (A712-A77E), then the pre-bump of an opened
// chest (A782-A7A8: C0/A7BC's bit, `$7E30C0,X` bit 0, $7E3000,X FE -> FF / E0 -> E1). Run right after
// fieldDoorListApply, C0/286C's order. field_treasure_chests.md.
int fieldChestPrebumpWram(uint8_t* s, const uint8_t* glb, int loc, int cw, int ch) {
  if (!s || !glb) return 0;
  (void)cw; (void)ch;
  CtTreasure rec[CT_TREAS_MAX];
  int n = fieldTreasureList(loc, rec, CT_TREAS_MAX), bumped = 0;
  int mask = s[FR_MAP_MASK_X] | (s[FR_MAP_MASK_Y] << 8);                                           // A777 AND $1E (16-bit)
  for (int row = 0; row < 0x40; row++) memset(s + FR_TREASURE_PLANE + row * 0x100, 0x80, 0x40);  // A712-A73A
  for (int i = 0; i < n; i++) s[FR_TREASURE_PLANE + (rec[i].tile & mask)] = (uint8_t)i;          // A771-A77E STA $7E70C0,X
  for (int i = 0; i < n; i++) {
    int x = rec[i].tile & mask;
    if (!fieldTreasureOpened(glb, rec[i].idx) || !(s[FR_TILE_PROP0 + x] & 0x01)) continue;   // A782 / A787-A78D
    uint8_t v = s[FR_MAP_BG1_CELLS + x];
    if (v == 0xFE) s[FR_MAP_BG1_CELLS + x] = 0xFF, bumped++;                                     // A793 / A7A3-A7A5
    else if (v == 0xE0) s[FR_MAP_BG1_CELLS + x] = 0xE1, bumped++;                                // A797-A79D
    if (getenv("CT_CHESTDBG"))
      printf("chestload: loc %d record %d tile %04X opened wram %02X -> %02X\n", loc, i, x, v, s[FR_MAP_BG1_CELLS + x]);
  }
  return bumped;
}
// C1/D005 (the AddItem leaf of JSL C1/8003, A=1), move.c's literal port: the scan covers all 0x100 slots, the first
// empty slot is kept in $AEF9 (with $AEFB its flag) and the id in $AEF7; an id already held bumps its count (cap 99),
// else the first empty slot takes it -- and on a full bag slot 0 (the ROM's $AEF9 = 0 default).
void fieldAddItem(uint8_t* s7, int itemId) {
  if (!s7 || itemId <= 0 || itemId > 0xFF) return;
  (void)ctVmC1Gate(s7, 1, itemId);                       // 1E70 LDA #01 / JSL C1/8003 -> C1/D005
}
// C1/D0A2 (the AddGold leaf, A=4): $2C53 is a 24-bit total, writer C1:D0B6, clamped at $98FFFF.
void fieldAddGold(uint8_t* s7, int amount) {
  if (!s7 || amount <= 0) return;
  uint32_t g = (uint32_t)s7[BR_GOLD] | ((uint32_t)s7[BR_GOLD + 1] << 8) | ((uint32_t)s7[BR_GOLD + 2] << 16);
  g += (uint32_t)amount;
  if ((g >> 16) > 0x98) g = 0x98FFFFu;
  s7[BR_GOLD] = (uint8_t)g; s7[BR_GOLD + 1] = (uint8_t)(g >> 8); s7[BR_GOLD + 2] = (uint8_t)(g >> 16);
}
// ---- Treasure message ----
// $DE:FF00 is a 5-entry u16 pointer table into bank $DE; C0/20F2 hands C2/0003 the result code $012A as the index.
// Entry 0 = "Got 1 {item}!", 1 = "Found {num}G!", 2 = "Empty!", in the dialogue's tokens (0x1F = the item name,
// 0x0E = the number). field_treasure_chests.md.
#define CT_TREAS_MSGTAB ROM_TREASURE_MSG_PTRS                                  /* $DE:FF00 */
#define CT_TREAS_DICT   ROM_TEXT_DICT_PTRS                                  /* $DE:FA00, 128 substrings   */
static char fieldCtChar(uint8_t c) {                               // assets/text.py parse_character
  if (c >= 0xA0 && c <= 0xB9) return (char)('A' + c - 0xA0);
  if (c >= 0xBA && c <= 0xD3) return (char)('a' + c - 0xBA);
  if (c >= 0xD4 && c <= 0xDD) return (char)('0' + c - 0xD4);
  switch (c) {
    case 0xDE: return '!'; case 0xDF: return '?'; case 0xE0: return '/'; case 0xE1: return '"';
    case 0xE2: return '"'; case 0xE3: return ':'; case 0xE4: return '&'; case 0xE5: return '(';
    case 0xE6: return ')'; case 0xE7: return '\''; case 0xE8: return '.'; case 0xE9: return ',';
    case 0xEA: return '='; case 0xEB: return '-'; case 0xEC: return '+'; case 0xED: return '%';
    case 0xEF: return ' '; case 0xF3: return '#';
  }
  return ' ';                                                      // the message strings use no others
}
static int fieldCtAppend(char* out, int o, int cap, const char* s) {
  for (; s && *s && o < cap - 1; s++) out[o++] = *s;
  return o;
}
// Decode one message-table entry, substituting the item name / the number.
int fieldTreasureMessage(int result, int itemId, int value, char* out, int cap) {
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom || !out || cap < 8 || rl < CT_TREAS_MSGTAB + 16 || result < 0 || result > 2) return 0;
  long ptr = CT_TREAS_MSGTAB + (long)result * 2;
  long off = ROM_BANK_DE + (CtRomByte(rom, 0x400000L, (long)(ptr)) | (CtRomByte(rom, 0x400000L, (long)(ptr + 1)) << 8));
  int o = 0;
  for (long a = off; a < rl && o < cap - 1; a++) {
    uint8_t v = CtRomByte(rom, 0x400000L, (long)(a));
    if (v == 0x00) break;                                          // terminator
    // 0x06 = newline + the token's own indent, drawn and never typed: '\x02', as the dialogue packer marks it (C0/2126
    // spends one iteration on the token). MEASURED on the rule's cartridge, playthrough leg 93 ("Got 1 Dark Mail!",
    // `06` + 13 x `EF` + "Got 1 {item}!"): `$0129` 06 on f26059, 07 on f26089 -- 30 iterations, the 3 spaces free; the
    // port typed them (33, its 07 on f26092) and the box's close came a frame early.
    if (v == 0x06) { o = fieldCtAppend(out, o, cap, "\n\x02\x02\x02"); continue; }
    if (v == 0x0D || v == 0x0E || v == 0x0F) {                     // {num}: the gold amount
      char nb[12]; snprintf(nb, sizeof nb, "%d", value);
      o = fieldCtAppend(out, o, cap, nb); continue;
    }
    if (v == 0x1F) {                                               // {item}: the item's own name
      char nb[24] = "";
      CtMenuItemName(rom, rl, itemId, nb, (int)sizeof nb);
      for (int k = (int)strlen(nb) - 1; k >= 0 && nb[k] == ' '; k--) nb[k] = 0;   // right-padded record
      o = fieldCtAppend(out, o, cap, nb); continue;
    }
    if (v >= 0x21 && v <= 0x9F) {                                  // dictionary substring
      long dp = CT_TREAS_DICT + (long)(v - 0x21) * 2;
      if (dp + 2 > rl) continue;
      long ds = CT_TREAS_DICT + ((CtRomByte(rom, 0x400000L, (long)(dp)) | (CtRomByte(rom, 0x400000L, (long)(dp + 1)) << 8)) - 0xFA00);
      if (ds < 0 || ds + 1 > rl) continue;
      int dn = CtRomByte(rom, 0x400000L, (long)(ds));                                            // [len][tokens], no nested refs
      for (int k = 0; k < dn && ds + 1 + k < rl && o < cap - 1; k++) {
        uint8_t t = CtRomByte(rom, 0x400000L, (long)(ds + 1 + k));
        if (t >= 0x9F) out[o++] = fieldCtChar(t);
      }
      continue;
    }
    if (v >= 0xA0) { out[o++] = fieldCtChar(v); continue; }
    /* every other control code renders nothing in these three strings */
  }
  out[o] = 0;
  return o;
}

// The host's treasure box. The ROM's is C0/1F87's $0129 state machine (ported: ct_vm.c, the message box machine) feeding
// the text engine C2/0003, whose field buffers are still the host's; what this file ports is
// its content and lifecycle: the string from $DE:FF00, the result code in $012A, the $0154 bit 5 that selects that
// table, and $0129 as the busy flag the probe reads (1DF4 LDA $29 / BNE ->1E09). The window, the auto position and the
// typewriter are the field textbox's; the text is injected into it below.
char g_chestMsg[96];
int  g_chestMsgLen = 0, g_chestMsgSeq = 0, g_chestUp = 0;
// A tile's place in the chest plane, through the map's masks $1D1F / $1D1E, built as 9AA1's.
static int chestPlaneMask(int cw, int ch) {
  return ((ch <= 16 ? 0x0F : ch <= 32 ? 0x1F : 0x3F) << 8) | (cw <= 16 ? 0x0F : cw <= 32 ? 0x1F : 0x3F);
}
// C0/A712, the treasure plane, built at every location load (callers C0/033C and C0/0A59). A745: fill $7E:70C0 with
// $80 (64 rows of $40 at stride $100), then for each record `A771 LDA $F50000,X / AND $1E / TAX / LDA $54 /
// STA $7E70C0,X`: the record's slot, bit 7 clear. The store is unconditional (A782's isOpened test gates only the
// pre-bump), so an opened chest keeps blocking. C0/9AA1 (CtCollisionSolidAt) is the only reader.
void fieldTreasurePlane(uint8_t* ram, int loc, int cw, int ch) {
  for (int row = 0; row < 64; row++) memset(ram + FR_TREASURE_PLANE + row * 0x100, 0x80, 0x40);
  CtTreasure rec[CT_TREAS_MAX];
  int n = fieldTreasureList(loc, rec, CT_TREAS_MAX), mask = chestPlaneMask(cw, ch);
  for (int i = 0; i < n; i++) ram[FR_TREASURE_PLANE + (rec[i].tile & mask)] = (uint8_t)i;
}
// C0/1DF4, the treasure probe (the A handler's fall-through), plus the award C0/1E0C-1E8F. Returns the ROM's result code
// ($012A): 0 = item, 1 = gold, 2 = already open; -1 = no chest (nothing found, or payload bit 14 = "award nothing",
// which returns at C0/1E63 without a box).
int fieldTreasureProbe(uint8_t* s7, uint8_t* glb, int loc, double px, double py, int pfac, int cw, int ch) {
  if (!s7 || !glb) return -1;
  if (s7[MR_FIELD_TEXTBOX_STATE]) return -1;                                   // 1DF4 LDA $29 / BNE ->1E09 (box busy)
  if (!s7[FR_PLAYER_CONTROL]) return -1;                                  // 1AC1 LDA $1F / BEQ (no player control)
  CtTreasure rec[CT_TREAS_MAX];
  int n = fieldTreasureList(loc, rec, CT_TREAS_MAX);
  if (n <= 0) return -1;                                       // A756: this location ships no records
  // The player's own $1801/$1881 = the high bytes of its 12.4 position; (px, py) is that word / 16.
  int fx16 = (int)(px * 16.0), fy16 = (int)(py * 16.0);
  int ptx = (fx16 >> 8) & 0xFF, pty = (fy16 >> 8) & 0xFF;
  int cx[2], cy[2], ncand;
  switch (pfac & 3) {                                          // JSR ($1E92,X) = 9A 1E C7 1E E0 1E F7 1E
    case 0:  cx[0] = ptx; cy[0] = pty - 1;                     // 1E9A UP: one tile...
             cx[1] = ptx; cy[1] = pty - 2; ncand = 2; break;   // 1EB1 ...then two (this facing only)
    case 1:  cx[0] = ptx; cy[0] = pty + 1; ncand = 1; break;   // 1EC7 DOWN
    case 2:  cx[0] = ptx - 1; cy[0] = pty; ncand = 1; break;   // 1EE0 LEFT
    default: cx[0] = ptx + 1; cy[0] = pty; ncand = 1; break;   // 1EF7 RIGHT
  }
  int mask = chestPlaneMask(cw, ch);
  for (int k = 0; k < ncand; k++) {
    int tile = ((cy[k] & 0xFF) << 8) | (cx[k] & 0xFF);
    int r = -1;
    for (int i = 0; i < n; i++)                                // the plane hit (A777 AND $1E) and the
      if ((rec[i].tile & mask) == tile && rec[i].tile == tile) { r = i; break; }   // 1E18 CMP $DB re-check
    if (r < 0) continue;                                       // 1EAD/1EDA BMI: bit7 set = nothing here
    int idx = rec[r].idx, pay = rec[r].payload, result, itemId = 0, value = 0;
    if (fieldTreasureOpened(glb, idx)) result = 2;             // 1E44 BNE ->1E8D  (LDA #02, no writes)
    else {
      fieldTreasureSetOpened(glb, idx);                        // 1E46 ORA / STA $7F0001,X
      g_collRam[FR_TRANSFER_REQ] |= 0x02;                               // 1E4C LDA #02 / TSB $17 -> C0/16DC
      s7[FR_CHEST_REQUEST_TILE] = (uint8_t)tile;                              // 1E50 LDX $DB / STX $5D -- the scene's WRAM: C0/16DC
      s7[FR_CHEST_REQUEST_TILE + 1] = (uint8_t)(tile >> 8);                       //   bumps it and C0/2758 closes the box when it leaves the camera
      if (pay & 0x8000) {                                      // 1E5C BMI ->1E7B: GOLD
        value = (pay << 1) & 0xFFFF;
        ctWordSet(s7, FR_TEXT_ARGS, value);   // 1E7C STA $0200
        fieldAddGold(s7, value);                               // 1E82 LDA #04 / JSL C1/8003
        result = 1;
      } else if (pay & 0x4000) {                               // 1E5E BIT #4000 / 1E63 SEP / RTS:
        return -1;                                             //   award nothing, and no box at all
      } else {
        itemId = pay & 0x01FF;                                 // 1E66 AND #01FF
        glb[B7_TEXT_ARGS] = (uint8_t)itemId; glb[B7_TEXT_ARGS + 1] = (uint8_t)(itemId >> 8);  // 1E69 STA $7F0200 = loc[0]
        fieldAddItem(s7, itemId);                              // 1E70 LDA #01 / JSL C1/8003
        result = 0;
      }
    }
    s7[FR_TEXTBOX_STRING_ID] = (uint8_t)result;                              // 1F0E STA $2A
    s7[FR_TEXTBOX_SPEAKER_OBJ] = s7[FV_PARTY_LEAD];                                   // 1F10 LDA $97 / STA $2E: the lead is the speaker
    s7[FR_TEXTBOX_UNREAD_32] = 0;                              // 1F14 STZ $32
    s7[MR_FIELD_TEXTBOX_STATE] = 1;                                            // 1F16 LDA #01 / STA $29 (box busy)
    s7[FR_TEXTBOX_POS_REQ] = 0;                                            // 1F1A STZ $30: auto position
    g_chestUp = 1;                                             // the host's own latch: cleared when the ramp ends
    s7[FR_SCRIPT_REQUEST_FLAGS] = (uint8_t)(s7[FR_SCRIPT_REQUEST_FLAGS] | 0x20);                 // 1F1C LDA #20 / TSB $54 = "treasure
    s7[FR_TEXT_NUMBER_HEX] = 0;                                            //   string table $DE:FF00"; 1F20 STZ $02A1
    g_chestMsgLen = fieldTreasureMessage(result, itemId, value, g_chestMsg, (int)sizeof g_chestMsg);
    g_chestMsgSeq++;
    if (getenv("CT_CHESTDBG")) {                              // one line, the message's centring stripped so the
      const char* m = g_chestMsg;                             // text itself is gradable by a check
      while (*m == '\n' || *m == ' ' || *m == '\x02') m++;   // ('\x02': the 06 token's own indent)
      fprintf(stderr, "chest: loc %d tile(%d,%d) idx %d payload %04X -> result %d item %d gold %d msg '%s'\n",
              loc, tile & 0xFF, (tile >> 8) & 0xFF, idx, pay, result, itemId, value, m);
    }
    return result;
  }
  if (getenv("CT_CHESTDBG"))
    fprintf(stderr, "chest: loc %d player t(%d,%d) face %d -> no chest (%d record(s) here)\n",
            loc, ptx, pty, pfac & 3, n);
  return -1;
}
