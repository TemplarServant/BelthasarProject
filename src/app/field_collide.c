// The open room's frame for a walk script's dump (field_collide.h).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "ct_vm.h"
#include "field_vm.h"
#include "collision.h"
#include "player.h"
#include "audio.h"
#include "field_host.h"
#include "field_collide.h"
#include "field_ram.h"
#include "battle_ram.h"
#include "menu_ram.h"

// ---- Player collision: the engine's feeler path (C0/8A6D CtPlayerCollide). The prop bytes come from the scene's
// WRAM planes, or are rebuilt from the asset's packed planes; the dispatch, the eight directional feeler/slide
// handlers and the 9C5C commit run on a scratch WRAM, and the clamped velocity moves the sub-pixel position. ----
// CT_DUMPWRAM_AT: a frame, or `end` -- the frame an event-anchored walkscript ran out (g_wsEndAt), the leg's end then.
int g_wsEndAt = -1;
int fieldDumpAt(int frameNo) {
  static int done;
  const char* a = getenv("CT_DUMPWRAM_AT");
  if (!a) return -1;
  if (strcmp(a, "end")) return atoi(a);
  if (g_wsEndAt < 0 || done) return -2;
  done = 1; return frameNo;                       // the first frame (field or world) once the script ran out
}

