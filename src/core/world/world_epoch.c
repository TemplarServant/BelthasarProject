// world_epoch.c -- the Epoch on the overworld map (classes $309E, $42DD, $495E, the lead's modules 2/4/5), out of world.c (D8).
#include "world.h"
#include "ct_owobj.h"   // the ambient-object block ABI (offsets/class shared with the host)
#include "tables/ow_anim.h"  // ROM $C3:E000..EFFF: the anim sub-VM's pointer table + bytecode
#include <string.h>
#include <stddef.h>   // ptrdiff_t (the draw list maps a block pointer back to its index)
#include <stdio.h>      // CT_MAILTRACE only (env-gated debug trace in CtWorldSoundRequest)
#include <stdlib.h>
#include "world_epoch.h"
#include "world_ram.h"
#include "menu_ram.h"
#include "battle_ram.h"
#include "bank7f_ram.h"

// The place handed to the routines below, two words of the direct page: in pixels for the boxes' test C2/2345 (C2/30DF, 30E4)
// and the map properties C2/39D5, which leaves it in cells (C2/39DC, 39E3; the row one further down after C2/4A7E).
enum { TMP_PLACE_X = 0x0008, TMP_PLACE_Y = 0x000A };

// ---- The Epoch on the map: classes $309E, $42DD, $495E and the lead's modules 2/4/5 ----
// disasm/notes/ow_vehicle.md. `$027E` is the lead's module (C2/3404's table C2:342D): 0 on foot (the host's mover), 1
// nothing, 2 riding the Epoch (C2/346D: `$0283 = $0290`, no tick -- the party is inside), 3 riding vehicle B (C2/347B), 4
// boarding (C2/3489), 5 stepping out (C2/349B). The boarding manager $309E moves it; the Epoch $42DD flies.
static void owUnderway(const char* what) {
  static char seen[8][48]; static int n = 0;
  for (int i = 0; i < n; i++) if (!strncmp(seen[i], what, 47)) return;
  if (n < 8) { strncpy(seen[n], what, 47); seen[n][47] = 0; n++; }
  printf("owvehicle: UNDERIVED %s -- held\n", what);
}
// C2/3ACB, the lead's cells: `$0102 = $0283 >> 3`, `$0103 = $0285 >> 3`.
void owLeadCells(uint8_t* ram) {
  ram[MR_FIELD_LEAD_TILE_X] = (uint8_t)(obW(ram + WR_PARTY_X) >> 3); ram[MR_FIELD_LEAD_TILE_Y] = (uint8_t)(obW(ram + WR_PARTY_Y) >> 3);
}
// C2/0568 / C2/066C on BG1 then BG2 (`$00` = 1, 2) by the low byte of a velocity word, and the word into $1BF1 / $1BF3.
void owScrollBoth(uint8_t* ram, int vert, uint16_t vel) {
  obScroll(ram, 0, vert, (int8_t)(uint8_t)vel);
  obScroll(ram, 1, vert, (int8_t)(uint8_t)vel);
}
void owStoreCamVel(uint8_t* ram, const uint8_t* B) {   // `LDA $001C,X / STA $1BF1 / LDA $0020,X / STA $1BF3`
  obPutW(ram + WR_CAM_STEP_X, obW(B + OWOBJ_VELXI)); obPutW(ram + WR_CAM_STEP_Y, obW(B + OWOBJ_VELYI));
}
void owVelZero(uint8_t* B) { obPutW(B + 0x1A, 0); obPutW(B + 0x1C, 0); obPutW(B + 0x1E, 0); obPutW(B + 0x20, 0); }
// C2/2345 -- two boxes overlap: `$08/$0A` and box `[$10]` against `$0C/$0E` and box `[$13]` (four words each: left,
// right, up, down extents). C2/2353 on X, C2/2379 on Y, each `SBC` 16 bits wide and its sign the verdict (`BMI` = hit).
int owBoxHit(unsigned ax, unsigned ay, unsigned abox, unsigned bx, unsigned by, unsigned bbox) {
  unsigned d = (bx - ax) & 0xFFFF, r;
  if (d) {                                                             // 2359 SBC $08 / BEQ -> hit
    if (bx >= ax) r = d - owRomW(abox + 2) - owRomW(bbox);             // 235F SBC [$10],Y (2) / SBC [$13]
    else r = ((0x10000 - d) & 0xFFFF) - owRomW(bbox + 2) - owRomW(abox);   // 2369 EOR / INC / SBC [$13],Y / SBC [$10]
    if (!(r & 0x8000)) return 0;
  }
  d = (by - ay) & 0xFFFF;
  if (!d) return 1;                                                    // 237E BEQ -> SEC
  if (by >= ay) r = d - owRomW(abox + 6) - owRomW(bbox + 4);
  else r = ((0x10000 - d) & 0xFFFF) - owRomW(bbox + 6) - owRomW(abox + 4);
  return (r & 0x8000) != 0;
}
// Class $49CF -- the Black Omen's marker (every pass; CLC either way): with the party riding (`$027E` = 2) and no time
// gauge (`$0294` bit 4), the Epoch's box (C2:4946 at $0290/$0292) against the Omen's (C2:4956 at $02A2/$02A4), C2/2345:
// inside, `$0294` |= 08, `$1B58` = 4C (its name) and `$0282` |= 02; outside, the three cleared. ow_vehicle.md.
int obOmenMarker(uint8_t* ram) {
  if (ram[WR_LEAD_MODULE] != 0x02 || (ram[WR_EPOCH_FLAGS] & 0x10)) return 0;          // 49CF-49DB
  if (owBoxHit(ram[WR_EPOCH_X] | (ram[WR_EPOCH_X + 1] << 8), ram[WR_EPOCH_Y] | (ram[WR_EPOCH_Y + 1] << 8), 0x4946,
               ram[WR_OMEN_X] | (ram[WR_OMEN_X + 1] << 8), ram[WR_OMEN_Y] | (ram[WR_OMEN_Y + 1] << 8), 0x4956)) {   // 49DD-4A08
    ram[WR_EPOCH_FLAGS] |= 0x08; ram[WR_PLACE_NAME_ID] = 0x4C; ram[WR_CELL_SCAN_FLAGS] |= 0x02;      // 4A0A-4A16
  } else {
    ram[WR_EPOCH_FLAGS] &= (uint8_t)~0x08; ram[WR_PLACE_NAME_ID] = 0; ram[WR_CELL_SCAN_FLAGS] &= (uint8_t)~0x02;   // 4A1B-4A25
  }
  return 0;                                                            // 4A19 / 4A28 CLC
}
// The boarding manager, class $309E (block $0E30 on 1F6). Only in free roam or a cutscene ($027C 0 / 1) and with no entry
// pending ($0280 = 0); `$027F = $027E` first (the lead and the followers zero their phase when the two differ), then the
// module's arm (C2:30C1).
int obBoardManager(uint8_t* ram) {
  if (ram[MR_WORLD_LOOP_STATE] != 0 && ram[MR_WORLD_LOOP_STATE] != 1) return 0;                  // 309E-30A9
  if (ram[WR_EVENT_MODE]) return 0;                                           // 30AB-30B1
  ram[WR_LEAD_MODULE_SEEN] = ram[WR_LEAD_MODULE];                                           // 30B2 STA $027F
  int party = 0;
  switch (ram[WR_LEAD_MODULE]) {
  case 0: {                                                            // C2/30CD: A, standing on a vehicle
    if (!(obW(ram + BR_JOYPAD_HELD_WORD) & 0x0080)) return 0;          // 30CF BIT #0080
    obPutW(ram + TMP_PLACE_X, obW(ram + WR_PARTY_X)); obPutW(ram + TMP_PLACE_Y, obW(ram + WR_PARTY_Y));
    int v = 0;
    if ((ram[WR_EPOCH_FLAGS] & 0x80) && (obW(ram + MR_FIELD_LOCATION) & 0x01FF) == obW(ram + WR_EPOCH_WORLD)   // 30EF BPL / 30F6 AND #01FF / CMP $029F
        && owBoxHit(obW(ram + WR_PARTY_X), obW(ram + WR_PARTY_Y), 0x324C, obW(ram + WR_EPOCH_X), obW(ram + WR_EPOCH_Y), 0x3254)) {
      if (ram[WR_STORYLINE] == 0xD2) {                                       // 311F CMP #D2: the story's own boarding
        ram[MR_WORLD_LOOP_STATE] = 0x07;
        CtWorldSpawnVm(ram, 0xC2, 0x31A8);                             // 3154 JSR C2/04D9
        return 0;
      }
      v = 2;
    } else if ((ram[WR_DACTYL_FLAGS] & 0x80) && obW(ram + MR_FIELD_LOCATION) == 0x01F3   // 3159 BPL / 315E LDX $0100 / CPX #01F3
               && owBoxHit(obW(ram + WR_PARTY_X), obW(ram + WR_PARTY_Y), 0x324C, obW(ram + WR_DACTYL_X), obW(ram + WR_DACTYL_Y), 0x325C))
      v = 3;
    if (!v) return 0;
    ram[WR_PLACE_NAME_ID] = 0; ram[WR_PLACE_NAME_REDRAW] = 0;                                  // 3130 / 3184
    obPutW(ram + WR_ENTRANCE_REC_OFFSET, 0xFFFF); obPutW(ram + WR_EVENT_CELL_REC_OFFSET, 0xFFFF); obPutW(ram + WR_TRANSITION_CELL_REC_OFFSET, 0xFFFF);
    ram[WR_CELL_KINDS] = 0; ram[WR_CELL_SCAN_FLAGS] = 0;
    ram[WR_BOARDING_VEHICLE] = (uint8_t)v; ram[WR_LEAD_MODULE] = 0x04;                      // 3126-312D / 319C-31A3
    return 0;
  }
  case 2: if (!(ram[WR_EPOCH_FLAGS] & 0x40)) ram[WR_LEAD_MODULE] = 0x05; return 0;     // C2/31B4: the Epoch landed
  case 3: if (!(ram[WR_DACTYL_FLAGS] & 0x40)) ram[WR_LEAD_MODULE] = 0x05; return 0;     // C2/31C2
  case 4:                                                              // C2/31D0: everyone aboard
    for (int i = 0; i < 3; i++) if (!(ram[BR_PARTY_CHAR_ID + i] & 0x80)) party++;
    if (ram[WR_BOARDING_VEHICLE] == 2 && (ram[WR_EPOCH_FLAGS] & 3) == party) ram[WR_LEAD_MODULE] = 0x02;
    if (ram[WR_BOARDING_VEHICLE] == 3 && (ram[WR_DACTYL_FLAGS] & 3) == party) ram[WR_LEAD_MODULE] = 0x03;
    return 0;
  case 5:                                                              // C2/321C: everyone out
    if ((ram[WR_BOARDING_VEHICLE] == 2 && !(ram[WR_EPOCH_FLAGS] & 3)) || (ram[WR_BOARDING_VEHICLE] == 3 && !(ram[WR_DACTYL_FLAGS] & 3))) {
      ram[WR_LEAD_MODULE] = 0; ram[WR_BOARDING_VEHICLE] = 0;
    }
    return 0;
  }
  return 0;                                                            // 1: 31B2 CLC
}
// The lead's modules 1-5 (C2/3404 past its module-0 arm, which the host's mover is). Called from the pass on the lead's
// block while `$027E != 0`; returns 0 (CLC).
int obLeadModule(uint8_t* ram, uint8_t* B) {
  if (ram[BR_PARTY_CHAR_ID] & 0x80) return 0;                                    // 3404 LDA $7E2980 / BPL
  if (ram[WR_LEAD_MODULE] != ram[WR_LEAD_MODULE_SEEN]) B[2] = 0;                            // 340E-3416
  if (ram[WR_EVENT_MODE] != ram[WR_EVENT_MODE_SEEN]) B[2] = 0;                            // 3419-3421
  int magus = (ram[BR_PARTY_CHAR_ID] == 6) ? 0x0C : 0;
  switch (ram[WR_LEAD_MODULE]) {
  case 2: obPutW(ram + WR_PARTY_X, obW(ram + WR_EPOCH_X)); obPutW(ram + WR_PARTY_Y, obW(ram + WR_EPOCH_Y)); return 0;   // C2/346D
  case 3: obPutW(ram + WR_PARTY_X, obW(ram + WR_DACTYL_X)); obPutW(ram + WR_PARTY_Y, obW(ram + WR_DACTYL_Y)); return 0;   // C2/347B
  case 5: owVehicleLeave(ram, B, 1); return 0;                         // C2/349B
  case 4: break;
  case 0:                                                              // C2/3439: by `$0280`, C2:345D's rows
    if (ram[WR_EVENT_MODE] == 1) return owEventMember(ram, B, 0);          // the event's (3772 / 37A1 / 37BB)
    if (ram[WR_EVENT_MODE] == 0) {                                            // the walk's: the host's mover -- but the frame the
      if (B[2] == 0) {                                                 // event ends its phase is 0 (3419): C2/34F8 here
        B[2] = 1;                                                      // 34FC INC $0002,X
        obPutW(B + OWOBJ_XPOS, obW(ram + WR_PARTY_X)); obPutW(B + OWOBJ_YPOS, obW(ram + WR_PARTY_Y));   // 3515-351E
        owVelZero(B);                                                  // 3521-352A
        owLeadCells(ram);                                              // 352D JSR C2/3ACB
        leadInit(ram, B);
      }
      return 0;
    }
    { static int said = 0; if (!said) { said = 1; fprintf(stderr, "owlead: UNDERIVED `$0280 = %02X` -- past C2:345D's two rows\n", ram[WR_EVENT_MODE]); } }
    return 0;
  default: return 0;                                                   // 1: C2/3479 CLC
  }
  switch (B[2]) {                                                      // C2/3489, the table C2:3493
  case 0: {                                                            // C2/37BD: aim at the vehicle, walk the column first
    if (ram[WR_BOARDING_VEHICLE] == 2) { obPutW(B + 0x2A, obW(ram + WR_EPOCH_X)); obPutW(B + 0x2C, obW(ram + WR_EPOCH_Y)); }
    if (ram[WR_BOARDING_VEHICLE] == 3) { obPutW(B + 0x2A, obW(ram + WR_DACTYL_X)); obPutW(B + 0x2C, obW(ram + WR_DACTYL_Y)); }
    owVelZero(B);                                                      // 37F6-37FF
    unsigned d = (obW(B + 0x2C) - obW(B + OWOBJ_YPOS)) & 0xFFFF;       // 3802 SEC / SBC $0018,X
    if (d) {
      if (d & 0x8000) { obPutW(B + 0x20, 0xFFFF); B[0x28] = 0; }       // 380F-3819
      else            { obPutW(B + 0x20, 0x0001); B[0x28] = 1; }       // 381E-3828
    }
    B[2]++;                                                            // 382B INC $0002,X
    leadInstall(B, leadWalkId((B[0x28] & 3) * 2 + (B[0x26] & 1)) + magus);   // 382E JSR C2/3953
  }  /* 3837 is the next instruction */
  /* FALLTHROUGH */
  case 1: {                                                            // C2/3837: the column
    obIntegrate(B);                                                    // 383B JSR C2/0F38 / JSR C2/1CB8
    obPutW(ram + WR_PARTY_X, obW(B + OWOBJ_XPOS)); obPutW(ram + WR_PARTY_Y, obW(B + OWOBJ_YPOS));
    owLeadCells(ram);                                                  // 384F JSR C2/3ACB
    owScrollBoth(ram, 1, obW(B + 0x20));                            // 3852-3862 C2/066C x2
    owStoreCamVel(ram, B);                                          // 3865-3872
    if (obW(B + OWOBJ_YPOS) == obW(B + 0x2C)) {                        // 3877 CMP $002C,X
      owVelZero(B);
      unsigned d = (obW(B + 0x2A) - obW(B + OWOBJ_XPOS)) & 0xFFFF;     // 388B SEC / SBC $0014,X
      if (d) {
        if (d & 0x8000) { obPutW(B + 0x1C, 0xFFFF); B[0x28] = 2; }     // 3898-38A2
        else            { obPutW(B + 0x1C, 0x0001); B[0x28] = 3; }     // 38A7-38B1
      }
      B[2]++;                                                          // 38B4 INC $0002,X
      leadInstall(B, leadWalkId((B[0x28] & 3) * 2 + (B[0x26] & 1)) + magus);   // 38BD JSR C2/3953
    }
    obAnimTick(ram, B);                                                // 38C0 JSR C2/0E1D
    return 0;
  }
  case 2:                                                              // C2/38C5: the row, then aboard
    obIntegrate(B);
    if (obW(B + OWOBJ_XPOS) == obW(B + 0x2A)) { B[2]++; owVehicleAboard(ram); }   // 38D2 CMP $002A,X / 38D9 / 38DC
    obPutW(ram + WR_PARTY_X, obW(B + OWOBJ_XPOS)); obPutW(ram + WR_PARTY_Y, obW(B + OWOBJ_YPOS));
    owLeadCells(ram);                                                  // 38EF JSR C2/3ACB
    owScrollBoth(ram, 0, obW(B + 0x1C));                            // 38F2-3902 C2/0568 x2
    owStoreCamVel(ram, B);
    obAnimTick(ram, B);                                                // 3915 JSR C2/0E1D
    return 0;
  }
  return 0;                                                            // 3: C2/391A CLC (aboard: not drawn)
}
// C2/48A9: the Epoch's pose for its facing +28 -- C2:48C5[f] without wings, C2:48C9[f] with ($0294 bit 5).
void owEpochPose(uint8_t* ram, uint8_t* B) {
  unsigned t = (ram[WR_EPOCH_FLAGS] & 0x20) ? 0x48C9 : 0x48C5;
  leadInstall(B, owRomW(t + (B[0x28] & 3)) & 0xFF);
}
// C2/4A2A: the Epoch's song (13 with wings or without), posted at priority 0; taken -> `$02AE`.
static void owEpochSong(uint8_t* ram) {
  ram[WR_SOUND_REQ_CMD] = 0x10; ram[WR_SOUND_REQ_CMD + 2] = 0xFF; ram[WR_SOUND_REQ_CMD + 3] = 0x80; ram[WR_SOUND_REQ_PRIORITY] = 0;
  ram[WR_SOUND_REQ_CMD + 1] = 0x13;                                                  // 4A43 / 4A47 LDA #13 (both arms)
  if (CtWorldSoundRequest(ram)) ram[MR_WORLD_SONG_PLAYING] = ram[WR_SOUND_REQ_CMD + 1];             // 4A4C JSR C2/2ED9 / BCS
}
// C2/2F4E: the region's song when the Epoch lands -- the cell under the screen's middle (`($E3 >> 1) + 8`, `(($E7 >> 1)
// + 7) & 3F`, 8-bit), or the field song held in $7E29AE; no priority written (the last one stands).
static void owRegionSong(uint8_t* ram) {
  if (ram[B7_IMAGE(B7_SONG_HELD)]) ram[WR_SOUND_REQ_CMD + 1] = ram[MR_FIELD_SONG_ID];
  else ram[WR_SOUND_REQ_CMD + 1] = ram[WR_REGION_SONG + CtWorldRegion(ram, (uint8_t)((ram[WR_VIEW_COL] >> 1) + 8), ((ram[WR_VIEW_ROW] >> 1) + 7) & 0x3F)];
  ram[WR_SOUND_REQ_CMD] = 0x10; ram[WR_SOUND_REQ_CMD + 2] = 0xFF; ram[WR_SOUND_REQ_CMD + 3] = 0x80;
  if (CtWorldSoundRequest(ram)) ram[MR_WORLD_SONG_PLAYING] = ram[WR_SOUND_REQ_CMD + 1];
}
// C2/39D5 then C2/4A58: the map properties around the cell of pixel ($08, $0A) -- +22 (x-1, y-1), +23 (x, y-1), +24
// (x-1, y), +25 (x, y), and below it +2E (x-1, y+1), +2F (x, y+1); a column of -1 wraps to BF, rows to 7F. The landing
// reads them. `$08` / `$0A` are left in cells ($0A one row down), as the two routines leave them.
static void owEpochProps(uint8_t* ram, uint8_t* B, unsigned px, unsigned py) {
  int x = (int)(px >> 3), y = (int)(py >> 3);
  int xm = x - 1 < 0 ? 0xBF : x - 1;
  B[0x22] = CtWorldProp(ram, xm, (y - 1) & 0x7F); B[0x23] = CtWorldProp(ram, x, (y - 1) & 0x7F);
  B[0x24] = CtWorldProp(ram, xm, y);             B[0x25] = CtWorldProp(ram, x, y);
  int yp = (y + 1) & 0x7F;                                             // 4A78 LDA $0A / INC A / AND #007F / STA $0A
  B[0x2E] = CtWorldProp(ram, xm, yp);            B[0x2F] = CtWorldProp(ram, x, yp);
  obPutW(ram + TMP_PLACE_X, (uint16_t)x); obPutW(ram + TMP_PLACE_Y, (uint16_t)yp);
}
// C6/E797: may the Epoch land here? A forbidden rectangle of cells per world (C6:E7BA by `$0100 - 1F0`): inside it -> SEC.
static int owLandForbidden(const uint8_t* ram, const uint8_t* B) {
  static const uint8_t R[8][4] = {                                     // {y lo, y hi, x lo, x hi} (E7CA..E7E4's LDX / LDY)
    { 0x64, 0x7F, 0x41, 0x72 }, { 0x76, 0x7F, 0x60, 0x6E }, { 0 }, { 0x00, 0x34, 0x00, 0x0E }, { 0x60, 0x7F, 0x00, 0x20 } };
  int w = (int)(obW(ram + MR_FIELD_LOCATION) - 0x01F0);
  if (w < 0 || w > 7 || w == 2 || w > 4) return 0;                     // E7DA CLC
  unsigned x = (obW(B + OWOBJ_XPOS) >> 3) & 0xFF, y = (obW(B + OWOBJ_YPOS) >> 3) & 0xFF;   // C6/E797 LSR x3 (low bytes)
  int out = 0;                                                         // C6/E74E: $06, 0 = inside
  if (x < R[w][2]) out |= 1; else if (x >= R[w][3]) out |= 2;
  if (y < R[w][0]) out |= 4; else if (y >= R[w][1]) out |= 8;
  return out == 0;
}
// The Epoch, class $42DD (block $0DB0 on 1F6), states C2:42E6.
int obEpoch(uint8_t* ram, uint8_t* B) {
  for (;;) switch (B[2]) {
  case 0:                                                              // C2/42F8: placed on its record
    obPutW(B + OWOBJ_XPOS, obW(ram + WR_EPOCH_X)); obPutW(B + OWOBJ_YPOS, obW(ram + WR_EPOCH_Y));
    obPutW(B + OWOBJ_XFRAC, 0); obPutW(B + OWOBJ_YFRAC, 0); obPutW(B + 0x10, 0);
    if (!(ram[WR_EPOCH_FLAGS] & 0x40)) {                                       // 4316 BIT #40: parked
      B[2]++; B[OWOBJ_ATTR] = 0xA0; B[0x28] = B[0x27] = 0x01; ram[WR_EPOCH_ALOFT] = 0;
      leadInstall(B, (ram[WR_EPOCH_FLAGS] & 0x20) ? 0x18 : 0x2D);              // 432D BIT #20
      obAnimTick(ram, B);
      return 0;
    }
    if (ram[WR_EPOCH_FLAGS] & 0x10) {                                          // C2/4387: arrived through time -- script C2:4B8C
      ram[WR_SOUND_REQ_CMD] = 0x86; ram[WR_SOUND_REQ_CMD + 1] = 0; ram[WR_SOUND_REQ_CMD + 2] = 0; ram[WR_SOUND_REQ_PRIORITY] = 0;
      CtWorldSoundRequest(ram);                                        // 4395 JSR C2/2ED9
      B[2] = 7; B[OWOBJ_ATTR] = 0xB0;
      B[0x28] = B[0x27] = (uint8_t)(ram[MR_FIELD_LEAD_FACING] & 3);
      ram[WR_EPOCH_FLAGS] &= (uint8_t)~0x0C; ram[WR_EPOCH_ALOFT] = 1;
      obPutW(B + OWOBJ_PC, 0x4B8C); B[0x09] = 0xC2; B[OWOBJ_WAIT] = 0;
      return 0;
    }
    B[2] = 3; B[OWOBJ_ATTR] = 0xB0;                                    // 434C-4353: riding
    B[0x28] = B[0x27] = (uint8_t)(ram[MR_FIELD_LEAD_FACING] & 3); ram[WR_EPOCH_ALOFT] = 1;
    ram[WR_EPOCH_FLAGS] &= (uint8_t)~0x0C;                                     // 4366 TRB $0294
    owEpochPose(ram, B);
    owEpochProps(ram, B, obW(B + OWOBJ_XPOS), obW(B + OWOBJ_YPOS));    // 4372-437F
    obAnimTick(ram, B);
    return 0;
  case 1:                                                              // C2/43CB: parked, waiting for the party
    if (ram[WR_LEAD_MODULE] != 2) { obAnimTick(ram, B); return 0; }
    ram[WR_EPOCH_FLAGS] |= 0x40;                                               // 43D7 TSB $0294
    if (!(ram[WR_EPOCH_FLAGS] & 0x20)) {                                       // 43E3: no wings -- the time gauge at once
      ram[WR_EPOCH_FLAGS] |= 0x10; ram[MR_WORLD_LOOP_STATE] = 0x08; B[2] = 6; obPutW(ram + WR_TRIP_LOCATION, 0);
      obAnimTick(ram, B);
      return 0;
    }
    B[2]++;                                                            // 4401 INC $0002,X
    owEpochSong(ram);                                                  // 4404 JSR C2/4A2A
    owEpochProps(ram, B, obW(B + OWOBJ_XPOS), obW(B + OWOBJ_YPOS));    // 4407-4416
    obPutW(B + 0x1E, 0x8000); obPutW(B + 0x20, 0xFFFF);                // 441B-4424: up, half a pixel a frame
    obPutW(B + 0x1A, 0); obPutW(B + 0x1C, 0); obPutW(B + 3, 0);
    B[0x26] = 0x30;                                                    // 4432
    leadInstall(B, 0x19);                                              // 4437 JSR C2/1CDA
    /* FALLTHROUGH: 443C */
  case 2:                                                              // C2/443C: the lift-off
    if (B[3] == 0x08) B[OWOBJ_ATTR] = 0xB0;
    if (B[3] < B[0x26]) { obIntegrate(B); obAnimTick(ram, B); return 0; }
    if (ram[WR_STORYLINE] == 0xD3) {                                         // 4461: the story's first flight
      if (ram[MR_WORLD_LOOP_STATE] == 1) {
        ram[MR_WORLD_LOOP_STATE] = 0x07;
        CtWorldSpawnVm(ram, 0xC2, 0x4A9B);                             // 4479 JSR C2/04D9
        obAnimTick(ram, B);
      }
      return 0;
    }
    B[2]++;                                                            // 4481 INC $0002,X
    owEpochPose(ram, B);                                               // 4484 JSR C2/48A9
    owEpochSong(ram);                                                  // 4487 JSR C2/4A2A
    ram[WR_EPOCH_ALOFT] = 1;
    obPutW(B + OWOBJ_YPOS, (uint16_t)(obW(B + OWOBJ_YPOS) + 0x0018));  // 4491 ADC $0018,X
    owVelZero(B); obPutW(B + 3, 0);
    ram[MR_FIELD_LEAD_FACING] = (uint8_t)((ram[MR_FIELD_LEAD_FACING] & 0xFC) | B[0x28]);           // 44AC-44B4
    /* FALLTHROUGH: 44B7 */
  case 3: {                                                            // C2/44B7: in the air, waiting for the pad
    if (ram[MR_WORLD_LOOP_STATE] != 1) { obAnimTick(ram, B); return 0; }
    unsigned pad = obW(ram + BR_JOYPAD_HELD_WORD);
    if (!pad) { obAnimTick(ram, B); return 0; }
    if (pad & 0x0080) {                                                // C2/4510: A
      if (ram[WR_EPOCH_FLAGS] & 0x08) {
        if (!(ram[WR_EPOCH_FLAGS] & 0x04)) {
          ram[MR_WORLD_LOOP_STATE] = 0x07; ram[WR_EPOCH_FLAGS] |= 0x04;
          CtWorldSpawnVm(ram, 0xC2, 0x4C8F);                           // 452C JSR C2/04D9
        }
        obAnimTick(ram, B);
        return 0;
      }
      int refuse = ((B[0x22] | B[0x23] | B[0x24] | B[0x25] | B[0x2E] | B[0x2F]) & 0x07) != 0;   // 4533-453C AND #0707
      if (!refuse && (ram[WR_DACTYL_FLAGS] & 0x80) && obW(ram + MR_FIELD_LOCATION) == 0x01F3   // C2/4917: not onto vehicle B
          && owBoxHit(obW(ram + WR_EPOCH_X), obW(ram + WR_EPOCH_Y), 0x4946, obW(ram + WR_DACTYL_X), obW(ram + WR_DACTYL_Y), 0x494E)) refuse = 1;
      if (!refuse && owLandForbidden(ram, B)) refuse = 1;              // 455E JSL C6/E797
      if (!refuse) {                                                   // C2/4569: down it goes
        obPutW(B + 0x1A, 0); obPutW(B + 0x1C, 0); obPutW(B + 0x1E, 0x8000); obPutW(B + 0x20, 0); obPutW(B + 3, 0);
        obPutW(B + OWOBJ_YPOS, (uint16_t)(obW(B + OWOBJ_YPOS) + 0xFFE8));   // 457D ADC $0018,X
        B[0x28] = 0x01;
        ram[MR_FIELD_LEAD_FACING] = (uint8_t)((ram[MR_FIELD_LEAD_FACING] & 0xFC) | B[0x28]);
        B[0x26] = 0x31;
        leadInstall(B, 0x1A);                                          // 45A0 JSR C2/1CDA
        ram[WR_EPOCH_ALOFT] = 0;
        owRegionSong(ram);                                             // 45A6 JSR C2/2F4E
        B[2] = 5;
        obAnimTick(ram, B);
        return 0;
      }
    }
    int dir = -1;                                                      // C2/44CC
    if (pad & 0x0001) {                                                // 45C7: the time gauge
      ram[WR_EPOCH_FLAGS] |= 0x10; ram[MR_WORLD_LOOP_STATE] = 0x08; B[2] = 6; obPutW(ram + WR_TRIP_LOCATION, 0);
      obAnimTick(ram, B);
      return 0;
    }
    if (pad & 0x0040) { ram[MR_WORLD_LOOP_STATE] = 0x05; obAnimTick(ram, B); return 0; }   // 45BD
    if (pad & 0x0004) { ram[MR_WORLD_LOOP_STATE] = 0x06; owUnderway("the Epoch's $027C = 6 (C2/45B3)"); obAnimTick(ram, B); return 0; }   // 45B3
    if (pad & 0x0800) dir = 0; else if (pad & 0x0400) dir = 1;
    else if (pad & 0x0200) dir = 2; else if (pad & 0x0100) dir = 3;
    if (dir < 0) { obAnimTick(ram, B); return 0; }
    B[0x27] = B[0x28]; B[0x28] = (uint8_t)dir;                         // C2/461D
    obPutW(B + 0x1C, (uint16_t)owRomW(0x4899 + dir * 4));              // 4628 LDA $C24899,X
    obPutW(B + 0x20, (uint16_t)owRomW(0x489B + dir * 4));
    obPutW(B + 0x1A, 0); obPutW(B + 0x1E, 0);
    if (B[0x28] != B[0x27]) {
      ram[MR_FIELD_LEAD_FACING] = (uint8_t)((ram[MR_FIELD_LEAD_FACING] & 0xFC) | B[0x28]);
      owEpochPose(ram, B);                                             // 4652 JSR C2/48A9
    }
    {                                                                  // 4659 JSR C2/3A56 / JSR C2/3A8F: the next cell
      unsigned tx = obW(B + OWOBJ_XPOS), ty = obW(B + OWOBJ_YPOS);
      int16_t vx = (int16_t)obW(B + 0x1C), vy = (int16_t)obW(B + 0x20);
      if (vx) tx += vx > 0 ? 8 : 0xFFF8;
      if (vy) ty += vy > 0 ? 8 : 0xFFF8;
      tx &= 0xFFFF; ty &= 0xFFFF;
      if (tx & 0x8000) tx = (tx + 0x600) & 0xFFFF; else if (tx >= 0x600) tx -= 0x600;
      obPutW(B + 0x2A, (uint16_t)tx); obPutW(B + 0x2C, (uint16_t)(ty & 0x3FF));
    }
    owEpochProps(ram, B, obW(B + 0x2A), obW(B + 0x2C));                // 465F-466C
    ram[WR_PLACARD_COUNTER] = 0;                                       // 466F STZ $1BF7 (M = 8: C2/4A58 ends in C2/62AE's SEP #20)
    B[2]++;                                                            // 4672 INC $0002,X
  }
    /* FALLTHROUGH: 4675 */
  case 4:                                                              // C2/4675: the step
    obIntegrate(B);
    owScrollBoth(ram, 0, obW(B + 0x1C));                            // 4681-4691 C2/0568 x2
    owScrollBoth(ram, 1, obW(B + 0x20));                            // 4694-46A6 C2/066C x2
    owStoreCamVel(ram, B);
    obAnimTick(ram, B);
    obPutW(ram + WR_EPOCH_X, obW(B + OWOBJ_XPOS)); obPutW(ram + WR_EPOCH_Y, obW(B + OWOBJ_YPOS));
    if (obW(B + OWOBJ_XPOS) == obW(B + 0x2A) && obW(B + OWOBJ_YPOS) == obW(B + 0x2C)) obPutW(B + 2, 0x0003);   // 46DA
    return 0;
  case 5:                                                              // C2/46E2: the landing
    if (B[3] == 0x20) B[OWOBJ_ATTR] = 0xA0;
    if (B[3] < B[0x26]) { obIntegrate(B); obAnimTick(ram, B); return 0; }
    ram[WR_EPOCH_FLAGS] &= (uint8_t)~0x40;                                     // 4705 TRB $0294
    B[2] = 0;
    leadInstall(B, 0x18);
    owVelZero(B); obPutW(B + 3, 0);
    obAnimTick(ram, B);
    return 0;
  case 8:                                                              // C2/4888
    if (ram[WR_LEAD_MODULE] == 5) B[2] = 0;
    obAnimTick(ram, B);
    return 0;
  case 6: {                                                            // C2/4728: waiting on the time gauge's answer
    unsigned y = obW(ram + WR_TRIP_LOCATION);
    if (y & 0x8000) {                                                  // 4734: B -- no trip
      ram[WR_EPOCH_FLAGS] &= (uint8_t)~0x10;
      if (ram[WR_EPOCH_FLAGS] & 0x20) B[2] = 3;                                // 4763: aloft again
      else {
        ram[WR_EPOCH_FLAGS] &= (uint8_t)~0x40; leadInstall(B, 0x2D); B[2] = 8;   // 4740: down on its spot
        owVelZero(B); obPutW(B + 3, 0);
      }
    } else if (y) {                                                    // 476B: the trip, script C2:4AAD
      B[2] = 7; B[OWOBJ_WAIT] = 0; B[0x09] = 0xC2; obPutW(B + OWOBJ_PC, 0x4AAD);
      if (y == 0x01D9) {
        obPutW(ram + MR_FIELD_LEAD_TILE_X, 0x0807); ram[MR_FIELD_LEAD_FACING] = 0x01; ram[B7_IMAGE(B7_EPOCH_ARRIVAL)] = 0;
      } else if (y == 0x01F7) {                                        // 1999 A.D.: the cockpit, without wings or with them
        int w = (ram[WR_EPOCH_FLAGS] & 0x20) != 0;
        obPutW(ram + WR_TRIP_LOCATION, w ? 0x01B0 : 0x01D8); obPutW(ram + MR_FIELD_LEAD_TILE_X, w ? 0x1807 : 0x0807);
        ram[MR_FIELD_LEAD_FACING] = 0x01; ram[B7_IMAGE(B7_EPOCH_ARRIVAL)] = 0;
      } else if (y == 0x01F2 && !(ram[WR_EPOCH_FLAGS] & 0x20)) {
        obPutW(ram + WR_TRIP_LOCATION, 0x00F3); obPutW(ram + MR_FIELD_LEAD_TILE_X, 0x0C08);
        ram[MR_FIELD_LEAD_FACING] = 0x01; ram[B7_IMAGE(B7_EPOCH_ARRIVAL)] = 0; ram[B7_IMAGE(B7_EPOCH_STORY)] |= 0x01;
      } else {                                                         // 47F3: from where it is (16-bit stores, overlapping)
        obPutW(ram + MR_FIELD_LEAD_TILE_X, (uint16_t)(obW(B + OWOBJ_XPOS) >> 3));
        obPutW(ram + MR_FIELD_LEAD_TILE_Y, (uint16_t)(obW(B + OWOBJ_YPOS) >> 3));
        ram[MR_FIELD_LEAD_FACING] = B[0x28];
      }
    }
    obPutW(ram + WR_EPOCH_X, obW(B + OWOBJ_XPOS)); obPutW(ram + WR_EPOCH_Y, obW(B + OWOBJ_YPOS));   // C2/480F
    ram[WR_PLACARD_COUNTER] = 0;
    obAnimTick(ram, B);
    return 0;
  }
  case 7: {                                                            // C2/4823: the trip's script, run inline (C2/0F63)
    uint16_t cls = obW(B);
    obRun(ram, B);
    if (!obW(B)) {                                                     // the script's end (op 52: SEC) -- not this block's
      obPutW(B, cls);
      ram[WR_EPOCH_FLAGS] &= (uint8_t)~0x10;
      if (!(ram[WR_EPOCH_FLAGS] & 0x20)) {
        ram[WR_EPOCH_FLAGS] &= (uint8_t)~0x40; leadInstall(B, 0x2D); B[2] = 0;
        owVelZero(B); obPutW(B + 3, 0);
        obAnimTick(ram, B);
      } else {
        B[2] = 3;
        owEpochProps(ram, B, obW(B + OWOBJ_XPOS), obW(B + OWOBJ_YPOS));
        obAnimTick(ram, B);
      }
    }
    obPutW(ram + WR_EPOCH_X, obW(B + OWOBJ_XPOS)); obPutW(ram + WR_EPOCH_Y, obW(B + OWOBJ_YPOS));   // C2/4873
    ram[WR_PLACARD_COUNTER] = 0;
    return 0;
  }
  }
}
// The Epoch's shadow, class $495E: only on the Epoch's world (else SEC, gone); every frame its pose afresh -- 4E above the
// craft, or with wings and aloft ($1BEF) 1F below it.
int obEpochShadow(uint8_t* ram, uint8_t* B) {
  if (B[2] == 0) {                                                     // C2/496B
    if ((obW(ram + MR_FIELD_LOCATION) & 0x01FF) != obW(ram + WR_EPOCH_WORLD)) return 1;   // 4976 BEQ / SEC
    B[2]++; B[OWOBJ_ATTR] = 0xB0; B[0x10] = 0; B[0x11] = 0;
  }
  int up = !((ram[WR_EPOCH_FLAGS] & 0x20) && ram[WR_EPOCH_ALOFT]);                     // C2/498C
  leadInstall(B, up ? 0x4E : 0x1F);
  obPutW(B + OWOBJ_XPOS, obW(ram + WR_EPOCH_X));
  obPutW(B + OWOBJ_YPOS, (uint16_t)(obW(ram + WR_EPOCH_Y) + (up ? 0xFFE8 : 0x0018)));
  obAnimTick(ram, B);
  return 0;
}

