// sounds_where.c - where the game plays each of its songs and of its effects outside the fights, as a list beside the files the exports
// write (soundpack.h): from the places' headers, every script of the places and of the world maps, and the few sounds the code itself asks for.
#include "soundpack.h"
#include "artfile.h"
#include "artmap.h"
#include "lz.h"
#include "field_op_len.h"
#include "field_ops.h"
#include "rom_tables.h"
#include "romview.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { LOCATIONS = 512, WORLDS = 8, CODE_AT = 0x400, ROWS = 48, COLS = 96 };
enum { BY_ROOM, BY_ROOM_SCRIPT, BY_WORLD, BY_WORLD_SCRIPT, KINDS };
static const char* const KIND[KINDS] = { "the song of", "started by a script of", "the song of the world map", "started by a script of the world map" };

typedef struct Where {                                      // a bit a place, for each number
  uint8_t song[KINDS][256][LOCATIONS / 8], effect[KINDS][256][LOCATIONS / 8];
  uint8_t seen[2][0x10000 / 8];                             // a world script's instructions walked: of the packet, of the bank C2
} Where;
static void mark(uint8_t at[256][LOCATIONS / 8], int id, int place) { at[id & 255][place >> 3] |= (uint8_t)(1 << (place & 7)); }
// A command of the sound driver the scripts may give by its number.
static void command(Where* w, int kind, int place, int cmd, int id) {
  if (cmd == 0x10 || cmd == 0x11 || cmd == 0x14 || cmd == 0x15) mark(w->song[kind], id, place);
  else if (cmd == 0x18 || cmd == 0x19) mark(w->effect[kind], id, place);
}

static void rooms(const CtAssets* a, Where* w) {
  for (int loc = 0; loc < LOCATIONS; loc++) {
    uint32_t len = 0; const uint8_t* h = CtAssetGet(a, CT_ASSET_SCENE_HEADER, (uint32_t)loc, &len);
    if (!h) continue;
    if (!(h[0] & 0x80)) mark(w->song[BY_ROOM], h[0], loc);
    const uint8_t* s = CtAssetGet(a, CT_ASSET_SCRIPT, (uint32_t)(h[8] | h[9] << 8), &len);
    if (!s || len < 2) continue;
    const uint8_t* const b = s + 1; const int end = (int)len - 1;
    for (int o = s[0] * 0x20; o + 1 < end; o += opLen(b, o)) {
      if (b[o] == FOP_PLAY_SONG) command(w, BY_ROOM_SCRIPT, loc, 0x10, b[o + 1]);
      else if (b[o] == FOP_PLAY_SOUND) command(w, BY_ROOM_SCRIPT, loc, 0x18, b[o + 1]);
      else if (b[o] == FOP_SOUND_COMMAND && o + 2 < end) command(w, BY_ROOM_SCRIPT, loc, b[o + 1], b[o + 2]);
    }
  }
}

// ---- The world maps' scripts, walked from their first instruction through every branch (tools/world_script_census.py has the same walk) ----
static const uint8_t WORLD_LEN[0x53] = {                    // each handler's own length (C2:0F91); 0: no such instruction
  1, 2, 2, 10, 6, 5, 0, 5, 4, 4, 2, 2, 2, 3, 3, 3,  3, 3, 3, 4, 4, 4, 4, 4, 3, 5, 3, 3, 3, 3, 4, 4,
  4, 4, 4, 4, 5, 5, 5, 5, 2, 2, 3, 3, 5, 2, 5, 5,  2, 2, 2, 8, 3, 3, 3, 1, 2, 2, 0, 3, 3, 2, 2, 5,
  5, 0, 0, 4, 3, 3, 3, 3, 4, 4, 2, 5, 5, 5, 4, 9,  0, 3, 1 };
static int branchAt(int op) {                               // which of its bytes is a branch's distance, 0: it is none
  return op >= 0x1B && op <= 0x1D ? 2 : op >= 0x1E && op <= 0x23 ? 3 : (op >= 0x24 && op <= 0x27) || op == 0x4C || op == 0x4D ? 4 : 0;
}
static void worldScript(Where* w, int world, const uint8_t* s, size_t n) {
  enum { MOST = 1024 };
  static uint32_t todo[MOST]; int left = 1;
  memset(w->seen, 0, sizeof w->seen);
  todo[0] = CODE_AT;                                        // (its place; from 0x10000 on: in the bank C2)
  while (left) {
    uint32_t at = todo[--left];
    for (;;) {
      const int inRom = at > 0xFFFF; const uint32_t pc = at & 0xFFFF; uint8_t q[10] = { 0 };
      if (w->seen[inRom][pc >> 3] >> (pc & 7) & 1) break;
      if (inRom) CtRomCopy(q, NULL, 0, 0x020000L + pc, 10);
      else if (pc < CODE_AT || pc - CODE_AT >= n) break;
      else memcpy(q, s + pc - CODE_AT, n - (pc - CODE_AT) < 10 ? n - (pc - CODE_AT) : 10);
      w->seen[inRom][pc >> 3] |= (uint8_t)(1 << (pc & 7));
      const int op = q[0], len = op < 0x53 ? WORLD_LEN[op] : 0, by = branchAt(op);
      if (!len) break;
      if (op == 0x3B || op == 0x3C) command(w, BY_WORLD_SCRIPT, world, 0x18, q[1]);
      else if (op == 0x3D || op == 0x4A) command(w, BY_WORLD_SCRIPT, world, 0x10, q[1]);
      else if (op == 0x4B) command(w, BY_WORLD_SCRIPT, world, q[1], q[2]);
      const uint32_t bank = at & 0x10000, to = (uint32_t)(q[1] | q[2] << 8);
      if (left < MOST) {
        if (op == 0x09 || op == 0x43) { if (q[3] == 0x7F || q[3] == 0xC2) todo[left++] = (q[3] == 0xC2 ? 0x10000u : 0) | to; }
        else if (op == 0x08 || op == 0x36) todo[left++] = bank | to;
        else if (by) todo[left++] = bank | ((pc + (uint32_t)(int8_t)q[by]) & 0xFFFF);
      }
      if (op == 0x37 || op == 0x52 || op == 0x05) break;
      at = bank | ((op == 0x1A ? to + 1 : pc + (uint32_t)len) & 0xFFFF);   // (C2/136A: a jump names the byte before)
    }
  }
}
static void worlds(const CtAssets* a, Where* w) {
  enum { GRID = 6 + 6144 * 2 + 2048 * 2 + 512 * 2, SONGS = GRID + ROWS * 64 };   // (in the map's entry: world_load.c worldInit)
  for (int k = 0; k < WORLDS; k++) {
    uint32_t len = 0; const uint8_t* b = CtAssetGet(a, CT_ASSET_WORLD, (uint32_t)k, &len);
    for (int c = 0; b && len >= SONGS + 16 && c < COLS * 64; c++)
      mark(w->song[BY_WORLD], b[SONGS + (c & 1 ? b[GRID + c / 2] & 15 : b[GRID + c / 2] >> 4)], k);
    uint8_t e[3], packet; size_t n = 0;
    CtRomCopy(e, NULL, 0, ROM_WORLD_HEADER_PTRS + 2L * k, 2);
    CtRomCopy(&packet, NULL, 0, ROM_BANK_C6 + (e[0] | e[1] << 8) + 0x16, 1);
    if (packet & 0x80) continue;
    CtRomCopy(e, NULL, 0, ROM_WORLD_SCRIPT_PTRS + 3L * packet, 3);
    const uint8_t* s = ct_lz_asset(ct_lz_hirom_offset((unsigned)(e[0] | e[1] << 8 | e[2] << 16)), &n, NULL, NULL);
    if (s) worldScript(w, k, s, n);
  }
}

// ---- What the code itself plays ----
typedef struct Own { uint8_t id; const char* what; } Own;
static const Own OWN_SONG[] = {
  { 0x45, "a fight, where the place names no other (ct_vm_wram.c)" }, { 0x3A, "a fight won (battle_exit.c)" }, { 0x26, "a fight lost (fight_end.c)" },
  { 0x30, "the title (title_intro.c)" }, { 0x3E, "the screen that exchanges the party (field_menuloop.c)" }, { 0x2C, "the race (seq_race.c)" },
  { 0x1B, "the race's end, and a sequence of pictures (seq_race.c, seq_entry13.c)" } };
static const Own OWN_EFFECT[] = {
  { 0x00, "the menus' cursor (menu_sfx.c)" }, { 0x01, "a menu refuses (menu_sfx.c)" }, { 0x06, "the menu heals HP (menu_item_input.c)" }, { 0x07, "the menu heals MP (menu_item_input.c)" },
  { 0x53, "a door (door_chest.c)" }, { 0x55, "a shop's trade (menu_shop.c)" }, { 0x65, "a chest (door_chest.c)" }, { 0x8A, "the game is saved (menu_save_input.c)" },
  { 0x98, "the race (seq_race.c)" }, { 0xB5, "a piece of equipment is put on (menu_equip_input.c)" }, { 0xBA, "a sequence of pictures is skipped (seq_stage.c)" } };

static int kindOut(FILE* f, const CtAssets* a, int kind, const uint8_t at[LOCATIONS / 8]) {
  int n = 0;
  for (int k = 0; k < LOCATIONS; k++) if (at[k >> 3] >> (k & 7) & 1) {
    const char* name = kind < BY_WORLD ? CtMapArtPlace(a, k) : "";
    if (!n++) fprintf(f, "    %s ", KIND[kind]); else fputs(", ", f);
    if (kind < BY_WORLD) fprintf(f, "%03d%s%s", k, name[0] ? " " : "", name); else fprintf(f, "%d", k);
  }
  if (n) fputc('\n', f);
  return n;
}
static int listOut(const CtAssets* a, const char* path, const char* head, const char* file, int ids, uint8_t at[KINDS][256][LOCATIONS / 8], const Own* own, size_t owns) {
  if (ctArtPathIs(path, 0)) return 1;                      // (it may be someone's work)
  FILE* f = ctArtNew(path);
  if (!f) { fprintf(stderr, "sound pack: cannot write %s\n", path); return 0; }
  fputs(head, f);
  for (int id = 0; id < ids; id++) {
    int n = 0;
    fprintf(f, file, id, id);
    for (int kind = 0; kind < KINDS; kind++) n += kindOut(f, a, kind, at[kind][id]);
    for (size_t k = 0; k < owns; k++) if (own[k].id == id) { fprintf(f, "    %s\n", own[k].what); n++; }
    if (!n) fputs("    no use found\n", f);
  }
  const int ok = !ferror(f);
  if (fclose(f) || !ok) { ctArtGone(path); fprintf(stderr, "sound pack: cannot write %s\n", path); return 0; }
  return 1;
}
int CtSoundsWhere(const char* folder) {
  char path[CT_ART_PATH + 40]; CtAssets a; int ok = 0;
  Where* w = (Where*)calloc(1, sizeof *w);
  if (w && CtMapArtData(&a)) {
    rooms(&a, w); worlds(&a, w);
    snprintf(path, sizeof path, "%s/music", folder); ok = ctArtFolderMake(path);
    snprintf(path, sizeof path, "%s/sfx", folder); ok = ok && ctArtFolderMake(path);
    if (!ok) fprintf(stderr, "sound pack: cannot write %s\n", path);
    snprintf(path, sizeof path, "%s/music/where.txt", folder);
    ok = ok && listOut(&a, path, "Where the game plays each song: its file, its number in the scripts (hexadecimal), then the places.\n"
                       "Looked at: the places and the world maps, their scripts, and the code. \"No use found\" is not \"unused\".\n\n", "%03d  %02X\n", CT_SONGS, w->song, OWN_SONG, sizeof OWN_SONG / sizeof *OWN_SONG);
    snprintf(path, sizeof path, "%s/sfx/where.txt", folder);
    ok = ok && listOut(&a, path, "Where the game plays each effect of field/: its file, its number in the scripts (hexadecimal), then the places.\n"
                       "Looked at: the scripts of the places and of the world maps, and the code. \"No use found\" is not \"unused\".\n"
                       "The effects of battle/ are others: the fights' techs and attacks play them, and they are not in this list.\n\n", "field/%03d  %02X\n", 256, w->effect, OWN_EFFECT, sizeof OWN_EFFECT / sizeof *OWN_EFFECT);
    CtMapArtDataDone(&a);
  }
  free(w);
  return ok;
}
