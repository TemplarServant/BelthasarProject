// menu_sprites.c -- the party's figures on the menus: which pose each one is asked for, loading and showing.
#include <string.h>
#include <stdio.h>
#include <stdlib.h>   // atoi (config number-strip values)
#include "tables/menu_chrome.h"  // BG2 chrome: marble desktop + dark-blue window panels + ribbon box
#include "menu_priv.h"   // the helpers menu.c shares with the menu_*.c files
#include "menu_ram.h"
#include "battle_ram.h"

// ---- The menu sprite animator (disasm/notes/menu2_party_sprites.md, "The menu sprite animator") ----
// C2/F657's task walks the nine blocks at $1800 + 0x40*n once a frame and C2/F69B advances one, over the character's
// ordinary animation set (CT_ASSET_SPRITEANIM). The state is kept in g_mspr: $7E:1800 is the field's per-object array
// in this engine. Not modelled: the VRAM DMA at 2F707 (the host composes the frame).
typedef struct { uint8_t want, cur, count, frame, pose, shown, loop; int chr; } CtMenuSprBlk;   // shown = on screen
// Blocks 0-6 are the characters' own ($1800 + 0x40 * charId, C2/F626); block 7 ($19C0) is a copy whose character is
// set at run time, the Tech screen's caster (C2/BA09). `loop` = block +0x21, the restart point of a request with
// bit 7 (C2/B4E6's $19D1 = 90; 2F6E0 `LDA $11 / BPL / LDA $21 / STA $16`).
static CtMenuSprBlk g_mspr[8];

// CT_ASSET_SPRITEANIM: [nAnims u8] then per anim [n u8] + n x {U,D,L,R asm u8, delay u8}. Returns the frame array for
// `ai` (and its count), or NULL. The same walk as the host's animFrames.
const uint8_t* msprFrames(const CtMenuHost* h, int c, int ai, int* n) {
  *n = 0;
  if (!h || c < 0 || c > 6) return NULL;
  const uint8_t* an = h->spriteAnim[c];
  unsigned al = h->spriteAnimLen[c];
  if (!an || al < 2) return NULL;
  if (ai < 0 || ai >= an[0]) return NULL;
  const uint8_t* p = an + 1;
  const uint8_t* end = an + al;
  for (int k = 0; k < ai; k++) { if (p >= end) return NULL; p += 1 + (size_t)p[0] * 5; }
  if (p >= end || p + 1 + (size_t)p[0] * 5 > end) return NULL;
  *n = p[0];
  return p + 1;
}
#define MSPR_DELAY 4

int CtMenuSprPose(const CtMenuHost* h, int charId) {
  if (charId < 0 || charId > 6) return 0;
  (void)h;
  { const char* f = getenv("CT_FORMPOSE");   /* debug: pin an animating block to one frame */
    if (f && g_mspr[charId].cur) return atoi(f); }
  return g_mspr[charId].pose;
}
int CtMenuSprShown(int charId) {
  if (charId < 0 || charId > 6) return 0;
  { const char* f = getenv("CT_FORMPOSE");   /* debug: pin an animating block to one frame */
    if (f && g_mspr[charId].cur) return atoi(f); }
  return g_mspr[charId].shown;
}
void CtMenuSprReset(const CtMenuHost* h) {
  for (int c = 0; c < 7; c++) {
    int n = 0; const uint8_t* fr = msprFrames(h, c, 0, &n);      // anim 0 = the standing pose
    g_mspr[c].want = g_mspr[c].cur = 0;
    g_mspr[c].count = 0; g_mspr[c].frame = 0;
    g_mspr[c].pose = (fr && n > 0) ? fr[MSPR_D] : 0;
    g_mspr[c].shown = g_mspr[c].pose;
    g_mspr[c].loop = 0; g_mspr[c].chr = c;
  }
  memset(&g_mspr[7], 0, sizeof g_mspr[7]); g_mspr[7].chr = -1;   // block 7: no character until C2/BA09
}
// C2/BA09 -> C2/F422: block 7 takes `charId` (only when it differs: `CMP $00 / BEQ`), at its standing pose.
void CtMenuSprBlock7(const CtMenuHost* h, int charId) {
  if (charId < 0 || charId > 6 || g_mspr[7].chr == charId) return;
  int n = 0; const uint8_t* fr = msprFrames(h, charId, 0, &n);
  g_mspr[7].chr = charId; g_mspr[7].want = g_mspr[7].cur = 0; g_mspr[7].count = 0; g_mspr[7].frame = 0;
  g_mspr[7].pose = (fr && n > 0) ? fr[MSPR_D] : 0; g_mspr[7].shown = g_mspr[7].pose;
}
// Block 7's request (+0x11, $19D1) and loop frame (+0x21, $19E1); `loop` < 0 leaves +0x21 as it is.
void CtMenuSprRequest7(int animId, int loop) {
  g_mspr[7].want = (uint8_t)animId;
  if (loop >= 0) g_mspr[7].loop = (uint8_t)loop;
}
int CtMenuSprChar7(void) { return g_mspr[7].chr; }
int CtMenuSprShown7(void) { return g_mspr[7].shown; }
// C2/C997: `LDA $2980,X / BMI ->rts / ... TAX / TYA / STA $1811,X` -- the roster byte for cell x names the character
// whose block gets the request; bit 7 (an empty cell) writes nothing.
static void msprRequestCell(const CtMenuHost* h, int cell, int animId) {
  if (!h || !h->mem || cell < 0) return;
  int e = h->mem[BR_PARTY_CHAR_ID + cell];
  if (e & 0x80) return;                                          // 2C99B BMI
  if (e < 8) g_mspr[e].want = (uint8_t)animId;                   // (`$1811 + e * 0x40`: past block 7 it is no block's)
}
// C2/C973: everyone still (anim 0), the cursor's member ($0F0D) walking (1), the picked member ($0F00, FF = none) on
// anim 0x0B. Indexed by the cell, not the panel row (C2/C997 reads $2980 with the cell): on a party with a leading hole
// the two differ (not checked against the oracle). menu2_form_screen.md.
void CtMenuSprFormAnims(const CtMenuHost* h, int cursorCell, int pickedCell) {
  for (int x = 8; x >= 0; x--) msprRequestCell(h, x, 0);
  msprRequestCell(h, cursorCell, 1);
  if (pickedCell >= 0) msprRequestCell(h, pickedCell, 0x0B);
}
// The shop's writer: C2/DD7C `JSR C2/F626` (Y = charId * 0x40) then `STA $1811,Y`, by character, not by cell.
void CtMenuSprRequest(int charId, int animId) {
  if (charId < 0 || charId > 6) return;
  g_mspr[charId].want = (uint8_t)animId;
}
void CtMenuSprTick(const CtMenuHost* h) {
  if (getenv("CT_SPRDBG")) {   /* debug: the block state this frame, per character */
    for (int c = 0; c < 7; c++) if (g_mspr[c].want || g_mspr[c].cur)
      printf("[mspr] c%d want=%02X cur=%02X frame=%d count=%d pose=%02X\n",
              c, g_mspr[c].want, g_mspr[c].cur, g_mspr[c].frame, (int8_t)g_mspr[c].count, g_mspr[c].pose);
  }
  // The upload budget (2F65D STZ $0D73 / 2F678 CMP $0D75 / BCS): a block advances only while $0D73 < $0D75, and a new
  // pose's upload (C2/F75C) adds the block's $1802 byte, 01 for every PC block. So $0D75 new poses a frame, in block
  // order; a blocked block keeps its decremented count and retries. menu2_party_sprites.md.
  int spent = 0, budget = (h && h->mem) ? h->mem[MR_SPRITE_ADVANCE_BUDGET] : 1;
  for (int c = 0; c < 8; c++) {
    CtMenuSprBlk* b = &g_mspr[c];
    if (b->chr < 0) continue;                                    // block 7 with no character
    int adv = 0;
    if (b->want != b->cur) adv = 1;                              // 2F66E BNE
    else if (b->want != 0) {                                     // 2F670 CMP #00 / BEQ
      b->count--;                                                // 2F674 DEC $13
      if ((int8_t)b->count < 0) adv = 1;                         // 2F676 BPL
    }
    if (!adv) continue;
    if (spent >= budget) continue;                               // 2F67B CMP $0D75 / BCS ->2F683
    b->frame++;                                                  // 2F69B INC $16
    int changed = (b->want != b->cur);                           // 2F69D CMP $12
    b->cur = b->want;                                            // 2F6A1 STA $12
    if (changed) b->frame = 0;                                   // 2F6A5 STZ $16
    int n = 0; const uint8_t* fr = msprFrames(h, b->chr, b->cur & 0x7F, &n);
    if (!fr || n <= 0) continue;
    int dead = 0, guard = 0;
    for (;;) {                                                   // 2F6F7 LDY $16 / LDA [$1E],Y
      // The ROM's table ends in a 0 duration; ours is length-counted, so "past the end" is that 0.
      if (b->frame < n && fr[(size_t)b->frame * 5 + MSPR_DELAY]) break;
      if ((b->cur & 0x80) && ++guard < 4) { b->frame = b->loop; continue; }   // 2F6E0 BPL / LDA $21 / STA $16
      if (b->frame != 0) { b->frame = 0; continue; }              // 2F6EE STZ $16 (restart)
      b->frame--; dead = 1; break;                                // 2F6F2 DEC $16 / RTS (empty anim)
    }
    if (dead) continue;                                           //   -- and no extra DEC $13
    b->count = fr[(size_t)b->frame * 5 + MSPR_DELAY];             // 2F6FD STA $13
    if (fr[(size_t)b->frame * 5 + MSPR_D] != b->pose) spent++;    // 2F701 CMP $03 / BEQ: a new pose is uploaded
    b->pose  = fr[(size_t)b->frame * 5 + MSPR_D];                 // 2F705 STA $03
    b->count--;                                                   // 2F752 DEC $13
  }
  // The picture shows this tick's pose: the new pose's OAM (C2/F871) and its tiles (C2/F75C's queue) both go out in
  // this frame's NMI.
  for (int c = 0; c < 8; c++) g_mspr[c].shown = g_mspr[c].pose;
}
