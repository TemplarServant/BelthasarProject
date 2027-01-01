// The asset harness: the packed field's demo and summaries (--datfield, --field, --scenefromdat), --datverify,
// --textdump, the lz and sheet checks, and the asset-pack writers (--lzpack, --animoplen, --lzassets, --tabassets).
// Moved out of main.c (docs/ROADMAP.md D8), unchanged. ct only.
#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>
#include "rom_verify.h"
#include "ct_cpu_infra.h"
#include "dma.h"
#include "ct_shadow.h"
#include "harness_sweep_field.h"
#include "harness_sweep_battle.h"
#include "harness_util.h"
#include "harness_fieldcheck.h"
#include "harness_ow.h"
#include "harness_seq.h"
#include "harness_probe.h"
#include "harness_audio.h"
#include "harness_portrun.h"
#include "harness_serve.h"
#include "main_args.h"
#include "lz.h"
#include "romview.h"
#include "scene.h"
#include "assets.h"
#include "ct_vm.h"
#include "oam.h"
#include "move.h"
#include "collision.h"
#include "audio.h"
#include "battle.h"   // --sweepaitarget: C1/B8BB's resolvers (CtBattleAiResolveList)
#include "statehandler.h"
#include "harness_assets.h"

// Read the packed field assets (actors/collision/exits/sprite-anim/font) for a scene via the C loader
// and summarize them.
int runDatField(const char* datPath, int scene) {
  CtAssets a;
  if (!CtAssetsOpen(&a, datPath)) { printf("FAIL: cannot open '%s'\n", datPath); return 2; }
  uint32_t ln = 0;
  const uint8_t* hdr = CtAssetGet(&a, CT_ASSET_SCENE_HEADER, (uint32_t)scene, &ln);
  uint32_t mi = hdr ? (uint32_t)(hdr[4] | (hdr[5] << 8)) : 0;
  const uint8_t* act = CtAssetGet(&a, CT_ASSET_ACTORS, (uint32_t)scene, &ln);
  const uint8_t* exi = CtAssetGet(&a, CT_ASSET_EXITS, (uint32_t)scene, &ln);
  const uint8_t* col = CtAssetGet(&a, CT_ASSET_COLLISION, mi, &ln);
  uint32_t flen = 0; const uint8_t* fnt = CtAssetGet(&a, CT_ASSET_FONT, 0, &flen);
  int nact = act ? act[0] : 0, nexi = exi ? exi[0] : 0;
  int cw = col ? col[0] : 0, ch = col ? col[1] : 0;
  printf("scene %d (map %u): %d actors, %d exits, collision %dx%d, font %u bytes\n",
         scene, mi, nact, nexi, cw, ch, fnt ? flen : 0);
  for (int i = 0; i < nact && i < 8; i++) {
    const uint8_t* p = act + 1 + (size_t)i * 8;
    uint32_t spr = p[1] | (p[2] << 8), x = p[3] | (p[4] << 8), y = p[5] | (p[6] << 8);
    uint32_t aln = 0; const uint8_t* an = CtAssetGet(&a, CT_ASSET_SPRITEANIM, spr, &aln);
    printf("  actor obj=%u sprite=%u pos=(%u,%u) facing=%u  idle=%df walk=%df\n",
           p[0], spr, x, y, p[7], an ? an[0] : 0, an ? an[1 + an[0] * 5] : 0);
  }
  for (int i = 0; i < nexi; i++) {                      // every exit, with its box (the packed record's +4 / +6)
    const uint8_t* p = exi + 1 + (size_t)i * 16;
    uint32_t x = p[0] | (p[1] << 8), y = p[2] | (p[3] << 8), dest = p[9] | (p[10] << 8);
    printf("  exit at (%u,%u) size %ux%u -> %s %u\n", x, y, p[4] | (p[5] << 8), p[6] | (p[7] << 8),
           p[8] ? "scene" : "world", dest);
  }
  CtAssetsClose(&a);
  return 0;
}

// ---- field demo: consume the packed field (actors/collision/exits/font) in C ----
static void fbPlot(uint8_t* px, int W, int H, int x, int y, int r, int g, int b) {
  if (x >= 0 && x < W && y >= 0 && y < H) {
    size_t o = ((size_t)y * W + x) * 3; px[o] = r; px[o + 1] = g; px[o + 2] = b;
  }
}
static void fbBox(uint8_t* px, int W, int H, int x0, int y0, int w, int h, int r, int g, int b, int fill) {
  for (int y = y0; y < y0 + h; y++)
    for (int x = x0; x < x0 + w; x++)
      if (fill || x == x0 || x == x0 + w - 1 || y == y0 || y == y0 + h - 1)
        fbPlot(px, W, H, x, y, r, g, b);
}
static int cSolidShape(int s, int sx, int sy) {     // engine shape (C0/9AD3), pixel -> subpixel
  return CtCollisionShapeSolid(s, sx << 4, sy << 4);
}
static int cZSolid(int z, int pz) {                  // engine._zsolid (C0/9C3B)
  if (z == 0) return 1;
  if (z == 3 || z == pz || pz == 3) return 0;
  return 1;
}
static int cGlyph(int ch) {                          // ASCII -> dialogue-font glyph index
  if (ch >= 'A' && ch <= 'Z') return ch - 'A';
  if (ch >= 'a' && ch <= 'z') return 26 + ch - 'a';
  if (ch >= '0' && ch <= '9') return 52 + ch - '0';
  switch (ch) { case '!': return 62; case '?': return 63; case '/': return 64; case ':': return 67;
    case '(': return 69; case ')': return 70; case '\'': return 71; case '.': return 72;
    case ',': return 73; case '-': return 75; default: return -1; }
}
static int cGlyphW(const uint8_t* font, int gi) {
  if (gi < 0) return 5;
  int w = 0; const uint8_t* g = font + gi * 24;
  for (int y = 0; y < 12; y++) {
    int b0 = g[y * 2], b1 = g[y * 2 + 1];
    for (int x = 7; x >= 0; x--) if (((b0 >> (7 - x)) & 1) | ((b1 >> (7 - x)) & 1)) { if (x + 1 > w) w = x + 1; break; }
  }
  return w ? w : 5;
}
static int cDrawGlyph(uint8_t* px, int W, int H, const uint8_t* font, int gi, int x, int y) {
  if (gi < 0) return 5;
  const uint8_t* g = font + gi * 24;
  for (int ry = 0; ry < 12; ry++) {
    int b0 = g[ry * 2], b1 = g[ry * 2 + 1];
    for (int rx = 0; rx < 8; rx++) {
      int c = ((b0 >> (7 - rx)) & 1) | (((b1 >> (7 - rx)) & 1) << 1);
      if (c) fbPlot(px, W, H, x + rx + 1, y + ry + 1, 24, 24, 56);          // drop shadow
    }
  }
  for (int ry = 0; ry < 12; ry++) {
    int b0 = g[ry * 2], b1 = g[ry * 2 + 1];
    for (int rx = 0; rx < 8; rx++) {
      int c = ((b0 >> (7 - rx)) & 1) | (((b1 >> (7 - rx)) & 1) << 1);
      if (c) fbPlot(px, W, H, x + rx, y + ry, c == 2 ? 64 : 248, c == 2 ? 72 : 248, c == 2 ? 120 : 248);
    }
  }
  return cGlyphW(font, gi) + 1;
}
static void cText(uint8_t* px, int W, int H, const uint8_t* font, const char* s, int x0, int y) {
  int x = x0;
  for (; *s; s++) {
    if (*s == '\n') { x = x0; y += 16; continue; }
    x += cDrawGlyph(px, W, H, font, cGlyph((unsigned char)*s), x, y);
  }
}

// `ct.exe --field <dat> [--scene N] [--out f.raw]`: render a field scene, place its actors, walk a
// player with collision and render text, all from ct_assets.dat (no ROM).
int runField(const char* datPath, int scene, const char* outPath) {
  CtAssets a;
  if (!CtAssetsOpen(&a, datPath)) { printf("FAIL: cannot open '%s'\n", datPath); return 2; }
  int W = 0, H = 0;
  uint8_t* px = CtRenderSceneFromAssets(&a, scene, 0, 1, 1, &W, &H);   // full map, blended
  if (!px) { printf("FAIL: render scene %d\n", scene); CtAssetsClose(&a); return 3; }
  uint32_t ln = 0;
  const uint8_t* hdr = CtAssetGet(&a, CT_ASSET_SCENE_HEADER, (uint32_t)scene, &ln);
  int mi = hdr ? (hdr[4] | (hdr[5] << 8)) : 0;
  const uint8_t* act = CtAssetGet(&a, CT_ASSET_ACTORS, (uint32_t)scene, &ln);
  int nact = act ? act[0] : 0;
  uint8_t* sidx = (uint8_t*)malloc(CT_SPR_W * CT_SPR_H); uint8_t spal[48]; int withSprite = 0;
  for (int i = 0; i < nact; i++) {                                    // real composited sprites
    const uint8_t* p = act + 1 + (size_t)i * 8;
    int spr = p[1] | (p[2] << 8), x = p[3] | (p[4] << 8), y = p[5] | (p[6] << 8), facing = p[7];
    uint32_t sl = 0, al = 0;
    const uint8_t* sb = CtAssetGet(&a, CT_ASSET_SPRITE, (uint32_t)spr, &sl);
    const uint8_t* an = CtAssetGet(&a, CT_ASSET_SPRITEANIM, (uint32_t)spr, &al);
    int af = (an && al && an[0] && facing < 4) ? an[1 + facing] : 0;  // standing frame by facing
    if (sb && CtComposeSprite(sb, sl, af, sidx, spal)) {
      withSprite++;
      for (int sy = 0; sy < CT_SPR_H; sy++)
        for (int sx = 0; sx < CT_SPR_W; sx++) {
          uint8_t v = sidx[sy * CT_SPR_W + sx];
          if (v) fbPlot(px, W, H, x - CT_SPR_OX + sx, y - CT_SPR_OY + sy, spal[v * 3], spal[v * 3 + 1], spal[v * 3 + 2]);
        }
    } else {
      fbBox(px, W, H, x - 5, y - 13, 10, 13, 255, 90, 90, 0);         // fallback marker
    }
  }
  free(sidx);
  const uint8_t* exi = CtAssetGet(&a, CT_ASSET_EXITS, (uint32_t)scene, &ln);
  int nexi = exi ? exi[0] : 0;
  for (int i = 0; i < nexi; i++) {
    const uint8_t* p = exi + 1 + (size_t)i * 16;
    if (!p[8]) continue;                                              // scene exits only
    fbBox(px, W, H, p[0] | (p[1] << 8), p[2] | (p[3] << 8), p[4] | (p[5] << 8), p[6] | (p[7] << 8), 90, 200, 255, 0);
  }
  int walked = 0;
  const uint8_t* col = CtAssetGet(&a, CT_ASSET_COLLISION, (uint32_t)mi, &ln);
  if (col) {
    int cw = col[0], ch = col[1];
    const uint8_t* shp = col + 2; const uint8_t* zb = col + 2 + cw * ch;
    int pz = 1, fx = -1, fy = -1;
    for (int ty = ch / 2; ty < ch && fx < 0; ty++)                    // spawn on a walkable tile
      for (int tx = cw / 2; tx < cw; tx++) {
        int idx = ty * cw + tx;
        if (shp[idx] == 0 && (zb[idx] & 3) != 0) { fx = tx * 16 + 8; fy = ty * 16 + 16; pz = zb[idx] & 3; break; }
      }
    for (int step = 0; fx >= 0 && step < 240; step++) {               // walk right, collide
      fbBox(px, W, H, fx - 2, fy - 11, 4, 11, 60, 255, 60, 1);
      walked++;
      int nx = fx + 2, tx = nx / 16, ty = (fy - 1) / 16;
      if (tx < 0 || ty < 0 || tx >= cw || ty >= ch) break;
      int idx = ty * cw + tx, z = zb[idx] & 3;
      if (cZSolid(z, pz) || cSolidShape(shp[idx], nx % 16, (fy - 1) % 16)) break;
      fx = nx; pz = z;
    }
  }
  // crop to the scroll mask (camera view)
  if (hdr && hdr[10] != 0x80) {
    int cx0 = hdr[10] * 16, cy0 = hdr[11] * 16, cx1 = (hdr[12] + 1) * 16, cy1 = (hdr[13] + 1) * 16;
    if (cx0 < 0) cx0 = 0; if (cy0 < 0) cy0 = 0; if (cx1 > W) cx1 = W; if (cy1 > H) cy1 = H;
    int cwp = cx1 - cx0, chp = cy1 - cy0;
    if (cwp > 0 && chp > 0 && (cwp != W || chp != H)) {
      uint8_t* cr = (uint8_t*)malloc((size_t)cwp * chp * 3);
      for (int y = 0; y < chp; y++)
        memcpy(cr + (size_t)y * cwp * 3, px + ((size_t)(cy0 + y) * W + cx0) * 3, (size_t)cwp * 3);
      free(px); px = cr; W = cwp; H = chp;
    }
  }
  // font: a status line + the first packed dialogue string, rendered with the CT font
  const uint8_t* font = CtAssetGet(&a, CT_ASSET_FONT, 0, &ln);
  if (font) {
    char label[80];
    snprintf(label, sizeof label, "SCENE %d  %d ACTORS  %d EXITS  WALK %d", scene, nact, nexi, walked);
    cText(px, W, H, font, label, 8, 6);
    const uint8_t* dir = a.data + 12; int dlen = 0; const char* line = NULL;
    for (uint32_t i = 0; i < a.count; i++) {
      const uint8_t* e = dir + (size_t)i * 16;
      uint32_t t = e[0] | (e[1] << 8) | (e[2] << 16) | (e[3] << 24);
      uint32_t id = e[4] | (e[5] << 8) | (e[6] << 16) | (e[7] << 24);
      if (t == CT_ASSET_DIALOGUE) { line = CtAssetString(&a, t, id, 0, &dlen); break; }
    }
    if (line) {
      char rb[256]; int rn = CtResolveNames(line, dlen, rb, sizeof rb, NULL);  // expand name vars
      char buf[64]; int n = rn < 63 ? rn : 63; memcpy(buf, rb, n); buf[n] = 0;
      for (int i = 0; i < n; i++) if (buf[i] == '\n') buf[i] = ' ';
      cText(px, W, H, font, buf, 8, H - 20);
    }
  }
  printf("scene %d (map %d): %d actors (%d real sprites), %d exits, walked %d px from .dat -> %dx%d%s\n",
         scene, mi, nact, withSprite, nexi, walked, W, H, outPath ? "" : " (no out)");
  if (outPath) {
    FILE* f = fopen(outPath, "wb");
    if (f) { uint32_t w = W, hh = H; fwrite(&w, 4, 1, f); fwrite(&hh, 4, 1, f);
             fwrite(px, (size_t)W * H * 3, 1, f); fclose(f); }
  }
  free(px); CtAssetsClose(&a);
  return 0;
}

// Render a field scene with the C engine to a raw file ([W u32][H u32][RGB]) and
// print an FNV-1a/32 hash of the pixels (for cross-checking against assets/maps.py).
// If `datPath` is given, the base scene palette is taken from ct_assets.dat
// (the Python->C asset bridge) instead of decoded from the ROM.
int runScene(const char* romPath, int index, int aframe, int full, const char* outPath,
                    const char* datPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  const uint8_t* pal_override = NULL;
  CtAssets assets; int have_assets = 0;
  if (datPath && CtAssetsOpen(&assets, datPath)) {
    have_assets = 1;
    int pal_i = rom[0x360000 + index * 14 + 3];
    uint32_t plen = 0;
    const uint8_t* p = CtAssetGet(&assets, CT_ASSET_SCENE_PALETTE, (uint32_t)pal_i, &plen);
    if (p && plen == 128 * 3) pal_override = p;
  }
  int W = 0, H = 0;
  uint8_t* px = CtRenderScene(rom, len, index, aframe, 1, full, pal_override, &W, &H);
  uint32_t fnv = 2166136261u;
  for (size_t i = 0; i < (size_t)W * H * 3; i++) fnv = (fnv ^ px[i]) * 16777619u;
  if (outPath) {
    FILE* f = fopen(outPath, "wb");
    if (f) { uint32_t w = W, hh = H; fwrite(&w, 4, 1, f); fwrite(&hh, 4, 1, f);
             fwrite(px, (size_t)W * H * 3, 1, f); fclose(f); }
  }
  printf("scene %d frame %d -> %dx%d  fnv32=%08X  pal=%s%s%s\n", index, aframe, W, H, fnv,
         pal_override ? "ct_assets.dat" : "rom",
         outPath ? "  -> " : "", outPath ? outPath : "");
  if (have_assets) CtAssetsClose(&assets);
  free(px); free(rom);
  return 0;
}

// Render a scene from ct_assets.dat alone (no ROM) and print the pixel FNV, to compare with the
// ROM-direct render.
int runSceneFromDat(const char* datPath, int index, int aframe, int full, const char* outPath) {
  CtAssets a;
  if (!CtAssetsOpen(&a, datPath)) { printf("FAIL: cannot open assets '%s'\n", datPath); return 2; }
  int W = 0, H = 0;
  uint8_t* px = CtRenderSceneFromAssets(&a, index, aframe, 1, full, &W, &H);
  uint32_t fnv = 2166136261u;
  for (size_t i = 0; i < (size_t)W * H * 3; i++) fnv = (fnv ^ px[i]) * 16777619u;
  if (outPath) {
    FILE* f = fopen(outPath, "wb");
    if (f) { uint32_t w = W, hh = H; fwrite(&w, 4, 1, f); fwrite(&hh, 4, 1, f);
             fwrite(px, (size_t)W * H * 3, 1, f); fclose(f); }
  }
  printf("scene %d frame %d -> %dx%d  fnv32=%08X  src=ct_assets.dat(no ROM)%s%s\n",
         index, aframe, W, H, fnv, outPath ? "  -> " : "", outPath ? outPath : "");
  free(px); CtAssetsClose(&a);
  return 0;
}

static uint32_t fnv32(const uint8_t* p, size_t n) {
  uint32_t h = 2166136261u;
  for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 16777619u;
  return h;
}

// Check that every scene renders identically from the ROM and from ct_assets.dat over a few
// animation ticks.
int runDatVerify(const char* romPath, const char* datPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  CtAssets a;
  if (!CtAssetsOpen(&a, datPath)) { printf("FAIL: cannot open '%s'\n", datPath); free(rom); return 2; }
  int ok = 0, diff = 0, ticks[3] = { 0, 30, 77 };
  for (int s = 0; s < 512; s++)
    for (int t = 0; t < 3; t++) {
      int f = ticks[t], W1 = 0, H1 = 0, W2 = 0, H2 = 0;
      uint8_t* r = CtRenderScene(rom, len, s, f, 1, 0, NULL, &W1, &H1);
      uint8_t* d = CtRenderSceneFromAssets(&a, s, f, 1, 0, &W2, &H2);
      uint32_t hr = fnv32(r, (size_t)W1 * H1 * 3), hd = fnv32(d, (size_t)W2 * H2 * 3);
      if (W1 == W2 && H1 == H2 && hr == hd) ok++;
      else { diff++; if (diff <= 12) printf("  MISMATCH scene %d tick %d: ROM %dx%d %08X | DAT %dx%d %08X\n", s, f, W1, H1, hr, W2, H2, hd); }
      free(r); free(d);
    }
  printf("dat-verify: %d/%d match, %d mismatch (512 scenes x 3 ticks)\n", ok, ok + diff, diff);
  CtAssetsClose(&a); free(rom);
  return diff == 0 ? 0 : 1;
}

// Read decoded text back out of ct_assets.dat: the packed dictionary / item / world / location /
// dialogue strings, without the ROM.
int runTextDump(const char* datPath) {
  CtAssets a;
  if (!CtAssetsOpen(&a, datPath)) { printf("FAIL: cannot open '%s'\n", datPath); return 2; }
  int l;
  printf("dictionary[0..6]:");
  for (int i = 0; i < 7; i++) { const char* s = CtAssetString(&a, CT_ASSET_STRINGS, 0, i, &l); if (s) printf(" '%.*s'", l, s); }
  printf("\n");
  for (int i = 1; i <= 5; i++) { const char* s = CtAssetString(&a, CT_ASSET_STRINGS, 1, i, &l); if (s) printf("item %d: %.*s\n", i, l, s); }
  for (int i = 0; i < 6; i++) { const char* s = CtAssetString(&a, CT_ASSET_STRINGS, 2, i, &l); if (s) printf("world %d: %.*s\n", i, l, s); }
  for (int i = 1; i <= 4; i++) { const char* s = CtAssetString(&a, CT_ASSET_STRINGS, 3, i, &l); if (s) printf("loc %d: %.*s\n", i, l, s); }
  int ntables = 0;
  const uint8_t* dir = a.data + 12;
  for (uint32_t i = 0; i < a.count; i++) {
    const uint8_t* e = dir + (size_t)i * 16;
    uint32_t t = e[0] | (e[1] << 8) | (e[2] << 16) | (e[3] << 24);
    if (t == CT_ASSET_DIALOGUE) ntables++;
  }
  printf("dialogue tables: %d\n", ntables);
  uint32_t bl;
  char nb[2048];
  if (CtAssetGet(&a, CT_ASSET_DIALOGUE, 0x18D000, &bl))
    for (int i = 0; i < 2; i++) { const char* s = CtAssetString(&a, CT_ASSET_DIALOGUE, 0x18D000, i, &l);
      if (s) { CtResolveNames(s, l, nb, sizeof nb, NULL); printf("dlg@0x18D000[%d]: %s\n", i, nb); } }
  // Character-name variables: dialogue carries '\x01'+code markers for the name codes
  // 0x13-0x20; CtResolveNames expands them (new-game party default = Crono only). E.g. the
  // Millennial Fair's "FRITZ: Welcome, {pt1}!" must resolve party-slot-1 -> "Crono".
  if (CtAssetGet(&a, CT_ASSET_DIALOGUE, 0x370000, &bl)) {
    const char* s = CtAssetString(&a, CT_ASSET_DIALOGUE, 0x370000, 124, &l);
    if (s) { CtResolveNames(s, l, nb, sizeof nb, NULL); printf("dlg@0x370000[124]: %s\n", nb); }
  }
  CtAssetsClose(&a);
  return 0;
}

// Decompress a ROM block with the C LZ port and report size + FNV-1a/32 hash
// (matches assets/lz.py for cross-implementation validation).
int runLzTest(const char* romPath, long offset) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  uint8_t* out = (uint8_t*)malloc(1 << 18);   // 256 KB output buffer
  size_t n = ct_lz_decompress(rom, out, (size_t)offset);
  uint32_t h = 2166136261u;
  for (size_t i = 0; i < n; i++) h = (h ^ out[i]) * 16777619u;
  printf("LZ @0x%lX: decompressed %zu bytes, fnv32=%08X\n", offset, n, h);
  free(out);
  free(rom);
  return 0;
}

// enemy `gfxid` -> compressed battle-sheet ROM file offset, via the chain derived in
// disasm/notes/battle_sheet_decomp.md: E4:F600[id*10 + 0] (battle-sheet index) -> E4:2000[idx*3]
// (24-bit ptr). Duplicated here (ct.exe does not link battle.c) so the check is ROM-only. -1 = out of range.
static long ctSheetSrc(const uint8_t* rom, long romLen, int gfxid) {
  long rec = 0x24F600L + (long)gfxid * 10;                    // E4:F600 + id*10
  if (rec + 10 > romLen) return -1;
  int bidx = rom[rec + 0];                                    // +0 = battle-sheet index
  long ent = 0x242000L + (long)bidx * 3;                      // E4:2000 + idx*3
  if (ent + 3 > romLen) return -1;
  int bank = rom[ent + 2], a16 = rom[ent] | (rom[ent + 1] << 8);
  if (bank < 0xC0) return -1;                                 // HiROM code/data bank
  return ((long)(bank - 0xC0) << 16) | a16;
}

// --sheetcheck: the enemy-sheet decompressor and pointer chain end to end (battle_sheet_decomp.md). For each
// listed enemy resolve gfxid -> source, decompress with lz.c and print src/size/FNV. Passes when every chain
// decompresses. (GATO's sheet is graded against the cartridge's $7F:8000 by tools/animeng_pose_cmp.py.)
int runSheetCheck(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  static const struct { const char* name; int id; } E[] = {
    { "GATO",      0x92 }, { "Naga-ette", 0x1E }, { "Hetake", 0x5E }, { "Diablos", 0x48 } };
  uint8_t* out = (uint8_t*)malloc(1 << 18);
  int clean = 0;
  printf("sheetcheck: enemy sheet decompressor (E4:F600[+0] -> E4:2000 -> ct_lz_decompress)\n");
  for (int e = 0; e < 4; e++) {
    long src = ctSheetSrc(rom, len, E[e].id);
    if (src < 0) { printf("  %-9s id 0x%02X: chain UNRESOLVED\n", E[e].name, E[e].id); continue; }
    size_t n = ct_lz_decompress(rom, out, (size_t)src);
    uint32_t h = 2166136261u; for (size_t i = 0; i < n; i++) h = (h ^ out[i]) * 16777619u;
    printf("  %-9s id 0x%02X src $%02X:%04X size 0x%zX fnv32=%08X\n",
           E[e].name, E[e].id, 0xC0 + (int)(src >> 16), (int)(src & 0xFFFF), n, h);
    if (n >= 0x400) clean++;
  }
  printf("=== sheetcheck: %d/4 sources CT-LZ ===\n", clean);
  free(out); free(rom);
  return clean == 4 ? 0 : 1;
}

#ifndef CT_ORACLE_ONLY   // modes main() dispatches only outside the oracle build (see main)
// --lzpack <list> <out> [skipped]: the LZ streams at the listed file offsets (hex, one a line; tools/gen/lz_pack.py
// makes the list from the ROM's pointer tables) decompressed by src/assets/lz.c with both of C3/0557's costs, for
// assets/extract_assets.py (CT_ASSET_LZ). `lzpack: N streams (M bytes), K skipped`.
int runLzPack(int argc, char** argv, int i) {
  long rl = 0; const uint8_t* rimg = CtRomImage(&rl);
  FILE* li = fopen(argv[i + 1], "r"); FILE* lo = fopen(argv[i + 2], "wb");
  FILE* ls = (i + 3 < argc && argv[i + 3][0] != '-') ? fopen(argv[i + 3], "w") : NULL;   // the offsets that are not streams
  if (!li || !lo) { printf("lzpack: cannot open the list or the output\n"); return 2; }
  static uint8_t buf[0x40000];
  uint32_t count = 0; long bytes = 0, skipped = 0; char line[64];
  fwrite("CTLZ", 1, 4, lo); fwrite(&count, 4, 1, lo);
  while (fgets(line, sizeof line, li)) {
    if (line[0] == '#' || line[0] == '\n' || line[0] == '\r') continue;
    uint32_t off = (uint32_t)strtoul(line, NULL, 16);
    size_t n = ct_lz_decompress_bounded(rimg, (size_t)rl, buf, sizeof buf, off);
    if (!n) { skipped++; if (ls) fprintf(ls, "%06X\n", off); continue; }
    int32_t c0 = (int32_t)ct_lz_rom_cycles(rimg, (size_t)rl, off, 0), c1 = (int32_t)ct_lz_rom_cycles(rimg, (size_t)rl, off, 1);
    uint32_t nn = (uint32_t)n;
    fwrite(&off, 4, 1, lo); fwrite(&nn, 4, 1, lo); fwrite(&c0, 4, 1, lo); fwrite(&c1, 4, 1, lo); fwrite(buf, 1, n, lo);
    count++; bytes += (long)n;
  }
  fseek(lo, 4, SEEK_SET); fwrite(&count, 4, 1, lo);
  fclose(li); fclose(lo); if (ls) fclose(ls);
  printf("lzpack: %u streams (%ld bytes), %ld skipped (not a stream)\n", count, bytes, skipped);
  return 0;
}

// --animoplen <out>: the battle anim interpreter's opcode lengths (CtBattleAnimOpLens), one signed byte per op 00-FF
// (-1 = none) -- tools/gen/anim_oplen.py's saves/anim_oplen.bin, the anim scripts' closure walks with it.
int runAnimOpLen(int argc, char** argv, int i) {
  if (!CtBattleLoadRom(CT_ROM_FILE)) { printf("animoplen: no ROM\n"); return 1; }
  int len[256]; uint8_t b[256]; int n = 0; CtBattleAnimOpLens(len);
  for (int k = 0; k < 256; k++) { b[k] = (uint8_t)(len[k] < 0 ? 0xFF : len[k]); if (len[k] > 0) n++; }
  FILE* f = fopen(argv[i + 1], "wb"); if (!f) { printf("animoplen: cannot write %s\n", argv[i + 1]); return 1; }
  fwrite(b, 1, 256, f); fclose(f);
  printf("animoplen: %d opcodes sized\n", n);
  return 0;
}

// --lzassets <ct_assets.dat>: every CT_ASSET_LZ entry against the ROM's own stream at its offset -- the bytes and
// both costs. `lz-data: N streams identical (bytes and both costs)`, or the first that is not.
int runLzAssets(int argc, char** argv, int i) {
  CtAssets as; long rl = 0; const uint8_t* rimg = CtRomImage(&rl);
  if (!CtAssetsOpen(&as, argv[i + 1])) { printf("lz-data: cannot open %s\n", argv[i + 1]); return 2; }
  static uint8_t buf[0x40000];
  long n = 0;
  for (uint32_t k = 0; k < as.count; k++) {
    const uint8_t* e = as.data + 12 + (size_t)k * 16;
    uint32_t type = (uint32_t)(e[0] | e[1] << 8 | e[2] << 16 | (uint32_t)e[3] << 24);
    uint32_t off = (uint32_t)(e[4] | e[5] << 8 | e[6] << 16 | (uint32_t)e[7] << 24);
    if (type != CT_ASSET_LZ) continue;
    ct_lz_use_assets(&as, NULL);                       // read the container's entry, not the ROM's
    size_t an = 0; long a0 = 0, a1 = 0; const uint8_t* ab = ct_lz_asset(off, &an, &a0, &a1);
    ct_lz_use_assets(NULL, NULL);
    size_t rn = ct_lz_decompress_bounded(rimg, (size_t)rl, buf, sizeof buf, off);
    long r0 = ct_lz_rom_cycles(rimg, (size_t)rl, off, 0), r1 = ct_lz_rom_cycles(rimg, (size_t)rl, off, 1);
    if (!ab || an != rn || memcmp(ab, buf, rn) || a0 != r0 || a1 != r1) {
      printf("lz-data: the stream at %06X differs: container %zu bytes / %ld / %ld, ROM %zu / %ld / %ld\n",
             off, an, a0, a1, rn, r0, r1);
      return 1;
    }
    n++;
  }
  printf("lz-data: %ld streams identical (bytes and both costs)\n", n);
  return 0;
}

// --tabassets <ct_assets.dat>: every CT_ASSET_TABLE (the ROM's small tables, src/assets/romview.h) byte for byte against
// the ROM. `tab-data: N tables, M bytes identical`.
int runTabAssets(int argc, char** argv, int i) {
  CtAssets as; long rl = 0; const uint8_t* rimg = CtRomImage(&rl);
  if (!CtAssetsOpen(&as, argv[i + 1])) { printf("tab-data: cannot open %s\n", argv[i + 1]); return 2; }
  long nb = CtRomViewCompare(rimg, rl, &as);
  if (nb < 0) return 1;
  int nt = 0;
  for (uint32_t k = 0; k < as.count; k++) {
    const uint8_t* e = as.data + 12 + (size_t)k * 16;
    if ((uint32_t)(e[0] | e[1] << 8 | e[2] << 16 | (uint32_t)e[3] << 24) == CT_ASSET_TABLE) nt++;
  }
  printf("tab-data: %d tables, %ld bytes identical\n", nt, nb);
  return 0;
}
#endif
