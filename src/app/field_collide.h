// field_collide.h - the room that is open, as the host holds it (Field), and the frame a walk script's dump is due. The rules of
// the collision are core/room/lead_collide.h's. Private to the Belthasar program.
#ifndef CT_FIELD_COLLIDE_H
#define CT_FIELD_COLLIDE_H
#include <stdint.h>
#include "scene.h"
#include "ct_vm.h"   // CtScene
#include "lead_collide.h"

#define CT_NL "\n"      /* one place for the trace newline */
// The scene state (rebuilt on a door transition; the host owns it).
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

int fieldDumpAt(int frameNo);

#endif
