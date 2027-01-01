// lead_collide.h - the lead against the room (lead_collide.c): the planes of a tile's shape, height and flags, the tile fetch and
// the lead's step through the engine's controller (C0/881E, C0/8A6D CtPlayerCollide) on a scratch WRAM.
#ifndef CT_LEAD_COLLIDE_H
#define CT_LEAD_COLLIDE_H
#include <stdint.h>
#include "ct_vm.h"   // CtScene

typedef struct { uint8_t* shp; uint8_t* zb; uint8_t* mv; int cw, ch; } Coll;
extern int g_fieldExitDue;             // the frame's head will commit a location change (C0/0C8A)
extern uint8_t g_collRam[0x13000];     // the feeler path's scratch WRAM
extern const Coll* g_fc;               // the planes fieldTileFetch reads
extern const uint8_t* g_fcWram;        // ...or the scene's $7E page (NULL: the host's packed planes)
extern int g_touchLatchSeq;            // the touch latch was written by this host's C0/881E
int fieldCollFromWramRect(Coll* c, const uint8_t* s, int x0, int y0, int x1, int y1);
int fieldCollFromWram(Coll* c, const uint8_t* s);
int fieldTileWalkable(const Coll* c, int tx, int ty, int pz);
int fieldMenuFadeT0(CtScene* vm, int inWorld);
void fieldCollMasks(uint8_t* ram, const Coll* c);
int fieldTileFetch(uint8_t* ram, uint8_t* b0, uint8_t* b1, uint8_t* b2);
int fieldArrivalTileMode(const Coll* c, double px, double py, CtScene* vm);
int fieldPlayerCollide(const Coll* c, CtScene* vm, int playerObj, int* pz, double* px, double* py, int dx, int dy, int run,
                       int applyMove, int* outReqX, int* outReqY);

#endif
