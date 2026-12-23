// ct_vm_mover.h -- the live VM's side of the move ops (the body is move.c's CtVmMoverFamily), the facing byte and the call ops' scratch.
#ifndef CT_VM_MOVER_H
#define CT_VM_MOVER_H
#include <stdint.h>
#include "ct_vm.h"
#include "field_vm.h"
#include "ct_vm_priv.h"

void vmTicketSet(Mem* m, int obj, int ticket);
void vmSetFacing(Mem* m, CtVmActor* a, int obj, int fac);
void vmFaceToOp(Mem* m, CtVmActor* a, const uint8_t* B, int hdr, int addr, int obj);
int CtVmMoveTrace(CtScene* sc, int obj, int op, int addr, const char* where);
int moveOp(CtScene* sc, CtSS* s, int obj, int addr, uint8_t op);
void reqScratch(CtScene* sc, int op, int tgt, int pr);

#endif
