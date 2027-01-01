// wavfile.h - a WAV as the exports write it: 16 bits, stereo, at the sound processor's rate (wavfile.c).
#ifndef CT_WAVFILE_H
#define CT_WAVFILE_H
#include <stdint.h>
// `lr` is the caller's to change: with a loop (`from` to the file's end, -1 none) the last 50 ms run into what comes before `from`.
// 1, or 0: it cannot be written (and nothing is left of it). A file that is there is not written over.
int ctWavWrite(const char* path, int16_t* lr, long n, long from);
#endif
