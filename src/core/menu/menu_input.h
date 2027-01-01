// menu_input.h - what the buttons do in a menu: each screen's input moves the open menu (menu_session.h) and writes what the
// game keeps. `wr` is $7E's memory, `glb` $7F's; *Held are buttons down in this frame (with the menu's repeat), *New pressed now.
#ifndef CT_MENU_INPUT_H
#define CT_MENU_INPUT_H
#include <stdint.h>
#include "menu_session.h"

#define CT_SRAM_BYTES 0x2000               // the cart's SRAM: 8 KB at $30:6000-7FFF

// What a menu's input reads and may ask of the program around it.
typedef struct CtMenuInput {
  CtMenuSession* ms;
  uint8_t *wr, *glb;
  CtMenuShop* shop;
  const CtMenuHost* loader;                   // the save list's rows, read
  struct CtScene* vm;                         // the room behind (the fight speed's choice sets its flag)
  uint8_t* sram;                              // the battery, CT_SRAM_BYTES
  void (*sramStore)(void);                    //   ...kept
  void (*repair)(int slot, uint8_t* wr);      // `slot` was just loaded: what an earlier version lost, put back
  const uint8_t* (*plusImage)(int slot);      //   ...and the battery with `slot` put right, for New Game +
  const uint8_t* nameGrid;                    // the naming screen's 80 keys
  int nameFrames;                             //   ...and the frames it takes to be built
  uint16_t padSerial;
  int eraseOnePad;                            // the option (settings.h)
  int frameNo, trace;
} CtMenuInput;
extern uint8_t g_menuSramBefore[CT_SRAM_BYTES];          // the battery as it was before a Yes to "Erase old save?"

CtMenuRibbonState menuRibbonState(const CtMenuSession* ms, const uint8_t* wr);   // the ribbon as it stands now
void menuInput(const CtMenuInput* in);        // a frame of it, whatever the screen
void menuScreenInput(const CtMenuInput* in, int lHeld, int rHeld, int uHeld, int dHeld, int aNew, int bNew);
void menuSaveInput(const CtMenuInput* in, int lHeld, int rHeld, int uHeld, int dHeld, int aNew, int bNew);
void menuLoaderInput(const CtMenuInput* in, int dir1, int nav, int aNew, int bNew);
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
