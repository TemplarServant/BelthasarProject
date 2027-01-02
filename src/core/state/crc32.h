// crc32.h - the sum of zip and PNG files, which the saved rooms carry too (state_file.h).
#ifndef CT_CRC32_H
#define CT_CRC32_H
#include <stdint.h>
#include <stddef.h>

uint32_t ctCrc32(uint32_t c, const uint8_t* p, size_t n);   // going on from `c` (0 at the start)
#endif
