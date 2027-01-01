// room_irq.h - what a room's screen interrupt does after the picture (room_irq.c; C0/ECCC, a fight's D1/FE97): the decision's hand,
// the block of a door or a chest's lid, the animated tiles.
#ifndef CT_ROOM_IRQ_H
#define CT_ROOM_IRQ_H
#include <stdint.h>

// Who draws the room, told of what changed.
typedef struct {
  void* ctx;
  void (*cells)(void* ctx, const uint8_t* w, int lid, int tile);          // a door's block (lid 0) or a chest's lid (1) at `tile`
  void (*dma)(void* ctx, int vramWord, int bank, int src, int bytes);     // an animated tile's characters
} CtRoomIrqOut;

extern int g_dlgHandRow;
extern int g_irqDoorIdx, g_irqChestIdx, g_irqMapDirty;
void fieldIrqHand(uint8_t* w);
int fieldIrqMapJobs(uint8_t* w, const CtRoomIrqOut* out);                       // 1: a door or a lid was written
int fieldIrqTiles(uint8_t* w, int frameNo, const CtRoomIrqOut* out);            // C0/ECCC, a room's
int fieldBattleIrqTiles(uint8_t* w, int frameNo, const CtRoomIrqOut* out);      // D1/FE97, a fight's
void fieldTileAnimRun(uint8_t* w, int frameNo, const CtRoomIrqOut* out);
#endif
