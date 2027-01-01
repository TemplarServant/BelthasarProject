// The oracle server and HDMA probe (harness_serve.c): --serve / --peek and --hdma. Moved out of main.c
// (docs/ROADMAP.md D8). ct and ct_oracle.
#pragma once
#include <stdint.h>

int runServe(const char* romPath, const char* statePath);
int runHdmaProbe(const char* romPath, const char* statePath, const char* btnScript);
int runPeek(const char* romPath, const char* statePath, int frames, uint16_t btn,
                   int frames2, uint16_t btn2, const char* script, const char* outPath);
