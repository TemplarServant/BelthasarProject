// door_chest.c - the room's doors and chests (door_chest.h).
#include "door_chest.h"
#include <stdio.h>
#include <stdlib.h>
#include "plain_post.h"
#include "field_vm.h"
#include "battle_ram.h"

// ---- The field's own SFX poster: C0/1B90, and its one-instruction sibling C0/1BA7 ----
// $1E01 = the id ($FC, or $FB at 1BA7), $1E02 = the lead's screen X low byte ($0A00,Y with Y = $97) as the pan, $1E00 =
// $19 last, then `JSL $C7:0004`. Unthrottled: it never touches $0D76, so it does not go through fieldMenuSfx. The ids
// are the ones cold init seeds at C0/0C50-0C5A: $01FC = 0x53 (door), $01FB = 0x65 (chest).
// disasm/notes/field_door_chest_sfx.md.
int g_fieldSfxPosts = 0;
void fieldSfxPost(uint8_t* m, uint32_t idAddr, const char* what) {
  if (!m) return;
  m[BR_SOUND_CMD + 1] = m[idAddr];                              // 1B90/1BA7 -> 1B92
  m[BR_SOUND_CMD + 2] = m[FV_OBJ_SCREEN_X + m[FV_PARTY_LEAD]];                  // 1B95 LDY $97 / 1B97 LDA $0A00,Y / 1B9A
  m[BR_SOUND_CMD] = 0x19;                                   // 1B9D / 1B9F
  CtPlainPost(m);                                 // 1BA2
  g_fieldSfxPosts++;
  if (getenv("CT_FIELDSFX"))
    printf("fieldsfx: %s -> cmd=19 id=%02X pan=%02X posted (C0/1B90, unthrottled)\n",
           what, m[BR_SOUND_CMD + 1], m[BR_SOUND_CMD + 2]);
}
