// The field engine's micro-execution sweeps (--sweepactor ... --sweepowmusic): the port's routine against the ROM's,// run on the oracle's CPU over a grid of inputs. Moved out of main.c (docs/ROADMAP.md D8), unchanged.
#pragma once

int runSweepActor(const char* romPath);
int runSweepCb3a(const char* romPath);
int runSweepC98a(const char* romPath);
int runSweepCad9(const char* romPath);
int runSweepLoader(const char* romPath);
int runSweepAnim(const char* romPath);
int runSweepIris(const char* romPath);
int runSweepPoly(const char* romPath);
int runSweepOp02(const char* romPath);
enum { CT_SWEEP_WINDOW = 1, CT_SWEEP_STEP, CT_SWEEP_QUEUE };   // who takes part in a frame, an object's step, who runs and when
int runSweepRoom(const char* romPath, int which);
int runSweepSolid(const char* romPath);
int runSweepTouch(const char* romPath);
int runSweepDoorList(const char* romPath);
int runSweepAct(const char* romPath);
int runSweepOps(const char* romPath);
int runSweepBits(const char* romPath, const char* datPath);
int runSweepScripts(const char* romPath, const char* datPath, const char* dir);
int runSweepAcfd(const char* romPath);
int runSweepAba2(const char* romPath);
int runSweepVram(const char* romPath);
int runSweepInit(const char* romPath);
int runSweepOwMusic(const char* romPath);
