// field_menu.h - the X menu's phase 2 in the field host (field_menu.c): the mode-1 shell frame, the open screen's draw
// and the menu's input with its per-screen arms (equip, tech, item, save).
// Private to the Belthasar program; needs field_main.h (FieldMain) before it.
#ifndef CT_FIELD_MENU_H
#define CT_FIELD_MENU_H
#include "menu_input.h"
#include "menu_run.h"
#include "field_menu_save.h"
#include "field_main.h"   // FieldMain
#include "menu_panel_poses.h"

void fieldMenuShellFrame(FieldMain* fm);
void fieldMenuInputOf(FieldMain* fm, CtMenuHost* lh, CtMenuInput* in);   // (*lh: the save list's host, filled too)
void fieldMenuScreenDraw(const FieldMain* fm, const CtMenuHost* mh);
void fieldMenuHost(FieldMain* fm, CtMenuHost* mh);
void fieldMenuExchDraw(const FieldMain* fm, const CtMenuHost* mh, uint8_t* fb);

// the host's, used here
extern CtMenuShop menuShop;                // the shop (screen $0C), field_state.c
uint8_t* fieldSram(void);
void fieldSramStore(void);
void fieldSaveRepair(int slot, uint8_t* wram);
const uint8_t* fieldSaveRepairPlus(int slot);
void fieldMenuTestFrame(FieldMain* fm, CtMenuHost* mhp, int* closeReqp);
void fieldLoaderHost(CtMenuHost* o);
#endif
