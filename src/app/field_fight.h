// field_fight.h - the fight as its picture has it (field_fill.c): the module's page and host copied once a picture, before
// its first pixel. What draws a fight reads this, never the running fight. The page and the host are a copy of
// the module's own layout; `figs` is the list of what is on the screen, made from them here. Private to the Belthasar program.
#ifndef CT_FIELD_FIGHT_H
#define CT_FIELD_FIGHT_H
#include "battle.h"
#include "battle_oam_check.h"
#include "frame.h"
#include "fight_figures.h"
typedef struct FieldFightPic {
  uint8_t page[0x20000];        // $7E with the HDMA tables this picture has (CtBattlePictureTables) and, once the fight is over,
                                //   its last feet; $7F in the exit tail alone
  CtBattleHost host;            // the module's side, on that page
  int oam; CtBattleHost oamHost; const uint8_t* oamPage;   // the combatants as the NMI last uploaded them (0: none yet)
  CtBattleOamShip ship;         // the sprites' image that NMI sent
  const uint8_t* strip;         // the status strip's tilemap as uploaded
  int words;                    // ...with a pack's words, a mod (fightwords.h)
  int before;                   // the fight's first compose is not uploaded yet: the field's OAM shows
  CtFightFigures figs;          // its figures, back to front
  int paused;                   // the Start pause
} FieldFightPic;
extern FieldFightPic g_fightPic;
void fieldFightPageFill(const CtBattleHost* h, const uint8_t* m7);   // the page and the host
#endif
