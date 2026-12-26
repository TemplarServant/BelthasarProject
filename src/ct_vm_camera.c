// ct_vm_camera.c -- the field camera and the layers' scroll, out of ct_vm.c (D8).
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
#include "battle_ram.h"
#include "field_ram.h"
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
#include "ct_vm_camera.h"
#include "menu_ram.h"
#include "bank7f_ram.h"

// ---- Field camera (disasm/notes/field_camera_unification.md) ----
// The DP=$1D00 scroll ($1D0A/$1D0E coarse, $1D93/$1D96 phase), stepped by the player-controller chain C0/881E. This
// tick owns the camera tail: C0/99DE gate -> C0/91AC seek/auto -> C0/93E1 accumulate and commit.
static int camS8(uint8_t v) { return (v >= 0x80) ? (int)v - 256 : v; }               // signed byte
static int camGet16(const uint8_t* s, int off) { return s[off] | (s[off + 1] << 8); }
static void camPut16(uint8_t* s, int off, int v) { s[off] = (uint8_t)v; s[off + 1] = (uint8_t)(v >> 8); }

// C0/99DE: zero $2E/$30 per axis via the four deadzone/edge helpers (carry set in the ROM = kill). The
// deadzone centre is (128,136) on the lead's on-screen foot; the edge-tile phase test caps a far pin; the
// coarse-tile test pins at the mask bound. onX/onY = the lead's on-screen foot (world - camPx) & 0xFF.
static void camGate99DE(uint8_t* s, int onX, int onY) {
  int req = camS8(s[FR_LEAD_VEL_REQ_X]);
  if (req != 0) {
    int px = (req < 0 ? -req : req) >> 4, kill;
    if (req > 0) {                                            // C0/9A60 X right
      int rt = s[FR_CAM_RIGHT] >> 1;                                //   $1D0C>>1 (right-edge tile, low byte)
      if (rt > s[FR_SCROLL_BOUND_RIGHT])      kill = 1;                      //   past the mask right bound
      else if (rt == s[FR_SCROLL_BOUND_RIGHT]) kill = (s[FR_CAM_PHASE_X] + px) >= 16;//   at the edge tile: phase would cross out
      else                      kill = (onX & 0xFF) <= 128;   //   deadzone: right-scroll needs onscreen >= 129
    } else {                                                  // C0/9A7E X left
      int lt = s[FR_CAM_LEFT] >> 1;
      if (s[FR_SCROLL_BOUND_LEFT] > lt)       kill = 1;
      else if (s[FR_SCROLL_BOUND_LEFT] == lt) kill = (s[FR_CAM_PHASE_X] - px) < 0;
      else                      kill = (onX & 0xFF) >= 128;   //   left-scroll needs onscreen <= 127
    }
    if (kill) s[FR_LEAD_VEL_REQ_X] = 0;
  }
  req = camS8(s[FR_LEAD_VEL_REQ_Y]);
  if (req != 0) {
    int px = (req < 0 ? -req : req) >> 4, kill;
    if (req > 0) {                                            // C0/9A1F Y down
      int bt = s[FR_CAM_BOTTOM] >> 1;
      if (bt > s[FR_SCROLL_BOUND_BOTTOM])       kill = 1;
      else if (bt == s[FR_SCROLL_BOUND_BOTTOM]) kill = (s[FR_CAM_PHASE_Y] + px) >= 16;
      else                      kill = (onY & 0xFF) <= 136;   //   down-scroll needs onscreen >= 137
    } else {                                                  // C0/9A3D Y up
      int tt = s[FR_CAM_TOP] >> 1;
      if (s[FR_SCROLL_BOUND_TOP] > tt)       kill = 1;
      else if (s[FR_SCROLL_BOUND_TOP] == tt) kill = (s[FR_CAM_PHASE_Y] - px) < 0;
      else                      kill = (onY & 0xFF) >= 136;   //   up-scroll needs onscreen <= 135
    }
    if (kill) s[FR_LEAD_VEL_REQ_Y] = 0;
  }
}

// C0/91AC: the op 0xE7 seek servo (it overwrites $2E/$30, bypassing the gate and edges) and the $01BC
// auto-scroll derive. Arrival = coarse == target and step counter & 0xF == 0 (E7 targets are even, so
// 16-aligned). The pace is 1 px per frame through the commit below.
static void camSeek91AC(CtScene* sc) {
  uint8_t* s = sc->mem->s;
  if (s[FV_CAM_SEEK_STATE] != 0) {
    int cX = s[FR_CAM_LEFT], tX = s[FV_CAM_SEEK_TARGET_X];                       // X (C0/91B0)
    if      (tX > cX) s[FR_LEAD_VEL_REQ_X] = 0x10;
    else if (tX < cX) s[FR_LEAD_VEL_REQ_X] = 0xF0;                       // -0x10
    else { if ((s[BR_FIELD_SCROLL_COUNTERS] & 0x0F) != 0) s[FR_LEAD_VEL_REQ_X] = 0xF0; else s[FV_CAM_SEEK_ARRIVED] |= 0x01; }
    int cY = s[FR_CAM_TOP], tY = s[FV_CAM_SEEK_TARGET_Y];                       // Y (C0/91CE)
    if      (tY > cY) s[FR_LEAD_VEL_REQ_Y] = 0x10;
    else if (tY < cY) s[FR_LEAD_VEL_REQ_Y] = 0xF0;
    else { if ((s[BR_FIELD_SCROLL_COUNTERS + 2] & 0x0F) != 0) s[FR_LEAD_VEL_REQ_Y] = 0xF0; else s[FV_CAM_SEEK_ARRIVED] |= 0x02; }
    if (s[FV_CAM_SEEK_ARRIVED] == 3) { s[FV_CAM_SEEK_STATE] = 2; s[FV_CAM_SEEK_ARRIVED] = 0; }     // C0/91EC: both arrived -> complete
  }
  // C0/91F8 auto-scroll derive, only while $01BC is armed. Open question: $0400 has no known field-bank
  // writer, so no scene arms it; log once if one does.
  if (s[FV_AUTO_SCROLL_ON] != 0) {
    if (!sc->camAutoWarned) {
      fprintf(stderr, "[camera] WARNING: $01BC=%02X auto-scroll armed (dossier OPEN; $0400=%02X)\n", s[FV_AUTO_SCROLL_ON], s[FR_PLAY_CLOCK_FRAMES]);
      sc->camAutoWarned = 1;
    }
    int f = s[FR_PLAY_CLOCK_FRAMES], neg = f & 1;                           // bit2->X, bit1->Y, bit0->negate both (1px/f)
    s[FV_AUTO_SCROLL_DELTA] = (f & 4) ? (neg ? 0xF0 : 0x10) : 0;
    s[FV_AUTO_SCROLL_DELTA + 1] = (f & 2) ? (neg ? 0xF0 : 0x10) : 0;
    if (s[FR_CAM_LEFT] == 0) s[FV_AUTO_SCROLL_DELTA] = 0;                        // parked per-axis at coarse 0 (C0/922C)
    if (s[FR_CAM_TOP] == 0) s[FV_AUTO_SCROLL_DELTA + 1] = 0;
  }
}

// C0/9238-93E0: accumulate this frame's request, op 0xE6 drift and auto delta into the 4.4 fraction
// ($3B/$3C, 8-bit signed wrap), extract whole pixels (truncate toward zero, keep the remainder), then commit
// per pixel (phase 0..15; the coarse 8 px twins bump at the 7<->8 and 15<->0 crossings; step counters
// $87/$89 +-1 per px). The $74-$77 flags feed the VRAM streamer.
static void camCommit93E1(uint8_t* s) {
  s[FR_SCROLL_FRAC] = (uint8_t)(camS8(s[FR_SCROLL_FRAC]) + camS8(s[FR_LEAD_VEL_REQ_X]) + camS8(s[FV_SCROLL_DRIFT]) + camS8(s[FV_AUTO_SCROLL_DELTA]));  // 9238
  s[FR_SCROLL_FRAC + 1] = (uint8_t)(camS8(s[FR_SCROLL_FRAC + 1]) + camS8(s[FR_LEAD_VEL_REQ_Y]) + camS8(s[FV_SCROLL_DRIFT + 1]) + camS8(s[FV_AUTO_SCROLL_DELTA + 1]));
  // C0/9252-92C8: BG2 and BG3, the same accumulate. A layer whose bit is set in $1D36 is detached: its own speed
  // ($37..$3A) and its op 0xE6 drift ($26..$29), without the camera terms $2E/$30 and $4E/$4F. Every add is an 8-bit
  // `CLC / ADC`, so the sum wraps. field_camera_unification.md.
  uint8_t bgF[4] = { 0, 0, 0, 0 };                     // BG2's and BG3's crossings: $74 (down), $75 (up), $76 (right), $77 (left)
  { int det2 = s[FR_LAYER_DETACHED] & 0x02, det3 = s[FR_LAYER_DETACHED] & 0x04;
    int camX = camS8(s[FR_LEAD_VEL_REQ_X]) + camS8(s[FV_AUTO_SCROLL_DELTA]), camY = camS8(s[FR_LEAD_VEL_REQ_Y]) + camS8(s[FV_AUTO_SCROLL_DELTA + 1]);
    s[FR_SCROLL_FRAC + 2] = (uint8_t)(camS8(s[FR_SCROLL_FRAC + 2]) + camS8(s[FV_LAYER_OWN_SPEED]) + camS8(s[FV_SCROLL_DRIFT + 2]) + (det2 ? 0 : camX));
    s[FR_SCROLL_FRAC + 3] = (uint8_t)(camS8(s[FR_SCROLL_FRAC + 3]) + camS8(s[FV_LAYER_OWN_SPEED + 1]) + camS8(s[FV_SCROLL_DRIFT + 3]) + (det2 ? 0 : camY));
    s[FR_SCROLL_FRAC + 4] = (uint8_t)(camS8(s[FR_SCROLL_FRAC + 4]) + camS8(s[FV_LAYER_OWN_SPEED + 2]) + camS8(s[FV_SCROLL_DRIFT + 4]) + (det3 ? 0 : camX));
    s[FR_SCROLL_FRAC + 5] = (uint8_t)(camS8(s[FR_SCROLL_FRAC + 5]) + camS8(s[FV_LAYER_OWN_SPEED + 3]) + camS8(s[FV_SCROLL_DRIFT + 5]) + (det3 ? 0 : camY));
    // 9312-93D0: whole pixels extracted like BG1 below, then C0/950F-977x step each layer's counter and phase ($94 /
    // $97 BG2, $95 / $98 BG3) per pixel and flag its crossings ($74-$77) unless $1D35 says it is built from the map.
    // BG1's committers STORE their flag and run first, so these bits are OR'ed in after. field_camera_unification.md.
    static const int acc[4] = { 0x1D3D, 0x1D3E, 0x1D3F, 0x1D40 };
    static const int cnt[4] = { 0x1D8B, 0x1D8D, 0x1D8F, 0x1D91 };
    static const int phs[4] = { 0x1D94, 0x1D97, 0x1D95, 0x1D98 };
    for (int i = 0; i < 4; i++) {
      int a = camS8(s[acc[i]]), w = a / 16;
      s[acc[i]] = (uint8_t)(a - w * 16);
      // The half-camera map mode: 93F5 `LDA $0BC9 / BMI ->9408` swaps BG2's committers for C0/95E3 / 9619 / 964D /
      // 9683, which keep a 32 px phase and step the counter on every other pixel (half the camera). BG3 keeps its
      // ordinary committers (96B7..). field_bg_tilemap.md.
      if (i < 2 && (s[FR_BG2_HALF_CAMERA] & 0x80)) {
        int ph = i == 0 ? 0x1D94 : 0x1D97, lo = i == 0 ? 0x1D12 : 0x1D16, hi = i == 0 ? 0x1D14 : 0x1D18;
        for (int k = 0; k < w; k++) {
          int A = s[ph];
          if (A == 0x1F) { s[lo]++; s[hi]++; bgF[i == 0 ? 2 : 0] |= 0x02; A = 0xFF; }   // (TSB $76 / $74 #02, whatever $35)
          if (A == 0x0F) { s[lo]++; s[hi]++; bgF[i == 0 ? 2 : 0] |= 0x02; A = 0x0F; }
          A = (A + 1) & 0xFF; s[ph] = (uint8_t)A;
          if (!(A & 1)) camPut16(s, cnt[i], camGet16(s, cnt[i]) + 1);
        }
        for (int k = 0; k < -w; k++) {
          int A = s[ph];
          if (A == 0x00) { s[hi]--; s[lo]--; bgF[i == 0 ? 3 : 1] |= 0x02; A = 0x20; }   // (TSB $77 / $75 #02)
          if (A == 0x10) { s[hi]--; s[lo]--; bgF[i == 0 ? 3 : 1] |= 0x02; A = 0x10; }
          A = (A - 1) & 0xFF; s[ph] = (uint8_t)A;
          if (!(A & 1)) camPut16(s, cnt[i], camGet16(s, cnt[i]) - 1);
        }
        continue;
      }
      camPut16(s, cnt[i], camGet16(s, cnt[i]) + w);
      { int bit = i < 2 ? 0x02 : 0x04, flag = (s[FR_LAYER_MAP_BUILT] & bit) ? 0 : bit, xAxis = !(i & 1);
        for (int k = 0; k < w; k++) {                         // 950F / 9579 / 96B7 / 9721
          int A = s[phs[i]];
          if (A == 0x0F) { bgF[xAxis ? 2 : 0] |= (uint8_t)flag; A = 0xFF; }
          if (A == 0x07) { bgF[xAxis ? 2 : 0] |= (uint8_t)flag; A = 0x07; }
          s[phs[i]] = (uint8_t)(A + 1);
        }
        for (int k = 0; k < -w; k++) {                        // 9545 / 95AF / 96ED / 975F
          int A = s[phs[i]];
          if (A == 0x00) { bgF[xAxis ? 3 : 1] |= (uint8_t)flag; A = 0x10; }
          if (A == 0x08) { bgF[xAxis ? 3 : 1] |= (uint8_t)flag; A = 0x08; }
          s[phs[i]] = (uint8_t)(A - 1);
        } }
      // BG3's vertical committers also move the window wave's phase: C0/9721 (down) `INC $FB` x4 and C0/975F (up)
      // `DEC $FB` x4 per pixel; FD/C5E2's own step comes on top. field_bg3_wave_and_obj_under_bg.md.
      if (i == 3) s[FR_BG3_WAVE_PHASE] = (uint8_t)(s[FR_BG3_WAVE_PHASE] + 4 * w);
    } }
  int ax = camS8(s[FR_SCROLL_FRAC]), wX = ax / 16; s[FR_SCROLL_FRAC] = (uint8_t)(ax - wX * 16);      // 92CA extract + remainder
  int ay = camS8(s[FR_SCROLL_FRAC + 1]), wY = ay / 16; s[FR_SCROLL_FRAC + 1] = (uint8_t)(ay - wY * 16);
  // C0/93CC-93DE, op 0xE6's duration: `LDA $4D / BEQ ->93E0 / DEC $4D / BNE ->93E0 / STZ $24 .. STZ $29`. A
  // non-zero count runs the three layers' drift for that many frames, then stops it; zero leaves it running.
  if (s[FV_SCROLL_DRIFT_FRAMES] != 0 && --s[FV_SCROLL_DRIFT_FRAMES] == 0) {
    s[FV_SCROLL_DRIFT] = s[FV_SCROLL_DRIFT + 1] = s[FV_SCROLL_DRIFT + 2] = s[FV_SCROLL_DRIFT + 3] = s[FV_SCROLL_DRIFT + 4] = s[FV_SCROLL_DRIFT + 5] = 0;
  }
  int xp = wX > 0 ? wX : 0, xm = wX < 0 ? -wX : 0;
  int yp = wY > 0 ? wY : 0, ym = wY < 0 ? -wY : 0;
  s[FV_EDGE_CROSS_RIGHT] = s[FV_EDGE_CROSS_LEFT] = s[FV_EDGE_CROSS_DOWN] = s[FV_EDGE_CROSS_UP] = 0;                                  // 93E1 head: clear streamer flags
  for (int i = 0; i < xp; i++) {                                                      // C0/944B X+
    camPut16(s, BR_FIELD_SCROLL_COUNTERS, camGet16(s, BR_FIELD_SCROLL_COUNTERS) + 1);
    int old = s[FR_CAM_PHASE_X];
    if (old == 0x0F) { s[FR_CAM_LEFT]++; s[FR_CAM_RIGHT]++; s[FV_EDGE_CROSS_RIGHT] = 1; old = 0xFF; }
    if (old == 0x07) { s[FR_CAM_LEFT]++; s[FR_CAM_RIGHT]++; s[FV_EDGE_CROSS_RIGHT] = 1; old = 0x07; }
    s[FR_CAM_PHASE_X] = (uint8_t)(old + 1);
  }
  for (int i = 0; i < xm; i++) {                                                      // C0/947D X-
    camPut16(s, BR_FIELD_SCROLL_COUNTERS, camGet16(s, BR_FIELD_SCROLL_COUNTERS) - 1);
    int old = s[FR_CAM_PHASE_X];
    if (old == 0x00) { s[FR_CAM_RIGHT]--; s[FR_CAM_LEFT]--; s[FV_EDGE_CROSS_LEFT] = 1; old = 0x10; }
    if (old == 0x08) { s[FR_CAM_RIGHT]--; s[FR_CAM_LEFT]--; s[FV_EDGE_CROSS_LEFT] = 1; old = 0x08; }
    s[FR_CAM_PHASE_X] = (uint8_t)(old - 1);
  }
  for (int i = 0; i < yp; i++) {                                                      // C0/94AD Y+
    camPut16(s, BR_FIELD_SCROLL_COUNTERS + 2, camGet16(s, BR_FIELD_SCROLL_COUNTERS + 2) + 1);
    int old = s[FR_CAM_PHASE_Y];
    if (old == 0x0F) { s[FR_CAM_TOP]++; s[FR_CAM_BOTTOM]++; s[FV_EDGE_CROSS_DOWN] = 1; old = 0xFF; }
    if (old == 0x07) { s[FR_CAM_TOP]++; s[FR_CAM_BOTTOM]++; s[FV_EDGE_CROSS_DOWN] = 1; old = 0x07; }
    s[FR_CAM_PHASE_Y] = (uint8_t)(old + 1);
  }
  for (int i = 0; i < ym; i++) {                                                      // C0/94DF Y-
    camPut16(s, BR_FIELD_SCROLL_COUNTERS + 2, camGet16(s, BR_FIELD_SCROLL_COUNTERS + 2) - 1);
    int old = s[FR_CAM_PHASE_Y];
    if (old == 0x00) { s[FR_CAM_TOP]--; s[FR_CAM_BOTTOM]--; s[FV_EDGE_CROSS_UP] = 1; old = 0x10; }
    if (old == 0x08) { s[FR_CAM_TOP]--; s[FR_CAM_BOTTOM]--; s[FV_EDGE_CROSS_UP] = 1; old = 0x08; }
    s[FR_CAM_PHASE_Y] = (uint8_t)(old - 1);
  }
  s[FV_EDGE_CROSS_DOWN] |= bgF[0]; s[FV_EDGE_CROSS_UP] |= bgF[1]; s[FV_EDGE_CROSS_RIGHT] |= bgF[2]; s[FV_EDGE_CROSS_LEFT] |= bgF[3];   // (BG2's and BG3's TSBs)
  // C0/9420-9448: the crossings become the rows and columns the NMI lays into each layer's tilemap ring, and C0/7F9A
  // names their places (move.c CtVmBgEdgeStream). The uploads are the NMI's that follows (C0/EB91-EC13); they are done
  // here, with the buffers as this tick built them, so no host of the camera tick can leave them out.
  CtVmBgEdgeStream(s);
  CtVmBgEdgeNmi(s);
}

// C0/885A align machine (state $0138): glide 1 px per frame per axis toward the lead's side until both
// phases are 0 (camera 16-aligned), at most 15 px per axis; input (88EE) is off while it runs. Armed only
// by the D8 battle entry (C0/1770). Runs 91AC and 93E1 itself.
static void camAlign885A(CtScene* sc, int onX, int onY) {
  uint8_t* s = sc->mem->s;
  if (s[FV_CAMERA_ALIGN_BUSY] == 1) {                                       // state 1: choose the per-axis direction
    s[FR_LEAD_VEL_REQ_X] = s[FR_LEAD_VEL_REQ_Y] = s[FV_LEAD_VEL_X] = s[FV_LEAD_VEL_X + 1] = 0;
    if (s[FR_CAM_PHASE_X] != 0) s[FR_LEAD_VEL_REQ_X] = ((onX & 0xFF) >= 128) ? 0x10 : 0xF0;
    if (s[FR_CAM_PHASE_Y] != 0) s[FR_LEAD_VEL_REQ_Y] = ((onY & 0xFF) >= 136) ? 0x10 : 0xF0;
    if (s[FR_CAM_PHASE_X] == 0 && s[FR_CAM_PHASE_Y] == 0) { s[FV_CAMERA_ALIGN_BUSY] = 0; return; }   // already aligned -> done
    camSeek91AC(sc); camCommit93E1(s); s[FV_CAMERA_ALIGN_BUSY] = 2;
  } else if (s[FV_CAMERA_ALIGN_BUSY] == 2) {                                // state 2: glide until both phases are 0
    s[FV_LEAD_VEL_X] = s[FV_LEAD_VEL_X + 1] = 0;
    if (s[FR_CAM_PHASE_X] == 0) s[FR_LEAD_VEL_REQ_X] = 0;
    if (s[FR_CAM_PHASE_Y] != 0) { camSeek91AC(sc); camCommit93E1(s); return; }
    s[FR_LEAD_VEL_REQ_Y] = 0;
    if (s[FR_CAM_PHASE_X] != 0) { camSeek91AC(sc); camCommit93E1(s); return; }
    s[FV_CAMERA_ALIGN_BUSY] = 0;
  } else s[FV_CAMERA_ALIGN_BUSY] = 0;
}

// The per-frame camera pipeline (C0/881E camera tail), run first in CtSceneTick by every VM host. The field
// host has already run the collision half and passed its request via CtSceneCameraInput; headless hosts
// leave it 0, so the camera moves only by ops 0xE7/0xE6 or a seeded mid-seek. A zero request and zero
// deltas leave the scroll unchanged.
void CtSceneCameraRequestClear(CtScene* sc) { if (sc) { sc->camReqX = 0; sc->camReqY = 0; } }
void CtSceneCameraTick(CtScene* sc) {
  if (!sc) return;
  uint8_t* s = sc->mem->s;
  int camPxX = camGet16(s, FR_CAM_LEFT) * 8 + (s[FR_CAM_PHASE_X] & 7);     // the render camera = the deadzone witness base
  int camPxY = camGet16(s, FR_CAM_TOP) * 8 + (s[FR_CAM_PHASE_Y] & 7);
  int onX = sc->camHaveLead ? (sc->camLeadX - camPxX) : 128;  // lead on-screen foot (world - camPx); 128/136
  int onY = sc->camHaveLead ? (sc->camLeadY - camPxY) : 136;  //   = centre when there is no lead
  if (s[FV_CAMERA_ALIGN_BUSY] != 0) { camAlign885A(sc, onX, onY); return; } // the align machine owns the camera
  s[FR_LEAD_VEL_REQ_X] = (uint8_t)sc->camReqX;                           // $2E/$30 = the post-collision request (88EE+8A6D)
  s[FR_LEAD_VEL_REQ_Y] = (uint8_t)sc->camReqY;
  camGate99DE(s, onX, onY);                                   // deadzone + camera-edge kill
  camSeek91AC(sc);                                            // op 0xE7 seek override + auto derive
  camCommit93E1(s);                                           // accumulate + commit (phase/coarse twins)
}

// C0/7506 (X) / C0/7553 (Y) scene-entry init: cam = clamp((arrTile-8)*16, mask), 16-aligned, with phases,
// step counters and fractions zeroed. Input is the arrival tile ($0102/$0103), not the lead pixel. Called
// by the field host on a fresh entry (a seed carries the live camera). The Y far-pin threshold is $1D1D-6
// (X uses -8), and the far pins sit one px past the scroll-reachable maxima (mx1-256 / my1-224).
static void cameraLaw7506(uint8_t* s, int arrTileX, int arrTileY) {
  int x0 = s[FR_SCROLL_BOUND_LEFT], x1 = s[FR_SCROLL_BOUND_RIGHT], y0 = s[FR_SCROLL_BOUND_TOP], y1 = s[FR_SCROLL_BOUND_BOTTOM];
  int caxX;
  if      (arrTileX <= x0 + 8) caxX = x0 * 2;                 // left pin  (7516/7522)
  else if (arrTileX >  x1 - 8) caxX = (x1 + 1) * 2 - 0x20;    // right pin (753E)
  else                         caxX = (arrTileX - 8) * 2;     // normal    (752E)
  int caxY;
  if      (arrTileY <= y0 + 8) caxY = y0 * 2;                 // top pin   (7563/756F)
  else if (arrTileY >  y1 - 6) caxY = (y1 + 1) * 2 - 0x1C;    // bottom pin (7587)
  else                         caxY = (arrTileY - 8) * 2;     // normal    (7577)
  // Nothing clamps the pins afterwards. In a room shorter than the screen (13 tiles) the bottom pin
  // ($1D1D+1)*2-$1C is one coarse above the top pin, and 757B-7596 stores it as is, so the camera rests 8 px
  // above the top bound. Eight location records do this (00E, 088, 08B, 089, 099, 09A, 0F9, 0FA); none makes
  // a pin negative.
  camPut16(s, FR_CAM_LEFT, caxX); camPut16(s, FR_CAM_RIGHT, caxX + 0x20);
  camPut16(s, FR_CAM_TOP, caxY); camPut16(s, FR_CAM_BOTTOM, caxY + 0x1C);
}
void CtSceneCameraEntry(CtScene* sc, int arrTileX, int arrTileY) {
  if (!sc) return;
  uint8_t* s = sc->mem->s;
  cameraLaw7506(s, arrTileX, arrTileY);
  s[FR_CAM_PHASE_X] = s[FR_CAM_PHASE_Y] = 0;                                  // phases 0 (16-aligned)
  camPut16(s, BR_FIELD_SCROLL_COUNTERS, 0); camPut16(s, BR_FIELD_SCROLL_COUNTERS + 2, 0);             // step counters zeroed at entry
  s[FR_SCROLL_FRAC] = s[FR_SCROLL_FRAC + 1] = 0;                                  // fraction accumulators zeroed
  s[FV_CAM_SEEK_STATE] = 0; s[FV_CAM_SEEK_ARRIVED] = 0; s[FV_CAMERA_ALIGN_BUSY] = 0;                // no seek / no align in progress
  sc->bgD2x = sc->bgD2y = sc->bgD3x = sc->bgD3y = 0;          // every layer built at this camera (C0/0A50)
  s[FV_SCROLL_DRIFT] = s[FV_SCROLL_DRIFT + 1] = s[FV_AUTO_SCROLL_DELTA] = s[FV_AUTO_SCROLL_DELTA + 1] = 0;          // op 0xE6 / auto deltas cleared
  // ...and the BG2/BG3 half: a load zeroes all six step counters and the layer-scroll setup together;
  // the map-header decode (CtSceneLayerScrollLoad) then writes only what the new map asks for.
  s[FV_SCROLL_DRIFT + 2] = s[FV_SCROLL_DRIFT + 3] = s[FV_SCROLL_DRIFT + 4] = s[FV_SCROLL_DRIFT + 5] = 0;          // op 0xE6 BG2/BG3 drift
  s[FR_SCROLL_FRAC + 2] = s[FR_SCROLL_FRAC + 3] = s[FR_SCROLL_FRAC + 4] = s[FR_SCROLL_FRAC + 5] = 0;          // BG2/BG3 4.4 fraction accumulators
  s[FR_LAYER_MAP_BUILT] = s[FR_LAYER_DETACHED] = 0;                                  // free-scroll / detached-from-camera bits
  s[FV_LAYER_OWN_SPEED] = s[FV_LAYER_OWN_SPEED + 1] = s[FV_LAYER_OWN_SPEED + 2] = s[FV_LAYER_OWN_SPEED + 3] = 0;          // BG2/BG3 own speeds
  camPut16(s, BR_FIELD_SCROLL_COUNTERS + 4, 0); camPut16(s, BR_FIELD_SCROLL_COUNTERS + 6, 0);             // BG2 step counters
  camPut16(s, BR_FIELD_SCROLL_COUNTERS + 8, 0); camPut16(s, BR_FIELD_SCROLL_COUNTERS + 10, 0);             // BG3 step counters
}

// C0/A385-A4FB, the location load's layer-scroll setup from the map header at $7E:B500 (md[1] bits $20 / $10 detach
// BG3 / BG2 in $1D36; md[2] / md[3] give BG2's / BG3's own signed 4.4 speed, $1D37-$1D3A). field_bg_tilemap.md.
// C0/74AC-74C5, when $0BC9 is negative: BG2's streamer window at half the camera ($12 / $14 / $16 / $18).
static void layerHalfWindow74AC(uint8_t* s) {
  if (s[FR_BG2_HALF_CAMERA] & 0x80) {
    s[FV_BG2_HALF_CAM_LEFT] = (uint8_t)((s[FR_CAM_LEFT] >> 1) & 0xFE); s[FV_BG2_HALF_CAM_RIGHT] = (uint8_t)(s[FV_BG2_HALF_CAM_LEFT] + 0x20);
    s[FV_BG2_HALF_CAM_TOP] = (uint8_t)(s[FR_CAM_TOP] >> 1);          s[FV_BG2_HALF_CAM_BOTTOM] = (uint8_t)(s[FV_BG2_HALF_CAM_TOP] + 0x1C);
  }
}
void CtSceneLayerScrollLoad(CtScene* sc, uint8_t md1, uint8_t md2, uint8_t md3) {
  if (!sc) return;
  uint8_t* s = sc->mem->s;
  CtWramLayerScrollDecode(s, md1, md2, md3);
  layerHalfWindow74AC(s);                                     // decoded after the camera entry, so the window is set here
  s[FV_BG2_PHASE_X] = s[FV_BG2_PHASE_Y] = 0;                                  // BG2's phases, zeroed with the rest of the $1D page
  // ...and BG3's ($95 / $98): the edge streamer flags BG3's crossings on them (C0/96B7-979A), so a phase left from before
  // a menu put BG3's rows and columns a chip off the camera's (MEASURED: loc 165, playthrough leg 118 f7040, after the
  // shop's menu: $1D95 / $1D98 = 02 / 04 where the cartridge has BG1's 07 / 06, BG3's origin a column and a row ahead).
  s[FV_BG3_PHASE_X] = s[FV_BG3_PHASE_Y] = 0;
}
// The location load's C0/286C entry, after its object init: the camera law (C0/7506 / 7553) and C0/74AC's window.
// C0/7F7E's clear of the $1D page (CtSceneCameraEntry's extra) and the header decode (CtWramLayerScrollDecode,
// C0/A385-A4FB in C0/A33B) ran before the init (memLocationLoad, C0/7F95), so an init op's own store into the page
// stays (e.g. op 0x29's `TSB $1D36 / $1D35` at C0/3E87).
void CtSceneLoadCameraEntry(CtScene* sc, int arrTileX, int arrTileY) {
  if (!sc) return;
  uint8_t* s = sc->mem->s;
  cameraLaw7506(s, arrTileX, arrTileY);
  s[FV_CAMERA_ALIGN_BUSY] = 0;                                              // outside the page, so cleared here
  sc->bgD2x = sc->bgD2y = sc->bgD3x = sc->bgD3y = 0;          // every layer built at this camera (C0/0A50)
  layerHalfWindow74AC(s);
}
// C0/A385-A4FB, the WRAM half: what the header decides, before the location's object init (C0/A33B is C0/00F4's leg).
void CtWramLayerScrollDecode(uint8_t* s, uint8_t md1, uint8_t md2, uint8_t md3) {
  if (!s) return;
  s[FR_MAP_HAS_BG3] = (md1 & 0x80) ? 0x01 : 0x00;                     // A38B BPL / LDA #01 / STA $0BCA (BG3 present)
  s[FR_BG2_HALF_CAMERA] = (md1 & 0x40) ? 0x80 : 0x00;                     // A397 BIT #40 / LDA #80 / STA $0BC9 (the half-camera map mode)
  s[FR_LAYER_DETACHED] = (md1 & 0x20) ? 0x04 : 0x00;                     // A3A9-A3B3
  if (md1 & 0x10) s[FR_LAYER_DETACHED] |= 0x02;                          // A3B7-A3BF
  s[FR_LAYER_MAP_BUILT] = s[FR_LAYER_DETACHED];                                      // A459
  for (int layer = 0; layer < 2; layer++) {                   // A45D (BG2, md[2]) / A4AD (BG3, md[3])
    uint8_t b = layer ? md3 : md2;
    if (!b) continue;                                         // BEQ: the arm is skipped
    int xo = layer ? 0x1D39 : 0x1D37, yo = xo + 1;
    int xc = b & 0x07, yc = (b & 0x70) >> 4;
    if (xc) { uint8_t v = (uint8_t)(1 << (xc - 1)); if (b & 0x08) v = (uint8_t)(-v); s[xo] = v; }
    if (yc) { uint8_t v = (uint8_t)(1 << (yc - 1)); if (b & 0x80) v = (uint8_t)(-v); s[yo] = v; }
    s[FR_LAYER_MAP_BUILT] |= (uint8_t)(layer ? 0x04 : 0x02);              // A4A5 / A4F5
  }
}

// BG2/BG3 sample offsets relative to the camera, in pixels. By $1D35 (C0/78EC BG2 / C0/7CB5 BG3) a layer is uploaded
// from metatile (0,0), so map pixel = counter, or as the window at the entry camera, so map pixel = entry camera +
// counter. field_bg_tilemap.md.
void CtSceneLayerOffsets(const CtScene* sc, int* bg2x, int* bg2y, int* bg3x, int* bg3y) {
  if (!sc) return;
  CtSceneLayerOffsetsOf(sc, sc->mem->s, bg2x, bg2y, bg3x, bg3y);
}
// A layer's counter as the picture shows it: the word FD/C2C1's tail copied from `$1D8B..$1D92` into the set `$0153`
// names ($7F:1510-151F), taken against BG1's shown word; the live counter where the gates below say so. `page` may
// be C0/0918's battle copy at $7F:2000. song_load_freeze.md.
static int ctPubCounter(const CtScene* sc, const uint8_t* s, int live, int tab, int bg1, int waveOwner) {
  if (s != sc->mem->s || !gHdmaBuilt || !legsOn() || (s[FR_HDMA_BUILD_FLAGS] & 0x80) || s[waveOwner]) return (int16_t)camGet16(s, live);
  const uint8_t* t = s + 0x10000 + ((s[FR_HDMA_BUILD_FLAGS] & 0x0F) ? 4 : 0);
  int shown = (int16_t)(t[tab] | (t[tab + 1] << 8));
  int b1Live = (int16_t)camGet16(s, bg1), b1Shown = (int16_t)(t[bg1 - BR_FIELD_SCROLL_COUNTERS + B7_FIELD_HDMA_BG1_SCROLL] |
    (t[bg1 - BR_FIELD_SCROLL_COUNTERS + B7_FIELD_HDMA_BG1_SCROLL + 1] << 8));
  return shown + b1Live - b1Shown;                             // (THE PUBLISHED COUNTERS)
}
// A layer's own shown word (L = 1 BG2, 2 BG3; v = 0 H, 1 V) for a reader that places the layer by its counter alone:
// 1 and the word of the set on screen, or 0 where the live counter is the picture's. song_load_freeze.md.
int CtSceneShownCounter(const CtScene* sc, const uint8_t* s, int L, int v, int* out) {
  static const int waveOf[3] = { 0, FR_BG2_WAVE_ON, MR_FIELD_WINDOW_WAVE_ON };
  if (!sc || !s || L < 1 || L > 2) return 0;
  if (s != sc->mem->s || !gHdmaBuilt || !legsOn() || (s[FR_HDMA_BUILD_FLAGS] & 0x80) || s[waveOf[L]]) return 0;
  const uint8_t* t = s + 0x10000 + ((s[FR_HDMA_BUILD_FLAGS] & 0x0F) ? 4 : 0) + B7_FIELD_HDMA_BG1_SCROLL + L * 8 + (v ? 2 : 0);
  if (out) *out = (int16_t)(t[0] | (t[1] << 8));
  return 1;
}
void CtSceneLayerOffsetsOf(const CtScene* sc, const uint8_t* s, int* bg2x, int* bg2y, int* bg3x, int* bg3y) {
  if (!sc || !s) return;
  const int c2x = ctPubCounter(sc, s, BR_FIELD_SCROLL_COUNTERS + 4, B7_FIELD_HDMA_BG2_SCROLL, BR_FIELD_SCROLL_COUNTERS, FR_BG2_WAVE_ON),
            c2y = ctPubCounter(sc, s, BR_FIELD_SCROLL_COUNTERS + 6, B7_FIELD_HDMA_BG2_SCROLL + 2, BR_FIELD_SCROLL_COUNTERS + 2, FR_BG2_WAVE_ON);
  const int c3x = ctPubCounter(sc, s, BR_FIELD_SCROLL_COUNTERS + 8, B7_FIELD_HDMA_BG3_SCROLL, BR_FIELD_SCROLL_COUNTERS, MR_FIELD_WINDOW_WAVE_ON),
            c3y = ctPubCounter(sc, s, BR_FIELD_SCROLL_COUNTERS + 10, B7_FIELD_HDMA_BG3_SCROLL + 2, BR_FIELD_SCROLL_COUNTERS + 2, MR_FIELD_WINDOW_WAVE_ON);
  int b1x = (int16_t)camGet16(s, BR_FIELD_SCROLL_COUNTERS), b1y = (int16_t)camGet16(s, BR_FIELD_SCROLL_COUNTERS + 2);
  int cx = camGet16(s, FR_CAM_LEFT) * 8 + (s[FR_CAM_PHASE_X] & 7), cy = camGet16(s, FR_CAM_TOP) * 8 + (s[FR_CAM_PHASE_Y] & 7);
  int det2 = s[FR_LAYER_MAP_BUILT] & 0x02, det3 = s[FR_LAYER_MAP_BUILT] & 0x04;
  // A camera-built BG2 in the half-camera map mode ($0BC9 bit 7) is built from C0/792F's window, `$12 = ($0A >> 1)
  // & FE` / `$16 = $0E >> 1` of the entry camera (C0/74B1), so its map pixel is that window's origin plus its counter.
  if (!det2 && (s[FR_BG2_HALF_CAMERA] & 0x80)) {
    int ex = (cx - b1x + sc->bgD2x) >> 3, ey = (cy - b1y + sc->bgD2y) >> 3;   // BG2's build camera in chips (the entry's
                                                                             //   or a rebuild's, see below)
    if (bg2x) *bg2x = ((ex >> 1) & 0xFE) * 8 + c2x - cx;
    if (bg2y) *bg2y = (ey >> 1) * 8 + c2y - cy;
  } else {
  // A camera-built layer whose tilemap was rebuilt at a later camera (op 0xE5's style branch: C0/78EC / 7CB5 build at
  // the live $1D0A/$1D0E and C0/74E8 / 74F7 zero its counters, ctXferReorigin) sits on its own build camera:
  // bgD2*/bgD3* = its build camera minus BG1's, 0 until such a rebuild.
  if (bg2x) *bg2x = c2x - (det2 ? cx : b1x - sc->bgD2x);
  if (bg2y) *bg2y = c2y - (det2 ? cy : b1y - sc->bgD2y);
  }
  if (bg3x) *bg3x = c3x - (det3 ? cx : b1x - sc->bgD3x);
  if (bg3y) *bg3y = c3y - (det3 ? cy : b1y - sc->bgD3y);
}

// The field host passes this frame's post-collision scroll request ($1D2E/$1D30 units, signed 1/16 px) and
// the lead's start-of-frame foot (px), consumed by CtSceneCameraTick. leadValid = 0: no gate motion.
void CtSceneCameraInput(CtScene* sc, int reqX, int reqY, int leadX, int leadY, int leadValid) {
  if (!sc) return;
  sc->camReqX = reqX; sc->camReqY = reqY;
  sc->camLeadX = leadX; sc->camLeadY = leadY; sc->camHaveLead = leadValid;
}

// The field camera in pixels: camPx = $1D0A*8 + ($1D93&7) (same for Y). Entry and D8 leave the camera
// 16-aligned, so $1D93&7 == $1D87&7 == camPx mod 8 (what oam.c and battle staging read).
void CtSceneCameraPx(const CtScene* sc, int* camx, int* camy) {
  if (!sc) return;
  CtSceneCameraPxOf(sc->mem->s, camx, camy);
}
void CtSceneCameraPxOf(const uint8_t* s, int* camx, int* camy) {
  if (!s) return;
  if (camx) *camx = camGet16(s, FR_CAM_LEFT) * 8 + (s[FR_CAM_PHASE_X] & 7);
  if (camy) *camy = camGet16(s, FR_CAM_TOP) * 8 + (s[FR_CAM_PHASE_Y] & 7);
}

