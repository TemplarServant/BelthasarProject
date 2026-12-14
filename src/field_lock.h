// field_lock.h - the lockstep oracle inside Belthasar (field_lock.c, CT_FIELDLOCK): the oracle's set-up, one oracle
// frame per engine frame with the CT_PROJECT comparisons and the verdict, plus the port's state files and a seed
// state's VRAM and SPC (CT_SEED_VRAM, CT_AUDIO_SEEDSTATE). Private to the Belthasar program.
#ifndef CT_FIELD_LOCK_H
#define CT_FIELD_LOCK_H
#include <stdint.h>
#include "scene.h"
#include "snes.h"

extern Snes* g_lockOracle;             // the oracle running beside the port (NULL: no CT_FIELDLOCK)
extern int   g_lockPrevX, g_lockPrevY; // the lead's previous-frame place, injected at the ROM's phase
extern int   g_seedVramKnown;          // (CT_SEED_VRAM_KNOWN)

void fieldLockInit(const char* statePath);
int fieldSeedVramFromEnv(const char* tag);
int fieldStateSave(CtScene* vm, const char* path, const double plr[4]);
int fieldStateLoad(CtScene* vm, const char* path, double plr[4]);
Snes* fieldSeedStateLoad(const char* statePath);
void fieldLockFrame(uint16_t ob, int frameNo, int tframes, int inWorld, int owPx, int owPy);
void fieldLockGrade(int frameNo);
#endif
