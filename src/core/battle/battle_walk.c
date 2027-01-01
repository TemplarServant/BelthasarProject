// battle_walk.c - the idle walk of a fight: the PC group's and the enemies' roster walk C1/2DA9, and its seeds and probes.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include "rom_tables.h"
#include "battle_ram.h"
#include "romview.h"
#include "battle.h"
#include "battle_module.h"

// The walk's scratch in the direct page. Each routine gives these bytes its own meaning.
enum {
  // the gather C1/1C4A
  TMP_GATHER_COUNT        = 0x0080,   // the cells left in the row (C1/1CC7, 1F2A); then, as a word, the record's bytes to spread (C1/1F4A, 1F71)
  TMP_GATHER_ROW_CELLS    = 0x0081,   // the layout's cells a row, reloading the count (C1/1CC9, 1F35)
  TMP_GATHER_ROW_PTR      = 0x0082,   // long: the layout's row offsets in bank CC, one word a row (C1/1CD7-1CE0, 1CEF)
  TMP_GATHER_OFFSET_PLACE = 0x0082,   // word: then the combatant's place in the cell offsets (C1/1F52-1F5A)
  TMP_GATHER_ROWS_LEFT    = 0x0085,   // the rows left (C1/1CCF, 1F31)
  TMP_GATHER_COMBATANT    = 0x0088,   // word: the combatant (C1/1C58), doubled from C1/1CD9 on
  TMP_GATHER_CELL         = 0x008C,   // word: the cell word (C1/1CFA); on a mirrored cell, then the address of its tile (C1/1DD3)
  // the PC walk C1/2DA9
  TMP_WALK_REAIMED        = 0x0080,   // non-zero: the re-aim turned the seat, so its pose is published (C1/2F80-2F94, 2F05). The scan C1/2F97 zeroes it first (C1/2FB9); between the re-aim and the test a berserk's palette arm leaves its row here, Y (C1/3113)
  TMP_WALK_REAIM_SEAT     = 0x0081,   // the seat whose turn to re-aim it is (C1/2F29)
  TMP_WALK_POSE_ROW       = 0x0082,   // word: the facing's place in the pose table (C1/2E9D, 2EE1); the enemy walk adds the window's (C1/33CC)
  TMP_WALK_ROSTER_PLACE   = 0x0092,   // word: the place in the roster, 0..2 (C1/2DFF, 2F13)
  TMP_WALK_SEAT           = 0x0094,   // word: the seat there (C1/2E07)
  // the enemy walk C1/3234
  TMP_IDLE_COUNT          = 0x0080,   // the entries left of a window's eight (C1/33D3, 33EC)
  TMP_IDLE_WINDOW         = 0x0080,   // the slot's window in $97D9 / $9799, 8 * the slot (C1/3413, 3474)
  TMP_IDLE_WINDOW_PLACE   = 0x0084,   // word: the entry being filled in $9799 (C1/33EF, 3401)
  TMP_IDLE_CLASS_ENTRY    = 0x0086,   // the pose class's first entry in the tables, 0C / 04 / 18 (C1/33AE-33C6)
};

// C1/1C4A, the gather: a combatant's new pose into the WRAM sprite mirror (disasm/notes/battle_enemy_cells.md sec. 1),
// so the walk that publishes a pose leaves the WRAM as the ROM does (docs/SHADOW_PROPOSAL.md S4). Entered with
// $9679 = the combatant and $967B = the pose. Type 3 or the pose already published ($9907) -> no work; else the
// record's cells are copied per row from the sheet (bit 14 of a cell word routes it byte by byte through C0:FD00),
// the record's dx,dy bytes go sign-extended into $9F47 + CC:F917[cmb*2], and $9912 is incremented.
static uint8_t btBus(const uint8_t* s, int bank, int addr) {
  bank &= 0xFF; addr &= 0xFFFF;
  if (bank == 0x7E || bank == 0x7F) return s[((bank - 0x7E) << 16) | addr];
  if ((bank < 0x40 || (bank >= 0x80 && bank < 0xC0)) && addr < 0x2000) return s[addr];
  long o = ((long)(bank & 0x3F) << 16) | addr;
  return (gRom && o < gRomLen) ? CtRomByte(gRom, 0x400000L, (long)(o)) : 0;
}
// `typeGate` 0 = the entry C1/1C55, past the type test: the boot's first publish C1/34A7 (`JSR C1/1C55`) only.
static void battleCellGatherAt(uint8_t* s, int cmb, int typeGate) {
  if (!gRom || gRomLen < ROM_BANK_D1) return;
  int type = s[BR_CELL_LAYOUT + cmb];
  if (typeGate && type == 3) return;                                 // 1C4A-1C54
  s[TMP_GATHER_COMBATANT] = (uint8_t)cmb; s[TMP_GATHER_COMBATANT + 1] = 0;   // 1C55 LDX $9679 / 1C58 STX $88
  s[BR_POSE_VISIT_DEFERRED + cmb] = 0;                                               // 1C5A STZ $9922,X
  int pose = s[BR_POSE_ARG_POSE];
  if (pose == s[BR_PUBLISHED_POSE + cmb]) return;                               // 1C60-1C65
  s[BR_PUBLISHED_POSE + cmb] = (uint8_t)pose;                                   // 1C66
  gGatherGen[cmb]++;
  int stride = CtRomByte(gRom, gRomLen, (long)(ROM_BANK_CC) + (long)(0xF40A + type * 2)) | (CtRomByte(gRom, gRomLen, (long)(ROM_BANK_CC) + (long)(0xF40B + type * 2)) << 8); // 1C6E-1C78
  s[BR_MUL8X16_FACTOR16] = (uint8_t)stride; s[BR_MUL8X16_FACTOR16 + 1] = (uint8_t)(stride >> 8); s[BR_MUL8X16_FACTOR8] = (uint8_t)pose;
  long prod = (long)pose * stride;                                   // C1/00A7: $A9..$AB, $77 = $A5, $78 = $A8
  s[BR_WRMPYA_SHADOW] = (uint8_t)pose; s[BR_WRMPYB_SHADOW] = (uint8_t)(stride >> 8);
  s[BR_MUL8X16_PRODUCT] = (uint8_t)prod; s[BR_MUL8X16_PRODUCT + 1] = (uint8_t)(prod >> 8); s[BR_MUL8X16_PRODUCT + 2] = (uint8_t)(prod >> 16);
  int x = CtRomByte(gRom, gRomLen, (long)(ROM_BANK_CC) + (long)(0xF92D + cmb));                                          // 1C84-1C88
  int rec = ((s[BR_ASSEMBLY_PTR + x] | (s[BR_ASSEMBLY_PTR + 1 + x] << 8)) + (int)(prod & 0xFFFF)) & 0xFFFF;   // 1C89-1C90 (CLC by REP #21)
  int recBank = s[BR_ASSEMBLY_PTR + 2 + x];
  int sheet = s[BR_SHEET_PTR + x] | (s[BR_SHEET_PTR + 1 + x] << 8), sheetBank = s[BR_SHEET_PTR + 2 + x];
  s[BR_GATHER_REC_PTR] = (uint8_t)rec; s[BR_GATHER_REC_PTR + 1] = (uint8_t)(rec >> 8); s[BR_GATHER_REC_PTR + 2] = (uint8_t)recBank;
  s[BR_GATHER_SHEET_PTR] = (uint8_t)sheet; s[BR_GATHER_SHEET_PTR + 1] = (uint8_t)(sheet >> 8);
  int layout = (type == 2 && cmb != 3) ? 5 : type;                   // 1CA6-1CB8
  int lo = layout * 0x0E;                                            // C1/0089: $AF = $AD * $AE, $77/$78 = the operands
  s[BR_MUL8X8_FACTORS] = (uint8_t)layout; s[BR_MUL8X8_FACTORS + 1] = 0x0E; s[BR_WRMPYA_SHADOW] = (uint8_t)layout; s[BR_WRMPYB_SHADOW] = 0x0E;
  s[BR_MUL8X8_PRODUCT] = (uint8_t)lo; s[BR_MUL8X8_PRODUCT + 1] = (uint8_t)(lo >> 8);
  int perRow = CtRomByte(gRom, gRomLen, (long)(ROM_BANK_CC) + (long)(0xF3C2 + lo)), rows = CtRomByte(gRom, gRomLen, (long)(ROM_BANK_CC) + (long)(0xF3C3 + lo));              // 1CC3-1CCF
  int rowPtr = 0xF3B6 + lo;
  s[TMP_GATHER_COUNT] = s[TMP_GATHER_ROW_CELLS] = (uint8_t)perRow; s[TMP_GATHER_ROWS_LEFT] = (uint8_t)rows;
  s[TMP_GATHER_ROW_PTR] = (uint8_t)rowPtr; s[TMP_GATHER_ROW_PTR + 1] = (uint8_t)(rowPtr >> 8); s[TMP_GATHER_ROW_PTR + 2] = 0xCC;
  s[TMP_GATHER_COMBATANT] = (uint8_t)(cmb * 2); s[TMP_GATHER_COMBATANT + 1] = 0;   // 1CD9 ASL $88
  s[BR_MUL8X8_PRODUCT] = 0x7E;                                                  // 1CE2-1CE4
  int base = CtRomByte(gRom, gRomLen, (long)(ROM_BANK_CC) + (long)(0xF941 + cmb * 2)) | (CtRomByte(gRom, gRomLen, (long)(ROM_BANK_CC) + (long)(0xF942 + cmb * 2)) << 8);
  for (int row = 0; row < rows; row++) {                             // 1CE7: per row
    int off = CtRomByte(gRom, gRomLen, (long)(ROM_BANK_CC) + (long)((rowPtr + row * 2) & 0xFFFF)) | (CtRomByte(gRom, gRomLen, (long)(ROM_BANK_CC) + (long)((rowPtr + row * 2 + 1) & 0xFFFF)) << 8);
    int dst = (base + off) & 0xFFFF;
    for (int k = 0; k < perRow; k++) {                               // 1CF6: per word
      int w = btBus(s, recBank, rec) | (btBus(s, recBank, rec + 1) << 8);
      s[TMP_GATHER_CELL] = (uint8_t)w; s[TMP_GATHER_CELL + 1] = (uint8_t)(w >> 8);
      if (!(w & 0x07FF)) memset(s + dst, 0, 32);                     // 1D01-1D3D: an empty cell
      else {
        int src = (((w & 0x07FF) << 5) + sheet) & 0xFFFF;            // 1D4A-1D52
        if (!(w & 0x4000))                                           // 1D5A-1DC6
          for (int b = 0; b < 32; b++) s[(dst + b) & 0xFFFF] = btBus(s, sheetBank, src + b);
        else {                                                       // 1DD3-1F1A, through C0:FD00
          s[TMP_GATHER_CELL] = (uint8_t)src; s[TMP_GATHER_CELL + 1] = (uint8_t)(src >> 8);
          s[BR_MUL8X8_FACTORS] = (uint8_t)dst; s[BR_MUL8X8_FACTORS + 1] = (uint8_t)(dst >> 8);
          for (int b = 0; b < 32; b++) s[(dst + b) & 0xFFFF] = CtRomByte(gRom, 0x400000L, (long)(ROM_BIT_REVERSE + btBus(s, sheetBank, src + b)));
        }
      }
      dst = (dst + 0x20) & 0xFFFF;
      rec = (rec + 2) & 0xFFFF;                                      // 1F23 INC $BA x2
    }
  }
  s[BR_GATHER_REC_PTR] = (uint8_t)rec; s[BR_GATHER_REC_PTR + 1] = (uint8_t)(rec >> 8);
  s[TMP_GATHER_COUNT] = 0; s[TMP_GATHER_ROWS_LEFT] = 0;              // the counters ran out
  int n = CtRomByte(gRom, gRomLen, (long)(ROM_BANK_CC) + (long)(0xF4FC + type));                                         // 1F3D-1F4A: $80 = the byte count
  s[TMP_GATHER_COUNT] = (uint8_t)n; s[TMP_GATHER_COUNT + 1] = 0;
  int tab = CtRomByte(gRom, gRomLen, (long)(ROM_BANK_CC) + (long)(0xF917 + cmb * 2)) | (CtRomByte(gRom, gRomLen, (long)(ROM_BANK_CC) + (long)(0xF918 + cmb * 2)) << 8);      // 1F4C-1F58
  s[TMP_GATHER_OFFSET_PLACE] = (uint8_t)tab; s[TMP_GATHER_OFFSET_PLACE + 1] = (uint8_t)(tab >> 8);
  for (int i = 0; i < n; i++) {                                      // 1F5F-1F73
    uint8_t v = btBus(s, recBank, rec + i);
    s[(BR_CELL_OFFSET + tab + i * 2) & 0xFFFF] = v;
    s[(BR_CELL_OFFSET + 1 + tab + i * 2) & 0xFFFF] = (v & 0x80) ? 0xFF : 0x00;
  }
  s[BR_POSE_PUBLISH_COUNT]++;                                                       // 1F75 INC $9912
}
static void battleCellGather(uint8_t* s, int cmb) { battleCellGatherAt(s, cmb, 1); }
// The callers outside the walks, each `STA $9679 / STA $967B / JSR C1/1C4A`: the pose machine C1/4307, the entrance /
// victory ladder C1/3702, the doomed seats' fallen poses C1/416A / 418B / 41AC; and the boot's first publish C1/34A7,
// which enters at C1/1C55. Every write of the cell offsets `$9F47` on the cartridge is C1/1F6E (battle_oam_build.md).
void CtBattleCellGather(uint8_t* s, int cmb, int pose, int typeGate) {
  if (!s || cmb < 0 || cmb >= 11) return;
  s[BR_POSE_ARG_COMBATANT] = (uint8_t)cmb; s[BR_POSE_ARG_POSE] = (uint8_t)pose;
  battleCellGatherAt(s, cmb, typeGate);
}
// ---- The PC group ($A4 == 0): C1/2DA9 builds the roster from $9922..$9924 like the enemy groups, then
// C1/2DFD..2F1E visits the three seats (disasm/notes/battle_facing_engine.md, "THE PC GROUP"). Per seat: skip an
// absent seat; defer only when $9912 == 1; tick the dwell timer $9689; on expiry the window (C1/2F97, the status
// scan), the re-aim latch $A098 (C1/2F22), the icon sub-state (C1/308C), the entry, the dwell and the pose.
// C1/2EF2 publishes when the window changed, it is not the idle window, the facing just changed, or this seat is
// the active one ($95D5): a waiting PC's idle never re-publishes.
static void battlePcWalk(CtBattleHost* h) {
  uint8_t* s = h->mem;
  static int wt = -1; if (wt < 0) { const char* t = getenv("CT_BATTLE_WALKTRACE"); wt = (t && *t) ? 1 : 0; }
  int first = 0;
  s[0x84] = 0x03;                                                // C1/2DA9-2DAB LDA #03 / STA $84; each seat's scan stores its own, 00 or 03 by $A09B (C1/2F99-2FA4), before it reads it (C1/3056)
  for (int k = 0; k < 3; k++) if (BT_PCDEFER(h, k)) { first = k; BT_PCDEFER(h, k) = 0; break; }   // C1/2DAD-2DFA
  for (int k = 0; k < 3; k++) s[BR_GROUP_MEMBERS + k] = (uint8_t)((first + k) % 3);   // the roster $992D-$992F
  int lx[11], ly[11];                                            // the live feet (host) or the staged ones (seed)
  for (int c = 0; c < 11; c++) { lx[c] = h->mvInited ? BT_LIVEX(h, c) : 0; ly[c] = h->mvInited ? BT_LIVEY(h, c) : 0; }
  if (!h->mvInited) {
    for (int c = 0; c < 3; c++) { const uint8_t* r = s + BR_PC_STAGE_REC + c * 5; lx[c] = 16 * r[0] + r[2]; ly[c] = 16 * r[1] + r[3]; }
    for (int sl = 0; sl < 8; sl++) { const uint8_t* r = s + BR_ENEMY_STAGE_REC + sl * 12; if (r[6] != 0) continue;
      lx[3 + sl] = 16 * r[0] + r[2]; ly[3 + sl] = 16 * r[1] + r[3]; }
  }
  s[BR_POSE_PUBLISH_COUNT] = 0;                                                 // C1/2D9F STZ $9912 (C1/1F75 INCs it per publish)
  if (wt) fprintf(stderr, "idlewalk f%d grp=0 order=%d,%d,%d" CT_BATTLE_NL, h->frames, first, (first + 1) % 3, (first + 2) % 3);
  for (int k = 0; k < 3; k++) {
    int seat = s[BR_GROUP_MEMBERS + k];
    s[TMP_WALK_ROSTER_PLACE] = (uint8_t)k; s[TMP_WALK_ROSTER_PLACE + 1] = 0;   // C1/2DFF STX $92 (C1/2F13 INC $92 per seat)
    s[TMP_WALK_SEAT] = (uint8_t)seat; s[TMP_WALK_SEAT + 1] = 0;   // C1/2E07 STX $94
    if (!battleMirrorPresent(s, seat)) continue;                 // C1/2E09 LDA $96F5,X / BEQ
    int uploads = s[BR_POSE_PUBLISH_COUNT];
    if (uploads == 1) {                                          // C1/2E11 LDA $9912 / CMP #01 / BNE
      BT_PCDEFER(h, seat)++;
      if (wt) fprintf(stderr, "pcdefer f%d seat=%d up=%d" CT_BATTLE_NL, h->frames, seat, uploads);
      continue;
    }
    BT_PCTIMER(h, seat) = (BT_PCTIMER(h, seat) - 1) & 0xFF;           // C1/2E20 DEC $9689,X
    if (BT_PCTIMER(h, seat) != 0) continue;
    // ---- C1/2F97: the window and the icon sub-state
    int cls = battleStatusScan2F97(h, seat);                     // C1/2E28 JSR C1/2F97: $A440, $A441,Y, $84, $A2, and
                                                                 //   the window cursor $968C,X where the scan restarts it
    int dead = s[BR_COMBATANT_BLOCK + 29 + seat * 0x80] & 0x80;                   // (the re-aim's own test below, C1/2F46)
    // ($A09B,X, the "downed" gate of C1/2F99/3037, has no writer in the battle banks: it stays 0.)
    // ---- C1/2F22: the re-aim latch
    int aimed = 0;
    { int cur = BT_PCAIMLATCH(h) & 0x7F;
      s[TMP_WALK_REAIMED] = 0; s[TMP_WALK_REAIM_SEAT] = (uint8_t)cur;   // C1/2F22 STZ $80 / C1/2F29 STA $81
      if (seat != cur) { if (!(BT_PCAIMLATCH(h) & 0x80)) BT_PCAIMLATCH(h) = seat | 0x80; }   // C1/2F31-2F3A
      else {
        BT_PCAIMLATCH(h) = cur;                                     // C1/2F3F-2F41
        if (!dead && !(s[BR_COMBATANT_BLOCK + 30 + seat * 0x80] & 2)) {          // C1/2F46-2F52
          // C1/2F54-2F72: C1/2986 sub-mode 2 (the nearest enemy) leaves $9870 / $9872 / $9873 and the $A039 mirrors as
          // it found them, and `$99DA,X = $9873`. Those bytes outlive the call: an enemy's resolver 17 (C1/A709) with no
          // other enemy on the field compares the $9873 this scan left against itself.
          int f;
          if (h->mvInited) { f = battlePcScanFace(h, seat, lx, ly); s[BR_PC_REAIM_FOUND + seat] = s[BR_POS_FOUND]; s[TMP_WALK_REAIMED] = 0; }   // C1/2F54-2F86
          else f = battlePcAimFacing(s, lx[seat], ly[seat], lx, ly);   // (a seed with no staged host: no scan bytes)
          if (f != BT_PCFACING(h, seat)) { BT_PCFACING(h, seat) = f; aimed = 1; s[TMP_WALK_REAIMED]++; }   // C1/2F8C-2F94 INC $80
        } } }
    battleIconDispatch(h, seat);                                 // C1/2E2E JSR C1/308C
    int win = cls;
    if (win == 3 && (s[BR_RUN_HOLD_FRAMES] | s[BR_RUN_HOLD_FRAMES + 1])) { win = 0x2B; s[BR_STATUS_POSE_CLASS] = 0x2B; BT_PCIDX(h, seat) = 0xFF; }   // C1/2E31-2E49
    // ---- C1/2E4C-2EEF: the window's two pointers, the facing's offset, the entry, the dwell, the pose, read as the ROM
    // reads them (bank E4, the pointers CE9BC / CE9D3 staged at $1C99 / $1CBA, the stride $966E / $A2C8)
    int charId = s[BR_PARTY_CHAR_ID + seat] & 7;
    long pa = 0, pb = 0; int stride = 0;
    CtBattlePcPoseStage(charId, 0, 0, &pa, &pb, &stride);
    int wofs = (win * 4) & 0xFFFF;                               // C1/2E6B-2E72 ASL / ASL / STA $82
    int ptrA = (int)((pa + wofs) & 0xFFFF), ptrB = (int)((pb + wofs) & 0xFFFF);   // C1/2E74-2E81
    s[BR_ASC_POSE_PTR] = (uint8_t)ptrA; s[BR_ASC_POSE_PTR + 1] = (uint8_t)(ptrA >> 8);
    s[BR_ASC_DWELL_PTR] = (uint8_t)ptrB; s[BR_ASC_DWELL_PTR + 1] = (uint8_t)(ptrB >> 8);
    int fac = BT_PCFACING(h, seat);                              // C1/2E89-2E96: $A5 / $A7 / $A8, C1/00A7
    long prod = (long)fac * (stride & 0xFFFF);
    s[BR_MUL8X16_FACTOR8] = (uint8_t)fac; s[BR_MUL8X16_FACTOR16] = (uint8_t)stride; s[BR_MUL8X16_FACTOR16 + 1] = (uint8_t)(stride >> 8);
    s[BR_WRMPYA_SHADOW] = (uint8_t)fac; s[BR_WRMPYB_SHADOW] = (uint8_t)(stride >> 8);
    s[BR_MUL8X16_PRODUCT] = (uint8_t)prod; s[BR_MUL8X16_PRODUCT + 1] = (uint8_t)(prod >> 8); s[BR_MUL8X16_PRODUCT + 2] = (uint8_t)(prod >> 16);
    s[TMP_WALK_POSE_ROW] = (uint8_t)prod; s[TMP_WALK_POSE_ROW + 1] = (uint8_t)(prod >> 8);   // C1/2E9B LDX $A9 / STX $82
    s[BR_POSE_ARG_COMBATANT] = (uint8_t)seat;                                   // C1/2E9F STA $9679
    int idx = (BT_PCIDX(h, seat) + 1) & 0xFF;                       // C1/2EA9-2EAE INC before the read
    int raw = CtRomByte(gRom, 0x400000L, (long)(ROM_BANK_E4 + ((ptrB + idx) & 0xFFFF)));          // C1/2EB1-2EBA LDA E4:($A1FE + idx)
    if (raw == 0) { idx = 0; raw = CtRomByte(gRom, 0x400000L, (long)(ROM_BANK_E4 + ptrB)); }      // C1/2EBE-2EC3 the terminator -> entry 0
    BT_PCIDX(h, seat) = idx;
    { int q = raw / 5, rm = raw % 5;                             // C1/2EC7-2ED7: $B1/$B2 / $B3, C1/00D7
      s[BR_DIV16X8_DIVIDEND] = (uint8_t)raw; s[BR_DIV16X8_DIVIDEND + 1] = 0; s[BR_DIV16X8_DIVISOR] = 5;
      s[BR_WRDIV_SHADOW] = (uint8_t)raw; s[BR_WRDIV_SHADOW + 1] = 0; s[BR_WRDIVB_SHADOW] = 5; s[BR_DIVIDE_IN_PROGRESS] = 0;
      s[BR_DIV16X8_QUOTIENT] = (uint8_t)q; s[BR_DIV16X8_QUOTIENT + 1] = 0; s[BR_DIV16X8_REMAINDER] = (uint8_t)rm; s[BR_DIV16X8_REMAINDER + 1] = 0;
      BT_PCTIMER(h, seat) = q ? q : 1; }
    int pose = CtRomByte(gRom, 0x400000L, (long)(ROM_BANK_E4 + ((idx + (int)(prod & 0xFFFF) + ptrA) & 0xFFFF)));   // C1/2EDA-2EEB
    s[BR_POSE_ARG_POSE] = (uint8_t)pose;                                   // C1/2EEF STA $967B
    // ---- C1/2EF2-2F10: the publish rule
    int publish;
    if (win != BT_PCWINLAST(h, seat)) { BT_PCWINLAST(h, seat) = win; publish = 1; }   // C1/2EF4-2EFF
    else if (win != 3) publish = 1;                              // C1/2F01
    else if (s[TMP_WALK_REAIMED]) publish = 1;                   // C1/2F05 LDA $80: the re-aim's (C1/2F94), or the row a berserk's
                                                                 //   arm left there since (C1/3113): any seat's but row 0's
    else publish = (s[BR_CURRENT_CHOOSER] == seat);                          // C1/2F09-2F0E: the active seat only
    int chg = 0, prevPub = BT_PCPUB(h, seat);
    if (publish) {                                               // C1/2F10 JSR C1/1C4A: $9922, $9907, the cells, $9912
      chg = (pose != BT_PCPUB(h, seat));
      battleCellGather(s, seat);
      if (chg) h->pcLadderPose[seat] = -1;                       //   the STA $9907,X replaced the ladder's byte
    }
    if (wt) fprintf(stderr, "pcwalk f%d seat=%d win=%02X idx=%d pose=%02X prev=%02X pub=%d chg=%d tmr=%d aim=%d up=%d" CT_BATTLE_NL,
                    h->frames, seat, win, idx, pose & 0xFF, prevPub & 0xFF, publish, chg, BT_PCTIMER(h, seat), aimed, s[BR_POSE_PUBLISH_COUNT]);
  }
  s[TMP_WALK_ROSTER_PLACE] = 3;                                  // C1/2F13-2F19: the roster cursor ran out
}
static void battleIdleWalk(CtBattleHost* h) {
  uint8_t* s = h->mem;
  int grp = BT_SCHEDA4(h);                                            // A = $A4 (C1/2DA2); 0 = the PC group
  if (grp == 0) { battlePcWalk(h); return; }                       // C1/2DA4 BEQ -> C1/2DA9
  if (grp < 1 || grp > 3) return;
  static int wt = -1; if (wt < 0) { const char* t = getenv("CT_BATTLE_WALKTRACE"); wt = (t && *t) ? 1 : 0; }
  s[BR_GROUP_MEMBER_CURSOR] = 0;                                                   // C1/3234 STZ $9841
  s[BR_SCHED_GROUP] = (uint8_t)(grp - 1);                          // C1/323A / 3242 / 324A DEC $A4
  int base = (grp - 1) * 3, n = (grp == 3) ? 2 : 3, first = 0, order[3];
  for (int k = 0; k < n; k++)                                      // the roster: the first set defer flag goes
    if (BT_IDLEDEFER(h, base + k)) { first = k; BT_IDLEDEFER(h, base + k) = 0; break; }   //   first and is cleared
  for (int k = 0; k < 3; k++) order[k] = (k < n) ? base + (first + k) % n : -1;     // group 3 = {6,7,FF}
  for (int k = 0; k < 3; k++) s[BR_GROUP_MEMBERS + k] = (uint8_t)order[k];  // C1/3252-333A the roster $992D-$992F
  s[BR_POSE_PUBLISH_COUNT] = 0;                                                   // C1/2D9F STZ $9912 (C1/1F75 INCs it per publish)
  if (wt) fprintf(stderr, "idlewalk f%d grp=%d order=%d,%d,%d" CT_BATTLE_NL, h->frames, grp, order[0], order[1], order[2]);
  for (int k = 0; k < 3; k++) {
    int slot = order[k];
    s[BR_GROUP_MEMBER_CURSOR] = (uint8_t)k;                                        // C1/333D LDA $9841 (C1/348C INC per entry)
    if (slot < 0) continue;                                        // C1/3344 BMI
    s[BR_ENEMY_WALK_SLOT] = (uint8_t)slot; s[BR_ENEMY_WALK_SLOT + 1] = 0;   // C1/3347 STX $9C
    if (!battleSlotStaged(s, slot)) continue;                      // C1/3349 LDA $96F8,X / BEQ
    int cmb = slot + 3;
    // ---- The change detector (C1/3351-3361): mode or facing differs from what the sprite was built with?
    if (BT_MVMODE(h, slot) != BT_MVREQ(h, slot) || BT_ENFACING(h, slot) != BT_ENFACINGPUB(h, slot)) {
      int prev = BT_MVMODE(h, slot);
      BT_MVMODE(h, slot) = BT_MVREQ(h, slot);                            // C1/3364 LDA $5E0D,X / STA $974A,X
      BT_ENFACINGPUB(h, slot) = BT_ENFACING(h, slot);                    // C1/336A LDA $96DE,X / STA $96E9,X
      { // ...and the direct page as the commit leaves it (C1/3370-3405), the bytes later code reads: D1/FE8A's multiply
        // takes $77/$78 as they stand, which C1/00A7 here sets.
        CtEnemyPoseStage st; int id0 = s[battleBlock(cmb) + 0];
        if (CtBattleEnemyPoseStage(id0, &st)) {
          int fac = BT_ENFACING(h, slot), cls0 = CtRomByte(gRom, 0x400000L, (long)(ROM_POSE_CLASS_TBL + (unsigned)(BT_MVMODE(h, slot) & 0xFF)));
          int off0 = (cls0 == 0) ? 0x0C : (cls0 == 1) ? 0x04 : 0x18;          // C1/33AE-33C6 -> $86
          long prod = (long)fac * st.stride;                                 // C1/33A5 JSR C1/00A7: $A5 * ($A8:$A7)
          int px = CtRomByte(gRom, 0x400000L, (long)(ROM_ENEMY_SLOT_X8 + slot));                                    // C1/33D7 CC:F82F[slot]
          s[BR_ENEMY_WALK_SLOT] = (uint8_t)slot; s[BR_ENEMY_WALK_SLOT + 1] = 0;                           // C1/3347 STX $9C
          s[BR_IDLE_WINDOW_POSE_PTR] = (uint8_t)st.ptrA; s[BR_IDLE_WINDOW_POSE_PTR + 1] = (uint8_t)(st.ptrA >> 8); s[BR_IDLE_WINDOW_POSE_PTR + 2] = (uint8_t)(st.ptrA >> 16);   // C1/3385-3392
          s[BR_IDLE_WINDOW_DWELL_PTR] = (uint8_t)st.ptrB; s[BR_IDLE_WINDOW_DWELL_PTR + 1] = (uint8_t)(st.ptrB >> 8); s[BR_IDLE_WINDOW_DWELL_PTR + 2] = (uint8_t)(st.ptrB >> 16);   // C1/3376-3383
          s[BR_MUL8X16_FACTOR8] = (uint8_t)fac; s[BR_MUL8X16_FACTOR16] = (uint8_t)st.stride; s[BR_MUL8X16_FACTOR16 + 1] = (uint8_t)(st.stride >> 8);
          s[BR_WRMPYA_SHADOW] = (uint8_t)fac; s[BR_WRMPYB_SHADOW] = (uint8_t)(st.stride >> 8);   // C1/00AD / C1/00C1
          s[BR_MUL8X16_PRODUCT] = (uint8_t)prod; s[BR_MUL8X16_PRODUCT + 1] = (uint8_t)(prod >> 8); s[BR_MUL8X16_PRODUCT + 2] = (uint8_t)(prod >> 16);
          s[TMP_IDLE_CLASS_ENTRY] = (uint8_t)off0;
          s[TMP_WALK_POSE_ROW] = (uint8_t)(off0 + prod); s[TMP_WALK_POSE_ROW + 1] = (uint8_t)((off0 + prod) >> 8);   // C1/33C8-33CC
          s[TMP_IDLE_COUNT] = 0;                                             // the two 8-count loops ran out
          s[TMP_IDLE_WINDOW_PLACE] = (uint8_t)(px + 8); s[TMP_IDLE_WINDOW_PLACE + 1] = 0;   // C1/33EF STX $84, then 8 x INC $84
        } }
      { uint8_t ps[8], dw[8]; int id = s[battleBlock(cmb) + 0];    // C1/3370-3405: the $97D9 / $9799 rows
        if (CtBattleEnemyIdleWin(id, BT_MVMODE(h, slot) & 0xFF, BT_ENFACINGPUB(h, slot) & 3, ps, dw))
          for (int i = 0; i < 8; i++) { BT_IDLEPOSE(h, slot, i) = ps[i]; BT_IDLEDWELL(h, slot, i) = dw[i]; } }
      if (CtRomByte(gRom, 0x400000L, (long)(ROM_POSE_CLASS_TBL + (unsigned)(BT_MVMODE(h, slot) & 0xFF))) == 1)
        BT_ENARRIVE(h, slot) = 0;                                     // C1/33B8-33BD: a class-1 window -> STZ $9829,X
      // Nothing else is written at the commit: C1/3364-3405 touches $974A, $96E9, the two rows and (class 1) $9829,
      // not $98A7/$9737/$9819/$9791, so an in-flight segment and its cadence survive a mode change and the new
      // class's handler inherits them at its next pass.
      if (wt) fprintf(stderr, "idlecommit f%d slot=%d mode=%02X->%02X fac=%d cur=%d tmr=%d" CT_BATTLE_NL, h->frames,
                      slot, prev & 0xFF, BT_MVMODE(h, slot) & 0xFF, BT_ENFACINGPUB(h, slot), BT_IDLECUR(h, slot), BT_IDLETIMER(h, slot));
    }
    // ---- The tick (C1/3407-3489)
    BT_IDLETIMER(h, slot) = (BT_IDLETIMER(h, slot) - 1) & 0xFF;         // C1/3409 DEC $9694,X
    if (BT_IDLETIMER(h, slot) != 0) continue;                         // C1/340C BNE -> next slot
    int cur = BT_IDLECUR(h, slot);
    s[TMP_IDLE_WINDOW] = (uint8_t)(slot * 8);                      // C1/340E-3413 JSR C1/0112 / STA $80
    if (BT_IDLEDWELL(h, slot, cur) == 0) { cur = 0; BT_IDLECUR(h, slot) = 0; }   // C1/341A-341F: zero dwell -> cursor 0
    int pose = BT_IDLEPOSE(h, slot, cur);                            // C1/3425 LDA $97D9,Y / STA $967B
    s[BR_POSE_ARG_POSE] = (uint8_t)pose; s[BR_POSE_ARG_COMBATANT] = (uint8_t)cmb;           // C1/3428 STA $967B / C1/3430 STA $9679
    int type = s[BR_CELL_LAYOUT + 3 + slot];                               // C1/343C / 3456 LDA $967C,X: the published type (CC/EA70)
    int uploads = s[BR_POSE_PUBLISH_COUNT];
    if (uploads != 0) {                                            // C1/3434 LDA $9912 / BEQ
      int proceed = (uploads == 1 && type == 0 && (cmb == 4 || cmb >= 6));   // C1/3439-344A: the one exception
      if (!proceed) {                                              // C1/344C INC $9922,X / C1/3451 INC $9694,X
        BT_IDLEDEFER(h, slot)++; BT_IDLETIMER(h, slot)++;
        if (wt) fprintf(stderr, "idledefer f%d slot=%d pose=%02X up=%d" CT_BATTLE_NL, h->frames, slot, pose, uploads);
        continue;
      }
    }
    int chg = 0;
    if (type < 3) {                                                // C1/3456 CMP #03 / BCS -> skip C1/1C4A
      chg = (pose != BT_IDLEPUB(h, slot));
      battleCellGather(s, cmb);                                    // C1/345D JSR C1/1C4A: $9922, $9907, the cells, $9912
    }
    cur++; if (cur == 4) cur = 0;                                  // C1/3462-346C
    s[TMP_IDLE_WINDOW] = (uint8_t)(slot * 8);                      // C1/346F-3474 JSR C1/0112 / STA $80
    if (BT_IDLEDWELL(h, slot, cur) == 0) cur = 0;                    // C1/347B-3480
    BT_IDLECUR(h, slot) = cur; BT_IDLETIMER(h, slot) = BT_IDLEDWELL(h, slot, cur);   // C1/3489 STA $9694,X
    if (wt) fprintf(stderr, "idletick f%d slot=%d pose=%02X chg=%d cur=%d tmr=%d up=%d" CT_BATTLE_NL, h->frames,
                    slot, pose, chg, cur, BT_IDLETIMER(h, slot), s[BR_POSE_PUBLISH_COUNT]);
  }
  s[BR_GROUP_MEMBER_CURSOR] = 3;                                                   // C1/348C-3494: the cursor ran out
  if (s[BR_SCHED_GROUP] != s[BR_SCHED_GROUP_SNAPSHOT] && s[BR_SCHED_GROUP] < 3) s[BR_SCHED_GROUP]++;   // C1/3499-34A4 against the caller's borrow $993B
}
// C1/10A4-10B3, the idle tick's call of the dispatch: `LDA $A4 / STA $993B / JSR C1/2D9F / LDA $993B / CMP $A4 / BEQ /
// STA $A4` -- the group counter is borrowed around the dispatch (whose enemy groups DEC it and INC it back) and restored.
void battleWalkDispatch(CtBattleHost* h) {
  uint8_t* s = h->mem;
  s[BR_SCHED_GROUP_SNAPSHOT] = s[BR_SCHED_GROUP];                                   // C1/10A4-10A6
  battleIdleWalk(h);                                               // C1/10A9 JSR C1/2D9F
  if (s[BR_SCHED_GROUP_SNAPSHOT] != s[BR_SCHED_GROUP]) s[BR_SCHED_GROUP] = s[BR_SCHED_GROUP_SNAPSHOT];   // C1/10AC-10B3
}
// C1/2D9F, the idle walk's dispatch, on a bare WRAM image: the routine-level shadow's entry point (ct_shadow.c). Both
// the enemy groups ($A4 = 1..3) and the PC group ($A4 = 0) run on the WRAM (the BT_* bytes, battle.h); a publish runs
// the gather C1/1C4A into the sprite mirror.
int CtBattleIdleWalkProbe(uint8_t* mem) {
  static CtBattleHost scratch;
  memset(&scratch, 0, sizeof scratch);
  scratch.mem = mem;
  scratch.mvInited = 1;                                            // the feet are the WRAM's ($1D0C/$1D23)
  int grp = BT_SCHEDA4(&scratch);
  if (grp > 3) return -1;
  battleIdleWalk(&scratch);
  return 0;
}
// CF/FC08-FC71: the battle's exit writes each combatant back into its staging record, which the field's epilogue reads
// (C0/080D for an enemy, C0/08A0 for a PC: the position, and `$0F01,Y := +4`). No presence test: PCs X = 0..2 into
// $29B0 (5 bytes each: X and Y as tile/sub-tile nibbles from $1D0C/$1D23, then $9907), enemies X = 0..7 into $29BF
// (12 bytes each, from $1D0F/$1D26 and $990A). It runs once, from the exit's tail C1/845E -> CF/FBE5
// (disasm/notes/battle_module_tail.md sec. 1).
void CtBattleStagerRecords(CtBattleHost* h) {
  if (!h || !h->mvInited) return;
  uint8_t* s = h->mem;
  for (int x = 0; x < 3; x++) {
    uint8_t* r = s + BR_PC_STAGE_REC + x * 5;
    int lx = BT_LIVEX(h, x) & 0xFF, ly = BT_LIVEY(h, x) & 0xFF;
    r[0] = (uint8_t)(lx >> 4); r[2] = (uint8_t)(lx & 0x0F);         // CF/FC0E JSR CF/FCF6: the high nibble
    r[1] = (uint8_t)(ly >> 4); r[3] = (uint8_t)(ly & 0x0F);
    r[4] = (uint8_t)BT_PCPUB(h, x);                                    // FC2D LDA $9907,X
  }
  for (int x = 0; x < 8; x++) {
    uint8_t* r = s + BR_ENEMY_STAGE_REC + x * 12;
    int lx = BT_LIVEX(h, 3 + x) & 0xFF, ly = BT_LIVEY(h, 3 + x) & 0xFF;
    r[0] = (uint8_t)(lx >> 4); r[2] = (uint8_t)(lx & 0x0F);
    r[1] = (uint8_t)(ly >> 4); r[3] = (uint8_t)(ly & 0x0F);
    r[4] = (uint8_t)BT_IDLEPUB(h, x);                                  // FC63 LDA $990A,X
  }
  // CF/FC74-FCB2: the cursor memory the next boot's CC/E8D2-E930 reads back. Per seat X = 2..0 with a character
  // ($2980,X not FF), Y = id * 4: with $A0D4 (the Config's command memory) `$2C7C,Y = $9916,X`; with $A0D5 (the list
  // memory) `$2C7D,Y = $A866,X / $2C7E,Y = $A863,X / $2C7F,Y = $A0D8,X`; then with $A0D5 the item list's
  // `$2C98 = $95E6 / $2C99 = $95E5`. (Leg 93: a later fight opened the item list on the row the previous one left.)
  for (int x = 2; x >= 0; x--) {
    if (s[BR_PARTY_CHAR_ID + x] & 0x80) continue;                                // FC77 BMI
    int y = (s[BR_PARTY_CHAR_ID + x] << 2) & 0xFF;                               // FC7C-FC7E ASL / ASL / TAY (8-bit)
    if (s[BR_CMD_CURSOR_MEMORY]) s[BR_CHAR_CMD_CURSOR_MEMORY + y] = s[BR_CMD_CURSOR_SAVED + x];                      // FC7F-FC87
    if (!s[BR_LIST_CURSOR_MEMORY]) continue;                                          // FC8A-FC8D
    s[BR_CHAR_TECH_SCROLL_MEMORY + y] = s[BR_TECH_SCROLL_MEMORY + x]; s[BR_CHAR_TECH_CURSOR_MEMORY + y] = s[BR_TECH_CURSOR_MEMORY + x]; s[BR_CHAR_TECH_MEMORY_ID + y] = s[BR_TECH_ID_MEMORY + x];   // FC8F-FC9E
  }
  if (s[BR_LIST_CURSOR_MEMORY]) { s[BR_ITEM_SCROLL_KEPT] = s[BR_ITEM_SCROLL]; s[BR_ITEM_CURSOR_KEPT] = s[BR_ITEM_CURSOR]; }    // FCA4-FCB2
}
// The RENDERWRAM sweep's entry points (battle.h): seed the walk from a WRAM image, step it one frame.
void CtBattleIdleSeed(CtBattleHost* h, const uint8_t* w) {
  BT_SCHEDA4(h) = w[0xA4] & 3;
  BT_PCAIMLATCH(h) = w[BR_PC_REAIM_LATCH];
  h->schedWalk = 0;
  h->mem[BR_GROUP_UPLOAD_REQ] = w[0xE5];                                        // the seed's own $E5 says which wait the CPU sits in:
  h->iterPh = w[0xE5] ? 0 : 1;                                     //   1 = wait 1 (next frame A), 0 = wait 2 (next frame B)
  for (int i = 0; i < 8; i++) {
    BT_MVMODE(h, i) = w[BR_ENEMY_MOVE_MODE + i]; BT_MVREQ(h, i) = w[BR_ENEMY_MOVE_REQ + i];
    BT_ENFACING(h, i) = w[BR_ENEMY_FACING + i]; BT_ENFACINGPUB(h, i) = w[BR_ENEMY_FACING_PUBLISHED + i];
    for (int k = 0; k < 8; k++) { BT_IDLEPOSE(h, i, k) = w[BR_ENEMY_IDLE_POSE + i * 8 + k]; BT_IDLEDWELL(h, i, k) = w[BR_ENEMY_IDLE_DWELL + i * 8 + k]; }
    BT_IDLETIMER(h, i) = w[BR_ENEMY_DWELL_TIMER + i]; BT_IDLECUR(h, i) = w[BR_ENEMY_WINDOW_CURSOR + i];
    BT_IDLEPUB(h, i) = w[BR_PUBLISHED_POSE + 3 + i]; BT_IDLEDEFER(h, i) = w[BR_POSE_VISIT_DEFERRED + 3 + i]; h->idleDeathPose[i] = 0xFF; gGatherGen[3 + i]++;
    if (i < 3) {
      BT_PCTIMER(h, i) = w[BR_PC_DWELL_TIMER + i]; BT_PCIDX(h, i) = w[BR_PC_WINDOW_CURSOR + i]; BT_PCPUB(h, i) = w[BR_PUBLISHED_POSE + i];
      BT_PCWINLAST(h, i) = w[BR_PC_POSE_CLASS_SHOWN + i]; BT_PCDEFER(h, i) = w[BR_POSE_VISIT_DEFERRED + i];
      BT_PCFACING(h, i) = w[BR_COMBATANT_FACING + i];
    }
  }
}
void CtBattleMoverSeed(CtBattleHost* h, const uint8_t* w) {
  uint8_t* s = h->mem;
  for (int c = 0; c < 11; c++) { BT_LIVEX(h, c) = w[BR_FOOT_X + c]; BT_LIVEY(h, c) = w[BR_FOOT_Y + c];
                                 BT_MIRX(h, c) = w[BR_POS_MIRROR_X + c]; BT_MIRY(h, c) = w[BR_POS_MIRROR_Y + c];   // the C1/283D mirror as left
                                 BT_MVEXTENT(h, c) = 8; BT_MVEXTENTY(h, c) = 8; }
  for (int seat = 0; seat < 3; seat++) {
    if (s[BR_PARTY_CHAR_ID + seat] & 0x80) continue;
    BT_MVEXTENT(h, seat) = battleMoveExtent(seat, 0); BT_MVEXTENTY(h, seat) = battleMoveExtentY(seat, 0);
  }
  for (int i = 0; i < 8; i++) {
    int cmb = 3 + i, id = s[battleBlock(cmb) + 0];
    BT_MVTARGET(h, i) = (w[BR_ENEMY_MOVE_TARGET + i] == 0xFF) ? -1 : w[BR_ENEMY_MOVE_TARGET + i];
    BT_MVANGLE(h, i) = w[BR_ENEMY_MOVE_BEARING + i]; BT_MVBASEX(h, i) = w[BR_ENEMY_SEGMENT_BASE_X + i]; BT_MVBASEY(h, i) = w[BR_ENEMY_SEGMENT_BASE_Y + i];
    BT_MVPHASE(h, i) = w[BR_ENEMY_SEGMENT_PHASE + i]; BT_MVACTIVE(h, i) = w[BR_ENEMY_SEGMENT_LIVE + i]; BT_MVWALKING(h, i) = w[BR_ENEMY_BEARING_LATCH + i];
    BT_MVSEGCAD(h, i) = w[BR_ENEMY_SEGMENT_COUNT + i]; BT_MVSEGPERIOD(h, i) = w[BR_ENEMY_SEGMENT_PERIOD + i]; BT_MVPHASESTEP(h, i) = w[BR_ENEMY_SEGMENT_STEP + i];
    BT_MVMODECAD(h, i) = w[BR_ENEMY_MODE_PASS_COUNT + i]; BT_MVMODERELOAD(h, i) = w[BR_ENEMY_MODE_PASS_PERIOD + i];
    BT_MVREFX(h, i) = w[BR_ENEMY_MOVE_REF_X + i]; BT_MVREFY(h, i) = w[BR_ENEMY_MOVE_REF_Y + i];
    BT_ENARRIVE(h, i) = w[BR_ENEMY_ARRIVED + i] != 0; BT_MVSAVEMODE(h, i) = w[BR_ENEMY_MOVE_REQ_SAVED + i];
    BT_MVRECX(h, i) = w[BR_ENEMY_SETTLE_VICTIM_X + i]; BT_MVRECY(h, i) = w[BR_ENEMY_SETTLE_VICTIM_Y + i];
    h->mvFacing[i] = w[BR_ENEMY_FACING + i] & 3;
    if (!battleSlotStaged(s, i)) continue;
    BT_MVEXTENT(h, cmb) = battleMoveExtent(cmb, id); BT_MVEXTENTY(h, cmb) = battleMoveExtentY(cmb, id);
  }
  h->mvPendAtk = -1; h->mvPendTgt = -1; h->mvPendTech = 0; h->mvPendDecoded = 0;
  h->mvInited = 1;                                                 // the render reads the walked host state
}
void CtBattleMoveStep(CtBattleHost* h) { battleMoveStepper(h); battleMoveTick(h, 1); }   // (the sweep host runs no turn)
int CtBattleIdleStep(CtBattleHost* h) {                           // one frame of the iteration, the sweep's host
  h->schedWalk = 0;
  if (h->fxTeardownT) return 0;
  battleUploadService(h);                                         // the NMI
  h->schedWalk = h->iterPh >= 0 && !(h->iterPh & 1) && !h->mem[BR_ACTION_ACTIVE];   // frame A (the sweep host runs no action,
  if (h->schedWalk) battleWalkDispatch(h);                                   //   teardown, death routine or turn)
  if (!h->mem[BR_ACTION_ACTIVE]) {
    h->iterPh++;
    if (h->iterPh & 1) h->mem[BR_GROUP_UPLOAD_REQ] = 0; else h->mem[BR_GROUP_UPLOAD_REQ]++;   // C1/10BB STZ $E5 / C1/10C4 INC $E5
  }
  return h->schedWalk;
}
