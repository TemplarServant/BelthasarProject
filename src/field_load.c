// The field's location load and its exits (field_load.h). Moved out of field.c unchanged (docs/ROADMAP.md D8).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#include "scene.h"
#include "assets.h"
#include "ct_need.h"
#include "ct_vm.h"
#include "field_vm.h"
#include "move.h"
#include "collision.h"
#include "player.h"
#include "motion.h"
#include "tileanim.h"
#include "objslot.h"
#include "battle.h"
#include "audio.h"
#include "field_host.h"
#include "field_collide.h"
#include "field_window.h"
#include "field_sprite.h"
#include "field_tilecopy.h"
#include "menu.h"
#include "host_text.h"
#include "romview.h"
#include "tables/ct_charbase.h"
#include "field_treasure.h"
#include "field_load.h"
#include "field_ram.h"
#include "battle_ram.h"
#include "menu_ram.h"
#include "bank7f_ram.h"

#define FR(o) CtRomByte(rom, rl, (long)(o))   // (as field.c's: a byte of the location's ROM tables)

// CT_WRAMLIFE=1 -- pins the lifetime rule: the first location load stamps a sentinel into the probe addresses and every
// later load reports whether each byte survived (dead inside the four windows the ROM clears, alive elsewhere:
// wram_load_census.md sec. 1). The survivors live in [$1BAB, $3000), which a world load does not write either.
static const struct { uint32_t off; const char* tag; int cleared; } kWramLifeProbe[] = {
  { 0x1D40, "7E:1D40", 1 },   // inside C0/7F95's  $7E:1D00-1DFF
  { 0x1DFF, "7E:1DFF", 1 },   // its last byte -- catches a clear that stops short
  { 0x1CFF, "7E:1CFF", 0 },   // the byte below it -- catches a clear that runs long
  { 0x1940, "7E:1940", 1 },   // inside C0/58B9's $7E:1900-19FF; a weak witness, since the world's object
                              //   array covers it too (wram-loadcensus-clearlist pins the $1900 clear's DMA)
  { 0x2A00, "7E:2A00", 0 },   // a location change touches no byte of $7E:2A00-2FFF (sec. 1)
  { 0x2F00, "7E:2F00", 0 },   //   ...and the far end of the same page
};
// Not probed: the mailbox page $1E00-$1EFF, just above the $1D00 window. The song staging writes $1E00-$1E03 on every
// load (C0/1B5F) and the Akao driver owns the rest, so a sentinel there dies for other reasons; field-worldtest-audio
// covers the mailbox.
#define CT_WRAMLIFE_SENTINEL 0xA5
static int g_wramLifeLoads = 0;

// C0/9CF5-9D29: the lead steps onto an exit tile. The ROM stages the destination into $0112..$0116 and sets the
// $0117 bit 7 latch; the generic commit (C0/0C9A, in CtSceneTick) copies it into $0100/$0102/$0104 once $0119
// drains. The bytes come from the ROM's table (@0x250000: 512 u16 pointers, then 7-byte records).
// field_exit_scan_guard.md, "Source notes".
void fieldStageExit(int sceneNo, int idx) {
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom || sceneNo < 0 || sceneNo > 511) return;
  const long BASE = 0x250000L;
  if (BASE + 1024 > rl) return;
  long addr = BASE + (FR(BASE + sceneNo * 2) | (FR(BASE + sceneNo * 2 + 1) << 8));
  long rec = addr + (long)idx * 7;
  if (rec < BASE || rec + 7 > rl) return;
  uint8_t* r = CtWramSys(fieldWram());
  if (!r) return;
  uint8_t hi = FR(rec + 4);                                    // 9CF5 LDA $E50004,X -> $52
  if (getenv("CT_EXITDBG"))
    fprintf(stderr, "exitstage: scene %d exit %d @%06lX -> $0112=%02X%02X $0114=%02X $0115=%02X $0116=%02X\n",
            sceneNo, idx, rec, hi & 1, FR(rec + 3), FR(rec + 5), FR(rec + 6),
            (unsigned)(((hi >> 1) & 0x0F) | (hi & 0x80)));
  r[FR_DEST_FACING] = (uint8_t)(((hi >> 1) & 0x0F) | (hi & 0x80));      // 9CFB LSR / AND #0F / STA, 9D03 AND #80 / TSB
  r[FR_DEST_LOCATION + 1] = (uint8_t)(hi & 0x01);                             // 9D0A AND #01 / STA $0113 = bit 8 of the dest
  r[FR_DEST_LOCATION] = FR(rec + 3);                                     // 9D0F / 9D13
  r[FR_DEST_TILE_X] = FR(rec + 5);                                     // 9D16 / 9D1A
  r[FR_DEST_TILE_Y] = FR(rec + 6);                                     // 9D1D / 9D21
  r[FR_TRANSFER_REQ] = (uint8_t)(r[FR_TRANSFER_REQ] | 0x80);                      // 9D24-9D29 -- the latch the commit waits on
}

// C0/A66B-A70F, the exit plane, the last leg of C0/A33B's map build: `$7E:7080` filled with $80, then each exit record
// ($E5:0000, seven bytes) stores its index into its cells -- the tile word & `$1E` and `+2`'s count: bit 7 clear a
// row of count + 1 (A6BE-A6DA, the column wraps inside the row), set a column of (count & 7F) + 1 (A6DC-A6FF).
// field_exit_scan_guard.md, "Source notes".
void fieldExitPlaneWram(uint8_t* s, int loc) {
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!s || !rom || loc < 0 || loc > 511) return;
  const long BASE = 0x250000L;
  if (BASE + 1026 > rl) return;
  for (int row = 0; row < 0x40; row++) memset(s + 0x7080 + row * 0x100, 0x80, 0x40);   // A66B-A693
  int beg = FR(BASE + loc * 2) | (FR(BASE + loc * 2 + 1) << 8);                       // A695-A6A9 ($04, $56)
  int end = FR(BASE + loc * 2 + 2) | (FR(BASE + loc * 2 + 3) << 8);
  int mask = s[FR_MAP_MASK_X] | (s[FR_MAP_MASK_Y] << 8);
  uint8_t k = 0;                                                                        // A6AD STZ $54
  for (int off = beg; off < end; off += 7, k++) {                                       // A6AF CPX $56 / BCS
    long r = BASE + off;
    if (r + 3 > rl) break;
    int w = FR(r) | (FR(r + 1) << 8), cnt = FR(r + 2);
    int x = w & mask;                                                                   // A6C7 / A6E7 (16-bit)
    if (!(cnt & 0x80)) {                                                                // A6BC BMI
      for (int y = cnt;; y--) {
        s[FR_EXIT_PLANE + x] = k;                                                              // A6CE STA $7E7080,X
        if (!y) break;                                                                  // A6D2 CPY #0000 / BEQ
        x = (x & 0xFF00) | (((x + 1) & 0xFF) & s[FR_MAP_MASK_X]);                              // A6D8 INX / TXA / AND $1E / TAX
      }
    } else {
      for (int y = cnt & 0x7F;; y--) {
        s[FR_EXIT_PLANE + x] = k;                                                              // A6EE
        if (!y) break;
        x = (x + 0x100) & mask;                                                         // A6FA-A6FF, A6E7 AND $1E
      }
    }
  }
}


// The host's treasure box. The ROM's is C0/1F87's $0129 state machine (ported: ct_vm.c, the message box machine) feeding
// the text engine C2/0003, whose field buffers are still the host's; what this file ports is
// its content and lifecycle: the string from $DE:FF00, the result code in $012A, the $0154 bit 5 that selects that
// table, and $0129 as the busy flag the probe reads (1DF4 LDA $29 / BNE ->1E09). The window, the auto position and the
// typewriter are the field textbox's; the text is injected into it below.
char g_chestMsg[96];
int  g_chestMsgLen = 0, g_chestMsgSeq = 0, g_chestUp = 0;

// C0/1DF4, the treasure probe (the A handler's fall-through), plus the award C0/1E0C-1E8F. Returns the ROM's result code
// ($012A): 0 = item, 1 = gold, 2 = already open; -1 = no chest (nothing found, or payload bit 14 = "award nothing",
// which returns at C0/1E63 without a box).
int fieldTreasureProbe(Field* f, int loc, double px, double py, int pfac) {
  if (!f || !f->vm) return -1;
  uint8_t* s7  = CtSceneMem7E(f->vm);
  uint8_t* glb = CtSceneMemGlb(f->vm);
  if (!s7 || !glb) return -1;
  if (s7[MR_FIELD_TEXTBOX_STATE]) return -1;                                   // 1DF4 LDA $29 / BNE ->1E09 (box busy)
  if (!s7[FR_PLAYER_CONTROL]) return -1;                                  // 1AC1 LDA $1F / BEQ (no player control)
  CtTreasure rec[CT_TREAS_MAX];
  int n = fieldTreasureList(loc, rec, CT_TREAS_MAX);
  if (n <= 0) return -1;                                       // A756: this location ships no records
  // The player's own $1801/$1881 = the high bytes of its 12.4 position; (px, py) is that word / 16.
  int fx16 = (int)(px * 16.0), fy16 = (int)(py * 16.0);
  int ptx = (fx16 >> 8) & 0xFF, pty = (fy16 >> 8) & 0xFF;
  int cx[2], cy[2], ncand;
  switch (pfac & 3) {                                          // JSR ($1E92,X) = 9A 1E C7 1E E0 1E F7 1E
    case 0:  cx[0] = ptx; cy[0] = pty - 1;                     // 1E9A UP: one tile...
             cx[1] = ptx; cy[1] = pty - 2; ncand = 2; break;   // 1EB1 ...then two (this facing only)
    case 1:  cx[0] = ptx; cy[0] = pty + 1; ncand = 1; break;   // 1EC7 DOWN
    case 2:  cx[0] = ptx - 1; cy[0] = pty; ncand = 1; break;   // 1EE0 LEFT
    default: cx[0] = ptx + 1; cy[0] = pty; ncand = 1; break;   // 1EF7 RIGHT
  }
  int mask = (int)((f->C.ch <= 16 ? 0x0F : f->C.ch <= 32 ? 0x1F : 0x3F) << 8)   // $1D1F / $1D1E, built
           | (f->C.cw <= 16 ? 0x0F : f->C.cw <= 32 ? 0x1F : 0x3F);              // as 9AA1's
  for (int k = 0; k < ncand; k++) {
    int tile = ((cy[k] & 0xFF) << 8) | (cx[k] & 0xFF);
    int r = -1;
    for (int i = 0; i < n; i++)                                // the plane hit (A777 AND $1E) and the
      if ((rec[i].tile & mask) == tile && rec[i].tile == tile) { r = i; break; }   // 1E18 CMP $DB re-check
    if (r < 0) continue;                                       // 1EAD/1EDA BMI: bit7 set = nothing here
    int idx = rec[r].idx, pay = rec[r].payload, result, itemId = 0, value = 0;
    if (fieldTreasureOpened(glb, idx)) result = 2;             // 1E44 BNE ->1E8D  (LDA #02, no writes)
    else {
      fieldTreasureSetOpened(glb, idx);                        // 1E46 ORA / STA $7F0001,X
      g_collRam[FR_TRANSFER_REQ] |= 0x02;                               // 1E4C LDA #02 / TSB $17 -> C0/16DC
      s7[FR_CHEST_REQUEST_TILE] = (uint8_t)tile;                              // 1E50 LDX $DB / STX $5D -- the scene's WRAM: C0/16DC
      s7[FR_CHEST_REQUEST_TILE + 1] = (uint8_t)(tile >> 8);                       //   bumps it and C0/2758 closes the box when it leaves the camera
      if (pay & 0x8000) {                                      // 1E5C BMI ->1E7B: GOLD
        value = (pay << 1) & 0xFFFF;
        s7[0x0200] = (uint8_t)value; s7[0x0201] = (uint8_t)(value >> 8);   // 1E7C STA $0200
        fieldAddGold(s7, value);                               // 1E82 LDA #04 / JSL C1/8003
        result = 1;
      } else if (pay & 0x4000) {                               // 1E5E BIT #4000 / 1E63 SEP / RTS:
        return -1;                                             //   award nothing, and no box at all
      } else {
        itemId = pay & 0x01FF;                                 // 1E66 AND #01FF
        glb[B7_TEXT_ARGS] = (uint8_t)itemId; glb[B7_TEXT_ARGS + 1] = (uint8_t)(itemId >> 8);  // 1E69 STA $7F0200 = loc[0]
        fieldAddItem(s7, itemId);                              // 1E70 LDA #01 / JSL C1/8003
        result = 0;
      }
    }
    s7[FR_TEXTBOX_STRING_ID] = (uint8_t)result;                              // 1F0E STA $2A
    s7[FR_TEXTBOX_SPEAKER_OBJ] = s7[FV_PARTY_LEAD];                                   // 1F10 LDA $97 / STA $2E: the lead is the speaker
    s7[0x0132] = 0;                                            // 1F14 STZ $32
    s7[MR_FIELD_TEXTBOX_STATE] = 1;                                            // 1F16 LDA #01 / STA $29 (box busy)
    s7[FR_TEXTBOX_POS_REQ] = 0;                                            // 1F1A STZ $30: auto position
    g_chestUp = 1;                                             // the host's own latch: cleared when the ramp ends
    s7[FR_SCRIPT_REQUEST_FLAGS] = (uint8_t)(s7[FR_SCRIPT_REQUEST_FLAGS] | 0x20);                 // 1F1C LDA #20 / TSB $54 = "treasure
    s7[FR_TEXT_NUMBER_HEX] = 0;                                            //   string table $DE:FF00"; 1F20 STZ $02A1
    g_chestMsgLen = fieldTreasureMessage(result, itemId, value, g_chestMsg, (int)sizeof g_chestMsg);
    g_chestMsgSeq++;
    if (getenv("CT_CHESTDBG")) {                              // one line, the message's centring stripped so the
      const char* m = g_chestMsg;                             // text itself is gradable by a check
      while (*m == '\n' || *m == ' ' || *m == TB_IND) m++;   // (TB_IND: the 06 token's own indent)
      fprintf(stderr, "chest: loc %d tile(%d,%d) idx %d payload %04X -> result %d item %d gold %d msg '%s'\n",
              loc, tile & 0xFF, (tile >> 8) & 0xFF, idx, pay, result, itemId, value, m);
    }
    return result;
  }
  if (getenv("CT_CHESTDBG"))
    fprintf(stderr, "chest: loc %d player t(%d,%d) face %d -> no chest (%d record(s) here)\n",
            loc, ptx, pty, pfac & 3, n);
  return -1;
}

int g_arrivalFromSpawn = 0;   // a cold start: fieldLoad seeds $0102/$0103 from the spawn it computes (see there)
// F5 keeps every capture. Each press writes the next free number -- ct_debug_001.state, ct_debug_002.state, .. (or
// .wram + .srm off the field) -- so a play session can mark several moments, and appends one line per capture to
// ct_debug_log.txt (number, wall-clock time, frame, location, lead position) so each file can be matched to what was
// on screen. The un-numbered ct_debug.state / .wram / .srm are still refreshed on every press: F9 loads the latest.
int fieldDebugNextCapture(void) {
  for (int n = 1; n < 10000; n++) {
    char a[64], b[64];
    snprintf(a, sizeof a, "ct_debug_%03d.state", n); snprintf(b, sizeof b, "ct_debug_%03d.wram", n);
    FILE* fa = fopen(a, "rb"); FILE* fb = fopen(b, "rb");
    if (fa) fclose(fa);
    if (fb) fclose(fb);
    if (!fa && !fb) return n;
  }
  return 9999;
}
void fieldDebugLogCapture(int n, const char* what, int frameNo, const uint8_t* w, double px, double py, const char* notARoom) {
  FILE* lf = fopen("ct_debug_log.txt", "a");
  if (!lf) return;
  char ts[32] = "?"; time_t t = time(NULL); struct tm* lt = localtime(&t);
  if (lt) strftime(ts, sizeof ts, "%Y-%m-%d %H:%M:%S", lt);
  fprintf(lf, "%03d  %s  %-5s frame %d  loc %03X  lead (%.0f,%.0f)%s%s%s\n", n, ts, what, frameNo,
          w ? (w[MR_FIELD_LOCATION] | (w[MR_FIELD_LOCATION + 1] << 8)) : 0, px, py,
          notARoom ? "  [" : "", notARoom ? notARoom : "", notARoom ? ": ct_debug.state not updated]" : "");
  fclose(lf);
}
// CT_BYTEWATCH=<hex>[,<hex>..] (flat WRAM offsets, $7E at 0, $7F at 0x10000): one line per frame on which one of them
// changed, `bytewatch f<N> $<adr> <old> -> <new>` -- the port's side of an oracle `--monitor ... --diff` over a byte that
// several machines write (the field, the overworld, a translated stage's hand-back), e.g. C3/02DD's $0386.
// CT_STATEHASH=<path> (measurement): a line a frame, `f<n> <the 128 KB of WRAM> <VRAM and CGRAM> <the sound so far> <the picture
// shown>`, hashes all: two builds whose lines are equal played the same game (tools/legs_ab.py).
int g_stateHashOn;
static uint64_t s_hashPicture;
static uint64_t hash64(uint64_t h, const void* p, size_t n) {
  const uint8_t* b = (const uint8_t*)p; uint64_t v;
  for (; n >= 8; n -= 8, b += 8) { memcpy(&v, b, 8); h = (h ^ v) * 0x9E3779B97F4A7C15u; h ^= h >> 29; }
  for (; n; n--) h = (h ^ *b++) * 0x100000001B3u;
  return h;
}
void fieldStateHashPicture(const uint8_t* fb, size_t n) { if (g_stateHashOn) s_hashPicture = hash64(n, fb, n); }
void fieldStateHash(int frameNo) {
  static FILE* f = (FILE*)1;
  if (f == (FILE*)1) { const char* e = getenv("CT_STATEHASH"); f = e && *e ? fopen(e, "w") : NULL; g_stateHashOn = f != NULL; if (f) CtAudioHashOn(); }
  if (!f) return;
  const uint8_t* w = CtWramSys(fieldWram());
  fprintf(f, "f%d %016llx %016llx %016llx %016llx\n", frameNo, (unsigned long long)(w ? hash64(1, w, 0x20000) : 0),
          (unsigned long long)hash64(hash64(2, g_fieldVram, sizeof g_fieldVram), g_fieldCgram, sizeof g_fieldCgram),
          (unsigned long long)CtAudioHash(), (unsigned long long)s_hashPicture);
}
void fieldByteWatch(int frameNo) {
  fieldStateHash(frameNo);
  static int n = -1; static int adr[16]; static int last[16];
  if (n < 0) {
    n = 0; const char* e = getenv("CT_BYTEWATCH");
    while (e && *e && n < 16) { adr[n] = (int)strtol(e, (char**)&e, 16) & 0x1FFFF; last[n] = -1; n++; if (*e == ',') e++; else break; }
  }
  if (!n) return;
  const uint8_t* w = CtWramSys(fieldWram());
  for (int k = 0; k < n; k++)
    if (w[adr[k]] != last[k]) {
      if (last[k] >= 0) printf("bytewatch f%d $%05X %02X -> %02X\n", frameNo, adr[k], last[k], w[adr[k]]);
      last[k] = w[adr[k]];
    }
}
int fieldLoad(CtAssets* a, Field* f, int scene, const uint8_t* gmem) {
  memset(f, 0, sizeof *f);
  f->loc = scene;
  { static int deny = -2; if (deny == -2) { const char* e = getenv("CT_LOADFAIL"); deny = e ? (int)strtol(e, NULL, 16) : -1; }
    if (scene == deny) return 0; }   // (a check's: a location that is not in the data)
  f->sd = CtFieldSceneOpen(a, scene, 0);
  // C0/A782-A7A8: the plane builder bumps an already opened chest's metatile, before the bake. A78B's gate ($7E30C0,X
  // bit 0) is not in the packed collision asset; the id test C0/16F4 selects the same tiles
  // (field_treasure_chests.md). The flags are the live $7F:0001+ (C0/A7BC), not a copy: a door or exit hands fieldLoad
  // no flags image.
  const uint8_t* tflags = gmem ? gmem : CtWramGlb(fieldWram());
  if (f->sd && tflags) {
    CtTreasure rec[CT_TREAS_MAX];
    int n = fieldTreasureList(scene, rec, CT_TREAS_MAX);
    for (int i = 0; i < n; i++)
      if (fieldTreasureOpened(tflags, rec[i].idx)) {                 // A782 JSR C0/A7BC / BCC
        int bumped = CtFieldSceneChestOpen(f->sd, rec[i].tile & 0xFF, (rec[i].tile >> 8) & 0xFF);
        if (getenv("CT_CHESTDBG"))
          printf("chestload: loc %d record %d tile %04X opened render %s\n", scene, i, rec[i].tile & 0xFFFF,
                 bumped ? "bumped" : "unchanged");
      }
  }
  f->base = NULL; f->prio = NULL;
  if (f->sd) fieldMapBake(f); else f->base = CtRenderFieldBase(a, scene, 0, &f->W, &f->H, &f->prio);
  if (!f->base) { if (f->sd) CtFieldSceneClose(f->sd); f->sd = NULL; return 0; }
  uint32_t ln = 0;
  const uint8_t* hdr = CtAssetGet(a, CT_ASSET_SCENE_HEADER, (uint32_t)scene, &ln);
  int mi = hdr ? (hdr[4] | (hdr[5] << 8)) : 0, si = hdr ? (hdr[8] | (hdr[9] << 8)) : 0;
  const uint8_t* col = CtAssetGet(a, CT_ASSET_COLLISION, (uint32_t)mi, &ln);
  // C0/0B96 `STZ $17`, the location load's first leg (C0/0085 -> C0/0B86): a door or chest request still pending
  // (C0/0C76 takes the exit arm while $0117 bit 7 is up, so a request raised on the way out is never consumed) dies
  // with the old map. The VM's half of $0117 is cleared by its memInit; this is the host's half, the page the
  // player controller raises bits 4 and 1 in.
  g_collRam[FR_TRANSFER_REQ] = 0;
  if (col) {
    f->C.cw = col[0]; f->C.ch = col[1];
    // C0/A712, the treasure plane, built at every location load (callers C0/033C and C0/0A59). A745: fill $7E:70C0 with
    // $80 (64 rows of $40 at stride $100), then for each record `A771 LDA $F50000,X / AND $1E / TAX / LDA $54 /
    // STA $7E70C0,X`: the record's slot, bit 7 clear. The store is unconditional (A782's isOpened test gates only the
    // pre-bump above), so an opened chest keeps blocking. C0/9AA1 (CtCollisionSolidAt) is the only reader.
    { for (int row = 0; row < 64; row++) memset(g_collRam + 0x70C0 + row * 0x100, 0x80, 0x40);
      CtTreasure prec[CT_TREAS_MAX];
      int pn = fieldTreasureList(scene, prec, CT_TREAS_MAX);
      int pmask = (int)((f->C.ch <= 16 ? 0x0F : f->C.ch <= 32 ? 0x1F : 0x3F) << 8)
                | (f->C.cw <= 16 ? 0x0F : f->C.cw <= 32 ? 0x1F : 0x3F);   // $1D1F / $1D1E
      for (int i = 0; i < pn; i++) g_collRam[FR_TREASURE_PLANE + (prec[i].tile & pmask)] = (uint8_t)i; }
    int plane = f->C.cw * f->C.ch;
    // mutable copies: scripted tile copies (0xE4/0xE5, ROM C0/AF4E bits 3-5) mutate the
    // collision planes at runtime (doors), so they can't alias the read-only asset.
    f->C.shp = (uint8_t*)CtNeed(plane); f->C.zb = (uint8_t*)CtNeed(plane);
    if (f->C.shp) memcpy(f->C.shp, col + 2, plane);
    if (f->C.zb) memcpy(f->C.zb, col + 2 + plane, plane);
    // 3rd plane = the mover-solid map ($7E7040 bit 7) when present (len 2 + 3*w*h); 2-plane assets (2 + 2*w*h) have
    // none -> mv NULL -> the cat reverts to free-chase.
    f->C.mv = NULL;
    if (ln >= (uint32_t)(2 + 3 * plane)) {
      f->C.mv = (uint8_t*)CtNeed(plane);
      if (f->C.mv) memcpy(f->C.mv, col + 2 + 2 * plane, plane);
    }
  } else { f->C.shp = NULL; f->C.zb = NULL; f->C.mv = NULL; f->C.cw = f->C.ch = 0; }
  g_fc = &f->C;   // scene collision handle for the battle staging's plane projection (battle_ai_interp sec. 9)
  g_fcWram = NULL;   // (in a battle the scene's $7E page is the battle's: the host's packed planes)
  // CT_COLLDUMP=1: print the scene's per-tile collision props as fieldTileFetch synthesizes them from the packed asset
  // planes, in the ROM's (b0,b1,b2) spelling at the ROM's tile index (row<<8)|col, to diff against the oracle's WRAM
  // planes ($7E30C0,X = b0 / $7E7000,X = b1 / $7E7040,X = b2 / $7E70C0,X bit 7 = on-map). It checks the data;
  // --stairtest injects the oracle's planes, so it checks only the routine.
  if (getenv("CT_COLLDUMP") && f->C.shp) {
    for (int ty = 0; ty < f->C.ch; ty++)
      for (int tx = 0; tx < f->C.cw; tx++) {
        int i = ty * f->C.cw + tx;
        uint8_t zb = f->C.zb[i], mv = f->C.mv ? f->C.mv[i] : 0;
        uint8_t b0 = (uint8_t)(f->C.shp[i] << 2);
        uint8_t b1 = (uint8_t)(((zb & 0x80) ? 0x40 : 0) | ((zb & 0x20) ? 0x10 : 0));
        uint8_t b2 = (uint8_t)((zb & 0x0F) | ((zb & 0x10) << 1) | (zb & 0x40) | ((mv & 0x02) << 3));
        printf("colldump %02X %02X %02X %02X %02X %02X %02X\n", tx, ty, b0, b1, b2,
               f->C.shp[i], zb);
      }
    printf("colldump: scene %d %dx%d (mapidx %d)\n", scene, f->C.cw, f->C.ch, mi);
  }
  uint32_t rl = 0;
  const uint8_t* raw = CtAssetGet(a, CT_ASSET_SCRIPT, (uint32_t)si, &rl);
  CtSceneSetCarrySong(fieldLocationSong(scene));      // C0/1B53 runs before C0/0960 loads the script
  // The location load's own clears, and only those (wram_load_census.md 1); everything else in $7E carries over, as in
  // the ROM. It runs before the scene is built so the init pass writes on top of it, matching C0/5709's order.
  CtWramLocationLoad(fieldWram());
  if (g_wramLifeOn && g_wramLifeLoads > 0) {         // report after the clear, before re-stamping:
    uint8_t* w = CtWramSys(fieldWram());             // the clear is half of what is being measured
    int nAlive = 0, nOk = 0, n = (int)(sizeof kWramLifeProbe / sizeof kWramLifeProbe[0]);
    printf("wramlife: load %d ->", g_wramLifeLoads);
    for (int i = 0; i < n; i++) {
      int alive = w[kWramLifeProbe[i].off] == CT_WRAMLIFE_SENTINEL;
      int want = !kWramLifeProbe[i].cleared;
      nAlive += alive; nOk += (alive == want);
      printf(" %s=%s", kWramLifeProbe[i].tag, alive ? "ALIVE" : "dead");
    }
    printf("  (%d/%d as derived, %d alive)\n", nOk, n, nAlive);
    // The carries, on their own line: the party ($2980-82), $2990 and the sheet ($2600, 0x280 B) cross a transition
    // in the host's $7E by themselves. $2990 and the sheet carry a stamped marker; the party needs none (a re-seed
    // would show memBoot's new-game default 00,80,80).
    printf("wramlife: carries -> party=%02X,%02X,%02X config2990=%02X sheet=%s\n",
           w[BR_PARTY_CHAR_ID], w[BR_PARTY_CHAR_ID + 1], w[BR_PARTY_CHAR_ID + 2], w[BR_CONFIG_ATB],
           w[0x287F] == CT_WRAMLIFE_SENTINEL ? "ALIVE" : "dead");
  }
  // default spawn: a walkable tile near the scroll-mask centre
  int cx = f->C.cw / 2, cy = f->C.ch / 2;
  if (hdr && hdr[10] != 0x80) { cx = (hdr[10] + hdr[12]) / 2; cy = (hdr[11] + hdr[13]) / 2; }
  // (x, y) = the lead's words / 16: C0/42B8's arm with the cold start's $0104 (= the facing, bits 2/3 clear, below)
  // writes $1800 = tile*256+$80 and $1880 = tile*256+$FF.
  f->spawnX = cx * 16 + 8; f->spawnY = (cy * 256 + 0xFF) / 16.0;
  if (f->C.shp)
    for (int rad = 0; rad < (f->C.cw > f->C.ch ? f->C.cw : f->C.ch); rad++) {
      int done = 0;
      for (int ty = cy - rad; ty <= cy + rad && !done; ty++)
        for (int tx = cx - rad; tx <= cx + rad; tx++)
          if (tx >= 0 && ty >= 0 && tx < f->C.cw && ty < f->C.ch && f->C.shp[ty * f->C.cw + tx] == 0) {
            f->spawnX = tx * 16 + 8; f->spawnY = (ty * 256 + 0xFF) / 16.0; done = 1; break;
          }
      if (done) break;
    }
  // A cold start's arrival bytes. The lead's load op runs the C0/42B8 arm on $0102-$0104 during the init pass below; a
  // real transition committed them (CtWramCommitLocation), but a `--scene N` start has nothing to commit, so the host
  // seeds the spawn tile before the pass (as it seeds $0104 = 1) and the WRAM mirrors the arm writes name the tile the
  // lead is placed on. PC1's scripted placement (op 0x8B) still overrides inside the pass. Every later load is real.
  if (g_arrivalFromSpawn) {
    uint8_t* w0 = CtWramSys(fieldWram());
    if (w0) { w0[MR_FIELD_LEAD_TILE_X] = (uint8_t)(((int)f->spawnX / 16) & 0xFF); w0[MR_FIELD_LEAD_TILE_Y] = (uint8_t)(((int)f->spawnY / 16) & 0xFF); }
    g_arrivalFromSpawn = 0;
  }
  // The load's own JSLs (C0/1B73, C0/1B8B) run with the NMI and the HDMA off -- the loader's quiet background, not
  // the field frame's -- so they are priced on it; the frame loop sets the field or battle mode back every frame.
  if (g_fieldAudio) CtAudioSetEngineMode(g_fieldAudio, 2);
  // The load's C0/00F4 leg, `00FA JSR C0/0960 / 00FD C0/6DCF / 0100 C0/7084 / 0106 C0/A33B (the map into $7E:3000..) /
  // 0109 C0/09DD / 010C C0/0A14` (palettes, tiles, the WRAM map and the two assemblies), all before C0/008E's object
  // init (C0/56A6 -> C0/5709 and C0/56C8 = obj0's slot 1), whose tile copies land on that map and stay.
  fieldMapHeaderStage(CtWramSys(fieldWram()), scene);
  // C0/0112 / C0/0116 (FD/DE98, FD/E292) close the load's C0/00F4 leg, before C0/008E's object init (C0/56A6), whose
  // scripts may already write into what they laid (loc 01B's `4A` pokes to $7F:0401.. stop its six animations on their
  // first frame).
  fieldBgAnimLoad(CtWramSys(fieldWram()), scene);
  // (C0/A33B's header decode is in that leg, over the $1D page C0/7F7E cleared (CtWramLocationLoad above), and before the
  // init, whose ops may write the page: fn0's `29 xx`, C0/3E84 `TSB $1D36 / $1D35`, which the C0/286C pass then reads, or loc
  // 1A0's `4A 1C 1D 7E 05 / 4A 1D 1D 7E 10` over the bounds. The host's entry after the init (CtSceneLoadCameraEntry) places
  // the camera only.)
  // Camera bounds = the scroll mask (header bytes 10-13, metatiles, inclusive), as C0/7477-74A5 sets them, nothing
  // clamped: bit 7 of byte 10 selects the whole map ($1A = $1C = 0, $1B / $1D = $0BCB - 1 / $0BCD - 1), otherwise
  // bytes 10, 12, 11, 13 go to $1A, $1B, $1C, $1D. Rows past the map wrap (C0/7612 `AND $1F`), and so does the frame
  // crop below. field_camera_unification.md.
  f->mx0 = 0; f->my0 = 0; f->mx1 = f->W; f->my1 = f->H;
  if (hdr && (hdr[10] & 0x80)) {
    int bw = 0, bh = 0;
    if (f->sd && CtFieldSceneBg1Size(f->sd, &bw, &bh)) { f->mx1 = bw * 16; f->my1 = bh * 16; }
  } else if (hdr) {
    f->mx0 = hdr[10] * 16; f->my0 = hdr[11] * 16;
    f->mx1 = (hdr[12] + 1) * 16; f->my1 = (hdr[13] + 1) * 16;
  }
  f->vm = raw ? CtSceneCreateIn(fieldWram(), raw, (int)rl, gmem, scene) : NULL;
  if (g_fieldAudio) CtAudioSetEngineMode(g_fieldAudio, 0);
  // Character-sheet init ($7E2600): the ROM seeds the 8 records once at new game (C2/956E: `MVN $7E,$CC` of $CC:0000..
  // 0280) and a location load does not touch them. The source is ctCharBase, $CC:0000 as the ROM has it
  // (tools/gen/ct_charbase.py). wram_lifetime.md, "Source notes". The ROM's records leave the derived block
  // +0x36..+0x40 at 0xFF for chars 0-6; on the cartridge the menu shell's open recomputes it before any field
  // (C2/8139 -> C2/9875 -> C2/99B2, f372-f374 after the power-on wipe), so this seed, which stands for the new game
  // a direct scene load skips, runs the same pass: C2/99B2's C2/9137 (C2/916E) on each of the seven sheets.
  if (f->vm) {
    uint8_t* s7 = CtSceneMem7E(f->vm);
    if (!g_sheetSeeded) {                                      // first load this session: seed the new-game base
      memcpy(s7 + 0x2600, ctCharBase, sizeof ctCharBase);
      for (int c = 0; c < 7; c++) {                            // C2/99B2: C2/9137 -> C2/916E, the derived block
        uint8_t* sh = s7 + 0x2600 + c * 0x50, d[11];
        CtMenuRecalcDerived(sh, d);
        memcpy(sh + 0x36, d, 11);                              // +36..3C stats, +3D ATK, +3E DEF, +3F/+40 max HP
      }
      // ...and the config defaults, next to C2/956E in the same new-game init: C2/95D4..C2/960A MVNs 12 bytes from
      // C2/FCA6 -> $2990..$299B (the three packed config bytes plus the live button map) and 9 from C2/FCA9 ->
      // $0408..$0410 (the custom map). Once only for the same reason: every other way into a field map is a save load,
      // which restores these bytes from save record 0.
      CtMenuConfigDefaults(s7);
      if (getenv("CT_ITEMDEMO") || g_itemDemo) {              // itemdemo's sheet seed (wounded HP) is once-only,
        s7[BR_CHAR_SHEET + 3] = 20; s7[BR_CHAR_SHEET + 4] = 0;                       //   part of the base: Crono 20/70 + Marle 25/65
        s7[BR_CHAR_SHEET + 0x53] = 25; s7[BR_CHAR_SHEET + 0x54] = 0;                       //   (its party+items below still seed every load).
      }
    }
    // No name or gold seed: the names ($7E:2C23, 6 bytes each) and the gold ($7E:2C53) are written by the new-game
    // script's op 0x4E, the naming screens (C2/E489) and a save load; C2/956E leaves both alone. wram_lifetime.md.
    if (getenv("CT_ITEMDEMO") || g_itemDemo) {   // debug: a testable item-menu scenario, overlaid on a normal
      s7[BR_PARTY_CHAR_ID] = 0x00; s7[BR_PARTY_CHAR_ID + 1] = 0x01;      //   fresh scene (party = Crono+Marle for target-select). The
      // wounded HP ($2603/$2653) is seeded once above (with the char sheet, so a Tonic heal and a battle result
      // persist); the party and items here seed every load.
      static const uint8_t demoId[4]  = { 0xBD, 0xD6, 0xC6, 0xC8 };   // Tonic (x3), Pendant, Heal, Shelter
      static const uint8_t demoCnt[4] = { 3, 1, 1, 1 };
      for (int k = 0; k < 0xF2; k++) { s7[BR_INVENTORY_ID + k] = 0; s7[BR_INVENTORY_COUNT + k] = 0; }
      for (int k = 0; k < 4; k++) { s7[BR_INVENTORY_ID + k] = demoId[k]; s7[BR_INVENTORY_COUNT + k] = demoCnt[k]; }
    }
    // CT_EQUIPDEMO: the same for the equip screen (the ids of saves/eq_spare.state: Crono-only gear).
    // CT_TECHDEMO: the tech screen's counterpart, the only way to see a Dual list (it mirrors saves/tech_double.state).
    // menu2_tech_screen.md, "Source notes".
    if (getenv("CT_TECHDEMO")) {
      s7[BR_PARTY_CHAR_ID] = 0x00; s7[BR_PARTY_CHAR_ID + 1] = 0x01; s7[BR_PARTY_CHAR_ID + 2] = 0x02;
      s7[BR_TECH_LEARNED_BITS + 1] = 0x80; s7[BR_TECH_LEARNED_BITS + 7] = 0x80;
      s7[BR_CHAR_SHEET + 0x50 + 7] = 14; s7[BR_CHAR_SHEET + 0x50 + 9] = 20;   // Marle 14/20 MP -- below max, so an
      s7[BR_INVENTORY_ID + 6] = 0xC0; s7[BR_INVENTORY_COUNT + 6] = 2;                // Ether (+10) can show where the cap is
      s7[BR_CHAR_SHEET + 3] = 10; s7[BR_CHAR_SHEET + 4] = 0;                          // Crono wounded, so a heal has work to do
    }
    if (getenv("CT_EQUIPDEMO")) {
      static const uint8_t eqId[8] = { 0x02, 0x03, 0x05, 0x5B, 0x5C, 0x7C, 0x95, 0x96 };
      for (int k = 0; k < 8; k++) { s7[BR_INVENTORY_ID + 8 + k] = eqId[k]; s7[BR_INVENTORY_COUNT + 8 + k] = 1; }
    }
    // Seed once: later loads keep the live sheet in $7E, so post-battle HP and menu heals ride forward.
    g_sheetSeeded = 1;
  }
  f->exits = CtAssetGet(a, CT_ASSET_EXITS, (uint32_t)scene, &ln);
  f->nexits = f->exits ? f->exits[0] : 0;
  if (f->exits && ln < (uint32_t)(1 + f->nexits * 16)) { f->nexits = 0; f->exits = NULL; }  // guard short/corrupt blob
  // Stamp last, on a fully loaded scene: the char-sheet seed above runs after CtSceneCreateIn and would
  // otherwise clobber the sheet marker on the first load, so it would read "dead" for the wrong reason.
  if (g_wramLifeOn) {
    uint8_t* w = CtWramSys(fieldWram());
    for (int i = 0; i < (int)(sizeof kWramLifeProbe / sizeof kWramLifeProbe[0]); i++)
      w[kWramLifeProbe[i].off] = CT_WRAMLIFE_SENTINEL;
    w[BR_CONFIG_ATB] = 0x40;                    // the ATB-mode bit the selector sets (C2/E24C TSB #$40)
    w[0x287F] = CT_WRAMLIFE_SENTINEL;    // char 7's last sheet byte -- inert for a 1-2 char party
    g_wramLifeLoads++;
  }
  return 1;
}
