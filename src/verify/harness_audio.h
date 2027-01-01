// The sound harness (harness_audio.c): --audiotest, --songdirs, --songload, the mixer and driver fuzzers, --sndassets
// and --sndtiming. Moved out of main.c (docs/ROADMAP.md D8). ct only.
#pragma once

int runAudioTest(const char* romPath, int frames);
int runSongDirs(const char* romPath, const char* statePath);
int runSongLoad(const char* romPath, const char* songSpec, const char* statePath);
#ifndef CT_ORACLE_ONLY
int runMixReplay(int argc, char** argv);
int runMixFuzz(int argc, char** argv);
int runSndDrvFuzz(int argc, char** argv);
int runKeepMusic(int argc, char** argv);
int runSndDrvSongs(int argc, char** argv);
int runSndAssets(int argc, char** argv, int i);
int runSndTiming(int argc, char** argv, int i);
#endif
