// input.c -- CtReadJoypad, the per-frame joypad read graded by --checkjoy (see input.h): the controller's word as the
// SNES auto-joypad hands it to $4218 / $4219, then the game's own latch C2/84F0 + C2/8545 (player.c CtJoypadPoll).
#include "input.h"
#include "player.h"

void CtReadJoypad(uint8_t* ram, uint16_t held) {
  CtJoypadPoll(ram, CtJoypadPort(held));
}
