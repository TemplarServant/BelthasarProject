// room_map.h - a room's map into WRAM and what stands on it (room_map.c): the tile packets, the map's image, header, cells and exit
// plane (C0/A33B), the palettes, the window's gradient, the animated tiles, the doors already open, the object slots.
#ifndef CT_ROOM_MAP_H
#define CT_ROOM_MAP_H
#include <stdint.h>
#include "ct_vm.h"   // CtWram

int fieldLocationSong(int loc);   // the room's song (its record's first byte), -1 when it declines one
void fieldLzImageKnown(int lo, int hi);
void fieldPaletteRows(uint8_t* s, int loc);   // C0/7084: the room's seven scene palettes
void fieldBgAnimLoad(uint8_t* s, int loc, int frameNo);   // FD/DE98, FD/E292: the animated tiles and colours from their start
void fieldDoorListPrint(const uint8_t* s);
void fieldDoorListApply(CtWram* wram, const char* site, int frameNo);   // C0/28E1: the doors already open, open again
void fieldPassObjSlots(uint8_t* s);   // C0/6F79: the 30 object slots free
void fieldTilePacketsWram(const uint8_t* rimg, long rl, int loc, uint8_t* s);
void fieldMapBuildA33B(uint8_t* s, int loc);
void fieldMapBuildPart(uint8_t* s, int loc, int part);   // 1 the header's decode, 2 the image, the cells and the exit plane
void fieldWindowGradientD52D(uint8_t* w7);   // FD/D52D: the text window's gradient records
void fieldExitPlaneWram(uint8_t* s, int loc);   // C0/A66B: each exit's cells
int fieldPicWindow(const uint8_t* pg, int L, int win[4], int* cmx, int* cmy);   // layer L's streamed window in chips, 0: built whole
void fieldColourRecords(uint8_t* w);   // FD/E39C: a step of the colour animations
void fieldWaitEC60(uint8_t* w);   // C0/EC60: the lead's idle frames, one more
// An object's place on the screen from its word position and the camera's; idx = 2 * object.
void CtActorScreenCoords(const uint8_t* ram, int idx, int* outScreenX, int* outScreenY);

void fieldMapVouchForget(void);
// C0/70E9: the text colours and the live page; 0 when there is no palette to read.
int fieldPaletteText(uint8_t* s);
// C0/0960-0A14, C0/A33B: the room's tiles and map. `hand`: the cursor's four characters (NULL: not known).
void fieldMapHeaderStage(uint8_t* s, int loc, const uint8_t* hand);
// C0/0A73-0AF9: the three tilemaps from the map in WRAM, for a room that has just been entered.
void roomEntryFill(uint8_t* w7);

#endif
