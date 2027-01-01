// field_lock.h - the cartridge beside the game, for the checks: the lockstep oracle (CT_FIELDLOCK), one oracle frame per engine
// frame with the CT_PROJECT comparisons and the verdict, and a seed state's VRAM and sound processor (CT_SEED_VRAM,
// CT_AUDIO_SEEDSTATE). In src/verify/field_lockstep.c; a program made without the emulator has none of it (no_reference.c).
#ifndef CT_FIELD_LOCK_H
#define CT_FIELD_LOCK_H
#include <stdint.h>

typedef struct FieldMain FieldMain;
struct CtAudio;

void fieldLockInit(const char* statePath);
void fieldLockOracleFrame(FieldMain* fm);      // the oracle's frame, a room's
void fieldLockWorldFrame(FieldMain* fm);       //   ...the world map's
void fieldLockGrade(int frameNo);
int  fieldSeedVramFromEnv(const char* tag);
int  fieldSeedState(const char* path);         // the state the run was seeded from: the lockstep's, else this one; 1: there is one
int  fieldSeedStateVram(uint16_t* vram);
void fieldSeedStateSound(struct CtAudio* a);
int  fieldModeMapBuildTest(void);              // --mapbuildtest
#endif
