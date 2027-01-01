// The asset harness (harness_assets.c): the packed field's demo and summaries, the dat / lz / sheet checks and the
// asset-pack writers. Moved out of main.c (docs/ROADMAP.md D8). ct only.
#pragma once

int runDatField(const char* datPath, int scene);
int runField(const char* datPath, int scene, const char* outPath);
int runScene(const char* romPath, int index, int aframe, int full, const char* outPath,
                    const char* datPath);
int runSceneFromDat(const char* datPath, int index, int aframe, int full, const char* outPath);
int runDatVerify(const char* romPath, const char* datPath);
int runTextDump(const char* datPath);
int runLzTest(const char* romPath, long offset);
int runSheetCheck(const char* romPath);
#ifndef CT_ORACLE_ONLY
int runLzPack(int argc, char** argv, int i);
int runAnimOpLen(int argc, char** argv, int i);
int runLzAssets(int argc, char** argv, int i);
int runTabAssets(int argc, char** argv, int i);
#endif
