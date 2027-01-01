// The X menu's phase 2 in the field host (field_menu.h).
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
#include "game_frame.h"
#include "frame_phases.h"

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
    if (fm->args.selftest && fm->probe.loaderShot != row) { fm->probe.loaderShot = row;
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

// What the menu's rules read and may ask of this program (menu_input.h).
void fieldMenuInputOf(FieldMain* fm, CtMenuHost* lh, CtMenuInput* in) {
  const uint8_t* const grid = NAME_GRID;
  fieldLoaderHost(lh);
  *in = (CtMenuInput){ .ms = &fm->menu, .wr = fm->s7, .glb = fm->glb, .shop = &menuShop, .loader = lh, .vm = fm->f.vm,
    .sram = fieldSram(), .sramStore = fieldSramStore, .repair = fieldSaveRepair, .plusImage = fieldSaveRepairPlus,
    .nameGrid = grid, .nameFrames = nameBuildFrames(), .padSerial = fm->pad.serial, .eraseOnePad = CtSettingsGet()->eraseOnePad,
    .frameNo = fm->frameNo, .trace = fm->args.selftest };
}

// The menu's phase 2 (the mode-1 main screen, the module-owned frame): moved out of fieldMenuPhaseFrame unchanged (D8).
void fieldMenuShellFrame(FieldMain* fm) {
  menuShellStep(&fm->menu, fm->s7);
  CtMenuHost lh; CtMenuInput in; fieldMenuInputOf(fm, &lh, &in);
  menuInput(&in);   // the menu's input: the ribbon and every screen's cursor.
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
  menuFiguresStep(&in, &mh);
  // --menutest: the animating member's pose, frame by frame, run-length encoded, so the timing is
  // checked too (C2/F750's second `DEC $13` is the difference between a 7- and an 8-frame pose).
  if (fm->args.menuTest && fm->menu.screen == 5 && fm->menu.t >= 1 && fm->menu.t <= CT_MSPRSEQ_N) {
    uint8_t fp8[9]; CtMenuFormPanels(fm->s7, fm->glb, fp8);
    int rs = fp8[fm->menu.formSlot] & 0x3F, cc = fm->s7[BR_PARTY_CHAR_ID + rs] & 7;
    fm->probe.menuSprChar = cc; fm->probe.menuSprSeq[fm->menu.t - 1] = (uint8_t)CtMenuSprPose(&mh, cc);
  }
  if (fm->args.menuTest && fm->menu.t == CT_MSPRSEQ_N && fm->probe.menuSprChar >= 0) {
    char sq[256]; int sn = 0;
    for (int i = 0; i < CT_MSPRSEQ_N; ) {
      int j = i; while (j < CT_MSPRSEQ_N && fm->probe.menuSprSeq[j] == fm->probe.menuSprSeq[i]) j++;
      sn += snprintf(sq + sn, sizeof sq - sn, "%s%02X*%d", i ? "," : "", fm->probe.menuSprSeq[i], j - i);
      i = j;
    }
    printf("menuspr: char=%d seq=%s\n", fm->probe.menuSprChar, sq);
  }
  fieldMenuDrawBegin(fm, &mh);
  fieldMenuPictureFill(fm, &mh, &g_frame.menu);
  g_frame.kind = CT_FRAME_MENU;
  frameDraw(fm);
  fieldMenuDrawDone(fm, &mh);
  frameDumps(fm);                                            // (a probe's, of a menu's frames too)
  menuHoldsStep(&fm->menu);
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
  if (fm->args.menuTest && fm->menu.t == 20) {                       // settled menu frame: capture + assert the data
    CtMenuPanel P[3]; char dat[192]; int dn = 0;
    fm->probe.menuParty = 0; dat[0] = 0;
    for (int sl = 0; sl < 3; sl++)
      if (CtMenuPanelData(fm->s7, sl, &P[fm->probe.menuParty])) {
        dn += snprintf(dat + dn, sizeof dat - dn, "%s%s LV%d HP %d/%d MP %d/%d", fm->probe.menuParty ? "; " : "",
                       P[fm->probe.menuParty].name, P[fm->probe.menuParty].lv, P[fm->probe.menuParty].hp, P[fm->probe.menuParty].hpMax, P[fm->probe.menuParty].mp, P[fm->probe.menuParty].mpMax);
        fm->probe.menuParty++;
      }
    fm->probe.menuFnv = 2166136261u;
    for (size_t i = 0; i < (size_t)CAMW * CAMH * 3; i++) fm->probe.menuFnv = (fm->probe.menuFnv ^ fm->fb[i]) * 16777619u;
    int hh = fm->s7[MR_PLAY_CLOCK_HOUR_TENS] * 10 + fm->s7[MR_PLAY_CLOCK_HOUR_UNITS], mm2 = fm->s7[MR_PLAY_CLOCK_MINUTE_TENS] * 10 + fm->s7[MR_PLAY_CLOCK_MINUTE_UNITS];
    int gold = fm->s7[BR_GOLD] | (fm->s7[BR_GOLD + 1] << 8) | (fm->s7[BR_GOLD + 2] << 16);
    printf("menutest: menu f%d panels=%d [%s] time %02d:%02d gold %d fnv32=%08X\n",
           fm->frameNo, fm->probe.menuParty, dat, hh, mm2, gold, fm->probe.menuFnv);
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
    if (fm->args.shot) {                                        // --menutest <wram> --selftest out.raw: dump the
      FILE* fp = fopen(fm->args.shot, "wb");                    // composed menu frame for visual layout checks
      if (fp) { uint32_t w2 = CAMW, h2 = CAMH; fwrite(&w2, 4, 1, fp); fwrite(&h2, 4, 1, fp);
                fwrite(fm->fb, (size_t)CAMW * CAMH * 3, 1, fp); fclose(fp); }
    }
    // the pinned oracle panel values (m1_gato_menu / gato_t0 capture; menu_entry.md sec. 1)
    fm->probe.menuHp[0] = fm->probe.menuParty > 0 ? P[0].hp : 0; fm->probe.menuHp[1] = fm->probe.menuParty > 0 ? P[0].hpMax : 0;
    fm->probe.menuHp[2] = fm->probe.menuParty > 1 ? P[1].hp : 0; fm->probe.menuHp[3] = fm->probe.menuParty > 1 ? P[1].hpMax : 0;
    fm->probe.menuDataOk = (fm->probe.menuParty == 2
                && P[0].lv == 1 && P[0].hp == 70 && P[0].hpMax == 70 && P[0].mp == 8 && P[0].mpMax == 8
                && P[1].lv == 1 && P[1].hp == 65 && P[1].hpMax == 65 && P[1].mp == 12 && P[1].mpMax == 12
                && hh == 8 && mm2 == 28 && gold == 400);
    // (do not close here: the ribbon canary is captured; the Item screen is driven below)
  }
  if (fm->args.menuTest) {
    fieldMenuTestFrame(fm, &mh, &fm->menu.closeReq);   // the --menutest drive's frame (moved out of main() unchanged, D8; mh / fm->menu.closeReq by pointer)
  }
  // The picture: the $0D10 this frame's logic leaves for the NMI (C2/8455-845B), shown with the rest of the
  // frame's uploads: black through P+1, then 2, 4 .. 14, 15 over P+2..P+9 (sec. 2.4).
  // C2/82B2 (a close this frame) kills every task, so the image freezes (the OAM is unchanged up to the RTL,
  // sec. 3.1); then C2/834D and C2/83CA's fade-out, -2 a frame from what the fade-in reached.
  if (fm->menu.closeReq) memcpy(fm->menuFrozen, fm->fb, (size_t)CAMW * CAMH * 3);   // the undimmed image
  if (fm->menu.closeReq) {
    fm->menu.bri = (fm->menu.bri - 2 < 0) ? 0 : fm->menu.bri - 2;    // C2/83DA .. the first step lands on the B frame itself
    fm->menu.phase = MENU_PHASE_CLOSING; fm->menu.t = 0;
  }
  // The level as drawn is the frame's screen part (frame.h CtFrameScreen): filled here, applied from it.
  g_frame.screen = (CtFrameScreen){ .level = fm->menu.bri, .levelOver = 15, .over = 0, .blankFrom = CAMH, .motLevel = fm->menu.bri };
  { const CtFrameScreen* scr = &g_frame.screen;
    if (scr->level < 15) {
      if (scr->level <= 0) memset(fm->fb, 0, (size_t)CAMW * CAMH * 3);
      else for (size_t i = 0; i < (size_t)CAMW * CAMH * 3; i++) fm->fb[i] = (uint8_t)(fm->fb[i] * scr->level / 15);
    } }
  fm->s7[MR_INIDISP_SHADOW] = (uint8_t)fm->menu.bri;                       // $0D10, the shadow C2/83F5 writes (the NMI's INIDISP byte)
}

// The exchange (screen $07) as a picture: the open screen's picture, and its close's fade over the live one.
void fieldMenuExchFill(const FieldMain* fm, const CtMenuHost* mh, CtFrameMenu* f) {
  CtMenuExchState st = {
    .pickBlink = !(fm->s7[MR_HAND_BLINK_MASK] & 1),
    .waveNext = fm->menu.exchWaveP >= 0 && !((fm->frameNo + 1 - fm->menu.exchWaveP) & 1) &&
                fm->menu.exchSong != 2 && !fm->menu.exchHold,                  // (the task's next step)
    .figure = fm->menu.exchFig };
  f->kind = CT_MENU_PIC_EXCHANGE; f->ribbon = -1; f->host = *mh;
  CtMenuExchFill(mh, &st, &f->exchange);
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

// The ribbon: the selected option's own screen, live behind the floating command box (no cursor and no hand: it is not
// entered), and the box over it.
static void fieldMenuRibbonFill(const CtMenuHost* mh, const CtMenuRibbonState* s, CtFrameMenu* f) {
  f->ribbon = s->opt;
  switch (s->opt) {
    case 0: {                                                      // Equip/Status: it follows the kept member
      const CtMenuEquipState st = { .view = CT_EQUIP_SELECT, .preview = 1, .row = s->memberRow,
                                    .memberScroll = s->memberScroll, .brightRow = s->memberRow };
      CtMenuEquipFill(mh, &st, &f->equip); f->kind = CT_MENU_PIC_EQUIP; break; }
    case 1: {
      // Item: the list at its kept scroll. No rows while the bag is confiscated: C2/AD91-AD98 `LDA $0D7E / BNE` -> the
      // ribbon's Item builder (C2/AD50) skips the row builder C2/AE43, and the back-to-ribbon exit C2/ADC3 only restores
      // the bag (C2/9121), so the rows stay as C2/ADD0's emptied list left them (leg 125, the Blackbird).
      const CtMenuItemState st = { .preview = 1, .cell = -1, .picked = -1, .info = -1, .scroll = s->itemScroll, .noRows = s->itemNoRows };
      CtMenuItemFill(mh, &st, &f->item); f->kind = CT_MENU_PIC_ITEM; break; }
    case 2: {                                                      // Tech: the party and the tabs alone
      const CtMenuTechState st = { .preview = 1, .row = -1, .selSlot = -1, .memberScroll = s->techScroll, .noList = 1, .tgt = -1,
                                   .colRow = -1, .pageTop = -1, .tab = s->techTab };
      CtMenuTechFill(mh, &st, &f->tech); f->kind = CT_MENU_PIC_TECH; break; }
    case 3: {                                                      // Config: no bottom bar
      const CtMenuConfigState st = { .cell = -1, .nameN = -1, .valN = -1 };
      CtMenuConfigFill(mh, &st, &f->config); f->kind = CT_MENU_PIC_CONFIG; break; }
    case 4: {                                                      // Form: the entered screen is this and one hand
      const CtMenuFormState st = { .preview = 1, .cursor = -1, .picked = -1 };
      CtMenuFormFill(mh, &st, &f->form); f->kind = CT_MENU_PIC_FORM; break; }
    case 5: {                                                      // Save: every row bright
      const CtMenuSaveState st = { .cursor = -1, .hoverPanel = s->savePanel };
      CtMenuSaveFill(mh, &st, &f->save); f->kind = CT_MENU_PIC_SAVE; break; }
  }
}

// The open screen as a picture (game_frame.h CtFrameMenu): the load list, the selector, the shop, the ribbon, Equip/Status,
// Item, Tech, Config, Exchange, Form, Save and the placeholders, over the host mh the frame set up. It reads and fills; the
// drawing is menu_pic.c's CtMenuPictureDraw. What a frame of the menu leaves for the next one is fieldMenuDrawBegin's and
// fieldMenuDrawDone's.
void fieldMenuPictureFill(const FieldMain* fm, const CtMenuHost* mh, CtFrameMenu* f) {
  f->kind = CT_MENU_PIC_KEPT; f->ribbon = -1; f->screen = fm->menu.screen; f->host = *mh;
  if (fm->menu.screen == 0x0E) {                                    // screen $0E: the load list
    CtMenuHost lh2; fieldLoaderHost(&lh2);
    if (fm->menu.ldrAskEnd == 1) lh2.sram = g_menuSramBefore; else if (fm->menu.ldrAskEnd == 2) lh2.sramPanel = g_menuSramBefore;
    CtMenuLoaderFill(&lh2, fm->menu.ldrCur, fm->menu.ldrAsk, &fm->menu.ldrPlus, &f->save);
    f->host = lh2; f->kind = CT_MENU_PIC_LOAD;
  } else
  if (fm->menu.screen == 0x0D) {                                    // screen $0D: the selector ($68 = 2, and C2/83CA's
    if (fm->menu.name68 == 2)                                       //   fade-out over it), the naming ($68 = 4 / 1)
    { if (getenv("CT_NAMETRACE")) printf("naming: f%d atb row=%d step=%d bri=%d\n", fm->frameNo, fm->menu.atbSelRow, fm->menu.atbTypeStep, fm->menu.bri);
      CtMenuAtbSelFill(mh, fm->menu.atbSelRow, &f->atbSel);
      f->kind = CT_MENU_PIC_MODE; }
    else if (fm->menu.name68 == 1 || fm->menu.name68 == 4)
      { fieldNamingFill(fm, &f->naming);
        f->kind = CT_MENU_PIC_NAME; }
    else f->kind = CT_MENU_PIC_BLACK;
  } else
  if (fm->menu.screen == 0x0C) {                                    // the shop (screen $0C)
    CtMenuShopFill(mh, &menuShop, &f->shop);
    f->kind = CT_MENU_PIC_SHOP;
  }
  else if (fm->menu.screen == 0) {                                  // the ribbon
    // While C2/9B54 builds the next tab the old hover stays on screen, as it was built (kept at the move)
    const CtMenuRibbonState s = fm->menu.ribbonWait > 0 ? fm->menu.hover : menuRibbonState(&fm->menu, fm->s7);
    fieldMenuRibbonFill(mh, &s, f);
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
    CtMenuEquipFill(mh, &s, &f->equip);
    f->kind = CT_MENU_PIC_EQUIP;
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
    CtMenuItemFill(mh, &it, &f->item);
    f->kind = CT_MENU_PIC_ITEM;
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
    CtMenuTechFill(mh, &te, &f->tech);
    f->kind = CT_MENU_PIC_TECH;
  }
  else if (fm->menu.screen == 4) {                                  // Config
    CtMenuConfigState cs = { .cell = fm->menu.cfgCur, .fresh = fm->menu.cfgFresh, .nameN = g_cfgNameN, .valN = g_cfgValN };
    CtMenuConfigFill(mh, &cs, &f->config);
    f->kind = CT_MENU_PIC_CONFIG;
  }
  else if (fm->menu.screen == 0x07 && fm->menu.exchOn) fieldMenuExchFill(fm, mh, f);   // Exchange (screen $07)
  else if (fm->menu.screen == 5) {                                  // Form
    CtMenuFormState st = {
      .cursor = fm->menu.formSlot, .picked = fm->menu.formPick,
      // the picked hand: C2/8A45 shows it while C2/8B6E's $0DA0 bit 0 is clear (`BCS` skips the draw); the Item's
      // pinned hand shows while it is set
      .pickBlink = !(fm->s7[MR_HAND_BLINK_MASK] & 1) };
    CtMenuFormFill(mh, &st, &f->form);
    f->kind = CT_MENU_PIC_FORM;
  }
  else if (fm->menu.screen == 6 || fm->menu.screen == 0x0B) {                    // Save (C2/CED4)
    CtMenuSaveState sv = { .cursor = fm->menu.saveCur, .hoverPanel = -1,
                           .prompt = fm->menu.savePrompt ? fm->menu.savePrompt
                                   : fm->menu.savePromptHold > 0 ? fm->menu.savePromptShown : 0 };
    CtMenuSaveFill(mh, &sv, &f->save);
    f->kind = CT_MENU_PIC_SAVE;
  }
  else f->kind = CT_MENU_PIC_NONE;
}

