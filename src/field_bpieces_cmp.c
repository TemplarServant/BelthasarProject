// field_bpieces_cmp.c - a CHECK, not the picture (battle_pieces_cmp.h; disasm/notes/battle_oam_build.md sec. 7). For one
// fight picture: the sprite layer the pieces paint (the painter's pixels and colours, frame.h CtFramePieces) against the
// sprite layer the built OAM paints through the port's OBJ VRAM image and its shipped CGRAM -- the source the pieces are
// to take (sec. 4 "Step 1"). Both on a blank 256 x 224 layer, no BG, no priority against BG, no line limits, so what
// differs is the pieces' content alone. One line a picture:
//
//   piecescmp b<frame> oam<f> pieces <n> diff <d> | <class>=<px differing>/<px drawn>:c<coverage>,i<index>,p<colour>,r<rows> ..
//
// px drawn = the pixels the pieces of that class win on their layer; a differing pixel is charged to the class of the
// piece on top there, or, where no piece is, to the class of the OAM entry on top (the builder's tag); c = one layer has
// a pixel where the other has none, i = both have one with another colour index, p = the same index in another colour.
// r<rows> = the class's pieces whose sixteen colours (1-15) are not the shipped CGRAM row of their palette.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "battle_pieces_cmp.h"
#include "field_canvas.h"

int CtBattlePiecesCmpOn(void) {
  static int on = -1;
  if (on < 0) { const char* e = getenv("CT_BATTLE_PIECESCMP"); on = (e && *e && *e != '0') ? 1 : 0; }
  return on;
}

static const char* const kCls[CT_BPCLS_N] = { "none", "pc", "enemy", "dissolve", "icon", "fx", "popup", "shadow", "trail",
                                              "cloud", "bracket", "hand" };

static int tagCls(uint8_t tag) {
  switch (tag & 15) {
    case CT_BOAMTAG_CELL: return (tag >> 4) < 3 ? CT_BPCLS_PC : CT_BPCLS_ENEMY;
    case CT_BOAMTAG_NUMBER: return CT_BPCLS_POPUP;
    case CT_BOAMTAG_ICON: return CT_BPCLS_ICON;
    case CT_BOAMTAG_FX: return CT_BPCLS_FX;
    case CT_BOAMTAG_SHADOW: return CT_BPCLS_SHADOW;
    case CT_BOAMTAG_TRAIL: return CT_BPCLS_TRAIL;
    case CT_BOAMTAG_CLOUD: return CT_BPCLS_CLOUD;
    default: return CT_BPCLS_NONE;
  }
}

static void rgbOf(uint16_t w, uint8_t* o) {                // BGR555 -> RGB888 as the painter converts (battle_draw.c bpBegin)
  o[0] = (uint8_t)(((w & 31) << 3) | ((w & 31) >> 2));
  o[1] = (uint8_t)((((w >> 5) & 31) << 3) | (((w >> 5) & 31) >> 2));
  o[2] = (uint8_t)((((w >> 10) & 31) << 3) | (((w >> 10) & 31) >> 2));
}

// The OBJ VRAM word `a`: the painter's image for $0000-$17FF, the field's image (the boot's sheet CC/E1B0 at $1800) past it.
static uint16_t vramWord(const uint16_t* obj, int a) {
  a &= 0x7FFF;
  if (obj && a < 0x1800) return obj[a];
  return g_fieldVram[a];
}
// 4bpp colour index of name `n` (9 bits), pixel (x, y) of its 8x8: OBJ names from word 0, the second table at $1000
// (MEASURED on the rule's cartridge, saves/gato_inbattle.state: D1/5EC2's bracket corner at word $0060 = name 06).
static int objPix(const uint16_t* obj, int n, int x, int y) {
  const int base = ((n & 0x100) ? 0x1000 : 0) + (n & 0xFF) * 16;
  const uint16_t p01 = vramWord(obj, base + y), p23 = vramWord(obj, base + 8 + y);
  const int b = 7 - x;
  return ((p01 >> b) & 1) | (((p01 >> (8 + b)) & 1) << 1) | (((p23 >> b) & 1) << 2) | (((p23 >> (8 + b)) & 1) << 3);
}

typedef struct { uint8_t rgb[3]; uint8_t idx, cls, on; } Px;
static int gFight;                                         // the run's fight, for the dumps' names
static Px gP[CAMH][256], gO[CAMH][256];

static void oamEntry(const uint16_t* obj, const uint8_t* cg, int x, int y, int name, int attr, int size, int cls) {
  const int pal = (attr >> 1) & 7, hf = (attr >> 6) & 1, vf = (attr >> 7) & 1;
  for (int dy = 0; dy < size; dy++) {
    const int row = (y + dy) & 0xFF;
    if (row >= CAMH) continue;
    const int sy = vf ? size - 1 - dy : dy;
    for (int dx = 0; dx < size; dx++) {
      const int col = x + dx;
      if (col < 0 || col >= 256) continue;
      const int sx = hf ? size - 1 - dx : dx;
      const int n = (name & 0x100) | ((((name >> 4) + (sy >> 3)) & 15) << 4) | ((name + (sx >> 3)) & 15);
      const int v = objPix(obj, n, sx & 7, sy & 7);
      if (!v) continue;
      Px* q = &gO[row][col];
      const int c = 0x100 + (pal * 16 + v) * 2;
      rgbOf((uint16_t)(cg[c] | (cg[c + 1] << 8)), q->rgb);
      q->idx = (uint8_t)v; q->cls = (uint8_t)cls; q->on = 1;
    }
  }
}

// The two layers, of the pieces / entries of class `only` (-1: all).
static void layersDraw(const CtFramePieces* fp, const uint8_t* pcls, const CtBattleHost* live, const uint8_t* img,
                       const uint8_t* tags, const uint16_t* obj, const uint8_t* cg, int only) {
  memset(gP, 0, sizeof gP); memset(gO, 0, sizeof gO);
  for (int i = 0; i < fp->n; i++) {                        // the pieces, in their plot order (back to front)
    const CtFramePiece* p = &fp->e[i];
    const int cls = pcls[i] < CT_BPCLS_N ? pcls[i] : 0;
    // (a corpse's dissolve is its enemy's cells on the OAM: the two classes are one there)
    const int k = cls == CT_BPCLS_DISSOLVE ? CT_BPCLS_ENEMY : cls;
    if (p->kind != CT_PIECE_OBJ || (only >= 0 && k != only)) continue;
    for (int dy = 0; dy < p->size; dy++)
      for (int dx = 0; dx < p->size; dx++) {
        const int v = p->px[dy][dx], X = p->x + dx, Y = p->y + dy;
        if (!v || X < 0 || X >= 256 || Y < 0 || Y >= CAMH) continue;
        Px* q = &gP[Y][X];
        memcpy(q->rgb, p->rgb[v], 3); q->idx = (uint8_t)v; q->cls = (uint8_t)cls; q->on = 1;
      }
  }
  for (int e = 127; e >= 0; e--) {                         // the OAM, the last entry first (entry 0 on top)
    int x, y, name, attr, size, cls;
    if (e < 4) {                                           // entries 0-3: the main loop's (C1), from the host's latch --
      if (live->handVisShown & (1 << e)) {                 //   the port keeps them there, not in its $0700
        x = live->handOamShown[e].x; y = live->handOamShown[e].y; name = 0x00; attr = live->handOamShown[e].attr;
        size = 16; cls = CT_BPCLS_HAND;
      } else if (live->brkOnShown) {
        x = live->brkOamShown[e].x; y = live->brkOamShown[e].y; name = live->brkOamShown[e].name;
        attr = live->brkOamShown[e].attr; size = 16; cls = CT_BPCLS_BRACKET;
      } else continue;
    } else {
      const uint8_t* hi = img + 0x200;                     // (the high table: $0900, at the image's 0x200)
      const int hb = (hi[e >> 2] >> (2 * (e & 3))) & 3;
      x = img[4 * e] | ((hb & 1) << 8); if (x >= 256) x -= 512;
      y = img[4 * e + 1]; name = img[4 * e + 2]; attr = img[4 * e + 3]; size = (hb & 2) ? 16 : 8;
      cls = tagCls(tags[e]);
    }
    if (only >= 0 && cls != only) continue;
    oamEntry(obj, cg, x, y, name | ((attr & 1) << 8), attr, size, cls);
  }
}
static void layersCmp(long* drawn, long* dc, long* di, long* dp, long* nd) {
  for (int y = 0; y < CAMH; y++)
    for (int x = 0; x < 256; x++) {
      const Px *p = &gP[y][x], *o = &gO[y][x];
      if (p->on) drawn[p->cls]++;
      if (!p->on && !o->on) continue;
      const int cls = p->on ? p->cls : o->cls;
      if (p->on != o->on) { dc[cls]++; (*nd)++; }
      else if (p->idx != o->idx) { di[cls]++; (*nd)++; }
      else if (memcmp(p->rgb, o->rgb, 3)) { dp[cls]++; (*nd)++; }
    }
}

void CtBattlePiecesCmp(const CtFramePieces* fp, const CtBattleHost* live, const CtBattleHost* shown) {
  if (!CtBattlePiecesCmpOn() || !fp || !live) return;
  const uint8_t *img = NULL, *tags = NULL;
  const int of = CtBattleOamShipped(live, &img, &tags);
  const uint16_t* obj = CtBattleObjVramImage();
  if (of < 0 || !img) { printf("piecescmp b%d none (no shipped image)\n", live->frames); return; }
  const uint8_t* cg = live->fxCgram;                       // the CGRAM the NMI shipped (CD/08B4 -> CF/E3C0)
  const uint8_t* pcls = CtBattlePieceClasses();
  static int lastB = -1;                                   // (the run's fights, counted from 0: a battle frame that
  if (lastB >= 0 && live->frames < lastB) gFight++;        //  goes back begins the next)
  lastB = live->frames;
  long rows[CT_BPCLS_N] = { 0 }, npc[CT_BPCLS_N] = { 0 }, nent[CT_BPCLS_N] = { 0 };
  unsigned palm[CT_BPCLS_N] = { 0 };                       // the OBJ palettes each class's pieces use (bit p)
  for (int i = 0; i < fp->n; i++) {                        // each piece's colours against its palette's shipped row
    const CtFramePiece* p = &fp->e[i];
    if (p->kind != CT_PIECE_OBJ) continue;
    const int cls = pcls[i] < CT_BPCLS_N ? pcls[i] : 0;
    npc[cls]++;
    if (p->pal >= 0 && p->pal < 8) palm[cls] |= 1u << p->pal;
    if (p->pal >= 0 && p->pal < 8) {
      for (int v = 1; v < 16; v++) {
        const int c = 0x100 + (p->pal * 16 + v) * 2; uint8_t o[3];
        rgbOf((uint16_t)(cg[c] | (cg[c + 1] << 8)), o);
        if (memcmp(o, p->rgb[v], 3)) { rows[cls]++; break; }
      }
    } else rows[cls]++;
  }
  for (int e = 4; e < 128; e++) if (img[4 * e + 1] != 0xF0) nent[tagCls(tags[e])]++;
  long drawn[CT_BPCLS_N] = { 0 }, dc[CT_BPCLS_N] = { 0 }, di[CT_BPCLS_N] = { 0 }, dp[CT_BPCLS_N] = { 0 }, nd = 0;
  layersDraw(fp, pcls, live, img, tags, obj, cg, -1);      // the whole layer: its total
  layersCmp(drawn, dc, di, dp, &nd);
  { // CT_BATTLE_PIECESCMP_DUMP=<prefix> + CT_BATTLE_PIECESCMP_AT=<b,b,..>: what this check read for those pictures, to
    // lay beside the cartridge's (tools/battle_pieces_cmp.py --oracle): <prefix>_b<N>.bpc = "BPC1", the OAM image (0x220),
    // the entries' tags (128), entries 0-3 as the check drew them (4 x [on x y name attr]), the OBJ VRAM words $0000-$1FFF
    // as the check read them, the shipped CGRAM (512), then the pieces: n, and per OBJ piece [class x(int16) y(int16)
    // size hflip vflip pal px[256] rgb[48]].
    const char* dp0 = getenv("CT_BATTLE_PIECESCMP_DUMP"); const char* at = getenv("CT_BATTLE_PIECESCMP_AT");
    int want = 0;
    for (const char* q = at; q && *q; ) { if (atoi(q) == live->frames || !strcmp(q, "all")) want = 1; q = strchr(q, ','); if (q) q++; }
    if (dp0 && want) {
      char fn[512]; snprintf(fn, sizeof fn, "%s_%d_b%d.bpc", dp0, gFight, live->frames);
      FILE* f = fopen(fn, "wb");
      if (f) {
        fwrite("BPC1", 1, 4, f); fwrite(img, 1, 0x220, f); fwrite(tags, 1, 128, f);
        for (int e = 0; e < 4; e++) {
          uint8_t r[5] = { 0 };
          if (live->handVisShown & (1 << e)) { r[0] = 2; r[1] = live->handOamShown[e].x; r[2] = live->handOamShown[e].y; r[4] = live->handOamShown[e].attr; }
          else if (live->brkOnShown) { r[0] = 1; r[1] = live->brkOamShown[e].x; r[2] = live->brkOamShown[e].y; r[3] = live->brkOamShown[e].name; r[4] = live->brkOamShown[e].attr; }
          fwrite(r, 1, 5, f);
        }
        for (int w = 0; w < 0x2000; w++) { uint16_t v = vramWord(obj, w); uint8_t b2[2] = { (uint8_t)v, (uint8_t)(v >> 8) }; fwrite(b2, 1, 2, f); }
        fwrite(cg, 1, 512, f);
        int32_t n = 0;
        for (int i = 0; i < fp->n; i++) if (fp->e[i].kind == CT_PIECE_OBJ) n++;
        fwrite(&n, 4, 1, f);
        for (int i = 0; i < fp->n; i++) {
          const CtFramePiece* p = &fp->e[i];
          if (p->kind != CT_PIECE_OBJ) continue;
          uint8_t h[9] = { pcls[i], (uint8_t)p->x, (uint8_t)((uint16_t)p->x >> 8), (uint8_t)p->y, (uint8_t)((uint16_t)p->y >> 8),
                           p->size, p->hflip, p->vflip, (uint8_t)p->pal };
          fwrite(h, 1, 9, f); fwrite(p->px, 1, 256, f); fwrite(p->rgb, 1, 48, f);
        }
        fclose(f);
      }
    }
  }
  char line[2048]; int k = snprintf(line, sizeof line, "piecescmp b%d oam%d pieces %d vram %s diff %ld |", live->frames, of, fp->n,
                                  obj ? "image" : "none", nd);
  for (int c = 1; c < CT_BPCLS_N && k < (int)sizeof line - 100; c++) {   // ...and each class alone on both sides
    if ((!npc[c] && !nent[c]) || c == CT_BPCLS_DISSOLVE) continue;   // (the dissolve: with the enemy's cells)
    long d2[CT_BPCLS_N] = { 0 }, c2[CT_BPCLS_N] = { 0 }, i2[CT_BPCLS_N] = { 0 }, p2[CT_BPCLS_N] = { 0 }, n2 = 0;
    layersDraw(fp, pcls, live, img, tags, obj, cg, c);
    layersCmp(d2, c2, i2, p2, &n2);
    if (c == CT_BPCLS_ENEMY) { d2[c] += d2[CT_BPCLS_DISSOLVE]; c2[c] += c2[CT_BPCLS_DISSOLVE]; i2[c] += i2[CT_BPCLS_DISSOLVE];
                               p2[c] += p2[CT_BPCLS_DISSOLVE]; }
    k += snprintf(line + k, sizeof line - (size_t)k, " %s=%ld/%ld:c%ld,i%ld,p%ld,r%ld,n%ld/%ld,m%02X", kCls[c], n2, d2[c],
                  c2[c], i2[c], p2[c], rows[c], npc[c], nent[c], palm[c]);
    if (c == CT_BPCLS_ENEMY && npc[CT_BPCLS_DISSOLVE])
      k += snprintf(line + k, sizeof line - (size_t)k, " dissolve=r%ld,n%ld,m%02X", rows[CT_BPCLS_DISSOLVE], npc[CT_BPCLS_DISSOLVE],
                    palm[CT_BPCLS_DISSOLVE]);
  }
  printf("%s\n", line);
  (void)shown;
}
