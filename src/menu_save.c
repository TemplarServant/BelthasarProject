// menu_save.c -- the save screen (menu screen 6), the SRAM slots' write, load, wipes and the boot SRAM scan, out of menu.c (D8).
#include <string.h>
#include "romview.h"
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
#include "ct_vm.h"   // CtNameText
#include "menu_priv.h"   // the helpers menu.c shares with the menu_*.c files
#include "menu_ram.h"
#include "bank7f_ram.h"
#include "move.h"      // CtVmC2Command: C2/8004, which equips the characters of a New Game +
#include "battle_ram.h"

// -------------------------------------------------------------- Screen 6 = Save (disasm/notes/save_write.md)
// The SRAM is $30:6000-7FFF. A slot is valid when its signature word $30:7FF8,X is 0xE41B and its checksum word
// $30:7FF0,X is FF/FBE7's sum (FF/F9C4); C2/D19F reads the summary from the slot base $7B. The bases are the ROM table
// $FF:FBE1 = $6000 / $6A00 / $7400 (FF/FBD3).
static const unsigned CT_SAVE_SLOT_BASE[CT_MENU_SAVE_SLOTS] = { 0x0000u, 0x0A00u, 0x1400u };
#define CT_SAVE_SLOT_SPAN 0x0A00u          /* FF/FBE7: the checksum covers a whole slot */

// The pack: the record table at $FF:FA7B, 8 x {srcAddr:2, srcBank:1, len:2}, copied to $7E:9890 (FF/FA1A) and walked
// five bytes at a time; each record is MVNed to the slot through the trampoline at $7E:9690, Y running on, so record k
// lands at base + the sum of the preceding lengths. Every source is WRAM. save_write.md.
static const struct { unsigned short addr; unsigned char bank; unsigned short len; }
CT_SAVE_RECS[8] = {
  { 0x2400, 0x7E, 0x05B0 },   // slot+0x0000  inventory + char sheets + party
  { 0x2C23, 0x7E, 0x0033 },   // slot+0x05B0  the 8 name records, then gold at $2C53 -> slot+0x05E0
  { 0x0400, 0x7E, 0x0010 },   // slot+0x05E3  the play clock ($0400-06, CtMenuClockTick)
  { 0x0100, 0x00, 0x0010 },   // slot+0x05F3  location word $0100 -> the summary's locId at +0x05F3
  { 0x0000, 0x7F, 0x0200 },   // slot+0x0603  the story flags
  { 0x027E, 0x00, 0x0002 },   // slot+0x0803
  { 0x0290, 0x00, 0x0011 },   // slot+0x0805
  { 0x2C7C, 0x7E, 0x001E },   // slot+0x0816  (total 0x0834 bytes)
};

// FF/FBE7, the checksum: the slot's words summed from $09FE down to 0 with one CLC before the loop, so the carry
// propagates between words (`ADC ($00),Y / DEY / DEY / BPL`). save_write.md.
static unsigned ctSaveChecksum(const unsigned char* slot) {
  unsigned a = 0, c = 0;
  for (int y = (int)CT_SAVE_SLOT_SPAN - 2; y >= 0; y -= 2) {
    unsigned w = (unsigned)slot[y] | ((unsigned)slot[y + 1] << 8);
    unsigned v = a + w + c;
    c = (v > 0xFFFFu) ? 1u : 0u;
    a = v & 0xFFFFu;
  }
  return a;
}

// Exposed so a check can run the ROM's checksum over a save the ROM made and compare it with the word the ROM stored.
unsigned CtMenuSaveChecksum(const unsigned char* sram, int slot) {
  if (!sram || slot < 0 || slot >= CT_MENU_SAVE_SLOTS) return 0;
  return ctSaveChecksum(sram + CT_SAVE_SLOT_BASE[slot]);
}
unsigned CtMenuSaveSlotBase(int slot) {
  return (slot >= 0 && slot < CT_MENU_SAVE_SLOTS) ? CT_SAVE_SLOT_BASE[slot] : 0;
}

int CtMenuSaveWrite(unsigned char* sram, long sramLen, int slot, unsigned char* wram) {
  if (!sram || !wram || sramLen < 0x2000 || slot < 0 || slot >= CT_MENU_SAVE_SLOTS) return 0;
  // The counter is bumped before the pack, and it lands inside the save: FF/F9FE `LDA $79 / STA $0414`, then FF/FA05
  // `LDA $299C / INC A / BEQ ->FA0E / STA $299C`, a saturating increment (a wrap to 0 is discarded). $7E:299C is in
  // record 0 at slot offset +0x059C, the field C2/D21B shows as "Save #".
  wram[MR_SAVE_SLOT_LAST] = (unsigned char)slot;                 // FF/F9FE-FA00
  {
    unsigned n = (unsigned)wram[MR_SAVE_COUNT] | ((unsigned)wram[MR_SAVE_COUNT + 1] << 8);
    unsigned inc = (n + 1) & 0xFFFFu;                 // FF/FA08 INC A (16-bit: REP #30 at FF/FA03)
    if (inc != 0) { wram[MR_SAVE_COUNT] = (unsigned char)(inc & 0xFF);      // FF/FA09 BEQ ->FA0E skips the
                    wram[MR_SAVE_COUNT + 1] = (unsigned char)(inc >> 8); }      //   store when it wrapped to 0
  }
  unsigned base = CT_SAVE_SLOT_BASE[slot];
  unsigned off = 0;
  for (int i = 0; i < 8; i++) {                       // FF/FA2D..FA52, the eight MVNs
    // bank $7F is the flat image's second 64 KB; bank $00's low addresses are the $7E mirror.
    unsigned long src = (CT_SAVE_RECS[i].bank == 0x7F ? 0x10000u : 0u) + CT_SAVE_RECS[i].addr;
    memcpy(sram + base + off, wram + src, CT_SAVE_RECS[i].len);
    off += CT_SAVE_RECS[i].len;
  }
  unsigned sum = ctSaveChecksum(sram + base);         // FF/FA54 JSR FF/FBE7
  sram[0x1FF0 + slot * 2] = (unsigned char)(sum & 0xFF);          // FF/FA58 STA $30:7FF0,X
  sram[0x1FF1 + slot * 2] = (unsigned char)(sum >> 8);
  sram[0x1FF8 + slot * 2] = 0x1B;                                  // FF/FA5C LDA #E41B
  sram[0x1FF9 + slot * 2] = 0xE4;                                  // FF/FA5F STA $30:7FF8,X
  sram[0x1FE0] = (unsigned char)slot;                              // FF/FA65 LDA $79 / STA $30:7FE0
  // FF/FA6B `LDA $30:7FE1 / CMP $299E / BNE / INC A / STA $30:7FE1`. $299E has two sites in the ROM: C2/E66A's `LDA
  // $30:7FE1 / STA $299E` on the loader's New Game row, and this compare. So the pair is a playthrough counter with
  // an idempotence guard: New Game copies the SRAM byte into $299E, and a save advances the SRAM byte only while it
  // still matches, so only the first save of a playthrough bumps it. (The per-save counter is $299C, FF/FA05.)
  if (sram[0x1FE1] == wram[MR_FILE_ID])                                // FF/FA6F CMP $299E / FA72 BNE
    sram[0x1FE1] = (unsigned char)(sram[0x1FE1] + 1);              // FA74 INC A / FA75 STA $30:7FE1
  return (int)off;                                    // bytes packed: 0x0834 when the table is intact
}

// ---- FF/F9C4, the slot validity gate ----
// A = $8080 on a bad signature ($7FF8,X != E41B), $4040 on a bad checksum (FF/FBE7 against $7FF0,X), $0000 = used. The
// full gate; CtMenuSaveSlot (the summary view) stops at the signature. save_write.md.
int CtMenuSaveSlotSums(const unsigned char* sram, long sramLen, int slot) {
  if (!sram || sramLen < 0x2000 || slot < 0 || slot >= CT_MENU_SAVE_SLOTS) return 0;
  size_t sumOff = (0x7FF0u + (size_t)slot * 2) & ((size_t)sramLen - 1);   // FF/F9E3
  return ctSaveChecksum(sram + CT_SAVE_SLOT_BASE[slot])                   // FF/F9E0 JSR FF/FBE7
         == (unsigned)(sram[sumOff] | (sram[sumOff + 1] << 8));
}
int CtMenuSaveSlotValid(const unsigned char* sram, long sramLen, int slot) {
  if (!sram || sramLen < 0x2000 || slot < 0 || slot >= CT_MENU_SAVE_SLOTS) return 0;
  size_t sigOff = (0x7FF8u + (size_t)slot * 2) & ((size_t)sramLen - 1);   // FF/F9D8
  if ((sram[sigOff] | (sram[sigOff + 1] << 8)) != 0xE41B) return 0;       // -> $8080
  return CtMenuSaveSlotSums(sram, sramLen, slot);                         // -> $4040 on a bad one, $0000 = used
}

// ---- FF/FAA3, the load, the inverse of FF/F9FB ----
// The same table ($FF:FA7B -> $7E:9890) and a `MVN $30,$dd / RTL` trampoline at $7E:9690 whose destination bank is
// patched per record (FF/FAC6); X runs on across the records. It neither validates (FF/F9C4 is the caller's, C2/E743)
// nor reboots (C2/E694 -> `JML $C0:0000`). save_write.md.
int CtMenuSaveLoad(const unsigned char* sram, long sramLen, int slot, unsigned char* wram) {
  if (!sram || !wram || sramLen < 0x2000 || slot < 0 || slot >= CT_MENU_SAVE_SLOTS) return 0;
  unsigned base = CT_SAVE_SLOT_BASE[slot], off = 0;
  // The scratch it leaves (D = 0): $9690-$9693 the trampoline, $9890 the table, $7B the slot's base, $9691 and $00 the
  // last record's bank and address. D1/E7A1 copies $0000-$002A to $CC65 in the next fight, so this $00 reaches the
  // battle. save_write.md.
  wram[MR_MVN_THUNK] = 0x54; wram[MR_MVN_THUNK + 2] = 0x30; wram[MR_MVN_THUNK + 3] = 0x6B;
  wram[MR_SAVE_SLOT_BASE] = (unsigned char)(0x6000 + base); wram[MR_SAVE_SLOT_BASE + 1] = (unsigned char)((0x6000 + base) >> 8);
  for (int i = 0; i < 8; i++) {                       // FF/FAC4..FAE9, the eight MVNs
    unsigned char* t = wram + 0x9890 + i * 5;
    t[0] = (unsigned char)CT_SAVE_RECS[i].addr; t[1] = (unsigned char)(CT_SAVE_RECS[i].addr >> 8);
    t[2] = CT_SAVE_RECS[i].bank; t[3] = (unsigned char)CT_SAVE_RECS[i].len; t[4] = (unsigned char)(CT_SAVE_RECS[i].len >> 8);
  }
  for (int i = 0; i < 8; i++) {
    unsigned long dst = (CT_SAVE_RECS[i].bank == 0x7F ? 0x10000u : 0u) + CT_SAVE_RECS[i].addr;
    memcpy(wram + dst, sram + base + off, CT_SAVE_RECS[i].len);
    off += CT_SAVE_RECS[i].len;
    wram[MR_MVN_THUNK + 1] = CT_SAVE_RECS[i].bank;               // FF/FAC6-FAC9
    wram[0x0000] = (unsigned char)CT_SAVE_RECS[i].addr; wram[0x0001] = (unsigned char)(CT_SAVE_RECS[i].addr >> 8);   // FAD1
  }
  return (int)off;                                    // 0x0834 with the ROM's table intact
}

// ---- FF/FAED, New Game +: what a finished game hands on ----
// Two copies (the records FF:FBC1, seven bytes each: source in the slot, destination, bank, length), one byte, then the
// first equipment put on through C2/8004 and the story's items taken out of the bag. new_game_plus.md sec. 3.
typedef struct { unsigned short from, addr; unsigned char bank; unsigned short len; } CtPlusRec;
static const CtPlusRec CT_PLUS_RECS[2] = { { 0x0000, 0x2400, 0x7E, 0x0580 }, { 0x05B0, 0x2C23, 0x7E, 0x0033 } };
static const unsigned char CT_PLUS_GEAR[4] = { 0x27, 0x28, 0x2A, 0x29 };   // FF:FBCF: the sheet's four worn pieces
enum { PLUS_CHARS = 7, PLUS_AYLA = 5, PLUS_BAG_SLOTS = 0xF2, PLUS_ITEM_STORY = 0x10, PLUS_MARK = 0x10 };
int CtMenuSaveLoadPlus(const unsigned char* sram, long sramLen, int slot, unsigned char* wram, const unsigned char* rom,
                       long romLen, const unsigned char* charBase, long charBaseLen) {
  if (!sram || !wram || !rom || !charBase || sramLen < 0x2000 || slot < 0 || slot >= CT_MENU_SAVE_SLOTS ||
      charBaseLen < PLUS_CHARS * 0x50) return 0;
  const unsigned base = CT_SAVE_SLOT_BASE[slot];
  unsigned char* glb = wram + 0x10000;
  // The scratch of the copies, as FF/FAA3 leaves its own: the trampoline, the records and the slot's base.
  wram[MR_MVN_THUNK] = 0x54; wram[MR_MVN_THUNK + 2] = 0x30; wram[MR_MVN_THUNK + 3] = 0x6B;       // FAF0-FAF9
  wram[MR_SAVE_SLOT_BASE] = (unsigned char)(0x6000 + base); wram[MR_SAVE_SLOT_BASE + 1] = (unsigned char)((0x6000 + base) >> 8);
  for (int i = 0; i < 2; i++) {                       // FB05, the records' own copy; FB0E-FB39, the two MVNs
    const CtPlusRec* p = &CT_PLUS_RECS[i];
    unsigned char* t = wram + 0x9890 + i * 7;
    t[0] = (unsigned char)p->from; t[1] = (unsigned char)(p->from >> 8); t[2] = (unsigned char)p->addr; t[3] = (unsigned char)(p->addr >> 8);
    t[4] = p->bank; t[5] = (unsigned char)p->len; t[6] = (unsigned char)(p->len >> 8);
    memcpy(wram + p->addr, sram + base + p->from, p->len);
    wram[MR_MVN_THUNK + 1] = p->bank;                 // FB13
  }
  glb[B7_MAGIC_LEARNED_CHARS] = sram[base + 0x07E3];  // FB3F-FB43
  int y = 0;
  for (int pc = PLUS_CHARS - 1; pc >= 0; pc--)        // FB4D-FB8E: the last character first,
    for (int k = (pc == PLUS_AYLA) ? 2 : 3; k >= 0; k--)   // ...the last piece first; Ayla's weapon is her own (FB72)
      y = CtVmC2Command(wram, rom, (int)romLen, 0x0A, pc, charBase[pc * 0x50 + CT_PLUS_GEAR[k]]);   // FB84
  y = CtVmC2Command(wram, rom, (int)romLen, 0x06, y, 0x30);     // FB92: HP full (X = 2830's low byte, the last call's)
  (void)CtVmC2Command(wram, rom, (int)romLen, 0x07, y, 0x30);   // FB98: MP full
  for (int i = 0; i < PLUS_BAG_SLOTS; i++)            // FB9E-FBB7
    if (wram[BR_INVENTORY_ID + i] && (CtMenuItemFlags(rom, romLen, wram[BR_INVENTORY_ID + i]) & PLUS_ITEM_STORY))
      wram[BR_INVENTORY_ID + i] = wram[BR_INVENTORY_COUNT + i] = 0;
  glb[B7_NEW_GAME_PLUS] = PLUS_MARK;                  // FBB9-FBBB
  wram[MR_PLUS_CHARACTER] = 0xFF; wram[MR_PLUS_CHARACTER + 1] = 0x2C;   // FB8C ran it down past 0
  wram[MR_PLUS_PIECE] = 0xFF; wram[MR_PLUS_PIECE + 1] = 0x00;           // FB88, the same
  wram[MR_PLUS_SHEET_PTR] = wram[MR_PLUS_SHEET_PTR + 1] = 0x00; wram[MR_PLUS_SHEET_PTR + 2] = 0xCC;   // the last sheet's
  return 1;
}

// ---- C2/95BB, the light wipe (flags + clock + the $2990 config block) ----
// Run by both boot-scan arms: $7F:0000-01FF, $7E:0400-04FF and $7E:2990-29AF zeroed, then 12 bytes from $C2:FCA6 to
// $2990 and 9 from $C2:FCA9 to $0408. $2990 = 0x84 has bit 6 clear until the Battle-Mode screen sets it.
// boot_loader.md.
static const unsigned char CT_WIPE_FCA6[12] = { 0x84,0xA0,0x01,0x80,0x08,0x40,0x08,0x02,0x04,0x10,0x20,0x40 };
void CtMenuNewGameWipeLight(unsigned char* wram) {
  if (!wram) return;
  memset(wram + 0x10000, 0, 0x200);                   // $7F:0000-01FF
  memset(wram + 0x0400, 0, 0x100);                    // $7E:0400-04FF
  memset(wram + 0x2990, 0, 0x20);                     // $7E:2990-29AF
  memcpy(wram + 0x2990, CT_WIPE_FCA6, 12);            // $C2:FCA6, 12 bytes
  memcpy(wram + 0x0408, CT_WIPE_FCA6 + 3, 9);         // $C2:FCA9 == FCA6+3, 9 bytes
}

// ---- C2/956E, the full new-game wipe ----
// C2/95BB, then $2400-25FF = 0, $2600 = 0x280 bytes of $CC:0000 (the char-sheet template), gold $2C53/2C54 = 0,
// $2980-2988 and $29AF = 0x80, $2C7C-2C99 = 0. `charBase` = the caller's baked $CC:0000 image; NULL leaves $2600 alone,
// for a host that seeds the sheets itself. boot_loader.md.
void CtMenuNewGameWipe(unsigned char* wram, const unsigned char* charBase, long charBaseLen) {
  if (!wram) return;
  CtMenuNewGameWipeLight(wram);                       // 9571 JSR C2/95BB
  memset(wram + 0x2400, 0, 0x200);                    // 9574-9580
  if (charBase && charBaseLen >= 0x280) memcpy(wram + 0x2600, charBase, 0x280);   // 9583-958C
  wram[BR_GOLD] = wram[BR_GOLD + 1] = 0;                    // 958F-9592  (gold)
  memset(wram + 0x2980, 0x80, 9);                     // 9595 STA $2980 (#0080) then 959E-95A7 MVN
                                                      //   $2980 -> $2981 x8: the 0x80 propagates over
                                                      //   $2981..$2988, so all nine roster slots read empty
  wram[BR_RECRUITED_CHARS_MASK] = 0x80; wram[0x29B0] = 0x00;           // 959B STA $29AF (the same 16-bit #0080)
  memset(wram + 0x2C7C, 0, 0x1E);                     // 95AA-95B6
}

// ---- C2/8D6A, the boot SRAM scan, leaf 9 of the $C2 gate ----
// `C0/0057 LDA #09 / JSL $C2:8004`: FF/F9C4 over the three slots; all invalid -> C2/956E and $7F0061 = 0, else C2/95BB
// and $7F0061 = 2 (1, written later by C2/804B / C2/E662, = a new game was started). Scene 0's boot script branches on
// it. boot_loader.md.
int CtMenuSaveBootScan(const unsigned char* sram, long sramLen,
                       unsigned char* wram, const unsigned char* charBase, long charBaseLen) {
  int any = 0;
  for (int s = 0; s < CT_MENU_SAVE_SLOTS && !any; s++) any = CtMenuSaveSlotValid(sram, sramLen, s);
  if (any) { CtMenuNewGameWipeLight(wram); return 2; }           // 8D85 JSR C2/95BB / LDA #02
  CtMenuNewGameWipe(wram, charBase, charBaseLen); return 0;      // 8D7E JSR C2/956E / LDA #00
}

int CtMenuSaveSlot(const CtMenuHost* h, int slot, CtMenuSaveSummary* out) {
  if (out) memset(out, 0, sizeof *out);
  if (!h || slot < 0 || slot >= CT_MENU_SAVE_SLOTS) return 0;
  const uint8_t* sr = h->sram;
  // No SRAM image -> no valid save; the signature read is the FF/F9C4 gate.
  if (!sr || h->sramLen < 0x2000) return 0;
  // The ROM reads $30:7FF8, but the cart has 8 KB of SRAM, so bank $30's addresses wrap every 0x2000 and $7FF8 lands
  // at 0x1FF8. Mask to the image given.
  size_t mask = (size_t)h->sramLen - 1;                             // 8 KB image -> 0x1FFF
  size_t sigOff = (0x7FF8u + (size_t)(slot & 3) * 2) & mask;        // FF/F9D8: $30:7FF8 + (slot&3)*2
  int sig = sr[sigOff] | (sr[sigOff + 1] << 8);
  if (sig != 0xE41B) return 0;                                      // bad signature -> empty (0x8080)
  // Not checked here: the FF/FBE7 checksum (the summary view gates on the signature; CtMenuSaveSlotValid is the full
  // gate).
  size_t base = CT_SAVE_SLOT_BASE[slot];             // the ROM's table (FF/FBE1)
  int leader = sr[base + 0x0580];                                  // C2/D1C1 $30:0580 = party slot0 (leader)
  if (leader & 0x80) return 0;                                     // empty leader -> treat slot as empty
  if (out) {
    out->used     = 1;
    out->leaderId = leader & 7;
    out->lv       = sr[base + 0x0200 + (size_t)(leader & 7) * 0x50 + 0x12]; // C2/D1D3 sheet base +0x0200,
                                                                   //   C2/D1DD +0x12 = level
    // Gold is the 24-bit value at +0x05E0, the head of the 10-byte block C2/D238 MVNs (+0x059C is the save number).
    out->gold     = sr[base + 0x05E0] | (sr[base + 0x05E1] << 8) | (sr[base + 0x05E2] << 16);
    out->saveNo   = sr[base + 0x059C] | (sr[base + 0x059D] << 8);  // C2/D21B, capped at 999
    if (out->saveNo > 0x3E7) out->saveNo = 0x3E7;                  //   (CMP #$03E8 / BCC / LDA #$03E7)
    out->locId    = (sr[base + 0x05F3] | (sr[base + 0x05F4] << 8)) & 0x1FF;  // C2/D22C $30:05F3 & 0x1FF
    if (sr[base + 0x0793] & 0x80) out->gold = 0;                   // C2/D24E-D25E: $7F:0190 bit 7 -> `LDA $51` (0) over
                                                                   //   the panel's three gold bytes
    // The play clock follows the gold ($0400-$0406 at +0x05E3-05E9). C2/F28D prints two digits each of tens * 10 + units
    // (C2/F2CC, 8 bits), and 63:3B = 99:59 when $0406, the hours' overflow, is not 0.
    if (sr[base + 0x05E9]) { out->hh = 0x63; out->mm = 0x3B; }
    else {
      out->mm = (uint8_t)(sr[base + 0x05E6] * 10 + sr[base + 0x05E5]);
      out->hh = (uint8_t)(sr[base + 0x05E8] * 10 + sr[base + 0x05E7]);
    }
  }
  return 1;
}

// The Save screen's overwrite prompt (screen 6 sub-state 2): C2/ED31 runs $FF:C16F to open it (an 8x10-tile window at
// px (176,16)) and $FF:C191 to close it; the text $FF:C787 is in BG1 from the slot list's build (C2/D0E5), hidden by a
// $212C HDMA until then. `sel` is $54: 3 = Yes, 4 = No (records 3 and 4 of the $7E:9380 graph), anything else = the
// prompt is not up. menu2_save_rest.md.
// A menu window as C2/ED31's op 04 lays it (C2/EDAA = C2/EDB0 + C2/EE7F): `a` = the op's six bytes -- the tile base
// (C2/EDD3; bit 7 clear: `$0D8C` & 7 times 20), its high byte, then x, y, w, h in cells. Each cell is handed to
// put(ctx, column, row, word), counted from the window's corner, in the ROM's write order. Returns 0 when it writes
// nothing.
int CtMenuWindowOp04(const uint8_t* rom, long romLen, const uint8_t* a, int d8C,
                     void (*put)(void* ctx, int c, int r, uint16_t v), void* ctx) {
  int A = (a[0] & 0x80) ? a[0] : (d8C & 7);
  int a1 = (A << 2) & 0xFF;                                   // ASL / ASL / STA $00
  int a2 = (a1 << 2) & 0xFF;                                  // ASL / ASL: the second's carry-out = bit 6 of a1
  int base = (a[1] << 8) | ((a2 + a1 + ((a1 >> 6) & 1)) & 0xFF);   // ADC $00 / STA $0D47; $0D48 = a[1]
  int w = a[4] & 0x1F, hh = a[5] & 0x3F;
  if (w < 3 || hh < 3 || !rom || romLen < 0x2EF05L) return 0;
#define WC(c, r) put(ctx, (c), (r), (uint16_t)(v_))
  int t = base, v_;
  for (int c = 0; c < w; c++) { v_ = c == 0 ? t : c == w - 1 ? (t | 3) : ((c & 1) ? t + 1 : t + 2); WC(c, 0); }
  t = (t | 3) + 1;                                            // C2/EE23's tail: $08 = (t | 3) + 1
  for (int r = 1; r < hh - 1; r++) {                          // C2/EE58
    v_ = t; WC(0, r); v_ = t + 1; WC(w - 1, r);
    t = (t + 1) ^ 3;
  }
  t = (t | 3) + 1;
  for (int c = 0; c < w; c++) { v_ = c == 0 ? t : c == w - 1 ? (t | 3) : ((c & 1) ? t + 1 : t + 2); WC(c, hh - 1); }
  for (int r = 1; r < hh - 1; r++)                            // C2/EE7F + C2/EF2B
    for (int c = 1; c < w - 1; c++) {
      v_ = (base & 0xFF00) | ((CtRomByte(rom, 0x400000L, (long)(0x2EEF5L + 4 * ((r - 1) & 3) + ((c - 1) & 3))) + (base & 0xFF)) & 0xFF);
      WC(c, r);
    }
#undef WC
  return 1;
}
typedef struct { uint16_t* tm; int x, y; } MRomWinTm;
static void mRomWindowPut(void* ctx, int c, int r, uint16_t v) {
  const MRomWinTm* m = (const MRomWinTm*)ctx;
  int cc = m->x + c, rr = m->y + r;
  if (cc >= 0 && cc < CT_MENU_CHROME_TMW && rr >= 0 && rr < CT_MENU_CHROME_TMH) m->tm[rr * CT_MENU_CHROME_TMW + cc] = v;
}
void mRomWindowCells(const CtMenuHost* h, uint16_t* tm, const uint8_t* a, int d8C) {
  MRomWinTm m = { tm, a[2], a[3] };
  CtMenuWindowOp04(h->rom, h->romLen, a, d8C, mRomWindowPut, &m);
}

// ---- The Save screen's part (frame.h; drawn by menu_save_pic.c) ----
// The three slots. The title is the chapter's: `C2/D26D-D288` reads the save file's storyline byte (slot+0x0603 = record
// 4 = $7F:0000), walks the threshold table FF/D024 for the largest index whose entry it is >=, and draws string
// FF/D03E[X] (index 0x1A = "No data"), CtMenuLoaderChapter. The colour is the save's own $2991 (C2/D266 -> $0D79,Y); an
// empty slot keeps 0.
void mSaveSlotsFill(const CtMenuHost* h, CtFrameSaveMenu* f) {
  for (int i = 0; i < CT_MENU_SAVE_SLOTS; i++) {
    CtFrameSaveSlot* o = &f->slot[i];
    int valid = h && CtMenuSaveSlotValid(h->sram, h->sramLen, i);
    int used = valid && CtMenuSaveSlot(h, i, NULL);
    int story = used ? h->sram[CtMenuSaveSlotBase(i) + 0x0603] : 0;   // C2/D276 LDA $300603,X
    snprintf(o->title, sizeof o->title, "%s", CtMenuLoaderChapter(story, used));
    o->colour = valid ? h->sram[CtMenuSaveSlotBase(i) + 0x0591] & 7 : 0;
  }
}
// The two bottom windows: slot `slot`'s summary, off when there is no such slot or it is empty. The era caption is
// C2/D3AD: $98C2 = savefile+0x05F3 & 0x1FF -> the FF/D296 nibble table -> FF/D396[era] (CtMenuLoaderEra). boot_loader.md.
void mSaveSummaryFill(const CtMenuHost* h, int slot, CtFrameSaveSummary* o) {
  CtMenuSaveSummary s;
  memset(o, 0, sizeof *o);
  if (!CtMenuSaveSlot(h, slot, &s) || !CtMenuSaveSlotValid(h->sram, h->sramLen, slot)) return;
  o->on = 1;
  snprintf(o->era, sizeof o->era, "%s", CtMenuLoaderEra(s.locId));
  o->hh = s.hh; o->mm = s.mm; o->gold = s.gold; o->saveNo = s.saveNo;
  // ...and the saved party (C2/D1C1 reads slot+0x0580, C2/D1D3 the sheet at slot+0x0200 + id*0x50).
  const uint8_t* sr = h->sram; unsigned base = CtMenuSaveSlotBase(slot);
  for (int j = 0; j < 3; j++) {
    CtFrameSaveMember* c = &o->member[j];
    int id = sr[base + 0x0580 + j];
    if (id & 0x80) continue;
    const uint8_t* sheet = sr + base + 0x0200 + (size_t)(id & 7) * 0x50;
    c->on = 1; c->charId = id & 7;
    CtNameText(sr + base + 0x05B0 + (id & 7) * 6, c->name);          // C2/D1F4: the slot's own records
    c->lv = sheet[0x12]; c->hp = sheet[3] | (sheet[4] << 8); c->mp = sheet[7] | (sheet[8] << 8);
  }
}
void CtMenuSaveFill(const CtMenuHost* h, const CtMenuSaveState* s, CtFrameSaveMenu* f) {
  memset(f, 0, sizeof *f);
  f->cursor = -1;
  if (!h) return;
  int panelSlot = s->cursor >= 0 ? s->cursor : s->hoverPanel;   // the summary panel's slot (the hover's: the one left)
  f->cursor = s->cursor < CT_MENU_SAVE_SLOTS ? s->cursor : CT_MENU_SAVE_SLOTS - 1;
  mSaveSlotsFill(h, f);
  // The bottom panels are the cursor slot's, as on the boot Load screen, and stay blank while the cursor sits on an
  // empty one. The panel is the one C2/D32C last drew: after a save it is a frame behind the rows (sramPanel).
  CtMenuHost hp = *h; if (h->sramPanel) hp.sram = h->sramPanel;
  mSaveSummaryFill(&hp, panelSlot, &f->sum);   // (its era always drawn: C2/D092 leaves $0D77 = FF, CtMenuLoaderEraStep)
  // The hand's ink box lands at (x8..23, y31..42 + 32*i): the sprite's opaque pixels sit at local (x0..15, y2..13)
  // in the FF/9CF0 tile, so the top left is (MI_HX, y+13), y = 16 + 32*i the button's top (menu_open_items.md 4.2).
  if (f->cursor >= 0 && !s->prompt) f->hand = (CtFrameHand){ 1, MI_HX, 16 + f->cursor * 32 + 13 };   // (the prompt holds
                                                                                            //  the nav hand: $54 = 3 / 4)
  if (s->prompt == 3 || s->prompt == 4) {
    f->prompt = 1;
    f->promptColour = h->mem ? h->mem[MR_CFG_WORK + 6] & 7 : 0;
    f->promptHand = (CtFrameHand){ 1, 184, (s->prompt == 3) ? 63 : 79 };       // $7E:9380 records 3 / 4
  }
}
