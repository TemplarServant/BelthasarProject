// menu_run.h - how a menu opens, goes on and closes (menu_run.c): the frames before its first picture, what runs in each frame
// whatever the screen, and the end of the visit.
#ifndef CT_MENU_RUN_H
#define CT_MENU_RUN_H
#include <stdint.h>
#include "ct_vm.h"
#include "menu_input.h"

void menuOpenBegin(CtMenuSession* ms, uint8_t* wr);                 // asked for: where the ribbon opens
void menuOpenTimes(const CtMenuInput* in);                          // the switch: when the screen is built (S0), when it shows (P)
void menuOpenStep(const CtMenuInput* in, int shopNo);               // a frame up to P
void menuExchangeBuild(CtMenuSession* ms, uint8_t* wr, const CtMenuHost* figures, int inRoom, int frameNo);   // the party exchange, at P
void menuPadsAfterInit(uint8_t* wr);
void menuFrameTasks(CtMenuSession* ms, uint8_t* wr, int menuNmi, int (*soundBusy)(void), int frameNo);
void menuShellStep(CtMenuSession* ms, uint8_t* wr);                 // the screen's frame, before its input
void menuFiguresStep(const CtMenuInput* in, const CtMenuHost* mh);  // the party's figures, after it
void menuHoldsStep(CtMenuSession* ms);                              // the pictures held a few frames
void menuExchangeDone(CtMenuSession* ms);
void menuVisitEnd(CtMenuSession* ms, uint8_t* wr, CtScene* vm, int frameNo);   // the room is lit again: its script goes on

#endif
