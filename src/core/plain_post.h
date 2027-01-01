// plain_post.h - a `JSL $C7:0004` the game makes for a sound the mailbox ($1E00) holds: the command is served where it is made, and
// nothing else. (The script machine's and the world map's own ports also price its time; these do not.) The program that has a
// sound machine sets it once, before anything runs; without one the mailbox stays as it is, like a driver that is not up.
#ifndef CT_PLAIN_POST_H
#define CT_PLAIN_POST_H
#include <stdint.h>

extern void (*g_ctPlainPost)(uint8_t* wram);
void CtPlainPost(uint8_t* wram);

#endif
