// ct_vm_mover.c -- the movers (C0/4E73-5215, the C0/ABA2 angle, the C0/ACFD step), the object-solid test C0/5B95 and the move ops, out of ct_vm.c (D8).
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
#define CTPI 3.14159265358979323846
#include "ct_vm_priv.h"
#include "ct_vm_mover.h"
#define kRandAngle(i) (CtRomViewHas(0x00FE00) ? CtRomByte(NULL, 0, 0x00FE00 + (i)) : CtRomImage(NULL)[0x00FE00 + (i)])

// ---- Mover (C0/4E73-5215 handlers, C0/ABA2 angle, C0/ACFD step) ----
// Position units: 1/256 tile (16 units = 1 px). A step lasts $1A01 frames (the ticket), each adding (mspd * comp[angle])
// / 256 units per axis, comp = the C0/F800 sine table (see mvComp). The ticket is the actor's $1000 script speed; 92/9C
// take it from the operand. field_tick.md.
static const uint8_t* mvTab;                       // [0x400 atan32x32][0x100 face][0x140 sin]
static uint8_t mvFallback[0x640];
void CtSceneSetMoverTables(const uint8_t* blob, int len) { if (blob && len >= 0x640) mvTab = blob; }
const uint8_t* mvTables(void) {
  if (mvTab) return mvTab;
  for (int dy = 0; dy < 32; dy++)                  // fallback when ct_assets.dat lacks them:
    for (int dx = 0; dx < 32; dx++)                // formula tables (within 1 LSB of the ROM)
      mvFallback[dy * 32 + dx] = (dx | dy) ? (uint8_t)(int)floor(atan2(dy, dx) * 128.0 / CTPI + 0.5) : 0x40;
  for (int i = 0; i < 0x100; i++) mvFallback[0x400 + i] = (i < 0x20) ? 3 : (i < 0x60) ? 1 : (i < 0xA0) ? 2 : (i < 0xE0) ? 0 : 3;
  for (int i = 0; i < 0x140; i++) {
    double v = (i < 0x100 ? 127.0 : 63.5) * sin((i & 0xFF) * CTPI / 128.0);
    mvFallback[0x500 + i] = (uint8_t)((int)floor(v + 0.5) & 0xFF);
  }
  mvTab = mvFallback;
  return mvTab;
}
// Note: a second port of C0/ABA2 (the other, CtMoveDirAngle in src/oam.c, is what move.c calls and --sweepaba2 checks).
// This one takes deltas already computed in the tile domain; they must be differences of the tile BYTES (vmTileByte),
// because ABA2 subtracts 8-bit values and branches on the borrow (`LDA $F3 / SEC / SBC $F1 / BCC`).
// field_move_stale_heading.md.
int mvAngle(int dx, int dy) {               // C0/ABA2: quadrant split + 32x32 atan
  const uint8_t* T = mvTables();
  int base, fx_, fy_;
  if (dy >= 0) {
    if (dx >= 0) { base = 0x00; fx_ = dx; fy_ = dy; }
    else { base = 0x40; fx_ = dy; fy_ = -dx; }     // quadrant swaps mirror the octant
  } else if (dx < 0) { base = 0x80; fx_ = -dx; fy_ = -dy; }
  else { base = 0xC0; fx_ = -dy; fy_ = dx; }
  int sh = ((fx_ | fy_) & 0x40) ? 2 : ((fx_ | fy_) & 0x20) ? 1 : 0;   // range reduction
  int idx = (((fy_ >> sh) & 0x1F) << 5) | ((fx_ >> sh) & 0x1F);
  return (base + T[idx]) & 0xFF;
}
int mvComp(const uint8_t* T, int M, int idx) {   // signed units/frame, truncated:
  int v = T[0x500 + (idx & 0xFF)];                       // cos(a) = sin[(a+0x40) & 0xFF]: the ROM wraps the cosine
  // index mod 256. Note: the 0x140-long table's tail (0x100..0x13F) is a half-rate sine, not the cosine, and
  // must not be read here.
  return (v < 0x80) ? (M * v) >> 8 : -((M * (0x100 - v)) >> 8);  // the ROM keeps only the product's high byte
}
// The step ticket's byte. The live ticket is `sc->cycles`; the ROM's is `$1A01,X`, stored by the arms (4FD2 / 5113 /
// 52AD, C0/305D's 3092 / 30A2), the stops (`STZ $1A01,X`) and C0/A810's integrators (AA18 / AB0D, AACE, the clamp's
// zero). The port's logic never reads the byte; it is published at the same stores so the WRAM holds the ROM's value.
// field_moveto_reaim_and_snap.md.
void vmTicketPublish(CtScene* sc, int obj) {
  w8(sc->mem, 0x7E1A01 + (uint32_t)obj * 2, sc->cycles[obj]);
}
// The step issue: the velocity pair from the heading, the ticket, and the facing (`LDA $F700,X / STA $1600,X`).
// The registers are committed later by mvIssueRegs.
static void mvStartStep(CtScene* sc, int obj, int angle, int ticket, int setFace) {
  const uint8_t* T = mvTables();
  sc->mx[obj] = mvComp(T, sc->mspd[obj], angle + 0x40) / 16.0;   // X: sin[a+0x40] (cosine)
  sc->my[obj] = mvComp(T, sc->mspd[obj], angle) / 16.0;          // Y: sin[a]; 16 units = 1px
  sc->cycles[obj] = ticket > 0 ? ticket : 1;
  vmTicketPublish(sc, obj);                                      // 4FD2 / 5113 / 52AD ... STA $1A01,X
  if (setFace) vmSetFacing(sc->mem, &sc->actors[obj], obj, T[0x400 + angle]);   // 4FB5 LDA $F700,X / STA $1600,X
}
// The step issue's registers, committed once on the velocity ACFD finally publishes: $1900/$1980 (C0/AF1F/AF24), then
// the op's `JSR C0/5614`, the idle/walk/run selector every move op runs after ACFD (`anim` = 0 for op 0xA0, which has
// none).
// mvIssuePrio: ACFD's OAM priority pair (AD85-ADE8 / AE06-AE25 / AED5-AF15) on the published velocity.
// anim_rate_c98a_5614.md.
static void mvIssuePrio(CtScene* sc, int obj, int vx, int vy) {
  if (!vx && !vy) return;
  Mem* m = sc->mem;
  uint32_t x = (uint32_t)obj * 2;
  int wx = r8(m, 0x7E1800u + x) | (r8(m, 0x7E1801u + x) << 8);
  int wy = r8(m, 0x7E1880u + x) | (r8(m, 0x7E1881u + x) << 8);
  int tx = (wx + (int)(int8_t)(vx & 0xFF)) & 0xFFFF, ty = (wy + (int)(int8_t)(vy & 0xFF)) & 0xFFFF;   // AD85-AD91
  uint32_t cell = ((uint32_t)((ty >> 8) & 0xFF) << 8) | (uint32_t)((tx >> 8) & 0xFF);             // AD93-AD97
  cell &= (uint32_t)(r8(m, 0x7E1D1E) | (r8(m, 0x7E1D1F) << 8));                                     // AD99
  int p = r8(m, 0x7E0F80u + x);                                                                     // ADB6
  if (p & 0x80) {
    w8(m, 0x7E0C01u + x, (uint8_t)(((r8(m, 0x7E7040u + cell) & 0x40) >> 2) | 0x20));   // ADBD-ADC7
    w8(m, 0x7E0C00u + x, (uint8_t)(((r8(m, 0x7E7000u + cell) & 0x40) >> 2) | 0x20));   // ADCA-ADD2
  } else {
    w8(m, 0x7E0C01u + x, (uint8_t)(p & 0x30));                                            // ADDB-ADDD
    w8(m, 0x7E0C00u + x, (uint8_t)((p << 4) & 0x30));                                     // ADE2-ADE8
  }
}
static void mvIssueRegs(CtScene* sc, int obj, int anim) {
  uint32_t x = (uint32_t)obj * 2;
  int vx = (int)(sc->mx[obj] * 16.0), vy = (int)(sc->my[obj] * 16.0);
  mvIssuePrio(sc, obj, vx, vy);
  w8(sc->mem, 0x7E1900u + x, (uint8_t)(vx & 0xFF)); w8(sc->mem, 0x7E1980u + x, (uint8_t)(vy & 0xFF));
  if (anim) { CtVmMoveStepAnim(sc->mem->s, (int)x); ctAnimSyncActor(&sc->actors[obj], sc->mem->s, x); }
}
// C0/FE00 (all 256 bytes): the random angle table ACFD reads when a mover hits a solid map tile (AE27). The cursor `$F8`
// is $7E01F8 (DP = $0100), advanced first (`AE29 INC $F8 / AE2B LDX $F8 / AE2D LDA $FE00,X`); it is shared with op 0x7F
// (C0/6D09) and seeded at each load from the play clock (C0/0C70). field_f8_cursor_play_clock.md.
int mvRandAngle(Mem* m) {
  int c = (r8(m, 0x7E01F8) + 1) & 0xFF;                  // AE29 INC $F8 (8-bit: SEP #10 / M 8-bit)
  w8(m, 0x7E01F8, (uint8_t)c);
  return kRandAngle(c);                                  // AE2D LDA $FE00,X
}
// ---- C0/5B95, the object-solid test (objects only; it reads no map tile) ----
// A mover with its activation latch $0F00,X set (5B99) and collision enabled ($1C80 bit1, 5BA0) is blocked when another
// solid object sits in the box ahead. A candidate counts on its latch (5BC3), class bit 7 clear (5BD5), not itself
// (5BD7) and $1B01 bit 0 (5BDB). The gates are exported for --sweepsolid. collision.md.
int CtVmSolidMoverGate(const uint8_t* ram, int mover2) {
  if (ram[FV_OBJ_ACTIVE + mover2] == 0) return 0;                  // 5B99
  return (ram[FV_OBJ_COLLISION_FLAGS + mover2] & 0x02) != 0;                // 5BA0
}
int CtVmSolidCandGate(const uint8_t* ram, int mover2, int cand2) {
  if (ram[FV_OBJ_ACTIVE + cand2] == 0) return 0;                   // 5BC3
  if (ram[FV_OBJ_STATE + cand2] & 0x80) return 0;                 // 5BD5
  if (cand2 == mover2) return 0;                            // 5BD7
  return (ram[FV_OBJ_SOLID + cand2] & 0x01) != 0;                 // 5BDB
}
// C0/5BFA / 5C20 / 5C47 / 5C6D, the per-heading distance box: `5BE6 JSR ($5BF2,X)` picks one by `$1600,X * 2` (the
// facing byte); `$DB`/`$DD` hold the mover's $1800/$1880 (5BB1/5BB6), 12.4 fixed point (#0100 = 16.0 px). The ROM's
// three asymmetries are kept: the half-open primary axis, the first SBC's carry from `5BD7 CPX $6D`, the cross axis's C
// = 0. collision.md.
int CtVmSolidBoxAt(int mx, int my, int cx, int cy, int carry0, int heading) {
  int primaryY = (heading <= 1);                                    // 0 up / 1 down are the Y arms
  int wantPos  = (heading == 1 || heading == 3);                    // down / right require d >= 0
  int p = primaryY ? cy : cx, pm = primaryY ? my : mx;
  int q = primaryY ? cx : cy, qm = primaryY ? mx : my;
  uint16_t a = (uint16_t)(p - pm - (1 - carry0));                   // the first SBC
  if (wantPos) { if (a & 0x8000) return 0; }                        // BMI -> 5C43
  else         { if (!(a & 0x8000)) return 0;                       // BPL -> 5C43
                 a = (uint16_t)~a; }                                // EOR #FFFF
  if (a >= 0x0100) return 0;                                        // CMP #0100 / BCS -> 5C43
  uint16_t b = (uint16_t)(q - qm - 1);                              // (3): the second SBC, carry 0
  if (b & 0x8000) b = (uint16_t)~b;                                 // BPL +3 skips the EOR
  return b < 0x0100;                                                // CMP #0100 / BCS -> 5C43
}
// The WRAM form, as C0/5B95 assembles it: $DB/$DD latched from the mover at 5BB1/5BB6, the candidate read
// per iteration, and the carry from 5BD7's `CPX $6D`.
int CtVmSolidBox(const uint8_t* ram, int mover2, int cand2, int heading) {
  return CtVmSolidBoxAt(ram[MR_FIELD_OBJ_X + mover2] | (ram[MR_FIELD_OBJ_X + 1 + mover2] << 8),
                        ram[MR_FIELD_OBJ_Y + mover2] | (ram[MR_FIELD_OBJ_Y + 1 + mover2] << 8),
                        ram[MR_FIELD_OBJ_X + cand2]  | (ram[MR_FIELD_OBJ_X + 1 + cand2]  << 8),
                        ram[MR_FIELD_OBJ_Y + cand2]  | (ram[MR_FIELD_OBJ_Y + 1 + cand2]  << 8),
                        cand2 >= mover2, heading);
}
// ---- C0/5B95's scan loop ----
// 5BBD-5BCC: X starts at nobj*2, one past the last object, and the loop exits at zero, so the ROM probes the slot one
// past the array and never tests index 0 (the controller object). `pos` supplies positions; NULL reads the ROM's
// $1800/$1880. collision.md.
int CtVmSolidScan(const uint8_t* ram, int nobj, int mover2, int heading,
                  CtSolidPosFn pos, void* ctx) {
  if (!CtVmSolidMoverGate(ram, mover2)) return 0;                 // 5B99 + 5BA0
  int mx, my;
  if (pos) pos(ctx, mover2 >> 1, &mx, &my);
  else { mx = ram[MR_FIELD_OBJ_X + mover2] | (ram[MR_FIELD_OBJ_X + 1 + mover2] << 8);
         my = ram[MR_FIELD_OBJ_Y + mover2] | (ram[MR_FIELD_OBJ_Y + 1 + mover2] << 8); }
  for (int x2 = nobj * 2; x2 != 0; x2 -= 2) {                     // 5BBD start, 5BC8 DEX DEX / BNE
    if (!CtVmSolidCandGate(ram, mover2, x2)) continue;
    int cx, cy;
    if (pos) pos(ctx, x2 >> 1, &cx, &cy);
    else { cx = ram[MR_FIELD_OBJ_X + x2] | (ram[MR_FIELD_OBJ_X + 1 + x2] << 8);
           cy = ram[MR_FIELD_OBJ_Y + x2] | (ram[MR_FIELD_OBJ_Y + 1 + x2] << 8); }
    if (CtVmSolidBoxAt(mx & 0xFFFF, my & 0xFFFF, cx & 0xFFFF, cy & 0xFFFF, x2 >= mover2, heading))
      return 1;
  }
  return 0;
}
// Note: the positions are the committed $1800/$1880, not the live sc->fx/fy: the ROM's nine `JSR C0/5B95` sites run
// inside the event VM (C0/00C4), and $1800/$1880 are written only by C0/A810's integrate arms, later (C0/00D3).
// CtSceneTick runs the scheduler before the integrate and the commit, so the bytes hold what the ROM has there.
// collision.md.
int npcSolidTile(const CtScene* sc, int obj, int heading) {
  return CtVmSolidScan(((Mem*)sc->mem)->s, sc->nobj, obj * 2, heading, NULL, NULL);
}
// C0/5281 (the shared op 0x94/0xB5/0xB6 move body): if a solid object blocks the direct heading, rotate it
// +0x30 once and go on: the mover does not search further and does not stall. No map check in this path.
// Liveness counters for the object-solid path (--sweepsolid checks what C0/5B95 decides, these that the engine
// reaches it): CtSceneSolidLive reports them, `field-solid-liveness` pins them.
int gMvaCalls = 0, gMvaGated = 0, gSolidHit = 0;
static int npcMoveAngle(const CtScene* sc, int obj, int angle) {
  // C0/5B95's head, both gates: an unactivated (off-camera) mover does not consult the object plane at all
  // (5B99's BNE falls to 5B9E CLC / RTS).
  gMvaCalls++;
  if (!CtVmSolidMoverGate(((Mem*)sc->mem)->s, obj * 2)) { gMvaGated++; return angle; }
  const uint8_t* T = mvTables();
  int f = T[0x400 + angle];                                        // 0 up,1 down,2 left,3 right
  { int hit = npcSolidTile(sc, obj, f); if (hit) { gSolidHit++; angle = (angle + 0x30) & 0xFF; } }
  return angle;
}
// Op 0xA1's C0/5B95 (51F4): 51F1's `JSR C0/ABA2` is followed at once by the solid test, with no `LDA $F700,X / STA
// $1600,X` between them, so the scan runs against the facing the object already had, and a hit nudges only the heading
// ($01EE += $30, no facing write). The other move ops set $1600 from the heading first (4FB5, 50F9), which is what
// npcMoveAngle's `T[0x400 + angle]` stands for.
static int npcMoveAngleStale(const CtScene* sc, int obj, int angle) {
  gMvaCalls++;
  if (!CtVmSolidMoverGate(((Mem*)sc->mem)->s, obj * 2)) { gMvaGated++; return angle; }
  int f = r8(sc->mem, 0x7E1600u + (uint32_t)obj * 2) & 3;           // the stale $1600,X
  if (npcSolidTile(sc, obj, f)) { gSolidHit++; angle = (angle + 0x30) & 0xFF; }   // 51F9-51FE
  return angle;
}
// Entries to the object-solid path, how many the C0/5B95 head gated away, and how many deflected.
int CtSceneSolidLive(int* gated, int* deflected) {
  if (gated) *gated = gMvaGated; if (deflected) *deflected = gSolidHit; return gMvaCalls;
}
// Does the current step land on a solid map tile? C0/AD81-ADB4: the tile under the position the step would reach, under
// the map's masks $1D1E / $1D1F (AD93-AD9E), `LDA $7E7040,X / BMI ->AE27`; the random angle's retry tests its own
// landing the same way (AEB7-AEE1 -> AF27). Only a zero velocity skips it (AD5F-AD73). `staleX` = the retry's stale $DE
// high byte (AEA7: -16 px or 0). field_mover_wall_masks.md.
static int mvCrossesSolid(const CtScene* sc, int obj, double staleX) {
  if (sc->mx[obj] == 0 && sc->my[obj] == 0) return 0;                 // AD5F-AD73 / AEA7-AEA9 -> AF18
  double nfx = sc->fx[obj] + sc->mx[obj] + (sc->mx[obj] == 0 ? staleX : 0), nfy = sc->fy[obj] + sc->my[obj];
  int col = (int)floor(nfx) >> 4, row = (int)nfy >> 4;
  int mc = r8(sc->mem, 0x7E1D1E), mr = r8(sc->mem, 0x7E1D1F);
  if (mc && mr) { col = col & 0xFF & mc; row = row & 0xFF & mr; }      // AD99 AND $1D1E
  return sc->tileSolid(sc->tileCtx, col, row);                        // ADA8-ADB4 / AED5-AEE1
}
// $1600,X is the facing; the drain's frame lookup (C0/CBA4, CtFieldFrameLookup) reads it from the image. Every ROM
// facing writer is a `STA $1600,X` (the facing ops, the move family's `LDA $F700,X / STA $1600,X` at issue, the
// face-object ops), so the C field and the byte are written together here.
void vmSetFacing(Mem* m, CtVmActor* a, int obj, int fac) {
  a->facing = fac & 3;
  w8(m, 0x7E1600u + (uint32_t)obj * 2, (uint8_t)(fac & 3));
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
// C0/568B, the move-op family's arrival / decline exit: with $1780,X = 0 (the script does not own the anim) and $1680,X
// != 0 it forces the auto anim idle (569A: $1680,X = 0, STZ $1681,X / $1601,X). Called from the seven move-op exits
// C0/4E85 4F9C 502D 50DB 5273 53BB 54A8 (anim_rate_c98a_5614.md).
static void mvForceIdle(CtScene* sc, int obj) {
  uint32_t x = (uint32_t)obj * 2;
  if (r8(sc->mem, 0x7E1780 + x) != 0) return;                       // 568D-5692
  if (r8(sc->mem, 0x7E1680 + x) == 0) return;                       // 5693-5698
  w8(sc->mem, 0x7E1680 + x, 0); w8(sc->mem, 0x7E1681 + x, 0); w8(sc->mem, 0x7E1601 + x, 0);   // 569A-56A2
  ctAnimSyncActor(&sc->actors[obj], sc->mem->s, x);
}
// C0/5265-5271 + C0/527B: the `$1C81,X` bit-1 arm of the move-toward-actor body (C0/5228; ops 0x94/0x95, 0xB5/0xB6):
// once adjacent, C0/30B3 steps one pixel on both axes toward the target's pixel and arms $1A01 = $7F0B00 = 1. Returns 1
// = still snapping, 0 = aligned.
// C0/305D, the $1C81 bit-0 arrival snap (C0/4F90, 50CF, 501E, 5158, 51DC): a diagonal 1 px step to the tile's
// centre-bottom, ticket 1; returns 1 = stepped, 0 = there. field_moveto_reaim_and_snap.md.
static int mvArriveSnap305D(CtScene* sc, int obj, int anim) {
  uint32_t x = (uint32_t)obj * 2;
  // The two tests read the position's low byte only (`LDA $1800,X / AND #F0 / CMP #80`, `LDA $1880,X / AND #F0 /
  // CMP #F0`): the pixel inside the tile, 8 = the centre, 15 = the bottom. X: 3079 BCS -> F0 (-1 px) above, 10 below.
  // Y: 3099 BCS never takes below F0, so +1 px.
  int nx = ((int)floor(sc->fx[obj] * 16.0)) & 0xF0, ny = ((int)floor(sc->fy[obj] * 16.0)) & 0xF0;
  int dix = (nx == 0x80) ? 0 : (nx > 0x80 ? -1 : 1), diy = (ny == 0xF0) ? 0 : 1;
  // The snap publishes its own velocity: 305F / 3062 `STZ $1900,X / STZ $1980,X` first (so an aligned object leaves
  // 00 / 00), then 307B / 3082 `LDA #10` or `#F0 / STA $1900,X` and 309B `LDA #10 / STA $1980,X`.
  w8(sc->mem, 0x7E1900u + x, dix ? (dix > 0 ? 0x10 : 0xF0) : 0x00);
  w8(sc->mem, 0x7E1980u + x, diy ? 0x10 : 0x00);
  if (!dix && !diy) return 0;
  sc->mx[obj] = dix ? (dix > 0 ? 1 : -1) : 0;    // 307B/3082
  sc->my[obj] = diy ? (diy > 0 ? 1 : -1) : 0;    // 309B/30A7, the same visit
  sc->cycles[obj] = 1; sc->hasTask[obj] = 1;     // 3092/30A2 `LDA #01 / STA $1A01,X` + SEC
  vmTicketPublish(sc, obj);
  // ...and ops 0x96 / 0x97 / 0x9A re-select the animation on it before they yield (4F9A `BCS ->4FA5 JSR C0/5614`, 50D9
  // -> 50E4, 5028 -> 5037): a diagonal snap is 10 + 10 = $20, the selector's RUN for a character below 4 (C0/5647 /
  // 5671), a straight one $10, the walk. Ops 0xA0 / 0xA1 yield with no selector (5162 -> 516A, 51E6 -> 51EE).
  if (anim) { CtVmMoveStepAnim(sc->mem->s, (int)x); ctAnimSyncActor(&sc->actors[obj], sc->mem->s, x); }   // (THE SNAP'S ANIM)
  return 1;
}
static int mv30B3Arm(CtScene* sc, int obj, int tgtObj, int anim) {
  uint32_t x = (uint32_t)obj * 2;
  uint8_t* r = sc->mem->s;                                   // the flat 128 KB image move.c indexes
  int t2 = tgtObj * 2;
  w8(sc->mem, 0x7E01E9, t2); w8(sc->mem, 0x7E01EA, t2 >> 8); // 5237 STX $E9 (16-bit); 30B3 reads it
  if (!CtVmMoveSnap30B3(r, (int)x)) return 0;                // 526E JSR C0/30B3; CLC = already aligned
  w8(sc->mem, 0x7E1900u + x, r[FV_OBJ_VEL_X + x]);                 // re-store the pair 30B3 published so the
  w8(sc->mem, 0x7E1980u + x, r[FV_OBJ_VEL_Y + x]);                 //   write mask claims those bytes as ours
  sc->mx[obj] = (double)(int8_t)r[FV_OBJ_VEL_X + x] / 16.0;        // $1900/$1980 are 1/16 px -> px/frame
  sc->my[obj] = (double)(int8_t)r[FV_OBJ_VEL_Y + x] / 16.0;
  sc->cycles[obj] = r[FV_OBJ_STEP_TICKET + x];                           // 3121/3137/314B  LDA #01 / STA $1A01,X
  sc->b00[obj] = r[FV_OBJ_STEP_FREE + x];                             // 3124/313A/314E  STA $7F0B00,X, positive,
  sc->hasTask[obj] = 1;                                      //   so AA07 free-integrates this one step
  if (anim) {                                                // 527B / 53C4 JSR C0/5614 (the walk);
    CtVmMoveStepAnim(r, (int)x);                             //   0x9E/0x9F's 5319 -> 5323 goes straight to TYX / CLC
    ctAnimSyncActor(&sc->actors[obj], r, x);
  }
  return 1;
}
// CT_MVTRACE=<obj>: one line per moveOp visit and per integration step, for one object. The mover's live state
// (fx/fy px, mx/my px/frame, the cycles ticket, hasTask, mspd) lives in CtScene, not in WRAM, so the
// $1A00/$1A01/$7F0B00 bytes of a CT_DUMPWRAM image do not show it.
int CtVmMoveTrace(CtScene* sc, int obj, int op, int addr, const char* where);
int CtVmMoveTrace(CtScene* sc, int obj, int op, int addr, const char* where) {
  static int t = -2;
  if (t == -2) { const char* e = getenv("CT_MVTRACE"); t = e ? atoi(e) : -1; }
  if (t < 0 || t != obj) return 1;
  printf("mv[%d] %-7s op=%02X @%04X cyc=%d task=%d mspd=%02X mode=%02X b00=%d pos=(%.2f,%.2f) "
         "v=(%.3f,%.3f) moveAnim=%d c1C81=%02X\n",
         obj, where, op, addr, sc->cycles[obj], sc->hasTask[obj], sc->mspd[obj], sc->mode[obj],
         sc->b00[obj], sc->fx[obj], sc->fy[obj], sc->mx[obj], sc->my[obj],
         sc->actors[obj].moveAnim, sc->c1C81[obj]);
  return 1;                                          // always true: it is a probe inside an `if`
}

// An object no script placed keeps `$1800,X` / `$1880,X` = FF00 (C0/57CE's fill), and the ROM's movers have no "not
// placed" exit: the chase ops B5 / B6 (C0/3546 / 354F) run C0/5215 on it, walling at tile (FF, FF) and drawing from
// C0/AE27. gUnplMover marks such a mover for the integrator (the ticket's countdown); it is not drawn, touched or
// collided. field_mover_wall_masks.md.
uint8_t gUnplMover[64];
int moveOp(CtScene* sc, int obj, int addr, uint8_t op) {   // 1 = yield, 0 = complete
  CtVmActor* a = &sc->actors[obj]; const uint8_t* B = sc->body; Mem* m = sc->mem;
  CtVmMoveTrace(sc, obj, op, addr, "enter");
  if (obj < 64) gUnplMover[obj] = 0;
  if (!a->hasPos) {
    if (!(op == 0xB5 || op == 0xB6) || obj >= 64) return 0;
    sc->fx[obj] = r16(m, 0x7E1800 + (uint32_t)obj * 2) / 16.0;      // the words the init left (C0/5239-5240 read them)
    sc->fy[obj] = r16(m, 0x7E1880 + (uint32_t)obj * 2) / 16.0;
    gUnplMover[obj] = 1;
  }
  if (sc->cycles[obj] > 0) return 1;               // a step is in flight ($1A01) -> yield
  // The anim/facing layer, per handler (move.c's ctVmMoveActorOp flags): 0xA0 (C0/5129), 0xA1 (C0/5191) and
  // 0x9E/0x9F (C0/52C0/54F5) write no facing ($F700 -> $1600), run no C0/5614 and take no C0/568B.
  int animLayer = !(op == 0xA0 || op == 0xA1 || op == 0x9E || op == 0x9F);
  // The pair 0x98/0x99 (C0/534A / C0/550E) opens with op 0x92's $1A80 head: once a step was issued, the first
  // visit whose ticket is spent completes the op (534C-535C: `STZ $1A80,X`, IP += 3, no C0/568B on this arm),
  // one aimed step of the script's own length with no re-aim. hasTask is the latch, as for 0x92.
  if ((op == 0x98 || op == 0x99) && sc->hasTask[obj]) { sc->hasTask[obj] = 0; return 0; }
  // Op 0x9A (C0/4FEA): the same head, `LDA $1A80,X / BEQ / LDA $1A01,X / BEQ ->502A`, one step of the script's fourth byte (5064-5071
  // `STA $1A01,X / STA $7F0B00,X`), then 502A `STZ $1A80,X / JSR C0/568B`. MEASURED, leg 122 (loc 1A7's obj 19, `9A 07 09 0C`): 12 frames
  // and on to its `AD`; as a walk to the tile it took the whole way in one go.
  if (op == 0x9A && sc->hasTask[obj]) { sc->hasTask[obj] = 0; mvForceIdle(sc, obj); return 0; }
  // C0/5614 (JSR'd at step issue by the tile move family, not by 0xA0 or the vector moves 0x9C/0x9D at
  // C0/4EC7/4F0A): re-selects the anim mode. A mode-3 shape (op 0xAC) is promoted (C0/5620): held index $FF
  // (animIndex < 0) -> auto walk (mode 0), else its held animeset (mode 1). Modes 0/1/2 are left as they are.
  if (animLayer && op != 0x9C && op != 0x9D && a->animMode == 3) { a->animMode = (a->animIndex < 0) ? 0 : 1; a->animGen++; }
  if (op == 0x92 || op == 0x9C || op == 0x9D) {    // vector move: one step of operand frames
    if (sc->hasTask[obj]) { sc->hasTask[obj] = 0; sc->vecMove[obj] = 0; mvForceIdle(sc, obj); return 0; }   // C0/4E85 JSR C0/568B
    // Op 0x9D (C0/4F0A) reads both operands as local-var indices: angle = var[op1], frames/ticket = var[op2]
    // (4F47 `LDA $7F0200,(op2*2) / STA $1A01`). Ops 0x9C/0x92 take both as literals.
    int angle  = (op == 0x9D) ? r8(m, LOC + B[addr + 1] * 2) : B[addr + 1];
    int frames = (op == 0x9D) ? r8(m, LOC + B[addr + 2] * 2) : B[addr + 2];
    // ...and only op 0x92 re-anims: of the thirteen `JSR C0/5614` sites (4EC0 4FA5 4FE3 5037 507D 50E4 5122 527B
    // 52B9 53C4 5409 54B0 54EE), 4EC0 is inside 0x92's body (C0/4E73) and none lies in 4EC7..4FA4, the bodies of
    // 0x9C (C0/4EC7) and 0x9D (C0/4F0A). So the vector moves never re-select the anim, in WRAM or in the C mirror.
    { int rip = addr + sc->header;                           // 4EBB / 4F01 / 4F58 STY $C7 (16-bit) before JSR C0/ACFD:
      sc->mem->s[FV_SCRIPT_IP_SPILL] = (uint8_t)rip; sc->mem->s[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(rip >> 8); }   //   the op's own IP
    mvStartStep(sc, obj, angle, frames, op == 0x92); mvIssueRegs(sc, obj, op == 0x92);   // only 92 sets the facing
    sc->b00[obj] = -128;                                    // vector ops arm $7F0B00 = #80 (4EFA): negative, so
                                                            // AA07 free-integrates every frame (no clamp) and the
                                                            // whole operand distance slides across tiles.
    sc->vecMove[obj] = (op == 0x9C || op == 0x9D);          // slide with the idle pose (no walk cycle)
    sc->hasTask[obj] = 1; return 1;                         // 9C/9D keep the facing (their handlers have
                                                            // no $F700 -> $1600)
  }
  sc->vecMove[obj] = 0;                                     // any tile-move family op re-anims (walk)
  int dtx, dty;                                    // target-tile family: re-aim per visit
  // C0/3546 / C0/354F, ops B5 / B6: `STY $E3` (the op's IP, 16-bit) before `JSR C0/5215` / `JSR C0/5410`, whose `LDX $E3`
  // hands it back -- the call ops' scratch word, overwritten (reqScratch).
  if (op == 0xB5 || op == 0xB6) { w8(sc->mem, 0x7E01E3, addr & 0xFF); w8(sc->mem, 0x7E01E4, (addr >> 8) & 0xFF); }
  int tgtObj = -1;                                 // the object the 0x94/0x95/0xB5/0xB6 arm resolved,
                                                   // kept for op 0x95's join branch further down
  if (op == 0x94 || op == 0x95 || op == 0xB5 || op == 0xB6 ||   // 0x94/0xB5 (C0/5215) = toward object[op/2];
      op == 0x9E || op == 0x9F || op == 0x98 || op == 0x99 ||   //   + 0x9E/0x9F (C0/52C0/54F5), 0x98/0x99 (C0/534A/550E)
      op == 0x8F) {                                             //   + 0x8F (C0/5429, 543C LDA $97,X)
    // Target resolution, as move.c's ctVmMoveActorOp has it (field_party_slot_table.md): 0x94 / 0xB5 (C0/5215) take the
    // target's object offset (5223 `LDA $7F2001,X / TAX`); 0x95 / 0xB6 (C0/5410) go through the party-slot table $0197 +
    // operand (5423 `LDA $97,X`; 0x80 = an empty slot). The operand is the already-doubled slot index.
    int off = (op == 0xB6 || op == 0x95 || op == 0x9F || op == 0x99 || op == 0x8F) ? vmSlotTarget(m, op, B[addr + 1]) : B[addr + 1];
    // C0/5228: `LDA $1100,X / BMI ->5273`, the target's move-mode bit 7 declines the whole move.
    // Note: not an "is the slot empty" test. With an empty slot's 0x80 the read aliases to $7E:1180 (object 0's
    // IP low byte), and the move declines only when that byte is negative. Kept as the ROM indexes it.
    if (r8(m, 0x7E1100 + off) & 0x80) {           // -> C0/5273's JSR C0/568B; 0x9E/0x9F's 52D6 -> 531E is a bare
      sc->hasTask[obj] = 0;                        //   `TYX` (nothing called, nothing written); 0x98/0x99's 536E ->
      if (animLayer) mvForceIdle(sc, obj);         //   53B6 also clears self's $1A80 (hasTask) before 53BB's 568B
      return (op == 0xB5 || op == 0xB6) ? 1 : 0;
    }
    int t = off / 2;
    // Port-only bounds guard (not in the ROM), so a malformed script cannot index off the actor array.
    if (t >= sc->nobj || !sc->actors[t].hasPos) { sc->hasTask[obj] = 0; return (op == 0xB5 || op == 0xB6) ? 1 : 0; }   // port-only guard: no ROM exit here
    tgtObj = t;
    // 522D-5235 `LDA $1801,X / STA $F2 / LDA $1881,X / STA $F3` (and 52D8 / 5370 / 5444 for 0x9E / 0x98 / 0x8F): the
    // target's tile bytes from WRAM, as the pass found them. The lead moves in A810, after the pass; the host's new
    // position is already in sc->fx, so the C position would be a frame early.
    dtx = r8(m, 0x7E1801 + (uint32_t)off); dty = r8(m, 0x7E1881 + (uint32_t)off);
  } else if (op == 0x96 || op == 0xA0 || op == 0x9A) { dtx = B[addr + 1]; dty = B[addr + 2]; }   // 0x9A: C0/4FFB-5006, the operands themselves (leg 116, 195's guards)
  else { dtx = r8(m, LOC + B[addr + 1] * 2); dty = r8(m, LOC + B[addr + 2] * 2); }
  // 4F7C `LDA $1801,X / STA $F0 / LDA $1881,X / STA $F1` (0x96; the same in 50B9, 5006, 5144, 51C8 and the pair's 5237):
  // the mover's own tile BYTES. Arrival (`CMP $F3` / `CMP $F2`), the adjacency and ABA2's heading all work on them, the
  // coordinate's wrap included. field_move_stale_heading.md.
  int atx = vmTileByte(sc->fx[obj]), aty = vmTileByte(sc->fy[obj]);
  // The chase (B5/B6, C0/5215) moves only while farther than one tile; once adjacent it stops but stays
  // perpetual (it never advances the script).
  int dxr = atx - dtx, dyr = aty - dty;
  // C0/5228's arrival test, adjacency: a wrap-exact 8-bit compare per axis, 5245-5252 (Y) and 5254-5263 (X),
  // both `CMP / INC A / CMP / DEC A DEC A / CMP` on the tile bytes $1801/$1881 (not a signed |d| <= 1).
  int _sxb = atx & 0xFF, _syb = aty & 0xFF, _txb = dtx & 0xFF, _tyb = dty & 0xFF;
  int adj = ((_syb == _tyb) || (((_syb + 1) & 0xFF) == _tyb) || (((_syb - 1) & 0xFF) == _tyb)) &&
            ((_sxb == _txb) || (((_sxb + 1) & 0xFF) == _txb) || (((_sxb - 1) & 0xFF) == _txb));
  if (op == 0x94 || op == 0x95 || op == 0x9E || op == 0x9F || op == 0x98 || op == 0x99) {   // move-toward-actor (C0/5215) / -toward-party-slot (C0/5410,
    // which BRLs into 5228 at 5426): one body, one arrival rule. It halts as soon as the two tiles are adjacent,
    // and C0/5273 then does INX INX + SEC: it advances past the op (the runner C0/5A93 commits X on SEC). So both
    // complete; 0xB5/0xB6 share the body but loop forever. (0x94 is C0/5215 by the jump table, which falls into
    // 5228; the exact-tile rule below belongs to 0x96/0x97/0xA0.)
    if (adj) {
      // C0/5265: with $1C81 bit1 set, do not stop a tile short: C0/30B3 walks onto the target's exact pixel,
      // 1 px per visit.
      if ((sc->c1C81[obj] & 2) && mv30B3Arm(sc, obj, tgtObj, animLayer)) return 1;   // 5267-5271 + 527B ($1A80 kept)
      sc->hasTask[obj] = 0; if (animLayer) mvForceIdle(sc, obj); return 0;   // 5273 / 53B8-53BB; 0x9E/0x9F: 531E TYX
    }
  } else if (op == 0x8F) {
    // C0/5429: toward a party member until adjacent (5462-547A) or inside the camera window (547C-54A4, the box op 0x28
    // uses); either ends in `JSR C0/568B` and IP += 2. The only member with no $1C81 test and no snap. Otherwise 54B6-54EE
    // issue a step like 0x94's. field_moveto_reaim_and_snap.md.
    if (adj) { sc->hasTask[obj] = 0; mvForceIdle(sc, obj); return 0; }
    int bx = (atx - (r8(m, 0x7E1D0A) >> 1)) & 0xFF, by = (aty - (r8(m, 0x7E1D0E) >> 1)) & 0xFF;
    if (bx >= 0x02 && bx <= 0x0D && by >= 0x02 && by <= 0x0C) { sc->hasTask[obj] = 0; mvForceIdle(sc, obj); return 0; }
  } else if (op == 0xB5 || op == 0xB6) {           // chase: stop once adjacent, stay perpetual; C0/3546 forces
    if (adj) {                                     // CLC after the JSR (3548) so the inner INX INX never lands
      if ((sc->c1C81[obj] & 2) && mv30B3Arm(sc, obj, tgtObj, 1)) return 1;   // 5267-5271 bit-1 arm is theirs too
      sc->hasTask[obj] = 0; mvForceIdle(sc, obj); return 1;   // C0/5273 JSR C0/568B
    }
  } else if (op == 0xA0) {                          // keep-facing pace (Mom's cooking).
    // Arrival is tile-index equality (C0/5129, 5144-5152; disasm/notes/field_touch_preempt.md sec. 2): `dxr`/`dyr` above.
    // With $1C81 bit 0 clear (5158) the op completes, IP += 3 (5164); with it set, 515F JSR C0/305D steps the object onto
    // the tile's centre-bottom a visit at a time first (5162 BCS ->516A, no re-anim).
    double cx = dtx * 16 + 8, cy = dty * 16 + 8;
    double dpx = cx - sc->fx[obj], dpy = cy - sc->fy[obj];
    if (dxr == 0 && dyr == 0) {                      // op 0xA0's arrival (C0/5184): not a C0/568B site
      if ((sc->c1C81[obj] & 1) && mvArriveSnap305D(sc, obj, 0)) return 1;   // 5158-5162 -> 516A
      sc->hasTask[obj] = 0; return 0;
    }
    // Not arrived: the common path below issues the step, as C0/516D-518D does: 516D JSR C0/ABA2 (the heading from
    // the tile delta, as --checkdir checks CtMoveDirAngle), 5170 JSR C0/5B95 against the facing the object already
    // has (no $F700 -> $1600 here: animLayer = 0) with the +$30 nudge, 517C-5184 `LDA $1000,X / STA $1A01,X /
    // STA $7F0B00,X`, 518A JSR C0/ACFD (the wall bounce included), and no C0/5614.
    (void)dpx; (void)dpy;
  } else if (dxr == 0 && dyr == 0) {               // reached the target tile (0x96/0x94/local)
    // C0/4F90 (0x96) and C0/50CF (0x97) `LDA $1C81,X / BIT #01 / BEQ / JSR C0/305D / BCS`: bit 0, not != 0.
    // 0x97 is 0x96 with the two operands read through the scene vars; from 50B9 its bytes are 0x96's.
    if ((op == 0x96 || op == 0x97 || op == 0x9A) && (sc->c1C81[obj] & 1)) {   // (0x9A: 501E-5028)
      if (mvArriveSnap305D(sc, obj, 1)) return 1;   // 4F97 / 50D6 JSR C0/305D / BCS -> JSR C0/5614, TYX / CLC
    }
    if (op == 0xA1) {                              // C0/5191 = 0x97 without the anim/facing layer (as move.c):
      if ((sc->c1C81[obj] & 1) && mvArriveSnap305D(sc, obj, 0)) return 1;   // 51DF / 51E3 -> 51EE, no 5614
      sc->hasTask[obj] = 0; return 0;              // 51E8 INX x3 / SEC -- and no JSR C0/568B
    }
    sc->hasTask[obj] = 0; mvForceIdle(sc, obj); return 0;   // aligned (or snap off) -> complete: C0/4F9C JSR C0/568B, then the SEC exit
  }
  // Op 0x96/0x97 (C0/4F61), first visit of a move (hasTask == 0): the not-arrived path sets the facing (4FAB JSR C0/ABA2,
  // 4FB5), runs C0/5B95 (4FBD), arms the ticket (4FD2), issues the velocity (4FE0 JSR C0/ACFD), re-anims (4FE3) and yields
  // (4FE8 CLC), all on one visit; the integrate runs later in the same tick (C0/00C4 -> C0/00D3).
  // field_moveto_reaim_and_snap.md.
  if ((op == 0x96 || op == 0x97 || op == 0x9A) && !sc->hasTask[obj]) {
    vmSetFacing(sc->mem, a, obj, mvTables()[0x400 + mvAngle(dtx - atx, dty - aty)]);   // 4FB5
    sc->moveAngle[obj] = mvAngle(dtx - atx, dty - aty);   // store the heading for the integration visits
    sc->hasTask[obj] = 1;
  }
  // ACFD's per-step velocity decision: aim at the target; if that crosses into a wall, try one random angle (AE27, $FE00
  // via $F8); if that also walls, stall this step (AF27). Op 0x96 re-aims on every step issue from the tile delta
  // (4F7C-4FAB JSR C0/ABA2; C0/4F61 caches no heading). field_moveto_reaim_and_snap.md.
  int _ang;
  { _ang = mvAngle(dtx - atx, dty - aty); sc->moveAngle[obj] = _ang; }   // 4FAB, every issue
  _ang = animLayer ? npcMoveAngle(sc, obj, _ang) : npcMoveAngleStale(sc, obj, _ang);   // 0xA1 51F4 / 0x9E 5329: the old facing
  // Ticket = $1000,X (the object's cadence): op 0x87 sets it (moveAnim); a PC's load sets 1 (C0/42D7).
  // `LDA $1000,X / STA $1A01,X` (4FD2, 5113): the whole byte, the pause bit with it. An object op 0x0B paused in the pass that still
  // visits it goes on for $80 + its period. MEASURED, leg 116 (loc 199): a guard's touch runs `0B 16` before obj 11's visit, its shot
  // flies on at the last velocity for 74 frames, up to the fight.
  int _tk = (a->moveAnim > 0 ? a->moveAnim : 1) | (a->cadPause ? 0x80 : 0);  /* $1000,X cadence; default 1 (C0/42D7) */
  if (op == 0x9A) _tk = B[addr + 3];                 // 5064-5068: the script's fourth byte
  if (op == 0x98 || op == 0x99) _tk = B[addr + 2];   // 53F4: the pair's ticket is the script byte
  if (op == 0x96 || op == 0x97 || op == 0x9A || op == 0xA0 || op == 0xA1) {   // 4FDE / 511D / 5078 / 5188 / 520C STY $C7
    int rip = addr + sc->header;                       // (16-bit) before JSR C0/ACFD, which clobbers Y: the op's own IP
    sc->mem->s[FV_SCRIPT_IP_SPILL] = (uint8_t)rip; sc->mem->s[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(rip >> 8);
  }
  mvStartStep(sc, obj, _ang, _tk, animLayer);
  CtVmMoveTrace(sc, obj, op, addr, "issued");
  if (sc->collMap[obj] && sc->tileSolid && mvCrossesSolid(sc, obj, 0)) {
    double staleX = sc->mx[obj] < 0 ? -16.0 : 0.0;                             // $DE as the first test left it
    _ang = mvRandAngle(m);                                                      // AE27-AE2D: the $7E01F8 cursor,
    mvStartStep(sc, obj, _ang, _tk, 0);                                         // 8-bit -> $FE00. setFace=0: the map bounce
    if (mvCrossesSolid(sc, obj, staleX)) {                                              // sets velocity only (C0/ACFD has no
      // $1600 write). AF27 stall: `STZ $DB / STZ $DD` -> AF18, zero velocity published, then 5614 -> idle. The ticket the
      // op stored before ACFD (4FD2 / 5113 / 52AD / 53FA) stands, so the step is the ticket's frames at zero velocity:
      // C0/A810 counts it down (AA18 / AB0D). field_mover_wall_masks.md.
      sc->mx[obj] = 0; sc->my[obj] = 0;
    }
  }
  // The step issue arms $7F0B00 with the ticket ($1000,X into both $1A01 and $7F0B00: C0/4FDA, 5071 / 5119, 52B0 / 54E5).
  // Positive = AA07 free-integrates the issue frame, then clears it, so the following frames clamp at the next tile edge.
  // Whether the clamp applies is the object's $1100 move mode (sc->mode[]), not who issued the move.
  // field_moveto_reaim_and_snap.md.
  sc->b00[obj] = (op == 0x94 || op == 0x95 || op == 0x96 || op == 0x97 || op == 0xA0 || op == 0xA1 || op == 0xB5 || op == 0xB6 ||
                  op == 0x9E || op == 0x9F || op == 0x98 || op == 0x99 || op == 0x8F || op == 0x9A) ? (int)(int8_t)sc->cycles[obj]   /* signed: a paused object's $84 is free */
               : 0;
  mvIssueRegs(sc, obj, animLayer);                             // the velocity ACFD published, then JSR C0/5614 (not A0/A1/9E/9F)
  sc->hasTask[obj] = 1; return 1;                              // A0 keeps its facing (no $F700 -> $1600)
}

// The call ops' direct-page scratch (D = $0100): every body that installs or queues a call leaves the target's $7F0580
// slot in $E1 and the function's pointer index in $E3 (op 02/05 C0/5FEB-6015 and 603E-6062, op 03/06 C0/60B4-60DE, op
// 04/07 C0/6150-617A). The overworld reads the word at $01E2 back (world.c owBg3WaveTick). call_wait_latch_preempt.md.
void reqScratch(CtScene* sc, int op, int tgt, int pr) {
  uint32_t X = (uint32_t)tgt * 2;
  if (r8(sc->mem, 0x7E1C01 + X)) return;                         // 5FC3 / 608B / 6127 BNE
  if (tgt < 0 || tgt >= sc->nobj) return;
  if (sc->mode[tgt] & 0x80) return;                              // 5FC8 / 6090 / 612C `$1100,X` BMI
  if (sc->actors[tgt].cadPause) return;                          // 5FCD / 6095 / 6131 `$1000,X` BMI
  int d9 = sc->st[tgt].prio;                                     // `$1C00,X` = $D9 (the port keeps it here, not in WRAM)
  if (pr == d9) return;                                          // 5FE7 / 60B0 / 614C BEQ
  int queues = (op == 0x02 || op == 0x05);
  if (pr > d9 && !queues) return;                                // 60B2 / 614E BCS: the wait
  int e1 = (pr < d9 ? d9 : pr) * 0x80 + (int)X;
  w8(sc->mem, 0x7E01E1, e1 & 0xFF); w8(sc->mem, 0x7E01E2, (e1 >> 8) & 0xFF);
  if (pr > d9 && (r8(sc->mem, 0x7F0580 + (uint32_t)e1) | r8(sc->mem, 0x7F0581 + (uint32_t)e1))) return;   // 6053 BNE
  int e3 = (int)(X & 0xFF) << 4;
  w8(sc->mem, 0x7E01E3, e3 & 0xFF); w8(sc->mem, 0x7E01E4, (e3 >> 8) & 0xFF);
}
