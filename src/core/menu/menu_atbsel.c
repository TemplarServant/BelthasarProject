// menu_atbsel.c -- the battle mode's question of a new game (Active or Wait): its text and cursor.
#include <string.h>
#include "rom_tables.h"
#include "romview.h"
#include "vwf.h"           // CtVwfBegin / CtVwfRun: C2/57DF / C2/5823, the exchange prompt's proportional text
#include "tables/menu_chrome.h"  // BG2 chrome: marble desktop + dark-blue window panels + ribbon box
#include "menu_priv.h"   // the helpers menu.c shares with the menu_*.c files
#include "menu_ram.h"
#include "battle_ram.h"

// (the Equip/Status screen (menu screen 1), the gear list and the gear panel's slides: menu_equip.c)

// ---- Screen $0D's battle-mode selector (C2/E1E3 -> C2/E576; disasm/notes/battle_atbmode.md) ----
// The picture is the ROM's: C2/E576 copies the title's characters $FF:F008 (0x480 bytes, 4bpp tiles 0x180-0x1A3) and
// twelve 2bpp tiles $FF:F488 (16 bytes each into the low planes of tiles 0x1A4-0x1AF) and runs $FF:C429 through C2/ED31:
// op 06 lays string $24 of $FF:C457 in BG1 at (10, 3), op 04 the window (2, 16) 28 x 10 in BG2, op 0E the HDMA lists
// ($FF:BA1B BG1's VOFS -> $9100, $FF:B7FA the node graph -> $9380, $FF:BC5E the window list -> $9D99 = mWinGrad's list 9).
// The palettes: BG1's 0 = $FF:9C68, its 4 (the title) = $FF:CE9A (C2/E5A6 -> $9500), BG3's 4 = $FF:9C78. The
// description is C2/E5D3's: string $54 + 1 of $FF:CF3B through the VWF (C2/57DF, C2/5823) into the strip $7E:5E00, typed
// by C2/FA49's task two characters a frame ($0DC9), and laid in BG3's map $5248 by C2/FAE9.
static uint8_t asW[0x20000];          // the typewriter's WRAM: the VWF's page $0200-$02A1, $0DC1-$0DD7, the strip, the map
static uint8_t asV3[0x1000];          // BG3's characters at VRAM $7800-$7FFF (words) as C2/FAE9's uploads leave them
static int asTask;                    // slot 2's task: 1 while it types
static int asW16(int a) { return asW[a] | (asW[a + 1] << 8); }
static void asS16(int a, int v) { asW[a] = (uint8_t)v; asW[a + 1] = (uint8_t)(v >> 8); }
void CtMenuAtbSelOpen(void) {                                     // C2/9819's fill: $7E:2E00-$6DFF zero
  memset(asW, 0, sizeof asW); memset(asV3, 0, sizeof asV3); asTask = 0;
}
// C2/FAE9: a new strip page ($0217 against $0DC3) sends the strip ($0DD6, 0x400 bytes) to VRAM $0DD4 and lays the cells
// from the old pen's column ($0DD2) to the new pen's ($0234, rounded up), top tile T and bottom T | 10.
static void asUpload(void) {
  if (asW[MR_VWF_GLYPH_COUNT] == asW[MR_TYPEWRITER_STRIP_GEN_SEEN]) return;   // 2FAEC-2FAF4 -> C2/FB72 (the map's DMA only)
  asW[MR_TYPEWRITER_STRIP_GEN_SEEN] = asW[MR_VWF_GLYPH_COUNT];
  int dst = asW16(MR_TYPEWRITER_STRIP_VRAM), src = asW16(MR_TYPEWRITER_STRIP_SRC);
  for (int i = 0; i < 0x400; i++) {
    long va = 2L * dst + i - 2L * 0x7800;
    if (va >= 0 && va < (long)sizeof asV3) asV3[va] = asW[(src + i) & 0xFFFF];
  }
  int c = asW[MR_VWF_PEN_X];   // 2FB1C-2FB26: LSR / ADC #00, three times
  for (int k = 0; k < 3; k++) c = (c >> 1) + (c & 1);
  int b = (asW16(MR_TYPEWRITER_PEN_LAID) & 0xF8) >> 2;   // 2FB30-2FB37
  int x = (b + asW16(MR_TYPEWRITER_CELL_OFFSET) + asW16(MR_TYPEWRITER_MAP_CELL)) & 0xFFFF;
  int col = b >> 1;
  int y = (c - col) & 0xFFFF;
  int a = (col - 1 + asW16(MR_TYPEWRITER_CELL_TILE) + 0x10) & 0xFFFF;   // 2FB4D-2FB55
  for (int guard = 0; guard < 64; guard++) {                      // 2FB58-2FB68 (DEY / BNE)
    a &= 0xFFEF; asS16(x, a); a |= 0x10; asS16(x + 0x40, a); a = (a + 1) & 0xFFFF; x += 2;
    y = (y - 1) & 0xFFFF;
    if (!y) break;
  }
  asW[MR_TYPEWRITER_PEN_LAID] = asW[MR_VWF_PEN_X];   // 2FB6C-2FB6F
}
// C2/E5D3 on a new row, then C2/FA49: the map rows cleared, the strip and the cells' base, the task, C2/57DF.
void CtMenuAtbSelRestage(const uint8_t* rom, long romLen, int row) {
  if (!rom) return;
  asW[MR_DESC_DRAWN_ID] = (uint8_t)(row + 1); asW[BR_MSG_ID] = (uint8_t)(row + 1);   // 2E5DE-2E5E1
  asS16(MR_TYPEWRITER_MAP_CELL, 0x5248); asS16(MR_TYPEWRITER_MAP_VRAM, 0x6A20);   // 2E5E4-2E5ED
  asS16(BR_MSG_TABLE_PTR, 0xCF3B); asW[BR_MSG_TABLE_PTR + 2] = 0xFF;   // 2E5F0-2E5F8
  asW[MR_TYPEWRITER_CHARS_PER_FRAME] = 2; asS16(MR_TYPEWRITER_MAP_BYTES, 0x0200);   // 2E5FA-2E603
  asW[MR_VWF_MODE] = 0; asW[BR_MSG_DEST_PTR + 2] = 0x7E; asW[MR_TYPEWRITER_STRIP_GEN_SEEN] = 0; asS16(MR_TYPEWRITER_CELL_OFFSET, 0);   // 2FA4C-2FA59
  memset(asW + (asW16(MR_TYPEWRITER_MAP_CELL) & 0xFFC0), 0, (size_t)asW16(MR_TYPEWRITER_MAP_BYTES));   // 2FA5C-2FA6F: STZ + MVN
  asS16(BR_MSG_DEST_PTR, MR_VWF_STRIP_BUF); asS16(MR_TYPEWRITER_CELL_TILE, 0x3101); asS16(MR_TYPEWRITER_PEN_LAID, 8);   // 2FA72-2FA81
  asS16(MR_TYPEWRITER_STRIP_VRAM, 0x7800); asS16(MR_TYPEWRITER_STRIP_SRC, MR_VWF_STRIP_BUF);   // 2FA84-2FA8D
  CtVwfBegin(asW, rom, romLen);                                   // 2FA99 JSL C2/0003
  asTask = 1;                                                     // 2FA90-2FA96: slot 2
}
// One frame of the task (C2/FAA8): C2/5823 with the quota $0DC9, C2/FAE9; the end kills it, a newline (05) moves the map
// two rows down, the cells to the next group of 64 and the strip's VRAM 0x200 words on.
int CtMenuAtbSelTick(const uint8_t* rom, long romLen) {
  if (!asTask || !rom) return 0;
  asW[BR_MSG_CHAR_QUOTA] = asW[MR_TYPEWRITER_CHARS_PER_FRAME];
  CtVwfRun(asW, rom, romLen);                                     // 2FAB2 JSL C2/0009
  asUpload();                                                     // 2FAB6 JSR C2/FAE9
  int r = asW[BR_MSG_ENGINE_ANSWER];
  if (r == 0) { asTask = 0; return 0; }                           // 2FABC BEQ -> RTS (C2/8216)
  if (r == 5) {                                                   // 2FAC2-2FAE3
    asW[MR_TYPEWRITER_CELL_OFFSET] = (uint8_t)((asW[MR_TYPEWRITER_CELL_OFFSET] & 0xE0) + 0x80);
    asW[MR_TYPEWRITER_CELL_TILE] = (uint8_t)((asW[MR_TYPEWRITER_CELL_TILE] & 0xC0) + 0x41);
    asW[MR_TYPEWRITER_STRIP_GEN_SEEN] = 0; asW[MR_TYPEWRITER_STRIP_VRAM_HI] = (uint8_t)(asW[MR_TYPEWRITER_STRIP_VRAM_HI] + 2); asW[MR_TYPEWRITER_PEN_LAID] = 8;
  }
  return 1;
}
void CtMenuAtbSelKill(void) { asTask = 0; }                       // C2/E25F `LDA #74 / JSR C2/8255`: slot 2
int CtMenuAtbSelTyping(void) { return asTask; }
// The selector this frame, the cursor on `row`: its hand at the row's node of $FF:B7FA's graph ($9380: x, y per
// six-byte record) and the description as the typewriter has left it in BG3 (its map rows $5240-$543F, its characters as
// C2/FAE9 sent them).
void CtMenuAtbSelFill(const CtMenuHost* h, int row, CtFrameAtbSel* f) {
  f->windows = h->windows;
  f->windowColour = h->mem ? h->mem[MR_CFG_WORK + 6] : 0;
  long nd = ROM_ATBSEL_NAV + 6L * (row & 1);
  f->hand.on = 1;
  f->hand.x = CtRomByte(h->rom, h->romLen, nd); f->hand.y = CtRomByte(h->rom, h->romLen, nd + 1);
  for (int r = 0; r < CT_ATBSEL_ROWS; r++)
    for (int col = 0; col < 32; col++) f->cell[r][col] = (uint16_t)asW16(MR_BG3_MAP_BUF + (CT_ATBSEL_ROW0 + r) * 64 + col * 2);
  memcpy(f->chars, asV3, sizeof f->chars);
  f->textId = asW[BR_MSG_ID]; f->line = asW[MR_TYPEWRITER_CELL_OFFSET] >= 0x80;   // (C2/FAC2's group of 64 bytes a row)
  f->typed = asW[MR_TYPEWRITER_STRIP_GEN_SEEN];                    // what C2/FAE9 has laid of the line, 0 after a newline
  f->words[0][0] = f->words[1][0] = 0;
}
