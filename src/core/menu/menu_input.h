// menu_input.h - what the buttons do in a menu: each screen's input moves the open menu (menu_session.h) and writes what the
// game keeps. `wr` is $7E's memory, `glb` $7F's; *Held are buttons down in this frame (with the menu's repeat), *New pressed now.
#ifndef CT_MENU_INPUT_H
#define CT_MENU_INPUT_H
#include <stdint.h>
#include "menu_session.h"

void menuEquipWindow(CtMenuSession* ms, uint8_t* wr);
void menuRibbonMembers(CtMenuSession* ms, uint8_t* wr);
int menuArrowCell(const CtMenuSession* ms, const uint8_t* wr, int uHeld, int dHeld, int cell);
void menuEquipInput(CtMenuSession* ms, uint8_t* wr, uint8_t* glb, int lHeld, int rHeld, int uHeld, int dHeld, int aNew, int bNew);
void menuEquipSlotSelect(CtMenuSession* ms, uint8_t* wr, int lHeld, int rHeld, int uHeld, int dHeld, int aNew, int bNew);
void menuTechTarget(CtMenuSession* ms, uint8_t* wr, int lHeld, int rHeld, int uHeld, int dHeld, int aNew, int bNew);
void menuTechList(CtMenuSession* ms, uint8_t* wr, int lHeld, int rHeld, int uHeld, int dHeld, int aNew, int bNew);
void menuEquipCharSelect(CtMenuSession* ms, uint8_t* wr, int lHeld, int rHeld, int uHeld, int dHeld, int aNew, int bNew);
void menuItemInput(CtMenuSession* ms, uint8_t* wr, int lHeld, int rHeld, int uHeld, int dHeld, int aNew, int bNew);

#endif
