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
static void ctFollowerAnimArm(CtScene* sc, int o, int cur, int advanced) {
  uint8_t* w = sc->mem->s; int y = o * 2;
  const uint8_t* rom = gRomImg; int romLen = (int)gRomImgLen;
  w[0x01E5] = 0;                                              // 9ED1 / 9F20 / 9F6F  STZ $E5
  if (!rom || romLen < 0x10000) { static int once; if (!once++) fprintf(stderr, "[fol] no ROM image: C0/9F6F's anim arm cannot run\n"); return; }
  int shape = w[0x10F00 + cur];                               // LDA $7F0F00,X
  if (advanced) {
    if (shape != 0 && (shape & 0x04)) {                       // 9ED9 BEQ ->9EFC / 9EDB BIT #04 / BNE ->9EE1
      if (w[0x10D80 + cur] == 0) { w[0x1681 + y] = 0; w[0x1601 + y] = 0; return; }   // 9EE1-9EE5 -> 9EF1-9EFB
      CtAnimModeSet(w, y, 0x1B); return;                      // 9EE7-9EEE: fold, CMP #18, BRL ->A254 (unconditional)
    }
    int bx = w[0x10D00 + cur];                                // 9EFC LDA $7F0D00,X
    if (bx & 0x80) bx = ((bx ^ 0xFF) + 0x21) & 0xFF;          // 9F00 BPL / 9F02 EOR #FF / CLC / ADC #21
    int sh = (bx >> 3) & 0xFF; w[0x01DB] = (uint8_t)sh;       // 9F07 LSR x3 / 9F0A STA $DB (advance: the pre-adjust pair)
    int by = w[0x10D80 + cur];                                // 9F0C LDA $7F0D80,X
    if (by & 0x80) by = ((by ^ 0xFF) + 0x21) & 0xFF;          // 9F10 BPL / 9F12 EOR #FF / CLC / ADC #21
    CtAnimDispatch9FF7(w, rom, romLen, y, (by | sh) & 0x7E);  // 9F17 ORA $DB / AND #7E / TAX / JSR ($9FF7,X)
    return;
  }
  if (shape == 0) { CtAnimDispatch9FF7(w, rom, romLen, y, 0); return; }   // 9F75 BEQ ->9FF2 = slot 0 = LDX $6D / BRL ->A1E9
  if (shape & 0x04) {                                         // 9F77 BIT #04 / 9F79 BNE ->9FD3
    int d = w[0x10D80 + cur], v = w[0x10C80 + cur];
    if (d == 0 || v == 0 || ((v - d) & 0xFF) == 0) { w[0x1681 + y] = 0; w[0x1601 + y] = 0; }   // 9FD3-9FE4 -> 9FE7
    return;                                                   // 9FE6 RTS
  }
  int ax = w[0x10C00 + cur];                                  // 9F7B LDA $7F0C00,X (hold: adj() moves a bit-3 byte 8 from 0)
  if (ax & 0x80) { if (ax & 0x08) ax = (ax - 8) & 0xFF; }     // 9F7F BPL / 9F81 BIT #08 / 9F85 SEC / SBC #08
  else           { if (ax & 0x08) ax = (ax + 8) & 0xFF; }     // 9F8A BIT #08 / 9F8E CLC / ADC #08
  int tx = ((ax ^ 0xFF) + 1 + w[0x10D00 + cur]) & 0xFF;       // 9F91 EOR #FF / INC A / CLC / ADC $7F0D00,X
  if (tx & 0x80) tx = ((tx ^ 0xFF) + 0x21) & 0xFF;            // 9F99 BPL / 9F9B EOR #FF / CLC / ADC #21
  int sh = (tx >> 3) & 0xFF; w[0x01DB] = (uint8_t)sh;         // 9FA0 LSR x3 / 9FA3 STA $DB
  int ay = w[0x10C80 + cur];                                  // 9FA5 LDA $7F0C80,X
  if (ay & 0x80) { if (ay & 0x08) ay = (ay - 8) & 0xFF; }     // 9FA9-9FB2
  else           { if (ay & 0x08) ay = (ay + 8) & 0xFF; }     // 9FB4-9FB9
  int ty = ((ay ^ 0xFF) + 1 + w[0x10D80 + cur]) & 0xFF;       // 9FBB EOR #FF / INC A / CLC / ADC $7F0D80,X
  if (ty & 0x80) ty = ((ty ^ 0xFF) + 0x21) & 0xFF;            // 9FC3 BPL / 9FC5 EOR #FF / CLC / ADC #21
  CtAnimDispatch9FF7(w, rom, romLen, y, (ty | sh) & 0x7E);    // 9FCA ORA $DB / AND #7E / TAX / JSR ($9FF7,X)
}
void CtSceneHostLeadB0(CtScene* sc, int ran) { (void)sc; g_leadTk = ran ? 1 : -1; }
void CtSceneUpdateFollowers(CtScene* sc) {
  int lead = sc->playerObj;
  if (lead < 0 || lead >= sc->nobj || !sc->actors[lead].hasPos) return;
  uint8_t* w = sc->mem->s;
  // A follower carried in from another scene (op 0x5C on a transition) has its sprite and move mode 1/2 but
  // no position yet: it spawns on the lead, then spreads as the lead walks.
  for (int o = 0; o < sc->nobj; o++)
    if ((sc->mode[o] == 1 || sc->mode[o] == 2) && o != lead && !sc->actors[o].dead && !sc->actors[o].hasPos) {
      sc->fx[o] = sc->fx[lead]; sc->fy[o] = sc->fy[lead];
      sc->actors[o].x = (int)sc->fx[o]; sc->actors[o].y = (int)sc->fy[o]; sc->actors[o].hasPos = 1;
      sc->folRoamPrev[o] = 1;
    }
  // The gate is the follower's own script op: C0/A26B and C0/A2CE are called only from C0/3002 = op 0xB0 (and op
  // 0xAF through C0/2FFD), which does nothing while $0138 != 0. A PC's fn0 is `5C 00 B0`, so it sits on the B0. Not
  // modelled: a visit the runner's raster budget skipped (C0/5A5D). party_follower_ring.md.
  #define CT_FOL_ON_B0(o) (sc->st[o].addr >= 0 && sc->st[o].addr < sc->blen && (sc->body[sc->st[o].addr] == 0xB0                            || (sc->atB0[o] && sc->st[o].addr >= 1 && sc->body[sc->st[o].addr - 1] == 0xAF)))
  int haveAny = 0;
  for (int o = 0; o < sc->nobj; o++)
    if ((sc->mode[o] == 1 || sc->mode[o] == 2) && o != lead && sc->actors[o].hasPos && !sc->actors[o].dead)
      { haveAny = 1; break; }
  if (!haveAny) return;                                 // solo party: the ring simply is not consulted

  // ---- C0/9E3F, the push. $1D32/$1D33 are the lead's post-collision velocity, published by field.c from
  // CtPlayerControl (the C0/881E port).
  int leadMoving = (w[0x1D32] | w[0x1D33]) != 0;        // A275 LDA $1D32 / ORA $1D33 / BEQ: the threshold's
                                                        // test only
  // The push's gate: C0/3040 (the lead's op B0) -> C0/9E29, which pushes when $1D32 or $1D33 is nonzero (9E2C /
  // 9E31), i.e. on the velocity at the lead's B0 visit, not on whether he moved this frame. The lead's B0 this pass =
  // g_leadTk. party_follower_ring.md.
  int lp0 = (int)(sc->fx[lead] * 16.0), lp1 = (int)(sc->fy[lead] * 16.0);
  sc->folLeadP[0] = lp0; sc->folLeadP[1] = lp1; sc->folLeadSeen = 1;
  if (leadMoving && g_leadTk != -1 && !g_folPushed) {   // (not already made at the end of his visit: ctFolInline)
    int h = (w[0x01AB] + 1) & 0x7F;                     // 9E42 INC A / AND #7F
    w[0x01AB] = (uint8_t)h;
    w8(sc->mem, 0x7F0C00 + h, w[0x1D32]);  w8(sc->mem, 0x7F0C80 + h, w[0x1D33]);
    w8(sc->mem, 0x7F0D00 + h, w[0x1D2C]);  w8(sc->mem, 0x7F0D80 + h, w[0x1D2D]);
    w8(sc->mem, 0x7F0E00 + h, w[0x0C00 + lead * 2]);
    w8(sc->mem, 0x7F0E80 + h, w[0x0C01 + lead * 2]);
    w8(sc->mem, 0x7F0F00 + h, w[0x1D34]);
    w[0x1900 + lead * 2] = w[0x1D32]; w[0x1980 + lead * 2] = w[0x1D33];   // 9E53/9E5D: the lead too
  }
  if (g_daRingPend) {                                   // an op 0xDA reset this pass, after the lead's visit (g_daRingPend)
    unsigned hd = w[0x01AB] & 0x7F;                     // 347D LDA $AB / STA $AC / STA $AD, on the head the push left
    if (g_daObj >= 0) {                                 // the entry this reset zeroes, as the push left it (g_daObj)
      if (g_daSaveIdx >= 0 && g_daSaveIdx != (int)hd) {  // the runner's reset zeroed another entry: put it back first
        w8(sc->mem, 0x7F0C00 + g_daSaveIdx, g_daSave[0]); w8(sc->mem, 0x7F0D00 + g_daSaveIdx, g_daSave[1]);
        w8(sc->mem, 0x7F0F00 + g_daSaveIdx, g_daSave[2]);
      }
      g_daSaveIdx = (int)hd;
      g_daSave[0] = r8(sc->mem, 0x7F0C00 + hd); g_daSave[1] = r8(sc->mem, 0x7F0D00 + hd); g_daSave[2] = r8(sc->mem, 0x7F0F00 + hd);
    }
    w[0x01AC] = (uint8_t)hd; w[0x01AD] = (uint8_t)hd;
    w8(sc->mem, 0x7F0C00 + hd, 0); w8(sc->mem, 0x7F0D00 + hd, 0); w8(sc->mem, 0x7F0F00 + hd, 0);   // 3486-3496
    g_daRingPend = 0;
  }

  // ---- C0/A26B / C0/A2CE, the two followers, in the pass's order (not the chain's). They run inside each
  // follower's own B0 visit and the runner visits by index, so when member 3 is the lower object it measures its
  // gap against $01AC as it stood before member 2's advance of this frame.
  int folObj[3] = { -1, -1, -1 };
  for (int m = 1; m <= 2; m++)
    for (int k = 0; k < sc->nobj; k++)
      if (k != lead && sc->mode[k] == m && sc->actors[k].hasPos && !sc->actors[k].dead) { folObj[m] = k; break; }
  int folOrder[2] = { 1, 2 };
  if (folObj[1] >= 0 && folObj[2] >= 0 && folObj[2] < folObj[1]) { folOrder[0] = 2; folOrder[1] = 1; }
  // An op 0xDA in this pass (g_daObj): its reset as it stands now (the cursors, the zeroed entry), to undo for a follower
  // the runner visits before the DA's object and to re-apply behind it.
  int daHd = (g_daObj >= 0) ? w[0x01AC] : -1, daOn = (g_daObj >= 0);
  #define CT_DA_UNDO() do { w[0x01AC] = g_daPreAC; w[0x01AD] = g_daPreAD; if (g_daSaveIdx >= 0) { \
      w8(sc->mem, 0x7F0C00 + g_daSaveIdx, g_daSave[0]); w8(sc->mem, 0x7F0D00 + g_daSaveIdx, g_daSave[1]); \
      w8(sc->mem, 0x7F0F00 + g_daSaveIdx, g_daSave[2]); } daOn = 0; } while (0)
  #define CT_DA_REDO() do { w[0x01AC] = (uint8_t)daHd; w[0x01AD] = (uint8_t)daHd; if (g_daSaveIdx >= 0) { \
      w8(sc->mem, 0x7F0C00 + g_daSaveIdx, 0); w8(sc->mem, 0x7F0D00 + g_daSaveIdx, 0); \
      w8(sc->mem, 0x7F0F00 + g_daSaveIdx, 0); } daOn = 1; } while (0)
  for (int oi = 0; oi < 2; oi++) {
    int member = folOrder[oi];
    int curAddr  = 0x01AB + member;                     // $01AC (member 2), $01AD (member 3)
    int prevAddr = 0x01AB + member - 1;                 // ...measured against the one in front
    int o = folObj[member];
    if (o < 0) continue;
    if (g_folInl[o]) {                                  // A26B / A2CE ran in its own visit (ctFolInline): C0/AAFD only
      sc->folRoamPrev[o] = 1;
      if (g_ranB0[o] && !CT_FOL_ON_B0(o)) { sc->folMoving[o] = 0; continue; }   // called off later in the pass
      sc->fx[o] += g_folVx[o] / 16.0; sc->fy[o] += g_folVy[o] / 16.0;
      sc->actors[o].x = (int)sc->fx[o]; sc->actors[o].y = (int)sc->fy[o];
      sc->folMoving[o] = (g_folVx[o] || g_folVy[o]);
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
    int roaming = ((CT_FOL_ON_B0(o) && !g_landedB0[o]) || ranThenCalled) && w[0x0138] == 0;   // C0/3002 ran, $0138 let it through
    // ...but not a ticket the new function has already issued (the preempt arm C0/6031+6034 cleared $1A80/$1A01
    // before its visit): a live `cycles` here is the new function's. field_touch_preempt.md.
    if (sc->folRoamPrev[o] && !roaming && sc->cycles[o] == 0) {   // script/cutscene takes over: release the walk cycle
      // `hasTask` and `cycles` are one unit, the ROM's $1A80,X (velocity/task) and $1A01,X (step ticket), and are
      // cleared together (3526 STZ $1A80,X / 3529 STZ $1A01,X). Note: `cycles > 0` with `hasTask == 0` deadlocks
      // the mover (moveOp yields on `cycles > 0`, the integrator needs `hasTask`).
      sc->hasTask[o] = 0; sc->cycles[o] = 0;            // 3526 STZ $1A80,X / 3529 STZ $1A01,X
      if (sc->actors[o].animMode == 1) { sc->actors[o].animMode = 0; sc->actors[o].animIndex = 0; sc->actors[o].animGen++; }
    }
    sc->folRoamPrev[o] = roaming;
    if (!roaming) continue;                             // 3004 TYX / CLC / RTS, or the ip is not on 3002 at all
    int vx = 0, vy = 0;                                 // A26D: the default is no velocity
    w[0x1900 + o * 2] = 0; w[0x1980 + o * 2] = 0;       // A26F/A272 (A2D2/A2D5)
    int gap = (w[prevAddr] - w[curAddr]) & 0x7F;        // A27D / A2E0: SBC then AND #7F
    int advanced = gap >= (leadMoving ? 0x18 : 0x10);   // A284 CMP #18 / A294 CMP #10, BCS -> advance
    int c;
    if (advanced) {
      c = (w[curAddr] + 1) & 0x7F;                      // A29D: advance one entry
      w[curAddr] = (uint8_t)c;
      vx = (int8_t)r8(sc->mem, 0x7F0C00 + c);           // A2A7/A2B6: copy that entry's velocity
      vy = (int8_t)r8(sc->mem, 0x7F0C80 + c);
      w[0x1900 + o * 2] = (uint8_t)vx; w[0x1980 + o * 2] = (uint8_t)vy;   // A2AD / A2BA
      w[0x0C00 + o * 2] = (uint8_t)r8(sc->mem, 0x7F0E00 + c);   // A2BD/A2C4: and its priority flags
      w[0x0C01 + o * 2] = (uint8_t)r8(sc->mem, 0x7F0E80 + c);
    } else c = w[curAddr];                              // A288 / A298: LDX $AC, the entry it holds on
    // The facing and animation arm: C0/9ED1 (member 2) / C0/9F20 (member 3) after an advance, C0/9F6F on a hold.
    ctFollowerAnimArm(sc, o, c, advanced);
    ctAnimSyncActor(&sc->actors[o], w, o * 2);          // the C mirrors follow the bytes the arm wrote
    sc->actors[o].facing = w[0x1600 + o * 2] & 3;
    // C0/AAFD, the ordinary mover integrate: `$1800,X += sign-extend($1900,X)` in 12.4; adding sixteenths to the
    // double keeps the subpixel fraction.
    if (ranThenCalled) { sc->folMoving[o] = 0; continue; }   // the call's STZ $1A01: nothing for A810 (above)
    sc->fx[o] += vx / 16.0; sc->fy[o] += vy / 16.0;
    sc->actors[o].x = (int)sc->fx[o]; sc->actors[o].y = (int)sc->fy[o];
    sc->folMoving[o] = (vx || vy);
    sc->hasTask[o] = sc->folMoving[o];                  // drive the walk cycle
    if (getenv("CT_FOLDBG"))
      fprintf(stderr, "[fol] f%d obj%d m%d cur=%02X head=%02X gap=%02X adv=%d v=(%02X,%02X) pre=(%02X,%02X) shape=%02X 1600=%02X 1680=%02X 1681=%02X 1601=%02X 0138=%02X\n",
              gVmTick, o, member, c, w[0x01AB], gap, advanced, vx & 0xFF, vy & 0xFF,
              r8(sc->mem, 0x7F0D00 + c), r8(sc->mem, 0x7F0D80 + c), r8(sc->mem, 0x7F0F00 + c),
              w[0x1600 + o * 2], w[0x1680 + o * 2], w[0x1681 + o * 2], w[0x1601 + o * 2], w[0x0138]);
  }
  if (daHd >= 0 && !daOn) CT_DA_REDO();                 // the DA's visit came after every follower's: its reset stands
  #undef CT_DA_UNDO
  #undef CT_DA_REDO
  if (getenv("CT_RINGDBG")) fprintf(stderr, "[ring] f%d lead=(%.4f,%.4f) 1D32=%02X%02X head=%02X cur=%02X/%02X f1=(%.4f,%.4f) fac=%02X,%02X\n",
      gVmTick, sc->fx[lead], sc->fy[lead], w[0x1D32], w[0x1D33], w[0x01AB], w[0x01AC], w[0x01AD],
      sc->nobj>3?sc->fx[3]:0.0, sc->nobj>3?sc->fy[3]:0.0, w[0x1606], w[0x1608]);
}
// The party trail in the runner's order (C0/3002, op B0): the push at the end of the lead's visit, a follower's
// conga (A26B / A2CE and its arm C0/9ED1 / 9F20 / 9F6F, whose idle chain rolls $01F8 at A231) at the end of its own;
// C0/A810's integrate stays after the pass. party_follower_ring.md.
void ctFolInline(CtScene* sc, int n) {
  int lead = sc->playerObj;
  if (lead < 0 || lead >= sc->nobj || !sc->actors[lead].hasPos || n < 0 || n >= 64) return;
  uint8_t* w = sc->mem->s;
  int leadMoving = (w[0x1D32] | w[0x1D33]) != 0;
  if (n == lead) {
    if (g_folPushed || g_leadTk == -1) return;
    int any = 0;
    for (int o = 0; o < sc->nobj; o++)
      if ((sc->mode[o] == 1 || sc->mode[o] == 2) && o != lead && sc->actors[o].hasPos && !sc->actors[o].dead) { any = 1; break; }
    if (!any) return;                                   // solo party: the trail's pass decides (it pushes nothing)
    if (leadMoving) {
      int h = (w[0x01AB] + 1) & 0x7F;                   // 9E42 INC A / AND #7F
      w[0x01AB] = (uint8_t)h;
      w8(sc->mem, 0x7F0C00 + h, w[0x1D32]);  w8(sc->mem, 0x7F0C80 + h, w[0x1D33]);
      w8(sc->mem, 0x7F0D00 + h, w[0x1D2C]);  w8(sc->mem, 0x7F0D80 + h, w[0x1D2D]);
      w8(sc->mem, 0x7F0E00 + h, w[0x0C00 + lead * 2]);
      w8(sc->mem, 0x7F0E80 + h, w[0x0C01 + lead * 2]);
      w8(sc->mem, 0x7F0F00 + h, w[0x1D34]);
      w[0x1900 + lead * 2] = w[0x1D32]; w[0x1980 + lead * 2] = w[0x1D33];   // 9E53/9E5D: the lead too
    }
    g_folPushed = 1;
    return;
  }
  if (!(sc->mode[n] == 1 || sc->mode[n] == 2) || !sc->actors[n].hasPos || sc->actors[n].dead) return;
  int member = sc->mode[n];
  for (int k = 0; k < n; k++)                           // (the trail's member is the first object of its mode)
    if (k != lead && sc->mode[k] == member && sc->actors[k].hasPos && !sc->actors[k].dead) return;
  if (g_daRingPend) return;                             // a reset waiting on the push: the trail's own pass orders it
  if (!(CT_FOL_ON_B0(n) && !g_landedB0[n]) || w[0x0138] != 0) return;   // no C0/3002 in this visit
  int curAddr = 0x01AB + member, prevAddr = 0x01AB + member - 1;
  int vx = 0, vy = 0;                                   // A26D: the default is no velocity
  w[0x1900 + n * 2] = 0; w[0x1980 + n * 2] = 0;         // A26F/A272 (A2D2/A2D5)
  int gap = (w[prevAddr] - w[curAddr]) & 0x7F;          // A27D / A2E0: SBC then AND #7F
  int advanced = gap >= (leadMoving ? 0x18 : 0x10);     // A284 CMP #18 / A294 CMP #10, BCS -> advance
  int c;
  if (advanced) {
    c = (w[curAddr] + 1) & 0x7F;                        // A29D: advance one entry
    w[curAddr] = (uint8_t)c;
    vx = (int8_t)r8(sc->mem, 0x7F0C00 + c);             // A2A7/A2B6: copy that entry's velocity
    vy = (int8_t)r8(sc->mem, 0x7F0C80 + c);
    w[0x1900 + n * 2] = (uint8_t)vx; w[0x1980 + n * 2] = (uint8_t)vy;   // A2AD / A2BA
    w[0x0C00 + n * 2] = (uint8_t)r8(sc->mem, 0x7F0E00 + c);   // A2BD/A2C4: and its priority flags
    w[0x0C01 + n * 2] = (uint8_t)r8(sc->mem, 0x7F0E80 + c);
  } else c = w[curAddr];                                // A288 / A298: LDX $AC, the entry it holds on
  ctFollowerAnimArm(sc, n, c, advanced);
  ctAnimSyncActor(&sc->actors[n], w, n * 2);
  sc->actors[n].facing = w[0x1600 + n * 2] & 3;
  g_folVx[n] = (int8_t)vx; g_folVy[n] = (int8_t)vy; g_folInl[n] = 1;
  if (getenv("CT_FOLDBG"))                              // (the trail's own line, at the arm's place in the pass)
    fprintf(stderr, "[fol] f%d obj%d m%d cur=%02X head=%02X gap=%02X adv=%d v=(%02X,%02X) pre=(%02X,%02X) shape=%02X 1600=%02X 1680=%02X 1681=%02X 1601=%02X 0138=%02X\n",
            gVmTick, n, member, c, w[0x01AB], gap, advanced, vx & 0xFF, vy & 0xFF,
            r8(sc->mem, 0x7F0D00 + c), r8(sc->mem, 0x7F0D80 + c), r8(sc->mem, 0x7F0F00 + c),
            w[0x1600 + n * 2], w[0x1680 + n * 2], w[0x1681 + n * 2], w[0x1601 + n * 2], w[0x0138]);
}
// --vmdiff's stand-in for the joypad routine (C2/8500), button pair only: $00F2 = held, $00F0 = newly pressed
// (A=0x80 X=0x40 L=0x20 R=0x10 B=0x08 Y=0x04 Sel=0x02 St=0x01). The d-pad pair $00F1/$00F3 is not written.
// frame_wiring.md.
