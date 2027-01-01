// world_map.h -- the world map ($027C = 6) and the time gauge ($027C = 8) (D8). Private to world*.c.
#ifndef WORLD_MAP_H
#define WORLD_MAP_H
#include <stdint.h>
#include "world.h"

int obEntryScan(uint8_t* ram, uint8_t* B);
int obNameBanner(uint8_t* ram, uint8_t* B);

#endif
