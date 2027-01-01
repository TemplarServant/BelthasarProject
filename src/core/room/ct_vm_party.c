// ct_vm_party.c - the lead's and the followers' step inside the script's op B0.
#include <stdio.h>
#include <stdlib.h>
#include "field_ops.h"
#include "field_ram.h"
#include "ct_vm_mover.h"
#include "ct_vm_priv.h"   // Mem, its accessors, struct CtScene: shared by the ct_vm*.c files
#include "ct_vm_core_priv.h"

// (the live side of the move ops, whose body is vm_ops_move.c's CtVmMoverFamily: ct_vm_mover.c)

// ---- The lead's step ticket (C0/3040 arms it; a later `STZ $1A01,X` in the same pass drops it) ----
// The ROM moves the lead in C0/A810's integrate (AB06-AB3F), after the event pass. The host moves him before
// the tick, hands the step's origin here (CtSceneLeadStepFrom), and the integrate leg takes it back when no ticket
// stands (vmLeadStepAtA810). Statics, not CtScene members (a member breaks every --loadstate .state).
// call_wait_latch_preempt.md.
int g_leadTk = -1;                  // -1 = the lead's 3040 arm has not run this pass, 1 = armed, 0 = dropped
// The party trail in the runner's order (ctFolInline): the lead's push ran at the end of his visit this pass, and the
// followers whose A26B / A2CE ran at the end of their own (their velocity, for C0/A810's integrate after the pass).
int g_folPushed; uint8_t g_folInl[64];
// An op 0xDA ring reset (C0/347D) made in a visit after the lead's B0: in the ROM the lead's push (3040 -> 9E29) has run by
// then -- the lead is the queue's head (C0/5A31-5A3D) -- so the cursors take the pushed head. This port pushes after the
// runner (CtSceneUpdateFollowers), which re-applies the reset behind its push.
int g_daRingPend = 0;
// ...and the follower side of the same order: a follower's conga (C0/A26B / A2CE) runs inside its own B0 visit, so a
// follower below the DA's object reads the cursors and the ring as they stood BEFORE the reset. CtSceneUpdateFollowers
// puts the pre-reset bytes back for a follower below g_daObj and re-applies the reset behind it. party_follower_ring.md.
int g_daObj = -1;                   // the object whose op 0xDA reset the ring in this pass (-1: none)
uint8_t g_daPreAC, g_daPreAD;       // $01AC / $01AD before the reset
int g_daSaveIdx = -1; uint8_t g_daSave[3];   // the entry the reset zeroed ($7F0C00/0D00/0F00 at the head)
// The ring reset, op 0xDA's C0/347D-3496 and op 0xD9's C0/327D-3296 (vm_ops_party.c's ctVmPartyClear: both cursors := the head $AB,
// and the head's entry zeroed in the velX / pre-adjust-X / shape rows), is the shared body's; this is its bookkeeping, run
// just before it (CtVmPartyHooks.ringReset). The pass's first reset is recorded for the followers below `obj` (g_daObj);
// the head includes this frame's push when the lead's B0 came first (g_daRingPend). party_follower_ring.md.
static void ctRingNote(Mem* m, int obj) {
  unsigned hd = ram8(m, FV_RING_HEAD) & 0xFF;
  if (g_daObj < 0) {                                  // the first reset of the pass: what a follower below it saw
    g_daObj = obj; g_daPreAC = ram8(m, MR_FIELD_FOLLOW_RING_CURSOR); g_daPreAD = ram8(m, MR_FIELD_FOLLOW_RING_CURSOR + 1);
    g_daSaveIdx = (int)hd;
    g_daSave[0] = ram8(m, FV_RING_VEL_X + hd); g_daSave[1] = ram8(m, FV_RING_PREADJ_X + hd); g_daSave[2] = ram8(m, FV_RING_SHAPE + hd);
  }
  if (g_leadTk != -1 && !g_folPushed) g_daRingPend = 1;   // (a push already made: this reset took its head)
}
int g_leadDefer, g_leadDeferTick;
double g_leadDeferX, g_leadDeferY;   // a busy lead's step (below)
int g_leadFromOk, g_leadFromTick;
double g_leadFromX, g_leadFromY;
int gVmTick;                        // trace timestamps (and the step origin's frame)
// Every caller installs a function or program on the object (its IP moves). On the lead that also means his next visit
// runs it, not his op B0, so no 3040 arm: until his B0 arms again the locked-control step has no ticket (CtSceneLeadInstalled).
int g_leadInstalled, g_leadFromLocked;
void vmTicketStop(CtScene* sc, int o) {   // `STZ $1A80,X / STZ $1A01,X` on another object's op
  sc->hasTask[o] = 0; setRam8(sc->mem, FV_OBJ_LEG_ARMED + (uint32_t)o * 2, 0); vmTicketSet(sc->mem, o, 0);
  if (o == sc->playerObj && g_leadTk == 1) g_leadTk = 0;
  if (o == sc->playerObj) g_leadInstalled = 1;
}
int CtSceneLeadInstalled(const CtScene* sc) { (void)sc; return g_leadInstalled; }
// Ops 0xD9 / 0xDA run vm_ops_party.c's CtVmPartyWalkFamily on WRAM. This runner keeps the scheduler in C, so the party slots'
// priority ($1C00,X: the completion test C0/329A-32B6 reads it) is published before the body, and a slot's IP ($1180,X:
// C0/32E3 pushes it onto $7F0580,X) as its release starts (`claim`); after each release the hook mirrors the scheduler
// (the IP the body parked in $1180, the pushed return slot, priority 0, the cadence shadow, the ticket), and the walk
// programs' destination bytes ($7F3728 / 3748 / 3768 +0/+1/+3) go to the runner's private script copy.
typedef struct { CtScene* sc; int obj, op; } VmPartyCtx;
static void vmPartyRing(void* c) { VmPartyCtx* x = (VmPartyCtx*)c; ctRingNote(x->sc->mem, x->obj); }
static void vmPartyClaim(void* c, int xr) {
  VmPartyCtx* x = (VmPartyCtx*)c; CtScene* sc = x->sc; uint8_t* r = sc->mem->s;
  if ((xr & 1) || xr / 2 >= sc->nobj) return;
  CtSS* ps = &sc->st[xr / 2]; int a = ssPushAddr(ps);
  r[FV_OBJ_LEVEL + xr] = (uint8_t)ps->prio;
  if (a >= 0) { r[FV_OBJ_IP + xr] = (uint8_t)(a + sc->header); r[FV_OBJ_IP + 1 + xr] = (uint8_t)((a + sc->header) >> 8); }
}
static void vmPartyRelease(void* c, int x8) {
  VmPartyCtx* x = (VmPartyCtx*)c; CtScene* sc = x->sc; int o = x8 >> 1;
  if ((x8 & 1) || o >= sc->nobj) return;
  CtSS* fs = &sc->st[o];
  if (fs->addr >= 0) fs->ret[fs->prio] = ssPushAddr(fs);          // 32E8 STA $7F0580,X: the current IP
  fs->addr = (ram8(sc->mem, FV_OBJ_IP + (uint32_t)x8) | (ram8(sc->mem, FV_OBJ_IP + 1 + (uint32_t)x8) << 8)) - sc->header;   // 32F1
  fs->prio = 0;                                                     // 32F6 STA $1C00,X
  ctSetDc(sc, o, 0);                                                // 3301 STZ $1001,X
  fs->nm = 0;                                                       // (the call latch $7F0980 survives: 32C8 does not touch it)
  vmTicketStop(sc, o);                                              // 32FB STZ $1A80,X / 32FE STZ $1A01,X
  sc->vecMove[o] = 0;
  // 0xD9's walk is a new move: the conga's handover must not clear it again
  if (x->op == FOP_WALK_PARTY_TO_TILES) sc->folRoamPrev[o] = 0;
}
int vmPartyWalkOp(CtScene* sc, CtSS* s, const uint8_t* B, int addr, int obj) {
  Mem* m = sc->mem; uint8_t* r = m->s; int hdr = sc->header;
  for (int k = 0; k < 3; k++) {                                     // the slots $0197 / $0199 / $019B
    int v = r[FV_PARTY_LEAD + 2 * k];
    if (!(v & 0x81) && v / 2 < sc->nobj) r[FV_OBJ_LEVEL + v] = (uint8_t)sc->st[v / 2].prio;
  }
  VmPartyCtx cx = { sc, obj, B[addr] };
  CtVmPartyHooks hk = { vmPartyRing, vmPartyClaim, vmPartyRelease, &cx };
  CtHRet h; h.ip = addr + hdr; h.carry = 0; h.ok = 0;
  int ctl = r[FR_PLAYER_CONTROL];
  CtVmPartyWalkFamily(r, B - hdr, addr + hdr, &hk, &h);
  if (ctl && !r[FR_PLAYER_CONTROL]) sc->explore = 0;                           // 32C8 STZ $1F
  if (B[addr] == FOP_WALK_PARTY_TO_TILES)
    for (int k = 0; k < 3; k++)
      for (int q = 0; q < 4; q++) if (q != 2)
        sc->raw[SCRIPT_AT(FV_WALK_PROGRAM_TILE) + 0x20 * k + q] = r[FV_WALK_PROGRAM_TILE + 0x20 * k + q];
  s->addr = h.ip - hdr;
  return h.carry ? 0 : 1;
}
void CtSceneLeadStepFrom(CtScene* sc, double x, double y) {
  (void)sc; g_leadFromOk = 1; g_leadFromTick = gVmTick; g_leadFromX = x; g_leadFromY = y;   // this frame's, the tick to come
  g_leadFromLocked = 0;
  if (!g_leadHeld) { g_leadHeld = sc->playerObj + 1; g_leadHeldX = x; g_leadHeldY = y; }   // (the stepped place follows: CtSceneSetActorPosF)
}
// The same origin for the step C0/881E makes with $011F = 0 (the host's locked path, the conveyor's momentum): its B0 visit is
// read from the last pass (CtSceneActorAtB0, CtSceneLeadInstalled), and only a drop later in this pass takes it back.
void CtSceneLeadStepFromLocked(CtScene* sc, double x, double y) { CtSceneLeadStepFrom(sc, x, y); g_leadFromLocked = 1; }
// The busy lead's step: what moves the lead is his op B0 (C0/3040 `STA $1A01,X` / 9E29), wherever in the pass his visit
// reaches it. The host does not move a lead whose own function is running (the host's leadBusy); it hands the step's
// destination here.
// Likewise the host's C0/9E84 of a frame whose lead was not on his B0: the B0 visit he returns onto (C0/3002 -> 3040 ->
// 9E29 -> 9E84) selects his animation from the intent C0/881E published this frame. playthrough_leg_ledger.md (leg 107).
int g_leadAnimPend, g_leadAnimPendTick;
// Whether this tick's frame runs C0/00A7's leg (C0/881E among it): set by CtSceneTick before its event pass. The align
// loop of the $0117 bit-5 service (C0/1781 `JSR 885A / JSR 00BF`) runs the pass with no 881E, so op B0's lead visit
// there reads the intent the last 881E left in $1D2C/$1D2D. field_tile_copy_e5.md.
int g_vmBodyLeg = 1;
void CtSceneLeadAnimPend(CtScene* sc) { (void)sc; g_leadAnimPend = 1; g_leadAnimPendTick = gVmTick; }
// The host's C0/9E84 of a frame whose lead was on his B0 when it ran is that pass's one run of the arm. Every other
// visit runs it: C0/3040 -> 9E29 -> 9E84 has no gate but `$0138` / `$1100`. This holds only where a host runs the player
// layer (the host marks each frame it reads C0/881E's gate); without one (--vmdiff) the B0 runs 9E84 on the gate the VM
// reads itself. playthrough_leg_ledger.md (leg 54).
int g_leadAnimRanTick = -2, g_leadHostTick = -2, g_leadHostGateOff;
void CtSceneLeadAnimRan(CtScene* sc) { (void)sc; g_leadAnimRanTick = gVmTick; }
void CtSceneLeadHostLive(CtScene* sc, int gateOff) { (void)sc; g_leadHostTick = gVmTick; g_leadHostGateOff = gateOff; }
void CtSceneLeadDeferStep(CtScene* sc, double x, double y) {
  (void)sc; g_leadDefer = 1; g_leadDeferTick = gVmTick; g_leadDeferX = x; g_leadDeferY = y;
}
int g_leadTakenTick = -1;           // the tick that took the lead's step back
int CtSceneLeadStepDropped(const CtScene* sc) { (void)sc; return g_leadTakenTick == gVmTick; }
// C0/A810 for the lead's host step, at the integrate leg. unarmed (-1): his op B0 did not run this pass, so $1A01 is 0
// and AB06's BEQ skips him; taken back before the party trail (no 9E29, no ring push). dropped (0): an invoke after his
// B0 zeroed $1A01 (vmTicketStop); taken back after the trail (9E29 pushed). call_wait_latch_preempt.md.
void vmLeadStepAtA810(CtScene* sc, int dropped) {
  if (sc->playerObj < 0 || sc->playerObj >= sc->nobj) return;
  if (g_leadHeld) { const int o = g_leadHeld - 1; g_leadHeld = 0; CtSceneSetActorPosF(sc, o, g_leadHeldX, g_leadHeldY); }   // C0/A810 integrates
  if (g_leadTk != (dropped ? 0 : -1) || !g_leadFromOk || g_leadFromTick != gVmTick - 1) return;
  if (!dropped && g_leadFromLocked) return;        // the locked-control step: only an invoke's drop takes it back (below)
  CtSceneSetActorPosF(sc, sc->playerObj, g_leadFromX, g_leadFromY); g_leadTakenTick = gVmTick; g_leadFromOk = 0;
}
void vmPcCtlLead(void* c, int idx) {
  VmPcCtlCtx* x = (VmPcCtlCtx*)c; CtScene* sc = x->sc; int obj = x->obj; (void)idx;
    int leadDefer = obj == sc->playerObj && g_leadDefer && g_leadDeferTick == gVmTick - 1;
    int leadPend = !leadDefer && obj == sc->playerObj && g_leadAnimPend && g_leadAnimPendTick == gVmTick - 1;
    if (gRomImg && gRomImgLen >= 0x10000
        && !(obj == sc->playerObj && g_leadAnimRanTick == gVmTick - 1)
        && (g_leadHostTick == gVmTick - 1 || leadDefer || leadPend || ram8(sc->mem, FR_DECISION_STATE) != 0 || ram8(sc->mem, FR_PLAYER_CONTROL) == 0)) {
      if (!leadDefer && !leadPend && g_vmBodyLeg             // C0/882F / 8831 STZ $2C / $2D, on a frame that ran 881E with its gate shut
          && (g_leadHostTick == gVmTick - 1 ? g_leadHostGateOff : (ram8(sc->mem, FR_DECISION_STATE) != 0 || ram8(sc->mem, FR_PLAYER_CONTROL) == 0))) {
        setRam8(sc->mem, FV_LEAD_PREADJ_X, 0); setRam8(sc->mem, FV_LEAD_PREADJ_X + 1, 0);
      }
      uint32_t X = (uint32_t)obj * 2;
      uint8_t was = sc->mem->s[FV_OBJ_ANIM_MODE + X], wasF = sc->mem->s[FV_OBJ_ANIM_PHASE + X];
      CtPlayerAnimSelect(sc->mem->s, gRomImg, (int)gRomImgLen, (int)X);     // C0/3047 JSR C0/9E29 -> JSR C0/9E84
      if (sc->mem->s[FV_OBJ_ANIM_MODE + X] != was || sc->mem->s[FV_OBJ_ANIM_PHASE + X] != wasF) {   // the C mirrors follow the bytes
        ctAnimSyncActor(&sc->actors[obj], sc->mem->s, (int)X); sc->actors[obj].animGen++;
      }
      if (leadDefer || leadPend) sc->actors[obj].facing = sc->mem->s[FV_OBJ_FACING + X] & 3;  // 9E84's $1600 store
    }
    if (leadPend) g_leadAnimPend = 0;
    if (leadDefer) {                                         // the step, as the host would have taken it (CtSceneLeadStepFrom)
      g_leadDefer = 0;
      g_leadFromOk = 1; g_leadFromTick = gVmTick - 1; g_leadFromX = vmPosX(sc, obj); g_leadFromY = vmPosY(sc, obj);
      g_leadHeld = obj + 1; CtSceneSetActorPosF(sc, obj, g_leadDeferX, g_leadDeferY);
    }
    if (obj == sc->playerObj)
      g_leadTk = 1, g_leadInstalled = 0;                     // 3040 LDA #01 / STA $1A01,X: the lead's step armed
    if (sc->touchHit >= 0 && sc->touchHit < sc->nobj) {     // 304C-3054, the lead's arm only
      // The latch is not consumed: `$01EB` keeps the scan's verdict until C0/881E's head writes 80 again, and that head
      // does not run while the camera aligns for a tile copy (`$0138` != 0, C0/1781's loop calls C0/885A), so the last free
      // frame's hit stands for C0/3054. The host writes the latch whenever its C0/881E runs (CtSceneSetTouchHit).
      // playthrough_leg_ledger.md (leg 55).
      CtSceneTouch(sc, sc->touchHit);
    }
}
// A follower's arm ($1100,X = 1 / 2: C0/A26B / A2CE) ran in the body: the C copies follow the bytes it wrote -- the
// visiting object's animation and facing (9ED1 / 9F20 / 9F6F), and the member's velocity ($1900 / $1980 at $99 / $9B),
// which C0/A810's integrate after the pass applies (CtSceneUpdateFollowers, g_folInl).
void vmPcCtlFollower(void* c, int idx, int member, int adv, int gap) {
  VmPcCtlCtx* x = (VmPcCtlCtx*)c; CtScene* sc = x->sc; uint8_t* w = sc->mem->s; int obj = x->obj;
  int slot = w[member == 1 ? FV_PARTY_MEMBER2 : FV_PARTY_MEMBER3], yo = slot / 2;
  ctAnimSyncActor(&sc->actors[obj], w, idx); sc->actors[obj].facing = w[FV_OBJ_FACING + idx] & 3;
  if (!(slot & 1) && yo < sc->nobj && yo < 64) {
    if (yo != obj) { ctAnimSyncActor(&sc->actors[yo], w, slot); sc->actors[yo].facing = w[FV_OBJ_FACING + slot] & 3; }
    g_folInl[yo] = 1;
  }
  if (getenv("CT_FOLDBG")) {
    int cur = w[FV_RING_HEAD + member];
    fprintf(stderr, "[fol] f%d obj%d m%d cur=%02X head=%02X gap=%02X adv=%d v=(%02X,%02X) pre=(%02X,%02X) shape=%02X 1600=%02X 1680=%02X 1681=%02X 1601=%02X 0138=%02X\n",
            gVmTick, obj, member, cur, w[FV_RING_HEAD], gap, adv, w[FV_OBJ_VEL_X + slot], w[FV_OBJ_VEL_Y + slot],
            r8(sc->mem, (int)WRAM_AT(FV_RING_PREADJ_X) + cur), r8(sc->mem, (int)WRAM_AT(FV_RING_PREADJ_Y) + cur), r8(sc->mem, (int)WRAM_AT(FV_RING_SHAPE) + cur),
            w[FV_OBJ_FACING + idx], w[FV_OBJ_ANIM_MODE + idx], w[FV_OBJ_ANIM_PHASE + idx], w[FV_OBJ_ANIM_TIMER + idx], w[FV_CAMERA_ALIGN_BUSY]);
  }
}
