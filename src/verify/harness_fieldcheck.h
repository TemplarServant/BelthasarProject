// The field's player, collision and mover checks (--checkjoy ... --checksort): the port's routines against the oracle's, frame by frame. Moved out of main.c (docs/ROADMAP.md D8), unchanged. ct only.
#pragma once
#include <stdint.h>

int runCheckJoy(const char* romPath);
int runFindPlayer(const char* romPath);
int runWatchWrite(const char* romPath);
int runCheckCollide(const char* romPath);
int runCheckClamp(const char* romPath);
int runCheckActor(const char* romPath);
int runCheckCommit(const char* romPath);
int runCheckSolidAt(const char* romPath);
int runWatchNpcPos(const char* romPath);
int runTraceNpc(const char* romPath);
int runWatchCollide(const char* romPath);
int runCheckCtrl(const char* romPath);
int runTraceMove(const char* romPath);
int runPlayerFrame(const char* romPath);
int runStairTest(const char* romPath, const char* wramPath);
int runPlayerMove(const char* romPath);
int runCheckDir(const char* romPath);
int runCheckVel(const char* romPath);
int runCheckMove(const char* romPath);
int runCheckDecode(const char* romPath);
int runMoveTest(const char* romPath);
int runCheckXform(const char* romPath);
int runCheckSort(const char* romPath);
