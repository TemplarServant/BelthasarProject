// textpack.h - a pack's dialogue, a mod: words shown in the game's text boxes in place of its own (textpack.c; docs/ART_PACKS.md).
//
//   packs/<name>/texts/<table>.txt        the boxes of one table of dialogue, six hexadecimal digits; UTF-8
//   packs/<name>/texts/items.txt ..       the words of the menus, the fights and the maps (wordpack.h)
//
//     [012]                               a box: its number in the table
//     The first page's lines,
//     four at most.
//     ---
//     {crono}, look!                      the next page (---); a name the player chose
//     # a remark                          not shown
//
// The game goes on with its own text: how long a page types, where it stops and what the buttons do are its own. What is drawn is
// the pack's page of the same number, as far along as the game's.
#ifndef CT_TEXTPACK_H
#define CT_TEXTPACK_H
#include <stddef.h>
#include <stdio.h>
#include "ct_vm.h"
#include "frame.h"
#ifdef __cplusplus
extern "C" {
#endif
// The box as it is drawn (frame.h) with the pack's words, when it has that page or a new name for the item the page tells of; `sc`
// gives the names and numbers. A treasure box is box $012A of the table 1EFF00. 1 = changed.
int  CtTextPackBox(CtFrameTextBox* box, int table, int index, CtScene* sc);
void CtTextPackStatus(char* out, size_t n);        // what the F1 overlay shows
int  CtTextPackCheck(const char* folder);          // --pack-check: what the game would never show, or show cut. How many
// The game's own, from the player's data, as a pack's: how many boxes of dialogue and words (wordpack.h) were written, how many are in
// files already there, and how many words the data has not. -1 = failed.
typedef struct CtTextsMade { int boxes, boxesKept, words, wordsKept, wordsAbsent; } CtTextsMade;
int  CtTextsExport(const char* folder, CtTextsMade* made);
#ifdef __cplusplus
}
#endif
// ---- For wordpack.c ----
// A letter with an accent is two bytes (marks8.h), a word only the game knows is a 1 and its code.
enum { CT_TAG_NAME = 0x11, CT_TAG_TECH = 0x21, CT_TAG_ENEMY = 0x22 };
int  ctTextPackWords(int* serial);                 // how many words the pack that is on has; `serial` changes when it is read again
const char* ctTextPackEntry(int table, int index); // its entry, as the file has it, or NULL
int  ctTextTagWide(int code);                      // the most points such a word takes
void ctTextOut(FILE* f, const char* s, int len);   // as a file writes it
void ctTextRefused(const char* file, int line, const char* why);
#endif
