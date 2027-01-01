// fightwords.h - a pack's words in a fight, a mod (fightwords.c): the strip's names and commands, and the message window.
#ifndef CT_FIGHTWORDS_H
#define CT_FIGHTWORDS_H
#include <stdint.h>
#include "battle.h"
// The strip's image (CtBattleHost.stripVram) with the pack's words: a copy, good until the next call, or NULL when the pack has none. A
// letter with an accent is a character from CT_MARK_TILES on (marks8.h). `mem`: $7E as the picture has it.
const uint8_t* CtFightWordsStrip(const uint8_t* strip, const uint8_t* mem);
// The message window's characters in `h`, the picture's own copy of the fight, once a frame in a fight; `item` = $7F:0200.
void CtFightWordsMessage(CtBattleHost* h, int item);
#endif
