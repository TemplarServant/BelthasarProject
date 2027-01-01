// The overworld's and the battle engine's micro-execution sweeps (--sweepowregion ... --sweepclamp): the port's
// routine against the ROM's, run on the oracle's CPU over a grid of inputs. Moved out of main.c (docs/ROADMAP.md
// D8), unchanged.
#pragma once

int runSweepOwRegion(const char* romPath);
int runSweepSnap(const char* romPath);
int runSweepList(const char* romPath);
int runSweepScreen(const char* romPath);
int runSweepSlot(const char* romPath);
int runSweepDrain(const char* romPath);
int runSweepFxLine(const char* romPath);
int runSweepFxShape(const char* romPath);
int runSweepFxQuad(const char* romPath);
int runSweepFxOps(const char* romPath);
int runSweepFx80(const char* romPath);
int runSweepFxMisc(const char* romPath);
int runSweepFx3d(const char* romPath);
int runSweepBgAnim(const char* romPath);
int runSweepShake(const char* romPath);
int runSweepArenaScroll(const char* romPath, const char* statePath, int f0, int f1);
int runSweepFxScatter(const char* romPath);
int runSweepFxCompose(const char* romPath, const char* statePath, int f0, int f1);
int runSweepAiTarget(const char* romPath);
int runSweepAiEval(const char* romPath);
int runSweepBand25A3(const char* romPath);
int runSweepTechPass(const char* romPath);
int runSweepMoveClass(const char* romPath);
int runSweepHitRoll(const char* romPath);
int runSweepStatFetch(const char* romPath);
int runSweepRevalidate(const char* romPath);
int runSweepRng(const char* romPath);
int runSweepRedirect(const char* romPath);
int runSweepMulDiv(const char* romPath);
int runSweepFxTri(const char* romPath);
int runSweepDeadFlag(const char* romPath);
int runSweepDeadFlagPc(const char* romPath);
int runSweepDraw(const char* romPath);
int runSweepStage2(const char* romPath);
int runSweepCollide(const char* romPath);
int runSweepClamp(const char* romPath);
int runBattleOamRom(const char* romPath, const char* statePath, const char* script, int frames);
