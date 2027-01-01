// battle_timing.c - the action-timing layer of the anim scripts: an opcode's length and class from its handler, the parse, and an action's span.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include "rom_tables.h"
#include "anim_ops.h"
#include "battle_ram.h"
#include "romview.h"
#include "battle.h"
#include "tables/battle_trig.h"  // ctBattleFaceTab
#include "battle_module.h"

// ---- Anim-script interpreter: the action-timing layer (disasm/notes/battle_interp_verify.md T2, part 2 P2.B) ----
// $9877 indexes CD/5FF0 (attack, C1/4535) / CD/61F0 (tech, C1/46EF) -> a multi-track bytecode in bank CD (loader
// C1/4562). C1/4CA2 dispatches each opcode through C1/7A6B and advances by its length via C1/75BB (`E6 += A`). The
// total span stays pinned per $9877 (battle_span_emergence.md, "Source notes").
// Opcode length from the handler's canonical advance tail `A9 len 4C BB 75` (LDA #len / JMP C1/75BB); -1 when the
// handler advances another way (resolved by handler address in battleAnimOpLen).
static int battleAnimOpLenRom(const uint8_t* rom, long romLen, int op) {
  if (!rom || op < 0 || op > ASC_PRIORITY_RESET) return -1;
  long jte = ROM_ANIM_OP_JT + (long)op * 2;
  if (jte + 1 >= romLen) return -1;
  int jt = CtRomByte(rom, 0x400000L, (long)(jte)) | (CtRomByte(rom, 0x400000L, (long)(jte + 1)) << 8);
  long hbase = 0x010000L | jt;                          // the handler lives in bank C1
  for (int i = 0; i < 0x60 && hbase + i + 4 < romLen; i++) {
    uint8_t b = CtRomByte(rom, 0x400000L, (long)(hbase + i));
    if (b == 0xA9 && CtRomByte(rom, 0x400000L, (long)(hbase + i + 2)) == 0x4C && CtRomByte(rom, 0x400000L, (long)(hbase + i + 3)) == 0xBB && CtRomByte(rom, 0x400000L, (long)(hbase + i + 4)) == 0x75)
      return CtRomByte(rom, 0x400000L, (long)(hbase + i + 1));                        // A9 len 4C BB 75 -> the operand+opcode length
    if (b == 0x4C || b == 0x60 || b == 0x6B) break;     // other JMP / RTS / RTL -> non-canonical advance
  }
  return -1;
}
int battleAnimOpHandler(const uint8_t* rom, long romLen, int op) {   // handler addr = the op's class
  if (!rom || op < 0 || op > ASC_PRIORITY_RESET) return -1;
  long jte = ROM_ANIM_OP_JT + (long)op * 2;
  if (jte + 1 >= romLen) return -1;
  return CtRomByte(rom, 0x400000L, (long)(jte)) | (CtRomByte(rom, 0x400000L, (long)(jte + 1)) << 8);
}
// Opcode length: the ROM tail, else the disassembly-resolved fallback for handlers that do not use the canonical
// `LDA #len / JMP $75BB` advance (a handler that reads its own operands via `INY / LDA [$E6],Y` and calls a shared
// routine, e.g. C1/762E for slide/teleport-to-target ops). Each was disassembled at m=1 (the `SEP #20` at C1/4CD2 before
// the dispatch at C1/4CD4), x=0, and checked against the L1.2 opcode table (battle_interp_verify.md T2.B). -1 =
// unresolved: the caller stops that track and traces it rather than guess a length.
static int battleAnimOpLen(const uint8_t* rom, long romLen, int op) {
  // Handlers that branch into a neighbour's body, where the tail scan reads the neighbour's advance: op 5E (C1/5D12,
  // true tail C1/5D0D `LDA #01`), 28 (C1/5840, tail C1/583B) and 2A (C1/5879, tail C1/5874).
  // disasm/notes/battle_asc_ops_orbit_shake_offsets.md sec. 5.1.
  switch (battleAnimOpHandler(rom, romLen, op)) {
    case 0x5D12: case 0x5840: case 0x5879: return 1;
  }
  int n = battleAnimOpLenRom(rom, romLen, op);
  // A scanned 0 is a park tail (`LDA #00 / JMP C1/75BB`: the op re-runs next frame) reached before the handler's
  // real advance -- op D6's C1/73A3 sits ahead of its C1/73A8 `LDA #01` -- so only a positive scan settles it; a 0
  // falls through to the handler-keyed table, and stands only when that table has no entry either.
  if (n > 0) return n;
  switch (battleAnimOpHandler(rom, romLen, op)) {
    case 0x4D04: return 2;   // 02 aa   play animation looped        (C1/4D04)
    case 0x4E22: return 2;   // 03 aa   play animation once          (C1/4E22)
    case 0x4EA2: return 2;   // 04/05/06 aa play first-frame only    (C1/4EA2)
    case 0x56CC: return 2;   // 1E ss   PerformSuperCommand (strike) (C1/56CC)
    case 0x5ADB: return 1;   // 50-55   ShowDamage                   (C1/5ADB)
    case 0x5D1D: return 2;   // 60 pp   switch palette               (C1/5D1D)
    case 0x5DD3: return 2;   // 69 pp   set object palette           (C1/5DD3)
    case 0x5FDE: return 2;   // 72 ff   set facing                   (C1/5FDE)
    case 0x5806: return 1;   // 27      (C1/5806)
    case 0x4F54: return 1;   // 08-0F speed slowest..fastest (L1.2): no operand read before its $A010-indexed
                              //   table lookup (C1/4F54)
    case 0x566C: return 1;   // 1A teleport-to-stored (L1.2): no operand read, JMP C1/561F (C1/566C)
    case 0x567D: return 2;   // 1B tt teleport-to-target (L1.2): INY+LDA[$E6],Y (1 operand) then JSR
                              //   C1/762E (the shared target-coord resolver) (C1/567D)
    case 0x5E87: return 1;   // 6A reset-palette (L1.2): no operand read (C1/5E87)
    case 0x4FE3: return 2;   // 12 tt slide-to-target (L1.2): INY+operand then JSR C1/762E (C1/4FE3)
    case 0x60E6: return 3;   // 76 angle-op (L1.2 "75/76/77/85"): TWO INY+operand pairs (C1/60E6)
    case 0x6258: return 2;   // 85 angle-op (L1.2 "75/76/77/85"): INY+operand (C1/6258)
    case 0x6FFC: return 1;   // D0 draw/hide-shadow (L1.2 "D0/D1"): no operand read (C1/6FFC)
    case 0x6AF0: return 2;   // A9 dd move-forward dd (L1.2 "A8/A9"): INY+operand (C1/6AF0)
    case 0x69C3: return 2;   // A8 dd move-forward dd (L1.2 "A8/A9"): INY+operand (C1/69C3)
    case 0x6751: return 1;   // A2    walk forward until the grid ahead blocks: no operand, C1/6916 `LDA #01` (and
                              //   C1/6911's `LDA #00` park arm)
    // battle_ai_interp.md sec. 11/13: the walk/teleport/slide family and the shadow/misc ops the PC-attack CE blocks
    // and the crit script CD/6E4A use -- each length from the handler's own operand fetches (INY+LDA [$E6],Y count).
    case 0x5409: return 3;   // 16 xx yy  walk-to-XY (grid pathfinder; $8E=3 at C1/5415)
    case 0x541B: return 1;   // 17        walk-to-stored ($5D9E/$5D9F; $8E=1)
    case 0x542D: return 2;   // 18 tt     walk-to-target via 762E (the sec. 11 engage walker; $8E=2)
    case 0x5611: return 3;   // 19 xx yy  teleport-to-XY (instant place C1/561F; $8E=3)
    case 0x6299: return 3;   // 98 mm tt  move-to-resolved-point (the crit leap `98 00 03` / return `98 02 19`)
    case 0x577D: return 3;   // 26 xx yy  (CE/D776's track pointer advances +3)
    case 0x702B: return 1;   // D1        show-shadow (STZ $A5D8,X -- D0's pair, no operand)
    case 0x7579: return 2;   // DA xx     (INY+operand at C1/7579: $9F3B->$99B5 copy gate)
    case 0x672E: return 2;   // 99 xx     move-to-stored-point ($5D9E/F dest, the 98 family body via
                              //   JMP C1/62AA); reads no operand, but its $8E=2 skips one: the advance is 2
    // ---- The PC-script set (bank CE, tables CD/5EC6 physicals + CD/5EF0 techs). Each length is the ROM's own advance
    // (A at the handler's `JMP C1/75BB`) = its `INY / LDA [$E6],Y` operand fetches + 1. Several escape the canonical
    // `A9 nn 4C BB 75` scan: an instruction sits between the LDA and the JMP, or the tail is reached by a branch.
    case 0x58DC: return 1;   // 2D        `LDA #01 / STA $CFFF / JMP C1/75BB` -- 0 operands
    case 0x61EB: return 1;   // 7C        the PC-physical sound op (CD/6D4C[$A4E7]) -- 0 operands
    case 0x74B4: return 4;   // D8 aa bb cc   3 operands ($80/$82/$84+1 at C1/74B4-74C2)
    case 0x705A: return 2;   // D2 tt     1 operand, then JSR C1/762E (the shared target resolver)
    case 0x6F53: return 5;   // C2 a b c d    4 operands; its other tail advances 0 = the park arm (a wait,
                              //   like op 0x24's) -- the 0 is not a length, it is "re-run me next frame"
    case 0x5F13: return 3;   // 6C xx yy  2 operands ($80/$92); the `LDA #03 / STA $8E` at entry is the mode
                              //   byte, not the advance
    case 0x6743: return 3;   // 9A xx yy  2 operands (+ a 0-advance park arm)
    case 0x6F9A: return 3;   // C4 xx yy  2 operands
    case 0x6F75: return 4;   // C3 a b c  3 operands ($80/$82/$84), $8E = 4 at C1/6F90 (the orbit on the stored point, mode 5)
    case 0x691B: return 3;   // A4 xx yy  2 operands
    case 0x521C: return 3;   // 15 xx yy  2 operands (+ a 0-advance park arm)
    case 0x720E: return 1;   // D3        0 operands
    case 0x740B: return 3;   // D7 nn tt  2 operands (INY / LDA [$E6],Y / PHA / INY / LDA [$E6],Y / JSR C1/762E), C1/7463 `LDA #03`
    case 0x6FEF: return 2;   // C5 xx     1 operand
    case 0x4FBF: return 3;   // 10 xx yy  2 operands (+ a 0-advance park arm)
    case 0x4FD1: return 1;   // 11        slide to the stored point: C1/4FD1 loads $5D9E/$5D9F into
                              //   $A2B0/$A2B2, sets mode $8E=1 and BRAs into op 0x12's own body (C1/4FED)
                              //   -- 0 operands (+ a 0-advance park arm, like the rest of the move family)
    case 0x674A: return 2;   // 9B        `LDA #01 / STA $8F / JMP C1/6730` = op 0x99's body -- 0 operands,
                              //   and the 99 family's canonical advance is 2 (its $8E skips one)
    case 0x69BA: return 1;   // A5        `LDA #01 / STA $8E / STZ $8F / JMP C1/692B` -- jumps into op 0xA4's
                              //   body past its operand fetches, so A5 itself reads none
    case 0x7349: case 0x73AD: case 0x7364: return 1;   // D4 / D5 / D6: wait for the move (C1/73A8 `LDA #01 / JMP C1/75BB`)
    case 0x6F31: return 4;   // C1 a b c      three operands ($80/$82/$84 at C1/6F31-6F3E), $8E = 4 (C1/6F4C): the orbit,
                              //   the same C1/6D10 body as C0, parked (C1/6F27 `LDA #00`) until the mover's done flag
                              //   ($A19D / $A1E0) lets C1/6F2C advance by $8E. See battleAscOrbitArm.
    case 0x6CF3: return 5;   // C0 tt a b c   four operands ($86/$80/$82/$84 at C1/6CF3-6D05). Note: the
                              //   `LDA #03 / STA $8F` at C1/6D10 is a mode byte, not the advance (as in op 0x6C).
                              //   The family exits through C1/6F2C `LDA $8E / JMP C1/75BB`, and this op set
                              //   $8E = 5 at C1/6D0C: CE/37D0 `C0 2B 18 80 07 71 ...` lands on op 71 with len 5.
                              //   (C1/6F27 `LDA #00` is the park arm.)
    // op 0x80 (C1/621B) is variable-length and is handled by battleAnimOpLenAt below, not here.
    default:     return n;   // -1: unresolved -> stop the track and trace; 0: a park
  }
}
// Opcode length at a site. Only op 80 (C1/621B) depends on its own operand: it copies n = operand & 0x0F bytes into
// $0053+, `JSL CD/001B`, and advances n + 1 (`LDA $81 / ADC #01 / JMP C1/75BB`). Every other opcode is fixed-width and
// defers to battleAnimOpLen. battle_tech_cyclone_choreography.md.
int battleAnimOpLenAt(const uint8_t* rom, long romLen, long ip) {
  if (!rom || ip < 0 || ip + 1 >= romLen) return -1;
  int op = CtRomByte(rom, 0x400000L, (long)(ip));
  if (op == ASC_EFFECT_REQUEST) return 1 + (CtRomByte(rom, 0x400000L, (long)(ip + 1)) & 0x0F);  // C1/621B `ADC #01` on the masked count
  return battleAnimOpLen(rom, romLen, op);
}
int battleAnimOpClass(const uint8_t* rom, long romLen, int op) {
  switch (battleAnimOpHandler(rom, romLen, op)) {
    case 0x4CF0: return ANIM_TRACKEND;                 // 00 Return (STZ $5DAC,X -> this track done)
    case 0x4CF7: return ANIM_ENDACT;                   // 01/2F/56-5C/... EndTech (INC $9876 -> action done)
    case 0x5714: return ANIM_PAUSE;                    // 20 dd pause dd frames (STA $5DFD,X, the frame cost)
    case 0x5756: return ANIM_WAIT;                     // 24 dd wait until sync $5D9D==dd
    case 0x56CC: return ANIM_SUPER;                    // 1E ss the strike (super-command into bank CE)
    case 0x5ADB: return ANIM_SHOWDMG;                  // 50-55 ShowDamage (the number popup)
    case 0x594B: return ANIM_SYNC;                     // 36 INC $5D9D (inter-track sync)
    case 0x4D04: case 0x4E22: case 0x4EA2: return ANIM_PLAY;  // 02/03/04/05/06 playAnim (duration: the boundary)
  }
  return ANIM_PASS;   // facing/sound/palette/priority/counter -> passthrough (no frame cost)
}

// ---- --asccensus (debug): the PC anim scripts' opcode census ----
// Every PC script the ROM can dispatch -- techs (CD/45A6[tid*7] -> $9877 -> CD/5EF0), consumables (CD/5C26[sub*7] ->
// CD/63F0), physical selectors (CD/5EC6) -- walked as the interpreter walks them, with battleAnimOpLenAt's lengths.
// tools/battle_asc_census.py classifies each op; the line format: battle_pc_physical_script.md, "Source notes".
static void ascCensusWalk(const uint8_t* rom, long romLen, long q, int depth, uint8_t* seen, char* order, int* on,
                          char* stop, int stopLen) {
  for (int guard = 0; guard < 512 && q >= 0 && q < romLen; guard++) {
    int op = CtRomByte(rom, 0x400000L, (long)(q));
    if (!seen[op]) { seen[op] = 1; if (*on < 1000) *on += snprintf(order + *on, (size_t)(1024 - *on), "%s%02X", *on ? "," : "", op); }
    int cls = battleAnimOpClass(rom, romLen, op);
    if (cls == ANIM_TRACKEND || cls == ANIM_ENDACT) return;
    if (op == ASC_RETURN) return;                                    // C1/56FB: the super's return
    int len = battleAnimOpLenAt(rom, romLen, q);
    if (len < 0) {
      if (!stop[0]) snprintf(stop, (size_t)stopLen, "%02X@%02X/%04X", op, (int)(0xC0 + (q >> 16)), (int)(q & 0xFFFF));
      return;
    }
    if (op == ASC_CALL_SUPER && depth < 3 && q + 1 < romLen) {         // C1/56CC: CE/0000[ss*2]
      long tb = (long)ROM_CE_SUPER_TBL + (long)CtRomByte(rom, 0x400000L, (long)(q + 1)) * 2;
      if (tb + 1 < romLen) ascCensusWalk(rom, romLen, (long)ROM_BANK_CE | (CtRomByte(rom, 0x400000L, (long)(tb)) | (CtRomByte(rom, 0x400000L, (long)(tb + 1)) << 8)), depth + 1,
                                         seen, order, on, stop, stopLen);
    }
    q += len;
  }
}
void CtBattleAnimOpLens(int out[256]) {
  long romLen = 0; const uint8_t* rom = CtBattleRom(&romLen);
  for (int op = 0; op < 256; op++) out[op] = rom ? battleAnimOpLen(rom, romLen, op) : -1;
}
void CtBattleAscCensus(void) {
  long romLen = 0; const uint8_t* rom = CtBattleRom(&romLen);
  if (!rom) { printf("asccensus: no ROM\n"); return; }
  static long donePtr[512]; int nDone = 0;
  for (int kind = 0; kind < 3; kind++) {
    int lo = kind == 0 ? 1 : 0, hi = kind == 0 ? 0x74 : kind == 1 ? (0xCF - 0xBC) : 0x3F;
    for (int id = lo; id <= hi; id++) {
      int sel = kind == 0 ? CtRomByte(rom, 0x400000L, (long)(ROM_PC_TEC_ANIM_CFG + (long)id * 7))
              : kind == 1 ? CtRomByte(rom, 0x400000L, (long)(ROM_ITEM_ANIM_CFG + (long)id * 7)) : id;
      long pte = (kind == 0 ? ROM_PC_TEC_ANIM_TBL : kind == 1 ? ROM_PC_ITM_ANIM_TBL : ROM_PC_ATK_ANIM_TBL) + (long)sel * 2;
      if (pte + 1 >= romLen) continue;
      int ptr = CtRomByte(rom, 0x400000L, (long)(pte)) | (CtRomByte(rom, 0x400000L, (long)(pte + 1)) << 8);
      long hdr = ROM_PC_ANIM_BANK | ptr;
      if (hdr + 4 >= romLen) continue;
      int dup = 0; for (int k = 0; k < nDone; k++) if (donePtr[k] == hdr) dup = 1;
      const char* kn = kind == 0 ? "tech" : kind == 1 ? "item" : "phys";
      int kid = kind == 1 ? id + 0xBC : id;
      if (dup) { printf("asccensus %s %02X sel=%02X CE/%04X same-script\n", kn, kid, sel, ptr); continue; }
      if (nDone < 512) donePtr[nDone++] = hdr;
      int m1 = (CtRomByte(rom, 0x400000L, (long)(hdr)) << 8) | CtRomByte(rom, 0x400000L, (long)(hdr + 1));
      uint8_t seen[256]; memset(seen, 0, sizeof seen);
      char order[1024]; order[0] = 0; int on = 0; char stop[32]; stop[0] = 0;
      long tp = hdr + 4; int nt = 0;
      for (int b = 15; b >= 0; b--) {
        if (!(m1 & (1 << b))) continue;
        if (tp + 1 >= romLen) break;
        long trk = ROM_PC_ANIM_BANK | (CtRomByte(rom, 0x400000L, (long)(tp)) | (CtRomByte(rom, 0x400000L, (long)(tp + 1)) << 8)); tp += 2; nt++;
        ascCensusWalk(rom, romLen, trk, 0, seen, order, &on, stop, (int)sizeof stop);
      }
      printf("asccensus %s %02X sel=%02X CE/%04X tracks=%d ops=%s stop=%s\n", kn, kid, sel, ptr, nt, order,
             stop[0] ? stop : "-");
    }
  }
}
// Walk the anim script for selector `sel` = $9877 (isTech picks CD/61F0, else CD/5FF0) from the ROM and collect into
// h->anim* what the timing layer needs: hasStrike (a 1E), hasShowDmg (a 50), the 20-pause frames on the ShowDamage
// track, the playAnim count and the opcodes used. Returns 1 on a clean walk, 0 if an unknown-length opcode stopped a
// track (traced; the pinned span + the current strike/popup behaviour are the fallback).
static int battleAnimParse(CtBattleHost* h, int sel, int isTech) {
  long romLen = 0; const uint8_t* rom = CtBattleRom(&romLen);
  h->animParsed = 0; h->animHasStrike = 0; h->animHasShowDmg = 0;
  h->animPauseSum = 0; h->animPlayAnims = 0; h->animScriptPtr = 0; h->animKnockDist = 0;
  if (!rom) return 0;                                   // no ROM -> nothing derivable (never guess)
  long pte = (isTech ? ROM_TEC_ANIM_TBL : ROM_ATK_ANIM_TBL) + (long)(sel & 0xFF) * 2;
  if (pte + 1 >= romLen) return 0;
  int sp = CtRomByte(rom, 0x400000L, (long)(pte)) | (CtRomByte(rom, 0x400000L, (long)(pte + 1)) << 8);
  h->animScriptPtr = sp;
  long hdr = ROM_BANK_CD | sp;                            // script header, bank CD
  if (hdr + 4 >= romLen) return 0;
  int m1 = (CtRomByte(rom, 0x400000L, (long)(hdr)) << 8) | CtRomByte(rom, 0x400000L, (long)(hdr + 1));              // word 1 = (script[0]<<8)|script[1] (C1:4541-454B $81=hi/$80=lo)
  int m2 = (CtRomByte(rom, 0x400000L, (long)(hdr + 2)) << 8) | CtRomByte(rom, 0x400000L, (long)(hdr + 3));          // word 2 = the A0B3!=0 variant mask (script[2..3])
  // $A0B3 selects between the header's two masks; they are alternatives (loader C1/4562-459B: `LDA $A0B3 / BNE`
  // C1:4566, the tail C1:458F): the normal dispatch ($A0B3 == 0) uses word 1 alone, and word 2's pointers follow word
  // 1's. This walk runs ahead of C1/4099; the loader will see `$A0B3 = $AE94 & 40` (battleOpen409C).
  // battle_span_emergence.md sec. 1.3 and "Source notes".
  int a0b3 = h->mem[BR_ACTION_HDR_FLAGS] & 0x40;
  int useMask = (a0b3 == 0) ? m1 : m2;                  // the dispatched track mask (word 1 in the normal path)
  int pc1 = 0; for (int b = 0; b < 16; b++) if (m1 & (1 << b)) pc1++;   // word-1 popcount (word-2 ptrs follow it)
  int ntracks = 0; for (int b = 0; b < 16; b++) if (useMask & (1 << b)) ntracks++;
  if (ntracks < 1 || ntracks > 16) return 0;            // malformed header -> fallback
  uint8_t covered[256]; memset(covered, 0, sizeof covered);
  long tp = hdr + 4 + (long)((a0b3 == 0) ? 0 : pc1 * 2);   // word 2's pointers sit after word 1's (C1:4584 INX INX)
  int clean = 1, mainFound = 0, mainPause = 0;
  // Which role runs each track: the loader's `ASL $80` walk (C1/4562-458B) shifts the mask out from bit 15 and
  // steps X (the role) once per bit, so the k-th pointer belongs to role 15 - (its bit). Cyclone: mask 9880 ->
  // roles 0, 3, 4, 8 (CE/0917 094D 0960 0970, the choreography dossier's stamps); GATO's physical: 9000 -> roles
  // 0 and 3, the A9 04 on role 3 (CD/7A4E) = the victim's own walk.
  int roleOf[16]; { int k = 0; for (int b = 15; b >= 0 && k < 16; b--) if (useMask & (1 << b)) roleOf[k++] = 15 - b; }
  for (int t = 0; t < ntracks; t++) {
    if (tp + 1 >= romLen) { clean = 0; break; }
    int trkp = CtRomByte(rom, 0x400000L, (long)(tp)) | (CtRomByte(rom, 0x400000L, (long)(tp + 1)) << 8); tp += 2;
    int role = (t < 16) ? roleOf[t] : -1;
    long q = 0x0D0000L | trkp;
    int tPause = 0, tShow = 0;
    for (int guard = 0; guard < 128 && q < romLen; guard++) {
      int op = CtRomByte(rom, 0x400000L, (long)(q)); covered[op] = 1;
      int cls = battleAnimOpClass(rom, romLen, op);
      if (cls == ANIM_TRACKEND || cls == ANIM_ENDACT) break;
      int len = battleAnimOpLenAt(rom, romLen, q);        // at the site: op 80 is counted (C1/621B)
      if (len < 0) { clean = 0; battleAiTraceUnknown(h, "anim-op", (uint8_t)op); break; }
      if (cls == ANIM_PAUSE)    tPause += (len > 1 && q + 1 < romLen) ? CtRomByte(rom, 0x400000L, (long)(q + 1)) : 0;
      else if (cls == ANIM_SUPER)   h->animHasStrike = 1;
      else if (cls == ANIM_SHOWDMG) { h->animHasShowDmg = 1; tShow = 1; }
      else if (cls == ANIM_PLAY)    h->animPlayAnims++;
      // The live-knock op (battle_ai_interp.md sec. 10d-e): a move-forward (A9/A8 dd, arms C1/6AF0 / C1/69C3, writer
      // C1:6B1D) walks the live position of `$A014[$A010]`, the combatant of the role running the track, along the
      // pre-aimed bearing $A5AA. Only role 3 = the primary victim ($A014[3]) is the strike knock; roles >= 4 (C1/6A2A,
      // C1/6A99) move an effect object. battle_enemy_move_target.md.
      else if ((op == ASC_FORWARD_STOP_IF_BLOCKED || op == ASC_FORWARD) && role == 3) {
        int hnd = battleAnimOpHandler(rom, romLen, op);
        if ((hnd == 0x6AF0 || hnd == 0x69C3) && len > 1 && q + 1 < romLen)
          h->animKnockDist = CtRomByte(rom, 0x400000L, (long)(q + 1));
      }
      q += len;
    }
    if (tShow && !mainFound) { mainFound = 1; mainPause = tPause; }   // main track = the ShowDamage one
  }
  h->animPauseSum = mainFound ? mainPause : 0;
  h->animParsed = clean;
  // V3 opcode-coverage report (env-gated CT_BATTLE_TRACE; inert otherwise): which opcodes this script uses.
  { static int on = -1; if (on < 0) { const char* t = getenv("CT_BATTLE_TRACE"); on = (t && *t) ? 1 : 0; }
    if (on) {
      char buf[512]; int n = 0;
      n += snprintf(buf + n, sizeof buf - n, "battletrace f%d anim-coverage $9877=%02X %s CD/%04X a0b3=%d "
                    "tracks=%d parsed=%d strike=%d showdmg=%d pause=%d playanims=%d ops:", h->frames, sel & 0xFF,
                    isTech ? "tech(CD/61F0)" : "atk(CD/5FF0)", sp, a0b3, ntracks, clean, h->animHasStrike,
                    h->animHasShowDmg, h->animPauseSum, h->animPlayAnims);
      for (int op = 0; op < 256 && n < (int)sizeof buf - 24; op++) if (covered[op]) {
        const char* k = "";
        switch (battleAnimOpClass(rom, romLen, op)) {                // annotate the substantive classes
          case ANIM_PAUSE: k="=pause"; break; case ANIM_WAIT: k="=wait"; break;
          case ANIM_PLAY: k="=play"; break;   case ANIM_SUPER: k="=STRIKE"; break;
          case ANIM_SHOWDMG: k="=showdmg"; break; case ANIM_SYNC: k="=sync"; break;
          case ANIM_TRACKEND: k="=ret"; break; case ANIM_ENDACT: k="=end"; break;
          default: if (op != ASC_EFFECT_REQUEST && battleAnimOpLen(rom, romLen, op) < 0) k="=UNK"; break;
        }
        n += snprintf(buf + n, sizeof buf - n, " %02X%s", op, k);
      }
      fprintf(stderr, "%s\n", buf);
    }
  }
  return clean;
}

// The PC action span is keyed on the resolved $9877 selector (battle_span_emergence.md sec. 2, battle_polish3.md
// sec. 3.1); unmeasured selectors take the melee 125.
// C1/4A71's verdict for the physical anim selector C1/49FF: can the attacker walk to the target? On CC/F110's grid
// ($7CFD, built at C1/4336) it floods from the attacker's cell (0x20) toward the target's (0xFF); no touch by wave
// $94 = 0x1F is `$92` = 80 (C1/4B71), which C1/4A62 turns into $9930 = 0. battle_pc_physical_script.md.
static int battleTargetWalkable(CtBattleHost* h, int atk, int tgt) {
  const uint8_t* s = h->mem;
  uint8_t g[256];
  battleGridF110(s, g);
  int self = (s[BR_FOOT_Y + atk] & 0xF0) | (s[BR_FOOT_X + atk] >> 4);     // C1/4A79-4A89
  int goal = (s[BR_FOOT_Y + tgt] & 0xF0) | (s[BR_FOOT_X + tgt] >> 4);     // C1/4A97-4AA4
  if (goal == self) goal = (goal - 0x10) & 0xFF;                    // C1/4AA5-4AAD
  g[self] = 0x20; g[goal] = 0xFF;
  static const int NB[4] = { 0xF0, 0x10, 0xFF, 0x01 };             // C1/4ACA / 4AEA / 4B0A / 4B2A
  uint8_t cur[257], nxt[257]; int nc = 1; cur[0] = (uint8_t)self;
  for (int wave = 1; wave < 0x1F; wave++) {                         // $94 = 1 .. 1E (4B66-4B6E)
    int nn = 0, touched = 0;
    for (int i = 0; i < nc; i++)
      for (int k = 0; k < 4; k++) {
        int cell = (cur[i] + NB[k]) & 0xFF;
        if (g[cell] == 0) { g[cell] = (uint8_t)wave; nxt[nn++] = (uint8_t)cell; }
        else if (g[cell] == 0xFF) touched = 1;
      }
    if (touched) return 1;                                          // 4B4D LDA $92 / BNE -> the path, $92 > 0
    memcpy(cur, nxt, (size_t)nn); nc = nn;                          // (an empty list only runs the waves out)
  }
  return 0;                                                         // 4B71 $92 = 80
}
static int battlePcAnimSpan(int sel) {
  switch (sel & 0xFF) {
    case 0x02: return CT_SPAN_PC_RANGED;        // Marle ranged crossbow (137)
    case 0x01: return CT_SPAN_PC_CRIT;          // Crono's crit (177 = the A=31 instance; the caller
                                                //   re-derives it as A + CT_CRONO_CRIT_SPANEND once the leap
                                                //   arrival A is known -- battle_crit_timeline.md sec. 5.6)
    case 0x0F: return CT_SPAN_PC_RANGED_CRIT;   // Marle crit crossbow (146, range-independent)
    default:   return CT_SPAN_PC_NORMAL;        // 0x00 Crono melee / 0x03 Marle close melee / not measured (125)
  }
}
// battle_tech_slice.md sec. 3.3: the PC tech span, keyed on the tech id and pinned per tech (T3). Not measured:
// techs other than Cyclone, Ice and X-Strike, which take Cyclone's span (sec. 3.3 / G7).
static int battlePcTechSpan(int techId) {
  switch (techId) {
    case 1:    return CT_SPAN_PC_TECH_CYCLONE;  // Cyclone: 313 f (windup 227 + popup 58 + tail 28)
    case 0x0B: return CT_SPAN_PC_TECH_ICE;      // Ice (Marle): 434 f (sec. T4)
    case 0x42: return CT_SPAN_PC_TECH_XSTRIKE;  // X-Strike (Crono+Frog): 264 f (the attract's demo)
    default:   return CT_SPAN_PC_TECH_CYCLONE;  // not measured -> Cyclone's span
  }
}
// battle_item_slice.md sec. 5: the PC item span as the real-time cartridge measured it, keyed on the item id. Not the
// close: an item's script ends its own action with op 01 (C1/40CE; battleAdvanceAction's item arm), which produces the
// logical oracle's spans (battle_asc_inert_ops.md sec. 5). This table is only the no-ROM fallback and the dispatch
// trace's `span=`, as battlePcTechSpan is for techs.
static int battlePcItemSpan(int itemId) {
  switch (itemId) {
    case 0xBD: return CT_SPAN_PC_ITEM_TONIC;    // Tonic: 166 f (sec. 5)
    case 0xC0: return CT_SPAN_PC_ITEM_ETHER;    // Ether (battle_items_nonhp.md sec. 4): 142 f
    case 0xC6: return CT_SPAN_PC_ITEM_HEAL;     // Heal:   125 f
    case 0xC7: return CT_SPAN_PC_ITEM_REVIVE;   // Revive: 218 f
    default:   return CT_SPAN_PC_ITEM_TONIC;    // not measured -> Tonic's span (sec. 5 / O3)
  }
}

// Sec. I, the span: the $9877 anim selector and the $A013 frozen-span length for `atk`'s action. Writes mem[$9877] at
// dispatch and returns the span in real render frames, pinned per (attacker, $9877) above (the selector's CD/5FF0
// anim lengths are the S4 boundary). Called once at dispatch (h->actSpan). `isTech` = the action was opcode 0x02
// (tech), not 0x01 (attack); battleAiTurn already wrote $AE93 (the action's p1, C1/AD02, T1.C) and this only reads it.
int battleActionSpan(CtBattleHost* h, int atk, int isTech) {
  uint8_t* s = h->mem;
  h->actIsTech = isTech;    // sec. 3: the action type, for the ShowDamage-flash gate (battleAdvanceAction)
  int span, resolved = 1;   // resolved = this dispatch wrote $9877 (else it is a prior action's, and parsing it
                             //   would report the wrong script, T2.A)
  // (1) Resolve the anim selector $9877 (T1.C / sec. I): PC -> 0x00; GATO attack A/B via $AE93; GATO song 0x10;
  //     other tech -> its config.
  if (battleIsPc(atk) && h->actItemId > 0) {
    // battle_item_slice.md sec. 5: a PC item's selector = CD/5C26[(itemId-0xBC)*7][0] (C1/475B), its script base
    // CD/63F0[sel*2]; $AE93 = the item id. The span is pinned per item (battlePcItemSpan); the script is not parsed as a
    // CD/5FF0 attack script (Tonic's 0x01 would match Crono's crit there).
    const uint8_t* rom = CtBattleRom(NULL);
    int sub = (h->actItemId >= 0xBC) ? h->actItemId - 0xBC : 0;
    s[BR_ANIM_SELECTOR] = rom ? CtRomByte(rom, 0x400000L, (long)(ROM_ITEM_ANIM_CFG + sub * 7)) : 0x01;          // $9877 = CD/5C26[sub*7][0] (Tonic -> 0x01)
    h->animParsed = 0; h->animHasStrike = 0; h->animHasShowDmg = 0;     // bank-CD/CE presentation = boundary (no parse)
    h->animPauseSum = 0; h->animPlayAnims = 0; h->animScriptPtr = 0;
    return battlePcItemSpan(h->actItemId);                              // pinned per item (Tonic -> 166 f, sec. 5)
  }
  if (battleIsPc(atk) && h->actTechId > 0) {
    // battle_tech_slice.md sec. 3.2: a PC tech's selector = CD/45A6[$AE93*7][0] (the PC-tech config table); Cyclone
    // -> 0x01 -> CD/5EF0[0x01*2] = 0x0909, the bank-CE script CE/0909 (sec. 0.6). Its playAnim playback is the
    // sprite-streamer boundary (T3), so the span is pinned per tech (battlePcTechSpan); it is not parsed as a CD/61F0
    // enemy-tech script. The presentation (the CE/D613 whirlwind and poses) is not derived here.
    const uint8_t* rom = CtBattleRom(NULL);
    s[BR_ANIM_SELECTOR] = rom ? CtRomByte(rom, 0x400000L, (long)(ROM_PC_TEC_ANIM_CFG + h->actTechId * 7)) : (uint8_t)h->actTechId;   // $9877 = config[+0]
    h->animParsed = 0; h->animHasStrike = 0; h->animHasShowDmg = 0;   // CE presentation = boundary (no CD parse)
    h->animPauseSum = 0; h->animPlayAnims = 0; h->animScriptPtr = 0;
    h->animKnockDist = 0;   // no parse -> no knock (a previous script's knock must not carry over; Cyclone's
                            // role-3 track CE/094D has no A8/A9 and moves the victim by nothing)
    return battlePcTechSpan(h->actTechId);                            // pinned per tech (Cyclone -> 313 f, sec. 3.3)
  }
  if (battleIsPc(atk)) {
    // The PC physical anim selector is distance-gated (battle_polish3.md item 3 / sec. 3): $AE92 = 1 -> C1/49FF sets
    // $9930 from dist^2 of the live feet (C1/2B49 -> $9872) against $9893 = 0x0640 (C1/2AE3); the weapon flag CC/F63C
    // decides what the walk test C1/4A71 adds (melee: its answer always; ranged: only when close). Selector C1/4340: crit
    // ($AE9B bit 7) -> CD/400E[cid]; else in range -> CD/4007[cid]; far -> CD/4000[cid].
    int cid = s[BR_PARTY_CHAR_ID + atk];
    const uint8_t* rom = CtBattleRom(NULL);
    int weapRanged = rom ? (CtRomByte(rom, 0x400000L, (long)(ROM_WEAPON_RANGED_TBL + (cid & 0xFF))) == 0) : (cid == 1);
    int melee = 1;                                              // $9930 default 1 (C1/49FF)
    if (h->actTarget >= 0 && h->actTarget < 11) {
      int tgt0 = h->actTarget;
      // C1/4A04-4A24: `$986F` = the actor ($AE91), `$9870` = the primary target ($A017), `$D3-$D6` = their live feet
      // ($1D0C / $1D23).
      s[BR_POS_SELF] = (uint8_t)atk; s[BR_POS_OTHER] = (uint8_t)tgt0;
      int d3 = BT_LIVEX(h, atk), d4 = BT_LIVEY(h, atk), d5 = BT_LIVEX(h, tgt0), d6 = BT_LIVEY(h, tgt0);
      // C1/4A26 `JSR C1/2AE3`: `$9893` = 0640 (40 px, squared; A9 40 / A9 06), then C1/2B49's metric -- over the two's
      // MIRRORS $A039 / $A050 as they stand (C1/49FF refreshes neither), the sum in sixteen bits -- and `$9872` = FF beyond
      // it. C1/4A29 `LDA $9872 / BPL / STZ $9930`. (The 0x0900 stub is C1/2B2B, the cond-1F counter gate's, not this.)
      battlePosMetric(s, atk, tgt0, 0x0640);
      melee = !(s[BR_RANGE_VERDICT] & 0x80);
      // C1/4A31-4A3D `LDA $AE91 / TAY / JSR C1/0222 / TAX / LDA $C0F700,X / STA $96DB,Y`: the actor turns to its target as
      // the action opens, whatever the verdict, a ranged weapon too. The byte outlives the action (the next re-aim C1/2F54,
      // the publish count `$9912`, the latch `$A098`): disasm/notes/battle_pc_physical_script.md sec. 6.
      BT_PCFACING(h, atk) = ctBattleFaceTab[battleAtan2Dp(s, d3, d4, d5, d6) & 0xFF];
      // C1/4A40-4A6D: a melee weapon (CC/F63C != 0), or a ranged one the distance kept close, then asks C1/4A71 whether
      // the attacker can walk to the target, and that answer is the verdict ($92 < 0 -> $9930 = 0, the far anim).
      if (!weapRanged || melee) melee = battleTargetWalkable(h, atk, tgt0);
    }
    s[BR_ATTACK_IN_MELEE_RANGE] = (uint8_t)melee;                                // C1/49FF's verdict, read by C1/4394 to pick the config
    int normalSel = rom ? CtRomByte(rom, 0x400000L, (long)((melee ? ROM_NORMAL_ANIM_TBL : ROM_FAR_ANIM_TBL) + (cid & 0xFF))) : 0x00;
    if (h->actCrit) {
      // Crit (C1/435B: LDA $AE9B / BPL normal): $9877 = CD/400E[cid], range independent (Crono 0x01/177, Marle
      // 0x0F/146). The whole-screen white flash is the crit script's own `80 12 A0` / `80 12 A8` on its effect track
      // (palette records 8/9, FD/E39C; disasm/notes/battle_crit_flash.md): whichever script $9877 picks carries it or not.
      int csel = rom ? CtRomByte(rom, 0x400000L, (long)(ROM_CRIT_ANIM_TBL + (cid & 0xFF))) : normalSel;
      s[BR_ANIM_SELECTOR] = (uint8_t)csel;
      span = battlePcAnimSpan(csel);
      // battle_crit_timeline.md sec. 5.6: Crono's crit span is A + 146 (battlePcAtkArm, which ran just before,
      // computed the leap arrival A).
      if (csel == 0x01 && h->pcAtkAnchored && h->pcAtkArrRel >= 0)
        span = h->pcAtkArrRel + CT_CRONO_CRIT_SPANEND;
    } else {
      s[BR_ANIM_SELECTOR] = (uint8_t)normalSel;                            // close CD/4007[cid] (Crono 0x00, Marle 0x03) / far CD/4000[cid] (Marle 0x02)
      span = battlePcAnimSpan(normalSel);
    }
  } else {
    int id = s[battleBlock(atk) + 0];    // enemy id (stageAll writes block+0 = id)
    int ae93 = s[BR_ACTION_ID];
    if (id == ENEMY_ID_GATO && isTech && ae93 == 0x10) {  // GATO's song: tech `02 10 05 00` -> $AE93=0x10 ->
      s[BR_ANIM_SELECTOR] = 0x10;                                   //   the third anim-dispatch path C1/469A (T1.D).
      span = CT_SPAN_GATO_SPEC;                           //   311 f. Effect = anim/span only (see battleOpenAction).
    } else if (!isTech) {
      // Enemy attack: the $AE93 switch at C1/44AF, read from the ROM: `$AE93 == 0` -> CD/4926,X, else (C1/44E0) CD/4F26,X
      // -- a stride-6 record, $9877 then $987A/$987B/$987E/$9881/$9884; X = the enemy id * 6. The enemy path goes through
      // CD/5FF0 (writer C1:453C), the PC physical through CD/5EC6 into bank CE (battle_sfx_ops_inputs.md sec. 4.2).
      long arl = 0; const uint8_t* arom = CtBattleRom(&arl);
      unsigned selOff = (unsigned)((ae93 == 0) ? ROM_ENEMY_ATK_ANIM_A : ROM_ENEMY_ATK_ANIM_B) + (unsigned)id * 6;
      if (arom && selOff < (unsigned long)arl) s[BR_ANIM_SELECTOR] = CtRomByte(arom, 0x400000L, (long)(selOff));
      else resolved = 0;                                    // no ROM -> never guess a selector
      // The span returned here is only the parse-fail fallback: a parsed script closes the action at its own op 01
      // plus C1/40D3-41BA's tail (battleAdvanceAction, the enemy action's close). One script can give different
      // spans over different walks: its move ops park until the mover arrives.
      span = (id == ENEMY_ID_GATO) ? ((ae93 == 0) ? CT_SPAN_GATO_A : CT_SPAN_GATO_B) : CT_SPAN_ENEMY_AVG;
    } else {
      // Any other tech: C1/4682-4697 `LDA $AE93 / REP #20 / STA $80 / ASL x3 / SBC $80 / TAX / LDA $CD5526,X /
      // STA $9877` -- the config record's +0, not the id (they agree for every id below 71; 65 records differ:
      // 71 -> 7D, C1 -> B1, E8 -> 36, E9 -> B0 ..).
      { long crl = 0; const uint8_t* crom = CtBattleRom(&crl);
        unsigned co = ROM_ENEMY_ACT_CFG + (unsigned)ae93 * 7;
        s[BR_ANIM_SELECTOR] = (crom && (long)co < crl) ? CtRomByte(crom, 0x400000L, (long)(co)) : (uint8_t)ae93; }
      span = CT_SPAN_ENEMY_AVG;
    }
  }
  // (2) Parse the ROM anim script (CD/5FF0|61F0[$9877]): it drives the strike (1E) / ShowDamage (50) events and the
  //     V3 coverage report, and checks the pinned span (sec. I). Only when $9877 was resolved above (else
  //     animParsed stays 0, the fallback).
  if (resolved) battleAnimParse(h, s[BR_ANIM_SELECTOR], isTech);
  else { h->animParsed = 0; h->animHasStrike = 0; h->animHasShowDmg = 0; h->animPauseSum = 0;
         h->animPlayAnims = 0; h->animScriptPtr = 0; }
  return span;
}
