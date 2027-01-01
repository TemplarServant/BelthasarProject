// field_bpieces_oam.c - the fight's sprite pieces from the OAM the NMI shipped, through the fight's OBJ VRAM image and
// the shipped CGRAM (docs/DECOUPLING_PLAN.md "The battle's sprites", P3; disasm/notes/battle_oam_build.md sec. 8).
//
// The recorder (fight_figures.c) records one piece per OAM entry, in the walk's order, with the OBJ priority context, the
// frames between's owner and the priority pass's SNAP / STAMP marks around it (frame.h CtFramePieces). The OAM the
// port builds (battle_oam.c CtBattleOamBuild, the ROM's CE/F066 + CF/E83A on the compose's copy; battle.c keeps the
// image the last OAM-shipping NMI sent, CtBattleOamShipped) lays the same entries. Here each recorded piece takes
// what its entry shows on the PPU. The shipped OAM is published as the fight's CtFrameObjs (frame.h, the field's sprite
// part): the 128 entries, tilePx = the 512 names' 4bpp pixels from the OBJ VRAM image (name bit 8: the second table at
// word $1000, so name n is tile n), pal = the shipped CGRAM's OBJ rows (CGRAM $100); each recorded piece then points at
// its entry (CT_PIECE_SRC_OBJS) and the compositor (battle_pieces.c, plot()) takes the entry's tiles (the 2x2 names of a
// 16x16, flips applied), colours, palette and priority from there. The list's order, its marks and its line limits are
// untouched, so the compositor runs as it did.
//
// A piece's entry is the one the fight's list names (fight_list.h: recorded by the builder as it lays the entries) for its
// combatant, its kind and its place in the run. A piece the list does not name keeps the painter's pixels.
//
// A corpse's dissolve is the OAM's since the image takes CD/3ED2's level packets (fight_obj_vram.c battleObjDissolveLevels):
// MEASURED, tools/roly_dissolve_cmp.py --oam, every picture -2..+45 the cartridge's (battle_oam_build.md sec. 9).
// Left the painter's (battle_oam_build.md sec. 8; the status icon is the OAM's since object_list_above_oam.md sec. 8.2):
//   * a combatant whose hurt flash the port raises itself (no parsed script, battle.c's fallback route): no OAM
//     attribute carries it, the painter draws op 69's ROM row (fight_figures.c battleFlashPalFor(h, -1)).
// A run-off's fade (h->palK, which the painter applies to an enemy's E4 record) is the OAM's too: the objslot service
// writes the live page the NMI ships -- MEASURED, tools/battle_picture_seq_cmp.py forest-flee with the image seeded,
// 301 of 301 pictures the cartridge's either way, the enemies' 1,176 pieces under the factor unchanged.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "field_bpieces_oam.h"
#include "battle_pieces_cmp.h"
#include "battle_oam_check.h"
#include "fight_list.h"
#include "field_canvas.h"

enum { OAM_HI_TABLE = 0x200,      // the image's high table ($0900 at offset 0x200)
       CGRAM_OBJ = 0x100,         // the OBJ palettes' first byte in CGRAM
       OBJ_NAME_HI = 0x100,       // name bit 8: the second name table ...
       OBJ_TABLE2_WORD = 0x1000,  // ... at VRAM word $1000
       OBJ_IMAGE_WORDS = 0x1800 };// the fight's image: words $0000-$17FF

uint16_t CtBattleObjVramWord(const uint16_t* obj, int a) {
  a &= 0x7FFF;
  if (obj && a < OBJ_IMAGE_WORDS) return obj[a];
  return g_fieldVram[a];
}
int CtBattleObjPix(const uint16_t* obj, int n, int x, int y) {
  const int base = ((n & OBJ_NAME_HI) ? OBJ_TABLE2_WORD : 0) + (n & 0xFF) * 16;
  const uint16_t p01 = CtBattleObjVramWord(obj, base + y), p23 = CtBattleObjVramWord(obj, base + 8 + y);
  const int b = 7 - x;
  return ((p01 >> b) & 1) | (((p01 >> (8 + b)) & 1) << 1) | (((p23 >> b) & 1) << 2) | (((p23 >> (8 + b)) & 1) << 3);
}
int CtBattleOamTagClass(uint8_t tag) {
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
int CtBattleOamEntryAt(const CtBattleHost* live, const uint8_t* img, const uint8_t* tags, int e, CtBattleOamEnt* o) {
  if (e < 4) {                                             // entries 0-3: the main loop's (C1), the host's latch
    if (live->handVisShown & (1 << e)) {
      o->x = live->handOamShown[e].x; o->y = live->handOamShown[e].y; o->name = 0x00; o->attr = live->handOamShown[e].attr;
      o->size = 16; o->cls = CT_BPCLS_HAND; o->cmb = -1;
    } else if (live->brkOnShown) {
      o->x = live->brkOamShown[e].x; o->y = live->brkOamShown[e].y; o->name = live->brkOamShown[e].name;
      o->attr = live->brkOamShown[e].attr; o->size = 16; o->cls = CT_BPCLS_BRACKET; o->cmb = -1;
    } else return 0;
    o->name |= (o->attr & 1) << 8;
    return 1;
  }
  const uint8_t* hi = img + OAM_HI_TABLE;
  const int hb = (hi[e >> 2] >> (2 * (e & 3))) & 3;
  o->x = img[4 * e] | ((hb & 1) << 8); if (o->x >= 256) o->x -= 512;
  o->y = img[4 * e + 1]; o->attr = img[4 * e + 3]; o->name = img[4 * e + 2] | ((o->attr & 1) << 8);
  o->size = (hb & 2) ? 16 : 8;
  o->cls = CtBattleOamTagClass(tags[e]); o->cmb = tags[e] >> 4;
  return 1;
}

int CtBattlePiecesSrcOam(void) {
  static int on = -1;
  if (on < 0) { const char* e = getenv("CT_BATTLE_PIECES_SRC"); on = (e && !strcmp(e, "painter")) ? 0 : 1; }
  return on;
}

// What the OAM path does not draw (the file's head): the painter keeps these pieces.
static int painterOnly(int cls, const CtBattleOamEnt* en, const CtBattleHost* h) {
  static int all = -1;                                     // CT_BATTLE_PIECES_OAMALL=1: those too (a measurement switch)
  if (all < 0) { const char* e = getenv("CT_BATTLE_PIECES_OAMALL"); all = (e && *e && *e != '0') ? 1 : 0; }
  if (all) return 0;
  if ((cls == CT_BPCLS_PC || cls == CT_BPCLS_ENEMY || cls == CT_BPCLS_TRAIL) && h && en && en->cmb < 11) {
    const int c = en->cmb;
    if (h->fxFlashPal >= 0 && !(h->fxScriptFlashMask & (1 << c)) && (c < 3 ? h->fxFlashPal == 5 + c : h->flashTarget == c))
      return 1;                                            // (the port's own hurt flash: fight_figures.c battleFlashPalFor(h, -1))
  }
  return 0;
}

static void rgbOf(uint16_t w, uint8_t* o) {                // BGR555 -> RGB888 as the painter converts (fight_figures.c bpBegin)
  o[0] = (uint8_t)(((w & 31) << 3) | ((w & 31) >> 2));
  o[1] = (uint8_t)((((w >> 5) & 31) << 3) | (((w >> 5) & 31) >> 2));
  o[2] = (uint8_t)((((w >> 10) & 31) << 3) | (((w >> 10) & 31) >> 2));
}

// The piece entry `en` paints, through the image `obj` and the CGRAM `cg`.
static void pieceOfEntry(CtFramePiece* p, const CtBattleOamEnt* en, const uint16_t* obj, const uint8_t* cg) {
  const int size = en->size, hf = (en->attr >> 6) & 1, vf = (en->attr >> 7) & 1, pal = (en->attr >> 1) & 7;
  for (int dy = 0; dy < size; dy++) {
    const int sy = vf ? size - 1 - dy : dy;
    for (int dx = 0; dx < size; dx++) {
      const int sx = hf ? size - 1 - dx : dx;
      const int n = (en->name & OBJ_NAME_HI) | ((((en->name >> 4) + (sy >> 3)) & 15) << 4) | ((en->name + (sx >> 3)) & 15);
      p->px[dy][dx] = (uint8_t)CtBattleObjPix(obj, n, sx & 7, sy & 7);
    }
  }
  for (int v = 0; v < 16; v++) {
    const int c = CGRAM_OBJ + (pal * 16 + v) * 2;
    rgbOf((uint16_t)(cg[c] | (cg[c + 1] << 8)), p->rgb[v]);
  }
  p->pal = (int8_t)pal;
  if (p->prio >= 0) p->prio = (int8_t)((en->attr >> 4) & 3);   // (-1: drawn where no priority is kept)
}

// The shipped OAM as the fight's sprite part: entries 4-127 from the image, 0-3 from the host's latch when it shows the
// hand or the bracket (else the image's bytes); the 512 names through the OBJ VRAM image; the shipped CGRAM's OBJ rows.
static void frameObjsFill(CtFrameObjs* fo, const CtBattleHost* live, const uint8_t* img, const uint8_t* tags,
                          const uint16_t* obj, const uint8_t* cg) {
  fo->nfig = 0;
  for (int e = 0; e < 128; e++) {
    CtFrameObj* q = &fo->e[e];
    CtBattleOamEnt en;
    if (!CtBattleOamEntryAt(live, img, tags, e, &en)) {    // (entries 0-3 nobody latched: what the image holds)
      const int hb = (img[OAM_HI_TABLE + (e >> 2)] >> (2 * (e & 3))) & 3;
      en.x = img[4 * e] | ((hb & 1) << 8); if (en.x >= 256) en.x -= 512;
      en.y = img[4 * e + 1]; en.attr = img[4 * e + 3]; en.name = img[4 * e + 2] | ((en.attr & 1) << 8);
      en.size = (hb & 2) ? 16 : 8;
    }
    q->x = (int16_t)en.x; q->y = (uint8_t)en.y; q->size = (uint8_t)en.size; q->tile = (uint16_t)(en.name & 0x1FF);
    q->hflip = (uint8_t)((en.attr >> 6) & 1); q->vflip = (uint8_t)((en.attr >> 7) & 1);
    q->pal = (uint8_t)((en.attr >> 1) & 7); q->prio = (uint8_t)((en.attr >> 4) & 3);
    q->sheet = -1; q->frame = q->unit = 0;
    q->owner = -1; q->ownerX = q->ownerY = 0; q->gated = 0;   // (the owners are the pieces': frame.h CtFramePiece)
  }
  for (int t = 0; t < 512; t++)
    for (int r = 0; r < 8; r++)
      for (int c = 0; c < 8; c++) fo->tilePx[t][r * 8 + c] = (uint8_t)CtBattleObjPix(obj, t, c, r);
  for (int pr = 0; pr < 8; pr++)
    for (int v = 0; v < 16; v++) {
      const int c = CGRAM_OBJ + (pr * 16 + v) * 2;
      rgbOf((uint16_t)(cg[c] | (cg[c + 1] << 8)), &fo->pal[pr][v * 3]);
    }
}

// The entry the fight's list names for a piece of class `cls` (-1: none).
static int entryListed(int cls, const CtFightKey* key) {
  int kind;
  switch (cls) {
    case CT_BPCLS_PC: case CT_BPCLS_ENEMY: case CT_BPCLS_DISSOLVE: kind = CT_BOAMTAG_CELL; break;   // (a corpse's cells are its enemy's)
    case CT_BPCLS_POPUP: kind = CT_BOAMTAG_NUMBER; break;
    case CT_BPCLS_ICON: kind = CT_BOAMTAG_ICON; break;
    case CT_BPCLS_FX: kind = CT_BOAMTAG_FX; break;
    case CT_BPCLS_SHADOW: kind = CT_BOAMTAG_SHADOW; break;
    case CT_BPCLS_TRAIL: kind = CT_BOAMTAG_TRAIL; break;
    case CT_BPCLS_CLOUD: kind = CT_BOAMTAG_CLOUD; break;
    case CT_BPCLS_BRACKET: case CT_BPCLS_HAND: return key->at;   // (entries 0-3: the menu's)
    default: return -1;
  }
  return CtFightListEntry(CtFightDraws(), key->cmb, kind, key->slot, key->at);
}

// ---- CT_FIGHTLISTCHECK: the entry the list names beside the one a search by place finds, piece by piece ----
// The search: the first entry, back to front (127 down to 0: the order the walk paints), not yet paired, of the piece's
// class at its place (x mod 512, y mod 256, size, flips).
// ...and the list against the image: each entry of a run was laid as the run says (the builder's tag), and no entry stands
// on the picture outside the runs. One line at exit; a line per difference, the first 40. object_list_above_oam.md sec. 8.
static struct {
  int on;
  long pictures, badPictures, pieces, other, unlisted, unplaced, laid, badTag, outside, said, cls[CT_BPCLS_N];
} s_chk = { .on = -1 };
static const char* const kClsName[CT_BPCLS_N] = { "none", "pc", "enemy", "dissolve", "icon", "fx", "popup", "shadow",
                                                  "trail", "cloud", "bracket", "hand" };
static void checkReport(void) {
  printf("fightlist: %ld pictures, %ld pieces: another entry on %ld, not in the list %ld, no entry at the place %ld, pictures with "
         "one %ld; %ld entries listed, %ld laid by another, %ld shown outside the list |", s_chk.pictures, s_chk.pieces, s_chk.other,
         s_chk.unlisted, s_chk.unplaced, s_chk.badPictures, s_chk.laid, s_chk.badTag, s_chk.outside);
  for (int c = 0; c < CT_BPCLS_N; c++) if (s_chk.cls[c]) printf(" %s=%ld", kClsName[c], s_chk.cls[c]);
  printf("\n");
}
static int checkOn(void) {
  if (s_chk.on < 0) { const char* v = getenv("CT_FIGHTLISTCHECK"); s_chk.on = v && *v && *v != '0'; if (s_chk.on) atexit(checkReport); }
  return s_chk.on;
}
static struct { CtBattleOamEnt e; int idx, used; } s_ent[128];
static int s_nent;
static int entryPlaced(const CtFramePiece* p, int cls) {
  const int ecls = cls == CT_BPCLS_DISSOLVE ? CT_BPCLS_ENEMY : cls;   // (a corpse's cells are its enemy's entries)
  for (int j = 0; j < s_nent; j++) {
    const CtBattleOamEnt* en = &s_ent[j].e;
    if (s_ent[j].used || en->cls != ecls || en->size != p->size || ((en->x - p->x) & 0x1FF) || ((en->y - p->y) & 0xFF)
        || ((en->attr >> 6) & 1) != p->hflip || ((en->attr >> 7) & 1) != p->vflip) continue;
    s_ent[j].used = 1;
    return s_ent[j].idx;
  }
  return -1;
}
static int checkPiece(int frame, const CtFramePiece* p, int cls, const CtFightKey* key, int listed) {   // (-1: none)
  const int placed = entryPlaced(p, cls);
  s_chk.pieces++; s_chk.cls[cls]++;
  if (placed == listed && placed >= 0) return 0;
  if (placed < 0) s_chk.unplaced++; else if (listed < 0) s_chk.unlisted++; else s_chk.other++;
  if (s_chk.said++ < 40)
    printf("fightlist b%d %s cmb %d run %d.%d at %d,%d size %d: the place says %d, the list %d\n", frame, kClsName[cls], key->cmb,
           key->slot, key->at, p->x, p->y, p->size, placed, listed);
  return 1;
}
static void checkImage(const CtBattleHost* live, const uint8_t* img, const uint8_t* tags) {
  const CtFightDrawList* l = CtFightDraws(); uint8_t in[128] = { 0 };
  for (int i = 0; i < l->n; i++)
    for (int k = 0; k < l->e[i].count; k++) {
      const int e = l->e[i].first + k, cmb = l->e[i].cmb < 0 ? 0 : l->e[i].cmb;
      s_chk.laid++; s_chk.badTag += in[e] || tags[e] != (l->e[i].kind | cmb << 4); in[e] = 1;
    }
  for (int e = 4; e < 128; e++) s_chk.outside += !in[e] && img[4 * e + 1] != 0xF0;
  s_nent = 0;
  for (int e = 127; e >= 0; e--)
    if (CtBattleOamEntryAt(live, img, tags, e, &s_ent[s_nent].e)) { s_ent[s_nent].idx = e; s_ent[s_nent++].used = 0; }
}

int CtBattlePiecesFromOam(CtFramePieces* fp, CtFrameObjs* fo, const uint8_t* pcls, const CtBattleHost* live,
                          const CtBattleOamShip* ship, const CtBattleHost* shown, int* kept) {
  if (kept) *kept = 0;
  if (!fp || !fo || !pcls || !live || !CtBattlePiecesSrcOam()) return 0;
  const uint8_t *const img = ship->img, *const tags = ship->tags;
  const uint16_t* obj = CtBattleObjVramImage();
  if (ship->f < 0 || !img || !obj) return 0;   // (no image: a WRAM seed with no VRAM)
  frameObjsFill(fo, live, img, tags, obj, live->fxCgram);
  static int trace = -1;
  if (trace < 0) { const char* t = getenv("CT_BATTLE_PIECES_SRCTRACE"); trace = (t && *t) ? atoi(t) : 0; }
  int dPx[CT_BPCLS_N] = { 0 }, dRgb[CT_BPCLS_N] = { 0 }, dPal[CT_BPCLS_N] = { 0 }, dPr[CT_BPCLS_N] = { 0 }, nCls[CT_BPCLS_N] = { 0 },
      kCls[CT_BPCLS_N] = { 0 };
  int nsw = 0, nkeep = 0, nDiff = 0;
  const int check = checkOn();
  if (check) checkImage(live, img, tags);
  for (int i = 0; i < fp->n; i++) {
    CtFramePiece* p = &fp->e[i];
    if (p->kind != CT_PIECE_OBJ) continue;
    const int cls = pcls[i] < CT_BPCLS_N ? pcls[i] : CT_BPCLS_NONE;
    const CtFightKey* key = &CtBattlePieceKeys()[i];
    const int e = entryListed(cls, key);
    CtBattleOamEnt en;
    if (check) nDiff += checkPiece(live->frames, p, cls, key, e);
    if (e < 0 || !CtBattleOamEntryAt(live, img, tags, e, &en) || painterOnly(cls, &en, shown)) { nkeep++; kCls[cls]++; continue; }
    if (trace) {                                           // (the painter's piece against the entry's: what moves)
      static CtFramePiece q; q = *p;
      pieceOfEntry(&q, &en, obj, live->fxCgram);
      int px = 0, rgb = 0;
      for (int y = 0; y < p->size; y++)
        for (int x = 0; x < p->size; x++) {
          const int v = p->px[y][x], w = q.px[y][x];
          if (v != w) px++;
          else if (v && memcmp(p->rgb[v], q.rgb[v], 3)) rgb++;
        }
      if (trace > 1 && (px || rgb)) printf("piecesrc b%d piece %d cls %d at %d,%d size %d: entry name %03X attr %02X, %d px\n",
                                           live->frames, i, cls, p->x, p->y, p->size, en.name, en.attr, px);
      nCls[cls]++; dPx[cls] += px != 0; dRgb[cls] += rgb != 0; dPal[cls] += q.pal != p->pal; dPr[cls] += q.prio != p->prio;
    }
    p->src = CT_PIECE_SRC_OBJS; p->obj = (uint8_t)e;      // (its pixels, palette and priority: fo's entry)
    nsw++;
  }
  if (check) { s_chk.pictures++; s_chk.badPictures += nDiff != 0; }
  if (kept) *kept = nkeep;
  if (trace) {                                             // CT_BATTLE_PIECES_SRCTRACE: one line a picture
    printf("piecesrc b%d switched %d kept %d |", live->frames, nsw, nkeep);
    for (int c = 0; c < CT_BPCLS_N; c++)
      if (nCls[c] || kCls[c]) printf(" %s=%d:px%d,rgb%d,pal%d,prio%d,kept%d", kClsName[c], nCls[c], dPx[c], dRgb[c], dPal[c], dPr[c], kCls[c]);
    printf("\n");
  }
  return nsw;
}
