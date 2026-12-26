// ct_vm_mover.c -- the live VM's side of the move ops (the body is move.c's CtVmMoverFamily), the facing byte and the call ops' scratch.
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <stddef.h>   // offsetof: the CtWram layout assert
#include <stdlib.h>
#include "move.h"
#include "field_ram.h"
#include "seq_xlat.h"      // CtXlatWipeCall: the window wipe C3/01E4 translated
#include "ct_vm.h"
#include "field_vm.h"
#include "menu_ram.h"
#include "ct_vm_wram.h"
#include "ct_vm_objload.h"
#include "ct_vm_textbox.h"
#include "ct_vm_bridge.h"
#include "ct_vm_camera.h"
#include "ct_vm_follow.h"
#include "ct_vm_window.h"
#include "ct_vm_priv.h"   // Mem, its accessors, struct CtScene: shared by the ct_vm*.c files
#include "hdma_table.h"     // FD/C2C1, the field's HDMA table builder (CtHdmaTableBuild)
#include "rom_verify.h"
#include "objslot.h"       // FD/E39C, the palette-effect records op 0x88 arms (the battle's body)
#include "lz.h"
#include "field_cost.h"     // ct_vm_op_cycles: the load's object pass, op by op
#include "tables/ct_regroup.h"          // baked ROM battle-RETURN regroup script templates (tools/_gen_regroup.py)
#include "wipe.h"                     // CtWipeRoutine: the window wipe C3/01E4 and its seed C3/02DD, native
#include "ct_vm_priv.h"
#include "ct_vm_mover.h"
#include "collision.h"   // CtCollisionActorMovable's counters (CtSceneSolidLive)

// The step ticket $1A01,X: stored by the arms (4FD2 / 5113 / 52AD, C0/305D's 3092 / 30A2), the stops (`STZ $1A01,X`)
// and C0/A810's integrators (AA18 / AB0D, AACE, the clamp's zero). field_moveto_reaim_and_snap.md.
void vmTicketSet(Mem* m, int obj, int ticket) {
  setRam8(m, FV_OBJ_STEP_TICKET + (uint32_t)obj * 2, ticket);
}
// Entries to C0/5B95 (collision.c CtCollisionActorMovable, the object-solid test the move ops call), how many its head
// (5B99 / 5BA0) turned away and how many it deflected; `field-solid-liveness` pins them.
int CtSceneSolidLive(int* gated, int* deflected) {
  if (gated) *gated = g_solidGated;
  if (deflected) *deflected = g_solidHits;
  return g_solidCalls;
}
// $1600,X is the facing; the drain's frame lookup (C0/CBA4, CtFieldFrameLookup) reads it from the image. Every ROM
// facing writer is a `STA $1600,X` (the facing ops, the move family's `LDA $F700,X / STA $1600,X` at issue, the
// face-object ops), so the C field and the byte are written together here.
void vmSetFacing(Mem* m, CtVmActor* a, int obj, int fac) {
  a->facing = fac & 3;
  setRam8(m, FV_OBJ_FACING + (uint32_t)obj * 2, (uint8_t)(fac & 3));
}
// Ops 0xA8 / 0xA9 (C0/55A0 / C0/5605, face toward an object / a party slot's object) run move.c's CtVmFaceToFamily, the
// graded body (F11): the 55A9 decline on the target's $1100 bit 7, the tile (or same-tile sub-position) staging in
// $F0-$F3, C0/ABA2's heading and `55F0 LDA $F700,X / STA $1600,X / STZ $1601,X`. The C facing follows $1600,X.
void vmFaceToOp(Mem* m, CtVmActor* a, const uint8_t* B, int hdr, int addr, int obj) {
  CtHRet h; uint32_t X = (uint32_t)obj * 2;
  if (B[addr] == 0xA9) (void)vmSlotTarget(m, 0xA9, B[addr + 1]);   // CT_SLOTTRACE's line for 560E LDA $97,X (no effect)
  CtVmFaceToFamily(m->s, gRomImg, (int)gRomImgLen, B - hdr, addr + hdr, (int)X, &h);
  a->facing = m->s[FV_OBJ_FACING + X] & 3;
}
// CT_MVTRACE=<obj>: one line per moveOp visit and per integration step, for one object: the mover's bytes ($1A01, $1A00,
// $7F0B00, $1900 / $1980, $1C81) and what lives in CtScene only (fx/fy px, hasTask).
int CtVmMoveTrace(CtScene* sc, int obj, int op, int addr, const char* where);
int CtVmMoveTrace(CtScene* sc, int obj, int op, int addr, const char* where) {
  static int t = -2;
  if (t == -2) { const char* e = getenv("CT_MVTRACE"); t = e ? atoi(e) : -1; }
  if (t < 0 || t != obj) return 1;
  printf("mv[%d] %-7s op=%02X @%04X cyc=%d task=%d mspd=%02X mode=%02X b00=%d pos=(%.2f,%.2f) "
         "v=(%.3f,%.3f) moveAnim=%d c1C81=%02X\n",
         obj, where, op, addr, sc->mem->s[FV_OBJ_STEP_TICKET + obj * 2], sc->hasTask[obj], sc->mem->s[FV_OBJ_SPEED + obj * 2],
         vmMode(sc, obj), (int8_t)sc->mem->s[FV_OBJ_STEP_FREE + obj * 2], vmPosX(sc, obj), vmPosY(sc, obj),
         (int8_t)sc->mem->s[FV_OBJ_VEL_X + obj * 2] / 16.0, (int8_t)sc->mem->s[FV_OBJ_VEL_Y + obj * 2] / 16.0,
         sc->actors[obj].moveAnim, sc->mem->s[FV_OBJ_SNAP_FLAGS + obj * 2]);
  return 1;                                          // always true: it is a probe inside an `if`
}

// An object no script placed keeps `$1800,X` / `$1880,X` = FF00 (C0/57CE's fill), and the ROM's movers have no "not
// placed" exit: a chase (B5 / B6, C0/3546 / 354F) on it walls at tile (FF, FF) and draws from C0/AE27. gUnplMover marks
// such a mover for the integrator (the ticket's countdown). field_mover_wall_masks.md.
uint8_t gUnplMover[64];
// The move ops 8F 92 94-9A 9C-A1 B5 B6: move.c's CtVmMoverFamily on the WRAM, the body --sweepops grades (F11). Kept here:
// the C mirrors (the actor's facing and anim fields, the walk mark hasTask / vecMove the picture asks for) and the position
// an unplaced mover starts from. Returns the step's protocol: 1 = the visit ends (carry clear), 0 = it goes on.
int moveOp(CtScene* sc, CtSS* s, int obj, int addr, uint8_t op) {
  CtVmActor* a = &sc->actors[obj]; Mem* m = sc->mem; const uint8_t* B = sc->body; uint32_t X = (uint32_t)obj * 2;
  int busy = m->s[FV_OBJ_STEP_TICKET + X], play = m->s[FV_OBJ_ANIM_PLAY + X], roll = m->s[FR_RANDOM_CURSOR];
  CtVmMoveTrace(sc, obj, op, addr, "enter");
  if (obj < 64) gUnplMover[obj] = (uint8_t)!a->hasPos;
  if (!busy && (op == 0x95 || op == 0xB6 || op == 0x9F || op == 0x99 || op == 0x8F))
    (void)vmSlotTarget(m, op, B[addr + 1]);                         // CT_SLOTTRACE's line for LDA $97,X (no effect)
  CtHRet h;
  CtVmMoverFamily(m->s, gRomImg, (int)gRomImgLen, B - sc->header, addr + sc->header, (int)X, &h);
  s->addr = h.ip - sc->header;
  if (!busy) {
    a->facing = m->s[FV_OBJ_FACING + X] & 3;
    if (play == 3 && m->s[FV_OBJ_ANIM_PLAY + X] != 3) a->animGen++;   // C0/5620: 5614 took a held shape back
    ctAnimSyncActor(a, m->s, X);
    sc->hasTask[obj] = m->s[FV_OBJ_STEP_TICKET + X] != 0;            // a leg in flight shows the walk
    sc->vecMove[obj] = (op == 0x9C || op == 0x9D) && sc->hasTask[obj];   // ...these two keep the idle pose
    if (sc->hasTask[obj]) {   // --vmdiff's write mask: the bytes a step stores, claimed whole (a plain store claims the bits it changed)
      static const uint32_t STEP[9] = { WRAM_AT(FV_OBJ_VEL_X), WRAM_AT(FV_OBJ_VEL_Y), WRAM_AT(FV_OBJ_STEP_TICKET), WRAM_AT(FV_OBJ_PRIO), WRAM_AT(FV_OBJ_PRIO + 1),   // C0/ACFD and the ticket
                                        WRAM_AT(FV_OBJ_FACING), WRAM_AT(FV_OBJ_ANIM_TIMER), WRAM_AT(FV_OBJ_ANIM_MODE), WRAM_AT(FV_OBJ_ANIM_PHASE) };   // the facing and C0/5614: not 9C-A1
      int n = (op >= 0x9C && op <= 0xA1) ? 5 : 9;
      for (int k = 0; k < n; k++) w8(m, STEP[k] + X, r8(m, STEP[k] + X));
      if (m->s[FR_RANDOM_CURSOR] != roll) w8(m, WRAM_AT(FR_RANDOM_CURSOR), m->s[FR_RANDOM_CURSOR]);   // C0/AE29's draw
    }
    CtVmMoveTrace(sc, obj, op, addr, "issued");
  }
  return !h.carry;
}

enum {   // two words of the direct page's scratch $01C0-$01EF, as the call ops use them; names of these routines alone
  TMP_CALL_SAVE_OFFSET  = 0x01E1,   // level * 128 + target, the place in FV_CALL_SAVE (C0/5FFF, 6050, 60C8, 6164)
  TMP_CALL_FUNCS_OFFSET = 0x01E3,   // target * 16, the target's row in the script's function table (C0/6015, 6062, 60DE, 617A)
};

// The call ops' direct-page scratch (D = $0100): every body that installs or queues a call leaves the target's $7F0580
// slot in $E1 and the function's pointer index in $E3 (op 02/05 C0/5FEB-6015 and 603E-6062, op 03/06 C0/60B4-60DE, op
// 04/07 C0/6150-617A). The overworld reads the word at $01E2 back (world.c owBg3WaveTick). call_wait_latch_preempt.md.
void reqScratch(CtScene* sc, int op, int tgt, int pr) {
  uint32_t X = (uint32_t)tgt * 2;
  if (ram8(sc->mem, FV_OBJ_CALL_BUSY + X)) return;                         // 5FC3 / 608B / 6127 BNE
  if (tgt < 0 || tgt >= sc->nobj) return;
  if (vmMode(sc, tgt) & 0x80) return;                              // 5FC8 / 6090 / 612C `$1100,X` BMI
  if (sc->actors[tgt].cadPause) return;                          // 5FCD / 6095 / 6131 `$1000,X` BMI
  int d9 = sc->st[tgt].prio;                                     // `$1C00,X` = $D9 (the port keeps it here, not in WRAM)
  if (pr == d9) return;                                          // 5FE7 / 60B0 / 614C BEQ
  int queues = (op == 0x02 || op == 0x05);
  if (pr > d9 && !queues) return;                                // 60B2 / 614E BCS: the wait
  int e1 = (pr < d9 ? d9 : pr) * 0x80 + (int)X;
  setRam8(sc->mem, TMP_CALL_SAVE_OFFSET, e1 & 0xFF); setRam8(sc->mem, TMP_CALL_SAVE_OFFSET + 1, (e1 >> 8) & 0xFF);
  if (pr > d9 && (ram8(sc->mem, FV_CALL_SAVE + (uint32_t)e1) | ram8(sc->mem, FV_CALL_SAVE + 1 + (uint32_t)e1))) return;   // 6053 BNE
  int e3 = (int)(X & 0xFF) << 4;
  setRam8(sc->mem, TMP_CALL_FUNCS_OFFSET, e3 & 0xFF); setRam8(sc->mem, TMP_CALL_FUNCS_OFFSET + 1, (e3 >> 8) & 0xFF);
}
