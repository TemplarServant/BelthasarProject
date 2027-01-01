// room_pause.c - Start pauses the room (room_pause.h).
#include "room_pause.h"
#include "hdma_table.h"
#include "pad_latch.h"
#include "player.h"
#include "room_map.h"
#include "field_ram.h"

int roomPauseMayStart(const uint8_t* wr, CtScene* vm) {
  if (wr[FR_PAUSE_REFUSED] || !CtSceneExplore(vm)) return 0;   // C0/18E0 / 18E4
  // C0/00A1 is its only call: the main loop, on a pass that reaches its head.
  const int xk = CtSceneXferFrame(vm);
  return !(CtSceneOffMainLoop(vm) || CtSceneMainLoopParked(vm) || (xk != CT_XF_NORMAL && xk != CT_XF_ENTER));
}

void roomPauseStart(uint8_t* wr, CtScene* vm, uint16_t port) {
  CtMenuClockTick(wr);                                       // this frame's NMI came before the store below
  CtJoypadLatchNew(wr, port);                                // C0/0097-009F, ahead of the poll at the same head
  wr[FR_PAUSE_BRIGHT_SAVE] = wr[FR_INIDISP_SHADOW];
  wr[FR_INIDISP_SHADOW] >>= 1;
  wr[FR_PLAY_CLOCK_PAUSE] = 0xFF;
  CtSceneSyncBright(vm);
  fieldWaitEC60(wr);                                         // C0/18F4
}

void roomPauseHold(uint8_t* wr, CtScene* vm) {
  wr[FR_INIDISP_SHADOW] = (uint8_t)(wr[FR_PAUSE_BRIGHT_SAVE] >> 1);   // C0/18FF
  CtHdmaTableBuild(wr);                                      // C0/1904 JSL FD/C2C1
  wr[FR_HDMA_BUILD_FLAGS] = 0;                               // C0/1908 STZ $53
  fieldWaitEC60(wr);
  CtSceneSyncBright(vm);
}

void roomPauseEnd(uint8_t* wr, CtScene* vm) {
  wr[FR_INIDISP_SHADOW] = wr[FR_PAUSE_BRIGHT_SAVE];
  CtSceneSkipPadLatch(vm);                                   // (C0/0097 ran before the pause)
  CtSceneSyncBright(vm);
}
