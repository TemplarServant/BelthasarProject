// seq_entry13pic.h -- entry 13's picture: the setup's loads and layers (its hooks are the overlay's shared ones). See
// seq_entry13pic.c.
#ifndef CT_SEQ_ENTRY13PIC_H
#define CT_SEQ_ENTRY13PIC_H
#include <stdint.h>
#include "seq_pic.h"
#include "seq_race.h"

void CtEntry13PicSetupA(CtSeqStagePic* sp, uint8_t* w, const CtRaceIo* io);   // $7E:8EC5-8F7D, before the script
void CtEntry13PicSetupB(CtSeqStagePic* sp);                                   // $7E:8FA2-8FD2, after it

#endif
