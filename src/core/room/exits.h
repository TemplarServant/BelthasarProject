// exits.h - a room's exits (exits.c): the cell the lead stepped on, and where it leads.
#ifndef CT_EXITS_H
#define CT_EXITS_H
#include <stdint.h>

void fieldStageExit(uint8_t* r, int sceneNo, int idx);           // C0/9CF5: exit `idx` of the room asked for
void fieldExitScan(uint8_t* s, int scene, int tx, int ty);      // C0/9CAB: the cell the lead stepped on; asks for its exit, if any
#endif
