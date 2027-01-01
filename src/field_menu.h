// field_menu.h - the X menu's phase 2 in the field host (field_menu.c): the mode-1 shell frame, the open screen's draw
// and the menu's input with its per-screen arms (equip, tech, item, save). Moved out of field.c (docs/ROADMAP.md D8).
// Private to the Belthasar program; needs field_main.h (FieldMain) before it.
#ifndef CT_FIELD_MENU_H
#define CT_FIELD_MENU_H
#include "field_main.h"   // FieldMain

void fieldMenuShellFrame(FieldMain* fm);
void fieldMenuScreenDraw(const FieldMain* fm, const CtMenuHost* mh);
void fieldMenuHost(FieldMain* fm, CtMenuHost* mh);
void fieldMenuExchDraw(const FieldMain* fm, const CtMenuHost* mh, uint8_t* fb);
void menuRibbonMembers(FieldMain* fm);
void fieldMenuInput(FieldMain* fm);
void fieldMenuScreenInput(FieldMain* fm, int lHeld, int rHeld, int uHeld, int dHeld, int aNew, int bNew);
void fieldMenuEquipInput(FieldMain* fm, int lHeld, int rHeld, int uHeld, int dHeld, int aNew, int bNew);
void fieldMenuEquipSlotSelect(FieldMain* fm, int lHeld, int rHeld, int uHeld, int dHeld, int aNew, int bNew);
void fieldMenuTechTarget(FieldMain* fm, int lHeld, int rHeld, int uHeld, int dHeld, int aNew, int bNew);
void fieldMenuTechList(FieldMain* fm, int lHeld, int rHeld, int uHeld, int dHeld, int aNew, int bNew);
void fieldMenuEquipCharSelect(FieldMain* fm, int lHeld, int rHeld, int uHeld, int dHeld, int aNew, int bNew);
void fieldMenuItemInput(FieldMain* fm, int lHeld, int rHeld, int uHeld, int dHeld, int aNew, int bNew);
void fieldMenuSaveInput(FieldMain* fm, int lHeld, int rHeld, int uHeld, int dHeld, int aNew, int bNew);

// field.c's, used here
#define CT_SRAM_BYTES 0x2000               // the cart's SRAM: 8 KB at $30:6000-7FFF
extern CtMenuShop menuShop;                // the shop (screen $0C), menu.c
uint8_t* fieldSram(void);
void fieldSramStore(void);
void fieldSaveRepair(int slot, uint8_t* wram);
const uint8_t* fieldSaveRepairPlus(int slot);
void menuItemPanelPoses(const uint8_t* s7);
void menuTechPanelPoses(const uint8_t* s7);
void fieldMenuTestFrame(FieldMain* fm, CtMenuHost* mhp, int* closeReqp);
void fieldLoaderHost(CtMenuHost* o);
#endif
