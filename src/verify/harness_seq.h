// The sequence stages' harness (--seqppucmp ... --seqstage): the native $C3 stages, their pictures and the reference
// translations graded against the oracle. Moved out of main.c (docs/ROADMAP.md D8), unchanged. ct only.
#pragma once
#include <stdint.h>

int runSeqPpuCmp(const char* romPath, const char* statePath, int frames);
int runSeqPicCmp(const char* romPath, const char* statePath, int frames);
int runRacePicCmp(const char* romPath, const char* statePath, const char* btns, int handoff, int operand, int frames);
int runGwarpCmp(const char* romPath, const char* statePath, int frames);
int runCpuTrace(const char* romPath, const char* statePath, int frames, const char* outPath);
int runWipeDump(const char* romPath, const char* statePath, int k, const char* inPath, const char* outPath, const char* maskPath, uint32_t entryPc, uint32_t exitPc, uint32_t maskPc);
int runWipeAudit(const char* romPath, const char* statePath, int frames);
int runXlatCmp(const char* romPath, const char* statePath, int frames);
int runXlatPhase(const char* romPath, const char* statePath, uint32_t handoff, int extra, int frames);
int runXlatEntries(const char* romPath, const char* statePath, int frames);
int runHdmaBuild(int argc, char** argv);
int runHdmaBuildCmp(int argc, char** argv);
int runHdmaFuzz(int argc, char** argv);
int runRaceStep(int argc, char** argv);
int runRaceStage(int argc, char** argv);
int runSeqStage(int argc, char** argv);
int runSeqBetweenFix(void);   // --seqbetweenfix: the frames between's fixed colour (a mod), on a picture of its own
