// The agent-facing oracle probes (harness_probe.c): --read / --monitor / --followscene / --followvm / --teleport, the
// load cost, the life trace and their WRAM watch helpers. Moved out of main.c (docs/ROADMAP.md D8). ct only.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include "ct_cpu_infra.h"

typedef struct { uint32_t addr; int off; int len; int vram; } CtWatch;
typedef void (*CtFrameCb)(Snes* s, int f, void* ctx);
typedef struct { uint8_t bank; uint16_t pc; } CtPcW;

int ctWramOff(uint32_t addr);
uint32_t ctParseAddr(const char* s, char** end);
int ctParseWatch(const char* spec, CtWatch* w, int maxw);
void ctHexRegion(const uint8_t* ram, int off, int len, char* buf, size_t bn);
#ifndef CT_ORACLE_ONLY
int runLoadCost(const char* romPath, const char* statePath, int loc);
#endif
void ctPokeWram(Snes* s, const char* spec);
int runCallRom(const char* romPath, const char* statePath, const char* addrSpec,
                      const CtCallSetup* proto, int settleN, int showWrites, int jsonOut,
                      const char* pokeSpec);
int runRead(const char* romPath, const char* statePath, const char* spec,
                   int settleN, int jsonOut);
int ctStream(const char* romPath, const char* statePath, const char* inputScript,
                    int frames, int settleN, CtFrameCb cb, void* ctx, int jsonWrap);
void cbFollowScene(Snes* s, int f, void* vctx);
int runFollowScene(const char* romPath, const char* statePath, const char* inputScript,
                          int frames, int settleN, int jsonOut);
int ctParsePcWatch(const char* spec, CtPcW* w, int maxw);
int runLifeTrace(const char* romPath, const char* statePath, const char* wspec,
                        const char* pcspec, const char* script, int frames, int settleN);
const uint8_t* ctWatchBytes(const Snes* s, const CtWatch* w, int* off);
void cbMonitor(Snes* s, int f, void* vctx);
int runMonitor(const char* romPath, const char* statePath, const char* addrs,
                      const char* inputScript, int frames, int settleN,
                      int diffOnly, int writer, int jsonOut);
void cbFollowVm(Snes* s, int f, void* vctx);
int runFollowVm(const char* romPath, const char* statePath, int obj,
                       const char* inputScript, int frames, int settleN, int jsonOut);
#ifndef CT_ORACLE_ONLY
int runFollowTest(const char* romPath, const char* statePath, const char* datPath,
                         const char* inputScript);
#endif
int runTeleport(const char* romPath, const char* statePath, int scene, int tx, int ty,
                       int facing, const char* method, int frames, const char* outPath);
