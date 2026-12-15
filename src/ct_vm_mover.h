// ct_vm_mover.h -- the movers (C0/4E73-5215, the C0/ABA2 angle, the C0/ACFD step), the object-solid test C0/5B95 and the move ops (D8, out of ct_vm.c).
#ifndef CT_VM_MOVER_H
#define CT_VM_MOVER_H
#include <stdint.h>
#include "ct_vm.h"
#include "field_vm.h"
#include "ct_vm_priv.h"

const uint8_t* mvTables(void);
int mvAngle(int dx, int dy);
int mvComp(const uint8_t* T, int M, int idx);
void vmTicketPublish(CtScene* sc, int obj);
int mvRandAngle(Mem* m);
int npcSolidTile(const CtScene* sc, int obj, int heading);
void vmSetFacing(Mem* m, CtVmActor* a, int obj, int fac);
void vmFaceToOp(Mem* m, CtVmActor* a, const uint8_t* B, int hdr, int addr, int obj);
int CtVmMoveTrace(CtScene* sc, int obj, int op, int addr, const char* where);
int moveOp(CtScene* sc, int obj, int addr, uint8_t op);
void reqScratch(CtScene* sc, int op, int tgt, int pr);

#endif
