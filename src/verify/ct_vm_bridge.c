// ct_vm_bridge.c -- the WRAM bridge for the lockstep oracle differential (--vmdiff) and the write-mask compare, out of ct_vm.c (D8).
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <stddef.h>   // offsetof: the CtWram layout assert
#include <stdlib.h>
#include <math.h>
#include "field_ops.h"
#include "move.h"
#include "ct_vm.h"
#include "field_vm.h"
#include "field_ram.h"
#include "menu_ram.h"
#include "ct_vm_follow.h"
#include "ct_vm_window.h"
#include "ct_vm_priv.h"   // Mem, its accessors, struct CtScene: shared by the ct_vm*.c files
#include "tables/ct_regroup.h"          // baked ROM battle-RETURN regroup script templates (tools/_gen_regroup.py)
#define CTPI 3.14159265358979323846
#include "ct_vm_priv.h"
#include "ct_vm_bridge.h"

// The bridge's own images over the modelled WRAM (WM_LEN, ct_vm_priv.h), and the index's inverse.
static uint8_t gWmExcl[WM_LEN];    // bits the harness injected -> comparing them would lie
static uint8_t gWmShadow[WM_LEN];  // our image at frame start
static uint8_t gWmSeedO[WM_LEN];   // the oracle's image at reset -> the coverage denominator
static uint8_t gWmOchg[WM_LEN];    // bits the oracle has changed since the seed
static int32_t gWmFirst[WM_LEN];   // frame each address first diverged (-1 = never)
static uint32_t wmAddr(int i) {
  if (i < 0x10000) return 0x7E0000u + (uint32_t)i;
  if (i < 0x10200) return 0x7F0000u + (uint32_t)(i - 0x10000);
  return 0x7F0200u + (uint32_t)(i - 0x10200);
}

// ---- WRAM bridge for the lockstep oracle differential (--vmdiff) ----
// The ROM keeps per-object state in WRAM; this VM keeps it in CtSS/actors. These map between them, to seed
// from an oracle state and compare the scheduler state frame by frame. WRAM: $7E at offset 0, $7F0000 at
// 0x10000. The runner reads the op at $7F2001+IP, so IP = body addr + header (body = raw+1+header). X = obj*2.

// raw decompressed script vs the oracle's $7F2000 image (wram off 0x12000). 0 = identical.
int CtSceneScriptDiffWram(const CtScene* sc, const uint8_t* w, int* firstDiff) {
  int diffs = 0; if (firstDiff) *firstDiff = -1;
  for (int k = 0; k < sc->rawLen && 0x12000 + k < 0x20000; k++)
    if (sc->raw[k] != w[FV_SCRIPT_IMAGE + k]) { if (firstDiff && *firstDiff < 0) *firstDiff = k; diffs++; }
  return diffs;
}

// How many objects the draw compare graded on the last CtSceneDiffWram call, and out of how many. A check
// that pins "0 divergences" also pins this, so a filter such as the class guard (C0/B0F3) cannot swallow
// every object unseen. The compare itself increments the count; re-deriving it here would copy the guard.
// (gDrawGraded, gDrawTotal: ct_vm_seed.c, a saved state keeps them)
int CtSceneDrawGraded(const CtScene* sc, const uint8_t* w, int* total) {
  (void)sc; (void)w;
  if (total) *total = gDrawTotal;
  return gDrawGraded;
}

// Compare the scheduler state to the oracle WRAM; record up to `cap` divergences this frame. Compares
// $1C00 priority always and $1180 IP while the object runs a function (prio < 7). withPos adds position.
int CtSceneDiffWram(CtScene* sc, const uint8_t* w, int withPos, CtVmDiff* out, int cap) {
  int n = 0, hoff = CTW_IPOFF(sc);
  gDrawGraded = 0; gDrawTotal = sc->nobj;
  for (int o = 0; o < sc->nobj && n < cap; o++) {
    int x = o * 2;
    CtSS* s = &sc->st[o];
    int oPrio = w[FV_OBJ_LEVEL + x] & 0x07;
    int oIp   = w[FV_OBJ_IP + x] | (w[FV_OBJ_IP + 1 + x] << 8);
    // VMDIFF_ACT=1: also compare the $0F00 activation latch (the C0/A810 pass). Off by default so the
    // pinned checks keep their field set.
    { static int actOn = -1; if (actOn < 0) { const char* e = getenv("VMDIFF_ACT"); actOn = e && *e != '0'; }
      if (actOn) {
        int myAct = r8(sc->mem, 0x7E0F00 + (uint32_t)x) != 0;
        int oAct  = w[FV_OBJ_ACTIVE + x] != 0;
        // Class 8 is never written by the pass (C0/A824 `CMP #08 / BEQ ->A83E`), so comparing it would
        // compare the seed. Class 7 is: C0/A828 `CMP #07 / BEQ ->A86B` -> `JSR C0/A947`, its own signed,
        // unclamped window test (disasm/notes/field_trigger_latch_a947.md).
        int cls = r8(sc->mem, 0x7E1100 + (uint32_t)x);
        if (cls != 8 && myAct != oAct && n < cap)
          out[n++] = (CtVmDiff){ o, "act", myAct, oAct };
      } }
    // VMDIFF_DRAW=1 (off by default): compare `draw` against the ROM's predicate C0/B0F1 -> C0/B127 on `$1A81,X` (0
    // shown -> $01, 1 hidden -> $00, 2 removed -> $80), under the ROM's class skip (`$1100,X` bit 7, or 7).
    // frame_wiring.md.
    { static int drwOn = -1; if (drwOn < 0) { const char* e = getenv("VMDIFF_DRAW"); drwOn = e && *e != '0'; }
      uint8_t cls = w[FV_OBJ_STATE + x];
      if (drwOn && !(cls & 0x80) && cls != 7) {
        gDrawGraded++;                                 // the guard's only copy -- see CtSceneDrawGraded
        int myV = sc->actors[o].draw == 0 ? 0x01 : (sc->actors[o].draw == 2 ? 0x80 : 0x00);
        if (myV != w[FV_OBJ_VISIBLE + x] && n < cap)
          out[n++] = (CtVmDiff){ o, "draw", myV, w[FV_OBJ_VISIBLE + x] };
      } }
    if (s->prio != oPrio && n < cap) out[n++] = (CtVmDiff){ o, "prio", s->prio, oPrio };
    if (s->prio < 7) {                               // we're running a function: compare the IP
      int addr = s->addr;
      int myIp = (addr < 0) ? -1 : (addr + hoff);
      if (myIp != oIp && n < cap) out[n++] = (CtVmDiff){ o, "ip", myIp, oIp };
    }
    if (withPos) {                                   // pixels -> subpixels for the oracle compare (rounded, lossless)
      int oPx = w[MR_FIELD_OBJ_X + x] | (w[MR_FIELD_OBJ_X + 1 + x] << 8);
      int oPy = w[MR_FIELD_OBJ_Y + x] | (w[MR_FIELD_OBJ_Y + 1 + x] << 8);
      int myPx = r16((Mem*)sc->mem, 0x7E1800 + (uint32_t)o * 2);
      int myPy = r16((Mem*)sc->mem, 0x7E1880 + (uint32_t)o * 2);
      if (myPx != oPx && n < cap) out[n++] = (CtVmDiff){ o, "posX", myPx, oPx };
      if (myPy != oPy && n < cap) out[n++] = (CtVmDiff){ o, "posY", myPy, oPy };
    }
  }
  return n;
}

// ---- Write-mask byte compare (see ct_vm.h) ----
// Gather our three disjoint buffers into the linear order the oracle's WRAM image uses.
static void wmGatherM(const Mem* m, uint8_t* out) {
  memcpy(out, m->s, 0x10000);                    // $7E0000..$7EFFFF
  memcpy(out + 0x10000, m->g, 0x200);            // $7F0000 globals/flags
  memcpy(out + 0x10200, m->l, 0x200);            // $7F0200 script locals
}
void CtVmWmaskEnable(int on) {
  if (on < 0) { const char* e = getenv("VMDIFF_WMASK"); gWm = e && *e != '0'; }
  else gWm = on ? 1 : 0;
}
int CtVmWmaskOn(void) { return gWm; }

// Each pair below is a thin shell over one Mem* core: sc->mem is the CtWram (CtSceneCreateIn), so the
// scene-addressed and wram-addressed entry points are the same call.
static void wmResetM(const Mem* m, const uint8_t* w) {
  memset(gWmMask, 0, sizeof gWmMask); memset(gWmExcl, 0, sizeof gWmExcl);
  memset(gWmOchg, 0, sizeof gWmOchg);
  for (int i = 0; i < WM_LEN; i++) gWmFirst[i] = -1;
  gWmDropped = 0;
  // The seed is bulk memcpys, not w8 calls, so it leaves the mask empty: a seeded byte never written is
  // inherited, not claimed. Record the oracle's seed image as the coverage denominator.
  if (w) memcpy(gWmSeedO, w, WM_LEN); else memset(gWmSeedO, 0, sizeof gWmSeedO);
  if (m) wmGatherM(m, gWmShadow); else memset(gWmShadow, 0, sizeof gWmShadow);
}
void CtVmWmaskReset(const CtScene* sc, const uint8_t* w) { wmResetM(sc ? sc->mem : NULL, w); }
void CtVmWmaskResetW(CtWram* w7e, const uint8_t* w)      { wmResetM((const Mem*)w7e, w); }

void CtVmWmaskExclude(uint32_t addr, int len) {
  if (!gWm) return;
  for (int k = 0; k < len; k++) { int i = wmIndex(addr + (uint32_t)k); if (i >= 0) gWmExcl[i] = 0xFF; }
}

static void wmFramePreM(const Mem* m) { if (gWm && m) wmGatherM(m, gWmShadow); }
void CtVmWmaskFramePre(const CtScene* sc) { wmFramePreM(sc ? sc->mem : NULL); }
void CtVmWmaskFramePreW(CtWram* w7e)      { wmFramePreM((const Mem*)w7e); }

static void wmFramePostM(const Mem* m, const uint8_t* w) {
  if (!gWm || !m) return;
  static uint8_t live[WM_LEN];
  wmGatherM(m, live);
  for (int i = 0; i < WM_LEN; i++) {
    uint8_t d = (uint8_t)(gWmShadow[i] ^ live[i]);
    if (d) gWmMask[i] |= d;                    // the raw-pointer paths land here, per bit
    if (w) { uint8_t o = (uint8_t)(gWmSeedO[i] ^ w[i]); if (o) gWmOchg[i] |= o; }
  }
}
void CtVmWmaskFramePost(const CtScene* sc, const uint8_t* w) { wmFramePostM(sc ? sc->mem : NULL, w); }
void CtVmWmaskFramePostW(CtWram* w7e, const uint8_t* w)      { wmFramePostM((const Mem*)w7e, w); }

// Latching byte compare: each address is reported once, at the frame it first diverged.
static int wmDiffM(const Mem* m, const uint8_t* w, int frame, CtVmByteDiff* out, int cap) {
  if (!gWm || !m || !w) return 0;
  static uint8_t live[WM_LEN];
  wmGatherM(m, live);
  int n = 0;
  for (int i = 0; i < WM_LEN && n < cap; i++) {
    uint8_t mk = (uint8_t)(gWmMask[i] & ~gWmExcl[i]);
    if (!mk || gWmFirst[i] >= 0) continue;
    if (!((live[i] ^ w[i]) & mk)) continue;
    gWmFirst[i] = frame;
    out[n++] = (CtVmByteDiff){ wmAddr(i), mk, live[i], w[i], gWmSeedO[i], frame };
  }
  return n;
}
int CtSceneDiffWramMasked(const CtScene* sc, const uint8_t* w, int frame,
                          CtVmByteDiff* out, int cap) {
  return wmDiffM(sc ? sc->mem : NULL, w, frame, out, cap);
}
int CtSceneDiffWramMaskedW(CtWram* w7e, const uint8_t* w, int frame,
                           CtVmByteDiff* out, int cap) {
  return wmDiffM((const Mem*)w7e, w, frame, out, cap);
}

// The byte census: the unmodelled bytes (the oracle changed them, the port never claims them), folded into runs, on
// the condition CtVmWmaskStats counts; for --vmdiff and CT_FIELDLOCK. $0508-$06FF is the 65816 stack: excluded.
// phase_f_byte_census.md.
static int wmIsStack(uint32_t a) { return a >= 0x7E0508u && a < 0x7E0700u; }

// Regions the port models but writes outside the $7E image this mask watches; they would otherwise list
// as unmodelled. Every entry names the check that grades it. CtBuildFieldOAM builds $0700/$0900 into
// scratch buffers (main.c).
static const struct { uint32_t lo, hi; const char* graded; } kWmElsewhere[] = {
  { 0x7E0700, 0x7E08FF, "OAM shadow, built into scratch -- graded by oam-build-field (0 mismatches)" },
  { 0x7E0900, 0x7E091F, "OAM high table, same build -- graded by oam-build-field" },
};
static const char* wmElsewhere(uint32_t a) {
  for (size_t k = 0; k < sizeof kWmElsewhere / sizeof kWmElsewhere[0]; k++)
    if (a >= kWmElsewhere[k].lo && a <= kWmElsewhere[k].hi) return kWmElsewhere[k].graded;
  return NULL;
}

void CtVmWmaskCensusReport(int toStdout) {
  FILE* f = toStdout ? stdout : stderr;
  if (!gWm) { fprintf(f, "  [census] wmask is OFF -- nothing to report\n"); return; }
  // The 65816 stack is filtered here and counted separately, not in CtVmWmaskStats, whose count is
  // pinned by vmdiff-wmask-party3.
  int tot = 0, runs = 0, stk = 0, els = 0;
  for (int i = 0; i < WM_LEN; i++) {
    if (!gWmOchg[i] || gWmMask[i]) continue;
    uint32_t a = wmAddr(i);
    if (wmIsStack(a)) stk++; else if (wmElsewhere(a)) els++; else tot++;
  }
  fprintf(f, "  [census] %d unmodelled byte(s) -- the oracle drove them and we never claim them"
             " (+%d in the 65816 stack $0508-$06FF, structurally unclaimable and not listed;"
             " +%d modelled OUTSIDE this image, listed below with their grader)\n", tot, stk, els);
  for (int i = 0; i < WM_LEN; ) {
    if (!gWmOchg[i] || gWmMask[i] || wmIsStack(wmAddr(i))) { i++; continue; }
    const char* gr = wmElsewhere(wmAddr(i));
    int j = i + 1, ex = gWmExcl[i] ? 1 : 0;
    while (j < WM_LEN && gWmOchg[j] && !gWmMask[j] && (gWmExcl[j] ? 1 : 0) == ex
           && !wmIsStack(wmAddr(j)) && wmElsewhere(wmAddr(j)) == gr
           && wmAddr(j) == wmAddr(j - 1) + 1) j++;
    fprintf(f, "  [census] $%06X..$%06X  %5d B  %s\n", wmAddr(i), wmAddr(j - 1), j - i,
            gr ? gr : ex ? "HARNESS-INJECTED (excluded from the compare)" : "unclaimed");
    runs++;
    i = j;
  }
  fprintf(f, "  [census] %d run(s)\n", runs);
}

void CtVmWmaskStats(int* masked, int* excluded, int* oracleChanged, int* unmodelled, int* dropped) {
  int mk = 0, ex = 0, oc = 0, un = 0;
  for (int i = 0; i < WM_LEN; i++) {
    if (gWmMask[i]) mk++;
    if (gWmExcl[i]) ex++;
    if (gWmOchg[i]) { oc++; if (!gWmMask[i]) un++; }   // the ROM drives it and we never write it
  }
  if (masked) *masked = mk; if (excluded) *excluded = ex;
  if (oracleChanged) *oracleChanged = oc; if (unmodelled) *unmodelled = un;
  if (dropped) *dropped = gWmDropped;
}


