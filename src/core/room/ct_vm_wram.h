// ct_vm_wram.h -- the WRAM image's life: cold init, the location load's clears, CT_WATCH, the CtWram API and the opened-door list (D8, out of ct_vm.c).
#ifndef CT_VM_WRAM_H
#define CT_VM_WRAM_H
#include <stdint.h>
#include "ct_vm.h"
#include "field_vm.h"
#include "ct_vm_priv.h"

void memBoot(Mem* m);
void memLocationLoad(Mem* m);
void memInit(Mem* m, const uint8_t* gmem);
int vmTileByte(double p);

#endif
