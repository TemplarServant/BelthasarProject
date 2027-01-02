// world_vehicle.c -- boarding and leaving a vehicle ($027E 4 / 5), out of world.c (D8).
#include "rom_tables.h"
#include "world.h"
#include "ct_owobj.h"   // the ambient-object block ABI (offsets/class shared with the host)
#include "romview.h"  // the ROM's tables from ct_assets.dat (CT_ASSET_TABLE): every read of g_owRom goes through it
#include "tables/ow_anim.h"  // ROM $C3:E000..EFFF: the anim sub-VM's pointer table + bytecode
#include <string.h>
#include <stddef.h>   // ptrdiff_t (the draw list maps a block pointer back to its index)
#include <stdio.h>      // CT_MAILTRACE only (env-gated debug trace in CtWorldSoundRequest)
#include <stdlib.h>
#include "world_epoch.h"
#include "world_dactyl.h"
#include "world_vehicle.h"
#include "world_ram.h"
#include "menu_ram.h"
#include "battle_ram.h"
#include "bank7f_ram.h"

// ---- Boarding and leaving a vehicle ($027E 4 / 5) ----
// `$028F` names the vehicle: 2 = the Epoch (record $0290 x, $0292 y, $0294 flags -- bits 0-1 the members aboard, 5 the
// wings, 6 riding, 7 present), 3 = the other one ($029A / $029C / $029E, only on loc 1F3). C2/3AB1, one more member aboard:
// `LDA $028F / ASL A / TAX / JMP ($3ABA,X)` -> 3AC3 `INC $0294` / 3AC7 `INC $029E` (0 / 1: nothing).
void owVehicleAboard(uint8_t* ram) {
  if (ram[WR_BOARDING_VEHICLE] == 2) ram[WR_EPOCH_FLAGS]++;
  else if (ram[WR_BOARDING_VEHICLE] == 3) ram[WR_DACTYL_FLAGS]++;
}
// C2/34AD / 34CD (the lead) and C2/3B8E / 3BA8 (a follower), $027E = 5: the member steps out onto the vehicle's spot and
// one fewer is aboard -- every frame the module holds, so the lead and the followers count $0294 down together and the
// boarding manager (C2/321C) ends the module when it reaches 0. The lead also takes the arrival facing (`$0104 = 1`) and
// C2/3ACB's cells; a follower its position only. No tick: neither is drawn on that frame.
void owVehicleLeave(uint8_t* ram, uint8_t* B, int lead) {
  int v = ram[WR_BOARDING_VEHICLE];
  if (v != 2 && v != 3) return;                                        // 34AB / 3B8C CLC
  B[2] = 0;                                                            // 34AF STZ $0002,X
  uint16_t x = obW(ram + (v == 2 ? WR_EPOCH_X : WR_DACTYL_X)), y = obW(ram + (v == 2 ? WR_EPOCH_Y : WR_DACTYL_Y));
  obPutW(B + OWOBJ_XPOS, x); obPutW(B + OWOBJ_YPOS, y);                // 34B4-34C3 (the lead also into $0283 / $0285)
  if (lead) { obPutW(ram + WR_PARTY_X, x); obPutW(ram + WR_PARTY_Y, y); }
  ram[v == 2 ? WR_EPOCH_FLAGS : WR_DACTYL_FLAGS]--;                    // 34C8 DEC $0294 / 34E8 DEC $029E
  if (lead) {
    B[0x26] = 0;                                                       // 34EB STZ $0026,X
    ram[MR_FIELD_LEAD_FACING] = 0x01;                                                // 34EE LDA #01 / STA $0104
    ram[MR_FIELD_LEAD_TILE_X] = (uint8_t)(x >> 3); ram[MR_FIELD_LEAD_TILE_Y] = (uint8_t)(y >> 3);  // 34F3 JSR C2/3ACB
  }
}
// C2/3B6A -- a follower boarding ($027E = 4), phase table C2/3B74: it walks the lead's cell the way C2/3C39 walks the trail
// (C2/3F94 aims at `$0283 & FFF8` / `$0285 & FFF8`, then the same delta, path and velocity), and on the frame it stands
// exactly on the lead it is aboard (C2/3AB1) and hides (phase 3: no tick).
static int folBoard(uint8_t* ram, uint8_t* B) {
  switch (B[2]) {
  case 0:                                                              // C2/3DE5
    obPutW(B + 0x2A, obW(ram + WR_PARTY_X) & 0xFFF8);                  // 3DE9 JSR C2/3F94
    obPutW(B + 0x2C, obW(ram + WR_PARTY_Y) & 0xFFF8);
    folDelta(B);                                                       // 3DEC JSR C2/3FA7
    folDecidePath(ram, B);                                             // 3DEF JSR C2/3FBC
    if (B[0x29] & 0x20) folVelY(B); else folVelX(B);                   // 3DF2 JSR C2/4125
    folFaceFromVel(B);                                                 // 3DF5 JSR C2/40E4
    folWalkArm(ram, B);                                                // 3DF8 JSR C2/4184
    obPutW(B + 3, 0);                                                  // 3DFB STZ $0003,X / STZ $0004,X
    B[2] = (B[0x29] & 0x10) ? 1 : 2;                                   // 3E01 BIT #10: 1 -> 3E17, else 2 -> 3E7B
    return folBoard(ram, B);
  case 1: case 2: {                                                    // C2/3E17 (the row: X) / C2/3E7B (the column: Y)
    int row = (B[2] == 1);
    if (obW(B + (row ? OWOBJ_XPOS : OWOBJ_YPOS)) != obW(B + (row ? 0x2A : 0x2C))) obIntegrate(B);   // 3E1E / 3E82
    else {
      uint8_t n = (uint8_t)((B[0x29] & 0x0F) - 1);                     // 3E2C AND #000F / DEC A
      if (n) {
        B[0x29] = n;                                                   // 3E37 STA $0029,X
        B[2] = row ? 2 : 1;                                            // 3E3A LDA #02 / 3E9E LDA #01
        if (row) folVelY(B); else folVelX(B);                          // 3E41 JSR C2/4152 / 3EA5 JSR C2/4138
        folFaceFromVel(B);
        folWalkArm(ram, B);
      } else if (obW(B + OWOBJ_XPOS) == obW(ram + WR_PARTY_X) && obW(B + OWOBJ_YPOS) == obW(ram + WR_PARTY_Y)) {
        owVehicleAboard(ram);                                          // 3E5E JSR C2/3AB1
        B[2] = 3;                                                      // 3E63 LDA #03 / STA $0002,X
      } else { B[2] = 0; folStand(ram, B); }                           // 3E6E STZ $0002,X / JSR C2/416C
    }
    obAnimTick(ram, B);                                                // 3E76 / 3EDA JSR C2/0E1D
    return 0;
  }
  }
  return 0;                                                            // 3EDF CLC (aboard: not drawn)
}

// The event mode (`$0280 = 1`, an event cell's script running -- C2/3349, the scanner below): the lead and each follower wait
// for the script to name them a sub-script (op 08 -> `$1B3B` + 2 x slot, by the member's id), then run it inline on their own
// block (C2/0F63) each frame until its end, their place copied to `$0283` + 4 x slot / `$0285` + 4 x slot. The lead's row is
// C2:345D's second (3772 / 37A1 / 37BB), a follower's C2:3B58's (3D9C / 3DC1 / 3DE3).
static int owInlineRun(uint8_t* ram, uint8_t* B) {   // C2/0F63 on a native block: 1 = its script ended (SEC)
  uint16_t cls = obW(B);
  obRun(ram, B);
  if (obW(B)) return 0;
  obPutW(B, cls);                                                      // (op 52 ends the script, not the block)
  return 1;
}
int owEventMember(uint8_t* ram, uint8_t* B, int slot) {
  switch (B[2]) {
  case 0: {                                                            // C2/3772 / 3D9C
    uint16_t p = obW(ram + WR_EVENT_MEMBER_SCRIPT + 2 * slot);
    if (!p) return 0;
    obPutW(B + OWOBJ_PC, p); B[0x09] = 0x7F; B[OWOBJ_WAIT] = 0;        // 377B STA $0007,X / LDA #7F / STA $0009,X / STZ $000A,X
    B[2]++;
    owInlineRun(ram, B);                                            // 378B / 3DBA JSR C2/0F63
    if (slot == 0) owDactylProps(ram, B, obW(B + OWOBJ_XPOS), obW(B + OWOBJ_YPOS));   // 3790-379C: C2/39D5 (the lead only)
    return 0;
  }
  case 1:                                                              // C2/37A1 / 3DC1
    if (owInlineRun(ram, B)) B[2]++;
    { unsigned o = slot ? (obW(B + 0x24) << 2) & 0xFFFF : 0;            // 3DCF `LDA $0024,X` with M 16: the word +24/+25
      obPutW(ram + ((WR_PARTY_X + o) & 0xFFFF), obW(B + OWOBJ_XPOS)); obPutW(ram + ((WR_PARTY_Y + o) & 0xFFFF), obW(B + OWOBJ_YPOS)); }
    return 0;
  default: return 0;                                                   // C2/37BB / 3DE3 CLC
  }
}

// Returns 0 (CLC: the dispatcher bumps +3), or -1 for a branch this port does not reach ($0280 past 1).
int obFollower(uint8_t* ram, uint8_t* B) {
  if (ram[BR_PARTY_CHAR_ID + B[0x24]] & 0x80) return 0;                         // 3AEB BPL / 3AED CLC: no member in the slot
  if (ram[WR_LEAD_MODULE] != ram[WR_LEAD_MODULE_SEEN]) B[2] = 0;                            // 3AF1-3AF9
  if (ram[WR_EVENT_MODE] != ram[WR_EVENT_MODE_SEEN]) B[2] = 0;                            // 3AFC-3B04
  uint8_t mod = ram[WR_LEAD_MODULE];
  if (mod >= 1 && mod <= 3) return 0;                                  // 3B68 CLC / RTS
  if (mod == 4) return folBoard(ram, B);                               // 3B6A
  if (mod == 5) { owVehicleLeave(ram, B, 0); return 0; }               // 3B7C (3B8E / 3BA8)
  if (mod != 0) return -1;
  if (ram[MR_WORLD_LOOP_STATE] != 0 && ram[MR_WORLD_LOOP_STATE] != 1) {                          // 3B1B-3B24
    folStand(ram, B);                                                  // 3B28-3B3C (+28 &= 7F, C2/3987)
    obAnimTick(ram, B);                                                // 3B3F JSR C2/0E1D
    return 0;
  }
  if (ram[WR_EVENT_MODE] == 1) return owEventMember(ram, B, B[0x24]);     // 3B58's second row (3D9C / 3DC1 / 3DE3)
  if (ram[WR_EVENT_MODE] != 0) return -1;                                     // past C2:3B58's two rows
  switch (B[2]) {
  case 0: {                                                            // C2/3BC2
    B[2] = 1;                                                          // 3BC6 INC $0002,X
    int loc = ram[MR_FIELD_LOCATION] | (ram[MR_FIELD_LOCATION + 1] << 8);
    B[OWOBJ_ATTR] = (loc == 0x01F5) ? 0xB0 : 0xA0;                     // 3BC9-3BD7
    if (B[0x24] == 1) { B[OWOBJ_ATTR] |= 0x0A; B[0x10] = 0x20; }       // 3BDA CMP #01: palette 5, tiles from $20
    else              { B[OWOBJ_ATTR] |= 0x0C; B[0x10] = 0x40; }       // 3BF3: palette 6, tiles from $40
    B[0x11] = 0;
    obPutW(B + OWOBJ_XPOS, obW(ram + WR_PARTY_X)); obPutW(B + OWOBJ_XFRAC, 0);   // 3C05-3C0B: on the lead
    obPutW(B + OWOBJ_YPOS, obW(ram + WR_PARTY_Y)); obPutW(B + OWOBJ_YFRAC, 0);
    obPutW(B + 0x1A, 0); obPutW(B + 0x1C, 0); obPutW(B + 0x1E, 0); obPutW(B + 0x20, 0);
    obPutW(B + 3, 0);                                                  // 3C23 STZ $0003,X
    B[0x27] = B[0x28] = (uint8_t)(ram[MR_FIELD_LEAD_FACING] & 3);                    // 3C28-3C30
    B[0x26] = 0;                                                       // 3C33
    folStand(ram, B);                                                  // 3C36 JSR C2/416C
    folDecide(ram, B);                                                 //   ...and on into 3C39 the same frame
    return 0;
  }
  case 1: folDecide(ram, B); return 0;
  case 2: case 3: folPhase(ram, B, B[2]); return 0;
  }
  return -1;
}
// Piece i of the descriptor the anim sub-VM is parked on (layout of C2/0D08: +0 u8 N, then N x { s8 dX, s8 dY,
// u16 word2 }, word2 bits 0-8 = tile name, 14 = H-flip, 15 = V-flip). Multi-piece objects such as the era
// placards (ids $75..$7B, 2-4 pieces) need every piece.
int CtWorldAnimPiece(const uint8_t* B, int piece, int* dx, int* dy, int* name, int* flip) {
  if (dx) *dx = 0; if (dy) *dy = 0; if (name) *name = 0; if (flip) *flip = 0;
  const uint8_t* op = ctWorldAnimRom(B[OWOBJ_ANIMBK], obW(B + OWOBJ_ANIM));
  if (!op || op[0] != 0x04) return 0;                      // only an op-4 record names a frame
  const uint8_t* d = ctWorldAnimRom(B[OWOBJ_ANIMBK], (uint16_t)(op[1] | (op[2] << 8)));
  if (!d) return 0;
  int n = d[0];
  if (n < 1 || piece < 0 || piece >= n) return n < 1 ? 0 : n;
  // the whole piece must be inside the baked $C3 window before it is decoded
  const uint8_t* q = ctWorldAnimRom(B[OWOBJ_ANIMBK], (uint16_t)((op[1] | (op[2] << 8)) + 1 + 4 * piece));
  if (!q) return n;
  uint16_t w2 = (uint16_t)(q[2] | (q[3] << 8));
  if (dx) *dx = (int8_t)q[0];
  if (dy) *dy = (int8_t)q[1];
  if (name) *name = w2 & 0x1FF;
  if (flip) *flip = (w2 >> 14) & 3;                        // bit0 = H, bit1 = V
  return n;
}
// The inverse of op 0x30: which $C3:E000 table id produced this anim pointer (-1 = none). It lets the era
// placard read the id its own script selected, including the "?"-then-real choice worlds 1 and 2 make at run time.
int CtWorldAnimIdForPtr(int ptr, int lo, int hi) {
  if (ptr <= 0) return -1;
  if (lo < 0) lo = 0;
  if (hi > 0xA5) hi = 0xA5;
  for (int k = lo; k <= hi; k++)
    if ((unsigned)(k * 2 + 1) < CT_OWANIM_SIZE &&
        (ctOwAnimC3[k * 2] | (ctOwAnimC3[k * 2 + 1] << 8)) == ptr) return k;
  return -1;
}
int CtWorldAnimIdForDesc(int desc, int lo, int hi) {
  for (int k = lo < 0 ? 0 : lo; k <= hi && k <= 0xA5; k++) {
    const unsigned o = (unsigned)(CtWorldAnimPtrForId((unsigned)k) - 0xE000);
    if (o + 2 < CT_OWANIM_SIZE && ctOwAnimC3[o] == 0x04 && (ctOwAnimC3[o + 1] | (ctOwAnimC3[o + 2] << 8)) == desc) return k;
  }
  return -1;
}
int CtWorldAnimFrame(const uint8_t* B, int* dx, int* dy, int* name, int* flip) {
  return CtWorldAnimPiece(B, 0, dx, dy, name, flip);
}

void obSignNorm(uint8_t* B) {                // C2/1759: a negative int word -> 0xFFFF if its frac is
  if (obW(B + OWOBJ_XPOS) & 0x8000) obPutW(B + OWOBJ_XPOS, obW(B + OWOBJ_XFRAC) ? 0xFFFF : 0x0000);  // nonzero else 0; non-neg -> 0
  else                        obPutW(B + OWOBJ_XPOS, 0x0000);
  if (obW(B + OWOBJ_YPOS) & 0x8000) obPutW(B + OWOBJ_YPOS, obW(B + OWOBJ_YFRAC) ? 0xFFFF : 0x0000);
  else                        obPutW(B + OWOBJ_YPOS, 0x0000);
}
// Op 34 natives (obNative): 78A1 = the on-screen test -> $00, 754D/7598 = the bird spawner's aiming pair. The RNG is
// the ROM byte table C0:FE00 indexed by the free-running $1B30 (C2/2336). A target the port does not have is reported
// once on stderr and skipped. disasm/notes/ow_objvm.md, ow_object_natives.md.
static uint8_t obRnd(uint8_t* ram) {               // C2/2336
  // (`LDA $C0FE00,X` reads the ROM: the WRAM copy at $7F:E000 is the harness's staging, which C2/27DE's packets overwrite)
  uint8_t v = (g_owRom || CtRomViewHas(0xFE00)) ? owRB(0xFE00 + ram[WR_RNG_TABLE_CURSOR]) : ram[B7_IMAGE(B7_WORLD_STAGED_RANDOM) + ram[WR_RNG_TABLE_CURSOR]];
  ram[WR_RNG_TABLE_CURSOR]++;
  return v;
}
// C2/0568 (H) / C2/066C (V), called by an object: `$00 & 3` picks the layer (1 = BG1, 2 = BG2) and `$01` is the signed
// pixel step. The pixel loops (C2/0607 / 059D, C2/070B / 06A1) are owStepH/owStepV, the player camera's steppers; with
// no stream (the --checkowobj harness) only the scroll word moves. disasm/notes/ow_camera.md.
CtWorldStream* g_obStream;
void obScroll(uint8_t* ram, int bg, int vert, int step) {
  if (g_obStream) owDispatchScratch(ram, bg, step);  // the dispatcher runs, and writes its words, on a zero step too
  if (!step) return;
  if (g_obStream) {
    if (vert) owStepV(g_obStream, ram, bg, step); else owStepH(g_obStream, ram, bg, step);
  } else {
    owScrollWord(ram, bg, vert, step);
  }
}
// C2/1784 (X, the +12/+14 pair) / C2/17AB (Y, +16/+18): "did the accumulator reach a whole pixel". For a
// negative int word it tests the high word of the 32-bit negation (`CLC / LDA frac / EOR #FFFF / ADC #1 /
// LDA int / EOR #FFFF / ADC #0 / BEQ`), otherwise the int word itself; the step handed on is the int
// word's low byte (`SEP #20 / LDA $0014,X / STA $01`).
int obWholeStep(const uint8_t* fracp, const uint8_t* intp, int* out) {
  uint16_t i = obW(intp), a = i;
  if (i & 0x8000) {
    uint32_t lo = (uint32_t)(uint16_t)~obW(fracp) + 1u;
    a = (uint16_t)((uint16_t)~i + (lo > 0xFFFF ? 1 : 0));
  }
  if (a == 0) return 0;
  *out = (int8_t)(uint8_t)i;
  return 1;
}
// Class $7849 -- a native object (allocated by op 0x35 `35 49 78`) and a parallax nudge: every fourth
// frame (+22 & 3 == 0) it scrolls BG1 only one pixel right (C2/0568); CLC keeps the object. World 5's
// bootstrap installs it (`$7F:0439`), so while the attract's flyover pans BG1 and BG2 left at 1 px/frame
// with op 0x32, BG1 gives one pixel back in four.
int obClass7849(uint8_t* ram, uint8_t* B) {
  B[0x22]++;
  if ((B[0x22] & 3) == 0) obScroll(ram, 0, 0, 1);
  return 0;                                        // CLC
}
// The pass's own JSL C7/0004: a native that posts to the sound driver inline (C2/2F0F, C2/2F49) stays in bank C7 while
// every NMI met finds the pass incomplete (`$4C` bit 0, C2/0178 `JMP C2/033D`). The host prices the JSL on its own SPC
// (g_owSound.post: NMIs crossed) and holds the world that many frames (the host). ow_party_followers.md sec. 6.
CtSoundPort g_owSound;
int g_owSuspendNmis = 0;      // NMIs the pass's inline JSL crossed: the pass is suspended until they are spent
int g_owResumeBlock = -1;     // ...on this block (its script resumes at its saved pc)
void CtWorldSetSoundPort(const CtSoundPort* port) { if (port) g_owSound = *port; else memset(&g_owSound, 0, sizeof g_owSound); }
CtWorldLeadSlotFn g_owLeadSlot = NULL;       // the host's mover, called in the lead's slot of the pass
void* g_owLeadSlotCtx = NULL;
void CtWorldSetLeadSlot(CtWorldLeadSlotFn fn, void* ctx) { g_owLeadSlot = fn; g_owLeadSlotCtx = ctx; }
int CtWorldTakePassSuspend(void) { int n = g_owSuspendNmis; g_owSuspendNmis = 0; return n; }
void (*g_owIrisCircle)(uint8_t* wram128, uint8_t arg);   // C3/0077, the host's (CtWorldSetIrisCircle, below)
void obNative(uint8_t* ram, uint8_t* B, uint16_t addr) {
  if (addr == 0x48A9) { owEpochPose(ram, B); return; }   // C2/48A9: the Epoch's pose for its facing (its trip scripts' `34 A9 48`)
  if (addr == 0x2F0F) {
    // C2/2F0F -- the zoning arm of the loader script: the world's song for the arrival cell (`$1B9B` at C2/62ED's region,
    // or $7E29AE when a field song is held, $7F01ED) to $1E01 / $02AE, the command 10 .. FF 80, posted inline (2F49 JSL
    // C7/0004). disasm/notes/overworld_music.md.
    uint8_t song;
    if (ram[B7_IMAGE(B7_SONG_HELD)]) song = ram[MR_FIELD_SONG_ID];
    else song = ram[WR_REGION_SONG + CtWorldRegion(ram, ram[MR_FIELD_LEAD_TILE_X] >> 1, ram[MR_FIELD_LEAD_TILE_Y] >> 1)];
    ram[BR_SOUND_CMD + 1] = song; ram[MR_WORLD_SONG_PLAYING] = song;
    ram[BR_SOUND_CMD] = 0x10; ram[BR_SOUND_CMD + 2] = 0xFF; ram[BR_SOUND_CMD + 3] = 0x80;
    if (g_owSound.post) { int n = g_owSound.post(g_owSound.ctx, ram, NULL); if (n > 0) g_owSuspendNmis = n; }
    return;
  }
  if (addr == 0x7BC4) {
    // C2/7BC4 -- `STZ $00 / LDA $7F00F7 / BIT #02 / BEQ / INC $00 / RTS`: a story bit into $00 for the script's next test.
    ram[0x00] = (ram[B7_IMAGE(B7_FIONA_FOREST)] & 0x02) ? 1 : 0;
    return;
  }
  if (addr == 0x7B44) {
    // C2/7B44 -- `LDA $7F00AA / ORA #01 / STA $7F00AA / RTS`: a story bit (1F7, the Day of Lavos: `34 44 7B`).
    ram[B7_IMAGE(B7_LAVOS_DAY)] |= 0x01;
    return;
  }
  if (CtWorldMapNative(ram, addr)) return;
  if (addr == 0x7BD8) {
    // C2/7BD8 -- the tiles of the Black Omen's light at $7F:9000: a blank one (0x100 of 00), 0x40 of FF, then the 32 bytes
    // of C2:7C28, each at Y and Y + 0x20, two on, 0x30 skipped at every sixteenth.
    uint8_t* tiles = ram + B7_IMAGE(B7_WORLD_UNPACK);
    memset(tiles, 0x00, 0x100);
    memset(tiles + 0x100, 0xFF, 0x40);
    unsigned y = 0;
    for (unsigned k = 0; k < 0x20; k++) {
      tiles[y] = tiles[y + 0x20] = owRB(ROM_OMEN_LIGHT_TILES + k);
      y += 2;
      if (!(y & 0x0F)) y += 0x30;
    }
    return;
  }
  if (addr == 0x7C48 || addr == 0x7C4F) {
    // C2/7C48 `LDA $00 / STA $7F00CE / RTS` and C2/7C4F, the same to $7F00DA (M = 8): the byte the script staged in $00 (op
    // 13) into how the party comes to Lavos and into the step of the Black Omen's story after Queen Zeal, which scenes 06B
    // and 1D3 test. disasm/notes/black_omen_after_zeal.md.
    ram[B7_IMAGE(addr == 0x7C48 ? B7_LAVOS_APPROACH : B7_OMEN_STORY_STEP)] = ram[0x00];
    return;
  }
  if (addr == 0x7B4F) {
    // C2/7B4F -- `LDA $7F019A / ORA #08 / STA $7F019A / RTS`: its sibling, the same shape on another story byte.
    ram[B7_IMAGE(B7_STORY_019A)] |= 0x08;
    return;
  }
  if (addr == 0x7B5A) {
    // C2/7B5A -- `LDX #9000 / STX $0303 / LDA #7F / STA $0305 / LDX #0009 / LDA $C6FDF0,X (16) / STA $0300 / LDA $C6FDF2,X /
    // STA $0302 / JSL C3/0002`: the packet at C6:FDF0's entry 3 decompressed into $7F:9000 (C3/0557), the world's picture
    // data (1F6 after the Blackbird's panorama: `34 5A 7B`).
    owFarLzTo(ram, 0x7F, B7_WORLD_UNPACK, 0xFDF0, 0x0009);
    return;
  }
  if (addr == 0x7B9F) {
    // C2/7B9F -- the same shape into $7E:C600 (`LDA #7E / STA $0305 / LDX #C600 / STX $0303`) from C6:FEA0's entry 18
    // (`LDX #0036`).
    owFarLzTo(ram, 0x7E, WR_PALETTE_FRAMES + 0x600, 0xFEA0, 0x0036);
    return;
  }
  if (addr == 0x7BD1) {
    // C2/7BD1 -- `LDA $00 / STA $7E29AE / RTS` with M = 8 (C2/180E SEP #20): the song C2/2F0F plays while $7F01ED holds it.
    // The scripts set $00 just before with op 0x13 (1F4: `13 00 00 0D` / `34 D1 7B`).
    ram[MR_FIELD_SONG_ID] = ram[0x00];
    return;
  }
  if (addr == 0x78A1) {
    uint16_t dx = (uint16_t)(obW(B + OWOBJ_XPOS) - CtWorldScrollAt(ram, WR_BG2HOFS_SHADOW) + 0x10);
    if (dx >= 0x8000) dx += 0x600;
    uint16_t dy = (uint16_t)(obW(B + OWOBJ_YPOS) - CtWorldScrollAt(ram, WR_BG2VOFS_SHADOW) + 0x10);
    if (dy >= 0x8000) dy += 0x400;
    ram[0x00] = (dx < 0x120 && dy < 0x110) ? 1 : 0;
  } else if (addr == 0x7575) {                     // gull aim (C2/7575): X = 0x178 + the full RNG byte (the fair's
    uint8_t rnd = obRnd(ram);                       // centre, unmasked), Y = ((camV>>3)+0x20)<<3 just below view.
    obPutW(B + OWOBJ_XPOS, (uint16_t)(0x178 + rnd));       // (the burst master calls this one, not 0x754D)
    obPutW(B + OWOBJ_YPOS, (uint16_t)((((CtWorldScrollAt(ram, WR_BG2VOFS_SHADOW) >> 3) + 0x20) << 3)));
  } else if (addr == 0x754D) {                     // re-aim position: random X in view, Y below it
    uint8_t rnd = (uint8_t)(obRnd(ram) & 0x7F);
    obPutW(B + OWOBJ_XPOS, (uint16_t)(((CtWorldScrollAt(ram, WR_BG2HOFS_SHADOW) >> 3) << 3) + rnd + 0x40));
    obPutW(B + OWOBJ_YPOS, (uint16_t)((((CtWorldScrollAt(ram, WR_BG2VOFS_SHADOW) >> 3) + 0x20) << 3)));
  } else if (addr == 0x7598) {                     // launch velocity from the ROM table
    int i = (obRnd(ram) & 0x0F) * 8;
    // (C2/75A6-75BB `LDA $C6F640,X` .. read the ROM; the $7F:E100 copy is the harness's staging, as obRnd's)
    if (g_owRom || CtRomViewHas(ROM_WORLD_LAUNCH_VELOCITIES)) { for (int k = 0; k < 8; k++) B[OWOBJ_VELXF + k] = owRB(ROM_WORLD_LAUNCH_VELOCITIES + i + k); }
    else { const uint8_t* t = ram + B7_IMAGE(B7_WORLD_STAGED_LAUNCH) + i;
      memcpy(B + OWOBJ_VELXF, t, 8); }                    // velXfrac/velXint/velYfrac/velYint
  } else if (addr == 0x79E0) {
    // C2/79E0: a random nudge right, 0..48 px -- it spreads the attract 1F7's earth fragments (`34 E0 79`) across the
    // screen. X += the high byte of RNG * $30, rounded on the low byte's bit 7 (`LDA $4216 / BMI -> LDA $4217 / INC A`).
    uint8_t rnd = obRnd(ram);
    unsigned p = (unsigned)rnd * 0x30u;
    unsigned add = ((p >> 8) + ((p & 0x80) ? 1u : 0u)) & 0xFFu;
    obPutW(B + OWOBJ_XPOS, (uint16_t)(obW(B + OWOBJ_XPOS) + add));
  } else if (addr == 0x48CD) {
    // C2/48CD: a leap of 0x200 px along the X velocity (-0x200 when +1C is negative), then the world wrap C2/1CB8.
    // The attract 1F0's Epoch calls it (`34 CD 48` at $7F:141C) between rounds of its flight loop ($7F:1492).
    uint16_t d = (obW(B + OWOBJ_VELXI) & 0x8000) ? 0xFE00 : 0x0200;
    obPutW(B + OWOBJ_XPOS, (uint16_t)(obW(B + OWOBJ_XPOS) + d));
    obWrapWorld(B);
  } else if (addr == 0x786F) {
    // C2/786F: the party into the overworld's own cells -- $7E2980..2982 -> $1BA3..1BA5. The attract's 2300 A.D.
    // walkers read them back (`17 22 A4 1B` / `1F 22 03 07`) to pick each member's script.
    ram[WR_PARTY_CHAR_ID_COPY] = ram[BR_PARTY_CHAR_ID];
    ram[WR_PARTY_CHAR_ID_COPY + 1] = ram[BR_PARTY_CHAR_ID + 1];
    ram[WR_PARTY_ID_COPY_SEAT2] = ram[BR_PARTY_CHAR_ID + 2];
  } else if (addr == 0x79C8) {
    // C2/79C8: gravity -- the block's vertical velocity (+1E fraction, +20 pixels) gains 0x2000 a call, the carry into the
    // pixels (`CLC / LDA $001E,X / ADC #2000 / STA $001E,X / LDA $0020,X / ADC #0000`): the party's arcs out of Heckran's
    // whirlpool onto the shore by Lucca's house (world 0's event script, $7F:12D2...).
    uint32_t v = (uint32_t)obW(B + 0x1E) + 0x2000u;
    obPutW(B + 0x1E, (uint16_t)v); obPutW(B + 0x20, (uint16_t)(obW(B + 0x20) + (v >> 16)));
  } else if (addr == 0x7AFC || addr == 0x7B20) {
    // The Black Omen's picture loaders (the 1F6 cutscene, $7F:0668 / $067E): `LDX #9000 / STX $0303 / LDA #7F / STA $0305 /
    // LDX $08 / REP #20 / LDA tbl,X / STA $0300 / SEP #20 / LDA tbl+2,X / STA $0302 / JSL C3/0002` -- the packet the record at
    // tbl + `$08` names (the script's `13 08 00 nn`), C6:FE20 for 7AFC, C6:FF40 for 7B20, into $7F:9000; op 0x03 then sends it.
    owFarLzTo(ram, 0x7F, B7_WORLD_UNPACK, addr == 0x7AFC ? 0xFE20 : 0xFF40, (uint16_t)(ram[0x08] | (ram[0x09] << 8)));
  } else if (addr == 0x7C56 || addr == 0x7C97) {
    // ...and its wave: two indirect HDMA channels on BG2's scroll. 7C56: `$8A35 = $8A38 = F0`, `$8A3B = 00`, channel 1 = DMAP
    // 42 (indirect, two writes) to $210F (BG2HOFS) from $7E:8A35, `TSB $4A` #02; 7C97 the same on channel 2 to $2110 (BG2VOFS)
    // from $7E:8A42, #04. Each zeroes its caller's +26 and fills its two line buffers with 0 (`STA $8B56 / MVN` over 0x460
    // bytes: $8B56-$8FB5; $9176-$95D5). The tables' pointers are the NMI's copies of $8A21/$8A23 and $8A25/$8A27 (C2/02B2).
    int two = (addr == 0x7C97);
    unsigned t = two ? WR_HDMA_TABLE2 : WR_HDMA_TABLE1, buf = two ? WR_HDMA_LINES2_A : WR_HDMA_LINES1_A;
    ram[t] = 0xF0; ram[t + 3] = 0xF0; ram[t + 6] = 0x00;
    CtWorldHdmaSet(two ? 2 : 1, 0x42, two ? 0x10 : 0x0F, (uint16_t)t);
    ram[WR_HDMAEN_SHADOW] |= (uint8_t)(two ? 0x04 : 0x02);
    B[0x26] = 0;
    memset(ram + buf, 0, 0x460);
  } else if (addr == 0x7CD8 || addr == 0x7D5E) {
    // ...its step, once a frame from each wave child: `INC $0026,X`; on an even count the table reads buffer A while buffer B,
    // shifted one line (`MVN` 0x1BE bytes from B + 2), becomes A; on an odd count the other way round -- then the newest
    // line, the last word of the buffer just written: `+24 += 10`, C2/225E's sine of it, its magnitude times the amplitude
    // +22 through $4202/$4203, the product's high byte, the sign put back.
    int v = (addr == 0x7D5E);
    unsigned A = v ? WR_HDMA_LINES2_A : WR_HDMA_LINES1_A, Bb = v ? WR_HDMA_LINES2_A + 0x2A0 : WR_HDMA_LINES1_B, ptr = v ? WR_HDMA_TABLE2_PTRS : WR_HDMA1_PTR_A;
    B[0x26]++;
    unsigned dst, last;
    if (!(B[0x26] & 1)) { dst = A; memmove(ram + A, ram + Bb + 2, 0x1BE); last = A + 0x1BE; }
    else                { dst = Bb; memmove(ram + Bb, ram + A + 2, 0x1BE); last = Bb + 0x1BE; }
    obPutW(ram + ptr, (uint16_t)dst); obPutW(ram + ptr + 2, (uint16_t)(dst + 0xE0));
    obPutW(ram + 0x10, (uint16_t)last); ram[0x12] = 0x7E;
    obPutW(B + 0x24, (uint16_t)(obW(B + 0x24) + 0x0010));
    int s = owSine(obW(B + 0x24));
    unsigned mag = (unsigned)(s < 0 ? -s : s) & 0xFF;
    unsigned prod = (mag * B[0x22]) >> 8;
    obPutW(ram + last, (uint16_t)(s < 0 ? (0x10000 - prod) & 0xFFFF : prod));
  } else if (addr == 0x7A0C || addr == 0x7A31) {
    // C2/7A0C / C2/7A31 -- a random place, two draws of C2/2336 (1F7, the Day of Lavos: the rain's needles):
    //   JSR C2/2336 / REP #20 / LDX $4E / AND #00FF / CLC / ADC #0220 (7A31: #00E0) / STA $0014,X / SEP #20
    //   JSR C2/2336 / REP #20 / LDX $4E / AND #00FF / CLC / ADC #0038 (7A31: #FFB8) / STA $0018,X / RTS
    int b = (addr == 0x7A31);
    obPutW(B + OWOBJ_XPOS, (uint16_t)(obRnd(ram) + (b ? 0x00E0 : 0x0220)));
    obPutW(B + OWOBJ_YPOS, (uint16_t)(obRnd(ram) + (b ? 0xFFB8 : 0x0038)));
    CtWorldRandomPlace(ram, B, 1);                         // (for the widescreen's sides, a mod)
  } else if (addr == 0x7A56) {
    // C2/7A56 -- the record's static (1F7): BG1's and BG2's H scroll a line at a time from one indirect table ($7E:8A35,
    // channels 1 and 2, `TSB $4A` #06). Buffer A ($8B56) = ROM C0:0000-01BF, buffer B ($8DF6) = the word $20 down 0x1C0
    // bytes. disasm/notes/ow_objvm.md, "The natives of 2026-11-18".
    ram[WR_HDMA_TABLE1] = 0xF0; ram[WR_HDMA_TABLE1 + 3] = 0xF0; ram[WR_HDMA_TABLE1 + 6] = 0x00;
    CtWorldHdmaSet(1, 0x42, 0x0D, WR_HDMA_TABLE1); CtWorldHdmaSet(2, 0x42, 0x0F, WR_HDMA_TABLE1);
    ram[WR_HDMAEN_SHADOW] |= 0x06;
    for (int i = 0; i < 0x1C0; i++) ram[WR_HDMA_LINES1_A + i] = owRB(i);
    ram[WR_HDMA_LINES1_B] = ram[WR_BG1HOFS_SHADOW]; ram[WR_HDMA_LINES1_B + 1] = ram[WR_BG1HOFS_SHADOW + 1];
    for (int i = 0; i < 0x1BF; i++) ram[WR_HDMA_LINES1_B + 2 + i] = ram[WR_HDMA_LINES1_B + i];       // (MVN copies upward byte by byte: the word repeats)
  } else if (addr == 0x7AAF) {
    // C2/7AAF -- its step: both table pointers 0x40 on, back to $8B56 from $8D16 (`CLC / ADC #0040 / CMP #8D16 / BCC /
    // LDA #8B56`), each on its own.
    for (unsigned p = WR_HDMA1_PTR_A; p <= WR_HDMA1_PTR_B; p += 2) {
      unsigned v = (obW(ram + p) + 0x0040) & 0xFFFF;
      if (v >= WR_HDMA_LINES1_A + 0x1C0) v = WR_HDMA_LINES1_A;
      obPutW(ram + p, (uint16_t)v);
    }
  } else if (addr == 0x7ADA) {
    // C2/7ADA -- `$8A21 = 8B56`, `$8A23 = 8C36`: the table reads buffer A (the static).
    obPutW(ram + WR_HDMA1_PTR_A, WR_HDMA_LINES1_A); obPutW(ram + WR_HDMA1_PTR_B, WR_HDMA_LINES1_A + 0xE0);
  } else if (addr == 0x7AEB) {
    // C2/7AEB -- `$8A21 = 8DF6`, `$8A23 = 8ED6`: buffer B (the plain scroll).
    obPutW(ram + WR_HDMA1_PTR_A, WR_HDMA_LINES1_B); obPutW(ram + WR_HDMA1_PTR_B, WR_HDMA_LINES1_B + 0xE0);
  } else if (addr == 0x7911) {
    // C2/7911 -- a window circle a frame into the double buffer (1F3's Magic Cave: the pulsing disc): the buffer by +24
    // bit 0 to $8A21 / $0356 and the other half to $8A23, the low bytes of +14 / +18 / +22 to $0350 / $0352 / $0354,
    // JSL C3/0008. disasm/notes/ow_objvm.md, "The natives of 2026-11-18".
    unsigned buf = (B[0x24] & 1) ? WR_HDMA_LINES1_B : WR_HDMA_LINES1_A;
    obPutW(ram + WR_HDMA1_PTR_A, (uint16_t)buf); obPutW(ram + WR_CIRCLE_LINES_PTR, (uint16_t)buf);
    obPutW(ram + WR_HDMA1_PTR_B, (uint16_t)(buf + 0xE0));
    B[0x24]++;
    ram[WR_CIRCLE_X] = B[0x14]; ram[WR_CIRCLE_Y] = B[0x18]; ram[WR_CIRCLE_RADIUS] = B[0x22];
    ram[WR_CIRCLE_LINES_PTR + 2] = 0x7E;
    if (g_owIrisCircle) g_owIrisCircle(ram, 0x00);
  } else if (addr == 0x7957) {
    // C2/7957 -- channel 2 on the window (65,000,000 B.C., the impact's white disc over the 1F3 hill, playthrough leg 104):
    //   7957 SEP #20 / LDA #F0 / STA $7E8A42 / STA $7E8A45 / TDC / STA $7E8A48
    //   7968 LDY #2841 / STY $4320 / LDY #8A42 / STY $4322 / LDA #7E / STA $4324 / STA $4327 / LDA #04 / TSB $4A / RTS
    // (the same as C6/E470: DMAP 41, indirect, two writes to $2128-$2129 = WH2 / WH3).
    ram[WR_HDMA_TABLE2] = 0xF0; ram[WR_HDMA_TABLE2 + 3] = 0xF0; ram[WR_HDMA_TABLE2 + 6] = 0x00;
    CtWorldHdmaSet(2, 0x41, 0x28, WR_HDMA_TABLE2); ram[WR_HDMAEN_SHADOW] |= 0x04;
  } else if (addr == 0x7981) {
    // C2/7981 -- its circle a frame into channel 2's double buffer ($9176 / $9416 by +24 bit 0, after the INC) through
    // JSL C3/0008 with A = 01; then $8A25 = the buffer and $8A27 = it + E0. disasm/notes/ow_objvm.md, "Source notes".
    B[0x24]++;
    unsigned buf = (B[0x24] & 1) ? WR_HDMA_LINES2_A + 0x2A0 : WR_HDMA_LINES2_A;
    obPutW(ram + WR_CIRCLE_LINES_PTR, (uint16_t)buf); ram[WR_CIRCLE_LINES_PTR + 2] = 0x7E;
    ram[WR_CIRCLE_X] = B[0x14]; ram[WR_CIRCLE_Y] = B[0x18]; ram[WR_CIRCLE_RADIUS] = B[0x22];
    if (g_owIrisCircle) g_owIrisCircle(ram, 0x01);
    unsigned b356 = ram[WR_CIRCLE_LINES_PTR] | (ram[WR_CIRCLE_LINES_PTR + 1] << 8);
    obPutW(ram + WR_HDMA_TABLE2_PTRS, (uint16_t)b356); obPutW(ram + WR_HDMA_TABLE2_PTRS + 2, (uint16_t)(b356 + 0xE0));
  } else {
    // An op-0x34 target this port does not have: C2/1807 `JMP ($005B)` runs whatever C2 routine the script names,
    // so skipping it silently changes what the script branches on later. Name it (once per address).
    static uint16_t said[32]; static int nsaid = 0;
    int seen = 0;
    for (int i = 0; i < nsaid; i++) if (said[i] == addr) seen = 1;
    if (!seen && nsaid < 32) { said[nsaid++] = addr;
      fprintf(stderr, "owobj: op 34 -> C2/%04X is an UNDERIVED native -- advancing 3 without running it\n", addr); }
  }
}

// Op 0x30 (C2/160F -> C2/1CDA) sets the anim sub-script pointer +0B/+0C: C2/1CDC `AND #$00FF / ASL A / TAX / LDA
// $C3E000,X`, a direct 8-bit index into the word table at $C3:E000 with no range check. ctOwAnimC3 is ROM
// $C3:E000..FFFF. disasm/notes/ow_era_placard.md.
uint16_t CtWorldAnimPtrForId(unsigned id) {                   // C2/1CDA's `LDA $C3E000,X`
  unsigned o = (id & 0xFF) * 2;                            // AND #$00FF / ASL A
  if (o + 1 >= CT_OWANIM_SIZE) return 0;                   // (our blob is only the $E000..FFFF window)
  return (uint16_t)(ctOwAnimC3[o] | (ctOwAnimC3[o + 1] << 8));
}

