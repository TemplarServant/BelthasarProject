// field_fight.h - the fight as its picture has it (field_fill.c): the module's page and host copied once a picture, before
// its first pixel. What draws a fight reads this, never the running fight. A copy of the module's own layout, not a list of
// what is on the screen: the painter (battle_draw.c) makes that list from it. Private to the Belthasar program.
#ifndef CT_FIELD_FIGHT_H
#define CT_FIELD_FIGHT_H
#include "battle.h"
#include "battle_oam_check.h"
#include "frame.h"
typedef struct FieldFightPic {
  uint8_t page[0x20000];        // $7E with the HDMA tables this picture has (CtBattlePictureTables) and, once the fight is over,
                                //   its last feet; $7F in the exit tail alone
  CtBattleHost host;            // the module's side, on that page
  int oam; CtBattleHost oamHost; const uint8_t* oamPage;   // the combatants as the NMI last uploaded them (0: none yet)
  CtBattleOamShip ship;         // the sprites' image that NMI sent
  const uint8_t* strip;         // the status strip's tilemap as uploaded
  int before;                   // the fight's first compose is not uploaded yet: the field's OAM shows
  int boot; CtFrameObjs bootObjs;   // ...and these are its sprites
  int objOff;                   // no sprite shows (TM / TS / the math)
  int paused;                   // the Start pause
} FieldFightPic;
extern FieldFightPic g_fightPic;
void fieldFightPageFill(const CtBattleHost* h, const uint8_t* m7);   // the page and the host
#endif
