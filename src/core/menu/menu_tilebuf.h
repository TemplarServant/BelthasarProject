// menu_tilebuf.h - the menu's tilemap buffers as the field host models them (menu_tilebuf.c): $7E:3E00-$5DFF byte
// by byte with a known flag, C2's writers the model follows (the window programs, the tabs, the equip and list screens),
// the four records that carry the buffers into VRAM and their drain C2/8663. Private to the Belthasar program.
#ifndef CT_MENU_TILEBUF_H
#define CT_MENU_TILEBUF_H
#include <stdint.h>

extern int g_mbOn;                     // the X path's menu (mode 1, the ribbon) is modelled

void mbDrain(void);
void mbDumpAt(int frameNo);
void mbPoison(const char* why);
void mbClose(void);
void mbOpen(int on);
void mbProgram(const uint8_t* s7, int prog);
void mbMarble(void);
void mbTone(int r0412);
void mbTabStart(const uint8_t* s7, int tab);
void mbTabEnd(const uint8_t* s7, int tab);
void mbEquipOpen(const uint8_t* s7);
void mbEquipStep(const uint8_t* s7, int last);
void mbEquipCloseBuild(const uint8_t* s7);
void mbEquipCloseSetup(const uint8_t* s7);
void mbEquipCloseStep(const uint8_t* s7, int last);
void mbListOpen(const uint8_t* s7);
void mbListClose(const uint8_t* s7);
#endif
