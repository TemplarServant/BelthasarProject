// stage_init.h - what every sequence stage starts with, in WRAM (seq_stagelib.c).
#ifndef CT_STAGE_INIT_H
#define CT_STAGE_INIT_H
#include <stdint.h>

void seqCommonInitWram(uint8_t* w, uint8_t seq);   // $7E:3063: the clears and the first values
void seqNmiCount(uint8_t* w);                      // C3/090F: a frame more, in the stage's NMI

#endif
