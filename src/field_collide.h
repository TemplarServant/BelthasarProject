// field_collide.h - the field's collision (field_collide.c): the per-tile shape and z / flag planes (from the scene's
// WRAM or CT_ASSET_COLLISION), the tile fetch and the player's feeler path (C0/8A6D CtPlayerCollide: the dispatch, the
// eight directional feeler / slide handlers and the 9C5C commit on a scratch WRAM). Also two small field-loop helpers
// that sat with it (fieldDumpAt, fieldMenuFadeT0). Private to the Belthasar program.
#ifndef CT_FIELD_COLLIDE_H
#define CT_FIELD_COLLIDE_H
#include <stdint.h>
#include "scene.h"

#define CT_NL "\n"      /* one place for the trace newline */
typedef struct { uint8_t* shp; uint8_t* zb; uint8_t* mv; int cw, ch; } Coll;
// The scene state (rebuilt on a door transition; field.c owns it).
typedef struct {
  uint8_t* base; int W, H;
  void* sd;                       // mutable scene handle (scripted tile copies re-bake from it)
  uint8_t* prio;                  // 1 byte/pixel: a BG1/BG2 priority-1 foreground tile pixel
  Coll C;
  CtScene* vm;
  const uint8_t* exits; int nexits;
  double spawnX, spawnY;
  int mx0, my0, mx1, my1;         // the scroll mask in px = the CAMERA bounds (engine $1D1A-$1D1D);
  int loc;                        // the location fieldLoad opened (the Steam margins' key, fieldWideExtPic)
} Field;                          // a scene map holds many rooms -- the camera stays in this one

extern int g_wsEndAt;                  // the frame an event-anchored walkscript ran out (CT_DUMPWRAM_AT=end)
extern int g_fieldExitDue;             // the frame's head will commit a location change (C0/0C8A)
extern uint8_t g_collRam[0x13000];     // the feeler path's scratch WRAM
extern const Coll* g_fc;               // the planes fieldTileFetch reads
extern const uint8_t* g_fcWram;        // ...or the scene's $7E page (NULL: the host's packed planes)
extern int g_touchLatchSeq;            // the touch latch was written by this host's C0/881E

int fieldCollFromWramRect(Coll* c, const uint8_t* s, int x0, int y0, int x1, int y1);
int fieldCollFromWram(Coll* c, const uint8_t* s);
int fieldTileWalkable(const Coll* c, int tx, int ty, int pz);
int fieldNpcTileSolid(void* ctx, int tx, int ty);
int fieldDumpAt(int frameNo);
int fieldMenuFadeT0(CtScene* vm, int inWorld);
void fieldCollMasks(uint8_t* d, const Coll* c);
int fieldTileFetch(uint8_t* ram, uint8_t* b0, uint8_t* b1, uint8_t* b2);
int fieldArrivalTileMode(const Coll* c, double px, double py, CtScene* vm);
int fieldPlayerCollide(const Coll* c, CtScene* vm, int playerObj, int* pz, double* px, double* py, int dx, int dy, int run,
                       int applyMove, int* outReqX, int* outReqY);

#endif
