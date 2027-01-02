// The characters, as views (state_word.h).
#ifndef CT_PARTY_H
#define CT_PARTY_H
#include "state_word.h"
#include "battle_ram.h"   // BR_CHAR_SHEET

// The seven stats in the order the sheet and the status screen have them.
enum { CT_STAT_POWER, CT_STAT_STAMINA, CT_STAT_SPEED, CT_STAT_MAGIC, CT_STAT_HIT, CT_STAT_EVADE, CT_STAT_MAGIC_DEF, CT_STATS };

// A character's sheet: what a save keeps of him. A fight copies it into his seat's block and plays on that copy, then copies it
// back (FD/AE7D, C1/B442), so a seat's block begins with these same fields. An enemy's block is NOT a sheet: it is filled from
// the enemy's own record, and +27..+2A are no equipment there.
typedef struct CtCharSheet {
  uint8_t id;               // 0 Crono, 1 Marle, 2 Lucca, 3 Robo, 4 Frog, 5 Ayla, 6 Magus: the attack's formula goes by it
  uint8_t _01;
  uint8_t flags;            // in a fight: bit 0 = the HP is down to an eighth
  CtLe16  hp;
  CtLe16  hpMaxOwn;         // the most HP he has by his level; a fight takes its limit from here
  CtLe16  mp, mpMax;
  uint8_t stat[CT_STATS];   // the stats he has by his level and tabs
  uint8_t level;
  CtLe24  xp;
  uint8_t _16[7];
  uint8_t status[10];       // in a fight: [0] bit 7 = down; the ailments follow
  uint8_t helm, armor, weapon, accessory;   // item numbers
  CtLe16  xpToNext;         // to the next level
  CtLe16  tpToNext;         // to the next tech
  uint8_t statAtOne[CT_STATS];   // the stats he grows from, a tab's added, in ANOTHER order: power, stamina, speed, hit, evade, magic, magic defence
  uint8_t statNow[CT_STATS];     // `stat` with the equipment on: what the status screen shows and a fight uses
  uint8_t attack, defense;
  CtLe16  hpMax;            // the most HP with the equipment on: the menus' limit. A fight keeps resistances in these bytes
  uint8_t _41[15];
} CtCharSheet;
CT_VIEW_SIZE(CtCharSheet, 0x50);
CT_VIEW_AT(CtCharSheet, hp, 0x03);          // C2/9137, C1/ED04
CT_VIEW_AT(CtCharSheet, hpMaxOwn, 0x05);    // C1/F871; C2/9295 starts from it
CT_VIEW_AT(CtCharSheet, mp, 0x07);
CT_VIEW_AT(CtCharSheet, mpMax, 0x09);       // C1/F8C0
CT_VIEW_AT(CtCharSheet, stat, 0x0B);        // C2/9196
CT_VIEW_AT(CtCharSheet, level, 0x12);       // C1/F818
CT_VIEW_AT(CtCharSheet, xp, 0x13);          // C1/F90A
CT_VIEW_AT(CtCharSheet, status, 0x1D);      // C1/B2B1
CT_VIEW_AT(CtCharSheet, helm, 0x27);        // C2/9286
CT_VIEW_AT(CtCharSheet, armor, 0x28);       // C2/9281
CT_VIEW_AT(CtCharSheet, weapon, 0x29);      // C2/9276
CT_VIEW_AT(CtCharSheet, accessory, 0x2A);   // C2/9295
CT_VIEW_AT(CtCharSheet, xpToNext, 0x2B);    // C1/F83D
CT_VIEW_AT(CtCharSheet, tpToNext, 0x2D);    // C1/F4AF, C2/BDEB
CT_VIEW_AT(CtCharSheet, statAtOne, 0x2F);   // C1/F633, C2/B303
CT_VIEW_AT(CtCharSheet, statNow, 0x36);     // C2/9160
CT_VIEW_AT(CtCharSheet, attack, 0x3D);      // C2/91DB
CT_VIEW_AT(CtCharSheet, defense, 0x3E);
CT_VIEW_AT(CtCharSheet, hpMax, 0x3F);       // C2/9295

// The sheet of a character, to change and to read. There are seven; the game itself asks with `id & 7`, so mask an id that may be
// more. (The eighth place is not a sheet: the counts of techs learned lie in it.)
static inline CtCharSheet* ctSheet(uint8_t* mem, int character) { return (CtCharSheet*)(mem + BR_CHAR_SHEET + character * (int)sizeof(CtCharSheet)); }
static inline const CtCharSheet* ctSheetC(const uint8_t* mem, int character) { return (const CtCharSheet*)(mem + BR_CHAR_SHEET + character * (int)sizeof(CtCharSheet)); }

#endif
