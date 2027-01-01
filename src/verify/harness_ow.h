// The overworld's probes and checks (--owwatch ... --owprobe): the world engine against the oracle. Moved out of main.c (docs/ROADMAP.md D8), unchanged. ct only.
#pragma once
#include <stdint.h>

int runOwWatch(const char* romPath, const char* statePath);
int runTextWatch(const char* romPath, const char* statePath);
int runCheckOwCam(const char* romPath, const char* statePath);
int runCheckOwMove(const char* romPath, const char* statePath);
int runCheckOwStream(const char* romPath, const char* statePath);
int runCheckOwEntry(const char* romPath, const char* statePath);
int runCheckOwReturn(const char* romPath, const char* statePath);
int runOwForce(const char* romPath, const char* statePath, int world, const char* outPath);
int runOwSprite(const char* romPath, const char* statePath, const char* outPath);
int runOwBoat(const char* romPath, const char* statePath, const char* outPath);
int runOwBirdTrack(const char* romPath, const char* statePath);
int runOwSpawnWatch(const char* romPath, const char* statePath);
int runPpuRegs(const char* romPath, const char* statePath, const char* btnScript);
int runCheckOwObj(const char* romPath, const char* statePath);
int runOwBalloons(const char* romPath, const char* statePath, const char* outPath);
int runOwBirds(const char* romPath, const char* statePath, const char* outPath);
int runCheckFieldCam(const char* romPath, const char* statePath);
int runOwStreamWatch(const char* romPath, const char* statePath);
int runOwProbe(const char* romPath, const char* statePath, const char* prefix);
