// world_vehicle.h -- boarding and leaving a vehicle ($027E 4 / 5) (D8). Private to world*.c.
#ifndef WORLD_VEHICLE_H
#define WORLD_VEHICLE_H
#include <stdint.h>
#include "world.h"

void obSignNorm(uint8_t* B);
int obWholeStep(const uint8_t* fracp, const uint8_t* intp, int* out);
void obNative(uint8_t* ram, uint8_t* B, uint16_t addr, CtWorldCam* c);

#endif
