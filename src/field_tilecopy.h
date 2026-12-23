// field_tilecopy.h - the field's tile DMAs and its picture following the ROM's tilemap uploads (field_tilecopy.c):
// FD/E022's DMAs into the VRAM image (a fight's held a frame), the seed's shown animation frames, the layers' streamed
// windows, the tile-copy drain, the map from WRAM, the field IRQ's tile and map jobs (hand, doors, chests), the tile
// animation pass and FD/E39C's colour records outside the VM pass. Private to the Belthasar program.
#ifndef CT_FIELD_TILECOPY_H
#define CT_FIELD_TILECOPY_H
#include <stdint.h>
#include "field_collide.h"

typedef struct { void* sd; const uint8_t* w; int dirty; } FieldTileDma;   // one FD/E022 DMA's target and result

extern int g_bTileHold;                // a fight's tile steps wait for the next frame (fieldTileDmaFlush)
extern int g_dlgHandRow;
extern int g_irqDoorIdx, g_irqChestIdx, g_irqMapDirty;

int fieldTileDmaFlush(void* sd);
int fieldTileAnimSeedShown(void* sd, const uint8_t* w);
int fieldPicWindow(const uint8_t* pg, int L, int win[4], int* cmx, int* cmy);
int fieldPicStream(void* sd, const uint8_t* pg);
int fieldTileCopyDrain(Field* f, const uint8_t* pg, int frameNo, int hold);
void fieldMapFromWram(Field* f, const uint8_t* sw, const char* tag);
void fieldIrqHand(uint8_t* w);
int fieldIrqMapJobs(void* sd, uint8_t* w);
int fieldIrqTiles(void* sd, uint8_t* w, int frameNo);
int fieldBattleIrqTiles(void* sd, uint8_t* w, int frameNo);
int fieldTileAnimRun(void* sd, uint8_t* w, int frameNo);
void fieldColourRecords(uint8_t* w);

// field.c's, used here
void fieldRingForget(void);
void fieldMapVouchForget(void);
void fieldRingForgetRect(const uint8_t* pg, int x0, int y0, int x1, int y1);
void fieldChestVram(uint8_t* w7, int ci, int fam);
// The scene as it stands is the field's map from here on (map_layers.h CtMapCanvasBake): the canvas, its priority tiles, its size.
void fieldMapBake(Field* f);
#endif
