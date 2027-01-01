// The X menu's phase 2 in the field host (field_menu.h). Moved out of field.c unchanged (docs/ROADMAP.md D8).
#include "rom_tables.h"
#include "rom_verify.h"
#include "romview.h"     // the ROM's small tables in ct_assets.dat (CT_ASSET_TABLE)
#include "SDL.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <limits.h>
#include <time.h>
#include <math.h>
#ifdef __APPLE__
#endif
#include "lz.h"          // ct_lz_load_cost: the ROM's cost of a location load
#include "ct_vm.h"
#include "battle.h"      // the battle module (the op 0xD8 handoff)
#include "objslot.h"     // FD/E292, FD/E39C: the location's colour animation records
#include "settings.h"    // player options (ct_settings.ini)
#include "touchpad.h"    // on-screen gamepad (on by default on Android only)
#ifdef __ANDROID__
#endif
#include "present.h"     // window and render backend
#include "tileanim.h"    // FD/DE98, FD/E022: animated BG tiles
#ifdef CT_DATAFREE
#endif
#include "oam.h"            // CtActorScreenCoords
#include "menu.h"
#include "menu_cost.h"         // the menu open's NMI-off stretch, priced
#include "field_cost.h"        // the reload after a menu close, priced (C0/01A5, C0/286C)
#include "title_intro.h"        // the X-button menu entry (C0/192F -> C2/8000 mode 1)
#include "audio.h"       // sound: driver upload, $2140-43 ports
#include "wipe.h"        // window wipe C3/01E4, C3/02DD; overworld window object C6/E241
#include "seq_gwarp.h"   // the gate warp (op 0xFF $80-$8F, bank $FD)
#include "seq_race.h"    // the race (entry 0, `FF 00` / `FF 09`): logic
#include "seq_pic.h"     // the race's picture (src/core/stages/seq_racepic.c)
#include "host_text.h"
#include "field_host.h"
#include "host_world.h"
#include "field_canvas.h"  // the compositor's surface the other drawers plot through
#include "battle_draw.h"   // the battle's picture (src/render/battle_draw.c)
#include "move.h"        // CtPlayerAnimSelect, the lead's facing/anim (C0/9E84)
#include "world.h"       // the overworld engine
#include "field_window.h"
#include "menu_sfx.h"
#include "door_chest.h"
#include "timing_rule.h"
#include "field_collide.h"
#include "field_sprite.h"
#include "field_tilecopy.h"
#include "field_load.h"
#include "field_battle.h"
#include "field_pad.h"
#include "menu_tilebuf.h"
#include "field_lock.h"
#include "field_main.h"
#include "tables/ct_charbase.h"
#include "field_menu.h"   // (the field_*.c files: field.c split up, docs/ROADMAP.md D8)
#include "menu_ram.h"
#include "bank7f_ram.h"
#include "battle_ram.h"

// The pictures of the Equip/Status screen (C2/9C29), one a frame: the draw and the frame's own steps around it pick the same.
static CtFrameEquipView equipView(const FieldMain* fm) {
  if (fm->menu.statSub == 0 && fm->menu.memSlide > 0) return CT_EQUIP_MEMBER_SLIDE;
  // (C2/A71E's setup frame still shows the select: its boxes are off-screen)
  if (fm->menu.statSub == 0 || fm->menu.eqSlide == 0) return CT_EQUIP_SELECT;
  if (fm->menu.statSub == 1 && fm->menu.eqSlide > 0 && fm->menu.eqSlide < 24) return CT_EQUIP_ENTRY;
  if (fm->menu.statSub == 1 && fm->menu.eqExit >= 2) return CT_EQUIP_EXIT;
  return fm->menu.statSub == 2 ? CT_EQUIP_LIST : CT_EQUIP_GEAR;
}
// The lines the candidate list has climbed: CT_MENU_EQ_LIST_RISE_PX = settled.
static int equipListRise(const FieldMain* fm) {
  if (fm->menu.eqListFall > 0 && fm->menu.eqListFall < CT_MENU_EQ_LIST_RISE_PX) return fm->menu.eqListFall;   // C2/A697
  if (fm->menu.eqListRise > 0) return fm->menu.eqListRise;             // C2/A4AF
  return CT_MENU_EQ_LIST_RISE_PX;
}

// The menu frame's own step before its picture: the TIME cells (C2/F28D writes them, or the last ones stay).
static void fieldMenuDrawBegin(FieldMain* fm, const CtMenuHost* mh) {
  if (fm->menu.screen == 0 && (fm->menu.ribbonWait > 0 ? fm->menu.hover.opt : fm->menu.opt) <= 0)
    CtMenuClockCells(mh->mem, fm->menu.clockKept);
  else if (fm->menu.screen == 1) {
    const CtFrameEquipView view = equipView(fm);
    if (view == CT_EQUIP_SELECT)                                 // no C2/A22F: the build C2/9C31, the A frame C2/9C4C,
      CtMenuClockCells(mh->mem, fm->menu.clockKept || fm->menu.eqExit == 26 || fm->menu.eqSlide == 0);   // C2/A2CD's landing
    else if (view == CT_EQUIP_MEMBER_SLIDE || view == CT_EQUIP_ENTRY || view == CT_EQUIP_EXIT) CtMenuClockCells(mh->mem, 1);
  }
}

// ...and after it: the one-frame holds this picture used up, the host the exchange's close redraws with, and the
// signatures the checks read.
static void fieldMenuDrawDone(FieldMain* fm, const CtMenuHost* mh) {
  if (fm->menu.screen == 0x0E) {
    // the composed list's signature, on the first frame each cursor row is drawn (the undimmed picture;
    // the hash catches the row geometry, a per-scanline scroll)
    const int row = fm->menu.ldrPlus.heldRow ? fm->menu.ldrPlus.heldRow - 1 : fm->menu.ldrCur;
    if (fm->selftest && fm->ldrShot != row) { fm->ldrShot = row;
      uint32_t lf = 2166136261u;
      for (size_t k = 0; k < (size_t)CAMW * CAMH * 3; k++) lf = (lf ^ fm->fb[k]) * 16777619u;
      printf("loader: row %d drawn %dx%d fnv32=%08X\n", row, CAMW, CAMH, lf); }
  }
  else if (fm->menu.screen == 0) fm->menu.clockKept = 0;
  else if (fm->menu.screen == 1) {
    const CtFrameEquipView view = equipView(fm);
    if (view == CT_EQUIP_SELECT) fm->menu.clockKept = 0;
    else if (view == CT_EQUIP_LIST && equipListRise(fm) == CT_MENU_EQ_LIST_RISE_PX) fm->menu.eqListFresh = 0;
    else if (view == CT_EQUIP_GEAR) fm->menu.eqRowsHold = 0;
  }
  else if (fm->menu.screen == 0x07 && fm->menu.exchOn) fm->menu.exchDrawn = 1;   // (the close's fade redraws it)
  else if (fm->menu.screen == 5) {
    uint8_t fp9[9]; CtMenuFormPanels(fm->s7, fm->glb, fp9);
    // The Form screen's layout, printed whenever it changes: C2/CD2B's compacted panel array (value = the
    // roster slot, position = the count of occupied slots so far) and, per panel row, the character shown
    // and whether C2/CC4F dims it (entry & 0xC0: locked or empty). A leading empty active slot (field-VM
    // op 0xD6, C0/3A07, makes one) separates the compacted list from an index-aligned one.
    if (getenv("CT_MENUSFX")) {
      char line[256]; int n = 0;
      n += snprintf(line + n, sizeof line - n, "party=%02X%02X%02X lock=%02X panels=%02X%02X%02X rows=",
                    fm->s7[BR_PARTY_CHAR_ID], fm->s7[BR_PARTY_CHAR_ID + 1], fm->s7[BR_PARTY_CHAR_ID + 2], fm->glb ? fm->glb[B7_PARTY_LOCKED] : 0, fp9[0], fp9[1], fp9[2]);
      for (int r = 0; r < 3; r++) {
        if (fp9[r] & 0x80) { n += snprintf(line + n, sizeof line - n, "%s-:empty", r ? "," : ""); continue; }
        n += snprintf(line + n, sizeof line - n, "%sslot%d:%s:%s", r ? "," : "", fp9[r] & 0x3F,
                      CtNewGameName(fm->s7[BR_PARTY_CHAR_ID + (fp9[r] & 0x3F)] & 7), (fp9[r] & 0x40) ? "dim" : "bright");
      }
      int tx, fy0, fy1, fy2, cx;
      CtMenuFormGeom(0, &tx, &fy0, &cx); CtMenuFormGeom(1, NULL, &fy1, NULL);
      CtMenuFormGeom(2, NULL, &fy2, NULL);
      // The composed frame's hash rides along so the line grades the pixels too. The string alone is
      // the change key, so a cursor move by itself does not print a line.
      uint32_t ffnv = 2166136261u;
      for (size_t i = 0; i < (size_t)CAMW * CAMH * 3; i++) ffnv = (ffnv ^ fm->fb[i]) * 16777619u;
      n += snprintf(line + n, sizeof line - n, " textx=%d feetY=%d,%d,%d cx=%d", tx, fy0, fy1, fy2, cx);
      // Where each standing sprite lands: the assembly frame the host composed, its crop and the
      // centre/feet anchor, against boxes taken from oracle --peek captures (see menu.c).
      n += snprintf(line + n, sizeof line - n, " spr=");
      for (int r = 0; r < 3; r++) {
        if (fp9[r] & 0x80) { n += snprintf(line + n, sizeof line - n, "%s-", r ? "," : ""); continue; }
        int cid = fm->s7[BR_PARTY_CHAR_ID + (fp9[r] & 0x3F)] & 7, fy, fx, a0, a1, b0, b1;
        CtMenuFormGeom(r, NULL, &fy, &fx);
        if (CtMenuSprBox(mh, cid, fx, fy, &a0, &a1, &b0, &b1))
          n += snprintf(line + n, sizeof line - n, "%s%s:%d..%d,%d..%d", r ? "," : "",
                        CtNewGameName(cid), a0, a1, b0, b1);
        else n += snprintf(line + n, sizeof line - n, "%s%s:none", r ? "," : "", CtNewGameName(cid));
      }
      if (strcmp(line, g_mnFormLine)) {
        snprintf(g_mnFormLine, sizeof g_mnFormLine, "%s", line);
        printf("menuformlayout: %s fnv=%08X\n", line, ffnv);
      }
    } }
}

// The host the menu's screens are filled and drawn with: the WRAM image, the cart's SRAM, the text and the art.
void fieldMenuHost(FieldMain* fm, CtMenuHost* mh) {
  // The Save screen draws its slot titles and era caption in the variable-width font (C2/D296 /
  // C2/D3AD -> C2/F90C -> the C2/5DC4 glyph emitter): the advance is the byte at C2/60E6 + (code - 0xA0)
  // (25E21-25E27), over the 24-byte 12-px glyphs at C2/2060 + code*24. CT_ASSET_FONT's first 64 width
  // bytes are that table. fieldLoaderHost (the boot Load screen) sets the same two hooks.
  memset(mh, 0, sizeof *mh);
  mh->vwfWidth = mVwfWidth; mh->vwfDraw = mVwfDraw;
  mh->mem = fm->s7; mh->drawWin = NULL; mh->drawGlyph = drawMenuGlyph;   // chrome = the BG2
  mh->menuFont2bpp = menuFontC2;                        // C2/968D's font for the menu's own palette rows (BG1 red, dim red)
  mh->drawGlyphDim = drawMenuGlyphDim; mh->drawGlyphDim2 = drawMenuGlyphDim2;   //   tilemap (CtMenuChrome), not
  mh->drawGlyphYellow = drawMenuGlyphYellow;                        //   the reused field-dialogue window;
  mh->drawGlyphCyan = drawMenuGlyphCyan;                            //   (the equip preview's "raised")
  mh->drawGlyphSave = drawMenuGlyphSave;                            //   Save-screen text (CGRAM pal4, 231)
                                                                  //   yellow = field-usable item names
  int leadId = fm->s7[BR_PARTY_CHAR_ID] & 7;
  // The portrait follows the viewed character: the lead on the ribbon/Item screens, else the
  // char-select slot's, else the detail character (so it matches the sheet shown).
  int portChar = leadId, portOk = !(fm->s7[BR_PARTY_CHAR_ID] & 0x80);
  if (fm->menu.screen == 1 || fm->menu.screen == 3) {            // Equip/Status + Tech: portrait follows the picker
    if (fm->menu.statSub == 0) { portChar = fm->s7[BR_PARTY_CHAR_ID + fm->menu.statSlot] & 7; portOk = !(fm->s7[BR_PARTY_CHAR_ID + fm->menu.statSlot] & 0x80); }
    else                  { portChar = fm->menu.statChar & 7;              portOk = 1; }
  }
  if (fm->menu.screen == 5) {                               // Form: portrait follows the exchange cursor
    uint8_t fpp[9]; CtMenuFormPanels(fm->s7, fm->glb, fpp);     //   panel, whose entry is the roster slot
    int fs = fpp[fm->menu.formSlot] & 0x3F;                  //   (compacted -- C2/CD2B, not index-aligned)
    portChar = fm->s7[BR_PARTY_CHAR_ID + fs] & 7; portOk = !(fpp[fm->menu.formSlot] & 0x80) && !(fm->s7[BR_PARTY_CHAR_ID + fs] & 0x80);
  }
  mh->portrait = (portOk && portChar < 7) ? nsPortrait[portChar] : NULL;
  mh->nameMsg = nsMsg; mh->namePortrait = nsPortrait;
  mh->arrowTri = nsTri;                                 // ribbon selection arrow = ROM $FF/9D70 (reused)
  mh->handCursor = nsHand;                              // party-panel selection hand = ROM $FF/9CF0 (reused)
  for (int c = 0; c < 7; c++) mh->partySpr[c] = mnPartySpr[c];   // the seven standing sprites
  for (int c = 0; c < 7; c++) {                                 // + the animator's two hooks:
    mh->spriteAnim[c] = mnSprAnim[c];                            //   the ROM's own pose/delay
    mh->spriteAnimLen[c] = mnSprAnimLen[c];                      //   tables (see menu.h)
  }
  mh->partySprFrame = mnPartySprFrame;                           //   compose an arbitrary frame
  mnAssets = &fm->assets; mh->anySprFrame = mnAnySprFrame;            //   ...and any sprite's (C2/F422's blocks)
  { long rl = 0; mh->rom = CtBattleRom(&rl); mh->romLen = rl; }   // $CC item-name table (CT_ROM); NULL ok
  mh->windows = (CtFrameMenuWindows){ .colour = fm->menu.winColour, .dim = fm->menu.winDim };   // what the last C2/C511 and C2/A0E7 left
  mh->weapons = &fm->menu.weapons;
  mh->glb = fm->glb;                                        // $7F -- the Form panel array reads $01DF
  mh->sram = fm->menu.saveRowsHold > 0 ? fm->menu.saveShowSram : fieldSram(); mh->sramLen = CT_SRAM_BYTES;   // the cart's 8 KB
  mh->sramPanel = fm->menu.savePanelHold > 0 ? fm->menu.saveShowSram : NULL;   //   (after a save: the rows / panel a save behind),
                                                       //   so a slot the player has
                                                       //   saved reads back through the FF/F9C4 gate
}

// The ribbon as it stands now.
static CtMenuRibbonState ribbonState(const FieldMain* fm) {
  const uint8_t* m = fm->s7;
  return (CtMenuRibbonState){
    .opt = fm->menu.opt,
    .memberRow = fm->menu.stat0412, .memberScroll = m[MR_EQUIP_MEMBER_SCROLL],
    // $0416 is kept across visits; C2/9A4D zeroes it on a ribbon move unless $0D88, the cursor memory, is set
    .itemScroll = m[MR_ITEM_LIST_SCROLL] <= 232 ? m[MR_ITEM_LIST_SCROLL] : 0, .itemNoRows = m[MR_BAG_CONFISCATED],
    // $0418: 0 after a ribbon move (C2/9A5C), the screen's last tab after its B (C2/9B71 -> C2/B960 redraws no tab)
    .techTab = m[MR_TECH_TAB] < 3 ? m[MR_TECH_TAB] : 0, .techScroll = m[MR_TECH_MEMBER_SCROLL],
    .savePanel = fm->menu.saveHoverPanel };
}

// The menu's phase 2 (the mode-1 main screen, the module-owned frame): moved out of fieldMenuPhaseFrame unchanged (D8).
void fieldMenuShellFrame(FieldMain* fm) {
  fm->menu.t++;
  // C2/83D0's fade-in step: $0D10 = 2 at P+2, +2 a frame, 15 lands at P+9 without a yield (menu_shell_timing.md
  // sec. 2.4), stepped by C2/83B2's task: C2/83BD `LDA #02 / JSR C2/83D0`, whose step is $0D20, C2/83D0's variable,
  // one for every caller. A C2/83CA running beside the task (the selector's confirm, C2/E264: its kill mask $74
  // spares slot 0) stores FE there, and the task steps -2 with it until one of them reaches 0 (four a frame).
  if (fm->menu.shellF >= fm->menu.shellP + 2 && fm->menu.fadeLive) {
    int v = fm->menu.bri + (fm->menu.nameOut ? -2 : 2);
    if (v >= 15) { fm->menu.bri = 15; fm->menu.fadeLive = 0; }          // 283EE CMP #0F / BCS: 15, and the task ends
    else if (v <= 0) { fm->menu.bri = 0; fm->menu.fadeLive = 0; }       // 283EA BEQ / BMI
    else fm->menu.bri = v;
  }
  // P+1 = the screen's first input call: C2/E984 `LDA $68 / CMP $0D17 / STA $0D17 / BNE` skips the A/B/L/R
  // build on a new substate's first call (the d-pad, C2/E9E2, is not gated) -- an A or B edge here is lost.
  fm->menu.shellFirst = (fm->menu.shellF == fm->menu.shellP + 1);
  // C2/845E-8463 -- the mode-3 NMI drains the throttle once per frame for as long as the shell
  // is up -- every screen of it, the ATB selector and the naming keyboard (screen $0D) included;
  // without this the first blip would arm $0D76 = 3 and the menu would go silent for good.
  // Not in menuPhase 1 -- the C0/1943 fade runs before the mode-3 shell exists.
  fieldMenuSfxTick(fm->s7);
  fm->menu.closeReq = 0;
  fieldMenuInput(fm);   // the menu's input: the ribbon and every screen's cursor.
  CtMenuHost mh;
  fieldMenuHost(fm, &mh);
  // The ribbon (screen 0) is self-contained (chrome + per-option preview + box + icons). Every
  // sub-screen lays its BG2 chrome (marble + panels) first, then draws its content on top (drawWin is
  // NULL, so no extra windows).
  { const char* mscr = getenv("CT_MENUSCREEN");       // test only: force a sub-screen for CT_MENUSHOT
    if (mscr) { fm->menu.screen = atoi(mscr); fm->menu.statSub = 0;
      if (fm->menu.screen == 2 && !fm->menu.sbTask) { fm->menu.sbTask = 1; fm->s7[MR_SCROLLBAR_HIDE] = 0;   // the build's C2/AE02 spawn
        fm->s7[MR_SCROLLBAR_X] = 0xE8; fm->s7[MR_SCROLLBAR_Y_BASE] = 0x50; fm->s7[MR_LIST_FIRST_CELL] = 0;              //   and C2/ADD0's seeds
        CtMenuListWindow(fm->s7, 0x0A, 0xF2, 0x6800); fm->s7[MR_SCROLLBAR_POS] = fm->s7[MR_ITEM_LIST_SCROLL]; }
      if (fm->menu.screen == 5 && !fm->s7[MR_SPRITE_ADVANCE_BUDGET]) { fm->s7[MR_SPRITE_ADVANCE_BUDGET] = 2;   // the Form tab builder's budget (C2/CA39)
                                            fm->menu.formAnimReq = 1; }   //   and the build's C2/CB74 JSR C2/C805
      fm->menu.statChar = fm->s7[BR_PARTY_CHAR_ID + fm->menu.statSlot] & 7;
      const char* msub = getenv("CT_MENUSUB"); if (msub) fm->menu.statSub = atoi(msub);   // 1 = detail/Equip
      if (fm->menu.screen == 1)                          // the force skips the A-handler that builds the
        fm->menu.eqCount = menuEqCandidates(fm->s7, fm->menu.equipSlot, fm->menu.statChar,   // candidate list, so
                                            fm->menu.eqCand, fm->menu.eqCnt);            // both gear substates
      { const char* mec = getenv("CT_EQUIPCELL"); if (mec) fm->menu.eqCell = atoi(mec); }  // would render empty
      if (fm->menu.screen == 5) {                         // Form: the force skips the A-handler, so
        fm->menu.formPick = -1;                           //   run C2/C649's own entry scan here, or
        fm->menu.formSlot = CtMenuFormEntryCell(fm->s7, fm->glb); //   the hand sits on a panel the ROM would
        const char* mfs = getenv("CT_FORMSLOT");     //   have skipped (locked/empty, & 0xC0).
        const char* mfp = getenv("CT_FORMPICK");     //   test: the picked cell (C2/C973 anim 0x0B)
        if (mfs) fm->menu.formSlot = atoi(mfs);
        if (mfp) fm->menu.formPick = atoi(mfp);
      }
      { const char* msp2 = getenv("CT_SAVEPROMPT");  // test: raise screen 6's overwrite prompt
        if (msp2) fm->menu.savePrompt = atoi(msp2); }     //   ($54 = 3 Yes / 4 No)
    } }
  // ---- Menu sprite animator (C2/F643's task): one tick per menu frame over all seven blocks; only the Form
  // screen asks anyone to move (C2/C973).
  if (fm->menu.t <= 1 && !fm->menu.sprBuiltAtP) CtMenuSprReset(&mh);   // the blocks are (re)built on menu open (or at P, above)
  if (fm->menu.t <= 1) CtMenuWeaponPal(&mh, 0, &fm->menu.weapons);                   // the init: colours 13-15 black until a screen's C2/F5A7
  // ...and the exchange (screen 7): C2/C7AC runs the Form's build C2/CAF3, whose C2/CB0A is `JSR C2/F5A7`. MEASURED on the
  // rule's cartridge, playthrough leg 158 (the exchange before the Lavos shell, f34651 / f34683: `$95BA`-`$95BF` and
  // `$95DA`-`$95DF` by C2/F5DC): Crono's pose on f34773 shows colour 13 of his OBJ palette, CGRAM 9D = 7FFF (his
  // weapon's D1:4B00 + 6 * CD:6CEC[0B]); the port drew it black (1 px).
  else if (fm->menu.screen == 2 || fm->menu.screen == 3 || fm->menu.screen == 5 || fm->menu.screen == 7) CtMenuWeaponPal(&mh, 1, &fm->menu.weapons);   // C2/AE0A, B8EF, CA21 / CB0A
  if (fm->menu.screen == 3 && fm->menu.statSub >= 1) CtMenuSprBlock7(&mh, fm->menu.statChar);   // C2/BA09: the caster's copy
  if (fm->menu.screen == 5) {
    if (fm->menu.formAnimReq > 0) CtMenuSprFormAnims(&mh, fm->menu.formSlot, fm->menu.formPick);
    else if (fm->menu.formAnimReq < 0) CtMenuSprFormAnims(&mh, -1, -1);
    fm->menu.formAnimReq = 0;
  }
  else if (fm->menu.screen == 0x07 && fm->menu.exchOn) {         // C2/C973 from C2/C805 (cursor $0F0D, pick $0F00); C2/C6F7 clears
    if (fm->menu.formAnimReq > 0) CtMenuSprFormAnims(&mh, fm->s7[MR_FORM_CURSOR_ENTRY],   // ($40 with nobody to exchange, C2/C823: C2/C998 reads $29C0)
                                                fm->s7[MR_FORM_PICK_FIRST] < 0x80 ? fm->s7[MR_FORM_PICK_FIRST] : -1);
    else if (fm->menu.formAnimReq < 0) CtMenuSprFormAnims(&mh, -1, -1);
    fm->menu.formAnimReq = 0;
  }
  else if (fm->menu.screen == 0x0C)                         // the shop: $1811 as C2/DD7C / C2/D605 left it
    for (int c = 0; c < 7; c++) CtMenuSprRequest(c, menuShop.anim[c]);
  // The Item overlay's requests stand as its builds left them (C2/AFED's B032 at the build and C2/B34F's rebuild; no
  // frame resets them in the ROM), and so do the Tech overlay's (C2/BEDC's BF22). Elsewhere the port still puts
  // everyone still each frame: bank C2's other writers of `$1811` -- C2/FF3E, ... -- are not modelled, and the
  // Form's and the shop's are above.
  else if (fm->menu.screen == 3 && fm->menu.statSub == 2) { }      // the Tech overlay's stand as C2/BEDC left them
  else if (fm->menu.itemTgt < 0) CtMenuSprFormAnims(&mh, -1, -1);
  CtMenuSprTick(&mh);
  // --menutest: the animating member's pose, frame by frame, run-length encoded, so the timing is
  // checked too (C2/F750's second `DEC $13` is the difference between a 7- and an 8-frame pose).
  if (fm->menuTest && fm->menu.screen == 5 && fm->menu.t >= 1 && fm->menu.t <= CT_MSPRSEQ_N) {
    uint8_t fp8[9]; CtMenuFormPanels(fm->s7, fm->glb, fp8);
    int rs = fp8[fm->menu.formSlot] & 0x3F, cc = fm->s7[BR_PARTY_CHAR_ID + rs] & 7;
    fm->mtSprChar = cc; fm->mtSprSeq[fm->menu.t - 1] = (uint8_t)CtMenuSprPose(&mh, cc);
  }
  if (fm->menuTest && fm->menu.t == CT_MSPRSEQ_N && fm->mtSprChar >= 0) {
    char sq[256]; int sn = 0;
    for (int i = 0; i < CT_MSPRSEQ_N; ) {
      int j = i; while (j < CT_MSPRSEQ_N && fm->mtSprSeq[j] == fm->mtSprSeq[i]) j++;
      sn += snprintf(sq + sn, sizeof sq - sn, "%s%02X*%d", i ? "," : "", fm->mtSprSeq[i], j - i);
      i = j;
    }
    printf("menuspr: char=%d seq=%s\n", fm->mtSprChar, sq);
  }
  fieldMenuDrawBegin(fm, &mh);
  fieldMenuScreenDraw(fm, &mh);
  fieldMenuDrawDone(fm, &mh);
  if (fm->menu.saveRowsHold > 0) fm->menu.saveRowsHold--;        // the frames C2/CF37's yields keep the old picture (above)
  if (fm->menu.savePanelHold > 0) fm->menu.savePanelHold--;
  if (fm->menu.savePromptHold > 0) fm->menu.savePromptHold--;
  // Debug: CT_MENUSHOT=<out.raw> dumps the composed menu frame ([u32 w][u32 h][RGB], fb.py format)
  // at menu frame CT_MENUSHOT_AT (default 20), for comparison with the oracle's menu captures.
  { const char* msp = getenv("CT_MENUSHOT");
    if (msp && fm->menu.t == (getenv("CT_MENUSHOT_AT") ? atoi(getenv("CT_MENUSHOT_AT")) : 20)) {
      FILE* of = fopen(msp, "wb");
      if (of) { uint32_t wh[2] = { (uint32_t)CAMW, (uint32_t)CAMH };
                fwrite(wh, 4, 2, of); fwrite(fm->fb, (size_t)CAMW * CAMH * 3, 1, of); fclose(of);
                printf("menushot: f%d screen=%d opt=%d -> %s\n", fm->frameNo, fm->menu.screen, fm->menu.opt, msp); } } }
  // Debug/check: CT_MENUGEOM=1 profiles the composed equip frame with two scans matched against the oracle's
  // renders: `rules` (the horizontal chrome edges in x118..132) and `rows` (the first scanline of every text band
  // in the left box, x22..112, y64..176). disasm/notes/menu2_equip_change.md F.3.
  { const char* mg = getenv("CT_MENUGEOM");
    if (mg && fm->menu.screen == 1 && fm->menu.t == (getenv("CT_MENUGEOM_AT") ? atoi(getenv("CT_MENUGEOM_AT")) : 20)) {
      char rl[256]; int rn = 0; rl[0] = 0;
      int prev = -1;
      for (int y = 18; y < 212; y++) {                 // a bright edge = the mean jumps vs the row above
        int s = 0; for (int x = 118; x < 133; x++) { const uint8_t* p = fm->fb + ((size_t)y * CAMW + x) * 3;
                                                     s += p[0] + p[1] + p[2]; }
        s /= 15;
        if (prev >= 0 && s - prev > 60 && rn < 200) rn += snprintf(rl + rn, sizeof rl - rn, "%s%d", rn ? "," : "", y);
        prev = s;
      }
      char rw[128]; int wn = 0; int run = 0; rw[0] = 0;
      for (int y = 64; y < 176; y++) {
        int c = 0; for (int x = 22; x < 113; x++) { const uint8_t* p = fm->fb + ((size_t)y * CAMW + x) * 3;
                                                   if (p[0] + p[1] + p[2] > 560) c++; }
        if (c > 3) { if (!run && wn < 100) wn += snprintf(rw + wn, sizeof rw - wn, "%s%d", wn ? "," : "", y); run = 1; }
        else run = 0;
      }
      printf("menuequipgeom: sub=%d slot=%d cand=%d rules=%s rows=%s\n",
             fm->menu.statSub, fm->menu.equipSlot, fm->menu.eqCount, rl, rw); } }
  if (fm->menuTest && fm->menu.t == 20) {                       // settled menu frame: capture + assert the data
    CtMenuPanel P[3]; char dat[192]; int dn = 0;
    fm->mtNp = 0; dat[0] = 0;
    for (int sl = 0; sl < 3; sl++)
      if (CtMenuPanelData(fm->s7, sl, &P[fm->mtNp])) {
        dn += snprintf(dat + dn, sizeof dat - dn, "%s%s LV%d HP %d/%d MP %d/%d", fm->mtNp ? "; " : "",
                       P[fm->mtNp].name, P[fm->mtNp].lv, P[fm->mtNp].hp, P[fm->mtNp].hpMax, P[fm->mtNp].mp, P[fm->mtNp].mpMax);
        fm->mtNp++;
      }
    fm->mtFnv = 2166136261u;
    for (size_t i = 0; i < (size_t)CAMW * CAMH * 3; i++) fm->mtFnv = (fm->mtFnv ^ fm->fb[i]) * 16777619u;
    int hh = fm->s7[MR_PLAY_CLOCK_HOUR_TENS] * 10 + fm->s7[MR_PLAY_CLOCK_HOUR_UNITS], mm2 = fm->s7[MR_PLAY_CLOCK_MINUTE_TENS] * 10 + fm->s7[MR_PLAY_CLOCK_MINUTE_UNITS];
    int gold = fm->s7[BR_GOLD] | (fm->s7[BR_GOLD + 1] << 8) | (fm->s7[BR_GOLD + 2] << 16);
    printf("menutest: menu f%d panels=%d [%s] time %02d:%02d gold %d fnv32=%08X\n",
           fm->frameNo, fm->mtNp, dat, hh, mm2, gold, fm->mtFnv);
    {                                                  // ribbon navigation self-check (pure logic,
      // no SDL): drive CtMenuRibbonStep and assert the mod-6 wrap the ROM's C2/E9E5 mover produces.
      int o = 0, seqR[6];
      for (int j = 0; j < 6; j++) { o = CtMenuRibbonStep(o, +1); seqR[j] = o; }   // R x6 = 1,2,3,4,5,0
      int cyc = (seqR[0]==1 && seqR[1]==2 && seqR[2]==3 && seqR[3]==4 && seqR[4]==5 && seqR[5]==0);
      int lw = CtMenuRibbonStep(0, -1);                 // Left from opt0 wraps -> 5
      int ud = CtMenuRibbonStep(3,  0);                 // Up/Down do nothing -> unchanged (3)
      int o2 = 0;                                       // R,R,R then L,L from opt0 -> 3 -> 1
      o2 = CtMenuRibbonStep(o2,+1); o2 = CtMenuRibbonStep(o2,+1); o2 = CtMenuRibbonStep(o2,+1);
      o2 = CtMenuRibbonStep(o2,-1); o2 = CtMenuRibbonStep(o2,-1);
      printf("menuribbon: R-cycle=%d,%d,%d,%d,%d,%d L(0)=%d UD(3)=%d optRRRLL=%d %s\n",
             seqR[0],seqR[1],seqR[2],seqR[3],seqR[4],seqR[5], lw, ud, o2,
             (cyc && lw == 5 && ud == 3 && o2 == 1) ? "PASS" : "FAIL");
    }
    if (fm->shot) {                                        // --menutest <wram> --selftest out.raw: dump the
      FILE* fp = fopen(fm->shot, "wb");                    // composed menu frame for visual layout checks
      if (fp) { uint32_t w2 = CAMW, h2 = CAMH; fwrite(&w2, 4, 1, fp); fwrite(&h2, 4, 1, fp);
                fwrite(fm->fb, (size_t)CAMW * CAMH * 3, 1, fp); fclose(fp); }
    }
    // the pinned oracle panel values (m1_gato_menu / gato_t0 capture; menu_entry.md sec. 1)
    fm->mtHp[0] = fm->mtNp > 0 ? P[0].hp : 0; fm->mtHp[1] = fm->mtNp > 0 ? P[0].hpMax : 0;
    fm->mtHp[2] = fm->mtNp > 1 ? P[1].hp : 0; fm->mtHp[3] = fm->mtNp > 1 ? P[1].hpMax : 0;
    fm->mtDataOk = (fm->mtNp == 2
                && P[0].lv == 1 && P[0].hp == 70 && P[0].hpMax == 70 && P[0].mp == 8 && P[0].mpMax == 8
                && P[1].lv == 1 && P[1].hp == 65 && P[1].hpMax == 65 && P[1].mp == 12 && P[1].mpMax == 12
                && hh == 8 && mm2 == 28 && gold == 400);
    // (do not close here: the ribbon canary is captured; the Item screen is driven below)
  }
  if (fm->menuTest) {
    fieldMenuTestFrame(fm, &mh, &fm->menu.closeReq);   // the --menutest drive's frame (moved out of main() unchanged, D8; mh / fm->menu.closeReq by pointer)
  }
  // The picture: the $0D10 this frame's logic leaves for the NMI (C2/8455-845B), shown with the rest of the
  // frame's uploads: black through P+1, then 2, 4 .. 14, 15 over P+2..P+9 (sec. 2.4).
  // C2/82B2 (a close this frame) kills every task, so the image freezes (the OAM is unchanged up to the RTL,
  // sec. 3.1); then C2/834D and C2/83CA's fade-out, -2 a frame from what the fade-in reached.
  if (fm->menu.closeReq) memcpy(fm->menuFrozen, fm->fb, (size_t)CAMW * CAMH * 3);   // the undimmed image
  if (fm->menu.closeReq) {
    fm->menu.bri = (fm->menu.bri - 2 < 0) ? 0 : fm->menu.bri - 2;    // C2/83DA .. the first step lands on the B frame itself
    fm->menu.phase = 4; fm->menu.t = 0;
  }
  // The level as drawn is the frame's screen part (frame.h CtFrameScreen): filled here, applied from it.
  g_frameScreen = (CtFrameScreen){ .level = fm->menu.bri, .levelOver = 15, .over = 0, .blankFrom = CAMH, .motLevel = fm->menu.bri };
  { const CtFrameScreen* scr = &g_frameScreen;
    if (scr->level < 15) {
      if (scr->level <= 0) memset(fm->fb, 0, (size_t)CAMW * CAMH * 3);
      else for (size_t i = 0; i < (size_t)CAMW * CAMH * 3; i++) fm->fb[i] = (uint8_t)(fm->fb[i] * scr->level / 15);
    } }
  fm->s7[MR_INIDISP_SHADOW] = (uint8_t)fm->menu.bri;                       // $0D10, the shadow C2/83F5 writes (the NMI's INIDISP byte)
}

// The exchange (screen $07) into `fb`: the open screen's picture, and its close's fade over the live one.
void fieldMenuExchDraw(const FieldMain* fm, const CtMenuHost* mh, uint8_t* fb) {
  CtMenuExchState st = {
    .pickBlink = !(fm->s7[MR_HAND_BLINK_MASK] & 1),
    .waveNext = fm->menu.exchWaveP >= 0 && !((fm->frameNo + 1 - fm->menu.exchWaveP) & 1) &&
                fm->menu.exchSong != 2 && !fm->menu.exchHold,                  // (the task's next step)
    .figure = fm->menu.exchFig };
  static CtFrameExchMenu f;                                // (26 KB)
  CtMenuExchFill(mh, &st, &f);
  CtMenuDrawExch(mh, fb, &f);
}

// The naming screen as its frame part. The hand is on the key ($0F08, $0F09): the cursor's $9380 / $9381 = $24 + 16 col,
// $53 + 16 row (C2/E267). The arrows' letter is C2/E34A's `LDA $0F06 / CMP #05 / BCC / LDA #04 / ASL x3 / ADC #9C / STA $0880 / STA
// $0884`: the edit index, but never past the last letter -- a full name ($0F06 = 5, C2/E341) keeps them over its fifth.
// Measured on the rule's cartridge, playthrough leg 130 (Magus's name, five letters typed), f9500 to f10800.
static void fieldNamingFill(const FieldMain* fm, CtFrameNaming* f) {
  f->windows = (CtFrameMenuWindows){ .colour = fm->menu.winColour, .dim = -1 };   // C2/983F: $2991 & 7 at the screen's init
  f->charId = fm->menu.nameId;
  memcpy(f->name, fm->menu.nmCt, sizeof f->name);
  f->letter = fm->menu.nmPos < 5 ? fm->menu.nmPos : 4;
  f->hand.on = 1; f->hand.x = 0x24 + fm->menu.nmCol * 16; f->hand.y = 0x53 + fm->menu.nmRow * 16;
  f->prompt = fm->menu.nmMsgShow;
}

// The load list's "Erase old save? Yes / No" ($68 = 3). Controller 2's Select + Start alone (C2/E61B `LDA $0420 / CMP #30`: held,
// no edge) with the cursor on a save opens it (C2/E891, the hand on Yes), before the list reads its own pad; controller 1
// answers (C2/E705). 1 = the list does not run in this frame. boot_loader.md sec. 5.
// The one-controller option (a mod, settings.h eraseOnePad): Select + Start alone for 60 frames, both pressed on this list, the
// cursor on a save. Another button stops the count until both are up again. 1 = ask now.
static int fieldLoaderOnePad(FieldMain* fm) {
  const uint16_t chord = PAD_SEL | PAD_ST, held = fm->padSerial & 0xFFF;
  if (held & ~chord) fm->menu.ldrHoldArm = 0;
  else if (!held) fm->menu.ldrHoldArm = 1;
  if (held != chord || !fm->menu.ldrHoldArm || fm->menu.ldrCur >= CT_MENU_SAVE_SLOTS) { fm->menu.ldrHold = 0; return 0; }
  if (++fm->menu.ldrHold < 60) return 0;
  fm->menu.ldrHold = fm->menu.ldrHoldArm = 0;
  return 1;
}
static uint8_t ldrBefore[CT_SRAM_BYTES];                   // the battery as it was before a Yes: what the picture still shows
static int fieldLoaderAsk(FieldMain* fm, int up, int down, int aNew, int bNew) {
  if (fm->menu.ldrAskEnd == 1) {                                // the frame after a Yes: C2/E906's yield is over
    fm->menu.ldrAskEnd = 2; fm->menu.ldrAsk = 0;                     // its rows (C2/E90C); the summary is the list's own next frame's
    fieldMenuSfx(fm->s7, 0x00);                            // C2/E73A
    return 1;
  }
  fm->menu.ldrAskEnd = 0;
  if (!fm->menu.ldrAsk) {
    const int onePad = CtSettingsGet()->eraseOnePad && fieldLoaderOnePad(fm);
    if (!onePad && (fm->s7[MR_PAD2_HELD + 1] != 0x30 || fm->menu.ldrCur >= CT_MENU_SAVE_SLOTS)) return 0;
    fieldMenuSfx(fm->s7, 0x00);                            // C2/E62C
    fm->menu.ldrAsk = onePad ? 5 : 4;
    return 1;
  }
  const int first = fm->s7[MR_NAV_SUBSTATE_SEEN] != 3, was = fm->menu.ldrAsk;
  fm->s7[MR_NAV_SUBSTATE_SEEN] = 3;
  if (up || down) fm->menu.ldrAsk = CtMenuLoaderNeighbour(was, down ? 2 : 3);   // C2/E9E5: the lowest bit of $F5
  if (first || !(aNew || bNew)) {
    if (fm->menu.ldrAsk != was) fieldMenuSfx(fm->s7, 0x00);     // C2/E715
    return 1;
  }
  const int yes = aNew && fm->menu.ldrAsk == 4;                 // C2/E70B BMI: A first, then B, which is No (C2/E719)
  if (!yes) { fm->menu.ldrAsk = 0; fieldMenuSfx(fm->s7, 0x00); return 1; }   // C2/E73A
  memcpy(ldrBefore, fieldSram(), sizeof ldrBefore);
  if (CtMenuLoaderErase(fieldSram(), CT_SRAM_BYTES, fm->menu.ldrCur)) {
    CtMenuHost lh; fieldLoaderHost(&lh);
    if (!CtMenuLoaderOccupancy(&lh, NULL)) fm->s7[MR_NAV_NODE + 6 * 3] = CT_LOADER_X_NEW;   // C2/E8DE, with the mark's 0
    fieldSramStore();                                      // (the battery)
    fm->menu.ldrAskEnd = 1;                                     // C2/E906: this frame's picture is still the prompt's
    if (fm->selftest) printf("loader: save %d erased (C2/E8B7)\n", fm->menu.ldrCur);
  }
  return 1;
}

// The ribbon: the selected option's own screen, live behind the floating command box (no cursor and no hand: it is not
// entered), then the box over it.
static void fieldMenuRibbonDraw(const CtMenuHost* mh, uint8_t* fb, const CtMenuRibbonState* s) {
  switch (s->opt) {
    case 0: {                                                      // Equip/Status: it follows the kept member
      const CtMenuEquipState st = { .view = CT_EQUIP_SELECT, .preview = 1, .row = s->memberRow,
                                    .memberScroll = s->memberScroll, .brightRow = s->memberRow };
      CtFrameEquipMenu f;
      CtMenuEquipFill(mh, &st, &f); CtMenuDrawEquip(mh, fb, &f); break; }
    case 1: {
      // Item: the list at its kept scroll. No rows while the bag is confiscated: C2/AD91-AD98 `LDA $0D7E / BNE` -> the
      // ribbon's Item builder (C2/AD50) skips the row builder C2/AE43, and the back-to-ribbon exit C2/ADC3 only restores
      // the bag (C2/9121), so the rows stay as C2/ADD0's emptied list left them (leg 125, the Blackbird).
      const CtMenuItemState st = { .preview = 1, .cell = -1, .picked = -1, .info = -1, .scroll = s->itemScroll, .noRows = s->itemNoRows };
      CtFrameItemMenu f;
      CtMenuItemFill(mh, &st, &f); CtMenuDrawItem(mh, fb, &f); break; }
    case 2: {                                                      // Tech: the party and the tabs alone
      const CtMenuTechState st = { .preview = 1, .row = -1, .selSlot = -1, .memberScroll = s->techScroll, .noList = 1, .tgt = -1,
                                   .colRow = -1, .pageTop = -1, .tab = s->techTab };
      CtFrameTechMenu f;
      CtMenuTechFill(mh, &st, &f); CtMenuDrawTech(mh, fb, &f); break; }
    case 3: {                                                      // Config: no bottom bar
      const CtMenuConfigState st = { .cell = -1, .nameN = -1, .valN = -1 };
      CtFrameConfigMenu f;
      CtMenuConfigFill(mh, &st, &f); CtMenuDrawConfig(mh, fb, &f); break; }
    case 4: {                                                      // Form: the entered screen is this and one hand
      const CtMenuFormState st = { .preview = 1, .cursor = -1, .picked = -1 };
      CtFrameFormMenu f;
      CtMenuFormFill(mh, &st, &f); CtMenuDrawForm(mh, fb, &f); break; }
    case 5: {                                                      // Save: every row bright
      const CtMenuSaveState st = { .cursor = -1, .hoverPanel = s->savePanel };
      CtFrameSaveMenu f;
      CtMenuSaveFill(mh, &st, &f); CtMenuDrawSave(mh, fb, &f); break; }
  }
  CtMenuDrawRibbon(fb, s->opt);
}

// fieldMenuShellFrame's draw of the open screen: the load list, the selector, the shop, the ribbon, Equip/Status,
// Item, Tech, Config, Exchange, Form, Save and the placeholders, over the host mh the frame set up. It reads and draws:
// what a frame of the menu leaves for the next one is fieldMenuDrawBegin's and fieldMenuDrawDone's.
void fieldMenuScreenDraw(const FieldMain* fm, const CtMenuHost* mh) {
  if (fm->menu.screen == 0x0E) {                                    // screen $0E: the load list
    CtMenuHost lh2; fieldLoaderHost(&lh2);
    memset(fm->fb, 0, (size_t)CAMW * CAMH * 3);
    CtFrameSaveMenu f;
    if (fm->menu.ldrAskEnd == 1) lh2.sram = ldrBefore; else if (fm->menu.ldrAskEnd == 2) lh2.sramPanel = ldrBefore;
    CtMenuLoaderFill(&lh2, fm->menu.ldrCur, fm->menu.ldrAsk, &fm->menu.ldrPlus, &f);
    CtMenuDrawLoader(&lh2, fm->fb, &f);
  } else
  if (fm->menu.screen == 0x0D) {                                    // screen $0D: the selector ($68 = 2, and C2/83CA's
    if (fm->menu.name68 == 2)                                       //   fade-out over it), the naming ($68 = 4 / 1)
    { if (getenv("CT_NAMETRACE")) printf("naming: f%d atb row=%d step=%d bri=%d\n", fm->frameNo, fm->menu.atbSelRow, fm->menu.atbTypeStep, fm->menu.bri);
      CtFrameAtbSel f;
      CtMenuAtbSelFill(mh, fm->menu.atbSelRow, &f);
      CtMenuDrawAtbSel(mh, fm->fb, &f); }
    else if (fm->menu.name68 == 1 || fm->menu.name68 == 4)
      { CtFrameNaming f;
        fieldNamingFill(fm, &f);
        CtMenuDrawName(mh, fm->fb, &f); }
    else memset(fm->fb, 0, (size_t)CAMW * CAMH * 3);
  } else
  if (fm->menu.screen == 0x0C) {                                    // the shop (screen $0C)
    static CtFrameShop f;                                          // (its two tilemaps: 5 KB)
    CtMenuShopFill(mh, &menuShop, &f);
    CtMenuDrawShop(mh, fm->fb, &f);
  }
  else if (fm->menu.screen == 0) {                                  // the ribbon
    // While C2/9B54 builds the next tab the old hover stays on screen, as it was built (kept at the move)
    const CtMenuRibbonState s = fm->menu.ribbonWait > 0 ? fm->menu.hover : ribbonState(fm);
    fieldMenuRibbonDraw(mh, fm->fb, &s);
  }
  else if (fm->menu.screen == 1) {                                  // EQUIP/STATUS (screen 1, C2/9C29)
    const CtFrameEquipView view = equipView(fm);
    const int rise = equipListRise(fm);
    // C2/A64D's yield frame, the second of the way back: the list still shown, the hand on the gear row
    const int back = fm->menu.eqListFall == CT_MENU_EQ_LIST_RISE_PX;
    const int inList = view == CT_EQUIP_LIST && rise == CT_MENU_EQ_LIST_RISE_PX && !back;
    CtMenuEquipState s = {
      .view = view, .row = fm->s7[MR_EQUIP_MEMBER_ROW], .memberScroll = fm->s7[MR_EQUIP_MEMBER_SCROLL],
      .brightRow = fm->menu.statDimSlot,
      .hand = fm->menu.eqExit != 26,                                // (not on C2/A2CD's frame: $0D9B)
      .charId = view == CT_EQUIP_MEMBER_SLIDE ? fm->s7[BR_PARTY_CHAR_ID + fm->menu.statSlot] & 7 : fm->menu.statChar,
      .dir = fm->menu.memDir,
      .step = view == CT_EQUIP_MEMBER_SLIDE ? fm->menu.memSlide : view == CT_EQUIP_ENTRY ? fm->menu.eqSlide
            : view == CT_EQUIP_EXIT ? fm->menu.eqExit - 2 : rise,
      .slot = fm->menu.equipSlot,
      .stage = fm->menu.eqSlide == 24 ? 1 : fm->menu.eqSlide == 25 ? 2 : 0,
      .cand = fm->menu.eqCand, .candN = fm->menu.eqCount, .inList = inList,
      .previewId = -1, .descN = g_strKind == 0 ? g_strN : 0, .scrollbar = fm->menu.sbTask };   // C2/8BB8 (task slot 4)
    if (view == CT_EQUIP_GEAR && fm->menu.eqRowsHold) s.candN = 0;   // (after the descent the list is the next frame's, C2/A45D)
    else if (view == CT_EQUIP_LIST) {
      s.cell = fm->menu.eqCell; s.scroll = fm->menu.eqScroll; s.slideO = fm->menu.eqSlideO;   // C2/EB1F's strip
      if (back) { s.cand = fm->menu.eqShowCand; s.candN = fm->menu.eqShowCount; }
      // the preview is C2/A5C3's, run by substate 3's handler from the frame after the list appears; the slide's frames
      // keep the last one
      if (inList && !fm->menu.eqListFresh)
        s.previewId = fm->menu.eqSlideStep && fm->menu.eqPrevId >= 0 ? fm->menu.eqPrevId
                    : s.cell >= 0 && s.cell < s.candN ? s.cand[s.cell] : -1;   // C2/A5C3 (the cursor is live)
    }
    CtFrameEquipMenu f;
    CtMenuEquipFill(mh, &s, &f);
    CtMenuDrawEquip(mh, fm->fb, &f);
  }
  else if (fm->menu.screen == 2) {                                  // Item (C2/AA34): Use/Move/Organize
    CtMenuItemState it = {
      // C2/AB62's sort / C2/AAE0's swap frame: the bag moved but the rows on screen are still the old ones
      .bag = (fm->menu.itemOrg == 2 || fm->menu.itemAAFF) ? fm->menu.itemShowBag : NULL,
      .cell = (fm->menu.itemTgt >= 0)   ? (0x0C + fm->menu.itemTgt)     // unified $54: target member / label / list row
            : (fm->menu.itemLabel >= 0) ? (0x0A + fm->menu.itemLabel)
            : fm->menu.itemRow,
      .scroll = fm->menu.itemScroll, .navHand = fm->menu.navHandOk,
      .picked = fm->menu.itemPinTask ? fm->menu.itemPicked : -1,
      .pinnedOn = fm->s7[MR_HAND_BLINK_MASK] & 1,                    // C2/8B6E's phase, stepped by slot 6's task
      .descId = fm->s7[MR_DESC_DRAWN_ID], .descN = g_strKind == 0 ? g_strN : 0,
      .slideO = fm->menu.itemSlideO, .info = fm->menu.itemInfo,        // C2/AE91's panel (substate 5)
      .overlay = fm->menu.itemTgt >= 0 && !fm->menu.itemTgtBuild,      // C2/AF42 done: the offset-per-tile overlay
      .allHands = fm->menu.itemAllTask ? fm->s7[MR_HAND_BLINK_MASK] : -1,
      .popCurve = fm->menu.itemPopCurve, .popPool = fm->menu.itemPopPool, .popPal = fm->menu.itemPopPal };
    memcpy(it.shown, fm->menu.itemShown, sizeof it.shown);
    memcpy(it.popAmt, fm->menu.itemPopAmt, sizeof it.popAmt);
    CtFrameItemMenu f;
    CtMenuItemFill(mh, &it, &f);
    CtMenuDrawItem(mh, fm->fb, &f);
  }
  else if (fm->menu.screen == 3) {                                  // Tech (screen 3, C2/B353)
    const int sel = fm->menu.statSub == 0;                          // the char select: tabs + list preview + the hand
    CtMenuTechState te = {
      .charId = sel ? fm->s7[BR_PARTY_CHAR_ID + fm->menu.statSlot] & 7 : fm->menu.statChar, .tab = fm->menu.techTab,
      .row = sel ? -1 : fm->menu.techRow, .scroll = sel ? 0 : fm->menu.techScroll,
      .selSlot = sel ? fm->s7[MR_TECH_MEMBER_ROW] : -1, .memberScroll = fm->s7[MR_TECH_MEMBER_SCROLL], .noList = sel && fm->menu.techFresh,
      .listRan = fm->menu.techListRan,
      .slideDir = fm->menu.memDir, .slideO = sel ? 4 * fm->menu.memSlide : 0,          // C2/B5C8 over the old window
      .listO = sel ? 0 : 3 * fm->menu.techSlide, .colRow = sel ? -1 : fm->menu.techColRow,   // C2/B78D's loop
      .pageTop = sel ? -1 : fm->menu.techPageTop,                   // C2/B705's yield
      .barId = fm->s7[MR_DESC_DRAWN_ID], .barX = g_strX, .barN = g_strKind == 1 ? g_strN : 0,
      .scrollbar = fm->menu.sbTask,                             // C2/8BB8 (C2/B9DA's task): C2/BA4F's / C2/BB50's seeds
      .tgt = fm->menu.statSub == 2 ? fm->menu.techTgt : -1,
      .overlay = fm->menu.statSub == 2 && !fm->menu.techOvFirst,     // the target overlay (C2/BE79), its first build past
      .casterHp = fm->menu.techShownHp, .casterMp = fm->menu.techShownMp,
      .popCurve = fm->menu.techPopCurve, .popPool = fm->menu.techPopPool };
    memcpy(te.shown, fm->menu.techShown, sizeof te.shown);
    memcpy(te.popAmt, fm->menu.techPopAmt, sizeof te.popAmt);
    CtFrameTechMenu f;
    CtMenuTechFill(mh, &te, &f);
    CtMenuDrawTech(mh, fm->fb, &f);
  }
  else if (fm->menu.screen == 4) {                                  // Config
    CtMenuConfigState cs = { .cell = fm->menu.cfgCur, .fresh = fm->menu.cfgFresh, .nameN = g_cfgNameN, .valN = g_cfgValN };
    CtFrameConfigMenu f;
    CtMenuConfigFill(mh, &cs, &f);
    CtMenuDrawConfig(mh, fm->fb, &f);
  }
  else if (fm->menu.screen == 0x07 && fm->menu.exchOn) {       // Exchange (screen $07)
                              fieldMenuExchDraw(fm, mh, fm->fb); }
  else if (fm->menu.screen == 5) {                                  // Form
    CtMenuFormState st = {
      .cursor = fm->menu.formSlot, .picked = fm->menu.formPick,
      // the picked hand: C2/8A45 shows it while C2/8B6E's $0DA0 bit 0 is clear (`BCS` skips the draw); the Item's
      // pinned hand shows while it is set
      .pickBlink = !(fm->s7[MR_HAND_BLINK_MASK] & 1) };
    CtFrameFormMenu f;
    CtMenuFormFill(mh, &st, &f);
    CtMenuDrawForm(mh, fm->fb, &f);
  }
  else if (fm->menu.screen == 6 || fm->menu.screen == 0x0B) {                    // Save (C2/CED4)
    CtMenuSaveState sv = { .cursor = fm->menu.saveCur, .hoverPanel = -1,
                           .prompt = fm->menu.savePrompt ? fm->menu.savePrompt
                                   : fm->menu.savePromptHold > 0 ? fm->menu.savePromptShown : 0 };
    CtFrameSaveMenu f;
    CtMenuSaveFill(mh, &sv, &f);
    CtMenuDrawSave(mh, fm->fb, &f);
  }
  else CtMenuRenderPlaceholder(mh, fm->fb, fm->menu.screen);
}



// A on the list or on New Game +'s question (C2/E647, C2/E6C5): it takes `row`, $54 as the frame's own direction left it --
// whatever the slot holds, for C2/E743, which walks the hand off an empty row, has not run and FF/FAA3 checks nothing: an
// erased save, one cut short as it was written, the bytes of a slot never used. `was` is the row still lit. boot_loader.md sec. 5.
static void fieldLoaderPick(FieldMain* fm, const CtMenuHost* lh, int was, int row) {
  CtMenuLoaderPlus* p = &fm->menu.ldrPlus;
  fm->menu.ldrCur = row;
  fieldMenuSfx(fm->s7, 0x00);                          // E647 / E6C5 JSR C2/EAC2
  if (fm->menu.ldrCur < CT_MENU_SAVE_SLOTS) {               // E64C / E6CA `CMP #03 / BCC` -> a save slot
    fm->s7[MR_SAVE_SLOT_LAST] = (uint8_t)fm->menu.ldrCur;   // E652/E654, E6D3/E6D5 STA $79 / STA $0414
    if (p->ask) {                                      // E6D8 JSL $FF:FAED, over the wipe E65D has done
      CtMenuSaveLoadPlus(fieldSaveRepairPlus(fm->menu.ldrCur), CT_SRAM_BYTES, fm->menu.ldrCur, fm->s7, lh->rom, lh->romLen,
                         ctCharBase, (long)sizeof ctCharBase);   // (the repair: not the ROM's, save_repair.h)
      fm->s7[MR_FIELD_LOCATION] = 0; fm->s7[MR_FIELD_LOCATION + 1] = 0;              // (as New Game's, below)
      fm->menu.ldrPendSlot = -1;
      if (fm->selftest) printf("loader: NEW GAME + from slot %d (FF/FAED), $7F01CF=%02X\n", fm->menu.ldrCur, fm->glb[B7_NEW_GAME_PLUS]);
    } else {
      int n = CtMenuSaveLoad(fieldSram(), CT_SRAM_BYTES, fm->menu.ldrCur, fm->s7);   // E657 JSL $FF:FAA3
      if (n) fieldSaveRepair(fm->menu.ldrCur, fm->s7);      // (not the ROM's: save_repair.h)
      fm->menu.ldrPendSlot = fm->menu.ldrCur;
      if (fm->selftest) printf("loader: LOAD slot %d -> %d bytes unpacked (FF/FAA3), loc=%03X\n",
                               fm->menu.ldrCur, n, fm->s7[MR_FIELD_LOCATION] | (fm->s7[MR_FIELD_LOCATION + 1] << 8));
    }
  } else {                                             // the New Game row
    if (!p->ask) {                                     // (E6D0 JMP C2/E683: the question comes after E65D)
      CtMenuNewGameWipe(fm->s7, ctCharBase, (long)sizeof ctCharBase);   // E65D JSR C2/956E
      fm->glb[0x61] = 1;                               // E660 LDA #01 / STA $7F0061
      // E666 `LDA $30:7FE1 / STA $299E` -- the snapshot half of the playthrough counter (FF/FA6F compares
      // it). The blank-cart route (C2/8000's short circuit) does not take it; it zeroes $30:7FE1/7FE2.
      fm->s7[MR_FILE_ID] = fieldSram()[SR_NEXT_FILE_ID];        // E666/E66A
      if (CtMenuLoaderPlusOn(lh) && fm->s7[MR_NAV_NODE + 6 * 3] == CT_LOADER_X_PLUS) {
        p->leftRow = 1 + was;
        p->ask = 1;                                    // E66D-E680: New Game + asks for its save (C2/E841, INC $68)
        if (fm->selftest) printf("loader: New Game + asks for its save\n");
        return;
      }
    }
    unsigned char occ[4];
    CtMenuLoaderOccupancy(lh, occ);
    int empty = 0;
    while (empty < CT_MENU_SAVE_SLOTS && occ[empty]) empty++;
    fm->s7[MR_SAVE_SLOT_LAST] = (uint8_t)(empty < CT_MENU_SAVE_SLOTS ? empty : 0);   // E683-E691: the first empty slot
    fm->s7[MR_FIELD_LOCATION] = 0; fm->s7[MR_FIELD_LOCATION + 1] = 0;                // the reboot re-enters scene 0 (a wipe does not clear
    fm->menu.ldrPendSlot = -1;                                                            //   $0100, C0/0066's X)
    if (fm->selftest) printf("loader: NEW GAME (C2/E65D) -> $7F0061=1, $299E=%02X (snapshot of $30:7FE1), reboot\n",
                             fm->s7[MR_FILE_ID]);
  }
  p->heldRow = 1 + was;
  fieldLoaderStereo(fm->s7);                           // E694
  fm->menu.closeReq = 1; fm->menu.ldrFadeF = 1;              // JMP C2/8320: `LDA #FF / JSR C2/8255` (every task), C2/834D,
}                                                      //   C2/83CA -2 a frame from the A frame, then C2/832F

// Screen $0E, the boot's load list (C2/E61B, substate 1) and New Game +'s question over it (C2/E6AE, substate 2). `dir1` is
// the direction C2/E9E5 takes (0 Right, 1 Left, 2 Down, 3 Up, -1 none), `nav` all of $F5 (its copy $5A). new_game_plus.md.
static void fieldLoaderInput(FieldMain* fm, int dir1, int nav, int aNew, int bNew) {
  CtMenuLoaderPlus* p = &fm->menu.ldrPlus;
  CtMenuHost lh; fieldLoaderHost(&lh);
  const int substate = p->ask ? 2 : 1;
  p->leftRow = p->heldRow = 0;
  if (!p->ask && fieldLoaderAsk(fm, dir1 == 3, dir1 == 2, aNew, bNew)) return;   // "Erase old save?", substate 3
  if (fm->s7[MR_NAV_SUBSTATE_SEEN] != substate) aNew = bNew = 0;       // C2/E984: a press is dropped on the substate's first call
  fm->s7[MR_NAV_SUBSTATE_SEEN] = (uint8_t)substate;
  if (p->ask && bNew) {                                // C2/E6DF: back to the list, on "New Game +" still
    fieldMenuSfx(fm->s7, 0x00);
    p->leftRow = 1 + fm->menu.ldrCur;
    p->ask = 0; fm->menu.ldrCur = 3;                        // E6E2 DEC $68 / E6E4 DEC $0D4C / E6E7
    if (fm->selftest) printf("loader: New Game + question left\n");
    return;
  }
  // C2/E61B: Up/Down move the cursor over the four rows and C2/E743 settles it onto the next non-empty one, the same press
  // (on the question's first call with no press: the top row is off). The list has no B arm (C2/E635/E638 test A alone).
  int was = fm->menu.ldrCur;                                //   E9E7 `STA $81` snapshots the row first
  int moved = dir1 >= 2 ? CtMenuLoaderNeighbour(was, dir1) : was;
  if (aNew) {                                          // C2/E638 BMI, C2/E6B4 BMI: A, before C2/E743
    fieldLoaderPick(fm, &lh, was, moved);
    return;
  }
  fm->menu.ldrCur = CtMenuLoaderStep(&lh, moved, nav & 8, p->ask);          // $005A bit3 = the press was Up
  if (fm->menu.ldrCur == 3 && (nav & 3) && CtMenuLoaderPlusOn(&lh)) {       // C2/E75D-E777: Left or Right on the top row
    fm->s7[MR_NAV_NODE + 6 * 3] ^= CT_LOADER_X_NEW ^ CT_LOADER_X_PLUS;
    fieldMenuSfx(fm->s7, 0x00);
    if (fm->selftest) printf("loader: top row side %02X\n", fm->s7[MR_NAV_NODE + 6 * 3]);
  }
  if (p->ask) fm->s7[MR_ERA_WIDTH] = 0;                // C2/D39C jumps over the era with A still 16 bits wide: D410's STZ $25
                                                       //   clears $26 too, and the era drawn last shows no more
  else CtMenuLoaderEraStep(&lh, fm->menu.ldrCur, fm->s7);   // C2/E7AC JSR C2/D36C: the new row's summary
  if (fm->menu.ldrCur != was) {
    fieldMenuSfx(fm->s7, 0x00);                        // C2/E641, C2/E6BD CMP $54 / BEQ -> silent
    if (fm->selftest) printf("loader: %s row %d -> %d\n", nav & 8 ? "Up" : "Down", was, fm->menu.ldrCur);
  }
}

// the menu's input: the ribbon and every screen's cursor. Moved out of fieldMenuShellFrame unchanged (D8).
void fieldMenuInput(FieldMain* fm) {
  {                                                    // ribbon input. L/R move the cursor
    // (wrap both ways; Up/Down inert per menu_phase2.md R1), A commits (phase-3 boundary below), B closes.
    // The input is the pad latch of this frame's NMI (fieldPadMenuNmi). The four directions are $F3 (held) and $F5 (C2/E9E2
    // reads it: a new press, or all that is held when the repeat's countdown ends). A and B are the Confirm and Cancel of the
    // button map, `$F0 & $2993` and `$F0 & $2994` (C2/E9A2-E9A5): new presses only (aNew, bNew). For a direction what follows tests
    // the held state and `prev?Btn`.
    const uint8_t dirHeld = fm->s7[MR_PAD_HELD + 1], dirNav = fm->s7[MR_PAD_NAV + 1];
    int rHeld = dirHeld & 1, lHeld = dirHeld >> 1 & 1, dHeld = dirHeld >> 2 & 1, uHeld = dirHeld >> 3 & 1;
    const int dir1 = dirNav & 1 ? 0 : dirNav & 2 ? 1 : dirNav & 4 ? 2 : dirNav & 8 ? 3 : -1;   // C2/E9EE-E9FE: the first bit of $F5 alone
    fm->menu.prevR = dir1 != 0; fm->menu.prevL = dir1 != 1; fm->menu.prevD = dir1 != 2; fm->menu.prevU = dir1 != 3;
    int aNew = (fm->s7[MR_PAD_NEW] & fm->s7[MR_BUTTON_MAP]) != 0, bNew = (fm->s7[MR_PAD_NEW] & fm->s7[MR_BUTTON_MAP + 1]) != 0;
    if (aNew) bNew = 0;                                    // `BIT $0D1D / BMI confirm / BVS cancel` (C2/9A23, C2/AA8F, C2/B3B6)
    // $0D1D's page bits, C2/E9B5-E9CA: 2 = `$F4 & $2999` (R), 1 = `$F4 & $299A` (L).
    fm->menu.pageBits = ((fm->s7[MR_PAD_NAV] & fm->s7[MR_BUTTON_MAP + 6]) ? 2 : 0) | ((fm->s7[MR_PAD_NAV] & fm->s7[MR_BUTTON_MAP + 7]) ? 1 : 0);
    if (fm->menu.shellFirst) fm->menu.pageBits = 0;
    if (fm->menu.shellFirst) aNew = bNew = 0;                // C2/E984: the first call's A/B edges are lost
    // C2/9A91's poisoned $0D17: the screen's (or, after a gate's refusal, the ribbon's) first C2/E984 call
    // reads no A/B -- the frame after the build.
    if (fm->menu.enterFirst) { aNew = bNew = 0; fm->menu.enterFirst = 0; }
    fm->menu.navHandOk = !fm->s7[MR_NAV_HAND_HIDE]; fm->s7[MR_NAV_HAND_HIDE] = 0;      // C2/E954 `LDA #FF / TRB $0D9B / BNE`: the frame's nav hand
    fm->menu.clockKept = 0;
    if (fm->menu.enterPending) {                            // the destination's substate 0 (the build), the frame
      int dest = fm->menu.enterPending; fm->menu.enterPending = 0;   //   after C2/9A77: no input is read this frame
      fm->menu.clockKept = 1;                               //   (C2/9C31 -> C2/A11A: no C2/F28D)
        fm->menu.screen = dest;                             //   open the sub-screen (1 Equip/2 Item/3 Tech/
        if (dest == 1) mbProgram(fm->s7, 0xBDCD);          //   (C2/9C31 -> C2/A11A's $FF:BDCD; the other screens'
        else mbPoison("screen");                       //    builds are not modelled)
        if (fm->menu.screen == 3) { fm->menu.techTab = fm->s7[MR_TECH_TAB] < 3 ? fm->s7[MR_TECH_TAB] : 0;   // $0418 as it stands: only the
                               fm->menu.techRow = 0; fm->menu.techScroll = 0;   //   ribbon's move (C2/9A5C) and the tab move
                                                                    //   (C2/B53F) write it -- not the entry
                               fm->menu.sbTask = 1; fm->s7[MR_SCROLLBAR_HIDE] = 0;   // C2/B35D -> C2/B979 -> C2/B9DA JSR C2/8B93
                               menuTechColumnSeeds(fm->s7);           // (C2/BA4F, run by the tab's own build)
                               fm->s7[MR_MEMBER_INDEX] = (uint8_t)(fm->s7[MR_TECH_MEMBER_ROW] + fm->s7[MR_TECH_MEMBER_SCROLL]);   // C2/B982 $54 = $0419 + 0B
                               fm->menu.statSlot = fm->s7[MR_ROSTER_SLOT + fm->s7[MR_MEMBER_INDEX]];
                               fm->menu.stat0412 = fm->menu.statDimSlot = fm->s7[MR_TECH_MEMBER_ROW];
                               fm->s7[MR_DESC_DRAWN_VALUE_ID] = 0xFF; fm->menu.techFresh = 1;   // C2/B991 STA $0D78; no list until the
                               g_strN = 0; g_strRun = 0; }             //   next frame's C2/BC6F ($84 = FF)
        if (fm->menu.screen == 1) {
          menuEquipWindow(&fm->menu, fm->s7);
          menuMemberScrollbar(fm->s7, &fm->menu.sbTask);        // C2/A15D JSR C2/A170
        }
        if (fm->menu.screen == 1 || fm->menu.screen == 3)        //   4 Config/5 Form/6 Save). Char-select (1/3) enters
          fm->menu.statSub = 0;                             //   on the persisted cursor slot (menuStatSlot kept,
                                                       //   so backing out to the ribbon keeps that member).
        if (fm->menu.screen == 2) {                         //   Item (C2/ADD0): cursor on the saved list row
          fm->menu.sbTask = 1; fm->s7[MR_SCROLLBAR_HIDE] = 0;              //   (C2/AE02 JSR C2/8B93: the scrollbar task from this frame;
                                                       //   its first tick on the build frame)
          fm->s7[MR_SCROLLBAR_X] = 0xE8; fm->s7[MR_SCROLLBAR_Y_BASE] = 0x50;        // C2/ADDE LDA #50E8 / STA $0D92: the scrollbar at x E8, y 50
          fm->s7[MR_LIST_FIRST_CELL] = 0; CtMenuListWindow(fm->s7, 0x0A, 0xF2, 0x6800);   // C2/ADE4-ADF9: 242 rows 10 a page
          fm->s7[MR_SCROLLBAR_POS] = fm->s7[MR_ITEM_LIST_SCROLL];                     // C2/ADFC LDA $0416 / STA $0D95
          fm->menu.itemRow = fm->s7[MR_ITEM_LIST_ROW]; fm->menu.itemScroll = fm->s7[MR_ITEM_LIST_SCROLL];   // C2/AE05 LDA $0415 / STA $54; $0416 is kept
          if (fm->menu.itemRow > 9) fm->menu.itemRow = 9;        //   (neither is in C2/940D's fill: they outlive the menu)
          if (fm->menu.itemScroll > 232) fm->menu.itemScroll = 232;
          fm->menu.itemLabel = -1; fm->menu.itemPicked = -1; fm->menu.itemTgt = -1;
          fm->menu.itemSub = 2; fm->menu.itemSubSeen = 0xFF; fm->menu.itemOrg = 0;   // $68 = 2; $0D17 poisoned by C2/9A91
          g_strN = 0; g_strRun = 0;                    // the build redraws the screen: the line is blank
        }
        if (fm->menu.screen == 4) { fm->menu.cfgCur = 0; fm->menu.cfgSub = 1; fm->menu.cfgFresh = 1;   // Config opens on cell 0, substate 1
                               fm->s7[MR_CFG_BAR_CELL] = 0; fm->s7[MR_SCREEN_CELL] = 0;    // (C2/BF3D INC $68 -> the C2/BF45 idle)
                               CtMenuConfigBuild(fm->s7); }           // C2/C3B5: re-lay the nav table + mirror
        if (fm->menu.screen == 6) { fm->menu.savePrompt = 0; fm->menu.saveDoWrite = 0; }   // the prompt is per-visit
        if (fm->menu.screen == 6) {                         //   Save (C2/CED4) -- but first its own entry gate
          // (C2/CEDC + C2/9875, menu_open_items.md 4.1): save is allowed on the overworld ($0100 >= 0x1F0) or
          // on a field map only when $7F01CE bit 15 (the save-point flag) is set. Otherwise the screen's
          // substate-0 handler writes $0067 straight back to 0 and sets $0068 = 1: the ROM refuses to open the
          // screen, as the Form gate below does.
          if (!CtMenuSaveCanOpen(fm->s7, fm->glb)) {
            fm->menu.screen = 0;                            //   C2/CEEC STZ $67 -> straight back to the ribbon.
            // The refusal buzzes: C2/CEF2 is `JMP C2/EACC`, id $01 (a JMP-form site, which a `20 C2 EA`
            // scan of the bank does not see); $1E00-03 = 00 01 80 0D on the refusal frame.
            menuSfx(fm->s7, 0x01, "save-refuse");          //   C2/CEF2 -> EACC, id $01
          } else {
            fm->menu.saveCur = 0;                           //   cursor on the first slot ($0079=0)
            menuSfx(fm->s7, 0x00, "screen-open");          //   C2/CEF5 JSR C2/EAC2 (sub-state 0)
          }
        }
        if (fm->menu.screen == 5) { fm->menu.formPick = -1;                      // C2/C649: the picker starts on
          fm->menu.formSlot = CtMenuFormEntryCell(fm->s7, fm->glb);                 //   the first selectable panel
          fm->menu.formAnimReq = 1;                                         //   (C2/CAF3 -> C2/CB74 JSR C2/C805)
          fm->menu.winDim = fm->menu.winColour; }                                //   (C2/CB71 JSR C2/A0E7 just before)
        if (fm->menu.screen == 5) {                         //   Form (C2/C621) -- but first its own entry
          // gate (C2/C627, menu_open_items.md 3.1). The screen's substate-0 handler computes ($0F0B + $0F0C)
          // and, when it is < 2, writes $0067 straight back to 0 and sets $0068 = 1: the ROM refuses to open the
          // screen and bounces to the ribbon (e.g. Crono locked by $7F01DF and one exchangeable member).
          if (!CtMenuFormCanOpen(fm->s7, fm->glb)) {
            fm->menu.screen = 0;                            //   C2/C636 STZ $67 -> straight back to the ribbon.
            //   (C2/C638's `INC $68` sets the ribbon's idle substate; screen 0 has no substate here,
            //   it is always idle, so there is nothing to mirror.)
            menuSfx(fm->s7, 0x01, "form-refuse");          //   C2/C63A JMP C2/EACC, id $01 -- the same
          } else {                                     //   shape as the Save refusal above
            fm->menu.formPick = -1;                         //   no pick yet ($0F00/$0F01 = FF); the picker on
            fm->menu.formSlot = CtMenuFormEntryCell(fm->s7, fm->glb);   //   C2/C649's first entry with neither bit 7 (empty)
                                                       //   nor bit 6 (locked)
            menuSfx(fm->s7, 0x00, "screen-open");          //   C2/C642 JSR C2/EAC2 (gate passed)
          }
        }
        // The A press itself is silent: C2/9A77 (`JSR C2/ED31 / LDA $0411 / INC A / STA $67 / STZ $68`) posts
        // nothing. The blip is the destination screen's substate 0, on this build frame (the A frame was
        // C2/9A77's), the first instruction of every ungated screen: C2/9C31 (Equip), C2/AA40 (Item), C2/B35D
        // (Tech), C2/BF3D (Config). Screens 5 and 6 post theirs (or their refusal buzz) inside their gates above.
        if (fm->menu.screen >= 1 && fm->menu.screen <= 4) menuSfx(fm->s7, 0x00, "screen-open");
      fm->menu.enterFirst = 1;
    } else
    if (fm->menu.screen == 0x0E) {                          // ---- Screen $0E (C2/E60B): the load list, substate 1,
      fieldLoaderInput(fm, dir1, dirNav, aNew, bNew);      //   and New Game +'s question, substate 2
    } else
    if (fm->menu.screen == 0x0D) {                          // ---- Screen $0D (C2/E1E3): the selector, the naming
      int aE = aNew, bE = bNew;
      int uE = uHeld && !fm->menu.prevU, dE = dHeld && !fm->menu.prevD, lE = lHeld && !fm->menu.prevL, rE = rHeld && !fm->menu.prevR;
      int stE = (fm->s7[MR_PAD_NEW] & 0x01) != 0;              // Start: C2/E224 `LDA $00F0 / AND #01` (the pad latch;
                                                       //   the keyboard's Enter reaches it as the pad's Start)
      int fadeStep = fm->menu.name68 == 2 && fm->menu.nameOut;
      if (fm->menu.name68 == 2 && !fm->menu.nameOut) {           // C2/E236, the selector
        if (fm->s7[MR_NAV_SUBSTATE_SEEN] != 2) aE = bE = 0;              // C2/E984: 2E98D `LDA $68 / CMP $0D17 / STA $0D17 / BNE` --
        fm->s7[MR_NAV_SUBSTATE_SEEN] = 2;                                //   A and B are dropped on a new substate's first call
        int rowWas = fm->menu.atbSelRow;                        // C2/E9E5 `LDA $54 / STA $81`
        if (uE || dE) fm->menu.atbSelRow ^= 1;                  // C2/E9E2 over $7E:9500 (FF/CE9A): Up or Down is the other
                                                       //   node, Left or Right the node itself (inert)
        long arl = 0; const uint8_t* arom = CtBattleRom(&arl);
        if (fm->s7[MR_DESC_DRAWN_ID] != fm->menu.atbSelRow + 1) {             // C2/E5D3 `LDA $54 / INC A / CMP $0D77 / BEQ`: a new row
          fm->s7[MR_DESC_DRAWN_ID] = (uint8_t)(fm->menu.atbSelRow + 1);       //   restages the description (C2/FA49: the task in slot 2,
          fm->menu.atbTypeStep = 0;                             //   whose first pair is on this frame)
          CtMenuAtbSelRestage(arom, arl, fm->menu.atbSelRow);
          CtMenuAtbSelTick(arom, arl);
        } else if (!aE && CtMenuAtbSelTyping()) { fm->menu.atbTypeStep++; CtMenuAtbSelTick(arom, arl); }   // (the A kills slot 2 first)
        if (aE) {                                      // C2/E24C: the confirm
          CtSceneSetAtbMode(fm->f.vm, fm->menu.atbSelRow == 0);     // 2E24C LDA $54 / LSR / BCS: row 0 TSB, row 1 TRB $2990 bit 6
          if (fm->selftest) printf("atbselcfg: row=%d 2990=%02X bit6=%s\n", fm->menu.atbSelRow, fm->s7[BR_CONFIG_ATB],
                               (fm->s7[BR_CONFIG_ATB] & 0x40) ? "SET" : "CLEAR");
          fm->menu.nameOut = 1; fadeStep = 1;               // 2E25B $68 = 3, 2E25F `LDA #74 / JSR C2/8255` (slots 2, 4,
          CtMenuAtbSelKill();
        }                                              //   5, 6 killed: the typing stops), 2E264 JMP C2/83CA
        else if (fm->menu.atbSelRow != rowWas) fieldMenuSfx(fm->s7, 0x00);   // C2/E241 `LDA $0081 / CMP $54` / C2/E248 EAC2
      } else if (fm->menu.name68 == 4) {                    // C2/E209, the prompt: `LDX $00F0 / BEQ` with X sixteen bits
        if (fm->s7[MR_PAD_NEW] | fm->s7[MR_PAD_NEW + 1]) {                 //   (C2/827D REP #30), so any new press dismisses it --
          nameSfx(fm->s7, 0x00, "prompt-dismiss");         //   C2/E20E JSR C2/EAC2, $0D13 = 1D (the prompt's windows
          fm->s7[MR_HDMAEN_SHADOW] = 0x1D; fm->s7[MR_SCROLLBAR_HIDE] = 0;           //   off), STZ $0D9A, $68 = 1. No E984 here: the press
          fm->menu.name68 = 1; fm->menu.nmMsgShow = 0;               //   neither types nor moves.
        }
      } else if (fm->menu.name68 == 1) {                    // C2/E21E, the keyboard
        if (fm->s7[MR_NAV_SUBSTATE_SEEN] != 1) aE = bE = 0;              // C2/E984's first-call drop (the dismiss's next frame, or
        fm->s7[MR_NAV_SUBSTATE_SEEN] = 1;                                //   a direct open's P+1)
        int nmColWas = fm->menu.nmCol, nmRowWas = fm->menu.nmRow;        // C2/E267: C2/E26A LDX $9380 -- the pre-move cursor
        if (lE) fm->menu.nmCol = (fm->menu.nmCol + 9) % 10;              // C2/E2CC / C2/E2D6, wrapping 0 <-> 9
        if (rE) fm->menu.nmCol = (fm->menu.nmCol + 1) % 10;
        if (uE) fm->menu.nmRow = (fm->menu.nmRow + 7) % 8;               // C2/E2A0 / C2/E2AA, wrapping 0 <-> 7
        if (dE) fm->menu.nmRow = (fm->menu.nmRow + 1) % 8;
        // C2/E282 CPX $9380 / C2/E285 BEQ: the blip is the cursor moving -- on this wrapping grid every accepted
        // direction rewrites $9380/$9381 ($24 + col*16, $53 + row*16), so it never suppresses here.
        if (fm->menu.nmCol != nmColWas || fm->menu.nmRow != nmRowWas) nameSfx(fm->s7, 0x00, "cursor");   // C2/E287 -> EAC2
        if (aE) {                                      // A: C2/E2F7 BIT $0D1D / BMI ->E30A. The index is min($0F06,4)
          int w = (fm->menu.nmPos < 5) ? fm->menu.nmPos : 4;             //   (C2/E337 CPY #05 / BCC / LDY #04: a full name overwrites
          fm->menu.nmCt[w] = NAME_GRID[fm->menu.nmRow * 10 + fm->menu.nmCol];     //   its last letter), C2/E330 LDA $FFC9AC,X / E33D STA $0F00,Y,
                                                       //   the cursor on while below 6 (C2/E341 CPY #06 / BCS) --
          if (w + 1 < 6) fm->menu.nmPos = w + 1;                //   and the blip unconditional (C2/E30A falls into C2/E30D)
          nameSfx(fm->s7, 0x00, "type");
        }
        if (bE) {                                      // B: C2/E2F9 BVC ->E310
          if (fm->menu.nmPos > 0) {                             // C2/E2FE LDX $0F06 / BEQ ->E310
            fm->menu.nmPos--;                                   // C2/E300 LDA #FF / STA $0EFF,X / DEC $0F06: the erased
            fm->menu.nmCt[fm->menu.nmPos] = 0xFF;                        //   sentinel, not a typed space ($EF)
            nameSfx(fm->s7, 0x00, "backspace");            // C2/E30D -> EAC2
          } else nameSfxSilent("backspace-at-0");      // the BEQ jumps over C2/E30D: a measured silence
        }
        if (stE) {                                     // Start -> C2/E22C JSR C2/E363, the commit, in its order:
          uint8_t* recs = fm->s7 + BR_CHAR_NAME;                 //   (1) C2/E369 STZ the character's own record's byte 0,
          uint8_t st[6] = {0, 0, 0, 0, 0, 0};          //   (2) C2/E390 the trim into $9890 (pre-cleared),
          uint8_t w6[6]; memcpy(w6, fm->menu.nmCt, 6);          //   (3) C2/E3E0 the duplicate check, (4) C2/E37F the MVN
          for (int i = 5; i >= 0; i--) {               // C2/E3B3: trailing blanks go, walking down; a zero is
            if (w6[i] == 0x00) continue;               //   stepped over, any byte but $EF ends the strip (so a
            if (w6[i] != 0xEF) break;                  //   backspaced $FF survives)
            w6[i] = 0x00;
          }
          { int y = 0; uint8_t skip = 0xEF;            // C2/E3C2: leading blanks only (C2/E3D5 STZ $00 after the
            for (int i = 0; i < 5; i++) {              //   first stored byte keeps the interior ones)
              if (w6[i] == 0x00) break;
              if (w6[i] == skip) continue;
              st[y++] = w6[i]; skip = 0x00;
            } }
          recs[fm->menu.nameId * 6] = 0x00;                 // (1): the own record is empty for the compare
          int dup = 0;                                 // C2/E3E0: eight records, five bytes each; a shared
          for (int k = 0; k < 8 && !dup; k++) {        //   terminator is a match too
            const uint8_t* r = recs + k * 6; int m = 1;
            for (int i = 0; i < 5; i++) { if (st[i] != r[i]) { m = 0; break; } if (st[i] == 0x00) break; }
            dup = m;
          }
          if (dup) nameSfx(fm->s7, 0x01, "reject-duplicate");   // C2/E3FB JSR C2/EACC, `LDA #FF`: C2/E231 BNE -> RTS,
                                                            //   nothing committed, the screen stays up
          else if (st[0] == 0x00) nameSfxSilent("reject-empty");   // C2/E376 -- dead code (the own record matched)
          else {
            memcpy(recs + fm->menu.nameId * 6, st, 6);      // C2/E381-E38A: six bytes of the trimmed name
            nameSfxSilent("accept");                   // C2/E233 JMP C2/82B2: no mailbox store on the way out
            fm->menu.closeReq = 1;
          }
        }
      }
      if (fadeStep) {                                  // C2/83CA -> C2/83D0 with $0D20 = FE, one step a frame from
        if (fm->menu.bri - 2 > 0) fm->menu.bri -= 2;             //   what the fade-in reached, the first on the A frame; the
        else {                                         //   step that reaches 0 or below leaves $0D10 = 0 and yields
          fm->menu.bri = 0; fm->menu.nameOut = 0; fm->menu.name68 = 3; //   (28403 JMP C2/821E) = Z; Z+1 is the dispatcher's own
          fm->menu.shellP = fm->menu.shellF + 2 + nameBuildFrames();   // yield (2826C), Z+2 C2/E201 -> C2/E40E, whose spawn is
        }                                              //   four frames on under the valve: P' = Z+6; none under
      }                                                //   the rule: P' = Z+2 (nameBuildFrames)
    } else
    if (fm->menu.screen == 0x0C) {                          // ---- The shop (screen $0C, menu.c CtMenuShopFrame)
      CtMenuShopIn si; memset(&si, 0, sizeof si);
      si.a = aNew; si.b = bNew;
      si.up = uHeld && !fm->menu.prevU; si.down = dHeld && !fm->menu.prevD;
      si.left = lHeld && !fm->menu.prevL; si.right = rHeld && !fm->menu.prevR;
      si.r = !fm->menu.shellFirst && (fm->s7[MR_PAD_NAV] & fm->s7[MR_BUTTON_MAP + 6]) != 0;   // 2E9B5 $F4 & $2999, 2E9C1 $F4 &
      si.l = !fm->menu.shellFirst && (fm->s7[MR_PAD_NAV] & fm->s7[MR_BUTTON_MAP + 7]) != 0;   //   $299A: the page buttons repeat too;
                                                       //   dropped, like A / B, on the screen's first call (C2/E984)
      long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
      CtMenuShopOut so; memset(&so, 0, sizeof so);
      int subWas = menuShop.sub;
      CtMenuShopFrame(&menuShop, fm->s7, fm->glb, rom, rl, &si, &so);
      for (int k = 0; k < so.nSfx; k++)                // C2/EAC2 / C2/EACC / C2/EABA -> C2/EB03
        menuSfx(fm->s7, so.sfx[k], so.sfx[k] == 0x55 ? "shop-trade" : so.sfx[k] == 0x01 ? "shop-buzz" : "shop-blip");
      if (getenv("CT_SHOPTRACE") && (menuShop.sub != subWas || so.nSfx))
        printf("shop: f%d sub %d->%d cell=%d id=%02X qty=%d max1=%d total=%u gold=%02X%02X%02X bag=%02X%02X%02X/%02X%02X%02X sfx=%d\n",
               fm->frameNo, subWas, menuShop.sub, menuShop.cell, menuShop.curId, menuShop.qty, menuShop.curMax1,
               (unsigned)menuShop.total, fm->s7[BR_GOLD + 2], fm->s7[BR_GOLD + 1], fm->s7[BR_GOLD], fm->s7[BR_INVENTORY_ID], fm->s7[BR_INVENTORY_ID + 1], fm->s7[BR_INVENTORY_ID + 2],
               fm->s7[BR_INVENTORY_COUNT], fm->s7[BR_INVENTORY_COUNT + 1], fm->s7[BR_INVENTORY_COUNT + 2], so.nSfx);
      if (so.close) fm->menu.closeReq = 1;                      // B on Buy/Sell: C2/82B2
    } else
    if (fm->menu.screen == 0 && fm->menu.ribbonWait > 0) {       // ---- Ribbon inside C2/9B54, the tab's builder: its
      if (--fm->menu.ribbonWait == 0) {                     //   yields end with the new hover uploaded, and then
        mbTabEnd(fm->s7, fm->menu.opt);                         //   (the builder's tail and C2/9B8F)
        if (fm->menu.opt == 4) fm->s7[MR_SPRITE_ADVANCE_BUDGET] = 2;              //   (the Form tab's builder: C2/CA36 LDA #02 / STA $0D75)
        if (fm->menu.opt == 0) fm->menu.winDim = fm->menu.winColour;  //   (the Equip tab's builder resumes into C2/A0E2)
        menuSfx(fm->s7, 0x00, "ribbon-tab");               //   C2/9A73 JSR C2/EAC2 (the blip); no input meanwhile
      } else fm->menu.clockKept = 1;                        //   (the old hover's cells; the Equip tab's builder C2/A051
    } else                                             //    ends in C2/A0B7 and C2/A22F: its clock is this frame's)
    fieldMenuScreenInput(fm, lHeld, rHeld, uHeld, dHeld, aNew, bNew);   // the ribbon and each screen's arms
    // C2/8BB8, the scrollbar task (slot 4), every frame it lives: `$0D96 &= 7 / DEC`, on the wrap `$0D97 ^= 1`;
    // the arrows show while $0D97 bit0 is set and $0D9A is 0. Spawned by C2/8B93, killed by the $74 masks of
    // C2/9A98 / C2/9A45 and by C2/9CF7; the two bytes hold while no task runs. menu2_equip_change.md.
    if (fm->menu.screen == 4 && g_cfgPhase) {              // C2/F9B2's task: one C2/0009 step a frame
      CtMenuHost ch; memset(&ch, 0, sizeof ch); ch.mem = fm->s7;
      char cn[24], cv2[12]; int nameId = (fm->menu.cfgCur > 11) ? (fm->s7[MR_CFG_BAR_CELL] & 0x0F) : fm->menu.cfgCur;
      CtMenuConfigItem(&ch, nameId, cn, sizeof cn, cv2, sizeof cv2);
      if (g_cfgPhase == 1) {
        if (g_cfgNameN < (int)strlen(cn)) g_cfgNameN++;
        else { g_cfgPhase = 2; fm->s7[MR_DESC_DRAWN_VALUE_ID] = (uint8_t)CtMenuConfigBarVal(&ch, nameId); g_cfgValN = 1; }   // 2FA0E
      } else {
        // The value run types the id it latched at its start (C2/FA08 `LDA $0DCF / STA $020C / STA $0D78`), not
        // this frame's value: the old string goes on to its terminator and C2/F988's `LDA $00C0 / BNE` lets the
        // restart in on the pass after. menu2_config_toggles.md.
        CtMenuConfigBarStr(fm->s7[MR_DESC_DRAWN_VALUE_ID], cv2, sizeof cv2);
        if (g_cfgValN < (int)strlen(cv2)) g_cfgValN++;
        else g_cfgPhase = 0;
      }
    }
    if ((fm->menu.screen == 1 || fm->menu.screen == 2 || fm->menu.screen == 3) && g_strRun) {   // C2/FAA5, the string task: one
                                                       //   C2/0009 step a frame (screen 1: the Equip list's bar),
      int sn = CtMenuStrLen(fm->s7, g_strKind, fm->s7[MR_DESC_DRAWN_ID]);  //   $0DC9 decoded characters each, and the step that
      if (g_strWait) g_strWait--;                    //   reads the terminator ends it (C2/81D6: not this pass)
      else { if (g_strN < sn) g_strN += g_strPer;
             if (g_strN >= sn) { g_strN = sn; g_strRun = 0; } }
    }
    if (fm->menu.screen != 2) fm->menu.itemPinTask = 0;         // ($74 kills slot 6 with the screen)
    if (fm->menu.screen != 5 && !(fm->menu.screen == 0x07 && fm->menu.exchOn)) fm->menu.formPickTask = 0;   // (the exchange runs the same task)
    if (fm->menu.screen != 2 || fm->menu.itemTgt < 0) fm->menu.itemAllTask = 0;   // (C2/B1DC `LDA #40 / JSR C2/8255` kills slot 6
                                                      //   in the B's frame, before the task would run: that frame
                                                      //   has no nav hand only by the run before)
    if (fm->menu.itemAllTask) {                            // C2/8AFD: `TRB #FC` the three, DEC each, a wrap toggles its bit
      int flip = 0;
      for (int k = 0; k < 3; k++) {
        int c = (fm->s7[MR_HAND_BLINK_COUNT + k] & 3) - 1;
        if (c < 0) flip |= 1 << k;
        fm->s7[MR_HAND_BLINK_COUNT + k] = (uint8_t)(c & 0xFF);
      }
      fm->s7[MR_HAND_BLINK_MASK] ^= (uint8_t)flip;
      fm->s7[MR_NAV_HAND_HIDE] = 0x20;                              // C2/8B0E STA $0D9B: next frame's C2/E954 skips the nav hand
    }
    if (fm->menu.itemPinTask || fm->menu.formPickTask) {        // C2/89F2 / C2/8A45 -> C2/8B6E: `$0DA3 &= 3 / DEC`, on the wrap
      int c3 = (fm->s7[MR_HAND_BLINK_COUNT] & 3) - 1;                  //   `$0DA0 ^= 1`; the hand shows while bit 0 is set. The
      if (c3 < 0) { c3 = 0xFF; fm->s7[MR_HAND_BLINK_MASK] ^= 1; }     //   two bytes are only zeroed at the open (C2/940D).
      fm->s7[MR_HAND_BLINK_COUNT] = (uint8_t)c3;
    }
    if (fm->menu.screen == 0) fm->menu.sbTask = 0;
    if (fm->menu.sbTask == 1 || (fm->menu.shopOn && menuShop.sbTask)) {   // (the shop's lists spawn the same task; 2 =
                                                                 //   held by C2/B466, its OAM still drawn)
      int c96 = (fm->s7[MR_SCROLLBAR_BLINK_COUNT] & 0x07) - 1;
      if (c96 < 0) { c96 = 0xFF; fm->s7[MR_SCROLLBAR_BLINK_PHASE] ^= 1; }
      fm->s7[MR_SCROLLBAR_BLINK_COUNT] = (uint8_t)c96;
    }
    // (the four directions are staged above by the repeat machine and must not be re-latched here)
  }
}

// fieldMenuInput's per-screen arms (the ribbon, then each screen's cursor and commits); the pad bits are read only.
// Moved out unchanged (D8).
void fieldMenuScreenInput(FieldMain* fm, int lHeld, int rHeld, int uHeld, int dHeld, int aNew, int bNew) {
  if (fm->menu.screen == 0) {                             // ---- Ribbon (screen 0): L/R nav, A opens, B closes
    if ((rHeld && !fm->menu.prevR) || (lHeld && !fm->menu.prevL)) {    // L/R tab nav (C2/E9E5 -> $0411, wrap 0<->5)
      int optWas = fm->menu.opt;                          // C2/9A2C LDA $54 / CMP $0411 -- the pre-move tab
      fm->menu.opt = CtMenuRibbonStep(fm->menu.opt, (rHeld && !fm->menu.prevR) ? +1 : -1);
      if (fm->menu.opt != optWas) {                       // (the old hover as built, for C2/9B54's yields)
        fm->menu.hover = ribbonState(fm); fm->menu.hover.opt = optWas;
        fm->menu.clockKept = 1;                           // C2/9A2F BNE ->9A45: no C2/9A3A
      }
      if (fm->menu.opt != optWas) fm->menu.saveHoverPanel = -1;  // a moved ribbon builds its preview afresh
      if (fm->menu.opt != optWas) fm->s7[MR_RIBBON_OPTION] = (uint8_t)fm->menu.opt;   // C2/9A45 STA $0411
      // C2/9A2F BNE ->9A45 / C2/9A45 STA $0411 / C2/9A73 JSR C2/EAC2: the blip belongs to the tab changing, not
      // to the press (Up/Down never move $54: the nav records at $7E:9382). C2/9A70 JSR C2/9B54 builds the new
      // tab's hover with yields; the picture keeps the old hover until then and the blip follows the builder.
      // menu_shell_timing.md.
      if (fm->menu.opt != optWas && !fm->s7[MR_CFG_WORK + 2])          // C2/9A48: unless $0D88, the move forgets every screen's
        for (int k = 0x0412; k <= 0x041A; k++)       //   cursor -- STZ $0415 $0416 $0412 $0413 $0417 $0418 $0419
          if (k != 0x0414) fm->s7[k] = 0;                //   $041A (the Tech tab too: its preview then shows tab 0)
      if (fm->menu.opt != optWas) { fm->menu.stat0412 = fm->menu.statDimSlot = fm->s7[MR_EQUIP_MEMBER_ROW];
                               if (fm->menu.opt == 0) menuEquipWindow(&fm->menu, fm->s7); }                  // C2/9A70 -> C2/9B54 -> C2/A051
      if (fm->menu.opt != optWas) { fm->s7[MR_SCREEN_CELL] = fm->s7[MR_SCREEN_SCROLL] = 0; }   // C2/9A65 STZ $7F / $80
      if (fm->menu.opt != optWas) mbTabStart(fm->s7, fm->menu.opt);   // C2/9A70 JSR C2/9B54, to the builder's first yield
      if (fm->menu.opt != optWas) { fm->menu.ribbonWait = (fm->menu.opt == 2 || fm->menu.opt == 3) ? 1 : 2;
                               if (fm->menu.opt == 4) fm->menu.winDim = fm->menu.winColour;   // C2/CA27, before its yields
                               if (fm->menu.opt == 1) fm->s7[MR_DESC_DRAWN_ID] = fm->s7[MR_DESC_DRAWN_VALUE_ID] = 0xFF; }   // C2/AD5B STA $0D77 (16-bit)
      else menuSfxSilent("ribbon-tab-nomove");
    }
    if (aNew) {                        // A / confirm (C2/9A77-9A81): $0067 := opt+1, $68 := 0,
      mbProgram(fm->s7, 0xBD51);                         //   (C2/9A77 `LDX #BD51 / JSR C2/ED31`: the hover box off)
      fm->menu.enterPending = fm->menu.opt + 1;                //   $0D17 poisoned. C2/9A77 queues no upload: this frame's
      fm->menu.clockKept = 1;                             //   picture is the ribbon's; the screen builds next frame
    }                                                //   (C2/9A26 BMI ->9A77: past C2/9A3A)
    if (bNew) {
      fm->menu.clockKept = 1;                             // (C2/9A28 BVS ->9A95: past C2/9A3A)
      fm->menu.closeReq = 1;                                  // B on the ribbon closes the whole menu (C2/82B4)
      // The close is silent: the brightness ramp back up posts nothing, and there is no $70-resume or
      // $83-undo on the way out.
      menuSfxSilent("menu-close");
    }
  } else if (fm->menu.screen == 1 || fm->menu.screen == 3) {   // ---- Equip/Status (screen 1, C2/9C29) + Tech
    menuEquipInput(&fm->menu, fm->s7, fm->glb, lHeld, rHeld, uHeld, dHeld, aNew, bNew);
  } else if (fm->menu.screen == 2) {                      // ---- Item (screen 2, C2/AA34): Use / Move / Organize
    menuItemInput(&fm->menu, fm->s7, lHeld, rHeld, uHeld, dHeld, aNew, bNew);
  } else if (fm->menu.screen == 4) {                      // ---- CONFIG (screen 4, C2/BF35)
    // The 21-cell machine (disasm/notes/menu2_config_toggles.md): the cursor mover C2/E9E2 walks the
    // nav graph FF/B5A0 (live at $7E:9380), the per-cell handlers off the C2/BFFF table change
    // $0D86..$0D91, and B packs them into $2990-92 on the way out (C2/BF67 -> C2/934F), so a setting
    // is in save record 0 once the player leaves. B is the only exit; X/L/R/Select do nothing.
    { CtMenuConfigIO cio; memset(&cio, 0, sizeof cio);
      cio.a = aNew; cio.b = bNew;
      cio.dir = (rHeld && !fm->menu.prevR) ? 0 : (lHeld && !fm->menu.prevL) ? 1     // C2/E9F4's own scan order,
              : (dHeld && !fm->menu.prevD) ? 2 : (uHeld && !fm->menu.prevU) ? 3 : -1;  // Right, Left, Down, Up
      cio.start = fm->s7[MR_PAD_NEW] & 0x01;             // C2/C186 LDA $F0 / BIT #01: the button itself, new; the
                                                     // editor (substate 2) alone looks at it
      fm->menu.cfgFresh = 0;
      int cfgBack = CtMenuConfigFrame(fm->s7, &fm->menu.cfgCur, &fm->menu.cfgSub, &cio);
      if (cio.winLoad) fm->menu.winColour = fm->s7[MR_CFG_WORK + 6] & 7;   // C2/C13D -> C2/C511 on cell 6's edit
      if (!cfgBack) {                                // C2/BFD4 -> C2/C4BC -> C2/F943, every frame
        CtMenuHost ch; memset(&ch, 0, sizeof ch); ch.mem = fm->s7;
        int nameId = (fm->menu.cfgCur > 11) ? (fm->s7[MR_CFG_BAR_CELL] & 0x0F) : fm->menu.cfgCur;
        int valId = CtMenuConfigBarVal(&ch, nameId);
        if (nameId != fm->s7[MR_DESC_DRAWN_ID]) {                  // 2F967 CMP $0D77 / BEQ: a new name -- name, then value
          fm->s7[MR_DESC_DRAWN_ID] = (uint8_t)nameId; g_cfgPhase = 1; g_cfgNameN = 0; g_cfgValN = 0;
        } else if (!g_cfgPhase && valId != fm->s7[MR_DESC_DRAWN_VALUE_ID]) {   // 2F988 ($00C0 idle) / 2F990 CMP $0D78: the value
          g_cfgPhase = 2; g_cfgValN = 0; fm->s7[MR_DESC_DRAWN_VALUE_ID] = (uint8_t)valId;   //   alone, cleared and typed again
        }
      }
      if (cfgBack) {
        fm->menu.screen = 0;                              // C2/BF6A -> C2/9A98
        menuSfx(fm->s7, 0x00, "back-to-ribbon");         // ... -> C2/9AAA
      } else {
        // The screen's one sound is the blip C2/EAC2 id $00, posted by eleven sites (cursor move, any
        // A, a strip step, entering/leaving each sub-mode, a button re-assign). C2/BF00..C2/C600 has no
        // C2/EACC: nothing here is refused.
        if (cio.blip) menuSfx(fm->s7, 0x00, "config-blip");
        if (cio.apuStereo >= 0) {                    // C2/C028: cmd $F3, param 0 stereo / 1 mono.
          fm->s7[BR_SOUND_CMD] = 0xF3;                         // Staged and dispatched directly, not through
          fm->s7[BR_SOUND_CMD + 1] = (uint8_t)cio.apuStereo;       // the C2/EB03 stager: no throttle, no pan byte.
          fieldSoundFlush(fm->s7);
          g_mnSfxEvents++; g_mnSfxPosts++; g_mnSfxSeen = 1;
          if (getenv("CT_MENUSFX"))
            printf("menusfx-menu: config-stereo -> cmd=F3 param=%02X posted (C2/C028, unthrottled)\n",
                   cio.apuStereo);
        }
      }
    }
  } else if (fm->menu.screen == 0x07 && fm->menu.exchOn) {     // ---- Exchange (screen $07: C2/C7E0, C2/C6B9)
    // C2/E984 decodes A and B on their edge ($00F0); C2/E9E2 walks the graph on $F5 (R, L, D, U: the first set
    // bit). The picker C2/C7E0: A -> C2/C7F7 -> C2/C674 `INC $68`, B -> C2/C7FF (the close), else C2/C805. The
    // second pick C2/C6B9: A -> C2/C6D0, B -> the cancel, both C2/C6DE's one blip and `DEC $68`.
    // menu2_form_screen.md.
    int dir = ((rHeld && !fm->menu.prevR) ? 1 : 0) | ((lHeld && !fm->menu.prevL) ? 2 : 0)
            | ((dHeld && !fm->menu.prevD) ? 4 : 0) | ((uHeld && !fm->menu.prevU) ? 8 : 0);
    int aE = aNew, bE = bNew;
    if (fm->menu.exch68 == 1) {
      if (aE) {
        if (CtMenuExchPick(fm->s7)) { menuSfx(fm->s7, 0x00, "exch-pick"); fm->menu.exch68 = 2;   // C2/C674 ...
                                  fm->menu.formPickTask = 1; }          // ... C2/C6B0 JMP C2/8A31: the Form's slot-6 task
      } else if (bE) {
        if (fm->menu.exchSong) {                          // C2/CC0E-CC1D: `81 08 01 01` (C2/CBF7), the song down
          fm->s7[BR_SOUND_CMD] = 0x81; fm->s7[BR_SOUND_CMD + 1] = 0x08; fm->s7[BR_SOUND_CMD + 2] = 0x01; fm->s7[BR_SOUND_CMD + 3] = 0x01;
          fieldSoundFlush(fm->s7);
          g_mnSfxPosts++; g_mnSfxEvents++; g_mnSfxSeen = 1;
        }
        fm->menu.closeReq = 1;                                // C2/CC20 JSR C2/83CA, then C2/C802 JMP C2/82B2
      } else { if (CtMenuExchMove(fm->s7, dir)) menuSfx(fm->s7, 0x00, "exch-cursor");   // C2/C7EA-C7F3
               fm->menu.formAnimReq = 1; }                // C2/C840 JSR C2/C973
    } else if (fm->menu.exch68 == 2) {
      if (aE || bE) {
        int sw = CtMenuExchSecond(fm->s7, fm->glb, aE);      // C2/C6D0 / C2/C6DE-C70A
        fm->menu.formPickTask = 0;                        // (as the Form's second pick: the picked hand's task ends)
        menuSfx(fm->s7, 0x00, "exch-confirm");           // C2/C6DE, shared by A, B and a refused A
        fm->menu.exch68 = 1;                              // C2/C6E5 DEC $68
        fm->menu.formAnimReq = -1;                        // C2/C6F7: every block's $1811 := 0
        if (sw && getenv("CT_SHOPTRACE"))
          printf("exchange: f%d swap -> party %02X %02X %02X | %02X %02X %02X %02X %02X %02X\n", fm->frameNo,
                 fm->s7[BR_PARTY_CHAR_ID], fm->s7[BR_PARTY_CHAR_ID + 1], fm->s7[BR_PARTY_CHAR_ID + 2], fm->s7[MR_RESERVE_CHAR_ID], fm->s7[MR_RESERVE_CHAR_ID + 1], fm->s7[MR_RESERVE_CHAR_ID + 2], fm->s7[MR_RESERVE_CHAR_ID + 3],
                 fm->s7[MR_RESERVE_CHAR_ID + 4], fm->s7[MR_RESERVE_CHAR_ID + 5]);
      } else { if (CtMenuExchMove(fm->s7, dir)) menuSfx(fm->s7, 0x00, "exch-cursor");   // C2/C6C3-C6CC
               fm->menu.formAnimReq = 1; }
    }
  } else if (fm->menu.screen == 5) {                      // ---- FORM / PARTY-EXCHANGE (screen 5, C2/C621)
    // The picker (ROM $0054, cursor mover C2/C805) rests on a panel of C2/CD2B's array $0F02..$0F0A and
    // skips locked members and empty slots: C2/C805 -> C2/C9AE -> C2/C9CD repeats the graph step while
    // the landed entry has bit 6 or 7. Left/Right do nothing, by data: the graph sends the cursor to
    // cells 3..5, whose entries are 0x80 ($0D36 = 0xFF in the whole X-menu), and C2/C9AE subtracts 3 back.
    uint8_t fpan[9]; CtMenuFormPanels(fm->s7, fm->glb, fpan);
    // C2/C65D / C2/C6B9: A, else B, else the cursor mover C2/C805 -- whose C2/C840 is C2/C973's only caller, so
    // the sprites' requests (the cursor's member walking, the picked one on anim 0B) follow only on a frame
    // without A or B: the pick's anim starts the frame after the A.
    fm->menu.formAnimReq = !aNew && !bNew;
    if ((uHeld && !fm->menu.prevU) || (dHeld && !fm->menu.prevD)) {
      int dir = (dHeld && !fm->menu.prevD) ? +1 : -1, was = fm->menu.formSlot;
      for (int k = 0; k < 3; k++) {
        fm->menu.formSlot = (fm->menu.formSlot + dir + 3) % 3;
        if (!(fpan[fm->menu.formSlot] & 0xC0)) break;          // skip locked (0x40) and empty (0x80)
      }
      // C2/C670 (substate 1) / C2/C6CC (substate 2): the blip fires only when the cursor moves (the
      // `$81 != $54` test of the other screens), so a one-member roster is silent.
      if (fm->menu.formSlot != was) menuSfx(fm->s7, 0x00, "form-cursor");
      else menuSfxSilent("form-cursor-refused");
    }
    if (aNew) {
      if (fm->menu.formPick < 0) { fm->menu.formPick = fm->menu.formSlot;        // first pick (C2/C674 -> $0F00)
                              fm->menu.formPickTask = 1;                // C2/C6B0 JMP C2/8A31: slot 6's task
                              menuSfx(fm->s7, 0x00, "form-pick"); }   // C2/C674, unconditional
      else {
        // C2/C6D0 `BIT $0F0D / BVS` refuses the second pick on a locked panel (bit 6), not on slot equality;
        // C2/C6DE falls into C2/C6E7 either way (picks cleared, one blip). C2/C70C swaps the picked ENTRIES
        // ($0F00/$0F01, stored by C2/C6A8 and C2/C6D5), not the cursor cells. menu2_form_screen.md.
        if (!(fpan[fm->menu.formSlot] & 0x40) && fm->menu.formPick != fm->menu.formSlot)
          CtMenuFormSwap(fm->s7, fpan[fm->menu.formPick] & 0x3F, fpan[fm->menu.formSlot] & 0x3F);   // C2/C70C
        fm->menu.formPick = -1; fm->menu.formPickTask = 0;
        fm->menu.formAnimReq = -1;                                     // C2/C6F7: every block's $1811 := 0
        menuSfx(fm->s7, 0x00, "form-confirm");                        // C2/C6DE, shared by A and B
      }
    }
    if (bNew) {
      if (fm->menu.formPick >= 0) { fm->menu.formPick = -1; fm->menu.formPickTask = 0; fm->menu.formAnimReq = -1;   // B cancels a pending pick
                               menuSfx(fm->s7, 0x00, "form-confirm"); }  // C2/C6DE, the same site
      else {
        fm->menu.screen = 0;                                          // B -> ribbon (C2/C6B3 -> C2/9A98)
        // Form is the one sub-screen that does not jump straight into C2/9A98: C2/C6B3 calls C2/C6E7
        // first, then C2/C6B6 JMP C2/9A98 -> C2/9AAA. Same sound.
        menuSfx(fm->s7, 0x00, "back-to-ribbon");
      }
    }
  } else if (fm->menu.screen == 6 || fm->menu.screen == 0x0B) {   // ---- SAVE (screen 6, C2/CED4; the save point's $0B, C2/D4F0)
    fieldMenuSaveInput(fm, lHeld, rHeld, uHeld, dHeld, aNew, bNew);
  } else {                                           // ---- SUB-SCREEN (2): B returns to the ribbon
    // B goes back to the ribbon (C2/9A98: STZ $0067); it does not close the menu. Not ported: A and
    // the cursor on the other sub-screens. L/R navigation is ribbon-only, so it is not polled here.
    if (bNew) {
      fm->menu.screen = 0;
      menuSfx(fm->s7, 0x00, "back-to-ribbon");           // the shared C2/9A98 -> C2/9AAA exit
    }
  }
}







// fieldMenuScreenInput's arm for the Save screen (6, C2/CED4; the save point's $0B, C2/D4F0). Moved out unchanged (D8).
void fieldMenuSaveInput(FieldMain* fm, int lHeld, int rHeld, int uHeld, int dHeld, int aNew, int bNew) {
  // The slot cursor ($0079, stepped in the C2/D0E5 slot loader) rests on a save slot; Up/Down cycle
  // the 3 slots (wrap). A on a slot writes the save (below). B -> ribbon (C2/CEEC: STZ $0067 /
  // $0068=1, the shared back path C2/9A98), not a menu close.
  if (fm->menu.savePrompt) {
    // Sub-state 2, the overwrite confirm. Up/Down toggle nodes 3 (Yes) and 4 (No) of the graph the
    // slot list walks; A saves only on node 3 (C2/D4BB's `$54 == 3` test), anything else and B
    // cancel. After a save the ROM stays on screen 6 sub-state 1.
    if ((uHeld && !fm->menu.prevU) || (dHeld && !fm->menu.prevD)) {
      int was = fm->menu.savePrompt;
      fm->menu.savePrompt = (fm->menu.savePrompt == 3) ? 4 : 3;
      if (fm->menu.savePrompt != was) menuSfx(fm->s7, 0x00, "save-prompt-cursor");
    }
    if (aNew) {
      int yes = (fm->menu.savePrompt == 3);
      int shown = fm->menu.savePrompt;
      fm->menu.savePrompt = 0;                            // either way the prompt closes ($FF:C191)
      if (yes) { fm->menu.saveDoWrite = 1;                // ... and only Yes falls into C2/CF37, in this frame
                 fm->menu.savePromptShown = shown;        //   (C2/CF7B), C2/D4D5 closing the prompt only after
                 fm->menu.savePromptHold = 2;             //   its two C2/821E yields
                 goto menuSaveWriteArm; }
      else     menuSfx(fm->s7, 0x00, "save-prompt-no");
    } else if (bNew) {
      fm->menu.savePrompt = 0;
      menuSfx(fm->s7, 0x00, "save-prompt-cancel");
    }
    goto menuSaveDone;                               // the slot list does not run while it is up
  }
  { int svWas = fm->menu.saveCur;
    if (uHeld && !fm->menu.prevU) fm->menu.saveCur = (fm->menu.saveCur + CT_MENU_SAVE_SLOTS - 1) % CT_MENU_SAVE_SLOTS;
    if (dHeld && !fm->menu.prevD) fm->menu.saveCur = (fm->menu.saveCur + 1) % CT_MENU_SAVE_SLOTS;
    // C2/CFA5 LDA $54 / STA $79 / CFA9 CMP $7F / STA $7F / CFAD BEQ ->CFB2 / CFAF JSR C2/EAC2
    if (fm->menu.saveCur != svWas) menuSfx(fm->s7, 0x00, "save-cursor"); }
  // A on a slot: C2/CF0A `LDX $79 / LDA $0D49,X / C2/CF0F BEQ ->CF1E` branches on whether the slot
  // already holds a save.
  if (aNew) {
    CtMenuHost sh; memset(&sh, 0, sizeof sh);
    sh.mem = fm->s7; sh.sram = fieldSram(); sh.sramLen = CT_SRAM_BYTES;
    CtMenuSaveSummary ss;
    if (CtMenuSaveSlot(&sh, fm->menu.saveCur, &ss)) {
      // Occupied -> C2/CF11 `JSR C2/EAC2` (id $00, entering the prompt) and C2/CF19 `INC $68` /
      // CF1B `JMP C2/D4BB`: the overwrite-confirm sub-state, seeded $54 = 3 (Yes).
      menuSfx(fm->s7, 0x00, "save-overwrite-prompt");
      fm->menu.savePrompt = 3;
    }
  }
  menuSaveWriteArm:
  if (fm->menu.saveDoWrite || (aNew && fm->menu.savePrompt == 0)) {
    CtMenuHost sh; memset(&sh, 0, sizeof sh);
    sh.mem = fm->s7; sh.sram = fieldSram(); sh.sramLen = CT_SRAM_BYTES;
    CtMenuSaveSummary ss;
    // The write arm is shared, as in the ROM: an empty slot falls into C2/CF37 (C2/CF1E) and a Yes
    // on the prompt jumps to the same routine.
    if (fm->menu.saveDoWrite || !CtMenuSaveSlot(&sh, fm->menu.saveCur, &ss)) {
      fm->menu.saveDoWrite = 0;
      // Empty -> C2/CF1E JSR C2/CF37, whose first four instructions are the jingle:
      //   LDA #19 / STA $1E00 ; LDA #8A / STA $1E01 ; LDA #80 / STA $1E02 ; JSL $C7:0004
      // It stages the mailbox directly, not through C2/EB03, and never touches the throttle $0D76.
      fm->s7[BR_SOUND_CMD] = 0x19; fm->s7[BR_SOUND_CMD + 1] = 0x8A; fm->s7[BR_SOUND_CMD + 2] = 0x80;
      // The trace reads the mailbox back (the bytes about to be sent, and the throttle, still 0).
      uint8_t jc = fm->s7[BR_SOUND_CMD], ji = fm->s7[BR_SOUND_CMD + 1], jp = fm->s7[BR_SOUND_CMD + 2], jt = fm->s7[MR_SFX_THROTTLE];
      fieldSoundFlush(fm->s7);                         // C2/CF46 JSL $C7:0004
      g_mnSfxPosts++; g_mnSfxEvents++; g_mnSfxSeen = 1;
      if (getenv("CT_MENUSFX"))
        printf("menusfx-menu: save-jingle -> cmd=%02X id=%02X pan=%02X posted, $0D76=%d (C2/CF37)\n",
               jc, ji, jp, jt);
      // Then the save: C2/CF4A `LDX $79 / LDA #FF / STA $0D49,X` marks the slot occupied and C2/CF51
      // `JSL $FF:F9FB` packs it into SRAM. The port's slot list reads occupancy back through FF/F9C4's
      // test (C2/D171's), so the $0D49 mark is not needed.
      memcpy(fm->menu.saveShowSram, fieldSram(), sizeof fm->menu.saveShowSram);   // the picture before the write
      fm->menu.saveRowsHold = 2; fm->menu.savePanelHold = 3;
      int ok = CtMenuSaveWrite(fieldSram(), CT_SRAM_BYTES, fm->menu.saveCur,
                               CtWramSys(fieldWram()));
      if (ok) fieldSramStore();                    // the battery
      if (fm->selftest) {
        // Report what landed, read back out of the image: the slot's FF/FBE7 checksum and its $E41B
        // signature, the two words the validity test FF/F9C4 judges the slot by.
        const uint8_t* sr = fieldSram();
        unsigned cs  = sr[SR_SLOT_CHECKSUM + fm->menu.saveCur * 2] | (sr[SR_SLOT_CHECKSUM + 1 + fm->menu.saveCur * 2] << 8);
        unsigned sig = sr[SR_SLOT_SIGNATURE + fm->menu.saveCur * 2] | (sr[SR_SLOT_SIGNATURE + 1 + fm->menu.saveCur * 2] << 8);
        // Printed: the pack length (the record table's eight lengths, 0x0834) and the signature.
        // The checksum value moves with the clock and the party, so `--sramcheck` grades FF/FBE7
        // instead, over a save the ROM made.
        (void)cs;
        // The save number in the slot (+0x059C, "Save #" in C2/D21B). $299C's saturating increment
        // runs before the pack, so a first save on an erased cart records 1.
        unsigned sb = CtMenuSaveSlotBase(fm->menu.saveCur);
        unsigned no = sr[sb + SV_SAVE_COUNT] | (sr[sb + SV_SAVE_COUNT + 1] << 8);
        // The location the pack recorded (record 3, $00:0100), which the C0/0000 reboot re-enters
        // on a load; only the location-change commit writes it.
        unsigned wl = sr[sb + SV_LOCATION] | (sr[sb + SV_LOCATION + 1] << 8);
        // The arrival trio of the record: +0x05F5/+0x05F6 = $0102/$0103, +0x05F7 = $0104 (on the overworld the
        // position in 8-px cells and the facing, C2/3ACB). `play#`/`snap` are FF/FA6B's pair, $30:7FE1 and
        // $299E: the save advances the counter only while the two match. menu2_save_rest.md.
        printf("savewrite: slot=%d %s bytes=0x%04X sig=%04X save#=%u loc=%03X cell=(%d,%d) fac=%d play#=%02X snap=%02X\n",
               fm->menu.saveCur, ok ? "written" : "FAILED", (unsigned)ok, sig, no, wl & 0x1FF,
               sr[sb + SV_LEAD_TILE_X], sr[sb + SV_LEAD_TILE_Y], sr[sb + SV_LEAD_FACING] & 3,
               sr[SR_NEXT_FILE_ID], CtWramSys(fieldWram())[MR_FILE_ID]);
      }
    }
  }
  if (bNew && fm->menu.screen == 0x0B) {
    fm->menu.closeReq = 1;                                  // C2/D516 JMP C2/82B2: the menu closes, back to the field
  } else if (bNew) {
    fm->menu.screen = 0;
    fm->menu.saveHoverPanel = fm->menu.saveCur;              // C2/9B71 -> C2/D0DB: the picture stays (its panel too)
    menuSfx(fm->s7, 0x00, "back-to-ribbon");           // C2/CF5E JMP C2/9A98 -> C2/9AAA
  }
  menuSaveDone: ;
}
