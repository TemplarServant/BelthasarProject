// textpack.h - a pack's dialogue, a mod: words shown in the game's text boxes in place of its own (textpack.c; docs/ART_PACKS.md).
//
//   packs/<name>/texts/<table>.txt        the boxes of one table of dialogue, six hexadecimal digits; UTF-8
//
//     [012]                               a box: its number in the table
//     The first page's lines,
//     four at most.
//     ---                                 the next page
//     {crono}, look!                      a name the player chose
//     # a remark                          not shown
//
// The game goes on with its own text: how long a page types, where it stops and what the buttons do are its own. What is drawn is
// the pack's page of the same number, as far along as the game's.
#ifndef CT_TEXTPACK_H
#define CT_TEXTPACK_H
#include <stddef.h>
#include "ct_vm.h"
#include "frame.h"
#ifdef __cplusplus
extern "C" {
#endif
// The box as it is drawn (frame.h) with the pack's words, when it has that page; `sc` gives the names and numbers. 1 = changed.
int  CtTextPackBox(CtFrameTextBox* box, int table, int index, const CtScene* sc);
void CtTextPackStatus(char* out, size_t n);        // what the F1 overlay shows
int  CtTextPackCheck(const char* folder);          // --pack-check: what the game would never show, or show cut. How many
int  CtTextsExport(const char* folder, int* kept); // the game's own dialogue, from the player's data, as a pack's: how many boxes; -1 failed
#ifdef __cplusplus
}
#endif
#endif
