// battle_script_place.c - where a script's combatants are: their feet, the points an operand names, the facing, the
// slides and hops.
#include <stdlib.h>
#include "battle_ram.h"
#include "romview.h"
#include "tables/battle_trig.h"  // ctBattleFaceTab: the facing ops' aim law (C1/0222)
#include "battle_script_priv.h"

// The track's live position. A combatant role reads/writes the shared live foot; a scratch object owns its own.
void battleAscGetPos(const CtBattleHost* h, int t, int* x, int* y) {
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
void battleAscFootMark(const CtBattleHost* h, int c) {
  if (c < 0 || c >= 11) return;
  if (!(gOamPosScript & (1 << c))) { gOamPreX[c] = h->mem[BR_FOOT_X + c]; gOamPreY[c] = h->mem[BR_FOOT_Y + c]; }
  gOamPosScript |= (uint16_t)(1 << c);
}
uint16_t gOamHopScript;   // bit c: a script's op C4 / C5 (C1/6FC9 / C1/6FE1) stepped combatant c's offset `$A4AF` this frame
int gOamPreHop[11];       // ...and the offset the frame's service left there, before the op's first step
uint8_t gOamPreHopX[11];  // ...and the X offset `$A4A4` beside it (op 2B zeroes both)
void battleOamHopBefore(const CtBattleHost* h, int c) {
  if (c < 0 || c >= 11 || (gOamHopScript & (1 << c))) return;
  gOamPreHop[c] = h->ascHopY[c]; gOamPreHopX[c] = h->mem[BR_DRAW_OFFSET_X + c]; gOamHopScript |= (uint16_t)(1 << c);
}
// ...and an EFFECT OBJECT's point (C1/561F's other branch, a track >= 8: C1/5652 writes $A240,X / $A250,X). The
// frame's compose ran before it in the IRQ chain, right after the movers (CF/E750 .. CF/E8AF), so a script-placed
// object is on the screen a picture after one its mover stepped. battleFxPosScriptMark keeps the point of before the
// write for this frame's compose. battle_picture_lags.md.
uint8_t gFxPosScript;     // bit o: a script's teleport wrote effect object o's point this frame
int gFxPreX[8], gFxPreY[8];                                // its point before the write
// ...and the same marks for the compose's copy (battle_nmi.c battleOamPosesKeep: the builder's CF/EEEB reads `$A240` / `$A250`),
// kept past the tick's end; battleOamPosesBefore clears them at the next tick's head.
uint8_t gOamFxPosScript; int gOamFxPreX[8], gOamFxPreY[8];
void battleFxPosScriptMark(const CtBattleHost* h, int t) {
  if (t < 8 || t >= 16 || (gFxPosScript & (1 << (t - 8)))) return;
  const uint8_t* m = h->mem; const int o = t - 8;
  gFxPreX[o] = m[BR_FX_OBJ_X + 2 * o] | (m[BR_FX_OBJ_X + 1 + 2 * o] << 8);
  gFxPreY[o] = m[BR_FX_OBJ_Y + 2 * o] | (m[BR_FX_OBJ_Y + 1 + 2 * o] << 8);
  gFxPosScript |= (uint8_t)(1 << o);
}
void battleAscSetPos(CtBattleHost* h, int t, int x, int y) {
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
void battleAscFwdService(CtBattleHost* h, int t, int rel, int tr) {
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
// The role byte k of the action, `$A014 + k` (C1 handlers: `LDA $A014,X`; the list walks C1/4D79 & co. `LDA $A018,X` up
// to a byte with bit 7). Roles 0-3 are the interpreter's own (ascRole); 4 on is the WRAM table CC/F156 built, which holds
// the WHOLE victim list -- ascRole keeps only its first four, so a fifth victim ($A01C, a five-enemy spell) was lost.
// -1 for a byte with bit 7.
int battleAscRoleOf(const CtBattleHost* h, int k) {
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
// C1/762E's mode table (`TAY / ASL / TAX / JSR ($79D3,X)`, 64 entries): battle_enemy_anim_script.md, "Source notes".
// Every mode but 12 (C1/767D, a bare RTS) stores its point into $A2B0/$A2B2; mode 16 (C1/76D8) puts the X sum / 3 in
// both (a ROM quirk, kept). A combatant that is not there (a role of FF) returns 0 and the caller leaves the op inert.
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
int battleAscResolve(CtBattleHost* h, int self, int mode, int* gx, int* gy) {
  if (!battleAscResolvePt(h, self, mode, gx, gy)) return 0;
  h->mem[BR_RESOLVED_POINT_X] = (uint8_t)*gx; h->mem[BR_RESOLVED_POINT_Y] = (uint8_t)*gy;
  return 1;
}
// $96DB,X := facing, for the track's combatant. An enemy's byte is the $96DE model (enFacing -- the mover aims
// and these script ops are its only writers: C1:37F2/3B1D/600C/6B25), which the pose engine reads for the
// window column; a PC's byte is $96DB+seat (pcFacing). A scratch/effect object keeps its own ($A230,X) and is
// not a sprite here.
void battleAscSetFacing(CtBattleHost* h, int cmb, int facing) {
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
int battleAscFaceMode(CtBattleHost* h, int mode, int sx, int sy) {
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
void battleAscQuarterGoal(int lx, int ly, int* gx, int* gy) {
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
void battleAscSlideArm(CtBattleHost* h, int t, int gx, int gy) {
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
void battleAscHopArm(CtBattleHost* h, int t, int lx, int ly, int gx, int gy, int mm, int down) {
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
void battleAscSlideStep(CtBattleHost* h, int t) {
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
