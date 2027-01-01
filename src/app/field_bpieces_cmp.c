// field_bpieces_cmp.c - a CHECK, not the picture (battle_pieces_cmp.h; disasm/notes/battle_oam_build.md sec. 7). For one
// fight picture: the sprite layer the pieces paint (the painter's pixels and colours, frame.h CtFramePieces) against the
// sprite layer the built OAM paints through the port's OBJ VRAM image and its shipped CGRAM -- the source the pieces are
// to take (sec. 4 "Step 1"). Both on a blank 256 x 224 layer, no BG, no priority against BG, no line limits, so what
// differs is the pieces' content alone. One line a picture:
//
//   piecescmp b<frame> oam<f> pieces <n> diff <d> drawn <dd> from-oam <s> kept <k> | <class>=<px differing>/<px drawn>:c<coverage>,i<index>,p<colour>,r<rows> ..
//
// Since the source switch (field_bpieces_oam.c, battle_oam_build.md sec. 8) the picture draws the pieces with the OAM's
// tiles and colours: <d> and the class lines are the PAINTER's pieces (as recorded, before the switch) against the OAM
// layer -- the painter is still the list's order and the fallback --, <dd> the pieces the picture draws against it, <s>
// the pieces switched and <k> those left the painter's.
// px drawn = the pixels the pieces of that class win on their layer; a differing pixel is charged to the class of the
// piece on top there, or, where no piece is, to the class of the OAM entry on top (the builder's tag); c = one layer has
// a pixel where the other has none, i = both have one with another colour index, p = the same index in another colour.
// r<rows> = the class's pieces whose sixteen colours (1-15) are not the shipped CGRAM row of their palette.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "battle_pieces_cmp.h"
#include "field_canvas.h"
#include "field_bpieces_oam.h"

int CtBattlePiecesCmpOn(void) {
  static int on = -1;
  if (on < 0) { const char* e = getenv("CT_BATTLE_PIECESCMP"); on = (e && *e && *e != '0') ? 1 : 0; }
  return on;
}

static const char* const kCls[CT_BPCLS_N] = { "none", "pc", "enemy", "dissolve", "icon", "fx", "popup", "shadow", "trail",
                                              "cloud", "bracket", "hand" };

static void rgbOf(uint16_t w, uint8_t* o) {                // BGR555 -> RGB888 as the painter converts (fight_figures.c bpBegin)
  o[0] = (uint8_t)(((w & 31) << 3) | ((w & 31) >> 2));
  o[1] = (uint8_t)((((w >> 5) & 31) << 3) | (((w >> 5) & 31) >> 2));
  o[2] = (uint8_t)((((w >> 10) & 31) << 3) | (((w >> 10) & 31) >> 2));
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
      const int v = CtBattleObjPix(obj, n, sx & 7, sy & 7);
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
    CtBattleOamEnt en;
    if (!CtBattleOamEntryAt(live, img, tags, e, &en) || (only >= 0 && en.cls != only)) continue;
    oamEntry(obj, cg, en.x, en.y, en.name, en.attr, en.size, en.cls);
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

void CtBattlePiecesCmp(const CtFramePieces* fp, const CtFramePieces* drawnFp, int switched, int kept, const CtBattleHost* live,
                       const CtBattleOamShip* ship, const CtBattleHost* shown) {
  if (!CtBattlePiecesCmpOn() || !fp || !drawnFp || !live) return;
  const uint8_t *const img = ship->img, *const tags = ship->tags;
  const int of = ship->f;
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
  for (int e = 4; e < 128; e++) if (img[4 * e + 1] != 0xF0) nent[CtBattleOamTagClass(tags[e])]++;
  long drawn[CT_BPCLS_N] = { 0 }, dc[CT_BPCLS_N] = { 0 }, di[CT_BPCLS_N] = { 0 }, dp[CT_BPCLS_N] = { 0 }, nd = 0;
  layersDraw(fp, pcls, live, img, tags, obj, cg, -1);      // the whole layer: its total
  layersCmp(drawn, dc, di, dp, &nd);
  long ndDrawn = 0;                                        // ...and the pieces the picture draws (the switch's), whole
  { long d3[CT_BPCLS_N] = { 0 }, c3[CT_BPCLS_N] = { 0 }, i3[CT_BPCLS_N] = { 0 }, p3[CT_BPCLS_N] = { 0 };
    layersDraw(drawnFp, pcls, live, img, tags, obj, cg, -1);
    layersCmp(d3, c3, i3, p3, &ndDrawn); }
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
        for (int w = 0; w < 0x2000; w++) { uint16_t v = CtBattleObjVramWord(obj, w); uint8_t b2[2] = { (uint8_t)v, (uint8_t)(v >> 8) }; fwrite(b2, 1, 2, f); }
        fwrite(cg, 1, 512, f);
        int32_t n = 0;                                     // (the pieces the picture draws)
        for (int i = 0; i < drawnFp->n; i++) if (drawnFp->e[i].kind == CT_PIECE_OBJ) n++;
        fwrite(&n, 4, 1, f);
        for (int i = 0; i < drawnFp->n; i++) {
          const CtFramePiece* p = &drawnFp->e[i];
          if (p->kind != CT_PIECE_OBJ) continue;
          uint8_t h[9] = { pcls[i], (uint8_t)p->x, (uint8_t)((uint16_t)p->x >> 8), (uint8_t)p->y, (uint8_t)((uint16_t)p->y >> 8),
                           p->size, p->hflip, p->vflip, (uint8_t)p->pal };
          fwrite(h, 1, 9, f); fwrite(p->px, 1, 256, f); fwrite(p->rgb, 1, 48, f);
        }
        fclose(f);
      }
    }
  }
  char line[2048]; int k = snprintf(line, sizeof line, "piecescmp b%d oam%d pieces %d vram %s diff %ld drawn %ld from-oam %d kept %d |",
                                  live->frames, of, fp->n, obj ? "image" : "none", nd, ndDrawn, switched, kept);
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
