// ct_vm_follow.c -- the party followers' velocity ring, out of ct_vm.c (D8).
#include <stdio.h>
#include "romview.h"     // the ROM's small tables from ct_assets.dat (CT_ASSET_TABLE)
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <stddef.h>   // offsetof: the CtWram layout assert
#include <stdlib.h>
#include <math.h>
#include "move.h"
#include "seq_xlat.h"      // CtXlatWipeCall: the window wipe C3/01E4 translated
#include "ct_vm.h"
#include "field_vm.h"
#include "menu_ram.h"
#include "ct_vm_window.h"
#include "ct_vm_priv.h"   // Mem, its accessors, struct CtScene: shared by the ct_vm*.c files
#include "hdma_table.h"     // FD/C2C1, the field's HDMA table builder (CtHdmaTableBuild)
#include "rom_verify.h"
#include "objslot.h"       // FD/E39C, the palette-effect records op 0x88 arms (the battle's body)
#include "lz.h"
#include "field_cost.h"     // ct_vm_op_cycles: the load's object pass, op by op
#include "tables/ct_regroup.h"          // baked ROM battle-RETURN regroup script templates (tools/_gen_regroup.py)
#include "wipe.h"                     // CtWipeRoutine: the window wipe C3/01E4 and its seed C3/02DD, native
#define CTPI 3.14159265358979323846
#include "ct_vm_priv.h"
#include "ct_vm_follow.h"

// ---- Party followers: the ROM's velocity ring (disasm/notes/party_follower_ring.md sec. 2, 8) ----
// C0/9E3F pushes the lead's velocity once per frame he moves (head $01AB); C0/A26B / C0/A2CE (members 2 / 3, cursors
// $AC / $AD) advance on the gap and copy an entry's velocity; the facing arm is C0/9ED1 / 9F20 / 9F6F. Open question
// (sec. 6): the push's `leadStepped` term stands in for part of what makes $1D32|$1D33 nonzero under a script.
void CtSceneHostLeadB0(CtScene* sc, int ran) { (void)sc; g_leadTk = ran ? 1 : -1; }
void CtSceneUpdateFollowers(CtScene* sc) {
  int lead = sc->playerObj;
  if (lead < 0 || lead >= sc->nobj || !sc->actors[lead].hasPos) return;
  uint8_t* w = sc->mem->s;
  // A follower carried in from another scene (op 0x5C on a transition) has its sprite and move mode 1/2 but
  // no position yet: it spawns on the lead, then spreads as the lead walks.
  for (int o = 0; o < sc->nobj; o++)
    if ((vmMode(sc, o) == 1 || vmMode(sc, o) == 2) && o != lead && !sc->actors[o].dead && !sc->actors[o].hasPos) {
      vmPosSetX(sc, o, vmPosX(sc, lead)); vmPosSetY(sc, o, vmPosY(sc, lead));
      sc->actors[o].x = (int)vmPosX(sc, o); sc->actors[o].y = (int)vmPosY(sc, o); sc->actors[o].hasPos = 1;
      sc->folRoamPrev[o] = 1;
    }
  // The gate is the follower's own script op: C0/A26B and C0/A2CE are called only from C0/3002 = op 0xB0 (and op
  // 0xAF through C0/2FFD), which does nothing while $0138 != 0. A PC's fn0 is `5C 00 B0`, so it sits on the B0. Not
  // modelled: a visit the runner's raster budget skipped (C0/5A5D). party_follower_ring.md.
  #define CT_FOL_ON_B0(o) (sc->st[o].addr >= 0 && sc->st[o].addr < sc->blen && (sc->body[sc->st[o].addr] == 0xB0                            || (sc->atB0[o] && sc->st[o].addr >= 1 && sc->body[sc->st[o].addr - 1] == 0xAF)))
  int haveAny = 0;
  for (int o = 0; o < sc->nobj; o++)
    if ((vmMode(sc, o) == 1 || vmMode(sc, o) == 2) && o != lead && sc->actors[o].hasPos && !sc->actors[o].dead)
      { haveAny = 1; break; }
  if (!haveAny) return;                                 // solo party: the ring simply is not consulted

  // ---- C0/9E3F, the push. $1D32/$1D33 are the lead's post-collision velocity, published by field.c from
  // CtPlayerControl (the C0/881E port).
  int leadMoving = (w[FV_LEAD_VEL_X] | w[FV_LEAD_VEL_X + 1]) != 0;        // A275 LDA $1D32 / ORA $1D33 / BEQ: the threshold's
                                                        // test only
  // The push's gate: C0/3040 (the lead's op B0) -> C0/9E29, which pushes when $1D32 or $1D33 is nonzero (9E2C /
  // 9E31), i.e. on the velocity at the lead's B0 visit, not on whether he moved this frame. The lead's B0 this pass =
  // g_leadTk. party_follower_ring.md.
  int lp0 = (int)(vmPosX(sc, lead) * 16.0), lp1 = (int)(vmPosY(sc, lead) * 16.0);
  sc->folLeadP[0] = lp0; sc->folLeadP[1] = lp1; sc->folLeadSeen = 1;
  // (`(int)WRAM_AT(name) + h`: an int index is added as an int, as in ct_vm.c, or gcc orders the code anew.)
  if (leadMoving && g_leadTk != -1 && !g_folPushed) {   // (not already made at the end of his visit: ctFolInline)
    int h = (w[FV_RING_HEAD] + 1) & 0x7F;                     // 9E42 INC A / AND #7F
    w[FV_RING_HEAD] = (uint8_t)h;
    w8(sc->mem, (int)WRAM_AT(FV_RING_VEL_X) + h, w[FV_LEAD_VEL_X]);  w8(sc->mem, (int)WRAM_AT(FV_RING_VEL_Y) + h, w[FV_LEAD_VEL_X + 1]);
    w8(sc->mem, (int)WRAM_AT(FV_RING_PREADJ_X) + h, w[FV_LEAD_PREADJ_X]);  w8(sc->mem, (int)WRAM_AT(FV_RING_PREADJ_Y) + h, w[FV_LEAD_PREADJ_X + 1]);
    w8(sc->mem, (int)WRAM_AT(FV_RING_PRIO) + h, w[FV_OBJ_PRIO + lead * 2]);
    w8(sc->mem, (int)WRAM_AT(FV_RING_PRIO2) + h, w[FV_OBJ_PRIO + 1 + lead * 2]);
    w8(sc->mem, (int)WRAM_AT(FV_RING_SHAPE) + h, w[FV_LEAD_SHAPE]);
    w[FV_OBJ_VEL_X + lead * 2] = w[FV_LEAD_VEL_X]; w[FV_OBJ_VEL_Y + lead * 2] = w[FV_LEAD_VEL_X + 1];   // 9E53/9E5D: the lead too
  }
  if (g_daRingPend) {                                   // an op 0xDA reset this pass, after the lead's visit (g_daRingPend)
    unsigned hd = w[FV_RING_HEAD] & 0x7F;                     // 347D LDA $AB / STA $AC / STA $AD, on the head the push left
    if (g_daObj >= 0) {                                 // the entry this reset zeroes, as the push left it (g_daObj)
      if (g_daSaveIdx >= 0 && g_daSaveIdx != (int)hd) {  // the runner's reset zeroed another entry: put it back first
        w8(sc->mem, (int)WRAM_AT(FV_RING_VEL_X) + g_daSaveIdx, g_daSave[0]); w8(sc->mem, (int)WRAM_AT(FV_RING_PREADJ_X) + g_daSaveIdx, g_daSave[1]);
        w8(sc->mem, (int)WRAM_AT(FV_RING_SHAPE) + g_daSaveIdx, g_daSave[2]);
      }
      g_daSaveIdx = (int)hd;
      g_daSave[0] = ram8(sc->mem, FV_RING_VEL_X + hd); g_daSave[1] = ram8(sc->mem, FV_RING_PREADJ_X + hd); g_daSave[2] = ram8(sc->mem, FV_RING_SHAPE + hd);
    }
    w[MR_FIELD_FOLLOW_RING_CURSOR] = (uint8_t)hd; w[MR_FIELD_FOLLOW_RING_CURSOR + 1] = (uint8_t)hd;
    setRam8(sc->mem, FV_RING_VEL_X + hd, 0); setRam8(sc->mem, FV_RING_PREADJ_X + hd, 0); setRam8(sc->mem, FV_RING_SHAPE + hd, 0);   // 3486-3496
    g_daRingPend = 0;
  }

  // ---- C0/A26B / C0/A2CE, the two followers, in the pass's order (not the chain's). They run inside each
  // follower's own B0 visit and the runner visits by index, so when member 3 is the lower object it measures its
  // gap against $01AC as it stood before member 2's advance of this frame.
  int folObj[3] = { -1, -1, -1 };
  for (int m = 1; m <= 2; m++)
    for (int k = 0; k < sc->nobj; k++)
      if (k != lead && vmMode(sc, k) == m && sc->actors[k].hasPos && !sc->actors[k].dead) { folObj[m] = k; break; }
  int folOrder[2] = { 1, 2 };
  if (folObj[1] >= 0 && folObj[2] >= 0 && folObj[2] < folObj[1]) { folOrder[0] = 2; folOrder[1] = 1; }
  // An op 0xDA in this pass (g_daObj): its reset as it stands now (the cursors, the zeroed entry), to undo for a follower
  // the runner visits before the DA's object and to re-apply behind it.
  int daHd = (g_daObj >= 0) ? w[MR_FIELD_FOLLOW_RING_CURSOR] : -1, daOn = (g_daObj >= 0);
  #define CT_DA_UNDO() do { w[MR_FIELD_FOLLOW_RING_CURSOR] = g_daPreAC; w[MR_FIELD_FOLLOW_RING_CURSOR + 1] = g_daPreAD; if (g_daSaveIdx >= 0) { \
      w8(sc->mem, (int)WRAM_AT(FV_RING_VEL_X) + g_daSaveIdx, g_daSave[0]); w8(sc->mem, (int)WRAM_AT(FV_RING_PREADJ_X) + g_daSaveIdx, g_daSave[1]); \
      w8(sc->mem, (int)WRAM_AT(FV_RING_SHAPE) + g_daSaveIdx, g_daSave[2]); } daOn = 0; } while (0)
  #define CT_DA_REDO() do { w[MR_FIELD_FOLLOW_RING_CURSOR] = (uint8_t)daHd; w[MR_FIELD_FOLLOW_RING_CURSOR + 1] = (uint8_t)daHd; if (g_daSaveIdx >= 0) { \
      w8(sc->mem, (int)WRAM_AT(FV_RING_VEL_X) + g_daSaveIdx, 0); w8(sc->mem, (int)WRAM_AT(FV_RING_PREADJ_X) + g_daSaveIdx, 0); \
      w8(sc->mem, (int)WRAM_AT(FV_RING_SHAPE) + g_daSaveIdx, 0); } daOn = 1; } while (0)
  for (int oi = 0; oi < 2; oi++) {
    int member = folOrder[oi];
    int o = folObj[member];
    if (o < 0) continue;
    if (g_folInl[o]) {                                  // A26B / A2CE ran in its own op 0xB0 (CtVmPlayerCtlFamily): C0/AAFD only
      sc->folRoamPrev[o] = 1;
      if (g_ranB0[o] && !CT_FOL_ON_B0(o)) { sc->folMoving[o] = 0; continue; }   // called off later in the pass
      int ivx = (int8_t)w[FV_OBJ_VEL_X + o * 2], ivy = (int8_t)w[FV_OBJ_VEL_Y + o * 2];
      vmPosSetX(sc, o, vmPosX(sc, o) + ivx / 16.0); vmPosSetY(sc, o, vmPosY(sc, o) + ivy / 16.0);
      sc->actors[o].x = (int)vmPosX(sc, o); sc->actors[o].y = (int)vmPosY(sc, o);
      sc->folMoving[o] = (ivx || ivy);
      sc->hasTask[o] = sc->folMoving[o];
      continue;
    }
    if (daHd >= 0) {                                    // the runner's order: below the DA's object -> before the reset
      if (o < g_daObj && daOn) CT_DA_UNDO();
      else if (o >= g_daObj && !daOn) CT_DA_REDO();
    }
    // C0/3002 runs when the op is dispatched: a follower that landed on its B0 with the budget spent (C0/5AB6) gets no
    // conga that frame (landedB0); one that ran it keeps the conga even if called off later in the pass, only the
    // step is gone (C0/6031-6034). field_touch_preempt.md.
    int ranThenCalled = g_ranB0[o] && !CT_FOL_ON_B0(o);
    int roaming = ((CT_FOL_ON_B0(o) && !g_landedB0[o]) || ranThenCalled) && w[FV_CAMERA_ALIGN_BUSY] == 0;   // C0/3002 ran, $0138 let it through
    // ...but not a ticket the new function has already issued (the preempt arm C0/6031+6034 cleared $1A80/$1A01
    // before its visit): a live ticket here is the new function's. field_touch_preempt.md.
    if (sc->folRoamPrev[o] && !roaming && !w[FV_OBJ_STEP_TICKET + o * 2]) {   // script/cutscene takes over: release the walk cycle
      sc->hasTask[o] = 0;                               // 3526 STZ $1A80,X / 3529 STZ $1A01,X (already 0 here)
      if (sc->actors[o].animMode == 1) { sc->actors[o].animMode = 0; sc->actors[o].animIndex = 0; sc->actors[o].animGen++; }
    }
    sc->folRoamPrev[o] = roaming;
    if (!roaming) continue;                             // 3004 TYX / CLC / RTS, or the ip is not on 3002 at all
    // C0/A26B / A2CE and their arm C0/9ED1 / 9F20 / 9F6F: move.c's CtVmFollowerStep, the body op 0xB0 runs (and --sweepops
    // grades). Here for a host that runs the trail without the follower's visit (--followtest).
    int adv = 0, gap = 0;
    int c = CtVmFollowerStep(w, gRomImg, (int)gRomImgLen, member, o * 2, &adv, &gap);
    int advanced = adv;
    int fslot = w[member == 1 ? FV_PARTY_MEMBER2 : FV_PARTY_MEMBER3];
    int vx = (int8_t)w[FV_OBJ_VEL_X + fslot], vy = (int8_t)w[FV_OBJ_VEL_Y + fslot];
    ctAnimSyncActor(&sc->actors[o], w, o * 2);          // the C mirrors follow the bytes the arm wrote
    sc->actors[o].facing = w[FV_OBJ_FACING + o * 2] & 3;
    // C0/AAFD, the ordinary mover integrate: `$1800,X += sign-extend($1900,X)` in 12.4; adding sixteenths to the
    // double keeps the subpixel fraction.
    if (ranThenCalled) { sc->folMoving[o] = 0; continue; }   // the call's STZ $1A01: nothing for A810 (above)
    vmPosSetX(sc, o, vmPosX(sc, o) + vx / 16.0); vmPosSetY(sc, o, vmPosY(sc, o) + vy / 16.0);
    sc->actors[o].x = (int)vmPosX(sc, o); sc->actors[o].y = (int)vmPosY(sc, o);
    sc->folMoving[o] = (vx || vy);
    sc->hasTask[o] = sc->folMoving[o];                  // drive the walk cycle
    if (getenv("CT_FOLDBG"))
      fprintf(stderr, "[fol] f%d obj%d m%d cur=%02X head=%02X gap=%02X adv=%d v=(%02X,%02X) pre=(%02X,%02X) shape=%02X 1600=%02X 1680=%02X 1681=%02X 1601=%02X 0138=%02X\n",
              gVmTick, o, member, c, w[FV_RING_HEAD], gap, advanced, vx & 0xFF, vy & 0xFF,
              r8(sc->mem, (int)WRAM_AT(FV_RING_PREADJ_X) + c), r8(sc->mem, (int)WRAM_AT(FV_RING_PREADJ_Y) + c), r8(sc->mem, (int)WRAM_AT(FV_RING_SHAPE) + c),
              w[FV_OBJ_FACING + o * 2], w[FV_OBJ_ANIM_MODE + o * 2], w[FV_OBJ_ANIM_PHASE + o * 2], w[FV_OBJ_ANIM_TIMER + o * 2], w[FV_CAMERA_ALIGN_BUSY]);
  }
  if (daHd >= 0 && !daOn) CT_DA_REDO();                 // the DA's visit came after every follower's: its reset stands
  #undef CT_DA_UNDO
  #undef CT_DA_REDO
  if (getenv("CT_RINGDBG")) fprintf(stderr, "[ring] f%d lead=(%.4f,%.4f) 1D32=%02X%02X head=%02X cur=%02X/%02X f1=(%.4f,%.4f) fac=%02X,%02X\n",
      gVmTick, vmPosX(sc, lead), vmPosY(sc, lead), w[FV_LEAD_VEL_X], w[FV_LEAD_VEL_X + 1], w[FV_RING_HEAD], w[MR_FIELD_FOLLOW_RING_CURSOR], w[MR_FIELD_FOLLOW_RING_CURSOR + 1],
      sc->nobj>3?vmPosX(sc, 3):0.0, sc->nobj>3?vmPosY(sc, 3):0.0, w[FV_OBJ_FACING + 6], w[FV_OBJ_FACING + 8]);
}
// The party trail in the runner's order (C0/3002, op B0): the push at the end of the lead's visit, a follower's
// conga (A26B / A2CE and its arm C0/9ED1 / 9F20 / 9F6F, whose idle chain rolls $01F8 at A231) at the end of its own;
// C0/A810's integrate stays after the pass. party_follower_ring.md.
void ctFolInline(CtScene* sc, int n) {
  int lead = sc->playerObj;
  if (lead < 0 || lead >= sc->nobj || !sc->actors[lead].hasPos || n < 0 || n >= 64) return;
  uint8_t* w = sc->mem->s;
  int leadMoving = (w[FV_LEAD_VEL_X] | w[FV_LEAD_VEL_X + 1]) != 0;
  if (n == lead) {
    if (g_folPushed || g_leadTk == -1) return;
    int any = 0;
    for (int o = 0; o < sc->nobj; o++)
      if ((vmMode(sc, o) == 1 || vmMode(sc, o) == 2) && o != lead && sc->actors[o].hasPos && !sc->actors[o].dead) { any = 1; break; }
    if (!any) return;                                   // solo party: the trail's pass decides (it pushes nothing)
    if (leadMoving) {
      int h = (w[FV_RING_HEAD] + 1) & 0x7F;                   // 9E42 INC A / AND #7F
      w[FV_RING_HEAD] = (uint8_t)h;
      w8(sc->mem, (int)WRAM_AT(FV_RING_VEL_X) + h, w[FV_LEAD_VEL_X]);  w8(sc->mem, (int)WRAM_AT(FV_RING_VEL_Y) + h, w[FV_LEAD_VEL_X + 1]);
      w8(sc->mem, (int)WRAM_AT(FV_RING_PREADJ_X) + h, w[FV_LEAD_PREADJ_X]);  w8(sc->mem, (int)WRAM_AT(FV_RING_PREADJ_Y) + h, w[FV_LEAD_PREADJ_X + 1]);
      w8(sc->mem, (int)WRAM_AT(FV_RING_PRIO) + h, w[FV_OBJ_PRIO + lead * 2]);
      w8(sc->mem, (int)WRAM_AT(FV_RING_PRIO2) + h, w[FV_OBJ_PRIO + 1 + lead * 2]);
      w8(sc->mem, (int)WRAM_AT(FV_RING_SHAPE) + h, w[FV_LEAD_SHAPE]);
      w[FV_OBJ_VEL_X + lead * 2] = w[FV_LEAD_VEL_X]; w[FV_OBJ_VEL_Y + lead * 2] = w[FV_LEAD_VEL_X + 1];   // 9E53/9E5D: the lead too
    }
    g_folPushed = 1;
    return;
  }
  // A follower's half (C0/A26B / A2CE) runs inside its own op 0xB0, in CtVmPlayerCtlFamily (ct_vm.c vmPcCtlFollower).
}
// --vmdiff's stand-in for the joypad routine (C2/8500), button pair only: $00F2 = held, $00F0 = newly pressed
// (A=0x80 X=0x40 L=0x20 R=0x10 B=0x08 Y=0x04 Sel=0x02 St=0x01). The d-pad pair $00F1/$00F3 is not written.
// frame_wiring.md.
