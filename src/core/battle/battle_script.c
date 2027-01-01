// battle_script.c -- the fight's action scripts: armed, their tracks walked an op at a time, a frame of them.
#include <stdlib.h>
#include <string.h>
#include "anim_ops.h"
#include "battle_ram.h"
#include "romview.h"
#include "battle_script_priv.h"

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
// Op A9's own visit, C1/6B46-6B9A (C1/6C97 for an effect object, without the body test), every frame and at the arm
// too (C1/6B43): finished ($A19D,Y), the grid 16 px ahead ($7BFD, `AND #C0`), a body overlap (C1/7C2B) or the count
// ($A639) stop it. A8's visit (C1/6A1B) only waits for the finished flag. Returns 1 to stay parked, 0 to release.
// Op A2 (C1/6751) is the same walk with the count FF (C1/678F) and only the first two tests (C1/679A-67D1; the effect
// object's C1/68BF-68FF). battle_enemy_move_target.md; battle_yakra.md sec. 3.
int battleAscA9Revisit(CtBattleHost* h, int t, int rel, int tr) {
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

// The feet as the script loop's menu pass reads them: the pass (C1/40B6 `JSR C1/10FA`) runs before that iteration's
// tracks (C1/40CB `JSR C1/4BBE`), so it reads $1D0C,X / $1D23,X as they stood at the tracks' entry. The port runs the
// tracks first, so it keeps that copy. Statics, keyed on the host and its frame (the raw savestates keep
// CtBattleHost's layout). battle_menu_pass.md.
uint8_t gPassFeet[22]; const CtBattleHost* gPassFeetHost; int gPassFeetFrame = -1;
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
