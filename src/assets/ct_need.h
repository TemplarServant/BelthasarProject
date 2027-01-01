#ifndef CT_NEED_H
#define CT_NEED_H
// Memory the game cannot go on without: a room's maps and graphics, a fight's, a decompressed block. The system may refuse
// it in the middle of a game (every program shares one page file), and a refused block read as a loaded one was a crash, or
// a game that closed without a word. So these never return NULL: refused, they call the host's handler, which tells the
// player and leaves (field.c fieldStop), and end the program if it comes back. What the game can do without (a mod's
// picture) comes from CtSpare, which may return NULL. The main thread's only: no parallel loop, nor the sound's thread, loads a room
// or decompresses.
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

void* CtNeed(size_t bytes);                 // malloc; the block is released with free
void* CtNeedZero(size_t count, size_t size);   // calloc

// The rule: without the block, does the game still show the right room, or nearly? CtSpare; otherwise CtNeed.
// CtSpare is malloc: a mod's picture, a few cells of the tilemap; the caller looks at the answer.
// `what` names it for a check's CT_SPAREFAIL=<what>[,<what>...], which refuses every one of those names.
void* CtSpare(size_t bytes, const char* what);

// The host's handler: it must not ask for memory it cannot do without, and must not return.
typedef void (*CtNeedHandler)(size_t bytes);
void CtNeedOnFail(CtNeedHandler fn);

#ifdef __cplusplus
}
#endif

#endif
