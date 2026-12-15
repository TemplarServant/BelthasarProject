// ct_vm_bridge.c -- the WRAM bridge for the lockstep oracle differential (--vmdiff) and the write-mask compare, out of ct_vm.c (D8).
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
    if (sc->raw[k] != w[0x12000 + k]) { if (firstDiff && *firstDiff < 0) *firstDiff = k; diffs++; }
  return diffs;
}

// Seed our VM's per-object scheduler state + script memory from an oracle WRAM image.
void CtSceneSeedFromWram(CtScene* sc, const uint8_t* w) {
  memcpy(sc->mem->s, w, 0x10000);                    // $7E0000..$7EFFFF
  memcpy(sc->mem->g, w + 0x10000, 0x200);            // $7F0000 globals/flags
  memcpy(sc->mem->l, w + 0x10200, 0x200);            // $7F0200 locals
  // ...and $7F:0400-FFFF (Mem is a flat 128 KB image, see ct_wram_layout_assert), which holds the sprite
  // templates at $7F:4800 and the staged OAM records at $7F:4BC0 read by C0/CAD9 and C0/B309.
  memcpy(sc->mem->hi, w + 0x10400, 0xFC00);         // $7F0400..$7FFFFF
  // ...and the engine's programs at $7F3700-3785 (C0/5CEC's copies), which this VM executes from sc->raw.
  // They change while a scene runs: op 0xD9 writes each walk's destination and facing into its `96 x y` /
  // `A6 f` (C0/3311-333C), so a mid-walk state carries them only in WRAM.
  if (sc->raw && sc->rgBase >= 0) memcpy(sc->raw + 0x1700, w + 0x13700, 0x86);
  // ...and the rest of the image, $7F2000-36FF: the runner reads every op from $7F:2001 + IP (C0/5A46), so the
  // seed's bytes are the script it runs. Taken only when the seed holds this scene's image (same object count
  // and fn table). A poked seed runs the poked script on both sides (tools/battle_sim.py writes
  // `83 id op2 / 8B x y ...` at $7F:3000 and points objects' $1180,X there).
  if (sc->raw && sc->rgBase >= 0 && !memcmp(w + 0x12000, sc->raw, (size_t)(1 + sc->header)))
    memcpy(sc->raw, w + 0x12000, 0x1700);
  int hoff = CTW_IPOFF(sc);
  // The dialogue string table is $012B/$012C/$012D (op 0xB8, C0/3557); the loader clears the bank byte
  // (C0/0BDA) and op 0xBB refuses a box while it is zero (C0/3570). Read the seed's pointer back.
  if (w[0x12D] != 0) {
    sc->tbTable = (w[0x12B] | (w[0x12C] << 8) | (w[0x12D] << 16)) - 0xC00000;
    if (w[0x129] != 0) sc->tbTableAtShow = sc->tbTable;   // a box already up: it was opened on this table
  }
  // A box up at capture time ($0129 != 0 with the speaker's $7F0A00,X latch set): rebuild the host view
  // (sc->textbox, speaker $012E, string $012A, position request $0130) so CtSceneAdvance can close it.
  if (w[0x129] != 0) {
    int spk = w[0x12E] / 2;
    if (spk < sc->nobj && w[0x10A00 + spk * 2] != 0) {
      sc->textbox = 1; sc->tbObj = spk; sc->tbIndex = w[0x12A]; sc->tbChoice = 0; sc->tbOpt = -1;
      sc->tbOp = (w[0x130] == 1) ? 0xC1 : (w[0x130] == 2) ? 0xC2 : 0xBB;
      sc->st[spk].tb = 1;
    }
  }
  // Iris (DP = $0100): $0139 = state (1 opening, 2 closing, 0 idle; C0/2263 `STZ $39` ends the open and the
  // radius stays), $013A/$013B = centre in screen pixels (copied to $0350/$0352 for C3/0008), $013C = radius
  // (INC at C0/2260, DEC at 226D), $013D = target ($20).
  sc->irisState = (w[0x139] == 1) ? 1 : (w[0x139] == 2) ? 2 : 0;   // (the rest -- $013A-$013D, the tables -- IS the seed)
  // The party trail runs in the player movement controller, gated by $0162 == 0 && $011F != 0 (player.c);
  // restore both from the state.
  sc->explore  = (w[0x11F] != 0);                    // $011F: 0 = control locked (E3 00 / cutscene)
  sc->moveLock = (w[0x162] != 0);                    // $0162 != 0 also locks the controller (+ party-trail)
  // The screen brightness is $0119 (the NMI's C0/EC4E `LDA $0119 / BNE ->EC55 / LDA #80 / STA $2100` writes it
  // to INIDISP every frame). sc->bright is its low nibble (CtSceneSyncBright); rebuild it from the byte rather
  // than keep what the create-time prescan's fn0 set.
  sc->bright = w[0x119] & 0x0F;
  for (int o = 0; o < sc->nobj; o++) {
    int x = o * 2;
    int ip   = w[0x1180 + x] | (w[0x1181 + x] << 8);
    int prio = w[0x1C00 + x] & 0x07;
    int px   = w[0x1800 + x] | (w[0x1801 + x] << 8);
    int py   = w[0x1880 + x] | (w[0x1881 + x] << 8);
    int waitf= w[0x10980 + x];                       // $7F0980 CALL wait flag
    CtSS* s = &sc->st[o];
    memset(s->ret, 0, sizeof s->ret);
    for (int p = 0; p < 8; p++) {                    // $7F0580[ prio*0x80 + obj*2 ] return stack
      int ra = w[0x10580 + p * 0x80 + x] | (w[0x10580 + p * 0x80 + x + 1] << 8);
      s->ret[p] = ra ? (ra - hoff) : 0;
    }
    int cd = w[0x1001 + x];                          // $1001,X cadence countdown (run when it hits 0)
    int pd = w[0x1000 + x] & 0x7F;                   // $1000,X cadence period (bit 7 = paused), taken from the
    sc->actors[o].moveAnim = pd;                     // seed (op 0x87 periods set before the capture are not
                                                     // replayed). pd = 0 -> the C0/42D7 fallback cadence 1.
    s->prio = prio; s->dc = cd; s->tb = 0; s->nm = 0;   // the shadow is $1001,X, seeded as is: 0 means
                                                        // "expired, not yet enqueued" and C0/59F2 runs it
                                                        // on the first build.
    s->waitObj = -1; s->waitPrio = 0; s->callAddr = -1;
    // Op 0xB0/0xB2 is an active idle-keeper (C0/3002: drives the idle anim, sets $1A01 = 1 and CLCs so the IP
    // never advances), not "no script". Keep the IP so it keeps running.
    uint8_t opAtIp = (0x12001 + ip < 0x20000) ? w[0x12001 + ip] : 0;   // script base = $7F2001 (= w[0x12001])
    int parkedScript = (opAtIp == 0xB0 || opAtIp == 0xB2);
    // Prio-7 disposition: the ROM has no idle state; the runner executes at $1180 every cadence visit, and
    // a finished object parks on a forever-yield op (B0/B2). A prio-7 object on any other op is an autorun
    // in flight and resumes at its IP. Only a stale Return park (op 0x00) seeds as idle; the port's own
    // op 0x00 at prio 7 idles it again at once, so both converge.
    s->addr = (prio >= 7 && w[0x1A01 + x] == 0 && !parkedScript && opAtIp == 0x00) ? -1 : (ip - hoff);
                                                     // a ticket ($1A01 > 0) or a B0/B2 park keeps the IP: a
                                                     // paced NPC runs its mover at prio 7
    // Reconstruct an in-flight CALL+WAIT (op 0x04/0x07): the ROM parks $1180 ON the call op with
    // the wait flag set; our model advances the IP past it and tracks waitObj. Bridge it.
    if (waitf && s->addr >= 0 && s->addr < sc->blen) {
      uint8_t op = sc->body[s->addr];
      if (op == 0x04 || op == 0x07) {
        // 0x07's poll arm (C0/6232) re-reads the host the same way its install did: $0197 + slot.
        int tgt = (op <= 0x04) ? sc->body[s->addr + 1] / 2 : (w[0x0197 + sc->body[s->addr + 1]] & 0x7F) / 2;
        int pr  = (sc->body[s->addr + 2] & 0xF0) >> 4;
        s->callAddr = s->addr;
        s->addr += opLen(sc->body, s->addr);
        if (tgt < sc->nobj) { s->waitObj = tgt; s->waitPrio = pr; }
      } else {
        // The latch is set but the IP is elsewhere: a higher-priority function pre-empted the waiter, and its
        // parked 04/07 is the return slot the RETURN will land on (the op-0x00 scan, the first slot above prio).
        for (int p = prio + 1; p < 8; p++) {
          int ra = s->ret[p];
          if (!ra) continue;
          if (ra > 0 && ra + 2 < sc->blen && (sc->body[ra] == 0x04 || sc->body[ra] == 0x07)) {
            int tgt = (sc->body[ra] == 0x04) ? sc->body[ra + 1] / 2 : (w[0x0197 + sc->body[ra + 1]] & 0x7F) / 2;
            if (tgt < sc->nobj) { s->waitObj = tgt; s->waitPrio = (sc->body[ra + 2] & 0xF0) >> 4;
                                  s->callAddr = ra; }   // ret[p] stays ON the 04: the RETURN polls there
                                                         // (or installs anew if a 04 of the pre-empting
                                                         // function cleared the latch first)
          }
          break;
        }
      }
    }
    // Units: WRAM $1800/$1880 are subpixels (1/16 px); fx/fy and actors[].x/.y are pixels. The fraction is
    // kept in the fx double, so the conversion is lossless.
    sc->actors[o].x = px >> 4; sc->actors[o].y = py >> 4; sc->actors[o].hasPos = 1;
    sc->actors[o].facing = w[0x1600 + x];            // $1600,X facing (read by op 0x24/branches)
    sc->fx[o] = px / 16.0; sc->fy[o] = py / 16.0;
    sc->mspd[o] = sc->actors[o].moveSpeed = w[0x1A00 + x];   // $1A00,X move speed (op 0x89): drives mvComp velocity
    sc->mode[o] = w[0x1100 + x];                    // $1100,X move mode, the C0/A819 dispatch key (lead PC 0,
                                                    // scripted NPC 4, empty 0x80); set at load only
    // `dead` is $1100,X bit 7: the byte op 0x0A stores (C0/625F `LDA #80 / STA $1100,X`) and the first test of
    // the draw-list gate (C0/A88F BMI), the rebuild (C0/B0F3) and the OAM drain (C0/CAD9). Taken from the
    // seed, not from the create-time prescan, which ran fn0 with whatever story flags the host passed.
    sc->actors[o].dead = (w[0x1100 + x] & 0x80) ? 1 : 0;
    // The sprite's identity, from the seed: every loader keeps its id operand in `$1101,X` -- C0/448A (op 0x81,
    // `$1100,X` = 3), C0/4564 (ops 0x82 / 0x83: 4, and 5 -- 6 when the second operand's bit 7 is set, C0/47F0).
    // pc_loader_op80.md.
    { int ty = w[0x1100 + x], id = w[0x1101 + x];
      if (ty == 3) sc->actors[o].sprite = id;
      else if (ty == 4) sc->actors[o].sprite = id + 7;
      else if (ty == 5 || ty == 6) sc->actors[o].sprite = id + 256; }   // (THE SEED'S SPRITE)
    sc->actors[o].solid = w[0x1B01 + x] & 1;        // $1B01,X bit 0 = solid: a loaded NPC blocks and touch-triggers
    // `draw` is $1A81, the script-visibility byte the ops write (C0/4CD5 #01 shown, 4CE0 #00 hidden, 4CE6 #80
    // removed, all into the tail C0/4CD9). $0F00 is a different quantity: C0/A810 derives it from $1A81 and
    // the camera window. Consumers that mean "this frame" read $0F00 directly (npcSolidTile /
    // CtSceneActorTouchable).
    sc->actors[o].draw = (w[0x1A81 + x] & 0x80) ? 2 : (w[0x1A81 + x] ? 0 : 1);
    if (w[0x0F00 + x] != 0) sc->actors[o].defined = 1;        // an active/placed NPC -> defined (so it counts as placed)
    sc->b00[o] = (int8_t)w[0x10B00 + x];            // $7F0B00,X signed: a mid-step mover resumes its lifecycle
                                                    // phase (> 0 issue frame, 0 clamp, 0x80 vector)
    sc->c1C81[o] = w[0x1C81 + x];   // $1C81,X snap enable (op 0x0E): op 0x96 walks to the tile centre via
                                    // C0/305D (1 px per visit)
    // $1C80,X collision gates (op 0x0D). Field enemies often have 0 (no map bounce).
    { uint8_t c80 = w[0x1C80 + x];
      sc->coll[o] = (c80 >> 1) & 1; sc->collMap[o] = c80 & 1;
      sc->actors[o].coll = sc->coll[o]; sc->actors[o].collMap = sc->collMap[o]; }
    sc->actors[o].cadPause = (w[0x1000 + x] & 0x80) ? 1 : 0;  // $1000 bit 7 pause (op 0x0B/0x0C)
    // $1A81, the script visibility flag the activation pass reads, copied from the seed.
    w8(sc->mem, 0x7E1A81 + (uint32_t)x, w[0x1A81 + x]);
    // In-flight move: the per-frame velocity is $1900/$1980 (signed 8-bit subpx per frame) and the step
    // ticket $1A01. A mover caught mid-step resumes with that velocity this frame.
    int vx = (int8_t)w[0x1900 + x], vy = (int8_t)w[0x1980 + x], tk = w[0x1A01 + x];
    if ((vx || vy) && tk > 0) {                            // active mid-step = a nonzero ticket, at any prio
      sc->mx[o] = vx / 16.0; sc->my[o] = vy / 16.0;        // (a paced NPC whose autorun returned to prio 7
      sc->cycles[o] = tk; sc->hasTask[o] = 1;              // still drains its mover); with tk == 0 the
    }                                                      // velocity is stale
    // In-flight blocking anim (op 0xAB/0xB7): C0/2E9A parks the IP on the op with $1780 = 2 (once), $1781 =
    // anim id, $7F0B01,X = 2 while C0/CA4B plays it and 1 = "complete on next visit". CtVmAnimFamily tests
    // that byte on every visit, so a seeded 2 parks and a seeded 1 completes. See ctAnimSyncActor.
    ctAnimSyncActor(&sc->actors[o], w, x);
  }
  // ...and the lead. CtSceneCreate took $0197 from the party the scene was built with, before this seed; the seed's
  // $0197 (C0/426A's slot-0 object) is the lead the state carries, the same rule as there. A state whose lead is not
  // Crono's object (Marle leading after Crono fell) otherwise steers the old object and leaves the lead standing.
  { int v = w[0x0197];
    if (!(v & 0x80) && v / 2 < sc->nobj) { sc->playerObj = v / 2; sc->playerLoaded = 1; } }
}

// How many objects the draw compare graded on the last CtSceneDiffWram call, and out of how many. A check
// that pins "0 divergences" also pins this, so a filter such as the class guard (C0/B0F3) cannot swallow
// every object unseen. The compare itself increments the count; re-deriving it here would copy the guard.
int gDrawGraded = 0, gDrawTotal = 0;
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
    int oPrio = w[0x1C00 + x] & 0x07;
    int oIp   = w[0x1180 + x] | (w[0x1181 + x] << 8);
    // VMDIFF_ACT=1: also compare the $0F00 activation latch (the C0/A810 pass). Off by default so the
    // pinned checks keep their field set.
    { static int actOn = -1; if (actOn < 0) { const char* e = getenv("VMDIFF_ACT"); actOn = e && *e != '0'; }
      if (actOn) {
        int myAct = r8(sc->mem, 0x7E0F00 + (uint32_t)x) != 0;
        int oAct  = w[0x0F00 + x] != 0;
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
      uint8_t cls = w[0x1100 + x];
      if (drwOn && !(cls & 0x80) && cls != 7) {
        gDrawGraded++;                                 // the guard's only copy -- see CtSceneDrawGraded
        int myV = sc->actors[o].draw == 0 ? 0x01 : (sc->actors[o].draw == 2 ? 0x80 : 0x00);
        if (myV != w[0x1A81 + x] && n < cap)
          out[n++] = (CtVmDiff){ o, "draw", myV, w[0x1A81 + x] };
      } }
    if (s->prio != oPrio && n < cap) out[n++] = (CtVmDiff){ o, "prio", s->prio, oPrio };
    if (s->prio < 7) {                               // we're running a function: compare the IP
      int addr = ssParked(s) ? s->callAddr : s->addr;
      int myIp = (addr < 0) ? -1 : (addr + hoff);
      if (myIp != oIp && n < cap) out[n++] = (CtVmDiff){ o, "ip", myIp, oIp };
    }
    if (withPos) {                                   // pixels -> subpixels for the oracle compare (rounded, lossless)
      int oPx = w[0x1800 + x] | (w[0x1801 + x] << 8);
      int oPy = w[0x1880 + x] | (w[0x1881 + x] << 8);
      int myPx = ((int)lround(sc->fx[o] * 16.0)) & 0xFFFF;
      int myPy = ((int)lround(sc->fy[o] * 16.0)) & 0xFFFF;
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

// Our projected $1180 IP for one object (header+addr; the CALL op for a waiting caller); -1 = idle.
int CtSceneObjIp(const CtScene* sc, int obj, int* prio) {
  const CtSS* s = &sc->st[obj];
  if (prio) *prio = s->prio;
  if (s->prio >= 7) return -1;
  int addr = ssParked(s) ? s->callAddr : s->addr;
  return (addr < 0) ? -1 : (addr + sc->header);
}

