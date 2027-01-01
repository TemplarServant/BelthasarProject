// menu_tech.c -- the Tech screen (menu screen 3), out of menu_tech.c (D8): its lists and costs, and CtMenuTechFill, which
// describes the screen as a frame part (frame.h). The picture is menu_tech_pic.c's.
#include <string.h>
#include "rom_tables.h"
#include "romview.h"
#include "rom_verify.h"   // CtRomImage
#include <stdio.h>
#include <stdlib.h>   // atoi (config number-strip values)
#include "menu.h"
#include "lz.h"            // ct_lz_decompress_bounded: the exchange's BG3 characters (FF/F677's C3/0002)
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
#include "tables/menu_romdata.h" // baked menu ROM data (item/tech names, tech tables, config, categories)
#include "tables/menu_itemuse.h" // baked item-menu Use/Organize data ($7700 props + $CC effect tables)
#include "tables/menu_equip.h"   // baked equip data: the $7A00/$7B00/$7C00 item pages + the bonus/stat tables
#include "tables/menu_techrom.h" // baked tech data: the 37-group boundary/mask tables + the MP index page
#include "ct_vm.h"   // CtNameText
#include "menu_priv.h"   // the helpers menu.c shares with the menu_*.c files
#include "menu_ram.h"
#include "bank7f_ram.h"
#include "battle_ram.h"

#define ROM_ITEM_STRIDE 11         /* fixed record width (items and techs; menu.c) */

// ---------------------------------------------------------- Screen 3 = Tech (menu2_tech_screen.md)
// One list machine over 37 tech groups: C2/BD40 = the cumulative id boundaries (groups 0-6 the characters' singles
// $01..$38, 7-21 the doubles $39..$65, 22-36 the triples $66..$74) and C2/BD65 = the (firstGroup, count) window of each
// tab. Names come from $CC/15C4, single costs from $CC/253B.

// FF/F863 + FF/F876 + C2/B979: the menu's tech bitfield $7E:7F00[37], built at the open from the persistent $7E:2837.
// A group is copied only when every member is in the roster (the ROM leaves the others stale; the port writes 0), and
// then one not-yet-learned tech per character is added so the screen can show it dim: nextIdx7[c] carries that
// tech's id.
void CtMenuTechBits(const uint8_t* mem, uint8_t* bits37, uint8_t* nextIdx7) {
  if (!bits37) return;
  for (int g = 0; g < 37; g++) bits37[g] = 0;
  for (int k = 0; k < 7; k++) if (nextIdx7) nextIdx7[k] = 0xFF;
  if (!mem) return;
  int absent = 0xFE;                                   // FF/F865: bit per charId, set = not in the roster
  for (int slot = 0; slot < 9; slot++) {
    int cch = mem[BR_PARTY_CHAR_ID + slot];
    if (!(cch & 0x80)) absent &= ~(0x80 >> (cch & 7));
  }
  for (int g = 36; g >= 0; g--) {
    if (ctTechGroupMask[g] & absent) continue;         // a member is missing -> the ROM skips the copy
    bits37[g] = mem[BR_TECH_LEARNED_BITS + g];
  }
  // FF/F876-F87A `LDA $7F01E0 / STA $02`, and per character F88C `LSR $02 / BCS ->F899`: the character's bit of the
  // magic gate (bit 0 for charId 0) grants the row past F893's cap. MEASURED on the rule's cartridge, playthrough leg 116
  // f18000 (the Ocean Palace, Crono's single techs): `$7F01E0` 47, `$2837` FC, the menu's `$7F00` FE -- Confuse listed
  // dim as the seventh row, which the port left out (Crono's cap FF/F951 is 02).
  const int gate = mem[B7_IMAGE(B7_MAGIC_LEARNED_CHARS)];
  for (int cch = 0; cch < 7; cch++) {                  // FF/F876: the "next to learn", drawn dim
    int n = 8, a = bits37[cch];
    for (;;) { int b = a & 1; a >>= 1; if (b) break; if (--n == 0) break; }
    if ((((gate >> cch) & 1) || n < ctTechNextCap[cch]) && n < 8) {
      bits37[cch] = (uint8_t)(bits37[cch] | (0x80 >> n));
      if (nextIdx7) nextIdx7[cch] = (uint8_t)(ctTechBound[cch] + n);   // the tech id that is only previewed
    }
  }
  for (int k = 0; k < 5; k++) bits37[32 + k] = mem[BR_TECH_LEARNED_BITS + 0x20 + k];        // C2/B979's MVN (the rock triples)
}

// String `techId` of the pointer table CC:3A09, as the string engine reads it (C2/58B2): a glyph (A0 up), a dictionary
// entry (21-9F: DE:FA00, a length and its glyphs) or a member's name (13-19, C2/5B15: the record at $7E:2C23), up to the 00.
// Ids 0x76..0x78 are the Single/Double/Triple tab names, which the bar shows when no row is highlighted. Returns the length.
int CtMenuTechDesc(const uint8_t* mem, int techId, char* out, int cap) {
  if (out && cap > 0) out[0] = 0;
  if (!out || cap < 2 || techId < 0 || techId > 0x78) return 0;
  long romLen = 0; const uint8_t* rom = CtRomImage(&romLen);
  #define TECH_RB(off) CtRomByte(rom, romLen, (long)(off))
  long a = ROM_BANK_CC + (TECH_RB(ROM_TECH_DESC_PTRS + techId * 2) | (TECH_RB(ROM_TECH_DESC_PTRS + 1 + techId * 2) << 8));
  int n = 0;
  for (uint8_t v; n < cap - 1 && (v = TECH_RB(a)) >= 0x13; a++) {
    if (v <= 0x19) {
      char nm[8];
      for (const char* p = CtNameText(mem + BR_CHAR_NAME + (v - 0x13) * 6, nm); *p && n < cap - 1; p++) out[n++] = *p;
    } else if (v < 0xA0) {
      if (v < 0x21) break;
      long d = ROM_BANK_DE + (TECH_RB(ROM_TEXT_DICT_PTRS + (v - 0x21) * 2) | (TECH_RB(ROM_TEXT_DICT_PTRS + 1 + (v - 0x21) * 2) << 8));
      for (int k = TECH_RB(d); k > 0 && n < cap - 1; k--) out[n++] = CtCodeChar(TECH_RB(++d));
    } else out[n++] = CtCodeChar(v);
  }
  #undef TECH_RB
  out[n] = 0;
  return n;
}

// C2/BC22 + C2/BC59: what this tech costs this character. A single indexes CC/253B by the tech id; a double/triple
// indexes it through $7E:1607 + charId*64 + techId, so the same tech shows a different number in each participant's
// panel. The accessory halves it: $A2 once, $A3 twice, both rounding up.
int CtMenuTechMp(int charId, int techId, int tab, int accessoryId) {
  int ix = techId;
  if (tab != 0) {
    int o = (charId & 7) * 64 + techId - 0x39;
    ix = (o >= 0 && o < (int)sizeof ctTechMpIdx) ? ctTechMpIdx[o] : 0;
  }
  int mp = ctTechMpCost[ix & 0xFF];
  if (accessoryId == 0xA3) mp = (mp + 1) >> 1;
  if (accessoryId == 0xA2 || accessoryId == 0xA3) mp = (mp + 1) >> 1;
  return mp;
}

int CtMenuTechList(const CtMenuHost* h, int charId, int tab, int* techId, int* mp, int* group,
                   int* dim, int cap) {
  if (!h || !h->mem || cap <= 0) return 0;
  if (tab < 0) tab = 0; else if (tab > 2) tab = 2;
  uint8_t bits[37], nxt[7];
  CtMenuTechBits(h->mem, bits, nxt);
  int acc = h->mem[BR_CHAR_SHEET + (size_t)(charId & 7) * 0x50 + 0x2A];
  int first = ctTechTabWin[tab * 2], cnt = ctTechTabWin[tab * 2 + 1];
  int mask = 0x80 >> (charId & 7), n = 0;
  for (int g = first; g < first + cnt && g < 37; g++) {               // C2/BCCD: only the groups this
    if (!(ctTechGroupMask[g] & mask)) continue;                       //   character belongs to
    int b = bits[g];
    // C2/BD00's do-while: `INC $03 / CMP $02 / BCC` (2BD2B-2BD31), on while the id is BELOW the next group's first. Group
    // 36 emits exactly one id: its end is BD40[37] = 0, and 75 is not below it.
    for (int id = ctTechBound[g]; ; ) {
      if (b & 0x80) {
        if (n < cap) {
          techId[n] = id;
          if (group) group[n] = g;
          if (mp)    mp[n] = CtMenuTechMp(charId, id, tab, acc);
          if (dim)   dim[n] = (nxt[charId & 7] == id) ? 1 : 0;        // the previewed, unlearned one
          n++;
        }
      }
      b = (b << 1) & 0xFF;
      id++;
      if (id >= ctTechBound[g + 1]) break;
    }
  }
  return n;
}

// Nav cell `cell` of the screen's graph $FF:B7A5 (a length byte, 0x54 = fourteen records, then [x, y, up, down, left,
// right]): cells 0-7 = the rows, (128, 59 + 12 i), a line above the text's origin; 8-10 = the target overlay's members.
static CtFrameHand mTechNavHand(const CtMenuHost* h, int cell) {
  if (cell < 0 || cell >= 14 || !h->rom || h->romLen <= ROM_TECH_NAV + 14 * 6) return (CtFrameHand){ 0, 0, 0 };
  return (CtFrameHand){ 1, CtRomByte(h->rom, 0x400000L, (long)(ROM_TECH_NAV + cell * 6)),
                        CtRomByte(h->rom, 0x400000L, (long)(ROM_TECH_NAV + cell * 6 + 1)) };
}
static CtFrameTechSprite mTechSpr(int charId, int pose, int cx, int feetY) {
  return (CtFrameTechSprite){ 1, charId, pose, cx, feetY };
}
static int mTechCost(const CtMenuHost* h, int charId, int techId, int tab) {
  return CtMenuTechMp(charId, techId, tab, h->mem[BR_CHAR_SHEET + (size_t)charId * 0x50 + 0x2A]);
}
// The column with the list entered is the highlighted tech's participants, not the party: a Dual list draws the two set
// bits of CC/2963[group], each with its own "MP Used" (C2/BC22's per-character $7E:1607 index), and leaves the other
// panels blank; a Single list draws the one participant.
static void mTechParticipantsFill(const CtMenuHost* h, int charId, int tab, int techId, int group, CtFrameTechMenu* f) {
  int part[3], np = 0;
  part[np++] = charId & 7;                                      // C2/BBD6: panel 0 = the selected char
  int gm = ctTechGroupMask[group & 0x3F];
  for (int k = 0; k < 7 && np < 3; k++)
    if ((gm & (0x80 >> k)) && k != (charId & 7)) part[np++] = k;
  f->entered = 1;
  for (int i = 0; i < np; i++) {
    CtFrameTechMember* o = &f->member[i];
    int slot = -1;
    for (int s2 = 0; s2 < 9; s2++) if ((h->mem[BR_PARTY_CHAR_ID + s2] & 7) == part[i]   // (a reserve caster's slot too)
                                       && !(h->mem[BR_PARTY_CHAR_ID + s2] & 0x80)) { slot = s2; break; }
    if (!mPanelFill(h->mem, slot, &o->panel)) continue;
    o->mpUsed = mTechCost(h, part[i], techId, tab);
    // Panel 0's sprite is block 7, the caster's copy (C2/BA09: $19CE = 381C = feet 0x38, centre 0x1C). A Dual /
    // Triple partner's is its own block: C2/BBA7's loop runs C2/BAFC for participant i -- `STA $1800,Y` (the char),
    // `STZ $1818,Y` (+0x18 = 0: C2/F657 emits its OAM), +0x0F = 1C, +0x0E = C2:BB1A[i] (38 / 68 / 98) -- while the
    // caster's own block and the other members' stay at +0x18 = 40 (not drawn).
    if (!h->rom || h->romLen <= ROM_TECH_PARTNER_Y + 3) continue;
    if (i == 0 && CtMenuSprChar7() == part[0])
      o->spr = mTechSpr(part[0], CtMenuSprShown7(), 0x1C, CtRomByte(h->rom, 0x400000L, (long)(ROM_TECH_PARTNER_Y)));
    else if (i > 0)
      o->spr = mTechSpr(part[i], CtMenuSprShown(part[i]), 0x1C, CtRomByte(h->rom, 0x400000L, (long)(ROM_TECH_PARTNER_Y + i)));
  }
}
// The char select's column: the member window's rows ($041A). C2/B5C8 slides it by one member: the incoming panel goes
// into BG1 (C2/BAFC its sprite block, C2/BA2F its "MP Used"), the BG1 column is block-copied beside it (C2/EF05 from
// (5,2), 10 x 18), then twelve steps of $0D22 (+-4): $0D30 -= $0D22 (the OAM Y the party sprites are drawn with),
// $0DAB, the offset-per-tile word $24 += $0D22 into $5D44 / $5DC4 (bit 13 alone: BG1, not BG2, so the boxes stay while
// the text moves), $0D95 +-1, a yield; the twelfth settles and C2/B54D goes on. $041A is the new window's already.
static void mTechPartyFill(const CtMenuHost* h, const CtMenuTechState* s, CtFrameTechMenu* f) {
  f->slide = s->slideDir > 0 ? s->slideO : -s->slideO;
  for (int k = 0; k < (f->slide ? 4 : 3); k++) {
    CtFrameTechMember* o = &f->member[k];
    if (!mPanelFill(h->mem, mWindowSlot(h->mem, s->memberScroll, f->slide > 0 ? k - 1 : k), &o->panel)) continue;
    o->spr = mTechSpr(o->panel.charId, CtMenuSprShown(o->panel.charId), MP_SPR_CX_TECH, 56 + k * MP_PITCH);
  }
}
// The tech target overlay (substate 4, C2/B48E), as C2/BE79 builds it: the caster's panel (C2/BA2F at $2ECA, his sprite
// in block 7 at C2/BAFC's (0x1C, 0x38)) and the party in the list's window (C2/BEDC: panels at $3662 + 0x100 k, sprites
// at C2:BF2F[k]); the popup = C2/9016's number at each anchor minus FF/CEBA[popCurve]. `techId` < 0 = no tech is
// highlighted. menu2_tech_effect.md.
static void mTechOverlayFill(const CtMenuHost* h, const CtMenuTechState* s, int techId, int tab, CtFrameTechMenu* f) {
  const int caster = s->charId & 7;
  CtFrameTechMember* c = &f->member[0];
  int slot = -1;
  for (int s2 = 0; s2 < 3; s2++)
    if ((h->mem[BR_PARTY_CHAR_ID + s2] & 7) == caster && !(h->mem[BR_PARTY_CHAR_ID + s2] & 0x80)) slot = s2;
  f->overlay = f->entered = 1;
  if (mPanelFill(h->mem, slot, &c->panel)) {                       // C2/BA2F: the caster, panel 0
    if (s->casterMp >= 0) c->panel.mp = s->casterMp;
    // ...and his HP: the panel is C2/BA2F's, drawn when C2/BE79 builds the overlay and not on the frame the heal lands
    // on the sheets. MEASURED on the rule's cartridge, playthrough leg 141 f50100 (Marle's `Heal` on herself, the number
    // rising): her caster panel reads 541/682 like her row of the list, with 682 on the sheet (91 px the port drew).
    if (s->casterHp >= 0) c->panel.hp = s->casterHp;               // (THE CASTER'S HP AS LAST DRAWN)
    if (techId >= 0) c->mpUsed = mTechCost(h, caster, techId, tab);
  }
  if (CtMenuSprChar7() == caster && h->rom && h->romLen > ROM_TECH_PARTNER_Y + 3)   // block 7 at $19CE (0x1C, 0x38), its
    c->spr = mTechSpr(caster, CtMenuSprShown7(), 0x1C, CtRomByte(h->rom, 0x400000L, (long)(ROM_TECH_PARTNER_Y)));   // own animation
  const int popup = s->popCurve >= 0 && h->rom && h->romLen > ROM_POPUP_BOUNCE + 0x60;   // C2/9016 at each anchor
  const int dy = popup ? CtRomByte(h->rom, 0x400000L, (long)(ROM_POPUP_BOUNCE + s->popCurve)) : 0;
  f->popDigits = s->popPool == 2 ? 1 : 3;
  for (int k = 0; k < 3; k++) {                                    // C2/BEDC: the party in the list's window
    CtFrameTechTarget* o = &f->target[k];
    int w = -1;
    if (h->rom && h->romLen > ROM_TECH_TARGET_POS + 6)
      w = CtRomByte(h->rom, 0x400000L, (long)(ROM_TECH_TARGET_POS + 2 * k))
          | (CtRomByte(h->rom, 0x400000L, (long)(ROM_TECH_TARGET_POS + 1 + 2 * k)) << 8);
    if (mPanelFill(h->mem, k, &o->panel)) {
      o->panel.hp = s->shown[k][0]; o->panel.mp = s->shown[k][1];
      if (w >= 0) o->spr = mTechSpr(o->panel.charId, CtMenuSprShown(o->panel.charId), (w >> 8) & 0xFF, w & 0xFF);
    }
    if (popup) { o->pop = s->popAmt[k][s->popPool == 2 ? 1 : 0]; o->popX = (w >> 8) & 0xFF; o->popY = (w & 0xFF) - dy; }
  }
}
// The Tech screen (C2/B353) as its widgets, drawn by menu_tech_pic.c: the state is described in menu.h, the part in
// frame.h.
void CtMenuTechFill(const CtMenuHost* h, const CtMenuTechState* s, CtFrameTechMenu* f) {
  memset(f, 0, sizeof *f);
  if (h) f->windows = h->windows;
  if (h && h->weapons) f->weapons = *h->weapons;
  f->preview = s->preview;
  for (int k = 0; k < 4; k++) f->member[k].mpUsed = -1;
  for (int k = 0; k < 3; k++) f->target[k].pop = -1;
  f->need = -1;
  const int tab = f->tab = s->tab < 0 ? 0 : s->tab > 2 ? 2 : s->tab;    // $7E:0418
  if (!h || !h->mem) return;
  int tids[64], grp[64], dim[64];
  int n = CtMenuTechList(h, s->charId, tab, tids, NULL, grp, dim, 64);
  const int rowOk = s->row >= 0 && s->row < n;
  const int col = s->colRow >= 0 && s->colRow < n ? s->colRow : s->row;   // (C2/BB1F has not run for `row` yet)
  if (s->overlay) mTechOverlayFill(h, s, rowOk ? tids[s->row] : -1, tab, f);
  else if (rowOk) mTechParticipantsFill(h, s->charId, tab, tids[col], grp[col], f);
  else mTechPartyFill(h, s, f);
  // C2/BDEB (every frame of the list, C2/B724; none on the A's frame): on the Single tab, with the highlighted tech the
  // not-learned one ($7700 bit 6, the list's dim entry), C2/ED31 FF:C026 prints string #$21 at (5,9): "Skill Pts", a
  // line down "Need " and the word at the caster's sheet + $2D (C2/F011 -> C2/F114 fmt $42: five cells, right-aligned),
  // the TP still needed.
  if (!s->overlay && tab == 0 && rowOk && dim[col] && s->listRan) {
    const uint8_t* sh = h->mem + BR_CHAR_SHEET + (size_t)(s->charId & 7) * 0x50;
    f->need = sh[0x2D] | (sh[0x2E] << 8);
  }
  // The list is eight rows (C2/BD73 `LDA #0008`), scrolled by $7E:0F4A; a row past the end draws blank (C2/BDA6). The
  // build frame, C2/B979, has no list yet: C2/BC6F draws it on substate 2's first frame, the $84 = FF it left.
  // C2/B742's slide has nine bands, `scroll` already the new window.
  f->listSlide = s->listO;
  f->row0 = s->listO < 0 ? -1 : 0;
  const int first = s->pageTop >= 0 ? s->pageTop : s->listO > 0 ? s->scroll - 1 : s->scroll, rows = s->listO ? CT_TECH_ROWS + 1 : CT_TECH_ROWS;
  for (int i = 0; i < rows && !s->noList && !s->overlay && first + i < n; i++) {
    CtFrameTechRow* r = &f->row[f->rowN++];
    int k = first + i;
    // C2/BDB2 picks the row's attribute from $7E7700 + techId (2BDC0-2BDCF): 0x0C when bit 6 is set (the next-to-learn
    // tech, FF/F8AE: `dim[k]`), 0x00 when bit 7 is clear, else 0x08 (usable outside battle, FF/F830-F84B) unless DP $78
    // has bit 7 (a reserve caster). menu2_tech_screen.md.
    r->dim = (uint8_t)dim[k];
    r->usable = !dim[k] && h->mem[MR_MEMBER_INDEX] < h->mem[MR_ACTIVE_MEMBER_COUNT]                       // 2BDCF BIT $78 / BMI
                && CtMenuTechFieldUsable(h->mem, s->charId, tids[k]);
    // C2/BDD9-BDE6: Y = $15C4 + techId * 11, `LDA #CC0B / JSR C2/EF65` -- the record's eleven cells as they stand, so a
    // magic tech's leading 2F (the star) is drawn in cell 0 and its name starts a cell to the right; EF is the pad.
    CtMenuTechName(h->rom, h->romLen, tids[k], r->name, 12);
    r->magic = mnuRom((long)ROM_TECH_NAMES + (long)tids[k] * ROM_ITEM_STRIDE) == 0x2F;
  }
  // The hand: on a party panel (the char select, where the list is a preview), on the highlighted row, or on the
  // target. C2/B471 moves $54 to cell 8 on the list's A, and that frame's picture is still the list (C2/BE79 has only
  // yielded) with the hand already on the target cell.
  if (rowOk || s->overlay) f->hand = mTechNavHand(h, s->tgt >= 0 ? 8 + s->tgt : s->row - s->scroll);
  if (s->selSlot >= 0 && s->selSlot < 3) f->hand = (CtFrameHand){ 1, 8, 8 + s->selSlot * MP_PITCH + 27 };
  // The description bar: C2/BE33 (the tech's string, $0DC5 = 5344, one character a step) or C2/BE16 (the tab name $76 +
  // tab, $0DC5 = 5356, ten a step: $0DC9), both through the VWF (C2/FA49). The ink lands at x = ($0DC5 - ($0DC5 &
  // FFC0)) * 4 + 8: 24 and 96. `barId` = $0D77, `barN` = the characters typed so far. menu2_tech_screen.md.
  if (!s->noList && s->barN > 0 && CtMenuTechDesc(h->mem, s->barId, f->bar, CT_TECH_DESC_CAP)) {
    if (s->barN < CT_TECH_DESC_CAP) f->bar[s->barN] = 0;
    f->barX = s->barX; f->barId = s->barId;
  }
  if (s->scrollbar) CtMenuScrollbarFill(h->mem, &f->scrollbar);
}

// (the Config screen (menu screen 4) and its toggle machine: menu_config.c)

