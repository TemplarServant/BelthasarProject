// battle_script.c - the battle action script interpreter C1/4CA2: its position and facing ops, slides and hops, the pose engine, the effect objects' movers and the tick.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include "rom_tables.h"
#include "anim_ops.h"
#include "battle_ram.h"
#include "romview.h"
#include "battle.h"
#include "tables/battle_trig.h"  // ctBattleFaceTab: the facing ops' aim law (C1/0222)
#include "battle_module.h"

// ---- Battle action script interpreter (C1/4CA2; disasm/notes/battle_enemy_anim_script.md) ----
// Up to 16 tracks, one opcode per track per frame unless the handler sets the continue flag $A00F (C1/4CD7), which
// battleAscOpFree reads from the ROM. The loader C1/4562 walks the header mask MSB-first (bit 15 = track 0); the
// track index is also the C1/762E resolver role `$A014,X` (CC/F156-F1E6); tracks >= 8 are effect objects
// ($A2B6/$AB5F). It runs enemy actions and PC techs, items and physicals (bank CE scripts, C1/432C;
// battle_pc_physical_script.md); the pose engine (C1/423A + C1/424C) below gives each one-shot its duration.
#define ROM_ANIM_SPEED_TBL 0x0CF4BCu /* CC/F4BC[op-8]: the move SPEED ops 08-0F select (C1/4F54) */
#define ROM_ANIM_RATE_TBL  0x0CF5BCu /* CC/F5BC[op-8]: its rate divider half -> $A2FE / $A309 (C1/4F54) */

// Does opcode `op`'s handler set the `$A00F` continue flag, i.e. cost zero frames? Scanned out of the handler body
// up to its own terminator, as battleAnimOpLenRom does. Handlers whose INC is conditional (0x24 waits on the
// rendezvous) are decided in the switch instead.
static int battleAscOpFree(const uint8_t* rom, long romLen, int op) {
  int hd = battleAnimOpHandler(rom, romLen, op);
  if (hd < 0) return 0;
  // The scan walks bytes, so an operand byte that reads as RTS/RTL/JMP misleads it. Four free handlers are named by
  // disassembly: C1/56CC (op 1E, its INC at C1/56F5), C1/56FB (op 1F, C1/570E), C1/61EB (op 7C) and C1/61F5 (op 7D, the
  // INC at C1/6213 after the JSL C7/0004). battle_enemy_anim_script.md, "Source notes".
  if (hd == 0x56CC || hd == 0x56FB || hd == 0x61EB || hd == 0x61F5) return 1;
  long hb = ROM_BANK_C1 | (long)hd;
  for (int hop = 0; hop < 4; hop++) {                    // a handler may end in a tail JMP; follow it
    int jumped = 0;
    for (int i = 0; i < 0x100 && hb + i + 4 < romLen; i++) {
      uint8_t b = CtRomByte(rom, 0x400000L, (long)(hb + i));
      if (b == 0xEE && CtRomByte(rom, 0x400000L, (long)(hb + i + 1)) == 0x0F && CtRomByte(rom, 0x400000L, (long)(hb + i + 2)) == 0xA0) return 1;   // INC $A00F
      if (b == 0x4C) {                                                                 // JMP abs
        if (CtRomByte(rom, 0x400000L, (long)(hb + i + 1)) == 0xBB && CtRomByte(rom, 0x400000L, (long)(hb + i + 2)) == 0x75) return 0;              //   the advance tail
        hb = 0x010000L | (long)(CtRomByte(rom, 0x400000L, (long)(hb + i + 1)) | (CtRomByte(rom, 0x400000L, (long)(hb + i + 2)) << 8));             //   a tail call:
        jumped = 1; break;                                                             //   op 02 ends
      }                                                                                //   `JMP C1/4E19`,
      if (b == 0x60 || b == 0x6B) return 0;                                            //   op 1B `JMP C1/561F`
    }
    if (!jumped) break;
  }
  return 0;
}
// The track's live position. A combatant role reads/writes the shared live foot; a scratch object owns its own.
static void battleAscGetPos(const CtBattleHost* h, int t, int* x, int* y) {
  int c = (t >= 0 && t < 16) ? h->ascRole[t] : -1;
  if (c >= 0 && c < 11) { *x = BT_LIVEX(h, c); *y = BT_LIVEY(h, c); }
  else                  { *x = h->ascScrX[t]; *y = h->ascScrY[t]; }
}
// One writer per foot, and it is the script's. Every move op splits on the track alone -- C1/5135 (ops 11/12) and
// C1/6299 (98/99/9A/9B): `LDA $A010 / CMP #08 / BCS effect-object / CMP #04 / BEQ every-victim / TAX / LDA
// $A014,X / TAX` then `$A35D,X := $1D0C,X ... CF/F113 writes $1D0C,X/$1D23,X` -- with no test of who the
// combatant is. So a co-actor's track moves the co-actor and a PC caster's track moves the PC.
uint16_t gOamPosScript;   // bit c: a script's teleport (ops 19 / 1A / 1B, C1/561F) wrote combatant c's foot this frame
// A teleport's write (C1/561F) is the main loop's, after this frame's NMI movers (CF/F07C): the compose read the foot
// as the movers left it, so its copy keeps the foot just before the script's first write of the frame, not the
// frame's start. playthrough_leg_ledger.md, leg 114 f63100.
static void battleAscFootMark(const CtBattleHost* h, int c) {
  if (c < 0 || c >= 11) return;
  if (!(gOamPosScript & (1 << c))) { gOamPreX[c] = h->mem[BR_FOOT_X + c]; gOamPreY[c] = h->mem[BR_FOOT_Y + c]; }
  gOamPosScript |= (uint16_t)(1 << c);
}
uint16_t gOamHopScript;   // bit c: a script's op C4 / C5 (C1/6FC9 / C1/6FE1) stepped combatant c's offset `$A4AF` this frame
int gOamPreHop[11];       // ...and the offset the frame's service left there, before the op's first step
uint8_t gOamPreHopX[11];  // ...and the X offset `$A4A4` beside it (op 2B zeroes both)
static void battleOamHopBefore(const CtBattleHost* h, int c) {
  if (c < 0 || c >= 11 || (gOamHopScript & (1 << c))) return;
  gOamPreHop[c] = h->ascHopY[c]; gOamPreHopX[c] = h->mem[BR_DRAW_OFFSET_X + c]; gOamHopScript |= (uint16_t)(1 << c);
}
// ...and an EFFECT OBJECT's point (C1/561F's other branch, a track >= 8: C1/5652 writes $A240,X / $A250,X). The
// frame's compose ran before it in the IRQ chain, right after the movers (CF/E750 .. CF/E8AF), so a script-placed
// object is on the screen a picture after one its mover stepped. battleFxPosScriptMark keeps the point of before the
// write for this frame's compose. battle_picture_lags.md.
static uint8_t gFxPosScript;     // bit o: a script's teleport wrote effect object o's point this frame
static int gFxPreX[8], gFxPreY[8];                                // its point before the write
// ...and the same marks for the compose's copy (battle_nmi.c battleOamPosesKeep: the builder's CF/EEEB reads `$A240` / `$A250`),
// kept past the tick's end; battleOamPosesBefore clears them at the next tick's head.
uint8_t gOamFxPosScript; int gOamFxPreX[8], gOamFxPreY[8];
static void battleFxPosScriptMark(const CtBattleHost* h, int t) {
  if (t < 8 || t >= 16 || (gFxPosScript & (1 << (t - 8)))) return;
  const uint8_t* m = h->mem; const int o = t - 8;
  gFxPreX[o] = m[BR_FX_OBJ_X + 2 * o] | (m[BR_FX_OBJ_X + 1 + 2 * o] << 8);
  gFxPreY[o] = m[BR_FX_OBJ_Y + 2 * o] | (m[BR_FX_OBJ_Y + 1 + 2 * o] << 8);
  gFxPosScript |= (uint8_t)(1 << o);
}
static void battleAscSetPos(CtBattleHost* h, int t, int x, int y) {
  int c = (t >= 0 && t < 16) ? h->ascRole[t] : -1;
  if (c >= 0 && c < 11) { BT_LIVEX(h, c) = x & 0xFF; BT_LIVEY(h, c) = y & 0xFF; }
  else                  { h->ascScrX[t] = x & 0xFF; h->ascScrY[t] = y & 0xFF;
                          if (t >= 8) { h->mem[BR_FX_OBJ_X + 2 * (t - 8)] = (uint8_t)x; h->mem[BR_FX_OBJ_Y + 2 * (t - 8)] = (uint8_t)y; } }   // the ROM's own
}                                                                                                                                  // $A240/$A250 (every scratch mover writes them)
// The move-forward's writer: C1/69C3 / C1/6AF0 arm the mover of $A014[$A010], the combatant of the role running
// the track -- the victim on role 3, the attacker on role 0, every victim on role 4 -- and CF/F194 writes that
// combatant's $1D0C/$1D23.
static void battleAscFwdSetPos(CtBattleHost* h, int t, int x, int y) {
  battleAscSetPos(h, t, x, y);
}
// The move-forward mover, mode 2 of the per-frame service: CF/F194 (a combatant; CF/F61F is the effect object's twin).
// Finished ($A19D,X) or at the arena's edge (CF/F19B-F1B1) -> nothing; `DEC $A639,X` (the tick that zeroes it moves
// nothing); $A311,X += $A324,X; the foot = the base $A370/$A35D + trig($A34A,X, acc) (CF/F9FB). It runs on the rate
// divider ($A2EB / $A2FE, CF/EFC9), before the script's own visit. battle_enemy_move_target.md.
static void battleAscFwdService(CtBattleHost* h, int t, int rel, int tr) {
  int c = h->ascRole[t];
  if (h->ascFwdDone[t]) return;
  // The arena's edge, on both movers. CF/F194 tests the combatant's foot $1D23/$1D0C; CF/F61F, the effect object's twin,
  // tests its point the same way before the count (CF/F628-F63E: `LDA $A250,Y / JSR CF/FADD (LSR x4) / BEQ / CMP #0E / BEQ /
  // LDA $A240,Y / JSR CF/FADD / BEQ / CMP #0F / BEQ` -> CF/F687 `$A1E0,X := 1`), Y = the slot * 2 -- so an object carried
  // off the arena stops on the first tile row / column it reaches, whatever count it still holds.
  if ((c >= 0 && c < 11) || t >= 8) {
    int x, y;
    if (t >= 8) { x = h->mem[BR_FX_OBJ_X + 2 * (t - 8)]; y = h->mem[BR_FX_OBJ_Y + 2 * (t - 8)]; }
    else battleAscGetPos(h, t, &x, &y);
    int ty = (y >> 4) & 15, tx = (x >> 4) & 15;
    if (ty == 0 || ty == 0x0E || tx == 0 || tx == 0x0F) {
      h->ascFwdDone[t] = 1;
      if (t >= 8) h->mem[BR_FX_MOVER_DONE + (t - 8)] = 1;                    // CF/F687-F689
      if (tr) fprintf(stderr, "ascfwd f%d rel=%d t%d edge at=(%d,%d)\n", h->frames, rel, t, x, y);
      return;
    }
  }
  --h->ascFwdN[t];
  if (t >= 8) h->mem[BR_FX_MOVER_STEPS + (t - 8)] = (uint8_t)h->ascFwdN[t];   // CF/F640 `DEC $A644,X` (the object's own count)
  if (h->ascFwdN[t] <= 0) {                                         // `DEC $A639 / BEQ` -> finished, no step
    h->ascFwdN[t] = 0; h->ascFwdDone[t] = 1;
    if (t >= 8) h->mem[BR_FX_MOVER_DONE + (t - 8)] = 1;                       // CF/F687-F689
    if (tr) { int ex, ey; battleAscGetPos(h, t, &ex, &ey);          // the landing point
              fprintf(stderr, "asc f%d rel=%d t%d FWD-end at=(%d,%d)\n", h->frames, rel, t, ex, ey); }
    return;
  }
  h->ascFwdAcc[t] = (h->ascFwdAcc[t] + h->ascSpeed[t]) & 0xFF;      // $A311 += $A324 (8-bit)
  if (t >= 8) { h->mem[BR_FX_MOVER_DISTANCE + (t - 8)] = (uint8_t)h->ascFwdAcc[t];   // CF/F645-F64C: the object's $A31C,
                h->mem[BR_FX_OBJ_MOVE_HEADING + (t - 8)] = h->mem[BR_FX_OBJ_HEADING + (t - 8)]; }   //   and CF/F651-F654 `$A5B5 = $A355`
  { int nx = h->ascFwdX[t] + battleS8(battleTrigMul((h->ascHead[t] + 0x40) & 0xFF, h->ascFwdAcc[t]));
    int ny = h->ascFwdY[t] + battleS8(battleTrigMul(h->ascHead[t], h->ascFwdAcc[t]));
    battleAscFwdSetPos(h, t, nx, ny);
    if (tr && c >= 0 && c < 11)
      fprintf(stderr, "ascfwd f%d rel=%d t%d cmb%d cnt=%d acc=%d head=%02X pos=(%d,%d)\n", h->frames, rel, t, c,
              h->ascFwdN[t], h->ascFwdAcc[t], h->ascHead[t] & 0xFF, nx & 0xFF, ny & 0xFF); }
}
// Op A9's own visit, C1/6B46-6B9A (C1/6C97 for an effect object, without the body test), every frame and at the arm
// too (C1/6B43): finished ($A19D,Y), the grid 16 px ahead ($7BFD, `AND #C0`), a body overlap (C1/7C2B) or the count
// ($A639) stop it. A8's visit (C1/6A1B) only waits for the finished flag. Returns 1 to stay parked, 0 to release.
// Op A2 (C1/6751) is the same walk with the count FF (C1/678F) and only the first two tests (C1/679A-67D1; the effect
// object's C1/68BF-68FF). battle_enemy_move_target.md; battle_yakra.md sec. 3.
static int battleAscA9Revisit(CtBattleHost* h, int t, int rel, int tr) {
  int c = h->ascRole[t];
  int x, y; battleAscGetPos(h, t, &x, &y);
  const char* why = NULL;
  if (h->ascFwdDone[t]) why = "done";
  else {
    int head = h->ascHead[t] & 0xFF;
    int ly = (y + battleS8(battleTrigMul(head, 0x10))) & 0xFF;               // C1/6B4B-6B6A
    int lx = (x + battleS8(battleTrigMul((head + 0x40) & 0xFF, 0x10))) & 0xFF; // C1/6B57-6B72
    if (h->mem[BR_ARENA_GRID + ((ly & 0xF0) | (lx >> 4))] & 0xC0) why = "grid";     // C1/6B78-6B7D
    else if (h->ascFwdOp[t] == ASC_FORWARD_UNTIL_BLOCKED) { }                // C1/67DA / C1/6909: clear -> stay
    else if (c >= 0 && c < 11) {                                             // C1/6B7F-6B8B JSR C1/7C2B
      battleMirrorRefresh(h);                                                //   (C1/40C8's per-frame C1/283D)
      if (battleBodyBlocked(h, c, x, y)) why = "body";
    }
    if (!why && h->ascFwdOp[t] != ASC_FORWARD_UNTIL_BLOCKED) {               // C1/6B8E DEC $A639,X / BNE (A9 only;
      --h->ascFwdN[t];                                                       //   the effect object's C1/6CDC DEC $A644,X)
      if (t >= 8) h->mem[BR_FX_MOVER_STEPS + (t - 8)] = (uint8_t)h->ascFwdN[t];
      if (h->ascFwdN[t] <= 0) why = "count";
    }
  }
  if (!why) return 1;
  h->ascFwdN[t] = 0;
  if (tr) fprintf(stderr, "ascfwd f%d rel=%d t%d stop(%s) at=(%d,%d)\n", h->frames, rel, t, why, x, y);
  return 0;
}
// C1/762E's mode table (`TAY / ASL / TAX / JSR ($79D3,X)`, 64 entries): battle_enemy_anim_script.md, "Source notes".
// Every mode but 12 (C1/767D, a bare RTS) stores its point into $A2B0/$A2B2; mode 16 (C1/76D8) puts the X sum / 3 in
// both (a ROM quirk, kept). A combatant that is not there (a role of FF) returns 0 and the caller leaves the op inert.
// The role byte k of the action, `$A014 + k` (C1 handlers: `LDA $A014,X`; the list walks C1/4D79 & co. `LDA $A018,X` up
// to a byte with bit 7). Roles 0-3 are the interpreter's own (ascRole); 4 on is the WRAM table CC/F156 built, which holds
// the WHOLE victim list -- ascRole keeps only its first four, so a fifth victim ($A01C, a five-enemy spell) was lost.
// -1 for a byte with bit 7.
static int battleAscRoleOf(const CtBattleHost* h, int k) {
  if (k < 4) return h->ascRole[k];
  if (k > 15) return -1;
  int v = h->mem[BR_ACTION_ROLES + k];
  return (v & 0x80) ? -1 : v;
}
static int battleAscCmbX(const CtBattleHost* h, int c) { return BT_LIVEX(h, c) & 0xFF; }   // $1D0C,c (the port's live foot)
static int battleAscCmbY(const CtBattleHost* h, int c) { return BT_LIVEY(h, c) & 0xFF; }   // $1D23,c
// C1/7639 `LDA $A014,Y / TAX / LDA $1D0C,X` tests nothing: a role nobody fills is FF, and the point is the byte at $1D0C +
// FF ($1E0B, $1E22), in the pages where the sound driver keeps its work. A script writes the point of every role it has a
// track for, so one with five effect objects aims the fifth there when the list holds four (tech AD, CD/E82B `76 08 00`).
static int battleAscEmptyRole(const CtBattleHost* h, int k) {   // $A014,k when it is no combatant, or -1
  int v = h->mem[BR_ACTION_ROLES + k];
  return v >= 11 ? v : -1;
}
static int battleAscResolvePt(const CtBattleHost* h, int self, int mode, int* gx, int* gy) {
  if (mode >= 0 && mode <= 8) {
    int c = battleAscRoleOf(h, mode);
    if (c < 0 || c >= 11) {
      const int v = battleAscEmptyRole(h, mode); if (v < 0) return 0;
      *gx = h->mem[BR_FOOT_X + v]; *gy = h->mem[BR_FOOT_Y + v]; return 1;
    }
    *gx = BT_LIVEX(h, c); *gy = BT_LIVEY(h, c); return 1;
  }
  if (mode == 0x12) { *gx = h->mem[BR_RESOLVED_POINT_X]; *gy = h->mem[BR_RESOLVED_POINT_Y]; return 1; }   // C1/767D RTS: the pair as it stands
  if (mode >= 0x13 && mode <= 0x15) {                   // C1/767E-76D7: (actor + role r) >> 1 per axis, r = 3 / 1 / 2
    int a = h->ascRole[0], b = h->ascRole[mode == 0x13 ? 3 : mode == 0x14 ? 1 : 2];
    if (a < 0 || a >= 11 || b < 0 || b >= 11) return 0;
    *gx = ((battleAscCmbX(h, a) + battleAscCmbX(h, b)) >> 1) & 0xFF;
    *gy = ((battleAscCmbY(h, a) + battleAscCmbY(h, b)) >> 1) & 0xFF;
    return 1;
  }
  if (mode == 0x40) {                                   // C1/7914: `LDY #0002 / STY $84 / LDA $A015 / TAX / JMP C1/7697` --
    int a = h->ascRole[1], b = h->ascRole[2];           //   the same halving as 13-15, between role 1 and role 2 ($A014 + 2)
    if (a < 0 || a >= 11 || b < 0 || b >= 11) return 0;
    *gx = ((battleAscCmbX(h, a) + battleAscCmbX(h, b)) >> 1) & 0xFF;
    *gy = ((battleAscCmbY(h, a) + battleAscCmbY(h, b)) >> 1) & 0xFF;
    return 1;
  }
  if (mode >= 0x41 && mode <= 0x47) {                   // C1/7920: between the actor ($A014) and effect object 0 ($A240 /
    long rl = 0; const uint8_t* rom = CtBattleRom(&rl); //   $A250, the low bytes): (wA * A + wB * obj0) >> 3 per axis, the
    int k = mode - 0x41, a = h->ascRole[0];             //   weights CC/FB7F[2k] / [2k+1] (C1/0089 x2, a 16-bit ADC, C1/011B)
    if (a < 0 || a >= 11 || !rom || (long)(ROM_LERP_WEIGHTS + 1) + 2 * k >= rl) return 0;
    int wa = CtRomByte(rom, 0x400000L, (long)(ROM_LERP_WEIGHTS + 2 * k)), wb = CtRomByte(rom, 0x400000L, (long)(ROM_LERP_WEIGHTS + 1 + 2 * k));
    *gx = ((battleAscCmbX(h, a) * wa + h->mem[BR_FX_OBJ_X] * wb) >> 3) & 0xFF;
    *gy = ((battleAscCmbY(h, a) * wa + h->mem[BR_FX_OBJ_Y] * wb) >> 3) & 0xFF;
    return 1;
  }
  if (mode == 0x16) {                                   // C1/76D8-774D: the three roles' X sum / 3, into both $A2B0 and $A2B2
    int sx = 0;
    for (int r = 0; r < 3; r++) { int c = h->ascRole[r]; if (c < 0 || c >= 11) return 0; sx += battleAscCmbX(h, c); }
    *gx = *gy = (sx / 3) & 0xFF;                        // C1/00D7 (16 / 8 -> $B5), twice on $80/$81
    return 1;
  }
  if (mode == 0x17) {                                   // C1/774E-77D0: 0x18 px ahead along the object's own heading
    if (self < 0 || self == 4 || (self > 4 && self < 8)) return 0;   // (a track 4-7 reads $A014,X = the list: not reached)
    if (self < 8) {
      int c = h->ascRole[self]; if (c < 0 || c >= 11) return 0;
      int hd = h->mem[BR_MOVER_HEADING + c];
      *gy = (battleAscCmbY(h, c) + battleTrigMul(hd, 0x18)) & 0xFF;                 // C1/775C-7781
      *gx = (battleAscCmbX(h, c) + battleTrigMul((hd + 0x40) & 0xFF, 0x18)) & 0xFF;  // C1/776A-778A
    } else {
      int y = self - 8, hd = h->mem[BR_FX_OBJ_HEADING + y];
      *gy = (h->mem[BR_FX_OBJ_Y + 2 * y] + battleTrigMul(hd, 0x18)) & 0xFF;              // C1/7795-77C1
      *gx = (h->mem[BR_FX_OBJ_X + 2 * y] + battleTrigMul((hd + 0x40) & 0xFF, 0x18)) & 0xFF;   // C1/77A5-77CA
    }
    return 1;
  }
  if (mode == 0x18) { *gx = 0x80; *gy = 0x80; return 1; }   // C1/77D1-77D9
  if (mode >= 9 && mode <= 0x11) {             // C1/764A: role (mode - 9)'s foot + the cursor offsets $9708/$9713 (CC/E3C7-E3CA
    int c = battleAscRoleOf(h, mode - 9);              //   for a PC, the E4/F604 record's bytes +1/+2 for an enemy: CtBattleCursorOfs)
    int ox, oy;
    if (c < 0 || c >= 11) {                            // an empty role: the same sum on the bytes past the tables
      if ((c = battleAscEmptyRole(h, mode - 9)) < 0) return 0;
      ox = h->mem[BR_CURSOR_OFFSET_X + c]; oy = h->mem[BR_CURSOR_OFFSET_Y + c];
    } else if (!CtBattleCursorOfs(h, c, &ox, &oy)) return 0;
    *gx = (BT_LIVEX(h, c) + ox) & 0xFF;         // C1/7653-765A `CLC / LDA $1D0C,X / ADC $9708,X` (8-bit, no clamp)
    int o8 = oy & 0xFF, sum = (BT_LIVEY(h, c) & 0xFF) + o8;
    if (o8 & 0x80) *gy = (sum >= 0x100) ? (sum & 0xFF) : 0;   // C1/7660-766C: a negative offset with no carry floors at 0
    else           *gy = (sum >= 0x100) ? 0xFF : sum;         // C1/766E-7677: a positive one with a carry caps at FF
    return 1;
  }
  if ((mode >= 0x24 && mode <= 0x29) || (mode >= 0x32 && mode <= 0x3F)) {
    // C1/780B: the point between A and $A017 (the primary target, role 3): (wA * A + wB * B) >> 3 per axis, the weights
    // CC/FB7F[2k] / [2k+1] (C1/0089 x2, a 16-bit add, C1/011B = 3 LSR). 24-29: A = the actor $A014, k = mode - 24 (7/1,
    // 6/2, 5/3, 3/5, 2/6, 1/7); 32-38: A = $A015 (role 1), k = mode - 32 (C1/7820); 39-3F: A = the actor, k = mode - 39, and
    // both points take their cursor offsets first (C1/7847-786C / C1/7888-78AD, mode 09's rule: C1/764A).
    int a = h->ascRole[(mode >= 0x32 && mode < 0x39) ? 1 : 0], b = h->ascRole[3];
    int k = (mode >= 0x39) ? mode - 0x39 : (mode >= 0x32) ? mode - 0x32 : mode - 0x24;
    long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
    if (a < 0 || a >= 11 || b < 0 || b >= 11 || !rom || (long)(ROM_LERP_WEIGHTS + 1) + 2 * k >= rl) return 0;
    int wa = CtRomByte(rom, 0x400000L, (long)(ROM_LERP_WEIGHTS + 2 * k)), wb = CtRomByte(rom, 0x400000L, (long)(0x0CFB80 + 2 * k));
    int axp = battleAscCmbX(h, a), ayp = battleAscCmbY(h, a), bxp = battleAscCmbX(h, b), byp = battleAscCmbY(h, b);
    if (mode >= 0x39) {
      int pt[2][2] = { { a, 0 }, { b, 0 } };
      for (int i = 0; i < 2; i++) {
        int c = pt[i][0], ox, oy; if (!CtBattleCursorOfs(h, c, &ox, &oy)) return 0;
        int x = (battleAscCmbX(h, c) + ox) & 0xFF, o8 = oy & 0xFF, sum = battleAscCmbY(h, c) + o8, y;
        if (o8 & 0x80) y = (sum >= 0x100) ? (sum & 0xFF) : 0; else y = (sum >= 0x100) ? 0xFF : sum;
        if (i == 0) { axp = x; ayp = y; } else { bxp = x; byp = y; }
      }
    }
    *gx = ((axp * wa + bxp * wb) >> 3) & 0xFF;          // C1/7878-78D0
    *gy = ((ayp * wa + byp * wb) >> 3) & 0xFF;          // C1/78D3-78FD
    return 1;
  }
  if (mode >= 0x1C && mode <= 0x23) {          // C1/77EC: effect object k = mode - 1C, whichever track asks:
    int k = mode - 0x1C;                       //   `TYA / SBC #1C / ASL / TAX / REP #21 / LDA $A260,X / ADC $A240,X /
    const uint8_t* m = h->mem;                 //   STA $A2B0` and the same for $A270 + $A250 -> $A2B2 -- the object's
    *gx = (m[BR_FX_OBJ_FRAME_DX + 2 * k] + m[BR_FX_OBJ_X + 2 * k]) & 0xFF;   // position plus its record's offsets. Object k is track
    *gy = (m[BR_FX_OBJ_FRAME_DY + 2 * k] + m[BR_FX_OBJ_Y + 2 * k]) & 0xFF;   // 8 + k (C1/4C14-4C9A: `$A2B6 := k` before track 8 + k
    return 1;                                  //   runs), and the consumers read the two bytes 8-bit (C1/50CD / 50D3).
  }                                            //   (Yakra's needles slide to their siblings: tech 0E, CD/9D54 `12 1E`.)
  if (mode >= 0x19 && mode <= 0x1B) {
    *gx = h->ascHomeX[mode - 0x19]; *gy = h->ascHomeY[mode - 0x19]; return 1;
  }
  if (mode >= 0x2A && mode <= 0x31) {
    int k = (mode - 0x2A) * 2;
    *gx = h->mem[BR_ASC_STORE + k]; *gy = h->mem[BR_ASC_STORE + k + 1]; return 1;
  }
  return 0;
}
// C1/762E itself: the point, and the ROM's own copy of it in $A2B0/$A2B2 (every mode's store; mode 12 re-reads them).
static int battleAscResolve(CtBattleHost* h, int self, int mode, int* gx, int* gy) {
  if (!battleAscResolvePt(h, self, mode, gx, gy)) return 0;
  h->mem[BR_RESOLVED_POINT_X] = (uint8_t)*gx; h->mem[BR_RESOLVED_POINT_Y] = (uint8_t)*gy;
  return 1;
}
// $96DB,X := facing, for the track's combatant. An enemy's byte is the $96DE model (enFacing -- the mover aims
// and these script ops are its only writers: C1:37F2/3B1D/600C/6B25), which the pose engine reads for the
// window column; a PC's byte is $96DB+seat (pcFacing). A scratch/effect object keeps its own ($A230,X) and is
// not a sprite here.
static void battleAscSetFacing(CtBattleHost* h, int cmb, int facing) {
  if (cmb < 0 || cmb >= 11) return;
  if (getenv("CT_BATTLE_ASCTRACE") && (facing & 3) != ((cmb < 3) ? BT_PCFACING(h, cmb) : BT_ENFACING(h, cmb - 3)) % 4)
    fprintf(stderr, "ascface f%d cmb%d %d -> %d\n", h->frames, cmb,
            ((cmb < 3) ? BT_PCFACING(h, cmb) : BT_ENFACING(h, cmb - 3)) & 3, facing & 3);
  if (cmb < 3) BT_PCFACING(h, cmb) = facing & 3;
  else         BT_ENFACING(h, cmb - 3) = facing & 3;
}
static int battleAscGetFacing(const CtBattleHost* h, int cmb) {
  if (cmb < 0 || cmb >= 11) return 0;
  return (cmb < 3) ? (BT_PCFACING(h, cmb) & 3) : (BT_ENFACING(h, cmb - 3) & 3);
}
// C1/75CC, the facing modes of anim-script op 72 (table C1/79A1) on the place (sx, sy): modes 00-18 write the latch $A2B4
// (C1/75D7 a role's own facing, 75E3 the bearing to a role, 760A a literal, 7612 the bearing to (80,70)); modes 19-23
// (C1/7639, C1/764A) compute a point and leave it. Returns the latch the op then stores (C1/6006 `LDA $A2B4`), or -1 for a
// mode outside the table or one whose role is not a combatant.
static int battleAscFaceMode(CtBattleHost* h, int mode, int sx, int sy) {
  int fac = -1;
  if (mode <= 0x09) { int o = battleAscRoleOf(h, mode); if (o < 0 || o >= 11) return -1; fac = battleAscGetFacing(h, o); }
  else if (mode <= 0x13) { int o = battleAscRoleOf(h, mode - 0x0A); if (o < 0 || o >= 11) return -1;
                           fac = ctBattleFaceTab[battleAtan2(sx, sy, BT_LIVEX(h, o), BT_LIVEY(h, o)) & 0xFF]; }
  else if (mode <= 0x17) fac = mode - 0x14;
  else if (mode == 0x18) fac = ctBattleFaceTab[battleAtan2(sx, sy, 0x80, 0x70) & 0xFF];
  else if (mode > 0x23) return -1;
  if (fac >= 0) h->mem[BR_ASC_FACING_LATCH] = (uint8_t)fac;
  return h->mem[BR_ASC_FACING_LATCH];
}
// C1/6549, ops 9C / 9D: the slide of 98 / 99 (handlers C1/6299 / C1/672E, the op read back from $9895) toward the
// quarter point -- the goal replaced by the position moved |d| >> 2 toward it per axis -- with the count * 4 ($ABFE,Y;
// the effect object's $AC09), so the object bounces four times. battle_asc_ops_orbit_shake_offsets.md.
static void battleAscQuarterGoal(int lx, int ly, int* gx, int* gy) {
  int x3 = lx & 0xFF, y3 = ly & 0xFF, x5 = *gx & 0xFF, y5 = *gy & 0xFF;
  int negx = x5 < x3, negy = y5 < y3;                                        // C1/654D-656D (the borrows -> $82 / $83)
  int ax = negx ? (x3 - x5) : (x5 - x3), ay = negy ? (y3 - y5) : (y5 - y3);  // C1/656F-6583 ($DE / $E0, 8-bit)
  ax >>= 2; ay >>= 2;                                                        // C1/6585-658F
  *gx = (negx ? x3 - ax : x3 + ax) & 0xFF;                                   // C1/6591-65A3
  *gy = (negy ? y3 - ay : y3 + ay) & 0xFF;                                   // C1/65A5-65B7
}
// Arm the linear slide every move op shares (C1/6299 -> CF/F113): count = dominantDist/speed, per-axis step =
// speed*delta/dominant, through an 8.8 accumulator seeded 0x80. Every arm restarts the rate countdown at 1 (`STA
// $A2EB,Y` C1/6A04; effect object `$A2F6,Y` C1/6AB5 / C1/6C73), and a combatant's arm turns it to face its way:
// `$96DB,Y = C0/F700[$DB]` (C1/51A6 ops 11/12, C1/6380 98/99/9A/9B). sequence_table.md.
static void battleAscSlideArm(CtBattleHost* h, int t, int gx, int gy) {
  int lx, ly; battleAscGetPos(h, t, &lx, &ly);
  h->ascMvN[t] = battleSlideArmSteps(lx, ly, gx, gy, h->ascSpeed[t], &h->ascStepX[t], &h->ascStepY[t]);
  h->ascMvDone[t] = 0;                                 // $A19D / $A1E0 := 0 (C1/63A1 / C1/64E8)
  h->ascAccX[t] = 0; h->ascAccY[t] = 0;                // C1/63C9 `STA $A8D4,Y / STA $A8FA,Y` (A = 0)
  h->ascBaseX[t] = lx & 0xFF; h->ascBaseY[t] = ly & 0xFF;   // $A35D/$A370 := the foot at the arm (C1/62CF-62D7)
  h->ascDiv[t] = 1;                                  // the arm's own `LDA #01 / STA $A2EB,Y`
  int c = h->ascRole[t];
  if (t < 8 && c >= 0 && c < 11)
    battleAscSetFacing(h, c, ctBattleFaceTab[battleAtan2(lx, ly, gx, gy) & 0xFF]);
  if (t >= 8) {                                      // an effect object: C1/50BF-50CA (11/12) / C1/64C6-64D0 (98/99)
    int db = battleAtan2(lx, ly, gx, gy) & 0xFF;     //   `$A355,Y = $DB`, `$A230,Y = C0:F700[$DB]` -- the facing its
    h->mem[BR_FX_OBJ_HEADING + (t - 8)] = (uint8_t)db;          //   animation groups are read by (CC/F2A9)
    h->mem[BR_FX_OBJ_FACING + (t - 8)] = ctBattleFaceTab[db];
  }
}
// ---- The hop of a mode-1 slide (ops 98/99/9A/9B) ----
// Ops 11/12 arm mover mode 0 (C1/51C7, CF/F03E: position only); C1/6299's arm sets mode 1 (C1/639D) and the hop
// (C1/635F-63D5: $AA04 = the `mm` byte, velocity $A920, decrement $A9B8, height $A96C/$A96E), stepped by the service
// (CF/F0B3-F18E) into the draw offset $A4AF. An effect object hops too (arm C1/63FC, tick CF/F503), its height
// written into its point $A250 (CF/F5B1-F60B). battle_tech_cyclone_choreography.md, "Source notes".
static void battleAscHopArm(CtBattleHost* h, int t, int lx, int ly, int gx, int gy, int mm, int down) {
  int c = h->ascRole[t];
  h->ascHopOn[t] = 0;
  if (t == 4 || (t < 8 && (c < 0 || c >= 11))) return;         // every-victim (C1/63F9: no arm at all)
  int dx = abs(gx - lx), dy = abs(gy - ly);
  int half = ((dx >= dy) ? dx : dy) >> 1;                       // C1/65FA-6606 / C1/6626-662E
  int b1 = (mm == 2) ? 0x7FFF : 0xFFFF;                         // C1/636B-6377
  h->ascHopOn[t] = 1; h->ascHopMm[t] = mm & 0xFF; h->ascHopDown[t] = down;
  h->ascHopDec[t] = half ? (b1 / half) : 0xFFFF;                // C1/00D7: $4204/$4206 (x/0 reads FFFF)
  h->ascHopVel[t] = b1; h->ascHopInit[t] = b1; h->ascHopH[t] = 0; h->ascHopFall[t] = 0;
}
static void battleAscHopAdvance(CtBattleHost* h, int t) {        // the `speed` sub-ticks: CF/F0B3-F126 | CF/F531-F5A3
  for (int k = 0; k < (h->ascSpeed[t] > 0 ? h->ascSpeed[t] : 1); k++) {   // CF/F0B5 `$CC = $A324` | CF/F531 `$A32F`
    if (!h->ascHopFall[t]) {
      int v = h->ascHopVel[t] - h->ascHopDec[t];                // CF/F0C6-F0DD
      if (v < 0) { h->ascHopVel[t] = 0; h->ascHopFall[t] = 1; } else h->ascHopVel[t] = v;
    } else {
      int v = h->ascHopVel[t] + h->ascHopDec[t];                // CF/F0DF-F0F5
      if (v > 0xFFFF) { h->ascHopVel[t] = h->ascHopInit[t]; h->ascHopFall[t] = 0; } else h->ascHopVel[t] = v;
    }
    if (!h->ascHopFall[t]) h->ascHopH[t] += (uint32_t)h->ascHopVel[t];   // CF/F0FD
    else                   h->ascHopH[t] -= (uint32_t)h->ascHopVel[t];   // CF/F112
  }
}
static void battleAscHopTick(CtBattleHost* h, int t, int last) {
  int c = h->ascRole[t];
  if (!h->ascHopOn[t] || c < 0 || c >= 11) return;
  battleAscHopAdvance(h, t);
  int px = (int)((h->ascHopH[t] >> 16) & 0xFF);                 // CF/F129 `LDA $A96E / STA $04`
  int off = h->ascHopMm[t] ? px : px * 2;                       // CF/F14E / F15D
  int was = h->ascHopY[c];
  h->ascHopY[c] = (int)(int8_t)(uint8_t)((h->ascHopDown[t] ? off : -off) & 0xFF);
  if (last) { h->ascHopY[c] = 0; h->ascHopOn[t] = 0; }         // CF/F186 DEC $ABFE -> 0: STZ $A4AF
  h->mem[BR_DRAW_OFFSET_Y + c] = (uint8_t)h->ascHopY[c];                 // CF/F158-F18B write the WRAM byte the readers use
  if (h->ascHopY[c] != was && getenv("CT_BATTLE_ASCTRACE"))     // comparable with --monitor 7EA4AF:11 --diff
    fprintf(stderr, "aschop f%d cmb%d A4AF=%02X\n", h->frames, c, h->ascHopY[c] & 0xFF);
}
// One slide step (CF/F04E-F079 / CF/F09B-F146: acc += step, live = base + acc-hi).
static void battleAscSlideStep(CtBattleHost* h, int t) {
  h->ascAccX[t] = (h->ascAccX[t] + h->ascStepX[t]) & 0xFFFF; h->ascAccY[t] = (h->ascAccY[t] + h->ascStepY[t]) & 0xFFFF;
  int y = h->ascBaseY[t] + (h->ascAccY[t] >> 8);
  if (t >= 8 && h->ascHopOn[t]) {                               // an effect object's hop (CF/F531-F60B)
    battleAscHopAdvance(h, t);
    int px = (int)((h->ascHopH[t] >> 16) & 0xFF);               // CF/F5A5 `LDA $A99A,Y / STA $04`
    int off = h->ascHopMm[t] ? px : px * 2;                     // CF/F5C4 / F5EA `LDA $AA1A,Y / BEQ` (twice when 0)
    y += h->ascHopDown[t] ? off : -off;                         // CF/F5BF `LDA $AA35,X / BNE` (+ when set)
  }
  battleAscSetPos(h, t, h->ascBaseX[t] + (h->ascAccX[t] >> 8), y);   // CF/F068 | CF/F5B1-F60B (8-bit)
  h->ascMvN[t]--;
  if (t < 8) battleAscHopTick(h, t, h->ascMvN[t] <= 0);
}
// ---- Pose engine (C1/423A + C1/424C; disasm/notes/battle_enemy_anim_script.md) ----
// The playAnim opcodes only arm per-combatant state. C1/423A counts every entry's dwell $A12F down; C1/424C advances
// one combatant a call (round-robin cursor $A21F, mode $A124, cursor $A13A, hold $A150) and publishes through C1/1C4A
// unless `$A028` or `$A012` is set. `$A012` is a countdown (2 on every publish, C1/430C), so at most one pose is
// published every other frame. A `03 aa` park re-visits until `$A124` reads 0 (C1/4D6F, C1/4E41).
static int battleAscAnimEntry(int id, int anim, int facing, int cursor, int* pose, int* dwell) {
  if (id < 0) {                                                 // id < 0 = a PC seat: charId = -1 - id.
    int ch = -1 - id;                                           //   Same anim*4 law, the PC pose tables
    int pw = CtBattlePcWinPose(ch, anim * 4, cursor, facing);   //   (anim_window_offset.md 2.4: the PC
    int dw = CtBattlePcWinDwell(ch, anim * 4, cursor);          //   window names are anim*4).
    if (dw < 0) return 0;
    *pose = (pw < 0) ? 0xFF : pw; *dwell = dw;
    return 1;
  }
  CtEnemyPoseStage st;
  if (!CtBattleEnemyPoseStage(id, &st)) return 0;
  if (anim < 0 || cursor < 0 || facing < 0 || facing > 3) return 0;
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return 0;
  uint32_t a = ROM_BANK_E4 | ((uint32_t)st.ptrA & 0xFFFF);        // ptrA/ptrB live in bank E4
  uint32_t b = 0x240000u | ((uint32_t)st.ptrB & 0xFFFF);
  uint32_t oa = (uint32_t)(anim * 4 + facing * st.stride + cursor);   // C1/42F6: the facing term is on ptrA
  uint32_t ob = (uint32_t)(anim * 4 + cursor);                        // C1/42C9: ptrB has no facing term
  if ((long)(a + oa) >= rl || (long)(b + ob) >= rl) return 0;
  *pose = CtRomByte(rom, 0x400000L, (long)(a + oa)); *dwell = CtRomByte(rom, 0x400000L, (long)(b + ob));
  return 1;
}
// The arm shared by every playAnim op (C1/4D08 body tail, C1/4D5C-4D6C).
static void battleAscPoseArm(CtBattleHost* h, int cmb, int anim, int mode) {
  // A PC combatant is armed here too: the engine services one combatant per pass, so the victim's `06 03` (on the
  // track bound to role 3) takes a publish slot from the attacker and shifts its animation. The published index is
  // also what battleStanceRender draws for any seat while the interpreter is armed (a PC physical, which arms none,
  // keeps battleSkeleton / battlePcAtkTick).
  if (cmb < 0 || cmb >= 11) return;
  h->ascPmAnim[cmb] = anim; h->ascPmMode[cmb] = mode;
  h->ascPmDwell[cmb] = 0; h->ascPmCur[cmb] = 0xFF;              // $A12F = 0, $A13A = $A214 = 0xFF
  if (getenv("CT_BATTLE_ASCTRACE"))
    fprintf(stderr, "ascposearm f%d cmb%d anim=%02X mode=%d\n", h->frames, cmb, anim, mode);
}
// $A012's two steps down (below). Both are the NMI's and the compose's, every frame, not the interpreter's: while no script
// runs (battleUploadService calls this with the interpreter off) a publish made on the action's last frame still ships.
// MEASURED, the rule's cartridge, playthrough leg 92 (the Flea's Magic): the Flea's pose 04 is published on the frame the
// action's last track ends; its tiles (VRAM words $0840-$09DF) are in two frames later and on every picture after it.
void battleAscPmBlockService(CtBattleHost* h) {
  const uint8_t* s = h->mem;
  if (h->ascPmBlock == 1) {
    h->ascPmBlock = 0;
    // CF/E48D-E50C: `STZ $A012`, then the combatant `$9679` names (the last C1/42A8 or walk store) unless its published type
    // is 3 -- its two runs from the $A654 / $A680 / $A6AC tables into VRAM.
    int uc = s[BR_POSE_ARG_COMBATANT];
    if (g_ctBattleObjUploadHook && uc < 11 && s[BR_CELL_LAYOUT + uc] < 3) g_ctBattleObjUploadHook(s, -1, uc);
  }
  else if (!h->composeHeld && s[BR_ACTION_ACTIVE] && h->ascPmBlock == 2) h->ascPmBlock = 1;
}
// One frame of C1/423A + C1/424C.
static void battleAscPoseTick(CtBattleHost* h) {
  const uint8_t* s = h->mem;
  // $A012's two steps down, once a frame each: CF/E481-E48D (the NMI's tail, 1 -> 0, no gate) and CF/E764-E775 (the
  // compose, 2 -> 1 only with `$A028` clear and `$A013` set). battle_enemy_anim_script.md.
  battleAscPmBlockService(h);
  for (int c = 0; c < 11; c++) if (h->ascPmDwell[c] > 0) h->ascPmDwell[c]--;   // C1/423C
  int x = h->ascPmRR % 11, found = -1;
  for (int n = 0; n < 11; n++) {                                                // C1/4250 scan
    if (h->ascPmMode[x] != 0 && h->ascPmDwell[x] == 0) { found = x; break; }
    x = (x + 1) % 11;
  }
  if (found < 0) return;
  if (s[BR_COMPOSE_HELD]) return;                                                        // C1/4269: $A028 gate (program op DE)
  if (h->ascPmBlock) return;                                                    // C1/426E: $A012 gate
  h->ascPmRR = (found + 1) % 11;                                                // C1/427E
  int cmb = found;
  h->mem[BR_POSE_ARG_COMBATANT] = (uint8_t)cmb;                                                // C1/42A6 LDA $80 / C1/42A8 STA $9679
  int id, facing;
  if (cmb < 3) {                                                                // a PC seat
    int ch = s[BR_PARTY_CHAR_ID + cmb];
    if (ch & 0x80) { h->ascPmMode[cmb] = 0; return; }                           // empty party slot
    id = -1 - ch; facing = BT_PCFACING(h, cmb) & 3;
  } else {
    // The pose tables are the combatant's own, laid at the staging (C1/4283-42C9: $96DB/$A214, $966E, $A2C8, the pointer
    // pair $A1FE,Y); nothing here reads the alive list $AF02 or the staged list $AF0D. So the tables are named by the id
    // the staging wrote into the slot's stat block (block+0, FD/B438), and only a slot no enemy was staged into stops
    // (its record `$29BF + 12k` +6, the renderer's own test). battle_enemy_anim_script.md.
    if (s[BR_ENEMY_STAGE_REC + (cmb - 3) * 12 + 6] != 0) { h->ascPmMode[cmb] = 0; return; }   // no enemy staged in the slot
    id = s[BR_ENEMY_BLOCK + (cmb - 3) * 0x80];
    facing = BT_ENFACING(h, cmb - 3) & 3;
  }
  h->ascPmCur[cmb] = (h->ascPmCur[cmb] + 1) & 0xFF;                             // C1/42B0
  if (h->ascPmHold[cmb] != 0) {                                                 // C1/42B8: the hold ops
    h->ascPmCur[cmb] = (h->ascPmHold[cmb] - 1) & 0xFF;
    h->ascPmMode[cmb] = 0;
  }
  for (int guard = 0; guard < 32; guard++) {                                    // C1/42C4
    int pose = 0, dwell = 0;
    if (!battleAscAnimEntry(id, h->ascPmAnim[cmb], facing, h->ascPmCur[cmb], &pose, &dwell)) {
      h->ascPmMode[cmb] = 0; return;                                            // unreadable -> stop, no guess
    }
    if (dwell == 0) {                                                           // C1/42D4: the terminator
      if (h->ascPmMode[cmb] == 2) { h->ascPmCur[cmb] = 0; continue; }           //   loop: wrap and retry
      h->ascPmMode[cmb] = 0; return;                                            //   one-shot: done
    }
    h->ascPmDwell[cmb] = dwell;                                                 // C1/42EE
    h->ascPmPose[cmb] = pose;                                                   // C1/4304 -> $967B
    if (cmb >= 0 && cmb < 3) gPcTileHeld[cmb] = -1;                             // (its own upload: CF/E481 on `$A012`)
    // C1/4307 JSR C1/1C4A with $9679 = cmb (C1/42A8): unless the published type $967C,X is 3, C1/1C5A STZ $9922,X and
    // C1/1C66 STA $9907,X -- the one displayed byte the idle walks publish into too, for an enemy as for a PC. So the
    // last pose an action published stays on screen after its script ends, until an idle walk replaces it.
    // The gather is the whole of it: the cells into the mirror and the cell offsets `$9F47` (C1/1F5F-1F73) as well -- the
    // action's poses move the cells the compose lays (battle_oam_build.md sec. 5, item 3).
    CtBattleCellGather(h->mem, cmb, pose, 1);
    h->ascPmBlock = 2;                                                          // C1/430C `LDA #02 / STA $A012`
    if (getenv("CT_BATTLE_ASCTRACE"))
      fprintf(stderr, "ascpose f%d cmb%d anim=%02X cur=%d pose=%02X dwell=%d\n",
              h->frames, cmb, h->ascPmAnim[cmb], h->ascPmCur[cmb], pose, dwell);
    return;
  }
}
// Load the dispatched script for the current action window: the C1/4541 header read + the C1/4562 MSB-first mask walk
// + the CC/F156 role/home filler.
// CC/F186-F1C9, the victims' roles from the dispatch's two masks: $A017 = the index of $AE95's first set bit, then
// every set bit of $AE99 at $A018,Y (the list the track-4 ops walk), each FF-closed; $AC5C/$AC5D.. the same.
// battle_guardian_revive.md sec. 2.
void battleRoleVictims(uint8_t* s) {
  int w = s[BR_PRIMARY_TARGET_MASK] | (s[BR_PRIMARY_TARGET_MASK + 1] << 8), x = 0;
  if (w) while (!(w & 0x8000)) { w = (w << 1) & 0xFFFF; x++; }      // CF18A-CF196
  s[BR_ACTION_ROLES + 3] = s[BR_CLOSE_VICTIMS] = (uint8_t)x; s[BR_ACTION_ROLES + 4] = s[BR_CLOSE_VICTIMS + 1] = 0xFF;  // CF198-CF1A7
  int m = s[BR_OTHER_TARGETS_MASK] | (s[BR_OTHER_TARGETS_MASK + 1] << 8), y = 0;                       // CF1AD-CF1C7
  if (m) for (x = 0; x < 0x0B; x++, m = (m << 1) & 0xFFFF)
    if (m & 0x8000) { s[BR_ACTION_ROLES + 4 + y] = s[BR_CLOSE_VICTIMS + 1 + y] = (uint8_t)x; s[BR_ACTION_ROLES + 5 + y] = s[BR_CLOSE_VICTIMS + 2 + y] = 0xFF; y++; }
}
void battleAscArm(CtBattleHost* h, int sel, int isTech, int isPcSide) {
  long romLen = 0; const uint8_t* rom = CtBattleRom(&romLen);
  h->ascOn = 0; h->ascSel = sel; h->ascStall = 0; h->ascGateSaid = 0;
  memset(h->ascLive, 0, sizeof h->ascLive);
  memset(h->mem + BR_ASC_STORE, 0, 0x40);                      // the $5D80 file: zeroed at the arm as the host copy was
                                                          //   (CC/F06B's open wipe, CtBattlePcLadderWipe, already did)
  for (int t = 0; t < 16; t++) {
    h->ascRole[t] = -1; h->ascIp[t] = 0; h->ascRet[t] = 0; h->ascPause[t] = 0;
    h->ascSpeed[t] = 1; h->ascMvN[t] = 0; h->ascStepX[t] = 0; h->ascStepY[t] = 0;
    h->ascRate[t] = 1; h->ascDiv[t] = 1;             // no speed op yet -> CC/F5BC's neutral divider
    h->ascAccX[t] = 0x80; h->ascAccY[t] = 0x80; h->ascScrX[t] = 0; h->ascScrY[t] = 0; h->ascHead[t] = 0;
    h->ascFwdN[t] = 0; h->ascFwdAcc[t] = 0; h->ascFwdDone[t] = 0; h->ascFwdOp[t] = 0; h->ascFwdX[t] = 0; h->ascFwdY[t] = 0;
    h->ascHopOn[t] = 0; h->ascMv90[t] = -1; h->ascWalkOn[t] = 0; h->ascMvOn[t] = 0; h->ascParkLen[t] = 0;
    h->ascMvDone[t] = 0; h->ascMvTicked[t] = 0; h->ascFwdOn[t] = 0;
  }
  for (int k = 0; k < 3; k++) { h->ascHomeX[k] = 0; h->ascHomeY[k] = 0; }
  for (int c = 0; c < 11; c++) h->ascFootWas[c] = -1;
  for (int c = 0; c < 11; c++) {                                    // the pose engine starts idle; -1 pose
    h->ascPmMode[c] = 0; h->ascPmDwell[c] = 0; h->ascPmCur[c] = 0xFF;
    h->ascPmHold[c] = 0; h->ascPmLatch[c] = 0; h->ascPmAnim[c] = 0; h->ascPmPose[c] = -1;
  }
  h->ascPmRR = 0; h->ascPmBlock = 0;
  if (!rom || !h->mvInited) return;
  // `kind` on the PC side: 0 = physical (CD/5EC6), 1 = tech (CD/5EF0), 2 = item (CD/63F0). All three
  // resolve into bank CE and are loaded by the same three instructions (C1/442C / C1/4617 / C1/47C6,
  // each followed by `LDA $CE0000,X`), so the only thing that changes is the table base.
  long pte = (isPcSide ? (isTech == 2 ? ROM_PC_ITM_ANIM_TBL
                        : isTech == 1 ? ROM_PC_TEC_ANIM_TBL : ROM_PC_ATK_ANIM_TBL)
                       : (isTech ? ROM_TEC_ANIM_TBL    : ROM_ATK_ANIM_TBL)) + (long)(sel & 0xFF) * 2;
  if (pte + 1 >= romLen) return;
  long hdr = (isPcSide ? ROM_PC_ANIM_BANK : ROM_BANK_CD) | (long)(CtRomByte(rom, 0x400000L, (long)(pte)) | (CtRomByte(rom, 0x400000L, (long)(pte + 1)) << 8));
  if (hdr + 4 >= romLen) return;
  int m1 = (CtRomByte(rom, 0x400000L, (long)(hdr)) << 8) | CtRomByte(rom, 0x400000L, (long)(hdr + 1));                          // word 1 = the $A0B3==0 dispatch mask
  int m2 = (CtRomByte(rom, 0x400000L, (long)(hdr + 2)) << 8) | CtRomByte(rom, 0x400000L, (long)(hdr + 3));
  int a0b3 = h->mem[BR_SCRIPT_MASK_WORD2];
  int useMask = (a0b3 == 0) ? m1 : m2;
  int pc1 = 0; for (int b = 0; b < 16; b++) if (m1 & (1 << b)) pc1++;
  long tp = hdr + 4 + ((a0b3 == 0) ? 0 : (long)pc1 * 2);            // word-2's pointers follow word-1's
  // Roles ($A014, CC/F156): 0 = the actor, 3 = the primary victim, 4.. = the rest of the target list, 1/2 = the
  // co-actors $AE97/$AE98. A negative one on a party actor becomes the other two seats (CC/F16C, CC:FBC8 = 01 02 |
  // 02 00 | 00 01); on an enemy it stays FF = unbound. battle_ai_interp.md.
  h->ascRole[0] = h->actAttacker;
  for (int k = 1; k <= 2; k++) {
    int v = h->mem[BR_COACTOR_SEAT - 1 + k];                                     // $AE97 / $AE98
    if ((v & 0x80) && h->actAttacker >= 0 && h->actAttacker < 3)
      v = CtRomByte(rom, 0x400000L, (long)(ROM_ROLE_COACTOR_TBL + h->actAttacker * 2 + (k - 1))); // CF173 / CF17F
    h->ascRole[k] = (v & 0x80 || v >= 11) ? -1 : v;
  }
  // Role 3 is $A017 = the top bit of $AE95 (CF/F18A-F198), which C1/AD09 made from $AECC[0] -- the first of the
  // dispatch's victim list, not the cursor's target (battle_target_select_pc_side.md sec. 5.7). The rest is the ROM's
  // own table (CC/F156-F1C9): $A018.. the other targets, FF-closed (the track-4 ops' list), and $AC5C for the close.
  { uint8_t* s = h->mem;
    for (int i = 0; i < 11; i++) s[BR_ACTION_ROLES + i] = 0xFF;
    s[BR_ACTION_ROLES] = (uint8_t)(h->actAttacker & 0xFF);
    for (int j = 1; j <= 2; j++) { int v = s[BR_COACTOR_SEAT - 1 + j];
      if ((v & 0x80) && h->actAttacker >= 0 && h->actAttacker < 3) v = CtRomByte(rom, 0x400000L, (long)(ROM_ROLE_COACTOR_TBL + h->actAttacker * 2 + (j - 1)));
      s[BR_ACTION_ROLES + j] = (uint8_t)v; }
    // $A017 and $A018.. from the dispatch's masks $AE95 / $AE99 (CC/F186-F1C9), not from the port's target list.
    battleRoleVictims(s);
    h->ascRole[3] = (s[BR_ACTION_ROLES + 3] < 11) ? s[BR_ACTION_ROLES + 3] : -1;
    for (int i = 0; i < 4; i++) h->ascRole[4 + i] = (s[BR_ACTION_ROLES + 4 + i] < 11) ? s[BR_ACTION_ROLES + 4 + i] : -1; }
  for (int k = 0; k < 3; k++) {                                     // $99AF/$99B2 = role k's dispatch pos
    int c = h->ascRole[k];
    if (c >= 0 && c < 11) { h->ascHomeX[k] = BT_LIVEX(h, c); h->ascHomeY[k] = BT_LIVEY(h, c); }
  }
  int loaded = 0;
  for (int b = 15; b >= 0; b--) {                                   // MSB-first: bit 15 -> track 0
    if (!(useMask & (1 << b))) continue;
    int t = 15 - b;
    if (tp + 1 >= romLen) break;
    h->ascIp[t] = (uint32_t)(isPcSide ? ROM_PC_ANIM_BANK : 0x0D0000L) | (uint32_t)(CtRomByte(rom, 0x400000L, (long)(tp)) | (CtRomByte(rom, 0x400000L, (long)(tp + 1)) << 8));
    tp += 2;
    h->ascLive[t] = 1; loaded++;
  }
  if (a0b3) h->mem[BR_SCRIPT_MASK_WORD2] = 0;                                    // C1/4749-474E `LDA $A0B3 / BEQ / STZ $A0B3`, word 2 loaded
  h->ascOn = (loaded > 0);
  h->ascLoaded = h->ascOn;                                          // sticky for the action: its script owns op 0x50
  if (h->ascOn && getenv("CT_BATTLE_ASCTRACE"))
    fprintf(stderr, "asc arm f%d sel=%02X mask=%04X tracks=%d actor=%d victim=%d home=(%d,%d) roles=%d,%d,%d,%d,%d AE91=%02X %02X %02X %02X %02X %02X %02X %02X\n",
            h->frames, sel, useMask, loaded, h->actAttacker, h->actTarget, h->ascHomeX[0], h->ascHomeY[0],
            h->ascRole[0], h->ascRole[1], h->ascRole[2], h->ascRole[3], h->ascRole[4],
            h->mem[BR_ACTION_ACTOR], h->mem[BR_ACTION_KIND], h->mem[BR_ACTION_ID], h->mem[BR_ACTION_HDR_FLAGS], h->mem[BR_PRIMARY_TARGET_MASK], h->mem[BR_PRIMARY_TARGET_MASK + 1], h->mem[BR_COACTOR_SEAT], h->mem[BR_COACTOR_SEAT + 1]);
}
// One interpreter frame: every live track, in track order, runs opcodes until one costs the frame.
static unsigned rd16(const uint8_t* s, int a);
static void wr16(uint8_t* s, int a, unsigned v);

// The combatants an op on track t acts on. Every combatant-side handler opens with the same split (C1/5806, C1/6D14,
// C1/74B4 ...): `LDA $A010 / CMP #08 / BCS` (an effect object: not a combatant), `CMP #04 / BEQ` (every entry of the
// $A018 list up to a byte with bit 7), else `TAX / LDA $A014,X` -- the one combatant of that role.
static int battleAscCmbs(const CtBattleHost* h, int t, int* out);
// C1/561F with the track 4 (`CMP #04 / BEQ` -> C1/563B-564E): every combatant of the $A018 list, up to a byte with
// bit 7, takes the point (`STA $1D0C,X / STA $1D23,X`). Ops 19 / 1A / 1B all end there. The writes are the main
// loop's, so the compose's copy keeps each foot as it found it (gOamPosScript). playthrough_leg_ledger.md, leg 114.
static void battleAscTeleportList(CtBattleHost* h, int x, int y) {
  int cs[11], nc = battleAscCmbs(h, 4, cs);
  for (int i = 0; i < nc; i++) {
    battleAscFootMark(h, cs[i]);
    BT_LIVEX(h, cs[i]) = (uint8_t)x; BT_LIVEY(h, cs[i]) = (uint8_t)y;
    h->mem[BR_FOOT_X + cs[i]] = (uint8_t)x; h->mem[BR_FOOT_Y + cs[i]] = (uint8_t)y;
  }
}
static int battleAscCmbs(const CtBattleHost* h, int t, int* out) {
  int n = 0;
  if (t < 4 && t != 4) { int c = h->ascRole[t]; if (c >= 0 && c < 11) out[n++] = c; }
  if (t == 4) for (int i = 0; i < 11; i++) { int c = h->mem[BR_ACTION_ROLES + 4 + i]; if (c & 0x80) break; if (c < 11) out[n++] = c; }
  return n;
}
// Ops 10 / 11 / 12 on track 4 (C1/4FF7 `CMP #04` -> C1/5024-503F): C1/5135 arms the mover of every combatant of the
// $A018 list, each from its own foot and at its own speed, whatever its mover was doing; then C1/512C advances: no park, the
// next op runs while they go. The slides are the combatants', mode 0 of the service CF/EFAF (battleCmbMode4Frame), and
// outlive the track. battle_enemy_anim_script.md, "op 12 on track 4".
static void battleAscSlideArmList(CtBattleHost* h, int gx, int gy) {
  uint8_t* s = h->mem;
  int cs[11], nc = battleAscCmbs(h, 4, cs);
  for (int i = 0; i < nc; i++) {
    int c = cs[i], x2 = 2 * c, sx = 0, sy = 0;
    int lx = BT_LIVEX(h, c) & 0xFF, ly = BT_LIVEY(h, c) & 0xFF;
    s[BR_MOVER_BASE_X + c] = (uint8_t)lx; s[BR_MOVER_BASE_Y + c] = (uint8_t)ly;                   // C1/5137-5144
    s[BR_MOVER_STEPS_LEFT + c] = (uint8_t)battleSlideArmSteps(lx, ly, gx, gy, s[BR_MOVER_SPEED + c], &sx, &sy);   // C1/5151-51A3
    battleAscSetFacing(h, c, ctBattleFaceTab[battleAtan2(lx, ly, gx, gy) & 0xFF]);                // C1/51A8-51AF
    s[BR_MOVER_GOAL_X + c] = (uint8_t)gx; s[BR_MOVER_GOAL_Y + c] = (uint8_t)gy;                   // C1/51B2-51BB
    s[BR_MOVER_RATE_COUNT + c] = 1; s[BR_MOVER_DONE + c] = 0; s[BR_MOVER_MODE + c] = 0;           // C1/51BE-51C7
    wr16(s, BR_MOVER_STEP_X + x2, (unsigned)sx & 0xFFFF); wr16(s, BR_MOVER_STEP_Y + x2, (unsigned)sy & 0xFFFF);     // C1/51D2-51DB
    wr16(s, BR_MOVER_SLIDE_X + x2, 0); wr16(s, BR_MOVER_SLIDE_Y + x2, 0);                         // C1/51DE-51E2
    s[BR_MOVER_LIVE + c] = 1;                                                                     // C1/51E8-51EA
  }
}
// $A4A4 / $A4AF, the combatant's draw offsets (signed): CF/EAE3 and CF/EAF8 add them to the cells' $1D0C / $1D23 -- the
// cells only, never the ground shadow (CF/EA8A reads the bare foot). The renderer reads the X one from WRAM and the Y one
// through ascHopY, which every writer here keeps equal to the byte.
static void battleAscOffsetMirror(CtBattleHost* h, int c) { h->ascHopY[c] = (int)(int8_t)h->mem[BR_DRAW_OFFSET_Y + c]; }
// The orbit arm on a combatant (C1/6D25-6DB3, ops C0-C3 on tracks 0-4): the foot jumps to the centre ($1D0C/$1D23 := $A2B0 /
// $A2B2, kept as $AA74/$AA87), the angle starts at b -/+ the combatant's own speed $A324 (a bit 7 picks the sense), the
// radius is a & 7F, the count ($40 * c) / speed (C1/0089, C1/00D7: x/0 = FFFF), and the mover takes it in `mode` (3 = the
// orbit, 5 = the ellipse) -- the whole motion then lives in the draw offsets, the foot stays on the centre.
static void battleAscOrbitCmbArm(CtBattleHost* h, int c, int A, int* B, int C, int mode) {
  uint8_t* s = h->mem;
  if (*B == 0xFF) *B = s[BR_HEADING + c];                                       // C1/6D34-6D3D
  battleAscFootMark(h, c);                                                  // (THE ORBIT ARM'S FOOT: the main loop's store)
  s[BR_ORBIT_CENTRE_X + c] = s[BR_FOOT_X + c] = s[BR_RESOLVED_POINT_X]; s[BR_ORBIT_CENTRE_Y + c] = s[BR_FOOT_Y + c] = s[BR_RESOLVED_POINT_Y];   // C1/6D40-6D55
  BT_LIVEX(h, c) = s[BR_RESOLVED_POINT_X]; BT_LIVEY(h, c) = s[BR_RESOLVED_POINT_Y];
  int sp = s[BR_MOVER_SPEED + c];
  if (!(A & 0x80)) { s[BR_ORBIT_ANGLE + c] = (uint8_t)(*B - sp); s[BR_ORBIT_ANGLE_STEP + c] = (uint8_t)sp; }      // C1/6D5C-6D6B
  else             { s[BR_ORBIT_ANGLE + c] = (uint8_t)(*B + sp); s[BR_ORBIT_ANGLE_STEP + c] = (uint8_t)(-sp); }   // C1/6D6E-6D7F
  s[BR_ORBIT_RADIUS + c] = (uint8_t)(A & 0x7F); s[BR_MOVER_RATE_COUNT + c] = 1; s[BR_MOVER_MODE + c] = (uint8_t)mode; s[BR_MOVER_DONE + c] = 0;   // C1/6D82-6D92
  unsigned q = sp ? (((unsigned)(0x40 * C)) & 0xFFFF) / (unsigned)sp : 0xFFFF;               // C1/6D95-6DAA
  wr16(s, BR_ORBIT_COUNT + 2 * c, q);
  s[BR_MOVER_LIVE + c] = 1;                                                         // C1/6DAD-6DAF
}
// ---- CF/F9FB: r * sin(a), the $C0:F900 table ----
// The table is read every 4th byte (256 entries, the magnitude 0..255 with 255 at a = $40), negated for a >= $80; the
// answer is the high byte of the hardware product, (r * v) >> 8 in 8-bit two's complement (r = 12 gives +11 at
// a = $40, -12 at a = $C0). battle_effect_orbit.md sec. 3.
static int battleFxSinScaled(const uint8_t* rom, long romLen, int ang, int r) {
  int idx = (ang * 4) & 0x3FF;
  int v = (0xF900 + idx < romLen) ? CtRomByte(rom, 0x400000L, (long)(0xF900 + idx)) : 0;
  if (idx >= 0x200) v = -v;
  return (int)(((uint32_t)((r & 0xFF) * (v & 0xFFFF)) & 0xFFFF) >> 8);
}
// ---- CF/EFED-F01B: the effect-object mover, once a frame over the eight scratch objects ----
// Per moving object ($A342,X) on its rate countdown ($A2F6,X, reload $A309,X): `JSR ($F02E,X)` by the mode $A878,X.
// Mode 3 (CF/F68D) is the orbit: the angle $AAA5,Y += $AADE,Y, the point $A240,X / $A250,X = the centre $AA7F,Y /
// $AA92,Y + r * cos / sin (r = $AAF1,Y, CF/F9FB), the count $AAC3,X down to the done flag $A1E0,Y. A slot in a mode
// the port does not drive from this table is named. The port mirrors the object's position into the track that owns
// it (slot Y = track - 8, C1/4C0F-4C92). battle_effect_orbit.md sec. 3.
// CF/F957, the movers' arrival test: |$CC - $CE| < $D1 and |$CD - $CF| < $D1, 8-bit differences made absolute (a
// difference of exactly 0x80 stays 0x80 and never counts as near); $D0 = 1 when both hold.
static int battleFxNear(int cx, int cy, int tx, int ty, int thr) {
  int dx = (cx - tx) & 0xFF; if (dx & 0x80) dx = (-dx) & 0xFF;               // CF/F959-F962
  int dy = (cy - ty) & 0xFF; if (dy & 0x80) dy = (-dy) & 0xFF;               // CF/F967-F970
  return dx < thr && dy < thr;                                              // CF/F963 / F971 `CMP $D1 / BCS`
}
static unsigned rd16(const uint8_t* s, int a) { return (unsigned)(s[a] | (s[a + 1] << 8)); }
static void wr16(uint8_t* s, int a, unsigned v) { s[a] = (uint8_t)v; s[a + 1] = (uint8_t)(v >> 8); }
// C1/6671 -- op D2's deltas: $82/$83 = the signs (goal < position), $DE/$E0 = |dx|/|dy| (8-bit), $A880/$A882 = 4 * the
// signed deltas (16-bit), $AAF9 = position.x -/+ |dx|/2, $AAFA = position.y -/+ |dy|/2 then minus 0x40 floored at 0 (the
// hop's midpoint), $AAFC = 0x24 (16-bit).
static void battleLaw6671(uint8_t* s, int lx, int ly, int gx, int gy, unsigned* sx, unsigned* sy) {
  int dx = (gx - lx) & 0xFF, negx = gx < lx, dy = (gy - ly) & 0xFF, negy = gy < ly;   // C1/6677-6697
  int ax = negx ? (-dx) & 0xFF : dx, ay = negy ? (-dy) & 0xFF : dy;            // C1/6699-66AD (`EOR $D8 / SEC / SBC $D8`)
  unsigned ux = (unsigned)(ax << 2) & 0xFFFF, uy = (unsigned)(ay << 2) & 0xFFFF;   // C1/66B1-66BC
  if (negx) ux = (0u - ux) & 0xFFFF;                                          // C1/66C8-66CF
  if (negy) uy = (0u - uy) & 0xFFFF;                                          // C1/66F3-66FA
  s[BR_HOP_MIDPOINT_X] = (uint8_t)(negx ? lx - (ax >> 1) : lx + (ax >> 1));               // C1/66D5-66DF / 66E4-66EA
  int my = negy ? ly - (ay >> 1) : ly + (ay >> 1);                            // C1/6700-670A / 670F-6715
  my &= 0xFF; my = (my >= 0x40) ? my - 0x40 : 0;                              // C1/6718-6722
  s[BR_HOP_MIDPOINT_Y] = (uint8_t)my;
  s[BR_ASC_D4_TIMER] = 0x24; s[BR_ASC_D4_TIMER + 1] = 0;                                            // C1/6725-672A
  wr16(s, BR_MOVE_LAW_X, ux); wr16(s, BR_MOVE_LAW_Y, uy); *sx = ux; *sy = uy;
}
// C1/65BA -- the linear law's unit steps: the dominant axis 0x100 per step, the other (minor << 8) / dominant (C1/010D,
// C1/00D7: x/0 = FFFF), signed; $AAFE = the dominant distance (8-bit); returns it.
static int battleLaw65BA(uint8_t* s, int lx, int ly, int gx, int gy, unsigned* ux, unsigned* uy) {
  int dx = (gx - lx) & 0xFF, negx = gx < lx, dy = (gy - ly) & 0xFF, negy = gy < ly;
  int ax = negx ? (-dx) & 0xFF : dx, ay = negy ? (-dy) & 0xFF : dy;            // C1/65E4-65F8
  unsigned x, y; int dom;
  if (ax >= ay) { dom = ax; x = 0x100; y = ax ? ((unsigned)(ay << 8) / (unsigned)ax) & 0xFFFF : 0xFFFF; }   // C1/65FA-6622
  else          { dom = ay; y = 0x100; x = ((unsigned)(ax << 8) / (unsigned)ay) & 0xFFFF; }                // C1/6624-6647
  s[BR_ASC_D5_TIMER] = (uint8_t)dom;                                                   // C1/6602 / C1/662A `STA $AAFE`
  if (negx) x = (0u - x) & 0xFFFF;                                            // C1/664A-665A
  if (negy) y = (0u - y) & 0xFFFF;                                            // C1/665D-666D
  wr16(s, BR_MOVE_LAW_X, x); wr16(s, BR_MOVE_LAW_Y, y); *ux = x; *uy = y;
  return dom;
}
// C1/7313 -- the D3 timers: $AAFE = $AAFE / speed (C1/00D7, x/0 = FFFF), then the two 16-bit timers are balanced: $AAFC >=
// $AAFE -> $AAFE = $AAFC - $AAFE and $AAFC = 0; else $AAFC = $AAFE - $AAFC and $AAFE = 0.
static void battleLaw7313(uint8_t* s, int speed) {
  unsigned fe = speed ? (unsigned)s[BR_ASC_D5_TIMER] / (unsigned)(speed & 0xFF) : 0xFFFF;   // C1/7313-7321 (`LDA $AAFE / STZ $B2`)
  unsigned fc = rd16(s, BR_ASC_D4_TIMER);
  if (fc >= fe) { wr16(s, BR_ASC_D5_TIMER, fc - fe); wr16(s, BR_ASC_D4_TIMER, 0); }               // C1/7326-732D / 733F-7345
  else          { wr16(s, BR_ASC_D4_TIMER, fe - fc); wr16(s, BR_ASC_D5_TIMER, 0); }               // C1/732F-733D
}
// Mode 0 (CF/F4B2): the straight slide of op D3 (and the 11/12 family for scratch objects): the 8.8 accumulators
// $A8EA/$A910 (Y = slot*2) take the steps $A89E/$A8C4, the position is base $A368/$A37B + the high bytes, $ABF6 counts
// the steps down and its zero sets $A1E0.
static void battleFxMode0(uint8_t* s, int y) {
  int x2 = y * 2;
  if (s[BR_FX_MOVER_DONE + y]) return;                                                 // CF/F4B4-F4B7
  if (s[BR_FX_MOVER_STEPS_LEFT + y]) {                                                       // CF/F4B9-F4BC
    wr16(s, BR_FX_MOVER_SLIDE_X + x2, (rd16(s, BR_FX_MOVER_STEP_X + x2) + rd16(s, BR_FX_MOVER_SLIDE_X + x2)) & 0xFFFF);   // CF/F4C2-F4C8
    wr16(s, BR_FX_MOVER_SLIDE_Y + x2, (rd16(s, BR_FX_MOVER_STEP_Y + x2) + rd16(s, BR_FX_MOVER_SLIDE_Y + x2)) & 0xFFFF);   // CF/F4CC-F4D2
    s[BR_FX_OBJ_X + x2] = (uint8_t)(s[BR_FX_MOVER_SLIDE_X + 1 + x2] + s[BR_FX_MOVER_BASE_X + y]); s[BR_FX_OBJ_X + 1 + x2] = 0;   // CF/F4DC-F4E7
    s[BR_FX_OBJ_Y + x2] = (uint8_t)(s[BR_FX_MOVER_SLIDE_Y + 1 + x2] + s[BR_FX_MOVER_BASE_Y + y]); s[BR_FX_OBJ_Y + 1 + x2] = 0;   // CF/F4EA-F4F5
    if (--s[BR_FX_MOVER_STEPS_LEFT + y] != 0) return;                                        // CF/F4F8-F4FB
  }
  s[BR_FX_MOVER_DONE + y] = 1;                                                         // CF/F4FD-F4FF
}
// Mode 4 (CF/F6E2): op D2's hop-slide. Falling ($A9F4), the object is tested against its goal $A38E/$A3A1 (0x18 px,
// then 1 px once $AB0B is raised) -> done $A1E0; else the slide accumulators step and four sub-steps of the hop run
// (velocity $A94C, decrement $A9CE, reset $AA53, height $A998). battle_effect_orbit.md sec. 6.2.
static void battleFxMode4(uint8_t* s, int y) {
  int x2 = y * 2, x4 = y * 4;
  if (s[BR_FX_HOP_PHASE + x2]) {                                                      // CF/F6E4-F6E7
    int thr = s[BR_FX_MOVER_ARRIVAL_LATCH + y] ? 1 : 0x18;                                      // CF/F6FF-F706 / F716-F718
    if (battleFxNear(s[BR_FX_OBJ_X + x2], s[BR_FX_OBJ_Y + x2], s[BR_FX_MOVER_GOAL_X + y], s[BR_FX_MOVER_GOAL_Y + y], thr)) {   // CF/F708 / F71A
      s[BR_FX_MOVER_DONE + y]++;                                                       // CF/F70F / F721
      if (thr == 0x18) s[BR_FX_MOVER_ARRIVAL_LATCH + y]++;                                      // CF/F712
      return;
    }
  }
  wr16(s, BR_FX_MOVER_SLIDE_X + x2, (rd16(s, BR_FX_MOVER_STEP_X + x2) + rd16(s, BR_FX_MOVER_SLIDE_X + x2)) & 0xFFFF);   // CF/F729-F72F
  wr16(s, BR_FX_MOVER_SLIDE_Y + x2, (rd16(s, BR_FX_MOVER_STEP_Y + x2) + rd16(s, BR_FX_MOVER_SLIDE_Y + x2)) & 0xFFFF);   // CF/F733-F739
  for (int k = 0; k < 4; k++) {                                              // CF/F73F `LDX #0004 / STX $CC`
    unsigned vel = rd16(s, BR_FX_HOP_VELOCITY + x4), dec = rd16(s, BR_FX_HOP_DECEL + x2);
    if (!s[BR_FX_HOP_PHASE + x2]) {                                                   // CF/F74A-F74D
      if (vel >= dec) wr16(s, BR_FX_HOP_VELOCITY + x4, vel - dec);                       // CF/F74F-F759
      else { wr16(s, BR_FX_HOP_VELOCITY + x4, 0); wr16(s, BR_FX_HOP_VELOCITY + 2 + x4, 0); wr16(s, BR_FX_HOP_PHASE + x2, 1); s[BR_FX_MOVER_DONE + y]++; }   // CF/F75B-F76C
    } else {
      if (vel + dec <= 0xFFFF) wr16(s, BR_FX_HOP_VELOCITY + x4, vel + dec);              // CF/F76F-F779
      else { wr16(s, BR_FX_HOP_VELOCITY + x4, rd16(s, BR_FX_HOP_VELOCITY_RESET + x2)); wr16(s, BR_FX_HOP_VELOCITY + 2 + x4, 0); wr16(s, BR_FX_HOP_PHASE + x2, 0); }   // CF/F77B-F785
    }
    uint32_t v = rd16(s, BR_FX_HOP_VELOCITY + x4) | (rd16(s, BR_FX_HOP_VELOCITY + 2 + x4) << 16);
    uint32_t hgt = rd16(s, BR_FX_HOP_HEIGHT + x4) | (rd16(s, BR_FX_HOP_HEIGHT + 2 + x4) << 16);
    hgt = s[BR_FX_HOP_PHASE + x2] ? (hgt - v) : (hgt + v);                            // CF/F788-F7B2
    wr16(s, BR_FX_HOP_HEIGHT + x4, hgt & 0xFFFF); wr16(s, BR_FX_HOP_HEIGHT + 2 + x4, (hgt >> 16) & 0xFFFF);
  }
  int h04 = s[BR_FX_HOP_HEIGHT + 2 + x4];                                                  // CF/F7B9 `LDA $A99A,Y / STA $04` (the low byte is read back)
  s[BR_FX_OBJ_X + x2] = (uint8_t)(s[BR_FX_MOVER_SLIDE_X + 1 + x2] + s[BR_FX_MOVER_BASE_X + y]); s[BR_FX_OBJ_X + 1 + x2] = 0;   // CF/F7C5-F7D0
  int yy = s[BR_FX_MOVER_SLIDE_Y + 1 + x2] + s[BR_FX_MOVER_BASE_Y + y] - h04;                             // CF/F7D9-F7E0 / F7E8-F7EF
  if (!s[BR_FX_HOP_HEIGHT_ONCE + x2]) yy -= h04;                                            // CF/F7D3-F7D6: cleared -> twice
  s[BR_FX_OBJ_Y + x2] = (uint8_t)yy; s[BR_FX_OBJ_Y + 1 + x2] = 0;                          // CF/F7E2 / F7F4-F7F8
}
// ---- Mover mode 7: op 15's homing turn (combatant CF/F405, effect object CF/F884) ----
// Each tick: the arrival test CF/F957 ($D1 = 0x10) raises the done flag ($A19D | $A1E0); else CF/FA43 takes the
// bearing $AC52 and the heading ($AC11 | $AC1C) turns toward it up to `speed` units, by the direction byte ($AC37 |
// $AC42), to the lock ($AC24 | $AC2F); the facing follows (C0/F700) and the object steps `speed` px (CF/F9FB).
// battle_asc_ops_orbit_shake_offsets.md.
static int battleMode7Turn(uint8_t* s, int headAt, int lockAt, int dirAt, int speed, int bearing) {
  int a = s[headAt];
  if (s[lockAt]) a = bearing;                                                 // CF/F441-F449 / CF/F8D2-F8DA
  else if (a != bearing) {                                                    // CF/F44B-F451
    int d = s[dirAt] ? -1 : 1;
    for (int y = speed & 0xFF, first = 1; first || y; first = 0) {            // `DEY / BNE` (speed 0 runs 256)
      a = (a + d) & 0xFF;
      if (a == bearing) { s[lockAt]++; break; }                               // CF/F478 / CF/F909 INC the lock
      y = (y - 1) & 0xFF; if (!y) break;
    }
  }
  s[headAt] = (uint8_t)a;                                                     // CF/F47B / CF/F90C
  return a;
}
static void battleCmbMode7(CtBattleHost* h, int c) {
  uint8_t* s = h->mem;
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  int x = BT_LIVEX(h, c) & 0xFF, y = BT_LIVEY(h, c) & 0xFF;                    // $1D0C/$1D23 (the port's live foot)
  if (battleFxNear(x, y, s[BR_MOVER_GOAL_X + c], s[BR_MOVER_GOAL_Y + c], 0x10)) { s[BR_MOVER_DONE + c]++; return; }   // CF/F407-F435
  int b = battleAtan2(x, y, s[BR_MOVER_GOAL_X + c], s[BR_MOVER_GOAL_Y + c]);                   // CF/F436 JSR CF/FA43
  int sp = s[BR_MOVER_SPEED + c];
  int a = battleMode7Turn(s, 0xAC11 + c, 0xAC24 + c, 0xAC37 + c, sp, b);     // CF/F439-F47B
  battleAscSetFacing(h, c, ctBattleFaceTab[a]);                               // CF/F47E-F485 `STA $96DB,X`
  if (!rom) return;
  int dy = battleFxSinScaled(rom, rl, a, sp), dx = battleFxSinScaled(rom, rl, (a + 0x40) & 0xFF, sp);   // CF/F488-F49B
  y = (y + dy) & 0xFF; x = (x + dx) & 0xFF;                                   // CF/F49D-F4AE (8-bit adds)
  s[BR_FOOT_Y + c] = (uint8_t)y; s[BR_FOOT_X + c] = (uint8_t)x;
  BT_LIVEX(h, c) = x; BT_LIVEY(h, c) = y;
}
static void battleFxMode7(CtBattleHost* h, int o) {
  uint8_t* s = h->mem; int x2 = o * 2;
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  int x = (s[BR_FX_OBJ_X + 1 + x2] & 0x80) ? 0 : s[BR_FX_OBJ_X + x2];                      // CF/F888-F893
  int y = (s[BR_FX_OBJ_Y + 1 + x2] & 0x80) ? 0 : s[BR_FX_OBJ_Y + x2];                      // CF/F898-F8A3
  if (battleFxNear(x, y, s[BR_FX_MOVER_GOAL_X + o], s[BR_FX_MOVER_GOAL_Y + o], 0x10)) { s[BR_FX_MOVER_DONE + o]++; return; }   // CF/F8A8-F8C6
  int b = battleAtan2(x, y, s[BR_FX_MOVER_GOAL_X + o], s[BR_FX_MOVER_GOAL_Y + o]);                   // CF/F8C7 JSR CF/FA43
  int sp = s[BR_FX_MOVER_SPEED + o];
  int a = battleMode7Turn(s, 0xAC1C + o, 0xAC2F + o, 0xAC42 + o, sp, b);     // CF/F8CA-F90C
  s[BR_FX_OBJ_FACING + o] = ctBattleFaceTab[a];                                         // CF/F90F-F916
  if (!rom) return;
  int dy = (int8_t)(uint8_t)battleFxSinScaled(rom, rl, a, sp);               // CF/F919-F929 ($CA/$CB sign-extended)
  int dx = (int8_t)(uint8_t)battleFxSinScaled(rom, rl, (a + 0x40) & 0xFF, sp);   // CF/F92B-F93C ($CC/$CD)
  unsigned ny = (rd16(s, BR_FX_OBJ_Y + x2) + (unsigned)dy) & 0xFFFF;              // CF/F940-F950 (16-bit)
  unsigned nx = (rd16(s, BR_FX_OBJ_X + x2) + (unsigned)dx) & 0xFFFF;
  wr16(s, BR_FX_OBJ_Y + x2, ny); wr16(s, BR_FX_OBJ_X + x2, nx);
}
// C1/53B0: op 15's turn direction ($AC37 / $AC42): 0 turns the heading +1 per unit, 1 turns it -1. $86 = the bearing's
// quadrant ($DB >> 6, C1/0118), $87 = the start heading's ($82 >> 6); the same quadrant -> 1 when heading >= bearing; the
// opposite quadrant -> C1/53FA `(heading + 80) & FF < bearing` gives 1; an adjacent one decides by the pair, as read.
static int battleOp15TurnDir(int head, int bear) {
  int qb = (bear >> 6) & 3, qh = (head >> 6) & 3;
  if (qh == qb) return (head >= bear) ? 1 : 0;                                // C1/53BE-53C8
  int opp = (((head + 0x80) & 0xFF) < bear) ? 1 : 0;                          // C1/53FA-5401
  static const int t[4][4] = {                                                // [qh][qb]: 0 / 1 / 2 = the C1/53FA test
    { -1, 0, 2, 1 },                                                          // C1/53CA-53D6
    {  1, -1, 0, 2 },                                                         // C1/53D8-53E3
    {  2, 1, -1, 0 },                                                         // C1/53E5-53EF
    {  0, 2, 1, -1 } };                                                       // C1/53F1-53F8
  int r = t[qh][qb];
  return (r == 2) ? opp : r;
}
// The combatant mover's mode 4 (CF/F23D, from CF/EFAF's loop over the $A337-live combatants, rate $A2EB / $A2FE): the
// object's machine on the combatant arrays (phase $A9DE, goal $A383/$A396, done $A19D, draw offset $A4AF). Only a
// mode-4 arm goes through here, not the port's own movers of ops 11/12/98... battle_effect_orbit.md sec. 6.2.
static void battleCmbMode4Frame(CtBattleHost* h) {
  uint8_t* s = h->mem;
  for (int c = 10; c >= 0; c--) {                                            // CF/EFBD `LDX #000A` down to 0
    if (!s[BR_MOVER_LIVE + c]) continue;                                            // CF/EFC4-EFC7
    if (--s[BR_MOVER_RATE_COUNT + c] != 0) continue;                                      // CF/EFC9-EFCC
    s[BR_MOVER_RATE_COUNT + c] = s[BR_MOVER_RATE_RELOAD + c];                                           // CF/EFCE-EFD1
    { long rl = 0; const uint8_t* rom = CtBattleRom(&rl); int mode = s[BR_MOVER_MODE + c];
      if ((mode == 3 || mode == 5) && rom) {                                 // CF/F1F8 / CF/F354: the orbit / ellipse
        if (s[BR_MOVER_DONE + c]) continue;                                         //   done -> RTS
        int r = s[BR_ORBIT_RADIUS + c];
        s[BR_ORBIT_ANGLE + c] = (uint8_t)(s[BR_ORBIT_ANGLE + c] + s[BR_ORBIT_ANGLE_STEP + c]);           //   the angle steps
        s[BR_DRAW_OFFSET_Y + c] = (uint8_t)battleFxSinScaled(rom, rl, s[BR_ORBIT_ANGLE + c], mode == 5 ? (r >> 1) : r);   // r*sin -> Y
        s[BR_DRAW_OFFSET_X + c] = (uint8_t)battleFxSinScaled(rom, rl, (s[BR_ORBIT_ANGLE + c] + 0x40) & 0xFF, r);          // r*cos -> X
        unsigned cnt = (rd16(s, BR_ORBIT_COUNT + 2 * c) - 1) & 0xFFFF; wr16(s, BR_ORBIT_COUNT + 2 * c, cnt);
        if (!cnt) s[BR_MOVER_DONE + c]++;
        battleAscOffsetMirror(h, c);
        continue;
      }
      if (mode == 6 && rom) {                                                // CF/F39F -> CF/F3BA: the shake
        if (--s[BR_SHAKE_TICKS_LEFT + c] == 0) { s[BR_DRAW_OFFSET_X + c] = s[BR_DRAW_OFFSET_Y + c] = 0; s[BR_MOVER_LIVE + c] = 0; }
        else if (--s[BR_SHAKE_FLIP_COUNT + c] == 0) {
          s[BR_SHAKE_FLIP_COUNT + c] = s[BR_SHAKE_FLIP_PERIOD + c];
          s[BR_SHAKE_AT_REST + c] ^= 1;
          if (s[BR_SHAKE_AT_REST + c]) { s[BR_DRAW_OFFSET_X + c] = s[BR_DRAW_OFFSET_Y + c] = 0; }          //   at rest
          else { int r = s[BR_SHAKE_RADIUS + c];                                      //   displaced along its heading
                 s[BR_DRAW_OFFSET_Y + c] = (uint8_t)battleFxSinScaled(rom, rl, s[BR_HEADING + c], r);
                 s[BR_DRAW_OFFSET_X + c] = (uint8_t)battleFxSinScaled(rom, rl, (s[BR_HEADING + c] + 0x40) & 0xFF, r); }
        }
        if (c == 3 && s[BR_SLOT6_FOLLOWS_SLOT0]) { s[BR_DRAW_OFFSET_X + 9] = s[BR_DRAW_OFFSET_X + 3]; s[BR_DRAW_OFFSET_Y + 9] = s[BR_DRAW_OFFSET_Y + 3]; battleAscOffsetMirror(h, 9); }   // CF/F3A2
        battleAscOffsetMirror(h, c);
        continue;
      }
      if (mode == 0) {                                                       // CF/F03E: a slide of a track-4 op 10 / 11 / 12
        if (s[BR_MOVER_DONE + c]) continue;                                  // CF/F040-F043
        if (s[BR_MOVER_STEPS_LEFT + c]) {                                                 // CF/F045-F048 (a zero count: done at once)
          int x2 = c * 2;
          wr16(s, BR_MOVER_SLIDE_X + x2, (rd16(s, BR_MOVER_STEP_X + x2) + rd16(s, BR_MOVER_SLIDE_X + x2)) & 0xFFFF);   // CF/F04E-F054
          wr16(s, BR_MOVER_SLIDE_Y + x2, (rd16(s, BR_MOVER_STEP_Y + x2) + rd16(s, BR_MOVER_SLIDE_Y + x2)) & 0xFFFF);   // CF/F058-F05E
          BT_LIVEX(h, c) = s[BR_FOOT_X + c] = (uint8_t)(s[BR_MOVER_SLIDE_X + 1 + x2] + s[BR_MOVER_BASE_X + c]);   // CF/F069-F06F
          BT_LIVEY(h, c) = s[BR_FOOT_Y + c] = (uint8_t)(s[BR_MOVER_SLIDE_Y + 1 + x2] + s[BR_MOVER_BASE_Y + c]);   // CF/F073-F079
          if (--s[BR_MOVER_STEPS_LEFT + c]) continue;                                     // CF/F07C-F07F
        }
        s[BR_MOVER_DONE + c] = 1;                                            // CF/F081-F083 ($A337 stays set)
        continue;
      }
      if (mode == 7) { battleCmbMode7(h, c); continue; }                   // CF/F405: op 15's homing turn
      if (mode != 4) continue;                                               // CF/EFE1-EFE6 (modes 1 and 2, and a track's own mode 0, live in the port's fields)
    }
    int x2 = c * 2, x4 = c * 4;
    if (s[BR_HOP_PHASE + x2]) {                                                    // CF/F23D-F242
      int thr = s[BR_MOVER_ARRIVAL_LATCH + c] ? 1 : 0x10;                                    // CF/F25A-F261 / F278-F27A
      if (battleFxNear(s[BR_FOOT_X + c], s[BR_FOOT_Y + c], s[BR_MOVER_GOAL_X + c], s[BR_MOVER_GOAL_Y + c], thr)) {   // CF/F263 / F27C
        if (thr == 0x10) { if (s[BR_DRAW_OFFSET_Y + c] >= 0xE8) { s[BR_MOVER_DONE + c]++; s[BR_MOVER_ARRIVAL_LATCH + c]++; goto mirror; } }   // CF/F26A-F277
        else { s[BR_MOVER_DONE + c]++; goto mirror; }                               // CF/F283-F286
      }
    }
    wr16(s, BR_MOVER_SLIDE_X + x2, (rd16(s, BR_MOVER_STEP_X + x2) + rd16(s, BR_MOVER_SLIDE_X + x2)) & 0xFFFF);   // CF/F28B-F291
    wr16(s, BR_MOVER_SLIDE_Y + x2, (rd16(s, BR_MOVER_STEP_Y + x2) + rd16(s, BR_MOVER_SLIDE_Y + x2)) & 0xFFFF);   // CF/F295-F29B
    for (int k = 0; k < 4; k++) {                                            // CF/F2A1 `LDX #0004 / STX $CC`
      unsigned vel = rd16(s, BR_HOP_VELOCITY + x4), dec = rd16(s, BR_HOP_DECEL + x2);
      if (!s[BR_HOP_PHASE + x2]) {                                                 // CF/F2AC-F2AF
        if (vel >= dec) wr16(s, BR_HOP_VELOCITY + x4, vel - dec);                     // CF/F2B1-F2BB
        else { wr16(s, BR_HOP_VELOCITY + x4, 0); wr16(s, BR_HOP_VELOCITY + 2 + x4, 0); wr16(s, BR_HOP_PHASE + x2, 1); s[BR_MOVER_DONE + c]++; }   // CF/F2BD-F2CE
      } else {
        if (vel + dec <= 0xFFFF) wr16(s, BR_HOP_VELOCITY + x4, vel + dec);            // CF/F2D1-F2DB
        else { wr16(s, BR_HOP_VELOCITY + x4, rd16(s, BR_HOP_VELOCITY_RESET + x2)); wr16(s, BR_HOP_VELOCITY + 2 + x4, 0); wr16(s, BR_HOP_PHASE + x2, 0); }   // CF/F2DD-F2E7
      }
      uint32_t v = rd16(s, BR_HOP_VELOCITY + x4) | (rd16(s, BR_HOP_VELOCITY + 2 + x4) << 16);
      uint32_t hgt = rd16(s, BR_HOP_HEIGHT + x4) | (rd16(s, BR_HOP_HEIGHT + 2 + x4) << 16);
      hgt = s[BR_HOP_PHASE + x2] ? (hgt - v) : (hgt + v);                          // CF/F2EA-F314
      wr16(s, BR_HOP_HEIGHT + x4, hgt & 0xFFFF); wr16(s, BR_HOP_HEIGHT + 2 + x4, (hgt >> 16) & 0xFFFF);
    }
    { int h04 = s[BR_HOP_HEIGHT + 2 + x4];                                              // CF/F31B `LDA $A96E,Y / STA $04`
      s[BR_FOOT_X + c] = (uint8_t)(s[BR_MOVER_SLIDE_X + 1 + x2] + s[BR_MOVER_BASE_X + c]);             // CF/F327-F32E
      s[BR_FOOT_Y + c] = (uint8_t)(s[BR_MOVER_SLIDE_Y + 1 + x2] + s[BR_MOVER_BASE_Y + c]);             // CF/F331-F338
      s[BR_DRAW_OFFSET_Y + c] = (uint8_t)(s[BR_HOP_HEIGHT_ONCE + x2] ? (0 - h04) : (0 - h04 - h04)); }   // CF/F33B-F350
  mirror:
    BT_LIVEX(h, c) = s[BR_FOOT_X + c]; BT_LIVEY(h, c) = s[BR_FOOT_Y + c];            // the port's live foot
    h->ascHopY[c] = (int)(int8_t)s[BR_DRAW_OFFSET_Y + c];                              // the draw offset (CF/EAF8 adds it to $1D23)
  }
}
static void battleEffectMoverFrame(CtBattleHost* h) {
  long romLen = 0; const uint8_t* rom = CtBattleRom(&romLen);
  uint8_t* s = h->mem;
  if (!rom) return;
  static int tr = -1; if (tr < 0) { const char* e = getenv("CT_BATTLE_ORBTRACE"); tr = (e && *e) ? 1 : 0; }
  int any = 0;
  battleCmbMode4Frame(h);                                                    // CF/EFAF: the combatants' loop runs first and falls into CF/EFED
  for (int y = 7; y >= 0; y--) {
    if (!s[BR_FX_MOVER_LIVE + y]) continue;
    int mode = s[BR_FX_OBJ_MOVER_MODE + y];
    if (mode == 2) continue;                                                // CF/F61F: battleAscMoverFrame's (the track's fields)
    if (mode != 0 && mode != 3 && mode != 4 && mode != 5 && mode != 7) {
      static int said = 0;
      if (!said) { said = 1; fprintf(stderr, "effmover: slot %d in mode %d (CF/F02E[%d]) -- only modes 0, 3, 4, 5 and 7 are driven here\n", y, mode, mode); }
      continue;
    }
    any = 1;
    if (--s[BR_FX_MOVER_RATE_COUNT + y] != 0) continue;                                    // CF/EFF9 DEC $A2F6,X / BNE
    s[BR_FX_MOVER_RATE_COUNT + y] = s[BR_FX_MOVER_RATE_RELOAD + y];                                          // CF/EFFE-F001 the rate reload
    if (mode == 0) { battleFxMode0(s, y); h->ascScrX[y + 8] = s[BR_FX_OBJ_X + y * 2]; h->ascScrY[y + 8] = s[BR_FX_OBJ_Y + y * 2]; continue; }
    if (mode == 7) { battleFxMode7(h, y);                                   // CF/F884 (no done test of its own: an
                     h->ascScrX[y + 8] = s[BR_FX_OBJ_X + y * 2]; h->ascScrY[y + 8] = s[BR_FX_OBJ_Y + y * 2]; continue; }   // arrived object re-increments $A1E0)
    if (mode == 4) { battleFxMode4(s, y); h->ascScrX[y + 8] = s[BR_FX_OBJ_X + y * 2]; h->ascScrY[y + 8] = s[BR_FX_OBJ_Y + y * 2]; continue; }
    if (s[BR_FX_MOVER_DONE + y]) continue;                                            // CF/F68F: done
    if (mode == 5) {                                                        // CF/F7FC: the depth against combatant $AB4F,
      int X = (y * 11 + s[BR_FX_OBJ_ORDER_COMBATANT + y]) & 0xFF;                              //   decided on the angle before this tick's step
      s[BR_FX_OBJ_ORDER + X] = (uint8_t)((s[BR_FX_OBJ_ORDER + X] & 0x3F) | (s[BR_FX_OBJ_ORBIT_ANGLE + y] < 0x80 ? 0x80 : 0x40));
      // The compose that follows in the same IRQ chain reads this byte as the mover just left it, like the point it moves
      // (the tick's head latched the matrix before the movers). battle_picture_lags.md, "Source notes" (leg 150).
      if (!h->composeHeld && X < (int)sizeof h->fxObjMatCmp) h->fxObjMatCmp[X] = s[BR_FX_OBJ_ORDER + X];   // (THE ORBIT'S DEPTH)
    }
    int r = s[BR_FX_ORBIT_RADIUS + y];                                                  // CF/F694 -> $00
    s[BR_FX_OBJ_ORBIT_ANGLE + y] = (uint8_t)(s[BR_FX_OBJ_ORBIT_ANGLE + y] + s[BR_FX_ORBIT_ANGLE_STEP + y]);               // CF/F699-F6A0 the angle += the step
    int cc = battleFxSinScaled(rom, romLen, s[BR_FX_OBJ_ORBIT_ANGLE + y], mode == 5 ? (r >> 1) : r);   // CF/F6A3 -> $CC (mode 5: r/2)
    int cd = battleFxSinScaled(rom, romLen, (s[BR_FX_OBJ_ORBIT_ANGLE + y] + 0x40) & 0xFF, r);   // CF/F6A9-F6B1 -> $CD
    int x2 = y * 2;
    s[BR_FX_OBJ_X + x2] = (uint8_t)(s[BR_FX_ORBIT_CENTRE_X + y] + cd);                         // CF/F6B6-F6BB
    s[BR_FX_OBJ_Y + x2] = (uint8_t)(s[BR_FX_ORBIT_CENTRE_Y + y] + cc);                         // CF/F6BF-F6C4
    int cnt = (s[BR_FX_ORBIT_COUNT + x2] | (s[BR_FX_ORBIT_COUNT + 1 + x2] << 8)) - 1;                 // CF/F6C7-F6D5 (16-bit, borrow through)
    s[BR_FX_ORBIT_COUNT + x2] = (uint8_t)cnt; s[BR_FX_ORBIT_COUNT + 1 + x2] = (uint8_t)(cnt >> 8);
    if ((cnt & 0xFFFF) == 0) s[BR_FX_MOVER_DONE + y] = 1;                             // CF/F6D8-F6DE
    h->ascScrX[y + 8] = s[BR_FX_OBJ_X + x2]; h->ascScrY[y + 8] = s[BR_FX_OBJ_Y + x2];
  }
  (void)any; (void)tr;
}

// CT_BATTLE_ORBTRACE=1: the effect-object mover's arrays as the frame leaves them (after the tracks' visits, which is when the
// oracle's --monitor samples them), on every frame a scratch object is orbiting.
static void battleOrbitTrace(CtBattleHost* h) {
  static int tr = -1; if (tr < 0) { const char* e = getenv("CT_BATTLE_ORBTRACE"); tr = (e && *e) ? 1 : 0; }
  if (!tr) return;
  const uint8_t* s = h->mem; int any = 0;
  for (int y = 0; y < 8; y++) if (s[BR_FX_MOVER_LIVE + y] && (s[BR_FX_OBJ_MOVER_MODE + y] == 3 || s[BR_FX_OBJ_MOVER_MODE + y] == 5)) any = 1;   // modes 3 and 5
  static int was = 0; if (!any && !was) return; was = any;
  if (any || was)
    fprintf(stderr, "orbit f%d A240=%02X%02X%02X%02X%02X%02X%02X%02X A250=%02X%02X%02X%02X%02X%02X%02X%02X AAA5=%02X%02X%02X%02X%02X%02X%02X%02X AAC3=%02X%02X%02X%02X%02X%02X%02X%02X A1E0=%02X%02X%02X%02X%02X%02X%02X%02X AA7F=%02X%02X%02X%02X%02X%02X%02X%02X AA92=%02X%02X%02X%02X%02X%02X%02X%02X A342=%02X%02X%02X%02X%02X%02X%02X%02X\n",
            h->frames, s[BR_FX_OBJ_X], s[BR_FX_OBJ_X + 2], s[BR_FX_OBJ_X + 4], s[BR_FX_OBJ_X + 6], s[BR_FX_OBJ_X + 8], s[BR_FX_OBJ_X + 10], s[BR_FX_OBJ_X + 12], s[BR_FX_OBJ_X + 14],
            s[BR_FX_OBJ_Y], s[BR_FX_OBJ_Y + 2], s[BR_FX_OBJ_Y + 4], s[BR_FX_OBJ_Y + 6], s[BR_FX_OBJ_Y + 8], s[BR_FX_OBJ_Y + 10], s[BR_FX_OBJ_Y + 12], s[BR_FX_OBJ_Y + 14],
            s[BR_FX_OBJ_ORBIT_ANGLE], s[BR_FX_OBJ_ORBIT_ANGLE + 1], s[BR_FX_OBJ_ORBIT_ANGLE + 2], s[BR_FX_OBJ_ORBIT_ANGLE + 3], s[BR_FX_OBJ_ORBIT_ANGLE + 4], s[BR_FX_OBJ_ORBIT_ANGLE + 5], s[BR_FX_OBJ_ORBIT_ANGLE + 6], s[BR_FX_OBJ_ORBIT_ANGLE + 7],
            s[BR_FX_ORBIT_COUNT], s[BR_FX_ORBIT_COUNT + 2], s[BR_FX_ORBIT_COUNT + 4], s[BR_FX_ORBIT_COUNT + 6], s[BR_FX_ORBIT_COUNT + 8], s[BR_FX_ORBIT_COUNT + 10], s[BR_FX_ORBIT_COUNT + 12], s[BR_FX_ORBIT_COUNT + 14],
            s[BR_FX_MOVER_DONE], s[BR_FX_MOVER_DONE + 1], s[BR_FX_MOVER_DONE + 2], s[BR_FX_MOVER_DONE + 3], s[BR_FX_MOVER_DONE + 4], s[BR_FX_MOVER_DONE + 5], s[BR_FX_MOVER_DONE + 6], s[BR_FX_MOVER_DONE + 7],
            s[BR_FX_ORBIT_CENTRE_X], s[BR_FX_ORBIT_CENTRE_X + 1], s[BR_FX_ORBIT_CENTRE_X + 2], s[BR_FX_ORBIT_CENTRE_X + 3], s[BR_FX_ORBIT_CENTRE_X + 4], s[BR_FX_ORBIT_CENTRE_X + 5], s[BR_FX_ORBIT_CENTRE_X + 6], s[BR_FX_ORBIT_CENTRE_X + 7],
            s[BR_FX_ORBIT_CENTRE_Y], s[BR_FX_ORBIT_CENTRE_Y + 1], s[BR_FX_ORBIT_CENTRE_Y + 2], s[BR_FX_ORBIT_CENTRE_Y + 3], s[BR_FX_ORBIT_CENTRE_Y + 4], s[BR_FX_ORBIT_CENTRE_Y + 5], s[BR_FX_ORBIT_CENTRE_Y + 6], s[BR_FX_ORBIT_CENTRE_Y + 7],
            s[BR_FX_MOVER_LIVE], s[BR_FX_MOVER_LIVE + 1], s[BR_FX_MOVER_LIVE + 2], s[BR_FX_MOVER_LIVE + 3], s[BR_FX_MOVER_LIVE + 4], s[BR_FX_MOVER_LIVE + 5], s[BR_FX_MOVER_LIVE + 6], s[BR_FX_MOVER_LIVE + 7]);
}

// CF/ED18, the afterimage recorder (CF/E756, in the IRQ chain while `$A013`, after CF/EC78 and CF/ECC2): combatants 10..0
// with $A192 set count $AB72 down; at zero it reloads from $AB67 and the four history slots shift back one (x $AB93 ->
// $ABA9 -> $ABBF -> $ABD5, their high bytes $AC64 -> $AC7A -> $AC90 -> $ACA6; y $AB9E.. / $AC6F..), the newest = $1D0C +
// $A4A4 and $1D23 + $A4AF (signed: the high byte is FF when the offset is negative, plus the carry).
static void battleTrailRecord(CtBattleHost* h) {
  uint8_t* s = h->mem;
  if (!s[BR_ACTION_ACTIVE]) return;                                          // CF/E74B LDA $A013 / BEQ
  for (int x = 10; x >= 0; x--) {                                  // CF/ED18 LDX #000A ... CF/EDAF DEX / BMI
    if (!s[BR_AFTERIMAGE_ON + x]) continue;
    if (--s[BR_TRAIL_SHIFT_COUNT + x] != 0) continue;                            // CF/ED25 DEC $AB72,X / BEQ
    s[BR_TRAIL_SHIFT_COUNT + x] = s[BR_TRAIL_SHIFT_PERIOD + x];                                 // CF/ED2D-ED30
    s[BR_TRAIL_X + 66 + x] = s[BR_TRAIL_X + 44 + x]; s[BR_TRAIL_X + 44 + x] = s[BR_TRAIL_X + 22 + x]; s[BR_TRAIL_X + 22 + x] = s[BR_TRAIL_X + x];   // CF/ED33-ED42
    s[BR_TRAIL_X_HI + 66 + x] = s[BR_TRAIL_X_HI + 44 + x]; s[BR_TRAIL_X_HI + 44 + x] = s[BR_TRAIL_X_HI + 22 + x]; s[BR_TRAIL_X_HI + 22 + x] = s[BR_TRAIL_X_HI + x];   // CF/ED45-ED54
    { int o = s[BR_DRAW_OFFSET_X + x], v = s[BR_FOOT_X + x] + o;                // CF/ED57-ED6E
      s[BR_TRAIL_X_HI + x] = (uint8_t)(((o & 0x80) ? 0xFF : 0) + (v >> 8)); s[BR_TRAIL_X + x] = (uint8_t)v; }
    s[BR_TRAIL_Y + 66 + x] = s[BR_TRAIL_Y + 44 + x]; s[BR_TRAIL_Y + 44 + x] = s[BR_TRAIL_Y + 22 + x]; s[BR_TRAIL_Y + 22 + x] = s[BR_TRAIL_Y + x];   // CF/ED71-ED80
    s[BR_TRAIL_Y_HI + 66 + x] = s[BR_TRAIL_Y_HI + 44 + x]; s[BR_TRAIL_Y_HI + 44 + x] = s[BR_TRAIL_Y_HI + 22 + x]; s[BR_TRAIL_Y_HI + 22 + x] = s[BR_TRAIL_Y_HI + x];   // CF/ED83-ED92
    { int o = s[BR_DRAW_OFFSET_Y + x], v = s[BR_FOOT_Y + x] + o;                // CF/ED95-EDAC
      s[BR_TRAIL_Y_HI + x] = (uint8_t)(((o & 0x80) ? 0xFF : 0) + (v >> 8)); s[BR_TRAIL_Y + x] = (uint8_t)v; }
  }
}
// CF/E92C, the afterimage's draw, from the compose's combatant entry (CF/E909-E91E: `$A013` and the entry's `$A186,X`,
// X = cmb + $0C, i.e. $A192 + cmb; the entry is in the list while `$96E9,Y` = $96F5 + cmb, CF/E845): `DEC $AB88`, and at
// zero it reloads from $AB7D and puts the combatant's current cells down four more times (CF/E99C -> CF/EB94, OAM after
// the body's) at the history points, newest first. The compose (CF/E778) is the IRQ chain's, after the recorder
// (CF/E756) and before the main loop's script: an `A4` armed on frame N (count 1) is stepped first by N + 1's compose and
// drawn there. MEASURED on the rule's cartridge, attract fight 087 (the Ice Sword, `A4 05 03`; --monitor 7EAB88 --writer):
// the arm C1:6950 at f7471 leaves 01, CF:E939 reloads 03 at f7472, CF:E931 steps 02 / 01 on f7473 / f7474 -- the port,
// stepping after its script, had 03 on its arm frame. battle_oam_build.md sec. 5 item 9. The picture reads the verdict
// and the points of this compose (trailShown: published here, after the record, as it read them before).
static void battleTrailCompose(CtBattleHost* h) {
  uint8_t* s = h->mem;
  for (int c = 0; c < 11; c++) {
    h->trailCmp[c] = 0;
    if (!s[BR_ACTION_ACTIVE] || !s[BR_PRESENT + c] || !s[BR_AFTERIMAGE_ON + c]) continue;   // CF/E845, CF/E909-E91C
    if (--s[BR_TRAIL_DRAW_COUNT + c] != 0) continue;                            // CF/E92E DEC $AB7C,X / BNE
    s[BR_TRAIL_DRAW_COUNT + c] = s[BR_TRAIL_DRAW_PERIOD + c];                                 // CF/E933-E936
    static const int lo[4][2] = { { 0xAB93, 0xAB9E }, { 0xABA9, 0xABB4 }, { 0xABBF, 0xABCA }, { 0xABD5, 0xABE0 } };
    static const int hi[4][2] = { { 0xAC64, 0xAC6F }, { 0xAC7A, 0xAC85 }, { 0xAC90, 0xAC9B }, { 0xACA6, 0xACB1 } };
    for (int k = 0; k < 4; k++) {                                  // CF/E939-E998: $32/$33 low, $34/$35 high
      h->trailXCmp[c][k] = (int16_t)(s[lo[k][0] + c] | (s[hi[k][0] + c] << 8));
      h->trailYCmp[c][k] = (int16_t)(s[lo[k][1] + c] | (s[hi[k][1] + c] << 8));
    }
    h->trailCmp[c] = 1;
    if (getenv("CT_TRAILTRACE")) fprintf(stderr, "trail f%d cmb%d x %d %d %d %d y %d %d %d %d\n", h->frames, c, h->trailXCmp[c][0], h->trailXCmp[c][1], h->trailXCmp[c][2], h->trailXCmp[c][3], h->trailYCmp[c][0], h->trailYCmp[c][1], h->trailYCmp[c][2], h->trailYCmp[c][3]);
  }
  memcpy(h->trailShown, h->trailCmp, sizeof h->trailShown);
  memcpy(h->trailXShown, h->trailXCmp, sizeof h->trailXShown); memcpy(h->trailYShown, h->trailYCmp, sizeof h->trailYShown);
}

// CT_BATTLE_M4TRACE=1: the hop-slide movers' arrays as the frame leaves them, on every action frame -- the port's side of the
// cartridge's --monitor over $A240/$A250/$A1E0/$A342/$A878/$A9F4/$A998/$AAFC/$1D0C/$1D23/$A4AF/$A19D/$A86D/$A9DE/$AAF9/$5D9E.
static void battleM4Trace(CtBattleHost* h) {
  static int tr = -1; if (tr < 0) { const char* e = getenv("CT_BATTLE_M4TRACE"); tr = (e && *e) ? 1 : 0; }
  if (!tr || !h->ascOn) return;
  const uint8_t* s = h->mem; char b[1024]; int n = 0;
  n += sprintf(b + n, "m4 f%d A240=", h->frames); for (int y = 0; y < 8; y++) n += sprintf(b + n, "%02X", s[BR_FX_OBJ_X + 2 * y]);
  n += sprintf(b + n, " A250="); for (int y = 0; y < 8; y++) n += sprintf(b + n, "%02X", s[BR_FX_OBJ_Y + 2 * y]);
  n += sprintf(b + n, " A1E0="); for (int y = 0; y < 8; y++) n += sprintf(b + n, "%02X", s[BR_FX_MOVER_DONE + y]);
  n += sprintf(b + n, " A342="); for (int y = 0; y < 8; y++) n += sprintf(b + n, "%02X", s[BR_FX_MOVER_LIVE + y]);
  n += sprintf(b + n, " A878="); for (int y = 0; y < 8; y++) n += sprintf(b + n, "%02X", s[BR_FX_OBJ_MOVER_MODE + y]);
  n += sprintf(b + n, " A9F4="); for (int y = 0; y < 8; y++) n += sprintf(b + n, "%02X", s[BR_FX_HOP_PHASE + 2 * y]);
  n += sprintf(b + n, " A99A="); for (int y = 0; y < 8; y++) n += sprintf(b + n, "%02X%02X", s[BR_FX_HOP_HEIGHT + 2 + 4 * y], s[BR_FX_HOP_HEIGHT + 3 + 4 * y]);
  n += sprintf(b + n, " AAFC=%02X%02X AAFE=%02X%02X AAF9=%02X%02X 5D9E=%02X%02X", s[BR_ASC_D4_TIMER], s[BR_ASC_D4_TIMER + 1], s[BR_ASC_D5_TIMER], s[BR_ASC_D5_TIMER + 1], s[BR_HOP_MIDPOINT_X], s[BR_HOP_MIDPOINT_Y], s[BR_ASC_STORED_POINT], s[BR_ASC_STORED_POINT + 1]);
  n += sprintf(b + n, " LX="); for (int c = 0; c < 11; c++) n += sprintf(b + n, "%02X", BT_LIVEX(h, c) & 0xFF);
  n += sprintf(b + n, " LY="); for (int c = 0; c < 11; c++) n += sprintf(b + n, "%02X", BT_LIVEY(h, c) & 0xFF);
  n += sprintf(b + n, " A4AF="); for (int c = 0; c < 11; c++) n += sprintf(b + n, "%02X", h->ascHopY[c] & 0xFF);
  n += sprintf(b + n, " A19D="); for (int c = 0; c < 11; c++) n += sprintf(b + n, "%02X", s[BR_MOVER_DONE + c]);
  n += sprintf(b + n, " A86D="); for (int c = 0; c < 11; c++) n += sprintf(b + n, "%02X", s[BR_MOVER_MODE + c]);
  n += sprintf(b + n, " A9DE="); for (int c = 0; c < 11; c++) n += sprintf(b + n, "%02X", s[BR_HOP_PHASE + 2 * c]);
  n += sprintf(b + n, " A337="); for (int c = 0; c < 11; c++) n += sprintf(b + n, "%02X", s[BR_MOVER_LIVE + c]);
  n += sprintf(b + n, " AB0B="); for (int y = 0; y < 8; y++) n += sprintf(b + n, "%02X", s[BR_FX_MOVER_ARRIVAL_LATCH + y]);
  n += sprintf(b + n, " ABF6="); for (int y = 0; y < 8; y++) n += sprintf(b + n, "%02X", s[BR_FX_MOVER_STEPS_LEFT + y]);
  n += sprintf(b + n, " AB00="); for (int c = 0; c < 11; c++) n += sprintf(b + n, "%02X", s[BR_MOVER_ARRIVAL_LATCH + c]);
  fprintf(stderr, "%s\n", b);
}
// C1/5DDC (op 69 past its operand, op 6C's ON arm): `$993C := 08` for the track's combatant (`$A014,t`, t < 4) or
// every entry of the `$A018` list; D1:4D90[k*24]'s twelve words into the live page at $2382, colours 13-15 := FFFF
// (C1/5E1D-5E51); for a lit arena part (`$99D2`, `$A08C,X`; C1/5DEA) the words repeat from word `$99D3` to $80
// (C1/5E58-5E7A). battle_hurt_flash_sync.md.
static void battleAscFlashOn(CtBattleHost* h, int t, int k, const uint8_t* rom, long romLen) {
  uint8_t* m = h->mem;
  int bg = 0;
  for (int i = (t < 4) ? t : 4; i < 16; i++) {
    int c = battleAscRoleOf(h, i);
    if (c < 0) break;
    if (c < 11) {
      if ((t >= 4 || c >= 3) && m[BR_ARENA_KIND] && m[BR_ARENA_PART + c]) bg = 1;   // C1/5DEA-5DF8 / C1/5E09-5E13
      BT_OBJPAL(h, c) = 0x08;                                            // C1/5DFA / C1/5E15
    }
    if (t < 4) break;
  }
  long base = ROM_FLASH_COLOURS + (long)k * 24;                               // C1/5E1D-5E2B: X = k*8 + k*16
  for (int j = 0; j < 0x18 && base + j < romLen; j++) m[BR_CGRAM_LIVE + 386 + j] = CtRomByte(rom, 0x400000L, (long)(base + j));   // C1/5E32-5E3E
  for (int j = 0; j < 6; j++) m[BR_CGRAM_LIVE + 410 + j] = 0xFF;                   // C1/5E40-5E51
  if (bg)                                                             // C1/5E58-5E7A
    for (int y = m[BR_ARENA_CGRAM_FIRST] * 2, j = 0; y < 0x100; y += 2, j = (j + 2) % 24)
      if (base + j + 1 < romLen) { m[BR_CGRAM_LIVE + y] = CtRomByte(rom, 0x400000L, (long)(base + j)); m[BR_CGRAM_LIVE + 1 + y] = CtRomByte(rom, 0x400000L, (long)(base + j + 1)); }
}
// C1/5E8B (op 6A, op 6C's OFF arm and exit): `$993C := $9888` for the same combatants; on the track path an enemy that
// is part of the arena (`$99D2`) also gets the live page back from the base page, word `$99D3` up to word $80.
static void battleAscFlashOff(CtBattleHost* h, int t) {
  uint8_t* m = h->mem;
  for (int i = (t < 4) ? t : 4; i < 16; i++) {
    int c = battleAscRoleOf(h, i);
    if (c < 0) break;
    if (c < 11) {
      BT_OBJPAL(h, c) = BT_OBJPALDEF(h, c);                                 // C1/5EA0-5EA3 / C1/5EA8-5EAB / C1/5ED1-5ED4
      if (t < 4 && c >= 3 && m[BR_ARENA_KIND])                               // C1/5E97-5E9E -> C1/5EB0-5EC2
        for (int y = m[BR_ARENA_CGRAM_FIRST] * 2; y < 0x100; y++) m[BR_CGRAM_LIVE + y] = m[BR_CGRAM_BASE + y];
    }
    if (t < 4) break;
  }
}
// ---- Effect objects' animation: C1/48EC's table, CC/F278's service, CC/F1E7's palette cycle ----
// C1/48EC, at the effect load (C1/4861, after CD/0018): `$A280 = $9885` (the tech's animation set in bank CE) and a
// walk of its 4-byte records fills the 16 animation starts `$A280[]` and the group lengths `$A2A0[]`. The record's end
// bits: battle_fx_sprites.md.
void battleFxAnimTableLoad(CtBattleHost* h) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return;
  int x = s[BR_ANIM_SET_PTR] | (s[BR_ANIM_SET_PTR + 1] << 8);                            // C1/48EC-48EF
  s[BR_FX_ANIM_START] = (uint8_t)x; s[BR_FX_ANIM_START + 1] = (uint8_t)(x >> 8);
  int cnt = 0, anim = 0;                                           // $80 / $82 (C1/48F2-48F6)
  for (int guard = 0; guard < 0x4000; guard++) {
    long r = 0x0E0000L + (x & 0xFFFF);
    int b = (r < rl ? CtRomByte(rom, 0x400000L, (long)(r)) : 0) & 0xE0;                          // C1/48F8-48FC
    if (!b) { x += 4; cnt++; continue; }                           // C1/493A
    if (!(b & 0x80)) {
      if (b & 0x40) {                                              // C1/490F-491F
        x += 4; cnt++;
        s[BR_FX_ANIM_GROUP_LEN + anim] = (uint8_t)cnt; cnt = 0;
        continue;
      }
      s[BR_FX_ANIM_GROUP_LEN + anim] = 0;                                        // C1/4906-490D
    }
    x += 4; anim++;                                                // C1/4921-4925
    if (anim == 0x10) break;                                       // C1/492B
    s[BR_FX_ANIM_START + anim * 2] = (uint8_t)x; s[BR_FX_ANIM_START + 1 + anim * 2] = (uint8_t)(x >> 8);   // C1/492F-4932
    cnt = 0;
    x += 4; cnt++;                                                 // C1/493A
  }
}
// C1/4DDF (ops 02/03/04-06/26 on an effect track, object o = $A2B6): the animation k's facing-group length and base,
// the mode (1 once, 2 loop) into $A1A8, the dwell 0, the cursor and $A2B8 to FF.
static void battleFxObjArm(CtBattleHost* h, int o, int k, int mode) {
  uint8_t* s = h->mem;
  if (o < 0 || o >= 8) return;
  s[BR_FX_OBJ_ANIM_GROUP_LEN + o] = s[(BR_FX_ANIM_GROUP_LEN + k) & 0xFFFF];                         // C1/4DE2-4DE8
  s[BR_FX_OBJ_ANIM_BASE + o * 2] = s[(BR_FX_ANIM_START + k * 2) & 0xFFFF];                 // C1/4DF4-4DFD
  s[BR_FX_OBJ_ANIM_BASE + 1 + o * 2] = s[(BR_FX_ANIM_START + 1 + k * 2) & 0xFFFF];
  s[BR_FX_OBJ_ANIM_MODE + o] = (uint8_t)mode;                                   // C1/4E03
  s[BR_FX_OBJ_DWELL + o] = 0;                                               // C1/4E08
  s[BR_FX_OBJ_FRAME_CURSOR + o] = 0xFF; s[BR_FX_OBJ_FACING_LAST + o] = 0xFF;                      // C1/4E0C-4E10
}
// CC/F2A9: object o's next record, X = cursor*4 + facing * (groupLength*4) + base (CC/F365's product through
// $4202/$4203): the dwell into $A1B0, dx/dy into $A260/$A270; a latched object ($A1C8) stops at the cursor's wrap, an
// end record restarts a loop (mode 2) or switches the object off. battle_fx_sprites.md.
static void battleFxObjFrame(CtBattleHost* h, int o) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return;
  int fac = s[BR_FX_OBJ_FACING + o];                                         // CC/F2AB-F2BB (both arms load $A230)
  int prod = fac * ((s[BR_FX_OBJ_ANIM_GROUP_LEN + o] << 2) & 0xFF);                  // CC/F2BD-F2C4 + CC/F365
  int cur = (s[BR_FX_OBJ_FRAME_CURSOR + o] + 1) & 0xFF;                            // CC/F2D3-F2D9
  if (!cur && s[BR_FX_OBJ_ONCE_LATCH + o]) s[BR_FX_OBJ_ANIM_MODE + o] = 0;                    // CC/F2DB-F2E0
  s[BR_FX_OBJ_FRAME_CURSOR + o] = (uint8_t)cur;                                    // CC/F2E4
  int x = (cur * 4 + prod + (s[BR_FX_OBJ_ANIM_BASE + o * 2] | (s[BR_FX_OBJ_ANIM_BASE + 1 + o * 2] << 8))) & 0xFFFF;   // CC/F2E7-F2F2
  long r = 0x0E0000L + x;
  if (r + 3 >= rl) return;
  int d3 = CtRomByte(rom, 0x400000L, (long)(r + 3)), one = 0, end = 0;                           // CC/F2F6-F304
  if (d3 & 0x80) { one = 1; d3 &= 0x7F; }
  s[BR_FX_OBJ_DWELL + o] = (uint8_t)d3;                                     // CC/F306
  s[BR_FX_OBJ_FRAME_DX + o * 2] = CtRomByte(rom, 0x400000L, (long)(r + 1)); s[BR_FX_OBJ_FRAME_DX + 1 + o * 2] = (CtRomByte(rom, 0x400000L, (long)(r + 1)) & 0x80) ? 0xFF : 0;   // CC/F30B-F319
  s[BR_FX_OBJ_FRAME_DY + o * 2] = CtRomByte(rom, 0x400000L, (long)(r + 2)); s[BR_FX_OBJ_FRAME_DY + 1 + o * 2] = (CtRomByte(rom, 0x400000L, (long)(r + 2)) & 0x80) ? 0xFF : 0;   // CC/F31C-F32A
  if (CtRomByte(rom, 0x400000L, (long)(r)) & 0xE0) {                                             // CC/F32F-F335
    if (s[BR_FX_OBJ_ANIM_MODE + o] != 2) { s[BR_FX_OBJ_ANIM_MODE + o] = 0; end = 0x80; }     // CC/F33E-F344
    else s[BR_FX_OBJ_FRAME_CURSOR + o] = 0xFF;                                     // CC/F348
  }
  int fr = (CtRomByte(rom, 0x400000L, (long)(r)) & 0x1F) | end;                                  // CC/F34D-F355
  if (one) fr |= 0x20;                                             // CC/F358-F361
  s[BR_FX_OBJ_FRAME + o] = (uint8_t)fr;
}
// CF/ECC2 (the IRQ chain, CF/E753, after the movers and before the compose, while an action runs): every object whose
// link $A437 is not negative takes a point -- bit 6: object (link & 7)'s 16-bit point; else combatant `link`'s live foot
// ($1D0C/$1D23, the high bytes zero). Ops 1C / 1D set and clear the link.
// The heading ops' WRAM: C1/6273 / C1/612D / C1/616F store it at $A5AA,X for the track's combatant, C1/628C / C1/6149 /
// C1/6193 at $A5B5,$A2B6 for an effect object (the orbit's arm reads it back when its angle operand is FF, C1/6E9A). The
// port keeps one heading per track (h->ascHead) and writes the ROM's byte from it.
static void battleAscHeadMirror(CtBattleHost* h, int t) {
  if (t >= 8) { h->mem[BR_FX_OBJ_MOVE_HEADING + (t - 8)] = (uint8_t)h->ascHead[t]; return; }
  int c = (t >= 0 && t < 16) ? h->ascRole[t] : -1;
  if (c >= 0 && c < 11) h->mem[BR_HEADING + c] = (uint8_t)h->ascHead[t];
}
// `links` = $A437 as this frame's chain read it: before this iteration's script. Op 1C (C1/5694 `STA $A437,X`) is the
// main loop's, after the frame's IRQ chain, so the object takes the point at the NEXT frame's chain (MEASURED, the rule's
// cartridge, dual 5B: C1:56B3 stores $A437 = 00 at f1082, CF:ECED moves $A250 66 -> 93 at f1083); a link op 1D cleared
// was still followed by this frame's chain.
static void battleFxObjFollow(CtBattleHost* h, const uint8_t* links) {
  uint8_t* s = h->mem;
  for (int o = 7; o >= 0; o--) {                                   // CF/ECC5-ED13 (X = 7..0)
    int link = links[o];
    if (link & 0x80) continue;                                     // CF/ECCE BMI
    int x, y;
    if (link & 0x40) {                                             // CF/ECEF-ED0E
      int k = link & 7;
      x = s[BR_FX_OBJ_X + 2 * k] | (s[BR_FX_OBJ_X + 1 + 2 * k] << 8); y = s[BR_FX_OBJ_Y + 2 * k] | (s[BR_FX_OBJ_Y + 1 + 2 * k] << 8);
    } else {                                                       // CF/ECD4-ECEA
      if (link >= 11) continue;
      x = battleNmiFootX(h, link);                                 // (the foot the chain read: before a script's store)
      y = battleNmiFootY(h, link);
    }
    s[BR_FX_OBJ_X + 2 * o] = (uint8_t)x; s[BR_FX_OBJ_X + 1 + 2 * o] = (uint8_t)(x >> 8);
    s[BR_FX_OBJ_Y + 2 * o] = (uint8_t)y; s[BR_FX_OBJ_Y + 1 + 2 * o] = (uint8_t)(y >> 8);
    h->ascScrX[8 + o] = x & 0xFF; h->ascScrY[8 + o] = y & 0xFF;   // the port's copy of the effect track's point
  }
}
// CC/F278 (C1/40B9, once per iteration of the action loop, before the script): every active object counts its dwell
// down; every active object whose dwell is 0 loads its next record.
static void battleFxObjService(CtBattleHost* h) {
  uint8_t* s = h->mem;
  for (int o = 0; o < 8; o++)                                      // CC/F278-F28B
    if (s[BR_FX_OBJ_ANIM_MODE + o] && s[BR_FX_OBJ_DWELL + o]) s[BR_FX_OBJ_DWELL + o]--;
  for (int o = 0; o < 8; o++)                                      // CC/F28D-F2A6
    if (s[BR_FX_OBJ_ANIM_MODE + o] && !s[BR_FX_OBJ_DWELL + o]) battleFxObjFrame(h, o);
}
// CC/F1E7 (C1/40BD): the four palette cycles ops 61-64 arm. A live cycle k counts $A3C1 down; at 0 it reloads $A3C5,
// steps $A3BD, and loads the record $A3C9 + $A3BD (back to $A3C9 past $A3CD) the way op 60 does -- CD:($9882 +
// idx*2) = [p, f], Y = (f & 3) * 8, six bytes D1:4100[p*6] or (f bit 7) fourteen D1:4400[p*14] into $2302 + Y.
static void battleFxPalCycleService(CtBattleHost* h) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return;
  for (int k = 0; k < 4; k++) {
    if (!s[BR_PALCYCLE_LIVE + k]) continue;                                  // CC/F1ED-F1F0
    if (--s[BR_PALCYCLE_COUNT + k]) continue;                                 // CC/F1F2-F1F5
    s[BR_PALCYCLE_COUNT + k] = s[BR_PALCYCLE_PERIOD + k];                                 // CC/F1F7-F1FA
    s[BR_PALCYCLE_STEP + k]++;                                               // CC/F1FD
    int idx = (s[BR_PALCYCLE_FIRST + k] + s[BR_PALCYCLE_STEP + k]) & 0xFF;              // CC/F200-F204
    if (idx > s[BR_PALCYCLE_LAST + k]) { s[BR_PALCYCLE_STEP + k] = 0; idx = s[BR_PALCYCLE_FIRST + k]; }   // CC/F207-F211
    long x = 0x0D0000L + ((((idx << 1) & 0xFF) + (s[BR_ANIM_PALETTE_TBL] | (s[BR_ANIM_PALETTE_TBL + 1] << 8))) & 0xFFFF);   // CC/F214-F21A
    if (x + 1 >= rl) continue;
    int p = CtRomByte(rom, 0x400000L, (long)(x)), f = CtRomByte(rom, 0x400000L, (long)(x + 1)), y = (f & 3) * 8;               // CC/F220-F231
    long src = (f & 0x80) ? (long)ROM_FXPAL7_TBL + p * 14L : (long)ROM_FXPAL3_TBL + p * 6L;
    int n = (f & 0x80) ? 14 : 6;
    for (int j = 0; j < n && src + j < rl; j++) s[BR_CGRAM_LIVE + 258 + y + j] = CtRomByte(rom, 0x400000L, (long)(src + j));
  }
}
// The tracks' movers tick before the script. In the ROM every mover mode is CF/EFAF (the NMI chain's CF/E748: the
// combatants 10..0 at CF/EFBD, the effect objects 7..0 at CF/EFED, gated by the moving flag $A337 / $A342 and the rate
// countdown $A2EB / $A2F6); it runs before the main loop's iteration and ignores the tracks' own gates (C1/4C07).
// battle_effect_orbit.md.
static void battleAscMoverFrame(CtBattleHost* h, int rel, int tr) {
  for (int t = 0; t < 16; t++) {
    h->ascMvTicked[t] = 0;
    if (!h->ascLive[t]) continue;
    if (h->ascMvOn[t] || h->ascMvN[t] > 0) {                        // a slide: CF/F03E / CF/F087 | CF/F4B2 / CF/F503
      if (--h->ascDiv[t] > 0) continue;                             //   the divider (CF/EFC9 / CF/EFF9)
      h->ascDiv[t] = (h->ascRate[t] > 0) ? h->ascRate[t] : 1;       //   reload from $A2FE / $A309
      if (h->ascMvN[t] > 0) battleAscSlideStep(h, t);
      else if (h->ascHopOn[t]) {                                    //   the zero count's tick: CF/F18B `STZ $A4AF,X`
        int c = h->ascRole[t];
        if (c >= 0 && c < 11) h->ascHopY[c] = 0;
        h->ascHopOn[t] = 0;
      }
      h->ascMvTicked[t] = 1;
      if (h->ascMvN[t] <= 0) h->ascMvDone[t] = 1;                   //   the tick that ran the count out: $A19D / $A1E0
      continue;
    }
    if (h->ascFwdOn[t] && h->ascFwdN[t] > 0) {                      // a move-forward: CF/F194 | CF/F61F
      if (--h->ascDiv[t] > 0) continue;
      h->ascDiv[t] = (h->ascRate[t] > 0) ? h->ascRate[t] : 1;
      battleAscFwdService(h, t, rel, tr);
    }
  }
}
// The feet as the script loop's menu pass reads them: the pass (C1/40B6 `JSR C1/10FA`) runs before that iteration's
// tracks (C1/40CB `JSR C1/4BBE`), so it reads $1D0C,X / $1D23,X as they stood at the tracks' entry. The port runs the
// tracks first, so it keeps that copy. Statics, keyed on the host and its frame (the raw savestates keep
// CtBattleHost's layout). battle_menu_pass.md.
uint8_t gPassFeet[22]; const CtBattleHost* gPassFeetHost; int gPassFeetFrame = -1;
// One visit of a track's op: the op at `ip`, its class, its length and its first two operands; and what the visit says back.
typedef struct CtAscVisit {
  int rel, t, tr;                       // the action's frame; the track; CT_BATTLE_ASCTRACE is on
  const uint8_t* rom; long romLen;
  uint32_t ip; int op, cls, len, a1, a2;
  int adv, isFree;                      // 0: the op stays (the cursor does not move) | the op costs the frame ($A00F clear)
} CtAscVisit;

// A combatant or an effect object on its way: the walk, the slides, the steps forward, the teleports, the shake.
static int battleAscOpTravel(CtBattleHost* h, CtAscVisit* av) {
  const int rel = av->rel;
  const int t = av->t;
  const uint8_t* const rom = av->rom;
  const long romLen = av->romLen;
  const int tr = av->tr;
  const uint32_t ip = av->ip;
  const int op = av->op;
  const int len = av->len;
  int a1 = av->a1;
  int a2 = av->a2;
  int gx = 0, gy = 0;
  switch (op) {
    case ASC_WALK_TO_XY: case ASC_WALK_TO_STORED:               // 16 x y / 17: walk to a point, the same walker
      // C1/5409 (16): `LDA [$E6],Y / STA $A2B0 / ... / STA $A2B2`, the point from the operands; C1/541B (17): the stored
      // point `$5D9E` / `$5D9F`; both `BRA ->C1/5437`, op 18's shared tail (the grid, the flood, the controller).
    case ASC_WALK_TO_TARGET: {                                  // 18 rr: walk to role rr's foot over the arena grid
      // C1/542D -> C1/5437: the first visit arms the walker (C1/5480: the $7CFD grid, the flood C1/4A71, the
      // backtrace C1/4B77) and the op stays; every later visit is the segment controller C1/54C1 (after the
      // frame service's stepper CF/EC78, battlePcWalkTick's order), and the op completes when it finds the
      // victim one clear cell ahead (C1/55FE).
      int c = h->ascRole[t];
      if (c < 0 || c >= 11) { h->ascLive[t] = 0; h->ascStall = 1; av->adv = 0; av->isFree = 0;
        if (tr) fprintf(stderr, "asc f%d rel=%d t%d WALK on no combatant -- stopped\n", h->frames, rel, t); break; }
      if (!h->ascWalkOn[t]) {
        if (op == ASC_WALK_TO_XY) { gx = a1; gy = a2; }                               // C1/5409-5412
        else if (op == ASC_WALK_TO_STORED) { gx = h->mem[BR_ASC_STORED_POINT]; gy = h->mem[BR_ASC_STORED_POINT + 1]; }  // C1/541B-5424
        else if (!battleAscResolve(h, t, a1, &gx, &gy)) { h->ascLive[t] = 0; h->ascStall = 1; av->adv = 0; av->isFree = 0; break; }
        battlePcWalkArm(h, c, gx, gy); h->ascWalkOn[t] = 1;
        if (tr) fprintf(stderr, "asc f%d rel=%d t%d WALK cmb%d from=(%d,%d) to=(%d,%d)\n", h->frames, rel, t, c,
                        BT_LIVEX(h, c), BT_LIVEY(h, c), gx, gy);
        av->adv = 0; av->isFree = 0; break;
      }
      if (battlePcWalkTick(h)) { av->adv = 0; av->isFree = 0; break; }  // walking: the op stays
      h->ascWalkOn[t] = 0;                                      // stopped: the op completes
      if (tr) fprintf(stderr, "asc f%d rel=%d t%d WALK-end at=(%d,%d)\n", h->frames, rel, t, BT_LIVEX(h, c), BT_LIVEY(h, c));
      break;
    }
    case ASC_WAIT_TIMER1_THEN_MOVE: case ASC_WAIT_TIMER2_THEN_MOVE: case ASC_WAIT_MOVE_DONE: {  // wait for the move (C1/7349 / C1/73AD / C1/7364)
      // D4 / D5 first spend the 16-bit timer $AAFC / $AAFE (park, C1/73A3), then fall into D6: an effect track
      // (`$A010 >= 8`, C1/738E) holds `$A342,X` = 1 until `$A1E0,X`; a combatant track (C1/7373) holds `$A337,X` =
      // 1 until `$A19D,X`; done -> both cleared, advance 1 (C1/73A8). The port sets $A19D when a combatant's own
      // mover fields run out. battle_effect_orbit.md.
      { uint8_t* s = h->mem;
        if (op != ASC_WAIT_MOVE_DONE) { int lo = (op == ASC_WAIT_TIMER1_THEN_MOVE) ? 0xAAFC : 0xAAFE; int v = s[lo] | (s[lo + 1] << 8);
          if (v) { v--; s[lo] = (uint8_t)v; s[lo + 1] = (uint8_t)(v >> 8); av->adv = 0; av->isFree = 0; break; } }
        if (t >= 8) { int y = t - 8;
          s[BR_FX_MOVER_LIVE + y] = 1;                                        // C1/7391-7393
          if (!s[BR_FX_MOVER_DONE + y]) { av->adv = 0; av->isFree = 0; break; }        // C1/7396-7399 -> C1/73A3
          s[BR_FX_MOVER_LIVE + y] = 0; s[BR_FX_MOVER_DONE + y] = 0;                     // C1/739B-739E
          if (tr) fprintf(stderr, "asc f%d rel=%d t%d WAIT-MOVE done (slot %d at %d,%d) op=%02X ip=%04X len=%d\n", h->frames, rel, t, y, s[BR_FX_OBJ_X + 2 * y], s[BR_FX_OBJ_Y + 2 * y], op, ip & 0xFFFF, len);
        } else if (t != 4) {                                      // C1/736D `CMP #04 / BNE`: track 4 has no mover -> C1/738C, done
          int c = h->ascRole[t];
          if (c >= 0 && c < 11) s[BR_MOVER_LIVE + c] = 1;                  // C1/7378-737A: the combatant stays live for CF/EFAF
          int busy = h->ascMvN[t] > 0 || h->ascFwdN[t] > 0 || h->ascHopOn[t]
                  || (c >= 0 && c < 11 && (s[BR_MOVER_MODE + c] == 3 || s[BR_MOVER_MODE + c] == 4 || s[BR_MOVER_MODE + c] == 5 || s[BR_MOVER_MODE + c] == 7)
                      && !s[BR_MOVER_DONE + c]);                       // C1/737D-7380: modes 3/4/5/7 keep $A19D themselves
          if (busy) { av->adv = 0; av->isFree = 0; break; }                 // -> C1/73A3
          if (c >= 0 && c < 11) { s[BR_MOVER_LIVE + c] = 0; s[BR_MOVER_DONE + c] = 0; }   // C1/7382-7385
        }
        av->isFree = 0; }                                             // C1/73A8: advance 1, no INC $A00F
      break; }
    case ASC_SHAKE: {                                            // `D8 xx yy zz`: the shake (C1/74B4 -> mover mode 6)
      int a3 = (ip + 3 < (uint32_t)romLen) ? CtRomByte(rom, 0x400000L, (long)(ip + 3)) : 0;
      int cs[11], nc = battleAscCmbs(h, t, cs);
      for (int i = 0; i < nc; i++) { int c = cs[i]; uint8_t* s = h->mem;
        s[BR_SHAKE_RADIUS + c] = (uint8_t)a1; s[BR_SHAKE_FLIP_PERIOD + c] = (uint8_t)a2; s[BR_SHAKE_TICKS_LEFT + c] = (uint8_t)(a3 + 1);
        s[BR_SHAKE_FLIP_COUNT + c] = 1; s[BR_SHAKE_AT_REST + c] = 1; s[BR_MOVER_RATE_RELOAD + c] = 1; s[BR_MOVER_RATE_COUNT + c] = 1; s[BR_MOVER_MODE + c] = 6; s[BR_MOVER_LIVE + c] = 1; }
      av->isFree = 0;
      break; }
    case ASC_TELEPORT_TO_XY: {                                   // `19 xx yy`: teleport to a literal point (C1/5611)
      if (t == 4) battleAscTeleportList(h, a1, a2);                 // (C1/563B: the list)
      else { if (t < 8) battleAscFootMark(h, h->ascRole[t]); battleFxPosScriptMark(h, t); battleAscSetPos(h, t, a1, a2);
        if (t >= 8) { h->mem[BR_FX_OBJ_X + 1 + 2 * (t - 8)] = 0; h->mem[BR_FX_OBJ_Y + 1 + 2 * (t - 8)] = 0; }
        else { int c = h->ascRole[t]; if (c >= 0 && c < 11) { h->mem[BR_FOOT_X + c] = (uint8_t)a1; h->mem[BR_FOOT_Y + c] = (uint8_t)a2; } } }
      av->isFree = 0;
      break; }
    case ASC_TELEPORT_TO_TARGET:                                 // teleport to resolve(a1) (C1/567D)
      if (t == 4 && battleAscResolve(h, t, a1, &gx, &gy)) { battleAscTeleportList(h, gx, gy); break; }   // (C1/563B: the list)
      if (battleAscResolve(h, t, a1, &gx, &gy)) { if (t < 8) battleAscFootMark(h, h->ascRole[t]); battleFxPosScriptMark(h, t); battleAscSetPos(h, t, gx, gy);
        if (t >= 8) { h->mem[BR_FX_OBJ_X + 1 + 2 * (t - 8)] = 0; h->mem[BR_FX_OBJ_Y + 1 + 2 * (t - 8)] = 0; }   // C1/565C, C1/5664
        }
      break;
    case ASC_TELEPORT_TO_STORED:                                 // teleport to the stored point (C1/566C)
      // `LDA $5D9E / STA $80 / LDA $5D9F / STA $81 / JMP C1/561F` -- the same place body ops 19 and 1B
      // end in, with the point taken from the store ($5D9E/$5D9F = $5D80[0x1E]/[0x1F]). C1/561F splits on the track
      // index -- < 8 writes the combatant's $1D0C/$1D23, >= 8 the effect object's $A240/$A250 -- as battleAscSetPos does.
      if (t == 4) { battleAscTeleportList(h, h->mem[BR_ASC_STORE + 0x1E], h->mem[BR_ASC_STORE + 0x1F]); break; }   // (C1/563B: the list)
      if (t < 8) battleAscFootMark(h, h->ascRole[t]);
      battleFxPosScriptMark(h, t);
      battleAscSetPos(h, t, h->mem[BR_ASC_STORE + 0x1E], h->mem[BR_ASC_STORE + 0x1F]);
      if (t >= 8) { h->mem[BR_FX_OBJ_X + 1 + 2 * (t - 8)] = 0; h->mem[BR_FX_OBJ_Y + 1 + 2 * (t - 8)] = 0; }     // C1/565C, C1/5664
      break;
    case ASC_SLIDE_TO_STORED: case ASC_HOP_TO_STORED: case ASC_DIP_TO_STORED: case ASC_BOUNCE_TO_STORED: {  // slide to the stored point
      // The same move ops with the stored point $5D9E/$5D9F as the target; the ROM shares the bodies: C1/4FD1 (op
      // 11) -> C1/4FED (op 12 past its resolve), C1/672E (op 99) -> C1/62AA (op 98's body), C1/674A (op 9B) ->
      // C1/6730. $8F is the hop's direction (CF/F149) and 99/9B's amplitude the stale $90 (battleAscHopArm); op 11
      // is mode 0, no hop. battle_tech_cyclone_choreography.md.
      int lx, ly; battleAscGetPos(h, t, &lx, &ly);
      gx = h->mem[BR_ASC_STORE + 0x1E]; gy = h->mem[BR_ASC_STORE + 0x1F];
      // These entries never store $90 (C1/672E `STZ $8F / LDA $5D9E ..` -> C1/62AA, past op 98's C1/629E `STA $90`;
      // C1/674A -> C1/6730; op 11's C1/4FD1): a track parked here re-stores nothing on its re-visits, so the mm of
      // an earlier 98/9A of the same track is dropped.
      h->ascMv90[t] = -1;
      h->mem[BR_RESOLVED_POINT_X] = (uint8_t)gx; h->mem[BR_RESOLVED_POINT_Y] = (uint8_t)gy;   // C1/4FD1-4FDA / C1/6730-6739: the pair, as a resolve's
      if (op == ASC_BOUNCE_TO_STORED) battleAscQuarterGoal(lx, ly, &gx, &gy);  // C1/62E4-62EF / C1/6425-6430 -> C1/6549
      if (op == ASC_SLIDE_TO_STORED && t == 4) { battleAscSlideArmList(h, gx, gy); break; }
      battleAscSlideArm(h, t, gx, gy);
      if (op == ASC_BOUNCE_TO_STORED) h->ascMvN[t] = (h->ascMvN[t] * 4) & 0xFF;  // C1/6319-6329 / C1/645B-646B: the count x 4
      if (op == ASC_SLIDE_TO_STORED && t >= 8) {                 // C1/50C2 `STA $A5B5,Y`: the 11/12 arm keeps the
        h->ascHead[t] = battleAtan2(lx, ly, gx, gy) & 0xFF;      //   bearing as the object's heading too
        battleAscHeadMirror(h, t); }                             //   (the byte C1/6E9A's FF-angle orbit reads back)
      if (op == ASC_SLIDE_TO_STORED) h->ascHopOn[t] = 0;
      else battleAscHopArm(h, t, lx, ly, gx, gy, h->ascScr90, op == ASC_DIP_TO_STORED);
      if (tr) fprintf(stderr, "asc f%d rel=%d t%d SLIDE-STORED (%d,%d)->(%d,%d) speed=%d n=%d\n",
                      h->frames, rel, t, lx, ly, gx, gy, h->ascSpeed[t], h->ascMvN[t]);
      h->ascMvOn[t] = 1; h->ascParkLen[t] = len; av->adv = 0;         // parked on the op, $A3A9 := its length
      break; }
    case ASC_SLIDE_TO_XY: {                                      // `10 xx yy`: op 11 with a literal point (C1/4FBF:
      int lx, ly; battleAscGetPos(h, t, &lx, &ly);               //   $A2B0/$A2B2 = xx/yy, $8E = 3, then C1/4FED)
      gx = a1; gy = a2;
      h->mem[BR_RESOLVED_POINT_X] = (uint8_t)gx; h->mem[BR_RESOLVED_POINT_Y] = (uint8_t)gy;   // C1/4FC2 / C1/4FC8
      h->ascMv90[t] = -1;                                        // (op 10 stores no $90 either: C1/4FBF)
      if (t == 4) { battleAscSlideArmList(h, gx, gy); break; }
      battleAscSlideArm(h, t, gx, gy);
      if (t >= 8) { h->ascHead[t] = battleAtan2(lx, ly, gx, gy) & 0xFF; battleAscHeadMirror(h, t); }   // C1/50C2: the bearing as its heading ($A5B5,Y)
      h->ascHopOn[t] = 0;
      if (tr) fprintf(stderr, "asc f%d rel=%d t%d SLIDE-XY (%d,%d)->(%d,%d) speed=%d n=%d\n",
                      h->frames, rel, t, lx, ly, gx, gy, h->ascSpeed[t], h->ascMvN[t]);
      h->ascMvOn[t] = 1; h->ascParkLen[t] = len; av->adv = 0;
      break; }
    case ASC_SLIDE_TO_TARGET: case ASC_HOP_TO_TARGET: case ASC_DIP_TO_TARGET: case ASC_BOUNCE_TO_TARGET: {  // slide to a resolved point (C1/6743 op 9A: $8F = 1, then 98's)
      int mode = (op == ASC_SLIDE_TO_TARGET) ? a1 : a2;          //   `12 tt` / `98 mm tt`
      // C1/629E `STA $90` precedes the resolve and the track split, and a parked 98/9A re-enters this very
      // handler every frame (C1/62C0 `LDA $A337,X / BEQ` is past it) -- so it re-stores $90 each frame too.
      h->ascMv90[t] = (op == ASC_SLIDE_TO_TARGET) ? -1 : a1;
      if (op != ASC_SLIDE_TO_TARGET) h->ascScr90 = a1;
      if (battleAscResolve(h, t, mode, &gx, &gy)) {
        if (op == ASC_SLIDE_TO_TARGET && t == 4) {
          battleAscSlideArmList(h, gx, gy);
          if (tr) fprintf(stderr, "asc f%d rel=%d t4 SLIDE-LIST ->(%d,%d)\n", h->frames, rel, gx, gy);
          break;
        }
        int lx, ly; battleAscGetPos(h, t, &lx, &ly);
        if (op == ASC_BOUNCE_TO_TARGET) battleAscQuarterGoal(lx, ly, &gx, &gy);  // C1/62E4-62EF / C1/6425-6430 -> C1/6549
        battleAscSlideArm(h, t, gx, gy);
        if (op == ASC_BOUNCE_TO_TARGET) h->ascMvN[t] = (h->ascMvN[t] * 4) & 0xFF;  // C1/6319-6329 / C1/645B-646B: the count x 4
        if (op == ASC_SLIDE_TO_TARGET && t >= 8) { h->ascHead[t] = battleAtan2(lx, ly, gx, gy) & 0xFF; battleAscHeadMirror(h, t); }  // C1/50C2
        if (op == ASC_SLIDE_TO_TARGET) h->ascHopOn[t] = 0;
        else battleAscHopArm(h, t, lx, ly, gx, gy, a1, op == ASC_DIP_TO_TARGET);
        if (tr) fprintf(stderr, "asc f%d rel=%d t%d SLIDE (%d,%d)->(%d,%d) speed=%d n=%d\n",
                        h->frames, rel, t, lx, ly, gx, gy, h->ascSpeed[t], h->ascMvN[t]);
        h->ascMvOn[t] = 1; h->ascParkLen[t] = len; av->adv = 0;    // parked on the op, $A3A9 := its length
        // No step on the arm frame: the first step is the mover's next tick.
      }
      break; }
    case ASC_FORWARD_UNTIL_BLOCKED:                              // walk forward until the arena stops it (C1/6751)
      // Not ported: track 4's arm (C1/67E2-6880) walks every member of the $A018 list at once, each with its own
      // $A337 -- per-combatant state these per-track fields do not have. It is traced and skipped.
      if (t == 4) { battleAiTraceUnknown(h, "anim-op-A2-track4", (uint8_t)op); break; }
      /* fall through */
    case ASC_FORWARD: case ASC_FORWARD_STOP_IF_BLOCKED: {        // move forward along the stored heading
      // C1/69C3 / C1/6AF0: `$A639[obj] = dd` (the pass count), `$A34A[obj] = $A5AA[obj]` (the heading op
      // 0x76 stored), `$A35D/$A370[obj]` latch the start, `$A337[obj] = 1` = moving. The travel is the polar
      // mover (CF/F9C2: pos = base + trigMul(bearing, phase)), the phase advancing by the op-08..0F speed once
      // per pass (battleAscFwdService).
      int lx, ly; battleAscGetPos(h, t, &lx, &ly);
      h->ascFwdX[t] = lx; h->ascFwdY[t] = ly;                    // $A35D/$A370 := the live position
      h->ascFwdN[t] = (op == ASC_FORWARD_UNTIL_BLOCKED) ? 0xFF : a1;  // $A639 := dd (A2: FF, C1/6796 `DEC A`)
      h->ascFwdAcc[t] = 0; h->ascFwdDone[t] = 0;                 // $A311 := 0, $A19D := 0
      h->ascFwdOp[t] = op;
      h->ascDiv[t] = 1;                                          // C1/6AB5 / C1/6C73: `LDA #01 / STA $A2F6,Y`
      // The arm also stamps the object's facing from the heading (C1/69F1 / C1/6B1E:
      // `LDA $A5AA,Y / TAX / LDA $C0F700,X / STA $96DB,Y`).
      { int c2 = h->ascRole[t];
        if (c2 >= 0 && c2 < 11) battleAscSetFacing(h, c2, ctBattleFaceTab[h->ascHead[t] & 0xFF]);
        if (t < 8 && c2 >= 0 && c2 < 11) h->mem[BR_MOVER_HEADING + c2] = (uint8_t)h->ascHead[t]; }   // C1/69EA-69ED `$A34A,Y = $A5AA,Y`
      if (t >= 8) {                                              // the effect arm C1/6AA7-6AB2 / C1/6C65-6C70:
        int o = t - 8; uint8_t* s = h->mem;
        s[BR_FX_OBJ_HEADING + o] = (uint8_t)h->ascHead[t];                  //   `$A355,Y = $A5B5,Y`, `$A230,Y = C0:F700[..]`
        s[BR_FX_OBJ_FACING + o] = ctBattleFaceTab[h->ascHead[t] & 0xFF];
        s[BR_FX_MOVER_STEPS + o] = (uint8_t)h->ascFwdN[t];                  //   C1/6AA1-6AA4 / C1/68AC-68AD (A2: FF)
        s[BR_FX_MOVER_RATE_COUNT + o] = 1; s[BR_FX_OBJ_MOVER_MODE + o] = 2;                    //   C1/6AB5-6ABB
        s[BR_FX_MOVER_DISTANCE + o] = 0; s[BR_FX_MOVER_DONE + o] = 0;                    //   C1/6ABE-6AC2
        s[BR_FX_MOVER_BASE_X + o] = s[BR_FX_OBJ_X + 2 * o]; s[BR_FX_MOVER_BASE_Y + o] = s[BR_FX_OBJ_Y + 2 * o];   // C1/6AC5-6AD1
        s[BR_FX_MOVER_LIVE + o] = 1;                                       //   C1/6AD4-6AD6 (the tick itself is the track's:
      }                                                          //   battleAscMoverFrame, battleAscFwdService)
      if (tr) fprintf(stderr, "asc f%d rel=%d t%d FWD%s n=%d speed=%d rate=%d head=%02X from=(%d,%d)\n",
                      h->frames, rel, t, op == ASC_FORWARD_UNTIL_BLOCKED ? "-A2" : "", h->ascFwdN[t], h->ascSpeed[t], h->ascRate[t],
                      h->ascHead[t], lx, ly);
      if (op != ASC_FORWARD) battleAscA9Revisit(h, t, rel, tr);   // C1/6B43 BRA -> 6B46 / A2's fall into C1/679A,
                                                                 //   C1/68BF: the arm's own visit
      if (h->ascFwdN[t] > 0) { h->ascParkLen[t] = len; av->adv = 0; h->ascFwdOn[t] = 1; }   // parked on the op (C1/6A27 ->
      else if (t >= 8) h->mem[BR_FX_MOVER_LIVE + (t - 8)] = 0;             //   C1/6AE6 `LDA #00`); stopped at once: C1/6CE4
      break; }
    default: return 0;
  }
  return 1;
}

// The curved ways: the orbit, the ellipse, the arcs, the homing move.
static int battleAscOpCurve(CtBattleHost* h, CtAscVisit* av) {
  const int rel = av->rel;
  const int t = av->t;
  const uint8_t* const rom = av->rom;
  const long romLen = av->romLen;
  const int tr = av->tr;
  const uint32_t ip = av->ip;
  const int op = av->op;
  int a1 = av->a1;
  int a2 = av->a2;
  int gx = 0, gy = 0;
  switch (op) {
    case ASC_ORBIT_TARGET: case ASC_ORBIT_STORED: case ASC_ELLIPSE_TARGET: case ASC_ELLIPSE_STORED: {  // C1 a b c: the orbit (C1/6F31 -> C1/6D10, effect arm C1/6E8F)
      // The family (battle_asc_ops_orbit_shake_offsets.md sec. 2): C0 tt a b c / C2 tt a b c take the centre from
      // resolve(tt) (C1/6CF3 / C1/6F53, `JSR C1/762E`, advance 5), C1 a b c / C3 a b c from the stored point
      // $5D9E/$5D9F (advance 4); C0/C1 arm mover mode 3 (the orbit), C2/C3 mode 5 (the ellipse: the sine term's radius
      // halved; on an effect object also its depth against combatant $AB4F). All four land in C1/6D14's split.
      int two = (op == ASC_ORBIT_TARGET || op == ASC_ELLIPSE_TARGET), omode = (op <= ASC_ORBIT_STORED) ? 3 : 5;
      int oA = (ip + 1 + two < (uint32_t)romLen) ? CtRomByte(rom, 0x400000L, (long)(ip + 1 + two)) : 0;
      int oB = (ip + 2 + two < (uint32_t)romLen) ? CtRomByte(rom, 0x400000L, (long)(ip + 2 + two)) : 0;
      int oC = (ip + 3 + two < (uint32_t)romLen) ? CtRomByte(rom, 0x400000L, (long)(ip + 3 + two)) : 0;
      { uint8_t* s = h->mem;
        if (two) { if (battleAscResolve(h, t, a1, &gx, &gy)) { s[BR_RESOLVED_POINT_X] = (uint8_t)gx; s[BR_RESOLVED_POINT_Y] = (uint8_t)gy; } }   // C1/762E
        else     { s[BR_RESOLVED_POINT_X] = s[BR_ASC_STORED_POINT]; s[BR_RESOLVED_POINT_Y] = s[BR_ASC_STORED_POINT + 1]; }                                                 // C1/6F40-6F49
        if (t == 4) {                                            // C1/6DC7: every target of the list
          int cs[11], nc = battleAscCmbs(h, t, cs), live = -1;
          for (int i = 0; i < nc; i++) if (s[BR_MOVER_LIVE + cs[i]]) { live = i; break; }
          if (live < 0) {                                        //   the arm: each target (b = FF becomes the first's $A5AA)
            for (int i = 0; i < nc; i++) battleAscOrbitCmbArm(h, cs[i], oA, &oB, oC, omode);
            av->adv = 0; av->isFree = 0; break;
          }
          int n = 0;                                             // C1/6E69: done targets get $A337 = 0, counted
          for (int i = 0; i < nc; i++) if (s[BR_MOVER_DONE + cs[i]]) { s[BR_MOVER_LIVE + cs[i]] = 0; n++; }
          if (n) { av->adv = 0; av->isFree = 0; }                        //   any done -> park; none -> advance (the ROM's literal
          else av->isFree = 0;                                       //   branch, sec. 2)
          break;
        }
        if (t < 8) {                                             // C1/6D25: one combatant
          int c = h->ascRole[t];
          if (c < 0 || c >= 11) break;
          if (s[BR_MOVER_LIVE + c]) {                                   // C1/6DB8 revisit
            if (!s[BR_MOVER_DONE + c]) { av->adv = 0; av->isFree = 0; break; }  //   not done: park
            s[BR_MOVER_LIVE + c] = 0; av->isFree = 0; break;                //   done: C1/6F2C advance
          }
          battleAscOrbitCmbArm(h, c, oA, &oB, oC, omode);
          if (tr) fprintf(stderr, "asc f%d rel=%d t%d ORBIT-CMB cmb%d mode=%d a=%02X b=%02X c=%02X centre=(%d,%d)\n",
                          h->frames, rel, t, c, omode, oA, oB, oC, s[BR_RESOLVED_POINT_X], s[BR_RESOLVED_POINT_Y]);
          av->adv = 0; av->isFree = 0; break;
        }
      }
      a1 = oA; a2 = oB;                                          // the effect arm below reads a1 = a, a2 = b, ip + 3 = c
      // C1/6F31 -> C1/6E8F for a track >= 8 (Y = $A2B6 = track - 8). Arm while `$A342,Y` = 0: the centre
      // $AA7F/$AA92, the angle $AAA5 and step $AADE (by a's bit 7 and the speed $A32F,Y), the radius $AAF1, mode
      // $A878 = 3, the count $AAC3 = ($40 * c) / speed, `$A342 = 1`, and the op stays (C1/6F27). Revisit
      // (C1/6F1A): `$A1E0,X` set -> `STZ $A342,X`, advance 4 (C1/6F2C). A combatant track took C1/6D25 above.
      // battle_effect_orbit.md.
      { int y = t - 8, x2 = y * 2; uint8_t* s = h->mem;
        if (s[BR_FX_MOVER_LIVE + y]) {                                        // C1/6E92 BNE -> C1/6F1A
          if (!s[BR_FX_MOVER_DONE + y]) { av->adv = 0; av->isFree = 0; break; }       //   C1/6F1D BEQ -> C1/6F27: stay, the frame spent
          s[BR_FX_MOVER_LIVE + y] = 0;                                        //   C1/6F22 STZ $A342,X -> C1/6F2C: advance by $8E
          if (tr) fprintf(stderr, "asc f%d rel=%d t%d ORBIT-end at=(%d,%d)\n", h->frames, rel, t, s[BR_FX_OBJ_X + x2], s[BR_FX_OBJ_Y + x2]);
          break;
        }
        int a3 = oC;
        int bb = (a2 == 0xFF) ? s[BR_FX_OBJ_MOVE_HEADING + y] : a2;                 // C1/6E9A-6EA3
        int speed = h->ascSpeed[t] & 0xFF;                          // $A32F,Y (CC/F4BC[op-8])
        s[BR_FX_MOVER_SPEED + y] = (uint8_t)speed; s[BR_FX_MOVER_RATE_RELOAD + y] = (uint8_t)(h->ascRate[t] & 0xFF);   // the slot's own copies
        s[BR_FX_ORBIT_CENTRE_X + y] = s[BR_RESOLVED_POINT_X]; s[BR_FX_ORBIT_CENTRE_Y + y] = s[BR_RESOLVED_POINT_Y];       // C1/6EA5-6EAE the centre
        if (!(a1 & 0x80)) { s[BR_FX_OBJ_ORBIT_ANGLE + y] = (uint8_t)(bb - speed); s[BR_FX_ORBIT_ANGLE_STEP + y] = (uint8_t)speed; }        // C1/6EB5-6EC1
        else              { s[BR_FX_OBJ_ORBIT_ANGLE + y] = (uint8_t)(bb + speed); s[BR_FX_ORBIT_ANGLE_STEP + y] = (uint8_t)(-speed); }     // C1/6EC6-6ED5
        s[BR_FX_ORBIT_RADIUS + y] = (uint8_t)(a1 & 0x7F);                       // C1/6ED8-6EDC
        s[BR_FX_MOVER_RATE_COUNT + y] = 1;                                          // C1/6EDF-6EE1
        s[BR_FX_OBJ_MOVER_MODE + y] = (uint8_t)omode;                             // C1/6EE4-6EE6 ($8F: 3 from C1/6D10, 5 from C2/C3)
        s[BR_FX_MOVER_DONE + y] = 0;                                          // C1/6EE9-6EEA
        { unsigned prod = (unsigned)((0x40 * a3) & 0xFFFF);         // C1/6EEE-6EF6: $AF = $40 * c (C1/0089)
          unsigned q = speed ? (prod / (unsigned)speed) : 0xFFFF;    // C1/6EF9-6F02: / $A32F,Y (C1/00D7; x/0 = FFFF)
          s[BR_FX_ORBIT_COUNT + x2] = (uint8_t)q; s[BR_FX_ORBIT_COUNT + 1 + x2] = (uint8_t)(q >> 8); }   // C1/6F05-6F0F
        s[BR_FX_MOVER_LIVE + y] = 1;                                          // C1/6F13-6F15
        if (tr) fprintf(stderr, "asc f%d rel=%d t%d ORBIT op=%02X a=%02X b=%02X c=%02X centre=(%d,%d) r=%d angle=%02X step=%02X count=%d speed=%d mode=%d\n",
                        h->frames, rel, t, op, a1, a2, a3, s[BR_FX_ORBIT_CENTRE_X + y], s[BR_FX_ORBIT_CENTRE_Y + y], s[BR_FX_ORBIT_RADIUS + y], s[BR_FX_OBJ_ORBIT_ANGLE + y], s[BR_FX_ORBIT_ANGLE_STEP + y],
                        s[BR_FX_ORBIT_COUNT + x2] | (s[BR_FX_ORBIT_COUNT + 1 + x2] << 8), speed, s[BR_FX_OBJ_MOVER_MODE + y]);
        av->adv = 0; av->isFree = 0; }                                      // C1/6F27 `LDA #00 / JMP C1/75BB`: parked
      break; }
    case ASC_ARC_TO_TARGET: {                                   // D2 tt: the hop-slide to resolve(tt) (C1/705A, mover mode 4)
      // C1/705A: resolve(tt) -> $A2B0/$A2B2 (C1/762E); a track >= 8 takes C1/7138 (the scratch object $A2B6),
      // track 4 nothing (C1/7135), else the combatant $A014[track]. C1/0222's bearing and C1/6671's arc (steps
      // $A880/$A882, the midpoint $AAF9/$AAFA raised by 0x40, $AAFC = 0x24), then the mover's arm, mode 4.
      // C1/7209: advance 2. battle_effect_orbit.md.
      { uint8_t* s = h->mem; int gx, gy;
        if (t == 4) break;                                          // C1/706A-706E -> C1/7135
        if (!battleAscResolve(h, t, a1, &gx, &gy)) { if (tr) fprintf(stderr, "asc f%d rel=%d t%d D2 tt=%02X unresolved -- inert\n", h->frames, rel, t, a1); break; }
        s[BR_RESOLVED_POINT_X] = (uint8_t)gx; s[BR_RESOLVED_POINT_Y] = (uint8_t)gy;             // C1/762E's stores
        int lx, ly; battleAscGetPos(h, t, &lx, &ly); lx &= 0xFF; ly &= 0xFF;
        int speed = h->ascSpeed[t] & 0xFF;
        unsigned sx, sy; battleLaw6671(s, lx, ly, gx & 0xFF, gy & 0xFF, &sx, &sy);   // C1/6671
        sx = (sx * (unsigned)speed) & 0xFFFF; sy = (sy * (unsigned)speed) & 0xFFFF;  // C1/00A7 x2 (the low 16 bits)
        if (t >= 8) { int y = t - 8, x2 = y * 2, x4 = y * 4; int db = battleAtan2(lx, ly, gx & 0xFF, gy & 0xFF) & 0xFF;   // C1/7159 (C1/0222)
          s[BR_FX_OBJ_X + x2] = (uint8_t)lx; s[BR_FX_OBJ_Y + x2] = (uint8_t)ly;    // the object's own position, as C1/713F reads it
          s[BR_FX_MOVER_BASE_X + y] = (uint8_t)lx; s[BR_FX_MOVER_BASE_Y + y] = (uint8_t)ly;      // C1/7144 / C1/714C
          s[BR_FX_MOVER_SPEED + y] = (uint8_t)speed; s[BR_FX_MOVER_RATE_RELOAD + y] = (uint8_t)(h->ascRate[t] & 0xFF);   // the slot's own copies
          wr16(s, BR_FX_HOP_HEIGHT_ONCE + x2, 0);                                      // C1/7195-7198
          s[BR_FX_OBJ_HEADING + y] = (uint8_t)db; s[BR_FX_OBJ_FACING + y] = ctBattleFaceTab[db];   // C1/71AA-71B4
          s[BR_FX_MOVER_GOAL_X + y] = s[BR_RESOLVED_POINT_X]; s[BR_FX_MOVER_GOAL_Y + y] = s[BR_RESOLVED_POINT_Y];        // C1/71B7-71C0
          s[BR_FX_MOVER_RATE_COUNT + y] = 1; s[BR_FX_OBJ_MOVER_MODE + y] = 4; s[BR_FX_MOVER_DONE + y] = 0; s[BR_FX_MOVER_ARRIVAL_LATCH + y] = 0;   // C1/71C3-71D1
          wr16(s, BR_FX_MOVER_STEP_X + x2, sx); wr16(s, BR_FX_MOVER_STEP_Y + x2, sy); wr16(s, BR_FX_HOP_DECEL + x2, 0xFF);   // C1/71DB-71E9
          wr16(s, BR_FX_HOP_VELOCITY + x4, 0x7FFF); wr16(s, BR_FX_HOP_VELOCITY_RESET + x2, 0x7FFF); wr16(s, BR_FX_HOP_VELOCITY + 2 + x4, 0);   // C1/71EC-71F5
          wr16(s, BR_FX_MOVER_SLIDE_X + x2, 0); wr16(s, BR_FX_MOVER_SLIDE_Y + x2, 0); wr16(s, BR_FX_HOP_HEIGHT + x4, 0); wr16(s, BR_FX_HOP_HEIGHT + 2 + x4, 0); wr16(s, BR_FX_HOP_PHASE + x2, 0);   // C1/71F8-7204
          if (tr) fprintf(stderr, "asc f%d rel=%d t%d HOPSLIDE tt=%02X from=(%d,%d) to=(%d,%d) mid=(%d,%d) step=%04X/%04X speed=%d AAFC=%d\n",
                          h->frames, rel, t, a1, lx, ly, gx & 0xFF, gy & 0xFF, s[BR_HOP_MIDPOINT_X], s[BR_HOP_MIDPOINT_Y], sx, sy, speed, rd16(s, BR_ASC_D4_TIMER));
        } else { int c = h->ascRole[t]; if (c < 0 || c >= 11) break; int x2 = c * 2, x4 = c * 4;
          s[BR_FOOT_X + c] = (uint8_t)lx; s[BR_FOOT_Y + c] = (uint8_t)ly;      // the combatant's position, as C1/7078 reads it
          s[BR_MOVER_BASE_X + c] = (uint8_t)lx; s[BR_MOVER_BASE_Y + c] = (uint8_t)ly;      // C1/707D / C1/7085
          s[BR_MOVER_RATE_RELOAD + c] = (uint8_t)(h->ascRate[t] & 0xFF);              // the mover's reload
          wr16(s, BR_HOP_HEIGHT_ONCE + x2, 0);                                      // C1/70CC-70CF
          s[BR_MOVER_GOAL_X + c] = s[BR_RESOLVED_POINT_X]; s[BR_MOVER_GOAL_Y + c] = s[BR_RESOLVED_POINT_Y];        // C1/70E0-70E9
          s[BR_MOVER_RATE_COUNT + c] = 1; s[BR_MOVER_MODE + c] = 4; s[BR_MOVER_DONE + c] = 0; s[BR_MOVER_ARRIVAL_LATCH + c] = 0;   // C1/70EC-70FA
          wr16(s, BR_MOVER_STEP_X + x2, sx); wr16(s, BR_MOVER_STEP_Y + x2, sy); wr16(s, BR_HOP_DECEL + x2, 0xFF);   // C1/7104-7112
          wr16(s, BR_HOP_VELOCITY + x4, 0x7FFF); wr16(s, BR_HOP_VELOCITY_RESET + x2, 0x7FFF); wr16(s, BR_HOP_VELOCITY + 2 + x4, 0);   // C1/7115-711E
          wr16(s, BR_MOVER_SLIDE_X + x2, 0); wr16(s, BR_MOVER_SLIDE_Y + x2, 0); wr16(s, BR_HOP_HEIGHT + x4, 0); wr16(s, BR_HOP_HEIGHT + 2 + x4, 0); wr16(s, BR_HOP_PHASE + x2, 0);   // C1/7121-712D
          if (tr) fprintf(stderr, "asc f%d rel=%d t%d HOPSLIDE cmb%d tt=%02X from=(%d,%d) to=(%d,%d) mid=(%d,%d) step=%04X/%04X speed=%d AAFC=%d\n",
                          h->frames, rel, t, c, a1, lx, ly, gx & 0xFF, gy & 0xFF, s[BR_HOP_MIDPOINT_X], s[BR_HOP_MIDPOINT_Y], sx, sy, speed, rd16(s, BR_ASC_D4_TIMER));
        } }
      break; }
    case ASC_SLIDE_TO_ARC_MIDPOINT: {                           // D3: the slide to the midpoint $AAF9/$AAFA (C1/720E)
      // C1/720E: $A2B0/$A2B2 = $AAF9/$AAFA; track 4 nothing (C1/7241); a combatant: C1/5135's slide arm, `STZ
      // $A337,X` and C1/7313 with $A324,X; a scratch object (C1/7244): the same arm on its own fields (C1/0222,
      // C1/65BA, the count $ABF6 = dominant / $A32F,Y), mode 0, then C1/7313 with `LDA $A32F,X` -- X is the slot *
      // 2 there (C1/72E3), read as the ROM reads it. C1/730E: advance 1. battle_effect_orbit.md.
      { uint8_t* s = h->mem;
        s[BR_RESOLVED_POINT_X] = s[BR_HOP_MIDPOINT_X]; s[BR_RESOLVED_POINT_Y] = s[BR_HOP_MIDPOINT_Y];                    // C1/720E-7217
        if (t == 4) break;                                          // C1/7224-7228 -> C1/7241
        int gx = s[BR_RESOLVED_POINT_X], gy = s[BR_RESOLVED_POINT_Y];
        int lx, ly; battleAscGetPos(h, t, &lx, &ly); lx &= 0xFF; ly &= 0xFF;
        if (t >= 8) { int y = t - 8, x2 = y * 2;
          s[BR_FX_OBJ_X + x2] = (uint8_t)lx; s[BR_FX_OBJ_Y + x2] = (uint8_t)ly;
          int db = battleAtan2(lx, ly, gx, gy) & 0xFF;                  // C1/725E (C1/0222)
          unsigned ux, uy; int dom = battleLaw65BA(s, lx, ly, gx, gy, &ux, &uy);   // C1/7261 (C1/65BA: $A880/$A882, $AAFE)
          int speed = s[BR_FX_MOVER_SPEED + y] = (uint8_t)(h->ascSpeed[t] & 0xFF); s[BR_FX_MOVER_RATE_RELOAD + y] = (uint8_t)(h->ascRate[t] & 0xFF);
          unsigned q = speed ? ((unsigned)dom / (unsigned)speed) : 0xFFFF;   // C1/7267-727E (C1/00D7, x/0 = FFFF)
          s[BR_FX_MOVER_STEPS_LEFT + y] = (uint8_t)q;                                   // C1/7281-7283
          wr16(s, BR_MOVE_LAW_X, (ux * (unsigned)speed) & 0xFFFF); wr16(s, BR_MOVE_LAW_Y, (uy * (unsigned)speed) & 0xFFFF);   // C1/7286-72B2 (C1/00A7)
          s[BR_FX_OBJ_HEADING + y] = (uint8_t)db; s[BR_FX_OBJ_MOVE_HEADING + y] = (uint8_t)db; s[BR_FX_OBJ_FACING + y] = ctBattleFaceTab[db];   // C1/72B7-72C4
          s[BR_FX_MOVER_GOAL_X + y] = s[BR_RESOLVED_POINT_X]; s[BR_FX_MOVER_GOAL_Y + y] = s[BR_RESOLVED_POINT_Y];        // C1/72C7-72D0
          s[BR_FX_MOVER_RATE_COUNT + y] = 1; s[BR_FX_OBJ_MOVER_MODE + y] = 0; s[BR_FX_MOVER_DISTANCE + y] = 0; s[BR_FX_MOVER_DONE + y] = 0;   // C1/72D3-72DF
          s[BR_FX_MOVER_BASE_X + y] = s[BR_FX_OBJ_X + x2]; s[BR_FX_MOVER_BASE_Y + y] = s[BR_FX_OBJ_Y + x2];   // C1/72E5-72EE
          wr16(s, BR_FX_MOVER_STEP_X + x2, rd16(s, BR_MOVE_LAW_X)); wr16(s, BR_FX_MOVER_STEP_Y + x2, rd16(s, BR_MOVE_LAW_Y));   // C1/72F3-72FC
          wr16(s, BR_FX_MOVER_SLIDE_X + x2, 0); wr16(s, BR_FX_MOVER_SLIDE_Y + x2, 0);              // C1/72FF-7303
          battleLaw7313(s, s[BR_FX_MOVER_SPEED + x2]);                             // C1/7308-730B (`LDA $A32F,X`, X = slot * 2)
          if (tr) fprintf(stderr, "asc f%d rel=%d t%d SLIDE-MID to=(%d,%d) n=%d step=%04X/%04X AAFC=%d AAFE=%d\n",
                          h->frames, rel, t, gx, gy, s[BR_FX_MOVER_STEPS_LEFT + y], rd16(s, BR_FX_MOVER_STEP_X + x2), rd16(s, BR_FX_MOVER_STEP_Y + x2), rd16(s, BR_ASC_D4_TIMER), rd16(s, BR_ASC_D5_TIMER));
        } else { int c = h->ascRole[t]; if (c < 0 || c >= 11) break;
          battleAscSlideArm(h, t, gx, gy);                              // C1/5135 (the 11/12 arm)
          { int dx = (gx - lx) & 0xFF, dy = (gy - ly) & 0xFF;             // C1/65BA's `STA $AAFE`: the dominant distance
            if (dx & 0x80) dx = (-dx) & 0xFF; if (dy & 0x80) dy = (-dy) & 0xFF;
            s[BR_ASC_D5_TIMER] = (uint8_t)((dx >= dy) ? dx : dy); }
          s[BR_MOVER_LIVE + c] = 0;                                            // C1/7235
          battleLaw7313(s, h->ascSpeed[t] & 0xFF);                      // C1/7238-723B (`LDA $A324,X`)
          if (tr) fprintf(stderr, "asc f%d rel=%d t%d SLIDE-MID cmb%d to=(%d,%d) n=%d AAFC=%d AAFE=%d\n",
                          h->frames, rel, t, c, gx, gy, h->ascMvN[t], rd16(s, BR_ASC_D4_TIMER), rd16(s, BR_ASC_D5_TIMER));
        } }
      break; }
    case ASC_HOMING_TO_TARGET: {                                 // `15 hh tt`: the homing move (C1/521C, mover mode 7)
      // Every visit runs the handler from the top (`$82 = hh`, resolve(tt) -> $A2B0/$A2B2 by C1/762E, `$8E = 3`).
      // Arm (not moving, $A337 | $A342 clear): C1/0222's bearing, the start heading into $AC11 | $AC1C, C1/53B0's
      // turn direction into $AC37 | $AC42, mode 7, the goal = the point, moving := 1, and the op parks (C1/53A6);
      // an effect object's arm also zeroes its position's high bytes (C1/534B-534E). Revisit: done ($A19D | $A1E0)
      // -> moving := 0, advance 3 (C1/53AB). Track 4 arms the whole $A018 list (C1/52A7-5330).
      // battle_asc_ops_orbit_shake_offsets.md.
      uint8_t* s = h->mem;
      av->isFree = 0; av->adv = 0;
      if (!battleAscResolve(h, t, a2, &gx, &gy)) {
        if (tr) fprintf(stderr, "asc f%d rel=%d t%d op 15 tt=%02X unresolved -- inert\n", h->frames, rel, t, a2);
        av->adv = 1; break;
      }
      if (t >= 8) {
        int o = t - 8, x2 = o * 2;
        if (s[BR_FX_MOVER_LIVE + o]) {                                     // C1/5399
          if (s[BR_FX_MOVER_DONE + o]) { s[BR_FX_MOVER_LIVE + o] = 0; av->adv = 1;
            if (tr) fprintf(stderr, "asc f%d rel=%d t%d HOMING-end at=(%d,%d)\n", h->frames, rel, t, s[BR_FX_OBJ_X + x2], s[BR_FX_OBJ_Y + x2]); }
          break;
        }
        int lx = s[BR_FX_OBJ_X + x2], ly = s[BR_FX_OBJ_Y + x2];            // C1/533E-5349
        s[BR_FX_OBJ_X + 1 + x2] = 0; s[BR_FX_OBJ_Y + 1 + x2] = 0;                  // C1/534B-534E
        int db = battleAtan2(lx, ly, gx, gy) & 0xFF;             // C1/535B
        int hd = (a1 == 0xFF) ? s[BR_FX_OBJ_MOVE_HEADING + o] : a1;              // C1/535E-5364
        s[BR_FX_HOMING_HEADING + o] = (uint8_t)hd;                             // C1/5367
        s[BR_FX_HOMING_TURN_DIR + o] = (uint8_t)battleOp15TurnDir(hd, db);      // C1/536C-536F
        s[BR_FX_MOVER_RATE_COUNT + o] = 1; s[BR_FX_OBJ_MOVER_MODE + o] = 7;                    // C1/5372-5379
        s[BR_FX_MOVER_DISTANCE + o] = 0; s[BR_FX_MOVER_DONE + o] = 0; s[BR_FX_HOMING_LOCKED + o] = 0; // C1/537C-5383
        s[BR_FX_MOVER_GOAL_X + o] = (uint8_t)gx; s[BR_FX_MOVER_GOAL_Y + o] = (uint8_t)gy;   // C1/5386-538F
        s[BR_FX_MOVER_LIVE + o] = 1;                                       // C1/5392-5394 (speed / rate: $A32F / $A309 as the
                                                                 //   last speed op on this slot left them, C1/4FAC)
        h->ascScrX[t] = lx; h->ascScrY[t] = ly;
        if (tr) fprintf(stderr, "asc f%d rel=%d t%d HOMING from=(%d,%d) to=(%d,%d) head=%02X bear=%02X dir=%d speed=%d\n",
                        h->frames, rel, t, lx, ly, gx, gy, hd, db, s[BR_FX_HOMING_TURN_DIR + o], s[BR_FX_MOVER_SPEED + o]);
        break;
      }
      { int cs[11], nc = 0;
        if (t == 4) nc = battleAscCmbs(h, t, cs);
        else if (h->ascRole[t] >= 0 && h->ascRole[t] < 11) cs[nc++] = h->ascRole[t];
        if (!nc) { av->adv = 1; break; }
        int i = 0;
        for (; i < nc; i++) {                                      // the arm loop (C1/5241 / C1/52AB): up to a member
          int c = cs[i];                                           //   that is already moving
          if (s[BR_MOVER_LIVE + c]) break;
          int lx = BT_LIVEX(h, c) & 0xFF, ly = BT_LIVEY(h, c) & 0xFF;   // C1/5246-524E
          int db = battleAtan2(lx, ly, gx, gy) & 0xFF;             // C1/525A
          int hd = (a1 == 0xFF) ? s[BR_HEADING + c] : a1;              // C1/525D-5263
          s[BR_HOMING_HEADING + c] = (uint8_t)hd;                             // C1/5266
          s[BR_HOMING_TURN_DIR + c] = (uint8_t)battleOp15TurnDir(hd, db);      // C1/526B-526E
          s[BR_MOVER_RATE_COUNT + c] = 1; s[BR_MOVER_MODE + c] = 7;                    // C1/5271-5278
          s[BR_MOVER_DISTANCE + c] = 0; s[BR_MOVER_DONE + c] = 0; s[BR_HOMING_LOCKED + c] = 0; // C1/527B-5282
          s[BR_MOVER_GOAL_X + c] = (uint8_t)gx; s[BR_MOVER_GOAL_Y + c] = (uint8_t)gy;   // C1/5285-528E
          s[BR_MOVER_LIVE + c] = 1;                                       // C1/5291-5293
          s[BR_FOOT_X + c] = (uint8_t)lx; s[BR_FOOT_Y + c] = (uint8_t)ly;
          if (tr) fprintf(stderr, "asc f%d rel=%d t%d HOMING cmb%d from=(%d,%d) to=(%d,%d) head=%02X bear=%02X dir=%d speed=%d\n",
                          h->frames, rel, t, c, lx, ly, gx, gy, hd, db, s[BR_HOMING_TURN_DIR + c], s[BR_MOVER_SPEED + c]);
        }
        if (i < nc) {                                            // the revisit (C1/5298 / C1/530E) from that member on:
          int still = 0;                                         //   done -> not moving, else counted
          for (; i < nc; i++) { int c = cs[i]; if (s[BR_MOVER_DONE + c]) s[BR_MOVER_LIVE + c] = 0; else still++; }
          if (!still) av->adv = 1;                                   // C1/53AB: advance by $8E = 3
        }
      }
      break; }
    default: return 0;
  }
  return 1;
}

// Where and how the next move goes: the stored points, the heading, the speed, an object bound to another.
static int battleAscOpAim(CtBattleHost* h, CtAscVisit* av) {
  const int rel = av->rel;
  const int t = av->t;
  const uint8_t* const rom = av->rom;
  const long romLen = av->romLen;
  const int tr = av->tr;
  const uint32_t ip = av->ip;
  const int op = av->op;
  int a1 = av->a1;
  int a2 = av->a2;
  int gx = 0, gy = 0;
  switch (op) {
    case ASC_SET_STORED_POINT_TOWARD: {                         // D7 nn tt: store the point nn steps toward resolve(tt) (C1/740B)
      // C1/740B: $8E = nn, resolve(tt) -> $A2B0/$A2B2; the position of the combatant (track 4: nothing, C1/7445) or the scratch
      // object; C1/7468: C1/65BA (unit steps $A880/$A882, |dx| $DE, |dy| $E0, $8C = the Y-dominant flag, $AAFE = the
      // dominant), nn >= the dominant distance -> $5D9E/$5D9F = 0, else $80/$82 += the steps nn times (an 8-bit `DEC $8E /
      // BNE`: nn = 0 runs 256) and $5D9E/$5D9F = the position + the high bytes. C1/7463 `LDA #03`: advance 3.
      { uint8_t* s = h->mem; int gx, gy;
        if (t == 4) break;
        if (!battleAscResolve(h, t, a2, &gx, &gy)) { if (tr) fprintf(stderr, "asc f%d rel=%d t%d D7 tt=%02X unresolved -- inert\n", h->frames, rel, t, a2); break; }
        s[BR_RESOLVED_POINT_X] = (uint8_t)gx; s[BR_RESOLVED_POINT_Y] = (uint8_t)gy;
        int lx, ly; battleAscGetPos(h, t, &lx, &ly); lx &= 0xFF; ly &= 0xFF;
        unsigned ux, uy; battleLaw65BA(s, lx, ly, gx & 0xFF, gy & 0xFF, &ux, &uy);   // C1/7468
        int dx = (gx - lx) & 0xFF, dy = (gy - ly) & 0xFF;
        if (dx & 0x80) dx = (-dx) & 0xFF; if (dy & 0x80) dy = (-dy) & 0xFF;
        int dom = (dx >= dy) ? dx : dy;                                 // $8C clear -> $DE, set -> $E0
        if (a1 >= dom) { s[BR_ASC_STORED_POINT] = 0; s[BR_ASC_STORED_POINT + 1] = 0; }                // C1/746F-7483
        else { unsigned ax = 0, ay = 0; int n = a1;
          do { ax = (ax + ux) & 0xFFFF; ay = (ay + uy) & 0xFFFF; n = (n - 1) & 0xFF; } while (n);   // C1/748B-74A1
          s[BR_ASC_STORED_POINT] = (uint8_t)(lx + (ax >> 8)); s[BR_ASC_STORED_POINT + 1] = (uint8_t)(ly + (ay >> 8)); }   // C1/74A3-74B0
        if (tr) fprintf(stderr, "asc f%d rel=%d t%d STORE-ALONG nn=%d tt=%02X from=(%d,%d) to=(%d,%d) -> (%d,%d)\n",
                        h->frames, rel, t, a1, a2, lx, ly, gx & 0xFF, gy & 0xFF, s[BR_ASC_STORED_POINT], s[BR_ASC_STORED_POINT + 1]); }
      break; }
    // `3D..40 tt` / `45..46 tt` = C1/59B9: resolve(tt) (C1/762E) stored as a point at $5DA0[k*2], k = op-3D (or
    // op-41 from 45 on).
    case ASC_BIND_POINT_0: case ASC_BIND_POINT_1: case ASC_BIND_POINT_2: case ASC_BIND_POINT_3: case ASC_BIND_POINT_4:
    case ASC_BIND_POINT_5:   // C1/623C: bind point k to tt
      h->mem[BR_ASC_POINT_BINDING + ((op >= ASC_BIND_POINT_0) ? op - 0x81 : op - 0x43)] = (uint8_t)(a1 + 1);  //   ($A4E8[k] = tt + 1)
      break;
    case ASC_SET_POINT_0: case ASC_SET_POINT_1: case ASC_SET_POINT_2: case ASC_SET_POINT_3: case ASC_SET_POINT_4:
    case ASC_SET_POINT_5: {
      int k = (op >= ASC_SET_POINT_4) ? op - 0x41 : op - 0x3D;
      if (battleAscResolve(h, t, a1, &gx, &gy)) { h->mem[BR_ASC_BOUND_POINT + k * 2] = (uint8_t)gx; h->mem[BR_ASC_BOUND_POINT + 1 + k * 2] = (uint8_t)gy; }
      break; }
    case ASC_SPEED_QUARTER: case ASC_SPEED_HALF: case ASC_SPEED_1: case ASC_SPEED_2:
    case ASC_SPEED_4: case ASC_SPEED_8: case ASC_SPEED_16: case ASC_SPEED_32: {  // speed (C1/4F54)
      // The speed opcode sets two halves (C1/4F54, X = $9895 - 8): the step CC/F4BC[X] into $A324,Y | $A32F,Y and
      // the rate divider CC/F5BC[X] into $A2FE,Y | $A309,Y (a combatant, Y = $A014[track] | an effect object, Y =
      // $A2B6; the `== 4` arm loops every victim). Ops 08..0F = 0.25 0.5 1 2 4 8 16 32 px per frame; the divider
      // gates every mover mode (CF/EFC2 / CF/EFF2). battle_enemy_anim_script.md.
      long sp = ROM_ANIM_SPEED_TBL + (long)(op - 8);
      long rt = ROM_ANIM_RATE_TBL  + (long)(op - 8);
      h->ascSpeed[t] = (sp < romLen && CtRomByte(rom, 0x400000L, (long)(sp)) > 0) ? CtRomByte(rom, 0x400000L, (long)(sp)) : 1;
      h->ascRate[t]  = (rt < romLen && CtRomByte(rom, 0x400000L, (long)(rt)) > 0) ? CtRomByte(rom, 0x400000L, (long)(rt)) : 1;
      { uint8_t st = (uint8_t)(sp < romLen ? CtRomByte(rom, 0x400000L, (long)(sp)) : 1), ra = (uint8_t)(rt < romLen ? CtRomByte(rom, 0x400000L, (long)(rt)) : 1);
        if (t >= 8) { h->mem[BR_FX_MOVER_RATE_RELOAD + t - 8] = ra; h->mem[BR_FX_MOVER_SPEED + t - 8] = st; }   // C1/4FAC-4FB7 (the object)
        else { int cs[11], nc = battleAscCmbs(h, t, cs);                            // C1/4F6B-4F76 (the combatant,
          for (int i = 0; i < nc; i++) { h->mem[BR_MOVER_RATE_RELOAD + cs[i]] = ra; h->mem[BR_MOVER_SPEED + cs[i]] = st; } } }   // track 4: each)
      break; }
    case ASC_SPEED_OWN: {                                        // 07: the combatant's own speed (C1/4F1A)
      // `$A324,X = $98BF,X / $A2FE,X = $973F,X` for the track's combatant ($A014[track]; track 4 loops its $A018
      // list, an effect object is left alone), then `LDA #01 / JMP C1/75BB` -- the frame is spent. The pair is the
      // staging's (a PC seat: CC/E3DE-E3EC; an enemy: CC/EBCC-EBE0), held as mvPhaseStep / mvSegPeriod.
      // battle_pc_physical_script.md.
      int c = (t < 8) ? h->ascRole[t] : -1;
      if (c >= 0 && c < 11) {
        h->ascSpeed[t] = (c < 3) ? 2 : BT_MVPHASESTEP(h, c - 3);
        h->ascRate[t]  = (c < 3) ? 1 : BT_MVSEGPERIOD(h, c - 3);
      }
      { int cs[11], nc = (t < 8) ? battleAscCmbs(h, t, cs) : 0;
        for (int i = 0; i < nc; i++) { int k = cs[i];
          h->mem[BR_MOVER_SPEED + k] = (uint8_t)((k < 3) ? 2 : BT_MVPHASESTEP(h, k - 3));
          h->mem[BR_MOVER_RATE_RELOAD + k] = (uint8_t)((k < 3) ? 1 : BT_MVSEGPERIOD(h, k - 3)); } }
      break; }
    case ASC_SET_STORED_POINT:                                   // store resolve(a1) -> $5D9E/$5D9F
      if (battleAscResolve(h, t, a1, &gx, &gy)) { h->mem[BR_ASC_STORE + 0x1E] = gx; h->mem[BR_ASC_STORE + 0x1F] = gy; }
      break;
    // `2C`: the combatant back in the fight (C1/58AB): `INC $96F5,X / STZ $A0A8,X` -- present again and its "gone" flag
    // cleared, so the target lists (C1/2045) take it -- on `$A014[$A010]`, or the list `$A018..` (to its FF) on track 4;
    // nothing from track 8 on. Then `INC $A00F` (free). (E.g. the Guardian's Bits after their revive.)
    case ASC_REJOIN_FIGHT: {
      uint8_t* s = h->mem;
      if (t >= 8) break;
      if (t == 4) { for (int y = 0; y < 11 && !(s[BR_ACTION_ROLES + 4 + y] & 0x80); y++) { int x = s[BR_ACTION_ROLES + 4 + y]; s[BR_PRESENT + x]++; s[BR_TARGET_DELISTED + x] = 0; } }
      else { int x = s[BR_ACTION_ROLES + t]; s[BR_PRESENT + x]++; s[BR_TARGET_DELISTED + x] = 0; }
      break; }
    case ASC_HEADING_COPY: {                                     // `75 nn`: a heading copied (C1/6093, free)
      uint8_t* s = h->mem;
      int src = (a1 < 0x0A) ? s[(BR_HEADING + s[BR_ACTION_ROLES + a1]) & 0xFFFF] : s[BR_FX_OBJ_MOVE_HEADING + a1 - 0x0A];
      if (t >= 8) { s[BR_FX_OBJ_MOVE_HEADING + t - 8] = (uint8_t)src; h->ascHead[t] = src; }
      else if (t == 4) { for (int i = 0; i < 11; i++) { int c = s[BR_ACTION_ROLES + 1 + i]; if (c & 0x80) break;   // C1/60C6: from
          s[BR_HEADING + c] = (uint8_t)src;                                                            //   $A015 (literal)
          for (int k = 0; k < 16; k++) if (h->ascRole[k] == c) h->ascHead[k] = src; } }
      else { int c = h->ascRole[t]; if (c >= 0 && c < 11) { s[BR_HEADING + c] = (uint8_t)src;
          for (int k = 0; k < 16; k++) if (h->ascRole[k] == c) h->ascHead[k] = src; } }
      break; }
    case ASC_SET_STORED_POINT_OFFSET: {                          // `43 tt xx yy`: the stored point := resolve(tt) + (xx, yy)
      // C1/5A0C: `$80 = tt`, `$5D9E = xx`, `$5D9F = yy`, `JSR C1/762E` (-> $A2B0/$A2B2), then `CLC / LDA $A2B0 / ADC $5D9E /
      // STA $5D9E` and the same for Y -- 8-bit adds; `INC $A00F` (free), advance 4.
      int a3 = (ip + 3 < (uint32_t)romLen) ? CtRomByte(rom, 0x400000L, (long)(ip + 3)) : 0;
      h->mem[BR_ASC_STORED_POINT] = (uint8_t)a2; h->mem[BR_ASC_STORED_POINT + 1] = (uint8_t)a3;
      if (battleAscResolve(h, t, a1, &gx, &gy)) {
        h->mem[BR_ASC_STORED_POINT] = (uint8_t)(gx + a2); h->mem[BR_ASC_STORED_POINT + 1] = (uint8_t)(gy + a3);
      }
      if (tr) fprintf(stderr, "asc f%d rel=%d t%d STORE-OFFSET tt=%02X (%d,%d)+(%d,%d) -> (%d,%d)\n", h->frames, rel, t, a1,
                      h->mem[BR_RESOLVED_POINT_X], h->mem[BR_RESOLVED_POINT_Y], battleS8(a2), battleS8(a3), h->mem[BR_ASC_STORED_POINT], h->mem[BR_ASC_STORED_POINT + 1]);
      break; }
    // ---- The links. 1C rr (C1/5694, an effect track only): $A437[$A2B6] = $A014[rr] for rr < 9, else (rr - 9) | 40 --
    // the object then takes that combatant's (or object's) point every frame (CF/ECC2). 1D kk (C1/56BB): $A437[kk] = FF.
    // Both free, two bytes.
    case ASC_LINK_OBJECT:
      if (t >= 8) h->mem[BR_FX_OBJ_LINK + (t - 8)] = (uint8_t)((a1 < 9) ? (h->ascRole[a1] < 0 ? 0xFF : h->ascRole[a1]) : (((a1 - 9) & 0xFF) | 0x40));
      av->isFree = 1;
      break;
    case ASC_UNLINK_OBJECT:
      if (a1 < 8) h->mem[BR_FX_OBJ_LINK + a1] = 0xFF;
      av->isFree = 1;
      break;
    case ASC_SET_STORED_POINT_OWN: {                             // 44: store the track's own position (C1/5A3E)
      // `LDA $A010 / CMP #08 / BCS`: a combatant track copies $1D0C/$1D23 of $A014[track], an effect object its
      // $A240/$A250 (slot $A2B6), into $5D9E/$5D9F -- the point op 1A teleports to -- then `LDA #01 / JMP C1/75BB`
      // (no INC $A00F: the frame is spent).
      int x, y; battleAscGetPos(h, t, &x, &y);
      h->mem[BR_ASC_STORE + 0x1E] = (uint8_t)x; h->mem[BR_ASC_STORE + 0x1F] = (uint8_t)y;
      break; }
    case ASC_HEADING_SET:                                        // `85 hh`: set the heading (C1/6258)
      // Same track split as every other object op (`LDA $A010 / CMP #08 / BCS`): a combatant track
      // stores the byte at `$A5AA,X` (C1/6273), an effect track at `$A5B5,$A2B6` (C1/628C). Both are
      // the heading the move-forward ops A8/A9 read (`LDA $A5AA,Y / TAX / LDA $C0F700,X`, C1/69F1); the port
      // keeps one per-track heading for both (op 0x76 writes it through the same split, C1/611B).
      h->ascHead[t] = a1 & 0xFF;
      battleAscHeadMirror(h, t);
      // ...and on track 4 the byte goes to every entry of the target list: C1/6267 `CMP #04 / BNE` -> C1/627A,
      // `STA $A5AA,Y` per `$A018,X` (tracks 5-7 take their own entry, `$A014,X`); the hit's shudder (CF/F36x) runs
      // along each heading. battle_asc_ops_orbit_shake_offsets.md.
      if (t == 4)
        for (int i = 5; i < 16 && battleAscRoleOf(h, i) >= 0 && battleAscRoleOf(h, i) < 11; i++) {
          if (i < 8) h->ascHead[i] = a1 & 0xFF;                   // (the port's per-track copy: tracks 5-7 only;
          h->mem[BR_HEADING + battleAscRoleOf(h, i)] = (uint8_t)a1;   //   8 on are effect objects, `$A5B5,o`)
        }
      break;
    case ASC_HEADING_FROM_TO: {                                  // heading := atan2(res(a1), res(a2))
      int ax, ay, bx, by;                                        //   (C1/60E6 -> C1/0222 -> $A5AA,X)
      if (battleAscResolve(h, t, a1, &ax, &ay) && battleAscResolve(h, t, a2, &bx, &by)) {
        h->ascHead[t] = battleAtan2(ax, ay, bx, by) & 0xFF;
        battleAscHeadMirror(h, t);
      }
      break; }
    // `77 dd` (C1/6154): the heading += dd -- the track's combatant's $A5AA, track 4's $A015 list, an effect object's
    // $A5B5 (C1/618A-6193); free, two bytes. The next drift's arm stamps the new facing (C1/6AB2).
    case ASC_HEADING_TURN:
      h->ascHead[t] = (h->ascHead[t] + a1) & 0xFF;
      battleAscHeadMirror(h, t);
      break;
    default: return 0;
  }
  return 1;
}

// A figure: its animation and its facing, its afterimage, its offset on screen, the numbers over it.
static int battleAscOpPose(CtBattleHost* h, CtAscVisit* av) {
  const int rel = av->rel;
  const int t = av->t;
  const int tr = av->tr;
  const int op = av->op;
  int a1 = av->a1;
  int a2 = av->a2;
  switch (op) {
    case ASC_DRAW_OFFSET_CLEAR: {                                // both draw offsets to 0 (C1/587D)
      // C1/588D `STZ $A4A4,X / STZ $A4AF,X` (the list's twin C1/5895-58A0 on track 4): the main loop's stores,
      // after the frame's compose (CF/E778, the NMI's service), so the zeros reach the picture a frame later --
      // held for the compose like ops C4 / C5's step. battle_picture_lags.md.
      int cs[11], nc = battleAscCmbs(h, t, cs);
      for (int i = 0; i < nc; i++) { battleOamHopBefore(h, cs[i]);
        h->mem[BR_DRAW_OFFSET_X + cs[i]] = 0; h->mem[BR_DRAW_OFFSET_Y + cs[i]] = 0; battleAscOffsetMirror(h, cs[i]); }
      break; }
    case ASC_DRAW_OFFSET_Y_MOVE_TO: case ASC_DRAW_OFFSET_Y_MOVE_TO_ZERO: {  // $A4AF toward xx by yy, parked until equal (C1/6F9A,
      int X = (op == ASC_DRAW_OFFSET_Y_MOVE_TO) ? a1 : 0, Y = (op == ASC_DRAW_OFFSET_Y_MOVE_TO) ? a2 : a1; //   C5 = C1/6FEF with xx = 0): the float and the land
      av->isFree = 0;
      if (t >= 8) break;                                         // C1/6FEA: an effect track advances
      if (t == 4) { int cs[11], nc = battleAscCmbs(h, t, cs), eq = 0;
        for (int i = 0; i < nc; i++) { int c = cs[i];            // C1/6FCE: the first equal target advances the op;
          if (h->mem[BR_DRAW_OFFSET_Y + c] == X) { eq = 1; break; }        //   the ones before it have stepped
          battleOamHopBefore(h, c);
          h->mem[BR_DRAW_OFFSET_Y + c] = (uint8_t)(h->mem[BR_DRAW_OFFSET_Y + c] + Y); battleAscOffsetMirror(h, c); }
        if (!eq) av->adv = 0;
        break; }
      { int c = h->ascRole[t]; if (c < 0 || c >= 11) break;
        if (h->mem[BR_DRAW_OFFSET_Y + c] == X) break;                      // C1/6FC4 BEQ -> C1/6FEA: advance
        battleOamHopBefore(h, c);                                // (the main loop's store: the mirror's a frame later)
        h->mem[BR_DRAW_OFFSET_Y + c] = (uint8_t)(h->mem[BR_DRAW_OFFSET_Y + c] + Y); battleAscOffsetMirror(h, c); av->adv = 0; }
      break; }
    case ASC_SET_FACING: {                                       // set facing (C1/5FDE -> C1/75CC)
      // `72 tt`: the track's combatant's $96DB := the latch $A2B4 after the C1/75CC mode table (C1/79A1) ran on
      // tt. C1/6006 / 6029 / 604E store the latch whatever the mode, so a point mode (19-23) puts back the facing
      // the last facing mode wrote; the port keeps $A2B4 in the WRAM image. battle_enemy_anim_script.md.
      int c = h->ascRole[t], fac = -1, sx, sy;
      if ((c < 0 || c >= 11) && t < 8) break;                      // a scratch object below 8: no facing
      battleAscGetPos(h, t, &sx, &sy);                             // (an effect object: C1/6034 `$80/$81 = $A240/$A250`)
      // track 4 (C1/600E-6031): the same for every combatant of its $A018 list, each from its own place ($1D0C/$1D23,X)
      if (t == 4) {
        for (int y = 0; y < 11 && !(h->mem[BR_ACTION_ROLES + 4 + y] & 0x80); y++) {
          int x = h->mem[BR_ACTION_ROLES + 4 + y];
          if (x >= 11) continue;
          int lf = battleAscFaceMode(h, a1, BT_LIVEX(h, x), BT_LIVEY(h, x));
          if (lf >= 0) battleAscSetFacing(h, x, lf);
          if (tr) fprintf(stderr, "asc f%d rel=%d t%d FACE cmb%d (list) mode=%02X -> %d\n", h->frames, rel, t, x, a1, lf);
        }
        break;
      }
      fac = battleAscFaceMode(h, a1, sx, sy);
      if (t >= 8) {                                                // C1/604B-6051: `$A230,X = $A2B4`
        if (fac >= 0) h->mem[BR_FX_OBJ_FACING + (t - 8)] = (uint8_t)fac;
        if (tr) fprintf(stderr, "asc f%d rel=%d t%d FACE obj%d mode=%02X -> %d\n", h->frames, rel, t, t - 8, a1, fac);
      } else if (fac >= 0) {
        battleAscSetFacing(h, c, fac);
        if (tr) fprintf(stderr, "asc f%d rel=%d t%d FACE cmb%d mode=%02X -> %d\n", h->frames, rel, t, c, a1, fac);
      } else if (tr) fprintf(stderr, "asc f%d rel=%d t%d FACE mode=%02X inert\n", h->frames, rel, t, a1);
      break; }
    // `A4 rr dd` (C1/691B) arms the afterimage, `A5` (C1/69BA `STZ $8F / JMP C1/692B`) clears it, for the track's
    // combatant ($A014,X) or every member of the $A018 list (tracks 8 and up do nothing, C1/692E): $AB67 = rr,
    // $AB7D = dd, $AB72 = $AB88 = 1, the history slots = $1D0C / $1D23 now, $A192 = $8F (3 on, 0 off).
    // battle_afterimage.md.
    case ASC_AFTERIMAGE_ON: case ASC_AFTERIMAGE_OFF: {
      uint8_t* s = h->mem;
      if (op == ASC_AFTERIMAGE_ON) { s[0x80] = (uint8_t)a1; s[0x81] = (uint8_t)a2; }  // C1/691C-6923
      int on = (op == ASC_AFTERIMAGE_ON) ? 3 : 0;                // C1/6925 / C1/69BE: $8F
      int list[12], n = 0;
      // ($A014,X is the port's h->ascRole[X]: roles 0-2 the actors, 3 the target $A017, 4.. the rest of the list $A018..)
      if (t < 4) list[n++] = h->ascRole[t];                      // C1/6935-693D
      else if (t < 8)                                            // C1/6975-69B3
        for (int y = 0; 4 + y < 16 && h->ascRole[4 + y] >= 0; y++) list[n++] = h->ascRole[4 + y];
      for (int k = 0; k < n; k++) {
        int x = list[k];
        if (x < 0 || x > 10) continue;
        s[BR_TRAIL_SHIFT_PERIOD + x] = s[0x80]; s[BR_TRAIL_DRAW_PERIOD + x] = s[0x81];         // C1/6940-6945
        s[BR_TRAIL_SHIFT_COUNT + x] = 1; s[BR_TRAIL_DRAW_COUNT + x] = 1;                     // C1/6948-694D
        s[BR_TRAIL_X + x] = s[BR_TRAIL_X + 22 + x] = s[BR_TRAIL_X + 44 + x] = s[BR_TRAIL_X + 66 + x] = s[BR_FOOT_X + x];   // C1/6950-695C
        s[BR_TRAIL_Y + x] = s[BR_TRAIL_Y + 22 + x] = s[BR_TRAIL_Y + 44 + x] = s[BR_TRAIL_Y + 66 + x] = s[BR_FOOT_Y + x];   // C1/695F-696B
        s[BR_AFTERIMAGE_ON + x] = (uint8_t)on;                              // C1/696E-6970
      }
      if (getenv("CT_BATTLE_TRACE"))
        fprintf(stderr, "asc f%d rel=%d t%d %s afterimage rec=%d draw=%d n=%d\n", h->frames, rel, t, op == ASC_AFTERIMAGE_ON ? "A4" : "A5",
                s[0x80], s[0x81], n);
      break; }
    // ---- playAnim: the C1/4D08 body with a mode and an "already armed" latch -- 02 C1/4D04 (loop, no park), 03
    // C1/4E22 (one-shot, latch $A145, waits for $A124 = 0), 04/05/06 C1/4EA2 ($A150 = 1: one pose, then release),
    // 26 C1/577D ($A150 = nn). Tracks 0-3 arm their own combatant ($A014,X, C1/4D1B), track 4 every member of the
    // $A018 list (C1/4D79); the parking wrappers latch and hold $A018[0] alone
    // (disasm/notes/battle_playanim_list.md).
    case ASC_PLAY_ANIM_LOOP: {                                   // loop (C1/4D04): arm and move on
      if (t >= 8) { battleFxObjArm(h, t - 8, a1, 2); av->isFree = 1; break; }   // C1/4DDF, then C1/4E19 INC $A00F
      for (int i = t; i < 16; i++) {
        int c = battleAscRoleOf(h, i);
        if (c < 0) break;
        if (c < 11) battleAscPoseArm(h, c, a1, 2);
        if (t != 4) break;
      }
      break; }
    case ASC_PLAY_ANIM_ONCE: case ASC_SHOW_FIRST_FRAME: case ASC_SHOW_FIRST_FRAME_05: case ASC_SHOW_FIRST_FRAME_06:
    case ASC_SHOW_FRAME: {     // the parking variants
      // The static walk cannot decide these: it follows C1/4E22 -> C1/4D08 -> the mode-2 tail
      // `JMP C1/4E19` and finds that INC, but at runtime `$8E == 1` takes the `BEQ -> RTS` at C1/4D73
      // instead. So the flag is set here, from the branch the mode actually takes.
      av->isFree = 0;
      if (t >= 8) {                                              // an effect object (o = $A2B6)
        // 03 (C1/4E78): latch $A1C0; the first visit arms mode 1 and shows the object (C1/5FC3 INC $A1D8),
        //   staying; later visits stay while $A1A8 is set, then clear the latch, hide it and advance 2.
        // 04-06 (C1/4EF7) / 26 (C1/57E1): latch $A1C8 (INC / := nn); the first visit arms (mode 1 / mode 2) and
        //   stays -- the latch makes CC/F2A9 switch the object off at its first record; then as 03, no hide.
        uint8_t* m = h->mem; int o = t - 8;
        if (op == ASC_PLAY_ANIM_ONCE) {
          if (!m[BR_FX_OBJ_PLAY_LATCH + o]) { m[BR_FX_OBJ_PLAY_LATCH + o]++; battleFxObjArm(h, o, a1, 1); m[BR_FX_OBJ_SHOWN + o]++; av->adv = 0; }
          else if (m[BR_FX_OBJ_ANIM_MODE + o]) av->adv = 0;
          else { m[BR_FX_OBJ_PLAY_LATCH + o] = 0; m[BR_FX_OBJ_SHOWN + o] = 0; }
        } else {
          if (!m[BR_FX_OBJ_ONCE_LATCH + o]) {
            m[BR_FX_OBJ_ONCE_LATCH + o] = (op == ASC_SHOW_FRAME) ? (uint8_t)a2 : 1;          // C1/57EB / C1/4EFF
            battleFxObjArm(h, o, a1, (op == ASC_SHOW_FRAME) ? 2 : 1); av->adv = 0;
          } else if (m[BR_FX_OBJ_ANIM_MODE + o]) av->adv = 0;
          else m[BR_FX_OBJ_ONCE_LATCH + o] = 0;
        }
        break;
      }
      // The latch, the hold and the 04-06 wait belong to one combatant: the track's own ($A014,X) on 0-3, $A018[0]
      // on track 4 (C1/4E4F / C1/4ECF / C1/57B6). On track 4, 03 / 26 wait for every member's $A124 (C1/4E62-4E70
      // / C1/57CB-57D9) and advance without clearing their latch (C1/4E72 / C1/57DB); 04-06 wait on $A018[0] only
      // and clear it (C1/4EE2-4EEB), as every 0-3 wrapper does. battle_playanim_list.md.
      int c = h->ascRole[t];
      if (c < 0 || c >= 11) break;                               // a scratch object has no pose window
      int hold = (op == ASC_PLAY_ANIM_ONCE) ? 0 : (op == ASC_SHOW_FRAME) ? a2 : 1;  // $A150: 0 / nn / 1
      int* latch = (op == ASC_PLAY_ANIM_ONCE) ? &h->ascPmLatch[c] : &h->ascPmHold[c];
      int waitAll = (t == 4 && (op == ASC_PLAY_ANIM_ONCE || op == ASC_SHOW_FRAME));
      if (*latch == 0) {                                         // first visit: arm, and do not advance
        *latch = (op == ASC_PLAY_ANIM_ONCE) ? 1 : hold;
        if (op != ASC_PLAY_ANIM_ONCE) h->ascPmHold[c] = hold;
        for (int i = t; i < 16; i++) {                           // C1/4D1B one combatant / C1/4D79 the list
          int cm = battleAscRoleOf(h, i);
          if (cm < 0) break;
          if (cm < 11) battleAscPoseArm(h, cm, a1, 1);
          if (t != 4) break;
        }
        av->adv = 0;                                                 // C1/4D78 / C1/4E21 RTS -- the IP does not move
      } else {
        int busy = 0;
        for (int i = t; i < 16; i++) {
          int cm = battleAscRoleOf(h, i);
          if (cm < 0) break;
          if (cm < 11 && h->ascPmMode[cm] != 0) { busy = 1; break; }
          if (!waitAll) break;
        }
        if (busy) av->adv = 0;                                       // C1/4E4E / C1/4E77 / C1/4EF0 RTS -- still playing
        else if (!waitAll) {                                     // done: clear the latch and advance
          *latch = 0;
          if (op != ASC_PLAY_ANIM_ONCE) h->ascPmHold[c] = 0;
        }
      }
      break; }
    // ---- The ground shadow: D0 = C1/6FFC `INC $A5D8,X`, D1 = C1/702B `STZ $A5D8,X` (an effect track does
    // nothing; track 4 walks the roles from $A015 on); both cost the frame. CF/EA8A draws the shadow while the
    // byte is non-zero.
    // ---- ShowDamage, op 50 = C1/5ADB: a three-visit machine on $A3D1 (C1/5AE0 clears the digits, C1/5B2D draws
    // them and `$AC5A := 1`, C1/5CE0 waits for $AC5A), every visit costing the frame; the popup animator (CF/E781)
    // clears $AC5A 57 frames after the spawn. battle_asc_inert_ops.md.
    case ASC_SHOW_DAMAGE_0: case ASC_SHOW_DAMAGE_1: case ASC_SHOW_DAMAGE_2: case ASC_SHOW_DAMAGE_3: case ASC_SHOW_DAMAGE_4:
    case ASC_SHOW_DAMAGE_5: {
      // 50-55 share C1/5ADB (C1/7A6B), and the handler reads its opcode through $9895 (C1/4CC6 keeps the op byte
      // there): C1/5B33 `LDA $9895 / AND #07 / STA $A3D3` picks the record set the second visit paints -- 50 the
      // first number, 51 the second (Elixir / MegaElixir: the MP after the HP), 52/53 Confuse's and Triple Kick's
      // later hits (battleShowRecordPut). 54/55 dispatch to the same handler; no script the census walks carries one.
      av->isFree = 0; av->adv = 0;
      uint8_t* m = h->mem;
      if (m[BR_SHOWDAMAGE_STATE] == 0) {
        // C1/5AE0-5B1F, the first visit whole: INC $A3D1; the digit OAM buffers $922D..$92DC := F0 and $92DD..$92E7
        // := 0; STZ $A3B9-$A3BC; the digits' palettes into the live page -- `$999F,Y -> $2300,Y` and `$99A7,Y ->
        // $2380,Y` for Y < 8 (OBJ rows 0 and 4, colours 0-3, staged by the boot's CC/EF07). They stay there after the
        // fight.
        m[BR_SHOWDAMAGE_STATE] = 1;
        for (int x = 0; x <= 0xAF; x++) m[BR_POPUP_OAM + x] = 0xF0;
        for (int x = 0; x <= 0x0A; x++) m[BR_POPUP_OAM_HIGH + x] = 0;
        m[BR_PALCYCLE_LIVE] = m[BR_PALCYCLE_LIVE + 1] = m[BR_PALCYCLE_LIVE + 2] = m[BR_PALCYCLE_LIVE + 3] = 0;
        for (int y = 0; y < 8; y++) { m[BR_CGRAM_LIVE + 256 + y] = m[BR_DIGIT_PALETTE_STAGE + y]; m[BR_CGRAM_LIVE + 384 + y] = m[BR_DIGIT_PALETTE_STAGE + 8 + y]; }
      }
      else if (m[BR_SHOWDAMAGE_STATE] == 1) {
        m[BR_POPUP_ANIM_STEP] = 0; m[BR_SHOWDAMAGE_STATE] = 2; m[BR_SHOWDAMAGE_SET] = (uint8_t)(op & 7);   // C1/5B2D-5B38
        battleSpawnActionPopups(h, op & 7);                          // C1/5B3B-5CD4
        battleShowRowsPut(h, op & 7);                                // ...and the rows it lays in WRAM (C1/5B49-5CBD)
        m[BR_POPUP_ANIM_RUNNING] = 1;                                               // C1/5CD7
        if (tr) fprintf(stderr, "asc f%d rel=%d t%d SHOWDAMAGE spawn\n", h->frames, rel, t);
      } else if (!m[BR_POPUP_ANIM_RUNNING]) { m[BR_SHOWDAMAGE_STATE] = 0; av->adv = 1; }          // C1/5CE0-5CEE ($AC5A is CF/E781's)
      break; }
    default: return 0;
  }
  return 1;
}

// What is seen of it: shown or hidden, its palettes, its flashes, its priority, its shadow.
static int battleAscOpLook(CtBattleHost* h, CtAscVisit* av) {
  const int rel = av->rel;
  const int t = av->t;
  const uint8_t* const rom = av->rom;
  const long romLen = av->romLen;
  const int tr = av->tr;
  const uint32_t ip = av->ip;
  const int op = av->op;
  int a1 = av->a1;
  int a2 = av->a2;
  switch (op) {
    // ---- the combatant flags (disasm/notes/battle_asc_ops_orbit_shake_offsets.md sec. 1, 4) ----
    case ASC_DRAW_IN_FRONT_ON: case ASC_DRAW_IN_FRONT_OFF: {     // $A5CD bit 0: the always-in-front render entry
      int cs[11], nc = battleAscCmbs(h, t, cs), v = (op == ASC_DRAW_IN_FRONT_ON);  // (C1/5806 / C1/5840; bit 7, the loader's, kept)
      for (int i = 0; i < nc; i++) h->mem[BR_FRONT_ENTRY + cs[i]] = (uint8_t)((h->mem[BR_FRONT_ENTRY + cs[i]] & 0x80) | v);
      break; }
    case ASC_HIDE: case ASC_SHOW: {                              // $9FF7: hidden (no cells, shadow, afterimage) --
      int v = (op == ASC_HIDE);                                  //   the whole byte on a role (C1/5844 / C1/5879),
      if (t < 4) { int c = h->ascRole[t]; if (c >= 0 && c < 11) h->mem[BR_HIDDEN + c] = (uint8_t)v; }   //   bit 0 on the
      else if (t == 4) { int cs[11], nc = battleAscCmbs(h, t, cs);                                     //   list's
        for (int i = 0; i < nc; i++) h->mem[BR_HIDDEN + cs[i]] = (uint8_t)((h->mem[BR_HIDDEN + cs[i]] & 0x80) | v); }
      break; }
    // `5E` / `5D`: $9FF7 bit 7 set / cleared -- hidden and out of the target lists and body collisions, and back.
    // C1/5D12 `LDA #80 / STA $8E / BRA 5CF3`, C1/5CF1 `STZ $8E`; 5CF3: `$9FF7,X = ($9FF7,X & 7F) | $8E` for the track's
    // combatant, tracks 0-3 only (`CMP #08 / BCS`, `CMP #04 / BCS`), then `LDA #01 / JMP C1/75BB`: the frame is spent.
    // (E.g. action 7D's summoned guard, CD/D235 `1B 00 / 06 00 / 06 03 / 5D / 2A`: in sight from the 5D.)
    case ASC_SHOW_TARGETABLE: case ASC_HIDE_UNTARGETABLE: {
      if (t < 4) { int c = h->ascRole[t];
        if (c >= 0 && c < 11) h->mem[BR_HIDDEN + c] = (uint8_t)((h->mem[BR_HIDDEN + c] & 0x7F) | (op == ASC_HIDE_UNTARGETABLE ? 0x80 : 0x00)); }   // (BIT 7, BOTH WAYS)
      break; }
    case ASC_PALETTE_ROTATE_ON: {                                // `6B xx`: OBJ palette 4 rotates every xx frames (C1/5EDF)
      uint8_t* s = h->mem;
      s[BR_PAL_ROTATE_PERIOD] = (uint8_t)a1; s[BR_PAL_ROTATE_COUNT] = 1; s[BR_PAL_ROTATE_ON] = 1;
      if (s[BR_ARENA_KIND]) for (int i = 0; i < 11; i++) { int y = s[BR_ACTION_ROLES + 3 + i]; if (y & 0x80) break;   // C1/5EED: the arena
          if (s[BR_ARENA_PART + y] && BT_OBJPAL(h, y) == 0x08) { s[BR_ARENA_ROTATE_ON]++; break; } }                     //   rotates too
      av->isFree = 0;
      break; }
    // ---- An effect palette, op 0x60 = C1/5D1D. The operand k names the record CD:($9882 + k*2) = [p, f] ($9882 is the
    // config's word, C1/45FF / C1/46D7 / C1/47B3); Y = (f & 7) * 8. f bit 7 clear: the six bytes D1:4100[p*6], set
    // (C1/5D5F): the fourteen bytes D1:4400[p*14] -- into $2302 + Y, the live page only (colours 1-3 / 1-7 of a four-
    // colour block of OBJ palette 0 for Y < 32), which the NMI uploads (CF/E3C0). `INC $A00F` (free), advance 2.
    case ASC_LOAD_EFFECT_PALETTE: {
      uint8_t* m = h->mem;
      long x = 0x0D0000L + (long)(((m[BR_ANIM_PALETTE_TBL] | (m[BR_ANIM_PALETTE_TBL + 1] << 8)) + 2 * a1) & 0xFFFF);   // C1/5D1D-5D27
      if (x + 1 >= (long)romLen) break;
      int p = CtRomByte(rom, 0x400000L, (long)(x)), fl = CtRomByte(rom, 0x400000L, (long)(x + 1)), y = (fl & 7) * 8;          // C1/5D2B-5D36
      long src = (fl & 0x80) ? (long)ROM_FXPAL7_TBL + p * 14L : (long)ROM_FXPAL3_TBL + p * 6L;
      int n = (fl & 0x80) ? 14 : 6;
      for (int k = 0; k < n && src + k < (long)romLen; k++) m[BR_CGRAM_LIVE + 258 + y + k] = CtRomByte(rom, 0x400000L, (long)(src + k));
      if (tr) fprintf(stderr, "asc f%d rel=%d t%d PAL60 k=%02X p=%02X f=%02X -> $%04X\n", h->frames, rel, t, a1, p, fl, 0x2302 + y);
      break; }
    // ---- The victim's white flash: both edges are opcodes. Op 69 (C1/5DD3) stores 08 to $993C of the track's
    // combatant (C1/5DFA) or of the $A018 list; free, len 2. Op 6A (C1/5E87) restores `$9888,X` (C1/5EA8) and
    // costs the frame. battle_hurt_flash_sync.md.
    // ---- The palette cycles: ops 61-64 (C1/5D93) arm cycle k ($A3C5 the period, $A3C9 / $A3CD the first / last
    // record, $A3C1 = $A3B9 = 1, $A3BD = FF); ops 65-68 (C1/5DC1) switch it off. All free.
    case ASC_PALETTE_CYCLE_0_ON: case ASC_PALETTE_CYCLE_1_ON: case ASC_PALETTE_CYCLE_2_ON: case ASC_PALETTE_CYCLE_3_ON: {
      uint8_t* m = h->mem; int k = op - 0x61;
      int a3 = (ip + 3 < (uint32_t)romLen) ? CtRomByte(rom, 0x400000L, (long)(ip + 3)) : 0;
      m[BR_PALCYCLE_PERIOD + k] = (uint8_t)a1; m[BR_PALCYCLE_FIRST + k] = (uint8_t)a2; m[BR_PALCYCLE_LAST + k] = (uint8_t)a3;
      m[BR_PALCYCLE_COUNT + k] = 1; m[BR_PALCYCLE_LIVE + k] = 1; m[BR_PALCYCLE_STEP + k] = 0xFF;
      av->isFree = 1;
      break; }
    case ASC_PALETTE_CYCLE_0_OFF: case ASC_PALETTE_CYCLE_1_OFF: case ASC_PALETTE_CYCLE_2_OFF: case ASC_PALETTE_CYCLE_3_OFF:
      h->mem[BR_PALCYCLE_LIVE + (op - 0x65)] = 0; av->isFree = 1;
      break;
    // ---- The effect objects' visibility and place in the OAM order. 6D (C1/5F9A): $AB4E = $A08B = 0. 6E / 6F
    // (C1/5FA5 / C1/5FB3): all eight objects shown ($A1D8 += 1) / hidden. 70 / 71 (C1/5FC1 / C1/5FD3): this track's
    // object ($A2B6) shown / hidden. 73 / 74 rr (C1/6059 / C1/605F): $AB4F[o] = the combatant X of role rr and
    // $A3DF[o*11 + X] = o | 80 (drawn before X: in front of it) / o | 40 (after: behind it). None is free.
    case ASC_PALETTE_ROTATE_OFF: h->mem[BR_PAL_ROTATE_ON] = 0; h->mem[BR_ARENA_ROTATE_ON] = 0; break;
    case ASC_SHOW_ALL_OBJECTS: for (int o = 0; o < 8; o++) h->mem[BR_FX_OBJ_SHOWN + o]++; break;
    case ASC_HIDE_ALL_OBJECTS: for (int o = 0; o < 8; o++) h->mem[BR_FX_OBJ_SHOWN + o] = 0; break;
    case ASC_SHOW_OBJECT: if (t >= 8) h->mem[BR_FX_OBJ_SHOWN + (t - 8)]++; break;
    case ASC_HIDE_OBJECT: if (t >= 8) h->mem[BR_FX_OBJ_SHOWN + (t - 8)] = 0; break;
    case ASC_OBJECT_IN_FRONT_OF: case ASC_OBJECT_BEHIND: {
      uint8_t* m = h->mem;
      int o = h->mem[BR_ASC_TRACK_OBJECT], x = battleAscRoleOf(h, a1);     // C1/6063-606A `LDA $A014,X`: up to role 08, the
      if (t >= 8) o = t - 8;                                               //   sixth victim (ascRole stops at the fifth)
      if (x < 0) x = 0xFF;                                                 // (a role nobody fills, stored as it is)
      m[BR_FX_OBJ_ORDER_COMBATANT + (o & 0xFF)] = (uint8_t)x;                           // C1/606C-6074
      int idx = (o * 11 + x) & 0xFF;                                 // C1/6077-6083: C1/0089's product, an 8-bit ADC (B = 0)
      m[BR_FX_OBJ_ORDER + idx] = (uint8_t)((o & 0x3F) | (op == ASC_OBJECT_IN_FRONT_OF ? 0x80 : 0x40));  // C1/6084-608B
      if (tr) fprintf(stderr, "asc f%d rel=%d t%d OBJORDER obj%d cmb%d %s\n", h->frames, rel, t, o, x, op == ASC_OBJECT_IN_FRONT_OF ? "before" : "after");
      break; }
    // ---- Priority. D9 pp (C1/753A): an effect object's $AB5F / a combatant's $99B5 (track 4: the list) := pp;
    // DA (C1/7579): back to the defaults $AB57 / $9F3B. Neither is free.
    case ASC_PRIORITY_SET: case ASC_PRIORITY_RESET: {
      uint8_t* m = h->mem;
      if (t >= 8) { int o = t - 8; m[BR_FX_OBJ_PRIORITY + o] = (op == ASC_PRIORITY_SET) ? (uint8_t)a1 : m[BR_FX_OBJ_PRIORITY_DEFAULT + o]; break; }
      for (int i = (t == 4) ? 4 : t; i < 16; i++) {
        int c = battleAscRoleOf(h, i);
        if (c < 0) break;
        if (c < 11) m[BR_OBJ_PRIORITY + c] = (op == ASC_PRIORITY_SET) ? (uint8_t)a1 : m[BR_OBJ_PRIORITY_DEFAULT + c];
        if (t != 4) break;
      }
      break; }
    case ASC_FLASH_ON:
    case ASC_FLASH_OFF: {
      int on = (op == ASC_FLASH_ON);
      if (on) battleAscFlashOn(h, t, a1, rom, romLen); else battleAscFlashOff(h, t);
      if (getenv("CT_BATTLE_ASCTRACE"))
        fprintf(stderr, "ascflash f%d rel=%d t%d op%02X %s\n", h->frames, rel, t, op, on ? "ON" : "OFF");
      break; }
    // ---- The blink, op 6C = C1/5F13 (`6C k n`): with `$5D80 == 0` it is op 6A's body (C1/5E8B) and advances 3,
    // the loop's exit; an effect track just advances 3 (C1/5F95). Else per combatant a non-zero `$A17C,X` counts
    // down (C1/5F3E) and a zero one reloads n and flips `$A187,X`: on = op 69's body (C1/5DDC; free, the op runs
    // again at once), off = op 6A's (the frame spent). A walk that toggles nothing stays (C1/5F91).
    // battle_tech_cyclone_fx.md.
    case ASC_BLINK_WHILE_STORE0: {
      uint8_t* m = h->mem;
      av->isFree = 0;
      if (!m[BR_ASC_STORE]) {                                           // C1/5F17-5F1C -> C1/5E8B, advance 3
        battleAscFlashOff(h, t);
        if (getenv("CT_BATTLE_ASCTRACE")) fprintf(stderr, "ascexit f%d rel=%d t%d op6C\n", h->frames, rel, t);
        break;
      }
      if (t >= 8) break;                                          // C1/5F29-5F2E -> C1/5F95, advance 3
      av->adv = 0;                                                    // C1/5F91 / the $8E = 0 arms: stay
      for (int i = (t == 4) ? 4 : t; i < 16; i++) {
        int c = battleAscRoleOf(h, i);
        if (c < 0) break;
        if (c < 11) {
          if (m[BR_ASC_BLINK_COUNT + c]) m[BR_ASC_BLINK_COUNT + c]--;                     // C1/5F39-5F41 / C1/5F6A-5F6F
          else {
            m[BR_ASC_BLINK_COUNT + c] = (uint8_t)a2;                          // C1/5F43-5F45 / C1/5F74-5F76
            m[BR_ASC_BLINK_ON + c] ^= 1;                                   // C1/5F4A-5F4F / C1/5F7B-5F80
            if (m[BR_ASC_BLINK_ON + c]) { battleAscFlashOn(h, t, a1, rom, romLen); av->isFree = 1; }   // C1/5F54 -> C1/5DDC
            else battleAscFlashOff(h, t);                         // C1/5F59 -> C1/5E8B
            if (getenv("CT_BATTLE_ASCTRACE"))
              fprintf(stderr, "ascblink f%d rel=%d t%d cmb%d %s\n", h->frames, rel, t, c, m[BR_ASC_BLINK_ON + c] ? "ON" : "OFF");
            break;
          }
        }
        if (t != 4) break;
      }
      break; }
    case ASC_SHADOW_ON: case ASC_SHADOW_OFF: {
      if (t >= 8) break;
      for (int k = (t == 4) ? 1 : t; k < 16; k++) {
        int c = h->ascRole[k];
        if (c < 0) break;
        if (c < 11) h->ascShadow[c] = (op == ASC_SHADOW_ON) ? ((h->ascShadow[c] + 1) & 0xFF) : 0;
        if (t != 4) break;
      }
      break; }
    default: return 0;
  }
  return 1;
}

// The script itself: waits, the store, the calls and returns, the sounds, the effect requests.
static void battleAscOpFlow(CtBattleHost* h, CtAscVisit* av) {
  const int rel = av->rel;
  const int t = av->t;
  const uint8_t* const rom = av->rom;
  const long romLen = av->romLen;
  const int tr = av->tr;
  const uint32_t ip = av->ip;
  const int op = av->op;
  const int len = av->len;
  int a1 = av->a1;
  int a2 = av->a2;
  int gx = 0, gy = 0;
  switch (op) {
    case ASC_WEAPON_SOUND_1: case ASC_WEAPON_SOUND_2: {         // 7C / 7D: the weapon's two sounds
      // C1/61EB `LDA $A4E7 / TAX / LDA $CD6D4C,X`, C1/61F5 the same from CD/6DAC; then `STA $1E01 / LDA #18 /
      // STA $1E00 / LDA $A014 / TAX / LDA $1D0C,X / STA $1E02 / JSL C7/0004 / INC $A00F`: cmd 18, the pan is
      // the actor's live X, and the op costs nothing.
      long tb = (op == ASC_WEAPON_SOUND_1 ? ROM_SFX_TBL_7C : (long)ROM_SFX_TBL_7D) + h->mem[BR_ATTACKER_WEAPON];
      int id = (tb < romLen) ? CtRomByte(rom, 0x400000L, (long)(tb)) : 0, a = h->ascRole[0];
      int pan = (a >= 0 && a < 11) ? (BT_LIVEX(h, a) & 0xFF) : 0x80;
      if (battleSfxPostScript(h, 0x18, id, pan) || !gBattleSndOn)
        if (getenv("CT_BATTLE_TRACE"))
          fprintf(stderr, "battlesfx f%d rel=%d op%02X wpn=%02X id=%02X pan=%02X\n", h->frames, rel, op, h->mem[BR_ATTACKER_WEAPON], id, pan);
      break;
    }
    case ASC_WAIT_STORE:                                        // `22 xx yy`: wait until $5D80[xx] == yy (C1/572C)
      // `INY / LDA [$E6],Y / TAX / INY / LDA $5D80,X / CMP [$E6],Y / BEQ +5 / TDC / BRA tail` -- unequal: A = 0
      // and no INC $A00F, so the IP stays and the frame is spent; equal: `INC $A00F / LDA #03`, free, advance 3.
      // (The run-off script parks here on $5D9B, the flag the bank-D1 program runner clears when it ends.)
      if (h->mem[BR_ASC_STORE + a1] != a2) { av->isFree = 0; av->adv = 0; }
      break;
    case ASC_EFFECT_REQUEST:                                    // C1/621B: nn = a1 & 0F operand bytes -> $53.., JSL CD/001B
      // `INY / LDA [$E6],Y / AND #0F / STA $80` then `LDA [$E6],Y / STA $53,X / INY / INX / DEC $80 / BNE`: the count byte
      // itself lands in $53 (its high nibble picks D1/F67A's handler) and the next n-1 bytes in $54.. -- the handlers read
      // them there, so bytes past a short request are the previous request's (kept in the WRAM as the ROM keeps them).
      { uint8_t arg[16]; int n = a1 & 0x0F;
        for (int i = 0; i < n && ip + 1 + i < (uint32_t)romLen; i++) { arg[i] = CtRomByte(rom, 0x400000L, (long)(ip + 1 + i)); h->mem[0x53 + i] = arg[i]; }
        battleFxPalStage(h, arg, n); }
      break;
    case ASC_EFFECT_LOCK_ON: h->mem[BR_EFFECT_LOCK] = 1; break;         // C1/58DE `LDA #01 / STA $CFFF` (costs: no INC $A00F)
    case ASC_EFFECT_LOCK_OFF: h->mem[BR_EFFECT_LOCK] = 0; break;        // C1/58E4 `STZ $CFFF` -- the effect lock D1/F426 reads
    case ASC_STORE_INC: h->mem[BR_ASC_STORE + a1]++; break;           // `34 xx`: INC $5D80,X (C1/5931; free)
    case ASC_PAUSE: h->ascPause[t] = a1; break;                 // pause a1 frames (C1/5714 STA $5DFD,X)
    // The two script counters live in the $5D80 file itself -- $5D9D = $5D80[0x1D] (the rendezvous) and
    // $5D9C = $5D80[0x1C] -- so a `30 1D ..` or `34 1C` touches the same bytes these ops wait on.
    case ASC_WAIT_SYNC2:                                        // wait until $5D9D == a1 (C1/5756)
      if (h->mem[BR_ASC_SYNC_24] == a1) av->isFree = 1;                     //   satisfied -> INC $A00F, fall through
      else { av->isFree = 0; av->adv = 0; }                             //   else re-run this same op next frame
      break;
    case ASC_WAIT_SYNC1:                                        // wait until $5D9C == a1 (C1/5743: `CMP $5D9C /
      if (h->mem[BR_ASC_SYNC_22] == a1) av->isFree = 1;                     //   BEQ` -> INC $A00F, advance 2; else A = 0)
      else { av->isFree = 0; av->adv = 0; }                             //   (X-Strike's victim track `23 02` waits for
      break;                                                    //   both attackers' `35`.)
    case ASC_SYNC1_INC: h->mem[BR_ASC_SYNC_22]++; break;                // INC $5D9C (C1/5940, free)
    case ASC_SYNC2_INC: h->mem[BR_ASC_SYNC_24]++; break;                // INC $5D9D (C1/594B)
    case ASC_STORE_DEC: h->mem[BR_ASC_STORE + a1]--; break;           // `37 xx`: DEC $5D80,X (C1/5956; free) -- ends a 6C
                                                                //   blink on $5D80 (action 76's track 8 `37 00`)
    case ASC_SYNC1_DEC: h->mem[BR_ASC_SYNC_22]--; break;                // DEC $5D9C (C1/5965, free)
    case ASC_SYNC2_DEC: h->mem[BR_ASC_SYNC_24]--; break;                // DEC $5D9D (C1/5970)
    case ASC_STORE_FROM_SYNC1: if (a1 < 0x40) h->mem[BR_ASC_STORE + a1] = h->mem[BR_ASC_SYNC_22]; break;  // `42 xx`: $5D80[xx] := $5D9C (C1/59FA)
    // The three literal stores. `32 nn` sets the rendezvous outright: GATO's song (CD/61F0[0x10] = CD/9EDA)
    // opens track 0 with `24 05 | 3D 00 | 30 1B 01 | 32 0A`, and tracks 3 and 4 wait on 0x0A (`24 0A | 02 09 |
    // 78 AA | ...`), where the song's sound (id 0xAA) and the victim's flinch (anim 9) live.
    case ASC_STORE_SET:                                         // `30 xx yy`: $5D80[xx] := yy (C1/58EC)
      if (a1 < 0x40) h->mem[BR_ASC_STORE + a1] = a2;
      break;
    case ASC_SYNC2_SET: h->mem[BR_ASC_SYNC_24] = (uint8_t)a1; break;    // `32 nn`: $5D9D := nn (C1/590C)
    case ASC_END_TRACK_IF_NO_TARGET: {                           // `25 nn`: end the track unless target nn exists
      if (h->mem[BR_ACTION_ROLES + 4 + a1] & 0x80) { h->ascLive[t] = 0; av->adv = 0; av->isFree = 0;   // C1/577A JMP C1/4CF0
        if (tr) fprintf(stderr, "asc f%d rel=%d t%d track-end (25 %02X: no target)\n", h->frames, rel, t, a1); }
      break; }
    case ASC_SWAP_SYNC1_SYNC2: {                                 // `4A`: swap $5D9C and $5D9D (C1/5A99, free, advance 1)
      uint8_t v = h->mem[BR_ASC_SYNC_22]; h->mem[BR_ASC_SYNC_22] = h->mem[BR_ASC_SYNC_24]; h->mem[BR_ASC_SYNC_24] = v;
      break; }
    case ASC_STORE_COPY:                                         // $5D80[a2] := $5D80[a1] (C1/59E4)
      if (a1 < 0x40 && a2 < 0x40) h->mem[BR_ASC_STORE + a2] = h->mem[BR_ASC_STORE + a1];
      break;
    case ASC_STORE_ADD_CLAMPED:                                  // $5D80[a1] += a2, saturating (C1/5A70)
      if (a1 < 0x40) { int v = h->mem[BR_ASC_STORE + a1] + battleS8(a2);
                       h->mem[BR_ASC_STORE + a1] = (v < 0) ? 0 : (v > 255) ? 255 : v; }
      break;
    // ---- Point arithmetic. A script builds a point in the $5D80 file, places an effect object on it, gives it a
    // heading and drifts it (e.g. GATO's song notes, CD/9EDA tracks 8-12: `33 00 | 3A 1E 09 | 3A 1F D7 | 1A | ... |
    // 85 00 | A8 30`).
    case ASC_STORE_ADD:                                          // `3A xx yy`: $5D80[xx] += yy (C1/597B)
      if (a1 < 0x40) h->mem[BR_ASC_STORE + a1] = (h->mem[BR_ASC_STORE + a1] + a2) & 0xFF;   // 8-bit ADC, wraps (unlike 0x49,
      break;                                                     //   C1/5A70, which saturates)
    case ASC_CALL_SUPER: {                                       // super: a 1-deep call into bank CE
      // C1/56CC: `$A569[obj] = $E6 + 2` (the return, past the 2-byte op), `$E6 = CE/0000[ss*2]`,
      // `$E8 = #CE`, `INC $A00F`, then JMP C1/75BB with A = 0 -- so the call is free and the pointer is
      // replaced, not advanced.
      long tb = (long)ROM_CE_SUPER_TBL + (long)a1 * 2;
      if (tb + 1 < romLen) {
        h->ascRet[t] = ip + (uint32_t)len;
        h->ascIp[t]  = ROM_BANK_CE + (uint32_t)(CtRomByte(rom, 0x400000L, (long)(tb)) | (CtRomByte(rom, 0x400000L, (long)(tb + 1)) << 8));
        av->adv = 0;
        if (tr) fprintf(stderr, "asc f%d rel=%d t%d SUPER %02X -> CE/%04X\n",
                        h->frames, rel, t, a1, CtRomByte(rom, 0x400000L, (long)(tb)) | (CtRomByte(rom, 0x400000L, (long)(tb + 1)) << 8));
      }
      break; }
    case ASC_RETURN:                                             // pop back to the caller (C1/56FB)
      if (h->ascRet[t]) { h->ascIp[t] = h->ascRet[t]; h->ascRet[t] = 0; av->adv = 0; }
      break;
    case ASC_RETURN_IF_STORED_Y_ZERO:                            // C1/5722 `LDA $5D9F / BEQ C1/56FB`: the stored point's Y
      if (h->mem[BR_ASC_STORED_POINT + 1] == 0) {                                 //   at 0 pops back to the caller (the Ice's D7 loop exit);
        // ...through op 1F's own body, whose C1/570E `INC $A00F` makes the pop free: the caller's next op runs in the same
        // frame. (Only the other arm, C1/5727 `LDA #01 / JMP C1/75BB`, costs -- the one the handler scan reads.)
        av->isFree = 1;
        if (h->ascRet[t]) { h->ascIp[t] = h->ascRet[t]; h->ascRet[t] = 0; av->adv = 0; }   //   else `LDA #01`: advance 1
        if (tr) fprintf(stderr, "asc f%d rel=%d t%d POP-IF-ZERO ($5D9F = 0)\n", h->frames, rel, t);
      }
      break;
    case ASC_SOUND: case ASC_SOUND_CMD19: {                      // sound, centre pan (C1/619E)
      uint8_t cmd = (uint8_t)(0x18 + (op - 0x78));               //   cmd = $9895 - #78 + #18
      battleSfxPostScript(h, cmd, (uint8_t)a1, 0x80);            //   id = the script operand, pan #80
      if (getenv("CT_BATTLE_TRACE"))
        fprintf(stderr, "battlesfx f%d rel=%d op%02X track=%d cmd=%02X id=%02X pan=80\n",
                h->frames, rel, op, t, cmd, a1);
      break; }
    case ASC_SOUND_AT_TARGET: case ASC_SOUND_AT_TARGET_CMD19: {  // sound, resolved pan (C1/61C1)
      uint8_t cmd = (uint8_t)(0x18 + (op - 0x7A));
      int pan = 0x80;
      if (battleAscResolve(h, t, a2, &gx, &gy)) pan = gx & 0xFF;    //   pan = $A2B0 = the point's X
      battleSfxPostScript(h, cmd, (uint8_t)a1, (uint8_t)pan);
      if (getenv("CT_BATTLE_TRACE"))
        fprintf(stderr, "battlesfx f%d rel=%d op%02X track=%d cmd=%02X id=%02X pan=%02X\n",
                h->frames, rel, op, t, cmd, a1, pan);
      break; }
    default:                                                     // an op with no case is inert, and named in
      if (tr) fprintf(stderr, "asc f%d rel=%d t%d op %02X has no case (inert, len %d)\n",   //   the trace
                      h->frames, rel, t, op, len);
      break;
  }
}

// battleAscTrack's op: the family that knows it makes the visit.
static void battleAscOp(CtBattleHost* h, CtAscVisit* av) {
  if (battleAscOpTravel(h, av) || battleAscOpCurve(h, av) || battleAscOpAim(h, av) || battleAscOpPose(h, av) || battleAscOpLook(h, av))
    return;
  battleAscOpFlow(h, av);
}

// battleAscTick's per-track pass (C1/4BBE-4C9D and the track's ops): one track's gates, its parks and its ops until
// the frame is spent. Moved out of battleAscTick unchanged (D8); the gates' `continue` is this function's `return`.
static void battleAscTrack(CtBattleHost* h, int rel, int t, const uint8_t* rom, long romLen, int tr) {
  if (!h->ascLive[t]) return;
  // Which tracks run (C1/4BBE-4C9D): 0-3 when live; 4 only when the action has an $AE99 list (C1/4BF7 `LDA $AE99 /
  // ORA $AE9A / BEQ` -- the port's $A018 list is roles 4 on); 5-7 never; 8-15 only while no ShowDamage is up
  // (C1/4C07 `LDA $A3D1 / BEQ / JMP C1/4C9D`).
  if (t >= 5 && t <= 7) return;
  if (t == 4 && h->ascRole[4] < 0) {
    if (tr && !(h->ascGateSaid & 1)) { fprintf(stderr, "asc f%d rel=%d t4 not run (no $A018 list)\n", h->frames, rel); h->ascGateSaid |= 1; }
    return;
  }
  if (t >= 8 && h->mem[BR_SHOWDAMAGE_STATE]) {
    if (tr && !(h->ascGateSaid & 2)) { fprintf(stderr, "asc f%d rel=%d t%d waits (ShowDamage $A3D1=%d)\n", h->frames, rel, t, h->mem[BR_SHOWDAMAGE_STATE]); h->ascGateSaid |= 2; }
    return;
  }
  if (h->ascPause[t] > 0) { h->ascPause[t]--; return; }         // C1/4CB5: the $5DFD countdown
  // A parked move op keeps its cursor: the arm (C1/5008 / C1/63E3: `$A337 := 1`, `$A3A9,X` := the op's length) ends
  // with `LDA #00 / JMP C1/75BB`, and every later visit tests the service's finished flag $A19D -- clear: advance 0
  // (C1/653B); set: `STZ $A337` and advance by $A3A9 (C1/63F0 -> C1/6540). A zero count still parks one tick. The
  // tick itself is battleAscMoverFrame's. battle_pc_physical_script.md.
  if (h->ascMvOn[t] || h->ascMvN[t] > 0 || h->ascMvTicked[t]) {   // parked on a move op's travel (C1/63EB)
    if (h->ascMv90[t] >= 0) h->ascScr90 = h->ascMv90[t];          //   (a parked 98/9A's re-visit: C1/629E)
    if (h->ascMvOn[t] && h->ascMvDone[t]) {                       // $A19D set: the visit releases the op
      h->ascMvOn[t] = 0; h->ascIp[t] += (uint32_t)h->ascParkLen[t]; h->ascParkLen[t] = 0;
    }
    return;
  }
  if (h->ascFwdOn[t]) {                                           // parked on a move-forward (op A8/A9)
    // The service (mode 2, CF/F194 / CF/F61F) moves the object in battleAscMoverFrame, before the tracks; the op's
    // own visit runs every frame after it (A8 waits for the finished flag; A9 / A2 re-test the way ahead,
    // battleAscA9Revisit). A release costs the frame (C1/6CEE has no `INC $A00F`) -- hence the `continue` either
    // way.
    if (h->ascFwdOp[t] != ASC_FORWARD ? battleAscA9Revisit(h, t, rel, tr) : !h->ascFwdDone[t]) return;  // stay parked
    h->ascFwdN[t] = 0; h->ascFwdOn[t] = 0;                        // released (A8: C1/6A21; A9: C1/6B94),
    if (t >= 8) h->mem[BR_FX_MOVER_LIVE + (t - 8)] = 0;                     //   the effect object's C1/6AE1 `STZ $A342,X`
    h->ascIp[t] += (uint32_t)h->ascParkLen[t]; h->ascParkLen[t] = 0;   //   `LDA #02 / JMP C1/75BB` (C1/6AEB / C1/6CEE)
    return;
  }
  for (int guard = 0; guard < 64; guard++) {
    uint32_t ip = h->ascIp[t];
    if ((long)ip + 1 >= romLen) { h->ascLive[t] = 0; break; }
    int op = CtRomByte(rom, 0x400000L, (long)(ip));
    int cls = battleAnimOpClass(rom, romLen, op);
    // The end waits out the numbers. C1/4CF7 (op 01 and every op sharing it) is `LDA $A3D1 / BEQ ->4D00 / TDC / JMP C1/75BB`:
    // while a ShowDamage is up the op advances 0 with no INC $A00F -- the track parks on it, the frame spent -- and only a
    // clear $A3D1 reaches C1/4D00 `INC $9876`.
    if (cls == ANIM_ENDACT && h->mem[BR_SHOWDAMAGE_STATE]) {
      if (tr && !(h->ascGateSaid & 4)) { fprintf(stderr, "asc f%d rel=%d t%d end-action waits (ShowDamage $A3D1=%d)\n", h->frames, rel, t, h->mem[BR_SHOWDAMAGE_STATE]); h->ascGateSaid |= 4; }
      break;
    }
    if (cls == ANIM_TRACKEND || cls == ANIM_ENDACT) {             // 00 Return / 01 EndTech (C1/4CF0,4CF7):
      h->ascLive[t] = 0;                                          //   this track (or the script) is done.
      if (cls == ANIM_ENDACT) {                                   // C1/4CF7 -> C1/4D00 `INC $9876`: the action
        h->mem[BR_ACTION_SCRIPT_ENDED]++;                                         //   loop's exit test (C1/40CE) sees it this frame
        if ((h->actEndByScript || h->actScriptEnd) && h->actEndRel <= 0) h->actEndRel = rel;   //   (its test follows C1/4BBE)
      }
      if (tr) fprintf(stderr, "asc f%d rel=%d t%d %s\n", h->frames, rel, t,
                      cls == ANIM_TRACKEND ? "track-end" : "end-action");
      break;
    }
    int len = (op == ASC_RETURN) ? 1 : battleAnimOpLenAt(rom, romLen, ip);  // 1F: C1/56FB advances by A=0 after
    if (len < 0) {                                                //   replacing $E6, so it has no `A9 len`
                                                                  //   tail for the length scan to find
                                                                  // unknown op -> stop
      h->ascLive[t] = 0; h->ascStall = 1;
      if (tr) fprintf(stderr, "asc f%d rel=%d t%d STOP unknown op %02X\n", h->frames, rel, t, op);
      break;
    }
    int a1 = (len > 1) ? CtRomByte(rom, 0x400000L, (long)(ip + 1)) : 0, a2 = (len > 2) ? CtRomByte(rom, 0x400000L, (long)(ip + 2)) : 0;
    int isFree = battleAscOpFree(rom, romLen, op), adv = 1;
    { CtAscVisit av = { rel, t, tr, rom, romLen, ip, op, cls, len, a1, a2, adv, isFree };
      battleAscOp(h, &av); adv = av.adv; isFree = av.isFree; }
    if (adv) h->ascIp[t] += (uint32_t)len;
    if (!isFree) break;                                            // $A00F clear -> the frame is spent
  }
}

void battleAscTick(CtBattleHost* h, int rel) {
  long romLen = 0; const uint8_t* rom = CtBattleRom(&romLen);
  if (!h->ascOn || !rom) return;
  static int tr = -1; if (tr < 0) { const char* e = getenv("CT_BATTLE_ASCTRACE"); tr = (e && *e) ? 1 : 0; }
  // CT_BATTLE_ASCIP: every track's script cursor, printed on the frames it moves -- the port's side of the
  // oracle's `--monitor "7E5DBD:16" --diff` ($5DBD + 4*track = the cursor, C1:4CEF its per-op writer).
  static int ipTr = -1; if (ipTr < 0) { const char* e = getenv("CT_BATTLE_ASCIP"); ipTr = (e && *e) ? 1 : 0; }
  uint32_t ipWas[16]; memcpy(ipWas, h->ascIp, sizeof ipWas);
  uint8_t linkWas[8]; memcpy(linkWas, h->mem + BR_FX_OBJ_LINK, sizeof linkWas);   // (the links the frame's chain reads: battleFxObjFollow)
  battleEffectMoverFrame(h);                                      // CF/EFED: the scratch objects' mover, once a frame
  battleAscMoverFrame(h, rel, tr);                                // ...and the tracks' slides and move-forwards (CF/EFAF)
  // CF/E756 JSR CF/ED18, the afterimage recorder: in the IRQ chain (CF/E74B, after the stepper and the links), i.e. before
  // the main loop's script runs this frame's ops -- an `A4` armed on frame N is first recorded on N+1, with N+1's point.
  battleTrailRecord(h);
  if (!h->composeHeld) battleTrailCompose(h);                      // CF/E764's gate, CF/E778 -> CF/E909-E91E -> CF/E92C
  h->ascScr90 = 6;                                                // C1/4212 (C1/40C1, before C1/4BBE): `INC $90 / CMP #06 / BNE`
  battleOamMainLoopHead(h);                                       // (the IRQ chain's work above, the main loop's below)
  battleAscPoseTick(h);                                           // C1/423A: the pose engine, once per frame
  battleFxObjService(h);                                          // C1/40B9 JSL CC/F278: the effect objects' animations
  battleFxPalCycleService(h);                                     // C1/40BD JSL CC/F1E7: the four palette cycles
  // C1/4212 (C1/40C1, before the tracks): the bound points. `81..84 tt` / `47 48 tt` (C1/623C) keep $A4E8[k] = tt+1,
  // and every frame the point $5DA0[k*2] follows resolve(tt) (e.g. X-Strike's `82 00` / `84 01` bind $5DA2 and $5DA6
  // to the two attackers' live feet, the ends of the slash its program draws with op D9).
  for (int k = 0; k < 6; k++) {
    int b = h->mem[BR_ASC_POINT_BINDING + k], gx, gy;
    if (b && battleAscResolve(h, -1, b - 1, &gx, &gy)) { h->mem[BR_ASC_BOUND_POINT + k * 2] = (uint8_t)gx; h->mem[BR_ASC_BOUND_POINT + 1 + k * 2] = (uint8_t)gy; }
  }
  battleMirrorRefresh(h);                                         // C1/40C8 JSR C1/283D, every frame of the action, before
                                                                  //   the tracks (C1/40CB JSR C1/4BBE)
  memcpy(gPassFeet, h->mem + BR_FOOT_X, 11); memcpy(gPassFeet + 11, h->mem + BR_FOOT_Y, 11);   // (the pass's feet: above)
  gPassFeetHost = h; gPassFeetFrame = h->frames;
  for (int t = 0; t < 16; t++) battleAscTrack(h, rel, t, rom, romLen, tr);
  // The script's own end disarms the interpreter: op 00 kills one track (C1/4CF0 `LDX $A010 / STZ $5DAC,X`), op 01
  // ends the action (C1/4CF7 -> C1/4D00 `INC $9876`, which C1/40CE loops on). `ascOn` follows the tracks, not the
  // action window (otherwise battleStanceRender would keep drawing the last published pose into the next action).
  // CF/E753 `JSR CF/ECC2` -- the links, after this frame's movement -- then the compose (CF/E8AF): the port's movement
  // is complete here.
  battleLinkParts(h);                                              // CF/E75C: after this frame's movers (CF/E750)
  battleFxObjFollow(h, linkWas);
  // A script's teleport of an effect object (C1/5652-5664) is the main loop's, after this frame's IRQ chain: the links
  // (CF/ECC2) copied the point as it stood before it, so an object linked to it through bit 6 (CF/ECEF-ED0E) keeps
  // that point until the next frame's links. battle_picture_lags.md.
  if (gFxPosScript) {
    uint8_t* s = h->mem;
    int pm = gFxPosScript & 0xFF;
    for (int o = 7; o >= 0; o--) {                                 // CF/ECC5-ED13's order (X = 7..0)
      int link = linkWas[o];
      if ((link & 0x80) || !(link & 0x40)) continue;
      int k = link & 7;
      if (!(pm & (1 << k))) continue;
      gFxPreX[o] = gFxPreX[k]; gFxPreY[o] = gFxPreY[k]; pm |= 1 << o;
      s[BR_FX_OBJ_X + 2 * o] = (uint8_t)gFxPreX[k]; s[BR_FX_OBJ_X + 1 + 2 * o] = (uint8_t)(gFxPreX[k] >> 8);
      s[BR_FX_OBJ_Y + 2 * o] = (uint8_t)gFxPreY[k]; s[BR_FX_OBJ_Y + 1 + 2 * o] = (uint8_t)(gFxPreY[k] >> 8);
      h->ascScrX[8 + o] = gFxPreX[k] & 0xFF; h->ascScrY[8 + o] = gFxPreY[k] & 0xFF;
    }
    gFxPosScript = pm;
  }
  if (!h->composeHeld) for (int o = 0; o < 8; o++) {
    const uint8_t* m = h->mem;
    int px = m[BR_FX_OBJ_X + 2 * o] | (m[BR_FX_OBJ_X + 1 + 2 * o] << 8), py = m[BR_FX_OBJ_Y + 2 * o] | (m[BR_FX_OBJ_Y + 1 + 2 * o] << 8);
    if (gFxPosScript & (1 << o)) { px = gFxPreX[o]; py = gFxPreY[o]; }   // (a script's teleport: the next frame's)
    h->fxObjCmp[o].x = (int16_t)((px + h->fxObjCmp[o].ox) & 0xFFFF);
    h->fxObjCmp[o].y = (int16_t)((py + h->fxObjCmp[o].oy) & 0xFFFF);
  }
  gOamFxPosScript |= gFxPosScript;
  for (int o = 0; o < 8; o++) if (gFxPosScript & (1 << o)) { gOamFxPreX[o] = gFxPreX[o]; gOamFxPreY[o] = gFxPreY[o]; }
  gFxPosScript = 0;
  if (ipTr) for (int t = 0; t < 16; t++)
    if (h->ascIp[t] != ipWas[t]) fprintf(stderr, "ascip f%d rel=%d t%d %04X\n", h->frames, rel, t, h->ascIp[t] & 0xFFFF);
  if (ipTr) for (int t = 0; t < 4; t++) {                           // ...and the live foot of each role's combatant
    int c = h->ascRole[t];                                          //   as the frame leaves it, on change: the port's
    if (c < 0 || c >= 11) continue;                                 //   side of --monitor 7E1D0C:11,7E1D23:11
    int xy = ((BT_LIVEX(h, c) & 0xFF) << 8) | (BT_LIVEY(h, c) & 0xFF);
    if (xy != h->ascFootWas[c]) { h->ascFootWas[c] = xy;
      fprintf(stderr, "ascfoot f%d rel=%d cmb%d (%d,%d)\n", h->frames, rel, c, xy >> 8, xy & 0xFF); }
  }
  { int anyLive = 0;                                                // a live track the loop never runs (5-7, or 4
    for (int t = 0; t < 16; t++)                                    //   without an $A018 list) cannot end, and holds
      if (h->ascLive[t] && !(t >= 5 && t <= 7) && !(t == 4 && h->ascRole[4] < 0)) { anyLive = 1; break; }   // nothing
    if (!anyLive) {
      if (getenv("CT_BATTLE_ASCTRACE"))
        fprintf(stderr, "asc off f%d rel=%d (every track ended)\n", h->frames, rel);
      h->ascOn = 0;
      for (int c = 0; c < 11; c++) h->ascPmPose[c] = -1;   // stop publishing the last pose
    } }
  battleOrbitTrace(h);
  battleM4Trace(h);
}
