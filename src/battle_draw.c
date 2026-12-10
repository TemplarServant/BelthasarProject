// battle_draw.c - the battle's picture: the HUD strip, the combatants (the stance, the pose engines, the enemies'
// sheets), the effects' sprites, the popups, the results box and the target hand, drawn over the picture the host's
// compositor made (field_canvas.h). The battle's logic is battle.c; the host (field.c) calls these through
// battle_draw.h on the frames a fight is on screen.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>
#include "romview.h"
#include "scene.h"
#include "assets.h"
#include "ct_vm.h"
#include "battle.h"
#include "objslot.h"
#include "motion.h"
#include "tileanim.h"
#include "menu.h"
#include "move.h"
#include "world.h"
#include "field_cost.h"
#include "title_intro.h"
#include "seq_xlat.h"
#include "seq_race.h"
#include "tables/battle_hud.h"  // battle HUD strip (battle_hud_render.md)
#include "tables/battle_stance.h"  // battle-entry stance OBJs (battle_stance.md)
#include "tables/battle_anim.h"    // attack/idle keyframes and trajectories (battle_actionfx.md A2/A3).
                            //   ctBattleAnimTiles[6]/[7] (GATO idle) are fixtures for ctAnimengSelfcheck.
#include "tables/battle_anim_add.h"// Crono idle variants, GATO claw swipe (still used by stage 2), ctGatoIdleTrajV2:
                            //   otherwise fixtures; the anim engine's idle tick draws these.
// The GATO pose engine (battle_anim_engine.md sec. B.1): E3 sprite-assembly records, the per-facing pose windows
// and the $7F8000 sheet fixture.
#include "tables/animeng_e3_gato.h"
#include "tables/animeng_e4_gato.h"
#include "tables/animeng_sheet_gato.h"
// The PC pose engine, Crono and Marle (battle_anim_engine.md sec. B.3); the same builder as GATO.
#include "tables/animeng_e3_pc.h"     // sprite-assembly records: Crono $DC27B0, Marle $DC9AD8 (sparse)
#include "tables/animeng_sheet_pc.h"  // sheets: Crono $D272C0, Marle $D40000 (uncompressed in ROM)
#include "tables/animeng_e4_pc.h"     // pose selections: idle cycle, attack ladder, foot origins
#include "tables/battle_gato_atkfaces.h" // GATO attack poses up/left/right (battle_animeng_corpus.md)
#include "tables/battle_fx.h"      // damage digits, rise table, hurt-flash palette (battle_actionfx.md)
#include "tables/battle_dissolve.h"// enemy-death dissolve (battle_dissolve.md)
#include "tables/battle_marleatk.h"// Marle's crossbow attack (battle_actionfx.md)
#include "field_canvas.h"
#include "battle_draw.h"

// ---- Battle HUD strip ----
// Drawn over the composed field at renderY CT_BHUD_Y0..+CT_BHUD_H (160..207, or 8..55 for a top strip) from the strip's
// VRAM image (battle.c CtBattleStripVram; disasm/notes/battle_hud_upload_pipeline.md): the tilemap at word $7800 as the
// ROM's NMI last uploaded it (BG1 rows 16..21 the window frames, BG3 rows 0..8 the text), never the live state, so
// every change shows on the frame the cartridge shows it.
// The whole strip chrome (window bodies with the per-line COLDATA gradient, ch5 HDMA $2132 add on lines 160-183 and
// subtract on 184-206, the dither in the BG1 4bpp tiles at char word 0x1000; the bevel frames, separators and outer
// frame) is the opaque BG1 layer. The subscreen is BG1+BG3 and CGWSEL=0, so the field never shows through. Its tiles
// and colours are the field window's in the player's Window Color, $2991 & 7 (battleHudRenderStrip); the BG3 text is
// drawn on top.
static int g_bhudStripDy;         // the strip's Y origin (0 = the bottom layout, -152 = top), set by battleHudRenderStrip
char g_bhudShotBand[32];   // the iris band measured on the live compose (CT_BATTLESHOT_FIELD)
// ASCII -> CT textcode: the inverse of battle.c's ctChar() (battle_boot.md Section 4):
// 'A'-'Z'=0xA0-0xB9, 'a'-'z'=0xBA-0xD3, '0'-'9'=0xD4-0xDD, space=0xFF (else: unmapped -> space; ctChar's
// own ASCII decode -- which CtBattleEnemyName uses -- only ever emits letters/digits/space/'?').
static int battleHudCtEncode(char c) {
  if (c >= 'A' && c <= 'Z') return 0xA0 + (c - 'A');
  if (c >= 'a' && c <= 'z') return 0xBA + (c - 'a');
  if (c >= '0' && c <= '9') return 0xD4 + (c - '0');
  if (c == ':') return 0xE3;   // the submenu-panel separators (oracle strip tilemap, battle_ai_interp.md sec. 15:
  if (c == '-') return 0xEB;   //   the item ": count" colon + the tech MP-column "cur - cost" dash)
  return 0xFF;
}
// Seed char-id's battle-HUD name record $7E2C23 (6 bytes: <=5 CT glyph codes + $00) from an ASCII name, as the naming
// screen writes the records the new-game script fills (battle_hud_names_blink.md sec. C1). Letters and digits map
// exactly; any other glyph encodes to 0xFF (the HUD's space; a mid-name 0xFF is drawn, not a terminator).
// Not derived: the CT codes of non-letter symbols.
void battleHudSeedName7E(uint8_t* s7, int id, const char* nm) {
  if (!s7 || id < 0 || id >= 8 || !nm) return;
  int i = 0;
  for (; i < 5 && nm[i]; i++) s7[0x2C23 + id * 6 + i] = (uint8_t)battleHudCtEncode(nm[i]);
  if (i < 6) s7[0x2C23 + id * 6 + i] = 0x00;   // terminator (record width 6 = <=5 codes + $00)
}
// ---- Strip's visible band (disasm/notes/battle_hud_band_anim.md) ----
// The strip is revealed and hidden by a 23-step centred iris, kept in the table HDMA channel 0 reads, $7E:C867 (ch0 ->
// $2107, the BG tilemap bases). Every preset CE/EE6E installs puts the strip's register block $BE9B behind one entry of
// it, which CD/053C / CD/0577 step by two lines (its neighbours by one); a preset with no such entry (08, the boot's
// D1/F3F4; 0E, the close's end CD/03E3) has no strip on screen. So the band is read from the table, not inferred from
// the animator's mode (the close's last step leaves $CA1E = 00 while the band is still two lines).
// HDMA applies entry k from the line after its counter loads, so the entry's first line is the fb row `acc`. Returns 0
// when no entry points at $BE9B.
// The message window shares the block: the presets that carry the top box ($CCEC = $10 added to the id, D1/FE5E) put it
// behind a second $BE9B entry on the side opposite the strip. So the strip's entry is the one inside the strip's own
// rows (y0..y0+47, the side $2989 bit 1 picks).
static int ctBattleHudBand(const uint8_t* mem, int* top, int* lines) {
  int acc = 0;
  int y0 = CT_BHUD_Y0 + (battleWindowsBottom(mem) ? 0 : (CT_BHUD_Y0_TOP - CT_BHUD_Y0));
  for (int a = 0xC867; a + 2 < 0xC867 + 0x1E; a += 3) {           // the 0x1E bytes CE/EE6E's MVN copies
    int c = mem[a];
    if (!c) break;                                                  // the table's end
    int n = (c & 0x80) ? ((c & 0x7F) ? (c & 0x7F) : 0x80) : c;      // bit 7 = repeat mode; the count is bits 0..6
    if ((mem[a + 1] | (mem[a + 2] << 8)) == 0xBE9B && acc < y0 + CT_BHUD_H && acc + n > y0) {
      *top = acc; *lines = n; return 1;
    }
    acc += n;
  }
  return 0;
}
static void battleHudRenderStrip(uint8_t* fb, const uint8_t* mem, const uint8_t* vram) {
  if (!mem || !vram || !menuFont) return;
  // ---- Strip origin (disasm/notes/battle_hud_strip_position.md) ----
  // The HUD has two resting positions and each battle picks one: CF/FB86 `LDA $2989 / AND #02 / LSR A / STA $EC`
  // ($2989 = field op 0xD8's first immediate, the battle's flags byte), D1/F1DF latches it into $CA22, and D1/FE4C /
  // CD/05D7 add $CA22 to the HDMA band preset id CE/EE6E installs. $CA22 = 1 -> renderY 160..207, 0 -> renderY 8..55:
  // the battle's start side (the op-0xD8 operand), then Y flips it (CD/092F); the strip is only translated.
  int bottom = battleWindowsBottom(mem);
  g_bhudStripDy = bottom ? 0 : (CT_BHUD_Y0_TOP - CT_BHUD_Y0);
  // The palettes the strip's BG3 words name (2 = 29xx white, 3 = 2Dxx grey): CGRAM 8..15 as baked (the two phase
  // captures carry the same bytes).
  const uint8_t (*pal8)[4][3] = ctBattleHudPalCmd;
  // 1. BG1, the frame rows 16..21 of the tilemap at $7800, from what the NMI last uploaded there (CF/E384 `$99E2`; the
  //    boot's CC/E1B0). The layer is opaque. Details: disasm/notes/battle_hud_render.md.
  //    The window is the field's, in the player's Window Color: the frame words name tiles F0..FF and 3FC..3FF of the
  //    $1000 char base, palette 0, which no battle code loads (the location load's C0/6E5C and C0/70E9 put them there;
  //    fieldWindowFromRom, fieldPaletteText), and CC/E6EC keeps row 0's colours. A pixel is the tile's 4bpp colour p,
  //    coloured CGRAM[pal * 16 + p] from the live page $2200, then the line's colour math. A tile outside the two runs
  //    is black.
  //    The gradient is channel 5's colour math ($C948: CGWSEL CGADSUB COLDATA SETINI), walked from line 0 as the HDMA
  //    walks it (btFxCompose): a repeat entry transfers its next record every line, a plain one once; COLDATA sets the
  //    components its bits 5-7 name. Only the fixed colour is modelled (CGWSEL bit 1 clear in every band record);
  //    CGADSUB bit 0 applies it to BG1, bit 5 to the backdrop, bit 7 subtracts, bit 6 halves.
  long romLen = 0; const uint8_t* rom = CtBattleRom(&romLen);
  const uint8_t* winTiles = CtRomPtr(rom, romLen, 0x3F9E10L + (long)(mem[0x2991] & 7) * 0x280, 0x280);   // C0/6E5C's source
  uint8_t mathOp[CT_BHUD_H], mathFix[CT_BHUD_H][3];
  {
    int sy0 = CT_BHUD_Y0 + g_bhudStripDy, acc = 0, ind = 0, n = 0, rep = 0, a = 0xC948;
    uint8_t op = 0, fix[3] = { 0, 0, 0 };
    for (int line = 0; line < sy0 + CT_BHUD_H; line++) {
      if (line == acc + n) {                                        // the next entry (or the table's end: registers hold)
        int c = mem[a];
        if (!c || a >= 0xC948 + 0x1E) { n = 0x7FFF; ind = -1; }
        else { acc = line; n = (c & 0x7F) ? (c & 0x7F) : 0x80; rep = c & 0x80; ind = mem[a + 1] | (mem[a + 2] << 8); a += 3; }
      }
      if (ind >= 0 && (rep || line == acc)) {
        int r = (ind + 4 * (rep ? line - acc : 0)) & 0xFFFF;
        uint8_t cd = mem[(r + 2) & 0xFFFF];
        op = mem[(r + 1) & 0xFFFF];
        if (cd & 0x20) fix[0] = cd & 0x1F;
        if (cd & 0x40) fix[1] = cd & 0x1F;
        if (cd & 0x80) fix[2] = cd & 0x1F;
      }
      if (line >= sy0) { mathOp[line - sy0] = op; memcpy(mathFix[line - sy0], fix, 3); }
    }
  }
  for (int ry = 0; ry < CT_BHUD_H; ry++) {
    int y = CT_BHUD_Y0 + g_bhudStripDy + ry;
    for (int col = 0; col < 32; col++) {
      int a = CT_BSTRIP_FRAME_OFS + (ry >> 3) * 0x40 + col * 2;
      uint16_t w = (uint16_t)(vram[a] | (vram[a + 1] << 8));
      int t = w & 0x3FF, k = (t >= 0xF0 && t <= 0xFF) ? t - 0xF0 : (t >= 0x3FC) ? 16 + (t - 0x3FC) : -1;
      int ty = (w & 0x8000) ? 7 - (ry & 7) : (ry & 7);
      for (int x = col * 8; x < col * 8 + 8; x++) {
        if (k < 0 || !winTiles) { plot(fb, x, y, 0, 0, 0); continue; }
        int tx = (w & 0x4000) ? 7 - (x & 7) : (x & 7), b = 7 - tx;
        const uint8_t* g = winTiles + k * 32 + ty * 2;
        int p = ((g[0] >> b) & 1) | (((g[1] >> b) & 1) << 1) | (((g[16] >> b) & 1) << 2) | (((g[17] >> b) & 1) << 3);
        int ci = p ? ((w >> 10) & 7) * 16 + p : 0;
        int cw = mem[0x2200 + ci * 2] | (mem[0x2201 + ci * 2] << 8);
        uint8_t op = mathOp[ry], rgb[3];
        for (int c = 0; c < 3; c++) {
          int c5 = (cw >> (5 * c)) & 0x1F;
          if (op & (p ? 0x01 : 0x20)) {
            c5 = (op & 0x80) ? c5 - mathFix[ry][c] : c5 + mathFix[ry][c];
            if (op & 0x40) c5 >>= 1;
            c5 = c5 < 0 ? 0 : c5 > 31 ? 31 : c5;
          }
          rgb[c] = (uint8_t)((c5 << 3) | (c5 >> 2));
        }
        plot(fb, x, y, rgb[0], rgb[1], rgb[2]);
      }
    }
  }
  // 2. BG3, the text rows of the same tilemap, from what the NMI last uploaded (CF/E338: the posted $0CC0 command level,
  //    $A6E1 tech list or $0E80 item list into rows 1..6; rows 0 and 7..8 the boot's CC/E0AF), every cell as its word
  //    says: tile w & 3FF, palette (w >> 10) & 7, V-flip bit 15, H-flip bit 14.
  //    Which line: per strip line the HDMA's BG3 scroll record, 4 bytes from $BEAB (top strip) or $BF6B (bottom), staged
  //    by D1/F388-F3C2 at the boot, so scanline S = renderY + 1 shows BG3 line (S + VOFS) & FF.
  //    Which cells draw: mode 1 with BG3's priority bit ($2105 bit 3): a word with the priority bit (13) is the front
  //    layer; one without it is the back layer, hidden under BG1's opaque window. Every glyph word the ROM writes has it
  //    (font tile 0x100 + code; the battle VRAM's char base $A000 holds CT_ASSET_MENUFONT); cleared cells do not.
  int tbl = bottom ? 0xBF6B : 0xBEAB;
  for (int ry = 0; ry < CT_BHUD_H; ry++) {
    int y = CT_BHUD_Y0 + g_bhudStripDy + ry;
    if (y < 0 || y >= CAMH) continue;
    int rec = tbl + ry * 4;
    int hofs = (mem[rec] | (mem[rec + 1] << 8)) & 0x3FF, vofs = (mem[rec + 2] | (mem[rec + 3] << 8)) & 0x3FF;
    int line = (y + 1 + vofs) & 0xFF, row = line >> 3, fine = line & 7;
    if (row * 0x40 + 0x40 > CT_BSTRIP_TEXT_SIZE) continue;               // (the image holds rows 0..8)
    for (int x = 0; x < CAMW; x++) {
      int bx = (x + hofs) & 0xFF, a = row * 0x40 + (bx >> 3) * 2;
      uint16_t w = (uint16_t)(vram[a] | (vram[a + 1] << 8));
      int tile = w & 0x3FF;
      if (!(w & 0x2000) || tile < 0x100 || tile >= 0x200) continue;
      const uint8_t* g = menuFont + (tile - 0x100) * 16;
      int fy = (w & 0x8000) ? 7 - fine : fine, px = bx & 7, bit = (w & 0x4000) ? px : 7 - px;
      int v = ((g[fy * 2] >> bit) & 1) | (((g[fy * 2 + 1] >> bit) & 1) << 1);
      if (!v) continue;
      const uint8_t* c = pal8[(w >> 10) & 7][v];
      plot(fb, x, y, c[0], c[1], c[2]);
    }
  }
}
// The strip drawn through the iris band. The passes above write at absolute framebuffer positions; the band is applied
// by restoring the rows it does not cover, as the HDMA leaves the frame underneath outside the band. A full band
// touches nothing.
// `vram` is the strip's VRAM image (CtBattleStripVram of the live host); NULL for a WRAM-only fixture, whose image is
// then what the NMI would upload from it (CtBattleStripVramSeed).
void CtBattleHudRender(uint8_t* fb, const uint8_t* mem, const uint8_t* vram) {
  if (!mem) return;
  static uint8_t seed[CT_BSTRIP_VRAM_SIZE];
  if (!vram) { CtBattleStripVramSeed(mem, seed); vram = seed; }
  int top = 0, n = 0;
  if (!ctBattleHudBand(mem, &top, &n) || n <= 0) return;  // no strip entry installed: the strip is not on screen
  int y0 = CT_BHUD_Y0 + (battleWindowsBottom(mem) ? 0 : (CT_BHUD_Y0_TOP - CT_BHUD_Y0));   // same origin as the strip
  int r0 = top - y0, r1 = r0 + n - 1;                      // the band, in strip rows (the centred iris: [23-s, 24+s])
  for (int r = r0 < 0 ? 0 : r0; r <= r1 && r < CT_BHUD_H; r++)   // (the rows it draws, for the widescreen's assembly)
    if (y0 + r + g_fillBoxDy >= 0 && y0 + r + g_fillBoxDy < CAMH) g_bBoxRow[y0 + r + g_fillBoxDy] = 1;
  if (r0 <= 0 && r1 >= CT_BHUD_H - 1) { battleHudRenderStrip(fb, mem, vram); return; }   // whole strip
  static uint8_t keep[CT_BHUD_H][256 * 3];
  for (int r = 0; r < CT_BHUD_H; r++)
    memcpy(keep[r], fb + ((size_t)(y0 + r) * CAMW) * 3, 256 * 3);
  battleHudRenderStrip(fb, mem, vram);
  for (int r = 0; r < CT_BHUD_H; r++)
    if (r < r0 || r > r1)
      memcpy(fb + ((size_t)(y0 + r) * CAMW) * 3, keep[r], 256 * 3);
}

// ---- Battle entry stance (disasm/notes/battle_stance.md part 2) ----
// The battle module clears the field object arrays at boot (C1:CE04) and builds its own OAM $7E0700 of combatant sprites
// only, so the field object layer is suppressed in the battle compose (the caller) and the combatants are drawn here
// over the field BG; the HUD strip draws over them. Geometry, tiles and palettes: src/battle_stance.h
// (tools/_gen_battlestance.py). Each OBJ is a 16x16 cell of 8x8 sub-tiles T, T+1, T+0x10, T+0x11 (4bpp, colour 0
// transparent), drawn highest OAM index first so index 0 ends on top; the engine buffer already carries the +8 top
// overscan. A dead combatant is not drawn (enemy alive-list $AF02[slot] == 0xFF, writer C1:B2C3; dead flag block+0x1D
// bit 7, C1/ED04).
// Not ported: the idle bob of the settled stance, and the diagonal slash effect (OBJ tiles 0x0C0-0x0DF, pal0;
// battle_actionfx.md P3), which has no baked tiles; only the flash palette swap and the damage popups are drawn.
// The entrance is the ROM's own pose ladder, published into $9907 (pcPub) and drawn by battleStanceRender.
// CT_BATTLE_COMBAT_LIVE_F: the frames after the module boot at which the HUD and stance have settled (the HUD's own gate
// too). It is distinct from battle.c CT_BATTLE_INTRO, the ATB combat start: the combatants idle between the two.
#define CT_BATTLE_COMBAT_LIVE_F 82

// The enemy idle animation is clocked in battle.c: the $A4 group scheduler (three advances every five frames) and the
// idle-tick cursor walk battleIdleWalk (C1/333D-34A6: one group per dispatch, the dwell timer $9694 decremented per
// visit, cursor $969C, the published pose $9907). The render reads the published pose (h->idlePub / the seed's $9907).
// Measurements: battle_facing_engine.md (ADDENDUM-DWELL-RATE).
#define CT_BATTLE_IDLE_DWELL_F 10   /* no reader: the mean of the group scheduler's 13/7 visit gaps */

// ---- Battle sprite z-order (disasm/notes/battle_sprite_zorder.md) ----
// CF/E83F-E8B2 sorts the render objects by screen Y every frame. Objects 0x0C..0x16 (combatants 0..10) that are present
// (FE845 `LDA $96E9,Y` = $96F5[cmb], set by the boot's CC/E63D) get a body entry keyed by $1D17,obj = $1D23+cmb, the
// live screen Y (id | 0x40). A combatant whose $A5C1/$A5CD byte is set (an airborne or upper-body enemy, record
// E4:F600 +4 bit 7) gets a second entry keyed FE, always frontmost (id without bit 6). FE87B's selection sort puts the
// largest key first (ties keep the lower object in front; an absent object is not in the list at all), and the OAM
// cursor starts at entry 4 (FE8AF; 0-3 are the hand/bracket). Lower OAM index is in front, so PCs and enemies
// interleave by Y.
// The compose (CF/E8B4) walks the list front-first: the FE entry draws the cells and their effect objects (CF/EDB8 /
// CF/EDF7) and marks the object drawn ($1D39 = 80); the body entry then draws only the shadow (CF/EA8A) and, with
// bit 6, the afterimages (FE912).
static int g_bDrawOnly = -1;      // -1 = draw everyone; else only this combatant (the sorted walk's filter)
// Per screen pixel of a CAMW x CAMH frame: the OBJ PRIORITY (0-3) of the combatant whose cells won it in
// battleCombatantsRender, 0xFF where none drew. NULL = not recorded (the headless vehicles). See the battle compose.
/* g_bObjPrioMask: declared with plot(), which stamps it */
#define BATTLE_ZSKIP(cmb) (g_bDrawOnly >= 0 && (cmb) != (g_bDrawOnly))
// Until the fight's first compose is on the screen the OAM is the FIELD's. The boot's NMI uploads no OAM (`$7E` = 0,
// CD/09F1) and the frame service's compose first runs on the frame of the band's arm (CF:EB60's first store of the
// mirror `$0700`, the row `$CA1E/$CA1F` take FF / 17), so the pictures of the boot show the field's last upload: the
// sprites in the order C0/B2A5 walked the draw list -- the bucket heads `$0E00,Y` from $7E down, each chain through
// `$0E81,X`, the priority group first (`$0F80 & 0C`, C0/B334) -- as C0/0918 saved the object page to $7F:2000 at the
// entry. MEASURED on the rule's cartridge, playthrough leg 74 (the fight from f589, four reptites on one foot line):
// the mirror's last field store is on f587, `$98CA` runs 01-04 on f638-f641, the compose's first store and the band's
// seed are on f642; the pictures f590-f643 keep OAM 28-43 = objs 12, 11, 10, 9 (the saved list's bucket 5E; slots 3, 2,
// 1, 0 by `$01A3+slot`), then the party 1, 2, 3 (bucket 46) -- cmb 6 in front of 5, 4, 3 -- and from f644 the compose's
// (a tie keeps the lower object in front: 3, 4, 5, 6). The port drew the boot with the compose's sort (162 px a picture).
// The port draws the combatants at their staged places with their staged poses, which are the field's; an object of the
// field's list that is no combatant is not drawn (not measured: no such fight read yet).
// g_bFieldOam = the live page ($7E, with the save at +$12000) while the picture's sprites are the field's, else NULL.
const uint8_t* g_bFieldOam;
static int battleFieldOamOrder(const uint8_t* live, const uint8_t* mem, int* out) {
  const uint8_t* sv = live + 0x12000 - 0x0920;               // the saved page: $0920..$1DFF at $7F:2000
  int cmbOf[64], grp[22], n = 0, seen = 0;
  for (int o = 0; o < 64; o++) cmbOf[o] = -1;
  for (int seat = 2; seat >= 0; seat--) {                    // `$0197/$0199/$019B`: the party's objects (C0/0871)
    int X = live[0x197 + seat * 2];
    if (!(X & 0x81) && X / 2 < 64) cmbOf[X / 2] = seat;
  }
  for (int slot = 0; slot < 8; slot++) {                     // `$01A3+slot`: the staging's back-map (C0/0557)
    int X = live[0x1A3 + slot];
    if (!(X & 0x81) && X / 2 < 64) cmbOf[X / 2] = 3 + slot;
  }
  for (int Y = 0x7E; Y >= 0; Y -= 2)                         // B2A5 LDY #007E ... B2C0 DEY / DEY / BPL
    for (int o = sv[0x0E00 + Y]; !(o & 0x80); o = sv[0x0E81 + o]) {   // B2A8 / B2B4 LDA $0E81,X
      if ((o & 1) || o / 2 >= 64 || ++seen > 64) return -1;  // (a malformed chain: the caller keeps the compose's sort)
      int cmb = cmbOf[o / 2];
      if (cmb < 0 || (mem && !mem[0x96F5 + cmb]) || n >= 22) continue;
      out[n] = cmb | 0x40; grp[n] = fieldPrioLayer(sv[0x0F80 + o]); n++;   // walked first = the group's lowest slot = front
    }
  for (int i = 1; i < n; i++) {                              // the group first: C (slot 4), the default (28), B (104)
    int ko = out[i], kg = grp[i], j = i - 1;
    for (; j >= 0 && grp[j] < kg; j--) { out[j + 1] = out[j]; grp[j + 1] = grp[j]; }
    out[j + 1] = ko; grp[j + 1] = kg;
  }
  return n;
}
// ...and the cells' OBJ PRIORITY in those pictures is the field's too. The fight's own -- `$99B5 + cmb`, CC/E3F9's copy of
// `$A5E3 = ($2989 & 10) | 20` (CF/FBAE) -- reaches OAM only through the compose (CF/EB46 `AND #C1FF / ORA $36`), so until
// its first upload every cell keeps the attribute its field object's template gave it (C0/CD47..: `$0C00,X` / `$0C01,X`).
// MEASURED on the rule's cartridge, playthrough leg 61 (Truce Canyon's fight from f2387): OAM 44-51, object 11's cells,
// read attribute 22 (priority 2) on f2387-f2447 and the same tiles at entries 4-11 read 32 on f2448, the picture after
// the compose's first store (CF:EB60, f2446); `$A5E3` / `$99B5..` take 30 on f2442. The enemy's wing stays behind the
// foliage's priority tiles for the boot's 60 pictures; the port drew it in front (62 px a picture).
// One priority a combatant: the pair's first byte. NOT MEASURED: an object whose two halves differ through a boot.
static int battleCmbObjPrio(const uint8_t* mem, int cmb) {
  if (g_bFieldOam && cmb >= 0 && cmb < 11) {
    const uint8_t* live = g_bFieldOam; const uint8_t* sv = live + 0x12000 - 0x0920;   // the saved page ($7F:2000)
    int X = cmb < 3 ? live[0x197 + cmb * 2] : live[0x1A3 + (cmb - 3)];                  // as battleFieldOamOrder's map
    if (!(X & 0x81) && X / 2 < 64) {
      uint8_t p0 = sv[0x0C00 + X], p1 = sv[0x0C01 + X];
      CtAnimShownPrio(X / 2, &p0, &p1);                 // the pair its last template took, where one is on record
      return (p0 >> 4) & 3;                             // (THE BOOT KEEPS THE FIELD'S PRIORITY)
    }
  }
  return ((cmb < 11 ? mem[0x99B5 + cmb] : mem[0xA5E3]) >> 4) & 3;
}
// The list, front-first (index 0 = lowest OAM index = frontmost): CF/E83F's build and sort.
static int battleObjOrder(const uint8_t* mem, const CtBattleHost* h, int* out) {
  if (g_bFieldOam) { int nf = battleFieldOamOrder(g_bFieldOam, mem, out); if (nf > 0) return nf; }   // (THE FIELD'S OAM)
  int key[22], n = 0;
  for (int cmb = 0; cmb < 11; cmb++) {                       // FE83F: obj 0x0C..0x16, in object order
    if (mem && !((h && h->mvInited) ? h->presCmp[cmb] : mem[0x96F5 + cmb])) continue;   // FE845 LDA $96E9,Y / BEQ: not present
                                                             //   (as the compose read it)
    int y = (h && h->mvInited) ? BT_LIVEY(h, cmb) : (mem ? mem[0x1D23 + cmb] : 0);   // $1D17,obj = $1D23+cmb
    key[n] = y & 0xFF; out[n] = cmb | 0x40; n++;             // FE84A-FE854: the body entry
    int front = (h && h->mvInited) ? h->frontCmp[cmb] : (mem ? mem[0xA5CD + cmb] : 0);   // $A5CD as the compose read it
    if (front) { key[n] = 0xFE; out[n] = cmb; n++; }         // FE855-FE869: the front entry
  }
  for (int i = 0; i + 1 < n; i++)
    for (int j = i; j + 1 < n; j++)                          // FE87B: selection sort, descending, ties keep
      if (key[i] < key[j + 1]) {                             //   the earlier (lower) object in front
        int tk = key[i]; key[i] = key[j + 1]; key[j + 1] = tk;
        int to = out[i]; out[i] = out[j + 1]; out[j + 1] = to;
      }
  return n;
}

// The colours a flashing combatant is drawn with. A script's op 69 (h->fxScriptFlashMask) puts its attribute on
// OBJ palette 4 and its colours in that CGRAM row (D1:4D90[k]), so the row is read from the uploaded CGRAM; the other
// gate (the pinned physical flash) keeps the all-white table.
static const uint16_t* battleFlashPalFor(const CtBattleHost* h, int idx) {
  static uint16_t row4[16];
  if (!h || idx < 0 || idx >= 11 || !(h->fxScriptFlashMask & (1 << idx))) return ctBattleFxFlashPal;
  for (int k = 0; k < 16; k++) row4[k] = (uint16_t)(h->fxCgram[(128 + 64 + k) * 2] | (h->fxCgram[(128 + 64 + k) * 2 + 1] << 8));
  return row4;
}

// ---- Run-off's live CGRAM page (battle_flee.md 5.2; battle.c battleObjSlotMode5) ----
// FD/E5A4 writes the words
// [dst, dst+cnt) of the live page $7E2200 from the base page $7E2000 as (acc * c) >> 8 per 5-bit component
// (FD/E64F: `STA $4202` = acc, `STA $4203` = the component, `LDA $4217` = the product's high byte; B and G are
// shifted into the byte first and masked back). battle.c keeps that page as one factor per 16-word palette
// (h->palK: -1 = the base page, else the acc); the draws below apply it -- the enemies' OBJ palettes 1-3 and the
// arena's BG palettes 1-7 fade to black while OBJ palette 0/5-7 (the PCs) and BG palette 0 (the HUD) hold.
static int battleFleePalK(const CtBattleHost* h, int cgramPal) {
  return (h && cgramPal >= 0 && cgramPal < 16) ? h->palK[cgramPal] : -1;
}
static int battleFleePalKind(const CtBattleHost* h, int cgramPal) {
  return (h && cgramPal >= 0 && cgramPal < 16) ? h->palKind[cgramPal] : 0;
}
// One 5-bit component through the live page: kind 0 = FD/E64F (acc * c) >> 8, kind 1 = FD/E8D7 c + (acc * (31 - c)) >> 8
// (the ROM's shifted forms reduce to these exactly: the masks drop only the bits the shift moved in).
static int battleFleePalC(int c, int k, int kind) { return kind == 1 ? c + ((k * (31 - c)) >> 8) : (k * c) >> 8; }
static uint16_t battleFleePalWord(uint16_t w, int k, int kind) {
  int r = w & 0x1F, g = (w >> 5) & 0x1F, b = (w >> 10) & 0x1F;
  int mask = (kind & CT_OBJSLOT_KIND_SUB) ? (kind & 7) : 7;        // a mode-5 sub-mode scales only its components
  if (mask & 1) r = battleFleePalC(r, k, kind);
  if (mask & 2) g = battleFleePalC(g, k, kind);
  if (mask & 4) b = battleFleePalC(b, k, kind);
  return (uint16_t)(r | (g << 5) | (b << 10));
}
// Combatant `cmb`'s OBJ palette (its OAM attribute bits 1-3, $993C,X: BT_OBJPAL) through the live page: `src` untouched
// while the page is the base one, else the scaled copy written into `tmp`.
// An enemy's colours 13-15: E4/0000's record holds twelve (1-12, CtBattleEnemyPalRom); the row's last three are whatever
// the OBJ page holds -- on the cartridge 7FFF, CF/E5AA's pulsing grey and 14A5 (FF:9E0A) -- and a sheet may index them:
// Magus's cells 042 / 044 use colour 15 (playthrough leg 95 f17100 / f51300 / f78000, drawn black from the zeroed entry).
static void battleEnemyPalTail(const CtBattleHost* h, int cmb, uint16_t* pal) {
  if (!h || cmb < 0 || cmb >= 11) return;
  const uint8_t* row = (const uint8_t*)h->fxCgram + (8 + ((BT_OBJPAL(h, cmb) >> 1) & 7)) * 32;
  for (int c = 13; c < 16; c++) pal[c] = (uint16_t)(row[c * 2] | (row[c * 2 + 1] << 8));
}
static const uint16_t* battleFleeObjPal(const CtBattleHost* h, int cmb, const uint16_t* src, uint16_t* tmp) {
  if (!h || cmb < 0 || cmb >= 11) return src;
  int k = battleFleePalK(h, 8 + ((BT_OBJPAL(h, cmb) >> 1) & 7)), kind = battleFleePalKind(h, 8 + ((BT_OBJPAL(h, cmb) >> 1) & 7));
  if (k < 0) return src;
  for (int i = 0; i < 16; i++) tmp[i] = battleFleePalWord(src[i], k, kind);
  return tmp;
}
// The BG-side effect of the run-off, drawn on the arena composite before the sprites (like the song and Cyclone
// darkens beside it in the compose). The BG palettes' live page (the objslot record $05A4 over CGRAM $10..$7F) is not
// drawn here: the arena is baked with the battle's CGRAM itself, word by word (main's `battlePhase` leg:
// CtFieldSceneSetCgram(liveHost.fxCgram)).
//   Mosaic: the program's op 90 (CD/2EF7) keeps $BE9A, the $2106 shadow (size-1 in the high nibble, the BG enables in
//   the low one), and HDMA channel 6 feeds the register from it on the arena's lines (CtBattleMosaicRows: the size and
//   the anchor row of each fb row, g_bMosSize / g_bMosSrc). The PPU applies it per BG before priority: every BG pixel of
//   a block is the block's first column's on the anchored row. Every value the programs write enables BG1, BG2 and BG3
//   together (x7, xF), so the blocks are the composite's -- and a block's priority tile covers the sprites over the
//   whole block (the compose's foreground pass reads the same rows). The HUD's lines read their own shadow.
//   `fb` is W wide, the view's column 0 at its column vx (the blocks' columns are the view's); `above` = the composite's
//   line above the picture (the run of line 0 anchors its first blocks there), NULL: the top row stands in for it.
uint8_t g_bMosSize[CAMH]; int16_t g_bMosSrc[CAMH]; int g_bMosOn;
// The fight's sprites and strip as the NMI uploaded them (disasm/notes/battle_picture_lags.md): what a frame computes
// for them is on the screen a frame later -- the OAM mirror the frame service's compose built (battle.c
// CtBattleOamShown) and the strip's posted image (CF/E334-E3C0: g_bStripShown, the image as the frame before left it,
// copied before the frame's tick on CD/088D's gates) -- while the registers HDMA feeds from the shadows the service
// writes on line 64 (the mosaic, the bands, the effect layer's) are read in the frame itself.
CtBattleHost g_bOamHost; uint8_t g_bStripShown[sizeof ((CtBattleHost*)0)->stripVram]; int g_bStripOn;
void battleMosaicApply(uint8_t* fb, int W, int vx, const uint8_t* above, uint8_t* pre) {
  memcpy(pre, fb, (size_t)W * CAMH * 3);
  for (int y = 0; y < CAMH; y++) {
    int sz = g_bMosSize[y];
    if (sz <= 1) continue;
    const uint8_t* srow = g_bMosSrc[y] >= 0 ? pre + (size_t)g_bMosSrc[y] * W * 3 : above ? above : pre;
    for (int x = 0; x < W; x++) {
      int v = x - vx, o = v - ((v % sz) + sz) % sz + vx;           // ppu.c:424 `lx -= lx % mosaicSize`
      if (o < 0) o = 0;
      memcpy(fb + ((size_t)y * W + x) * 3, srow + (size_t)o * 3, 3);
    }
  }
}

// ---- Computed formation anchor (battle_stance.md ADDENDUM 8, A8.1/A8.3) ----
// A combatant's screen anchor is computed from its live staged record, so each enemy renders at its own position:
//   footScreen = (16*relX + fineX, 16*relY + fineY)   (the camera is folded into `rel` at staging, A8.2's $1D0A/$1D0E)
//   anchor (min-corner) = footScreen + extent[sprite]  (the per-sprite art reach)
// Enemy record = $29BF + 12*slot: +0 relX, +1 relY, +2 fineX, +3 fineY, +6 == 0 valid. The extents are A8.1's table.
// Returns the render delta = computed anchor - `baked` reference anchor (added to every baked cell/cursor/popup
// position): 0 when the staged record reproduces the bake or is invalid, the live offset otherwise.
static void battleEnemyAnchorDelta(const uint8_t* mem, int slot, int extX, int extY,
                                   int bakedX, int bakedY, int* dx, int* dy) {
  const uint8_t* r = mem + 0x29BF + slot * 12;
  if (r[6] != 0) { *dx = 0; *dy = 0; return; }        // +6 != 0 -> record invalid -> no shift (baked fallback)
  *dx = (16 * r[0] + r[2] + extX) - bakedX;
  *dy = (16 * r[1] + r[3] + extY) - bakedY;
}
// Absolute computed anchor (min-corner) of enemy `slot` from its staged record + id-keyed extent (used to home
// Marle's impact ring on the target). Returns 0 (no anchor) for an invalid slot.
static int battleEnemyComputedAnchor(const uint8_t* mem, int slot, int* ax, int* ay) {
  if (slot < 0 || slot >= 8) return 0;
  const uint8_t* r = mem + 0x29BF + slot * 12;
  if (r[6] != 0) return 0;
  int gato = (r[5] == 0x92);
  *ax = 16 * r[0] + r[2] + (gato ? CT_EXT_GATO_X : CT_EXT_HETAKE_X);
  *ay = 16 * r[1] + r[3] + (gato ? CT_EXT_GATO_Y : CT_EXT_HETAKE_Y);
  return 1;
}
// Live-position delta (battle_enemy_move_target.md sec. A/D.1): when an enemy walks, its live foot $1D0C+cmb /
// $1D23+cmb drifts from the staged foot (16*rel+fine), and the render shifts the whole cluster by the difference (0 at
// rest). The compose (CF/EAF2) places the cells at the live foot: a live host keeps it in mvLiveX/Y, the
// CT_BATTLE_RENDERWRAM host (mvInited = 0) reads the seed's own bytes. 0 for an invalid staged record.
static void battleEnemyLiveDelta(const uint8_t* mem, const CtBattleHost* h, int slot, int* dx, int* dy) {
  *dx = 0; *dy = 0;
  if (!h || !mem || slot < 0 || slot >= 8) return;
  const uint8_t* r = mem + 0x29BF + slot * 12;
  if (r[6] != 0) return;                                // invalid staged record -> no shift
  int cmb = slot + 3;
  int lx = h->mvInited ? BT_LIVEX(h, cmb) : mem[0x1D0C + cmb];
  int ly = h->mvInited ? BT_LIVEY(h, cmb) : mem[0x1D23 + cmb];
  *dx = lx - (16 * r[0] + r[2]);                        // live foot - staged foot (0 while idle at home)
  *dy = ly - (16 * r[1] + r[3]);
}
// $A4AF,X: CF/EAF8 adds it to $1D23 for the combatant's CELLS (and only for them -- the status icon (CF/EE42) and
// the ground shadow (CF/EAA0) read $1D23 bare). Non-zero only while a mode-1 slide hops (battle.c battleAscHopTick).
// $A4A4, the X draw offset (CF/EAE3), signed: the orbit / shake / ellipse ops move the cells, never the shadow.
static int battleHopX(const CtBattleHost* h, int cmb) {
  return (h && h->mvInited && cmb >= 0 && cmb < 11) ? (int)(int8_t)h->mem[0xA4A4 + cmb] : 0;
}
static int battleHopY(const CtBattleHost* h, int cmb) {
  return (h && h->mvInited && cmb >= 0 && cmb < 11) ? h->ascHopY[cmb] : 0;
}
// battle_entry_camera.md D.2: the same computed-anchor law applies to the PCs. `$29B0+5*seat` carries each PC's own
// tile (ct_vm.c op 0xD9, D.3: the WRAM position-mirror sync and the per-frame arrival check). The extent is the GATO
// sword-stance assembly's min-corner offset from the foot (dossier B.2), the one stance the engine ships.
// Not ported: a non-GATO PC pose (the stance bake).
#define CT_EXT_CRONO_X (-25)
#define CT_EXT_CRONO_Y (-36)
#define CT_EXT_MARLE_X (-12)
#define CT_EXT_MARLE_Y (-48)
// Returns the render delta = computed anchor - baked reference anchor for PC `seat` (0 = Crono, 1 = Marle), as
// battleEnemyAnchorDelta does.
static void battlePcAnchorDelta(const uint8_t* mem, int seat, int extX, int extY,
                                int bakedX, int bakedY, int* dx, int* dy) {
  const uint8_t* r = mem + 0x29B0 + seat * 5;         // +0 relX +1 relY +2 fineX +3 fineY +4 prio (no validity
  *dx = (16 * r[0] + r[2] + extX) - bakedX;           // byte -- a PC seat is always staged when it's rendered)
  *dy = (16 * r[1] + r[3] + extY) - bakedY;
}

// Marle's crossbow-attack pose for this frame (battle_actionfx.md ADDENDUM MA). Returns the keyframe index
// 0..3 (MA1_aim/MA2_raise/MA3_fire/MA4_recover) + the per-frame drift, or -1 when she is not attacking / is in
// her home stance (traj pose 0, drawn by the stance layer). Marle = the PC seat whose char id is 1 (PC_RANGED).
// ctMarleAtkTraj F0 = dispatch = rel 0 (no Crono-style +7); traj pose 0=home, 1..4 -> keyframes 0..3.
static int battleMarleAtkPose(const uint8_t* mem, const CtBattleHost* h, int* mdx, int* mdy) {
  if (mdx) *mdx = 0; if (mdy) *mdy = 0;
  if (!h || !h->actActive) return -1;
  if (h->ascOn) return -1;                                        // a running script poses her (the pose engine)
  // ...and so does an action that HAS a script, to its last frame: a tech, a physical running its own, an item (battle.c
  // battleSkeleton's three gates for Crono's baked swing). After the close's wipe (CC/F06B, C1/4119) no script is live
  // and the action is still open for the walk of the victims (C1/4138-41BA); her picture is the pose it published,
  // `$9907,X`. MEASURED on the rule's cartridge, playthrough leg 29 (Marle, seat 2, uses a Revive on Lucca, seat 1): on
  // f2116-f2119, the close's four frames, Lucca stands and Marle stands at her own place with her pose D9; the port drew
  // the baked trajectory's last pose at seat 1's anchor -- Marle on Lucca's spot -- and no Marle at hers (837 px each).
  if (h->actTechId > 0 || h->actPhysScript || h->actItemId > 0) return -1;   // (THE SCRIPT'S ACTION)
  int atk = h->actAttacker;
  if (atk < 0 || atk >= 3 || mem[0x2980 + atk] != 1) return -1;   // not Marle (PC seat, char id 1)
  int idx = h->frames - h->actStart;
  if (idx < 0) idx = 0;
  if (idx >= CT_MARLEATK_TRAJ_N) idx = CT_MARLEATK_TRAJ_N - 1;
  const CtMarleAtkStep* st = &ctMarleAtkTraj[idx];
  if (st->pose < 1 || st->pose > 4) return -1;                    // pose 0 = home stance (stance layer owns her)
  int kf = st->pose - 1;
  static const int rep[4] = { 33, 46, 58, 76 };                  // ctMarleAtkKf rep frames 905/918/930/948 - F0(872)
  if (mdx) *mdx = st->dx - ctMarleAtkTraj[rep[kf]].dx;            // drift from the kf's rep frame
  if (mdy) *mdy = st->dy - ctMarleAtkTraj[rep[kf]].dy;
  return kf;
}

static void ctAnimengPcBlit(uint8_t* fb, int charId, int idx, int footX, int footY, const uint16_t* palw);  // sec. B.3 (charId-keyed)
static void ctAnimengPcBlitOn(uint8_t* fb, int charId, int idx, int lay, int footX, int footY, const uint16_t* palw);   // (...its tiles, another record's offsets)

static void battleBlitCell(uint8_t* fb, const uint8_t (*tiles)[32], int ntile, int tile,
                           int bx, int by, const uint16_t* palw, int hf, int vf);   // fwd (defined below)

// ---- Status icon OBJ (battle_status_render.md sections 3/6) ----
// Drawn from the ROM's record table at the combatant's live foot + the record's (dx,dy). The icon is what the machine
// holds: $A48E armed, $A4D0 the group, $A4DB the cursor the OAM builder advances every $A4C5 frames (battle.c
// battleIconBuildFrame / battleIconDispatch), cycling the group's 4 records; for sleep a 2-frame tile swap
// 0x1A6 <-> 0x1C6 at a 10-frame dwell, dx/dy constant at (-8,-48).
// Not verified against an oracle frame: no pinned fight reaches a slept combatant (stageAll zeroes the status bytes);
// that needs the sleeppatch ROM copy of battle_status_render.md section 8.
static void battleStatusIconRender(uint8_t* fb, const uint8_t* mem, const CtBattleHost* h,
                                   int cmb, int footX, int footY) {
  if (!fb || !mem || cmb < 0 || cmb > 10) return;
  if (mem[0xA013] || mem[0xA0FE]) return;           // CF/EDC0's gate: suppressed while an action runs
  int dx = 0, dy = 0, tile = 0, pal = 0;
  if (!CtBattleStatusIconLive(mem, cmb, &dx, &dy, &tile, &pal)) return;
  // ONE 16x16 OAM entry (CF/EE2C): the names n, n+1, n+16, n+17, at the blitter's 0, 1, 0x10, 0x11. (It was four
  // calls of the blitter, which draws a 16x16 block a call: the second one put the name n+16 again 16 px to the right
  // of the icon -- 19 px of the ring's lower left beside every ringed PC. MEASURED on the rule's cartridge, playthrough
  // leg 119, f6600: OAM 12 and 21 are the two icons, one large entry each, name 1A8, and nothing is beside them.)
  static uint8_t cell[0x12][32];
  for (int q = 0; q < 4; q++) {
    const uint8_t* src = CtBattleStatusIconTile(tile + (q & 1) + (q >> 1) * 16);
    if (!src) return;
    memcpy(cell[(q & 1) + (q >> 1) * 0x10], src, 32);
  }
  // The colours are the record's OBJ palette row of the CGRAM the battle's NMI uploaded (CF/E3C0; h->fxCgram), as
  // the bracket and the seats read theirs -- not GATO's captured ctBattleAnimPal. A seed render (no live host) reads
  // the page $7E:2300 the upload ships.
  uint16_t palw[16];
  { const uint8_t* src = h ? h->fxCgram + (128 + (pal & 7) * 16) * 2 : mem + 0x2300 + (pal & 7) * 32;
    for (int k = 0; k < 16; k++) palw[k] = (uint16_t)(src[k * 2] | (src[k * 2 + 1] << 8)); }
  int keepPal = g_bObjPalCur; g_bObjPalCur = pal & 7;        // the record's own palette (the sprites' colour math)
  battleBlitCell(fb, cell, 0x12, 0, footX + dx, footY + dy, palw, 0, 0);   // the 16x16 entry, top-left origin
  g_bObjPalCur = keepPal;
}

// Song flinch (battle_gato_polish.md item 3): during an enemy song's effect window its target PC plays its react pose.
// The live pose engine draws it: the song's script CD/61F0[0x10] = CD/9EDA arms the victim's window from its track 3
// (anim 9: Crono 6E/6E/6F/70, Marle 5A/5A/5B/5C by facing), published facing-resolved and drawn by battleStanceRender's
// ascPmPose branch. This keeps the gate (rel 42-236, selector $9877 == 0x10, an enemy action) and returns -1 (draw the
// idle stance), also for a host with no live script (the RENDERWRAM synthetic render).
static int battleSongFlinchPose(const uint8_t* mem, const CtBattleHost* h, int who) {
  if (!mem || !h || !h->actActive || h->actAttacker < 3) return -1;   // an enemy action must be live
  if (mem[0x9877] != 0x10) return -1;                                 // the SONG tech selector only (C1/469A)
  int rel = h->frames - h->actStart;
  if (rel < 42 || rel > 236) return -1;                              // outside the effect window (co-timed with the spotlight)
  (void)who;
  return -1;
}
// Per-charId idle stance E3 assembly index, selected by the staged facing (battle_facing_engine.md sec. 3): the ROM
// idle window (ptrA[cid] + facing*stride + 0x0C), slot win[0] for Crono and win[1] for the others. ROM absent -> the
// baked instances; -1 = an un-baked PC (Robo/Ayla/Magus, in ROM-free runs only).
int pcStanceIdx(int charId, int facing) {
  uint8_t win[4];
  if (CtBattlePcIdleWin(charId, facing & 3, win, NULL))
    return win[(charId & 7) == 0 ? 0 : 1];
  switch (charId & 7) {                        // ROM-free fallback: the pinned-facing bakes
    case 0:  return CT_ANIMENG_CRONO_STANCE;   // 0xC6 (f0 win[0])
    case 1:  return CT_ANIMENG_MARLE_STANCE;   // 0xDA (f2 win[1])
    case 2:  return CT_ANIMENG_LUCCA_STANCE;   // 0x31 (f0 win[1]; sec. 1.4)
    case 4:  return CT_ANIMENG_FROG_STANCE;    // 0x3B (f3 win[1]; sec. 1.4)
    default: return -1;
  }
}
static int g_bTrailMode;   // (the afterimage's own pass: battleEnemyTrail's note)
static void battleStanceRender(uint8_t* fb, const uint8_t* mem, const CtBattleHost* h) {
  if (!mem) return;
  int gatoDead  = (mem[0xAF05] == 0xFF);              // enemy slot3 alive-list (FF = removed on death)
  int combatLive = h && CtBattleRenderClock(h) >= CT_BATTLE_COMBAT_LIVE_F;
  int cronoAtk = h && (h->fxAtkPose >= 0 || h->critAnim);  // Crono mid-swing (or mid-crit ladder) -> battleAttackRender
  int marleAtk = battleMarleAtkPose(mem, h, NULL, NULL) >= 0;   // her crossbow attack owns her (ADD-MA)
  int flashPal = h ? h->fxFlashPal : -1;   // the flashing combatant's own stance palette number (-1 = none)
  // The PC stances come from the pose engine (battle_anim_engine.md sec. B.3; battle_3pc_lucca_frog.md sec. 2/4), for
  // each present seat < 3, dispatched on charId: pal = 5 + seat (an OBJ palette slot whose live CGRAM row holds the
  // seat's own colours), foot = 16*rel + fine from $29B0+5*seat, the stance index per charId.
  // Not ported: Lucca's and Frog's attack, death and entrance poses (they fall through to this idle).
  for (int seat = 0; seat < 3; seat++) {
    if (BATTLE_ZSKIP(seat)) continue;                      // Z-sorted walk (a PC seat is its combatant)
    if (mem[0x2980 + seat] & 0x80) continue;               // absent seat (bit7 = empty party slot)
    int charId = mem[0x2980 + seat] & 7;
    int pal = 5 + seat;                                    // OBJ palette slot (flash/suppress gates key on it)
    // The pose-window ladder owns the seat whenever it has published (the victory celebration, or the one-shot fallen
    // pose): the ROM's machine, one per-charId window read out of E4:ptrA/ptrB.
    int ladderPose = CtBattlePcLadderPose(h, seat);
    // The celebration never blanks a seat. The victory stager C1/356D and its copier C1/35DD write $5DF1 (the +$28
    // window), $922D (dwells), $9245 (poses) and $5DBD/$5DC1, never $9907,X, the published pose C1/1C66 builds the
    // seat's cells from. The first publish lands only on the stepper's second call (C1/369A `LDA $E5 / BNE / INC $E5 /
    // RTS`), staggered by the per-seat dwell 1+seat, and until then the ROM keeps drawing what the seat showed. -1 means
    // "the ladder is not the drawing owner": the seat falls through to its idle stance (pcPub), as the ROM's OAM
    // stager reads $9907 every frame, and $9907 holds a pose for a present seat from the boot's first publish on
    // (CtBattleBegin, C1/34A7), a dead seat included.
    // A published ladder pose owns the seat, so none of the hand-offs below apply while it is up: in the ROM the idle
    // stepper does not run again until the window ends.
    if (ladderPose < 0 && charId == 0 && cronoAtk) continue;   // Crono mid-swing -> battleAttackRender
    if (ladderPose < 0 && charId == 1 && marleAtk) continue;   // Marle crossbow -> battleMarleAttackRender
    const uint8_t* r = mem + 0x29B0 + seat * 5;            // staged foot = 16*rel + fine (the anchor identity)
    int footX = 16 * r[0] + r[2], footY = 16 * r[1] + r[3];
    // The live foot: the ROM's OAM for a PC is $1D0C/$1D23 + the E3 record's (dx,dy) and nothing else. The staged
    // record above is that foot until something moves it (the victim track's A9 recoil does); enemies draw at their
    // live foot too (battleEnemyLiveDelta).
    if (h && h->mvInited && seat >= 0 && seat < 3) { footX = BT_LIVEX(h, seat); footY = BT_LIVEY(h, seat); }
    // The colours are the seat slot's CGRAM row, not a per-character table. CC/E6F8 gives seats 0/1/2 OBJ palettes
    // 5/6/7 ($9888 = 0A/0C/0E) and CF/E3C0 uploads the live page every NMI; the rows hold the field's own palette for
    // whoever sits there (CC/E6EC copies the base page) plus the weapon colours CC/E739 writes. The row is the OAM
    // attribute's palette field, $993C as the compose read it (h->objPalShown): $9888's value until program op C9
    // (CD/1B78) moves the combatants to palette n^4 and op E1 (D1/E70A) swaps the page's rows 1-3 and 5-7. A seed
    // render (no live host) keeps the staged byte.
    uint16_t livePal[16];
    { int slot = (h ? (h->mvInited ? h->objPalShown[seat] : BT_OBJPALDEF(h, seat)) : (0x0A + 2 * seat)) >> 1 & 7;
      const uint8_t* src = h ? h->fxCgram + (128 + slot * 16) * 2 : mem + 0x2300 + slot * 32;
      for (int k = 0; k < 16; k++) livePal[k] = (uint16_t)(src[k * 2] | (src[k * 2 + 1] << 8));
      // CT_BATTLE_PCPALTRACE: the sixteen colours a seat is drawn with, printed when they change -- beside an
      // oracle --peek's CGRAM row (the .oam sidecar's tail) it grades the renderer's choice, not only the page.
      { static int pt = -1; if (pt < 0) { const char* t = getenv("CT_BATTLE_PCPALTRACE"); pt = (t && *t) ? 1 : 0; }
        if (pt && seat >= 0 && seat < 3) {
          static uint16_t last[3][16]; static int have[3];
          if (!have[seat] || memcmp(last[seat], livePal, sizeof livePal)) {
            memcpy(last[seat], livePal, sizeof livePal); have[seat] = 1;
            fprintf(stderr, "pcpal f%d seat%d cid%d slot%d", h ? h->frames : -1, seat, charId, slot);
            for (int k = 0; k < 16; k++) fprintf(stderr, " %04X", livePal[k]);
            fputc('\n', stderr);
          } } } }
    const uint16_t* palw = (h && (h->fxScriptFlashMask & (1 << seat))) ? battleFlashPalFor(h, seat)   // a script's op 69
                         : (flashPal == pal) ? ctBattleFxFlashPal : livePal;   // P3 hurt-flash swap
    // The song's target PC's flinch (battleSongFlinchPose; the pose engine draws it), else the settled stance.
    int flinch = battleSongFlinchPose(mem, h, seat);
    // ---- Status -> pose + icon (disasm/notes/battle_status_render.md) ----
    // The ROM's per-combatant status scan C1/2F97 emits a pose class ($A440) that shifts the pose window by cls*4, and an
    // icon state ($A441,X). Class 3 (no status) is the normal case, window offset 0x0C, and stays on the pinned stance
    // path. Not derived: that path's idle cursor (CtBattlePcIdleWin's ptrB dwell decode).
    int stCls = 3, stIcon = -1;
    CtBattleStatusScan(mem, seat, &stCls, &stIcon);
    // Report the scan's two outputs when a seat's class or icon changes, so the mechanism is checkable, not only its
    // pixels.
    { static int lastCls[3] = { 3, 3, 3 }, lastIcon[3] = { -1, -1, -1 };
      if (seat >= 0 && seat < 3 && (stCls != lastCls[seat] || stIcon != lastIcon[seat])) {
        lastCls[seat] = stCls; lastIcon[seat] = stIcon;
        fprintf(stderr, "battle-status-render f%d seat%d +0x1E=%02X -> poseCls=%02X (win +0x%02X) icon=%d\n",
                h ? h->frames : -1, seat, mem[0x5E2D + seat * 0x80 + 0x1E], stCls, stCls * 4, stIcon);
      } }
    int poseIdx;
    // ---- Victim flinch (disasm/notes/battle_enemy_anim_script.md sec. 7.2) ----
    // An enemy action's strike super arms the victim's own pose window (the Hetake's `1E 44` -> CE/DB10 carries `06 05`;
    // GATO's scripts arm anim 9); the pose engine publishes it, and the victim holds the flinch until the idle stepper
    // re-publishes at the window's end (C1/2E89). ascPmPose[seat] is that published index (facing-resolved) and ascOn
    // bounds it to the action window, so the publish, when present, owns the seat. The same publish carries a PC tech's
    // caster and co-actor poses (battleAscSetPos has no PC gate: C1/5135/C1/6299 split on the track only). A PC
    // physical arms no script, so its swing reaches battleAttackRender through cronoAtk above.
    // (a pose the ladder published on its last pass is not in VRAM yet: battle.c CtBattlePcTileHeld)
    // (...its TILES: the cells stand where the published record puts them, ctAnimengPcBlitOn)
    const int tileHeld = (h && h->mvInited && !(h->ascOn && h->ascPmPose[seat] >= 0) && flinch < 0) ? CtBattlePcTileHeld(seat) : -1;
    if (ladderPose >= 0) poseIdx = ladderPose;             // the ladder wins: it only publishes while
                                                           //   the seat is celebrating or fallen
    else if (h && h->ascOn && h->ascPmPose[seat] >= 0) poseIdx = h->ascPmPose[seat];
    else if (flinch >= 0) poseIdx = flinch;
    // The published pose, $9907,X (pcPub for the live host; the seed's byte for a synthetic render): what the ROM's OAM
    // stager reads every frame, whoever wrote it last (the boot's first publish C1/34A7, the entrance ladder C1/36F6,
    // the idle-tick walk battlePcWalk, a status window, the fallen one-shot). FF = never published (an empty seat).
    else if (h && h->mvInited ? (BT_PCPUB(h, seat) != 0xFF) : (mem[0x9907 + seat] != 0xFF))
      poseIdx = (h && h->mvInited) ? BT_PCPUB(h, seat) : mem[0x9907 + seat];
    else if (stCls != 3)  poseIdx = CtBattlePcWinPose(charId, stCls * 4, 0,
                                                      CtBattlePcFacing(mem, h, seat));
    else                  poseIdx = pcStanceIdx(charId, CtBattlePcFacing(mem, h, seat));
    if (poseIdx < 0) continue;                             // un-baked PC (Robo/Ayla/Magus) -> nothing
    const int gfxPose = tileHeld >= 0 ? tileHeld : poseIdx;   // (the tiles in VRAM; the offsets are poseIdx's)
    // The afterimage (CF/E92C, battle.c battleTrailCompose): on the frames its countdown lands, the compose puts this
    // combatant's current cells down again at its four recorded points (foot x + $A4A4, y + $A4AF as CF/ED18 kept them),
    // in OAM after the body (behind it), newest first; painted back to front, oldest first.
    if (g_bTrailMode != 2 && h && seat >= 0 && seat < 3 && h->trailShown[seat])
      for (int k = 3; k >= 0; k--) ctAnimengPcBlitOn(fb, charId, gfxPose, poseIdx, h->trailXShown[seat][k], h->trailYShown[seat][k], palw);
    if (g_bTrailMode == 1) continue;                     // (the entry's trail pass: the copies alone)
    ctAnimengPcBlitOn(fb, charId, gfxPose, poseIdx, footX + battleHopX(h, seat), footY + battleHopY(h, seat), palw);   // CF/EAE3 / EAF8
    // CT_BATTLE_PCBLITTRACE: the four OAM cells this seat's pose puts on screen (foot + the E3 record's (dx,dy)),
    // printed when the pose or the foot changes -- comparable cell for cell with an oracle OAM peek.
    { static int pt = -1; if (pt < 0) { const char* t = getenv("CT_BATTLE_PCBLITTRACE"); pt = (t && *t) ? 1 : 0; }
      if (pt && h) {
        static int lastPose[3] = { -1, -1, -1 }, lastFx[3] = { -1, -1, -1 }, lastFy[3] = { -1, -1, -1 };
        if (seat >= 0 && seat < 3 && (poseIdx != lastPose[seat] || footX != lastFx[seat] || footY != lastFy[seat])) {
          uint16_t cw[16]; int8_t pos[8];
          lastPose[seat] = poseIdx; lastFx[seat] = footX; lastFy[seat] = footY;
          if (CtBattlePcE3Rec(charId, poseIdx, cw, pos))
            fprintf(stderr, "pcblit f%d seat%d cid%d pose=%02X foot=(%d,%d) cells=(%d,%d)(%d,%d)(%d,%d)(%d,%d)\n",
                    h->frames, seat, charId, poseIdx, footX, footY,
                    footX + pos[0], footY + pos[1], footX + pos[2], footY + pos[3],
                    footX + pos[4], footY + pos[5], footX + pos[6], footY + pos[7]);
          // which publisher the pose came from -- the hand-off arbiter's view, so a moved pin can be attributed
          fprintf(stderr, "pcowner f%d seat%d %s ladder=%d asc=%d flinch=%d pub=%02X atk=%d\n", h->frames, seat,
                  ladderPose >= 0 ? "ladder" : (h->ascOn && h->ascPmPose[seat] >= 0) ? "asc" : flinch >= 0 ? "flinch"
                  : (h->mvInited ? BT_PCPUB(h, seat) != 0xFF : mem[0x9907 + seat] != 0xFF) ? "pub" : "stance",
                  ladderPose, h->ascOn ? h->ascPmPose[seat] : -1, flinch, BT_PCPUB(h, seat) & 0xFF,
                  charId == 0 ? cronoAtk : charId == 1 ? marleAtk : 0);
        } } }
    battleStatusIconRender(fb, mem, h, seat, footX, footY);     // after the pose: lower OAM index = on top
  }
}

// Shared 16x16-OBJ compositor for the anim/end bakes: draw the sprite `tile` from the 8x8 tile sheet `tiles`
// (T,T+1,T+0x10,T+0x11) at screen (bx,by), palette `palw`, honouring h/v flip -- same rule as the stance
// (4bpp planar, CGRAM idx 0 transparent, fb row = OAM y + 8 already in the 256x224 buffer). ntile bounds the
// sheet (0xA0 for battle_anim, 0x40 for battle_end).
static void battleBlitCell(uint8_t* fb, const uint8_t (*tiles)[32], int ntile, int tile,
                           int bx, int by, const uint16_t* palw, int hf, int vf) {
  if (!battleObjCellBegin(bx, by, 16)) return;             // (one OAM entry: the line limits, plot's)
  for (int cy = 0; cy < 2; cy++)
    for (int cx = 0; cx < 2; cx++) {
      int ti = tile + cx + 0x10 * cy;
      if (ti < 0 || ti >= ntile) continue;
      const uint8_t* t = tiles[ti];
      for (int yy = 0; yy < 8; yy++) {
        int p0 = t[yy*2], p1 = t[yy*2+1], p2 = t[16+yy*2], p3 = t[16+yy*2+1];
        for (int xx = 0; xx < 8; xx++) {
          int b = 7 - xx;
          int v = ((p0>>b)&1) | (((p1>>b)&1)<<1) | (((p2>>b)&1)<<2) | (((p3>>b)&1)<<3);
          if (v == 0) continue;                        // CGRAM index 0 = transparent
          int sx = cx*8+xx, sy = cy*8+yy;
          if (hf) sx = 15 - sx;
          if (vf) sy = 15 - sy;
          uint16_t w = palw[v];
          plot(fb, bx + sx, by + sy,
               ((w&31)<<3)|((w&31)>>2),
               (((w>>5)&31)<<3)|(((w>>5)&31)>>2),
               (((w>>10)&31)<<3)|(((w>>10)&31)>>2));
        }
      }
    }
  battleObjCellEnd();
}

// The hurt flash's pal4 white swap (battle_actionfx.md P3) for the enemy layers: the combat-live enemy is drawn by
// battleGatoRender/battleHetakeRender, not battleStanceRender, so the swap is applied there too. Per combatant:
// h->flashTarget is the combatant index (battle.c battleAdvanceAction) and h->fxFlashPal >= 0 marks the window live, so
// only the struck enemy flashes. A tech may pulse its whole hit set (battle_tech_cyclone_fx.md: Cyclone blinks every
// victim its radius selected, 4f on / 5f off), which battle.c publishes as the per-combatant fxScriptFlashMask.
static int battleEnemyFlashing(const CtBattleHost* h, int idx) {
  if (!h || idx < 0 || idx >= 11) return 0;
  if (h->fxScriptFlashMask & (1 << idx)) return 1;
  return h->fxFlashPal >= 0 && h->flashTarget == idx;
}

// GATO combat animation (battle_stance.md ADD5 A5.2 idle; battle_actionfx.md A4 claw swipe). Replaces GATO's static
// stance once combat is live; pre-combat GATO is static, a dead GATO is not drawn (alive-list FF). Draws either:
//  - the 3-frame claw swipe while GATO's own action window animates (A4: fixed rear-up OAM ctGatoSwipeObj, tiles
//    0x80-0x9F streamed in GS1/GS2/GS3 by rel = frame - dispatch; the GS2 strike at rel 27 = CT_GATO_STRIKE), or
//  - the idle cycle (A5.2, ctGatoIdleTrajV2): a steady +-1 px body bob, no feet (footDY = 0), alternating
//    I0_armsRest (kf6) / I1_armsSwap (kf7) by the trajectory's `arm` bit; the 12-cell body bobs together (S4.3).
// battle_crit.md sec. C: the Crono crit screen flash. The background washes toward white while the sprites stay normal
// (BG palettes brighten, OBJ untouched), so the framebuffer is brightened after the field BG is composited and before
// the combatant sprites are drawn (the call site). Sharp onset at the crit strike, then a linear fade over the slash's
// duration; intensity = critFlashLeft / duration. Marle's crits never set critFlashLeft.
#define CT_CRIT_FLASH_PEAK 28   // peak lerp-toward-white % (battle_crit.md sec. C.2: fb-mean 80->~126 = ~+0.28)
void battleCritFlashRenderN(uint8_t* fb, size_t npx, const CtBattleHost* h);
void battleCritFlashRender(uint8_t* fb, const CtBattleHost* h) { battleCritFlashRenderN(fb, (size_t)CAMW * CAMH, h); }
void battleCritFlashRenderN(uint8_t* fb, size_t npx, const CtBattleHost* h) {
  if (!fb || !h || h->critFlashLeft <= 0) return;
  int inten = h->critFlashLeft;                                 // dur..1 (peak at the slash, then linear fade)
  int denom = h->critFlashDur > 0 ? h->critFlashDur : CT_CRIT_FLASH_DUR;   // per-slash duration (sec. 2: Flash 1 ~7f /
  for (size_t i = 0; i < npx * 3; i++) {                        //   Flash 2 ~15f) -> both peak at CT_CRIT_FLASH_PEAK
    int p = fb[i];
    p += (255 - p) * CT_CRIT_FLASH_PEAK * inten / (100 * denom);   // lerp toward white
    fb[i] = (uint8_t)(p > 255 ? 255 : p);
  }
}
// GATO is singing: an enemy action is live with the song tech selector $9877==0x10 (same gate the
// spotlight uses; battleGatoRender only draws GATO, so "an enemy sings" == GATO sings in the GATO fight).
static int battleGatoSinging(const uint8_t* mem, const CtBattleHost* h) {
  return h && h->actActive && h->actAttacker >= 3 && mem[0x9877] == 0x10;
}
// Cyclone's screen darken is the script's `80 02 F0` / `80 12 F0`: two objslot fade records on CGRAM $10-$7F (battle.c
// battleFxPalStage), drawn through the live page (the arena baked with the battle's CGRAM), as the run-off's fade and
// X-Strike's `80 02 C0`.

// The song's spotlight is the arena's own colour math (CtBattleFxLayerCompose): its program's BG3 beam on the sub
// screen (TS = 04) added to BG1/BG2 (CGADSUB = 03, no half) over lines 0-160, with the room's palettes faded down under
// it.
// The battle's message window, as the cartridge shows it (disasm/notes/battle_message_window.md): 24 lines of the band
// preset the open window selects ($CCEC = $10 added to the id, D1/FE5E) with BG1 and BG3 on the main screen (ch4, TM = 05),
// both reading the tilemap at VRAM $7800 (ch0's block $BE9B), each at its own scroll:
//   BG1  ch1's record $CA02 (the window below: vofs FF27, D1/F35F) or $CA06 (above: 00D7): its lines 224-247, the frame
//        rows 28-30. The tiles are the field window's (FF/9E10 + colour * $280: F0-FF and 3FC-3FF, as the strip's
//        frames), coloured from the live page $2200 and through the line's colour math -- ch5's records $C0EF + 4 * line
//        (CGWSEL CGADSUB COLDATA SETINI, built by D1/F88C: add 8..1, subtract 0..7, none on the last line).
//   BG3  ch3's record $CA0E (below: 000D) or $CA12 (above: 00BD): its lines 198-221, the text rows 24-27. The tiles are the
//        strip the text engine drew at $7E:B400 (C2/0003 / C2/0009, battle.c battleMsgVwfBegin / battleMsgVwfRun): tiles
//        100-11F at $B400 and 130-14F at $B600, 2 bpp, the palette the word names (2: CGRAM 8-11). A word without the
//        priority bit lies under BG1's opaque window ($2105 = 09, ch6's $C14F); the blank tile 1FF draws nothing.
// The rows are the boot's image (CC/E4FC-E563 builds it at $7E:7FFD and uploads it; battle.c CtBattleMsgWindowRows):
// twelve rows from row 24. WRAM's copy does not last the fight, VRAM's does.
static uint16_t battleMsgWindowWord(int row, int col) {
  if (row < 24 || row >= 36) return 0;
  const uint8_t* b = CtBattleMsgWindowRows() + (row - 24) * 0x40 + (col & 31) * 2;
  return (uint16_t)(b[0] | (b[1] << 8));
}
static void battleMsgWindowDraw(uint8_t* fb, const uint8_t* mem, const uint8_t* tiles, int top) {
  long romLen = 0; const uint8_t* rom = CtBattleRom(&romLen);
  const uint8_t* frame = CtRomPtr(rom, romLen, 0x3F9E10L + (long)(mem[0x2991] & 7) * 0x280, 0x280);   // the Window Color's tiles
  int below = (top == CT_BRESULT_Y_BOTTOM);
  int r1 = below ? 0xCA02 : 0xCA06, r3 = below ? 0xCA0E : 0xCA12;
  int h1 = (mem[r1] | (mem[r1 + 1] << 8)) & 0x3FF, v1 = (mem[r1 + 2] | (mem[r1 + 3] << 8)) & 0x3FF;
  int h3 = (mem[r3] | (mem[r3 + 1] << 8)) & 0x3FF, v3 = (mem[r3 + 2] | (mem[r3 + 3] << 8)) & 0x3FF;
  uint8_t fix[3] = { 0, 0, 0 };
  for (int r = 0; r < CT_BRESULT_H; r++) {
    int y = top + r;
    const uint8_t* rec = mem + 0xC0EF + 4 * r;
    uint8_t op = rec[1], cd = rec[2];
    if (cd & 0x20) fix[0] = cd & 0x1F;
    if (cd & 0x40) fix[1] = cd & 0x1F;
    if (cd & 0x80) fix[2] = cd & 0x1F;
    if (y < 0 || y >= CAMH) continue;
    int l1 = (y + 1 + v1) & 0xFF, l3 = (y + 1 + v3) & 0xFF;
    for (int x = 0; x < 256; x++) {
      int cw = mem[0x2200] | (mem[0x2201] << 8), layer = 0x20;        // the backdrop
      { int bx = (x + h1) & 0xFF;
        uint16_t w = battleMsgWindowWord(l1 >> 3, bx >> 3);
        int t = w & 0x3FF, k = (t >= 0xF0 && t <= 0xFF) ? t - 0xF0 : (t >= 0x3FC) ? 16 + (t - 0x3FC) : -1;
        if (k >= 0 && frame) {
          int ty = (w & 0x8000) ? 7 - (l1 & 7) : (l1 & 7), bit = (w & 0x4000) ? (bx & 7) : 7 - (bx & 7);
          const uint8_t* g = frame + k * 32 + ty * 2;
          int p = ((g[0] >> bit) & 1) | (((g[1] >> bit) & 1) << 1) | (((g[16] >> bit) & 1) << 2) | (((g[17] >> bit) & 1) << 3);
          if (p) { int ci = ((w >> 10) & 7) * 16 + p; cw = mem[0x2200 + ci * 2] | (mem[0x2201 + ci * 2] << 8); layer = 0x01; }
        } }
      { int bx = (x + h3) & 0xFF;
        uint16_t w = battleMsgWindowWord(l3 >> 3, bx >> 3);
        int t = w & 0x3FF;
        const uint8_t* g = (t >= 0x100 && t < 0x120) ? tiles + (t - 0x100) * 16
                         : (t >= 0x130 && t < 0x150) ? tiles + 0x200 + (t - 0x130) * 16 : NULL;
        if ((w & 0x2000) && g) {
          int fy = (w & 0x8000) ? 7 - (l3 & 7) : (l3 & 7), bit = (w & 0x4000) ? (bx & 7) : 7 - (bx & 7);
          int v = ((g[fy * 2] >> bit) & 1) | (((g[fy * 2 + 1] >> bit) & 1) << 1);
          if (v) { int ci = ((w >> 10) & 7) * 4 + v; cw = mem[0x2200 + ci * 2] | (mem[0x2201 + ci * 2] << 8); layer = 0x04; }
        } }
      uint8_t rgb[3];
      for (int c = 0; c < 3; c++) {
        int c5 = (cw >> (5 * c)) & 0x1F;
        if (op & layer) {
          c5 = (op & 0x80) ? c5 - fix[c] : c5 + fix[c];
          if (op & 0x40) c5 >>= 1;
          c5 = c5 < 0 ? 0 : c5 > 31 ? 31 : c5;
        }
        rgb[c] = (uint8_t)((c5 << 3) | (c5 >> 2));
      }
      plot(fb, x, y, rgb[0], rgb[1], rgb[2]);
    }
  }
}
// The window is up while its band preset is: `$CCEC = $10` (CD/028C, CD/0302, CD/0332; cleared by CD/01FD and the dwell
// service D1/E7EC), whatever the message -- the strip holds what the engine drew for it, typed or whole. The victory's
// lines keep their box in the results machine's phases instead (battle.c battleResultsTick: up in a line's phases 0 and
// 1, from the end of the 3+64+7 hold -- less the 64 when C1/35A9 returned early, $2989 bit 0); their text is the strip's
// too (battleResultLinePost).
// The window sits opposite the HUD strip: both are placed by the same band presets (battle_hud_strip_position.md) --
// preset $12 the strip at renderY 8..55 and the window at 184..207, preset $13 the window at 8..31 and the strip at
// 160..207.
// The window's band is the installed table's: the presets with `$CCEC` = $10 in their id (D1/FE5E) put a second $BE9B
// entry in $7E:C867, outside the strip's rows (ctBattleHudBand). D1/FE70 installs a preset on the NMI after its request
// (`INC $CA24`), so the band opens and closes a frame after `$CCEC` changes -- while the text tiles follow the strip a
// half a frame (battle.c battleMsgStripUpload). Returns the entry's lines (0: no window on screen), *top its first row.
static int ctBattleMsgBand(const uint8_t* mem, int* top) {
  int acc = 0;
  int y0 = CT_BHUD_Y0 + (battleWindowsBottom(mem) ? 0 : (CT_BHUD_Y0_TOP - CT_BHUD_Y0));
  for (int a = 0xC867; a + 2 < 0xC867 + 0x1E; a += 3) {
    int c = mem[a];
    if (!c) break;
    int n = (c & 0x80) ? ((c & 0x7F) ? (c & 0x7F) : 0x80) : c;
    if ((mem[a + 1] | (mem[a + 2] << 8)) == 0xBE9B && !(acc < y0 + CT_BHUD_H && acc + n > y0)) { *top = acc; return n; }
    acc += n;
  }
  return 0;
}
void battleResultsRender(uint8_t* fb, const CtBattleHost* h, const uint8_t* font, const uint8_t* rom, long romLen) {
  (void)font; (void)rom; (void)romLen;
  if (!fb || !h || !h->mem) return;
  int bandTop = 0;
  // (...once the fight's own NMI has run CD/088D: until the boot's CD/0399 the table in WRAM is whatever the last
  // fight left, and the cartridge's NMI, on CD/09F1, shows none of it.)
  int band = h->msgStripLive ? ctBattleMsgBand(h->mem, &bandTop) : 0;
  // No window in the table: a live fight has none on screen. A host staged by hand has no installed table to read, and
  // its window is the preset byte's or the results machine's phase (CT_BATTLE_RENDER_RESULTLINE).
  if (!band && h->msgStripLive) return;
  if (!band && h->mem[0xCCEC] != 0x10) {
    int vhold = (h->mem[0x2989] & 0x01) ? CT_BATTLE_VICTORY_CELEBRATE - CT_BATTLE_VICTORY_LADDER : CT_BATTLE_VICTORY_CELEBRATE;
    if (!h->victoryHold || h->victoryHold < vhold) return;
    if (h->resultLine < 0 || h->resultLine >= h->resultN) return;
    // CD/01FD `STZ $CCEC` closes the window between lines: phases 2/3 are the 16-frame post-close hold plus the next
    // line's build, and the screen has no box for those 19-20 frames.
    if (h->resultPhase < 0 || h->resultPhase >= 2) return;
  }
  int boxTop = battleWindowsBottom(h->mem) ? CT_BRESULT_Y_TOP : CT_BRESULT_Y_BOTTOM;
  if (band) boxTop = bandTop;
  for (int y = boxTop + g_fillBoxDy; y < boxTop + g_fillBoxDy + CT_BRESULT_H; y++) if (y >= 0 && y < CAMH) g_bBoxRow[y] = 1;
  // The text tiles: VRAM's copy where the fight's NMI keeps one (battle.c battleMsgStripUpload: a half a frame), else
  // the strip itself ($7E:B400-$B7FF is the two halves in VRAM's order) -- a host staged by hand.
  battleMsgWindowDraw(fb, h->mem, h->msgStripLive ? h->msgStripVram : h->mem + 0xB400, boxTop);
}
// ---- Anim engine, stage 1: GATO's pose tick, assembly builder and tile gather (battle_anim_engine.md sec. B.1) ----
// C1/3360 tick -> $967B -> C1/1C4A gather + CF/EB60 compose. The per-facing pose window (animeng_e4_gato.h) is a
// 4-cursor loop of E3 assembly indices; each E3 record (animeng_e3_gato.h, ADDENDUM 1 layout) carries the 12 (dx,dy)
// OAM positions and the 48 cell-words that gather the pose's tiles from the $7F8000 sheet (animeng_sheet_gato.h).

// GATO's fixed OBJ-cell tile order (compose walks these in lockstep with the 12 positions; builder sec. 4).
static const uint16_t ctAnimengGatoTileOrder[12] =
  { 0x68,0x6A,0x6C,0x6E,0x80,0x82,0x84,0x86,0x88,0x8A,0x8C,0x8E };
// cell-word raster index (0..47) -> destination VRAM 8x8 tile number (the tiles dossier's sec. 3 map).
static int ctAnimengVramRaster(int i) {
  static const uint16_t row[6] = { 0x68,0x78,0x80,0x90,0x88,0x98 };
  return row[i >> 3] + (i & 7);
}
// reverse8(b) = the C0/FD00 bit-reversal table (H-flip a 4bpp tile byte; tiles sec. 2).
static uint8_t ctAnimengRev8(uint8_t b) {
  b = (uint8_t)(((b & 0xF0u) >> 4) | ((b & 0x0Fu) << 4));
  b = (uint8_t)(((b & 0xCCu) >> 2) | ((b & 0x33u) << 2));
  b = (uint8_t)(((b & 0xAAu) >> 1) | ((b & 0x55u) << 1));
  return b;
}
// GATO's sheet from the ROM (disasm/notes/battle_sheet_decomp.md): with the ROM loaded, GATO's compressed sheet
// ($DF:0000, via the enemy-gfx pointer chain E4:F600[+0] -> E4:2000) is decompressed once and gathered from;
// otherwise the baked fixture, which holds the same 0x160 tiles and stays the check datum (--sheetcheck).
static uint8_t g_gatoSheetRom[CT_ANIMENG_SHEET_GATO_N][32];
static int g_gatoSheetRomState = 0;   // 0 = untried, 1 = ROM-decompressed in use, -1 = baked-fixture fallback
static const uint8_t (*ctAnimengGatoSheet(void))[32] {
  if (g_gatoSheetRomState == 0) {
    int n = CtBattleDecompressEnemySheet(0x92, (uint8_t*)g_gatoSheetRom, (int)sizeof g_gatoSheetRom);
    g_gatoSheetRomState = (n == (int)sizeof g_gatoSheetRom) ? 1 : -1;
  }
  return (g_gatoSheetRomState == 1) ? (const uint8_t (*)[32])g_gatoSheetRom : ctAnimengSheetGato;
}
// Gather (C1/1C4A cell-word pass): E3 record `idx` cell-words -> a 0xA0-entry 8x8 tile buffer (indexed by
// VRAM tile 0x68-0x9F), pulling pixels from the sheet (bit-reversed when the cell-word's Hflip bit14 is set).
static void ctAnimengGather(int idx, uint8_t win[0xA0][32]) {
  memset(win, 0, 0xA0 * 32);
  if (idx < 0 || idx >= CT_ANIMENG_E3_GATO_N) return;
  const CtAnimengE3Rec* r = &ctAnimengE3Gato[idx];
  const uint8_t (*sheet)[32] = ctAnimengGatoSheet();
  for (int i = 0; i < 48; i++) {
    uint16_t w = r->cw[i];
    int src = w & 0x07FF, vt = ctAnimengVramRaster(i);
    if (src == 0 || vt >= 0xA0 || src >= CT_ANIMENG_SHEET_GATO_N) continue;   // word 0 = blank/skip
    const uint8_t* t = sheet[src];
    if (w & 0x4000) for (int k = 0; k < 32; k++) win[vt][k] = ctAnimengRev8(t[k]);   // H-flip
    else            memcpy(win[vt], t, 32);
  }
}
// The pose tick (closed form of C1/3360 for the fixed per-facing loop): facing window + anim clock ->
// current E3 assembly index. phase (clk-82)%period walks the 4 cursor dwells (period 120 for idle).
static int ctAnimengPoseIdx(int facing, int clk) {
  if (facing < 0 || facing > 3) facing = 1;
  const CtAnimengWindow* wnd = &ctAnimengWinGato[facing];
  int period = 0; for (int c = 0; c < 4; c++) period += wnd->step[c].dwell;
  if (period <= 0) return wnd->step[0].idx;
  int phase = (clk - CT_BATTLE_COMBAT_LIVE_F) % period; if (phase < 0) phase += period;
  int cur = 0; while (cur < 3 && phase >= wnd->step[cur].dwell) { phase -= wnd->step[cur].dwell; cur++; }
  return wnd->step[cur].idx;
}
// Blit one GATO pose assembly (idx) at the live foot: gather its tiles, then compose the 12 OBJ cells at
// (foot + dx, foot + dy) with the palette (CF/EB60; hf=vf=0 in every facing, corpus 1.1/2.4).
static void ctAnimengGatoBlit(uint8_t* fb, int idx, int footX, int footY, const uint16_t* palw) {
  static uint8_t win[0xA0][32];
  ctAnimengGather(idx, win);
  if (idx < 0 || idx >= CT_ANIMENG_E3_GATO_N) return;
  const CtAnimengE3Rec* r = &ctAnimengE3Gato[idx];
  for (int j = 11; j >= 0; j--)                        // high oidx first (SNES low index = on top)
    battleBlitCell(fb, win, 0xA0, ctAnimengGatoTileOrder[j],
                   footX + r->pos[j].dx, footY + r->pos[j].dy, palw, 0, 0);
}

// ---- Anim engine, stage 3: the PC pose engine, parallel to GATO's above ----
// The same builder and compose (builder sec. 6: C1/1C4A's 7 callers cover both PCs and enemies); only the tick source
// (the PC tick C1/2E00) and the 4-cell record form differ. The PC records (animeng_e3_pc.h) carry the 4 (dx,dy) OAM
// positions and the 16 cell-words that gather the pose tiles from the ROM sheet (animeng_sheet_pc.h); the windows
// (animeng_e4_pc.h) select the E3 index per idle state / attack pose. Poses are foot-relative (the mover owns travel).
static const CtAnimengPcRec* ctAnimengPcRec(const CtAnimengPcRec* t, int n, int idx) {
  for (int i = 0; i < n; i++) if (t[i].idx == idx) return &t[i];   // sparse idx -> record (~10 entries)
  return 0;
}
static const uint8_t* ctAnimengPcSheet(const CtAnimengPcSheetTile* s, int n, int src) {
  for (int i = 0; i < n; i++) if (s[i].src == src) return s[i].px; // sparse src -> 8x8 sheet tile
  return 0;
}
// Gather a 4-cell PC record's 16 cell-words into a tile buffer indexed by absolute VRAM tile (Crono 0x08-
// 0x1F / Marle 0x20-0x37). raster: word i -> vt0 + (i%8) + 0x10*(i/8); bit-reverse (C0/FD00) on Hflip bit14.
static void ctAnimengPcGather(const CtAnimengPcRec* r, const CtAnimengPcSheetTile* sheet, int nsheet,
                              int vt0, uint8_t win[0x40][32]) {
  memset(win, 0, 0x40 * 32);
  for (int i = 0; i < 16; i++) {
    uint16_t w = r->cw[i]; int src = w & 0x07FF, vt = vt0 + (i & 7) + 0x10 * (i >> 3);
    if (src == 0 || vt < 0 || vt >= 0x40) continue;      // word 0 = blank/skip
    const uint8_t* t = ctAnimengPcSheet(sheet, nsheet, src);
    if (!t) continue;
    if (w & 0x4000) for (int k = 0; k < 32; k++) win[vt][k] = ctAnimengRev8(t[k]);   // H-flip
    else            memcpy(win[vt], t, 32);
  }
}
// Per-charId PC pose-engine binding: E3 records, sheet and the internal gather-buffer base vt0 (charId 0 Crono /
// 1 Marle / 2 Lucca / 4 Frog; battle_3pc_lucca_frog.md sec. 1.1). vt0 is a self-contained buffer index (each blit
// re-gathers), not the real per-combatant VRAM slot. Unknown charId -> 0.
typedef struct { const CtAnimengPcRec* e3; int e3n; const CtAnimengPcSheetTile* sheet; int sheetn; int vt0; } CtPcPoseBind;
static int ctPcPoseBind(int charId, CtPcPoseBind* b) {
  switch (charId & 7) {
    case 0: *b=(CtPcPoseBind){ctAnimengE3Crono,CT_ANIMENG_E3_CRONO_N,ctAnimengSheetCrono,CT_ANIMENG_SHEET_CRONO_N,0x08}; return 1;
    case 1: *b=(CtPcPoseBind){ctAnimengE3Marle,CT_ANIMENG_E3_MARLE_N,ctAnimengSheetMarle,CT_ANIMENG_SHEET_MARLE_N,0x20}; return 1;
    case 2: *b=(CtPcPoseBind){ctAnimengE3Lucca,CT_ANIMENG_E3_LUCCA_N,ctAnimengSheetLucca,CT_ANIMENG_SHEET_LUCCA_N,0x08}; return 1;
    case 4: *b=(CtPcPoseBind){ctAnimengE3Frog, CT_ANIMENG_E3_FROG_N, ctAnimengSheetFrog, CT_ANIMENG_SHEET_FROG_N, 0x20}; return 1;
    default: return 0;   // Robo/Ayla/Magus (3/5/6): no baked E3 base/sheet (the ROM path serves them)
  }
}
// Blit a PC pose (4 cells) at the live foot, dispatched on charId (the palette is the caller's `palw`). idx = an E3
// assembly index (idle cycle or attack ladder); the 4 cells' top-left tiles are vt0 + {0,2,4,6}. The record and tiles
// come from the sparse bakes first, then from the ROM (battle_facing_engine.md sec. 3.1: the bakes hold the ROM's
// bytes; the ROM path serves the per-facing poses the bakes do not hold). Nothing is drawn only if both are absent.
// (`lay`: the record whose cell OFFSETS the four entries take, when it is not the tiles' own -- a seat whose VRAM still
//  holds the pose before: the builder C1/1C4A stores the new record's dx,dy at once (`$9F47..`, what the compose reads
//  on the next frame) and its tiles only into the seat's buffer, which the NMI's group upload ships later or, after the
//  ladder's last pass, not at all. MEASURED on the rule's cartridge, playthrough leg 43's victory: Marle's `$9909` is 62
//  on row f1403 and 63 on f1407, the ladder's last pass; VRAM words $0281-$03FE change between f1404 and f1406 and not
//  again to f1500; her four OAM entries stand where record 63 puts them, with the tiles of 62.)
static const CtAnimengPcRec* ctAnimengPcRecOf(const CtPcPoseBind* b, int charId, int idx, CtAnimengPcRec* romRec) {
  const CtAnimengPcRec* r = ctAnimengPcRec(b->e3, b->e3n, idx);
  if (r) return r;
  uint16_t cw[16]; int8_t pos[8];                        // ROM-direct record (E4:2300[cid] + idx*0x28)
  if (!CtBattlePcE3Rec(charId, idx, cw, pos)) return NULL;
  romRec->idx = (uint8_t)idx;
  for (int i = 0; i < 16; i++) romRec->cw[i] = cw[i];
  for (int c = 0; c < 4; c++) { romRec->pos[c].dx = pos[c * 2]; romRec->pos[c].dy = pos[c * 2 + 1]; }
  return romRec;
}
static void ctAnimengPcBlitOn(uint8_t* fb, int charId, int idx, int lay, int footX, int footY, const uint16_t* palw) {
  static uint8_t win[0x40][32];
  CtPcPoseBind b;
  if (!ctPcPoseBind(charId, &b)) {
    // Robo/Ayla/Magus: no sparse bake -- ROM-only bind (vt0 0x08; self-contained gather buffer)
    b.e3 = NULL; b.e3n = 0; b.sheet = NULL; b.sheetn = 0; b.vt0 = 0x08;
  }
  CtAnimengPcRec romRec, layRec;
  const CtAnimengPcRec* r = ctAnimengPcRecOf(&b, charId, idx, &romRec);
  if (!r) return;
  const CtAnimengPcRec* rl = lay == idx ? r : ctAnimengPcRecOf(&b, charId, lay, &layRec);
  if (!rl) rl = r;
  memset(win, 0, sizeof win);
  for (int i = 0; i < 16; i++) {
    uint16_t w = r->cw[i]; int src = w & 0x07FF, vt = b.vt0 + (i & 7) + 0x10 * (i >> 3);
    if (src == 0 || vt < 0 || vt >= 0x40) continue;      // word 0 = blank/skip
    const uint8_t* t = ctAnimengPcSheet(b.sheet, b.sheetn, src);
    if (!t) t = CtBattlePcSheetTile(charId, src);        // ROM-direct raw sheet (E4:2000[cid] + src*0x20)
    if (!t) continue;
    if (w & 0x4000) for (int k = 0; k < 32; k++) win[vt][k] = ctAnimengRev8(t[k]);   // H-flip (C0/FD00)
    else            memcpy(win[vt], t, 32);
  }
  const uint16_t order[4] = { (uint16_t)b.vt0, (uint16_t)(b.vt0+2), (uint16_t)(b.vt0+4), (uint16_t)(b.vt0+6) };
  for (int j = 3; j >= 0; j--)                           // high oidx first (SNES low index = on top)
    battleBlitCell(fb, win, 0x40, order[j],
                   footX + rl->pos[j].dx, footY + rl->pos[j].dy, palw, 0, 0);
}
static void ctAnimengPcBlit(uint8_t* fb, int charId, int idx, int footX, int footY, const uint16_t* palw) {
  ctAnimengPcBlitOn(fb, charId, idx, idx, footX, footY, palw);
}
// Debug (CT_ANIMENG_ATKTRACE -> stderr): log the engine's per-frame GATO pose selection during the attack/song
// branches (which E3 assembly the script and facing select). Inert unless the env is set.
static void ctAnimengGatoTrace(const CtBattleHost* h, const char* tag, int fac, int idx, int fx, int fy) {
  static int on = -1; if (on < 0) { const char* t = getenv("CT_ANIMENG_ATKTRACE"); on = (t && *t) ? 1 : 0; }
  if (on) fprintf(stderr, "animengpose f%d %s facing=%d idx=0x%02X foot=(%d,%d)\n", h->frames, tag, fac, idx, fx, fy);
}
// CT_ANIMENG_SELFCHECK (battle_anim_engine.md sec. B.1): the pose engine's tile gather (ctAnimengGather) must reproduce
// the idle bakes over GATO's tile window 0x68-0x9F (gather(idx00) == ctBattleAnimTiles[6], kf6 rest; gather(idx05) ==
// ctBattleAnimTiles[7], kf7 swap), and the facing-1 tick window must be the period-120 claw swap (idx04 rest cursor /
// idx05 swap cursor).
int ctAnimengSelfcheck(void) {
  static uint8_t win[0xA0][32];
  int m00 = 0, m05 = 0;
  ctAnimengGather(0x00, win);
  for (int t = 0x68; t < 0xA0; t++) if (!memcmp(win[t], ctBattleAnimTiles[6][t], 32)) m00++;
  ctAnimengGather(0x05, win);
  for (int t = 0x68; t < 0xA0; t++) if (!memcmp(win[t], ctBattleAnimTiles[7][t], 32)) m05++;
  const CtAnimengWindow* w1 = &ctAnimengWinGato[1];
  int period = 0; for (int c = 0; c < 4; c++) period += w1->step[c].dwell;
  int rest = ctAnimengPoseIdx(1, CT_BATTLE_COMBAT_LIVE_F + 0);   // cursor 0 = idx04 (rest)
  int swap = ctAnimengPoseIdx(1, CT_BATTLE_COMBAT_LIVE_F + 90);  // phase 90 = cursor 3 = idx05 (swap)
  int ok = (m00 == 56 && m05 == 56 && period == 120 && rest == 0x04 && swap == 0x05);
  printf("animengcheck: gather idx00-vs-kf6=%d/56 idx05-vs-kf7=%d/56 idle-period=%d idle-rest=0x%02X idle-swap=0x%02X -> %s\n",
         m00, m05, period, rest, swap, ok ? "BYTE-EXACT" : "MISMATCH");
  // Stage 2: the gather reproduces the attack bakes: gather(0x11) == the up rear-up (ctGatoAtkTiles0), gather(0x15) ==
  // the front claw-swipe GS1 (ctGatoSwipeTiles[0]).
  int mUp = 0, mFr = 0;
  ctAnimengGather(0x11, win);
  for (int t = 0x68; t < 0xA0; t++) if (!memcmp(win[t], ctGatoAtkTiles0[t], 32)) mUp++;
  ctAnimengGather(0x15, win);
  for (int t = 0x68; t < 0xA0; t++) if (!memcmp(win[t], ctGatoSwipeTiles[0][t], 32)) mFr++;
  int okA = (mUp == 56 && mFr == 56);
  printf("animengcheck-atk: gather idx11-vs-atkUp=%d/56 idx15-vs-swipeGS1=%d/56 -> %s\n",
         mUp, mFr, okA ? "BYTE-EXACT" : "MISMATCH");
  // Stage 3, PCs: the PC gather reproduces the stance bake and the E3 (dx,dy) the stance cell positions. Crono's stance
  // is E3 idx 0xC6, Marle's 0xDA; compares the 16 gathered 8x8 tiles (0x08-0x1F Crono / 0x20-0x37 Marle) to
  // ctBattleStanceObjTiles and the 4 cell offsets.
  static uint8_t pcwin[0x40][32];
  const CtAnimengPcRec* rc = ctAnimengPcRec(ctAnimengE3Crono, CT_ANIMENG_E3_CRONO_N, CT_ANIMENG_CRONO_STANCE);
  const CtAnimengPcRec* rm = ctAnimengPcRec(ctAnimengE3Marle, CT_ANIMENG_E3_MARLE_N, CT_ANIMENG_MARLE_STANCE);
  int mC = 0, mM = 0, pC = 0, pM = 0;
  if (rc) { ctAnimengPcGather(rc, ctAnimengSheetCrono, CT_ANIMENG_SHEET_CRONO_N, 0x08, pcwin);
    for (int c = 0; c < 2; c++) for (int t = 0x08 + c*0x10; t < 0x10 + c*0x10; t++)
      if (!memcmp(pcwin[t], ctBattleStanceObjTiles[t], 32)) mC++;                     // 16 tiles
    static const int co[4] = {0,1,2,3}; static const uint8_t ct[4] = {0x08,0x0A,0x0C,0x0E};
    for (int j = 0; j < 4; j++) {   // E3 (dx,dy) + foot(134,144) == the stance cell (x,y)
      int sx = CT_ANIMENG_CRONO_FOOT_X + rc->pos[co[j]].dx, sy = CT_ANIMENG_CRONO_FOOT_Y + rc->pos[co[j]].dy;
      const CtStanceObj* s = &ctBattleStanceObj[j]; (void)ct;
      if (s->tile == ct[j] && s->x == sx && s->y == sy) pC++;
    }
  }
  if (rm) { ctAnimengPcGather(rm, ctAnimengSheetMarle, CT_ANIMENG_SHEET_MARLE_N, 0x20, pcwin);
    for (int c = 0; c < 2; c++) for (int t = 0x20 + c*0x10; t < 0x28 + c*0x10; t++)
      if (!memcmp(pcwin[t], ctBattleStanceObjTiles[t], 32)) mM++;                     // 16 tiles
    static const uint8_t mt[4] = {0x20,0x22,0x24,0x26};
    for (int j = 0; j < 4; j++) {
      int sx = CT_ANIMENG_MARLE_FOOT_X + rm->pos[j].dx, sy = CT_ANIMENG_MARLE_FOOT_Y + rm->pos[j].dy;
      const CtStanceObj* s = &ctBattleStanceObj[16 + j];   // Marle cells are stance objs 16..19
      if (s->tile == mt[j] && s->x == sx && s->y == sy) pM++;
    }
  }
  // Stage 3, attack: the strike pose (A4 = E3 idx 0x51) reproduces the ctBattleAnimKf A4 strike bake (gather ==
  // ctBattleAnimTiles[3] over Crono's 16 tiles). 0x52 is the within-pose sword-arc apex (O10 stream), not the A4 bake.
  int mS = 0;
  const CtAnimengPcRec* rs = ctAnimengPcRec(ctAnimengE3Crono, CT_ANIMENG_E3_CRONO_N, ctAnimengCronoAtkByPose[3]);
  if (rs) { ctAnimengPcGather(rs, ctAnimengSheetCrono, CT_ANIMENG_SHEET_CRONO_N, 0x08, pcwin);
    for (int c = 0; c < 2; c++) for (int t = 0x08 + c*0x10; t < 0x10 + c*0x10; t++)
      if (!memcmp(pcwin[t], ctBattleAnimTiles[3][t], 32)) mS++;                       // 16 tiles vs A4_strike bake
  }
  int okPC = (mC == 16 && mM == 16 && pC == 4 && pM == 4 && mS == 16);
  printf("animengcheck-pc: crono-stance gather=%d/16 pos=%d/4  marle-stance gather=%d/16 pos=%d/4  crono-strike gather=%d/16 -> %s\n",
         mC, pC, mM, pM, mS, okPC ? "BYTE-EXACT" : "MISMATCH");
  // Stage 3, Lucca and Frog (battle_3pc_lucca_frog.md sec. 1.1/1.4/1.5): the per-charId binding gathers each PC's idle
  // stance from its ROM sheet with every non-blank cell-word resolved (Lucca 0x31: 8, Frog 0x3B: 9; the sheets $D36B40 /
  // $D30000 are uncompressed in ROM), plus the baked Lucca attack ladder (sec. 1.5, $9907[1] windup -> strike ->
  // recover).
  CtPcPoseBind lb, fbnd;
  int lBound = ctPcPoseBind(2, &lb), fBound = ctPcPoseBind(4, &fbnd);
  const CtAnimengPcRec* rl = lBound ? ctAnimengPcRec(lb.e3, lb.e3n, CT_ANIMENG_LUCCA_STANCE) : 0;
  const CtAnimengPcRec* rf = fBound ? ctAnimengPcRec(fbnd.e3, fbnd.e3n, CT_ANIMENG_FROG_STANCE) : 0;
  int lRes = 0, lNb = 0, fRes = 0, fNb = 0;
  if (rl) for (int i = 0; i < 16; i++) { int src = rl->cw[i] & 0x07FF; if (!src) continue; lNb++;
             if (ctAnimengPcSheet(lb.sheet, lb.sheetn, src)) lRes++; }
  if (rf) for (int i = 0; i < 16; i++) { int src = rf->cw[i] & 0x07FF; if (!src) continue; fNb++;
             if (ctAnimengPcSheet(fbnd.sheet, fbnd.sheetn, src)) fRes++; }
  static const uint8_t kLuccaLadder[CT_ANIMENG_LUCCA_ATK_N] = { 0xEC, 0x3D, 0x05, 0x23, 0x2A, 0xA8, 0xA9, 0xAA };
  int ladderOk = (memcmp(ctAnimengLuccaAtkLadder, kLuccaLadder, CT_ANIMENG_LUCCA_ATK_N) == 0);
  int okPC2 = (lBound && fBound && rl && rf && lRes == lNb && lNb == 8 && fRes == fNb && fNb == 9 && ladderOk);
  printf("animengcheck-pc2: lucca-idle(0x31) gather=%d/%d  frog-idle(0x3B) gather=%d/%d  lucca-ladder=%s -> %s\n",
         lRes, lNb, fRes, fNb, ladderOk ? "OK" : "BAD", okPC2 ? "BYTE-EXACT" : "MISMATCH");
  // Marle's melee ladder (battle_facing_engine.md ADDENDUM-MARLE-MELEE): the five flat window offsets give the f0
  // instance {1C 2D 90 91 6F} and the f2 instance {24 35 94 95 75} (battle_polish3.md sec. 3.1), the per-facing law.
  {
    static const int MOF[5] = { 0x18, 0x2A, 0xC9, 0xCA, 0x38 };
    static const int MF0[5] = { 0x1C, 0x2D, 0x90, 0x91, 0x6F };
    static const int MF2[5] = { 0x24, 0x35, 0x94, 0x95, 0x75 };
    if (!CtBattleRom(0)) {                                 // selfcheck may run before the battle ROM load
      const char* rp = getenv("CT_ROM"); if (!rp) rp = "Chrono_Trigger_USA_SNES.sfc";
      CtBattleLoadRom(rp);
    }
    int okM = 1; char l0[64], l2[64]; int p0 = 0, p2 = 0;
    for (int k = 0; k < 5; k++) {
      int v0 = CtBattlePcWinPose(1, MOF[k], 0, 0), v2 = CtBattlePcWinPose(1, MOF[k], 0, 2);
      okM &= (v0 == MF0[k]) && (v2 == MF2[k]);
      p0 += snprintf(l0 + p0, sizeof l0 - p0, "%02X ", v0 & 0xFF);
      p2 += snprintf(l2 + p2, sizeof l2 - p2, "%02X ", v2 & 0xFF);
    }
    printf("animengcheck-marlemelee: f0=[%s] f2=[%s] -> %s\n", l0, l2, okM ? "BYTE-EXACT" : "MISMATCH");
    okPC2 &= okM;
    // crossbow ladder (ADDENDUM-CROSSBOW-FACING): +0xC4/C5/C6 + idle[0]; f0 = the bat3marle_f0 live
    // capture {2F 88 89 D3}, f2 = the bake {37 8C 8D D9}.
    static const int XOF[4] = { 0xC4, 0xC5, 0xC6, 0x0C };
    static const int XF0[4] = { 0x2F, 0x88, 0x89, 0xD3 };
    static const int XF2[4] = { 0x37, 0x8C, 0x8D, 0xD9 };
    int okX = 1; p0 = 0; p2 = 0;
    for (int k = 0; k < 4; k++) {
      int v0 = CtBattlePcWinPose(1, XOF[k], 0, 0), v2 = CtBattlePcWinPose(1, XOF[k], 0, 2);
      okX &= (v0 == XF0[k]) && (v2 == XF2[k]);
      p0 += snprintf(l0 + p0, sizeof l0 - p0, "%02X ", v0 & 0xFF);
      p2 += snprintf(l2 + p2, sizeof l2 - p2, "%02X ", v2 & 0xFF);
    }
    printf("animengcheck-marlebow: f0=[%s] f2=[%s] -> %s\n", l0, l2, okX ? "BYTE-EXACT" : "MISMATCH");
    okPC2 &= okX;
  }
  return (ok && okA && okPC && okPC2) ? 0 : 1;
}
// CT_ENEMY_STAGE_SELFCHECK: the ROM-driven staging resolver (CtBattleEnemyPoseStage, disasm/notes/battle_pose_staging.md)
// must reproduce the oracle's staging for GATO/Naga-ette/Hetake/Diablos; the idle rest index (CtBattleEnemyIdleRest)
// must match the oracle-staged $97D9[0] window, and the idle pose must gather fully from each enemy's ROM sheet
// (CtBattleEnemyIdleGather). Needs the ROM.
int ctEnemyStageSelfcheck(void) {
  const char* rp = getenv("CT_ROM"); if (!rp) rp = "Chrono_Trigger_USA_SNES.sfc";
  if (!CtBattleRom(0)) CtBattleLoadRom(rp);
  if (!CtBattleRom(0)) { printf("enemystagecheck: NO ROM (set CT_ROM) -> SKIP\n"); return 0; }
  // Expected = the oracle's staging (dossier sec. 3): {animId, ptrA, ptrB, E3, sheet, stride}.
  struct { int id; unsigned animId; long ptrA, ptrB, e3, sheet; int stride; const char* nm; } E[] = {
    { 0x92, 0x57, 0xE472C0L, 0xE4BF09L, 0xE30000L, 0xDF0000L, 0x28, "gato" },
    { 0x1E, 0x2A, 0xE45F50L, 0xE4BA24L, 0xDD4628L, 0xD6C77EL, 0x24, "naga" },
    { 0x5E, 0x30, 0xE462F0L, 0xE4BB0CL, 0xDD8610L, 0xD72AD8L, 0x20, "hetake" },
    { 0x48, 0x26, 0xE45CE0L, 0xE4B988L, 0xDD7E68L, 0xD70D18L, 0x28, "diablos" },
  };
  int all = 1; char line[256]; int p = snprintf(line, sizeof line, "enemystagecheck:");
  for (int i = 0; i < 4; i++) {
    CtEnemyPoseStage st;
    int ok = CtBattleEnemyPoseStage(E[i].id, &st) && st.animId == E[i].animId &&
             st.ptrA == E[i].ptrA && st.ptrB == E[i].ptrB && st.e3base == E[i].e3 &&
             st.sheetSrc == E[i].sheet && st.stride == E[i].stride;
    all &= ok; p += snprintf(line + p, sizeof line - p, " %s=%s", E[i].nm, ok ? "OK" : "BAD");
  }
  printf("%s -> %s\n", line, all ? "BYTE-EXACT" : "MISMATCH");
  // Idle rest index (cursor 0), derived from the staged (mode,facing) as the tick computes it, vs the
  // oracle-staged $97D9[0]: GATO(m1,f1)->0x03 (gato_t3), Naga(m4,f0)->0x17 (bat8), Diablos(m1,f0)->0x00 (bat9).
  struct { int id, mode, facing, rest, ncell, gcov, gnb; const char* nm; } I[] = {
    { 0x92, 1, 1, 0x03, 12, -1, -1, "gato"    },   // GATO = type-2 (12-cell) -- rest only (sheet is the GATO fixture check)
    { 0x1E, 4, 0, 0x17,  4, 16, 16, "naga"    },   // Naga  = type-0 (4-cell); idle gathers 16/16 from her ROM sheet
    { 0x48, 1, 0, 0x00,  4, 10, 10, "diablos" },   // Diablos = type-0; idle gathers 10/10 from his ROM sheet (O6)
  };
  int iall = 1; char il[256]; p = snprintf(il, sizeof il, "enemystagecheck-idle:");
  for (int i = 0; i < 3; i++) {
    int r = CtBattleEnemyIdleRest(I[i].id, I[i].mode, I[i].facing);
    int ok = (r == I[i].rest);
    if (I[i].gcov >= 0) {   // enemies with a ROM sheet gather pin (Naga/Diablos)
      int nb = 0, cov = CtBattleEnemyIdleGather(I[i].id, I[i].mode, I[i].facing, I[i].ncell, &nb);
      ok = ok && (cov == I[i].gcov) && (nb == I[i].gnb);
      p += snprintf(il + p, sizeof il - p, " %s=0x%02X(%d/%d)", I[i].nm, r < 0 ? 0xFF : r, cov, nb);
    } else {
      p += snprintf(il + p, sizeof il - p, " %s=0x%02X", I[i].nm, r < 0 ? 0xFF : r);
    }
    iall &= ok;
  }
  printf("%s -> %s\n", il, iall ? "BYTE-EXACT" : "MISMATCH");
  return (all && iall) ? 0 : 1;
}
// GATO's render foot. The E3 assembly positions are offsets from the combatant's live foot ($1D0C,X / $1D23,X), not a
// per-pose base: the oracle's OAM minus one E3 record's offsets collapses to a single point equal to $1D0C/$1D23, for
// the walk poses, the front idle rest and the song sway alike. 136/111 is `16*rec[0]+rec[2]` / `16*rec[1]+rec[3]` off
// the staged record at $29BF+slot*12 (the staged-foot expression battleEnemyPoseBlit uses), and battleEnemyAnchorDelta
// carries it to the live foot.
// Not derived: the ROM origin of the constant 26 between the staged Y (111) and the live Y (85); the anchor chain
// reproduces it algebraically.
#define CT_GATO_FOOT_X 136
#define CT_GATO_FOOT_Y 111
static void battleGatoRender(uint8_t* fb, const uint8_t* mem, const CtBattleHost* h) {
  if (!fb || !mem || !h) return;                       // (from the battle's first frame: the baked stance is retired)
  if (BATTLE_ZSKIP(3 + 3)) return;                     // Z-sorted walk: GATO is enemy slot 3 = cmb 6
  if (mem[0x5FAD + 3 * 0x80 + 0] != 0x92) return;      // the slot-3 enemy id (block+0) must be GATO
  if (mem[0xAF05] == 0xFF && !h->deadStanding[3] && !h->deadNoCmd[3]) return;  // GATO dead -> vanished, unless the fight-ending
                                                       //   kill: he stands undissolved through victory (X5)
  // GATO = enemy slot 3 (mem[0xAF05]) -> combatant idx 6 (battle.c). As the hurt-flash target his pose cells use the
  // pal4 white swap (P3) instead of pal1, in both branches below (both blit with `palw`).
  uint16_t fpal[16];                                             // the live CGRAM page (the run-off's fade)
  const uint16_t* palw = battleEnemyFlashing(h, 6) ? battleFlashPalFor(h, 6) : battleFleeObjPal(h, 6, ctBattleAnimPal[1], fpal);
  // Computed formation anchor (ADDENDUM 8): shift the whole GATO cluster by (live anchor - baked anchor); GATO = enemy
  // slot 3, baked min-corner ctBattleStanceActor[2] (104,63).
  int gdx, gdy; battleEnemyAnchorDelta(mem, 3, CT_EXT_GATO_X, CT_EXT_GATO_Y,
                                       ctBattleStanceActor[2].anchorX, ctBattleStanceActor[2].anchorY, &gdx, &gdy);
  int glx, gly; battleEnemyLiveDelta(mem, h, 3, &glx, &gly);   // walk displacement (0 at his home rest spot)
  gdx += glx + battleHopX(h, 6); gdy += gly + battleHopY(h, 6);                   //   (battle_enemy_move_target.md sec. A: GATO approaches/returns)
  // battle_anim_polish2.md item 1: GATO's hurt/recoil pose is E3 assembly 0x0C (arms up, its anchor raised ~12 px, its
  // own 0x100-0x126 tiles). While GATO is the struck victim (the ~15-frame window armed at the incoming PC strike,
  // hurtPoseTgt == 6) 0x0C is held at his stationary live foot: the pose's raised anchor supplies the recoil, so there
  // is no foot knockback. It is facing-invariant, fires at rest and mid-walk, and is checked first (GATO is never the
  // victim of his own action).
  // ---- Live pose (disasm/notes/battle_enemy_anim_script.md 7.6) ----
  // GATO's own action script arms the pose engine (C1/423A + C1/424C) as the Hetake's does, and it publishes GATO's
  // assembly indices (the song's 0D/0E/0F/0E cycle with the ROM's dwells, the physical's 15 -> 16 -> 17, the idle rest
  // window's 04). The ladders below (the song's sway, the flurry, the front swing's windows, the directional strike)
  // reconstruct what the engine produces; they remain only as the fallback before the script's first playAnim (where
  // the ROM holds the previous publish) and for a host with no live script.
  int livePose = (h->ascOn && h->ascPmPose[6] >= 0 && !h->deadStanding[3]) ? h->ascPmPose[6] : -1;
  if (livePose >= 0) {
    ctAnimengGatoTrace(h, "asc", h->mvFacing[3], livePose, CT_GATO_FOOT_X + gdx, CT_GATO_FOOT_Y + gdy);
    ctAnimengGatoBlit(fb, livePose, CT_GATO_FOOT_X + gdx, CT_GATO_FOOT_Y + gdy, palw);
    return;
  }
  if (h->hurtPoseTgt == 6 && h->hurtPoseLeft > 0 && !h->deadStanding[3]) {
    ctAnimengGatoTrace(h, "hurt", 1, CT_ANIMENG_GATO_HURT, CT_GATO_FOOT_X + gdx, CT_GATO_FOOT_Y + gdy);
    ctAnimengGatoBlit(fb, CT_ANIMENG_GATO_HURT, CT_GATO_FOOT_X + gdx, CT_GATO_FOOT_Y + gdy, palw);
    return;
  }
  // battle_animeng_corpus.md capture 2: while GATO sings he holds his front idle assembly with a gentle claw sway on
  // 068/06A, not the idle branch's claw swap nor the fxEnemyRearup branch's claw swipe (fxEnemyRearup is set for any
  // enemy action's first 49 frames), so the song is intercepted here. The note sprites are the script's effect objects
  // (battleFxObjRender). Not ported: the mouth's 2-state tile stream (the C1/CC streamer; one rep frame is baked).
  if (battleGatoSinging(mem, h) && !h->deadStanding[3] && !h->ascOwnsFlash) {   // (a host with no live script: see the rear-up's gate below)
    // Anim engine, stage 2: the sway cycles 0x0D -> 0x0E -> 0x0F -> 0x0E at dwell 15 in the lit window (rel 42..236);
    // else the arms-out idle rest (0x04).
    int footX = CT_GATO_FOOT_X + gdx, footY = CT_GATO_FOOT_Y + gdy;
    int rel = h->frames - h->actStart;
    int idx = CT_ANIMENG_GATO_SONG_ARMSOUT;           // arms-out idle-rest (corpus 2.1 f360-417 / f619+)
    if (rel >= CT_ANIMENG_GATO_SONG_LIT0 && rel <= CT_ANIMENG_GATO_SONG_LIT1) {
      int ph = ((rel - CT_ANIMENG_GATO_SONG_LIT0) / CT_ANIMENG_GATO_SONG_SWAY_DWELL) % 4;
      idx = ctAnimengGatoSongSway[ph];                // 0x0D / 0x0E / 0x0F / 0x0E
    }
    ctAnimengGatoTrace(h, "song", 1, idx, footX, footY);
    ctAnimengGatoBlit(fb, idx, footX, footY, palw);
    return;
  }
  // battle_anim_polish2.md item 2: the attack-B flurry ($9877 = 0x34) spans GATO's whole action (like the song), not
  // only fxEnemyRearup's 49-frame window. Facing-dispatched: front (fac 1) 0x16 <-> 0x17, right (fac 3) 0x1E <-> 0x1F.
  // Cadence: windup (the facing's idle rest) rel 0..25, then 6 cycles of fist (8f) / retract (8f) over rel +26..+121,
  // then idle rest to the span's end (dossier 2.1). Up/left (fac 0/2) fall through to the fxEnemyRearup directional
  // rear -> strike. Attack-A ($9877 = 0x31) is unaffected.
  if (h->actActive && h->actAttacker >= 3 && mem[0x9877] == 0x34 && !h->deadStanding[3] && !h->ascOwnsFlash) {
    int fac = h->mvFacing[3];                          // GATO faces his target (front=Crono, right=Marle)
    if (fac == 1 || fac == 3) {
      const CtAnimengGatoFlurry* fl = &ctAnimengGatoFlurryPair[fac & 3];
      int rel = h->frames - h->actStart;
      int fFootX = CT_GATO_FOOT_X + gdx, fFootY = CT_GATO_FOOT_Y + gdy;
      int lit = CT_ANIMENG_GATO_FLURRY_DWELL * 2 * CT_ANIMENG_GATO_FLURRY_CYCLES;   // total flurry span (96f)
      int idx, fistHalf = 0;                                                         // fist pose (fist half of each 16f cycle) vs retract
      if (rel < CT_ANIMENG_GATO_FLURRY_WINDUP || rel >= CT_ANIMENG_GATO_FLURRY_WINDUP + lit) {
        idx = fl->windup;                                                            // idle-rest windup / post-flurry hold
      } else {
        int p = (rel - CT_ANIMENG_GATO_FLURRY_WINDUP) % (CT_ANIMENG_GATO_FLURRY_DWELL * 2);
        fistHalf = (p < CT_ANIMENG_GATO_FLURRY_DWELL);                               // fist pose for the fist half, retract for the rest
        idx = fistHalf ? fl->fist : fl->retract;
      }
      ctAnimengGatoTrace(h, "atk-flurry", fac, idx, fFootX, fFootY);
      // battle_polish3.md item 1: GATO never flashes pal4 during his own flurry (sec. 1.1), so he is drawn in palw. The
      // white pulse belongs to the struck PC, re-armed once per fist beat (battle.c battleAdvanceAction).
      ctAnimengGatoBlit(fb, idx, fFootX, fFootY, palw);
      return;
    }
  }
  // The walking GATO's leg poses come from the E3 leg-cycle assemblies (idx06-0B, the per-facing window in the idle
  // branch below).
  // The three ladders (the song's, the flurry's above, the rear-up here) are for a host with no live script. While
  // the action's own script drives (h->ascOwnsFlash = the parsed script, battle.c) the picture is the published
  // pose only: before the script's first playAnim the ROM holds the previous publish. Measured on the rule's
  // cartridge, GATO's fight left alone (gato_wait, A on f0-7): his first attack shows the idle cell through picture
  // f460 and the script's first pose on f461 -- the rear-up ladder stood there from f438, the action's whole
  // pre-roll (1741 px a picture); his song the idle cell through f1048 where the song's ladder had its arms-out
  // cell from f1009 (1156 px).
  if (h->fxEnemyRearup && !h->ascOwnsFlash) {          // enemy action rear-up/strike animation phase
    // Anim engine, stage 2 (battle_anim_engine.md sec. B.2): GATO's directional attack (all four facings) and the
    // attack-A claw swipe from the E3 engine. The CD action script's selector ($9877 / the walk-arrival facing
    // $96DE = mvFacing[3]) picks the assembly; its E3 record supplies the pose (12 dx,dy + the 48 cell-word tile
    // gather). Corpus capture 1: four distinct rear-up/strike sets (hf = vf = 0).
    int rel = h->frames - h->actStart;                 // rel = frames since the rear-up dispatched (oracle f505)
    int fac = h->deadStanding[3] ? 1 : h->mvFacing[3]; // deadStanding commits front (every observed kill = facing 1)
    if (fac != 1) {                                    // directional (up/left/right): rear-up -> strike
      // The facing selects the E3 attack block (corpus 1.5): up holds its rear-up (no PC above GATO); left/right lunge
      // to their strike assembly (0x1A/0x1E; the claw cell 0x86 lunges -34/+34 px, corpus 1.2).
      const CtAnimengGatoAtk* a = &ctAnimengGatoAtk[fac & 3];
      int idx = (rel >= a->strikeAt) ? a->strike : a->rear;   // strike beat ~rel27 lands inside the strike pose
      ctAnimengGatoTrace(h, (rel >= a->strikeAt) ? "atk-dir-strike" : "atk-dir-rear", fac, idx,
                         CT_GATO_FOOT_X + gdx, CT_GATO_FOOT_Y + gdy);
      ctAnimengGatoBlit(fb, idx, CT_GATO_FOOT_X + gdx, CT_GATO_FOOT_Y + gdy, palw);
      return;
    }
    // Front (facing 1): the fixed rear-up OAM with the claw swipe in the tile content (corpus 1.2). (The attack-B
    // flurry is handled above.)
    int footX = CT_GATO_FOOT_X + gdx, footY = CT_GATO_FOOT_Y + gdy;
    // attack-A ($9877=0x31): the single windup (0x15) -> strike (0x16) -> follow (0x17) claw swipe by rel window
    // (GS1/GS2/GS3 = E3 0x15/0x16/0x17). Default = windup 0x15 (rel outside every window).
    int idx = ctAnimengGatoFrontSwing[0].idx;
    for (int k = 0; k < 3; k++)
      if (rel >= ctAnimengGatoFrontSwing[k].a && rel < ctAnimengGatoFrontSwing[k].b) { idx = ctAnimengGatoFrontSwing[k].idx; break; }
    ctAnimengGatoTrace(h, "atk-front", 1, idx, footX, footY);
    ctAnimengGatoBlit(fb, idx, footX, footY, palw);
    return;
  }
  // Anim engine (battle_anim_engine.md sec. B.1): GATO's idle claw swap, his four facings and his walk legs from the E3
  // assemblies and the $7F8000 sheet gather, at the live foot. mvFacing[3] selects the pose window (0 up, 1 down/idle,
  // 2 left, 3 right). deadStanding freezes the clock on the killing-blow pose (battle_gato_idle_victory.md D.2) and
  // holds front (every observed kill is facing 1).
  int fac = h->deadStanding[3] ? 1 : h->mvFacing[3];
  // The pose on screen is the published one, $9907 + 6 (C1/1C66), as for every other enemy (battleEnemyGenRender): the
  // idle walk's cursor (battle.c battleIdleWalk, C1/3407-3489), the pose engine's last publish after an action, or the
  // pose latched at death. ctAnimengPoseIdx's closed-form clock is the fallback when nothing has published.
  int idx = !h->mvInited ? mem[0x9907 + 6]
          : (h->deadStanding[3] && h->idleDeathPose[3] != 0xFF) ? h->idleDeathPose[3] : BT_IDLEPUB(h, 3);
  if (idx == 0xFF || idx < 0) idx = ctAnimengPoseIdx(fac, h->deadStanding[3] ? (int)h->deadStandFrame[3] : CtBattleRenderClock(h));
  ctAnimengGatoTrace(h, "idle", fac, idx, CT_GATO_FOOT_X + gdx, CT_GATO_FOOT_Y + gdy);
  ctAnimengGatoBlit(fb, idx, CT_GATO_FOOT_X + gdx, CT_GATO_FOOT_Y + gdy, palw);
}

// ENEMY_BLOCK slot->WRAM offset (battle.c's own macro, mirrored here for the render side -- ROM CC/4700
// staging, FD/B438: $5FAD + slot*0x80; battle_scenario2.md T4.1).
#define CT_ENEMY_BLOCK(slot) (0x5FADu + (unsigned)(slot) * 0x80u)

// The Hetake is drawn by the generic enemy renderer (battleEnemyGenRender / battleDissolveRender's generic branch): its
// idle walk publishes poses 00 / 01 / 02 / 07 into $9907 (C1:1C69) like every other enemy's, and the generic chain
// (E4:F600 -> the E3 record -> the LZ sheet, the published pose, the live foot + $A4A4/$A4AF) is what the cartridge
// draws for any id (tools/enemy_cells_cmp.py).

// General enemy idle render (battle_facing_engine.md sec. 5): the ROM-driven render for every staged enemy id without
// a dedicated renderer (GATO 0x92 in slot 3 = battleGatoRender). Per staged slot: the pose (the idle window's cursor-0
// rest, ptrA[classbase(CC/FB91[$5E0D mode]) + facing*stride], the oracle-staged $97D9[slot*8] law) -> the E3 record
// (type = staged rec +7 & 7: 0 = 4-cell, 2 = 12-cell, staging CEA70-75) -> tiles gathered from the enemy's CT-LZ ROM
// sheet (battle_sheet_decomp.md) -> blit at the live foot with the ROM palette E4:0000 + rec[+2]*24 (colours 1-12).
// Open in the dossier: the window's cycling (ptrB dwells). Draw order inside a slot: high cell first (SNES low oidx on
// top). Below: blit one enemy E3 pose at the live foot from the per-slot decompressed ROM sheet.
// (A cell word names a sheet tile in 11 bits, C1/1D4A: a sheet may hold 0x800 tiles = 0x10000 bytes. The Lavos Core's
// is 0x5CE0 bytes; with room for 0x200 tiles only, its face cell -- tiles 2DF-2E6 -- was drawn blank.)
static struct { int id; int nbytes; uint8_t px[0x10000]; } ctEnemyShCache[8];   // per-slot ROM sheet
// The tile raster is per type: C1/1CBE `JSR C1/0089` = type * $0E indexes a 14-byte block at CC:F3B6 (six row offsets,
// then +$0C = the words per row ($80) and +$0D = the rows ($85)); C1/1CE7 copies the record's words row by row into the
// combatant's tile buffer. Type 0 = `.. 08 02` (two rows of 8), type 1 = `.. 10 02` (two rows of 16); a cell c covers
// tiles (2c, 2c+1) on both rows, words {2c, 2c+1, W+2c, W+2c+1} with W = words/row. The cells come from
// CtBattleEnemyCells, the ROM's own gather / upload / OAM-template law, which also draws types 2 and 3.
// The tile `src` of the enemy in `slot`: through the combatant's own sheet pointer when it names the ROM (battle.c
// CtBattleCmbRawSheetTile), else from the id's decompressed sheet. NULL: blank, or past the sheet.
static const uint8_t* g_bEnemyMem;                               // the page the enemies are being drawn from
static const uint8_t* battleEnemySheetTile(int slot, int id, int src) {
  if (src <= 0) return NULL;
  if (CtBattleCmbSheetRaw(g_bEnemyMem, 3 + slot)) return CtBattleCmbRawSheetTile(g_bEnemyMem, 3 + slot, src);
  if (ctEnemyShCache[slot].id != id || ctEnemyShCache[slot].nbytes <= 0) {   // (re)decompress once per id
    ctEnemyShCache[slot].id = id;
    ctEnemyShCache[slot].nbytes = CtBattleDecompressEnemySheet(id, ctEnemyShCache[slot].px,
                                                              (int)sizeof ctEnemyShCache[slot].px);
  }
  if (src >= ctEnemyShCache[slot].nbytes / 32) return NULL;
  return ctEnemyShCache[slot].px + src * 32;
}
// AN ENEMY'S TILES ARE WHAT VRAM HOLDS. The gather C1/1C4A builds a pose's tiles into the $7E OBJ mirror; only the NMI
// puts them into VRAM -- CF/E3F8 one group a call on `$A4` (two runs, CC:F957 / F967 / F977) and CF/E481 the combatant
// `$9679` an anim script published (`$A012` 1) -- and the sprites show VRAM's tiles by their OAM names. The fight's boot
// uploads none of the enemies' (CD/09F1's NMI ships no OBJ; the entrance ladder C1/3686 keeps `$A4` at 0, group 0 alone),
// so until a group is first shipped its enemies show what the field and the fights before it left in those words.
// MEASURED on the rule's cartridge, playthrough leg 107 (the Keepers' Dome's mutants, the fight booted on f9823): the boot
// gathers six poses on f9825 (C1:1C66, cmb 0-2, 3, 7, 9 -- `$9912` counts them to 06, and no walk's C1/2DA2 resets it),
// the ladder uploads group 0 on every other frame from f9840, the walks start on f9904; over f9818-f9845 the VRAM of the
// enemies' cells (bytes $0800-$1BFF) does not change, and cmb 7's tiles 6 and 29 (the eye) are not the gather's on f9854:
// the mutant's eye is shut on the cartridge to f9904 where the port drew the pose's (25 px, f9832-f9904). This image is
// those words (VRAM $0000-$0FFF) for the fight: the field's at the entry (C0/0918's save), each upload writing the tiles
// the shipped combatants' published poses ($9907,X) gather to, and the field's again at the return. Types 0-2 only (a
// type-3 combatant never gathers: its tiles are the staging's). CT_BATTLE_OBJVRAM=0 draws from the sheets instead.
// ...and up to word $17FF: the effect's six OBJ sheets, CD/3ED2 shipping each from `$7E:2D00` ($400 bytes) to CD:1308's
// word ($0C00-$1600; battle_effects.c battleFxObjSheetPack, CD/1344). They stay in VRAM after the fight too: the field's BG1 / BG2
// characters 0-255 are $1000-$1FFF (FD/C0D7 `$210B` = 11), so a tilemap word naming one shows the fight's last sheets.
// MEASURED on the rule's cartridge, playthrough leg 93 (loc 0B0, the fight f50533-f51736): VRAM $1000 takes CD/3ED2's
// sheet 2 on each action's staging (a write probe on the DMA: CD:3EB3, `$7E:2D00` -> $0C00 / $0E00 / ... / $1600, 269 sets
// over f0-f54725) and holds the last one after the return; BG2's stale left column (word 0000, f54706 / f54722) shows its
// character 0 at x = 0 (52 px each), where the port kept the field's pre-fight words.
static uint16_t g_bObjVram[0x1800];
static uint8_t g_bObjVramDirty[0x1800];   // 1 = a word the fight's uploads wrote (the return gives those back)
static int g_bObjVramOn;
int g_fieldVramReal = 1;          // 0: a WRAM seed with no VRAM (CT_SEED_VRAM) -- the image is not the cartridge's
// A corpse's dissolve dithers its own mirror away (CD/010A on CE:F166[cmb]) and ships it level by level: after the 32nd
// its VRAM words (CE:F17C[cmb], CE:F156[type] bytes) and its mirror are blank, and an upload ships the blank mirror until
// a gather builds the combatant again (g_bObjBlankGen = the gather count at the dissolve's end; ~0 = not blank).
static uint32_t g_bObjBlankGen[11] = { ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u };
static void battleObjUpload(const uint8_t* mem, int group, int cmb) {
  if (!g_bObjVramOn || !mem) return;
  { static int tr = -1; if (tr < 0) { const char* e = getenv("CT_BATTLE_OBJVRAMTRACE"); tr = (e && *e) ? 1 : 0; }
    if (tr) { fprintf(stderr, group == -3 ? "objvram %s %04X pub" : "objvram %s %d pub", group == -3 ? "sheet" : group == -2 ? "dissolve" : group >= 0 ? "group" : "cmb", group >= 0 ? group : cmb);
              for (int c = 3; c < 11; c++) fprintf(stderr, " %02X", mem[0x9907 + c]);
              fprintf(stderr, " staged"); for (int s = 0; s < 8; s++) fprintf(stderr, "%d", mem[0x29BF + s * 12 + 6] == 0);
              fprintf(stderr, " type"); for (int c = 3; c < 11; c++) fprintf(stderr, "%d", mem[0x967C + c] & 7);
              fprintf(stderr, "\n"); } }
  if (group == -3) {                                              // an effect sheet: CD/3ED2, $7E:2D00 -> word `cmb`
    for (int k = 0; k < 0x200; k++) {
      int a = cmb + k;
      if (a < 0 || a >= 0x1800) continue;
      g_bObjVram[a] = (uint16_t)(mem[0x2D00 + 2 * k] | (mem[0x2D01 + 2 * k] << 8)); g_bObjVramDirty[a] = 1;
    }
    return;
  }
  if (group == -2) {                                              // a dissolve's end
    // CD/3ED2 ships the whole region (CE:F17C[cmb], CE:F156[type] bytes) from the mirror, but CD/010A dithered only the
    // corpse's own tiles in it: the neighbours' tiles in the same run go out as their gathers left them. MEASURED on the
    // rule's cartridge, playthrough leg 102 (the Reptites' fight): cmb 3's region (words $0400-$05FF) holds cmb 4's tiles
    // from $0480; cmb 3 dissolves on f12061-f12125 and cmb 4, alive, is on every picture after it (553 px, f12300).
    int vw = 0, by = 0;
    if (cmb < 3 || cmb >= 11 || !CtBattleDissolveRegion(cmb, mem[0x967C + cmb] & 7, &vw, &by)) return;
    // ...and the corpse's own tiles are a fixed layout of its type, not its pose's gather: CD/010A (twice a level, 32
    // levels) ANDs one pixel row's bit of every tile of two runs, CE:F192 + type * 8 (+0 / +4: the mirror offset from
    // CE:F166[cmb] and the count of $20-byte tiles; type 2 in cmb 6 takes type 5's, CD/0113-011C), with `$CCFF` stepping
    // by an odd CE:EFEA[$CD01 & 7] -- the 64 calls clear every bit, so after the last level those tiles are zero in the
    // mirror, and CD/3ED2 ships them to CE:F17C[cmb] + offset / 2. MEASURED on the rule's cartridge, playthrough leg 137
    // (the second Lavos Spawn, cmb 3): the dissolve's last level is shipped on f34545 and the corpse's cells stand two
    // more pictures over blank tiles; the port blanked only the tiles of the pose `$9907` names and drew the whole body
    // for a picture (3914 px, f34547).
    { long rl = 0; const uint8_t* rr = CtBattleRom(&rl);
      int t = mem[0x967C + cmb];
      if (t == 2 && cmb == 6) t = 5;                              // CD/0113 CMP #02 / CPX #0006 / LDA #05
      for (int run = 0; rr && run < 2; run++) {
        long e = 0x0EF192L + (long)((t * 8) & 0xFF) + run * 4;
        int off = CtRomByte(rr, 0x400000L, e) | (CtRomByte(rr, 0x400000L, e + 1) << 8);
        int cnt = CtRomByte(rr, 0x400000L, e + 2) | (CtRomByte(rr, 0x400000L, e + 3) << 8);
        for (int k = 0; k < cnt; k++) {
          int w0 = vw + (off + k * 0x20) / 2;
          if (w0 < vw || w0 + 16 > vw + by / 2 || w0 + 16 > 0x1000) continue;
          for (int q = 0; q < 16; q++) { g_bObjVram[w0 + q] = 0; g_bObjVramDirty[w0 + q] = 1; }
        }
      } }
    g_bObjBlankGen[cmb] = CtBattleGatherGen(cmb);
    return;
  }
  int lo[2] = { 0, 0 }, hi[2] = { 0, 0 }, nr = 0;
  for (int k = group; group >= 0 && k < 8; k += 4) {              // the group's two runs (CF/E414 / CF/E445)
    int vw = 0, by = 0;
    if (CtBattleObjUploadRun(k, &vw, &by) && by > 0) { lo[nr] = vw * 2; hi[nr] = vw * 2 + by; nr++; }
  }
  // CF/E3F8 ships its runs WHOLE from the mirror, and the fight's boot zeroed the mirror (CF/FB92-FB9C `STZ $2D00,X` over
  // $7E:2D01-$ACEC): a word no gather wrote since goes out as 0 -- the slots of combatants this fight has not got
  // included. Groups 1-3 are the enemies' runs alone ($0400-$0BFF, combatants 3-10 at CE:F17C); group 0 is the PC seats',
  // whose gathers this image does not keep, so its words stay as they were; and a staged type-3 combatant's tiles are the
  // staging's, not modelled here either -- with one in the fight the runs are left as they were. MEASURED on the rule's
  // cartridge, playthrough leg 125 (the Blackbird, a fight of two enemies from f90640): CF:FB9A zeroes the mirror of tiles
  // 88-9F on f90647, group 2's run B ($72AD -> words $0780-$09FF) ships those zeros every 8 frames (CF:E479, from f90734);
  // after the fight the wing's robot (OAM 28-31, tiles 88-8E) is blank on the cartridge's pictures until the field drain
  // uploads its next frame (C0/CC78 -> C0/B1B2, f92253), where the port drew its pre-fight tiles (286-290 px, f92237-f92252).
  if (group >= 1) {
    int t3 = 0;
    for (int c = 3; c < 11; c++) if (mem[0x29BF + (c - 3) * 12 + 6] == 0 && (mem[0x967C + c] & 7) == 3) t3 = 1;
    for (int r = 0; r < nr && !t3; r++)
      for (int b = lo[r]; b < hi[r] && b + 1 < (int)sizeof g_bObjVram; b += 2) { g_bObjVram[b >> 1] = 0; g_bObjVramDirty[b >> 1] = 1; }
  }
  const uint8_t* keep = g_bEnemyMem; g_bEnemyMem = mem;
  for (int c = 3; c < 11; c++) {
    if (cmb >= 0 && c != cmb) continue;
    int slot = c - 3;
    if (mem[0x29BF + slot * 12 + 6] != 0) continue;               // no enemy staged in the slot
    int type = mem[0x967C + c] & 7, pose = mem[0x9907 + c];
    if (type >= 3 || pose == 0xFF) continue;                      // nothing gathered (C1/1C50-1C54)
    if (g_bObjBlankGen[c] != ~0u) {                               // a dissolved corpse: its mirror stays blank...
      if (g_bObjBlankGen[c] == CtBattleGatherGen(c)) continue;
      g_bObjBlankGen[c] = ~0u;                                    //   ...until it is gathered again
    }
    int id = mem[0x5FAD + slot * 0x80];
    int16_t vt[128]; uint16_t wd[128];
    int n = CtBattleEnemyGatherTiles(c, id, pose, type, vt, wd, 128);
    for (int i = 0; i < n; i++) {
      int b = vt[i] * 32;
      if (b < 0 || b + 32 > (int)sizeof g_bObjVram) continue;
      if (group >= 0 && !((b >= lo[0] && b < hi[0]) || (nr > 1 && b >= lo[1] && b < hi[1]))) continue;
      uint8_t t[32]; memset(t, 0, sizeof t);
      int src = wd[i] & 0x07FF;
      const uint8_t* p = src ? battleEnemySheetTile(slot, id, src) : NULL;
      if (p) { if (wd[i] & 0x4000) for (int k = 0; k < 32; k++) t[k] = ctAnimengRev8(p[k]); else memcpy(t, p, 32); }
      for (int k = 0; k < 16; k++) { g_bObjVram[vt[i] * 16 + k] = (uint16_t)(t[2 * k] | (t[2 * k + 1] << 8)); g_bObjVramDirty[vt[i] * 16 + k] = 1; }
    }
  }
  g_bEnemyMem = keep;
}
void battleObjVramEnter(void) {                            // C0/0918's save: the field's VRAM under the fight
  static int off = -1; if (off < 0) { const char* e = getenv("CT_BATTLE_OBJVRAM"); off = (e && *e == '0') ? 1 : 0; }
  g_ctBattleObjUploadHook = battleObjUpload;
  memcpy(g_bObjVram, g_fieldVram, sizeof g_bObjVram); memset(g_bObjVramDirty, 0, sizeof g_bObjVramDirty);
  for (int c = 0; c < 11; c++) g_bObjBlankGen[c] = ~0u;
  g_bObjVramOn = !off && g_fieldVramReal && fieldOamRenderOn();
}
void battleObjVramLeave(void) {                            // the return: those words are the field's again
  if (!g_bObjVramOn) return;
  for (int k = 0; k < 0x1800; k++) if (g_bObjVramDirty[k]) { g_fieldVram[k] = g_bObjVram[k]; fieldLowKnown(k, 1, 1); }
  g_bObjVramOn = 0;
}
static int battleEnemyPoseBlitT(uint8_t* fb, int slot, int id, int poseIdx, int type,
                                int footX, int footY, const uint16_t* palw) {
  CtEnemyCell cells[24];
  int ncell = CtBattleEnemyCells(3 + slot, id, poseIdx, type, cells, 24);
  if (ncell <= 0) return 0;
  // CT_BATTLE_CELLTRACE: the cells an enemy is drawn with, whenever they change -- `(x,y)=name` per cell, the OAM
  // the cartridge's shadow $0700 holds for the same combatant (tools/ct.py oam on a --peek .oam).
  if (getenv("CT_BATTLE_CELLTRACE")) {
    static char last[8][600]; char cur[600]; int p = 0;
    p += snprintf(cur, sizeof cur, "id=%02X type=%d pose=%02X foot=(%d,%d)", id, type, poseIdx, footX, footY);
    for (int c = 0; c < ncell && p < 520; c++)
      p += snprintf(cur + p, sizeof cur - (size_t)p, " (%02X,%02X)=%02X", (footX + cells[c].dx) & 0xFF,
                    (footY + cells[c].dy) & 0xFF, cells[c].name);
    if (slot >= 0 && slot < 8 && strcmp(cur, last[slot])) {
      snprintf(last[slot], sizeof last[slot], "%s", cur);
      fprintf(stderr, "enemycells slot%d %s\n", slot, cur);
      if (getenv("CT_BATTLE_CELLWORDS"))                          // ...and each cell's four tile words (TL TR BL BR)
        for (int c = 0; c < ncell; c++)
          fprintf(stderr, "  cell%d name=%02X words %04X %04X %04X %04X\n", c, cells[c].name,
                  cells[c].w[0], cells[c].w[1], cells[c].w[2], cells[c].w[3]);
    }
  }
  if (!CtBattleCmbSheetRaw(g_bEnemyMem, 3 + slot)) {
    battleEnemySheetTile(slot, id, 1);                           // (the id's sheet: decompressed once)
    if (ctEnemyShCache[slot].nbytes <= 0) return 0;
  }
  for (int c = ncell - 1; c >= 0; c--) {                         // high cell first (SNES low oidx on top)
    static uint8_t cellw[0x22][32];
    static const int vtb[4] = { 0x00, 0x01, 0x10, 0x11 };        // TL TR / BL BR
    memset(cellw, 0, sizeof cellw);
    if (g_bObjVramOn && type < 3) {                              // the tiles VRAM holds under the cell's OAM names
      for (int i = 0; i < 4; i++) {
        int nm = cells[c].name + vtb[i];
        if (nm < 0 || nm >= 0x100) continue;
        for (int k = 0; k < 16; k++) { uint16_t v = g_bObjVram[nm * 16 + k]; cellw[vtb[i]][2 * k] = (uint8_t)v; cellw[vtb[i]][2 * k + 1] = (uint8_t)(v >> 8); }
      }
      battleBlitCell(fb, cellw, 0x22, 0, footX + cells[c].dx, footY + cells[c].dy, palw, 0, 0);
      continue;
    }
    for (int i = 0; i < 4; i++) {
      uint16_t w = cells[c].w[i]; int src = w & 0x07FF;
      // (a type-3 combatant's tiles are the staging's, which this image does not keep -- but a word the fight wrote is
      //  known: its dissolve's blank region, CD/010A's layout, shipped by CD/3ED2. The cells over it show what VRAM holds.)
      { const int nm = cells[c].name + vtb[i];
        if (g_bObjVramOn && nm >= 0 && nm < 0x100 && g_bObjVramDirty[nm * 16]) {
          for (int k = 0; k < 16; k++) { uint16_t v = g_bObjVram[nm * 16 + k]; cellw[vtb[i]][2 * k] = (uint8_t)v; cellw[vtb[i]][2 * k + 1] = (uint8_t)(v >> 8); }
          continue; } }
      const uint8_t* t = battleEnemySheetTile(slot, id, src);   // word 0 = blank
      if (!t) continue;
      if (w & 0x4000) for (int k = 0; k < 32; k++) cellw[vtb[i]][k] = ctAnimengRev8(t[k]);   // H-flip (C0/FD00)
      else            memcpy(cellw[vtb[i]], t, 32);
    }
    battleBlitCell(fb, cellw, 0x22, 0, footX + cells[c].dx, footY + cells[c].dy, palw, 0, 0);
  }
  return 1;
}
// The afterimage's copies are the LAST OAM of their combatant's entry: the compose runs CF/EDB8 (the objects in front),
// CF/EAC5 (the cells), CF/EDF7 (the objects behind), CF/EA8A (the shadow) and then CF/E909 -> CF/E92C (the copies). The
// combatant pass paints them first, in a pass of their own (g_bTrailMode 1: the copies alone; 2: everything but them;
// 0: both, for a caller outside that pass). MEASURED on the rule's cartridge, playthrough leg 159 (the Core's fight,
// f82350): a front enemy's body at OAM 4-7 (its FE entry), three other entries at 8-19 (the last, attribute 38, white)
// and its copies at 20-35 -- its own entry's, behind the white; the port painted the copies over it (24 px).
static int g_bTrailMode;
// The afterimage of an enemy (CF/E92C, battle.c battleTrailCompose), as the PCs' (battleStanceRender): on the frames its
// countdown lands the compose puts the combatant's current cells down four more times at the recorded points (the foot +
// `$A4A4` / `$A4AF` as CF/ED18 kept them), in OAM after the body -- behind it -- newest first, so painted oldest first.
// The arm `A4 rr dd` (C1/691B) serves any combatant. MEASURED on the rule's cartridge, playthrough leg 91 (loc 0A9's
// fight), the enemy's action `$9877` 7B: on f69901 OAM 24-55 are four more copies of cmb 3's cells 40-4E at (128,13),
// (122,25), (116,38), (110,53) behind the body's 16-23 at (130,10), every other frame (`$AB7D` 2) -- a column of the
// jumper's images the port did not draw (up to 1457 px a picture, f69882-f69960).
static void battleEnemyTrail(uint8_t* fb, const CtBattleHost* h, int slot, int id, int pose, int etype, const uint16_t* pal) {
  const int c = 3 + slot;
  if (!h || !h->trailShown[c] || g_bTrailMode == 2) return;
  for (int k = 3; k >= 0; k--) battleEnemyPoseBlitT(fb, slot, id, pose, etype, h->trailXShown[c][k], h->trailYShown[c][k], pal);
}
static void battleEnemyGenRender(uint8_t* fb, const uint8_t* mem, const CtBattleHost* h) {
  if (!fb || !mem || !h) return;
  g_bEnemyMem = mem;
  for (int slot = 0; slot < 8; slot++) {
    if (BATTLE_ZSKIP(3 + slot)) continue;                        // Z-sorted walk (slot -> cmb 3+slot)
    const uint8_t* rec = mem + 0x29BF + slot * 12;
    if (rec[6] != 0) continue;                                   // slot not staged
    int id = mem[0x5FAD + slot * 0x80 + 0];                      // enemy block+0 = id (stageAll)
    // The cell layout is the published type, not the record byte. The staging reads it once (`CC/EA70 LDA $29C6,X /
    // AND #07 / STA $967C,Y`, Y = the combatant), and the end-of-battle survivor pass rewrites the record byte
    // (`C1/B3E3 LDA $29C6,Y / AND #40 / ORA #40 / STA $29C6,Y`), so `$29C6,X & 7` reads 0 from then on.
    const int etype = mem[0x967C + 3 + slot] & 7;
    // A dedicated renderer owns only the slots it covers: battleGatoRender draws GATO in enemy slot 3 only. The
    // formation's slot is data (the op-0x83 loader stores (op2 & 0x7F) + 1 into $0D00,X, C0/47A3-47C6, and the staging
    // turns it into `slot = op2 - 3`, C0/0557-056E), so every other id or slot falls through to this id-driven ROM chain
    // (E4:F600 + id*0x10 -> the E3 record -> the CT-LZ sheet -> E4:0000 + rec[+2]*24).
    if (getenv("CT_BATTLE_PALTRACE") && h->mvInited && h->frames % 30 == 0)
      fprintf(stderr, "enemypal f%d slot%d id=%02X AF02=%02X dissolve=%d shown=%02X def=%02X live=%02X flashing=%d row4=%04X\n",
              h->frames, slot, id, mem[0xAF02 + slot], h->dissolveActive[slot], h->objPalShown[3 + slot], BT_OBJPALDEF(h, 3 + slot),
              BT_OBJPAL(h, 3 + slot), battleEnemyFlashing(h, 3 + slot),
              h->fxCgram[(128 + 64 + 1) * 2] | (h->fxCgram[(128 + 64 + 1) * 2 + 1] << 8));
    if (id == 0x92 && slot == 3) continue;                       // battleGatoRender owns slot 3 only
    // A corpse is the dissolve's (battleDissolveRender, from the kill to CF/FE7B's `STZ $96F5,X`). Anything else that is
    // PRESENT is drawn, on the alive list or off it: the compose's gate is the presence byte alone (FE845 `LDA $96E9,Y /
    // BEQ`, the sorted walk's), and `$AF02` is the target lists'. MEASURED on the rule's cartridge, playthrough leg 34 (the
    // prison's fight, ids 3E 3E 3F 3F): slot 1 leaves the list on f15935 (`$AF03` = FF, `$96F9` still 01), runs action 7D
    // from f15937 and is on every picture to f15962; the port dropped it with the list (595 px, 25 pictures). A corpse
    // that stands (the fight's last kill) or died with no death command has no dissolve and is drawn here as before.
    if (mem[0xAF02 + slot] == 0xFF && h->dissolveActive[slot]) continue;   // (OFF THE LIST, STILL THERE)
    // The pose on screen is the published one, $9907+cmb (C1/1C66). Its writers are the idle-tick cursor walk (battle.c
    // battleIdleWalk: C1/3407-3489, one enemy group per dispatch, the dwell timer $9694 decremented once per visit,
    // cursor $969C, the window rows $97D9/$9799 rebuilt at the $5E0D->$974A commit) and the boot publish (C1/34BA, $A4DC
    // = record +4). A live battle reads the host's walk state; a raw WRAM seed render (mvInited = 0) reads the seed's
    // own $9907.
    // A type-3 combatant never changes pose: the builder's first test is `C1/1C4A LDX $9679 / LDA $967C,X / CMP #03 /
    // BEQ RTS`, ahead of the $9907 publish (1C66), the tile upload and the dx,dy template (1F3C), so neither the idle
    // walk (C1/345D) nor an anim script's pose (C1/2F10 / 3702 / 4307) reaches the picture: it stays the pose the staging
    // published (CC:E366, $9907,X = 00).
    int pub = mem[0x9907 + 3 + slot];
    int rest = etype == 3 ? pub : h->mvInited ? BT_IDLEPUB(h, slot) : pub;
    // The acting enemy's cells come from the live anim script (battle_enemy_anim_script.md), so an enemy with no
    // dedicated renderer animates its attack too.
    if (etype != 3 && h->ascOn && h->ascPmPose[3 + slot] >= 0) {
      uint16_t gp[16];
      if (CtBattleEnemyPalRom(id, gp) && etype <= 3) {
        battleEnemyPalTail(h, 3 + slot, gp);
        const uint16_t* gw = battleEnemyFlashing(h, 3 + slot) ? battleFlashPalFor(h, 3 + slot) : gp;
        int gx, gy, gdx, gdy;
        gx = 16 * rec[0] + rec[2]; gy = 16 * rec[1] + rec[3];
        battleEnemyLiveDelta(mem, h, slot, &gdx, &gdy);
        gx += gdx + battleHopX(h, 3 + slot); gy += gdy + battleHopY(h, 3 + slot);
        battleEnemyTrail(fb, h, slot, id, h->ascPmPose[3 + slot], etype, gw);   // (behind the body: OAM after it)
        if (g_bTrailMode == 1) continue;                 // (the entry's trail pass: the copies alone)
        if (battleEnemyPoseBlitT(fb, slot, id, h->ascPmPose[3 + slot], etype, gx, gy, gw)) continue;
      }
    }
    if (rest == 0xFF) continue;
    if (etype > 3) continue;                              // types 0-3: CtBattleEnemyCells (GATO, slot 3,
                                                                 //   keeps its own renderer above)
    uint16_t palw[16];
    if (!CtBattleEnemyPalRom(id, palw)) continue;
    battleEnemyPalTail(h, 3 + slot, palw);
    uint16_t fpal[16];                                           // the live CGRAM page (the run-off's fade)
    const uint16_t* pw = battleEnemyFlashing(h, 3 + slot) ? battleFlashPalFor(h, 3 + slot) : battleFleeObjPal(h, 3 + slot, palw, fpal);   // hurt-flash swap (P3)
    int footX, footY, ldx, ldy;                                  // live foot = staged 16*rel+fine + walk delta
    footX = 16 * rec[0] + rec[2]; footY = 16 * rec[1] + rec[3];
    battleEnemyLiveDelta(mem, h, slot, &ldx, &ldy);
    footX += ldx + battleHopX(h, 3 + slot); footY += ldy + battleHopY(h, 3 + slot);
    battleEnemyTrail(fb, h, slot, id, rest, etype, pw);
    if (g_bTrailMode == 1) continue;                     // (the entry's trail pass: the copies alone)
    battleEnemyPoseBlitT(fb, slot, id, rest, etype, footX, footY, pw);
  }
}

// One absolute-position 16x16-OBJ placement, used by the generic death-dissolve compositor below (both
// GATO's 12 independent stance OBJs and a Hetake's 4 anchor-relative idle cells normalize to this).
typedef struct { int16_t x; uint8_t y; uint16_t tile; } CtDissolveCell;

// The death recolor is the live OBJ palette the corpse's $993C names (battle_death_dissolve_gate.md part 5). CF/FE20
// moves the dying enemy to OBJ palette 4 with its own colours 1-12 copied there (battle.c battleDeathPalCopy), and
// CD/00A5's record pulls each colour's red toward 31 over 16 frames (FD:E989, the objslot service on the live page).
// The compositor reads that palette from the CGRAM the NMI uploaded (h->fxCgram), for every dissolving enemy alike.
// The row is the attribute the picture carries, $993C as the compose read it (h->objPalShown), not the live byte:
// CF/FE57 writes `$993C = 08` and CF/FE61-FE72 copy the colours in the same main-loop pass, that frame's NMI uploads
// the page, and the OAM attribute follows a frame later (the compose CF/EA11, then the next NMI).
static void battleDissolveLivePal(const CtBattleHost* h, int cmb, uint16_t* out) {
  int row = ((h->mvInited ? h->objPalShown[cmb] : BT_OBJPAL(h, cmb)) >> 1) & 7;   // $993C,X as shown (palette bits x2)
  for (int i = 0; i < 16; i++) {
    int c = (128 + row * 16 + i) * 2;
    out[i] = (uint16_t)(h->fxCgram[c] | (h->fxCgram[c + 1] << 8));
  }
}

// Generic death-dissolve compositor (battle_dissolve.md part 2, src/battle_dissolve.h): draws the dying combatant's
// last-alive pose cells in the corpse's palette `pal4` (battleDissolveLivePal), each pixel gated on
// ctBattleDissolveDither[y][x] >= step (the matrix is tile-local, repeating every 8). A negative step (the hold) draws
// the whole sprite; 0..31 thins it (the caller invokes this only while dissolveActive). Cells, tiles and palette come
// from the caller, so it serves any enemy.
// A level ships in packets, one an NMI (CD/3ED2: `$CA27` += the packet, `$CA2A` += its words, from the combatant's own
// tile base CE:F17C[cmb]): while a level is under way the tiles of the `pkt` packets shipped already show it, the others
// the level before. `pktTiles` = a packet's tiles (CE0F clear: $400 bytes = 32; set: $1000 = 128); `tiles` index the
// combatant's VRAM from its base. MEASURED on the rule's cartridge, playthrough leg 137 (the summit's fight): slot 0's
// corpse (type 3, `$967C` 03: $1000 bytes, four packets) steps `$CCFE` every four frames from f8974, and its picture
// has cells 40-4E (tiles 40-5F, the first packet) a level ahead of the rest -- dither 11 cleared there only on f9000;
// the port drew the whole corpse at one level (33-44 px a picture, f8972-f9100).
static void battleDissolveBlitCells(uint8_t* fb, const CtDissolveCell* cells, int ncell, int step,
                                    const uint8_t (*tiles)[32], int ntile, const uint16_t* pal4, int pkt, int pktTiles) {
  for (int c = 0; c < ncell; c++) {
    int ti0 = cells[c].tile;
    if (!battleObjCellBegin(cells[c].x, cells[c].y, 16)) continue;
    for (int cy = 0; cy < 2; cy++)
      for (int cx = 0; cx < 2; cx++) {
        int ti = ti0 + cx + 0x10 * cy;
        if (ti < 0 || ti >= ntile) continue;
        const int lv = (step >= 0 && pkt > 0 && pktTiles > 0 && ti / pktTiles < pkt) ? step + 1 : step;   // (A LEVEL IN PACKETS)
        const uint8_t* t = tiles[ti];
        for (int yy = 0; yy < 8; yy++) {
          int p0 = t[yy*2], p1 = t[yy*2+1], p2 = t[16+yy*2], p3 = t[16+yy*2+1];
          for (int xx = 0; xx < 8; xx++) {
            int b = 7 - xx;
            int v = ((p0>>b)&1) | (((p1>>b)&1)<<1) | (((p2>>b)&1)<<2) | (((p3>>b)&1)<<3);
            if (v == 0) continue;                          // CGRAM index 0 = transparent
            if (ctBattleDissolveDither[yy][xx] < lv) continue;     // this pixel already dither-cleared
            uint16_t w = pal4[v];                          // the corpse's live OBJ palette (battleDissolveLivePal)
            plot(fb, cells[c].x + cx*8 + xx, cells[c].y + cy*8 + yy,
                 ((w&31)<<3)|((w&31)>>2), (((w>>5)&31)<<3)|(((w>>5)&31)>>2), (((w>>10)&31)<<3)|(((w>>10)&31)>>2));
          }
        }
      }
    battleObjCellEnd();
  }
}

// Death dissolve render (battle_dissolve.md T2/part 2): for every enemy slot with an active dissolve (battle.c
// battleAdvanceDissolves/battleApplyDamage), draw its corpse via the compositor above, dispatched by the surviving id
// byte (battleApplyDamage never clears block+0): GATO's 16 pal1 stance OBJs (absolute coords), or any other id's pose
// held at death through the generic cell chain.
static void battleDissolveRender(uint8_t* fb, const uint8_t* mem, const CtBattleHost* h) {
  if (!fb || !mem || !h) return;
  for (int slot = 0; slot < 8; slot++) {
    if (BATTLE_ZSKIP(3 + slot)) continue;                 // Z-sorted walk (slot -> cmb 3+slot)
    if (!h->dissolveActive[slot]) continue;
    // A fallen enemy listed again is the combatant, not a corpse: C1/86BC-86C3 `$AF02,X := $AF0D,X` relists it for its
    // block-2 counter, and until the delist after the counters the compose draws it with its live pose -- the counter's
    // own script poses (battleEnemyGenRender). MEASURED on the rule's cartridge, playthrough leg 92 (Flea? killed by
    // Crono's tech on f33095, its death counter "MP Buster"): `$AF02` F0 from f33095 to f33437 on both sides, the
    // published pose `$990A` 05 on f33160, 07 on f33207, 00 on f33355, and the cartridge's VRAM tiles 40-57 are pose 05's
    // words on f33200. The port drew the corpse's pose at death (00) over the live one (632 px a picture, f33164-f33356).
    if (mem[0xAF02 + slot] != 0xFF) continue;
    int step = h->dissolveStepShown[slot];          // the level the NMI uploaded (CD/3ED2), not the routine's live one
    uint8_t id = mem[CT_ENEMY_BLOCK(slot) + 0];
    if (id == 0x92) {                                  // GATO: all 16 pal1 stance cells (absolute; the foot quad,
                                                          //   oidx0-3, carries pal1 too; CT_STANCE_NOBJ bounds it)
      CtDissolveCell cells[CT_STANCE_NOBJ]; int nc = 0;
      for (int i = 0; i < CT_STANCE_NOBJ; i++) {
        const CtStanceObj* s = &ctBattleStanceObj[i];
        if (s->pal != 1) continue;
        cells[nc].x = s->x; cells[nc].y = s->y; cells[nc].tile = s->tile; nc++;
      }
      uint16_t livePal[16];
      battleDissolveLivePal(h, 3 + slot, livePal);
      battleDissolveBlitCells(fb, cells, nc, step, ctBattleStanceObjTiles, CT_STANCE_NTILE, livePal, 0, 0);   // (one packet)
    }
    else if (mem[0x29BF + slot * 12 + 6] == 0 && (mem[0x967C + 3 + slot] & 7) <= 3) {
      // Generic enemy (battle_facing_engine.md sec. 5): dissolve the pose held at death with the cells the live renderer
      // draws it with: the published type ($967C+cmb, CC/EA70; see battleEnemyGenRender) through CtBattleEnemyCells,
      // types 0-3. The pose held at death is the published pose ($9907+cmb) at the death frame, latched by the death
      // site (battle.c idleDeathPose; FF = no latch -> the live published pose). A seed render reads the seed's $9907.
      int etype = mem[0x967C + 3 + slot] & 7;
      int pose = !h->mvInited ? mem[0x9907 + 3 + slot]
               : (h->idleDeathPose[slot] != 0xFF) ? h->idleDeathPose[slot] : BT_IDLEPUB(h, slot);
      // ...with the fight's VRAM image the corpse is laid out as the compose lays it, from `$9907` (the dx,dy table the
      // last gather wrote, CF/EB94), over the tiles that gather's upload left in VRAM.
      if (h->mvInited && g_bObjVramOn && etype < 3) pose = BT_IDLEPUB(h, slot);
      if (pose == 0xFF) continue;
      CtEnemyCell ec[24];
      int ncell = CtBattleEnemyCells(3 + slot, id, pose, etype, ec, 24);
      if (ncell <= 0) continue;
      g_bEnemyMem = mem;
      if (!CtBattleCmbSheetRaw(mem, 3 + slot)) {
        battleEnemySheetTile(slot, id, 1);                           // (the id's sheet: decompressed once)
        if (ctEnemyShCache[slot].nbytes <= 0) continue;
      }
      // scratch sheet in the combatant's own VRAM raster: cell c's tiles are N, N+1, N+0x10, N+0x11 for its OAM name N
      // (CC:FAF3 through CF/EB94), counted from the combatant's first name -- its tile base, CC:F941. A big enemy's
      // cells run on into the next combatants' names, so for a type 2 outside combatant 3 (names +00..+06, +18..+1E,
      // +20..+26) cells 4-7 have their top halves in tiles 24-31 and their bottom halves in 40-47: the SECOND $400
      // packet of a level. MEASURED on the rule's cartridge, playthrough leg 143 (a type-2 corpse at combatant 6,
      // `$CCFE` a level every two frames): the VRAM tiles that change are 0-31 on one frame and 32-55 on the next
      // (f12598 3 5 7 19 21 23 24-27 31; f12599 34 36 37 39 40-43 45 47 50-53 55). The port laid cell c at
      // (c % 8) * 2 + 0x20 * (c / 8) -- combatant 3's raster -- and showed cells 4-7 whole a level ahead on the frames
      // between the two packets (9-10 px a picture).
      static uint8_t scratch[0x60][32];
      memset(scratch, 0, sizeof scratch);
      static const int vtb[4] = { 0x00, 0x01, 0x10, 0x11 };        // TL TR / BL BR (battleEnemyPoseBlitT's order)
      const uint8_t* rec = mem + 0x29BF + slot * 12;
      int footX = 16 * rec[0] + rec[2], footY = 16 * rec[1] + rec[3], ldx, ldy;
      battleEnemyLiveDelta(mem, h, slot, &ldx, &ldy);
      footX += ldx + battleHopX(h, 3 + slot); footY += ldy + battleHopY(h, 3 + slot);   // CF/EAE3 / CF/EAF8, as alive
      CtDissolveCell cells[24];
      for (int c = 0; c < ncell; c++) {
        int base = ec[c].name - ec[0].name;                       // (the cell's name, from the combatant's first)
        if (base < 0 || base + 0x11 >= 0x60) base = (c % 8) * 2 + 0x20 * (c / 8);
        // The corpse is the tiles its VRAM holds (the last upload's gather, AN ENEMY'S TILES ARE WHAT VRAM HOLDS above):
        // CD/010A dithers the mirror that holds them, CD/3ED2 ships it level by level.
        if (g_bObjVramOn && etype < 3) {
          for (int i = 0; i < 4; i++) {
            int nm = ec[c].name + vtb[i];
            if (nm < 0 || nm >= 0x100) continue;
            for (int k = 0; k < 16; k++) { uint16_t v = g_bObjVram[nm * 16 + k]; scratch[base + vtb[i]][2 * k] = (uint8_t)v; scratch[base + vtb[i]][2 * k + 1] = (uint8_t)(v >> 8); }
          }
          cells[ncell - 1 - c].x = (int16_t)(footX + ec[c].dx);
          cells[ncell - 1 - c].y = (uint8_t)(footY + ec[c].dy);
          cells[ncell - 1 - c].tile = (uint16_t)base;
          continue;
        }
        for (int i = 0; i < 4; i++) {
          uint16_t w = ec[c].w[i]; int src = w & 0x07FF;
          const uint8_t* t = battleEnemySheetTile(slot, id, src); // word 0 = blank
          if (!t) continue;
          if (w & 0x4000) for (int k = 0; k < 32; k++) scratch[base + vtb[i]][k] = ctAnimengRev8(t[k]);   // H-flip
          else            memcpy(scratch[base + vtb[i]], t, 32);
        }
        // high cell first, as the live renderer (SNES low oidx on top): fill the list in reverse
        cells[ncell - 1 - c].x = (int16_t)(footX + ec[c].dx);
        cells[ncell - 1 - c].y = (uint8_t)(footY + ec[c].dy);
        cells[ncell - 1 - c].tile = (uint16_t)base;
      }
      uint16_t livePal[16];
      battleDissolveLivePal(h, 3 + slot, livePal);
      battleDissolveBlitCells(fb, cells, ncell, step, scratch, 0x60, livePal, h->dissolvePktShown[slot],
                              mem[0xCE0F] ? 0x80 : 0x20);   // CD/3EF8: the packet $1000 or $400 bytes
    }
    // types above 3: not drawn (as in the alive render)
  }
}

// Crono's crit ($9877 = 0x01) double-slash ladder (battle_crit_timeline.md sec. 5.3). It is three-anchored: the crit
// base script CE/03CC parks on its leap (`1E 2B` -> `98 02 28`) as the melee parks on op 18, so the five slash poses
// hang off the leap arrival A and the settle/bob off the last return-travel frame R; idle/windup are dispatch-relative.
// The offsets are the 2-of-3-capture values: the ladder's shape (+0/+15/+28/+40/+55 from the first publication) is
// rigid, but the first publication rides an undecoded 2-frame lattice (A+4 or A+5).
typedef struct { int anchor; int off; uint8_t idx; } CtCronoCritStep;   // anchor 0 = dispatch, 1 = A, 2 = R
static const CtCronoCritStep ctCronoCritLadder[] = {
  { 0,   0, 0xC7 },   // idle hold (pre-leap)
  { 0,  23, 0xD5 },   // leap / windup   (= CT_CRONO_CRIT_LEAP0, the leap's first travel frame)
  { 1,   4, 0x50 },   // slash-1 raise   (cap1 rel 35 A=30 / cap2 37 A=33 / cap3 40 A=36)
  { 1,  19, 0x51 },   // slash-1 strike  (50 / 52 / 55)
  { 1,  32, 0x52 },   // slash-1 follow  (63 / 65 / 68)
  { 1,  44, 0x53 },   // slash-2 raise   (75 / 77 / 80)
  { 1,  59, 0x54 },   // slash-2 strike  (90 / 92 / 95)  <- must precede the return arm at A+92
  { 1,  90, 0x8B },   // recover         (120 / 123 / 126)
  { 2,   2, 0x47 },   // settle          (R+2, exact in all three)
  { 2,  19, 0xC6 },   // idle bob        (R+19, exact in all three)
};
#define CT_CRONO_CRIT_LADDER_N ((int)(sizeof ctCronoCritLadder / sizeof ctCronoCritLadder[0]))
static int ctAnimengCronoCritPose(int rel, int arrRel, int retEndRel) {
  int idx = ctCronoCritLadder[0].idx;
  for (int i = 0; i < CT_CRONO_CRIT_LADDER_N; i++) {
    int base = (ctCronoCritLadder[i].anchor == 0) ? 0
             : (ctCronoCritLadder[i].anchor == 1) ? arrRel : retEndRel;
    if (base < 0) break;                                   // anchor not reached yet -> hold the last step
    if (rel >= base + ctCronoCritLadder[i].off) idx = ctCronoCritLadder[i].idx; else break;
  }
  return idx;
}
// Crono's attack swing (battle_actionfx.md ADDENDUM A2). While Crono's window animates, battle.c publishes the pose
// selection (fxAtkPose 0..5 = A1..A6, or the ROM window/entry fxAtkWin/fxAtkEnt); he is drawn on top of GATO (Crono's
// OAM oidx 4-7 < GATO's 8+), and battleStanceRender skips him meanwhile. A crit (h->critAnim, $9877 = 0x01) plays the
// double-slash ladder over its whole span instead (battle_anim_polish2.md item 4).
// Not ported: the within-pose sword-arc tile stream (each pose's rep-frame tiles are baked).
static void battleAttackRender(uint8_t* fb, const uint8_t* mem, const CtBattleHost* h) {
  if (!fb || !h) return;
  if (BATTLE_ZSKIP(0)) return;                           // Z-sorted walk: Crono = combatant 0
  if (!h->critAnim && (h->fxAtkPose < 0 || h->fxAtkPose >= 6)) return;
  // Anim engine, stage 3 (battle_anim_engine.md sec. B.3): the swing comes from the PC engine; the E3 index per pose
  // (ctAnimengCronoAtkByPose: A1 0x20 / A2 0x41 / A3 0x50 / A4 0x51 / A5 0x8B / A6 0x47) is the ROM-free fallback. The
  // poses are foot-relative and carry no travel; the live route (mvLive[0]) owns it.
  int pdx = 0, pdy = 0, footX, footY;
  // battle_ai_interp.md sec. 11: the swing foot is the live position: the op-18 grid walker, the crit leap and the op-98
  // home slide all move mvLive[0] (the ROM keeps it at $1D0C/$1D23). At the strike it rests one clear cell from the
  // victim (the walker's F454 stop probe); at dispatch/settle it is the staged home (the op-1B snap).
  if (h->mvInited) {
    footX = BT_LIVEX(h, 0);
    footY = BT_LIVEY(h, 0);
  } else {                                                         // pre-init synthetic host -> the staged foot
    if (mem) battlePcAnchorDelta(mem, 0, CT_EXT_CRONO_X, CT_EXT_CRONO_Y,
                        ctBattleStanceActor[0].anchorX, ctBattleStanceActor[0].anchorY, &pdx, &pdy);
    footX = CT_ANIMENG_CRONO_FOOT_X + pdx;
    footY = CT_ANIMENG_CRONO_FOOT_Y + pdy;
  }
  // battle_facing_engine.md sec. 4: the swing poses are per-facing window instances of Crono's row: approach = the run
  // window (+0x18) of the travel direction, strike = the strike window (+0xC4) of the victim aim (the ROM re-stamps
  // $96DB at arrival), recover/settle = the recover window (+0x38) of the home aim. ctAnimengCronoAtkByPose (the GATO
  // fight's f0/f1 instances) is the ROM-free fallback.
  int apFac, strkFac, retFac;
  {
    int vlx2 = footX, vly2 = footY;                                   // victim live foot for the strike aim
    if (mem && h->actTarget >= 3) { int ax, ay, wx, wy;
      if (battleEnemyComputedAnchor(mem, h->actTarget - 3, &ax, &ay)) {
        battleEnemyLiveDelta(mem, h, h->actTarget - 3, &wx, &wy); vlx2 = ax + wx; vly2 = ay + wy; } }
    strkFac = CtBattleAimFacing(footX, footY, vlx2, vly2);
    apFac = (h->pcAtkApFac >= 0) ? h->pcAtkApFac : strkFac;           // the walker's CC/F434 stamp (sec. 11)
    retFac = (h->pcAtkArrX != h->pcAtkHomeX || h->pcAtkArrY != h->pcAtkHomeY)   // whole return vector arr->home
           ? CtBattleAimFacing(h->pcAtkArrX, h->pcAtkArrY, h->pcAtkHomeX, h->pcAtkHomeY)
           : 1;   // planted action (no travel: techs / already-adjacent): recover facing 1 = the pinned
                  //   GATO-instance fixture (8B/47); the ROM's planted-recover facing is not derived (sec. 7)
  }
  int e3;
  if (h->critAnim) {
    int fx0 = ctAnimengCronoCritPose(h->frames - h->actStart,         // step -> its per-facing window; the
                                     h->pcAtkArrRel, h->pcAtkRetEndRel);  //   ladder is A/R-anchored (sec. 5.3)
    int win = -1, ent = 0, fac = strkFac;
    switch (fx0) {
      case 0xC7: win = 0x0C; ent = 2; fac = CtBattlePcFacing(mem, h, 0); break;   // pre-leap idle hold
      case 0xD5: win = 0x98; ent = 0; fac = apFac; break;             // leap/windup
      case 0x50: win = 0xC4; ent = 0; break;                          // first slash raise
      case 0x51: win = 0xC4; ent = 1; break;                          // first slash strike
      case 0x52: win = 0xC4; ent = 2; break;                          // follow-through
      case 0x53: win = 0xC8; ent = 0; break;                          // second slash raise
      case 0x54: win = 0xC8; ent = 1; break;                          // second slash strike
      case 0x8B: win = 0x38; ent = 1; fac = retFac; break;            // recover
      case 0x47: win = 0x38; ent = 0; fac = retFac; break;            // recover settle
      case 0xC6: win = 0x0C; ent = 0; fac = CtBattlePcFacing(mem, h, 0); break;   // idle bob return
      default: break;
    }
    int v = (win >= 0) ? CtBattlePcWinPose(0, win, ent, fac) : -1;
    e3 = (v >= 0) ? v : fx0;                                          // ROM absent -> the fixture ladder
  } else if (h->fxAtkWin >= 0) {
    // battle_pc_attack_sequencing.md sec. 6.4: battle.c publishes the ROM (window, entry) directly: the run window loops
    // through its six entries for as long as the distance-dependent walk takes, then the strike window plays at its own
    // ptrB dwells from arrival+3. fxAtkPose keeps only the facing class (0/1 approach = the walk facing, 2/3 strike =
    // the victim aim, 4/5 recover = the home aim).
    int fac = (h->fxAtkPose <= 1) ? apFac : (h->fxAtkPose <= 3) ? strkFac : retFac;
    int v = CtBattlePcWinPose(0, h->fxAtkWin, h->fxAtkEnt, fac);
    if (v < 0) v = CtBattlePcWinPose(0, h->fxAtkWin, 0, fac);          // out-of-window entry -> its first pose
    e3 = (v >= 0) ? v : ctAnimengCronoAtkByPose[h->fxAtkPose < 6 ? h->fxAtkPose : 0];   // no ROM -> fixture
  } else {
    static const struct { int win, ent, fk; } P[6] = {                // fk 0=approach 1=strike 2=return
      { 0x18, 0, 0 }, { 0x18, 1, 0 },                                 // A1/A2 run
      { 0xC4, 0, 1 }, { 0xC4, 1, 1 },                                 // A3/A4 strike
      { 0x38, 1, 2 }, { 0x38, 0, 2 },                                 // A5/A6 recover
    };
    int fac = P[h->fxAtkPose].fk == 0 ? apFac : P[h->fxAtkPose].fk == 1 ? strkFac : retFac;
    int v = CtBattlePcWinPose(0, P[h->fxAtkPose].win, P[h->fxAtkPose].ent, fac);
    e3 = (v >= 0) ? v : ctAnimengCronoAtkByPose[h->fxAtkPose];        // ROM absent -> the f0/f1 fixture
  }
  { static int on = -1; if (on < 0) { const char* t = getenv("CT_ANIMENG_PCTRACE"); on = (t && *t) ? 1 : 0; }
    if (on) fprintf(stderr, "pcatk f%d pose=%d idx=0x%02X foot=(%d,%d) arr=(%d,%d) fac(a%d,s%d,r%d)%s\n", h->frames,
                    h->fxAtkPose, e3, footX, footY, h->pcAtkArrX, h->pcAtkArrY, apFac, strkFac, retFac,
                    h->critAnim ? " CRIT" : ""); }
  ctAnimengPcBlit(fb, 0, e3, footX, footY, ctBattleAnimPal[5]);
}

// Marle's crossbow attack render (battle_actionfx.md ADDENDUM MA, src/battle_marleatk.h), mirroring battleAttackRender:
// while her attack owns her (battleMarleAtkPose >= 0: no script is posing her) she is drawn in her pal6 pose, planted
// (MA.2). The stance layer skips her while this owns her.
// The shot's spark and its impact rings are NOT drawn here: they are the action script's effect objects (the records
// `$A1B0 / $A1D8 / $A240..`, battleFxObjRender), like any other action's. A baked copy used to be drawn beside them --
// the tiles 12E / 108 / 10C / 10E of one capture on a schedule of the action's frames (rel 50-66), at GATO's anchor +
// (38,-8) -- so every shot showed a second spark and ring the cartridge does not have. MEASURED, the fair's recipe with
// A mashed (GATO's fight won; her last shot from row f1904): the cartridge's OAM at f1920 holds ONE effect sprite, tile
// 108 at (120,68), and none at f1926; the port's records equal the cartridge's on every row (`$A1B0` 05 04 03 02 01 ..
// to 00 on f1922) and its picture had a streak and then a ball at (150,62), f1917-f1931 (15-148 px a picture).
static void battleMarleAttackRender(uint8_t* fb, const uint8_t* mem, const CtBattleHost* h) {
  if (!fb || !mem || !h) return;
  if (BATTLE_ZSKIP(1)) return;                               // Z-sorted walk: Marle = combatant 1
  int pose = battleMarleAtkPose(mem, h, NULL, NULL);
  if (pose >= 0) {                                           // her crossbow pose (pal6), 4 cells
    // Anim engine, stage 3: her poses come from the PC engine. battleMarleAtkPose keeps the selection (ctMarleAtkTraj's
    // timing); ctAnimengMarleAtkByPose (MA1 0x37 / MA2 0x8C / MA3 0x8D / MA4 0xD9) is the ROM-free fallback. She is
    // planted (corpus MA.2) at her home foot plus the anchor delta. battle_polish3.md item 3: this is her far (ranged)
    // crossbow ladder (selector 0x02); her close melee (0x03, span 125) is a distinct ladder (below), and both deal the
    // same damage (sec. 3.4). Without the ROM the close melee falls back to the crossbow poses.
    int pdx = 0, pdy = 0;                                    // D.2: computed Marle anchor delta (0 for GATO)
    battlePcAnchorDelta(mem, 1, CT_EXT_MARLE_X, CT_EXT_MARLE_Y,
                        ctBattleStanceActor[1].anchorX, ctBattleStanceActor[1].anchorY, &pdx, &pdy);
    int mfootX = CT_ANIMENG_MARLE_FOOT_X + pdx, mfootY = CT_ANIMENG_MARLE_FOOT_Y + pdy;
    // battle_facing_engine.md ADDENDUM-MARLE-MELEE: her close melee ($9877 = 0x03, span 125) plays a per-facing window
    // ladder of flat row offsets {rel 24: +0x18 (run[0] windup), 27: +0x2A (lunge), 42: +0xC9 / 52: +0xCA (the strike
    // pair), 72: +0x38 (recover[0])}, idle from rel 77; facing = the victim aim. Planted (no mover). ROM absent -> the
    // crossbow poses.
    if (mem[0x9877] == 0x03 && h->actActive && h->actAttacker >= 0 && h->actAttacker < 3
        && mem[0x2980 + h->actAttacker] == 1) {
      static const struct { int rel, off; } ML[5] =
        { { 24, 0x18 }, { 27, 0x2A }, { 42, 0xC9 }, { 52, 0xCA }, { 72, 0x38 } };
      int rel = h->frames - h->actStart, off = -1;
      for (int k = 0; k < 5; k++) if (rel >= ML[k].rel) off = ML[k].off;
      int mfac = CtBattlePcFacing(mem, h, h->actAttacker);
      if (h->actTarget >= 3) { int ax, ay, wx, wy;
        if (battleEnemyComputedAnchor(mem, h->actTarget - 3, &ax, &ay)) {
          battleEnemyLiveDelta(mem, h, h->actTarget - 3, &wx, &wy);
          mfac = CtBattleAimFacing(mfootX, mfootY, ax + wx, ay + wy); } }
      int idx = (rel >= 77 || off < 0) ? pcStanceIdx(1, mfac)        // pre-windup / post-recover = idle
              : CtBattlePcWinPose(1, off, 0, mfac);
      if (idx >= 0) { ctAnimengPcBlit(fb, 1, idx, mfootX, mfootY, ctBattleAnimPal[6]); return; }
    }
    // The crossbow poses are per-facing too (ADDENDUM-CROSSBOW-FACING): consecutive row offsets +0xC4/+0xC5/+0xC6, then
    // idle[0] (+0x0C), of the victim-aim facing (the dispatch re-stamps $96DB). Timing and pose drift stay on the
    // ctMarleAtkTraj fixture (the drift is the f2 capture's anchor wobble, an approximation on other facings).
    {
      int cfac = CtBattlePcFacing(mem, h, h->actAttacker >= 0 ? h->actAttacker : 1);
      if (h && h->actActive && h->actTarget >= 3) { int ax, ay, wx, wy;
        if (battleEnemyComputedAnchor(mem, h->actTarget - 3, &ax, &ay)) {
          battleEnemyLiveDelta(mem, h, h->actTarget - 3, &wx, &wy);
          cfac = CtBattleAimFacing(mfootX, mfootY, ax + wx, ay + wy); } }
      int ci = (pose & 3) < 3 ? CtBattlePcWinPose(1, 0xC4 + (pose & 3), 0, cfac)
                              : CtBattlePcWinPose(1, 0x0C, 0, cfac);
      ctAnimengPcBlit(fb, 1, ci >= 0 ? ci : ctAnimengMarleAtkByPose[pose & 3],
                      mfootX, mfootY, ctBattleAnimPal[6]);
    }
  }
}

// Action feedback: the rising damage-number popup (battle_actionfx.md item 2 + part 2). One 8x8 OBJ per digit (baked
// src/battle_fx.h: ctBattleFxDigitTile '0'..'9', palette 0, prio 3), no leading zeros, columns CT_FX_DIGIT_W apart,
// centred on the target's origin (battle.c battlePopupOrigin, P1.3/P1.6); y = restY + the popup's `rise`, the popup
// animator CF/E781's steps so far (battle.c battlePopupRise: D1/5E10, or D1/5E49 on a row whose $A0DC is set, 18 px
// higher at rest), until battle.c kills the popup at CT_FX_LIFETIME. Drawn after the stance (above the combatants) and
// before the HUD strip (below it).
// One 8x8 4bpp OBJ tile blit at (x,y), palette = ctBattleFxDigitPal (OBJ pal0, shared by the damage digits and the
// "MISS" glyph, battle_actionfx.md P1.1 / battle_miss_evade.md sec. 2). idx 0 = clear.
static void battleFxBlitTile(uint8_t* fb, const uint8_t* t, int x, int y, const uint16_t* pal) {
  if (!battleObjCellBegin(x, y, 8)) return;
  for (int yy = 0; yy < 8; yy++) {
    int b0 = t[yy * 2], b1 = t[yy * 2 + 1], b2 = t[16 + yy * 2], b3 = t[16 + yy * 2 + 1];
    for (int xx = 0; xx < 8; xx++) {
      int bit = 7 - xx;
      int v4 = ((b0 >> bit) & 1) | (((b1 >> bit) & 1) << 1) | (((b2 >> bit) & 1) << 2) | (((b3 >> bit) & 1) << 3);
      if (v4 == 0) continue;                          // CGRAM index 0 = transparent
      uint16_t w = pal[v4];                            // OBJ pal0 (damage/MISS) or pal4 (restore), per $AD9E
      plot(fb, x + xx, y + yy,
           ((w & 31) << 3) | ((w & 31) >> 2),
           (((w >> 5) & 31) << 3) | (((w >> 5) & 31) >> 2),
           (((w >> 10) & 31) << 3) | (((w >> 10) & 31) >> 2));
    }
  }
  battleObjCellEnd();
}
// One number is one combatant's (the pool's slot is the combatant, battle.h): the compose lays its row at the head of
// that combatant's entry -- CF/E8D4 `JSR CF/EDB8`, which with `$A3D1` set is `JMP CF/EE9F`: `LDA $A3D4,X / BEQ none`,
// the size bits `$92DD,X` and the four OAM entries of `$922D + 16 * cmb`, ahead of the entry's cells (CF/E8F1). So a
// number is in front of its own combatant and BEHIND every combatant the sorted list has before it (the ones nearer
// the screen). MEASURED on the rule's cartridge, the fair's recipe, Crono's first hit on GATO (A mashed): the OAM at
// f448 is Crono's cells 4-7, Marle's 8-11, the number's row 12-15 (`1` `7`: tiles 191 / 197, attribute 31), GATO's
// 16-27 -- Crono, standing in front of GATO, covers the number (pictures f448-f456). The port drew every number over
// every combatant. battleCombatantsRender calls this from its walk, one slot at a time.
int g_bNoPopups;                                  // (the defeat's hold draws none)
static void battleFxPopupRender(uint8_t* fb, const CtBattleHost* h, int i) {
  if (!h || i < 0 || i >= CT_BATTLE_FX_POOL || g_bNoPopups) return;
  {
    const CtFxPopup* p = &h->popups[i];
    if (!p->active) return;
    int dy = p->rise;                                // CF/E781's steps so far (battle.c battlePopupRise: D1/5E10, or
    int y = p->restY + dy;                            //   D1/5E49 on a row whose $A0DC is set -- the MP restore's)
    g_motOwn = g_mot ? CtMotSprite(g_mot, 0x31000 + i, p->centerX, y) : CT_MOT_FIXED;   // (the frames between: it rises)
    // battle_miss_evade.md sec. 2: a miss popup (kind 1) draws the 2-tile "MISS" glyph (OBJ tiles 0x19A/0x19B,
    // ctBattleFxMissTile, pal0) instead of digits, with the same anchor, rise arc and 58-frame life.
    if (p->kind == 1) {
      int leftX = p->centerX - (CT_FX_MISS_NTILE * CT_FX_DIGIT_W) / 2;
      if (g_bCellMode != 1 && getenv("CT_FX_DEBUG")) fprintf(stderr, "[fxpopup] slot=%d MISS age=%d dy=%d centerX=%d restY=%d leftX=%d y=%d\n",
                                          i, p->age, dy, p->centerX, p->restY, leftX, y);
      g_bObjPalCur = 0;                                         // attr 0x31: OBJ palette 0 (the sprites' colour math)
      for (int k = 0; k < CT_FX_MISS_NTILE; k++)
        battleFxBlitTile(fb, ctBattleFxMissTile[k], leftX + k * CT_FX_DIGIT_W, y, ctBattleFxDigitPal);
      g_bObjPalCur = -1;
      g_motOwn = CT_MOT_FIXED;
      return;
    }
    char digits[6]; int nd = 0;                       // decimal(value), no leading zeros (P1.2; CF/FDAD's digits,
                                                      // drawn here: the port keeps no $949C-$949F)
    // battle_item_slice.md sec. 5: a heal popup carries a negative value (battleApplyDamage applies curHP -= delta); the
    // number shown is its magnitude (Tonic -> "50").
    int v = p->value < 0 ? -p->value : p->value;
    if (v == 0) digits[nd++] = 0;
    else { char tmp[6]; int nt = 0; while (v > 0 && nt < 6) { tmp[nt++] = (char)(v % 10); v /= 10; }
           for (int k = nt - 1; k >= 0; k--) digits[nd++] = tmp[k]; }
    int leftX = p->centerX - (nd * CT_FX_DIGIT_W) / 2;   // centered on the target origin (dossier render rule)
    // CT_FX_DEBUG=1: print each live popup's computed placement (stderr only).
    if (g_bCellMode != 1 && getenv("CT_FX_DEBUG")) fprintf(stderr, "[fxpopup] slot=%d value=%d nd=%d age=%d dy=%d centerX=%d restY=%d leftX=%d y=%d romKind=%d pal=%s\n",
                                        i, p->value, nd, p->age, dy, p->centerX, p->restY, leftX, y, p->romKind,
                                        (p->romKind == 1 || p->romKind == 2) ? "4-green" : "0");
    // The palette is the ROM's kind (C1/5B99-5BAD): a restore number (kind 1 HP / kind 2 MP) draws with
    // OAM attr 0x39 = OBJ palette 4 = the green ramp D1/4D88; damage and MISS keep attr 0x31 = pal 0.
    const uint16_t* dpal = (p->romKind == 1 || p->romKind == 2) ? ctBattleFxHealPal : ctBattleFxDigitPal;
    g_bObjPalCur = (p->romKind == 1 || p->romKind == 2) ? 4 : 0;   // attr 0x39 / 0x31 (the sprites' colour math)
    for (int k = 0; k < nd; k++)
      battleFxBlitTile(fb, ctBattleFxDigitTile[(int)digits[k]], leftX + k * CT_FX_DIGIT_W, y, dpal);
    g_bObjPalCur = -1;
  }
  g_motOwn = CT_MOT_FIXED;
}

// One OBJ entry as ppu.c's ppu_evaluateSprites draws it: `x` already sign-folded (x9 > 255 -> -512), the row the
// framebuffer row wrapping at 256 (`line - y`), name = tile | attr bit 0 << 8 (the page), palette = attr bits 1-3 of the
// uploaded CGRAM (h->fxCgram), H/V flip = attr bits 6/7, the cells through ppu.c's usedTile rule, pixels from the
// effect's OBJ sheets (h->fxObjChr = VRAM words $0C00-$17FF); a name outside them is not the effect's and draws nothing.
// A program's sprite cloud (battle.c, program op 80 09 = CD/2BFC) is OAM entries 4-19 as the NMI uploaded them
// (h->fxOamCloud, valid when h->fxOamCloudOn), each drawn this way (CD/2C75 writes the high table AA: large, which is
// 16 in a battle); the lower entry is in front, so entry 19 is drawn first (battleFxCloudRender).
static void battleFxDrawOam(uint8_t* fb, const CtBattleHost* h, int x, int y, int tile, int attr, int size) {
  int pal = (attr >> 1) & 7, page = attr & 1;
  int hf = (attr & 0x40) != 0, vf = (attr & 0x80) != 0;
  if (!battleObjCellBegin(x, (y & 0xFF) > 256 - size ? (y & 0xFF) - 256 : (y & 0xFF), size)) return;   // (rows wrap at 256)
  int keepPal = g_bObjPalCur; g_bObjPalCur = pal;                   // the entry's own palette (the sprites' colour math)
  // ...and its own priority (attribute bits 4-5): mode 1's OBJ3 is in front of BG1's priority tiles, which the fight's
  // foreground pass puts back over any pixel not marked so. MEASURED on the rule's cartridge, playthrough leg 125 (the
  // Blackbird, Byte's fight, f750): a smoke cloud, OAM 12-23 attribute 30, stands whole over the floor's priority
  // tiles (lines 160-171, the plain picture = the OBJ layer); the port's floor took its lower rows (351 px).
  int keepPr = g_bObjSubPrio; if (g_bObjPrioMask) g_bObjSubPrio = (attr >> 4) & 3;
  for (int r = 0; r < size; r++) {
    int fy = (y + r) & 0xFF;
    if (fy >= CAMH) continue;
    int row = vf ? size - 1 - r : r;
    for (int col = 0; col < size; col += 8) {
      int usedCol = hf ? size - 1 - col : col;
      int usedTile = ((((tile >> 4) + (row / 8)) << 4) | (((tile & 0xF) + (usedCol / 8)) & 0xF)) & 0xFF;
      long word = (page ? 0x1000L : 0L) + usedTile * 16L;
      long b1 = (word + (row & 7) - 0x0C00) * 2, b2 = (word + 8 + (row & 7) - 0x0C00) * 2;
      if (b1 < 0 || b2 + 1 >= (long)sizeof h->fxObjChr) continue;
      int pl1 = h->fxObjChr[b1] | (h->fxObjChr[b1 + 1] << 8), pl2 = h->fxObjChr[b2] | (h->fxObjChr[b2 + 1] << 8);
      for (int px = 0; px < 8; px++) {
        int sh = hf ? px : 7 - px;
        int v = ((pl1 >> sh) & 1) | (((pl1 >> (8 + sh)) & 1) << 1) | (((pl2 >> sh) & 1) << 2) | (((pl2 >> (8 + sh)) & 1) << 3);
        if (!v) continue;
        int sx = x + col + px;
        if (sx < 0 || sx >= CAMW) continue;
        int ci = 128 + 16 * pal + v;
        uint16_t w = (uint16_t)(h->fxCgram[ci * 2] | (h->fxCgram[ci * 2 + 1] << 8));
        plot(fb, sx, fy, ((w & 31) << 3) | ((w & 31) >> 2), (((w >> 5) & 31) << 3) | (((w >> 5) & 31) >> 2),
             (((w >> 10) & 31) << 3) | (((w >> 10) & 31) >> 2));
      }
    }
  }
  g_bObjPalCur = keepPal; g_bObjSubPrio = keepPr;
  battleObjCellEnd();
}
// The effect objects attached to combatant `cmb` (battle.c's uploaded matrix: h->fxObjMatShown[o*11 + cmb]). The ROM's
// compose walks the combatants front to back and, for each, CF/EDB8 puts the objects marked 80 before its cells (in
// front of it) and CF/EDF7 the ones marked 40 after them (behind it), object 0 first; CF/EEEB lays an object's frame
// ($A2C0 & 3F -> CC:F7C0[f*2] into $7E:4500, $A05B[f] cells) at its point ($A240+$A260, $A250+$A270, 16-bit), attribute
// ($4503 & CF) | $AB5F, and the X-msb bit when the point is off the screen (CF/EF70-EF8A). This painter goes back to
// front, so objects 7..0 and each frame's cells last to first; `bit` = 0x40 (behind) or 0x80 (in front).
#define ROM_FXFRAME_BASE_F 0x0CF7C0u   /* CC:F7C0[f*2] (C1/4952, CF/EF2E) */
static void battleFxObjRender(uint8_t* fb, const CtBattleHost* h, int cmb, int bit) {
  if (!fb || !h || !h->mem || cmb < 0 || cmb >= 11) return;
  if (!(h->fxObjGateShown & (bit == 0x80 ? 1 : 2))) return;
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return;
  const uint8_t* m = h->mem;
  for (int k = 7; k >= 0; k--) {
    int v = h->fxObjMatShown[k * 11 + cmb];
    if (!v || ((bit == 0x80) != ((v & 0x80) != 0))) continue;     // CF/EDD7-EDD9 BEQ/BPL, CF/EE0C-EE0E BEQ/BMI
    int o = v & 7;                                                // CF/EEF0-EEF5 `AND #07`
    if (!h->fxObjShown[o].on) continue;                           // CF/EDDF $A1D8 / CF/EF13 $A1B0
    int f = h->fxObjShown[o].frame;
    int cnt = m[0xA05B + f];                                      // CF/EF21
    int base = CtRomByte(rom, 0x400000L, (long)(ROM_FXFRAME_BASE_F + f * 2)) | (CtRomByte(rom, 0x400000L, (long)(ROM_FXFRAME_BASE_F + f * 2 + 1)) << 8);   // CF/EF2E
    for (int c = cnt - 1; c >= 0; c--) {
      const uint8_t* cell = m + 0x4500 + base + c * 4;
      if (0x4500 + base + c * 4 + 3 >= 0x10000) continue;
      int xx = (cell[0] + h->fxObjShown[o].x) & 0xFFFF;           // CF/EF42-EF49
      int yy = (cell[1] + h->fxObjShown[o].y) & 0xFFFF;           // CF/EF51-EF58
      int xlo = xx & 0xFF, xhi = xx >> 8, ylo = yy & 0xFF, yhi = yy >> 8;
      int msb = yhi ? (ylo < 0xF0) : (xhi != 0);                  // CF/EF70-EF8A
      int x9 = xlo | (msb << 8); if (x9 > 255) x9 -= 512;
      if (x9 <= -16) continue;
      int attr = (cell[3] & 0xCF) | h->fxObjShown[o].attr;       // CF/EF66-EF6D
      battleFxDrawOam(fb, h, x9, ylo, cell[2], attr, 16);
    }
  }
}
void battleFxCloudRender(uint8_t* fb, const CtBattleHost* h) {
  { static int tr = -1; if (tr < 0) { const char* e = getenv("CT_BATTLE_CLOUDTRACE"); tr = (e && *e) ? 1 : 0; }
    if (tr && g_bCellMode != 1 && h && (h->fxOamCloudOn || h->fxCloudRan)) {   // the cloud this frame's upload carried (OAM 4-19)
      fprintf(stderr, "cloud f%d on=%d", h->frames, h->fxOamCloudOn);
      for (int e = 0; e < 16; e++) fprintf(stderr, " %02X%02X%02X%02X", h->fxOamCloud[e * 4], h->fxOamCloud[e * 4 + 1], h->fxOamCloud[e * 4 + 2], h->fxOamCloud[e * 4 + 3]);
      fprintf(stderr, " pal0="); for (int k = 0; k < 8; k++) fprintf(stderr, "%02X%02X", h->fxCgram[256 + k * 2], h->fxCgram[257 + k * 2]);
      fputc(10, stderr); } }
  if (!fb || !h || !h->fxOamCloudOn) return;
  for (int e = 15; e >= 0; e--) {
    const uint8_t* o = h->fxOamCloud + e * 4;
    int ent = 4 + e;
    int hb = (h->fxOamCloudHi[(ent >> 2) - 1] >> (2 * (ent & 3))) & 3;
    int size = (hb & 2) ? 16 : 8;
    int x = o[0] | ((hb & 1) << 8); if (x > 255) x -= 512;
    if (x <= -size) continue;
    battleFxDrawOam(fb, h, x, o[1], o[2], o[3], size);
  }
}

// ---- Combatant pass, in the ROM's OAM order (battleObjOrder = CF/E83F's Y sort) ----
// One walk over the sorted list, front-first, painted back-first (the compositor puts the last blit on top; the SNES
// puts the lowest OAM index on top). Every per-combatant layer is offered each combatant in turn and filters itself on
// BATTLE_ZSKIP, so PCs and enemies interleave by screen Y. Inside one iteration the layers of the same combatant keep
// their order (stance -> entrance -> idle -> swing -> victory).
// CF/FE28 `LDA $9FF7,X / BNE skip`: a combatant whose hide flag is set builds no OAM at all (the run-off program's
// CD/2A8B increments the eight enemy flags). Read in a live fight only (the boot wipe CF/FB92 has zeroed a seed's
// leftovers there; the static WRAM render has no such wipe). The first frame an object drops is traced (CT_BATTLE_TRACE).
static int battleHiddenObj(const uint8_t* mem, const CtBattleHost* h, int cmb) {
  static uint8_t hidPrev[11];
  if (!mem || !h || !h->mvInited || cmb < 0 || cmb >= 11) return 0;
  if (!mem[0x9FF7 + cmb]) { hidPrev[cmb] = 0; return 0; }
  if (!hidPrev[cmb] && getenv("CT_BATTLE_TRACE")) fprintf(stderr, "battle-hidden f%d cmb=%d 9FF7=%02X\n", h->frames, cmb, mem[0x9FF7 + cmb]);
  hidPrev[cmb] = 1;
  return 1;
}
// The ground shadow, CF/EA8A: `LDA $A5CC,X / BEQ none / LDA $9FEB,X / BNE none` (X = combatant + 0x0C, so $A5D8 and
// $9FF7 per combatant), then one large OAM entry at ($1D0C - 8, $1D23 - 4) (the bare foot, no $A4AF), name $02,
// attribute $A5E3 | $9F46. The script's `D0` sets the byte and `D1` clears it (battle.c). Its OAM slots come after
// every combatant's cells, so the shadows lie beneath every sprite; between themselves the later slot is the lower,
// the front combatant's, drawn first here.
// Not derived: OBJ palettes other than 1 (FF:9E0A, colours 13-15); with another (CD/1B90's `EOR #08`) nothing is drawn.
static void battleShadowRender(uint8_t* fb, const uint8_t* mem, const CtBattleHost* h, int cmb) {
  if (!fb || !mem || !h || !h->mvInited || cmb < 0 || cmb >= 11 || !h->ascShadow[cmb]) return;
  if (mem[0x9FF7 + cmb]) return;                                         // CF/EA8F
  // The attribute's palette: `$A5E3 | $9F46`, 1 from the boot (CC/E37D `$9F46` = 02) -- and 5 while CD/1B8B's `EOR #08`
  // holds bit 3 of `$9F46`. MEASURED on the rule's cartridge, playthrough leg 95 (Magus's fight, action `$9877` 9F): OAM 20,
  // Magus's shadow (`$A5DB` 01), is tile 002 at (120,124) attribute 3A, its pixels palette 5's colour 15 (CGRAM DF,
  // (5,5,5)) on f14400 and through the holes of his robe on f17100; the port drew the shadow in palette 1 only and left it
  // out (58 px / 3 px). Palette 1 is FF:9E0A's tail as before; another is read from the page the NMI uploaded.
  // The attribute is the one the compose wrote, as the cells' (h->shadowAttrShown): program op C9 flips `$9F46` bit 3 on
  // one frame and E1 swaps the palette rows 1-3 / 5-7 on the next, after that frame's compose and before its upload --
  // read live, the shadow was a frame ahead of its colours. MEASURED on the rule's cartridge, a Lavos replica fight
  // (the end's leg, f1198-f1200): `$9F46` 0A from f1199 (CD/1B93), the page's `$23BE` 14A5 from f1200 (D1/E72E), OAM 16
  // attribute 32 on f1199 and 3A on f1200; the port drew 3A with the unswapped row for a frame (36 px).
  const int sattr = h->shadowAttrShown;
  const int spal = (sattr >> 1) & 7;
  uint16_t palw[16];
  if (spal == 1) { if (!CtBattleObjPal1Tail(palw)) return; }
  else for (int i = 0; i < 16; i++) { int c = (128 + spal * 16 + i) * 2; palw[i] = (uint16_t)(h->fxCgram[c] | (h->fxCgram[c + 1] << 8)); }
  static uint8_t win[0x12][32];
  static const int name[4] = { 0x00, 0x01, 0x10, 0x11 };                 // VRAM $02 $03 $12 $13, rebased
  for (int q = 0; q < 4; q++) { const uint8_t* s = CtBattleShadowTile(q); if (!s) return; memcpy(win[name[q]], s, 32); }
  int ox = ((BT_LIVEX(h, cmb) & 0xFF) - 8) & 0xFF, oy = ((BT_LIVEY(h, cmb) & 0xFF) - 4) & 0xFF;   // CF/EA97-EAA5
  { int keep = g_bObjPalCur; g_bObjPalCur = spal;                       // its attribute's palette (1)
    int keepPr = g_bObjSubPrio; if (g_bObjPrioMask) g_bObjSubPrio = (sattr >> 4) & 3;   // ...and priority
    battleBlitCell(fb, win, 0x12, 0, ox, oy, palw, 0, 0);
    g_bObjPalCur = keep; g_bObjSubPrio = keepPr; }
  // CT_BATTLE_ASCTRACE: the shadow's OAM (X,Y) on every frame it moves, comparable with the oracle's $0700 mirror entry
  if (getenv("CT_BATTLE_ASCTRACE")) {
    static int lastO[11] = { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };
    if (lastO[cmb] != (ox << 8 | oy)) { lastO[cmb] = ox << 8 | oy;
      fprintf(stderr, "battleshadow f%d cmb%d oam=%02X %02X 02 %02X\n", h->frames, cmb, ox, oy, sattr & 0xFF); }
  }
}
// The OBJ palette a combatant's cells carry: CF/EB1E `$37 = $9930,X | $99A9,X` (X = cmb + $0C), whose palette field is
// $993C + cmb's -- the byte ops C9 / 69 / 6A rewrite -- as the compose read it (h->objPalShown); a seed render, the seed's.
static int battleCmbObjPal(const uint8_t* mem, const CtBattleHost* h, int cmb) {
  if (cmb < 0 || cmb >= 11) return -1;
  int a = (h && h->mvInited) ? h->objPalShown[cmb] : (mem ? mem[0x993C + cmb] : 0);
  return (a >> 1) & 7;
}
// (the frames between, a mod: while the battle's picture records its owners -- g_mot -- each combatant's pixels are an
//  object of it, keyed by the combatant and placed at its live foot, so they move between two frames as it does)
static int battleMotOwn(const CtBattleHost* h, int c) {
  if (!g_mot) return CT_MOT_FIXED;
  int x = (h && h->mvInited && c >= 0 && c < 11) ? BT_LIVEX(h, c) : 0, y = (h && h->mvInited && c >= 0 && c < 11) ? BT_LIVEY(h, c) : 0;
  return CtMotSprite(g_mot, 0x30000 + c, x, y);
}
// A combatant's number inside the walk: its pixels carry its own attribute's priority (31 / 39: OBJ priority 3), not its
// combatant's cells'.
static void battleFxPopupEntry(uint8_t* fb, const CtBattleHost* h, int cmb, uint8_t* prevFb) {
  if (g_bObjPrioMask) memcpy(prevFb, fb, (size_t)CAMW * CAMH * 3);
  const int keepPr = g_bObjSubPrio, keepPal = g_bObjPalCur, keepOwn = g_motOwn;
  if (g_bObjPrioMask) g_bObjSubPrio = 3;
  battleFxPopupRender(fb, h, cmb);
  g_bObjSubPrio = keepPr; g_bObjPalCur = keepPal; g_motOwn = keepOwn;
  if (g_bObjPrioMask)
    for (int p = 0; p < CAMW * CAMH; p++)
      if (memcmp(prevFb + p * 3, fb + p * 3, 3)) g_bObjPrioMask[p] = 3;
}
// A combatant's ground shadow inside the walk. CF/EA8A is the LAST thing of a combatant's entry (CF/E906, after its
// cells): one OAM entry behind its own combatant and in front of every entry after it -- and an OBJ like any other to
// the screens: its attribute `$A5E3 | $9F46` carries the fight's OBJ priority, so with priority 3 it is in front of the
// arena's BG1 / BG2 priority tiles (the foreground pass below reads g_bObjPrioMask). MEASURED on the rule's cartridge:
// GATO's won fight f458, the OAM is Crono's cells 4-7, his shadow 8 (tile 002 at (126,136)), Marle's cells 12-15, a
// number's row 16-19, GATO's 20-31; playthrough leg 95 f15000 (Magus's fight, `$A5E3` 30; his script's D0 sets `$A5DB`
// on row f14190 and nothing clears it), Magus's cells 16-19 and his shadow 20, tile 002 at (112,107) attribute 32 -- on
// the floor's priority tiles. The port laid every shadow beneath every combatant and left its pixels unmarked: the
// foreground pass painted the floor over Magus's (42 px on every picture of the fight from there).
static void battleShadowEntry(uint8_t* fb, const uint8_t* mem, const CtBattleHost* h, int cmb, uint8_t* prevFb) {
  if (!mem || !h || cmb < 0 || cmb >= 11 || !h->ascShadow[cmb]) return;
  if (g_bObjPrioMask) memcpy(prevFb, fb, (size_t)CAMW * CAMH * 3);
  const int keepOwn = g_motOwn;
  g_motOwn = battleMotOwn(h, cmb);
  battleShadowRender(fb, mem, h, cmb);
  g_motOwn = keepOwn;
  if (g_bObjPrioMask) {
    const uint8_t pr = (uint8_t)(((mem[0xA5E3] | mem[0x9F46]) >> 4) & 3);
    for (int p = 0; p < CAMW * CAMH; p++)
      if (memcmp(prevFb + p * 3, fb + p * 3, 3)) g_bObjPrioMask[p] = pr;
  }
}
void battleCombatantsRender(uint8_t* fb, const uint8_t* mem, const CtBattleHost* h) {
  int ord[22], n = battleObjOrder(mem, h, ord);
  int front = 0;                                        // combatants whose cells the FE entry draws
  for (int i = 0; i < n; i++) if (!(ord[i] & 0x40)) front |= 1 << ord[i];
  // CT_BATTLE_ZTRACE: the sorted list, printed whenever it changes -- `cmb(Y)` front-first, i.e. the
  // oracle's OAM block order read off its 4-sprite blocks (idx 4-7, 8-11, ... = list[0], [1]...).
  if (getenv("CT_BATTLE_ZTRACE")) {
    static char last[128]; char cur[128]; int p = 0;
    for (int i = 0; i < n && p < 100; i++) {
      int c = ord[i] & 0x1F;
      int y = (h && h->mvInited) ? (BT_LIVEY(h, c) & 0xFF) : (mem ? mem[0x1D23 + c] : 0);
      if (ord[i] & 0x40) p += snprintf(cur + p, sizeof cur - (size_t)p, "%s%d(%d)", i ? " " : "", c, y);
      else               p += snprintf(cur + p, sizeof cur - (size_t)p, "%s%d(front)", i ? " " : "", c);
    }
    if (strcmp(cur, last)) { snprintf(last, sizeof last, "%s", cur);
      fprintf(stderr, "zorder f%d: %s\n", h ? h->frames : -1, cur); }
  }
  static uint8_t prevFb[CAMW * CAMH * 3];
  g_bTrailMode = 2;                                   // (the copies: each entry's own pass, below)
  for (int i = n - 1; i >= 0; i--) {                  // back-to-front
    g_bDrawOnly = ord[i] & 0x1F;
    // CF/E909 -> CF/E92C, the afterimage's copies: after the shadow in OAM, so painted first (battleEnemyTrail's note),
    // in the combatant's own (Y-sorted) entry -- a front combatant's too, whose cells the FE entry drew at the list's
    // head (CF/E8C2 BMI -> CF/E906: the shadow and the copies) -- and not for a hidden combatant (CF/E9CB).
    if ((ord[i] & 0x40) && !battleHiddenObj(mem, h, g_bDrawOnly)) {
      const int keepPr = g_bObjSubPrio, keepPal = g_bObjPalCur, keepOwn = g_motOwn;
      g_motOwn = battleMotOwn(h, g_bDrawOnly);
      g_bObjSubPrio = (g_bObjPrioMask && mem) ? battleCmbObjPrio(mem, g_bDrawOnly) : -1;
      g_bObjPalCur = battleCmbObjPal(mem, h, g_bDrawOnly);
      g_bTrailMode = 1; battleEnemyGenRender(fb, mem, h); battleStanceRender(fb, mem, h); g_bTrailMode = 2;
      g_bObjSubPrio = keepPr; g_bObjPalCur = keepPal; g_motOwn = keepOwn;
    }
    if (ord[i] & 0x40) battleShadowEntry(fb, mem, h, g_bDrawOnly, prevFb);   // CF/E906 JSR CF/EA8A: the entry's last OAM
                                                                             //   (the FE entry has none: FE904 BRA)
    if ((ord[i] & 0x40) && (front & (1 << g_bDrawOnly))) continue;   // FE8C2 BMI: its cells are the FE entry's
    const int pop =h && g_bDrawOnly < CT_BATTLE_FX_POOL && h->popups[g_bDrawOnly].active && !g_bNoPopups;
    // A HIDDEN combatant (`$9FF7,X`, op 29) loses its CELLS only: the compose's entry CF/E8D4 runs CF/EDB8 (the effect
    // objects in front), CF/EAC5 (the cells, whose CF/EAD7 `LDA $9FEB,X / BEQ / RTS` with X = cmb + $0C is the only
    // hidden gate of the three) and CF/EDF7 (the objects behind); the shadow (CF/EA8F) and the afterimage (CF/E9CB) read it
    // too. MEASURED on the rule's cartridge, playthrough leg 127 (the Golem Boss's exit from the wing): op 29 hides the
    // boss (`$9FFA` = 01 from f17159) and its attached object 0 (`$A3DF..E2` = 00 00 00 80, `$A1D8` = 01) draws its smoke
    // cloud through f17173 (817 / 451 px the port lacked, which skipped the hidden combatant's whole entry). (The CF/FE28
    // read the old comment cited is the removal routine's palette part, not the compose.)
    const int hidden = battleHiddenObj(mem, h, g_bDrawOnly);
    g_motOwn = battleMotOwn(h, g_bDrawOnly);
    g_bObjSubPrio = (g_bObjPrioMask && mem)                // its cells' OBJ priority (below), for the screens' math
                  ? battleCmbObjPrio(mem, g_bDrawOnly) : -1;
    g_bObjPalCur = battleCmbObjPal(mem, h, g_bDrawOnly);  // its cells' palette (an effect object's own: battleFxDrawOam)
    battleFxObjRender(fb, h, g_bDrawOnly, 0x40);     // CF/EDF7: the effect objects drawn after it (behind)
    // (the pixels the CELLS change take the cells' priority below; an effect object's take its own attribute's, CF/EF66
    //  `($4503 & CF) | $AB5F`, in battleFxDrawOam. MEASURED on the rule's cartridge, playthrough leg 125 (Byte's fight,
    //  f750): the smoke cloud, OAM 12-23 attribute 30, in front of the floor's priority tiles; marked with its
    //  combatant's priority 2 the port's floor took the cloud's lower rows, 351 px.)
    if (g_bObjPrioMask) memcpy(prevFb, fb, sizeof prevFb);
    if (!hidden) {
    battleGatoRender(fb, mem, h);                     // GATO idle bob/claw-swap or rear-up attack
    battleEnemyGenRender(fb, mem, h);                 // every other staged enemy id: ROM idle window
    battleDissolveRender(fb, mem, h);                 // dying-enemy corpse (dither+pal4)
    battleStanceRender(fb, mem, h);                   // PC stance: the published pose $9907 at the live foot
    // An enemy's status icon: CF/EE2C runs for every combatant whose icon is armed, at its live foot ($1D0C/$1D23).
    if (g_bDrawOnly >= 3 && g_bDrawOnly <= 10 && h && h->mvInited)
      battleStatusIconRender(fb, mem, h, g_bDrawOnly, BT_LIVEX(h, g_bDrawOnly), BT_LIVEY(h, g_bDrawOnly));
    battleAttackRender(fb, mem, h);                   // Crono swing pose
    battleMarleAttackRender(fb, mem, h);              // Marle crossbow pose (her shot's sparks: the effect objects)
    }
    // The cells' OBJ priority: CF/EB1E `$37 = $9930,X | $99A9,X` with X = cmb + $0C, i.e. $99B5 + cmb -- CC/E3F9's
    // default ($A5E3 for all eleven) or what the anim-script ops C1/7555 / C1/7595 set for the role. Painted back to
    // front, the pixels this combatant's cells changed are the ones they win (the lowest OAM index is in front).
    if (g_bObjPrioMask && mem) {
      uint8_t pr = (uint8_t)battleCmbObjPrio(mem, g_bDrawOnly);
      for (int p = 0; p < CAMW * CAMH; p++)
        if (memcmp(prevFb + p * 3, fb + p * 3, 3)) g_bObjPrioMask[p] = pr;
    }
    battleFxObjRender(fb, h, g_bDrawOnly, 0x80);     // CF/EDB8: the effect objects drawn before it (in front)
    if (pop) battleFxPopupEntry(fb, h, g_bDrawOnly, prevFb);   // CF/EE9F: its number, the entry's first OAM (in front of its cells)
  }
  g_bDrawOnly = -1; g_bTrailMode = 0;
  g_bObjPalCur = -1;
  g_bObjSubPrio = -1;
  g_motOwn = CT_MOT_FIXED;
}

// The selection bracket (disasm/notes/battle_bracket.md). The picture is OAM entries 0-3 as the menu-sprite rebuild
// last wrote them (C1/1115 via C1/1153, battle.c CtBattleBracketBuild), shipped by the next NMI: four large sprites of
// the boot's UI tiles 06/07/16/17 (D1/5EC2, D1/5F02, CtBattleUiObjTile) at the chooser's live foot + CC:F604's
// (-12,-36) (-4,-36) (-12,-12) (-4,-12), flipped by attribute bits 6/7, coloured by the OBJ palette in their attribute
// from the uploaded CGRAM (colour 14 is the pulse CF/E5AA writes from D1:5980, 13 and 15 the boot's FF:9E0A). A live
// battle draws the host's latch (it moves when the rebuild runs, not when the foot does); the WRAM render host rebuilds
// from the seed's own $95D5, feet and CGRAM page.
void battleBracketRender(uint8_t* fb, const uint8_t* mem, const CtBattleHost* h) {
  if (!fb || !mem || !h) return;
  CtBattleOamEntry e[4];
  int on;
  if (h->mvInited) {
    on = h->brkOnShown;
    for (int k = 0; k < 4; k++) { e[k].x = h->brkOamShown[k].x; e[k].y = h->brkOamShown[k].y;
                                  e[k].name = h->brkOamShown[k].name; e[k].attr = h->brkOamShown[k].attr; }
  } else on = CtBattleBracketBuild(h, mem, e);
  if (!on) return;
  // Entry 0 over 1 over 2 over 3: painted back to front, as the hand below, so the line limits' list (battleObjCellLimits)
  // sees entry 0 as OAM's first. MEASURED on the rule's cartridge, playthrough leg 63 f25199-f25200 (line 83: 36 slivers,
  // two over): entry 0 (the foot + (-12,-36)) loses its slivers there; the port, painting 0 first, dropped entry 3's (6 px).
  for (int k = 3; k >= 0; k--) {
    static uint8_t win[0x12][32];
    static const int sub[4] = { 0x00, 0x01, 0x10, 0x11 };
    int ok = 1;
    for (int q = 0; q < 4; q++) {
      const uint8_t* t = CtBattleUiObjTile(e[k].name + sub[q]);
      if (!t) { ok = 0; break; }
      memcpy(win[sub[q]], t, 32);
    }
    if (!ok) continue;                                   // a name outside the boot's upload: not derived, not drawn
    int pal = (e[k].attr >> 1) & 7;
    uint16_t palw[16];
    for (int i = 0; i < 16; i++) {
      int c = (128 + 16 * pal + i) * 2;
      palw[i] = (uint16_t)(h->fxCgram[c] | (h->fxCgram[c + 1] << 8));
    }
    g_bObjPalCur = pal;                                  // the entry's palette (the sprites' colour math)
    g_bObjSubPrio = h->mvInited ? (e[k].attr >> 4) & 3 : -1;   // ...and its priority (a live fight's screens)
    battleBlitCell(fb, win, 0x12, 0, e[k].x, e[k].y, palw, (e[k].attr >> 6) & 1, (e[k].attr >> 7) & 1);
    g_bObjPalCur = -1; g_bObjSubPrio = -1;
  }
}

// Battle target cursor (disasm/notes/battle_multitarget_cursor.md). The hand is four OAM sprites (shadow entries 0-3 of
// $7E0700/$7E0900), all tile 0x000, attr 0x32 (pal1, prio 3), 16x16, built by C1/1979 and dispatched by C1/17DD while
// $9609 != 0:
//  (a) Origin: for the actor index A in the highlight table $A62D, OAM.x = ($1D0C,A + $9708,A - 0x10) & 0xFF and
//      OAM.y = ($1D23,A + $9713,A) & 0xFF (C1/19C0-19D4 single / C1/1ABA-1ACE multi). $1D0C/$1D23 = mvLiveX/mvLiveY;
//      $9708/$9713 = CtBattleCursorOfs (PC (0,-16) from CC/E3C7+E3CA; enemy = the E4/F604+id*10 record).
//  (b) The set: $A62D holds the whole hit set when the group handler set $960C = 0x80 (the AoE/all groups, C1/207E),
//      otherwise only the cursor entry (C1/208D): CtBattleHitSet($960D & 0x7F).
//  (c) The blink: sprite 0 is always $A62D[0] (the primary, C1/1A7B); sprites 1-3 are a 3-entry page window whose
//      start $960B toggles 0 <-> 3 on every multi-arm rebuild (C1/1AA2-1AF8), requested every 4th battle frame
//      (CF/E73B: INC $9931 / AND #03 / BNE / INC $993A), so the secondary hands blink 4 frames on / 4 off.
// The picture is OAM entries 0-3 as the menu pass's C1/17DD last placed them and the next NMI shipped them, like the
// bracket's (battle.c battleMenuPassTail -> h->handOam / handVis, battleNmiHead -> handOamShown / handVisShown): the
// hand appears a frame after the pass that opens the select and stays until a pass parks it (C1/1AFE) or the bracket
// takes the entries back (C1/1115), not on the live $9609 / $95D5.
void battleTargetCursorRender(uint8_t* fb, const uint8_t* mem, CtBattleHost* h) {
  if (!fb || !mem || !h || !h->mvInited || !h->handVisShown) return;
  // The hand's attribute is 32 (C1/19D8 / C1/1AD2 `LDA #32 / STA $0703,X`): OBJ palette 1, colours 13-15 only (the
  // bracket's three), so its middle band pulses with CF/E5AA's $A4EF grey; they are read from the uploaded CGRAM.
  // The palette is the shipped attribute's (bits 1-3): CF/E6AA's per-pass `AND #F1 / ORA $9F46` turns it to palette 5
  // while `$9F46` bit 3 is set (battle.c, the bank-CF pass).
  if (g_bCellMode != 1 && getenv("CT_BATTLE_HANDTRACE"))     // each shown sprite's OAM x/y, the oracle's $0700+d*4 / $0701+d*4
    for (int d = 0; d < 4; d++)
      if ((h->handVisShown >> d) & 1)
        printf("battlehand: sprite%d cmb=%d oam=%02X,%02X grp=%02X a62d=%02X%02X%02X page=%d\n", d, h->handOamShown[d].cmb,
               h->handOamShown[d].x, h->handOamShown[d].y, mem[0x960D], mem[0xA62D], mem[0xA62E], mem[0xA62F],
               h->handPageShown == 0xFF ? -1 : h->handPageShown);
  // The entry's palette is its attribute's (the sprites' colour math): 32 = OBJ palette 1, 3A = palette 5 (CF/E6AA).
  // ...and OBJ priority 3, the attribute's bits 4-5, for the screens' math like every battle sprite (the bracket above):
  // under a room whose BG3 has the colour math the hand is the SUB pixel of BG3's priority tiles. MEASURED on the rule's
  // cartridge, playthrough leg 65 (Denadoro, TM 11101 / TS 11001, half-add; fights from the states cut on f30300 and
  // f36900): at (192,88) on f37621-f37638 the layers are OBJ FFFFFF, BG3 313939 and the picture 949C9C -- BG3 + the hand,
  // halved. The port drew the hand opaque (FFFFFF): 131-138 px on every picture of a target select (f32988-f33005,
  // f37621-f37638). Found by a triage subagent, confirmed here.
  for (int d = 3; d >= 0; d--) {                            // entry 0 over 1 over 2 over 3 (the lower OAM index in front)
    if (!((h->handVisShown >> d) & 1)) continue;
    int attr = h->handOamShown[d].attr, pal = (attr >> 1) & 7;
    uint16_t palw[16];
    for (int i = 0; i < 16; i++)
      palw[i] = (uint16_t)(h->fxCgram[(128 + 16 * pal + i) * 2] | (h->fxCgram[(128 + 16 * pal + i) * 2 + 1] << 8));
    g_bObjPalCur = pal;
    g_bObjSubPrio = (attr >> 4) & 3;                        // (THE HAND UNDER THE MIST)
    int ax = h->handOamShown[d].x, ay = h->handOamShown[d].y;
    if (!battleObjCellBegin(ax, ay, 16)) continue;
    for (int cy = 0; cy < 2; cy++)
      for (int cx = 0; cx < 2; cx++) {
        int ti = 0x000 + cx + 0x10 * cy;                   // tile 0x000 quad: 0x00,0x01,0x10,0x11
        const uint8_t* tt = CtBattleUiObjTile(ti);         // the boot's own upload (CC/E22E: FF:9CF0 / FF:9D30)
        if (!tt) continue;
        for (int yy = 0; yy < 8; yy++) {
          int p0 = tt[yy*2], p1 = tt[yy*2+1], p2 = tt[16+yy*2], p3 = tt[16+yy*2+1];
          for (int xx = 0; xx < 8; xx++) {
            int b = 7 - xx;
            int v = ((p0>>b)&1) | (((p1>>b)&1)<<1) | (((p2>>b)&1)<<2) | (((p3>>b)&1)<<3);
            if (v == 0) continue;                          // CGRAM index 0 = transparent
            uint16_t w = palw[v];
            plot(fb, ax + cx*8 + xx, ay + cy*8 + yy,
                 ((w&31)<<3)|((w&31)>>2),
                 (((w>>5)&31)<<3)|(((w>>5)&31)>>2),
                 (((w>>10)&31)<<3)|(((w>>10)&31)>>2));
          }
        }
      }
    battleObjCellEnd();
  }
  g_bObjPalCur = -1; g_bObjSubPrio = -1;
}

