// room_pause.h - Start pauses the room (room_pause.c): C0/18DF-190F, one call a frame.
#ifndef CT_ROOM_PAUSE_H
#define CT_ROOM_PAUSE_H
#include <stdint.h>
#include "ct_vm.h"

int  roomPauseMayStart(const uint8_t* wr, CtScene* vm);              // the main loop is at its head and does not refuse it
void roomPauseStart(uint8_t* wr, CtScene* vm, uint16_t port);        // C0/18E8-18F4: half the brightness, the play clock stopped
void roomPauseHold(uint8_t* wr, CtScene* vm);                        // C0/18FF: another frame of it
void roomPauseEnd(uint8_t* wr, CtScene* vm);                         // C0/190F: a new Start

#endif
