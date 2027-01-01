// ct_vm_tick.c - a tick of the room: the head's fades, the window effects, the runner's queue, the movers, the
// activation, the drain.
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "field_ops.h"
#include "timing_rule.h"
#include "field_ram.h"
#include "world_ram.h"
#include "ct_vm_frame.h"
#include "ct_vm_mover.h"
#include "ct_vm_wram.h"
#include "ct_vm_objload.h"
#include "ct_vm_follow.h"
#include "ct_vm_window.h"
#include "ct_vm_priv.h"   // Mem, its accessors, struct CtScene: shared by the ct_vm*.c files
#include "hdma_table.h"     // FD/C2C1, the field's HDMA table builder (CtHdmaTableBuild)
#include "ct_vm_core_priv.h"

static void palSweepB0E6(CtScene* sc);                      // fwd (needs CtScene too)
void CtHdmaTableBuild(uint8_t* wram128) {
  if (!wram128) return;
  if (!gRomImg || CtHdmaBuildNative(wram128, gRomImg, gRomImgLen) != 0) wram128[FR_HDMA_BUILD_FLAGS] ^= 0x01;
  else gHdmaBuilt = 1;
}
// ---- Frame legs switch (disasm/notes/frame_wiring.md) ----
// C0/A810's four per-object legs (C98A / A98A / AB45 / A9CD), the A88D edges, C0/CA76's drain and C0/B271's draw pass
// are one chain, on together or not at all. On by default; `CT_FRAMELEGS=0` turns them off. The field frame does not run
// while the overworld owns $7E:0B30-1B2F (`!inWorld`).
int gLegs = -1;

// The scene-entry sweep, C0/B0E6 -> C0/B127; not the per-frame pass (A88D): its box differs on three terms and it admits
// class 8. On a pass (B16D-B18F) it makes the per-frame pass's rising edge for the object, then C0/AB45, A9CD, CAD9,
// B1B2, EA42, and the sweep ends `BRL C0/B271`. It needs the camera and the placed objects (C0/286C's 2881, after the
// load C0/56B0). objpal_allocator.md sec. 8.
static void palSweepB0E6(CtScene* sc) {
  Mem* m = sc->mem;
  int c3 = m->s[FR_CAM_LEFT] - 4; if (c3 < 0) c3 = 0;                 // B12E-B138
  int c4 = (m->s[FR_CAM_RIGHT] + 4) & 0xFF;                            // B13A-B140 (8-bit ADC, wraps)
  int c5 = (m->s[FR_CAM_TOP] & 0x80) ? 0 : m->s[FR_CAM_TOP];             // B142-B149 (BPL, no -2)
  int c6 = (m->s[FR_CAM_BOTTOM] + 5) & 0xFF;                            // B14B-B151
  for (int o = 0; o < sc->nobj; o++) {
    uint32_t X = WRAM_AT((uint32_t)o * 2);
    int cls = r8(m, X + FV_OBJ_STATE);
    if (cls & 0x80) continue;                                    // B0F6
    if (cls == 7) continue;                                      // B0FA (class 8 is admitted)
    int vis = r8(m, X + FV_OBJ_VISIBLE);
    if (vis == 0 || (vis & 0x80)) continue;                      // B12A / B12C
    // B155 `LDA $1801,X / ASL A` and B161 `LDA $1881,X / ASL A`: the tile bytes, not a position. An object the
    // script has not placed yet carries the load fill's $FF here (C0/571A).
    int tx = (r8(m, X + MR_FIELD_OBJ_X + 1) << 1) & 0xFF;       // B155-B158
    int ty = (r8(m, X + MR_FIELD_OBJ_Y + 1) << 1) & 0xFF;       // B161-B164
    int inBox = !(tx < c3 || tx >= c4 || ty < c5 || ty >= c6);   // B159-B16B -> B190, nothing
    { static int pt = -1; if (pt < 0) { const char* e = getenv("CT_PALTRACE"); pt = (e && *e) ? 1 : 0; }
      if (pt) fprintf(stderr, "[palsweep] obj%d cls=%02X vis=%02X tile=(%02X,%02X) box=[%02X,%02X)x[%02X,%02X) -> %s\n",
                      o, cls, vis, tx, ty, c3, c4, c5, c6, inBox ? "admit" : "reject"); }
    if (!inBox) continue;
    if (!legsOn()) { w8(m, X + FV_OBJ_ACTIVE, 0x80); palAlloc7170(m, o); continue; }   // B175 / B188 (the legs off)
    uint8_t* R = m->s; int idx = o * 2;
    R[FR_CURRENT_OBJECT] = (uint8_t)idx;                         // B0F1 STX $6D (D = $0100)
    w8(m, X + FV_OBJ_DRAW_PREV, 0x80); w8(m, X + FV_OBJ_DRAW_NEXT, 0x80);   // B16F / B172
    w8(m, X + FV_OBJ_ACTIVE, 0x80);                              // B175
    w8(m, X + FV_OBJ_ANIM_PHASE, 0x00); w8(m, X + FV_OBJ_ANIM_TIMER, 0x00);   // B17A / B17D
    w8(m, X + MR_FIELD_OBJ_STAGED_PASSES, 0x00);                 // B180
    w8(m, X + FV_OBJ_FRAME, 0xFF);                               // B185
    palAlloc7170(m, o);                                          // B188 JSR C0/7170
    CtObjSlotAlloc(R, idx);                                      // B18B JSR C0/6F9A
    CtObjScreenPos(R, idx);                                      // B101 JSR C0/AB45
    CtObjListLink(R, idx);                                       // B104 JSR C0/A9CD
    R[FV_ANIM_UPLOAD_CURSOR] = 0;                                // B107 STZ $79
    for (int k = 0; k < 64 && CtAnimDrainVisit(R, gRomImg, (int)gRomImgLen, idx); k++) {}   // B109-B10C (BCS ->B109)
    CtAnimUploadFlush(R, NULL);                                  // B111 JSR C0/B1B2
    CtArenaFreeRun(R, idx);                                      // B117 JSR C0/EA42
  }
  if (legsOn()) CtAnimDrawPass(m->s, NULL);                      // B124 BRL C0/B271
}
void CtScenePalSweepEntry(CtScene* sc) { if (sc) palSweepB0E6(sc); }
// C0/B262, in C0/286C after the sweep (289B JSR C0/B262): `LDA #E0 / STA $0701 / $0705 / $0709 / $070D` -- OAM entries
// 0-3 off the screen. The field's draw pass never writes them; the overworld's (C2/0DD3) and a fight's do. oam.md (THE
// LOAD HIDES ENTRIES 0-3).
void CtSceneOamHideLow(CtScene* sc) {
  if (!sc) return;
  uint8_t* r = sc->mem->s;
  r[WR_OAM_SHADOW + 1] = r[WR_OAM_SHADOW + 5] = r[WR_OAM_SHADOW + 9] = r[WR_OAM_SHADOW + 13] = 0xE0;
}
// The menu's reload runs C0/286C whole: after the camera (C0/0A50) and the OBJ slots (C0/6F79), `2875 JSR C0/7155`,
// `2878 JSR C0/E935`, `287B JSR C0/B204`, `287E JSR C0/A7E9` and `2881 JSR C0/B0E6`, whose sweep relinks every object in
// the camera's box in index order, with no party tail. field_draw_list_order.md sec. 4.
void CtSceneMenuReloadObjects(CtScene* sc) {
  if (!sc) return;
  uint8_t* r = sc->mem->s;
  memset(r + FR_OBJPAL_SLOT_OWNER, 0x80, 8);                     // C0/7155
  CtObjSceneInit(r, sc->nobj);                                   // C0/6F79 (again: the host's) / E935 / B204 / A7E9
  palSweepB0E6(sc);                                              // C0/B0E6
  CtSceneOamHideLow(sc);                                         // C0/289B JSR C0/B262
}

// (the WRAM bridge for the lockstep oracle differential (--vmdiff) and the write-mask compare: ct_vm_bridge.c)

// (the field camera and the layers' scroll: ct_vm_camera.c)

// (the frame's services around the tick: the box machine C0/1F87, the $0117 bit 5 copy service, C0/21E1's entry 0C, the exit commit: ct_vm_frame.c)

#define SND_TAIL_LINES 61   // the tick's tail after the runner, in lines (see CtScene.sndPostResumeFreeze)
// The rule's infinitely fast CPU (CT_ORACLE_NMION_HOLD / CT_ORACLE_IFAST; see CLAUDE.md, the zelda3 model; audio.c
// CtAudioRuleOn is the sink's side): a sound op's JSL costs the frames its SPC needs from where the NMI left the beam,
// and the CPU work around it is free, so the tail rule above (a real-time CPU's overrun) does not apply.
static int g_vmRuleIfast = -1;
void CtSceneSetRuleIfast(int on) { g_vmRuleIfast = on ? 1 : 0; }
static int vmRuleIfast(void) {
  return g_vmRuleIfast < 0 ? fieldRuleIfast() : g_vmRuleIfast;
}
// C0/21E1's entries that run inside the pass and return to it (0B and 0C, with frame loops of their own, are the tick's).
static void ct21E1Entry(CtScene* sc, int st39) {
  if (st39 == 1 || st39 == 2) ctIrisFrame(sc);
  else if (st39 == 4 || st39 == 5) ctColCircleFrame(sc);
  else if (st39 >= 7 && st39 <= 0x0A) ctFixedCircleFrame(sc);
  else if (st39 == 6 || st39 == 0x0E) ctLineFrame(sc);
  else ctWipeFrame(sc);
}

// One tick of the room, as its steps pass it on: the legs of the main loop this frame has (CtSceneXferFrame), whether a
// song's wait parks it, and the runner's queue.
typedef struct VmTick {
  int head, body, parked, e0cHold;   // (the head C0/0097-00A4; the body C0/00A7-00B4; a wait holds the loop; C0/264F runs)
  int sndResuming;                   // the frame a song's `JSL C7/0004` returns: the runner goes on from that visit
  uint8_t elig[64], order[64]; int nq;   // who runs this frame, in which order, how many
} VmTick;
// The song-upload freeze, decided first (the sndWait fields; song_load_freeze.md sec. 6). While the main
// loop is parked inside `JSL $C7:0004` only the NMI's work happens (the upload flush below, the fade
// counter's INIDISP, the deferred copies); no main-loop leg runs: not the camera, the $0117 drain or the
// scheduler.
static void vmTickSongFreeze(CtScene* sc, VmTick* tk) {
  sc->sndFrozenTick = 0;
  if (sc->sndPostResumeFreeze) { sc->sndPostResumeFreeze = 0; sc->sndFrozenTick = 1; }   // the tail overran: no tick this window
  else if (sc->sndWait > 0) {
    if (--sc->sndWait > 0) sc->sndFrozenTick = 1;
    else { tk->sndResuming = 1; sc->rasterLine = sc->sndEndLine;
           // (under the rule's infinitely fast CPU the tick's tail after the JSL costs no beam and never overruns
           // the NMI; the frames lost are the JSL's own, vmRuleIfast)
           sc->sndPostResumeFreeze = !vmRuleIfast() && (sc->sndEndLine + SND_TAIL_LINES >= 225);
           if (sc->sndResumeN > 0) sc->st[sc->sndResumeObj].addr = sc->sndSavedAddr; }   // the JSL returned: the visit ends, the ip commits
  } else sc->rasterLine = sc->loadFadeIn ? 228 : 12;   // the runner's start line on the early queue (measured with `--hookpc 3C43`)
  // ...and in C0/2848's ramp the runner follows C0/EC60's wait with only `INC $19` and C0/881E before it, so under the rule
  // it begins where that wait left the beam: MEASURED, route leg 00's ramp into loc 000, the song op's JSL (C0/3C43) on
  // line 228 (`--hookpc C03C43`), and the attract's ramp after the title the same.
  sc->sndPosted = 0; sc->sndFreezeFrames = 0;
}

// The head's fades, C0/0C76. 0 = the room is left.
// Op 0xE0 fade-change drain (C0/0C8A): while $0117 bit 7 is latched, DEC $0119 once per frame; at 0 or negative
// commit (CtSceneExitCommit) and raise locChange. It reads the $0117 of the frame's head (C0/0C76 runs before
// C0/881E, whose C0/9D24 stages a positional exit): CtSceneHeadLatch. field_op_e0_fadechange.md.
static int vmTickFades(CtScene* sc, const VmTick* tk) {
  const int head = tk->head, parked = tk->parked;
  uint8_t d117 = sc->head117Set ? sc->head117 : (uint8_t)ram8(sc->mem, FR_TRANSFER_REQ);
  sc->head117Set = 0;
  if (!parked && !sc->loadFadeIn && head && (d117 & 0x80)) {
    int fc = ram8(sc->mem, FR_INIDISP_SHADOW);
    if (fc != 0 && !(fc & 0x80)) {
      // 0C97 DEC $19, and sc->bright with it (it stands for $0119's low nibble, which the NMI's C0/EC4E shows
      // this frame).
      setRam8(sc->mem, FR_INIDISP_SHADOW, fc - 1);
      sc->bright = (fc - 1) & 0x0F;
    } else {
      CtSceneExitCommit(sc);
      return 0;                                            // the main loop is left (see CtSceneExitCommit)
    }
  }
  // The armed fade, C0/0C76 -> C0/1F24, once per main-loop frame, gated on $0118 bit 1: $0119's low nibble steps
  // toward $011B every $011C + 1 frames ($011D the countdown); at the target 1F55 clears the bit. Part of C0/0C76, so
  // it waits out the $0117 bit 5 service with the head. field_load_fade_in.md.
  if (head && !parked && !sc->loadFadeIn && (ram8(sc->mem, FR_ACK_FADE_FLAGS) & 0x02)) {
    sc->bright = ram8(sc->mem, FR_INIDISP_SHADOW) & 0x0F;                       // 1F24 LDA $19 / AND #0F: the byte, whoever wrote it
    int cur = sc->bright, tg = ram8(sc->mem, FV_BRIGHT_FADE_TARGET);
    if (cur == tg) setRam8(sc->mem, FR_ACK_FADE_FLAGS, ram8(sc->mem, FR_ACK_FADE_FLAGS) & ~0x02);   // 1F2A -> 1F55
    else if (ram8(sc->mem, FV_BRIGHT_FADE_COUNTDOWN)) setRam8(sc->mem, FV_BRIGHT_FADE_COUNTDOWN, ram8(sc->mem, FV_BRIGHT_FADE_COUNTDOWN) - 1);   // 1F30/1F42 -> DEC
    else {
      setRam8(sc->mem, FV_BRIGHT_FADE_COUNTDOWN, ram8(sc->mem, FV_BRIGHT_FADE_RATE));   // 1F35/1F47
      if (cur < tg) sc->bright++;                                              // 1F3D INC $19
      else if (--sc->bright == 0) setRam8(sc->mem, FR_ACK_FADE_FLAGS, ram8(sc->mem, FR_ACK_FADE_FLAGS) & ~0x02);   // 1F4D-1F57
      setRam8(sc->mem, FR_INIDISP_SHADOW, (uint8_t)sc->bright);                // (the byte they step)
    }
  }
  // C0/0C81 `LDA $18 / BIT #08 / BEQ / JSR C0/1F5A`: the colour-math fade op 0xF1's transition arm requests (3D3D).
  // COLDATA's shadow $0121 steps toward $0122 every $0123 + 1 frames ($0124 the countdown); on reaching it 1F82
  // clears bit 3, the bit op 0xF3 waits on. field_quad_window.md.
  if (head && !parked && !sc->loadFadeIn && (ram8(sc->mem, FR_ACK_FADE_FLAGS) & 0x08)) {
    uint8_t c21 = ram8(sc->mem, FR_COLDATA_SHADOW), c22 = ram8(sc->mem, FV_COLDATA_TARGET);
    if (c21 == c22) setRam8(sc->mem, FR_ACK_FADE_FLAGS, ram8(sc->mem, FR_ACK_FADE_FLAGS) & ~0x08);   // 1F5E -> 1F82
    else if (ram8(sc->mem, FV_COLDATA_FADE_COUNTDOWN)) setRam8(sc->mem, FV_COLDATA_FADE_COUNTDOWN, ram8(sc->mem, FV_COLDATA_FADE_COUNTDOWN) - 1);   // 1F62/1F72 -> DEC $24
    else {
      setRam8(sc->mem, FV_COLDATA_FADE_COUNTDOWN, ram8(sc->mem, FV_COLDATA_FADE_RATE));   // 1F69/1F79
      setRam8(sc->mem, FR_COLDATA_SHADOW, (uint8_t)(c21 < c22 ? c21 + 1 : c21 - 1));   // 1F6F INC $21 / 1F7F DEC $21
    }
  }
  return 1;
}

// The window effects. 0 = the frame ends inside one.
// C0/00B1 JSR C0/21E1, before the pass, on $0139 (table C0/21EE): 1 / 2 the iris (C0/220E / 2269), 3 the wipe
// (C0/22D8), 4 / 5 the colour circle (C0/232A / 238A), 6 / 0E the quad window (C0/2409 / 23E2), 7-0A the fixed
// circles (C0/2514 / 2589), 0B = C0/260E -> $C3 entry 5, 0C = C0/264F (106 frames), 0D the bare RTS C0/2329.
// field_iris_window.md.
static int vmTickWindowFx(CtScene* sc, const VmTick* tk) {
  const int body = tk->body, parked = tk->parked;
  if (tk->e0cHold) {
    if (!ctEntry0CFrame(sc)) { sc->sndFrozenTick = 1; return 0; }             // still inside C0/264F: nothing else runs
    CtVmCaption274D(sc->mem->s, gRomImg, (int)gRomImgLen);                   // its RTS: C0/00B4 JSR C0/274D, then C0/00BF
  }
  if (!parked && !sc->loadFadeIn && body) {
    int st39 = ram8(sc->mem, FR_WINDOW_FX_STATE);
    if (st39 == 0x0C) { ctEntry0CBegin(sc); sc->sndFrozenTick = 1; return 0; }   // C0/264F: the frame ends in its first wait
    if (st39 == 0x0B && !sc->seqHas) {
      // 260E-2625: BG1's tilemap rebuilt at the camera into $7E:C800 (C0/75E9), re-origined (C0/74D4) and, `$46 = 1`,
      // uploaded by the NMI to BG1's word $1D7C (C0/EADC); the vortex's setup reads that buffer.
      // sequence_table.md sec. 17.
      ctXferBuild(sc->mem->s, 0);                                            // 2617 JSR C0/75E9
      ctXferReorigin(sc, 0);                                                 // 261B JSR C0/74D4
      ctXferUpload(sc->mem->s, FR_TILEMAP_VRAM_ADDR);                                      // (2625 C0/EC60: the NMI's $46 = 1 arm)
      setRam8(sc->mem, FR_NMI_TILEMAP_JOB, 0x01);                            // 2621 LDA #01 / STA $46 (D = $0100)
      // (263D `LDA #80 / STA $00010F` comes after the waits: the host writes it on the last one, the host e5FieldWaits)
      sc->seqReq = 0x85; sc->seqHas = 1;                                     // 2649 LDA #85 / JML C3:0000
    }
    ct21E1Entry(sc, st39);
    // C0/00B4 JSR C0/274D: the caption requests in $0154 bits 2/3/4 and, with none of them, bit 5's C0/2758: a chest's box
    // closed (`$29 = 0D`) when its tile $015D/$015E (the host's probe, C0/1E52) leaves the camera (room_caption.c CtVmCaption274D).
    CtVmCaption274D(sc->mem->s, gRomImg, (int)gRomImgLen);
  }
  return 1;
}

// Frame routine C0/00BF: queue build (C0/59D9), then run (C0/5A46). Pass 1: every live object's cadence ($1001)
// counts down, idle ones too; on expiry it reloads from $1000 and the object is enqueued. The queue is fixed here.
// frame_wiring.md.
static void vmTickQueue(CtScene* sc, VmTick* tk) {
  const int sndResuming = tk->sndResuming; uint8_t *elig = tk->elig, *order = tk->order;
  if (sndResuming) memcpy(elig, sc->sndElig, sizeof tk->elig); else   // the resume frame runs the queue the JSL interrupted
  for (int n = 0; n < sc->nobj && n < 64; n++) {
    elig[n] = 0;
    // C0/59EC `LDA $00,X / BMI ->59F8`: the pause bit is the only test before the countdown. A killed object (op
    // 0x0A, $1100 = 80) is the C0/5A06 skip below, after the DEC, so its count still drains to 0. The battle's
    // dead mark is this pause bit (C0/07F6).
    if (sc->actors[n].cadPause) continue;         // $1000 bit 7 (op 0x0B): cadence frozen until 0x0C
    CtSS* s = &sc->st[n];
    // C0/59F0-59F6: read the countdown $1001,X; run if it is already zero (an expired object that could not be
    // enqueued retries every frame), else decrement and run if that reached zero. So an object re-armed
    // mid-visit by op 0x87 lands on the new period.
    uint8_t cd = (uint8_t)ram8(sc->mem, FV_OBJ_SCHED_COUNTDOWN + (uint32_t)n * 2);
    if (cd != 0) {
      ctSetDc(sc, n, cd - 1);                      // C0/59F4 DEC $1001,X
      if (s->dc != 0) continue;                    // C0/59F6 BEQ -> the enqueue arms
    }
    // C0/5A06 `LDA $1100,X / BMI ->59F8`: a move mode with bit 7 (removed, or a PC not in the party) is skipped after
    // the DEC. frame_wiring.md.
    if (vmMode(sc, n) & 0x80) continue;
    ctSetDc(sc, n, sc->actors[n].moveAnim > 0 ? sc->actors[n].moveAnim : 1);  /* 5A1F/5A2B/5A40 reload from $1000; 0 -> 1 (C0/42D7) */
    elig[n] = 1;     // enqueued on cadence expiry whatever its prio/addr: an idle object activated
                     // by an earlier object in pass 2 runs its new function this frame.
  }
  // Pass 2 (runner): the queue from its head (C0/5A66 `LDA $74`, links `$1080,X`). C0/5A01 prepends the object whose
  // move mode is 0, the lead PC (5A3B / 5A3D); every other is appended at the tail $0175 (5A11-5A1B). So the lead
  // runs first and the rest in ascending order. frame_wiring.md.
  int nq = 0;
  if (sndResuming) { memcpy(order, sc->sndOrder, sizeof tk->order); nq = sc->sndNq; }
  else {
    int heads = 0;
    for (int n = 0; n < sc->nobj && n < 64; n++) if (elig[n] && vmMode(sc, n) == 0) heads++;
    int h = heads, t = heads;
    for (int n = 0; n < sc->nobj && n < 64; n++) {
      if (!elig[n]) continue;
      if (vmMode(sc, n) == 0) order[--h] = (uint8_t)n;             // 5A31-5A3D: prepend (a later one lands in front)
      else order[t++] = (uint8_t)n;                              // 5A11-5A1B: append
    }
    nq = t;
  }
  tk->nq = nq;
}

// CT_VMTRACE=<object>: the scheduler's view of one object, a line a frame.
static void vmTickTrace(const CtScene* sc, const uint8_t* elig) {
  { static int trObj = -2; if (trObj == -2) { const char* e = getenv("CT_VMTRACE"); trObj = e ? atoi(e) : -1; }
    if (trObj >= 0 && trObj < sc->nobj) {              // DEBUG (CT_VMTRACE=obj): per-frame scheduler view of one object
      const CtSS* ts = &sc->st[trObj];
      fprintf(stderr, "[vmtrace t%d obj%d loc=%d] addr=%04X prio=%d dc=%d elig=%d dead=%d cadP=%d mode=%02X op=%02X l9=%02X%02X l10=%02X%02X\n",
              gVmTick, trObj, sc->mem->s[MR_FIELD_LOCATION] | (sc->mem->s[MR_FIELD_LOCATION + 1] << 8),
              ts->addr & 0xFFFF, ts->prio, ts->dc, elig[trObj], sc->actors[trObj].dead,
              sc->actors[trObj].cadPause, vmMode(sc, trObj),
              (ts->addr >= 0 && ts->addr < sc->blen) ? sc->body[ts->addr] : 0xEE,
              sc->mem->l[0x13], sc->mem->l[0x12], sc->mem->l[0x15], sc->mem->l[0x14]); } }
}

// The runner, C0/5A46: each queued object's visit. 0 = the tick ends inside it (a reboot, a song's wait).
static int vmTickRun(CtScene* sc, VmTick* tk) {
  const int sndResuming = tk->sndResuming, nq = tk->nq; const uint8_t *elig = tk->elig, *order = tk->order;
  if (!sndResuming) g_leadTk = -1;                      // no B0 visit of the lead yet in this pass (a resumed one had it)
  if (!sndResuming) { g_daRingPend = 0; g_daObj = -1; g_daSaveIdx = -1; }
  if (!sndResuming) { memset(g_ranB0, 0, sizeof g_ranB0); memset(g_landedB0, 0, sizeof g_landedB0); }   // a resumed
  if (!sndResuming) { g_folPushed = 0; memset(g_folInl, 0, sizeof g_folInl); }
                                                                // pass keeps what its first half dispatched
  for (int qi = sndResuming ? sc->sndResumeN : 0; qi < nq; qi++) {   // no cut: C0/5A5D on the fixed virtual beam
    int n = order[qi];
    CtSS* s = &sc->st[n];
    // Idle (never activated): nothing to run. A killed one still runs: C0/5A66-5A8B pops the queue head with no
    // look at $1100, so an object killed earlier this frame keeps the visit it was queued for.
    if (s->addr < 0) continue;
    // The per-visit op budget, C0/5A93: $67 = $0168 (C0/0BCA `LDA #05 / STA $68`, its only writer), one spent per
    // dispatch that returns carry set (5AB6 `DEC $67`), control-flow ops included. field_tick.md.
    for (int k = 0; k < 5; k++)
      if (step(sc, n)) break;
    if (n < 64) g_landedB0[n] = !g_ranB0[n] && s->addr >= 0 && s->addr < sc->blen && sc->body[s->addr] == FOP_PC_CONTROLLER;
    ctFolInline(sc, n);                                 // the PCs' op B0 (C0/3002): the push / A26B / A2CE in this visit
    // C0/5ABC-5ABF `REP #20 / TXA / LDX $6D / STA $1180,X`: the runner writes the object's script pointer back
    // to WRAM at the end of every visit (C0/59AB is the same store on the autorun path), so a saved state carries
    // it. $1180,X is little-endian. A waiting call (op 0x04/0x07) is parked on its own op (61A4 `TYX / CLC`).
    if (s->addr >= 0) { uint32_t ipw = (uint32_t)(s->addr + CTW_IPOFF(sc));   // (an object its op 00 idled keeps
      setRam8(sc->mem, FV_OBJ_IP + (uint32_t)n * 2, ipw & 0xFF);               //   that 00 there: vmSchedOp)
      setRam8(sc->mem, FV_OBJ_IP + 1 + (uint32_t)n * 2, (ipw >> 8) & 0xFF); }
    if (sc->rebootReq) return 0;                          // op 0xDF/0xE1 never returned to the runner (C0/3B71)
    if (gAheadStop) return 0;                             // (the look-ahead's copy met a sound JSL: CtSceneHdmaAheadFrame)
    if (sc->sndPosted) {                                // this visit's JSL $C7:0004 was priced
      sc->sndPosted = 0;
      if (sc->sndFreezeFrames > 0) {                    // frames lost: suspend here, resume on the return frame
        sc->sndWait = sc->sndFreezeFrames; sc->sndResumeN = qi + 1; sc->sndResumeObj = n;
        sc->sndEndLine = sc->rasterLine; memcpy(sc->sndElig, elig, sizeof tk->elig);
        memcpy(sc->sndOrder, order, sizeof tk->order); sc->sndNq = nq;
        sc->sndSavedAddr = s->addr; s->addr = sc->sndOpAddr;   // the ip commits when the visit ends, on the return frame
        { uint32_t ipw = (uint32_t)(s->addr + CTW_IPOFF(sc));  // ...so the $1180,X mirror commits it too
          setRam8(sc->mem, FV_OBJ_IP + (uint32_t)n * 2, ipw & 0xFF);
          setRam8(sc->mem, FV_OBJ_IP + 1 + (uint32_t)n * 2, (ipw >> 8) & 0xFF); }
        sc->sndFrozenTick = 1; return 0;
      }
      if (!vmRuleIfast() && sc->rasterLine + SND_TAIL_LINES >= 225) sc->sndPostResumeFreeze = 1;   // same frame, but the tail will overrun the NMI
    }
  }
  return 1;
}

// C0/A810's object loop is unconditional (A819); mode 7 goes to A86B `JSR C0/A947`, the only writer of a mode-7
// object's activation latch $0F00,X: A88D's camera-window test without the clamps. From obj1: obj0's slot is
// aliased with the draw list (C0/A9C1). field_trigger_latch_a947.md.
static void vmTickTriggers(CtScene* sc) {
  for (int n = 1; n < sc->nobj; n++) {
    if (vmMode(sc, n) != 7 || !sc->actors[n].hasPos) continue;
    int c3 = (sc->mem->s[FR_CAM_LEFT] - 4) & 0xFF, c4 = (sc->mem->s[FR_CAM_RIGHT] + 4) & 0xFF;
    int c5 = sc->mem->s[FR_CAM_TOP] & 0xFF,       c6 = (sc->mem->s[FR_CAM_BOTTOM] + 5) & 0xFF;
    int tx = (vmTileByte(vmPosX(sc, n)) * 2) & 0xFF;     // A966 LDA $1801,X / ASL A: the tile, doubled
    int ty = (vmTileByte(vmPosY(sc, n)) * 2) & 0xFF;     // A972 LDA $1881,X / ASL A
    // A947's four compares are signed (A96A-A97C, BMI/BPL on the 8-bit difference) and unclamped, unlike A88D's
    // unsigned BCC/BCS over saturated edges (A8A3-A8E3); `$1D0A - 4` wrapping to 0xFC still works.
    // field_trigger_latch_a947.md.
    #define CT_S8(v) ((int)(int8_t)(uint8_t)(v))
    int in = CT_S8(tx - c3) >= 0 && CT_S8(tx - c4) < 0 && CT_S8(ty - c5) >= 0 && CT_S8(ty - c6) < 0;
    #undef CT_S8
    setRam8(sc->mem, FV_OBJ_ACTIVE + (uint32_t)n * 2, in ? 0x80 : 0x00);
  }
}

// The movers' step: every object whose ticket stands moves by its velocity.
static void vmTickMove(CtScene* sc) {
  for (int n = 0; n < sc->nobj; n++) {               // run_tasks: integrate movement (ROM C0/AA07)
    const uint8_t* ob = sc->mem->s + n * 2;
    int tk = ob[FV_OBJ_STEP_TICKET];                 // AA11 / AB06 LDA $1A01,X / BEQ
    // (a PC whose op 0xB0 armed the ticket this pass takes his step in C: the countdown below)
    int go = tk && !(n < 64 && g_ranB0[n] && ob[FV_OBJ_STATE] < 3) && (sc->actors[n].hasPos || (n < 64 && gUnplMover[n]));
    CtVmMoveTrace(sc, n, 0xFF, 0, go ? "INTEG" : "skip");
    if (go) {
      double nfx = vmPosX(sc, n) + (int8_t)ob[FV_OBJ_VEL_X] / 16.0, nfy = vmPosY(sc, n) + (int8_t)ob[FV_OBJ_VEL_Y] / 16.0;
      // The tile the step would move into, as the BYTE the ROM's clamp carries into (vmTileByte): AA7E-AAC3 add the
      // velocity to the position's low byte and a carry or borrow holds the axis. field_tick.md.
      int ntx = vmTileByte(nfx), nty = vmTileByte(nfy);
      // Per-frame dispatch C0/A819 on the move mode $1100,X: < 3 -> C0/AAFD (plain add, never reads $7F0B00); 3..6 ->
      // C0/AA07 (the $7F0B00 clamp/free lifecycle); 8 (A822) skipped; 7 (A826) -> C0/A947 only. No per-frame map test:
      // that is C0/ACFD's, once per op-move visit. frame_wiring.md.
      int st = vmMode(sc, n);
      if (st == 8) continue;                           // A822
      if (st == 7) continue;                           // A826 -> A86B: handled by the pass above,
                                                       //   which runs whether or not there is a ticket
      { uint32_t X2 = (uint32_t)n * 2;
        if (ram8(sc->mem, FV_OBJ_ARC_ARMED + X2)) {
          // C0/AAC7: both integrators open with `LDA $1B80,X / BEQ` (AA09 in AA07, AAFF in AAFD) and take this arm when
          // it is set (op 0x7A's jump). The ticket counts down, X += the 16-bit $1900, the 8-bit $1980 takes $1B81 with
          // its carry into $1981 (the gravity), and Y += the 16-bit $1980. Done on the bytes.
          int wx = ram16(sc->mem, MR_FIELD_OBJ_X + X2), wy = ram16(sc->mem, MR_FIELD_OBJ_Y + X2);
          vmTicketSet(sc->mem, n, tk - 1);                                             // AACD DEC A / STA $1A01,X
          wx = (wx + ram16(sc->mem, FV_OBJ_VEL_X + X2)) & 0xFFFF;                      // AAD1-AADA (16-bit)
          int yf = ram8(sc->mem, FV_OBJ_VEL_Y + X2) + ram8(sc->mem, FV_OBJ_ARC_GRAVITY + X2);   // AADF-AAE3
          if (yf > 0xFF) setRam8(sc->mem, FV_OBJ_VEL_Y + 1 + X2, ram8(sc->mem, FV_OBJ_VEL_Y + 1 + X2) + 1);   // AAE6 BCC / AAE8 INC $1981,X
          setRam8(sc->mem, FV_OBJ_VEL_Y + X2, yf & 0xFF);                              // AAEB
          wy = (wy + ram16(sc->mem, FV_OBJ_VEL_Y + X2)) & 0xFFFF;                      // AAEE-AAF7 (16-bit)
          setRam16(sc->mem, MR_FIELD_OBJ_X + X2, wx); setRam16(sc->mem, MR_FIELD_OBJ_Y + X2, wy);
          continue;
        } }
      if (st < 3) {                                    // C0/AAFD smooth add: advance both axes unconditionally
        vmPosSetX(sc, n, nfx); vmPosSetY(sc, n, nfy);
        vmTicketSet(sc->mem, n, tk - 1);               // AB0C DEC A / AB0D STA $1A01,X
        continue;
      }
      // C0/AA07 lifecycle (AA1B-AA27, as move.c): the latch $7F0B00,X.
      int b = (int8_t)ob[FV_OBJ_STEP_FREE], clamp;
      if (b == 0) clamp = 1;                           // AA1F: == 0 -> per-axis tile-edge clamp this frame
      else { if (b > 0) setRam8(sc->mem, FV_OBJ_STEP_FREE + (uint32_t)n * 2, 0); clamp = 0; }   // AA23: > 0 -> clear to 0, free; < 0 -> leave, free
      if (clamp) {                                     // the clamp is per axis (aa07Axis X then Y):
        int xc = (ntx != vmTileByte(vmPosX(sc, n)));       // a crossing axis is held and kills the ticket
        int yc = (nty != vmTileByte(vmPosY(sc, n)));       // ($1A01 := 0); the non-crossing axis still advances
        if (xc || yc) {                                // this same frame
          if (!xc) vmPosSetX(sc, n, nfx);                     // X did not cross -> advance X
          if (!yc) vmPosSetY(sc, n, nfy);                     // Y did not cross -> advance Y
          vmTicketSet(sc->mem, n, 0);                  // either crossing zeroes the ticket (1-tile pause):
          continue;                                    //   AA90 / AAA0 / AAB5 / AAC3 STZ $1A01,X
        }
      }
      vmPosSetX(sc, n, nfx); vmPosSetY(sc, n, nfy);                // free (mode >= 3, b != 0) or no crossing: advance both
      vmTicketSet(sc->mem, n, tk - 1);                 // AA17 DEC A / AA18 STA $1A01,X
    }
  }
}

// ---- $0F00 activation pass (C0/A810 + C0/A88D) ----
// $0F00,X is the per-frame camera-window activation latch (the scans C0/1CFC and C0/9923 skip a 0), a pure function
// of $1100,X, $1A81,X and the saturated window $C3-$C6 around the camera. field_trigger_latch_a947.md.
static void vmTickActivate(CtScene* sc) {
  {
    Mem* m = sc->mem;
    int c3 = m->s[FR_CAM_LEFT] - 4; if (c3 < 0) c3 = 0;              // A89F + A8A3 clamp
    int c4 = m->s[FR_CAM_RIGHT] + 4; if (c4 > 0xFF) c4 = 0xFF;        // A8AB + A8AF clamp
    int c5 = m->s[FR_CAM_TOP] - 2; if (c5 < 0) c5 = 0;              // A8B7 + A8BB clamp
    int c6 = m->s[FR_CAM_BOTTOM] + 5; if (c6 > 0xFF) c6 = 0xFF;        // A8C3 + A8C7 clamp
    for (int o = 0; o < sc->nobj; o++) {
      uint32_t X = WRAM_AT((uint32_t)o * 2);
      int cls = r8(m, X + FV_OBJ_STATE);
      if (cls == 7 || cls == 8) continue;                       // A824/A828: this pass never writes them
      int vis = r8(m, X + FV_OBJ_VISIBLE);
      int live = !(cls & 0x80) && vis != 0 && !(vis & 0x80);
      // A89B-A8C9 store the four window edges into the direct page ($C3-$C6, D = $0100), 8-bit each, for every
      // object that clears the two gates (A88F and A894 branch to A910 before the stores). C0/B788's emit
      // overwrites $C3/$C5 as words, so the frame ends on the last emit's values; with the legs off no emit
      // runs, so these are written only with the legs on.
      if (live && legsOn()) {                                   // == cleared both gates (see `live` above)
        setRam8(m, TMP_ACTIVE_LEFT, (uint8_t)c3); setRam8(m, TMP_ACTIVE_RIGHT, (uint8_t)c4);   // A8A5 / A8B1
        setRam8(m, TMP_ACTIVE_TOP, (uint8_t)c5); setRam8(m, TMP_ACTIVE_BOTTOM, (uint8_t)c6);   // A8BD / A8C9
      }
      if (live) {
        int tx = (r8(m, X + MR_FIELD_OBJ_X + 1) << 1) & 0xFF;   // A8D0: LDA $1801,X / ASL A (8-bit): the tile
        int ty = (r8(m, X + MR_FIELD_OBJ_Y + 1) << 1) & 0xFF;   // A8DC: LDA $1881,X / ASL A    byte
        live = (tx >= c3 && tx < c4 && ty >= c5 && ty < c6);    // A8D1-A8E3: BCC/BCS out
      }
      // Palette edges. C0/A88D has two exits, chosen by reading this latch before overwriting it: A8E5
      // `LDA $0F00,X / BMI ->A90E` skips assign when already active, so assign is the rising edge (A905, the
      // only caller of C0/7170 here); A910 `LDA $0F00,X / BPL ->A934` skips release when already inactive, so
      // release is the falling edge at A91B.
      int prev = r8(m, X + FV_OBJ_ACTIVE);
      uint8_t* R = m->s;                                        // the flat 128 KB image the legs index
      uint32_t idx = (uint32_t)o * 2;                           // every per-object table is obj*2 strided
      if (!legsOn()) {                                          // legs off: the latch + palette edges only
        w8(m, X + FV_OBJ_ACTIVE, live ? 0x80 : 0x00);           // A8F2 / A916 (STZ $0F00,X)
        if (live && !(prev & 0x80))      palAlloc7170(m, o);    // A8E5 rising  -> A905
        else if (!live && (prev & 0x80)) palRelease734C(m, o);  // A910 falling -> A91B
        continue;
      }
      if (live) {
        // A8E5 `LDA $0F00,X / BMI ->A90E`: the previous latch is the edge detector, so this block is the
        // rising edge's one-shot and A90E's `SEC / RTS` is the "already active" arm.
        if (!(prev & 0x80)) {
          w8(m, X + FV_OBJ_DRAW_PREV, 0x80);                    // A8EC  prev-link := none
          w8(m, X + FV_OBJ_DRAW_NEXT, 0x80);                    // A8EF  next-link := none
          w8(m, X + FV_OBJ_ACTIVE, 0x80);                       // A8F2  the latch itself
          w8(m, X + FV_OBJ_ANIM_PHASE, 0x00);                   // A8F7  anim phase
          w8(m, X + FV_OBJ_ANIM_TIMER, 0x00);                   // A8FA  anim timer
          w8(m, X + MR_FIELD_OBJ_STAGED_PASSES, 0x00);          // A8FD  the staging counter C0/B701 reads
          w8(m, X + FV_OBJ_FRAME, 0xFF);                        // A902  the "no frame yet" sentinel C0/CAD9 gates on
          palAlloc7170(m, o);                                   // A905  JSR C0/7170  the OBJ palette allocator
          CtObjSlotAlloc(R, (int)idx);                          // A908  JSR C0/6F9A  the OBJ slot allocator
          CtObjListLink(R, (int)idx);                           // A90B  JSR C0/A9CD  link into the draw list
        }
        // Back in A810, a set carry runs the four legs (A832-A83B, and A878-A881 on the state < 3 arm). The
        // unlink/relink bracket AB45 because the bucket is keyed on the screen Y: the object leaves the bucket
        // of its old $0A80 before AB45 overwrites it, and re-enters on the new one.
        CtAnimTimerTick(R, gRomImg, (int)gRomImgLen, (int)idx);  // A832  JSR C0/C98A
        CtObjListUnlink(R, (int)idx);                            // A835  JSR C0/A98A
        CtObjScreenPos(R, (int)idx);                             // A838  JSR C0/AB45
        CtObjListLink(R, (int)idx);                              // A83B  JSR C0/A9CD
      } else {
        // A910 `LDA $0F00,X / BPL ->A934`: the falling edge. It tears down the arena run, the palette, the OBJ
        // slot and the draw-list link, and (A934, on both arms) forces $7F0B01,X back to 2.
        if (prev & 0x80) {
          w8(m, X + FV_OBJ_ACTIVE, 0x00);                       // A915  STZ $0F00,X
          CtArenaFreeRun(R, (int)idx);                           // A918  JSR C0/EA42 (the whole consecutive run)
          palRelease734C(m, o);                                  // A91B  JSR C0/734C
          CtObjSlotFree(R, (int)idx);                            // A91E  JSR C0/7056
          CtObjListUnlink(R, (int)idx);                          // A921  JSR C0/A98A
          // A924-A932: `LDA $7F0A00,X / BEQ ->A934 / LDA $30 / BNE ->A934 / LDA #0D / STA $29` (DP = $0100).
          if (ram8(m, FV_OBJ_TEXTBOX_LATCH + idx) != 0 && ram8(m, FR_TEXTBOX_POS_REQ) == 0) setRam8(m, MR_FIELD_TEXTBOX_STATE, 0x0D);
        }
        // A934 `LDA $7F0B01,X / BEQ ->A940 / LDA #02 / STA $7F0B01,X`: an off-camera object's blocking-anim busy byte
        // (op 0xAB/0xB7) is forced back to 2. On the flat image: r8/w8 stop at $7F:03FF. frame_wiring.md.
        if (R[FV_OBJ_ANIM_OP_STATE + idx] != 0) R[FV_OBJ_ANIM_OP_STATE + idx] = 0x02;
      }
    }
  }
}

// ---- C0/00D6 `JSR C0/CA76`: the drain, once per frame ----
// Its deadline is the virtual beam (CA88/CA8C against $6B, two visits a pass; obj_anim.c CtAnimDrainPass,
// src/core/room/ct_vbeam.h; anim_drain_cad9.md sec. 16). CT_DRAINQTRACE=1 (+ CT_DRAINQTRACE_ADDR=<hex>:<hexlen>,...) traces it.
static void vmTickDrain(Mem* m) {
  static int qt = -1; if (qt < 0) qt = getenv("CT_DRAINQTRACE") ? 1 : 0;
  char qb[192]; int qn = 0;
  if (qt) { int x = m->s[FV_ANIM_QUEUE_HEAD], n = 0; qn = snprintf(qb, sizeof qb, "drainq loc %03X q[", m->s[MR_FIELD_LOCATION] | (m->s[MR_FIELD_LOCATION + 1] << 8));
            while (!(x & 0x80) && n++ < 64 && qn < 150) { qn += snprintf(qb + qn, sizeof qb - qn, " %d", x / 2); x = m->s[FV_OBJ_ANIM_QUEUE_NEXT + x]; } }
  int dv = CtAnimDrainPass(m->s, gRomImg, (int)gRomImgLen, -1);   // C0/CA76 on the virtual beam
  if (qt) { int x = m->s[FV_ANIM_QUEUE_HEAD], n = 0; const char* al = getenv("CT_DRAINQTRACE_ADDR");
            fprintf(stderr, "%s ] visits %d -> [", qb, dv);
            while (!(x & 0x80) && n++ < 64) { fprintf(stderr, " %d", x / 2); x = m->s[FV_OBJ_ANIM_QUEUE_NEXT + x]; }
            fprintf(stderr, " ]");
            while (al && *al) { char* e; long ad = strtol(al, &e, 16), ln = 1; if (*e == ':') ln = strtol(e + 1, &e, 16);
                                fprintf(stderr, " %04lX=", ad);
                                for (long i = 0; i < ln && ad + i < 0x20000; i++) fprintf(stderr, "%02X", m->s[ad + i]);
                                al = (*e == ',') ? e + 1 : NULL; }
            fprintf(stderr, "\n"); }
}
// The pass that ends the Start pause (C0/190F) ran its C0/0097 when the pause began: the next tick latches no press.
static int gPadLatchDone;
void CtSceneSkipPadLatch(CtScene* sc) { (void)sc; gPadLatchDone = 1; }
void CtSceneTick(CtScene* sc) {
  // An op 0xDF/0xE1 has run: the ROM is spinning inside C0/3B71 until the vblank and then reboots, so no leg of
  // the main loop happens again in this scene (only the NMI, which is the host's).
  if (sc->rebootReq) return;
  if (sc->exitCommitted) { gVmTick++; return; }         // C0/0CC0 left the main loop (CtSceneExitCommit); the frame still counts
  // The $0117 bit 5 service decides which legs of the main loop this frame has (CtSceneXferFrame, the helpers above):
  // `head` = C0/0097-00A4 (the $51 latch, 18D9, 0C76's fades and dispatch), `body` = C0/00A7-00B4 (881E, 1AAC, the box
  // machine 1F87, the wipe 21E1, 274D); the event pass C0/00BF runs in every kind but STYLE.
  int xk = CtSceneXferFrame(sc);
  int nmiTilemap = CtFieldNmiTilemapArm((uint8_t)ram8(sc->mem, FR_NMI_TILEMAP_JOB));   // C0/EAD1 on the $46 the last frame left
  if (sc->xferNmi46) { sc->xferNmi46 = 0; setRam8(sc->mem, FR_NMI_TILEMAP_JOB, 0); }   // C0/EAE4.. STZ $46: the NMI took the upload
  CtVmCaptionNmi(sc->mem->s);                            // C0/EB46-EB77: the caption plane's uploads, one arm an NMI
  if (xk == CT_XF_ENTER) {                               // 1779 LDA #20 / TRB $17 / 177D LDA #01 / STA $38
    setRam8(sc->mem, FR_TRANSFER_REQ, (uint8_t)(ram8(sc->mem, FR_TRANSFER_REQ) & ~0x20));
    setRam8(sc->mem, FV_CAMERA_ALIGN_BUSY, 1);           //   (1781's 885A is this frame's camera tick)
    sc->xfer = 1;
  } else if (xk == CT_XF_ALIGN) sc->xfer = 1;
  VmTick tk; memset(&tk, 0, sizeof tk);
  int head = (xk == CT_XF_NORMAL || xk == CT_XF_ENTER), body = (xk == CT_XF_NORMAL || xk == CT_XF_RESUME);
  g_vmBodyLeg = body;                                    // op B0's lead arm: did 881E run this frame (above)
  // C0/0097, the first instructions of the field frame: `LDA $00F0 / TSB $51 / LDA $00F6 / TSB $50` ($0151, the raw new
  // presses ops 0x3F-0x44 consume, and $0150, the decoded ones, ops 0x3B / 0x3C); only on a main-loop frame. The park: while a script's `JSL $C7:0004` waits inside the runner, or the loop is
  // inside C0/264F, the head (C0/0097, 0C76, 881E, 1F87, 21E1, 274D) does not run again. song_load_freeze.md sec. 9.
  const int e0cHold = gE0CWait != 0;
  const int parked = sc->sndPostResumeFreeze || sc->sndWait > 0 || e0cHold;   // (THE PARK HAS NO HEAD) this tick is lost, or the return's
  tk.head = head; tk.body = body; tk.parked = parked; tk.e0cHold = e0cHold;
  const int latched = gPadLatchDone; gPadLatchDone = 0;
  if (!sc->loadFadeIn && head && !parked && !latched) {
    setRam8(sc->mem, FV_PAD_RAW_EDGE_LATCH, (uint8_t)(ram8(sc->mem, FV_PAD_RAW_EDGE_LATCH) | ram8(sc->mem, MR_PAD_NEW)));   // 009A TSB $51
    setRam8(sc->mem, FV_PAD_DECODED_EDGE_LATCH, (uint8_t)(ram8(sc->mem, FV_PAD_DECODED_EDGE_LATCH) | ram8(sc->mem, FR_PAD_DECODED_NEW)));   // 009F TSB $50
  }
  // The message box machine C0/1F87, in the ROM's frame slot (C0/00AD, after the A handler and before the VM).
  // It lives here because the event ops read its bytes and --vmdiff runs the VM without a field layer. It is a
  // main-loop leg, so the load's fade-in ramp does not run it.
  if (!sc->loadFadeIn && body && !parked) tbMachineTick(sc);

  gVmTick++;
  gIrqBeforeFlip = 0;                            // (this tick's alone, statics: CtScene's layout is the .state's)
  gFfFadeBegan = 0;                              // (op 0xFF's own fade begun by this tick's pass: see the runner's end)
  vmTickSongFreeze(sc, &tk);
  // C0/EB8C, the NMI's upload flush (C0/B1B2 clears $09A0, the gate C0/CA76's prologue tests), at the top of the
  // frame; `vram = NULL` clears the gate without copying. Not after an NMI a style tilemap took (`BRL EC15`).
  // frame_wiring.md.
  if (legsOn() && !nmiTilemap) CtAnimUploadFlush(sc->mem->s, NULL);
  if (xk == CT_XF_STYLE) { ctXferStyleFrame(sc); return; }   // C0/179A's branch: C0/00DE and the NMI, nothing else
  // ...and once per ITERATION: on the frame the JSL returns the iteration goes on from the visit (C0/00C4), with no
  // head: the camera leg C0/00A7 JSR C0/881E and the layers' drift do not step again. song_load_freeze.md.
  if (!sc->sndFrozenTick && !tk.sndResuming && !e0cHold) CtSceneCameraTick(sc);   // (THE RESUMED ITERATION HAS NO HEAD)
  if (!vmTickFades(sc, &tk)) return;                    // the main loop is left (see CtSceneExitCommit)
  if (!vmTickWindowFx(sc, &tk)) return;
  if (sc->sndFrozenTick) return;                        // the song-upload freeze: no queue-build, no runner, no legs
  vmTickQueue(sc, &tk);
  vmTickTrace(sc, tk.elig);
  if (!vmTickRun(sc, &tk)) return;
  // The look-ahead's copy ends with the runner (CtSceneHdmaAheadFrame): what follows -- FD/C2C1, FD/FFF7, C0/A810, the drain,
  // the draw -- writes none of the shared indirect bytes.
  if (gAheadSpec) return;
  // A visit that began op 0xFF's own fade (C0/3FBB, `< $90`) never returns: its loop `3FC1 DEC $19 / JSR C0/881E /
  // JSL FD/FFF7 / JSR C0/EC60` holds the CPU until the jump, so nothing after the runner runs (no FD/C2C1, no `$0153`
  // flip, no drain, no draw), only the loop's FD/FFF7. gate_warp_fd_family.md.
  if (gFfFadeBegan) { ctObjSlotFrame(sc); return; }
  // The party trail, in the ROM's slot: the PCs' op 0xB0 (C0/3002 -> 9E29 / A26B / A2CE), part of the runner above.
  // The lead's step at C0/A810 (AB06 `LDA $1A01,X / BEQ`) stands only on a ticket his B0 armed this pass
  // (vmLeadStepAtA810). party_follower_ring.md.
  vmLeadStepAtA810(sc, 0);
  CtSceneUpdateFollowers(sc);
  vmLeadStepAtA810(sc, 1);
  g_leadFromOk = 0;
  vmTickTriggers(sc);
  vmTickMove(sc);
  // C0/AB06 (AAFD's arm for a PC, $1100,X < 3; AAC7 the same under $1B80): `LDA $1A01,X / BEQ / DEC A / STA $1A01,X`
  // consumes the ticket the PC's op 0xB0 armed this pass (C0/3040 / 3030 / 3020, CtVmPlayerCtlFamily). This runner keeps
  // the PCs' step in C (g_leadTk, g_folInl and the party trail above), so the mover loop above leaves them out and the
  // byte is counted down here, once.
  for (int n = 0; n < sc->nobj && n < 64; n++) {
    uint32_t X2 = (uint32_t)n * 2;
    if (!g_ranB0[n] || sc->mem->s[FV_OBJ_STATE + X2] >= 3) continue;
    if (sc->mem->s[FV_OBJ_STEP_TICKET + X2]) sc->mem->s[FV_OBJ_STEP_TICKET + X2]--;
  }
  if (gWm)                                             // (--vmdiff's write mask: a placed object's position is this VM's, moved or not)
    for (int n = 0; n < sc->nobj; n++)
      if (sc->actors[n].hasPos || (n < 64 && gUnplMover[n]))
        for (uint32_t a = WRAM_AT(MR_FIELD_OBJ_X); a <= WRAM_AT(MR_FIELD_OBJ_Y); a += MR_FIELD_OBJ_Y - MR_FIELD_OBJ_X) w16(sc->mem, a + (uint32_t)n * 2, r16(sc->mem, a + (uint32_t)n * 2));
  dbgFlags();
  if (gEnvRaceMv) { static int last[64]; static int init9; if(!init9){init9=1;for(int o=0;o<64;o++)last[o]=-1;}
    for (int o = 8; o <= 11 && o < sc->nobj; o++) { int s = sc->mem->s[FV_OBJ_SPEED + o * 2];   // TEST: log racer speed changes
      if (s != last[o]) { fprintf(stderr, "RACE f%d obj%d mspd=%02X pos(%d,%d)\n", gVmTick, o, s & 0xFF, (int)vmPosX(sc, o), (int)vmPosY(sc, o)); last[o] = s; } } }
  for (int n = 0; n < sc->nobj; n++)                     // op 0x88 palette rotation: advance the phase
    if (sc->palRot[n].active && ++sc->palRot[n].ctr >= sc->palRot[n].rate) {   // one step every `rate` frames
      sc->palRot[n].ctr = 0;                              // ROM FD/E532 cyclic-shifts span+1 colours
      sc->palRot[n].phase = (sc->palRot[n].phase + 1) % (sc->palRot[n].span + 1);
    }
  // The order is C0/00BF's: 00C4 the runner, 00C7 `JSL FD/C2C1` (builds the HDMA table set `$0153` bit 0 names and
  // flips the bit), 00CD `JSL FD/FFF7`, then 00D3 `JSR C0/A810` (whose A905 `JSR C0/7170` uploads a base palette),
  // 00D6 the drain, 00DB the draw. The NMI's FD/C1EE programs the set the bit names. frame_wiring.md.
  // A sound command's `JSL C7/0004` in the runner that comes back between line 211 and the vblank leaves the field's IRQ
  // (C0/ECCC) ahead of this flip: C0/ECDB read `$0153` as the pass before left it. song_load_freeze.md sec. 12.
  gIrqBeforeFlip = vmRuleIfast() && (sc->sndPosted || tk.sndResuming) && sc->rasterLine >= 211 && sc->rasterLine < 225;
  CtHdmaTableBuild(sc->mem->s);
  // C0/00CD `JSL FD/FFF7` (-> FD/E39C): one frame of the twelve palette-effect records $0520..$05AF (op 0x88's
  // `88 4x` fade to white, `88 5x` scale), writing the CGRAM page $7E:2200 the NMI uploads; the same body the
  // battle's frame service ticks (src/core/room/objslot.c). Also the location's own colour animation, modes 1/2/3/8
  // (records 0-5, FD/E292 at the load), with op 0x88's `88 20` / `88 30` rotations (field_bg_anim.md sec. 3).
  ctObjSlotFrame(sc);
  // (The iris is WRAM: $0139..$013D and the window tables, stepped by C0/21E1 before the pass: ctIrisFrame.)
  vmTickActivate(sc);
  {
    Mem* m = sc->mem;
    // A846-A867, the party re-link tail: member 2 ($0199) then the lead ($0197) are unlinked and relinked when their
    // latch is set. It is the fall-through of A844 alone: when the room's last object is a party member the routine
    // returns at A88C without it. field_draw_list_order.md.
    { static const uint32_t kSlot[2] = { WRAM_AT(FV_PARTY_MEMBER2), WRAM_AT(FV_PARTY_LEAD) };   // A846 then A858, in that order
      const int lastCls = sc->nobj > 0 ? ram8(m, FV_OBJ_STATE + (uint32_t)(sc->nobj - 1) * 2) : 0xFF;
      for (int k = 0; legsOn() && lastCls >= 3 && k < 2; k++) {
        int b = r8(m, kSlot[k]);
        if (b & 0x80) continue;                                  // A848 / A85A  BMI -> skip
        if (ram8(m, FV_OBJ_ACTIVE + (uint32_t)b) == 0) continue;   // A84B / A85D  BEQ -> skip
        CtObjListUnlink(m->s, b); CtObjListLink(m->s, b);         // A852/A855, A864/A867
      } }
    if (legsOn()) vmTickDrain(m);
    // ---- C0/00DB `BRL C0/B271`: the draw pass ----
    // In the same tick because C0/B701, the arena release, is reached only from C0/B309 inside it; without it
    // the four slots are never handed back. See CtAnimDrawPass for what it does and does not port.
    if (legsOn()) CtAnimDrawPass(m->s, NULL);
  }
  ctXferAfterVm(sc);
}

// THE PICTURE'S LIVE BYTES. Every HDMA set's channel 4 reads `$7F:1520-1523` and channel 0 `$7F:14F0-14F3`, the same
// bytes for both sets, and under the rule the next pass writes them before the picture's lines. So the picture takes
// them from the next pass itself: CtSceneTick on a copy of the WRAM and scene, head to the runner's end, without the
// host's pad, VRAM DMA or SPC. field_hdma_tables.md.
Mem gAheadMem;                 // the copy the next pass ran on
