// world_run.c - how the world map runs (world_run.h).
#include "world_run.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "load_lengths.h"
#include "world_load.h"
#include "world_cost.h"
#include "plain_post.h"
#include "battle.h"        // CtBattleRom
#include "world_ram.h"
#include "menu_ram.h"
#include "battle_ram.h"
#include "bank7f_ram.h"
#include "ct_owobj.h"

static const struct { uint16_t at, len; } kStash[6] = {
  { 0x0000, 0x00F0 }, { 0x0700, 0x1700 }, { 0xB000, 0x0508 }, { 0x4000, 0x3000 }, { 0x7200, 0x0C00 }, { 0x7E00, 0x0800 } };
void worldStashSave(const uint8_t* wram, uint8_t* stash) {
  for (int k = 0; k < 6; k++) { memcpy(stash, wram + kStash[k].at, kStash[k].len); stash += kStash[k].len; }
}
void worldStashLoad(uint8_t* wram, const uint8_t* stash) {
  for (int k = 0; k < 6; k++) { memcpy(wram + kStash[k].at, stash, kStash[k].len); stash += kStash[k].len; }
}

// The world's own sub-programs cut short by the machine's reset (C0/FF00): the world map (C2/258D), the time gauge (C2/261D), the
// exit's fade (C2/2452), a post's JSL. The next world starts in its free roam, with none of their waits or stashes left.
void worldRunAbandon(CtWorldRun* r) {
  r->mapPh = WORLD_SCREEN_NONE; r->mapT = 0; r->mapEarly = 0;
  r->gaugePh = WORLD_SCREEN_NONE; r->gaugeT = 0; r->gaugeN = 0; r->gaugeEarly = 0; r->gaugeTrip = 0;
  r->exitWait = 0; r->exitOff = 0; r->exit3Pend = 0;
  r->mainStall = 0; r->mainBusy = 0; r->passHold = 0; r->passResume = 0;
  r->vehicleModule = 0; r->eventModule = 0;        // ($027E / $0280, cleared: no module to step out of on the next world)
}

int worldScreensDark(CtWorldRun* r, uint8_t* wr) {
  int dark = 0;
  // The gauge's two NMI-off stretches are frames without an NMI: no pad, no pass, the picture held (black: $1C = 80).
  if (r->gaugePh == WORLD_SCREEN_OPENS || r->gaugePh == WORLD_SCREEN_CLOSES) {
    if (r->gaugeT > 0) { r->gaugeT--; dark = 1; }
    else if (r->gaugePh == WORLD_SCREEN_OPENS) { r->gaugePh = WORLD_SCREEN_ON; r->gaugeN = -r->gaugeEarly; }   // C2/6A91 NMI on: the gauge's first pass
    else if (r->gaugeTrip) {                                        // C2/2681 `TSB $4C` #03, NMI on: the trip goes on
      wr[0x4C] |= 0x03;
      r->gaugePh = WORLD_SCREEN_NONE; r->gaugeTrip = 0;
    } else {                                                       // C2/2671 / 2683: the world's fade-in, NMI on
      CtWorldSpawnVm(wr, 0xC2, 0x2EC4);
      wr[0x4C] |= 0x03;
      r->gaugePh = WORLD_SCREEN_FADE_IN; r->gaugeT = 0x11 + r->gaugeEarly;
    }
  }
  // ...and the world map's (C2/631F's set-up, C2/2C93's rebuild): its NMI comes back on with the work done (C2/63B7 / 260C).
  if (r->mapPh == WORLD_SCREEN_OPENS || r->mapPh == WORLD_SCREEN_CLOSES) {
    if (r->mapT > 0) { r->mapT--; dark = 1; }
    else if (r->mapPh == WORLD_SCREEN_OPENS) r->mapPh = WORLD_SCREEN_ON;
    else { r->mapPh = WORLD_SCREEN_FADE_IN; r->mapT = 0x29 + r->mapEarly; }
  }
  return dark;
}

// C2/0172 `LDA $4C / BIT #01` takes the NMI's full path, where C2/01A6 `BIT #02` DMAs the shadow $7E:0920 to CGRAM and
// C2/01CC `STZ $4C`.
void worldNmiPalette(World* w, int frameNo) {
  uint8_t* const wr = w->wram;
  if (!(wr[0x4C] & 0x01)) return;
  if (wr[0x4C] & 0x02) {
    static int pt = -1; if (pt < 0) { const char* e = getenv("CT_OWPALTRACE"); pt = (e && *e) ? 1 : 0; }
    for (int r = 0; pt && r < 16; r++) {          // CT_OWPALTRACE: each CGRAM row the upload changes
      const uint8_t* S = wr + WR_CGRAM_SHADOW + r * 32;
      int ch = 0;
      for (int c = 0; c < 16; c++) ch |= w->cgw[r * 16 + c] != (uint16_t)(S[c * 2] | (S[c * 2 + 1] << 8));
      if (!ch) continue;
      printf("owpal: f%d row %X =", frameNo, r);
      for (int c = 0; c < 16; c++) printf(" %02X%02X", S[c * 2 + 1], S[c * 2]);
      printf("\n");
    }
    for (int c = 0; c < 256; c++) w->cgw[c] = (uint16_t)(wr[WR_CGRAM_SHADOW + c * 2] | (wr[WR_CGRAM_SHADOW + 1 + c * 2] << 8));
    worldPalRefresh(w, 0, 256);
  }
  wr[0x4C] = 0;
}

void worldPassStream(CtWorldRun* r, World* w, int hasLead) {
  uint8_t* const wr = w->wram;
  if ((wr[WR_EVENT_MODE] != 0 || wr[WR_EVENT_MODE_SEEN] != 0) && wr[WR_LEAD_MODULE] == 0 && hasLead) {
    // An event cell's script ($0280 = 1, world.c obEntryScan): the lead walks its sub-script in its own slot of the pass
    // (C2:345D's second row), and the frame it ends, C2/34F8 there too. The host only flushes what the steppers staged.
    CtWorldStreamFrame(&w->stm, wr, 0, 0);
    r->eventModule = 1;
  } else if (wr[WR_LEAD_MODULE] != 0 && hasLead) {
    // A vehicle's module ($027E 2-5: boarding, riding, stepping out). The lead's handler is then the ROM's own and runs in
    // its slot of the object pass (world.c obLeadModule); so does the Epoch, which scrolls the camera itself (C2/4675).
    // What the host does here is the NMI's half: flush what the steppers staged.
    CtWorldStreamFrame(&w->stm, wr, 0, 0);
    r->vehicleModule = 1;
  } else {
    // Free roam with a lead block: its visit is the pass's, in its slot (owLeadSlotVisit) -- the mover, the camera
    // apply, the pose machine, the trail ring. Without one (a cutscene world, the frame before the bootstrap spawns the lead)
    // nothing walks and nobody stores the party's place. Here, the NMI's half: flush what the steppers staged.
    CtWorldStreamNmi(&w->stm);
  }
}

void worldPassEnd(CtWorldRun* r, uint8_t* wr, int suspended) {
  r->passResume = suspended > 0;
  if (suspended > 0) { r->passHold = suspended - 1; return; }
  CtWorldOamBuild(wr);
  wr[0x4C] |= 0x01;                             // C2/033B: the pass is complete, the next NMI may upload
}

#define CT_OW_631F_REST 20366238L
static uint8_t owMapStash[0xF0 + 0x1000];       // $0000-00EF and the object array, under the map of the world
// The black frames of one of those screens, opening or closing over a world; *early: the NMI comes inside the last vblank.
static int screenLoad(const char* kind, const World* w, int haveWorld, int frameNo, long cyc, int* early) {
  const int own = owNmiOffFrames(cyc, early);
  return loadLength(kind, haveWorld ? w->world : 0, frameNo, own, early, cyc);
}
// The time gauge ($027C = 8, C2/261D) and the map of the world ($027C = 6, C2/258D): once a pass, after the objects.
void worldScreensPass(CtWorldRun* r, World* w, CtAssets* a, int haveWorld, uint8_t* stash, int frameNo) {
  uint8_t* const wr = w->wram;
  if (r->gaugePh == WORLD_SCREEN_NONE && wr[MR_WORLD_LOOP_STATE] == 0x08) {                        // C2/261D: the fade object, then 18 NMIs
    CtWorldSpawnVm(wr, 0xC2, 0x2EC1);
    r->gaugePh = WORLD_SCREEN_FADE_OUT; r->gaugeT = 0x12;
  } else if (r->gaugePh == WORLD_SCREEN_FADE_OUT && --r->gaugeT == 0) {
    // C2/2634-2658, NMI off: the song's stop (`$1E00 = 82`, JSL C7/0004), C2/2E23's stash, C2/6A34 up to its NMI on.
    // Priced as the ROM's (the rule's NMI-off stretch from phase 0): the stash's 0x60F8 bytes at 46 master cycles, then
    // C2/26A8 524,674 and C2/7389 2,248,948 (measured with `--callrom` from the gauge's own state, saves/epoch_re: f28,
    // refresh excluded): 3,915,526 cycles, 11 frames.
    wr[BR_SOUND_CMD] = 0x82; wr[BR_SOUND_CMD + 1] = 0x00; wr[BR_SOUND_CMD + 2] = 0xFF;
    CtPlainPost(wr);
    worldStashSave(wr, stash);
    CtWorldGaugeEnter(wr, w->vram);
    const long cyc = WORLD_STASH_CYCLES + 524674L + 2248948L;
    r->gaugePh = WORLD_SCREEN_OPENS; r->gaugeT = screenLoad("gauge", w, haveWorld, frameNo, cyc, &r->gaugeEarly);
    if (getenv("CT_OWGAUGETRACE")) printf("owgauge: f%d load, %ld cycles = %d frame(s)\n", frameNo, cyc, r->gaugeT);
  } else if (r->gaugePh == WORLD_SCREEN_ON) {
    // C2/6A96 `LDX #0012 / JSR C2/0454`, then C2/6A9C `JSR C2/046E / LDA $027C / CMP #08`: the first look is after the
    // 19th NMI; once `$027C` has moved, C2/6AA6's fade-out script and 18 NMIs.
    if (++r->gaugeN >= 19 && wr[MR_WORLD_LOOP_STATE] != 0x08) { CtWorldGaugeLeave(wr); r->gaugePh = WORLD_SCREEN_FADES; r->gaugeT = 0x12; }
  } else if (r->gaugePh == WORLD_SCREEN_FADES && --r->gaugeT == 0) {
    // C2/6AB4 `$1E = 09`, NMI off; C2/2665 -> C2/2E72 (the six blocks back), C2/03EF; unless the trip set `$7F01F4 & 0A`
    // or `$7F01F5 & 02`, C2/2C93 rebuilds the world: the stash's bytes at 46 cycles, then owRebuildCycles.
    wr[0x1E] = 0x09;
    worldStashLoad(wr, stash);
    worldUploadQueueEmpty(wr);
    // C2/265E-266C: with `$7F01F4 & 0A` or `$7F01F5 & 02` (the Epoch's trip: $7F01F5 bit 1 is set by the time the gauge
    // returns on another era) the ROM branches to C2/2681 -- no C2/2C93, no C2:2EC4 fade-in, no 0x11 NMIs, no
    // `$027C = 1`: only `LDA #03 / TSB $4C` and the NMI back on, the trip's `$027C = 7` kept for the Epoch's state 6.
    r->gaugeTrip = (wr[B7_IMAGE(B7_WORLD_FLAGS_4)] & 0x0A) || (wr[B7_IMAGE(B7_WORLD_FLAGS_5)] & 0x02);
    if (haveWorld && !r->gaugeTrip) { worldReloadMenuScratch(a, w); worldReloadVram(a, w); }
    const long cyc = WORLD_STASH_CYCLES + (r->gaugeTrip ? 0 : owRebuildCycles(haveWorld ? w->world : 0) + owBlackOmenCyc(w));
    r->gaugePh = WORLD_SCREEN_CLOSES; r->gaugeT = screenLoad(r->gaugeTrip ? "gauge-trip" : "gauge-back", w, haveWorld, frameNo, cyc, &r->gaugeEarly);
    if (getenv("CT_OWGAUGETRACE")) printf("owgauge: f%d return, %ld cycles = %d frame(s)\n", frameNo, cyc, r->gaugeT);
  } else if (r->gaugePh == WORLD_SCREEN_FADE_IN && --r->gaugeT == 0) {
    wr[MR_WORLD_LOOP_STATE] = 0x01; r->gaugePh = WORLD_SCREEN_NONE;                               // C2/26A0 `LDA #01 / STA $027C`
  }
  // ...and for the world map (C2/258D).
  if (r->gaugePh == WORLD_SCREEN_NONE && r->mapPh == WORLD_SCREEN_NONE && wr[MR_WORLD_LOOP_STATE] == 0x06) {        // C2/2591: the mosaic and fade object, 34 NMIs
    CtWorldSpawnVm(wr, 0xC2, 0x2EC7);
    r->mapPh = WORLD_SCREEN_FADE_OUT; r->mapT = 0x22;
  } else if (r->mapPh == WORLD_SCREEN_FADE_OUT && --r->mapT == 0) {
    // C2/25A4-25CF, NMI off: HDMA off (`$4A = 0`), $0000-00EF and the object array $0B30-1B2F stashed in $7F (MVN),
    // C2/631F up to its NMI on. Priced as the ROM's: the MVNs' 0x10F0 bytes at 46 master cycles, C2/27DE's seven
    // decompressions (owMapLzCycles) and the rest of C2/631F as measured (ow_world_map.md).
    wr[0x4A] = 0;
    memcpy(owMapStash, wr, 0xF0); memcpy(owMapStash + 0xF0, wr + OWOBJ_BASE, 0x1000);
    CtWorldMapEnter(wr, w->vram);
    long rl0 = 0; const uint8_t* rom0 = CtBattleRom(&rl0);
    long cyc = (long)sizeof owMapStash * 46 + owMapLzCycles(rom0, (size_t)rl0, haveWorld ? w->world : 0) + CT_OW_631F_REST;
    r->mapPh = WORLD_SCREEN_OPENS; r->mapT = screenLoad("map", w, haveWorld, frameNo, cyc, &r->mapEarly);
    if (getenv("CT_OWGAUGETRACE")) printf("owmap: f%d load, %ld cycles = %d frame(s)\n", frameNo, cyc, r->mapT);
  } else if (r->mapPh == WORLD_SCREEN_ON) {
    if (wr[MR_WORLD_LOOP_STATE] != 0x06) { r->mapPh = WORLD_SCREEN_FADES; r->mapT = 0x11; }          // C2/63BA-63C7: a look after every NMI, then 17
  } else if (r->mapPh == WORLD_SCREEN_FADES && --r->mapT == 0) {
    // C2/63CA `$1E = 09`, `$2101 = 60`, NMI and HDMA off; C2/25D2-25F3: the two blocks back, C2/03EF, C2/2C93 (the world
    // rebuilt); C2:2ED0 the way back, `$1B58` -> `INC $1B59`, `TSB $4C #03`, the NMI on. Priced: the MVNs, owRebuildCycles.
    wr[0x1E] = 0x09; wr[0x4A] = 0;
    memcpy(wr, owMapStash, 0xF0); memcpy(wr + OWOBJ_BASE, owMapStash + 0xF0, 0x1000);
    worldUploadQueueEmpty(wr);
    if (haveWorld) { worldReloadMenuScratch(a, w); worldReloadVram(a, w); }
    CtWorldSpawnVm(wr, 0xC2, 0x2ED0);
    if (wr[WR_PLACE_NAME_ID]) wr[WR_PLACE_NAME_REDRAW]++;
    wr[0x4C] |= 0x03;
    long cyc = (long)sizeof owMapStash * 46 + (owRebuildCycles(haveWorld ? w->world : 0) + owBlackOmenCyc(w));
    r->mapPh = WORLD_SCREEN_CLOSES; r->mapT = screenLoad("map-back", w, haveWorld, frameNo, cyc, &r->mapEarly);
    if (getenv("CT_OWGAUGETRACE")) printf("owmap: f%d return, %ld cycles = %d frame(s)\n", frameNo, cyc, r->mapT);
  } else if (r->mapPh == WORLD_SCREEN_FADE_IN && --r->mapT == 0) {
    wr[MR_WORLD_LOOP_STATE] = 0x01; r->mapPh = WORLD_SCREEN_NONE;                                 // C2/2615 `LDA #01 / STA $027C`
  }
}

int worldExitTake(CtWorldRun* r, uint8_t* wr, int fading, int* entrance) {
  // State 3's eighteenth NMI has run: C2/246C-24D2 make the location change (op $05's stores, without its $027C
  // request) and fall into state 2's code.
  *entrance = 0;
  if (r->exitWait > 0 && --r->exitWait == 0) { CtWorldLocationStores(wr, wr + WR_ENTRANCE_REC + r->exitOff + 2); *entrance = 1; }
  if ((wr[MR_WORLD_LOOP_STATE] != 2 && !*entrance) || fading) return -1;
  // C2/24E0 JSR C2/26F0 (state 2, every exit into a location, op $05's and an entrance's alike): `LDX #1BA7 /
  // LDY #01F0 / LDA #000F / MVN $7F,$00`, the world's flag block back to the story page, the reverse of the
  // load's C2/26D6. The world's scripts write the block, not the page (the ferry's crossing clears its
  // direction bit at $1BA7, C2:12FC), and only this copy takes it to $7F:01F0.
  memcpy(wr + B7_IMAGE(B7_WORLD_FLAGS), wr + WR_STORY_FLAGS, 16);
  return wr[MR_FIELD_LOCATION] | (wr[MR_FIELD_LOCATION + 1] << 8);
}

void worldEntranceTake(CtWorldRun* r, uint8_t* wr, int fading, int wanted) {
  // $1B32 has one per-frame writer, the entrance scanner (class $3264, C2/3264: the cell of $0283/$0285 through
  // C2/32CD, forced to $FFFF while $0282 bit 1 is clear), spawned on the interactive branch only. With no scanner the
  // latch keeps the world load's value (C2/2C44 `LDX #FFFF / STX $1B32`; $1B58 likewise, C2/2C32 `STZ $1B58`, C2/3349
  // -> C2/6263 its only writer); with one, C2/35E5 reads what it wrote. The scanner only looks when `$0282` bit 0 says
  // the lead arrived (C2/3550, C2/375F: CtWorldLeadArrive). overworld.md.
  const uint16_t owEntrance = (uint16_t)(wr[WR_ENTRANCE_REC_OFFSET] | (wr[WR_ENTRANCE_REC_OFFSET + 1] << 8));
  if (r->enterCd > 0) r->enterCd--;
  else if (wanted && !r->vehicleModule && !r->eventModule && owEntrance != 0xFFFF && !fading && !r->exitWait && !r->exit3Pend) {   // enter the location (C2/35E5)
    // The request is the lead's alone (C2/3577 -> C2/35E5, on his input frame, phase 1); C2/35EC is the only `LDA #03 /
    // STA $027C` of bank C2, and the step C2/36ED reads no pad. The main loop's state 3 is the whole exit (C2/2402):
    // C2/2452 a VM object on $C2:2EC1 (`28 01 52`, fade out), C2/245C eighteen NMIs (`LDX #0012 / JSR C2/0346`),
    // C2/246C-24D2 the return and the destination from the entrance record (C2/1100's body over `$7E:7E03,X`), then
    // state 2 (C2/24D5, JML $C0:0000). Measured on playthrough leg 107: playthrough_leg_ledger.md.
    CtWorldEntry en;
    if (CtWorldEntryDecode(wr, owEntrance, &en) && en.destLoc == OW_ENTRY_EVENT)
      CtWorldEntryEvent(wr, owEntrance);                      // C2/2412 CMP #01FF: no exit, a script of this world's
    else if (CtWorldEntryDecode(wr, owEntrance, &en) && en.destLoc < 0x1F0) {
      wr[MR_WORLD_LOOP_STATE] = 3;
      if (r->mainStall > 0) r->exit3Pend = owEntrance + 1;        // (the main loop is in a post's JSL: state 3 waits)
      else { CtWorldSpawnVm(wr, 0xC2, 0x2EC1); r->exitWait = 18; r->exitOff = owEntrance; }
    }
  }
  if (r->exit3Pend && r->mainStall == 0) {                // the JSL is back: state 3's body (C2/2452-245C)
    CtWorldSpawnVm(wr, 0xC2, 0x2EC1); r->exitWait = 18; r->exitOff = r->exit3Pend - 1; r->exit3Pend = 0;
  }
}
