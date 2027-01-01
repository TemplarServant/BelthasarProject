// field_tilecopy.h - the field's tile DMAs and its picture following the ROM's tilemap uploads (field_tilecopy.c):
// FD/E022's DMAs into the VRAM image (a fight's held a frame), the seed's shown animation frames, the layers' streamed
// windows, the tile-copy drain, the map from WRAM, the field IRQ's tile and map jobs (hand, doors, chests), the tile
// animation pass and FD/E39C's colour records outside the VM pass. Private to the Belthasar program.
#ifndef CT_FIELD_TILECOPY_H
#define CT_FIELD_TILECOPY_H
#include <stdint.h>
#include "field_collide.h"
#include "room_map.h"
#include "vram_image.h"
#include "door_chest.h"
#include "room_irq.h"

typedef struct { void* sd; const uint8_t* w; int dirty; } FieldTileDma;   // one FD/E022 DMA's target and result

extern int g_bTileHold;                // a fight's tile steps wait for the next frame (fieldTileDmaFlush)

int fieldTileDmaFlush(void* sd);
int fieldTileAnimSeedShown(void* sd, const uint8_t* w);
int fieldPicStream(void* sd, const uint8_t* pg);
int fieldTileCopyDrain(Field* f, const uint8_t* pg, int frameNo, int hold);
// The room's screen interrupt (room_irq.h) with the picture following it; 1 when the picture changed.
enum { FIELD_IRQ_ROOM, FIELD_IRQ_JOBS, FIELD_IRQ_FIGHT };
int fieldPicIrq(void* sd, uint8_t* w, int frameNo, int what);
void fieldMapFromWram(Field* f, const uint8_t* sw, const char* tag);

// the host's, used here
// The scene as it stands is the field's map from here on (map_layers.h CtMapCanvasBake): the canvas, its priority tiles, its size.
void fieldMapBake(Field* f);
#endif
