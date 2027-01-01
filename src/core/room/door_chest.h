// door_chest.h - the room's doors and chests (door_chest.c).
#ifndef CT_DOOR_CHEST_H
#define CT_DOOR_CHEST_H
#include <stdint.h>

extern int g_fieldSfxPosts;
void fieldSfxPost(uint8_t* m, uint32_t idAddr, const char* what);
#endif
