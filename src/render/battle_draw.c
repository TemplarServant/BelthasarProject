// battle_draw.c - draws what a fight puts on the screen that is no figure: the HUD strip, the message window, the results
// box and the run-off's mosaic, over the picture the host's compositor made (field_canvas.h).
#include "rom_tables.h"
#include "battle_ram.h"
#include "romview.h"
#include "battle_draw.h"
#include "fight_figures.h"
#include "fight_figures_priv.h"
#include "marks8.h"

// ---- Battle HUD strip ----
// Drawn over the composed field at renderY CT_BHUD_Y0..+CT_BHUD_H from the strip's VRAM image (battle.c
// CtBattleStripVram): the tilemap at word $7800 as the NMI last uploaded it. BG1 is the opaque window chrome, BG3 the
// text on top. disasm/notes/battle_hud_render.md, battle_hud_upload_pipeline.md.
static int g_bhudStripDy;         // the strip's Y origin (0 = the bottom layout, -152 = top), set by battleHudRenderStrip
char g_bhudShotBand[32];   // the iris band measured on the live compose (CT_BATTLESHOT_FIELD)
// ASCII -> CT textcode: the inverse of battle_art.c's ctChar() (battle_boot.md Section 4):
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
// The band is read from the table HDMA channel 0 reads, $7E:C867: the entry that points at the strip's block $BE9B
// and lies inside the strip's own rows (the message window's second $BE9B entry sits on the opposite side). The
// entry's first line is the fb row `acc`. Returns 0 when no entry points at $BE9B.
static int ctBattleHudBand(const uint8_t* mem, int* top, int* lines) {
  int acc = 0;
  int y0 = CT_BHUD_Y0 + (battleWindowsBottom(mem) ? 0 : (CT_BHUD_Y0_TOP - CT_BHUD_Y0));
  for (int a = BR_HDMA_TABLES; a + 2 < BR_HDMA_TABLES + 3 * 10; a += 3) {           // the 0x1E bytes CE/EE6E's MVN copies
    int c = mem[a];
    if (!c) break;                                                  // the table's end
    int n = (c & 0x80) ? ((c & 0x7F) ? (c & 0x7F) : 0x80) : c;      // bit 7 = repeat mode; the count is bits 0..6
    if ((mem[a + 1] | (mem[a + 2] << 8)) == BR_BAND_MAP_BASES && acc < y0 + CT_BHUD_H && acc + n > y0) {
      *top = acc; *lines = n; return 1;
    }
    acc += n;
  }
  return 0;
}
static void battleHudRenderStrip(uint8_t* fb, const uint8_t* mem, const uint8_t* vram, int marks) {
  if (!mem || !vram || !menuFont) return;
  // ---- Strip origin (disasm/notes/battle_hud_strip_position.md) ----
  // CF/FB86 `LDA $2989 / AND #02 / LSR A / STA $EC`, latched into $CA22 (D1/F1DF): 1 -> renderY 160..207, 0 -> 8..55.
  // Y flips it (CD/092F); the strip is only translated.
  int bottom = battleWindowsBottom(mem);
  g_bhudStripDy = bottom ? 0 : (CT_BHUD_Y0_TOP - CT_BHUD_Y0);
  // 1. BG1, the frame rows 16..21 of the tilemap at $7800 as the NMI last uploaded them (CF/E384 `$99E2`; the boot's
  //    CC/E1B0). The tiles are the field window's (F0..FF and 3FC..3FF of the $1000 char base, palette 0), coloured
  //    from the live page $2200, then channel 5's colour math ($C948). disasm/notes/battle_hud_render.md.
  long romLen = 0; const uint8_t* rom = CtBattleRom(&romLen);
  const uint8_t* winTiles = CtRomPtr(rom, romLen, ROM_WINDOW_TILES + (long)(mem[BR_CONFIG_CURSOR_MEMORY] & 7) * 0x280, 0x280);   // C0/6E5C's source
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
        int cw = mem[BR_CGRAM_LIVE + ci * 2] | (mem[BR_CGRAM_LIVE + 1 + ci * 2] << 8);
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
  // 2. BG3, the text rows of the same tilemap (CF/E338's upload). Per strip line the HDMA's BG3 scroll record, 4 bytes
  //    from $BEAB (top strip) or $BF6B (bottom), picks the line; only words with the priority bit (13) show, the others
  //    lie under BG1's opaque window ($2105 bit 3). disasm/notes/battle_hud_render.md.
  int tbl = bottom ? BR_BAND_BOTTOM_TEXT_SCROLL_REC : BR_BAND_TOP_TEXT_SCROLL_REC, last = -1;
  uint8_t own[16]; const uint8_t* accent = NULL;                          // (a pack's letter with its accent: marks8.h)
  for (int ry = 0; ry < CT_BHUD_H; ry++) {
    int y = CT_BHUD_Y0 + g_bhudStripDy + ry;
    if (y < 0 || y >= CAMH) continue;
    int rec = BR_SCROLL_X(tbl, ry);
    int hofs = (mem[rec] | (mem[rec + 1] << 8)) & 0x3FF, vofs = (mem[rec + 2] | (mem[rec + 3] << 8)) & 0x3FF;
    int line = (y + 1 + vofs) & 0xFF, row = line >> 3, fine = line & 7;
    if (row * 0x40 + 0x40 > CT_BSTRIP_TEXT_SIZE) continue;               // (the image holds rows 0..8)
    for (int x = 0; x < CAMW; x++) {
      int bx = (x + hofs) & 0xFF, a = row * 0x40 + (bx >> 3) * 2;
      uint16_t w = (uint16_t)(vram[a] | (vram[a + 1] << 8));
      int tile = w & 0x3FF;
      if (!(w & 0x2000) || tile < 0x100 || (tile >= CT_MARK_TILES && !marks)) continue;
      if (tile >= CT_MARK_TILES && tile != last) { accent = CtMarkTile(menuFont, tile, own); last = tile; }
      const uint8_t* g = tile >= CT_MARK_TILES ? accent : menuFont + (tile - 0x100) * 16;
      int fy = (w & 0x8000) ? 7 - fine : fine, px = bx & 7, bit = (w & 0x4000) ? px : 7 - px;
      int v = ((g[fy * 2] >> bit) & 1) | (((g[fy * 2 + 1] >> bit) & 1) << 1);
      if (!v) continue;
      // The colour: BG3's 2bpp palette the word names (2 = 29xx white, 3 = 2Dxx grey), CGRAM (pal * 4 + v) of the live
      // page $2200 the battle NMI uploads, then channel 5's colour math where the record's CGADSUB enables BG3 (bit 2)
      // -- the same read as the message window's text below (battleMsgWindowDraw).
      int ci = ((w >> 10) & 7) * 4 + v, cw = mem[BR_CGRAM_LIVE + ci * 2] | (mem[BR_CGRAM_LIVE + 1 + ci * 2] << 8);
      uint8_t op = mathOp[ry], rgb[3];
      for (int c = 0; c < 3; c++) {
        int c5 = (cw >> (5 * c)) & 0x1F;
        if (op & 0x04) {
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
// The strip drawn through the iris band: the rows the band does not cover are restored (battle_hud_band_anim.md).
// `vram` is the strip's VRAM image (CtBattleStripVram of the live host); NULL for a WRAM-only fixture, whose image is
// what the NMI would upload from it (CtBattleStripVramSeed). `marks`: the image is a pack's, which has letters with accents.
void CtBattleHudRender(uint8_t* fb, const uint8_t* mem, const uint8_t* vram, int marks) {
  if (!mem) return;
  static uint8_t seed[CT_BSTRIP_VRAM_SIZE];
  if (!vram) { CtBattleStripVramSeed(mem, seed); vram = seed; }
  int top = 0, n = 0;
  if (!ctBattleHudBand(mem, &top, &n) || n <= 0) return;  // no strip entry installed: the strip is not on screen
  int y0 = CT_BHUD_Y0 + (battleWindowsBottom(mem) ? 0 : (CT_BHUD_Y0_TOP - CT_BHUD_Y0));   // same origin as the strip
  int r0 = top - y0, r1 = r0 + n - 1;                      // the band, in strip rows (the centred iris: [23-s, 24+s])
  for (int r = r0 < 0 ? 0 : r0; r <= r1 && r < CT_BHUD_H; r++)   // (the rows it draws, for the widescreen's assembly)
    if (y0 + r + g_fillBoxDy >= 0 && y0 + r + g_fillBoxDy < CAMH) g_bBoxRow[y0 + r + g_fillBoxDy] = 1;
  if (r0 <= 0 && r1 >= CT_BHUD_H - 1) { battleHudRenderStrip(fb, mem, vram, marks); return; }   // whole strip
  static uint8_t keep[CT_BHUD_H][256 * 3];
  for (int r = 0; r < CT_BHUD_H; r++)
    memcpy(keep[r], fb + ((size_t)(y0 + r) * CAMW) * 3, 256 * 3);
  battleHudRenderStrip(fb, mem, vram, marks);
  for (int r = 0; r < CT_BHUD_H; r++)
    if (r < r0 || r > r1)
      memcpy(fb + ((size_t)(y0 + r) * CAMW) * 3, keep[r], 256 * 3);
}
uint8_t g_bMosArenaSize[CAMH]; int16_t g_bMosArenaSrc[CAMH]; uint8_t g_bMosWideLast[CT_MOT_W * 3];
// The same for an arena drawn on the HUD band's rows (the mods: the widescreen's columns beside the HUD, the rows a
// lowered box leaves): the band reads its own shadow (no mosaic), so such a row goes on with the block grid of the
// arena row nearest it, towards the screen's middle first -- the rule of its scroll and its colour math.
void battleMosaicArenaRows(const uint8_t* band) {
  memcpy(g_bMosArenaSize, g_bMosSize, sizeof g_bMosArenaSize); memcpy(g_bMosArenaSrc, g_bMosSrc, sizeof g_bMosArenaSrc);
  for (int y = 0; y < CAMH; y++) {
    if (!band[y]) continue;
    int best = -1;
    for (int d = 1, dir = y < CAMH / 2 ? 1 : -1; d < CAMH && best < 0; d++) {
      const int a = y + dir * d, b = y - dir * d;
      if (a >= 0 && a < CAMH && !band[a]) best = a;
      else if (b >= 0 && b < CAMH && !band[b]) best = b;
    }
    if (best < 0 || g_bMosSize[best] <= 1) continue;
    const int sz = g_bMosSize[best], v = y - g_bMosSrc[best];
    g_bMosArenaSize[y] = (uint8_t)sz; g_bMosArenaSrc[y] = (int16_t)(y - ((v % sz) + sz) % sz);
  }
}
// The fight's sprites and strip as the NMI uploaded them, a frame after they were computed: the compose's OAM mirror
// (battle_nmi.c CtBattleOamShown) and the strip's posted image (CF/E334-E3C0: g_bStripShown). The registers HDMA feeds
// from the line-64 shadows are read in the frame itself. disasm/notes/battle_picture_lags.md.
CtBattleHost g_bOamHost; uint8_t g_bStripShown[sizeof ((CtBattleHost*)0)->stripVram]; int g_bStripOn;
// ...and on the `n` lines a held picture (a mod: fieldBattleCompose's bRaise) shows above the SNES's line 0: the same grid.
void battleMosaicTop(uint8_t* top, int n, int W, int vx) {
  const int sz = g_bMosArenaSize[0];
  for (int r = n - 1; r >= 0 && sz > 1; r--) {                     // (upwards: a block's first line is read before it is written)
    const int v = r - n - g_bMosArenaSrc[0], s = r - ((v % sz) + sz) % sz;
    const uint8_t* q = top + (size_t)(s < 0 ? 0 : s) * W * 3;
    for (int x = 0; x < W; x++) {
      const int o = x - (((x - vx) % sz) + sz) % sz;
      memmove(top + ((size_t)r * W + x) * 3, q + (size_t)(o < 0 ? 0 : o) * 3, 3);
    }
  }
}
void battleMosaicApply(uint8_t* fb, int W, int vx, const uint8_t* above, uint8_t* pre, const uint8_t* size, const int16_t* src) {
  memcpy(pre, fb, (size_t)W * CAMH * 3);
  for (int y = 0; y < CAMH; y++) {
    int sz = size[y];
    if (sz <= 1) continue;
    const uint8_t* srow = src[y] >= 0 ? pre + (size_t)src[y] * W * 3 : above ? above : pre;
    for (int x = 0; x < W; x++) {
      int v = x - vx, o = v - ((v % sz) + sz) % sz + vx;           // ppu.c:424 `lx -= lx % mosaicSize`
      if (o < 0) o = 0;
      memcpy(fb + ((size_t)y * W + x) * 3, srow + (size_t)o * 3, 3);
    }
  }
}
// Cyclone's screen darken is the script's `80 02 F0` / `80 12 F0`: two objslot fade records on CGRAM $10-$7F (battle.c
// battleFxPalStage), drawn through the live page (the arena baked with the battle's CGRAM), as the run-off's fade and
// X-Strike's `80 02 C0`.

// The song's spotlight is the arena's own colour math (CtBattleFxLayerCompose).
// The battle's message window (disasm/notes/battle_message_window.md): 24 lines of the band preset with BG1 and BG3
// reading the tilemap at VRAM $7800 -- BG1 at ch1's record $CA02 / $CA06 (the frame rows 28-30), BG3 at ch3's $CA0E /
// $CA12 (the text rows 24-27, the strip the text engine drew at $7E:B400). The rows are the boot's image
// (CC/E4FC-E563; battle.c CtBattleMsgWindowRows).
static uint16_t battleMsgWindowWord(int row, int col) {
  if (row < 24 || row >= 36) return 0;
  const uint8_t* b = CtBattleMsgWindowRows() + (row - 24) * 0x40 + (col & 31) * 2;
  return (uint16_t)(b[0] | (b[1] << 8));
}
static void battleMsgWindowDraw(uint8_t* fb, const uint8_t* mem, const uint8_t* tiles, int top) {
  long romLen = 0; const uint8_t* rom = CtBattleRom(&romLen);
  const uint8_t* frame = CtRomPtr(rom, romLen, ROM_WINDOW_TILES + (long)(mem[BR_CONFIG_CURSOR_MEMORY] & 7) * 0x280, 0x280);   // the Window Color's tiles
  int below = (top == CT_BRESULT_Y_BOTTOM);
  int r1 = below ? BR_MSG_BELOW_BG1_SCROLL : BR_MSG_ABOVE_BG1_SCROLL, r3 = below ? BR_MSG_BELOW_TEXT_SCROLL : BR_MSG_ABOVE_TEXT_SCROLL;
  int h1 = (mem[r1] | (mem[r1 + 1] << 8)) & 0x3FF, v1 = (mem[r1 + 2] | (mem[r1 + 3] << 8)) & 0x3FF;
  int h3 = (mem[r3] | (mem[r3 + 1] << 8)) & 0x3FF, v3 = (mem[r3 + 2] | (mem[r3 + 3] << 8)) & 0x3FF;
  uint8_t fix[3] = { 0, 0, 0 };
  for (int r = 0; r < CT_BRESULT_H; r++) {
    int y = top + r;
    const uint8_t* rec = mem + BR_MSG_WINDOW_RAMP_REC + 4 * r;
    uint8_t op = rec[1], cd = rec[2];
    if (cd & 0x20) fix[0] = cd & 0x1F;
    if (cd & 0x40) fix[1] = cd & 0x1F;
    if (cd & 0x80) fix[2] = cd & 0x1F;
    if (y < 0 || y >= CAMH) continue;
    int l1 = (y + 1 + v1) & 0xFF, l3 = (y + 1 + v3) & 0xFF;
    for (int x = 0; x < 256; x++) {
      int cw = mem[BR_CGRAM_LIVE] | (mem[BR_CGRAM_LIVE + 1] << 8), layer = 0x20;        // the backdrop
      { int bx = (x + h1) & 0xFF;
        uint16_t w = battleMsgWindowWord(l1 >> 3, bx >> 3);
        int t = w & 0x3FF, k = (t >= 0xF0 && t <= 0xFF) ? t - 0xF0 : (t >= 0x3FC) ? 16 + (t - 0x3FC) : -1;
        if (k >= 0 && frame) {
          int ty = (w & 0x8000) ? 7 - (l1 & 7) : (l1 & 7), bit = (w & 0x4000) ? (bx & 7) : 7 - (bx & 7);
          const uint8_t* g = frame + k * 32 + ty * 2;
          int p = ((g[0] >> bit) & 1) | (((g[1] >> bit) & 1) << 1) | (((g[16] >> bit) & 1) << 2) | (((g[17] >> bit) & 1) << 3);
          if (p) { int ci = ((w >> 10) & 7) * 16 + p; cw = mem[BR_CGRAM_LIVE + ci * 2] | (mem[BR_CGRAM_LIVE + 1 + ci * 2] << 8); layer = 0x01; }
        } }
      { int bx = (x + h3) & 0xFF;
        uint16_t w = battleMsgWindowWord(l3 >> 3, bx >> 3);
        int t = w & 0x3FF;
        const uint8_t* g = (t >= 0x100 && t < 0x120) ? tiles + (t - 0x100) * 16
                         : (t >= 0x130 && t < 0x150) ? tiles + 0x200 + (t - 0x130) * 16 : NULL;
        if ((w & 0x2000) && g) {
          int fy = (w & 0x8000) ? 7 - (l3 & 7) : (l3 & 7), bit = (w & 0x4000) ? (bx & 7) : 7 - (bx & 7);
          int v = ((g[fy * 2] >> bit) & 1) | (((g[fy * 2 + 1] >> bit) & 1) << 1);
          if (v) { int ci = ((w >> 10) & 7) * 4 + v; cw = mem[BR_CGRAM_LIVE + ci * 2] | (mem[BR_CGRAM_LIVE + 1 + ci * 2] << 8); layer = 0x04; }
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
// The window is up while its band preset is (`$CCEC = $10`), opposite the HUD strip: the preset's second $BE9B entry
// in $7E:C867, outside the strip's rows (ctBattleHudBand). Returns the entry's lines (0: no window on screen), *top
// its first row. disasm/notes/battle_message_window.md.
static int ctBattleMsgBand(const uint8_t* mem, int* top) {
  int acc = 0;
  int y0 = CT_BHUD_Y0 + (battleWindowsBottom(mem) ? 0 : (CT_BHUD_Y0_TOP - CT_BHUD_Y0));
  for (int a = BR_HDMA_TABLES; a + 2 < BR_HDMA_TABLES + 3 * 10; a += 3) {
    int c = mem[a];
    if (!c) break;
    int n = (c & 0x80) ? ((c & 0x7F) ? (c & 0x7F) : 0x80) : c;
    if ((mem[a + 1] | (mem[a + 2] << 8)) == BR_BAND_MAP_BASES && !(acc < y0 + CT_BHUD_H && acc + n > y0)) { *top = acc; return n; }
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
  if (!band && h->mem[BR_MSG_WINDOW_PRESET] != 0x10) {
    int vhold = (h->mem[BR_BATTLE_FLAGS] & 0x01) ? CT_BATTLE_VICTORY_CELEBRATE - CT_BATTLE_VICTORY_LADDER : CT_BATTLE_VICTORY_CELEBRATE;
    if (!h->victoryHold || h->victoryHold < vhold) return;
    if (h->resultLine < 0 || h->resultLine >= h->resultN) return;
    // CD/01FD `STZ $CCEC` closes the window between lines: phases 2/3 are the 16-frame post-close hold plus the next
    // line's build, and the screen has no box for those 19-20 frames.
    if (h->resultPhase < 0 || h->resultPhase >= 2) return;
  }
  int boxTop = battleWindowsBottom(h->mem) ? CT_BRESULT_Y_TOP : CT_BRESULT_Y_BOTTOM;
  if (band) boxTop = bandTop;
  for (int y = boxTop + g_fillBoxDy; y < boxTop + g_fillBoxDy + CT_BRESULT_H; y++) if (y >= 0 && y < CAMH) g_bBoxRow[y] = 1;
  // The text tiles: VRAM's copy where the fight's NMI keeps one (battle_nmi.c battleMsgStripUpload: a half a frame), else
  // the strip itself ($7E:B400-$B7FF is the two halves in VRAM's order) -- a host staged by hand.
  battleMsgWindowDraw(fb, h->mem, h->msgStripLive ? h->msgStripVram : h->mem + 0xB400, boxTop);
}
