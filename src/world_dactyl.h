// world_dactyl.h -- vehicle B, the Dactyls (loc 1F3) (D8). Private to world*.c.
#ifndef WORLD_DACTYL_H
#define WORLD_DACTYL_H
#include <stdint.h>
#include "world.h"

void owDactylProps(uint8_t* ram, uint8_t* B, unsigned px, unsigned py);
int obDactyl(uint8_t* ram, uint8_t* B, CtWorldCam* c);
int obDactylShadow(uint8_t* ram, uint8_t* B);
int obDactylMate(uint8_t* ram, uint8_t* B);
int obDactylMateShadow(uint8_t* ram, uint8_t* B);

#endif
