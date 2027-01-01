// battle_script_ops.c - the fight script's instruction set, by family.
#include <stdlib.h>
#include "anim_ops.h"
#include "battle_ram.h"
#include "romview.h"
#include "tables/battle_trig.h"  // ctBattleFaceTab: the facing ops' aim law (C1/0222)
#include "battle_script_priv.h"

// The feet as the script loop's menu pass reads them: the pass (C1/40B6 `JSR C1/10FA`) runs before that iteration's
// tracks (C1/40CB `JSR C1/4BBE`), so it reads $1D0C,X / $1D23,X as they stood at the tracks' entry. The port runs the
// tracks first, so it keeps that copy. Statics, keyed on the host and its frame (the raw savestates keep
// CtBattleHost's layout). battle_menu_pass.md.
uint8_t gPassFeet[22]; const CtBattleHost* gPassFeetHost; int gPassFeetFrame = -1;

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
void battleAscOp(CtBattleHost* h, CtAscVisit* av) {
  if (battleAscOpTravel(h, av) || battleAscOpCurve(h, av) || battleAscOpAim(h, av) || battleAscOpPose(h, av) || battleAscOpLook(h, av))
    return;
  battleAscOpFlow(h, av);
}
