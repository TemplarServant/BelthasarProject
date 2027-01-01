// door_chest.h - the room's doors and chests (door_chest.c).
#ifndef CT_DOOR_CHEST_H
#define CT_DOOR_CHEST_H
#include <stdint.h>
#include "ct_vm.h"   // CtWram

extern int g_fieldSfxPosts;
void fieldSfxPost(uint8_t* m, uint32_t idAddr, const char* what);

void fieldChestVram(uint8_t* w7, int ci, int fam);

int fieldChestBump(uint8_t* w7, int ci);
// C0/0D3E: the door the lead pushed and the chest just opened -- the map in WRAM, the sound, and the picture asked for
// (room_irq.h).
void fieldDoorService(CtWram* wram, int frameNo, int trace);

#endif
