// battle_move.c - the enemy battlefield movement (the mode machine C1/3714 and its classes).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include "romview.h"
#include "battle.h"
#include "rom_verify.h"
#include "rom_census.h"
#include "tables/battle_trig.h"  // ctBattleAtanTab / ctBattleFaceTab
#include "battle_internal.h"
#include "battle_ai.h"
#include "battle_effects.h"
#include "battle_move.h"

// ---- Enemy battlefield movement (disasm/notes/battle_enemy_move_target.md sec. A, wave-2 addendum) ----
// GATO walks to his victim before the block-1 physical (approach), strikes adjacent, then walks away (return); the
// song is sung in place. The live per-combatant position is the $7E image at $1D0C+cmb (X) / $1D23+cmb (Y) (what the
// ROM's box test and our render read); the mover writes the enemy rows through the slot-indexed $1D0F/$1D26 alias
// ($1D0C+3+slot == $1D0C+(slot+3)). A fight with no walking enemy leaves mvMode 0, so this is inert there.

// atan2 (C1/0222). Returns the bearing 0..255 (0x100 = a full turn; 0x40 = +90deg = the mover's +Y).
// D3/D4 = operand-1 (X,Y), D5/D6 = operand-2 (X,Y): dx=D3-D5, dy=D4-D6. First-octant magnitude from ctBattleAtanTab
// (C0/F300, 32x32 index (|dy|>>3)*32 + (|dx|>>3)), quadrant folded from the dx/dy signs as C1/0223-0298.
// (The approach passes self,target -> toward; the return passes target,self.)
int battleAtan2(int D3, int D4, int D5, int D6) {
  int dxr = (D3 - D5) & 0xFF, D8 = ((D3 - D5) < 0) ? 0xFF : 0x00;   // signed 16-bit dx = D7/D8
  int dyr = (D4 - D6) & 0xFF, DA = ((D4 - D6) < 0) ? 0xFF : 0x00;   // signed 16-bit dy = D9/DA
  int DE = ((dxr ^ D8) - D8) & 0xFF;                                // |dx| = (dx ^ sign) - sign  (C1/023C)
  int E0 = ((dyr ^ DA) - DA) & 0xFF;                                // |dy|                       (C1/0247)
  int E2 = (((E0 & 0xF8) << 2) + (DE >> 3)) & 0x3FF;                // (|dy|>>3)*32 + (|dx|>>3)    (C1/0254)
  int DB = ctBattleAtanTab[E2];                                     // first-octant atan          (C1/026E)
  if (D8 & 0x80) {                                                  // dx < 0
    if (!(DA & 0x80)) DB = (0 - DB) & 0xFF;                         //   dy >= 0 -> -angle         (C1/0290)
    /* dy < 0 -> DB unchanged (C1/0296) */
  } else {                                                         // dx >= 0
    DB = (DA & 0x80) ? ((0x80 - DB) & 0xFF)                         //   dy < 0  -> 0x80 - angle   (C1/0284)
                     : ((0x80 + DB) & 0xFF);                        //   dy >= 0 -> 0x80 + angle   (C1/027C)
  }
  return DB & 0xFF;
}
// The same, leaving the direct page C1/0222 leaves: the operands $D3-$D6, the signed differences $D7/$D8 and $D9/$DA, the
// magnitudes $DE/$DF and $E0/$E1, $DC/$DD = $DE >> 3 (16-bit), the table index $E2/$E3 and the bearing $DB.
int battleAtan2Dp(uint8_t* s, int D3, int D4, int D5, int D6) {
  s[0xD3] = (uint8_t)D3; s[0xD4] = (uint8_t)D4; s[0xD5] = (uint8_t)D5; s[0xD6] = (uint8_t)D6;
  int d7 = (D3 - D5) & 0xFF, d8 = (D3 & 0xFF) < (D5 & 0xFF) ? 0xFF : 0x00;   // 0222-022D SEC / SBC / LDA #00 / SBC #00
  int d9 = (D4 - D6) & 0xFF, da = (D4 & 0xFF) < (D6 & 0xFF) ? 0xFF : 0x00;   // 022F-023A
  int de = ((d7 ^ d8) - d8) & 0xFF, e0 = ((d9 ^ da) - da) & 0xFF;          // 023C-0250
  int dc = de >> 3, e2 = (((e0 & 0xF8) << 2) + dc) & 0xFFFF;                // 0252-0265
  s[0xD7] = (uint8_t)d7; s[0xD8] = (uint8_t)d8; s[0xD9] = (uint8_t)d9; s[0xDA] = (uint8_t)da;
  s[0xDE] = (uint8_t)de; s[0xDF] = 0; s[0xE0] = (uint8_t)e0; s[0xE1] = 0;
  s[0xDC] = (uint8_t)dc; s[0xDD] = 0; s[0xE2] = (uint8_t)e2; s[0xE3] = (uint8_t)(e2 >> 8);
  int db = battleAtan2(D3 & 0xFF, D4 & 0xFF, D5 & 0xFF, D6 & 0xFF);
  s[0xDB] = (uint8_t)db;
  return db;
}
int CtBattleAimFacing(int sx, int sy, int tx, int ty) {              // faceTab[atan2] -- the shared aim law
  return ctBattleFaceTab[battleAtan2(sx, sy, tx, ty) & 0xFF];
}
// The trig multiply shared by the mover CF/F9FB (scale = phase) and the C1/01F9 sin/cos step (scale = $AE):
// offset = scale * signedSin(angle) >> 8, returned as a signed offset byte (the low byte of
// ((scale*lo)>>8 + scale*hi), i.e. the CF/FA1B..FA36 8x16 hardware-multiply tail). signedSin =
// ctBattleSinTab[(angle<<2)&0x3FF], negated when the index >= 0x200 (the ROM's EOR #FFFF/INC A). Returns
// 0..255; interpret as int8 for the position delta.
int battleTrigMul(int angle, int scale) {
  int idx = (angle << 2) & 0x3FF;
  int t = ctBattleSinTab[idx];
  int tv = (idx >= 0x200) ? ((-t) & 0xFFFF) : (t & 0xFFFF);         // signed 16-bit sine
  int lo = tv & 0xFF, hi = (tv >> 8) & 0xFF;
  int sum = (((scale * lo) >> 8) + scale * hi) & 0xFFFF;            // scale*trig, high-of-low + high
  return sum & 0xFF;                                               // signed offset byte
}
int battleS8(int v) { return (v & 0x80) ? (v - 0x100) : v; }  // byte -> signed offset

// Per-combatant box half-extent $971E[cmb] (X) / $9729[cmb] (Y). The ROM stages them from the enemy's E4/F600 record
// bytes +7 / +8 -- CC/EBBE `LDA $E4F607,X / STA $9721,Y`, CC/EBC5 `LDA $E4F608,X / STA $972C,Y` (Y = the slot);
// a PC gets 8/8 (e.g. Hetake 16/16, Beetle 8/16, Avian Chaos 2/16, Imp 14/20).
int battleMoveExtent(int cmb, int id) {
  if (cmb < 3) return 8;                                            // PC ($971E[0..2] = 0x08)
  const uint8_t* fer = CtBattleFieldEnemyRecs();
  return (fer && id >= 0 && id < 256) ? fer[(size_t)id * 10 + 7] : 8;
}
int battleMoveExtentY(int cmb, int id) {
  if (cmb < 3) return 8;                                            // PC ($9729[0..2] = 0x08)
  const uint8_t* fer = CtBattleFieldEnemyRecs();
  return (fer && id >= 0 && id < 256) ? fer[(size_t)id * 10 + 8] : 8;
}

// Arm a movement segment: latch the mode + move-target (the mode-change writer C1/336A stamps $974A only).
// The standing $9897 countdown is not touched: it free-runs from combat-live (the staged $989F+slot stagger,
// $989F reloads) and times the first handler pass.
// MVTRACE: a segment start, with the counter it inherits (never re-seeded here: CF/F98C and CC/EBE0 are $9819's
// only writers).
static void battleMvSegStartTrace(const CtBattleHost* h, int slot) {
  static int mv = -1; if (mv < 0) { const char* t = getenv("CT_BATTLE_MVTRACE"); mv = (t && *t) ? 1 : 0; }
  if (mv) fprintf(stderr, "mvseg f%d slot%d start mode%d cad=%d period=%d step=%d angle=%d base=(%d,%d)" CT_BATTLE_NL,
                  h->frames, slot, BT_MVMODE(h, slot) & 0xFF, BT_MVSEGCAD(h, slot), BT_MVSEGPERIOD(h, slot), BT_MVPHASESTEP(h, slot),
                  BT_MVANGLE(h, slot) & 0xFF, BT_MVBASEX(h, slot), BT_MVBASEY(h, slot));
}
void battleMoveArm(CtBattleHost* h, int slot, int mode, int tgtCmb) {
  // The arm is a request. $5E0D,X (mvReq) is what every arm site writes -- C1/9833 / C1/9891 (the AI decode,
  // mode 0 included), C1/3793 (class 0) -- and the live mode $974A,X (mvMode) has one writer, the idle-tick walk's
  // commit C1/3364 (battle_enemy_move_modes.md V19), 1..6 frames later at the next visit of the slot's group.
  // (mvTarget is not written here: $5E15 -> $9752 is copied by the mode machine's own pass, C1/3742-374A, before any
  // handler reads it.)
  // $5E15,X itself is kept too: the attack's turn reads its target there (C1/99CE, battleAiTurn).
  // (Not `$9752,X` itself: the mode machine's own pass copies `$5E15` -> `$9752` (C1/3742-374A, battleModeMachine3714),
  // and until then the byte keeps the last target. MEASURED on the rule's cartridge, route leg 124: enemy 1's arm at
  // f27755 (`$5E16` = FF) leaves `$9753` = 02 until C1/374D's FF on f27762; the port wrote its lead-PC stand-in, 00.)
  BT_MVREQ(h, slot) = mode; (void)tgtCmb;
  h->mem[0x5E15 + slot] = (uint8_t)tgtCmb;                          // C1/9833 / C1/9894 STA $5E15,X
}

// C1/8DA4-8E15 -- the enemy's command decoded: the turn's C1/ACF2 header (battleAiActionHeader, by the caller), then
// C1/8E15's staging and the effect (C1/D7C4 / C1/D8D1 -> the C1/D2DE chain: the hit roll, the formula, the cut, the
// rider, the extra effect) -- all in the turn, before C1/4058; battleArrive opens the window after C1/4058's two
// waits, so the damage and the status land two frames before `$A013`.
void battleArriveDecode(CtBattleHost* h, int atk) {
  uint8_t* s = h->mem;
  if (h->mvPendAtk != atk || h->mvPendDecoded) return;
  int tgt = h->mvPendTgt, isTech = h->mvPendTech;
  if (tgt < 0 || !battleAlive(s, tgt)) {                            // victim died mid-think -> just reload (no window)
    h->mvPendAtk = -1; h->mvPendTgt = -1; h->mvPendTech = 0; h->mvPendDecoded = 0;
    battleAtbLoad(s, atk); battleAtbRearm(s, atk);
    // ...and end the turn as a span end would: C1/8E4A's step and C1/881C's eval (battleSpanEndArm). The ROM has no
    // such path -- its action runs synchronously inside the turn, so the victim cannot die between the two -- but
    // this engine's think can be held under another window; without this the pointer keeps its entry, uncommitted
    // work stays pending, and the next turn replays the same action.
    if (atk >= 3 && atk < 11) battleSpanEndArm(h, atk - 3);
    return;
  }
  h->mvPendDecoded = 1;
  h->actCrit = 0; h->actCritFlash = 0; h->actMiss = 0;             // battle_miss_evade.md: reset (physical compute sets it; a tech never misses here)
  // An enemy tech runs the pipeline an attack runs (C1/8E15 JSR C1/D7C4 stages its class-2 header, whose +0 = 03
  // dispatches the same C1/D2DE chain -- DC64, E0F5, E65F, DCAD, D338's rider); $AEE3 is the turn's op, C1/8D7E.
  s[0xAEE3] = isTech ? 0x02 : 0x01;
  battleShowRecordsClear(s);                                        // FD/ACEE at the enemy's command (C1/8835..)
  { int list[8], n = h->mvPendTgtN;                                // the effect, on the turn's frame, on the victim
    if (n < 1 || n > 8) n = 1;                                     //   list C1/C1DD built (records staged per victim)
    for (int i = 0; i < n; i++) list[i] = h->mvPendTgtList[i];
    list[0] = tgt;
    battleEnemyExecute(h, atk, n, list); }
}
void battleArrive(CtBattleHost* h, int atk) {
  uint8_t* s = h->mem;
  if (h->mvPendAtk != atk) return;
  if (!h->mvPendDecoded && !h->mvPendHdr) battleArriveDecode(h, atk);   // (a dispatch that skipped C1/4058's point)
  if (h->mvPendAtk != atk) return;                                  //   ...whose victim had died
  int tgt = h->mvPendTgt, isTech = h->mvPendTech, hdr = h->mvPendHdr;
  h->mvPendAtk = -1; h->mvPendTgt = -1; h->mvPendTech = 0; h->mvPendDecoded = 0; h->mvPendHdr = 0;
  if (hdr) {                                                        // C1/AC57 at once (battleAiTurn's BT_AI_ACT_HDR): no
    h->actCrit = 0; h->actCritFlash = 0; h->actMiss = 0;            //   decode ran, so no victim value of this port's is
    h->actValue = 0;                                                //   applied at the close; C1/EC7F's $B328 slots are
    h->actTgtN = 1; h->actTgtList[0] = tgt; h->actTgtVal[0] = 0; h->actTgtApply[0] = 0;   //   the span end's (not ported here)
  }
  // Every action opens on a clean slate, as in battleOpenAction: C1/4058's action machine calls `JSL CC/F06B` at
  // the action's open (C1/405B) and close (C1/4119), its only two call sites. CC/F06B zeroes $5D80..$5E0C (the script
  // state), $A240..$A27F (the effect objects), $A124..$A1A7 (the pose engine), FF-fills the roles $A014, and clears
  // $9876/$A21F/$A012/$A3D1. Note: a stale actTechId would make the Cyclone's whirl and blink re-fire on an enemy
  // tech (battleWhirlRender tests actIsTech and actTechId).
  h->actTechId = 0; h->actItemId = 0;                             // == battleOpenAction's own reset
  if (!h->actOpenWiped) { s[0xA0FD]++; CtBattlePcLadderWipe(h); }  // C1/4058-405B at the open -- unless C1/4058 ran it
  h->actOpenWiped = 0;
  battleOpen409C(h);                                        // CC/F102 at C1/409C, before INC $A013
  battleOpenPass40A3(h);                                    // C1/40A3 JSR C1/10FA
  s[0xAEE3] = hdr ? (uint8_t)h->mvPendAee3 : (isTech ? 0x02 : 0x01);   // (C1/8D7E's op: another enemy's eval may run in
                                                                    //   the port's think between the decode and the open;
                                                                    //   a C1/AC57-at-once turn's is its handler's: 05/07/02/10/16)
  h->actActive = 1; h->actAttacker = atk; h->actTarget = tgt;
  // The attack script's own facing stamp (writer C1:600C, battle_facing_engine.md sec. 4.1): a physical window
  // opens facing the victim regardless of what the walk last stamped.
  if (atk >= 3 && atk < 11 && !isTech && tgt >= 0 && tgt < 11) {
    int b = battleAtan2(BT_LIVEX(h, atk), BT_LIVEY(h, atk), BT_LIVEX(h, tgt), BT_LIVEY(h, tgt));
    h->mvFacing[atk - 3] = ctBattleFaceTab[b & 0xFF];
    BT_ENFACING(h, atk - 3) = h->mvFacing[atk - 3];
  }
  battlePcAtkArm(h);                                            // arm Crono's physical approach mover (no-op for enemies)
  h->sfxAtkPosted = 0; h->actStart  = h->frames; h->actApplied = 0; h->popupSpawned = 0; h->critFlash2Done = 0; h->ascLoaded = 0;
  h->actSpan   = battleActionSpan(h, atk, isTech);
  battleFxStageCfg(h);                                          // C1/4693 / C1/45BB / C1/476F: $987A..$9886
  // Note: $95DB is not an action gate but the command sub-mode (0 command level / 1 Tech / 2 Item); the confirm
  // clears it and it stays 0 through the action span. The action gate is $A013 (C1/40A6).
  s[0xA013] = 1;                                                    // freeze (C1/40A6): the span begins adjacent
  // ...and CC/F156 stages the roles in the same open, not at the script's load: `$A014 = $AE91`, `$A015/$A016 =
  // $AE97/$AE98`, the victims from the masks (battleRoleVictims). The effect load reads them before the script is
  // loaded: CD/0EBD picks effect 88 / 89 / 8A by `$A018 == 7` / `$A017 == 7`. MEASURED on the rule's cartridge, Lavos's
  // last form's revive (AI op 16, header 09 02 7A 00): `$A013` 01 with `$A014` 09 and `$A017` 07 on the same frame.
  battleRolesAtOpen(s);
  battleTrace(h, "enemy-arrive");
}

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
static void battleMoveReacquire(CtBattleHost* h, int slot) {
  uint8_t* s = h->mem;
  if (!BT_ENARRIVE(h, slot)) return;                                  // C1/3774 BEQ -> RTS -- before the store: an
                                                                   //   enemy that never arrived keeps its class-6 capture
  s[0xA5FD + slot] = 0;                                            // C1/3779 STZ $A5FD,X
  int cmb = slot + 3, tcmb = BT_MVTARGET(h, slot);
  if (tcmb == 0xFF) tcmb = cmb;
  if (BT_LIVEX(h, tcmb) == BT_MVRECX(h, slot) &&                       // C1/3783 CMP $9831,X
      BT_LIVEY(h, tcmb) == BT_MVRECY(h, slot)) return;                 // C1/378B CMP $9839,X -> BEQ RTS
  BT_MVREQ(h, slot) = BT_MVSAVEMODE(h, slot);                            // C1/3790 LDA $5E1D,X / STA $5E0D,X (a request)
  BT_ENARRIVE(h, slot) = 0;                                           // C1/3796 STZ $9829,X
}
// $96F5,c -- present, the byte itself (CC/E63D / CC/EC23 at the boot, CF/FE7B at a death).
int battleMirrorPresent(const uint8_t* s, int c) {
  return s[0x96F5 + c] != 0;
}
// C1/283D: every present combatant's live foot -> the $A039/$A050 mirror (and its box rows). Called before every
// handler loop of the idle tick (C1/10B8, C1/10DF) and every frame of the action state (C1/40C8). Absent ones keep
// whatever they had -- C1/28B0 skips them anyway.
static void battleBoxRows285A(uint8_t* s, int c);
static int battleGrid2926(uint8_t* s);
static int battleBody28B0(const uint8_t* s, int* hit);
static int battleBodyHit(const uint8_t* s);
void battleMirrorRefresh(CtBattleHost* h) {
  for (int c = 0; c < 11; c++)
    if (battleMirrorPresent(h->mem, c)) {
      BT_MIRX(h, c) = BT_LIVEX(h, c); BT_MIRY(h, c) = BT_LIVEY(h, c);   // 12844-1284D
      battleBoxRows285A(h->mem, c);                                     // 12850 JSR C1/285A: its box rows
    }
}
// C1/28B0 for a combatant standing (or projected) at (px,py): the combatant its box meets + 1, else 0.
int battleBodyBlocked(CtBattleHost* h, int cmb, int px, int py) {
  uint8_t* s = h->mem;
  BT_MIRX(h, cmb) = (uint8_t)px; BT_MIRY(h, cmb) = (uint8_t)py;    // the caller's box at the projected position
  s[0x80] = (uint8_t)cmb; s[0x81] = 0;                             //   (INX x3 / STX $80 / JSR C1/285A)
  battleBoxRows285A(s, cmb);
  return battleBodyHit(s);                                         // C1/28B0 over the rows (0, or the hit + 1)
}
// MVTRACE: one `mvblock` line per step test of every handler pass -- the projected position, its C1/285A box,
// the grid and body verdicts (body = the cmb hit, -1 none) and what the handler did with them.
static void battleMvBlockTrace(const CtBattleHost* h, int slot, const char* cls, int mode, int px, int py,
                               int x0, int x1, int y0, int y1, int grid, int body, const char* out) {
  static int mv = -1; if (mv < 0) { const char* t = getenv("CT_BATTLE_MVTRACE"); mv = (t && *t) ? 1 : 0; }
  if (mv) fprintf(stderr, "mvblock f%d slot%d %s mode%d proj=(%d,%d) box=[%d..%d,%d..%d] grid=%d body=%d -> %s" CT_BATTLE_NL,
                  h->frames, slot, cls, mode, px, py, x0, x1, y0, y1, grid, body ? body - 1 : -1, out);
}
// ---- The handlers' sub-routines (the routine-level shadow checks the mode machine C1/3714 whole, S4) ----
// C1/00A7: `$77 = $A5`, `$78 = $A7` then `$A8`; $A9/$AA = $A5 * $A7, $AB = 0, then $AA/$AB += $A5 * $A8 (sixteen bits).
static void battleMul00A7(uint8_t* s) {
  int a5 = s[0xA5], a7 = s[0xA7], a8 = s[0xA8];
  unsigned p = (unsigned)(a5 * a7);
  s[0x77] = (uint8_t)a5; s[0x78] = (uint8_t)a8;
  s[0xA9] = (uint8_t)p; s[0xAA] = (uint8_t)(p >> 8); s[0xAB] = 0;
  unsigned q = ((unsigned)s[0xAA] | ((unsigned)s[0xAB] << 8)) + (unsigned)(a5 * a8);
  s[0xAA] = (uint8_t)q; s[0xAB] = (uint8_t)(q >> 8);
}
// C1/01F9, the trig step: $A7/$A8 = C0:F900[(A << 2) & 3FF] (a byte, negated as a sixteen-bit word from index 200 on),
// $A5/$A6 = $AE (zero-extended), C1/00A7; returns $AA -- the low byte of $AE * sin, over 256 (battleTrigMul's value).
static int battleTrig01F9(uint8_t* s, int a) {
  int idx = (a << 2) & 0x3FF;
  unsigned t = gRom ? CtRomByte(gRom, 0x400000L, (long)(0x00F900 + idx)) : 0;
  if (idx >= 0x200) t = (0u - t) & 0xFFFF;                         // 1020D EOR #FFFF / INC A
  s[0xA7] = (uint8_t)t; s[0xA8] = (uint8_t)(t >> 8);
  s[0xA5] = s[0xAE]; s[0xA6] = 0;                                  // 10213-10218
  battleMul00A7(s);
  return s[0xAA];
}
// C1/285A, X = the combatant: its box rows from the mirror -- $975A = X - $971E (clamped at 0 below 80), $9770 = X + $971E
// (clamped at FF from 80 up), $9765 = Y - $9729 (clamped like X), $977B = Y + 8 ($2989 bit 2: Y), wrapping.
static void battleBoxRows285A(uint8_t* s, int c) {
  int x = s[0xA039 + c], y = s[0xA050 + c], e = s[0x971E + c], ey = s[0x9729 + c];
  int v = (x - e) & 0xFF;  if (!(x & 0x80) && (v & 0x80)) v = 0;  s[0x975A + c] = (uint8_t)v;   // 1285A-1286B
  v = (x + e) & 0xFF;      if ((x & 0x80) && !(v & 0x80)) v = 0xFF; s[0x9770 + c] = (uint8_t)v; // 1286E-12880
  v = (y - ey) & 0xFF;     if (!(y & 0x80) && (v & 0x80)) v = 0;  s[0x9765 + c] = (uint8_t)v;   // 12883-12894
  s[0x977B + c] = (uint8_t)((s[0x2989] & 0x04) ? y : (y + 8));                                   // 12897-128AC
}
// C1/2926, X = $80: the arena grid $7E:7BFD under the box rows, row by row ($82 = top >> 4 .. $84 = (bottom >> 4) + 1),
// column offset $86 from 0 while $86 + $83 < $85 (= (right >> 4) + 1) -- both loops test at the end, as the ROM's do.
// Bit 6 blocks; bit 7 blocks while $9875 is 0. Returns 1 for blocked (A = FF, BMI), the counters left as they stood.
static int battleGrid2926(uint8_t* s) {
  int x = s[0x80] | (s[0x81] << 8);
  s[0x82] = (uint8_t)(s[0x9765 + x] >> 4); s[0x83] = (uint8_t)(s[0x975A + x] >> 4);
  s[0x84] = (uint8_t)((s[0x977B + x] >> 4) + 1); s[0x85] = (uint8_t)((s[0x9770 + x] >> 4) + 1);
  do {
    s[0x86] = 0;                                                    // 1294E
    do {
      int y = (((s[0x82] << 4) & 0xFF) + s[0x86] + s[0x83]) & 0xFF; // 12950-1295B (8-bit: TAY of A with B = 0)
      uint8_t t = s[0x7BFD + y];
      if (t & 0x40) return 1;                                       // 1295F-12961
      if (!s[0x9875] && (t & 0x80)) return 1;                       // 12963-1296B
      s[0x86]++;                                                    // 1296D
    } while (((s[0x86] + s[0x83]) & 0xFF) < s[0x85]);              // 1296F-12976
    s[0x82]++;                                                      // 12978
  } while (s[0x82] < s[0x84]);                                     // 1297A-1297E
  return 0;
}
// C1/28B0, X = $80: the box rows of X against every other present, shown, solid combatant's rows. Returns 0 (clear) or
// 0x80 | (Y >= 3) -- the handlers branch on the sign; *hit names Y for the trace.
static int battleBody28B0(const uint8_t* s, int* hit) {
  int x = s[0x80] | (s[0x81] << 8);
  for (int y = 0; y < 11; y++) {
    if (y == x) continue;                                           // 128B4 CPY $80
    if (!s[0x96F5 + y] || (s[0x9FF7 + y] & 0x80) || (s[0xA5CD + y] & 0x80)) continue;   // 128B8-128C5
    int ax0 = s[0x975A + x], ax1 = s[0x9770 + x], ay0 = s[0x9765 + x], ay1 = s[0x977B + x];
    int bx0 = s[0x975A + y], bx1 = s[0x9770 + y], by0 = s[0x9765 + y], by1 = s[0x977B + y];
    int xo = (ax0 >= bx0) ? (ax0 <= bx1) : (ax1 >= bx0);           // 128C7-128D4 / 128F1-128F7
    if (!xo) continue;
    int yo = (ay0 >= by0) ? (ay0 <= by1) : (ay1 >= by0);           // 128D6-128EF / 128F9-12912
    if (yo) { if (hit) *hit = y; return 0x80 | (y >= 3); }        // 1291D-12924 (the hit: the trace's)
  }
  return 0;                                                         // 1291A TDC
}
static int battleBodyHit(const uint8_t* s) {                       // 0, or the combatant hit + 1 (the trace's identity)
  int hit = -1;
  return (battleBody28B0(s, &hit) & 0x80) ? hit + 1 : 0;
}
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
static void battleMoveApproach(CtBattleHost* h, int slot) {
  uint8_t* s = h->mem;
  int x = slot, cmb = slot + 3;
  int mode = BT_MVMODE(h, slot) & 0xFF;                            // = $A2B5 (C1/3752)
  s[0xA5FD + x] = 0;                                               // 1379C STZ $A5FD,X
  if (BT_MVWALKING(h, x)) s[0xDB] = (uint8_t)BT_MVANGLE(h, x);     // 1379F-137A9: the stored bearing
  else {
    s[0xD3] = s[0x1D0F + x]; BT_MVBASEX(h, x) = s[0xD3];           // 137AB-137B0 re-base
    s[0xD4] = s[0x1D26 + x]; BT_MVBASEY(h, x) = s[0xD4];           // 137B3-137B8
    int y = BT_MVTARGET(h, x);                                     // 137BB-137BE (the raw byte)
    battleAtan2Dp(s, s[0xD3], s[0xD4], s[0x1D0C + y], s[0x1D23 + y]);   // 137BF-137C9 toward the target
  }
  s[0xAE] = 8;                                                     // 137CC-137CE
  BT_MVANGLE(h, x) = s[0xDB];                                      // 137D0-137D4
  s[0x8C] = (uint8_t)battleTrig01F9(s, s[0xDB]);                   // 137D7-137DA the step's Y
  s[0x8E] = (uint8_t)battleTrig01F9(s, (s[0xDB] + 0x40) & 0xFF);   // 137DC-137E4 the step's X
  h->mvFacing[slot] = ctBattleFaceTab[s[0xDB]]; BT_ENFACING(h, slot) = h->mvFacing[slot];   // 137E6-137EF $96DE,X
  { static int ft = -1; if (ft < 0) { const char* t = getenv("CT_BATTLE_FACETRACE"); ft = (t && *t) ? 1 : 0; }
    if (ft) fprintf(stderr, "battleface f%d slot%d bearing=%02X facing=%d" CT_BATTLE_NL,
                    h->frames, slot, s[0xDB], h->mvFacing[slot]); }
  int y = BT_MVTARGET(h, x);                                       // 137F2-137F5
  s[0xA039 + y] = s[0x1D0C + y]; s[0xA050 + y] = s[0x1D23 + y];    // 137F6-137FF the target's mirror := its feet
  BT_MIRX(h, cmb) = s[0x1D0C + cmb]; BT_MIRY(h, cmb) = s[0x1D23 + cmb];   // 13802-13810 and self's
  int arrived = 1;                                                 // 13813-13829: modes 1-3 test a distance, the rest
  if (mode >= 1 && mode <= 3) {                                    //   of the class arrive on every pass
    battlePosMetric(s, cmb, y, mode == 1 ? 0x0400 : mode == 2 ? 0x1000 : 0x0010);   // C1/2AEF / 2AFB / 2B07
    arrived = !(s[0x9872] & 0x80);                                 // 1382C-1382F
  }
  { static int mt = -1; if (mt < 0) { const char* t = getenv("CT_BATTLE_MVTRACE"); mt = (t && *t) ? 1 : 0; }
    if (mt) { long ddx = s[0x1D0C + cmb] - s[0x1D0C + y], ddy = s[0x1D23 + cmb] - s[0x1D23 + y];
              long thr = (mode == 1) ? 0x400 : (mode == 2) ? 0x1000 : (mode == 3) ? 0x10 : -1;
              fprintf(stderr, "mvapproach f%d slot%d mode%d self=(%d,%d) tgt=(%d,%d) d2=%ld thr=%ld stored=%d -> %s" CT_BATTLE_NL,
                      h->frames, slot, mode, s[0x1D0C + cmb], s[0x1D23 + cmb], s[0x1D0C + y], s[0x1D23 + y],
                      ddx * ddx + ddy * ddy, thr, BT_MVWALKING(h, x), arrived ? "ARRIVED" : "step"); } }
  if (arrived) {                                                   // 13831-1384F
    BT_ENARRIVE(h, x) = (BT_ENARRIVE(h, x) + 1) & 0xFF;            //   INC $9829,X (the scanner's turn gate)
    BT_MVSAVEMODE(h, x) = BT_MVREQ(h, x);                          //   $5E1D := $5E0D
    BT_MVRECX(h, x) = s[0x1D0C + y]; BT_MVRECY(h, x) = s[0x1D23 + y];   //   $9831/$9839 := the target's foot
    BT_MVACTIVE(h, x) = 0;                                         //   STZ $98A7,X
  } else {
    BT_MIRY(h, cmb) = (uint8_t)(s[0x1D26 + x] + s[0x8C]);           // 13851-13859 $A053,X
    BT_MIRX(h, cmb) = (uint8_t)(s[0x1D0F + x] + s[0x8E]);           // 1385C-13862 $A03C,X
    s[0x80] = (uint8_t)cmb; s[0x81] = 0;                           // 13865-13868
    battleBoxRows285A(s, cmb);                                     // 1386A JSR C1/285A on the projected position
    s[0x9875] = (mode == 3) ? 1 : 0;                               // 1386D-13879 the grid's bit7-class gate
    int grid = battleGrid2926(s);                                  // 1387C JSR C1/2926
    int bdy = (!grid && mode != 3) ? battleBodyHit(s) : 0;   // 13881-1388B JSR C1/28B0
    int bx0 = s[0x975A + cmb], bx1 = s[0x9770 + cmb], by0 = s[0x9765 + cmb], by1 = s[0x977B + cmb];
    if (grid || bdy) {                                             // 1388D-138AD
      s[0xDB] = (uint8_t)((((s[0xDB] + 0x40) & 0xFF) >> 6) << 6);  //   ADC #40 / LSR x6 / ASL x6
      BT_MVANGLE(h, x) = s[0xDB];                                  //   -> $9786,X
      BT_MVWALKING(h, x) = (BT_MVWALKING(h, x) + 1) & 0xFF;        //   INC $9791,X -- a counter; every reader
                                                                   //   is a BNE
      BT_MVACTIVE(h, x) = 0;                                       //   STZ $98A7,X
      { char out[48]; snprintf(out, sizeof out, "deflect bearing=%02X stored=%d", BT_MVANGLE(h, x), BT_MVWALKING(h, x));
        battleMvBlockTrace(h, slot, "approach", mode, BT_MIRX(h, cmb), BT_MIRY(h, cmb), bx0, bx1, by0, by1, grid, bdy, out); }
    } else {
      battleMvBlockTrace(h, slot, "approach", mode, BT_MIRX(h, cmb), BT_MIRY(h, cmb), bx0, bx1, by0, by1, 0, 0, "clear");
      BT_MVWALKING(h, x) = 0;                                      // 138AF-138B1 STZ $9791,X
      BT_MVACTIVE(h, x) = 1; battleMvSegStartTrace(h, slot);       // 138B4-138B6 $98A7,X := 1
    }
  }
  s[0x80] = (uint8_t)cmb; s[0x81] = 0;                             // 138B9-138BC INX x3 / STX $80
  // The phase is not touched here or at any segment start: $9737,X's only writers are the mover's wrap (CF/F996)
  // and its end (CF/F9A2). A segment still in flight at a fresh pass (a Beetle's 6 x 8 = 48-frame segment outlives
  // the 40-frame pass interval) continues from the re-based origin at its current phase (so the foot jumps, as in
  // the ROM), and a segment killed by a blocked pass resumes where its phase stopped.
}
// Return handler (mode 6, C1/3A3D; battle_ai_interp.md sec. 9):
//   fresh pass ($9791 latch clear): away = atan2(victim->self); ref = victim.live + trig(away)*$AE
//   ($AE = 0x40, or 0x80 when $A2B5 == 0x10) stored $A5E4/$A5EC; the per-quadrant crossed test on
//   sign(self-ref) (C1/3ABC matrix) -> crossed => bearing += 0x80 (the reverse oscillation).
//   latched pass: reuse the stored bearing (skip recompute/reverse).
//   Every pass: settle when dist^2(self, ref) <= 0x10 (the 2B13 threshold; 4px) -> park + face front +
//   the $9829 arrival latch. Else stage the 8px step; the arena grid test (C1/2926 over the step's box):
//   blocked -> bearing = ((bearing + 0x40) >> 6) << 6 (axis-quantize, C1/3B90) + set the latch + no move
//   this pass (the axis-pure dance segments); clear -> clear the latch + walk the segment.
static void battleMoveReturn(CtBattleHost* h, int slot) {
  uint8_t* s = h->mem;
  int x = slot, cmb = slot + 3;
  int mode = BT_MVMODE(h, slot) & 0xFF;                            // = $A2B5 (C1/3752)
  s[0xA5FD + x] = 0;                                               // 13A3F STZ $A5FD,X (see class 6)
  if (BT_MVWALKING(h, x)) {
    s[0xDB] = (uint8_t)BT_MVANGLE(h, x);                           // 13A42-13A4C: the stored bearing, JMP 3AF7
  } else {
    int y = BT_MVTARGET(h, x);                                     // 13A4F-13A52 (the raw byte)
    s[0xD3] = s[0x1D0C + y]; s[0xD4] = s[0x1D23 + y];              // 13A53-13A5B the target
    s[0xD5] = s[0x1D0F + x]; BT_MVBASEX(h, x) = s[0xD5];           // 13A5D-13A62 self, and the segment's base
    s[0xD6] = s[0x1D26 + x]; BT_MVBASEY(h, x) = s[0xD6];           // 13A65-13A6A
    // $A2B5 is the mode being dispatched (C1/3752 is its only writer): mode 0x10 doubles the reference radius.
    s[0xAE] = (mode == 0x10) ? 0x80 : 0x40;                        // 13A6D-13A7A
    battleAtan2Dp(s, s[0xD3], s[0xD4], s[0xD5], s[0xD6]);          // 13A7C JSR C1/0222: the away bearing
    int v = (battleTrig01F9(s, s[0xDB]) + s[0xD4]) & 0xFF;         // 13A7F-13A83
    s[0x82] = (uint8_t)v; BT_MVREFY(h, x) = v;                     // 13A87-13A89 $A5EC,X
    v = (battleTrig01F9(s, (s[0xDB] + 0x40) & 0xFF) + s[0xD3]) & 0xFF;   // 13A8C-13A95
    s[0x80] = (uint8_t)v; BT_MVREFX(h, x) = v;                     // 13A99-13A9B $A5E4,X
    // $83: `LDA $1D26,X / SBC $82` has no SEC -- it inherits the borrow of the X compare's `TDC / SBC #00`, so when
    // selfX < refX the Y test is selfY - refY - 1.
    int sxv = s[0x1D0F + x], c1 = sxv >= s[0x80];                  // 13AA0-13AA4
    s[0x81] = c1 ? 0x00 : 0xFF;                                    // 13AA6-13AA9
    int syv = s[0x1D26 + x], c2 = (syv - s[0x82] - (c1 ? 0 : 1)) >= 0;   // 13AAB-13AAE
    s[0x83] = c2 ? 0x00 : 0xFF;                                    // 13AB0-13AB3
    int q = s[0xDB] >> 6; s[0x84] = (uint8_t)q;                    // 13AB5-13ABA JSR C1/0118
    int cross = (q == 0) ? (!s[0x81] || !s[0x83])                  // 13AC4-13ACC
              : (q == 1) ? ((s[0x81] & 0x80) || !s[0x83])          // 13ACE-13AD6
              : (q == 2) ? ((s[0x81] & 0x80) || (s[0x83] & 0x80))  // 13ADE-13AE6
              :            (!s[0x81] || s[0x83]);                  // 13AE8-13AEE
    { static int ft = -1; if (ft < 0) { const char* t = getenv("CT_BATTLE_FACETRACE"); ft = (t && *t) ? 1 : 0; }
      if (ft) fprintf(stderr, "ret-fresh f%d slot%d self=(%d,%d) tgt=(%d,%d) ang=%02X ref=(%d,%d) q%d cX%d cY%d crossed=%d\n",
                      h->frames, slot, sxv, syv, s[0xD3], s[0xD4], s[0xDB], BT_MVREFX(h, x), BT_MVREFY(h, x), q,
                      c1 ? 0 : 1, c2 ? 0 : 1, cross ? 1 : 0); }
    if (cross) s[0xDB] = (uint8_t)(s[0xDB] + 0x80);                // 13AF0-13AF5: reverse 180
  }
  s[0xAE] = 8;                                                     // 13AF7-13AF9
  BT_MVANGLE(h, x) = s[0xDB];                                      // 13AFB-13AFF
  s[0x8C] = (uint8_t)battleTrig01F9(s, s[0xDB]);                   // 13B02-13B05
  s[0x8E] = (uint8_t)battleTrig01F9(s, (s[0xDB] + 0x40) & 0xFF);   // 13B07-13B0F
  h->mvFacing[slot] = ctBattleFaceTab[s[0xDB]];                    // 13B11-13B1A C0F700[$DB] -> $96DE,X
  BT_ENFACING(h, slot) = h->mvFacing[slot];
  { static int ft = -1; if (ft < 0) { const char* t = getenv("CT_BATTLE_FACETRACE"); ft = (t && *t) ? 1 : 0; }
    if (ft) fprintf(stderr, "battleface f%d slot%d bearing=%02X facing=%d (return)\n",
                    h->frames, slot, s[0xDB], h->mvFacing[slot]); }
  if (mode != 0x10) {                                              // 13B1D-13B22 CMP #10 / BEQ -> the step
    s[0xA050 + 0x0B] = (uint8_t)BT_MVREFY(h, x);                   // 13B24-13B30 the reference into the mirror's
    s[0xA039 + 0x0B] = (uint8_t)BT_MVREFX(h, x);                   //   scratch slot 0B
    battlePosMetric(s, cmb, 0x0B, 0x0010);                         // 13B33-13B38 C1/2B13: the mirror's self (4 px)
    if (!(s[0x9872] & 0x80)) {                                     // 13B3B-13B3E
      // The settle, C1/3B40-3B5E: INC $9829,X; $5E1D := $5E0D; $9831/$9839 := the target's foot; STZ $98A7,X. No $9791
      // write, no facing write beyond C1/3B14's above: the next pass is a fresh one (class 0's re-acquire reads $5E1D /
      // $9831 / $9839).
      BT_ENARRIVE(h, x) = (BT_ENARRIVE(h, x) + 1) & 0xFF;          // 13B42 INC $9829,X
      BT_MVSAVEMODE(h, x) = BT_MVREQ(h, x);                        // 13B45-13B48
      int y = BT_MVTARGET(h, x);                                   // 13B4B-13B4E
      BT_MVRECX(h, x) = s[0x1D0C + y]; BT_MVRECY(h, x) = s[0x1D23 + y];   // 13B4F-13B58
      BT_MVACTIVE(h, x) = 0;                                       // 13B5B STZ $98A7,X
      s[0x80] = (uint8_t)cmb; s[0x81] = 0;                         // 13BBC-13BBF (X = $9C)
      return;
    }
  }
  BT_MIRY(h, cmb) = (uint8_t)(s[0x1D26 + x] + s[0x8C]);             // 13B60-13B68 $A053,X
  BT_MIRX(h, cmb) = (uint8_t)(s[0x1D0F + x] + s[0x8E]);             // 13B6B-13B71 $A03C,X
  s[0x80] = (uint8_t)cmb; s[0x81] = 0;                             // 13B74-13B77
  battleBoxRows285A(s, cmb);                                       // 13B79 JSR C1/285A
  s[0x9875] = 0;                                                   // 13B7C STZ $9875 (no bit7-class relax here)
  int grid = battleGrid2926(s);                                    // 13B7F JSR C1/2926 -- unconditional, mode 0x10 too
  int body = (!grid && mode != 0x03) ? battleBodyHit(s) : 0;       // 13B84-13B8E: the second probe skips mode 03
  int bx0 = s[0x975A + cmb], bx1 = s[0x9770 + cmb], by0 = s[0x9765 + cmb], by1 = s[0x977B + cmb];
  if (grid || body) {
    s[0xDB] = (uint8_t)((((s[0xDB] + 0x40) & 0xFF) >> 6) << 6);    // 13B90-13BA3 axis-quantize (+0x40 rotates a cardinal)
    BT_MVANGLE(h, x) = s[0xDB];                                    // 13BA5-13BA7
    BT_MVWALKING(h, x) = (BT_MVWALKING(h, x) + 1) & 0xFF;          // 13BAA INC $9791,X
    BT_MVACTIVE(h, x) = 0;                                         // 13BAD STZ $98A7,X
    { char out[48]; snprintf(out, sizeof out, "deflect bearing=%02X stored=%d", BT_MVANGLE(h, x), BT_MVWALKING(h, x));
      battleMvBlockTrace(h, slot, "return", mode, BT_MIRX(h, cmb), BT_MIRY(h, cmb), bx0, bx1, by0, by1, grid, body, out); }
  } else {
    battleMvBlockTrace(h, slot, "return", mode, BT_MIRX(h, cmb), BT_MIRY(h, cmb), bx0, bx1, by0, by1, 0, 0, "clear");
    BT_MVWALKING(h, x) = 0;                                        // 13BB2-13BB4 STZ $9791,X
    BT_MVACTIVE(h, x) = 1; battleMvSegStartTrace(h, slot);         // 13BB7-13BB9 $98A7,X := 1
  }
  s[0x80] = (uint8_t)cmb; s[0x81] = 0;                             // 13BBC-13BBF INX x3 / STX $80
}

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
static void battleMoveWander(CtBattleHost* h, int slot) {
  uint8_t* s = h->mem;
  int x = slot, cmb = slot + 3;
  int mode = BT_MVMODE(h, slot) & 0xFF;                            // = $A2B5 (C1/3752)
  s[0xA5FD + x] = 0;                                               // 13BC4 STZ $A5FD,X
  if (BT_MVWALKING(h, x)) {
    s[0xDB] = (uint8_t)BT_MVANGLE(h, x);                           // 13BC7-13BCF: the stored bearing; $A5FC untouched
  } else {
    int y = BT_MVTARGET(h, x);                                     // 13BD4 LDA $9752,X / TAY (the raw byte)
    s[0xD3] = s[0x1D0C + y]; s[0xD4] = s[0x1D23 + y];              // 13BD8-13BE0 the target
    s[0xD5] = s[0x1D0F + x]; BT_MVBASEX(h, x) = s[0xD5];           // 13BE2-13BE7 self, and the segment's base
    s[0xD6] = s[0x1D26 + x]; BT_MVBASEY(h, x) = s[0xD6];           // 13BEA-13BEF
    s[0xA5FC] = 0x20;                                              // 13BF2-13BF4
    if (mode == 0x0E) s[0xA5FC] <<= 1;                             // 13BF7-13BFE ASL $A5FC
    s[0xAE] = s[0xA5FC];                                           // 13C01-13C04
    battleAtan2Dp(s, s[0xD3], s[0xD4], s[0xD5], s[0xD6]);          // 13C06 JSR C1/0222
    int v = (battleTrig01F9(s, s[0xDB]) + s[0xD4]) & 0xFF;         // 13C09-13C0D
    s[0x82] = (uint8_t)v; BT_MVREFY(h, x) = v;                     // 13C11-13C13 $A5EC,X
    v = (battleTrig01F9(s, (s[0xDB] + 0x40) & 0xFF) + s[0xD3]) & 0xFF;   // 13C16-13C1F
    s[0x80] = (uint8_t)v; BT_MVREFX(h, x) = v;                     // 13C23-13C25 $A5E4,X
    int sxv = s[0x1D0F + x], c1 = sxv >= s[0x80];                  // 13C2A-13C2E SEC / SBC $80
    s[0x81] = c1 ? 0x00 : 0xFF;                                    // 13C30-13C33 TDC / SBC #00
    int syv = s[0x1D26 + x], c2 = (syv - s[0x82] - (c1 ? 0 : 1)) >= 0;   // 13C35-13C38 SBC $82 (the borrow carried in)
    s[0x83] = c2 ? 0x00 : 0xFF;                                    // 13C3A-13C3D
    int q = s[0xDB] >> 6; s[0x84] = (uint8_t)q;                    // 13C3F-13C44 JSR C1/0118 / STA $84
    int cross = (q == 0) ? (!s[0x81] || !s[0x83])                  // 13C4E-13C56
              : (q == 1) ? ((s[0x81] & 0x80) || !s[0x83])          // 13C58-13C60
              : (q == 2) ? ((s[0x81] & 0x80) || (s[0x83] & 0x80))  // 13C68-13C70
              :            (!s[0x81] || s[0x83]);                  // 13C72-13C78
    if (cross) s[0xDB] = (uint8_t)(s[0xDB] + 0x80);                // 13C7A-13C7F
  }
  s[0xAE] = 8;                                                     // 13C81-13C83
  BT_MVANGLE(h, x) = s[0xDB];                                      // 13C87-13C89
  s[0x8C] = (uint8_t)battleTrig01F9(s, s[0xDB]);                   // 13C8C-13C8F
  s[0x8E] = (uint8_t)battleTrig01F9(s, (s[0xDB] + 0x40) & 0xFF);   // 13C91-13C99
  h->mvFacing[slot] = ctBattleFaceTab[s[0xDB]];                    // 13C9B-13CA4 C0F700[$DB] -> $96DE,X
  BT_ENFACING(h, slot) = h->mvFacing[slot];
  s[0xA050 + 0x0B] = (uint8_t)BT_MVREFY(h, x);                     // 13CA7-13CB3 the reference into the mirror's
  s[0xA039 + 0x0B] = (uint8_t)BT_MVREFX(h, x);                     //   scratch slot 0B
  battlePosMetric(s, cmb, 0x0B, 0x0100);                           // 13CB6-13CBB C1/2B1F (X = the combatant, Y = 0B)
  if (!(s[0x9872] & 0x80)) {                                       // 13CBE-13CC3: within 16 px -> JMP C1/3D40
    // ---- the orbit arm, C1/3D40
    BT_MVWALKING(h, x) = 0;                                        // 13D42 STZ $9791,X
    int y = BT_MVTARGET(h, x);                                     // 13D45-13D48
    s[0xD3] = s[0x1D0C + y]; s[0xD4] = s[0x1D23 + y];              // 13D49-13D51
    s[0xD5] = s[0x1D0F + x]; BT_MVBASEX(h, x) = s[0xD5];           // 13D53-13D58
    s[0xD6] = s[0x1D26 + x]; BT_MVBASEY(h, x) = s[0xD6];           // 13D5B-13D60
    int raw = battleAtan2Dp(s, s[0xD3], s[0xD4], s[0xD5], s[0xD6]);   // 13D63 JSR C1/0222 / PHA
    int dir = s[0xA5F4 + x];
    s[0xDB] = (uint8_t)((dir ? 0xF0 : 0x10) + s[0xDB]);            // 13D67-13D77
    s[0xAE] = s[0xA5FC];                                           // 13D79-13D7C
    s[0xD6] = (uint8_t)(battleTrig01F9(s, s[0xDB]) + s[0x1D23 + y]);   // 13D7E-13D89
    s[0xD5] = (uint8_t)(battleTrig01F9(s, (s[0xDB] + 0x40) & 0xFF) + s[0x1D0C + y]);   // 13D8B-13D99
    battleAtan2Dp(s, s[0x1D0F + x], s[0x1D26 + x], s[0xD5], s[0xD6]);   // 13D9B-13DA5 ($D3/$D4 self, $D5/$D6 ref)
    if (((raw + 0x80) & 0xFF) == s[0xDB]) {                        // 13DA8-13DAE PLA / ADC #80 / CMP $DB
      s[0xDB]++;                                                   // 13DB0 INC $DB
      if (s[0xA5FC] == 0x20) s[0xDB]++;                            // 13DB2-13DB9
    }
    s[0xAE] = 8;                                                   // 13DBB-13DBD
    BT_MVANGLE(h, x) = s[0xDB];                                    // 13DC1-13DC3
    s[0x8C] = (uint8_t)battleTrig01F9(s, s[0xDB]);                 // 13DC6-13DC9
    s[0x8E] = (uint8_t)battleTrig01F9(s, (s[0xDB] + 0x40) & 0xFF); // 13DCB-13DD3
    h->mvFacing[slot] = ctBattleFaceTab[s[0xDB]];                  // 13DD5-13DDE
    BT_ENFACING(h, slot) = h->mvFacing[slot];
    BT_MIRY(h, cmb) = (uint8_t)(s[0x1D26 + x] + s[0x8C]);           // 13DE1-13DE9 $A053,X
    BT_MIRX(h, cmb) = (uint8_t)(s[0x1D0F + x] + s[0x8E]);           // 13DEC-13DF2 $A03C,X
    s[0x80] = (uint8_t)cmb; s[0x81] = 0;                           // 13DF5-13DF8
    battleBoxRows285A(s, cmb);                                     // 13DFA JSR C1/285A
    s[0x9875] = (mode == 0x0F) ? 1 : 0;                            // 13DFD-13E09
    int grid = battleGrid2926(s);                                  // 13E0C JSR C1/2926
    int body = (!grid && mode != 0x0F) ? battleBodyHit(s) : 0;   // 13E11-13E1B
    int bx0 = s[0x975A + cmb], bx1 = s[0x9770 + cmb], by0 = s[0x9765 + cmb], by1 = s[0x977B + cmb];
    if (grid || body) {                                            // 13E1D-13E24: reverse the orbit, no $98A7 write
      s[0xA5F4 + x] ^= 1;
      { char out[32]; snprintf(out, sizeof out, "flip dir=%d", s[0xA5F4 + x]);
        battleMvBlockTrace(h, slot, "orbit", mode, BT_MIRX(h, cmb), BT_MIRY(h, cmb), bx0, bx1, by0, by1, grid, body, out); }
    } else {
      battleMvBlockTrace(h, slot, "orbit", mode, BT_MIRX(h, cmb), BT_MIRY(h, cmb), bx0, bx1, by0, by1, 0, 0, "clear");
      BT_MVACTIVE(h, x) = 1; battleMvSegStartTrace(h, slot);       // 13E29-13E2D $98A7,X := 1 (phase untouched)
    }
    s[0x80] = (uint8_t)cmb; s[0x81] = 0;                           // 13E30 JMP 13D3A: INX x3 / STX $80
    return;
  }
  // ---- the far arm (13CC6): the mode-0x0D park, else class 4's tail with the two #0F edits
  if (mode == 0x0D) {
    BT_MVACTIVE(h, x) = 0;                                         // 13CCF STZ $98A7,X
  } else {
    BT_MIRY(h, cmb) = (uint8_t)(s[0x1D26 + x] + s[0x8C]);           // 13CD4-13CDA $A053,X
    BT_MIRX(h, cmb) = (uint8_t)(s[0x1D0F + x] + s[0x8E]);           // 13CDD-13CE3 $A03C,X
    s[0x80] = (uint8_t)cmb; s[0x81] = 0;                           // 13CE6-13CE9
    battleBoxRows285A(s, cmb);                                     // 13CEB JSR C1/285A
    s[0x9875] = (mode == 0x0F) ? 1 : 0;                            // 13CEE-13CFA
    int grid = battleGrid2926(s);                                  // 13CFD JSR C1/2926
    int body = (!grid && mode != 0x0F) ? battleBodyHit(s) : 0;   // 13D02-13D0C
    int bx0 = s[0x975A + cmb], bx1 = s[0x9770 + cmb], by0 = s[0x9765 + cmb], by1 = s[0x977B + cmb];
    if (grid || body) {
      s[0xDB] = (uint8_t)((((s[0xDB] + 0x40) & 0xFF) >> 6) << 6);  // 13D0E-13D21 axis-quantize
      BT_MVANGLE(h, x) = s[0xDB];                                  // 13D23-13D25
      BT_MVWALKING(h, x) = (BT_MVWALKING(h, x) + 1) & 0xFF;        // 13D28 INC $9791,X
      BT_MVACTIVE(h, x) = 0;                                       // 13D2B STZ $98A7,X
      { char out[48]; snprintf(out, sizeof out, "deflect bearing=%02X stored=%d", BT_MVANGLE(h, x), BT_MVWALKING(h, x));
        battleMvBlockTrace(h, slot, "wander", mode, BT_MIRX(h, cmb), BT_MIRY(h, cmb), bx0, bx1, by0, by1, grid, body, out); }
    } else {
      battleMvBlockTrace(h, slot, "wander", mode, BT_MIRX(h, cmb), BT_MIRY(h, cmb), bx0, bx1, by0, by1, 0, 0, "clear");
      BT_MVWALKING(h, x) = 0;                                      // 13D32 STZ $9791,X
      BT_MVACTIVE(h, x) = 1; battleMvSegStartTrace(h, slot);       // 13D35-13D37 $98A7,X := 1
    }
  }
  s[0x80] = (uint8_t)cmb; s[0x81] = 0;                             // 13D3A-13D3D INX x3 / STX $80
}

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
static void battleMoveFormation(CtBattleHost* h, int slot) {
  uint8_t* s = h->mem;
  int x = slot, cmb = slot + 3;
  int mode = BT_MVMODE(h, slot) & 0xFF;                            // = $A2B5 (C1/3752)
  BT_MVBASEX(h, x) = s[0x1D0F + x]; BT_MVBASEY(h, x) = s[0x1D26 + x];   // 13E35-13E3E
  if (!s[0xA5FD + x]) {                                            // 13E41 BNE -> skip
    s[0xA5FD + x]++;                                               // 13E46 INC $A5FD,X
    s[0xA60D + x] = (uint8_t)(s[0x1D26 + x] + 0x10);               // 13E49-13E4F centre Y = selfY + 0x10
    s[0xA605 + x] = s[0x1D0F + x];                                 // 13E52-13E55 centre X = selfX
    s[0xA615 + x] = 0xC0; s[0xA61D + x] = 0;                       // 13E58-13E5D angle, direction
  }
  int dir = s[0xA61D + x];
  int ang = ((dir ? 0xF0 : 0x10) + s[0xA615 + x]) & 0xFF;          // 13E60-13E6C
  s[0xA615 + x] = (uint8_t)ang; s[0xDB] = (uint8_t)ang;            // 13E6F-13E72 -- persistent
  s[0xA625] = 0x20;                                                // 13E74
  if (mode == 0x0A) s[0xA625] >>= 1;                               // 13E79-13E80 LSR $A625
  s[0xAE] = s[0xA625];                                             // 13E83-13E86
  s[0xD6] = (uint8_t)(battleTrig01F9(s, s[0xDB]) + s[0xA60D + x]);  // 13E88-13E93 (the ellipse's Y: radius)
  s[0xAE] = (uint8_t)(s[0xA625] + 0x20);                           // 13E95-13E9B (its X: radius + 0x20)
  s[0xD5] = (uint8_t)(battleTrig01F9(s, (s[0xDB] + 0x40) & 0xFF) + s[0xA605 + x]);   // 13E9D-13EAB
  s[0xAE] = 8;                                                     // 13EB7-13EB9
  int b = battleAtan2Dp(s, s[0x1D0F + x], s[0x1D26 + x], s[0xD5], s[0xD6]);   // 13EAD-13EBB ($D3/$D4 self)
  BT_MVANGLE(h, x) = b;                                            // 13EC0 STA $9786,X
  s[0x8C] = (uint8_t)battleTrig01F9(s, b);                          // 13EC3-13EC6 the step's Y
  s[0x8E] = (uint8_t)battleTrig01F9(s, (s[0xDB] + 0x40) & 0xFF);    // 13EC8-13ED0 the step's X
  h->mvFacing[slot] = ctBattleFaceTab[s[0xDB]];                    // 13ED2-13EDB C0F700[$DB] -> $96DE,X
  BT_ENFACING(h, slot) = h->mvFacing[slot];
  BT_MIRY(h, cmb) = (uint8_t)(s[0x1D26 + x] + s[0x8C]);             // 13EDE-13EE6 $A053,X
  BT_MIRX(h, cmb) = (uint8_t)(s[0x1D0F + x] + s[0x8E]);             // 13EE9-13EEF $A03C,X
  s[0x80] = (uint8_t)cmb; s[0x81] = 0;                             // 13EF2-13EF5 INX x3 / STX $80
  battleBoxRows285A(s, cmb);                                       // 13EF7 JSR C1/285A
  s[0x9875] = (mode == 0x0C) ? 1 : 0;                              // 13EFA-13F06
  int grid = battleGrid2926(s);                                    // 13F09 JSR C1/2926
  int body = (!grid && mode != 0x0C) ? battleBodyHit(s) : 0;   // 13F0E-13F18 (C1/28B0 skipped for 0C)
  int bx0 = s[0x975A + cmb], bx1 = s[0x9770 + cmb], by0 = s[0x9765 + cmb], by1 = s[0x977B + cmb];
  if (grid || body) {
    s[0x82] = (mode == 0x0A) ? 0x30 : 0x58;                        // 13F1A-13F27
    s[0xA615 + x] = (uint8_t)(dir ? s[0xA615 + x] + s[0x82]        // 13F38 ADC (dir set)
                                  : s[0xA615 + x] - s[0x82]);      // 13F30 SBC (dir clear)
    s[0xA61D + x] ^= 1;                                            // 13F41-13F46 EOR #01, BRA 13F52 (no $98A7 write)
    { char out[40]; snprintf(out, sizeof out, "rewind angle=%02X dir=%d", s[0xA615 + x], s[0xA61D + x]);
      battleMvBlockTrace(h, slot, "formation", mode, BT_MIRX(h, cmb), BT_MIRY(h, cmb), bx0, bx1, by0, by1, grid, body, out); }
  } else {
    battleMvBlockTrace(h, slot, "formation", mode, BT_MIRX(h, cmb), BT_MIRY(h, cmb), bx0, bx1, by0, by1, 0, 0, "clear");
    BT_MVACTIVE(h, x) = 1; battleMvSegStartTrace(h, slot);         // 13F4B-13F4F $98A7,X = 1 (phase untouched)
  }
  s[0x80] = (uint8_t)cmb; s[0x81] = 0;                             // 13F52-13F57 INX x3 / STX $80
  // ($9819,X is not re-seeded here or at any segment start: its only writers are the loader and the wrap, so a
  //  segment that ended early leaves its count in place for the next one.)
}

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

// The tail classes 2, 3 and 7 share: commit the projected step into the C1/283D mirror, box it, and run
// the two collision tests. Returns 1 when the step is blocked (grid or body), 0 when it is clear.
static int battleMoveChargeStep(CtBattleHost* h, int slot, int ang, int* pxOut, int* pyOut) {
  int cmb = slot + 3;
  int sx = BT_LIVEX(h, cmb), sy = BT_LIVEY(h, cmb);
  BT_MVANGLE(h, slot) = ang;                                          // 3998/399C / 3FB8 STA $9786,X
  int stepY = battleS8(battleTrigMul(ang, 8));                     // $8C -- `LDA #08 / STA $AE` then C1/01F9
  int stepX = battleS8(battleTrigMul((ang + 0x40) & 0xFF, 8));     // $8E -- the quadrature component
  h->mvFacing[slot] = ctBattleFaceTab[ang];                        // `LDA $C0F700,X / STA $96DE,X`
  BT_ENFACING(h, slot) = h->mvFacing[slot];
  BT_MVACTIVE(h, slot) = 1;                                           // armed before the tests -- 3909 / 39BA /
                                                                   //   3FE5, unlike class 1's C1/38B4
  int px = (sx + stepX) & 0xFF, py = (sy + stepY) & 0xFF;
  BT_MIRX(h, cmb) = px; BT_MIRY(h, cmb) = py;                        // $A03C,X / $A053,X
  int bx0, bx1, by0, by1;
  h->mem[0x80] = (uint8_t)cmb; h->mem[0x81] = 0;                   // INX x3 / STX $80
  battleBoxRows285A(h->mem, cmb);                                  // JSR C1/285A
  bx0 = h->mem[0x975A + cmb]; bx1 = h->mem[0x9770 + cmb]; by0 = h->mem[0x9765 + cmb]; by1 = h->mem[0x977B + cmb];
  (void)bx0; (void)bx1; (void)by0; (void)by1;
  h->mem[0x9875] = 0;                                              // STZ $9875 -- unconditional in all three
  int grid = battleGrid2926(h->mem);                               // JSR C1/2926 / BMI -> stop
  int body = grid ? 0 : battleBodyBlocked(h, cmb, px, py);         // JSR C1/28B0
  if (pxOut) *pxOut = px;
  if (pyOut) *pyOut = py;
  return (grid || body) ? 1 : 0;
}
// The stop bookkeeping classes 2 and 3 share (C1/3935-3952 and C1/3A19-3A34): the arrival counter, the
// split commit, the victim's foot recorded, the segment disarmed -- in that order.
static void battleMoveChargeStop(CtBattleHost* h, int slot, int tcmb) {
  BT_ENARRIVE(h, slot) = (BT_ENARRIVE(h, slot) + 1) & 0xFF;              // INC $9829,X
  BT_MVSAVEMODE(h, slot) = BT_MVREQ(h, slot);                            // $5E1D,X := $5E0D,X
  BT_MVRECX(h, slot) = BT_LIVEX(h, tcmb);                              // $9831,X := $1D0C,Y
  BT_MVRECY(h, slot) = BT_LIVEY(h, tcmb);                              // $9839,X := $1D23,Y
  BT_MVACTIVE(h, slot) = 0;                                           // STZ $98A7,X
}
// Class 2 -- C1/38BF. A straight charge at the move-target: re-aim every pass, step 8, and treat the
// first blocked step as the arrival. There is no proximity test anywhere in the handler.
static void battleMoveCharge(CtBattleHost* h, int slot) {
  int cmb = slot + 3, tcmb = BT_MVTARGET(h, slot);
  if (tcmb == 0xFF) tcmb = cmb;
  h->mem[0xA5FD + slot] = 0;                                       // 38C1 STZ $A5FD,X
  BT_MVBASEX(h, slot) = BT_LIVEX(h, cmb);                              // 38C4 $98AF,X := $1D0F,X (and $D3)
  BT_MVBASEY(h, slot) = BT_LIVEY(h, cmb);                              // 38CC $98B7,X := $1D26,X (and $D4)
  int ang = battleAtan2(BT_LIVEX(h, cmb), BT_LIVEY(h, cmb),          // 38E6 JSR C1/0222, $D5/$D6 = the target
                        BT_LIVEX(h, tcmb), BT_LIVEY(h, tcmb)) & 0xFF;
  if (battleMoveChargeStep(h, slot, ang, NULL, NULL))              // 392B/3930 -- blocked is arrived
    battleMoveChargeStop(h, slot, tcmb);                           // 3935-3952
}
// Class 3 -- C1/3959. The axis-locked charge: the bearing is one of the four cardinals, chosen by
// comparing the target's coordinate with the enemy's own -- on the Y axis when the dispatched mode is
// 08, on the X axis otherwise (i.e. mode 09). It stops on a block OR when the two coordinates land in
// the same 32-pixel cell, which is what C1/0119 (`LSR A` x5) measures.
static void battleMoveAxisCharge(CtBattleHost* h, int slot) {
  int cmb = slot + 3, tcmb = BT_MVTARGET(h, slot);
  if (tcmb == 0xFF) tcmb = cmb;
  int mode = BT_MVMODE(h, slot) & 0xFF;                               // $A2B5, the mode being dispatched
  h->mem[0xA5FD + slot] = 0;                                       // 395B STZ $A5FD,X
  BT_MVBASEX(h, slot) = BT_LIVEX(h, cmb);                              // 395E $98AF,X (no $D3: no atan2 here)
  BT_MVBASEY(h, slot) = BT_LIVEY(h, cmb);                              // 3964 $98B7,X
  int ang;
  if (mode == 0x08) ang = (BT_LIVEY(h, tcmb) >= BT_LIVEY(h, cmb)) ? 0x40 : 0xC0;   // 3975-3983 BCS
  else              ang = (BT_LIVEX(h, tcmb) >= BT_LIVEX(h, cmb)) ? 0x00 : 0x80;   // 3985-3991 BCS
  if (battleMoveChargeStep(h, slot, ang, NULL, NULL)) {            // 39DC/39E1 -- both BMI -> stop
    battleMoveChargeStop(h, slot, tcmb); return;
  }
  int same = (mode == 0x08)                                        // 39EC-3A17, C1/0119 = `LSR A` x5
           ? ((BT_LIVEY(h, tcmb) >> 5) == (BT_LIVEY(h, cmb) >> 5))
           : ((BT_LIVEX(h, tcmb) >> 5) == (BT_LIVEX(h, cmb) >> 5));
  if (same) battleMoveChargeStop(h, slot, tcmb);                   // 3A03 BEQ / 3A17 BNE -- both "equal"
}
// Class 7 -- C1/3F5A. A compass charge: the bearing comes from the dispatched mode alone, with no target
// at all, and four of the eight also force an explicit facing index instead of the $C0F700 lookup.
static void battleMoveCompass(CtBattleHost* h, int slot) {
  int cmb = slot + 3;
  int mode = BT_MVMODE(h, slot) & 0xFF;
  BT_MVBASEX(h, slot) = BT_LIVEX(h, cmb);                              // 3F5C $98AF,X -- and no STZ $A5FD,X
  BT_MVBASEY(h, slot) = BT_LIVEY(h, cmb);                              // 3F62 $98B7,X
  int ang, faceOverride = -1;                                      // `LDA #FF / STA $80` = no override
  switch (mode) {                                                  // 3F6C-3FB6
    case 0x11: ang = 0xC0; break;
    case 0x12: ang = 0x40; break;
    case 0x13: ang = 0x00; break;
    case 0x14: ang = 0x80; break;
    case 0x15: ang = 0x20; faceOverride = 3; break;
    case 0x16: ang = 0x60; faceOverride = 1; break;
    case 0x17: ang = 0xA0; faceOverride = 2; break;
    default:   ang = 0xE0; faceOverride = 0; break;                // 3FB2 STZ $80 -- this arm is mode 0x18
  }
  // The facing override follows the ROM's order: C1/3FBE writes the $C0F700 lookup into $96DE,X first and C1/3FC7's
  // `LDA $80 / BMI + / STA $96DE,X` replaces it, so only the override survives on modes 15/16/17/18.
  int blocked = battleMoveChargeStep(h, slot, ang, NULL, NULL);
  if (faceOverride >= 0) { h->mvFacing[slot] = faceOverride; BT_ENFACING(h, slot) = faceOverride; }
  // Note: the stop is not class 2's. C1/4011 does two things, in this order -- `STZ $98A7,X` then `INC $9829,X`; it
  // commits no split ($5E1D) and records no victim foot ($9831/$9839), so battleMoveChargeStop does not apply.
  if (blocked) {
    BT_MVACTIVE(h, slot) = 0;                                         // 4013 STZ $98A7,X
    BT_ENARRIVE(h, slot) = (BT_ENARRIVE(h, slot) + 1) & 0xFF;            // 4016 INC $9829,X
  }
}
// Class 8 -- C1/4021, the smallest handler in the table: re-base, aim at the fixed arena point
// ($80,$70), take the facing, arm the segment -- and stop. No step magnitude ($AE is never loaded), no
// destination, no C1/285A box, no collision test, no arrival. Mode 0x19 alone.
static void battleMoveAimCentre(CtBattleHost* h, int slot) {
  int cmb = slot + 3;
  BT_MVBASEX(h, slot) = BT_LIVEX(h, cmb);                              // 4023 $98AF,X (and $D3)
  BT_MVBASEY(h, slot) = BT_LIVEY(h, cmb);                              // 402B $98B7,X (and $D4)
  int ang = battleAtan2(BT_LIVEX(h, cmb), BT_LIVEY(h, cmb), 0x80, 0x70) & 0xFF;   // 4033 $D5=#80 $D6=#70
  BT_MVANGLE(h, slot) = ang;                                          // 4040 STA $9786,X
  h->mvFacing[slot] = ctBattleFaceTab[ang];                        // 4044 LDA $C0F700,X / STA $96DE,X
  BT_ENFACING(h, slot) = h->mvFacing[slot];
  BT_MVACTIVE(h, slot) = 1;                                           // 404D LDA #01 / STA $98A7,X
}

// --sweepmoveclass's entry point: run one class handler out of a flat $7E image and put its results back, so the
// sweep can seed WRAM, run this, micro-execute the ROM's own handler on the same seed and compare WRAM to WRAM.
// Everything the handlers read is lifted from `mem` here. C1/28B0's presence gate reads `$96F5,Y` as the ROM does
// (battleBody28B0), so the sweep's seed of it is compared too.
int CtBattleMoveClassProbe(uint8_t* mem, int slot) {
  static CtBattleHost hb;                        // zeroed once; every field the handlers read is set below
  CtBattleHost* h = &hb;
  const uint8_t* crom = CtBattleRom(NULL);
  if (!crom || slot < 0 || slot >= 8) return -1;
  memset(h, 0, sizeof *h);
  h->mem = mem;
  for (int c = 0; c < 11; c++) {
    BT_LIVEX(h, c)  = mem[0x1D0C + c]; BT_LIVEY(h, c)  = mem[0x1D23 + c];
    BT_MIRX(h, c)   = mem[0xA039 + c]; BT_MIRY(h, c)   = mem[0xA050 + c];
    BT_MVEXTENT(h, c) = mem[0x971E + c]; BT_MVEXTENTY(h, c) = mem[0x9729 + c];
  }
  for (int k = 0; k < 8; k++) {
    int t = mem[0x9752 + k];
    BT_MVTARGET(h, k)   = (t == 0xFF) ? -1 : t;
    BT_MVREQ(h, k)      = mem[0x5E0D + k];  BT_MVSAVEMODE(h, k) = mem[0x5E1D + k];
    BT_ENARRIVE(h, k)   = mem[0x9829 + k];  BT_MVACTIVE(h, k)   = mem[0x98A7 + k];
    BT_MVANGLE(h, k)    = mem[0x9786 + k];  h->mvFacing[k]   = mem[0x96DE + k];
    BT_ENFACING(h, k)   = mem[0x96DE + k];
    BT_MVBASEX(h, k)    = mem[0x98AF + k];  BT_MVBASEY(h, k)    = mem[0x98B7 + k];
    BT_MVRECX(h, k)     = mem[0x9831 + k];  BT_MVRECY(h, k)     = mem[0x9839 + k];
    BT_MVWALKING(h, k)  = mem[0x9791 + k];
  }
  int mode = mem[0xA2B5];                        // C1/373B's `STA $A2B5` -- the mode being dispatched
  BT_MVMODE(h, slot) = mode;
  int cls = (mode < 0x20) ? CtRomByte(crom, 0x400000L, (long)(ROM_MOVE_MODE_CLASS + mode)) : -1;
  switch (cls) {                                 // the same nine arms C1/3760 holds
    case 2: battleMoveCharge(h, slot);     break;
    case 3: battleMoveAxisCharge(h, slot); break;
    case 7: battleMoveCompass(h, slot);    break;
    case 8: battleMoveAimCentre(h, slot);  break;
    default: return -1;                          // the sweep only drives the four derived here
  }
  int cmb = slot + 3;
  mem[0x9786 + slot] = (uint8_t)BT_MVANGLE(h, slot);   mem[0x96DE + slot] = (uint8_t)h->mvFacing[slot];
  mem[0x98AF + slot] = (uint8_t)BT_MVBASEX(h, slot);   mem[0x98B7 + slot] = (uint8_t)BT_MVBASEY(h, slot);
  mem[0x98A7 + slot] = (uint8_t)BT_MVACTIVE(h, slot);  mem[0x9829 + slot] = (uint8_t)BT_ENARRIVE(h, slot);
  mem[0x5E1D + slot] = (uint8_t)BT_MVSAVEMODE(h, slot);
  mem[0x9831 + slot] = (uint8_t)BT_MVRECX(h, slot);    mem[0x9839 + slot] = (uint8_t)BT_MVRECY(h, slot);
  mem[0xA039 + cmb]  = (uint8_t)BT_MIRX(h, cmb);     mem[0xA050 + cmb]  = (uint8_t)BT_MIRY(h, cmb);
  return cls;
}

// One render-frame movement tick: the mode machine (C1/3714, 32f segment cadence, gated $99E0==0) + the mover
// (CF/F98F, +1 phase every 4f, position = base + trig(angle)*phase>>8). Gated outside the action span
// ($A013==0) -- the walk pauses while a strike animates, as in the ROM (the ATB keeps ticking but the
// mover is frozen with the rest of C1/4090). Runs for every armed enemy slot; inert until an approach/return
// is armed (mvMode 0).
static void battleModeMachine3714(CtBattleHost* h, int holdCmb);   // C1/3714 (below)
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
static int battleNmiFootMarked(const CtBattleHost* h, int c) {
  return c >= 0 && c < 11 && gOamPreOwner == h && gOamPreF == h->frames && (gOamPosScript & (1 << c));
}
int battleNmiFootX(const CtBattleHost* h, int c) { return battleNmiFootMarked(h, c) ? gOamPreX[c] : h->mem[0x1D0C + c]; }
int battleNmiFootY(const CtBattleHost* h, int c) { return battleNmiFootMarked(h, c) ? gOamPreY[c] : h->mem[0x1D23 + c]; }
// MEASURED on the rule's cartridge (PEEK_WRITEWATCH, playthrough leg 63, Zombor's master 3 and part 9): on f24497 `$1D15 =
// B8 by CF/F9E9`, `$1D2C = 68 by CF/F9F3` and THEN `$1D0F = C8 by C1/5634`, `$1D26 = 90 by C1/5639`; the part takes C8 / 70
// on f24498's link. A part the script wrote itself after the link keeps the script's foot in WRAM; the link's is what
// the compose read.
void battleLinkParts(CtBattleHost* h) {
  uint8_t* s = h->mem;
  if (!s[0xAA63]) return;
  int y = s[0xA002] & 7;
  for (int x = 7; x >= 0; x--) {
    if (!s[0x96F8 + x]) continue;
    uint8_t lx = (uint8_t)(battleNmiFootX(h, y + 3) + s[0xAA64 + x]), ly = (uint8_t)(battleNmiFootY(h, y + 3) + s[0xAA6C + x]);
    if (battleNmiFootMarked(h, x + 3)) { gOamPreX[x + 3] = lx; gOamPreY[x + 3] = ly; }
    else { BT_LIVEX(h, x + 3) = lx; BT_LIVEY(h, x + 3) = ly; }
  }
}
void battleMoveStepper(CtBattleHost* h) {
  uint8_t* s = h->mem;
  if (s[0xA013] || s[0xA0FD]) return;                              // FEFAF-FEFB9
  // The head the death scan returns into (battleDeathScanNext, the frame of the last corpse's `$96F5` clear) is main-loop
  // work: its `STZ $A0FD` lands after this frame's NMI, which still read $A0FD set. The walkers step from the next NMI
  // (leg 25: the cartridge's first step one frame after the clear, and C1/3714's handler reading that step's old mirror).
  if (h->deathHeadF == (int)h->frames) return;
  // The $9897 cadence clock (writer C1:3727): every counter decrements on the ROM's 4-of-5 frame pattern (~1.25 real
  // f/count) from combat-live, free-running whatever the armed mode.
  // The mover runs before the handler pass within a frame. CF/F978 is the per-frame service path's loop (JMP from
  // CF/EFBA): `LDA $98A7,X / BEQ next / DEC $9819,X / BNE next / reload from $9742,X / phase += $98C2,X`. On the frame a
  // handler starts a segment ($98A7,X := 1 at C1/3F52) the counter is not decremented, so the first step lands 4 frames
  // later. So all slots' movers run first, then the passes.
  // CF/EFAF-EFBA: with $A013 clear the walkers run unless C1/4058 has counted $A0FD up (the main loop's head C1/1073
  // zeroes it) -- not for the whole turn: an enemy's name box (CD/0295, before C1/4058) leaves them walking.
  for (int slot = 0; slot < 8; slot++) {
    int cmb = slot + 3;
    // CF/F97D-F982 `LDX $C6 / LDA $98A7,X / BEQ next`: the stepper reads the segment's flag, never the mode, so a
    // segment in flight when the turn's commit sets mode 00 walks on to its end. (Mode 0 never runs a handler --
    // C1/3722, below.) There is no hold for the enemy whose turn is pending: its walk stops with every other one when
    // C1/4058 counts $A0FD up, the loop's own gate above.
    if (BT_MVACTIVE(h, slot)) {                                       // mover: advance the phase / 4f
      if (--BT_MVSEGCAD(h, slot) <= 0) {                              // CF/F984 DEC $9819,X / BNE (every frame)
        BT_MVSEGCAD(h, slot) = BT_MVSEGPERIOD(h, slot);                  // CF/F989 LDA $9742,X / STA $9819,X
        BT_MVPHASE(h, slot) += BT_MVPHASESTEP(h, slot);                  // CF/F98F CLC / ADC $98C2,X (the per-slot step)
        int ph = BT_MVPHASE(h, slot);                                 // CF/F999: $00 holds the pre-reset phase
        if (ph >= 8) { BT_MVACTIVE(h, slot) = 0; BT_MVPHASE(h, slot) = 0; }   // segment done (CF/F99F)
        int oy = battleS8(battleTrigMul(BT_MVANGLE(h, slot), ph));          // Y = baseY + trig(angle)   (CF/F9C2)
        int ox = battleS8(battleTrigMul((BT_MVANGLE(h, slot) + 0x40) & 0xFF, ph));  // X = baseX + trig(angle+40) (CF/F9CB)
        BT_LIVEY(h, cmb) = (BT_MVBASEY(h, slot) + oy) & 0xFF;
        BT_LIVEX(h, cmb) = (BT_MVBASEX(h, slot) + ox) & 0xFF;
        // Live-position trace (battle_enemy_move_target.md): a separate "battlemove" line (CT_BATTLE_MVTRACE), apart
        // from the pinned "battletrace" format, with the walking enemy's live foot at each segment step.
        static int mv = -1; if (mv < 0) { const char* t = getenv("CT_BATTLE_MVTRACE"); mv = (t && *t) ? 1 : 0; }
        if (mv) fprintf(stderr, "battlemove f%d slot%d cmb%d mode%d ph%d live=(%d,%d) tgt=(%d,%d)\n",
                        h->frames, slot, cmb, BT_MVMODE(h, slot), ph, BT_LIVEX(h, cmb), BT_LIVEY(h, cmb),
                        BT_MVTARGET(h, slot) != 0xFF ? BT_LIVEX(h, BT_MVTARGET(h, slot)) : -1,
                        BT_MVTARGET(h, slot) != 0xFF ? BT_LIVEY(h, BT_MVTARGET(h, slot)) : -1);
      }
    }
  }
}
void battleMoveTick(CtBattleHost* h, int handlers) {      // handlers: the C1/3714 pass runs (no turn in its handler)
  uint8_t* s = h->mem;
  if (s[0xA013]) return;                                           // the idle tick's: no action span open
  if (!handlers) return;                                           // the handler pass is the main loop's (C1/3714): not
                                                                   //   reached while a turn is inside its handler
  // C1/10B5 JSR C1/3714 / C1/10B8 JSR C1/283D (C1/10DC / C1/10DF on the iteration's second frame): the mode machine
  // first, then the mirror, so a handler reads the rows the previous refresh built, one mover step old. The boot's
  // C1/002A and the action loop's C1/40C8 refresh them too.
  // Port gate: a pending enemy's handler is held (mvPendAtk, the think model of battleArrive). The ROM runs the enemy
  // turn inside its own main-loop state, which the port models as a delay; the cadence still counts.
  battleModeMachine3714(h, h->mvPendAtk);
  battleMirrorRefresh(h);
}
// C1/3714, the mode machine, as the ROM runs it from the idle tick (C1/10B5 and C1/10DC, each followed by C1/283D):
//   3714 `LDA $99E0 / BNE` (the Wait submenu: nothing); X = $9C = 0..7:
//   371F `LDA $974A,X / BEQ next` -- mode 0 neither counts nor runs; `DEC $9897,X / BNE next`, the wrap reloads $989F,X
//   373B `LDA $96F8,X / BEQ` (not staged), `LDA $5E15,X / CMP $9752,X / BEQ / STA $9752,X` (the requested target goes
//        live here), `LDA $974A,X / BMI` (halted), `STA $A2B5`, the class CC/FBAB[mode] -> JSR ($3760,X) (nine handlers)
// The routine-level shadow grades it through CtBattleModeMachineProbe; the live tick (battleMoveTick) runs its own pass.
static void battleModeMachine3714(CtBattleHost* h, int holdCmb) {   // holdCmb: the port's pending enemy (-1: none)
  uint8_t* s = h->mem;
  if (s[0x99E0]) return;                                           // 13714-13717
  const uint8_t* crom = CtBattleRom(NULL);
  for (int x = 0; x < 8; x++) {
    s[0x9C] = (uint8_t)x; s[0x9D] = 0;                              // 13719-1371B STX $9C (C1/3732 INC $9C)
    if (BT_MVMODE(h, x) == 0) continue;                             // 1371F-13722
    if (--BT_MVMODECAD(h, x) != 0) continue;                        // 13724-13727 DEC $9897,X / BNE
    BT_MVMODECAD(h, x) = BT_MVMODERELOAD(h, x);                     // 13729-1372C
    if (!s[0x96F8 + x]) continue;                                   // 1373D-13740
    if (s[0x5E15 + x] != BT_MVTARGET(h, x)) BT_MVTARGET(h, x) = s[0x5E15 + x];   // 13742-1374A
    int mode = BT_MVMODE(h, x);
    if (mode & 0x80) continue;                                      // 1374D-13750 BMI
    if (x + 3 == holdCmb) {                                         // (the port's think: see battleMoveTick)
      static int mv = -1; if (mv < 0) { const char* t = getenv("CT_BATTLE_MVTRACE"); mv = (t && *t) ? 1 : 0; }
      if (mv) fprintf(stderr, "mvhold f%d slot%d mode%d (pending think)" CT_BATTLE_NL, h->frames, x, mode);
      continue;
    }
    s[0xA2B5] = (uint8_t)mode;                                      // 13752
    int cls = crom ? CtRomByte(crom, 0x400000L, (long)(ROM_MOVE_MODE_CLASS + mode)) : -1;         // 13755-1375C
    switch (cls) {
      case 0: battleMoveReacquire(h, x);  break;                    // C1/3772
      case 1: battleMoveApproach(h, x);   break;                    // C1/379A
      case 2: battleMoveCharge(h, x);     break;                    // C1/38BF
      case 3: battleMoveAxisCharge(h, x); break;                    // C1/3959
      case 4: battleMoveReturn(h, x);     break;                    // C1/3A3D
      case 5: battleMoveWander(h, x);     break;                    // C1/3BC2
      case 6: battleMoveFormation(h, x);  break;                    // C1/3E33
      case 7: battleMoveCompass(h, x);    break;                    // C1/3F5A
      case 8: battleMoveAimCentre(h, x);  break;                    // C1/4021
      default: break;
    }
  }
  s[0x9C] = 8;                                                     // the INC $9C that ended the loop
}
int CtBattleModeMachineProbe(uint8_t* mem) {
  static CtBattleHost scratch;
  memset(&scratch, 0, sizeof scratch);
  scratch.mem = mem;
  scratch.mvInited = 1;                                            // the feet are the WRAM's ($1D0C/$1D23)
  battleModeMachine3714(&scratch, -1);
  return 0;
}
// The end of an enemy's turn: C1/8E4A's step (the action ran inside the turn, so the ROM steps the entry when it
// returns) and C1/881C's eval, which runs for him because the turn cleared his $B2B6 (battleAiTurn). Also the
// tail of a turn with no action (stepped in battleAiTurn) and of a reactive counter (C1/8780's C1/8CF9 clears
// $B2B6 too and skips the step). The eval walks the conditions with their RNG draws.
// C1/864B `LDA $B2C0 / BEQ`: a turn whose victims armed their counters goes to the counter loop (C1/8650-8814) and reaches
// C1/881C only at its end -- the eval (and its RNG draws) waits for every counter, decoded or acted (leg 109: enemy 9's
// eval drew before enemy 7's counter picked its target, and the counter hit Marle instead of Crono).
int battleCountersPending(const CtBattleHost* h) {
  if (gEarlyScan) return 1;                                        // C1/B762's scan first: C1/881C after it (below)
  for (int k = 0; k < 8; k++) if (h->enCounterDelay[k] > 0) return 1;
  return 0;
}
// C1/881C's tail after the loop: `LDA $24 / BNE ->8829 / JSR C1/8C09` (the eval), then C1/8832 `JSR C1/AC46` -- both
// target lists ($AECC, $AD8E) back to eleven FF, with or without the eval. The next action writes only what it targets
// (a PC's physical attack `$AD8E` alone, C1/BA75-BA7A), so the FF behind it is this clear's (leg 100: a tech's victims
// 04 05 06 stayed behind the attack's 05, and the counter arm C1/8629 copied slot 6 into `$B3AC`).
void battleTail881C(CtBattleHost* h) {
  // C1/881C opens with `JSR C1/AC5E` -- the death scan, each corpse's whole CD/0043 holding the main thread -- and only
  // then tests `$24` and evaluates: with a routine queued or running (and not C1/B762's early scan, whose corpses are
  // gone before the counter loop) the tail waits for the last one's return (battleAdvanceDissolves). MEASURED, the
  // ending's leg e13 (1D3, the fourth replica fight, f13782): C1/881C and C1/AC75 on the kill's close, C1/8C09 only on
  // f13845, after the dissolve, with its draw on `$26`; the port evaluated on the close's frame.
  if (!gEarlyScan) for (int k = 0; k < 8; k++) if (h->dissolveActive[k]) { gTailPend = 1; return; }
  gTailPend = 0; battleBgSwapReset();
  if (!h->mem[0x24]) battleAiEvalAll(h);                           // C1/8822-8826
  battleAiTargetClear(h->mem);                                     // C1/8832 JSR C1/AC46
}
void battleSpanEndArm(CtBattleHost* h, int slot) {
  uint8_t* s = h->mem;
  if (slot < 0 || slot >= 8) return;
  if (h->aiTurnAdv[slot]) { h->aiTurnAdv[slot] = 0; battleAiAdvance(h, slot); }   // C1/8E4A-8E72
  // C1/8822 `LDA $24 / BNE ->8829`: no eval once C1/B223 has found every PC down (B274 `$24 = 1`), so no RNG draw
  // is spent there.
  if (!battleCountersPending(h)) battleTail881C(h);               // C1/8826 JSR C1/8C09 -- every slot whose $B2B6 is 0
}
// The PC entry facing (C1/350F, disasm/notes/battle_facing_engine.md sec. 2): ctBattleFaceTab[atan2] toward the
// nearest live, present enemy (cmb 3..10, |dx|^2 + |dy|^2 on the live feet: C1/2A43 loop, C1/2B37 metric).
// `sx,sy` = the PC's own live foot. Returns 0..3 (1 when no enemy lives).
int battlePcAimFacing(const uint8_t* mem, int sx, int sy, const int* liveX, const int* liveY) {
  int best = -1; long bd = 0x7FFFFFFF;
  for (int c = 3; c < 11; c++) {
    if (!battlePresent(mem, c)) continue;
    if (mem[battleBlock(c) + 0x1D] & 0x80) continue;               // dead (C1/2A73 $5E4A BMI)
    long dx = liveX[c] - sx, dy = liveY[c] - sy;
    long d = dx * dx + dy * dy;                                    // C1/2B37: |dx|^2 + |dy|^2
    if (d < bd) { bd = d; best = c; }
  }
  if (best < 0) return 1;
  return ctBattleFaceTab[battleAtan2(sx, sy, liveX[best], liveY[best]) & 0xFF];   // C1/353B-353F
}
// C1/2986 sub-mode 2 for a PC seat, then the facing toward what it left in $9873. Both PC aims have this shape: the
// entrance pass C1/350F-354C (`$986E = 2`, `$986F = $94`, `LDA #05 / JSR C1/0045`, then C1/0222 and C0/F700) and the
// re-aim latch C1/2F54-2F86 (the same, plus `$99DA,X = $9873`). The scan (battleAiPosScan) writes $9870/$9872/$9873
// and the $A039/$A050 mirrors as C1/2A43 does: ties go to the later seat (`LDA $86 / CMP $AF / BCC`), and with no
// candidate $9873 is left as it was. Those bytes outlive the call: an enemy's resolver 17 (C1/A709) reads $9873.
int battlePcScanFace(CtBattleHost* h, int seat, const int* lx, const int* ly) {
  uint8_t* s = h->mem;
  s[0x986E] = 0x02; s[0x986F] = (uint8_t)seat;                     // C1/350F-3519 / C1/2F54-2F5B
  battleAiPosScan(h, seat, 2);                                     // C1/351C / C1/2F5E LDA #05 / JSR C1/0045
  int t = s[0x9873];
  if (t > 10) t = seat;                                            // bounds guard only: every writer of $9873 (C1/2986's
                                                                   //   sub-modes, CF/FB9A's wipe) stores a seat 00-0A
  return ctBattleFaceTab[battleAtan2Dp(s, lx[seat], ly[seat], lx[t], ly[t]) & 0xFF];   // $D3-$D6, C1/0222, C0/F700
}
