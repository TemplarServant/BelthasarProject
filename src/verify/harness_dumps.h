// harness_dumps.c: the oracle dumps and state modes (D8, out of main.c).
#ifndef HARNESS_DUMPS_H
#define HARNESS_DUMPS_H
#include <stdint.h>
#include "ct_cpu_infra.h"

void dumpWram(const Snes* s);
#ifndef CT_ORACLE_ONLY
int runPortCheck(const char* romPath);
#endif
#ifndef CT_ORACLE_ONLY
int runBootCheck(const char* romPath);
#endif
int runDumpCgram(const char* romPath, int frames, const char* outPath);
int runAramDump(const char* romPath, const char* statePath, int frames,
                       const char* outPath, const char* atSpec);
int runDumpFb(const char* romPath, int frames, int script, const char* outPath);
int runDumpVram(const char* romPath, int frames, const char* outPath);
int runDumpFlags(const char* romPath, int frames, const char* outPath);
int runPlayFlags(const char* romPath, int frames, const char* outPath);
#ifndef CT_ORACLE_ONLY
int runCheckOAM(const char* romPath);
#endif
#ifndef CT_ORACLE_ONLY
int runDumpOam(const char* romPath, int frames, int mash, int script, const char* outPath);
#endif
#ifndef CT_ORACLE_ONLY
int runFindOam(const char* romPath, int frames, int mash, int script, uint32_t watchAddr, uint32_t watchLen);
#endif
int runSaveState(const char* romPath, int frames, int mash, const char* outPath);
int runLoadState(const char* romPath, const char* statePath, const char* flagsOut);
int runDumpCgramSeq(const char* romPath, int start, int count, const char* prefix);

#endif
