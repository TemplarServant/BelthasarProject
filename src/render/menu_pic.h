// menu_pic.h -- the menu's one door to its drawing: a filled CtFrameMenu onto a 256x224 picture.
#ifndef CT_MENU_PIC_H
#define CT_MENU_PIC_H
#include <stdint.h>
#include "game_frame.h"
void CtMenuPictureDraw(uint8_t* fb, const CtFrameMenu* f);
#endif
