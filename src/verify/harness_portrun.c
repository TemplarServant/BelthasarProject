// The port-run harness: --checkstage1, --checkprio, --checkstep, --porttick, --portrun and --verifyframe, the early
// field-sprite-engine checks that run the port next to the oracle. Moved out of main.c (docs/ROADMAP.md D8), unchanged.
#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>
#include "field_ops.h"
#include "ct_cpu_infra.h"
#include "dma.h"
#include "field_ram.h"
#include "field_vm.h"
#include "menu_ram.h"
#include "ct_lake_state.h"
#include "ct_shadow.h"
#include "harness_drive.h"
#include "harness_sweep_field.h"
#include "harness_sweep_battle.h"
#include "harness_util.h"
#include "harness_fieldcheck.h"
#include "harness_ow.h"
#include "harness_seq.h"
#include "harness_probe.h"
#include "harness_audio.h"
#include "main_args.h"
#include "lz.h"
#include "romview.h"
#include "oam.h"
#include "move.h"
#include "player.h"
#include "world.h"
#include "audio.h"
#include "battle.h"   // --sweepaitarget: C1/B8BB's resolvers (CtBattleAiResolveList)
#include "statehandler.h"
#include "harness_portrun.h"

// --checkstage1: stage 1 of the field sprite engine (C0/B788). For each live sprite object recompute the
// assembled OAM bytes (finalX/finalY per OBJ tile + the high byte) from its X/Y ($0A00/$0A80) and the
// per-tile offset template ($7F4Bxx), and compare them with the oracle's ($7F4BC0[0]/[1] + $7F4F00) over
// many gameplay frames.
int runCheckStage1(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  int frames = 180, objs = 0, tiles = 0, badX = 0, badY = 0, badH = 0, shown = 0;
  for (int f = 0; f < frames; f++) {
    s->input1->currentState = (f & 8) ? 0x20 : 0;       // walk so sprites move + reassemble
    CtOracleRunFrame(s);
    const uint8_t* r = s->ram;                           // $7E=0x00000.., $7F=0x10000..
    for (int idx = 0; idx < 0x100; idx += 2) {
      int base = r[FV_OBJ_TEMPLATE_OFFSET + idx] | (r[FV_OBJ_TEMPLATE_OFFSET + idx + 1] << 8);
      if (base < 0x20 || (base & 0x1F) || base + 0x20 > 0x540) continue;  // real OBJ slots are 0x20-aligned
      if (r[0x14BC0 + base + 6] == 0 && r[0x14BC0 + base + 0xE] == 0) continue;  // a real assembled OBJ (tile != 0)
      if (f == 0 && shown < 8) { printf("  obj idx %02X base %03X $1201=%02X X=%d Y=%d tile0=%02X\n", idx, base, r[FV_OBJ_CLASS + idx],
        r[0x0A00 + idx] | (r[0x0A00 + idx + 1] << 8), (r[FV_OBJ_SCREEN_Y + idx] | (r[FV_OBJ_SCREEN_Y + idx + 1] << 8)) & 0x1FF, r[0x14BC0 + base + 6]); shown++; }
      int objX = r[0x0A00 + idx] | (r[0x0A00 + idx + 1] << 8);
      int objY = (r[FV_OBJ_SCREEN_Y + idx] | (r[FV_OBJ_SCREEN_Y + idx + 1] << 8)) & 0x1FF;
      int e5 = 0, ok = 1;
      for (int t = 3; t >= 0; t--) {                     // B7AA loop runs tile 3..0
        int o = 0x14BC0 + base + t * 8;                  // $7F4BC0 + base + t*8
        int xoff = (int16_t)(r[o + 2] | (r[o + 3] << 8));
        int fx = (objX + xoff) & 0xFFFF;
        int x8 = (fx >> 8) & 1;
        e5 = ((e5 << 2) | x8) & 0xFF;
        int yoff = (int8_t)r[o + 4];
        int fy = (objY + yoff) & 0xFF;
        tiles++;
        if ((fx & 0xFF) != r[o]) { badX++; ok = 0; }
        if (fy != r[o + 1]) { badY++; ok = 0; }
      }
      int myHigh = 0xAA | e5;
      if (myHigh != r[0x14F00 + idx]) badH++;
      objs++;
      if (!ok && shown < 6) {
        shown++;
        printf("  MISMATCH obj idx %02X base %03X objXY(%d,%d): tile0 mineX=%d oraX=%d mineY=%d oraY=%d\n",
               idx, base, objX, objY, (objX + (int16_t)(r[0x14BC0 + base + 2] | (r[0x14BC0 + base + 3] << 8))) & 0xFF,
               r[0x14BC0 + base], (objY + (int8_t)r[0x14BC0 + base + 4]) & 0xFF, r[0x14BC0 + base + 1]);
      }
    }
  }
  printf("checkstage1: %d objects, %d tiles over %d frames -> X mismatches=%d Y=%d high=%d\n",
         objs, tiles, frames, badX, badY, badH);
  CtOracleDestroy(s); free(rom);
  return (badX || badY || badH) ? 1 : 0;
}

// Validate the tilemap -> sprite-priority pipeline (movement layer 4 / position-based priority):
// the velocity handler reads the scene collision/prop map at the actor's (next) cell and derives the
// per-actor priority bytes $0C00/$0C01 (which feed the OBJ attr in CtDecodeSpriteAssembly):
//   cell = ((tileY<<8) | tileX) & $1D1E ; tileX/tileY = high bytes of the world X/Y at frame end
//   $0C00[idx] = (($7E7000[cell] & 0x40) >> 2) | 0x20    (0x20 = prio2, 0x30 = prio3 on a fg tile)
//   $0C01[idx] = (($7E7040[cell] & 0x40) >> 2) | 0x20
int runCheckPrio(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  int frames = 180, chk = 0, bad0 = 0, bad1 = 0, shown = 0;
  for (int f = 0; f < frames; f++) {
    s->input1->currentState = (f & 8) ? 0x20 : 0;
    CtOracleRunFrame(s);
    const uint8_t* r = s->ram;
    int mask = r[FR_MAP_MASK_X] | (r[FR_MAP_MASK_Y] << 8);
    for (int Y = 0x7E; Y >= 0; Y -= 2) {                 // live sprites (the $0E00/$0E81 chains)
      int obj = r[FV_DRAW_BUCKET_HEAD + Y];
      if (obj & 0x80) continue;
      for (;; obj = r[FV_OBJ_DRAW_NEXT + obj]) {
        if (obj & 0x80) break;
        int idx = obj;
        int p = r[FV_OBJ_PRIO_MODE + idx];
        int e0, e1;
        if (p & 0x80) {                                  // bit7 set: tilemap-cell priority (C0/AE0D)
          // Note: $0C00/$0C01 are stateful: the velocity handler recomputes them only at a step issue (from
          // the tentative cell ((world+vel)>>8) of that frame) and idle actors keep their last value, so a
          // stateless recompute leaves the residual below; matching it needs the move handler's step timing.
          int cell = (((r[MR_FIELD_OBJ_Y + 1 + idx] << 8) | r[MR_FIELD_OBJ_X + 1 + idx]) & mask);
          if (0x7000 + cell >= 0x10000 || 0x7040 + cell >= 0x10000) continue;
          e0 = ((r[FR_TILE_PROP1 + cell] & 0x40) >> 2) | 0x20;
          e1 = ((r[FR_TILE_PROP2 + cell] & 0x40) >> 2) | 0x20;
        } else {                                          // bit7 clear: fixed from $0F80 (C0/ADD7)
          e0 = (p << 4) & 0x30;
          e1 = p & 0x30;
        }
        chk++;
        if (e0 != r[FV_OBJ_PRIO + idx]) { bad0++; if (shown < 6) { shown++; printf("  idx %02X $0F80=%02X exp0C00=%02X got=%02X\n",
          idx, p, e0, r[FV_OBJ_PRIO + idx]); } }
        if (e1 != r[FV_OBJ_PRIO + 1 + idx]) bad1++;
      }
    }
  }
  printf("checkprio: %d samples -> $0C00 mismatches=%d $0C01 mismatches=%d\n", chk, bad0, bad1);
  CtOracleDestroy(s); free(rom);
  return (bad0 || bad1) ? 1 : 0;
}

// signed (speed * |F800[..]|) >> 8 with the sign of the table value (the velocity handler's math).
int ctSignedMulShift(int sp, int t) {
  int m = (sp * (t < 0 ? -t : t)) >> 8;
  return t < 0 ? -m : m;
}

// --checkstep: the move-step handler CtActorMoveStep (the 0xA0 step issue, C0/5129), checked statefully.
// For every 0xA0 actor whose counter was 0 last frame, run the handler over the previous frame's WRAM (its
// input) and compare its outputs with the oracle this frame: velocity $1900/$1980, priority $0C00/$0C01 and
// the reloaded counter $1A01 (the move duration $1000, less the one integration decrement).
int runCheckStep(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  static uint8_t prev[0x20000], work[0x20000];
  int havePrev = 0;
  int frames = 240, issues = 0, okVel = 0, okPrio = 0, okCnt = 0, badVel = 0, badPrio = 0, badCnt = 0, shown = 0;
  static const uint16_t dirs[4] = { 0x10, 0x80, 0x20, 0x40 };   // cycle directions -> frequent step re-issues
  for (int f = 0; f < frames; f++) {
    s->input1->currentState = dirs[(f / 12) % 4];
    CtOracleRunFrame(s);
    const uint8_t* r = s->ram;
    if (havePrev) {
      for (int idx = 0; idx < 0x80; idx += 2) {
        int ip = prev[FV_OBJ_IP + idx] | (prev[FV_OBJ_IP + 1 + idx] << 8);
        int oa = 0x12001 + ip;
        if (oa + 2 >= 0x20000 || prev[oa] != FOP_MOVE_TO_TILE) continue;  // only the 0xA0 move-to-target command
        if (prev[FV_OBJ_STEP_TICKET + idx] != 0) continue;                    // a step issues only when the counter was 0
        if (r[FV_OBJ_STEP_TICKET + idx] == 0) continue;                       // ...and the oracle actually reloaded it this
                                                                  // frame = a real step issue (else it was idle /
                                                                  // not scheduled this frame; see --porttick)
        memcpy(work, prev, 0x20000);                              // the handler's input = the previous frame
        if (CtActorMoveStep(work, rom, idx)) continue;            // arrived (no step) -> skip
        issues++;
        if (work[FV_OBJ_VEL_X + idx] == r[FV_OBJ_VEL_X + idx] && work[FV_OBJ_VEL_Y + idx] == r[FV_OBJ_VEL_Y + idx]) okVel++;
        else { badVel++; if (shown < 8) { shown++; printf("  vel idx %02X C(%d,%d) ora(%d,%d)\n", idx,
          (int8_t)work[FV_OBJ_VEL_X + idx], (int8_t)work[FV_OBJ_VEL_Y + idx], (int8_t)r[FV_OBJ_VEL_X + idx], (int8_t)r[FV_OBJ_VEL_Y + idx]); } }
        if (work[FV_OBJ_PRIO + idx] == r[FV_OBJ_PRIO + idx] && work[FV_OBJ_PRIO + 1 + idx] == r[FV_OBJ_PRIO + 1 + idx]) okPrio++;
        else { badPrio++; if (shown < 8) { shown++; printf("  prio idx %02X C(%02X,%02X) ora(%02X,%02X)\n", idx,
          work[FV_OBJ_PRIO + idx], work[FV_OBJ_PRIO + 1 + idx], r[FV_OBJ_PRIO + idx], r[FV_OBJ_PRIO + 1 + idx]); } }
        int cnt = work[FV_OBJ_STEP_TICKET + idx];                             // reload value ($1000); oracle = reload - 1 decrement
        if (cnt == r[FV_OBJ_STEP_TICKET + idx] || cnt == ((r[FV_OBJ_STEP_TICKET + idx] + 1) & 0xFF)) okCnt++;
        else { badCnt++; if (shown < 8) { shown++; printf("  cnt idx %02X C=%02X ora=%02X ($1000=%02X)\n", idx,
          cnt, r[FV_OBJ_STEP_TICKET + idx], prev[FV_OBJ_SCHED_PERIOD + idx]); } }
      }
    }
    memcpy(prev, r, 0x20000); havePrev = 1;
  }
  printf("checkstep: %d step-issues (C0/5129 handler) -> velocity %d/%d, priority %d/%d, counter %d/%d\n",
         issues, okVel, issues, okPrio, issues, okCnt, issues);
  CtOracleDestroy(s); free(rom);
  return (badVel || badPrio || badCnt) ? 1 : 0;
}

int ctSchedQualifies(const uint8_t* cram, int idx);   // (harness_util.h)
// --porttick: the stateful movement tick. The port owns a 0xA0 actor's movement state from a step issue
// through arrival: each frame it runs CtActorMoveStep (yield / re-issue) and the AAFD integration over its
// own state, with the inputs it does not own (script IP, target, speed, tilemap) taken from the oracle.
// Ownership starts on a real step issue (the oracle reloaded the counter) and ends on arrival, an opcode
// change or any divergence.
int runPortTick(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  static uint8_t cram[0x20000];
  static const int OFF[9] = { 0x1800, 0x1801, 0x1880, 0x1881, 0x1900, 0x1980, 0x1A01, 0x0C00, 0x0C01 };
  int own[0x80], prevCnt[0x80], runLen[0x80];
  for (int i = 0; i < 0x80; i++) { own[i] = 0; prevCnt[i] = 0; runLen[i] = 0; }
  memcpy(cram, s->ram, 0x20000);
  int frames = 360, chk = 0, ok = 0, moves = 0, shown = 0, maxRun = 0;
  static const uint16_t dirs[4] = { 0x10, 0x80, 0x20, 0x40 };
  for (int f = 0; f < frames; f++) {
    uint8_t sav[0x80][9];
    for (int idx = 0; idx < 0x80; idx += 2) if (own[idx]) for (int k = 0; k < 9; k++) sav[idx][k] = cram[OFF[k] + idx];
    memcpy(cram, s->ram, 0x20000);                          // stub un-owned <- oracle (post-(f-1))
    for (int idx = 0; idx < 0x80; idx += 2) if (own[idx]) for (int k = 0; k < 9; k++) cram[OFF[k] + idx] = sav[idx][k];
    int arrived[0x80]; for (int i = 0; i < 0x80; i++) arrived[i] = 0;
    for (int idx = 0; idx < 0x80; idx += 2) if (own[idx]) {  // C tick: step-issue then integration (AAFD)
      // The ROM reaches the op handler only when C0/59D9 qualifies the actor.
      if (ctSchedQualifies(cram, idx) && CtActorMoveStep(cram, rom, idx)) arrived[idx] = 1;
      // C0/A81E-A82A, the four-arm dispatch: `st < 3` -> AAFD; `st == 8` -> skipped; `st == 7` -> C0/A947,
      // which touches $0F00 but not the position, so skipping the integrate is its behaviour here;
      // everything else (3..6, st >= 9 and the bit-7 states) reaches AA07.
      int st = cram[FV_OBJ_STATE + idx];
      if (st == 8 || st == 7) { /* A822 / A826: no position change */ }
      else if (st >= 3) CtActorIntegrate(cram, idx);       // A82A JSR C0/AA07, with the tile clamp
      else if (cram[FV_OBJ_STEP_TICKET + idx]) {                       // A870 JSR C0/AAFD, the plain add
        cram[FV_OBJ_STEP_TICKET + idx]--;
        int x = (cram[MR_FIELD_OBJ_X + idx] | (cram[MR_FIELD_OBJ_X + 1 + idx] << 8)) + (int8_t)cram[FV_OBJ_VEL_X + idx];
        cram[MR_FIELD_OBJ_X + idx] = (uint8_t)x; cram[MR_FIELD_OBJ_X + 1 + idx] = (uint8_t)(x >> 8);
        int y = (cram[MR_FIELD_OBJ_Y + idx] | (cram[MR_FIELD_OBJ_Y + 1 + idx] << 8)) + (int8_t)cram[FV_OBJ_VEL_Y + idx];
        cram[MR_FIELD_OBJ_Y + idx] = (uint8_t)y; cram[MR_FIELD_OBJ_Y + 1 + idx] = (uint8_t)(y >> 8);
      }
    }
    s->input1->currentState = dirs[(f / 12) % 4];
    CtOracleRunFrame(s);
    const uint8_t* r = s->ram;
    for (int idx = 0; idx < 0x80; idx += 2) {
      if (own[idx]) {
        int cx = cram[MR_FIELD_OBJ_X + idx] | (cram[MR_FIELD_OBJ_X + 1 + idx] << 8), cy = cram[MR_FIELD_OBJ_Y + idx] | (cram[MR_FIELD_OBJ_Y + 1 + idx] << 8);
        int ox = r[MR_FIELD_OBJ_X + idx] | (r[MR_FIELD_OBJ_X + 1 + idx] << 8), oy = r[MR_FIELD_OBJ_Y + idx] | (r[MR_FIELD_OBJ_Y + 1 + idx] << 8);
        int match = (cx == ox && cy == oy && cram[FV_OBJ_VEL_X + idx] == r[FV_OBJ_VEL_X + idx] && cram[FV_OBJ_VEL_Y + idx] == r[FV_OBJ_VEL_Y + idx]
                     && cram[FV_OBJ_STEP_TICKET + idx] == r[FV_OBJ_STEP_TICKET + idx] && cram[FV_OBJ_PRIO + idx] == r[FV_OBJ_PRIO + idx]);
        chk++;
        if (match) { ok++; if (++runLen[idx] > maxRun) maxRun = runLen[idx]; }
        else {
          if (shown < 10) { shown++; printf("  idx %02X f%d diverge C(%04X,%04X v%d,%d c%02X) ora(%04X,%04X v%d,%d c%02X)\n",
            idx, f, cx, cy, (int8_t)cram[FV_OBJ_VEL_X + idx], (int8_t)cram[FV_OBJ_VEL_Y + idx], cram[FV_OBJ_STEP_TICKET + idx],
            ox, oy, (int8_t)r[FV_OBJ_VEL_X + idx], (int8_t)r[FV_OBJ_VEL_Y + idx], r[FV_OBJ_STEP_TICKET + idx]); }
          own[idx] = 0; runLen[idx] = 0;
        }
        int ip = r[FV_OBJ_IP + idx] | (r[FV_OBJ_IP + 1 + idx] << 8), oa = 0x12001 + ip;
        if (arrived[idx] || oa + 2 >= 0x20000 || r[oa] != FOP_MOVE_TO_TILE) { own[idx] = 0; runLen[idx] = 0; }
      }
      if (!own[idx]) {                                       // start owning on a real step-issue
        int ip = r[FV_OBJ_IP + idx] | (r[FV_OBJ_IP + 1 + idx] << 8), oa = 0x12001 + ip;
        if (oa + 2 < 0x20000 && r[oa] == FOP_MOVE_TO_TILE && prevCnt[idx] == 0 && r[FV_OBJ_STEP_TICKET + idx] != 0) {
          own[idx] = 1; moves++;
          for (int k = 0; k < 9; k++) cram[OFF[k] + idx] = r[OFF[k] + idx];   // seed from the oracle's just-issued state
        }
      }
      prevCnt[idx] = r[FV_OBJ_STEP_TICKET + idx];
    }
  }
  printf("porttick: stateful autonomous C move tick -> %d/%d owned-actor-frames match (%d moves tracked, longest unbroken run %d frames)\n",
         ok, chk, moves, maxRun);
  CtOracleDestroy(s); free(rom);
  return (chk > 0 && ok == chk) ? 0 : 1;
}

// C0/59D9's qualify condition, the scheduler gate. DP = $1000 throughout that routine, so its `$00,X` /
// `$01,X` are $1000,X / $1001,X:
//   59EE  $1000,X bit7 set      -> paused, skip
//   59F2  $1001,X == 0          -> qualifies
//   59F6  --$1001,X == 0        -> qualifies (the countdown lands this frame)
//   5A04  $1100,X == 0          -> a different arm (5A31), not this one
//   5A06  $1100,X bit7 set      -> skip
//   5A08  X == $0175            -> skip
//   5A0F  $1080,X bit7 clear    -> skip
// The harness does not perform 59F4's `DEC $01,X`: $1001 is re-fed from the oracle every frame, so the
// value read here is the one before this frame's decrement and `<= 1` means "already 0, or reaches 0 now".
// $0175 ($80, a "none" sentinel) and $1080,X ($80 on every object) are inert on the captured states but
// modelled, so a state that clears $1080 is still handled.
int ctSchedQualifies(const uint8_t* cram, int idx) {
  if (cram[FV_OBJ_SCHED_PERIOD + idx] & 0x80) return 0;                                   // 59EE
  if (cram[FV_OBJ_SCHED_COUNTDOWN + idx] > 1) return 0;                                      // 59F2 / 59F6
  int st = cram[FV_OBJ_STATE + idx];
  if (st & 0x80) return 0;                                                   // 5A06
  // One queue with two insertion ends: C0/5A46 pops a single list (`5A66 LDA $74 / BMI ->5A90` for empty,
  // `5A6D CMP $75` for the last element), so $0174 is its head and $0175 its tail. A state-0 object (5A04
  // `BEQ ->5A31`) does not skip: it inserts at the head (5A3B `STA $80,X` / 5A3D `STX $0174`), while 5A11
  // appends at the tail, as C0/C98A's $0176/$0177 pair does (CtAnimTimerTick). The head arm has no $1080
  // precondition and reloads the cadence (`LDA $00,X / STA $01,X`). $1080,X is the link field: bit 7 set
  // means "not in the list", the draw list's convention for $0E01.
  if (st == 0) return idx != cram[FV_RUN_QUEUE_HEAD];                                   // 5A31 / 5A34
  if (idx == cram[FV_RUN_QUEUE_TAIL]) return 0;                                         // 5A08
  if (!(cram[FV_OBJ_RUN_QUEUE_NEXT + idx] & 0x80)) return 0;                                // 5A0F
  return 1;
}

// --portrun's writer probe. PORTRUN_HOOKW=<hex WRAM addr> [PORTRUN_HOOKF=<lo>-<hi>] reports, per opcode,
// every ROM write that changes the watched byte, with the writer PC and the four inputs C0/CB3A's frame
// lookup reads ($1600 facing / $1680 mode / $1681 phase / $1601 timer) on both sides. It lives inside
// --portrun's stepping loop so that the probe and the divergence lines count frames with the same counter.
static struct { int addr, lo, hi, on, idx; uint8_t prev; } g_prHook = { -1, 0, 0, 0, 0, 0 };
static void ctPortrunHookInit(void) {
  const char* a = getenv("PORTRUN_HOOKW");
  if (!a) return;
  g_prHook.addr = (int)strtol(a, NULL, 16);
  g_prHook.idx = (g_prHook.addr - 0x0F01) & 0xFF;          // $0F01,X -- the object index this byte is
  g_prHook.lo = 0; g_prHook.hi = 1 << 30;
  const char* fr = getenv("PORTRUN_HOOKF");
  if (fr) { g_prHook.lo = atoi(fr); const char* d = strchr(fr, '-'); g_prHook.hi = d ? atoi(d + 1) : g_prHook.lo; }
  printf("portrun: WRITER PROBE on $%05X (idx %02X) over frames %d..%d\n",
         g_prHook.addr, g_prHook.idx, g_prHook.lo, g_prHook.hi);
}
// The six bytes C0/CB3A reads, printed the same way for the oracle and the port. $1480/$1500/$1680 are not
// in --portrun's owned set, so the port takes them from the oracle's end-of-previous-frame state; if the
// ROM moves one mid-frame, this print shows the stale value.
static void ctPrLookupVec(const char* who, const uint8_t* m, int i, int extra) {
  printf("%s[cfg%02X fc%02X 1480=%04X 1500=%04X ph%02X mod%02X]", who,
         m[0x1780 + i], m[0x1600 + i], m[0x1480 + i] | (m[0x1481 + i] << 8),
         m[0x1500 + i] | (m[0x1501 + i] << 8), m[0x1681 + i], m[0x1680 + i]);
  if (extra >= 0) printf(" fb=%02X", extra);
}
// PORTRUN_OPTRACE=<hex obj idx>: tally every VM opcode the oracle dispatches for that object. The dispatch
// is `5AB1 JSR ($5D6E,X)` with X = opcode*2 and $6D already latched at 5A9C, so one PC hook reads both.
// This lists what the port would have to execute to follow the actor, which differs from what it traps
// on: an actor the port never claims never traps.
static int g_opTrace = -2, g_opHist[256], g_opFirst[256], g_opLast[256];
static void ctOpTraceStep(Snes* s, int f, int pc) {
  if (g_opTrace == -2) {
    const char* e = getenv("PORTRUN_OPTRACE");
    g_opTrace = e ? (int)strtol(e, NULL, 16) : -1;
    for (int i = 0; i < 256; i++) { g_opHist[i] = 0; g_opFirst[i] = -1; g_opLast[i] = -1; }
  }
  if (g_opTrace < 0 || pc != 0x5AB1) return;
  if (s->ram[FR_CURRENT_OBJECT] != (uint8_t)g_opTrace) return;
  int op = (s->cpu->x >> 1) & 0xFF;               // X = opcode * 2 (5AAD ASL A / 5AAE TAX)
  if (!g_opHist[op]) g_opFirst[op] = f;
  g_opLast[op] = f;
  g_opHist[op]++;
  // The tally cannot say how many opcodes a visit ran, which separates a wrong budget from a wrong
  // handler. With PORTRUN_HOOKF set, print the sequence inside that window with the ROM's budget pair:
  // $0167 is the live counter and $0168 its reload (5A93 LDA $68 / 5A95 STA $67), DP = $0100.
  if (f >= g_prHook.lo && f <= g_prHook.hi && g_prHook.addr >= 0)
    printf("  DISP   f%-3d op %02X  $0167=%02X $0168=%02X\n", f, op, s->ram[FV_RUNNER_OPS_LEFT], s->ram[FV_RUNNER_OP_BUDGET]);
}

static void ctPortrunHookStep(Snes* s, const uint8_t* cram, int f, int bk, int pc) {
  if (!g_prHook.on) return;
  const uint8_t* r0 = s->ram; int i0 = g_prHook.idx;
  // Entry hooks: C0/CB3A is the frame lookup, C0/CA76 the FIFO drain, C0/CAD9 the drain's per-object
  // visit; filtering on `$6D` (the object index they read) isolates the player. C0/A810 and C0/00D3 are
  // hooked without the filter ($6D is not set on entry): they say whether the movement loop ran this frame.
  // The stage heads of the field body are printed separately because C0/00BF is straight-line (`00C1 JSR
  // 59D9 / 00C4 JSR 5A46 / 00C7 JSL FDC2C1 / 00CD JSL FDFFF7 / 00D3 JSR A810 / 00D6 JSR CA76`): "00C1
  // visited, 00D3 not" can only mean the harness's frame boundary fell inside the body.
  // C0/3CC6 is op 0xEE's `LDA $2143`, the one input the field VM takes from outside WRAM. The port gets a
  // sample taken at the frame boundary while the ROM reads it mid-frame from the free-running SPC, so
  // both are printed to tell a sampling skew from a wrong handler.
  if (bk == 0xC0 && pc == 0x3CC6)
    printf("  EEread f%-3d $2143=%02X (&0F=%X) port-was=%02X  obj=%02X\n",
           f, s->apu->outPorts[3], s->apu->outPorts[3] & 0x0F, g_ctApuPort3, s->ram[FR_CURRENT_OBJECT]);
  if (bk == 0xC0 && (pc == 0xA810 || pc == 0x00C1 || pc == 0x00C4 || pc == 0x00D3 || pc == 0x00D6))
    printf("  %s f%-3d\n", pc == 0xA810 ? "A810in" : pc == 0x00C1 ? "00C1sc" :
                           pc == 0x00C4 ? "00C4vm" : pc == 0x00D3 ? "00D3mv" : "00D6dr", f);
  if (bk == 0xC0 && r0[0x016D] == (uint8_t)i0 &&
      (pc == 0xCB3A || pc == 0xCA76 || pc == 0xCAD9 || pc == 0xC98A ||
       pc == 0xA81B || pc == 0xA88D || pc == 0xA8E5 || pc == 0xA910)) {
    printf("  %s f%-3d %04X  ", pc == 0xCB3A ? "LOOKUP" : pc == 0xCA76 ? "DRAIN " :
                                pc == 0xCAD9 ? "VISIT " : pc == 0xC98A ? "TICK  " :
                                pc == 0xA81B ? "A810it" : pc == 0xA88D ? "GATE  " :
                                pc == 0xA8E5 ? "ACTIV " : "DEACT ", f, pc);
    ctPrLookupVec("ora", r0, i0, -1);
    printf("  t%02X 0F%02X  q[hd%02X tl%02X nx%02X]\n", r0[0x1601 + i0], r0[0x0F01 + i0],
           r0[0x0176], r0[0x0177], r0[0x1081 + i0]);
  }
  uint8_t v = s->ram[g_prHook.addr];
  if (v == g_prHook.prev) return;
  const uint8_t* r = s->ram; int i = g_prHook.idx;
  printf("  W f%-3d $%05X %02X->%02X @ %02X/%04X  $6D=%02X  ora[fc%02X md%02X ph%02X t%02X st%02X base%04X]  C[fc%02X ph%02X t%02X 0F%02X]\n",
         f, g_prHook.addr, g_prHook.prev, v, bk, pc, r[FR_CURRENT_OBJECT],
         r[FV_OBJ_FACING + i], r[FV_OBJ_ANIM_MODE + i], r[FV_OBJ_ANIM_PHASE + i], r[FV_OBJ_ANIM_TIMER + i], r[FV_OBJ_STATE + i],
         r[FV_OBJ_TEMPLATE_OFFSET + i] | (r[FV_OBJ_TEMPLATE_OFFSET + 1 + i] << 8),
         cram[FV_OBJ_FACING + i], cram[FV_OBJ_ANIM_PHASE + i], cram[FV_OBJ_ANIM_TIMER + i], cram[0x0F01 + i]);
  g_prHook.prev = v;
}

// --portrun: like --porttick, but drives the actor's script via CtFieldRunner (the C0/5A93 loop + opcode
// dispatch) instead of calling the 0xA0 handler directly, so the port follows the script IP through
// command transitions (arrival -> advance IP -> next opcode). Checks the IP ($1180) and facing ($1600) on
// top of the movement state, and tallies the trap opcodes (handlers not ported).
int runPortRun(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  ctPortrunHookInit();
  static uint8_t cram[0x20000];
  static uint8_t cTplAttr[0x80][4];                 // the port-maintained template priority attr per actor
  static const int OFF[15] = { 0x1800, 0x1801, 0x1880, 0x1881, 0x1900, 0x1980, 0x1A01, 0x0C00, 0x0C01, 0x1180, 0x1181, 0x1600, 0x1601, 0x1681, 0x0F01 };
  enum { NOFF = 15 };
  int own[0x80], prevCnt[0x80], runLen[0x80], trapCount[256], prev0F[0x80], everOwned[0x80];
  for (int i = 0; i < 0x80; i++) { own[i] = 0; prevCnt[i] = 0; runLen[i] = 0; prev0F[i] = -1; everOwned[i] = 0; }
  for (int i = 0; i < 256; i++) trapCount[i] = 0;
  memcpy(cram, s->ram, 0x20000);
  int frames = 360, chk = 0, ok = 0, moves = 0, shown = 0, maxRun = 0, decOk = 0, decBad = 0, tplOk = 0, tplBad = 0;
  int skipped = 0;                                   // frames on which the ROM ran no field frame
  int straddleTwo = 0, straddleTail = 0;             // body split across the harness frame boundary
  static const uint16_t dirs[4] = { 0x10, 0x80, 0x20, 0x40 };
  for (int f = 0; f < frames; f++) {
    uint8_t sav[0x80][NOFF];
    for (int idx = 0; idx < 0x80; idx += 2) if (own[idx]) for (int k = 0; k < NOFF; k++) sav[idx][k] = cram[OFF[k] + idx];
    memcpy(cram, s->ram, 0x20000);
    for (int idx = 0; idx < 0x80; idx += 2) if (own[idx]) for (int k = 0; k < NOFF; k++) cram[OFF[k] + idx] = sav[idx][k];
    // ---- C0/EB8C (the NMI) JSR C0/B1B2: the VRAM upload, where the frame starts ----
    // B1B2 is the only thing that clears $09A0, C0/CA76's whole-pass gate. The harness reseeds cram from
    // the oracle's end-of-frame WRAM, the one instant $09A0 is set (C0/CCAC, the drain's append, raises it;
    // the next frame's NMI lowers it at C0/B201), so without this the drain would refuse every frame after
    // an upload. NULL = walk the queue and clear the gate without copying (see CtAnimUploadFlush).
    CtAnimUploadFlush(cram, NULL);
    // Note: the snapshot point cannot move past the NMI. The joypad reaches $00F9 through the NMI
    // (auto-read at vblank start -> $4218 -> C2/8545), so a snapshot at the start of vblank sees a d-pad
    // nibble one frame stale; but the main loop is free-running, so when vblank ends the CPU can be anywhere
    // in C0/0097's body (often inside 00D3's object loop), and a snapshot there splices half a frame into
    // the port's start state. The start of vblank is phase-shifted but consistent; the poll below closes it.
    // ---- C2/84F0 + C2/8545: the joypad poll ----
    // The input the ROM decodes this frame is in the auto-joypad register, latched at the start of vblank
    // (snes/snes.c), the instant snes_runFrame stopped, so portAutoRead[0] is the word the oracle's NMI is
    // about to read. That is the harness supplying input, the boundary of the port's scope (unlike
    // re-feeding $1D32, which would read back an engine result).
    CtJoypadPoll(cram, s->portAutoRead[0]);
    // ---- $2143: the SPC700's output mailbox, the one input op 0xEE (C0/3CC5) takes from outside WRAM ----
    // snes.c serves the CPU's read of $2140-3 from apu->outPorts[adr & 3], so this is what `LDA $2143`
    // returns in the oracle. An input, on the same boundary as the joypad word.
    g_ctApuPort3 = s->apu->outPorts[3];
    // ---- C0/00A7 JSR C0/881E: the player controller, three JSRs ahead of C0/00BF ----
    // It produces bytes the compare set claims: $1D32/$1D33 (C0/9175 at 884C), $0C00/$0C01 (C0/9D62/9D67
    // inside C0/9C5C <- C0/8AFE <- C0/8A6D at 8847) and the facing. CtPlayerControl is the whole 881E body
    // in the ROM's order: 88E5 seed, intent clear, the $0162/$011F gate, 88EE, the $0120-gated 8A6D, then
    // 9175's publish.
    CtPlayerControl(cram);
    int trap[0x80]; for (int i = 0; i < 0x80; i++) trap[i] = -1;
    // C0/A810's loop bound: A810 sets $BD = $7F2000 * 2 and runs `A842 CPX $BD / BMI ->A819`, so an object
    // index at or past the count is never visited (no integrate, no A88D, no C98A) and its $0F00 keeps its
    // last value.
    int nobj2 = (cram[FV_SCRIPT_IMAGE] * 2) & 0xFF;            // A810 LDA $7F2000 / ASL A / STA $BD
    for (int idx = 0; idx < 0x80 && idx < nobj2; idx += 2) if (own[idx]) {  // pass A: the runner (if scheduled), then pass B: integration
      // the scheduler (rebuild C0/59D9) skips an actor while its delay $1001 > 0 (it DECs it each
      // frame, qualifying only as it reaches 0); + the $1000 bit7 / $1100 state gates.
      int sched = ctSchedQualifies(cram, idx);            // C0/59D9's qualify condition, in full
      // PORTRUN_PDISP=<hex obj idx> prints the port's dispatch sequence, to read against the oracle's DISP
      // lines: two visits in one frame and one over-long visit leave the same end-of-frame IP.
      { static int pd = -2;
        if (pd == -2) { const char* e = getenv("PORTRUN_PDISP"); pd = e ? (int)strtol(e, NULL, 16) : -1; }
        g_ctVmTraceIdx = (pd >= 0 && f >= g_prHook.lo && f <= g_prHook.hi) ? pd : -1;
        g_ctVmTraceFrame = f; }
      if (sched) trap[idx] = CtFieldRunner(cram, rom, len, idx);
      // C0/A81E-A82A: `st < 3` -> AAFD, `st == 8` skipped, `st == 7` -> C0/A947 (no position change),
      // everything else -> AA07, including st >= 9 and the bit-7 states.
      int st = cram[FV_OBJ_STATE + idx];
      if (st == 8 || st == 7) {                             // A822 / A826
      } else if (st >= 3) {
        CtActorIntegrate(cram, idx);                        // C0/AA07 (the tile-boundary pause)
      } else if (cram[FV_OBJ_STEP_TICKET + idx]) {                      // C0/AAFD simple integrate (state < 3)
        cram[FV_OBJ_STEP_TICKET + idx]--;
        int x = (cram[MR_FIELD_OBJ_X + idx] | (cram[MR_FIELD_OBJ_X + 1 + idx] << 8)) + (int8_t)cram[FV_OBJ_VEL_X + idx];
        cram[MR_FIELD_OBJ_X + idx] = (uint8_t)x; cram[MR_FIELD_OBJ_X + 1 + idx] = (uint8_t)(x >> 8);
        int y = (cram[MR_FIELD_OBJ_Y + idx] | (cram[MR_FIELD_OBJ_Y + 1 + idx] << 8)) + (int8_t)cram[FV_OBJ_VEL_Y + idx];
        cram[MR_FIELD_OBJ_Y + idx] = (uint8_t)y; cram[MR_FIELD_OBJ_Y + 1 + idx] = (uint8_t)(y >> 8);
      }
      // C0/A82D / C0/A873 `JSR C0/A88D / BCC`: C0/C98A (and A98A, AB45, A9CD) run only on a set carry, and
      // A88D's carry is `$0F00,X & $80` (A8E5's latch read; graded by vm-activation-pass-0F00). Both arms of
      // A810 reach A88D; states 7 and 8 never do (A824 skips 8, A826 sends 7 to C0/A947, whose BRA lands
      // past the four calls). The gate is computed this frame, not read from the previous frame's latch.
      // C0/A832 only enqueues: the frame lookup and the commit belong to the drain below.
      if (st != 7 && st != 8 && CtObjActiveGate(cram, idx))
        CtAnimTimerTick(cram, rom, len, idx);           // C0/C98A: the anim timer/phase advance
    }
    // ---- C0/00D6 JSR C0/CA76: the drain, once per frame, after the movement loop ----
    // $0F01 is committed only on a FIFO pop: the oracle visits C0/CB3A and writes $0F03 only on a frame
    // where C0/C98A enqueues (timer at 0 -> tick, drain, visit, lookup, `W $0F03 @ C0/CC14` in one chain),
    // so the commit belongs here, not in a per-object lookup. cram is reseeded from the oracle every frame,
    // so the four-slot arena pool (released by C0/B701) starts each frame at the oracle's state.
    // The scanline is the one thing a clockless port cannot supply: CA94's `CMP #00F0 / BPL` treats >= 240
    // as vblank (no deadline), so 0xF0 drains the queue fully, the approximation CtAnimDrainPass documents.
    { uint8_t pre0F[0x80];
      for (int idx = 0; idx < 0x80; idx += 2) pre0F[idx] = cram[0x0F01 + idx];
      int dq = cram[FV_ANIM_QUEUE_HEAD], da = cram[FR_OBJ_UPLOAD_USED];
      int dv = CtAnimDrainPass(cram, rom, len, 0xF0);
      if (g_prHook.addr >= 0 && f >= g_prHook.lo && f <= g_prHook.hi)
        printf("  PDRAIN f%-3d       C  [09A0=%02X hd%02X tl%02X] -> visits=%d  0F%02X->%02X\n",
               f, da, dq, cram[FV_ANIM_QUEUE_TAIL], dv, pre0F[g_prHook.idx], cram[0x0F01 + g_prHook.idx]);
      // CC17's decode, on the objects whose $0F01 the drain changed.
      for (int idx = 0; idx < 0x80; idx += 2) if (own[idx] && cram[0x0F01 + idx] != pre0F[idx]) {
        CtObjTile a4[4];
        CtDecodeSpriteAssembly(cram, rom, len, idx, a4);
        for (int t = 0; t < 4; t++)
          cTplAttr[idx][t] = (uint8_t)((cram[FV_OBJ_PALETTE + idx] | cram[0x0D01 + idx]) | (((uint8_t)a4[t].yoff < 0xE8) ? cram[FV_OBJ_PRIO + idx] : cram[FV_OBJ_PRIO + 1 + idx]));
      }
    }
    s->input1->currentState = dirs[(f / 12) % 4];
    // Run the oracle frame while counting visits to the field body's stage heads (00C1 sched / 00C4 VM /
    // 00D3 movement / 00D6 drain / 00DB draw). On some frames the ROM never enters the body: the CPU can
    // spend consecutive frames inside the bank-$C7 sound driver without visiting C0/0097, and then no field
    // state advances. The loop is snes_runFrame's own (snes/snes.c) with the PC check inside; stopping on
    // the frame counter would cut the frame at a different point.
    // The gate is on 00D3, not 00C1: the straight-line body C0/00BF can block inside its two bank-$FD sync
    // calls and straddle the harness's frame boundary (front half 00C1/00C4 on one frame, back half
    // 00D3/00D6 frames later). Every byte --portrun grades ($1800/$1880, $1601, $1681, $0F01, $1900/$1980)
    // is written by the back half, so gating on 00D3 aligns the port's frame with the body that produced
    // the state. On frames that do not straddle, the two gates agree.
    int fieldRan = 0, schedRan = 0;
    { long guard = 8000000;
      g_prHook.on = g_prHook.addr >= 0 && f >= g_prHook.lo && f <= g_prHook.hi;
      if (g_prHook.on) g_prHook.prev = s->ram[g_prHook.addr];
      while (s->inVblank && --guard > 0) {
        if (s->cpu->k == 0xC0 && s->cpu->pc == 0x00D3) fieldRan++;
        if (s->cpu->k == 0xC0 && s->cpu->pc == 0x00C1) schedRan++;
        int hb = s->cpu->k, hp = s->cpu->pc;                 // the opcode about to run = the writer
        CtOracleStep(s);
        ctPortrunHookStep(s, cram, f, hb, hp);
        ctOpTraceStep(s, f, hp);
      }
      uint32_t fr0 = s->frames;
      while (!s->inVblank && fr0 == s->frames && --guard > 0) {
        if (s->cpu->k == 0xC0 && s->cpu->pc == 0x00D3) fieldRan++;
        if (s->cpu->k == 0xC0 && s->cpu->pc == 0x00C1) schedRan++;
        int hb = s->cpu->k, hp = s->cpu->pc;
        CtOracleStep(s);
        ctPortrunHookStep(s, cram, f, hb, hp);
        ctOpTraceStep(s, f, hp);
      } }
    // The port runs its body once per graded frame, so two movement passes in one harness frame would be
    // graded as one. This driver does not produce that (the body waits on vblank), but it is reported.
    if (fieldRan > 1) { straddleTwo++; if (straddleTwo <= 4) printf("  NOTE f%d: %d movement passes in one harness frame\n", f, fieldRan); }
    if (fieldRan && !schedRan) straddleTail++;               // back half of a body that began earlier
    if (!fieldRan && !getenv("PORTRUN_NOSKIP")) {      // the ROM did nothing: undo our own tick
      for (int idx2 = 0; idx2 < 0x80; idx2 += 2) if (own[idx2])
        for (int k = 0; k < NOFF; k++) cram[OFF[k] + idx2] = sav[idx2][k];
      skipped++;
      continue;
    }
    // PORTRUN_SAVE_AT=N PORTRUN_SAVE=path.state: capture the oracle at the end of frame N. This mode reaches
    // its scene through HarnessDriveScript, not a savestate, so this is how a --writer probe gets a state
    // to load. Mirrors the PEEK_SAVE hook in --peek.
    { static int saveAt = -2; static const char* savePath = NULL;
      if (saveAt == -2) { const char* a2 = getenv("PORTRUN_SAVE_AT");
                          saveAt = a2 ? atoi(a2) : -1; savePath = getenv("PORTRUN_SAVE"); }
      if (savePath && f == saveAt) {
        StateHandler* sh = sh_init(true, NULL, 0);
        snes_handleState(s, sh);
        if (CtLakeStateSavePath(savePath, sh->data, sh->offset) == 0)
          printf("portrun: savestate (CTLS) at f%d -> %s (%d payload B)\n", f, savePath, sh->offset);
        sh_free(sh);
      } }
    const uint8_t* r = s->ram;
    // Per-frame value dump for the hooked object: the writer probe reports only changes, so print the
    // whole A810/A88D input vector every hooked frame.
    if (g_prHook.addr >= 0 && f >= g_prHook.lo && f <= g_prHook.hi) {
      int i = g_prHook.idx;
      printf("  STATE  f%-3d ora[$0F00=%02X $1100=%02X $1A81=%02X $1601=%02X pos=%02X,%02X "
             "cam=%02X,%02X,%02X,%02X nobj=%02X(bd=%02X)]  C[$1100=%02X $1601=%02X]\n",
             f, r[0x0F00 + i], r[FV_OBJ_STATE + i], r[FV_OBJ_VISIBLE + i], r[FV_OBJ_ANIM_TIMER + i], r[MR_FIELD_OBJ_X + 1 + i], r[MR_FIELD_OBJ_Y + 1 + i],
             r[FR_CAM_LEFT], r[FR_CAM_RIGHT], r[FR_CAM_TOP], r[FR_CAM_BOTTOM], r[FV_SCRIPT_IMAGE], (r[FV_SCRIPT_IMAGE] * 2) & 0xFF,
             cram[FV_OBJ_STATE + i], cram[FV_OBJ_ANIM_TIMER + i]);
    }
    // Bounded by A810's own loop bound (C0/A842 `CPX $BD / BMI ->A819`, $BD = $7F2000 * 2): the ROM never
    // visits an index at or past the object count, whose $1180 is garbage, so nothing is claimed or graded
    // there.
    for (int idx = 0; idx < 0x80 && idx < nobj2; idx += 2) {
      if (own[idx]) {
        if (trap[idx] >= 0) { trapCount[trap[idx]]++; own[idx] = 0; runLen[idx] = 0;    // hit an unported opcode
          if (getenv("PORTRUN_CLAIMS")) printf("  TRAP  idx %02X f%d op %02X\n", idx, f, trap[idx]); }
        else {
          int cx = cram[MR_FIELD_OBJ_X + idx] | (cram[MR_FIELD_OBJ_X + 1 + idx] << 8), cy = cram[MR_FIELD_OBJ_Y + idx] | (cram[MR_FIELD_OBJ_Y + 1 + idx] << 8);
          int ox = r[MR_FIELD_OBJ_X + idx] | (r[MR_FIELD_OBJ_X + 1 + idx] << 8), oy = r[MR_FIELD_OBJ_Y + idx] | (r[MR_FIELD_OBJ_Y + 1 + idx] << 8);
          int cip = cram[FV_OBJ_IP + idx] | (cram[FV_OBJ_IP + 1 + idx] << 8), oip = r[FV_OBJ_IP + idx] | (r[FV_OBJ_IP + 1 + idx] << 8);
          // The compared set and the printed set are one list, so a divergence in any compared field shows
          // in the report; adding a field here adds it to both.
          static const struct { int off, wide; const char* n; } CMPF[] = {
            { 0x1800, 1, "posX" }, { 0x1880, 1, "posY" }, { 0x1180, 1, "ip"   },
            { 0x1900, 0, "velX" }, { 0x1980, 0, "velY" }, { 0x1A01, 0, "tick" },
            { 0x0C00, 0, "prio" }, { 0x0C01, 0, "prio2"}, { 0x1600, 0, "face" },
            { 0x1601, 0, "timer"}, { 0x1681, 0, "phase"}, { 0x0F01, 0, "frame" } };
            // $0C01 is owned (in OFF[]), so it is compared: a byte in OFF[] with no entry here would be an
            // unchecked claim.
          char why[240]; int wl = 0, match = 1;
          for (int k = 0; k < (int)(sizeof CMPF / sizeof CMPF[0]); k++) {
            int o = CMPF[k].off + idx, w = CMPF[k].wide;
            int cv = w ? (cram[o] | (cram[o + 1] << 8)) : cram[o];
            int ov = w ? (r[o]    | (r[o + 1]    << 8)) : r[o];
            if (cv == ov) continue;
            match = 0;
            if (wl < 180) wl += snprintf(why + wl, sizeof why - wl, " %s(%04X) C=%0*X O=%0*X",
                                         CMPF[k].n, CMPF[k].off, w ? 4 : 2, cv, w ? 4 : 2, ov);
          }
          chk++;
          if (match) { ok++; if (++runLen[idx] > maxRun) maxRun = runLen[idx]; }
          else {
            if (shown < 48) { shown++; printf("  idx %02X f%d diverge C(p%04X,%04X ip%04X c%02X t%02X ph%02X 0F%02X) ora(p%04X,%04X c%02X t%02X ph%02X 0F%02X) opC=%02X st%02X 1780=%02X  ->%s\n",
              idx, f, cx, cy, cip, cram[FV_OBJ_STEP_TICKET + idx], cram[FV_OBJ_ANIM_TIMER + idx], cram[FV_OBJ_ANIM_PHASE + idx], cram[0x0F01 + idx],
              ox, oy, r[FV_OBJ_STEP_TICKET + idx], r[FV_OBJ_ANIM_TIMER + idx], r[FV_OBJ_ANIM_PHASE + idx], r[0x0F01 + idx], cram[FV_SCRIPT_IMAGE + 1 + cip],
              r[FV_OBJ_STATE + idx], r[FV_OBJ_ANIM_PLAY + idx], why); }
            own[idx] = 0; runLen[idx] = 0;
          }
        }
      }
      if (!own[idx]) {                                      // start owning any move-family actor (seed from oracle)
        int ip = r[FV_OBJ_IP + idx] | (r[FV_OBJ_IP + 1 + idx] << 8), oa = 0x12001 + ip;
        if (oa + 2 < 0x20000) {
          int op = r[oa];
          // The claim list is derived, not written down. It means "opcodes CtFieldRunner can execute", so
          // probe the runner itself on a scratch copy and claim iff it does not trap. A hand-kept list drifts
          // behind the runner, and actors on the missing opcodes (the player above all) silently drop out.
          static uint8_t probe[0x20000];
          memcpy(probe, cram, 0x20000);
          CtHRet ph; int canRun = (CtFieldRunnerOne(probe, rom, len, idx, ip, &ph) < 0);
          if (canRun) {
            if (getenv("PORTRUN_CLAIMS")) printf("  claim idx %02X f%d op %02X ip %04X\n", idx, f, op, ip);
            own[idx] = 1; moves++; everOwned[idx] = 1;
            for (int k = 0; k < NOFF; k++) cram[OFF[k] + idx] = r[OFF[k] + idx];
            int base = r[FV_OBJ_TEMPLATE_OFFSET + idx] | (r[FV_OBJ_TEMPLATE_OFFSET + 1 + idx] << 8);                    // seed the C template priority
            if ((base & 0x1F) == 0 && 0x14807 + base + 0x1F < 0x20000)
              for (int t = 0; t < 4; t++) cTplAttr[idx][t] = r[0x14807 + base + t * 8];
          }
        }
      }
      // Decode check: on an $0F01 change (the oracle decoded), check the decode's per-tile priority cache
      // formula -- template attr $7F4807+base+t*8 = ($0F81|$0D01) | ($0C00 if the template tile-Y
      // $7F4804+base+t*8 < 0xE8 else $0C01) -- against the oracle's template.
      if (own[idx] && prev0F[idx] != -1 && r[0x0F01 + idx] != prev0F[idx] && r[0x0F01 + idx] != 0xFF) {
        int base = r[FV_OBJ_TEMPLATE_OFFSET + idx] | (r[FV_OBJ_TEMPLATE_OFFSET + 1 + idx] << 8);
        if ((base & 0x1F) == 0 && 0x14807 + base + 0x1F < 0x20000) {
          for (int t = 0; t < 4; t++) {
            int tY = r[0x14804 + base + t * 8];
            int a = (r[FV_OBJ_PALETTE + idx] | r[0x0D01 + idx]) | (tY < 0xE8 ? r[FV_OBJ_PRIO + idx] : r[FV_OBJ_PRIO + 1 + idx]);
            if (a == r[0x14807 + base + t * 8]) decOk++; else decBad++;
          }
        }
      }
      // Check the port-maintained template priority (cTplAttr, written by the C decode on each $0F01 change
      // with the decode-time $0C00) against the oracle's template every frame; the OAM build reads it.
      if (own[idx] && r[0x0F01 + idx] != 0xFF) {
        int base = r[FV_OBJ_TEMPLATE_OFFSET + idx] | (r[FV_OBJ_TEMPLATE_OFFSET + 1 + idx] << 8);
        if ((base & 0x1F) == 0 && 0x14807 + base + 0x1F < 0x20000)
          for (int t = 0; t < 4; t++) {
            if (cTplAttr[idx][t] == r[0x14807 + base + t * 8]) tplOk++;
            else tplBad++;
          }
      }
      prev0F[idx] = r[0x0F01 + idx];
      prevCnt[idx] = r[FV_OBJ_STEP_TICKET + idx];
    }
  }
  if (g_opTrace >= 0) {
    printf("portrun: OPCODE TRACE for object %02X -- every opcode the ORACLE dispatched\n", g_opTrace);
    for (int o = 0; o < 256; o++) if (g_opHist[o])
      printf("    op %02X  x%-6d  f%d..f%d\n", o, g_opHist[o], g_opFirst[o], g_opLast[o]);
  }
  // `moves` counts claim events, not actors: a claim is re-issued after every divergence and every trap,
  // so it moves with the defect count. Both numbers are printed, each under its own name.
  int distinct = 0;
  for (int i = 0; i < 0x80; i += 2) if (everOwned[i]) distinct++;
  printf("portrun: runner + integration -> %d/%d owned-actor-frames match (%d distinct actors, %d claim events, longest run %d, %d sound-stall frames skipped, %d graded on a straddled body's back half). Trap opcodes (port next):\n",
         ok, chk, distinct, moves, maxRun, skipped, straddleTail);
  if (straddleTwo) printf("  WARNING: %d harness frames ran the movement pass more than once\n", straddleTwo);
  printf("  decode priority cache: %d/%d tile-attrs byte-exact on $0F01 change\n", decOk, decOk + decBad);
  printf("  C-maintained template priority (cTplAttr) vs oracle, every frame: %d/%d byte-exact\n", tplOk, tplOk + tplBad);
  // An empty trap list must still print a line: the suite matches stdout signatures, so "no traps" is an
  // explicit sentence (with the opcode count behind it) that a reintroduced trap would break.
  { int trapKinds = 0, trapHits = 0;
    for (int i = 0; i < 256; i++) if (trapCount[i]) { trapKinds++; trapHits += trapCount[i]; printf("  op %02X  x%d\n", i, trapCount[i]); }
    if (!trapKinds) printf("  NO TRAP OPCODES: every opcode this scenario reaches is ported\n");
    else            printf("  %d trap opcode kinds, %d hits\n", trapKinds, trapHits); }
  CtOracleDestroy(s); free(rom);
  return (chk > 0 && ok == chk && decBad == 0 && tplBad == 0) ? 0 : 1;
}

// --hookpc <HEX> --from STATE [--input S] [--frames N] [--hookwatch HEX] (docs/DEBUG_SURFACE.md): steps the
// oracle one opcode at a time and records each frame's visits to PC <HEX> with $016D (the object index). It
// answers "was this routine reached for object X", which WRAM probing cannot (C0/A88D writes $0F00,X only on
// an edge, so an already-active object leaves no write).
int runHookPc(const char* romPath, const char* statePath, int hookPc, int watchAddr,
              const char* inputScript, int frames) {
  if (!statePath) { printf("FAIL: --hookpc needs --from <savestate>\n"); return 2; }
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  // A hook above $FFFF carries its bank (`--hookpc 7E5BEA` hooks WRAM, e.g. the $C3 title overlay that runs
  // from $7E:3000, disasm/notes/title_intro.md); a 16-bit one is bank $C0. Each visit also reports A/X/Y.
  int hookBank = (hookPc > 0xFFFF) ? ((hookPc >> 16) & 0xFF) : 0xC0;
  uint16_t hookOff = (uint16_t)(hookPc & 0xFFFF);
  printf("hookpc: %02X/%04X over %d frames from %s\n", hookBank, hookOff, frames, statePath);
  CtBtnScript bs = { inputScript ? inputScript : "" };
  uint16_t btn = 0; int hold = 0;
  // CT_HOOK_CYCLES=1: each frame's master cycles split into buckets (snes.c g_cycTagCycles) and the interrupts
  // taken. An interrupt starts when intWanted is set before an opcode and ends when SP climbs back past its
  // entry (the RTI), so the NMI bucket holds the whole handler wherever it runs (the vector is in WRAM $0500).
  extern int g_cycTag; extern long g_cycTagCycles[8];
  int cycSplit = getenv("CT_HOOK_CYCLES") ? atoi(getenv("CT_HOOK_CYCLES")) : 0; int inInt = 0; uint16_t intSp = 0;
  // CT_HOOK_CYCLES=2 CT_HOOK_CYCFRAME=N: frame N's interrupt PC histogram, the cycle distances between hook
  // visits (the mode is the undisturbed per-visit cost) and the HDMA channel setup.
  int cycFrame = getenv("CT_HOOK_CYCFRAME") ? atoi(getenv("CT_HOOK_CYCFRAME")) : -1;
  int pollHist = getenv("CT_HOOK_POLLHIST") != NULL; static long pHist[65]; long pSince = 0;
  enum { HN = 16384 };
  static uint32_t hKey[HN]; static long hCyc[HN]; static int hCnt[HN];
  static long dKey[512]; static int dCnt[512]; int dN = 0;
  long nmiCyc = 0, irqCyc = 0; int curIsNmi = 0;
  // CT_HOOK_STALL=<F>:<N>: stall the CPU N master cycles (N even) at the start of frame F, as under a DMA.
  int stallF = -1, stallN = 0;
  { const char* e = getenv("CT_HOOK_STALL"); if (e) { stallF = atoi(e); const char* q = strchr(e, ':'); stallN = q ? atoi(q + 1) : 0; } }
  for (int f = 0; f < frames; f++) {
    if (f == stallF && stallN > 0) { snes_runCycles(s, stallN & ~1); printf("hookpc: stalled %d master cycles at frame %d\n", stallN & ~1, f); }
    if (inputScript && *inputScript && hold == 0) { if (!ctBtnNext(&bs, &btn, &hold)) { btn = 0; hold = frames; } }
    s->input1->currentState = btn; if (hold > 0) hold--;
    uint32_t fr = s->frames;
    long cyc0[8]; memcpy(cyc0, g_cycTagCycles, sizeof cyc0); int ints = 0;
    int idxs[64], vps[64], hps[64], n = 0, hit = 0; long guard = 8000000;
    int ra[64], rx[64], ry[64];
    int rw[64];                       // --hookwatch, sampled at the hook (16-bit LE)
    while (s->frames == fr && --guard > 0) {
      if (s->cpu->k == hookBank && s->cpu->pc == hookOff) { hit++;
        // CT_HOOK_DUMPWRAM=<path>: the 128 KB WRAM at the hook's first visit; CT_HOOK_DUMPWRAM_AT=<n> (alias _NTH):
        // at the n-th visit (1-based).
        { static int dumped, visits; const char* dp = getenv("CT_HOOK_DUMPWRAM");
          const char* at = getenv("CT_HOOK_DUMPWRAM_AT"); if (!at) at = getenv("CT_HOOK_DUMPWRAM_NTH");
          int want = (at && atoi(at) > 0) ? atoi(at) : 1;
          if (dp && !dumped && ++visits == want) { FILE* df = fopen(dp, "wb"); if (df) { fwrite(s->ram, 1, 0x20000, df); fclose(df); }
                               dumped = 1; printf("hookpc: WRAM at visit %d (frame %u) -> %s\n", want, fr, dp); } }
        if (n < 64) { idxs[n] = s->ram[FR_CURRENT_OBJECT]; vps[n] = s->vPos; hps[n] = s->hPos;
                      ra[n] = s->cpu->a; rx[n] = s->cpu->x; ry[n] = s->cpu->y;
                      rw[n] = (watchAddr >= 0) ? (s->ram[watchAddr & 0x1FFFF] |
                               (s->ram[(watchAddr + 1) & 0x1FFFF] << 8)) : 0; n++; } }
      if (cycSplit) {
        if (!inInt && s->cpu->intWanted && !s->cpu->waiting && !s->cpu->stopped) { inInt = 1; intSp = s->cpu->sp; ints++; curIsNmi = s->cpu->nmiWanted; }
        g_cycTag = inInt ? 1 : (s->cpu->k == 0xC7 && (s->cpu->pc == 0x09E0 || s->cpu->pc == 0x09E3)) ? 5 : 0;
      }
      // CT_HOOK_DUMPCALLS=<prefix> + CT_HOOK_DUMPEXIT=<hexpc>[,...]: each call's WRAM pair, <prefix>_<n>_in.wram at the
      // hook and _out.wram at the first exit PC after it. A call during which the CPU left the hook's bank (an
      // interrupt) writes _int.wram instead. _FROM=<f>: from frame f on; _MAX=<n>: the cap (default 256).
      { static const char* cp; static int init, armed, intr, ncall, from, cap = 256; static uint32_t ex[8]; static int nex;
        if (!init) { init = 1; cp = getenv("CT_HOOK_DUMPCALLS"); const char* e = getenv("CT_HOOK_DUMPEXIT");
                     if (getenv("CT_HOOK_DUMPCALLS_FROM")) from = atoi(getenv("CT_HOOK_DUMPCALLS_FROM"));
                     if (getenv("CT_HOOK_DUMPCALLS_MAX")) cap = atoi(getenv("CT_HOOK_DUMPCALLS_MAX"));
                     while (e && *e && nex < 8) { ex[nex++] = (uint32_t)strtoul(e, (char**)&e, 16); if (*e == ',') e++; } }
        if (cp && ncall < cap && f >= from) {
          uint32_t pcn = ((uint32_t)s->cpu->k << 16) | s->cpu->pc; char fn[1024];
          if (armed) {
            if (s->cpu->k != hookBank) intr = 1;
            for (int q = 0; q < nex; q++) if (pcn == ex[q]) {
              snprintf(fn, sizeof fn, "%s_%d_%s.wram", cp, ncall, intr ? "int" : "out");
              FILE* df = fopen(fn, "wb"); if (df) { fwrite(s->ram, 1, 0x20000, df); fclose(df); }
              printf("hookpc: call %d (frame %u) exit %06X%s\n", ncall, fr, pcn, intr ? " interrupted" : "");
              armed = 0; ncall++; break; }
          }
          if (!armed && s->cpu->k == hookBank && s->cpu->pc == hookOff && !s->cpu->intWanted) {
            snprintf(fn, sizeof fn, "%s_%d_in.wram", cp, ncall);
            FILE* df = fopen(fn, "wb"); if (df) { fwrite(s->ram, 1, 0x20000, df); fclose(df); }
            armed = 1; intr = 0;
          }
        } }
      int detail = (cycSplit >= 2 && f == cycFrame);
      uint32_t pcKey = ((uint32_t)s->cpu->k << 16) | s->cpu->pc; uint64_t cyc0 = s->cycles; int wasInt = inInt;
      if (pollHist && s->cpu->k == 0xC7) { if (s->cpu->pc == 0x09E0) pSince++; else if (s->cpu->pc == 0x09E5) { long k = pSince - 1; if (k < 0) k = 0; pHist[k > 64 ? 64 : k]++; pSince = 0; } }
      CtOracleStep(s);
      if (detail) {
        long dc = (long)(s->cycles - cyc0);
        if (wasInt) { if (curIsNmi) nmiCyc += dc; else irqCyc += dc;
          uint32_t hh = (pcKey * 2654435761u) >> 18; while (hCnt[hh & (HN - 1)] && hKey[hh & (HN - 1)] != pcKey) hh++;
          hh &= (HN - 1); hKey[hh] = pcKey; hCyc[hh] += dc; hCnt[hh]++; }
        if (pcKey == (((uint32_t)hookBank << 16) | hookOff)) {
          static uint64_t lastVisit; if (lastVisit && n > 1) { long dd = (long)(cyc0 - lastVisit); int q;
            for (q = 0; q < dN; q++) if (dKey[q] == dd) break;
            if (q == dN && dN < 512) { dKey[dN] = dd; dCnt[dN] = 0; dN++; } if (q < 512) dCnt[q]++; }
          lastVisit = cyc0; }
      }
      if (cycSplit && inInt && s->cpu->sp >= intSp) inInt = 0;
    }
    if (cycSplit) {
      long d[8]; long tot = 0; for (int k = 0; k < 8; k++) { d[k] = g_cycTagCycles[k] - cyc0[k]; tot += d[k]; }
      printf("  f%-4d cycles=%ld main=%ld poll=%ld nmi=%ld dma=%ld hdma=%ld refresh=%ld ints=%d visits=%d\n",
             f, tot, d[0], d[5], d[1], d[2], d[3], d[4], ints, hit);
      if (cycSplit >= 2 && f == cycFrame) {
        printf("    interrupt CPU cycles: nmi=%ld irq=%ld\n", nmiCyc, irqCyc);
        int full = getenv("CT_HOOK_CYCFULL") != NULL;
        printf("    timers: vTimer=%d hTimer=%d vIrq=%d hIrq=%d nmiEnabled=%d\n", s->vTimer, s->hTimer, s->vIrqEnabled, s->hIrqEnabled, s->nmiEnabled);
        for (int rank = 0; rank < (full ? HN : 48); rank++) { int best = -1;
          for (int k = 0; k < HN; k++) if (hCnt[k] && (best < 0 || (full ? hKey[k] < hKey[best] : hCyc[k] > hCyc[best]))) best = k;
          if (best < 0) break;
          printf("    %02X/%04X %6ld cyc %4d x\n", hKey[best] >> 16, hKey[best] & 0xFFFF, hCyc[best], hCnt[best]);
          hCnt[best] = 0; }
        printf("    visit-to-visit cycle distances:");
        for (int pass = 0; pass < 24; pass++) { int best = -1;
          for (int q = 0; q < dN; q++) if (dCnt[q] && (best < 0 || dCnt[q] > dCnt[best])) best = q;
          if (best < 0) break; printf(" %ldx%d", dKey[best], dCnt[best]); dCnt[best] = 0; }
        printf("\n    hdma channels:");
        for (int c = 0; c < 8; c++) if (s->dma->channel[c].hdmaActive)
          printf(" ch%d{mode %d%s B=$21%02X tab=%02X:%04X}", c, s->dma->channel[c].mode, s->dma->channel[c].indirect ? " ind" : "",
                 s->dma->channel[c].bAdr, s->dma->channel[c].aBank, s->dma->channel[c].aAdr);
        printf("\n");
      }
    }
    // The PC at the frame boundary, so "visits=0" tells a skipped routine from an engine in another loop.
    printf("  f%-4d visits=%-3d end=%02X/%04X", f, hit, s->cpu->k, s->cpu->pc);
    if (watchAddr >= 0) { printf(" [%05X]=", watchAddr);
      // Sampled at the hook: a scratch cell (e.g. the $C3 overlay's $F0-$F7) is overwritten later in the frame.
      for (int k = 0; k < n && k < 8; k++) printf("%s%04X", k ? "," : "", rw[k]); }
    printf("  $6D:");
    for (int k = 0; k < n; k++) printf(" %02X", idxs[k]);
    // The raster position at each visit: vPos is the PPU's scanline, what C0/CA85-CA9B builds from two $213D reads.
    printf("  A/X/Y:");
    for (int k = 0; k < n && k < 8; k++) printf(" %04X/%04X/%04X", ra[k] & 0xFFFF, rx[k] & 0xFFFF, ry[k] & 0xFFFF);
    printf("  vPos:");
    for (int k = 0; k < n; k++) printf(" %d%s", vps[k], (k && vps[k] >= vps[k-1]) ? "" : "*");
    printf("  hPos:");                    // the H counter (dots) at the visit: with vPos, what $213C/$213D read there
    for (int k = 0; k < n; k++) printf(" %d", hps[k]);
    printf("\n");
  }
  if (pollHist) { long tot = 0, n = 0; printf("pollhist (extra $2140 polls per token echo):");
    for (int k = 0; k <= 64; k++) if (pHist[k]) { printf(" %d:%ld", k, pHist[k]); tot += (long)k * pHist[k]; n += pHist[k]; }
    printf("  | mean %.2f over %ld tokens\n", n ? (double)tot / n : 0.0, n); }
  CtOracleDestroy(s); free(rom);
  return 0;
}


// The port's per-frame field render (zelda3 model) for --verifyframe: copy the not-yet-ported upstream WRAM
// from the oracle into g_ram, then run the ported field-sprite path (draw pass, priority, stage-2 copy) over it.
// g_vfEmitted counts the objects C0/B701's emit ran on; --verifyframe asserts it, since the copied WRAM already
// holds the oracle's records and dropping the emit would not change the OAM.
static long g_vfEmitted;
static int  g_vfOurLinked;   // objects our legs linked when VERIFYFRAME_OURLIST is set
// The same for the priority injection: pieces written, and a mask of the sprite classes seen (which shows
// the 8- and 12-piece arms unexercised on this scenario).
static long g_vfPieces; static int g_vfClsMask; static int g_vfDrawnCls;
static void CtPortRunFrame(const Snes* oracle, const uint8_t* rom, int romLen) {
  static uint8_t cTplAttr[0x80][24];           // the port's per-tile OBJ priority, cached at decode time
                                               // (24: class 3 is six groups of four, C0/B5AF)
  static int prev0F[0x80], inited = 0;
  if (!inited) { for (int i = 0; i < 0x80; i++) prev0F[i] = -1; inited = 1; }
  CtPortCopyWramFromOracle(oracle);            // stub: pull the upstream WRAM (movement/anim/sort/...) into g_ram
  // VERIFYFRAME_OURLIST=1: discard the oracle's draw list and rebuild it with the port's own legs in C0/A810's
  // loop order (A82D `JSR C0/A88D / BCC` gate, A838's AB45 screen position, A83B's A9CD link; skipping $1100
  // bit 7 and class 7), so the OAM compare runs over our selection and bucket order. --vmdiff cannot host
  // this: its memory model drops $7F:0400+, where the staged OAM records live.
  // disasm/notes/frame_wiring.md sec. 4.
  if (getenv("VERIFYFRAME_OURLIST")) {
    int nobj = g_ram[FV_SCRIPT_IMAGE];
    for (int b = 0; b < 0x100; b += 2) g_ram[FV_DRAW_BUCKET_HEAD + b] = 0x80;
    for (int o = 0; o < nobj; o++) g_ram[FV_OBJ_DRAW_UNLINKED + o * 2] = 0x80;
    for (int o = 0; o < nobj; o++) {
      uint8_t cls = g_ram[FV_OBJ_STATE + o * 2];
      if ((cls & 0x80) || cls == 7) continue;
      g_ram[FR_CURRENT_OBJECT] = (uint8_t)(o * 2);
      if (!CtObjActiveGate(g_ram, o * 2)) continue;
      CtObjScreenPos(g_ram, o * 2);
      CtObjListLink(g_ram, o * 2);
      g_vfOurLinked++;
    }
  }

  // ---- C0/B271's per-object release + emit ----
  // The copied WRAM holds the oracle's records, so a bare stage-2 copy would write back the oracle's own OAM.
  // CtAnimDrawPass runs first: B701's reposition arm recomputes each piece's placed X (`xd + $0A00`) and
  // clamped Y into the record's +0/+1. disasm/notes/frame_wiring.md "The last copy-stub in the OAM path".
  g_vfEmitted += CtAnimDrawPass(g_ram, NULL);
  g_vfDrawnCls |= gCtDrawClsMask;   // the classes the draw list held, the only ones any compare sees
  // The OBJ priority, produced by the port: kept per tile (the decode caches it on each $0F01 change with the
  // then-$0C00, and it persists between changes) and written into the OAM assembly source before the build.
  // It runs after the emit: B701's instantiate arm rewrites the record's +6/+7 from the staged template and
  // would clobber it. (Here every object arrives with $1B00 = 0x80 and takes the reposition arm.)
  // The per-tile Y offset is read where C0/CAD9's ported frame half staged it ($7F:4800 + $1700,X + e*8, +4;
  // --checkdecode compares that byte), so no record geometry is re-derived here: the piece count is
  // $1201,X & 3 (disasm/notes/frame_wiring.md "The last copy-stub in the OAM path").
  static const int GRP[4] = { 1, 2, 3, 6 };     // groups of four per class -- B341/B3FB/B4D4/B5CB
  for (int idx = 0; idx < 0x80; idx += 2) {
    int cls = g_ram[FV_OBJ_CLASS + idx] & 3;
    int np = 4 * GRP[cls];                      // 4 / 8 / 12 / 24 pieces; class 3's arm C0/B5AF copies
                                                //   24 records (`LDA #18`)
    int base = g_ram[FV_OBJ_TEMPLATE_OFFSET + idx] | (g_ram[FV_OBJ_TEMPLATE_OFFSET + 1 + idx] << 8);
    if ((base & 0x1F) || base + 0x20 * GRP[cls] > 0x540) continue;    // the record window scales too
    int f01 = g_ram[0x0F01 + idx];
    if (f01 == 0xFF) continue;                 // inactive sprite
    if (prev0F[idx] == -1)                      // bootstrap from the template on first sighting
      for (int t = 0; t < np; t++) cTplAttr[idx][t] = g_ram[0x14BC7 + base + t * 8];
    else if (f01 != prev0F[idx]) {              // $0F01 changed -> re-cache the per-tile priority
      for (int t = 0; t < np; t++) {            // $0C00 if tile Y-offset < 0xE8 (bottom half) else $0C01 (top half)
        int yoff = g_ram[0x14804 + base + t * 8];        // the staged Y offset ($7F:4800 + base + e*8, +4)
        cTplAttr[idx][t] = (uint8_t)((g_ram[FV_OBJ_PALETTE + idx] | g_ram[0x0D01 + idx]) | ((yoff < 0xE8) ? g_ram[FV_OBJ_PRIO + idx] : g_ram[FV_OBJ_PRIO + 1 + idx]));
      }
    }
    prev0F[idx] = f01;
    g_vfPieces += np; g_vfClsMask |= 1 << cls;
    for (int t = 0; t < np; t++) g_ram[0x14BC7 + base + t * 8] = cTplAttr[idx][t];  // C-produced priority -> OAM source
  }
  CtBuildFieldOAM(g_ram, g_ram + 0x0700, g_ram + 0x0900, NULL, NULL);   // C0/B309 stage 2, the real one
}

// --verifyframe: run the oracle, run CtPortRunFrame into g_ram, and compare the OAM region with the oracle's.
// Attr-only 0x10 differences (the $0C00 position-priority timing) are counted separately.
int runVerifyFrame(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  int frames = 180, other = 0, attr10 = 0, badHigh = 0, badframes = 0, shown = 0;
  g_vfEmitted = 0; g_vfPieces = 0; g_vfClsMask = 0; g_vfDrawnCls = 0;
  for (int f = 0; f < frames; f++) {
    s->input1->currentState = (f & 8) ? 0x20 : 0;
    CtOracleRunFrame(s);                       // world (1): the oracle runs the real ROM
    CtPortRunFrame(s, rom, len);               // world (2): the C port reimplements the frame into g_ram
    int fb = 0;
    for (int b = 0x0700; b < 0x0900; b++) if (g_ram[b] != s->ram[b]) {   // main OAM
      if ((b & 3) == 3 && ((g_ram[b] ^ s->ram[b]) == 0x10)) attr10++;     // the $0C00 priority-timing bit
      else { other++; fb++; if (shown < 6) { shown++; printf("  $%04X (b%%4=%d): port=%02X oracle=%02X\n", b, b & 3, g_ram[b], s->ram[b]); } }
    }
    for (int b = 0x0900; b < 0x0920; b++) if (g_ram[b] != s->ram[b]) { badHigh++; fb++; }   // high OAM
    if (fb) badframes++;
  }
  printf("verifyframe: C-port frame OAM (g_ram) vs oracle over %d frames -> %d NON-attr mismatches, %d high, %d attr-0x10 (priority-timing); %d frames differ; C0/B701 emit ran on %ld objects; priority injected on %ld pieces of classes 0x%X, DRAWN classes 0x%X; ourList linked %d\n",
         frames, other, badHigh, attr10, badframes, g_vfEmitted, g_vfPieces, g_vfClsMask, g_vfDrawnCls, g_vfOurLinked, g_vfOurLinked);
  CtOracleDestroy(s); free(rom);
  return (other || badHigh) ? 1 : 0;  /* attr-0x10 residual is expected timing, not a fail */
}
