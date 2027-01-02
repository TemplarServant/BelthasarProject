// battle_pc_pose.c - a member's pose: the ladder of its windows and its tiles' upload.
#include "battle_ram.h"
#include "romview.h"
#include <stdlib.h>
#include <string.h>
#include "battle_core_priv.h"

// ---- PC pose-window ladder (C1/34DB, C1/369A; disasm/notes/battle_pc_pose_ladder.md) ----
// D1/5F42 + charId*4 + facing: the one-shot fallen pose. It equals each character's +0x20 window, which is
// why the defeat arm and a single death look the same.
#define ROM_PC_DOWN_TBL 0x115F42u

// C1/34DB / C1/356D / C1/354D -- the three stagers, which differ only in the window and $5DDE:
//   entrance  win 0x30, $5DDD=1 $5DDE=0     victory  win 0x28, 0/0     defeat  win 0x20, 0/1
// plus the shared tail C1/35DD: per seat, cursor = 0xFF, dwell = 1+seat (C1/3665's stagger 1/2/3).
void CtBattlePcLadderArm(CtBattleHost* h, int win, int defeatArm) {
  if (!h) return;
  for (int seat = 0; seat < 3; seat++) {
    // C1/34E4 (entrance) / C1/35B7 (victory): `LDA $A09B,X / BEQ -> the window ; else #00` -- a seat whose
    // character carries the $7F00B4 flag gets window 0. The defeat arm C1/354D has no such test.
    h->pcLadderWin[seat]    = (!defeatArm && h->mem[BR_EQUIP_STOLEN + seat]) ? 0 : win;
    h->pcLadderCur[seat]    = -1;
    h->pcLadderDwell[seat]  = 1 + seat;
    h->pcLadderPose[seat]   = -1;
    h->pcLadderFacing[seat] = CtBattlePcFacing(h->mem, h, seat);   // the copier resolves facing once
  }
  // C1/367D-3699, the copier's tail: `STZ $E5 / STZ $A4 / LDA #40 / STA $5DC9 / loop: JSR C1/007E (wait one
  // frame) / JSL CD/0009 / JSR C1/369A / DEC $5DC9 / BNE loop / STZ $E5 / STZ $A4 / RTS`. This loop is the
  // stepper C1/369A's only caller: the ladder runs for 64 frames after the arm and never again, and the boot
  // waits inside it.
  h->pcLadderTick = 0;                                            // 1367D STZ $E5
  h->mem[BR_GROUP_UPLOAD_REQ] = 0; h->mem[BR_SCHED_GROUP] = 0; BT_SCHEDA4(h) = 0;        // 1367D STZ $E5 / 1367F STZ $A4 (the bytes)
  h->pcLadderLoop = 0x40;                                         // 13681 LDA #40 / STA $5DC9
  h->pcLadderDefeat = defeatArm;
  if (getenv("CT_BATTLE_TRACE")) {
    for (int seat = 0; seat < 3; seat++) {
      if (h->mem[BR_PARTY_CHAR_ID + seat] & 0x80) continue;
      int cid = h->mem[BR_PARTY_CHAR_ID + seat] & 7;
      char pb[64] = "", db[64] = "";
      for (int k = 0; k < 8; k++) {
        int pv = CtBattlePcWinPose(cid, h->pcLadderWin[seat], k, h->pcLadderFacing[seat]);
        int dv = CtBattlePcWinDwell(cid, h->pcLadderWin[seat], k);
        char t[8];
        snprintf(t, sizeof t, "%02X", pv < 0 ? 0xFF : pv); strncat(pb, t, sizeof pb - strlen(pb) - 1);
        snprintf(t, sizeof t, "%d", dv < 0 ? 0 : dv >> 1);  strncat(db, t, sizeof db - strlen(db) - 1);
        if (k < 7) { strncat(pb, ",", sizeof pb - strlen(pb) - 1); strncat(db, ",", sizeof db - strlen(db) - 1); }
      }
      fprintf(stderr, "pcladder f%d seat=%d cid=%d win=$%02X face=%d poses=%s dwells=%s" CT_BATTLE_NL,
              h->frames, seat, cid, h->pcLadderWin[seat], h->pcLadderFacing[seat], pb, db);
    }
  }
}
// D1/5F42's one-shot: published on the seat's death and held (the stepper below skips a dead seat in
// every arm but the defeat one, so nothing overwrites it).
void CtBattlePcLadderFallen(CtBattleHost* h, int seat) {
  if (!h || seat < 0 || seat >= 3 || !gRom) return;
  int cid = h->mem[BR_PARTY_CHAR_ID + seat] & 7;
  if (h->mem[BR_PARTY_CHAR_ID + seat] & 0x80) return;
  int face = CtBattlePcFacing(h->mem, h, seat) & 3;
  long a = (long)ROM_PC_DOWN_TBL + cid * 4 + face;
  if (a >= gRomLen) return;
  h->pcLadderPose[seat] = CtRomByte(gRom, 0x400000L, (long)(a));
  CtBattleCellGather(h->mem, seat, h->pcLadderPose[seat], 1);       // C1/416A / 418B / 41AC JSR C1/1C4A: the same $9907,X the
                                                                    //   idle walk reads back (C1/1C66), the cells, `$9F47`
  h->pcLadderWin[seat]  = -1;                     // no ladder for a fallen seat: the pose holds
  if (getenv("CT_BATTLE_TRACE"))
    fprintf(stderr, "pcfallen f%d seat=%d cid=%d face=%d pose=%02X (D1/5F42)" CT_BATTLE_NL,
            h->frames, seat, cid, face, h->pcLadderPose[seat]);
}
// C1/369A + C1/36A1, the PC pose ladder: one tick every other render frame; per seat the dwell countdown $5DBD,X, the
// cursor $5DC1,X (caps at 8), the reload $922D,Y (0 = terminator, the pose holds), the publish $9245,Y through
// C1/1C4A. battle_pc_pose_ladder.md.
// A PC's cells are the tiles its seat has in VRAM: C1/1C4A only builds ($9907,X, $7E:64AD..), the NMI's CF/E3F8
// uploads group 0 (`$A4`, `$E5`), and the ladder's last pass (C1/3686's 64th call of C1/369A) is never uploaded.
// gPcTileHeld[seat] is the pose the seat's tiles still are (-1: the published one), dropped by the next group-0
// upload or when a script publishes for the seat (CF/E481 on `$A012`). battle_picture_lags.md.
int gPcTileHeld[3] = { -1, -1, -1 };
int CtBattlePcTileHeld(int seat) { return (seat >= 0 && seat < 3) ? gPcTileHeld[seat] : -1; }
void battlePcTileUploaded(void) { gPcTileHeld[0] = gPcTileHeld[1] = gPcTileHeld[2] = -1; }   // group 0 goes to VRAM
void CtBattlePcLadderTick(CtBattleHost* h) {
  if (!h) return;
  if (h->pcLadderLoop <= 0) return;                             // C1/368D is the stepper's only caller: 64 frames per arm
  h->pcLadderLoop--;                                            // 13690 DEC $5DC9
  uint8_t* s = h->mem;
  // C1/3693 BNE / C1/3695-3697 `STZ $E5 / STZ $A4` once $5DC9 reaches 0 -- after this frame's C1/369A.
  if (h->pcLadderTick == 0) {                                   // 1369A `LDA $E5 / BNE`: INC $E5 and nothing else
    h->pcLadderTick = 1; s[BR_GROUP_UPLOAD_REQ]++;
    if (!s[BR_SCHED_GROUP] && !s[BR_ACTION_ACTIVE]) battlePcTileUploaded();       // (this frame's NMI: CF/E3F8 on group `$A4` = 0)
    if (h->pcLadderLoop == 0) { s[BR_GROUP_UPLOAD_REQ] = 0; s[BR_SCHED_GROUP] = 0; BT_SCHEDA4(h) = 0; }
    return;
  }
  h->pcLadderTick = 0;
  // The NMI between the two calls ships the seats' tiles: CF/E3F8 on `$E5` set and `$A4` = 0 (the group-0 runs, the
  // mirror as the last gather left it), before this call's gathers. From the main loop on battleUploadService is that NMI;
  // in the entrance (the boot's ladder, before it) the ladder carries it. MEASURED (tools/battle_pieces_cmp.py --oracle
  // gato-attack, b74 / b84 / b94 / b104): shipped on the frame of the `INC $E5`, the image showed the new pose a picture
  // before the cartridge.
  if (g_ctBattleObjUploadHook && s[BR_GROUP_UPLOAD_REQ] && !s[BR_SCHED_GROUP] && !s[BR_ACTION_ACTIVE]
      && !(h->mvInited && h->frames > battleBootIntro(h)))
    g_ctBattleObjUploadHook(s, 0, -1);
  s[BR_GROUP_UPLOAD_REQ] = 0;                                                // 136A1 STZ $E5 (then the seat loop on $A4)
  // A dead seat's fallen pose sits in $9907 (pcPub, written by CtBattlePcLadderFallen), which the stance draws.
  for (int seat = 0; seat < 3; seat++) {
    if (h->pcLadderWin[seat] < 0) continue;                      // disarmed (or holding a fallen pose)
    if (s[BR_PARTY_CHAR_ID + seat] & 0x80) continue;                       // 136BF absent seat
    if (!h->pcLadderDefeat && (s[BR_COMBATANT_BLOCK + seat * 0x80 + 0x1D] & 0x80)) continue;   // 136B4 dead
    if (--h->pcLadderDwell[seat] > 0) continue;                  // 136C7
    if (h->pcLadderCur[seat] >= 7) { h->pcLadderCur[seat] = 8; continue; }         // 136CC cap at 8
    h->pcLadderCur[seat]++;
    int cid = s[BR_PARTY_CHAR_ID + seat] & 7, cur = h->pcLadderCur[seat];
    int dw = CtBattlePcWinDwell(cid, h->pcLadderWin[seat], cur);
    if (dw <= 0) { h->pcLadderDwell[seat] = 0x100; continue; }   // 136E7: the terminator -> hold
    h->pcLadderDwell[seat] = dw >> 1;                            // 13639 LSR (the copier's own shift)
    int pv = CtBattlePcWinPose(cid, h->pcLadderWin[seat], cur, h->pcLadderFacing[seat]);
    if (pv >= 0 && h->pcLadderLoop == 0 && gPcTileHeld[seat] < 0) {   // the loop's last call: built, not uploaded
      int was = h->pcLadderPose[seat] >= 0 ? h->pcLadderPose[seat] : BT_PCPUB(h, seat);
      if (was != pv && was != 0xFF) gPcTileHeld[seat] = was;
    }
    if (pv >= 0) { h->pcLadderPose[seat] = pv; CtBattleCellGather(s, seat, pv, 1); }   // 136F6-13702 JSR C1/1C4A: $9907,X, `$9F47`
    { static int wt = -1; if (wt < 0) { const char* t = getenv("CT_BATTLE_WALKTRACE"); wt = (t && *t) ? 1 : 0; }
      if (wt && pv >= 0) fprintf(stderr, "pcladderpub f%d seat=%d win=%02X cur=%d pose=%02X" CT_BATTLE_NL, h->frames, seat, h->pcLadderWin[seat], cur, pv); }
  }
  s[BR_SCHED_GROUP] = 0; BT_SCHEDA4(h) = 0; s[BR_GROUP_UPLOAD_REQ] = 0;                 // 1370F STZ $A4 / 13711 STZ $E5 (and, at the loop's end,
}                                                               //   C1/3695-3697 the same two)
int CtBattlePcLadderPose(const CtBattleHost* h, int seat) {
  return (h && seat >= 0 && seat < 3) ? h->pcLadderPose[seat] : -1;
}
// CC/F06B, called only at an action's open (C1/405B) and close (C1/4119), zeroes $5D80..$5E0C: the ladder's
// dwells, cursors, loop count, $5DDD/$5DDE and windows. $9907 is outside that range, so the last published pose
// stays on screen (pcPub keeps it; only the port's hand-off arbiter pcLadderPose is dropped, so the acting PC's
// swing/crossbow layers take over).
void CtBattlePcLadderWipe(CtBattleHost* h) {
  if (!h) return;
  { static int wt = -1; if (wt < 0) { const char* t = getenv("CT_BATTLE_WALKTRACE"); wt = (t && *t) ? 1 : 0; }
    if (wt && (h->pcLadderWin[0] >= 0 || h->pcLadderWin[1] >= 0 || h->pcLadderWin[2] >= 0 || h->pcLadderLoop > 0))
      fprintf(stderr, "pcladderwipe f%d win=%d,%d,%d loop=%d" CT_BATTLE_NL, h->frames,
              h->pcLadderWin[0], h->pcLadderWin[1], h->pcLadderWin[2], h->pcLadderLoop); }
  for (int seat = 0; seat < 3; seat++) {
    h->pcLadderWin[seat] = -1; h->pcLadderCur[seat] = -1; h->pcLadderDwell[seat] = 0; h->pcLadderPose[seat] = -1;
  }
  h->pcLadderLoop = 0; h->pcLadderTick = 0; h->pcLadderDefeat = 0;
  // The WRAM the same routine clears (CC/F06B): $5D80..$5E0C (`LDX #8C / STZ $5D80,X`), the eleven roles $A014,X to FF,
  // $A3D4,X / $A4A4,X / $A4AF,X / $A0DC,X to 0 (below; the painter's numbers are host state, h->popups), and
  // `STZ $9876`. battle_action_state_leak.md.
  memset(h->mem + BR_ASC_STORE, 0, 0x8D);                                 // CC/F06B-F073
  memset(h->mem + BR_FX_OBJ_X, 0, 0x40);                                 // CC/F074-F07B: the effect objects' points and offsets
  memset(h->mem + BR_ANIM_PLAY_MODE, 0, 0x84);                                 // CC/F07D-F084 (the blink counters $A17C/$A187 among them)
  memset(h->mem + BR_FX_OBJ_ANIM_MODE, 0, 0x40);                                 // CC/F09D-F0A4: the effect objects' animation state
  memset(h->mem + BR_MOVER_LIVE, 0, 0x72);                          // CC/F0A6-F0AD `STZ $A337,X`: the movers' $A337-$A3A8
  memset(h->mem + BR_PALCYCLE_LIVE, 0, 8);                                    // CC/F0AF-F0B5: the palette cycles
  memset(h->mem + BR_FX_OBJ_ORDER, 0, 0x58);                                 // CC/F0C4-F0CB: the before/after matrix
  memset(h->mem + BR_FX_OBJ_LINK, 0xFF, 8);                                 // CC/F0CD-F0D6: no object follows anything
  for (int k = 0; k < 11; k++) { h->ascHopY[k] = 0; h->mem[BR_DRAW_OFFSET_X + k] = 0; h->mem[BR_DRAW_OFFSET_Y + k] = 0; }   // CC/F091 / F094
  memset(h->mem + BR_POPUP_ALT_CURVE, 0, 11);                                   // CC/F097: the digit rows' second-curve flags (C1/5BA1's)
  memset(h->mem + BR_POPUP_ROW_ON, 0, 11);                          // CC/F08E: the digit rows (C1/5CBA's)
  h->mem[BR_SHOWDAMAGE_STATE] = 0; h->mem[BR_POPUP_ANIM_RUNNING] = 0;                           // CC/F0E3 / CC/F0FB
  h->mem[BR_MENU_PASS_PHASE] = 0;                                               // CC/F0E6: the rebuild counter restarts
  memset(h->mem + BR_ASC_POINT_BINDING, 0, 6);                                    // CC/F0B8 `STZ $A4E8,X` x4, CC/F0BE-F0C1 $A4EC $A4ED
  for (int k = 0; k < 11; k++) h->mem[BR_ACTION_ROLES + k] = 0xFF;           // CC/F086-F09B
  h->mem[BR_ACTION_SCRIPT_ENDED] = 0;                                               // CC/F0E9
}

// C1/4058 `INC $A0FD / JSL CC/F06B / JSR C1/007E`: the turn's action state wipes on its own frame, two waits (C1/405F,
// C1/40A0) before C1/40A6's `INC $A013`, where the port arms those waits (pcThinkDelay, enThinkDelay at 2). The wipe
// restarts `$9931` (CC/F0E6), so the action's C1/10FA passes take their phase from here.
void battleOpenWipe(CtBattleHost* h) {
  h->mem[BR_WALKERS_HELD]++;                                                // C1/4058 INC $A0FD (CF/EFB4: the walkers stop)
  CtBattlePcLadderWipe(h);
  h->actOpenWiped = 1;
}
int CtBattlePcFacing(const uint8_t* mem, const CtBattleHost* h, int seat) {
  if (seat < 0 || seat > 2 || !mem) return 1;
  if (h && h->mvInited) return BT_PCFACING(h, seat) & 3;              // staged (+ attack-phase re-stamps)
  // No staged host (e.g. the RENDERWRAM synthetic host): compute from the staged feet directly.
  int lx[11], ly[11];
  for (int c = 0; c < 11; c++) { lx[c] = 0; ly[c] = 0; }
  for (int s2 = 0; s2 < 3; s2++) {
    const uint8_t* r = mem + BR_PC_STAGE_REC + s2 * 5;
    lx[s2] = 16 * r[0] + r[2]; ly[s2] = 16 * r[1] + r[3];
  }
  for (int slot = 0; slot < 8; slot++) {
    const uint8_t* r = mem + BR_ENEMY_STAGE_REC + slot * 12;
    if (r[6] != 0) continue;
    lx[3 + slot] = 16 * r[0] + r[2]; ly[3 + slot] = 16 * r[1] + r[3];
  }
  return battlePcAimFacing(mem, lx[seat], ly[seat], lx, ly);
}
