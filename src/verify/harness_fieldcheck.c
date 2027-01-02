// The field's player, collision and mover checks (--checkjoy ... --checksort): the port's routines against the oracle's, frame by frame. Moved out of main.c unchanged (docs/ROADMAP.md D8; the modes are listed in docs/DEBUG_SURFACE.md).
#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>
#include "field_ops.h"
#include "ct_cpu_infra.h"
#include "dma.h"
#include "ct_shadow.h"
#include "oam.h"
#include "room_map.h"   // CtActorScreenCoords
#include "move.h"
#include "player.h"
#include "collision.h"
#include "world.h"
#include "statehandler.h"
#include "harness_drive.h"
#include "harness_util.h"
#include "harness_fieldcheck.h"
#include "field_ram.h"
#include "field_vm.h"
#include "menu_ram.h"
#include "battle_ram.h"

// The per-frame joypad read: the controller's word `held` (serial order: B 0x01, Y 0x02, Select 0x04, Start 0x08, Up 0x10,
// Down 0x20, Left 0x40, Right 0x80, A 0x100, X 0x200, L 0x400, R 0x800) as the auto-joypad hands it to $4218 / $4219, then the
// game's own latch C2/84F0 + C2/8545 (player.c CtJoypadPoll). $00F2/$00F3 hold the previous frame's values on entry.
static void CtReadJoypad(uint8_t* ram, uint16_t held) { CtJoypadPoll(ram, CtJoypadPort(held)); }
// --checkjoy: the joypad-read handler (CtReadJoypad, C2/8500 + the C2/8545 remap) against the oracle.
// Each frame: snapshot the pre-frame WRAM (the previous $F2 as prev-held + the remap masks $2993-$299A),
// inject a swept held-button word, run the oracle, then run CtReadJoypad on the copy with the same word and
// diff $F0/$F2/$F3/$FE (the core read) and $F6/$F7 (the remap). The sweep cycles the 12 single buttons and
// a few combos.
int runCheckJoy(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  static const uint16_t held[] = { 0x000, 0x001, 0x002, 0x004, 0x008, 0x010, 0x020, 0x040, 0x080,
                                   0x100, 0x200, 0x400, 0x800, 0x110, 0x011, 0x0C0, 0x030, 0x180, 0x208 };
  int NH = (int)(sizeof(held) / sizeof(held[0]));
  static const int FLD[6] = { 0xF0, 0xF2, 0xF3, 0xFE, 0xF6, 0xF7 };
  static uint8_t copy[0x20000];
  int frames = 240, shown = 0, fok[6] = { 0 }, fbad[6] = { 0 };
  // The SNES input is pipelined one frame: currentState set before a frame is latched at that frame's
  // vblank and read by the next frame's main loop, so the oracle's joypad bytes after frame f reflect the
  // currentState set before frame f-1. Prime with 0, then check against the previous held word.
  uint16_t prevH = 0;
  s->input1->currentState = 0; CtOracleRunFrame(s);
  for (int f = 0; f < frames; f++) {
    uint16_t h = held[f % NH];
    memcpy(copy, s->ram, 0x20000);             // pre-frame: the prev-held $F2 + the live remap masks
    s->input1->currentState = h;
    CtOracleRunFrame(s);                         // the oracle's C2/8500+8545 run inside the frame
    const uint8_t* r = s->ram;
    CtReadJoypad(copy, prevH);                   // the oracle's read this frame reflects the previous held word
    prevH = h;
    for (int i = 0; i < 6; i++) {
      if (copy[FLD[i]] == r[FLD[i]]) fok[i]++;
      else { fbad[i]++; if (shown < 14) { shown++; printf("  f%3d held=%03X $%02X: port=%02X oracle=%02X\n", f, h, FLD[i], copy[FLD[i]], r[FLD[i]]); } }
    }
  }
  int okAll = 0, badAll = 0;
  for (int i = 0; i < 6; i++) { okAll += fok[i]; badAll += fbad[i]; }
  printf("checkjoy: CtReadJoypad vs oracle over %d frames -> %d/%d byte-exact\n", frames, okAll, okAll + badAll);
  printf("  per field:  $F0 %d/%d  $F2 %d/%d  $F3 %d/%d  $FE %d/%d  $F6 %d/%d  $F7 %d/%d\n",
         fok[0], fok[0] + fbad[0], fok[1], fok[1] + fbad[1], fok[2], fok[2] + fbad[2],
         fok[3], fok[3] + fbad[3], fok[4], fok[4] + fbad[4], fok[5], fok[5] + fbad[5]);
  CtOracleDestroy(s); free(rom);
  return badAll ? 1 : 0;
}

// Probe: after ctDriveScript, hold a d-pad direction and report which actors respond, i.e. whether the
// game reached a controllable state and which actor slot is the player. An actor whose world position
// tracks the held direction is the input-driven player; if none moves, the current script state is not
// controllable (a cutscene) and a different input path is needed.
int runFindPlayer(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  const uint8_t* r = s->ram;
  for (int f = 0; f < 180; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }      // settle into Crono's room
  // Find the controllable player: the actor whose world pos tracks each held direction. Test all 4.
  static const struct { uint16_t b; const char* n; } D[4] = { {0x10,"Up"}, {0x20,"Down"}, {0x40,"Left"}, {0x80,"Right"} };
  printf("findplayer: in Crono's room.  $99=%02X $97=%02X. idx02's response to each held direction:\n", r[0x0099], r[0x0097]);
  for (int d = 0; d < 4; d++) {
    int px = r[MR_FIELD_OBJ_X + 2] | (r[MR_FIELD_OBJ_X + 1 + 2] << 8), py = r[MR_FIELD_OBJ_Y + 2] | (r[MR_FIELD_OBJ_Y + 1 + 2] << 8);
    for (int f = 0; f < 48; f++) { s->input1->currentState = D[d].b; CtOracleRunFrame(s); }
    int nx = r[MR_FIELD_OBJ_X + 2] | (r[MR_FIELD_OBJ_X + 1 + 2] << 8), ny = r[MR_FIELD_OBJ_Y + 2] | (r[MR_FIELD_OBJ_Y + 1 + 2] << 8);
    int ip = r[FV_OBJ_IP + 2] | (r[FV_OBJ_IP + 1 + 2] << 8), op = (0x12001 + ip < 0x20000) ? r[FV_SCRIPT_IMAGE + 1 + ip] : 0;
    printf("  hold %-5s -> idx02 dpos=(%+5d,%+5d) face$1600=%02X $EE=%02X vel=(%+d,%+d) op=%02X $0F01=%02X\n",
           D[d].n, nx - px, ny - py, r[FV_OBJ_FACING + 2], r[0x00EE], (int8_t)r[FV_OBJ_VEL_X + 2], (int8_t)r[FV_OBJ_VEL_Y + 2], op, r[0x0F01 + 2]);
    for (int f = 0; f < 24; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }      // release + settle
  }
  CtOracleDestroy(s); free(rom);
  return 0;
}

// Probe: drive to Crono's room, settle, then cycle the d-pad and watch the player's (idx 02) movement
// state per opcode, printing the writer PC (the opcode about to run) each time a watched byte changes.
// Shows which routine sets the player's velocity/facing/heading/counter from input.
int runWatchWrite(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  for (int f = 0; f < 180; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }   // settle
  static const struct { int a; const char* n; } W[] = {
    { 0x1D2A, "seedX$1D2A" }, { 0x1D2B, "seedY$1D2B" }, { 0x1D2E, "accX$1D2E" }, { 0x1D30, "accY$1D30" },
    { 0x1D32, "velX$1D32" }, { 0x1D33, "velY$1D33" }, { 0x1902, "appX$1902" } };
  int NW = (int)(sizeof(W) / sizeof(W[0]));
  uint8_t prev[16]; for (int i = 0; i < NW; i++) prev[i] = s->ram[W[i].a];
  // cycle Right(0x80) -> Down(0x20) -> Left(0x40) -> Up(0x10), ~40 frames each, watching per opcode
  static const uint16_t dirs[4] = { 0x80, 0x20, 0x40, 0x10 };
  printf("watchwrite: cycling d-pad; WRITER PC each time a player(idx02) movement byte changes:\n");
  int shown = 0;
  for (int d = 0; d < 4 && shown < 160; d++) {
    printf(" -- hold dir bit %02X --\n", dirs[d]);
    s->input1->currentState = dirs[d];
    for (long op = 0; op < 700000L && shown < 160; op++) {  // ~40-50 frames of opcodes per direction
      const Cpu* c = s->cpu; int k = c->k, pc = c->pc;      // the opcode about to run = the writer
      CtOracleStep(s);
      for (int i = 0; i < NW; i++) {
        uint8_t v = s->ram[W[i].a];
        if (v != prev[i]) { printf("  %s %02X->%02X  @ %02X/%04X\n", W[i].n, prev[i], v, k, pc); prev[i] = v; if (++shown >= 160) break; }
      }
    }
  }
  CtOracleDestroy(s); free(rom);
  return 0;
}

// --checkcollide: CtCollisionShapeDecode (C0/9AD3) against the oracle. The decoder is a pure leaf ($9AD3..
// $9BF4, ending in RTS). Each time the oracle is about to run it, snapshot the WRAM (its inputs
// $1D58/$5A/$5C + $1D66/$1D68 are set by the preceding prop fetch), run the port over the snapshot,
// single-step the oracle until it returns and diff the outputs ($1D5E/$60/$6A/$6C/$6E/$6F + the conveyor's
// $1D30). The player walks in all four directions to cover many tiles, sub-positions and shapes.
int runCheckCollide(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  for (int f = 0; f < 180; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }   // settle
  static uint8_t work[0x20000];
  static const int OUT[7] = { 0x1D5E, 0x1D60, 0x1D6A, 0x1D6C, 0x1D6E, 0x1D6F, 0x1D30 };
  static const char* OUTN[7] = { "5E", "60", "6A", "6C", "6E", "6F", "30" };
  static const uint16_t dirs[8] = { 0x10, 0x20, 0x40, 0x80, 0x90, 0x60, 0xA0, 0x50 };   // incl diagonals
  int calls = 0, ok = 0, bad = 0, shown = 0;
  int shapeHist[64]; for (int i = 0; i < 64; i++) shapeHist[i] = 0;
  long budget = 30000000L;
  for (int phase = 0; phase < 8 && budget > 0; phase++) {
    s->input1->currentState = dirs[phase];
    int held = 0;
    while (held < 600000 && budget-- > 0) {                 // ~hold this direction a while
      const Cpu* c = s->cpu; int k = c->k, pc = c->pc;
      held++;
      if (k == 0xC0 && pc == 0x9AD3) {                       // about to run the shape decoder
        memcpy(work, s->ram, 0x20000);                       // snapshot the oracle's inputs
        CtCollisionShapeDecode(work);                        // run the C port over them
        long g2 = 1000;                                      // step the oracle through 9AD3 to its RTS
        do { CtOracleStep(s); budget--; } while (--g2 > 0 &&
              s->cpu->k == 0xC0 && s->cpu->pc >= 0x9AD3 && s->cpu->pc <= 0x9BF4);
        calls++;
        shapeHist[(work[FR_PROBE_CELL_PROP0] & 0xFC) >> 2]++;             // distribution of shapes actually decoded
        int mism = 0;
        for (int i = 0; i < 7; i++) if (work[OUT[i]] != s->ram[OUT[i]]) mism = 1;
        if (!mism) ok++;
        else {
          bad++;
          if (shown < 12) {
            shown++;
            printf("  MISMATCH #%d inputs b0=%02X b1=%02X b2=%02X $66=%02X $68=%02X:",
                   calls, work[FR_PROBE_CELL_PROP0], work[0x1D5A], work[0x1D5C], work[0x1D66], work[0x1D68]);
            for (int i = 0; i < 7; i++)
              if (work[OUT[i]] != s->ram[OUT[i]]) printf(" $%s C=%02X ora=%02X", OUTN[i], work[OUT[i]], s->ram[OUT[i]]);
            printf("\n");
          }
        }
        continue;
      }
      CtOracleStep(s); budget--;
    }
  }
  printf("checkcollide: CtCollisionShapeDecode (C0/9AD3) vs oracle -> %d/%d byte-exact (%d decodes, %d mismatch)\n",
         ok, calls, calls, bad);
  printf("  shape coverage:");
  for (int i = 0; i < 64; i++) if (shapeHist[i]) printf(" s%d=%d", i, shapeHist[i]);
  printf("\n");
  CtOracleDestroy(s); free(rom);
  return bad ? 1 : 0;
}

// --checkclamp: CtPlayerCollide (the C0/8A6D dispatch + directional handlers) in situ against the
// oracle's 8A6D while walking. Hook 8A6D entry, run the port on the snapshot, step the oracle through 8A6D
// and diff the net velocity clamp $1D2E/$1D2F/$1D30/$1D31, split cardinal (one axis zero) vs diagonal.
// It reaches only what the walk hits; --sweepclamp covers all eight arms.
int runCheckClamp(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  for (int f = 0; f < 180; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  static uint8_t work[0x20000];
  static const uint16_t dirs[8] = { 0x10, 0x20, 0x40, 0x80, 0x90, 0x60, 0xA0, 0x50 };
  int cOk = 0, cTot = 0, dOk = 0, dTot = 0, shown = 0, lost = 0;
  long budget = 40000000L;
  for (int phase = 0; phase < 8 && budget > 0; phase++) {
    s->input1->currentState = dirs[phase];
    int held = 0;
    while (held < 500000 && budget > 0) {
      const Cpu* c = s->cpu; int k = c->k, pc = c->pc;
      held++; budget--;
      if (k == 0xC0 && pc == 0x8A6D) {
        uint8_t* r = s->ram;
        uint16_t sp = c->sp;
        uint16_t ra = (uint16_t)((r[sp + 1] | (r[sp + 2] << 8)) + 1);
        int vx = (int8_t)r[FR_LEAD_VEL_REQ_X], vy = (int8_t)r[FR_LEAD_VEL_REQ_Y];
        int diag = (vx != 0 && vy != 0);
        memcpy(work, r, 0x20000);
        CtPlayerCollide(work);
        long g = 8000;
        while (--g > 0 && !(s->cpu->k == 0xC0 && s->cpu->pc == ra)) { CtOracleStep(s); budget--; }
        if (g <= 0) { lost++; continue; }
        int mism = (work[FR_LEAD_VEL_REQ_X] != s->ram[FR_LEAD_VEL_REQ_X] || work[0x1D2F] != s->ram[0x1D2F]
                 || work[FR_LEAD_VEL_REQ_Y] != s->ram[FR_LEAD_VEL_REQ_Y] || work[0x1D31] != s->ram[0x1D31]);
        if (diag) { dTot++; if (!mism) dOk++; }
        else {
          cTot++;
          if (!mism) cOk++;
          else if (shown < 14) { shown++; printf("  CARDINAL mism vIn=(%d,%d): C $2E=%02X$2F=%02X $30=%02X$31=%02X  ora $2E=%02X$2F=%02X $30=%02X$31=%02X\n",
            vx, vy, work[FR_LEAD_VEL_REQ_X], work[0x1D2F], work[FR_LEAD_VEL_REQ_Y], work[0x1D31], s->ram[FR_LEAD_VEL_REQ_X], s->ram[0x1D2F], s->ram[FR_LEAD_VEL_REQ_Y], s->ram[0x1D31]); }
        }
        continue;
      }
      CtOracleStep(s);
    }
    for (int f = 0; f < 24; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  }
  printf("checkclamp: CtPlayerCollide vs oracle C0/8A6D -> cardinal %d/%d, diagonal %d/%d byte-exact (%d lost)\n",
         cOk, cTot, dOk, dTot, lost);
  CtOracleDestroy(s); free(rom);
  return (cOk != cTot || dOk != dTot) ? 1 : 0;
}

// --checkactor: CtCollisionActorBlock (C0/9923) in situ against the oracle's actor-proximity probe while
// walking. Hook 9923 entry, run the port on the snapshot, step the oracle to its RTS and compare the
// return with the oracle's carry (SEC = blocked).
int runCheckActor(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  for (int f = 0; f < 180; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  static uint8_t work[0x20000];
  static const uint16_t dirs[8] = { 0x10, 0x20, 0x40, 0x80, 0x90, 0x60, 0xA0, 0x50 };
  int probes = 0, ok = 0, bad = 0, blk = 0, shown = 0, lost = 0;
  long budget = 40000000L;
  for (int phase = 0; phase < 8 && budget > 0; phase++) {
    s->input1->currentState = dirs[phase];
    int held = 0;
    while (held < 500000 && budget > 0) {
      const Cpu* c = s->cpu; int k = c->k, pc = c->pc;
      held++; budget--;
      if (k == 0xC0 && pc == 0x9923) {
        uint8_t* r = s->ram;
        uint16_t sp = c->sp;
        uint16_t ra = (uint16_t)((r[sp + 1] | (r[sp + 2] << 8)) + 1);
        memcpy(work, r, 0x20000);
        int my = CtCollisionActorBlock(work);
        long g = 6000;
        while (--g > 0 && !(s->cpu->k == 0xC0 && s->cpu->pc == ra)) { CtOracleStep(s); budget--; }
        if (g <= 0) { lost++; continue; }
        int orc = s->cpu->c ? 1 : 0;
        probes++; if (orc) blk++;
        if (my == orc) ok++;
        else { bad++; if (shown < 12) { shown++; printf("  ACTOR mism: C=%d oracle=%d ($66=%02X%02X $68=%02X%02X $7F2000=%02X $019B=%02X)\n",
          my, orc, work[0x1D67], work[0x1D66], work[0x1D69], work[0x1D68], work[FV_SCRIPT_IMAGE], work[FV_PARTY_MEMBER3]); } }
        continue;
      }
      CtOracleStep(s);
    }
    for (int f = 0; f < 24; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  }
  printf("checkactor: CtCollisionActorBlock vs oracle C0/9923 -> %d/%d byte-exact (%d probes, %d blocked, %d lost)\n",
         ok, probes, probes, blk, lost);
  CtOracleDestroy(s); free(rom);
  return (probes && ok != probes) ? 1 : 0;
}

// --checkcommit: CtCollisionCommit (C0/9C5C) in situ against the oracle's per-axis commit while walking.
// At each 9C5C entry (inputs $1D62/$1D64 base + $1D2E/$1D30 velocity + sign bytes set by the handler),
// snapshot the WRAM, run the port, step the oracle through 9C5C to its RTS, and diff the velocity
// accumulators ($1D2E/$2F/$30/$31), the player plane $0155, the player OBJ priority $0C00/$0C01[$0197],
// the conveyor seed $1D2A/$1D2B and $1D34. The 9CA1 trigger side-state is not compared.
int runCheckCommit(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  for (int f = 0; f < 180; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }   // settle
  static uint8_t work[0x20000];
  static const uint16_t dirs[8] = { 0x10, 0x20, 0x40, 0x80, 0x90, 0x60, 0xA0, 0x50 };
  int commits = 0, ok = 0, bad = 0, shown = 0, lost = 0;
  long budget = 40000000L;
  for (int phase = 0; phase < 8 && budget > 0; phase++) {
    s->input1->currentState = dirs[phase];
    int held = 0;
    while (held < 500000 && budget > 0) {
      const Cpu* c = s->cpu; int k = c->k, pc = c->pc;
      held++; budget--;
      if (k == 0xC0 && pc == 0x9C5C) {
        uint8_t* r = s->ram;
        uint16_t sp = c->sp;
        uint16_t ra = (uint16_t)((r[sp + 1] | (r[sp + 2] << 8)) + 1);
        uint8_t px = r[FV_PARTY_LEAD];
        memcpy(work, r, 0x20000);
        CtCollisionCommit(work);
        long g = 4000;
        while (--g > 0 && !(s->cpu->k == 0xC0 && s->cpu->pc == ra)) { CtOracleStep(s); budget--; }
        if (g <= 0) { lost++; continue; }
        commits++;
        int cmp[10], A[10], B[10], n = 0;
        int addr[10] = { 0x1D2E, 0x1D2F, 0x1D30, 0x1D31, 0x0155, 0x0C00 + px, 0x0C01 + px, 0x1D2A, 0x1D2B, 0x1D34 };
        const char* nm[10] = { "2E", "2F", "30", "31", "0155", "0C00", "0C01", "2A", "2B", "34" };
        int mism = 0;
        for (int i = 0; i < 10; i++) { A[i] = work[addr[i]]; B[i] = s->ram[addr[i]]; cmp[i] = (A[i] != B[i]); if (cmp[i]) mism = 1; (void)n; }
        if (!mism) ok++;
        else { bad++; if (shown < 14) { shown++; printf("  COMMIT mism ($2E=%02X $30=%02X $62=%02X%02X $64=%02X%02X):",
          work[FR_LEAD_VEL_REQ_X], work[FR_LEAD_VEL_REQ_Y], work[0x1D63], work[0x1D62], work[0x1D65], work[0x1D64]);
          for (int i = 0; i < 10; i++) if (cmp[i]) printf(" $%s C=%02X ora=%02X", nm[i], A[i], B[i]);
          printf("\n"); } }
        continue;
      }
      CtOracleStep(s);
    }
    for (int f = 0; f < 24; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  }
  printf("checkcommit: CtCollisionCommit vs oracle C0/9C5C -> %d/%d byte-exact (%d commits, %d mismatch, %d lost)\n",
         ok, commits, commits, bad, lost);
  CtOracleDestroy(s); free(rom);
  return bad ? 1 : 0;
}

// --checksolidat: CtCollisionSolidAt (the probe core: prop fetch 9AA1 + shape 9AD3 + z-gate 9C37) in situ
// against the oracle's C0/8A9E player tile probe while walking. At each 8A9E entry (inputs $1D66-$1D69
// tentative pos + the live prop planes + $0155, set by the handler), snapshot the WRAM, run the port on it,
// step the oracle through 8A9E to its RTS and compare the solid verdict (port return vs oracle carry), the
// off-map flag (vs the oracle's A = 1/0) and the decoded property bytes ($1D58/$5A/$5C/$6A/$6C/$6E/$6F)
// for in-bounds cells.
int runCheckSolidAt(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  for (int f = 0; f < 180; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }   // settle
  static uint8_t work[0x20000];
  static const int OUT[7] = { 0x1D58, 0x1D5A, 0x1D5C, 0x1D6A, 0x1D6C, 0x1D6E, 0x1D6F };
  static const char* OUTN[7] = { "58", "5A", "5C", "6A", "6C", "6E", "6F" };
  static const uint16_t dirs[8] = { 0x10, 0x20, 0x40, 0x80, 0x90, 0x60, 0xA0, 0x50 };
  int probes = 0, okV = 0, badV = 0, okP = 0, badP = 0, off = 0, shown = 0, lost = 0;
  long budget = 40000000L;
  for (int phase = 0; phase < 8 && budget > 0; phase++) {
    s->input1->currentState = dirs[phase];
    int held = 0;
    while (held < 500000 && budget > 0) {
      const Cpu* c = s->cpu; int k = c->k, pc = c->pc;
      held++; budget--;
      if (k == 0xC0 && pc == 0x8A9E) {
        uint8_t* r = s->ram;
        uint16_t sp = c->sp;
        uint16_t ra = (uint16_t)((r[sp + 1] | (r[sp + 2] << 8)) + 1);  // 8A9E's return addr (bank C0)
        memcpy(work, r, 0x20000);
        int myoff = 0, mysolid = CtCollisionSolidAt(work, &myoff);
        long g = 3000;                                                 // run the oracle out of 8A9E
        while (--g > 0 && !(s->cpu->k == 0xC0 && s->cpu->pc == ra)) { CtOracleStep(s); budget--; }
        if (g <= 0) { lost++; continue; }
        int orsolid = s->cpu->c ? 1 : 0;
        int oroff = ((s->cpu->a & 0xFF) == 1) ? 1 : 0;
        probes++; if (oroff) off++;
        if (mysolid == orsolid && myoff == oroff) okV++;
        else {
          badV++;
          if (shown < 12) { shown++; printf("  VERDICT mism: C solid=%d off=%d  oracle solid=%d off=%d  ($66=%02X%02X $68=%02X%02X)\n",
            mysolid, myoff, orsolid, oroff, work[0x1D67], work[0x1D66], work[0x1D69], work[0x1D68]); }
        }
        if (!oroff) {                                                  // in-bounds: compare decode outputs
          int pm = 0; for (int i = 0; i < 7; i++) if (work[OUT[i]] != s->ram[OUT[i]]) pm = 1;
          if (!pm) okP++;
          else { badP++; if (shown < 12) { shown++; printf("  PROP mism:");
            for (int i = 0; i < 7; i++) if (work[OUT[i]] != s->ram[OUT[i]]) printf(" $%s C=%02X ora=%02X", OUTN[i], work[OUT[i]], s->ram[OUT[i]]);
            printf("\n"); } }
        }
        continue;
      }
      CtOracleStep(s);
    }
    for (int f = 0; f < 24; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  }
  printf("checksolidat: CtCollisionSolidAt vs oracle C0/8A9E -> verdict %d/%d, props %d/%d byte-exact (%d probes, %d off-map, %d lost)\n",
         okV, okV + badV, okP, okP + badP, probes, off, lost);
  CtOracleDestroy(s); free(rom);
  return (badV || badP) ? 1 : 0;
}

// Investigation: per-opcode watch of one NPC's pos-X bytes ($1800+idx / $1801+idx) during the stall frame
// (a tile-boundary crossing), to find which routine skips or reverts the AAFD integrate. Prints the writer
// PC each time the position changes, across the target frame.
int runWatchNpcPos(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  const int idx = 0x12, lo = 0x1800 + idx, hi = 0x1801 + idx;
  static const uint16_t dirs[4] = { 0x10, 0x80, 0x20, 0x40 };
  for (int f = 0; f < 270; f++) { s->input1->currentState = dirs[(f / 12) % 4]; CtOracleRunFrame(s); }
  printf("watchnpcpos: idx %02X pos pre-f270 = %02X%02X. writers during f270:\n", idx, s->ram[hi], s->ram[lo]);
  s->input1->currentState = dirs[(270 / 12) % 4];
  uint8_t pl = s->ram[lo], ph = s->ram[hi];
  int shown = 0, c4 = 0;
  for (long op = 0; op < 2000000L; op++) {
    const Cpu* c = s->cpu; int k = c->k, pc = c->pc;
    if (k == 0xC0 && pc == 0x00C4) { if (++c4 == 2) { printf("  -- end of frame 270 (2nd C0/00C4) after %ld ops --\n", op); break; } }
    CtOracleStep(s);
    if (s->ram[lo] != pl || s->ram[hi] != ph) {
      if (shown < 40) { shown++; printf("  pos %02X%02X -> %02X%02X  @ %02X/%04X\n", ph, pl, s->ram[hi], s->ram[lo], k, pc); }
      pl = s->ram[lo]; ph = s->ram[hi];
    }
  }
  printf("  pos post-f270 = %02X%02X\n", s->ram[hi], s->ram[lo]);
  CtOracleDestroy(s); free(rom);
  return 0;
}

// Investigation: dump the oracle's per-frame chain for one NPC (idx) around tile crossings, to find why it
// skips a position integrate on the crossing frame (a --portrun residual). Mirrors --portrun's drive
// (ctDriveScript + the 12-frame direction cycle). Prints pos X, deltaX (integrated this frame), velocity,
// counter $1A01, IP $1180 + opcode, state $1100/$1B80 and the move-counter source $1000.
int runTraceNpc(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  const int idx = 0x12;                                  // hex -- the diverging mover in --portrun
  static const uint16_t dirs[4] = { 0x10, 0x80, 0x20, 0x40 };
  int prevX = s->ram[MR_FIELD_OBJ_X + idx] | (s->ram[MR_FIELD_OBJ_X + 1 + idx] << 8);
  int prevC = s->ram[FV_OBJ_STEP_TICKET + idx];
  printf("tracenpc: oracle idx%d chain (frames 264-305):\n", idx);
  printf("  f   dir| posX  dX  velX cnt(prev) | IP   op | st 1B80 1000 | tileX\n");
  for (int f = 0; f < 360; f++) {
    s->input1->currentState = dirs[(f / 12) % 4];
    CtOracleRunFrame(s);
    const uint8_t* r = s->ram;
    int X = r[MR_FIELD_OBJ_X + idx] | (r[MR_FIELD_OBJ_X + 1 + idx] << 8);
    int cnt = r[FV_OBJ_STEP_TICKET + idx];
    int ip = r[FV_OBJ_IP + idx] | (r[FV_OBJ_IP + 1 + idx] << 8);
    int op = (0x12001 + ip < 0x20000) ? r[FV_SCRIPT_IMAGE + 1 + ip] : 0;
    if (f >= 264 && f <= 305)
      printf("  %3d %02X | %04X %+3d %+4d  %02X(%02X)   | %04X %02X | %02X %02X   %02X | %02X\n",
             f, dirs[(f / 12) % 4], X, X - prevX, (int8_t)r[FV_OBJ_VEL_X + idx], cnt, prevC,
             ip, op, r[FV_OBJ_STATE + idx], r[FV_OBJ_ARC_ARMED + idx], r[FV_OBJ_SCHED_PERIOD + idx], r[MR_FIELD_OBJ_X + 1 + idx]);
    if (f == 270) {                                       // find the real movers at this frame
      printf("  -- f270 placed actors (idx pos st cnt vel ip op): --\n");
      for (int j = 0; j < 0x80; j += 2) {
        int jx = r[MR_FIELD_OBJ_X + j] | (r[MR_FIELD_OBJ_X + 1 + j] << 8);
        if (r[MR_FIELD_OBJ_X + 1 + j] == 0xFF) continue;             // FFxx = unplaced
        int jip = r[FV_OBJ_IP + j] | (r[FV_OBJ_IP + 1 + j] << 8);
        printf("     %02X (%04X,%04X) st%02X cnt%02X vel%+d ip%04X op%02X\n", j, jx,
               r[MR_FIELD_OBJ_Y + j] | (r[MR_FIELD_OBJ_Y + 1 + j] << 8), r[FV_OBJ_STATE + j], r[FV_OBJ_STEP_TICKET + j],
               (int8_t)r[FV_OBJ_VEL_X + j], jip, (0x12001 + jip < 0x20000) ? r[FV_SCRIPT_IMAGE + 1 + jip] : 0);
      }
    }
    prevX = X; prevC = cnt;
  }
  CtOracleDestroy(s); free(rom);
  return 0;
}

// --watchcollide: Drive Crono to his room, hold each direction, and (a) tally per opcode which collision
// routines execute, (b) sample the gate $0120 and velocity/plane at each player-controller entry (C0/881E).
// Shows whether free-roam walking runs the 8A6D/9C5C tile-collision path and how the oracle stops at a wall
// (disasm/notes/collision.md).
int runWatchCollide(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  for (int f = 0; f < 180; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }   // settle into the room
  static const struct { int pc; const char* n; } W[] = {                                // collision PCs (bank C0)
    { 0x881E, "ctrl" }, { 0x88EE, "dpad" }, { 0x8A6D, "alt8A6D" }, { 0x8AB5, "E" }, { 0x8BC4, "W" },
    { 0x8BF9, "N" }, { 0x8D11, "S" }, { 0x8E21, "NE" }, { 0x8EF1, "NW" }, { 0x8FC1, "SW" }, { 0x909C, "SE" },
    { 0x9C5C, "commit" }, { 0x9AA1, "prop" }, { 0x9AD3, "shape" }, { 0x9C37, "zgate" }, { 0x99DE, "clamp99DE" },
    { 0x91AC, "accel" },
  };
  int NW = (int)(sizeof(W) / sizeof(W[0]));
  static const struct { uint16_t b; const char* n; } D[4] = { { 0x10, "Up" }, { 0x20, "Down" }, { 0x40, "Left" }, { 0x80, "Right" } };
  const int idx = 2;                                  // Crono (the lead)
  printf("watchcollide: per-direction collision-routine hits + $0120 gate + wall-stop, in Crono's room:\n");
  for (int d = 0; d < 4; d++) {
    int cnt[32]; for (int i = 0; i < NW; i++) cnt[i] = 0;
    s->input1->currentState = D[d].b;
    int sx = s->ram[MR_FIELD_OBJ_X + idx] | (s->ram[MR_FIELD_OBJ_X + 1 + idx] << 8);
    int sy = s->ram[MR_FIELD_OBJ_Y + idx] | (s->ram[MR_FIELD_OBJ_Y + 1 + idx] << 8);
    int frames = 0, gate = -1, vx = 0, vy = 0;
    long budget = 4000000L;
    while (frames < 90 && budget-- > 0) {
      const Cpu* c = s->cpu; int k = c->k, pc = c->pc;
      if (k == 0xC0) for (int i = 0; i < NW; i++) if (pc == W[i].pc) cnt[i]++;
      if (k == 0xC0 && pc == 0x881E) {                // a player-controller frame boundary
        frames++; gate = s->ram[FR_LEAD_COLLISION_ON]; vx = (int8_t)s->ram[FR_LEAD_VEL_REQ_X]; vy = (int8_t)s->ram[FR_LEAD_VEL_REQ_Y];
      }
      CtOracleStep(s);
    }
    int ex = s->ram[MR_FIELD_OBJ_X + idx] | (s->ram[MR_FIELD_OBJ_X + 1 + idx] << 8);
    int ey = s->ram[MR_FIELD_OBJ_Y + idx] | (s->ram[MR_FIELD_OBJ_Y + 1 + idx] << 8);
    printf(" -- hold %-5s pos (%d,%d)->(%d,%d) d=(%+d,%+d) %-7s  $0120=%02X $0155=%02X accVel=(%+d,%+d)\n",
           D[d].n, sx, sy, ex, ey, ex - sx, ey - sy, (ex == sx && ey == sy) ? "BLOCKED" : "moved",
           gate & 0xFF, s->ram[FR_LEAD_PLANE], vx, vy);
    printf("    hits:");
    for (int i = 0; i < NW; i++) if (cnt[i]) printf(" %s=%d", W[i].n, cnt[i]);
    printf("\n");
    for (int f = 0; f < 24; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }   // release + settle
  }
  CtOracleDestroy(s); free(rom);
  return 0;
}

// --checkctrl: the full player controller CtPlayerControl (C0/881E: seed, d-pad dispatch, 8A6D tile clamp,
// 9175 edge clamp), checked in situ. The control-enable gate $011F can flip mid-frame, which a post-frame
// snapshot (--playerframe) misses, so this hooks the oracle at 881E entry (joypad read, gates and seed at their
// real values), runs CtPlayerControl on that snapshot, steps the oracle to 881E's RTS and diffs $1D32/$1D33.
int runCheckCtrl(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  for (int f = 0; f < 180; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  static uint8_t work[0x20000];
  static const uint16_t dirs[] = { 0x10, 0x20, 0x40, 0x80, 0x90, 0x50, 0x60, 0xA0, 0x00, 0x30, 0xC0 };
  int NH = (int)(sizeof(dirs) / sizeof(dirs[0]));
  int hits = 0, ok = 0, bad = 0, shown = 0, lost = 0;
  long budget = 60000000L;
  for (int f = 0; f < 400 && budget > 0; f++) {
    s->input1->currentState = dirs[(f / 18) % NH];
    long g = 200000;                                       // run to the next 881E entry (this frame)
    while (--g > 0 && !(s->cpu->k == 0xC0 && s->cpu->pc == 0x881E)) { CtOracleStep(s); budget--; }
    if (g <= 0) { lost++; continue; }
    uint8_t* r = s->ram;
    uint16_t sp = s->cpu->sp;
    uint16_t ra = (uint16_t)((r[sp + 1] | (r[sp + 2] << 8)) + 1);   // 881E return addr
    memcpy(work, r, 0x20000);
    CtPlayerControl(work);
    long g2 = 200000;                                      // run the oracle through 881E to its RTS
    while (--g2 > 0 && !(s->cpu->k == 0xC0 && s->cpu->pc == ra)) { CtOracleStep(s); budget--; }
    if (g2 <= 0) { lost++; continue; }
    hits++;
    if (work[FV_LEAD_VEL_X] == r[FV_LEAD_VEL_X] && work[FV_LEAD_VEL_X + 1] == r[FV_LEAD_VEL_X + 1]) ok++;
    else { bad++; if (shown < 14) { shown++; printf("  CTRL mism f%d $F9=%02X: C vel=%02X/%02X oracle=%02X/%02X ($011F=%02X $1D2A=%02X/%02X)\n",
      f, r[BR_JOYPAD_HELD_WORD + 1], work[FV_LEAD_VEL_X], work[FV_LEAD_VEL_X + 1], r[FV_LEAD_VEL_X], r[FV_LEAD_VEL_X + 1], r[FR_PLAYER_CONTROL], r[FR_CONVEYOR_VEL_X], r[FR_CONVEYOR_VEL_Y]); } }
  }
  printf("checkctrl: CtPlayerControl (881E: dispatch+8A6D+9175) vs oracle -> %d/%d velocity byte-exact (%d lost)\n",
         ok, hits, lost);
  CtOracleDestroy(s); free(rom);
  return (hits && ok != hits) ? 1 : 0;
}

// --tracemove: dump the oracle's per-frame player (idx 2) movement chain across the --playerframe d-pad sweep,
// for the velocity-ramp / startup-stall residual on a fresh press: pos $1800/$1880, applied vel $1900/$1980,
// seed $1D2A/$1D2B, accum $1D2E/$1D30, vel $1D32/$1D33 and the gate flags. Window: the Left->Right change (~f72).
int runTraceMove(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  for (int f = 0; f < 180; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  const int idx = 2;
  static const uint16_t dirs[] = { 0x10, 0x20, 0x40, 0x80, 0x90, 0x50, 0x60, 0xA0, 0x00 };
  int NH = (int)(sizeof(dirs) / sizeof(dirs[0]));
  int prevPx = s->ram[MR_FIELD_OBJ_X + idx] | (s->ram[MR_FIELD_OBJ_X + 1 + idx] << 8);
  int prevPy = s->ram[MR_FIELD_OBJ_Y + idx] | (s->ram[MR_FIELD_OBJ_Y + 1 + idx] << 8);
  printf("tracemove: oracle idx02 chain across the d-pad sweep (frames 68-100):\n");
  printf("  f   h F9 | pos        dpos | vel32/33 | face1600 int2C/2D 0162 011F 0138\n");
  for (int f = 0; f < 110; f++) {
    uint16_t h = dirs[(f / 24) % NH];
    s->input1->currentState = h;
    CtOracleRunFrame(s);
    const uint8_t* r = s->ram;
    int px = r[MR_FIELD_OBJ_X + idx] | (r[MR_FIELD_OBJ_X + 1 + idx] << 8), py = r[MR_FIELD_OBJ_Y + idx] | (r[MR_FIELD_OBJ_Y + 1 + idx] << 8);
    if (f >= 68 && f <= 100)
      printf("  %3d %02X %02X | %04X,%04X %+3d,%+3d | %02X/%02X    | %02X       %02X/%02X    %02X   %02X   %02X\n",
             f, h, r[BR_JOYPAD_HELD_WORD + 1], px, py, px - prevPx, py - prevPy, r[FV_LEAD_VEL_X], r[FV_LEAD_VEL_X + 1],
             r[FV_OBJ_FACING + idx], r[FV_LEAD_PREADJ_X], r[FV_LEAD_PREADJ_X + 1], r[FR_DECISION_STATE], r[FR_PLAYER_CONTROL], r[FV_CAMERA_ALIGN_BUSY]);
    prevPx = px; prevPy = py;
  }
  CtOracleDestroy(s); free(rom);
  return 0;
}

// --playerframe: the player mover end to end. The port keeps the lead's (idx 02) position across frames and
// runs the per-frame tick (CtPlayerControl -> 9E29 apply, $1900/$1980 <- $1D32/$1D33 -> AAFD integrate),
// taking the velocity-control inputs ($F9/$F8, the seed $1D2A/$1D2B, the edge bounds) from the oracle, and
// diffs position and applied velocity over a held-d-pad sweep.
int runPlayerFrame(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  for (int f = 0; f < 180; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }   // settle into Crono's room
  static uint8_t cram[0x20000];
  const int idx = 2;                                  // Crono (the lead) in his room
  int px = s->ram[MR_FIELD_OBJ_X + idx] | (s->ram[MR_FIELD_OBJ_X + 1 + idx] << 8);   // C-maintained position
  int py = s->ram[MR_FIELD_OBJ_Y + idx] | (s->ram[MR_FIELD_OBJ_Y + 1 + idx] << 8);
  // 881E reads the control gates at frame start; they can flip mid-frame (e.g. $011F 0->1), so a post-frame
  // snapshot is one frame late. Feed CtPlayerControl the previous frame's gates.
  uint8_t pg11F = s->ram[FR_PLAYER_CONTROL], pg162 = s->ram[FR_DECISION_STATE], pg138 = s->ram[FV_CAMERA_ALIGN_BUSY];
  static const uint16_t dirs[] = { 0x10, 0x20, 0x40, 0x80, 0x90, 0x50, 0x60, 0xA0, 0x00 };
  int NH = (int)(sizeof(dirs) / sizeof(dirs[0]));
  // The port owns the velocity and the ticket: copying $1900/$1980 from the oracle every frame would make any
  // frame the port fails to write them compare equal.
  uint8_t ownVX = s->ram[FV_OBJ_VEL_X + idx], ownVY = s->ram[FV_OBJ_VEL_Y + idx], ownTick = s->ram[FV_OBJ_STEP_TICKET + idx];
  int okPos = 0, badPos = 0, okVel = 0, badVel = 0, shown = 0;
  for (int f = 0; f < 270; f++) {
    uint16_t h = dirs[(f / 24) % NH];
    s->input1->currentState = h;
    CtOracleRunFrame(s);
    const uint8_t* r = s->ram;
    uint8_t svVX = ownVX, svVY = ownVY, svT = ownTick;
    memcpy(cram, s->ram, 0x20000);                    // copy-stub this-frame inputs ($F9/$F8, seed $1D2A/$1D2B, bounds)
    cram[MR_FIELD_OBJ_X + idx] = (uint8_t)px; cram[MR_FIELD_OBJ_X + 1 + idx] = (uint8_t)(px >> 8);   // restore my position
    cram[MR_FIELD_OBJ_Y + idx] = (uint8_t)py; cram[MR_FIELD_OBJ_Y + 1 + idx] = (uint8_t)(py >> 8);
    cram[FV_OBJ_VEL_X + idx] = svVX; cram[FV_OBJ_VEL_Y + idx] = svVY; cram[FV_OBJ_STEP_TICKET + idx] = svT;   // ...and my velocity
    cram[FR_PLAYER_CONTROL] = pg11F; cram[FR_DECISION_STATE] = pg162; cram[FV_CAMERA_ALIGN_BUSY] = pg138;   // start-of-frame gates (881E timing)
    pg11F = r[FR_PLAYER_CONTROL]; pg162 = r[FR_DECISION_STATE]; pg138 = r[FV_CAMERA_ALIGN_BUSY];            // this frame becomes "prev" for the next
    CtPlayerControl(cram);                            // C0/881E: -> velocity $1D32/$1D33
    // C0/3002 (ops 0xAF/0xB0) is an event-VM handler: it runs only when the queue C0/59D9 takes the object and the
    // script IP sits on that opcode. The op arms $1A01 itself, so the integrate below is ticket-gated like C0/AAFD.
    uint8_t runs[CT_ROOM_OBJECTS]; ctRunsThisFrame(cram, runs);
    if (runs[idx / 2]) CtFieldRunner(cram, rom, len, idx);
    ctObjStep(cram, idx);
    px = cram[MR_FIELD_OBJ_X + idx] | (cram[MR_FIELD_OBJ_X + 1 + idx] << 8);
    py = cram[MR_FIELD_OBJ_Y + idx] | (cram[MR_FIELD_OBJ_Y + 1 + idx] << 8);
    ownVX = cram[FV_OBJ_VEL_X + idx]; ownVY = cram[FV_OBJ_VEL_Y + idx]; ownTick = cram[FV_OBJ_STEP_TICKET + idx];
    int opx = r[MR_FIELD_OBJ_X + idx] | (r[MR_FIELD_OBJ_X + 1 + idx] << 8), opy = r[MR_FIELD_OBJ_Y + idx] | (r[MR_FIELD_OBJ_Y + 1 + idx] << 8);
    if (px == opx && py == opy) okPos++;
    else { badPos++; if (shown < 16) { shown++; printf("  f%3d h=%02X pos port=(%04X,%04X) oracle=(%04X,%04X) vel=(%d,%d) $F9=%02X\n", f, h, px, py, opx, opy, (int8_t)cram[FV_OBJ_VEL_X + idx], (int8_t)cram[FV_OBJ_VEL_Y + idx], r[BR_JOYPAD_HELD_WORD + 1]); } }
    // Print each velocity mismatch, so the frames behind the score can be named.
    if (cram[FV_OBJ_VEL_X + idx] == r[FV_OBJ_VEL_X + idx] && cram[FV_OBJ_VEL_Y + idx] == r[FV_OBJ_VEL_Y + idx]) okVel++;
    else { badVel++; printf("  f%3d h=%02X VEL port=(%02X,%02X) oracle=(%02X,%02X) tick=%02X/%02X ip=%04X op=%02X $F9=%02X $011F=%02X\n",
             f, h, cram[FV_OBJ_VEL_X + idx], cram[FV_OBJ_VEL_Y + idx], r[FV_OBJ_VEL_X + idx], r[FV_OBJ_VEL_Y + idx],
             cram[FV_OBJ_STEP_TICKET + idx], r[FV_OBJ_STEP_TICKET + idx], cram[FV_OBJ_IP + idx] | (cram[FV_OBJ_IP + 1 + idx] << 8),
             cram[FV_SCRIPT_IMAGE + 1 + (cram[FV_OBJ_IP + idx] | (cram[FV_OBJ_IP + 1 + idx] << 8))], r[BR_JOYPAD_HELD_WORD + 1], r[FR_PLAYER_CONTROL]); }
  }
  printf("playerframe: idx02 END-TO-END over 270 frames -> position %d/%d, applied-velocity %d/%d byte-exact\n",
         okPos, okPos + badPos, okVel, okVel + badVel);
  CtOracleDestroy(s); free(rom);
  return (badPos || badVel) ? 1 : 0;
}

// --stairtest: inject a captured WRAM (snes9x_extract.py from a scene-13-at-the-stairs state, e.g.
// build/ow_wram.bin), hold a direction, and each frame micro-execute the real C0/881E (d-pad -> 8A6D slope
// collision -> 9175) on the live WRAM; diff the post-collision velocity against CtPlayerControl. The trajectory
// follows the oracle's velocity. Finds where the port blocks on a slope that the game climbs.
int runStairTest(const char* romPath, const char* wramPath) {
  int len = 0, wlen = 0;
  uint8_t* rom = CtReadFile(romPath, &len); if (!rom) { printf("FAIL: ROM\n"); return 2; }
  uint8_t* wram = CtReadFile(wramPath, &wlen);
  if (!wram || wlen < 0x20000) { printf("FAIL: wram '%s' (need 128KB)\n", wramPath); free(rom); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL); if (!s) { printf("FAIL: oracle\n"); free(rom); free(wram); return 3; }
  memcpy(s->ram, wram, 0x20000);                            // inject the captured WRAM
  uint8_t* r = s->ram;
  int idx = r[FV_PARTY_LEAD];
  static uint8_t snap[0x20000];
  // CT_STAIRDIR, CT_RUN, CT_STAIRFRAMES: see docs/DEBUG_SURFACE.md (default: hold Right, 50 frames).
  const char* sdEnv = getenv("CT_STAIRDIR");
  int stairNib = sdEnv ? (int)strtol(sdEnv, NULL, 16) : 1;
  int stairRun = getenv("CT_RUN") != NULL;
  int stairFrames = getenv("CT_STAIRFRAMES") ? atoi(getenv("CT_STAIRFRAMES")) : 50;
  printf("stairtest: idx=%d start tile(%d,%d) plane=%d -- hold dpad=%X%s, micro-exec C0/881E vs C port:\n",
         idx, (r[MR_FIELD_OBJ_X + idx] | (r[MR_FIELD_OBJ_X + 1 + idx] << 8)) >> 8,
         (r[MR_FIELD_OBJ_Y + idx] | (r[MR_FIELD_OBJ_Y + 1 + idx] << 8)) >> 8, r[FR_LEAD_PLANE],
         stairNib, stairRun ? " RUN" : "");
  printf("  f | px,py     t(x,y) pl | oracle 8A6D vel | port 8A6D vel | newPlane\n");
  int div = -1;
  for (int f = 0; f < stairFrames; f++) {
    int px = r[MR_FIELD_OBJ_X + idx] | (r[MR_FIELD_OBJ_X + 1 + idx] << 8), py = r[MR_FIELD_OBJ_Y + idx] | (r[MR_FIELD_OBJ_Y + 1 + idx] << 8);
    int plane = r[FR_LEAD_PLANE];
    // Seed the accumulator as C0/88EE does for this direction (momentum $1D2A/$2B = 0, as C0/88E5 copies in):
    // CtPlayerDpadIntent is that dispatch (pinned by playermove-input-velocity). Zero first, then apply the nibble.
    r[FV_LEAD_PREADJ_X] = 0; r[FV_LEAD_PREADJ_X + 1] = 0; r[FR_LEAD_VEL_REQ_X] = 0; r[0x1D2F] = 0; r[FR_LEAD_VEL_REQ_Y] = 0; r[0x1D31] = 0;
    CtPlayerDpadIntent(r, (uint8_t)stairNib, stairRun);
    memcpy(snap, r, 0x20000);                               // C port of 8A6D on the same accumulator
    CtPlayerCollide(snap);
    int pVx = (int8_t)snap[FR_LEAD_VEL_REQ_X], pVy = (int8_t)snap[FR_LEAD_VEL_REQ_Y], pPl = snap[FR_LEAD_PLANE];
    s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = true; s->cpu->d = false; s->cpu->i = true;  // 8A6D: 8-bit A+index
    s->cpu->dp = 0x1D00; s->cpu->db = 0x00; s->cpu->a = 0; s->cpu->x = 0; s->cpu->y = 0;
    s->cpu->waiting = false; s->cpu->stopped = false;
    s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
    s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF; // RTS -> $C0:FFFE sentinel
    s->cpu->k = 0xC0; s->cpu->pc = 0x8A6D;
    int ops = CtOracleRunToPC(s, 0xC0, 0xFFFE, 40000);
    int oVx = (int8_t)r[FR_LEAD_VEL_REQ_X], oVy = (int8_t)r[FR_LEAD_VEL_REQ_Y], oPl = r[FR_LEAD_PLANE];
    int diff = (oVx != pVx || oVy != pVy || oPl != pPl);
    if (diff && div < 0) div = f;
    printf("  f%2d %04X,%04X t(%2d,%2d) %d | o(%+d,%+d) pl%d | p(%+d,%+d) pl%d %s%s\n",
           f, px, py, px >> 8, py >> 8, plane, oVx, oVy, oPl, pVx, pVy, pPl,
           diff ? "<-- DIVERGE" : "", ops < 0 ? " [no-ret]" : "");
    px = (px + oVx) & 0xFFFF; py = (py + oVy) & 0xFFFF;     // integrate by the oracle's result
    r[MR_FIELD_OBJ_X + idx] = (uint8_t)px; r[MR_FIELD_OBJ_X + 1 + idx] = (uint8_t)(px >> 8);
    r[MR_FIELD_OBJ_Y + idx] = (uint8_t)py; r[MR_FIELD_OBJ_Y + 1 + idx] = (uint8_t)(py >> 8);
  }
  printf("stairtest: first velocity divergence at frame %d\n", div);
  CtOracleDestroy(s); free(rom); free(wram);
  return (div < 0) ? 0 : 1;  /* -1 = clean */
}

// --playermove: the input -> velocity half of CtPlayerControl (C0/881E: d-pad dispatch -> intent $1D2C/$1D2D
// and accumulator $1D2E/$1D30 -> velocity $1D32/$1D33 with the edge clamp). Each frame: snapshot the pre-frame
// WRAM, set a swept d-pad word, run the oracle, then run CtPlayerControl on the snapshot with the oracle's
// dispatch input ($F9/$F8) and gate flags, and diff the intent/accumulator/velocity bytes.
int runPlayerMove(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  for (int f = 0; f < 180; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }   // settle into Crono's room
  static uint8_t snap[0x20000];
  static const uint16_t dirs[] = { 0x10, 0x20, 0x40, 0x80, 0x90, 0x50, 0x60, 0xA0, 0x00 };  // U,D,L,R,U+R,U+L,D+L,D+R,none
  int NH = (int)(sizeof(dirs) / sizeof(dirs[0]));
  // The four fields CtPlayerControl owns. $1D2E/$1D30 are not among them: they are the camera request
  // (disasm/notes/movement_pinned_open.md sec. 1), rewritten after C0/9175 by C0/99DE (STZ $2E at 99ED/99FD,
  // STZ $30 at 9A0E/9A1C) and C0/91AC (STA $2E), where the ported controller stops. They are printed below as
  // an informational row.
  static const struct { int a; const char* n; } F[4] = {
    { 0x1D2C, "intX$2C" }, { 0x1D2D, "intY$2D" }, { 0x1D32, "velX$32" }, { 0x1D33, "velY$33" } };
  int ok[4] = { 0 }, bad[4] = { 0 }, shown = 0, camOk[2] = { 0, 0 };
  int pg162 = s->ram[FR_DECISION_STATE], pg11F = s->ram[FR_PLAYER_CONTROL], pg138 = s->ram[FV_CAMERA_ALIGN_BUSY];   // start-of-frame gates
  for (int f = 0; f < 270; f++) {
    uint16_t h = dirs[(f / 24) % NH];              // hold each direction 24 frames (realistic, vs a per-frame torture test)
    memcpy(snap, s->ram, 0x20000);                 // pre-frame (= the oracle's pre-881E state)
    s->input1->currentState = h;
    CtOracleRunFrame(s);
    const uint8_t* r = s->ram;
    snap[0x00F9] = r[BR_JOYPAD_HELD_WORD + 1]; snap[0x00F8] = r[BR_JOYPAD_HELD_WORD];          // feed this-frame's dispatch input
    // ...but the previous frame's gate flags: C0/881E samples $0162/$011F/$0138 at frame start, and a gate
    // can flip mid-frame ($011F 0->1 as control is handed back), as in runPlayerFrame.
    snap[FR_DECISION_STATE] = (uint8_t)pg162; snap[FR_PLAYER_CONTROL] = (uint8_t)pg11F; snap[FV_CAMERA_ALIGN_BUSY] = (uint8_t)pg138;
    pg162 = r[FR_DECISION_STATE]; pg11F = r[FR_PLAYER_CONTROL]; pg138 = r[FV_CAMERA_ALIGN_BUSY];     // this frame becomes "prev" for the next
    CtPlayerControl(snap);
    if (snap[FR_LEAD_VEL_REQ_X] == r[FR_LEAD_VEL_REQ_X]) camOk[0]++;
    if (snap[FR_LEAD_VEL_REQ_Y] == r[FR_LEAD_VEL_REQ_Y]) camOk[1]++;
    for (int i = 0; i < 4; i++) {
      if (snap[F[i].a] == r[F[i].a]) ok[i]++;
      else { bad[i]++; if (shown < 16) { shown++; printf("  f%3d h=%02X %s: port=%02X oracle=%02X  ($F9=%02X $F8=%02X)\n", f, h, F[i].n, snap[F[i].a], r[F[i].a], r[BR_JOYPAD_HELD_WORD + 1], r[BR_JOYPAD_HELD_WORD]); } }
    }
  }
  printf("playermove: CtPlayerControl (input->velocity) vs oracle over 270 frames, per field:\n");
  printf("  intX$2C %d/%d  intY$2D %d/%d  velX$32 %d/%d  velY$33 %d/%d\n",
         ok[0], ok[0]+bad[0], ok[1], ok[1]+bad[1], ok[2], ok[2]+bad[2], ok[3], ok[3]+bad[3]);
  printf("  (informational, NOT player state -- $1D2E/$1D30 are the CAMERA REQUEST, written after "
         "C0/9175 by 99DE/91AC: camReqX$2E %d/270  camReqY$30 %d/270)\n", camOk[0], camOk[1]);
  CtOracleDestroy(s); free(rom);
  return (bad[0]+bad[1]+bad[2]+bad[3]) ? 1 : 0;
}

// --checkdir: the direction chain of the scripted "move toward target" command 0xA0. For each actor on opcode
// 0xA0, read its target from the event script, compute the heading $EE = CtMoveDirAngle(target - pos), and
// check the persistent velocity $1900/$1980 == speed * trig($EE).
int runCheckDir(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  int frames = 240, found = 0, ok = 0, clipped = 0, badAngle = 0, shown = 0;
  const uint8_t* F8 = rom + 0xF800;
  int pDx[0x80], pDy[0x80], pHave[0x80], pVx[0x80], pVy[0x80];   // previous frame's (dx,dy) + velocity
  int lDx[0x80], lDy[0x80], lV[0x80];                            // (dx,dy) latched at the last step-issue
  for (int i = 0; i < 0x80; i++) { pHave[i] = 0; lV[i] = 0; }
  static const uint16_t dirs[4] = { 0x10, 0x80, 0x20, 0x40 };  // Up, Right, Down, Left
  for (int f = 0; f < frames; f++) {
    s->input1->currentState = dirs[(f / 12) % 4];          // cycle directions -> frequent step re-issues
    CtOracleRunFrame(s);
    const uint8_t* r = s->ram;
    for (int idx = 0; idx < 0x80; idx += 2) {
      int ip = r[FV_OBJ_IP + idx] | (r[FV_OBJ_IP + 1 + idx] << 8);   // per-actor event-script IP
      int oa = 0x12001 + ip;                               // $7F2001 + IP (opcode address)
      if (oa + 2 >= 0x20000 || r[oa] != FOP_MOVE_TO_TILE) { pHave[idx] = 0; continue; }  // only the move-toward-target cmd
      int dx = (int8_t)(r[oa + 1] - r[MR_FIELD_OBJ_X + 1 + idx]);      // tgtX - curX (high bytes), this frame
      int dy = (int8_t)(r[oa + 2] - r[MR_FIELD_OBJ_Y + 1 + idx]);      // tgtY - curY
      int sp = r[FV_OBJ_SPEED + idx];
      int vx = (int8_t)r[FV_OBJ_VEL_X + idx], vy = (int8_t)r[FV_OBJ_VEL_Y + idx];
      // The velocity is recomputed only on a step issue ($1A01 reaching 0), from the position at frame start
      // (the previous frame's dx,dy); latch that, then every moving frame's velocity must equal $EE(latched).
      if (pHave[idx] && (vx != pVx[idx] || vy != pVy[idx])) { lDx[idx] = pDx[idx]; lDy[idx] = pDy[idx]; lV[idx] = 1; }
      if (lV[idx] && sp != 0 && (vx != 0 || vy != 0)) {
        // C0/ABA2 reads its four inputs from WRAM and subtracts them unsigned; this check latches signed
        // deltas, so both sides are biased by $80 (tgt < cur unsigned iff the delta is negative, for every
        // delta in [-128,127]), in a scratch image so the oracle's RAM is not touched.
        static uint8_t hstage[0x20000];
        hstage[0x01F0] = 0x80; hstage[0x01F1] = 0x80;
        hstage[0x01F2] = (uint8_t)(0x80 + lDx[idx]);
        hstage[0x01F3] = (uint8_t)(0x80 + lDy[idx]);
        int ee = CtMoveDirAngle(hstage, rom);
        int evx = ctSignedMulShift(sp, (int8_t)F8[(ee + 0x40) & 0xFF]);   // expected X vel (cos)
        int evy = ctSignedMulShift(sp, (int8_t)F8[ee]);                   // expected Y vel (sin)
        found++;
        if (evx == vx && evy == vy) ok++;
        else if (evx == vx || evy == vy || vx == 0 || vy == 0) clipped++; // collision clipped a component
        else { badAngle++; if (shown < 6) { shown++; printf("  idx %02X ld(%d,%d) ee=%02X exp(%d,%d) got(%d,%d)\n",
          idx, lDx[idx], lDy[idx], ee, evx, evy, vx, vy); } }
      }
      pDx[idx] = dx; pDy[idx] = dy; pVx[idx] = vx; pVy[idx] = vy; pHave[idx] = 1;
    }
  }
  printf("checkdir: %d 0xA0-move samples -> %d exact (target->angle->velocity), %d collision-clipped, %d angle-mismatch\n",
         found, ok, clipped, badAngle);
  CtOracleDestroy(s); free(rom);
  return badAngle ? 1 : 0;
}

// --checkvel: the velocity handler (C0/AD02..ADF2): $1900 (X) = speed($1A00) * $F800[dir+0x40] >> 8, $1980 (Y)
// = speed * $F800[dir] >> 8 ($F800 = a signed sin/cos table). The per-actor direction is unknown, so each
// moving actor's (velX, velY) must equal the handler's output for some direction 0-255.
int runCheckVel(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  int frames = 180, chk = 0, onCircle = 0, off = 0, offZeroed = 0, shown = 0;
  for (int f = 0; f < frames; f++) {
    s->input1->currentState = (f & 0x10) ? 0x10 : 0x20;  // walk up/down to keep moving
    CtOracleRunFrame(s);
    const uint8_t* r = s->ram;
    const uint8_t* F = rom + 0xF800;                     // the sin/cos table is in ROM at $C0:F800
    for (int idx = 0; idx < 0x80; idx += 2) {
      int speed = r[FV_OBJ_SPEED + idx];
      int vx = (int8_t)r[FV_OBJ_VEL_X + idx], vy = (int8_t)r[FV_OBJ_VEL_Y + idx];
      if (speed == 0 || (vx == 0 && vy == 0)) continue;  // not moving this frame
      int found = 0;
      for (int d = 0; d < 256; d++) {
        // the HW multiply is unsigned (magnitude then sign), so truncate the magnitude toward 0
        int tx = (int8_t)F[(d + 0x40) & 0xFF], ty = (int8_t)F[d];
        int cvx = (speed * (tx < 0 ? -tx : tx)) >> 8; if (tx < 0) cvx = -cvx;
        int cvy = (speed * (ty < 0 ? -ty : ty)) >> 8; if (ty < 0) cvy = -cvy;
        if ((int8_t)cvx == vx && (int8_t)cvy == vy) { found = 1; break; }
      }
      chk++;
      if (found) onCircle++;
      else { off++; if (vx == 0 || vy == 0) offZeroed++;   // a zeroed component = collision clipped it
             if (shown < 6) { shown++; printf("  idx %02X speed=%d vx=%d vy=%d : no matching dir\n", idx, speed, vx, vy); } }
    }
  }
  printf("checkvel: %d moving-actor samples -> %d on the speed*trig circle, %d off (%d of those have a zeroed component = collision-clipped)\n", chk, onCircle, off, offZeroed);
  CtOracleDestroy(s); free(rom);
  return (off - offZeroed) ? 1 : 0;  /* collision-clipped zeros are expected; unclipped offs fail */
}

// --checkmove: the actor movement integration (C0/AB06..AB44): while $1A01[idx] != 0, each frame adds the
// velocity to the position ($1800 += sext($1900), $1880 += sext($1980)) and decrements $1A01. Checked by
// predicting frame N+1's position from frame N's.
int runCheckMove(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  int frames = 240, chk = 0, badX = 0, badY = 0, stepBound = 0, shown = 0, have = 0;
  static int pX[0x80], pY[0x80], pVX[0x80], pVY[0x80], pCnt[0x80];
  for (int f = 0; f < frames; f++) {
    s->input1->currentState = 0x10;                      // hold Up (keeps Crono moving)
    CtOracleRunFrame(s);
    const uint8_t* r = s->ram;
    if (have) {
      for (int idx = 0; idx < 0x80; idx += 2) {
        if (pCnt[idx] == 0) continue;                    // was not moving into this frame
        // a clean counter decrement means the same move step continued (constant velocity); a
        // reload means the input handler issued a new step (its velocity/counter is its own layer)
        if (r[FV_OBJ_STEP_TICKET + idx] != ((pCnt[idx] - 1) & 0xFF)) { stepBound++; continue; }
        int curX = r[MR_FIELD_OBJ_X + idx] | (r[MR_FIELD_OBJ_X + 1 + idx] << 8);
        int curY = r[MR_FIELD_OBJ_Y + idx] | (r[MR_FIELD_OBJ_Y + 1 + idx] << 8);
        int predX = (pX[idx] + (int8_t)pVX[idx]) & 0xFFFF;
        int predY = (pY[idx] + (int8_t)pVY[idx]) & 0xFFFF;
        chk++;
        if (predX != curX) { badX++; if (shown < 6) { shown++; printf("  idx %02X X: pred=%d cur=%d (prev=%d vel=%d cnt=%d)\n", idx, predX, curX, pX[idx], (int8_t)pVX[idx], pCnt[idx]); } }
        if (predY != curY) badY++;
      }
    }
    for (int idx = 0; idx < 0x80; idx += 2) {
      pX[idx] = r[MR_FIELD_OBJ_X + idx] | (r[MR_FIELD_OBJ_X + 1 + idx] << 8);
      pY[idx] = r[MR_FIELD_OBJ_Y + idx] | (r[MR_FIELD_OBJ_Y + 1 + idx] << 8);
      pVX[idx] = r[FV_OBJ_VEL_X + idx]; pVY[idx] = r[FV_OBJ_VEL_Y + idx]; pCnt[idx] = r[FV_OBJ_STEP_TICKET + idx];
    }
    have = 1;
  }
  printf("checkmove: %d same-step frames -> X mismatches=%d Y=%d (%d step-boundary frames skipped = input-handler layer)\n", chk, badX, badY, stepBound);
  CtOracleDestroy(s); free(rom);
  return (badX || badY) ? 1 : 0;
}

// --checkdecode: the OBJ-assembly decoder (C0/CC22..CD2C). The frame's per-tile X/Y offsets ($7F4802 template)
// come from ROM at $D3 = bank $1300[idx] : ($1380[idx] + frame($0F01[idx]) * 40); each 40-byte frame record
// holds the four tiles' offsets at +0x20 (X0,Y0,X1,Y1,...). Compares the decoded $7F4802 with the oracle's.
int runCheckDecode(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  int frames = 120, checked = 0, badX = 0, badY = 0, badTile = 0, badAttr = 0, attrChk = 0;
  for (int f = 0; f < frames; f++) {
    s->input1->currentState = (f & 8) ? 0x20 : 0;
    CtOracleRunFrame(s);
    const uint8_t* r = s->ram;
    for (int Y = 0x7E; Y >= 0; Y -= 2) {                 // the live sprites (the $0E00/$0E81 chains)
      int obj = r[FV_DRAW_BUCKET_HEAD + Y];
      if (obj & 0x80) continue;
      for (;; obj = r[FV_OBJ_DRAW_NEXT + obj]) {
        if (obj & 0x80) break;
        int idx = obj;
        int base = r[FV_OBJ_TEMPLATE_OFFSET + idx] | (r[FV_OBJ_TEMPLATE_OFFSET + idx + 1] << 8);
        if ((base & 0x1F) || base + 0x20 > 0x540) continue;
        CtObjTile asm4[4];
        CtDecodeSpriteAssembly(r, rom, len, idx, asm4);  // the production port (src/render/oam.c)
        for (int t = 0; t < 4; t++) {
          int o = 0x14802 + base + t * 8, ot = 0x14806 + base + t * 8;   // $7F4802 / $7F4806 templates
          int yb = (uint8_t)asm4[t].yoff;
          checked++;
          if ((asm4[t].xoff & 0xFFFF) != (r[o] | (r[o + 1] << 8))) badX++;
          if (yb != r[o + 2]) badY++;
          if (asm4[t].tile != r[ot]) badTile++;
          // 0x10 = the position-based OBJ-priority bit (prio 2->3), added later by the C0/9B4D stage
          if (yb < 0xE8) { attrChk++; if ((asm4[t].attr & ~0x10) != (r[ot + 1] & ~0x10)) badAttr++; }
        }
      }
    }
  }
  printf("checkdecode: %d offsets over %d frames -> X mism=%d Y mism=%d | tile mism=%d/%d | attr mism=%d/%d (on-screen)\n",
         checked, frames, badX, badY, badTile, checked, badAttr, attrChk);
  CtOracleDestroy(s); free(rom);
  return (badX || badY || badTile || badAttr) ? 1 : 0;
}

// --movetest: after the input script reaches gameplay, press each direction and report the change in the
// lead's world position ($1800/$1880). All zero means the script left a locked (cutscene/dialogue) state.
int runMoveTest(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  const uint8_t* r = s->ram;
  // try to clear the intro cutscene/dialogue: mash A, probing for player control each round
  int dirs[4] = { 0x10, 0x20, 0x40, 0x80 }; const char* nm[4] = { "Up", "Down", "Left", "Right" };
  for (int k = 0; k < 200; k++) {
    for (int i = 0; i < 6; i++) { s->input1->currentState = 0x100; CtOracleRunFrame(s); }   // A
    for (int i = 0; i < 14; i++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
    if ((k % 20) == 19) {                              // probe: does Right move Crono?
      int x0 = r[0x1810] | (r[0x1811] << 8), y0 = r[0x1890] | (r[0x1891] << 8);
      for (int i = 0; i < 16; i++) { s->input1->currentState = 0x80; CtOracleRunFrame(s); }
      s->input1->currentState = 0;
      int x1 = r[0x1810] | (r[0x1811] << 8), y1 = r[0x1890] | (r[0x1891] << 8);
      printf("  k=%d: Right16 dX=%d dY=%d world=%d,%d\n", k, x1 - x0, y1 - y0, x1, y1);
      if (x1 != x0) { printf("  -> PLAYER CONTROL reached at k=%d\n", k); break; }
    }
  }
  printf("  (final movement test)\n");
  for (int d = 0; d < 4; d++) {
    int x0 = r[0x1810] | (r[0x1811] << 8), y0 = r[0x1890] | (r[0x1891] << 8);
    for (int i = 0; i < 40; i++) { s->input1->currentState = dirs[d]; CtOracleRunFrame(s); }
    s->input1->currentState = 0; for (int i = 0; i < 4; i++) CtOracleRunFrame(s);
    int x1 = r[0x1810] | (r[0x1811] << 8), y1 = r[0x1890] | (r[0x1891] << 8);
    printf("  hold %-5s 40f -> Crono(0x10) dX=%d dY=%d  (now world %d,%d)\n", nm[d], x1 - x0, y1 - y0, x1, y1);
  }
  // does the OBJ-assembly $7F4Bxx reload while Crono walks? (the template-loader question)
  static uint8_t snap[0x640];
  for (int j = 0; j < 0x640; j++) snap[j] = s->ram[0x14BC0 + j];
  int cx0 = r[0x1810] | (r[0x1811] << 8);
  for (int i = 0; i < 64; i++) { s->input1->currentState = (cx0 > 5600) ? 0x40 : 0x80; CtOracleRunFrame(s); }  // walk
  s->input1->currentState = 0;
  int chg = 0, first = -1;
  for (int j = 0; j < 0x640; j++) if (s->ram[0x14BC0 + j] != snap[j]) { chg++; if (first < 0) first = j; }
  printf("  $7F4Bxx (OBJ assembly) changed over 64 walk frames: %d bytes%s\n",
         chg, first < 0 ? "" : (chg ? "" : ""));
  if (first >= 0) printf("    first change @ $7F%04X\n", 0x4BC0 + first);
  CtOracleDestroy(s); free(rom);
  return 0;
}

// --checkxform: the actor -> screen transform (C0/AB45..ABA1): $0A00 (X) / $0A80 (Y) = (world $1800/$1880 >> 4)
// - camera, with cameraX = ($1D0A << 3) + ($1D87 & 7) and cameraY = ($1D0E << 3) + ($1D89 & 7). Stateless.
int runCheckXform(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  int frames = 180, checked = 0, badX = 0, badY = 0, shown = 0;
  for (int f = 0; f < frames; f++) {
    s->input1->currentState = (f & 8) ? 0x20 : 0;
    CtOracleRunFrame(s);
    const uint8_t* r = s->ram;
    for (int Y = 0x7E; Y >= 0; Y -= 2) {                 // iterate the live sprites (the $0E00/$0E81 chains)
      int obj = r[FV_DRAW_BUCKET_HEAD + Y];
      if (obj & 0x80) continue;
      for (;; obj = r[FV_OBJ_DRAW_NEXT + obj]) {
        if (obj & 0x80) break;
        int idx = obj, myX, myY;
        CtActorScreenCoords(r, idx, &myX, &myY);          // the production port (src/render/oam.c)
        int oraX = (r[0x0A00 + idx] | (r[0x0A01 + idx] << 8)) & 0x1FF;
        int oraY = (r[FV_OBJ_SCREEN_Y + idx] | (r[FV_OBJ_SCREEN_Y + 1 + idx] << 8)) & 0x1FF;
        checked++;
        if (myX != oraX) { badX++; if (shown < 6) { shown++; printf("  idx %02X X: mine=%d ora=%d\n", idx, myX, oraX); } }
        if (myY != oraY) badY++;
      }
    }
  }
  printf("checkxform: %d coords compared over %d frames -> X mismatches=%d Y mismatches=%d\n", checked, frames, badX, badY);
  CtOracleDestroy(s); free(rom);
  return (badX || badY) ? 1 : 0;
}

// --checksort: can the Y-bucket sprite list ($0E00 heads, $0E81 chains) be rebuilt from scratch each frame?
// Rebuilds it from the active sprites ($1B80 != 0), inserting at the bucket head (C0/A9CD), and compares with
// the oracle's $0E00/$0E81. Zero mismatches means a stateless port works; otherwise the order is history-dependent.
int runCheckSort(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  int frames = 180, badHead = 0, badNext = 0, frbad = 0, ins = 0;
  for (int f = 0; f < frames; f++) {
    s->input1->currentState = (f & 8) ? 0x20 : 0;
    CtOracleRunFrame(s);
    const uint8_t* r = s->ram;
    uint8_t e00[0x100], e81[0x100], e80[0x100], e01[0x100];
    for (int i = 0; i < 0x100; i++) { e00[i] = 0x80; e81[i] = 0x80; e80[i] = 0x80; e01[i] = 0x80; }
    for (int idx = 0; idx < 0x100; idx += 2) {          // insert active sprites at the bucket head
      if (!(r[FV_OBJ_ARC_ARMED + idx])) continue;
      int bucket = (r[FV_OBJ_SCREEN_Y + idx] >> 1) & 0xFE;        // sprite Y low byte -> bucket
      int head = e00[bucket];
      if (head & 0x80) { e00[bucket] = (uint8_t)idx; e80[idx] = 0x80; e81[idx] = 0x80; }
      else { e80[head] = (uint8_t)idx; e81[idx] = (uint8_t)head; e00[bucket] = (uint8_t)idx; }
      e01[idx] = 0; ins++;
    }
    int fb = 0;
    for (int b = 0; b < 0x80; b++) if (e00[b] != r[FV_DRAW_BUCKET_HEAD + b]) { badHead++; fb++; }
    for (int idx = 0; idx < 0x100; idx += 2) if (r[FV_OBJ_ARC_ARMED + idx] && e81[idx] != r[FV_OBJ_DRAW_NEXT + idx]) { badNext++; fb++; }
    if (fb) frbad++;
  }
  printf("checksort: %d inserts over %d frames -> head mismatches=%d next mismatches=%d (%d frames differ)\n",
         ins, frames, badHead, badNext, frbad);
  CtOracleDestroy(s); free(rom);
  return (badHead || badNext) ? 1 : 0;
}

