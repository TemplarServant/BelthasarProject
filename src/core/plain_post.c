// plain_post.c (plain_post.h).
#include "plain_post.h"
#include <stddef.h>

void (*g_ctPlainPost)(uint8_t* wram) = NULL;
void CtPlainPost(uint8_t* wram) { if (g_ctPlainPost) g_ctPlainPost(wram); }
