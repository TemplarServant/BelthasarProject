// menu_tech.c -- the Tech screen (menu screen 3), out of menu.c (D8).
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
#include "ct_vm.h"   // CtGetName (the engine's $7E2C23 name-buffer analogue)
#include "menu_priv.h"   // the helpers menu.c shares with the menu_*.c files
#include "menu_priv.h"
#include "menu_ram.h"
#include "battle_ram.h"

#define ROM_ITEM_STRIDE 11         /* fixed record width (items and techs; menu.c) */
#define ROM_TECH_NAMES  0x0C15C4u  /* SNES $CC/15C4, the single-tech name table (menu.c) */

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
  const int gate = mem[0x101E0];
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

// CC/3A09 + id*2: the tech's description, decoded at bake time. Returns the length written; ids 0x76..0x78 are the
// Single/Double/Triple tab names, which the bar shows when no row is highlighted.
int CtMenuTechDesc(int techId, char* out, int cap) {
  if (out && cap > 0) out[0] = 0;
  if (!out || cap < 2 || techId < 0 || techId >= (int)(sizeof ctTechDesc / sizeof ctTechDesc[0])) return 0;
  int n = 0;
  for (const char* s = ctTechDesc[techId]; *s && n < cap - 1; s++) out[n++] = *s;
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

// The hand's nav cell when it is not the list row's: C2/B471 moves $54 to cell 8 on the list's A, and that frame's
// picture is still the list (C2/BE79 has only yielded) with the hand already on the target cell. -1 = the list row.
static int g_techHandCell = -1;
void CtMenuTechHandCell(int cell) { g_techHandCell = cell; }
static int g_techListRan = 1;                  // the list's handler has run (C2/BDEB is its call: none on the A's frame)
void CtMenuTechListRan(int ran) { g_techListRan = ran; }
void CtMenuRenderTech(const CtMenuHost* h, uint8_t* fb, int charId, int tab, int row, int scroll,
                      int selSlot, int fresh, int barId, int barX, int barN) {
  if (!h || !fb) return;
  // the background (the BG2 chrome) is laid by the caller (CtMenuChrome)
  // The party panels, the standing sprites and the Single/Dual/Triple tabs (top right, where there is no portrait).
  if (tab < 0) tab = 0; else if (tab > 2) tab = 2;
  int tids[64], mps[64], grp[64], dim[64];
  int n = CtMenuTechList(h, charId, tab, tids, mps, grp, dim, 64);
  // In the list the left column is the participant list, not the party: a Dual list draws the two set bits of
  // CC/2963[group], each with its own "MP Used" (C2/BC22's per-character $7E:1607 index), and leaves the other panels
  // blank; a Single list draws the one participant. Outside the list (selSlot >= 0) it is the party.
  int part[3], np = 0;
  if (row >= 0 && row < n) {
    part[np++] = charId & 7;                                    // C2/BBD6: panel 0 = the selected char
    int gm = ctTechGroupMask[grp[row] & 0x3F];
    for (int k = 0; k < 7 && np < 3; k++)
      if ((gm & (0x80 >> k)) && k != (charId & 7)) part[np++] = k;
  }
  if (np) {
    for (int i = 0; i < np; i++) {
      CtMenuPanel pp; int slot = -1;
      for (int s2 = 0; s2 < 9; s2++) if (h->mem && (h->mem[BR_PARTY_CHAR_ID + s2] & 7) == part[i]   // (a reserve caster's
                                        && !(h->mem[BR_PARTY_CHAR_ID + s2] & 0x80)) { slot = s2; break; }  //  slot too)
      if (slot < 0 || !CtMenuPanelData(h->mem, slot, &pp)) continue;
      mCharPanel(h, fb, MP_X, 8 + i * MP_PITCH, &pp, 24, 0);    // every participant draws bright
      mTechMpUsedOne(h, fb, i, mps[row < n ? row : 0] >= 0
                     ? CtMenuTechMp(part[i], tids[row], tab,
                                    h->mem[BR_CHAR_SHEET + (size_t)part[i] * 0x50 + 0x2A]) : -1, pp.mp);
      // Panel 0's sprite is block 7, the caster's copy (C2/BA09: $19CE = 381C = feet 0x38, centre 0x1C). A Dual /
      // Triple partner's is its own block: C2/BBA7's loop runs C2/BAFC for participant i -- `STA $1800,Y` (the char),
      // `STZ $1818,Y` (+0x18 = 0: C2/F657 emits its OAM), +0x0F = 1C, +0x0E = C2:BB1A[i] (38 / 68 / 98) -- while the
      // caster's own block and the other members' stay at +0x18 = 40 (not drawn).
      if (h->rom && h->romLen > 0x2BB1A + 3) {
        if (i == 0 && CtMenuSprChar7() == part[0])
          mBlitPartySprPose(h, fb, part[0], CtMenuSprShown7(), 0x1C, CtRomByte(h->rom, 0x400000L, (long)(0x2BB1A)), 0);
        else if (i > 0)
          mBlitPartySprPose(h, fb, part[i], CtMenuSprShown(part[i]), 0x1C, CtRomByte(h->rom, 0x400000L, (long)(0x2BB1A + i)), 0);
      }
    }
    // C2/BDEB (every frame of the list, C2/B724): on the Single tab, with the highlighted tech the not-learned one
    // ($7700 bit 6, the list's dim entry), C2/ED31 FF:C026 prints string #$21 at (5,9): "Skill Pts", a line down "Need "
    // and the word at the caster's sheet + $2D (C2/F011 -> C2/F114 fmt $42: five cells, right-aligned), the TP still
    // needed.
    if (tab == 0 && row >= 0 && row < n && dim[row] && h->mem && g_techListRan) {
      const uint8_t* sh = h->mem + 0x2600 + (size_t)(charId & 7) * 0x50;
      mText(h, fb, "Skill Pts", 40, 72);
      mText(h, fb, "Need", 40, 88);
      mNumR(h, fb, sh[0x2D] | (sh[0x2E] << 8), 120, 88);
    }
  } else {
    mPartyPanels(h, fb, 24, -1);                     // char select: the Tech screen dims no panel
    mPartySprites(h, fb);
    mTechMpUsed(h, fb, -1, -1);                      // the "MP Used" label, no value
  }
  mTechTabs(fb, tab);                                // $7E:0418
  // The list is eight rows (C2/BD73 `LDA #0008`) at x144, y = 60 + 12*row, scrolled by $7E:0F4A; a row past the end
  // draws blank (C2/BDA6). The next-to-learn tech is present but dim (C2/BDC0's $0C). Names only: the cost is in the
  // panels' "MP Used".
  for (int i = 0; i < 8 && !fresh; i++) {         // (the build frame, C2/B979, has no list yet: C2/BC6F draws it
    int k = scroll + i;                              //  on substate 2's first frame, the $84 = FF it left)
    if (k >= n) break;
    char nm[16] = "";
    if (!CtMenuTechName(h->rom, h->romLen, tids[k], nm, sizeof nm))
      snprintf(nm, sizeof nm, "Tech %d", tids[k]);   // ROM absent: show the tech id
    // C2/BDB2 picks the row's attribute from $7E7700 + techId (2BDC0-2BDCF): 0x0C when bit 6 is set (the next-to-learn
    // tech, FF/F8AE: `dim[k]`), 0x00 when bit 7 is clear, else 0x08 (usable outside battle, FF/F830-F84B) unless DP $78
    // has bit 7 (a reserve caster). menu2_tech_screen.md.
    mDim = dim[k] ? 2 : (h->mem && h->mem[0x0071] < h->mem[MR_ACTIVE_MEMBER_COUNT]                     // 2BDCF BIT $78 / BMI
                         && CtMenuTechFieldUsable(h->mem, charId, tids[k])) ? 3 : 0;
    // C2/BDD9-BDE6: Y = $15C4 + techId * 11, `LDA #CC0B / JSR C2/EF65` -- the record's eleven cells as they stand, so a
    // magic tech's leading 2F (the star) is drawn in cell 0 and its name starts a cell to the right; EF is the pad.
    if (tids[k] >= 0 && tids[k] <= 0xFF && nm[0]) {
      for (int c = 0; c < ROM_ITEM_STRIDE; c++) {
        int code = mnuRom((long)ROM_TECH_NAMES + (long)tids[k] * ROM_ITEM_STRIDE + c);
        if (code != 0xEF && code != 0xFF) mCodeAt(h, fb, code, 144 + c * 8, 60 + i * 12);
      }
    } else
      mText(h, fb, nm, 144, 60 + i * 12);
    mDim = 0;
  }
  // the list cursor, when the list is entered, at its nav record: the screen's graph $FF:B7A5 (a length byte, 0x54 =
  // fourteen records, then [x, y, up, down, left, right]); cells 0-7 = the rows, (128, 59 + 12 i), a line above the
  // text's origin
  { int i = row - scroll;
    if (g_techHandCell >= 0) i = g_techHandCell;              // (C2/B471's frame: $54 is already the target cell)
    if (row >= 0 && i >= 0 && i < 14 && row < n && h->rom && h->romLen > 0x3FB7A6L + 14 * 6)
      mHandCursor(h, fb, CtRomByte(h->rom, 0x400000L, (long)(0x3FB7A6L + i * 6)), CtRomByte(h->rom, 0x400000L, (long)(0x3FB7A6L + i * 6 + 1))); }
  // Char select (selSlot >= 0): the hand rests on a party panel instead, and the list is a preview. There is no
  // right-hand detail column; the three tabs fill it.
  if (selSlot >= 0 && selSlot < 3) mHandCursor(h, fb, 8, 8 + selSlot * MP_PITCH + 27);
  // The description bar: C2/BE33 (the tech's string, $0DC5 = 5344, one character a step) or C2/BE16 (the tab name $76 +
  // tab, $0DC5 = 5356, ten a step: $0DC9), both through the VWF (C2/FA49). The ink lands at x = ($0DC5 - ($0DC5 &
  // FFC0)) * 4 + 8: 24 and 96; text top y180. `barId` = $0D77, `barN` = the characters typed so far.
  // menu2_tech_screen.md.
  if (!fresh && barN > 0 && barId >= 0 && barId < (int)(sizeof ctTechDesc / sizeof ctTechDesc[0])) {
    char line[40]; int k = 0;
    for (const char* p = ctTechDesc[barId]; *p && k < barN && k < (int)sizeof line - 1; p++) line[k++] = *p;
    line[k] = 0;
    if (line[0]) mBarVwf(h, fb, line, barX, 180, ctLoaderVwfTone);
  }
}

// The tech target overlay (substate 4, C2/B48E), as C2/BE79 builds it: the caster's panel (C2/BA2F at $2ECA, his sprite
// in block 7 at C2/BAFC's (0x1C, 0x38)) and the party in the list's window (C2/BEDC: panels at $3662 + 0x100 k, sprites
// at C2:BF2F[k]); the hand is nav cell 8 + tgt of $FF:B7A5. `shown` / `casterMp` = what the last build drew; `castPose`
// >= 0 = block 7's fixed frame (C2:B519[charId]); the popup = C2/9016's number at each anchor minus FF/CEBA[popCurve].
// menu2_tech_effect.md.
void CtMenuRenderTechTarget(const CtMenuHost* h, uint8_t* fb, int charId, int tab, int row, int tgt,
                            const uint16_t shown[3][2], int casterMp, int casterHp, int castPose,
                            int popCurve, int popPool, const int popAmt[3][2], int barId, int barX, int barN) {
  if (!h || !fb || !h->mem) return;
  if (tab < 0) tab = 0; else if (tab > 2) tab = 2;
  int tids[64], mps[64], grp[64], dim[64];
  int n = CtMenuTechList(h, charId, tab, tids, mps, grp, dim, 64);
  int slot = -1;
  for (int s2 = 0; s2 < 3; s2++) if ((h->mem[BR_PARTY_CHAR_ID + s2] & 7) == (charId & 7) && !(h->mem[BR_PARTY_CHAR_ID + s2] & 0x80)) slot = s2;
  CtMenuPanel pp;
  if (slot >= 0 && CtMenuPanelData(h->mem, slot, &pp)) {          // C2/BA2F: the caster, panel 0
    if (casterMp >= 0) pp.mp = casterMp;
    // ...and his HP: the panel is C2/BA2F's, drawn when C2/BE79 builds the overlay and not on the frame the heal lands
    // on the sheets. MEASURED on the rule's cartridge, playthrough leg 141 f50100 (Marle's `Heal` on herself, the number
    // rising): her caster panel reads 541/682 like her row of the list, with 682 on the sheet (91 px the port drew).
    if (casterHp >= 0) pp.hp = casterHp;                           // (THE CASTER'S HP AS LAST DRAWN)
    mCharPanel(h, fb, MP_X, 8, &pp, 24, 0);
    mTechMpUsedOne(h, fb, 0, (row >= 0 && row < n)
                   ? CtMenuTechMp(charId & 7, tids[row], tab, h->mem[BR_CHAR_SHEET + (size_t)(charId & 7) * 0x50 + 0x2A]) : -1,
                   pp.mp);
  }
  mSprRowsOn = mTechObjRows(h);                                    // (the screen's TM lines, for every sprite below)
  if (CtMenuSprChar7() == (charId & 7) && h->rom && h->romLen > 0x2BB1A + 3)   // block 7 at $19CE (0x1C, 0x38): its
    mBlitPartySprPose(h, fb, charId & 7, CtMenuSprShown7(), 0x1C, CtRomByte(h->rom, 0x400000L, (long)(0x2BB1A)), 0);   //   own animation (the cast's)
  (void)castPose;
  mTechTabs(fb, tab);
  for (int k = 0; k < 3; k++) {                                    // C2/BEDC: the party in the list's window
    CtMenuPanel p;
    if (!CtMenuPanelData(h->mem, k, &p)) continue;
    if (shown) { p.hp = shown[k][0]; p.mp = shown[k][1]; }
    mCharPanel(h, fb, MP_X + 112, 48 + 32 * k, &p, 8, 0);
  }
  if (h->rom && h->romLen > 0x2BF2F + 6)                           // the sprites, the OAM's order (C2/F657: the lowest
    for (int c = 6; c >= 0; c--) for (int k = 0; k < 3; k++) {     //   character id on top, as the Item overlay's)
      CtMenuPanel p;
      if (!CtMenuPanelData(h->mem, k, &p) || p.charId != c) continue;
      int w = CtRomByte(h->rom, 0x400000L, (long)(0x2BF2F + 2 * k)) | (CtRomByte(h->rom, 0x400000L, (long)(0x2BF30 + 2 * k)) << 8);
      mBlitPartySpr(h, fb, p.charId, (w >> 8) & 0xFF, w & 0xFF, 0);
    }
  mSprRowsOn = NULL;
  if (tgt >= 0 && tgt < 3 && h->rom && h->romLen > 0x3FB7A6L + 14 * 6)
    mHandCursor(h, fb, CtRomByte(h->rom, 0x400000L, (long)(0x3FB7A6L + (8 + tgt) * 6)), CtRomByte(h->rom, 0x400000L, (long)(0x3FB7A6L + (8 + tgt) * 6 + 1)));
  if (popCurve >= 0 && popAmt && h->rom && h->romLen > 0x3FCEBA + 0x60) {   // C2/9016 at each anchor
    int dy = CtRomByte(h->rom, 0x400000L, (long)(0x3FCEBA + popCurve));
    for (int k = 0; k < 3; k++) {
      int amt = popAmt[k][popPool == 2 ? 1 : 0];
      if (amt < 0) continue;
      int w = CtRomByte(h->rom, 0x400000L, (long)(0x2BF2F + 2 * k)) | (CtRomByte(h->rom, 0x400000L, (long)(0x2BF30 + 2 * k)) << 8);
      mItemPopDigits(h, fb, amt, popPool == 2 ? 1 : 3, (w >> 8) & 0xFF, (w & 0xFF) - dy, 0x3FCB9CL);   // C2/8F55's
    }
  }
  if (barN > 0 && barId >= 0 && barId < (int)(sizeof ctTechDesc / sizeof ctTechDesc[0])) {   // the bar, as the list's
    char line[40]; int k = 0;
    for (const char* p = ctTechDesc[barId]; *p && k < barN && k < (int)sizeof line - 1; p++) line[k++] = *p;
    line[k] = 0;
    if (line[0]) mBarVwf(h, fb, line, barX, 180, ctLoaderVwfTone);
  }
}

// (the Config screen (menu screen 4) and its toggle machine: menu_config.c)

