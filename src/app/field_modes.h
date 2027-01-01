// Belthasar's headless test modes (--menucost ... --itemtest): field-side logic run without a window and printed for the checks. Moved out of field.c (docs/ROADMAP.md D8), unchanged. ct only.
#pragma once
#include <stdint.h>
#include "wipe.h"

int fieldModeMenuCost(int argc, char** argv, int i);
int fieldModeSramCheck(int argc, char** argv, int i);
int fieldModeLoadCheck(int argc, char** argv, int i);
int fieldModeSaveRepair(int argc, char** argv, int i);
int fieldModeTitleFigs(int argc, char** argv, int i);
int fieldModeSeqStage(int argc, char** argv, int i);
int fieldModeSeqSpriteLimits(void);
int fieldModeOwOp05(int argc, char** argv, int i);
int fieldModeWipeCall(int argc, char** argv, int i);
int fieldModeOwWinCall(int argc, char** argv, int i);
int fieldModeOwWinMask(int argc, char** argv, int i);
int fieldModeWipeMask(int argc, char** argv, int i);
int fieldModeSeqTimeline(int argc, char** argv, int i);
int fieldModeWinGradTest(int argc, char** argv, int i);
int fieldModeTechTest(int argc, char** argv, int i);
int fieldModeArt(int argc, char** argv);
int fieldModeEquipTest(int argc, char** argv, int i);
int fieldModeItemTest(int argc, char** argv, int i);

