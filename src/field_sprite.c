// The field's sprites (field_sprite.h): animation player, sprite plot, drawSprite and the OAM pass. Moved out of
// field.c unchanged (docs/ROADMAP.md D8).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "scene.h"
#include "assets.h"
#include "ct_vm.h"
#include "field_vm.h"
#include "move.h"
#include "collision.h"
#include "player.h"
#include "motion.h"
#include "audio.h"
#include "field_host.h"
#include "field_collide.h"
#include "field_window.h"
#include "field_hd.h"
#include "field_sprite.h"
#include "sheet.h"
#include "draw_list.h"
#include "battle_pieces.h"
#include "field_ram.h"
#include "battle_ram.h"
#include "obj_limits.h"   // the PPU's sprite limits of a line

// ---- Sprite animation: the packed CT_ASSET_SPRITEANIM blob is the full anim set ([nAnims u8] then per anim [n u8] +
// n x {U,D,L,R asm frame, delay}). animFrames() finds anim `ai` (falling back to 0 like the engine's get_anim); AnimPlay
// ticks playback like engine.py tick_anim: modes none (idle 0/walk 1 auto), loop, loopcount (freeze on the last frame
// when the loops run out), static. ----
const uint8_t* animFrames(const uint8_t* an, uint32_t al, int ai, int* n) {
  *n = 0;
  if (!an || al < 2) return NULL;
  int nAnims = an[0];
  if (ai < 0 || ai >= nAnims) ai = 0;
  const uint8_t* p = an + 1;
  const uint8_t* end = an + al;
  for (int k = 0; k < ai; k++) {
    if (p >= end) return NULL;
    p += 1 + p[0] * 5;
  }
  if (p >= end || p + 1 + p[0] * 5 > end) return NULL;
  *n = p[0];
  return p + 1;
}
// One playback tick; returns the assembly frame to draw.
int animTickActor(AnimPlay* ap, const uint8_t* an, uint32_t al,
                         int mode, int index, int il, int loops0, int staticF, int gen,
                         int walking, int running, int moveAnim, int facing, int* done) {
  if (done) *done = 0;
  // gen change: a fresh arm. Mode 2 may resume mid-play from $1681 (staticF = the seed step when
  // CtSceneSeedFromWram restored a mid-AB; see ct_vm.h animSeedFrame), so a savestate taken mid-animation
  // does not replay the whole once-anim.
  if (gen != ap->gen) {
    ap->gen = gen; ap->delay = -1; ap->loops = loops0; ap->ai = -1;
    ap->frame = (mode == 2 && staticF > 0) ? staticF : 0;
  }
  if (mode == 3) return staticF;                   // static: frozen assembly frame
  (void)moveAnim;                                // 0x87 stored but not an anim override.
  // ROM ticker (C0/C98A advance + C0/CA0F step fetch): the anim slot = $1781 for
  // mode>=2, else $1680 (mode 1 = the animeset op's index; mode 0 = the engine's
  // idle/walk selection -- B4 'animates' walkers simply because anim 1 IS the walk).
  // mode 0 (auto): idle 0 when still, walk 1 when moving, run 6 when moving+running (the run
  // key). Anim 6 is the ROM's own run set (sprites.py 0=idle/1=walk/6=run); if a sprite lacks
  // run frames, fall back to the walk cycle.
  int want = (mode == 2) ? il : (mode == 1) ? index : (walking ? (running ? 6 : 1) : 0);
  if (want == 6) { int rn = 0; animFrames(an, al, 6, &rn); if (rn <= 0) want = 1; }
  if (want != ap->ai) {
    ap->ai = want;
    if (mode == 2 && staticF > 0 && ap->frame == staticF) ap->delay = 0;  // keep seeded step
    else { ap->frame = 0; ap->delay = 0; }
  }
  int n = 0;
  const uint8_t* fr = animFrames(an, al, want, &n);
  if (!fr || n <= 0) { if (done && mode == 2) *done = 1; return 0; }
  // ROM C0/C98C: if the countdown is 0 (or just reached 0) advance this frame;
  // the op handlers arm with step=0 count=0, so step 0 shows for a single frame on a
  // fresh arm, while a loop wrap restarts step 0 with its full duration (C0/CA42).
  int adv = 0;
  if (ap->delay == 0) adv = 1;
  else { ap->delay--; if (ap->delay == 0) adv = 1; }
  if (adv) {
    ap->frame++;
    if (ap->frame < n) ap->delay = fr[ap->frame * 5 + 4];
    else if (mode == 2 && ap->loops > 0) {           // AB/B7: the $7F0B01 countdown --
      if (ap->loops <= 2) {                          // exhausted -> hold the last step
        ap->loops = 1; ap->frame = n - 1; ap->delay = 0; if (done) *done = 1;
      } else { ap->loops -= 2; ap->frame = 0; ap->delay = fr[4]; }
    } else {                                         // modes 0/1: STZ $1681 + reload
      ap->frame = 0; ap->delay = fr[4];              // dur[0] -> loop forever
    }
  }
  int fi = (ap->frame >= 0 && ap->frame < n) ? ap->frame : 0;
  int fc = (facing >= 0 && facing < 4) ? facing : 1;
  return fr[fi * 5 + fc];
}

// (drawSprite, below: each opaque pixel takes the OBJ priority of its unit -- `topPrio` = $0C00,X >> 4, `botPrio` =
// $0C01,X >> 4, chosen per unit as the anim drain does (CtComposeSpriteHalves) -- priority 3 marks `front` so the
// foreground overlay skips it, 2 goes behind that overlay, and 0/1 is stencilled back to the map where BG1/BG2 are.)
// Read a `#lakewram` sidecar (one header line, then "RAM:131072:" + the raw 128 KB oracle WRAM) into a
// calloc'd 0x20000 image. NULL if unreadable. The --loadwram seed parses the same layout below; this
// early read exists so the story flags ($7F:0000 page) reach fieldLoad's create-time prescan.
uint8_t* fieldReadLakeWram(const char* path) {
  FILE* lf = fopen(path, "rb");
  if (!lf) return NULL;
  fseek(lf, 0, SEEK_END); long sz = ftell(lf); fseek(lf, 0, SEEK_SET);
  uint8_t* fbuf = (sz > 0) ? (uint8_t*)malloc((size_t)sz) : NULL;
  if (fbuf && fread(fbuf, 1, (size_t)sz, lf) != (size_t)sz) { free(fbuf); fbuf = NULL; }
  fclose(lf);
  if (!fbuf) return NULL;
  long i = 0; while (i < sz && fbuf[i] != '\n') i++; i++;
  uint8_t* wram = NULL;
  while (i + 11 <= sz) {
    if (fbuf[i + 3] != ':') break;
    int bsz = atoi((char*)(fbuf + i + 4));
    if (memcmp(fbuf + i, "RAM", 3) == 0) {
      long n = bsz < 0x20000 ? bsz : 0x20000;
      if (n > sz - i - 11) n = sz - i - 11;
      if (n < 0) n = 0;
      wram = (uint8_t*)calloc(1, 0x20000);
      if (wram) memcpy(wram, fbuf + i + 11, (size_t)n);
      break;
    }
    i += 11 + bsz;
  }
  free(fbuf);
  return wram;
}

// Where a prio-0/1 OBJ pixel loses to BG1/BG2, the map is what belongs there -- this is the source
// to put back (the composed scene image plus the camera, so a sprite pixel maps to its map pixel).

// The PPU's rules for one sprite's opaque pixels, shared by the asset drawer (drawSprite) and the OAM pass
// (fieldOamDraw): `idx` (stride CT_SPR_W) inside `box` the colour indices, `pal` the 16 colours (RGB), `half` per pixel
// the unit (0 top -> topPrio, 1 bottom -> botPrio, 2 a fixed priority 2; NULL: every pixel topPrio); pixel (x, y) lands
// on the frame at (ox + x, oy + y). Returns the pixels it put on screen.
static int g_lowCut, g_lowWin;   // (fieldOamDraw's census: priority-0/1 pixels a BG pixel beat, and drawn inside the window)
// Is it a `low` pixel (motion.h CtMotFrame.spx)? A circle is up that takes BG1 and BG2 away, and past it the map hides an OBJ
// pixel of priority p here.
int fieldSpriteLow(const CtFrameWindows* fw, const CtStencilSrc* sten, int px, int py, int p) {
  if (p >= 2 || !fw->bgOn || fw->mapPart || !sten || px < 0 || px >= sten->cw || py < 0 || py >= sten->ch) return 0;
  int mx = (sten->camX + px) % sten->W, my = (sten->camY + py) % sten->H;
  if (mx < 0) mx += sten->W;
  if (my < 0) my += sten->H;
  return !sten->lvl || sten->lvl[(size_t)my * sten->W + mx] > p;
}
int spritePixels(uint8_t* fb, const uint8_t* idx, const int* box, const uint8_t* pal, const uint8_t* half,
                        int topPrio, int botPrio, int ox, int oy, uint8_t* front, int winClip, uint8_t* allMask,
                        const CtStencilSrc* sten, const CtFrameWindows* fw) {
  int nplot = 0;
  for (int y = box[1]; y <= box[3]; y++)
    for (int x = box[0]; x <= box[2]; x++) {
      uint8_t v = idx[y * CT_SPR_W + x];
      if (!v) continue;
      // SNES OBJs render 1 scanline below their OAM Y value, so the anchor (sy) maps to OAM Y = sy-CT_SPR_OY and the
      // sprite is drawn 1px lower (+1): in loc 002 Crono's tiles at OAM Y 95/111/127 render at 96/112/128.
      int px = ox + x, py = oy + y;
      // The pixel's OBJ priority is its unit's: the anim drain ORs $0C00,X or $0C01,X into each unit's attr by the
      // unit's Y offset (class 0, C0/CD4F `CMP #E8`) or its index (classes 1/2), and class 3 takes a fixed 2
      // (CtComposeSpriteHalves).
      int hs = half ? half[y * CT_SPR_W + x] : 0;
      int p = hs == 0 ? topPrio : hs == 1 ? botPrio : 2;
      int win = bgWinAt(fw, px, py);                           // the ROM's window 1 took BG1/BG2 off this pixel
      // Priority 0/1 loses to BG1/BG2 at either priority (the field's slots, mode 1 with BG3's priority bit -- BGMODE
      // 09, C0/EA7D: BG3.1, OBJ3, BG1.1, BG2.1, OBJ2, BG1.0, BG2.0, OBJ1, BG3.0, OBJ0; BG3.1 is the foreground pass's),
      // per unit: the 600 A.D. castle's seated soldiers (`8E 12`, $0C00 = 20 / $0C01 = 10,
      // loc 07B) have their lower unit hidden behind the chair. Where the window took BG1/BG2 away it shows.
      if (p < 2 && sten && !win) {
        if (px >= 0 && px < sten->cw && py >= 0 && py < sten->ch) {   // BG1/BG2 are on screen here and win
          // (the map's pixel as the BG draws it: the map wraps, fieldBaseAt -- a camera past the map's edge, the ending's
          //  stars over loc 05A, read past the buffer before)
          int mx = (sten->camX + px) % sten->W, my = (sten->camY + py) % sten->H;
          if (mx < 0) mx += sten->W;
          if (my < 0) my += sten->H;
          // ...where a BG pixel beats it: the bake's level there is the lowest OBJ priority that wins the pixel (BG1 / BG2
          // at priority 0 = 2, BG3 at priority 0 = 1, no BG pixel = 0), so a priority-1 pixel over BG3.0 or the backdrop,
          // and a priority-0 one over the backdrop, is the sprite's (field_obj_unit_priority.md).
          if (sten->lvl && sten->lvl[(size_t)my * sten->W + mx] <= p) goto shown;
          // (inside a window that leaves one of BG1 / BG2: the map's pixel without the other, bgWinPart)
          const size_t mi = (size_t)my * sten->W + mx;
          CtMapPixel wp; const int part = bgWinPart(fw, px, py, sten->W, sten->H); if (part) bgWinPixel(fw, mi, &wp);
          memcpy(fb + ((size_t)py * g_fw + px) * 3, part ? wp.rgb : sten->base + mi * 3, 3);
          g_lowCut++;
          if (front) front[(size_t)py * g_fw + px] = 0;
          // (...and it is no sprite's to the colour math: a sprite this one hid had stamped its palette there. The PPU picks
          //  the OBJ pixel by OAM index alone, then the BG beats it. field_obj_unit_priority.md, "Given back".)
          if (g_bObjPalMask) g_bObjPalMask[(size_t)py * g_fw + px] = 0xFF;
          CtMotTag(g_mot, px, py, g_motOwn);                         // (the map's pixel, the occluder's: it covers)
          CtMotSpriteHole(g_mot, px, py, g_motOwn);
          if (fw->bgOn && !fw->mapPart) CtMotSpriteLow(g_mot, px, py, pal[v * 3], pal[v * 3 + 1], pal[v * 3 + 2], g_bObjPalCur < 0 ? 0xFF : g_bObjPalCur & 7);
        }
        continue;
      }
      shown:
      if (winClip && !win) continue;                       // clip-only (no stencil): just not drawn here
      if (fw->objOff && py >= 0 && py < CAMH && fw->objOffRow[py] &&
          (fw->objOffRow[py] != CT_OBJ_OFF_BOX || (unsigned)(px - (g_fw - CAMW) / 2) < CAMW)) continue;   // OBJ on no screen that shows on this line
      if (g_objSubOn && px >= 0 && px < g_fw && py >= 0 && py < CAMH) g_objSubDone[(size_t)py * g_fw + px] = 0;
      if (g_objSubOn && px >= 0 && px < g_fw && py >= 0 && py < CAMH && p < g_objSubMask[(size_t)py * g_fw + px] &&
          p >= g_objSubTop[(size_t)py * g_fw + px]) {
        const uint8_t* m = g_objSubRgb + ((size_t)py * g_fw + px) * 3;
        g_objSubDone[(size_t)py * g_fw + px] = 1;
        if (g_objSubBoth) g_objSubMixed++;
        uint8_t c[3];
        for (int k = 0; k < 3; k++) {                       // ppu_handlePixel: main5 +/- sub5, halved, clamped
          int d = m[k] >> 3, sv = pal[v * 3 + k] >> 3, r5 = g_objSubSub ? d - sv : d + sv;
          if (g_objSubHalf) r5 >>= 1;
          if (r5 < 0) r5 = 0; if (r5 > 31) r5 = 31;
          c[k] = (uint8_t)((r5 << 3) | (r5 >> 2));
        }
        plot(fb, px, py, c[0], c[1], c[2]);
      } else
      plot(fb, px, py, pal[v * 3], pal[v * 3 + 1], pal[v * 3 + 2]);
      if (px >= 0 && px < g_fw && py >= 0 && py < CAMH) {
        nplot++;
        if (p < 2 && win) g_lowWin++;
        if (p < 2 && win && g_mot && g_mot->nspx && fieldSpriteLow(fw, sten, px, py, p)) {   // (its colours: as just recorded)
          const int n = g_mot->nspx - 1;
          CtMotSpriteLow(g_mot, px, py, g_mot->spx[n].r, g_mot->spx[n].g, g_mot->spx[n].b, g_mot->spx[n].pal); }
        // The pixel that wins OBJ-vs-OBJ carries its priority against the BG: a priority-2 unit drawn over an
        // earlier priority-3 one goes behind the foreground again (the mask is per pixel, not a latch).
        if (front) {
          front[py * g_fw + px] = (uint8_t)(p == 3);
          if (g_mot && p == 3) { g_mot->own[py * g_fw + px] |= CT_MOT_FRONT;
                       if (g_mot->nspx && g_mot->spx[g_mot->nspx - 1].x == px && g_mot->spx[g_mot->nspx - 1].y == py)
                         g_mot->spx[g_mot->nspx - 1].own |= CT_MOT_FRONT; } }
        if (allMask) allMask[py * g_fw + px] = 1;        // every opaque pixel (for stencil exclusion)
      }
    }
  return nplot;
}
// One sprite from its sheet, for the mods' objects outside the ROM's view (the widescreen's sides, the extra lines); the
// game's own come from the OAM (fieldOamDraw). `sten`: a priority-0 / 1 pixel gives way to the map's. Returns the pixels
// it put on screen.
int drawSprite(CtAssets* a, uint8_t* fb, uint8_t* idx, uint8_t* pal, int spr, int af, int sx, int sy,
               uint8_t* front, int topPrio, int botPrio, uint8_t* allMask, const uint8_t* shadowRow, const CtStencilSrc* sten,
               const CtFrameWindows* fw) {
  if (spr < 0) return 0;
  uint32_t sl = 0;
  const uint8_t* sb = CtAssetGet(a, CT_ASSET_SPRITE, (uint32_t)spr, &sl);
  int box[4];                                       // the opaque pixels' bounds: the loop below walks only them
  static uint8_t half[CT_SPR_W * CT_SPR_H];         // per pixel: its unit's priority byte (CtComposeSpriteHalves)
  if (!sb || !CtComposeSpriteHalves(sb, sl, af, idx, pal, box, half)) return 0;
  // The sprite's colours are its OBJ palette slot in the CGRAM shadow, not the asset's baked 48 bytes (the
  // record's 12 colours, 13-15 padded black): `shadowRow` = the 32-byte row for the object's slot ($0F81,X >> 1)
  // on the live page $7E:2300, the one the NMI uploads and every writer meets on (the allocator C0/71BC/724B/72E3,
  // op 0x88's blob C0/49F8, the effect records FD/E39C, C2/8358's weapon rows). Colour 0 is transparent. A row of
  // zeros is the row -- fifteen black colours, where a record's fade-in starts; only a caller with no row keeps
  // the sheet's. disasm/notes/oam.md.
  if (shadowRow)                                     // (A ZEROED ROW IS BLACK)
    for (int k = 0; k < 16; k++) {
      uint16_t w = (uint16_t)(shadowRow[k * 2] | (shadowRow[k * 2 + 1] << 8));
      int r5 = w & 0x1F, g5 = (w >> 5) & 0x1F, b5 = (w >> 10) & 0x1F;
      pal[k * 3]     = (uint8_t)((r5 << 3) | (r5 >> 2));
      pal[k * 3 + 1] = (uint8_t)((g5 << 3) | (g5 >> 2));
      pal[k * 3 + 2] = (uint8_t)((b5 << 3) | (b5 >> 2));
    }
  return spritePixels(fb, idx, box, pal, half, topPrio, botPrio, sx - CT_SPR_OX, sy - CT_SPR_OY + 1, front, 0,
                      allMask, sten, fw);
}

// Stage 2 of the OAM renderer (disasm/notes/oam.md): the field's sprites drawn from what the PPU draws them from -- the
// OAM mirror ($7E:0700-$091F, move.c ctOamStage2Copy), the OBJ tiles in the VRAM image (g_fieldVram; OBSEL 00, tile t
// at word t * 16) and the OBJ palettes in CGRAM (row 8 + the attribute's bits 1-3). Entries go from 127 to 0; each
// pixel meets the BG by its entry's priority (bits 4-5) through spritePixels; the draw list (draw_list.h) names
// its object. The per-line limits are the PPU's (ppu_evaluateSprites): the first 32 entries in range, their slivers
// fetched from the last kept back, at most 34.
// A fight's boot shows the field's last OAM upload: the boot's NMI uploads no OAM (`$7E` = 0, CD/09F1) until the band's
// seed (CF:EB60's first store), so the PPU keeps the OAM, OBJ tiles and OBJ palettes the field's NMI last shipped. The
// entry keeps them (fieldBootOamSnapshot, at C0/0918's save) and the boot's pictures draw them as the fight's pieces
// (fieldFrameObjsFill's overrides; field_bcompose.c battleBootPieces). disasm/notes/battle_picture_lags.md.
uint8_t g_bootOam[0x220]; uint16_t g_bootVram[0x8000]; int g_bootHave;
// ...but the OBJ tiles 180-1DF: the boot NMI's step machine (`$98CA`, CC/E000) ships the fight's common OBJ sheet in
// its step 3, CC/E1B0 -- `$7E:2D00` x $0C00 to VRAM word $1800 -- while the field's OAM still stands, and the words
// stay in the field's VRAM after the fight until the field's drain uploads its frame again (C0/CC78 -> C0/B1B2).
// disasm/notes/battle_boot.md.
// BG1 / BG2's characters 0-255 are VRAM $1000-$1FFF (FD/C0D7 `$210B` = 11): the OBJ's second name table, which the
// field's sprite uploads, a fight's sheets, the menu and the location's window write. g_lowKnown[a - $1000] = 1: the
// image holds the cartridge's word a; the ring draws a tilemap word naming one of these characters from the image only
// when the character's 16 words are known (scene.c ring_low_decode). disasm/notes/field_bg_tilemap.md.
uint8_t g_lowKnown[0x1000];
// BG3's characters, VRAM $5000-$5FFF, the same way: the load's $1000 bytes (C0/6E19), op 29's font, the window's text lines
// (C0/6ECB). A character past the end of the room's BG3 file is drawn only when its words are known (CtFieldSceneBg3Chars).
uint8_t g_bg3CharKnown[CT_BG3_CHAR_WORDS];
extern const uint8_t* g_ctRingLowKnown;                         // (scene.c's: the ring reads these flags)
void fieldLowKnown(int lo, int n, int known) {          // words lo..lo+n-1 of the image: (not) known
  for (int i = 0; i < n; i++) { int a = (lo + i) & 0x7FFF; if (a >= 0x1000 && a < 0x2000) g_lowKnown[a - 0x1000] = (uint8_t)known;
                                if (a >= CT_VRAM_BG3_CHARS && a < CT_VRAM_BG3_CHARS + CT_BG3_CHAR_WORDS) g_bg3CharKnown[a - CT_VRAM_BG3_CHARS] = (uint8_t)known; }
}
void fieldCharsKnown(int known) { fieldLowKnown(0x1000, 0x1000, known); fieldLowKnown(0x5000, 0x1000, known); }
int g_bootSheetDone;
void fieldBootObjSheet(const uint8_t* s) {
  if (!s || g_bootSheetDone) return;
  for (int k = 0; k < 0x600; k++) {
    uint16_t w = (uint16_t)(s[FR_BATTLE_OBJ_SHEET_MIRROR + 2 * k] | (s[FR_BATTLE_OBJ_SHEET_MIRROR + 1 + 2 * k] << 8));
    g_bootVram[0x1800 + k] = w; g_fieldVram[0x1800 + k] = w;
  }
  fieldLowKnown(0x1800, 0x600, 1);
  g_bootSheetDone = 1;
}
// The frame's sprite part (frame.h), filled from what the NMI ships: the OAM mirror, the OBJ tiles and the OBJ
// palettes. `oam` / `vram` / `cgram` NULL = the field's live ones; a fight's boot passes the ones the field last
// shipped (`boot`): its pieces carry no owner, but say what they show as the field's last did (nothing is emitted meanwhile).
void fieldFrameObjsFill(CtFrameObjs* fo, CtScene* vm, const uint8_t* oamOv, const uint16_t* vramOv,
                        const uint8_t* cgramOv, int boot) {
  const uint8_t* m7 = CtSceneMem7E(vm);
  const uint8_t* oam = oamOv ? oamOv : m7 + BR_OAM_MIRROR;
  for (int e = 0; e < 128; e++) {
    CtFrameObj* q = &fo->e[e];
    int x = oam[e * 4], y = oam[e * 4 + 1], name = oam[e * 4 + 2], attr = oam[e * 4 + 3];
    int hi = (oam[0x200 + (e >> 2)] >> ((e & 3) * 2)) & 3;
    if (hi & 1) x -= 256;                                  // the high table's bit 0: X bit 8
    q->x = (int16_t)x; q->y = (uint8_t)y; q->size = (hi & 2) ? 16 : 8;
    q->tile = (uint16_t)(name | ((attr & 1) << 8));
    q->hflip = (attr & 0x40) != 0; q->vflip = (attr & 0x80) != 0;
    q->pal = (uint8_t)((attr >> 1) & 7); q->prio = (uint8_t)((attr >> 4) & 3);
    q->owner = -1; q->ownerX = q->ownerY = 0; q->gated = 0;
    q->sheet = -1; q->frame = q->unit = 0;
  }
  fo->nfig = 0;
  const CtFieldDrawList* const list = CtFieldDraws();
  for (int i = 0; i < list->n; i++) {
    const CtFieldDraw* d = &list->e[i];
    if (!d->count || d->first + d->count > 128 || d->obj >= CtSceneActorCount(vm)) continue;
    int pl, sp = -1, ax, ay, fa, x, y;
    CtSceneActor(vm, d->obj, &pl, &sp, &ax, &ay, &fa);
    if (d->by != d->obj) { sp = -1; if (d->by >= 0 && d->by < CtSceneActorCount(vm)) CtSceneActor(vm, d->by, &pl, &sp, &x, &y, &fa); }
    fo->fig[fo->nfig++] = (CtFrameFigure){ d->obj, (int16_t)sp, d->first, d->count };
    for (int k = 0; k < d->count; k++) {
      CtFrameObj* q = &fo->e[d->first + k];
      if (!boot) {
        q->owner = d->obj; q->ownerX = (int16_t)ax; q->ownerY = (int16_t)ay;
        q->gated = CtSceneActorColorGated(vm, d->obj) != 0;
      }
      if (sp >= 0) { q->sheet = (int16_t)sp; q->frame = d->frame; q->unit = (uint8_t)(d->unit + k); }
    }
  }
  // The VRAM the NMI shows this mirror with: the NMI that ships the mirror (C0/EB8C -> C0/B1B2) first sends the upload
  // queue this iteration's drain filled ($0940-$09A0), which the port flushes at its next tick's head -- so the tiles
  // the new entries name are the image plus the queue, a copy, the image itself untouched.
  static uint16_t vr[0x8000];
  memcpy(vr, vramOv ? vramOv : g_fieldVram, sizeof vr);
  for (int q = 0; !vramOv && q < 0x80 && m7[FR_OBJ_UPLOAD_USED + q]; q += 2)
    for (int ab = 0; ab < 2; ab++) {
      int dst = m7[FR_OBJ_UPLOAD_DST_A + ab * 0x20 + q] | (m7[FR_OBJ_UPLOAD_DST_A + 1 + ab * 0x20 + q] << 8);
      int src = m7[FR_OBJ_UPLOAD_SRC_A + ab * 0x20 + q] | (m7[FR_OBJ_UPLOAD_SRC_A + 1 + ab * 0x20 + q] << 8);
      int len = m7[FR_OBJ_UPLOAD_LEN_A + ab * 0x10 + q] | (m7[FR_OBJ_UPLOAD_LEN_A + 1 + ab * 0x10 + q] << 8);
      if (!len) len = 0x10000;
      for (int k = 0; k + 1 < len; k += 2)                 // the source bank is $7F (C0/B1C9)
        vr[(dst + k / 2) & 0x7FFF] = (uint16_t)(m7[0x10000 + ((src + k) & 0xFFFF)] | (m7[0x10000 + ((src + k + 1) & 0xFFFF)] << 8));
    }
  for (int t = 0; t < 512; t++)                            // OBSEL 00: tile t at word t * 16, 4 bit planes
    for (int r = 0; r < 8; r++) {
      uint16_t p01 = vr[t * 16 + r], p23 = vr[t * 16 + r + 8];
      for (int c = 0; c < 8; c++) {
        int b = 7 - c;
        fo->tilePx[t][r * 8 + c] = (uint8_t)(((p01 >> b) & 1) | (((p01 >> (8 + b)) & 1) << 1) | (((p23 >> b) & 1) << 2) | (((p23 >> (8 + b)) & 1) << 3));
      }
    }
  for (int pr = 0; pr < 8; pr++) {
    const uint8_t* row = (cgramOv ? cgramOv : g_fieldCgram) + 0x100 + pr * 32;
    for (int k = 0; k < 16; k++) {
      uint16_t w = (uint16_t)(row[k * 2] | (row[k * 2 + 1] << 8));
      int r5 = w & 0x1F, g5 = (w >> 5) & 0x1F, b5 = (w >> 10) & 0x1F;
      fo->pal[pr][k * 3] = (uint8_t)((r5 << 3) | (r5 >> 2)); fo->pal[pr][k * 3 + 1] = (uint8_t)((g5 << 3) | (g5 >> 2));
      fo->pal[pr][k * 3 + 2] = (uint8_t)((b5 << 3) | (b5 >> 2));
    }
  }
}
// The field's sprite part as the PPU holds it: what the field's last whole NMI shipped (fieldNmiObjs, field_nmi.c).
CtFrameObjs g_fieldObjs;
void fieldObjsShip(CtScene* vm) { fieldFrameObjsFill(&g_fieldObjs, vm, NULL, NULL, NULL, 0); }
// CT_IDCHECK: do a figure's pieces show what their ids name? A figure = all the entries of one object; it agrees when
// every entry's live 16x16 pixels equal its (sheet, frame, unit). One with no entry on the picture is only counted
// (`hidden`: the emitters park it at Y 224, and its tiles need not be there). 2 prints each figure that does not. Reads only.
static struct { long figs, hidden, ok, other, part, none, nosheet; } g_idc[5];   // (3, 4: a fight's)
static void fieldObjIdReport(void) {
  static const char* NAME[5] = { "party", "people", "enemies", "party in fights", "enemies in fights" };
  for (int k = 0; k < 5; k++)
   if (k < 3 || g_idc[k].figs || g_idc[k].hidden)
    printf("idcheck: %-7s figures %ld agree %ld | another frame %ld, some units %ld, no unit %ld, no sheet %ld | hidden %ld\n", NAME[k],
           g_idc[k].figs, g_idc[k].ok, g_idc[k].other, g_idc[k].part, g_idc[k].none, g_idc[k].nosheet, g_idc[k].hidden);
}
static int idcUnitsEqual(const CtFrameObjs* fo, const CtFrameFigure* g, const uint8_t* sb, uint32_t sl, int frame, int* n, int* named) {
  int eq = 0; *n = 0; *named = 1;
  for (int e = g->first; e < g->first + g->count; e++) {
    const CtFrameObj* q = &fo->e[e];
    uint8_t want[256]; int same = q->size == 16;
    if (!ctSheetUnitPixels(sb, sl, frame < 0 ? q->frame : frame, q->unit, want)) *named = 0;
    for (int p = 0; same && p < 256; p++) {
      const int rr = q->vflip ? 15 - (p >> 4) : p >> 4, cc = q->hflip ? 15 - (p & 15) : p & 15, t9 = q->tile;
      const int tile = (t9 & 0x100) | ((((t9 >> 4) + (rr >> 3)) & 0x0F) << 4) | (((t9 & 0x0F) + (cc >> 3)) & 0x0F);
      same = fo->tilePx[tile][(rr & 7) * 8 + (cc & 7)] == want[p];
    }
    eq += same; ++*n;
  }
  return eq;
}
static int idcOn(void) {
  static int on = -1;
  if (on < 0) { const char* v = getenv("CT_IDCHECK"); on = v && *v ? atoi(v) : 0; if (on) atexit(fieldObjIdReport); }
  return on;
}
// ...and a fight's pieces. A figure = the pieces of one pose in a row, its units counted down.
static int idcPiecesEqual(const CtFramePieces* fp, const CtFrameObjs* fo, int from, int to, const uint8_t* sb, uint32_t sl, int frame, int* named) {
  static CtFramePiece q;
  int eq = 0; *named = 1;
  for (int i = from; i < to; i++) {
    const CtFramePiece* p = &fp->e[i];
    uint8_t want[256]; int same = p->size == 16;
    if (!ctSheetUnitPixels(sb, sl, frame < 0 ? p->frame : frame, p->unit, want)) *named = 0;
    CtFramePieceResolve(&q, p, fo);
    for (int k = 0; same && k < 256; k++) same = q.px[q.vflip ? 15 - (k >> 4) : k >> 4][q.hflip ? 15 - (k & 15) : k & 15] == want[k];
    eq += same;
  }
  return eq;
}
void fieldPieceIdCheck(const CtFramePieces* fp, const CtFrameObjs* fo, CtAssets* a, int frameNo) {
  const int on = idcOn();
  if (!on) return;
  for (int i = 0, j; i < fp->n; i = j) {
    const CtFramePiece* p = &fp->e[i];
    int seen = 0;
    for (j = i; j < fp->n && (j == i || (fp->e[j].sheet == p->sheet && fp->e[j].frame == p->frame && fp->e[j].unit < fp->e[j - 1].unit)); j++)
      seen |= fp->e[j].x > -16 && fp->e[j].x < 256 && fp->e[j].y > -16 && fp->e[j].y < 224;
    if (p->kind != CT_PIECE_OBJ || p->sheet < 0) { j = i + 1; continue; }
    const int g = p->sheet < 7 ? 3 : 4;
    if (!seen) { g_idc[g].hidden++; continue; }
    g_idc[g].figs++;
    uint32_t sl = 0; const uint8_t* sb = CtAssetGet(a, CT_ASSET_SPRITE, (uint32_t)p->sheet, &sl);
    int named, nm, as = -1; const char* why;
    const int eq = idcPiecesEqual(fp, fo, i, j, sb, sl, -1, &named);
    if (named && eq == j - i) { g_idc[g].ok++; continue; }
    for (int f = 0; sb && f < sb[1] && as < 0; f++) if (idcPiecesEqual(fp, fo, i, j, sb, sl, f, &nm) == j - i && nm) as = f;
    if (as >= 0) { g_idc[g].other++; why = "another frame"; }
    else if (!named) { g_idc[g].nosheet++; why = sb ? "no such frame" : "no sheet"; }
    else if (eq) { g_idc[g].part++; why = "some units"; }
    else { g_idc[g].none++; why = "no unit"; }
    if (on == 2) printf("idcheck: f%d fight piece %d sheet %d frame %d: %s (%d of %d, shows %d) at %d,%d\n", frameNo, i, p->sheet, p->frame, why, eq, j - i, as, p->x, p->y);
  }
}
void fieldObjIdCheck(const CtFrameObjs* fo, CtAssets* a, int frameNo, int scene) {
  const int on = idcOn();
  if (!on) return;
  for (int i = 0; i < fo->nfig; i++) {
    const CtFrameFigure* const fig = &fo->fig[i]; const CtFrameObj* const q = &fo->e[fig->first];
    const int g = q->sheet < 0 ? 1 : q->sheet < 7 ? 0 : q->sheet < 256 ? 1 : 2;       // (an unknown sheet: under people, "no sheet")
    uint32_t sl = 0; const uint8_t* sb = q->sheet < 0 ? NULL : CtAssetGet(a, CT_ASSET_SPRITE, (uint32_t)q->sheet, &sl);
    int n, named, eq = idcUnitsEqual(fo, fig, sb, sl, -1, &n, &named), as = -1;
    const char* why;
    int seen = 0;
    for (int k = fig->first; k < fig->first + fig->count && !seen; k++) {
      const CtFrameObj* p = &fo->e[k];
      seen = p->x > -16 && p->x < 256 && (p->y < 224 || p->y > 256 - 16);
    }
    if (!seen) { g_idc[g].hidden++; continue; }
    g_idc[g].figs++;
    if (named && eq == n) { g_idc[g].ok++; continue; }
    for (int f = 0; sb && f < sb[1] && as < 0; f++) { int m, nm; if (idcUnitsEqual(fo, fig, sb, sl, f, &m, &nm) == m && nm) as = f; }
    if (as >= 0) { g_idc[g].other++; why = "another frame"; }
    else if (!named) { g_idc[g].nosheet++; why = "no sheet"; }
    else if (eq) { g_idc[g].part++; why = "some units"; }
    else { g_idc[g].none++; why = "no unit"; }
    if (on == 2) printf("idcheck: f%d scene %03X obj %d sheet %d frame %d: %s (%d of %d, shows %d) at %d,%d tile %X\n", frameNo, scene, q->owner, q->sheet,
                        q->frame, why, eq, n, as, q->x, q->y, q->tile);
  }
}

// Where an entry stands from the 256 view's left edge. In a wide picture (viewX: the view's place in it) one left of the left
// side is the right side's (fieldOamDraw).
int fieldOamX(const CtFrameObj* q, int viewX) {
  return g_fw > CAMW && q->x + q->size <= -viewX && q->x + 512 < g_fw - viewX ? q->x + 512 : q->x;
}
// The reference backend's sprite pass: it reads the frame's sprite part (and its windows, fw) and nothing of the engine's state.
int fieldOamDraw(const CtFrameObjs* fo, uint8_t* fb, uint8_t* front, int viewX, int viewY, int winOn,
                        const CtStencilSrc* sten, CtMotFrame* mot, const CtFrameWindows* fw, CtObjCensus* cen, CtHdFrame* hd) {
  static uint8_t idx[CT_SPR_W * CT_SPR_H], lit[CT_SPR_W * 16];   // (lit: the pixels the line limits leave an entry)
  if (g_picUnseen) return 0;
  if (hd && !hd->on) hd = NULL;                            // (a mod: no replaced figure this frame)
  int nplot = 0, leadN = 0, leadLowN = 0;
  g_lowCut = g_lowWin = 0;
  static uint8_t keep[128][16];                            // per entry and sprite row: the slivers drawn (bit per 8 px)
  memset(keep, 0, sizeof keep);
  const int maxObj = CtObjLineMax(), maxSliver = CtObjSliverMax();
  for (int p = 1; p <= 224; p++) {                        // the PPU's lines 1-224 = the picture's rows 0-223
    int found[CT_OBJ_ALL], nf = 0;
    for (int e = 0; e < 128; e++) {                        // range: the first 32 in range, index 0 up (obj_limits.h)
      int y = fo->e[e].y, size = fo->e[e].size, x = fo->e[e].x;
      int row = (p - (y + 1)) & 0xFF;
      if (row >= size || x <= -size) continue;
      if (nf == maxObj) break;                             // range over
      found[nf++] = e;
    }
    int tiles = 0;
    for (int k = nf - 1; k >= 0 && tiles <= maxSliver; k--) {     // time: the slivers, last found first, at most 34
      int e = found[k], y = fo->e[e].y, size = fo->e[e].size, x = fo->e[e].x;
      int row = (p - (y + 1)) & 0xFF;
      for (int col = 0; col < size; col += 8)
        if (col + x > -8 && col + x < 256) { if (++tiles > maxSliver) break; keep[e][row] |= (uint8_t)(1 << (col >> 3)); }
    }
  }
  // THE WIDESCREEN (a mod; the vanilla picture is 256 wide and none of this applies): the sides show what the ROM put
  // just outside the view -- it latches objects two tiles past the window's edges (C0/A88D) and emits their pieces with
  // a 9-bit X, so a piece at screen x 270 is stored as X 14 + bit 8, which the PPU reads as -242. In a wide picture a
  // piece that lands left of the left side is the right side's (X + 512), and the side columns draw outside the PPU's
  // per-line evaluation (the SNES never shows them, so they spend none of its limits).
  const int sideL = viewX, sideR = g_fw - viewX - CAMW, wide = g_fw > CAMW;
  for (int e = 127; e >= 0; e--) {
    const CtFrameObj* q = &fo->e[e];
    int x = fieldOamX(q, viewX), y = q->y, size = q->size;
    int t9 = q->tile, any = 0;
    if (hd) memset(lit, 0, sizeof lit);
    for (int r = 0; r < size; r++) {
      int line = (y + 1 + r) & 0xFF;                       // the PPU shows an entry from the line after its Y (row line - 1)
      for (int c = 0; c < size; c++) {
        int v = 0, sx = x + c;
        int inView = sx >= 0 && sx < 256, inSide = wide && !inView && sx >= -sideL && sx < CAMW + sideR;
        if (line >= 1 && line <= 224 && ((inView && (keep[e][r] >> (c >> 3) & 1)) || inSide)) {
          int rr = q->vflip ? size - 1 - r : r, cc = q->hflip ? size - 1 - c : c;   // V / H flip
          int tile = (t9 & 0x100) | ((((t9 >> 4) + (rr >> 3)) & 0x0F) << 4) | (((t9 & 0x0F) + (cc >> 3)) & 0x0F);
          v = fo->tilePx[tile][(rr & 7) * 8 + (cc & 7)];
          if (hd) { lit[r * CT_SPR_W + c] = 1; if (hd->ref && hd->s[e].hd) v = hd->s[e].px[r * 16 + c]; }
        }
        idx[r * CT_SPR_W + c] = (uint8_t)v; any |= v;
      }
    }
    if (hd && !hd->ref) {
      const int cut = g_lowCut, win = g_lowWin;            // (the census below counts the ROM's sprites)
      fieldHdMask(hd, &hd->s[e], lit, q->owner >= 0 && winOn && q->gated ? winOn : 0, sten, fw);
      g_lowCut = cut; g_lowWin = win;
    }
    const int art = hd && !hd->ref && hd->s[e].hd;         // (other art may show where the ROM's is clear)
    if (!any && !art) continue;
    int winClip = 0;
    if (q->owner >= 0) {
      g_motOwn = CtMotSprite(mot, q->owner, q->ownerX, q->ownerY);
      winClip = winOn && q->gated ? winOn : 0;
    } else g_motOwn = CtMotSprite(mot, 0x10000 + e, x, y);
    if (hd) fieldHdOwner(hd, &hd->s[e]);
    if (!any) continue;
    g_bObjPalCur = q->pal;                                 // its palette (the colour window's math)
    int box[4] = { 0, 0, size - 1, size - 1 }, pr = q->prio;
    // An entry whose Y is 224 or more shows only its rows that wrap past line 255 onto the top: it stands at Y - 256.
    const int np = spritePixels(fb, idx, box, fo->pal[q->pal], NULL, pr, pr, viewX + x, viewY + (y >= 224 ? y - 256 : y) + 1, front, winClip,
                          NULL, sten, fw);
    nplot += np;
    if (cen) {
      if (pr < 2) cen->drawn += np;
      if (q->owner >= 0 && q->owner == cen->lead) { cen->leadShown += np; leadN++; leadLowN += pr < 2; }
    }
    g_bObjPalCur = -1;
  }
  if (cen) { cen->cut = g_lowCut; cen->win = g_lowWin; cen->leadLow = leadN && leadLowN == leadN; }
  return nplot;
}

// CT_DUMPOBJROW[=obj] / CT_DUMPOBJROW_AT[=frame] -- one object's $7E load-mirror row: the bytes the
// op-0x81/0x82/0x83 loader arms write, the graphics/palette allocator tables, and the three bytes the
// PC slot arms add ($1C80 / $1A81 / $1B01). For oracle fresh-load comparison.
void fieldDumpObjRow(CtScene* vm, int o, int frame) {
  uint8_t* s = CtSceneMem7E(vm);
  int X = o * 2;
  if (frame >= 0) fprintf(stderr, "[objrow@f%d] ", frame);
  // ...plus the three bytes the PC slot arms write and the NPC arm does not: $1C80 (C0/42A1 STZ; bit1 is the gate
  // C0/5B95 tests), $1A81 (42A6) and $1B01 (42AB, solid). ...and $1180,X, the object's script pointer, which the
  // runner writes back after every visit (C0/5ABC-5ABF `TXA / LDX $6D / STA $1180,X`; C0/59AB on the autorun path),
  // printed little-endian as the ROM stores it: the live-image ip --followvm and ct.py objs show for the oracle.
  fprintf(stderr, "[objrow %d] 0F80=%02X%02X 1100=%02X%02X 1180=%02X%02X 1200=%02X%02X 1280=%02X%02X 1300=%02X "
          "1380=%02X%02X 1400=%02X%02X 1480=%02X%02X 1500=%02X%02X 1580=%02X%02X 0D00=%02X 0C00=%02X%02X "
          "1C80=%02X 1A81=%02X 1B01=%02X 1000=%02X%02X 1080=%02X%02X 1C00=%02X\n",
          o, s[FV_OBJ_PRIO_MODE + X], s[FV_OBJ_PALETTE + X], s[FV_OBJ_STATE + X], s[FV_OBJ_LOAD_ID + X], s[FV_OBJ_IP + 1 + X], s[FV_OBJ_IP + X],
          s[FV_OBJ_GFX_BANK + X], s[FV_OBJ_CLASS + X],
          s[FV_OBJ_GFX_ADDR + X], s[FV_OBJ_GFX_ADDR + 1 + X], s[FV_OBJ_ASM_BANK + X], s[FV_OBJ_ASM_ADDR + X], s[FV_OBJ_ASM_ADDR + 1 + X],
          s[FV_OBJ_PAL_OFFSET + X], s[FV_OBJ_PAL_OFFSET + 1 + X], s[FV_OBJ_ANIM_FACING_STRIDE + X], s[FV_OBJ_ANIM_FACING_STRIDE + 1 + X], s[FV_OBJ_ANIM_SEQ_BASE + X], s[FV_OBJ_ANIM_SEQ_BASE + 1 + X],
          s[FV_OBJ_ANIM_DUR_BASE + X], s[FV_OBJ_ANIM_DUR_BASE + 1 + X], s[FV_OBJ_TILE_BASE + X], s[FV_OBJ_PRIO + X], s[FV_OBJ_PRIO + 1 + X],
          s[FV_OBJ_COLLISION_FLAGS + X], s[FV_OBJ_VISIBLE + X], s[FV_OBJ_SOLID + X],
          // ...and the three the location load's per-object fill owns (C0/571A-58AA, CtObjSceneDefaults):
          // $1000 = the scheduler period, whose bit 7 is the op-0x0B pause the activate guard C0/5AD1
          // refuses on; $1080 = the anim FIFO's free/link pair; $1C00 = the cold priority.
          s[FV_OBJ_SCHED_PERIOD + X], s[FV_OBJ_SCHED_COUNTDOWN + X], s[FV_OBJ_RUN_QUEUE_NEXT + X], s[FV_OBJ_ANIM_QUEUE_NEXT + X], s[FV_OBJ_LEVEL + X]);
  fprintf(stderr, "[alloc] $71=%02X%02X 0920=", s[FV_SPRITE_HEAP_CURSOR], s[FV_SPRITE_HEAP_CURSOR + 1]);
  for (int k = 0; k < 16; k++) fprintf(stderr, "%02X", s[FV_GFX_SLOT_SPRITE_ID + k]);
  fprintf(stderr, " 0930=");
  for (int k = 0; k < 16; k++) fprintf(stderr, "%02X", s[FR_GFX_SLOT_OWNER + k]);
  fprintf(stderr, " 0B80=");
  for (int k = 0; k < 8; k++) fprintf(stderr, "%02X", s[FR_OBJPAL_SLOT_OWNER + k]);
  fprintf(stderr, "\n");
}

// Sprite-vs-sprite OAM layer from the op-0x8E priority byte ($0F80): bits 2-3 select one of the engine's 3 OAM write
// groups (C0/B276/B330: g0 default @0x70, gB @0x1A0, gC @0x10). A lower OAM offset is drawn in front, so gC (0x10) is
// the top layer and gB (0x1A0) the bottom, independent of the front/back-of-FG bits ($0C00/$0C01). Returns 0=back,
// 1=mid, 2=front; auto sprites ($0F80 bit7, byte 0x80) land in group 0 (mid). (The scene-13 save sparkle, obj 9,
// $0F80=0x3B -> group C, draws over the NPC standing on it.)
int fieldPrioLayer(int pv) {
  int grp = pv & 0x0C;
  return (grp == 0) ? 1 : (grp & 4) ? 0 : 2;        // g0 mid, gB(4/0xC) back, gC(8) front
}
