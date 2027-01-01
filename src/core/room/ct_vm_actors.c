// ct_vm_actors.c - the room's objects as the rest of the game sees them: asked about, placed, activated, touched.
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "field_ops.h"
#include "battle_ram.h"
#include "player.h"      // CT_PAD_*: the decoded pad word's bits
#include "field_ram.h"
#include "ct_vm_mover.h"
#include "ct_vm_priv.h"   // Mem, its accessors, struct CtScene: shared by the ct_vm*.c files
#include "field_cost.h"     // ct_vm_op_cycles: the load's object pass, op by op
#include "ct_vm_core_priv.h"

int CtSceneActorCount(const CtScene* sc) { return sc->nobj; }
int CtSceneActorInRoom(const CtScene* sc, int obj) {
  const CtVmActor* a = &sc->actors[obj];
  if (vmPosX(sc, obj) < 0 && vmPosY(sc, obj) < 0) return 0;   // (parked: the scripts' `8B FF FF` puts an object off the map)
  return a->defined && !a->dead && a->hasPos;
}
void CtSceneActor(const CtScene* sc, int obj, int* placed, int* sprite, int* x, int* y, int* facing) {
  const CtVmActor* a = &sc->actors[obj];
  // The render predicate is $0F00, not `draw`. C0/B0FC's `JSR C0/B127 / BCC ->B11A` decides whether an object
  // is linked into the draw list, and C0/B127 wants both $1A81 shown/not removed and the camera window;
  // $0F00,X is C0/A810's latch of that pair (also used by the solid test, C0/5BC3, and CtSceneActorTouchable).
  // `draw` keeps the $1A81 sense for CtSceneActorHidden ("did a script hide it").
  *placed = a->defined && !a->dead && a->hasPos
            && ram8((Mem*)sc->mem, FV_OBJ_ACTIVE + (uint32_t)obj * 2) != 0;
  // The ROM's gate has no palette-op term: C0/A88D, C0/B127 and the OAM drain C0/CAD9 test only $1100,X bit 7,
  // $1A81,X in 1..7F and the camera window. A colour-gated swirl is hidden by the PPU window (the host's iris
  // clip, keyed on CtSceneActorColorGated).
  *sprite = a->sprite; *x = a->hasPos ? (int)vmPosX(sc, obj) : 0; *y = a->hasPos ? (int)vmPosY(sc, obj) : 0; *facing = a->facing;
  if (g_leadHeld == obj + 1) { *x = (int)g_leadHeldX; *y = (int)g_leadHeldY; }   // (where the host has him)
}
// Op 0x88 palette rotation for actor `obj`. Returns 1 and fills the rotation (start colour index, span,
// current phase) if active; a colour-gated object with no rotation of its own inherits the scene's active one.
int CtSceneActorPalRot(const CtScene* sc, int obj, int* start, int* span, int* phase) {
  if (obj < 0 || obj >= sc->nobj) return 0;
  int e = obj;
  if (!sc->palRot[obj].active && sc->actors[obj].colorGated)
    for (int j = 0; j < sc->nobj; j++)
      if (sc->actors[j].colorGated && sc->palRot[j].active) { e = j; break; }
  if (!sc->palRot[e].active) return 0;
  *start = sc->palRot[e].start; *span = sc->palRot[e].span; *phase = sc->palRot[e].phase;
  return 1;
}
// Op 0x88 blob palette overwrite for actor `obj`. Returns the colour count (0 = none) and fills start and
// the BGR555 colours; a colour-gated object shares the emitter's blob.
int CtSceneActorPalBlob(const CtScene* sc, int obj, int* start, uint16_t* bgr) {
  if (obj < 0 || obj >= sc->nobj) return 0;
  int e = obj;
  if (sc->palBlob[obj].n == 0 && sc->actors[obj].colorGated)
    for (int j = 0; j < sc->nobj; j++)
      if (sc->actors[j].colorGated && sc->palBlob[j].n) { e = j; break; }
  if (sc->palBlob[e].n == 0) return 0;
  *start = sc->palBlob[e].start;
  for (int i = 0; i < sc->palBlob[e].n; i++) bgr[i] = sc->palBlob[e].bgr[i];
  return sc->palBlob[e].n;
}
int CtSceneActorColorGated(const CtScene* sc, int obj) {   // 1 = an op 0x88 colour-gated sprite
  return (obj >= 0 && obj < sc->nobj) ? sc->actors[obj].colorGated : 0;
}
// Write an actor's live position. The host calls this every free-control frame for the lead so the VM
// object tracks the input-driven player and a later script that drives it starts from there.
void CtSceneSetActorPos(CtScene* sc, int obj, int x, int y) {
  if (obj < 0 || obj >= sc->nobj) return;
  vmPosSetX(sc, obj, x); vmPosSetY(sc, obj, y);
  sc->actors[obj].x = x; sc->actors[obj].y = y; sc->actors[obj].hasPos = 1;
}
// Subpixel variant (battle_ai_interp.md sec. 12): the per-frame lead sync must not floor. The ROM has one
// position storage ($1800/$1880, 1/16 px), and the player mover's fraction carries into any scripted walk
// that takes over (e.g. the D9 staging walk's step count).
void CtSceneSetActorPosF(CtScene* sc, int obj, double x, double y) {
  if (obj < 0 || obj >= sc->nobj) return;
  if (g_leadHeld == obj + 1) { g_leadHeldX = x; g_leadHeldY = y; }
  else { vmPosSetX(sc, obj, x); vmPosSetY(sc, obj, y); }
  sc->actors[obj].x = (int)x; sc->actors[obj].y = (int)y; sc->actors[obj].hasPos = 1;
}
// Right after CtSceneCreate: did the lead's own fn0 write $1800/$1880 after its arrival arm (pcLeadInitArm)?
int CtSceneLeadScriptPlaced(const CtScene* sc, int obj, double* x, double* y) {
  if (!sc || obj < 0 || obj >= sc->nobj || !sc->actors[obj].hasPos) return 0;
  if (x) *x = vmPosX(sc, obj);
  if (y) *y = vmPosY(sc, obj);
  return 1;
}

void CtSceneDebugMakeFollower(CtScene* sc, int obj, int member, int charId) {
  if (!sc || obj < 0 || obj >= sc->nobj || member < 1 || member > 2) return;
  w8(sc->mem, (int)WRAM_AT(BR_PARTY_CHAR_ID) + member, charId & 0xFF);   // register in the active party (op 0xD3 effect)
  setRam8(sc->mem, FV_OBJ_STATE + (uint32_t)obj * 2, member);   // move-mode 1/2 = follower (op 0x5C effect)
  sc->st[obj].addr = -1;                                // idle script -> CT_FOL_ROAMS true (the follow runs)
  sc->hasTask[obj] = 0; vmTicketSet(sc->mem, obj, 0); sc->vecMove[obj] = 0;   // drop any pending scripted move
  sc->actors[obj].draw = 0; sc->actors[obj].defined = 1;   // solid is kept as is, like op 0x5C: the lead's
                                                       // collision excludes followers
  int lead = sc->playerObj;                             // place it on the lead (the join start) if unplaced
  if (!sc->actors[obj].hasPos && lead >= 0 && lead < sc->nobj && sc->actors[lead].hasPos)
    CtSceneSetActorPos(sc, obj, (int)vmPosX(sc, lead), (int)vmPosY(sc, lead));
  sc->actors[obj].hasPos = 1;
}

// CT_FOL_DELAY / CT_FOL_CLAMP are unused: the follower model below is the ROM's velocity ring.
#define CT_FOL_DELAY 23
#define CT_FOL_CLAMP 15
// (the party followers' velocity ring: ct_vm_follow.c)

void CtSceneSetButtons(CtScene* sc, uint16_t heldF2) {
  if (!sc) return;
  uint8_t held = (uint8_t)(heldF2 & 0xFF);
  setRam8(sc->mem, MR_PAD_NEW, (uint8_t)(held & ~sc->btnPrev));   // NEWLY pressed
  setRam8(sc->mem, MR_PAD_HELD, held);                     // HELD
  sc->btnPrev = held;
  sc->btnHeld = heldF2;
}
// $01EB, the touch hit latch (see the struct field and op 0xB0). `obj` = the object the player's proximity
// scan overlapped this frame, or -1 for the ROM's 0x80 "nothing". Call once per frame before CtSceneTick, as
// C0/881E runs ahead of the event VM in the main loop.
void CtSceneSetTouchHit(CtScene* sc, int obj) { if (sc) sc->touchHit = obj; }
// C0/597D, the PC-object respawn of the post-menu reconcile C0/1A03: re-run one object's fn0 and reset its script
// state, so its PC loader re-reads the party. The caller owns the positions. menu2_shell_exit.md.
void CtSceneReinitObj(CtScene* sc, int obj) {
  if (!sc || obj < 0 || obj >= sc->nobj || !sc->raw) return;
  int count = sc->nobj;
  int slot0 = (sc->raw[1 + obj * 32] | (sc->raw[1 + obj * 32 + 1] << 8)) - sc->header;
  int stopAddr = -1, stopOp = -1;
  if (slot0 >= 0 && slot0 < sc->blen) {
    int br2[2] = { sc->bright, sc->brightTarget };
    runFunc(sc->body, sc->blen, sc->header, obj, count, slot0, sc->mem, sc->actors, &sc->explore, br2, &stopAddr, &stopOp, sc);
    sc->bright = br2[0]; sc->brightTarget = br2[1];
  }
  CtSS* s = &sc->st[obj];
  memset(s->ret, 0, sizeof s->ret); s->prio = 7; s->tb = 0; s->nm = 0;
  // (The visit countdown $1001,X is left as it is: C0/597D-59D8 writes $1180, $7F:0580-0900 and $1C00 and nothing
  //  else. menu2_shell_exit.md.)
  s->waitObj = -1; s->waitPrio = 0;   // (C0/597D: no $1001 write, and no $7F0A01 one)
  if (stopOp == FOP_RETURN) s->addr = stopAddr + 1;
  else if (stopOp == FOP_PC_CONTROLLER_ONCE || stopOp == FOP_PC_CONTROLLER || stopOp == FOP_YIELD ||
      stopOp == FOP_HALT) s->addr = stopAddr;
  else s->addr = -1;
  // C0/59A5-59AB `INX / TXA / LDX $6D / STA $1180,X`: the walk's end is the object's script pointer in WRAM at once --
  // a respawned object the runner then skips (dead, `$1100` bit 7: C0/58F6) keeps it. MEASURED, the ending's leg e16
  // (1D3, the exchange's C0/1A03): Marle's object 1 reads 04F9 on the cartridge from f403; the port's kept the 0500 of
  // its last visit before the menu.
  if (s->addr >= 0) {
    uint32_t ipw = (uint32_t)(s->addr + CTW_IPOFF(sc));
    setRam8(sc->mem, FV_OBJ_IP + (uint32_t)obj * 2, ipw & 0xFF);
    setRam8(sc->mem, FV_OBJ_IP + 1 + (uint32_t)obj * 2, (ipw >> 8) & 0xFF);
  }
  sc->hasTask[obj] = 0;                        // (the ticket $1A01 and the latch $7F0B00 stand: C0/597D stores neither)
  sc->folRoamPrev[obj] = 1;
  // The lead is the slot-0 object (C0/426A's `$0197`, the rule CtSceneCreate and the seed apply): an exchange
  // that puts another character first hands the controls to its object. MEASURED, the ending's leg e16 (1D3, `C8 00`:
  // Marle, Crono, Ayla -> Robo, Frog, Ayla): the cartridge's Robo (object 4) walks up at f917; the port kept steering
  // Marle's object 1, dead since the exchange, and nobody moved.
  if (vmMode(sc, obj) == 0) { sc->playerObj = obj; sc->playerLoaded = 1; }
}

// C0/1A03's party reconcile: when $7E:2980-82 differ from the shadow $0194-0196, it respawns (C0/597D) every
// character's object from the table $018D..$0193, in the order 0,1,2,4,3,5,6. Returns the number respawned.
// menu2_shell_exit.md.
int CtSceneReconcileParty(CtScene* sc) {
  if (!sc) return 0;
  static const int kOrder[7] = { 0, 1, 2, 4, 3, 5, 6 };   // C0/1A03's own character order
  int n = 0;
  for (int i = 0; i < 7; i++) {
    uint8_t x = ram8(sc->mem, FV_PC_OBJECT + (uint32_t)kOrder[i]);   // 1A1E LDA $8D,char / 1A20 BMI -> skip
    if (x & 0x80) continue;
    int o = x / 2;
    if (o >= sc->nobj) continue;
    CtSceneReinitObj(sc, o);                                 // 1A22 STA $6D / 1A24 JSR C0/597D
    n++;
  }
  return n;
}

// The battle epilogue's dead mark (battle_forest_return.md AD.3c): `$1A81` = 0 and the `$1000` bit 7 pause; draw = 2
// tags it removed. Not the port's `dead` (`$1100` bit 7, op 0x0A): a script can undo this mark (op 0x0C C0/6282, op
// 0x90 C0/4CD5) and the cartridge then draws it.
void CtSceneBattleRemoveObj(CtScene* sc, int obj) {
  if (!sc || obj < 0 || obj >= sc->nobj) return;
  sc->actors[obj].draw = 2;   // (THE BATTLE'S MARK IS TWO BYTES)
  sc->actors[obj].cadPause = 1;                     // = the $1000 bit 7 stored below: C0/59EC and C0/5AD1 read it
  // ...and the ROM's own dead mark, C0/07ED-080C: `$1000,Y |= 80` and `$1A81,Y = 00` (not 0x80: the next battle's
  // eligibility scan C0/0623-0635 takes `BMI`). battle_forest_return.md.
  setRam8(sc->mem, FV_OBJ_VISIBLE + (uint32_t)obj * 2, 0x00);            // C0/0809
  setRam8(sc->mem, FV_OBJ_SCHED_PERIOD + (uint32_t)obj * 2,
     (uint8_t)(ram8(sc->mem, FV_OBJ_SCHED_PERIOD + (uint32_t)obj * 2) | 0x80));   // C0/07F6
  // ...and nothing else: the mover's pair $1A80,X (the task) / $1A01,X (the ticket) and its velocity $1900/$1980,X are
  // the page C0/0905 restored, and C0/734C (the `$1A81` bit-7 arm) only relinks the draw list ($0B00/$0B01). So a step in
  // flight when the fight began is taken after it: the integrator C0/AA07 runs for every ticket whatever $1000 bit 7
  // pauses (playthrough leg 93, 1BE: obj 19 restored with $1A27 = 01 took its step at f87861, C0:AA98, on the cartridge).
}

// ---- C0/595C: obj0's slot 1, run to its terminator (disasm/notes/obj0_slot1_runner.md) ----
// Callers: C0/56C8 (the load), C0/0206 (the menu exit), C0/0330 (the battle return). obj0's own script state is
// untouched (the saved CtSS restores it). Returns the frames its sound posts cost; its CPU time is priced op by op
// (field_cost.c vm595C, ct_vm_op_cycles): -1 when no ROM image is attached, *why names a path the pricing misses.
static long gSlot1Cyc = -1;
static const char* gSlot1Why = NULL;
long CtSceneSlot1Cycles(const char** why) { if (why) *why = gSlot1Why; return gSlot1Cyc; }
int CtSceneRunObj0Slot1(CtScene* sc, const char* site) {
  gSlot1Cyc = -1; gSlot1Why = NULL;
  if (!sc || sc->nobj <= 0) return 0;
  int fn1 = fpPtr(sc, 0, 1);
  if (fn1 < 0 || fn1 >= sc->blen) return 0;
  long s1cyc = 116; const char* s1why = NULL;           // 595C-5966: REP / STZ $6D / LDA $7F2003 / TAX / SEP
  const int freeze0 = sc->sndFreezeFrames;
  static int tr = -1; if (tr < 0) { const char* e = getenv("CT_SLOT1TRACE"); tr = (e && *e) ? 1 : 0; }
  char line[512]; int ln = 0;
  if (tr) ln = snprintf(line, sizeof line, "slot1: %s ops", site ? site : "?");
  CtSS saved = sc->st[0];
  // (the wait counter $7F0A01 is obj0's own and C0/595C does not touch it: fn1's waits count on from what it holds)
  sc->st[0].addr = fn1; sc->st[0].prio = 0; sc->st[0].waitObj = -1; sc->st[0].nm = 0;
  // C0/595C writes no $1001,X (the queue build's countdown, which step() does not read): an op 0x87 inside fn1 re-arms
  // it (C0/488B `STA $1001,X`) and that count stays -- obj0's first visit after a load waits for it (loc 16B's fn1
  // `87 01`: obj0 runs a frame after the wing's turrets, out of phase with them).
  const char* why = "guard";
  for (int guard = 0; guard < 600; guard++) {
    int at = sc->st[0].addr;
    if (at < 0 || at >= sc->blen) { why = "off"; break; }
    if (sc->body[at] == FOP_RETURN) { why = "end"; break; }  // 5967 LDA / BEQ ->597C
    if (tr && ln < (int)sizeof line - 16) ln += snprintf(line + ln, sizeof line - ln, " %02X@%04X", sc->body[at], at);
    vmOpCost(sc->mem, sc->body, sc->blen, at, 0);       // a load's op, priced as C0/5977 dispatches it
    if (gRomImg)                                        // 5967 LDA / BEQ (32), 596D-5977 dispatch (154), 597A BRA (18)
      s1cyc += 32 + 154 + ct_vm_op_cycles(gRomImg, gRomImgLen, sc->mem->s, sc->body, sc->blen, at, 0, &s1why) + 18;
    int op = sc->body[at];
    step(sc, 0);                                        // 5977 JSR ($5D6E,X): its carry is ignored
    // 597A BRA ->5967 whatever the handler returned: a wait op (C0/2F96, C0/2FC6-2FF9) is dispatched again at once and
    // counts out here, so a wait inside fn1 costs no frame. obj0_slot1_runner.md.
    if (sc->st[0].addr == at && (op == FOP_WAIT || op == FOP_WAIT_4 || op == FOP_WAIT_8 || op == FOP_WAIT_16 ||
        op == FOP_WAIT_32)) continue;
    if (sc->st[0].addr == at) { why = "parked"; break; } // the ROM would never leave C0/595C
  }
  int endAt = sc->st[0].addr;
  if (gRomImg) {                                        // the terminator: 5967 LDA / BEQ, 597C RTS
    gSlot1Cyc = s1cyc + 32 + 58;
    gSlot1Why = strcmp(why, "end") ? "slot-1 run did not reach its terminator" : s1why;
  }
  int dc = ram8(sc->mem, FV_OBJ_SCHED_COUNTDOWN);       // what fn1's ops left in $1001 (op 0x87), else the saved count
  sc->st[0] = saved; sc->st[0].dc = dc;   // (the wait counter is $7F0A01 itself: fn1's waits leave it there)
  // obj0 before -> after: the ROM's runner leaves $1180/$1C00 alone, so the two must agree
  if (tr) fprintf(stderr, "%s %s@%04X obj0 @%04X p%d -> @%04X p%d\n", line, why, endAt & 0xFFFF,
                  saved.addr & 0xFFFF, saved.prio, sc->st[0].addr & 0xFFFF, sc->st[0].prio);
  if (tr && sc->sndFreezeFrames != freeze0)              // (its own line: tools match the line above to its end)
    fprintf(stderr, "slot1: %s sound posts %d frame(s)\n", site ? site : "?", sc->sndFreezeFrames - freeze0);
  return sc->sndFreezeFrames - freeze0;
}

// The post-victory field resume, C0/0330 -> C0/5B1F (battle_forest_return.md AD.3b/AD.5 step 3): seeds the arrival
// barrier $7F03FE to 3 - nFollowers and calls the regroup block (sc->rgBase) on each follower PC at priority 0. No
// followers: control directly (C0/0359). No-op without rgBase.
void CtSceneBattleReturn(CtScene* sc) {
  if (!sc || sc->rgBase < 0) return;
  int fol[2] = { -1, -1 };
  int nf = ctPartyFollowers(sc, fol);                  // 0355 `LDA $99 / BPL`, 036D `LDA $9B / BPL`
  w8(sc->mem, LOC + 0xFF * 2, (3 - nf) & 0xFF);      // loc[0xFF] seed = 3 - nFollowers (the barrier target 3)
  if (nf == 0) {                                       // C0/0359: no followers -> restore control directly
    sc->explore = 1; setRam8(sc->mem, FR_PLAYER_CONTROL, 1); setRam8(sc->mem, FV_LOCAL_VARS + 0xFF * 2, 3);   // 0359 LDA #01 / STA $1F / LDA #03 / STA $7F03FE
    return;
  }
  for (int i = 0; i < nf; i++) {                       // C0/5B1F: prioritized VM CALL of the RETURN block
    int o = fol[i]; CtSS* s = &sc->st[o];
    if (s->prio < 1) continue;                         // 5B26: only CALL if current prio >= 1 (idle=7 passes)
    if (s->addr >= 0) s->ret[s->prio] = ssPushAddr(s); // 5B41: push the current IP ($1180) under the current priority
    s->addr = sc->rgBase;                              // 5B4C: IP := the regroup block (our addr = op position)
    s->prio = 0;                                       // 5B54: priority := 0
    ctSetDc(sc, o, 0);                                 // 5B5F STZ $1001,X: eligible on the next build
    s->nm = 0;                            // (the call latch $7F0980 is not 5B1F's: it survives, as a pre-empt's)
    vmTicketStop(sc, o);                               // 5B59/5B5C: STZ $1A80 (velocity) / $1A01 (ticket)
    sc->vecMove[o] = 0;
  }
  // 0384-0388 `LDA $AB / STA $AC / STA $AD`: both followers' read cursors back on the ring's head, so after the
  // regroup each follows the lead only once the head has run its gap again.
  { uint8_t h = (uint8_t)ram8(sc->mem, FV_RING_HEAD); setRam8(sc->mem, MR_FIELD_FOLLOW_RING_CURSOR, h); setRam8(sc->mem, MR_FIELD_FOLLOW_RING_CURSOR + 1, h); }
}
// ---- C0/1CFC: the action-button probe (disasm/notes/field_action_probe.md sec. 2-3) ----
// The scan walks down from the object count and the first object the per-facing range test (1D3A `JSR ($1D56,X)`)
// accepts wins: `CMP #01C0` along the faced axis, `CMP #00C0` across. The first SBC has no SEC: it inherits 1D36
// `CPX $97`'s carry (1D48's `CMP #07` on the mode-7 arm), so a lower-index object measures one subpixel further.
int CtVmActBoxAt(int mx, int my, int cx, int cy, int carry0, int facing) {
  int primaryY = (facing <= 1);                                     // 0 up / 1 down are the Y arms
  int wantPos  = (facing == 1 || facing == 3);                      // down / right require d >= 0
  int p = primaryY ? cy : cx, pm = primaryY ? my : mx;
  int q = primaryY ? cx : cy, qm = primaryY ? mx : my;
  uint16_t a = (uint16_t)(p - pm - (1 - carry0));                   // the first SBC, carry per above
  if (wantPos) { if (a & 0x8000) return 0; }                        // BMI -> 1DA7
  else         { if (!(a & 0x8000)) return 0;                       // BPL -> 1DA7
                 a = (uint16_t)~a; }                                // EOR #FFFF
  if (a >= 0x01C0) return 0;                                        // CMP #01C0 / BCS -> 1DA7
  uint16_t b = (uint16_t)(q - qm - 1);                              // the second SBC, carry 0
  if (b & 0x8000) b = (uint16_t)~b;                                 // BPL +3 skips the EOR
  return b < 0x00C0;                                                // CMP #00C0 / BCS -> 1DA7
}
// The scan itself. Returns the target object index, or -1 for "no target" ($EB = $80, carry clear).
// `facing` is the player's $1600 byte (0 up / 1 down / 2 left / 3 right), which `AND #0006` turns into the
// handler index.
int CtSceneActionProbe(const CtScene* sc, int playerObj, int facing) {
  if (!sc || playerObj < 0 || playerObj >= sc->nobj) return -1;
  Mem* m = (Mem*)sc->mem;
  uint32_t pX2 = (uint32_t)playerObj * 2;
  int px = ram8(m, MR_FIELD_OBJ_X + pX2) | (ram8(m, MR_FIELD_OBJ_X + 1 + pX2) << 8);   // 1D08: $C3
  int py = ram8(m, MR_FIELD_OBJ_Y + pX2) | (ram8(m, MR_FIELD_OBJ_Y + 1 + pX2) << 8);   // 1D0F: $C5
  // 1D16 starts at the object count and walks down. Whether $7F2000 holds nobj or nobj-1 does not matter:
  // a one-past object has no $0F00 and 1D1C skips it.
  for (int obj = sc->nobj - 1; obj >= 1; obj--) {                   // 1D21's `BNE` never probes obj0
    if (!sc->actors[obj].hasPos) continue;                          // no position -> no $1800 to read
    uint32_t X2 = (uint32_t)obj * 2;
    if (ram8(m, FV_OBJ_ACTIVE + X2) == 0) continue;                 // 1D1C: LDA $0F00,X / BNE
    int cls = ram8(m, FV_OBJ_STATE + X2);
    if (cls & 0x80) continue;                                       // 1D2D: BMI
    int carry0;
    if (cls == 0x07) carry0 = 1;                                    // 1D32/1D48: the arm that does not
    else {                                                          //   skip the player; C = 1 (CMP #07)
      if (obj == playerObj) continue;                               // 1D36: CPX $97 / BEQ
      carry0 = (obj > playerObj);                                   // 1D36's CPX, equality already gone
    }
    int cx = ram8(m, MR_FIELD_OBJ_X + X2) | (ram8(m, MR_FIELD_OBJ_X + 1 + X2) << 8);
    int cy = ram8(m, MR_FIELD_OBJ_Y + X2) | (ram8(m, MR_FIELD_OBJ_Y + 1 + X2) << 8);
    if (CtVmActBoxAt(px, py, cx, cy, carry0, facing & 3)) return obj;   // 1D45: the first hit wins
  }
  return -1;                                                        // 1D25: $EB = $80, CLC
}
// Can the player activate (action button) this object? It needs a position and a non-empty function 1, but
// not necessarily a sprite (a sprite-less coordinate object can have one). The activate scan C0/1CFC skips an
// object whose $0F00,X is 0: the C0/A810 activation latch, not the script's own visibility flag $1A81.
int CtSceneActorActivatable(const CtScene* sc, int obj) {
  if (obj < 0 || obj >= sc->nobj) return 0;
  const CtVmActor* a = &sc->actors[obj];
  if (a->dead || !a->hasPos) return 0;
  if (ram8((Mem*)sc->mem, FV_OBJ_ACTIVE + (uint32_t)obj * 2) == 0) return 0;
  int fn = fpPtr((CtScene*)sc, obj, 1);
  return fn >= 0 && fn < sc->blen && sc->body[fn] != FOP_RETURN;  // fn1 exists and is not an empty Return
}
// Can the player touch-trigger this object (walk onto it)? Like Activatable but for function 2 (the touch
// slot). The proximity scan C0/9923 gates on the activation latch, not on a sprite: C0/9933 `LDA $0F00,X /
// BNE ->9945` (zero means skip), so an off-camera object is untouchable whatever its $1A81 says.
int CtSceneActorTouchable(const CtScene* sc, int obj) {
  if (obj < 0 || obj >= sc->nobj) return 0;
  const CtVmActor* a = &sc->actors[obj];
  if (a->dead || !a->hasPos) return 0;
  if (ram8((Mem*)sc->mem, FV_OBJ_ACTIVE + (uint32_t)obj * 2) == 0) return 0;
  int fn = fpPtr((CtScene*)sc, obj, 2);
  return fn >= 0 && fn < sc->blen && sc->body[fn] != FOP_RETURN;  // fn2 exists and is not an empty Return
}
// Has the VM explicitly hidden this object (op 0x91 draw = 1 / op 0x7E draw = 2)? Distinct from "not placed":
// it needs a positioned sprite that was hidden, so the field renderer can drop the lead PC during a script hide
// without hiding a lead PC that simply has no VM position.
int CtSceneActorHidden(const CtScene* sc, int obj) {
  if (obj < 0 || obj >= sc->nobj) return 0;
  const CtVmActor* a = &sc->actors[obj];
  return a->defined && a->hasPos && !a->dead && a->draw != 0;
}
// The player-controlled object: the lead PC ($0197, see CtSceneCreateIn). Its index varies per scene. The
// field engine renders this object as the player and skips it in the actor loop.
int CtScenePlayerObj(const CtScene* sc) { return sc->playerObj; }   // cached in CtSceneCreate
int CtScenePlayerLoaded(const CtScene* sc) { return sc ? sc->playerLoaded : 0; }
int CtSceneActorMoving(const CtScene* sc, int obj) {
  if (obj < 0 || obj >= sc->nobj) return 0;
  // hasTask alone, not the ticket $1A01,X too: the ticket reaches 0 at the end of each segment before step() issues the
  // next, so the walk anim would blink to idle for a frame. hasTask stays 1 until arrival.
  return sc->hasTask[obj];
}
int CtSceneActorVecMove(const CtScene* sc, int obj) {   // 1 = active move is a vector slide (op 0x9C/0x9D):
  if (obj < 0 || obj >= sc->nobj) return 0;             // the actor keeps its idle pose, no walk cycle
  return sc->vecMove[obj];
}

int CtSceneActorSolid(const CtScene* sc, int obj) {
  if (obj < 0 || obj >= sc->nobj) return 1;
  return sc->actors[obj].solid;                     // $1B01,X bit 0; load-sprite sets 1, op 0x84 overrides
}

// ---- Invoke prologue (C0/5AC5 activate, C0/3154 touch) ----
// Four bails: $1C01,X != 0 (a pending cross-object wait), $1100,X bit 7, $1000,X bit 7 (paused: only this prologue
// refuses it) and $1C00,X < #02 (activate) / #03 (touch). `prio` stands in for $1C00,X. Checked by `ct.exe
// --sweepact`. field_action_probe.md.
int CtVmInvokeGate(const uint8_t* w, int obj, int prio, int minPrio) {
  if (obj < 0) return 0;
  if (w) {
    uint32_t X = (uint32_t)obj * 2;                    // per-object tables are obj*2 strided
    if (w[FV_OBJ_CALL_BUSY + X] != 0) return 0;                  // 5AC7
    if (w[FV_OBJ_STATE + X] & 0x80) return 0;                // 5ACC
    if (w[FV_OBJ_SCHED_PERIOD + X] & 0x80) return 0;                // 5AD1
  }
  return (prio & 0xFF) >= minPrio;                    // 5AD6 CMP #02 (activate) / 3168 CMP #03 (touch)
}

// Run object `obj`'s activate (slot 1) at priority 1 (ports engine.activate -> _call(obj,1,1)).
void CtSceneActivate(CtScene* sc, int obj) {
  if (obj < 0 || obj >= sc->nobj) return;
  CtSS* st = &sc->st[obj];
  if (!CtVmInvokeGate(CtSceneMem7E(sc), obj, st->prio, 2)) return;   // C0/5AC5, CMP #02
  if (st->addr >= 0) st->ret[st->prio] = ssPushAddr(st);   // save current ($1180) to resume after
  int fn = fpPtr(sc, obj, 1);
  if (fn < 0 || fn >= sc->blen) return;
  st->addr = fn; st->prio = 1; st->tb = 0;
  ctSetDc(sc, obj, 0);                                 // the activate path's STZ $1001,X (C0/3264ff family)
  vmTicketStop(sc, obj);                               // talking stops the NPC's in-flight move, so no walk
                                                       // anim lingers through the dialogue; it re-issues on return
}

// Test surface (CT_CALLFN): issue the request ops 0x02..0x07 issue, and nothing more, so functions in slots
// 3..15 (reached otherwise only by another object's call op) can be driven headless. It hands reqOp the same
// (target, function, priority) triple step()'s 0x02-0x07 arm does.
void CtSceneRequestFn(CtScene* sc, int obj, int slot, int prio) {
  if (!sc || obj < 0 || obj >= sc->nobj) return;
  reqOp(sc, obj, slot & 0x0F, prio & 0x0F);
}

// C0/31B1, the push (C0/3154's tail): a touched object whose $1B01,X has bit 1 is shoved one tile the way the lead
// faces by the engine's program at $7F3780 (C0/5D68: `96 tx ty / FF 9D / 00`), one at a time ($54 bit 1), unless
// the tile there is mover-solid ($7E7040,X). field_touch_preempt.md.
static void vmTouchPush(CtScene* sc, int obj) {
  Mem* m = sc->mem; CtSS* st = &sc->st[obj];
  uint32_t X = (uint32_t)obj * 2;
  if (ram8(m, FR_SCRIPT_REQUEST_FLAGS) & 0x02) return;                      // 31B1-31B5
  if ((st->prio & 0xFF) == 0) return;                                       // 31BC-31BF
  if (!(ram8(m, FV_OBJ_SOLID + X) & 0x02)) return;                          // 31C4-31CB
  int f = ram8(m, FV_OBJ_FACING + (uint32_t)ram8(m, FV_PARTY_LEAD));        // 31CD-31CF
  int tx = ram8(m, MR_FIELD_OBJ_X + 1 + X), ty = ram8(m, MR_FIELD_OBJ_Y + 1 + X);
  if (f == 0) { if (ty == 0) return; ty--; }                                // 3202-3209
  else if (f == 1) ty = (ty + 1) & 0xFF;                                    // 3217-321C
  else if (f == 2) { if (tx == 0) return; tx--; }                           // 31ED-31F6
  else tx = (tx + 1) & 0xFF;                                                // 31DA-31E1
  uint32_t word = (uint32_t)(ty << 8 | tx);
  if (ram8(m, FR_TILE_PROP2 + word) & 0x80) return;                         // LDA $7E7040,X / BMI -> 31B9
  setRam8(m, FV_SHOVE_PROGRAM_TILE, (uint8_t)tx); setRam8(m, FV_SHOVE_PROGRAM_TILE + 1, (uint8_t)ty);   // 322B STA $7F2001,X (X = 1780)
  sc->raw[SCRIPT_AT(FV_SHOVE_PROGRAM_TILE)] = (uint8_t)tx; sc->raw[SCRIPT_AT(FV_SHOVE_PROGRAM_TILE) + 1] = (uint8_t)ty;   //   the runner reads its own copy
  if (st->addr >= 0) st->ret[st->prio] = ssPushAddr(st);                    // 3232-324B
  st->addr = SCRIPT_IP(FV_SHOVE_PROGRAM) - sc->header; st->prio = 0; st->tb = 0;   // 324F-325B
  ctSetDc(sc, obj, 0);                                                      // 3264 STZ $1001,X
  vmTicketStop(sc, obj);                                                    // 325E / 3261 STZ $1A80,X / $1A01,X
  setRam8(m, FR_SCRIPT_REQUEST_FLAGS, (uint8_t)(ram8(m, FR_SCRIPT_REQUEST_FLAGS) | 0x02));   // 3267 LDA #02 / TSB $54
}
void CtSceneTouch(CtScene* sc, int obj) {
  if (obj < 0 || obj >= sc->nobj) return;
  CtSS* st = &sc->st[obj];
  // The same prologue as the activate (CtVmInvokeGate), with `CMP #03`. The two bails differ: the refusals go to
  // 31B0 `RTS`, the priority test to 31AD `JSR C0/31B1`, so the push runs whether or not fn2 was installed.
  // The touch-start runs fn2 at priority 2 (C0/319F `LDA #02 / STA $1C00,X`), not 1, leaving priority 1 open for
  // the helper functions a touch cutscene calls; it skips only if already busy at prio < 3 (C0/3165).
  if (!CtVmInvokeGate(CtSceneMem7E(sc), obj, 0xFF, 0)) return;            // 3156-3163 -> 31B0
  if (CtVmInvokeGate(NULL, obj, st->prio, 3)) {                             // 3165-316A CMP #03 / BCC ->31AD
    int fn = fpPtr(sc, obj, 2);
    if (fn >= 0 && fn < sc->blen) {
      if (st->addr >= 0) st->ret[st->prio] = ssPushAddr(st);   // push the running fn ($1180) to its return slot
      st->addr = fn; st->prio = 2; st->tb = 0;              // C0/319F: fn2 at priority 2
      { uint32_t ipw = (uint32_t)(fn + sc->header);         // C0/319A STA $1180,X, in WRAM now (as a CALL's, above)
        setRam8(sc->mem, FV_OBJ_IP + (uint32_t)obj * 2, ipw & 0xFF); setRam8(sc->mem, FV_OBJ_IP + 1 + (uint32_t)obj * 2, (ipw >> 8) & 0xFF); }
      ctSetDc(sc, obj, 0);                                  // 31AA STZ $1001,X (beside the 1A80/1A01 zeroes below)
      vmTicketStop(sc, obj);                               // the touch stops the actor's in-flight move
    }
  }
  vmTouchPush(sc, obj);                                    // 31AD JSR C0/31B1
}

int CtSceneTextbox(const CtScene* sc, int* tableAddr, int* strIndex) {
  if (tableAddr) *tableAddr = sc->tbTableAtShow;     // the table as of when the box opened
  if (strIndex) *strIndex = sc->tbIndex;
  return sc->textbox;
}
void CtSceneActorSetFacing(CtScene* sc, int i, int facing) {
  if (i >= 0 && i < sc->nobj) vmSetFacing(sc->mem, &sc->actors[i], i, facing);
}
void CtSceneAnimFinished(CtScene* sc, int i) {
  if (i < 0 || i >= sc->nobj) return;
  // The ROM's completion condition is $7F0B01,X == 1 (C0/2EA2), driven 2 -> 1 by the frame legs CtSceneTick
  // runs (CtAnimTimerTick's CA4F arm, CtFieldFrameLookup's CBA4 arm) when the legs are on and a ROM image is
  // there. Then this renderer signal decides nothing; writing the byte here would replace the ROM's clock.
  if (legsOn() && gRomImg) return;
  // Stand-in for a host with no drain (CT_FRAMELEGS=0, or no ROM): the renderer's end of playback replaces
  // the ticker's 2 -> 1.
  uint8_t* w = (uint8_t*)sc->mem; int x = i * 2;
  if (w[FV_OBJ_ANIM_PLAY + x] == 2 && w[FV_OBJ_ANIM_OP_STATE + x] >= 2) w[FV_OBJ_ANIM_OP_STATE + x] = 1;
  sc->actors[i].animBusy = 0;
  sc->actors[i].animSeedFrame = -1;
}
int CtSceneActorAnim(const CtScene* sc, int i, int* mode, int* index, int* il, int* loops, int* staticFrame) {
  if (i < 0 || i >= sc->nobj) { *mode = 0; *index = 0; *il = 0; *loops = 0; *staticFrame = 0; return 0; }
  const CtVmActor* a = &sc->actors[i];
  *mode = a->animMode; *index = a->animIndex; *il = a->animIl; *loops = a->animLoops;
  // Mode 2 surfaces the $1681,X resume step through this out-param; mode 3 surfaces the $1301,X held frame.
  // They are different bytes and the mode-2 arm never reads $1301 (C0/2EE0-2EE3 stores the anim id then
  // `STZ $1681,X`), so mode 2 falls back to 0, the cursor the arm writes, not to animStatic (an `AC n`
  // before an `AB m` must not start the anim at step n).
  *staticFrame = (a->animMode == 2) ? (a->animSeedFrame >= 0 ? a->animSeedFrame : 0) : a->animStatic;
  return a->animGen;
}

// The move-anim selector (C0/5614 -> C0/5654-569C) rewrites the lead PC's $1680 anim mode every frame while the
// player has control (idle 0, walk 1, run 6), so a shape a script set on the lead (op 0xAC, $1680 = $FF) does not
// survive once control returns. The host calls this each free-roam frame so the VM actor tracks the controller.
void CtSceneSetActorAnim(CtScene* sc, int i, int mode, int index) {
  if (i < 0 || i >= sc->nobj) return;
  CtVmActor* a = &sc->actors[i];
  if (a->animMode == mode && a->animIndex == index) return;
  a->animMode = mode; a->animIndex = index; a->animGen++;
}

// C0/1ADF, the decision box's cursor arm, in C0/1927's slot every frame while $0162 != 0: 1 = requested (the press
// is eaten), 2 = live (a new Up / Down moves $0163 between $0164 and $0165, Confirm held -> 3), 3 = confirmed ($0166 :=
// $0163). padNew / padHeld: the decoded words $F6 | $F7 << 8 and $F8 | $F9 << 8. textbox.md.
void CtSceneDecisionInput(CtScene* sc, uint16_t padNew, uint16_t padHeld) {
  if (!sc) return;
  Mem* m = sc->mem;
  int d = ram8(m, FR_DECISION_STATE);
  if (d == 0) return;                                        // 1929 BEQ ->192E: not a decision frame
  if (d == 2) {                                              // cursor live
    int c = ram8(m, FR_DECISION_CURSOR_LINE), first = ram8(m, FR_DECISION_FIRST_LINE), last = ram8(m, FV_DECISION_LAST_LINE);
    if (padNew & 0x0400) { setRam8(m, FR_DECISION_CURSOR_LINE, (uint8_t)((c + 1 > last) ? first : c + 1)); return; }   // 1AE7 LDA $00F7 / BIT #04 -> 1B19
    if (padNew & 0x0800) { setRam8(m, FR_DECISION_CURSOR_LINE, (uint8_t)((c == 0 || c - 1 < first) ? last : c - 1)); return; }   // 1AEE BIT #08 -> 1B29
    if (padHeld & CT_PAD_CONFIRM) setRam8(m, FR_DECISION_STATE, 3);   // 1AF2 LDA $00F8 / BIT #80 / 1AF9-1AFB: the level, not a new press
    return;                                                  // 1B18 RTS
  }
  if (d != 1) {                                              // 1AFE: $0162 == 3, retire the cursor
    int c = ram8(m, FR_DECISION_CURSOR_LINE);
    if (!(c & 0x80) && c != 4) { setRam8(m, FV_DECISION_RESULT_LINE, (uint8_t)c); setRam8(m, FR_DECISION_CURSOR_LINE, 4); }
  }
  if (padNew & CT_PAD_CONFIRM) { setRam8(m, FR_TEXTBOX_WAIT, 0); setRam8(m, FR_TEXTBOX_WAIT + 1, 0); }   // 1B0C LDA $00F6 -1B16: the press is spent
}

// Pick option N (0-based among the option lines) in a decision box. The script's result ($7F0A80,X, which op
// 0x1A branches on) is the cursor's line ($66, over $64..$65; C0/36CC), not a 0-based index, so line = first
// option line ((operand2 >> 2) & 3) + N.
void CtSceneChoose(CtScene* sc, int option) {
  int line = option + (sc->tbOpt >= 0 ? (sc->tbOpt >> 2) & 3 : 0);
  // Park the cursor on that line ($0163) and raise the confirm ($0162 = 3, C0/1AFB), the same confirm the A
  // press raises. The cursor arm (CtSceneDecisionInput) then does C0/1AFE ($0166 = $0163, $0163 = 4) and the
  // box machine's state 7 sees the 3 and closes.
  if (ram8(sc->mem, FR_DECISION_STATE) != 0) {
    setRam8(sc->mem, FR_DECISION_CURSOR_LINE, (uint8_t)line);
    setRam8(sc->mem, FR_DECISION_STATE, 3);
  }
  // The result is written on the completion visit, not here: C0/365D (and C0/36C6 / C0/36FA) is `LDA #00 /
  // STA $7F0A00,X / LDA $66 / STA $7F0A80,X / STZ $62 / ... SEC / RTS`, the arm that advances the IP.
  // C0/1FDD reads $7F0A80,X while the box is still alive.
  sc->tbPendChoice = line;
  CtSceneAdvance(sc);                                 // the decision ops park on the same $0129 gate
}
