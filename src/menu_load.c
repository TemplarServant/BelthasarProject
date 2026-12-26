// menu_load.c -- the load screen: menu mode 0, screen $0E, out of menu.c (D8).
#include <string.h>
#include "romview.h"
#include "rom_verify.h"    // CtRomImage
#include <stdio.h>
#include <stdlib.h>   // atoi (config number-strip values)
#include "menu.h"
#include "lz.h"            // ct_lz_decompress_bounded: the exchange's BG3 characters (FF/F677's C3/0002)
#include "scene.h"         // CT_SPR_OX / CT_SPR_OY: the sprite composer's canvas origin (the exchange's figure)
#include "vwf.h"           // CtVwfBegin / CtVwfRun: C2/57DF / C2/5823, the exchange prompt's proportional text
#include "tables/menu_icons.h"   // captured OBJ ribbon icons (6 base + 6 selected-highlight, 16x16 RGBA)
#include "tables/menu_chrome.h"  // BG2 chrome: marble desktop + dark-blue window panels + ribbon box
#include "tables/menu_shop.h"    // the SHOP screen ($0C): its BG2 chrome, narrow digits and text palettes (captured)
#include "tables/menu_loader.h"  // the LOAD screen (mode 0 / screen 0x0E): its BG2 plane + the two ROM
#include "tables/menu_wingrad.h"  // the ROM's window-gradient lists ($FF:BBF2), run through C2/86DD below
#include "tables/menu_desc.h"   // the ROM's stored item/equip description strings (CC/2EB1, C2/F2F3)
#include "tables/menu_arrow.h"   // the ribbon selection cursor arrow (OBJ tile 0x22, 16x16, pal7)
#include "tables/menu_saveform.h" // Save-screen (opt5) BG palette: the slot buttons' grey-marble CGRAM
#include "tables/menu_opt0.h"     // opt0 Equip/Status detail: element plaques + 48x48 portrait + equip icons
#include "tables/menu_configgrid.h" // Config screen icon grid: 10 setting icons + checkboxes + speed faces (RGBA)
#include "tables/menu_itemoverlay.h" // the Item target overlay's BG2 window cells ($FF:C0A6, captured from VRAM)
#include "tables/menu_itemdetail.h" // Item screen: the grey selection hand cursor (OBJ tile 0x20, pal0, RGBA)
#include "tables/menu_tech.h"     // Tech screen Single/Dual/Triple category tabs (BG1 tiles 0x164-0x16F)
#include "tables/menu_romdata.h" // baked menu ROM data (item/tech names, tech tables, config, categories)
#include "tables/menu_itemuse.h" // baked item-menu Use/Organize data ($7700 props + $CC effect tables)
#include "tables/menu_equip.h"   // baked equip data: the $7A00/$7B00/$7C00 item pages + the bonus/stat tables
#include "tables/menu_techrom.h" // baked tech data: the 37-group boundary/mask tables + the MP index page
#include "menu_priv.h"   // the helpers menu.c shares with the menu_*.c files
#include "menu_ram.h"


// ---- The load screen: menu mode 0, screen $0E (C2/E60B, builder C2/E7C3; disasm/notes/boot_loader.md) ----
// The cursor $0054 = 0..2 the slot buttons, 3 = "New Game"; $0D49+row nonzero = the row may hold it (FF/F9C4 per slot;
// $0D4C is FF, and 0 while New Game + asks for its save). C2/E743 walks it off empty rows; C2/E7CF starts it on
// $30:7FE0, the last slot saved, or on 3 when all are empty.

// C2/E7F9 LDA $30:7FE2: op FF 9F leaves FF there when Lavos is beaten. It is the cart's, whatever its saves are.
int CtMenuLoaderPlusOn(const CtMenuHost* h) { return h && h->sram && h->sramLen >= 0x2000 && h->sram[SR_GAME_FINISHED]; }

// C2/E7C3's occupancy scan, as the four bytes the ROM keeps at $0D49..$0D4C. Returns the number of occupied save
// slots (0..3).
int CtMenuLoaderOccupancy(const CtMenuHost* h, unsigned char* occ) {
  int n = 0;
  for (int s = 0; s < CT_MENU_SAVE_SLOTS; s++) {
    int used = h && CtMenuSaveSlotValid(h->sram, h->sramLen, s);
    if (occ) occ[s] = (unsigned char)(used ? 1 : 0);
    n += used;
  }
  if (occ) occ[3] = 0xFF;                    // $0D4C: "New Game" can be stood on (C2/E67A's 0: CtMenuLoaderStep)
  return n;
}

// ---- The screen's node graph ($7E:9380) ----
// Six bytes a node (C2/EA27: row*6): the hand's OAM X, Y, then Up, Down, Left, Right (C2/E9E5 takes the lowest set bit
// of $F5; the table $C2:EA1F maps R/L/D/U to +5/+4/+3/+2). A four-node vertical ring with New Game above slot 0;
// Left/Right stay put; node 3's X is the side of the top row (CtMenuLoaderFill). Nodes 4/5 are the pair "Erase old save?"
// answers, Yes and No (FF/B61E). boot_loader.md.
#define CT_LOADER_GRAPH 0x3FB6F9L          // $FF:B6F9: a length byte (24), then the six nodes
static int mLoaderNode(int row, int at) {
  long len = 0;
  const uint8_t* rom = CtRomImage(&len);
  return CtRomByte(rom, len, CT_LOADER_GRAPH + 1 + 6 * row + at);
}
// The neighbour a direction press moves to. `dir`: 0 Right, 1 Left, 2 Down, 3 Up (the ROM's index from the $F5
// scan); the node byte is +5-dir.
int CtMenuLoaderNeighbour(int row, int dir) {
  if (row < 0 || row > 5 || dir < 0 || dir > 3) return row;
  return mLoaderNode(row, 5 - dir);
}
// The hand's OAM position for a row, from the node (+0 X, +1 Y).
void CtMenuLoaderHandOam(int row, int* x, int* y) {
  if (row < 0 || row > 5) row = 0;
  if (x) *x = mLoaderNode(row, 0);
  if (y) *y = mLoaderNode(row, 1);
}

// C2/E743, the cursor settle, after the graph move: while $0D49,X is 0 the row steps -1 when the press was Up ($5A bit
// 3, latched from $F5 by C2/E9F2) and +1 otherwise, `AND #03`. boot_loader.md.
int CtMenuLoaderStep(const CtMenuHost* h, int row, int up, int ask) {
  unsigned char occ[4];
  CtMenuLoaderOccupancy(h, occ);
  if (ask) occ[3] = 0;                                 // C2/E67A STZ $0D4C
  int x = row & 3;
  for (int guard = 0; guard < 8; guard++) {            // the ROM's loop is unbounded: the list opens on a cart with a save
    if (occ[x]) return x;                              //   alone (C2/8D6A), so a row that is not 0 is within 4 steps
    x = up ? ((x + 3) & 3) : ((x + 1) & 3);            // E753-E755: DEX on Up, INX INX DEX otherwise
  }
  return 3;
}

// C2/E7CF-E7E6: the row the screen opens on.
int CtMenuLoaderDefaultRow(const CtMenuHost* h) {
  unsigned char occ[4];
  int n = CtMenuLoaderOccupancy(h, occ);
  if (!n) return 3;                          // E7DE BNE / E7E0 LDA #03: nothing to load
  int last = (h && h->sram && h->sramLen >= 0x2000) ? h->sram[SR_LAST_SLOT] : 0;   // E7CF LDA $307FE0
  if (last < 0 || last > 3) last = 0;
  return occ[last] ? last : CtMenuLoaderStep(h, last, 0, 0);
}

// The chapter title a slot shows: C2/D266's storyline -> C2/D27C's threshold walk. `storyline` is the slot's own
// $+0x0603 byte. An empty slot takes C2/D28D's arm -> index 26 = "No data".
const char* CtMenuLoaderChapter(int storyline, int used) {
  if (!used) return ctLoaderChapter[CT_LOADER_CHAPTERS - 1];   // C2/D28D LDA #1A
  int x = 26;                                                  // C2/D27C LDX #1A
  do { x--; } while (x > 0 && storyline < ctLoaderChapThr[x]);  // C2/D27F CMP / D283 BCC
  return ctLoaderChapter[x];
}
// The era name for a location id (C2/D3AD's nibble table + C2/D3D4's pointer table).
const char* CtMenuLoaderEra(int locId) {
  return ctLoaderEra[ctLoaderEraOf[locId & 0x1FF] & 7];
}
// C2/D36C's era line for the row `row`, in the two cells the ROM keeps it in. C2/D3C3 draws a name into $7E:5E00 only when it
// is not the one drawn last ($0D77), and C2/D3E2 keeps its width in $26; C2/D3E7 lays the line's cells from that width,
// none when it is 0. The shell's open clears both (C2/94F7, C2/9503), so the line stays blank on saves of era 0 until a
// save of another era is shown; after it era 0 draws its own "???". New Game and an empty slot leave before it (C2/D374,
// C2/D37E). The Save screen's builder puts FF in $0D77 (C2/D092): there every name is drawn. boot_loader.md.
void CtMenuLoaderEraStep(const CtMenuHost* h, int row, unsigned char* wram) {
  CtMenuSaveSummary s;
  if (!wram || !CtMenuSaveSlot(h, row, &s)) return;
  const int era = ctLoaderEraOf[s.locId];                            // C2/D22C's $98C2, C2/D3AD-D3C2
  if (era == wram[MR_DESC_DRAWN_ID]) return;                         // C2/D3C3 CMP $0D77 / BEQ
  wram[MR_DESC_DRAWN_ID] = (unsigned char)era;                       // C2/D3C8
  const char* name = CtMenuLoaderEra(s.locId);
  wram[MR_ERA_WIDTH] = (unsigned char)(h->vwfWidth ? h->vwfWidth(name) : 8 * (int)strlen(name));   // C2/D3E2 LDA $0234 / STA $26
}

// Draw one glyph by its raw CT font index. Two cells on this screen do not use the code the ASCII mapping would pick:
// the clock's separator is tile 0x2D (not ':' = 0xE3) and the Save line's hash is 0xEE (not '#' = 0xF3), as in the
// BG1 tilemap `0B3 0A8 0AC 0A4 000 0D4 0DC 02D 0D8 0D7` and `0B2 0BA 0CF 0BE 0EF 0EE 0EF ...`.
void mGlyph(const CtMenuHost* h, uint8_t* fb, int code, int x, int y) {
  if (h->drawGlyph) h->drawGlyph(fb, code, x, y);
}

// C2/E8B7, the Yes of "Erase old save?": the low byte of the slot's signature becomes the slot's index twice over (`LDA $79 /
// ASL A / TAX / STA $30:7FF8,X`) and nothing else of the save changes; with no save left (C2/E8CF-E8D8) $30:7FE2, the New
// Game+ flag, is cleared. boot_loader.md sec. 5.
int CtMenuLoaderErase(unsigned char* sram, long sramLen, int slot) {
  if (!sram || sramLen < 0x2000 || slot < 0 || slot >= CT_MENU_SAVE_SLOTS) return 0;
  const size_t mask = (size_t)sramLen - 1;
  int left = 0;
  sram[(0x6000u + SR_SLOT_SIGNATURE + (size_t)slot * 2) & mask] = (unsigned char)(slot * 2);
  for (int s = 0; s < CT_MENU_SAVE_SLOTS; s++) left |= CtMenuSaveSlotValid(sram, sramLen, s);
  if (!left) sram[(0x6000u + SR_GAME_FINISHED) & mask] = 0;
  return 1;
}

// Fill the load screen's part (frame.h). `cursor` 0..2 = a save slot, 3 = New Game; `ask` = the node the hand is on while the
// list asks "Erase old save?" (C2/E891), 0 when it does not.
void CtMenuLoaderFill(const CtMenuHost* h, int cursor, int ask, const CtMenuLoaderPlus* p, CtFrameSaveMenu* f) {
  memset(f, 0, sizeof *f);
  if (cursor < 0) cursor = 0; else if (cursor > 3) cursor = 3;
  if (p && p->heldRow) cursor = p->heldRow - 1;        // C2/E638, C2/E6B4: A leaves before C2/E743, and C2/8320 ends the hand's task
  const int hand = cursor;
  if (p && p->leftRow) cursor = p->leftRow - 1;        // C2/E6E7-E702: the hand moves, the bar and the party wait for C2/E743
  f->cursor = cursor;
  mSaveSlotsFill(h, f);
  // The bottom-left summary window and the party window are the cursor slot's, blank while the cursor sits on New
  // Game or an empty slot.
  CtMenuHost hp = *h; if (h->sramPanel) hp.sram = h->sramPanel;   // (after an erase, a frame behind the rows)
  mSaveSummaryFill(&hp, cursor, &f->sum);
  // ...and its era line is what C2/D36C has drawn so far, not the slot's own (CtMenuLoaderEraStep).
  if (f->sum.on) snprintf(f->sum.era, sizeof f->sum.era, "%s",
                          h->mem && h->mem[MR_ERA_WIDTH] ? ctLoaderEra[h->mem[MR_DESC_DRAWN_ID] & 7] : "");
  f->sum.ask = !p ? 0 : p->ask ? (p->leftRow ? 3 : 1) : p->leftRow ? 2 : 0;      // C2/E841: $0D84 = 1, the party's window alone is drawn (C2/D399)
  f->plus = p && p->shown;
  // The hand, from the node table: OAM (8, 53/85/117/21). An OBJ renders one line below its OAM Y
  // (ct-field-sprite-pos), so the top left is OAM_Y + 1.
  f->hand.on = 1;
  CtMenuLoaderHandOam(hand, &f->hand.x, &f->hand.y); f->hand.y++;
  if (hand == 3 && f->plus && h->mem) f->hand.x = h->mem[MR_NAV_NODE + 6 * 3];   // $9392: C2/E76F's EOR #70
  if (ask) {
    f->hand.on = 0;                                    // ($54 is the prompt's)
    f->prompt = f->promptHand.on = 1;
    f->promptColour = h->mem ? h->mem[MR_CFG_WORK + 6] & 7 : 0;
    CtMenuLoaderHandOam(ask, &f->promptHand.x, &f->promptHand.y); f->promptHand.y++;
  }
}
