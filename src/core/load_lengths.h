// load_lengths.h - a run's loads and the frames each kept the screen black, written to a list and played back from one
// (load_lengths.c). A MEASUREMENT: with both switches unset the game's own lengths stand. docs/DEBUG_SURFACE.md.
#ifndef CT_LOAD_LENGTHS_H
#define CT_LOAD_LENGTHS_H

// A stretch begins: `own` is the length the game gives it, the answer the one to use (the list's, when one is played). `atOnce`
// (may be NULL): the world's first pass runs on the last black frame; the list carries it too.
int  loadLengthBegin(const char* kind, int id, int frame, int own, int* atOnce);
void loadLengthWork(long own, long sprites, long ops, long sound);   // its cycles by share, for the list
void loadLengthSound(long cycles, int frames);   // ...and a sound sent meanwhile took so long, and made it so many frames longer
void loadLengthEnd(int frames);         // it took so many: its line is written

// ...one whose length is known at once.
int  loadLength(const char* kind, int id, int frame, int own, int* atOnce, long cycles);

#endif
