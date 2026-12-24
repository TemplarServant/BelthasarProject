#ifndef CT_NEED_H
#define CT_NEED_H
// Memory the game cannot go on without: a room's maps and graphics, a fight's, a decompressed block. The system may refuse
// it in the middle of a game (every program shares one page file), and a refused block read as a loaded one was a crash, or
// a game that closed without a word. So these never return NULL: refused, they call the host's handler, which tells the
// player and leaves (field.c fieldStop), and end the program if it comes back. What can do without its memory (a mod's
// picture) asks malloc and looks at the answer. The main thread's only: no parallel loop, nor the sound's thread, loads a room
// or decompresses.
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

void* CtNeed(size_t bytes);                 // malloc; the block is released with free
void* CtNeedZero(size_t count, size_t size);   // calloc

// The host's handler: it must not ask for memory it cannot do without, and must not return.
typedef void (*CtNeedHandler)(size_t bytes);
void CtNeedOnFail(CtNeedHandler fn);

#ifdef __cplusplus
}
#endif

#endif
