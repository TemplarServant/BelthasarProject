// The port-run harness (harness_portrun.c): --checkstage1, --checkprio, --checkstep, --porttick, --portrun, --hookpc
// and --verifyframe. Moved out of main.c (docs/ROADMAP.md D8).
#pragma once

int runCheckStage1(const char* romPath);
int runCheckPrio(const char* romPath);
int runCheckStep(const char* romPath);
int runPortTick(const char* romPath);
int runPortRun(const char* romPath);
int runHookPc(const char* romPath, const char* statePath, int hookPc, int watchAddr,
              const char* inputScript, int frames);
int runVerifyFrame(const char* romPath);
