// wordpack.h - a pack's words for the menus, the fights and the maps, a mod (wordpack.c; the files are read by textpack.c).
//
//   packs/<name>/texts/items.txt          an entry a number, one line each, as the game's dialogue is written (textpack.h)
//                                         item_descriptions, techs, tech_descriptions, enemies, enemy_techs, battle_messages,
//                                         places and menus.txt likewise
//
// Only what is drawn changes: the game counts, types and waits by its own words. An entry that is not there, is empty or is the
// game's own leaves the game's drawing as it is. What is wider than its place is cut at a whole letter.
//
// menus.txt's numbers are fixed, a released pack counts on them: 0-52 the labels, 53-59 the fight's strip, 76-77 those of the proportional font, 80-89 the kinds of item, 90-119 the chapters,
// 120-127 the eras, 130-189 the strings of the Config bar, 190-193 the exchange's two prompts and 194-197 the battle modes' two descriptions, a
// line each.
#ifndef CT_WORDPACK_H
#define CT_WORDPACK_H
#include <stdint.h>
#include "game_frame.h"
enum { CT_WORDS_ITEMS, CT_WORDS_ITEM_LINES, CT_WORDS_TECHS, CT_WORDS_TECH_LINES, CT_WORDS_ENEMIES, CT_WORDS_ENEMY_TECHS, CT_WORDS_MESSAGES,
       CT_WORDS_PLACES, CT_WORDS_MENUS, CT_WORD_FILES };
enum { CT_WORDS_FIRST = 0x1000000 };                        // textpack.c's table of word file k is this + k
// The lists the entries make: a file's, or a part of menus.txt.
enum { CT_LIST_ITEMS, CT_LIST_ITEM_LINES, CT_LIST_TECHS, CT_LIST_TECH_LINES, CT_LIST_ENEMIES, CT_LIST_ENEMY_TECHS, CT_LIST_MESSAGES, CT_LIST_PLACES,
       CT_LIST_KINDS, CT_LIST_CHAPTERS, CT_LIST_ERAS, CT_LIST_CONFIG, CT_LIST_LABELS, CT_LIST_LABEL_LINES, CT_LIST_EXCHANGE, CT_LIST_MODES, CT_LIST_STRIP, CT_WORD_LISTS };

// The menu with the pack's words: `f` itself when the pack has none, else a copy, good until the next call.
const CtFrameMenu* CtWordPackMenu(const CtFrameMenu* f);

// For a drawer of its own. All three take a list (CT_LIST_*), write the pack's words cut to their place and return 1, or 0 and leave
// `out` alone: the pack has none, or the game's own. `mem` ($7E) gives the names the player chose.
int CtWordEntry(int list, int i, const uint8_t* mem, char* out, int cap);          // entry i
int CtWordInPlaceOf(int list, const char* own, char* out, int cap);                 // the entry whose own word this is (names, kinds, eras ..)
int CtWordTyped(int list, int i, const uint8_t* mem, int typed, int all, char* out, int cap);   // entry i, as far along as `typed` of the game's `all` letters
int CtWordLetters(const char* s);                          // how many letters, the accents not counted
// A string of the game at `at` of the ROM up to its 00, in textpack.h's form: letters, words in braces (a 1 and a code), \n.
int CtWordDecode(long at, char* out, int cap);             // its length, -1 = the player's data has not all of it
int CtWordFromTable(long table, long bank, int i, char* out, int cap);   // ...at pointer i of a table, into `bank`

// ---- For fightwords.c ----
enum { CT_STRIP_ATTACK, CT_STRIP_TECH, CT_STRIP_COMBO, CT_STRIP_ITEM, CT_STRIP_KIND, CT_STRIP_DUAL, CT_STRIP_TRIPLE };   // CT_LIST_STRIP's
int CtWordPackOn(void);                                    // the pack that is on has words
char ctWordLetterOf(uint8_t code);                         // a character of the game's fonts, as a text has it
int ctWordOwn(int list, int i, char* out, int cap);        // entry i's own words, its words in braces in them; 0 blank, -1 not in the data
const char* ctWordRaw(int list, int i);                    // ...and the pack's, when they are others, or NULL
void ctWordCut(int list, int i, const char* s, char* out, int cap);   // `s`, cut to entry i's place
void ctWordCells(uint16_t* cell, int n, const char* s, int base);     // `s` in cells of a tilemap that keep their attributes

// ---- For textpack.c ----
int ctWordFileOf(const char* name);                        // the word file of this name, -1 = none
const char* ctWordTags(int file);                          // the codes of the words in braces it may have
int ctWordLetter(int file, int i, char* c, int n);         // a letter (`n` bytes) as its font has it; 0 = it has none
int CtWordsExport(const char* folder, int* kept, int* absent);   // the files written: how many entries; -1 failed
void CtWordPackCheck(const uint8_t* font, const char* folder);
#endif
