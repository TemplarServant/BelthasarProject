// field_op_len.h - how long an instruction of a room's script is (ct_vm.c): for whoever walks a script without running it.
#ifndef CT_FIELD_OP_LEN_H
#define CT_FIELD_OP_LEN_H
#include <stdint.h>
int opLen(const uint8_t* b, int o);         // the bytes of the instruction at b[o], its code included
#endif
