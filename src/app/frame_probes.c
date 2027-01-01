// frame_probes.c -- what a test asks of a frame by environment variables: shots, memory dumps, traces, pokes. Nothing here runs in a player's game.
#include "rom_tables.h"
#include "romview.h"
#include "SDL.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <limits.h>
#include <time.h>
#include <math.h>
#include "scene.h"
#include "assets.h"
#include "ct_vm.h"
#include "field_vm.h"
#include "battle.h"
#include "settings.h"
#include "overlay.h"
#include "touchpad.h"
#include "launcher.h"
#include "present.h"
#include "motion.h"
#include "fieldnative.h"
#include "widext.h"
#include "tables/ow_gullmap.h"
#include "menu.h"
#include "field_cost.h"
#include "title_intro.h"
#include "title_pic.h"
#include "audio.h"
#include "seq_gwarp.h"
#include "seq_pic.h"
#include "obj_limits.h"
#include "seq_entry7.h"
#include "host_text.h"
#include "field_host.h"
#include "host_world.h"
#include "world_pic.h"
#include "field_canvas.h"
#include "battle_draw.h"
#include "scene_art.h"
#include "tables/ct_charbase.h"
#include "player.h"
#include "move.h"
#include "draw_list.h"
#include "tables/ct_ng_pan.h"
#include "world.h"
#include "tables/ow_era_placard.h"
#include "artmap.h"
#include "artpack.h"
#include "field_modes.h"
#include "field_window.h"
#include "field_hd.h"
#include "menu_sfx.h"
#include "plain_post.h"
#include "door_chest.h"
#include "timing_rule.h"
#include "field_caption.h"
#include "field_collide.h"
#include "field_wide.h"
#include "field_wide_rooms.h"
#include "field_sprite.h"
#include "field_tilecopy.h"
#include "field_load.h"
#include "field_battle.h"
#include "field_pad.h"
#include "menu_tilebuf.h"
#include "field_lock.h"
#include "field_main.h"
#include "field_menu.h"
#include "field_setup.h"
#include "field_tests.h"
#include "field_menuloop.h"
#include "field_worldloop.h"
#include "field_audioloop.h"
#include "field_bcompose.h"
#include "field_tall.h"
#include "field_frameloop.h"
#include "field_flow.h"
#include "field_wide_scenes.h"
#include "field_nmi.h"
#include "field_sound.h"
#include "field_scene.h"
#include "field_ram.h"
#include "battle_ram.h"
#include "menu_ram.h"
#include "world_ram.h"
#include "field_state.h"
#include "field_maphd.h"
#include "field_frames.h"
#include "field_fill.h"
#include "field_fight.h"
#include "field_snapshot.h"
#include "map_layers.h"
#include "tile_ids_check.h"
#include "crash_report.h"
#include "ct_need.h"
#include "exits.h"
#include "treasure.h"
#include "bank7f_ram.h"
#include "frame_phases.h"
#include "host_screen.h"

HostDbg dbg;   // the debug env vars, read once at main() entry (field_host.h)
void dbgInit(void) {
  static int done; if (done) return; done = 1;   // once (guarded like ct_vm.c's dbgFlags)
  dbg.fadeTrace = getenv("CT_FADETRACE"); dbg.owIdleShot = getenv("CT_OWIDLE_SHOT");
  dbg.owDbg = getenv("CT_OWDBG"); dbg.worldDbg = getenv("WORLD_DBG");
  dbg.panShot = getenv("CT_PANSHOT"); dbg.bg3Dbg = getenv("CT_BG3DBG");
  // CT_NOPACE: drop the 60 fps governor and vsync for a headless drive that is not --selftest. The governors only
  // sleep, so no engine state changes. It also picks the software renderer (the accelerated one paces on vsync).
  g_noPace = getenv("CT_NOPACE") != NULL;
  dbg.playerObj = getenv("CT_PLAYEROBJ"); dbg.saveStateAt = getenv("CT_SAVESTATE_AT");
  dbg.stateRound = getenv("CT_STATEROUNDTRIP");
  dbg.saveState = getenv("CT_SAVESTATE"); dbg.talkAt = getenv("CT_TALKAT");
  dbg.touchAt = getenv("CT_TOUCHAT"); dbg.activate = getenv("CT_ACTIVATE");
  dbg.callFn = getenv("CT_CALLFN");
  dbg.testFollow = getenv("CT_TESTFOLLOW"); dbg.tbText = getenv("CT_TBTEXT");
  dbg.tbTrace = getenv("CT_TBTRACE");
  dbg.nameAs = getenv("CT_NAMEAS");
  dbg.actDbg = getenv("CT_ACTDBG"); dbg.tbAutoAdv = getenv("TB_AUTOADV");
  dbg.drawListDbg = getenv("CT_DRAWLISTDBG"); dbg.drawListOff = getenv("CT_DRAWLIST");
  dbg.run = getenv("CT_RUN"); dbg.touchDbg = getenv("CT_TOUCHDBG");
  dbg.ngSkip = getenv("CT_NGSKIP"); dbg.trigDbg = getenv("CT_TRIGDBG");
  dbg.changeLoc = getenv("CT_CHANGELOC"); dbg.catTrace = getenv("CT_CATTRACE");
  dbg.storyDbg = getenv("CT_STORYDBG"); dbg.storyObj = getenv("CT_STORYOBJ");
  dbg.dumpAll = getenv("CT_DUMPALL"); dbg.dumpMapAt = getenv("CT_DUMPMAP_AT");
  dbg.noAnim = getenv("CT_NOANIM"); dbg.camInfo = getenv("CT_CAMINFO");
  dbg.posAll = getenv("CT_POSALL"); dbg.noNpc = getenv("CT_NONPC");
  dbg.hideObj = getenv("CT_HIDEOBJ"); dbg.stenDbg = getenv("CT_STENDBG");
  dbg.pdbg = getenv("CT_PDBG"); dbg.drawDbg = getenv("CT_DRAWDBG");
  dbg.noSten = getenv("CT_NOSTEN");
  dbg.noFg = getenv("CT_NOFG");
  dbg.atbSel = getenv("CT_ATBSEL"); dbg.atbSelShot = getenv("CT_ATBSELSHOT");
  dbg.atbSelShotAt = getenv("CT_ATBSELSHOT_AT");
}

// CT_SHOTS=<prefix> with CT_SHOTS_AT=<f1,f2,...> and/or CT_SHOTS_EVERY=<n>: dump the presented frame, whatever mode
// drew it, to <prefix>_f<frameNo>.raw (tools/ctlib/fb.py's format). CT_SHOTS_LUMA=1 prints each frame's mean RGB byte;
// CT_SHOTS_EXIT=1 ends the run after the last CT_SHOTS_AT frame. Called at every SDL present site; docs/DEBUG_SURFACE.md.
int g_shotsExit = 0;
// The WRAM a stage running over its own copy owns this frame (the gate warp's g_gwWram), NULL = the field's. The
// memmon below reads it, so a byte the program keeps there (the warp's $7F:0000 scratch, FD/EAA6) is sampled as the
// cartridge's --monitor samples it.
const uint8_t* g_memmonStage = NULL;
// CT_DRAW_NEAR=<n>: a frame is painted only when a CT_SHOTS_AT frame is at most n frames ahead (1 always without it).
int fieldShotNear(int frameNo) {
  static const char* at = (const char*)1; static int near;
  if (at == (const char*)1) { near = getenv("CT_DRAW_NEAR") ? atoi(getenv("CT_DRAW_NEAR")) : 0; at = near > 0 ? getenv("CT_SHOTS_AT") : NULL; }
  if (!at) return 1;
  for (const char* q = at; *q; ) { char* e; const long f = strtol(q, &e, 10); if (f >= frameNo && f - frameNo <= near) return 1; if (e == q) break; q = *e == ',' ? e + 1 : e; }
  return 0;
}
void presentShot(const uint8_t* fb, int w, int h, int frameNo, int loc, const char* mode) {
  fieldStateHashPicture(fb, (size_t)w * h * 3);
  static const char* pre = (const char*)1; static const char* at; static int every, luma;
  if (pre == (const char*)1) { pre = getenv("CT_SHOTS"); at = getenv("CT_SHOTS_AT");
                               every = getenv("CT_SHOTS_EVERY") ? atoi(getenv("CT_SHOTS_EVERY")) : 0;
                               luma = getenv("CT_SHOTS_LUMA") != NULL; }
  if (luma) { uint64_t s = 0; size_t n = (size_t)w * h * 3;
              for (size_t i = 0; i < n; i++) s += fb[i];
              printf("shotluma: f%d loc=%03X %s mean=%d\n", frameNo, loc, mode, n ? (int)(s / n) : 0); }
  // CT_FIELD_MEMMON="0153:1,0351:1,...": the port's side of the oracle's `--monitor 7E0153:1,...` -- the named bytes
  // after every presented frame, one `fmemmon f<N> loc=<L>` line per frame whose bytes changed (`*` marks them).
  // CT_BATTLE_MEMMON is the battle host's twin. An address above FFFF is flat, bank $7F (`10052` = $7F0052).
  { static const char* fm = (const char*)1; if (fm == (const char*)1) fm = getenv("CT_FIELD_MEMMON");
    const uint8_t* m7 = fm && *fm ? (g_memmonStage ? g_memmonStage : CtWramSys(fieldWram())) : NULL;   // flat 128 KB
    if (m7) {
      static uint8_t prev[0x20000]; static int primed = 0;
      static char line[32768]; int n = snprintf(line, sizeof line, "fmemmon f%d loc=%03X", frameNo, loc), changed = !primed;
      for (const char* q = fm; *q && n < (int)sizeof line - 64; ) {
        // `V<word>:<len>`: the battle strip's VRAM image (CtBattleStripVramLive: BG3 words $7800-$791F, BG1
        // $7A00-$7ABF), printed as `F0<word>=`; the oracle's `--monitor V7820:384` is its twin.
        if (*q == 'V' || *q == 'v') {
          char* e; long w = strtol(q + 1, &e, 16), len = 1;
          if (*e == ':') len = strtol(e + 1, &e, 16);
          const uint8_t* sv = CtBattleStripVramLive();
          static uint8_t vprev[0x10000]; long b0 = (w & 0x7FFF) * 2;
          n += snprintf(line + n, sizeof line - (size_t)n, "  F0%04lX=", w & 0x7FFF);
          int ch = !primed;
          for (long i = 0; i < len && n < (int)sizeof line - 8; i++) {
            long b = (b0 + i) & 0xFFFF; uint8_t v = 0;
            if (sv && b >= 0xF000 && b < 0xF000 + CT_BSTRIP_TEXT_SIZE) v = sv[b - 0xF000];
            else if (sv && b >= 0xF400 && b < 0xF400 + 0x180) v = sv[CT_BSTRIP_FRAME_OFS + (b - 0xF400)];
            if (vprev[b] != v) ch = 1;
            vprev[b] = v;
            n += snprintf(line + n, sizeof line - (size_t)n, "%02X", v);
          }
          if (ch) n += snprintf(line + n, sizeof line - (size_t)n, "*");
          changed |= ch;
          q = e; while (*q == ',') q++;
          continue;
        }
        char* e; long a = strtol(q, &e, 16), len = 1;
        if (*e == ':') len = strtol(e + 1, &e, 16);
        if (a < 0 || a > 0x1FFFF) break;
        if (a + len > 0x20000) len = 0x20000 - a;
        int ch = !primed || memcmp(prev + a, m7 + a, (size_t)len) != 0;
        changed |= ch;
        n += snprintf(line + n, sizeof line - (size_t)n, "  %04lX=", a);   // %04 -> 5 digits above FFFF
        for (long i = 0; i < len && n < (int)sizeof line - 8; i++) n += snprintf(line + n, sizeof line - (size_t)n, "%02X", m7[a + i]);
        if (ch) n += snprintf(line + n, sizeof line - (size_t)n, "*");
        memcpy(prev + a, m7 + a, (size_t)len);
        q = e; while (*q == ',') q++;
      }
      primed = 1;
      if (changed) printf("%s\n", line);
    } }
  // CT_NAMEDUMP_AT=<f1,f2,...>: print `names: f<N> loc=<L> $2C23=<the eight 6-byte name records> $2C53=<gold>` at
  // those presented frames (what the battle HUD and dialogue codes 0x13-0x20 read).
  { static const char* nd = (const char*)1; if (nd == (const char*)1) nd = getenv("CT_NAMEDUMP_AT");
    if (nd) { char key[16]; snprintf(key, sizeof key, "%d", frameNo); const char* q = nd; int hit = 0;
      while (*q && !hit) { size_t l = strcspn(q, ","); if (l == strlen(key) && !strncmp(q, key, l)) hit = 1; q += l; if (*q) q++; }
      if (hit) { const uint8_t* wr = CtWramSys(fieldWram());
        printf("names: f%d loc=%03X $2C23=", frameNo, loc);
        for (int i = 0; i < 48; i++) printf("%02X", wr ? wr[BR_CHAR_NAME + i] : 0);
        printf(" $2C53=%02X%02X%02X\n", wr ? wr[BR_GOLD] : 0, wr ? wr[BR_GOLD + 1] : 0, wr ? wr[BR_GOLD + 2] : 0); } } }
  // CT_SHOTS_THUMBS=<path> (+ CT_SHOTS_THUMBS_EVERY=n, default 2): the presented frame as a 128x112 thumbnail record
  // [u32 frame][u16 $0100][128*112*3 RGB] (2x2 blocks averaged) -- the same records ct.exe's PEEK_THUMBS writes.
  // CT_SHOTS_THUMBS_FROM / _TO: only the frames of that window (tools/stage_rule_cmp.py: a stage's every frame).
  { static FILE* th = (FILE*)1; static int thn = 2, thFrom = 0, thTo = 0x7FFFFFFF;
    if (th == (FILE*)1) { const char* tp = getenv("CT_SHOTS_THUMBS"); th = (tp && *tp) ? fopen(tp, "wb") : NULL;
                          if (getenv("CT_SHOTS_THUMBS_EVERY")) thn = atoi(getenv("CT_SHOTS_THUMBS_EVERY"));
                          if (getenv("CT_SHOTS_THUMBS_FROM")) thFrom = atoi(getenv("CT_SHOTS_THUMBS_FROM"));
                          if (getenv("CT_SHOTS_THUMBS_TO")) thTo = atoi(getenv("CT_SHOTS_THUMBS_TO"));
                          if (thn < 1) thn = 1; }
    if (th && w == 256 && h == 224 && (frameNo % thn) == 0 && frameNo >= thFrom && frameNo <= thTo) {
      uint8_t rec[6 + 128 * 112 * 3]; uint32_t fr = (uint32_t)frameNo; uint16_t lc = (uint16_t)loc;
      memcpy(rec, &fr, 4); memcpy(rec + 4, &lc, 2);
      for (int ty = 0; ty < 112; ty++) for (int tx = 0; tx < 128; tx++)
        for (int c = 0; c < 3; c++) {
          int v = fb[((ty * 2) * 256 + tx * 2) * 3 + c] + fb[((ty * 2) * 256 + tx * 2 + 1) * 3 + c]
                + fb[((ty * 2 + 1) * 256 + tx * 2) * 3 + c] + fb[((ty * 2 + 1) * 256 + tx * 2 + 1) * 3 + c];
          rec[6 + (ty * 128 + tx) * 3 + c] = (uint8_t)(v / 4);
        }
      fwrite(rec, sizeof rec, 1, th);
    } }
  if (!pre) return;
  int want = every > 0 && frameNo % every == 0;
  // CT_SHOTS_PAL=1: write the host's CGRAM SHADOW ($7E:0920, 512 bytes -- what the NMI uploads, C2/01A6) next to
  // each shot as <prefix>_f<N>.pal. The cartridge's side of the same bytes is `ct.exe --monitor 7E0920:512`.
  if (!want && at) {
    for (const char* p = at; *p; ) {
      if (atoi(p) == frameNo) { want = 1; break; }
      while (*p && *p != ',') p++;
      if (*p == ',') p++;
    }
  }
  if (at && getenv("CT_SHOTS_EXIT")) {                   // the last listed frame, reached -> ask the loop to stop
    int last = -1;
    for (const char* p = at; *p; ) { int v = atoi(p); if (v > last) last = v;
      while (*p && *p != ',') p++; if (*p == ',') p++; }
    if (last >= 0 && frameNo >= last) g_shotsExit = 1;
  }
  if (!want) return;
  char path[512]; snprintf(path, sizeof path, "%s_f%d.raw", pre, frameNo);
  FILE* of = fopen(path, "wb");
  if (of) { uint32_t wh[2] = { (uint32_t)w, (uint32_t)h };
            fwrite(wh, 4, 2, of); fwrite(fb, (size_t)w * h * 3, 1, of); fclose(of); }
  if (getenv("CT_SHOTS_RING")) fieldRingDump(pre, frameNo);   // <prefix>_f<n>.ring: the field's three tilemaps as this
                                                              //   image holds them ($6000-$77FF, words) + a byte a word: known
  if (getenv("CT_SHOTS_VRAM")) fieldVramShotDump(pre, frameNo);   // <prefix>_f<n>.vram / .wram: the VRAM image, the WRAM
  if (getenv("CT_SHOTS_PAL")) {
    const uint8_t* wr = CtWramSys(fieldWram());
    snprintf(path, sizeof path, "%s_f%d.pal", pre, frameNo);
    FILE* pf = fopen(path, "wb");
    if (pf) { if (wr) fwrite(wr + 0x0920, 1, 512, pf); fclose(pf); }
  }
  printf("shots: f%d loc=%03X %s\n", frameNo, loc, mode);
}

uint32_t ctFnv32(const uint8_t* p, size_t n) {          // FNV-1a, the suite's usual signature
  uint32_t h = 2166136261u;
  for (size_t i = 0; i < n; i++) { h ^= p[i]; h *= 16777619u; }
  return h;
}

// The world runs on the host's WRAM (worldInit): the song shadows and the sound mailbox are CPU-global, and CtWram's
// flat 128 KB ($7E at 0, $7F at 0x10000) is the view world.c's `ram + 0x10000 + pc` script reads want. It is never
// freed here; it outlives every world and scene, as WRAM does.
// Painted cells (the scene adjustments, a mod): tools/map_editor.py paints blocks into the cells past a world map's own
// patch and saves ct_mapedits.dat: "CTME", u32 version, u32 count, [version 2: u8 fill[8], the era each world's sides
// are filled from, 0xFF = the default], then per edit u8 world, u8 layer (0 BG1, 1 BG2), u8 x, u8 y (the 96 x 64 grid),
// u8 block, u8 0. Read from CT_MAPEDITS, else the working folder, else the executable's, and re-read every 60 frames.
// The sides are the fill era's grids (600 A.D. by default) with the painted cells over them, drawn with the patch
// world's own blocks and tiles.
FILE* mapEditsOpen(void) {
  const char* e = getenv("CT_MAPEDITS");
  if (e && *e) return fopen(e, "rb");
  FILE* f = fopen("ct_mapedits.dat", "rb");
  if (!f) { char* base = SDL_GetBasePath(); char path[1024];
            snprintf(path, sizeof path, "%sct_mapedits.dat", base ? base : ""); SDL_free(base); f = fopen(path, "rb"); }
  return f;
}
static int pkAt = -1;

// What a test does to the game on a frame of its choice, then the lockstep oracle's frame.
void frameTestActions(FieldMain* fm) {
                                                    // Telepod = obj3, most scenes = obj1). Render/sync the
                                                    // player as this object so a script that moves it (the
                                                    // Telepod demo) doesn't leave a second Crono behind.
  if (fm->args.selftest && fm->args.talkObj >= 0 && fm->f.vm) {            // CT_TALKAT=N: activate at frame N (talk-mid-anim test)
    const char* ta = dbg.talkAt; int taf = ta ? atoi(ta) : 0;
    if (fm->frameNo == taf) CtSceneActivate(fm->f.vm, fm->args.talkObj);
  }
  // CT_POKEWRAM="ADDR=HH,...": WRAM bytes written once, on the first frame of a run (ct.exe's PEEK_POKE grammar: flat
  // offsets, a 7E/7F bank folded), e.g. $7F01EC, the lost-battle byte scene 0AC reads before its op FF 96.
  // CT_POKEWRAM_AT=<frame> picks the frame; CT_POKEWRAM_LIST="N:ADDR=HH,...[;M:ADDR=HH,...]" pokes on several frames
  // (PEEK_POKE_AT's grammar). docs/DEBUG_SURFACE.md.
  fieldPokeList(fm->frameNo);
  if (pkAt < 0) { const char* pa = getenv("CT_POKEWRAM_AT"); pkAt = pa ? atoi(pa) : 1; }
  if (fm->frameNo == pkAt) {
    static const char* pk; static int pkRead;
    if (!pkRead) { pkRead = 1; pk = getenv("CT_POKEWRAM"); }
    uint8_t* pw = pk ? CtWramSys(fieldWram()) : NULL;
    for (const char* q = pk; pw && q && *q; ) {
      char* e; long adr = strtol(q, &e, 16);
      if (e == q) break;
      if (adr >= 0x7E0000 && adr <= 0x7FFFFF) adr -= 0x7E0000;
      if (*e == '=') { long v = strtol(e + 1, &e, 16);
        if (adr >= 0 && adr < 0x20000) { pw[adr] = (uint8_t)v; printf("pokewram: %05lX = %02lX\n", adr, v & 0xFF); } }
      while (*e && *e != ',') e++;
      q = (*e == ',') ? e + 1 : e;
    }
  }
  if (fm->args.selftest && fm->f.vm) {                             // CT_TOUCHAT="obj,frame": force the touch (slot 2), bump test
    const char* tc = dbg.touchAt;
    if (tc) { int to = 0, tf = 1; sscanf(tc, "%d,%d", &to, &tf);
              if (fm->frameNo == tf) CtSceneTouch(fm->f.vm, to); }
    const char* ca = dbg.activate;                   // "obj:frame,obj:frame,..": force activate(obj) at each frame
    for (const char* p = ca; p && *p; ) { int ao = -1, af = -1;
      if (sscanf(p, "%d:%d", &ao, &af) == 2 && fm->frameNo == af) CtSceneActivate(fm->f.vm, ao);
      const char* c = strchr(p, ','); p = c ? c + 1 : NULL; }
    // CT_CALLFN="obj:slot:prio:frame,...": issue the request ops 0x02..0x07 issue. Slots 3..15 hold most
    // of a scene's script and no other headless driver enters them (CT_ACTIVATE = slot 1, CT_TOUCHAT = slot 2).
    for (const char* p = dbg.callFn; p && *p; ) { int co = -1, cs = -1, cp = 1, cf = -1;
      if (sscanf(p, "%d:%d:%d:%d", &co, &cs, &cp, &cf) == 4 && fm->frameNo == cf)
        CtSceneRequestFn(fm->f.vm, co, cs, cp);
      const char* c = strchr(p, ','); p = c ? c + 1 : NULL; }
  }
  if (fm->args.selftest && fm->f.vm && fm->frameNo == 1) {             // CT_TESTFOLLOW="obj,member,charid": force a follower (no dialogue)
    const char* tf = dbg.testFollow;
    if (tf) { int o = 0, m = 1, cid = 1; sscanf(tf, "%d,%d,%d", &o, &m, &cid);
              CtSceneDebugMakeFollower(fm->f.vm, o, m, cid); }
  }

  fieldLockOracleFrame(fm);   // the lockstep oracle's frame.
}

// The memory dumps a probe asked for.
void frameDumps(FieldMain* fm) {
  // PEEK_SHOTS_SIDECARS dumps (the OAM mirror $0700-$091F and the OBJ tiles, frame by frame).
  if (fm->f.vm && getenv("CT_DUMPLIST") && getenv("CT_DUMPLIST_AT")) {
    static int dlN = -1; static int dlA[512], dlB[512];
    if (dlN < 0) { dlN = 0; const char* s = getenv("CT_DUMPLIST_AT");
      while (*s && dlN < 512) { char* e; long x = strtol(s, &e, 10), y = x; if (e == s) break;
        if (*e == '-') { const char* s2 = e + 1; y = strtol(s2, &e, 10); }
        dlA[dlN] = (int)x; dlB[dlN] = (int)y; dlN++; s = (*e == ',') ? e + 1 : e; if (!*e) break; } }
    for (int k = 0; k < dlN; k++)
      if (fm->frameNo >= dlA[k] && fm->frameNo <= dlB[k]) {
        char pth[600]; snprintf(pth, sizeof pth, "%s_f%d.wram", getenv("CT_DUMPLIST"), fm->frameNo);
        FILE* df = fopen(pth, "wb"); if (df) { fwrite(CtSceneMem7E(fm->f.vm), 1, 0x20000, df); fclose(df); }
        snprintf(pth, sizeof pth, "%s_f%d.vram", getenv("CT_DUMPLIST"), fm->frameNo);
        df = fopen(pth, "wb"); if (df) { fwrite(g_fieldVram, 2, 0x8000, df); fclose(df); }
        break;
      } }
  // probe: CT_DUMPVRAM=<path> with CT_DUMPWRAM_AT -- the field's VRAM image (64 KB, word-ordered as the PPU's) that frame
  if (getenv("CT_DUMPVRAM") && getenv("CT_DUMPWRAM_AT") && fm->frameNo == fieldDumpAt(fm->frameNo)) {
    FILE* vf = fopen(getenv("CT_DUMPVRAM"), "wb"); if (vf) { fwrite(g_fieldVram, 2, 0x8000, vf); fclose(vf); } }
  if (fm->f.vm && getenv("CT_DUMPWRAM") && getenv("CT_DUMPWRAM_AT") && fm->frameNo==fieldDumpAt(fm->frameNo)) {  // probe: dump 128KB WRAM at frame N
    FILE* wf=fopen(getenv("CT_DUMPWRAM"),"wb"); if(wf){
      fwrite(CtSceneMem7E(fm->f.vm),1,0x20000,wf); fclose(wf);
      fprintf(stderr,"[dumpwram@f%d scene %d] wrote\n",fm->frameNo,fm->scene); }
    { char xp[600]; snprintf(xp, sizeof xp, "%s.fxobj", getenv("CT_DUMPWRAM"));   // the battle's effect OBJ sheets
      FILE* xf = fopen(xp, "wb"); if (xf) { fwrite(fm->fight.host.fxObjChr, 1, sizeof fm->fight.host.fxObjChr, xf); fclose(xf); } } }
  if (fm->f.vm && getenv("CT_DUMPOBJROW") && getenv("CT_DUMPOBJROW_AT") && fm->frameNo == atoi(getenv("CT_DUMPOBJROW_AT")))
    fieldDumpObjRow(fm->f.vm, atoi(getenv("CT_DUMPOBJROW")), fm->frameNo);
}

// The traces a probe asked for.
void frameTraces(FieldMain* fm) {
  if (fm->f.vm && dbg.trigDbg && fm->frameNo == 1) {           // test: dump each object's trigger-ability
    { const uint8_t* w7 = CtSceneMem7E(fm->f.vm);        // the C0/A88D + C0/A947 camera-window cells
      fprintf(stderr, "camcells $1D0A=%02X $1D0C=%02X $1D0E=%02X $1D10=%02X\n",
              w7[FR_CAM_LEFT], w7[FR_CAM_RIGHT], w7[FR_CAM_TOP], w7[FR_CAM_BOTTOM]); }
    fprintf(stderr, "playerObj(lead PC) = obj%d\n", fm->pObj);
    for (int i = 0; i < CtSceneActorCount(fm->f.vm); i++) {
      int pl, sp, ax, ay, fa; CtSceneActor(fm->f.vm, i, &pl, &sp, &ax, &ay, &fa);
      fprintf(stderr, "obj%-2d at(%3d,%3d) placed=%d touchable=%d activatable=%d solid=%d\n",
              i, ax, ay, pl, CtSceneActorTouchable(fm->f.vm, i), CtSceneActorActivatable(fm->f.vm, i), CtSceneActorSolid(fm->f.vm, i));
    }
  }
  { const char* tc = dbg.changeLoc;                    // test hook: force an event ChangeLocation
    if (tc && fm->f.vm && fm->frameNo == 3 && !fm->fade.phase) {          // (verifies the op-0xDD transition path in
      int l = 113, tx = 8, ty = 7, fc = 1;              // isolation from obj11's long cutscene):
      sscanf(tc, "%d,%d,%d,%d", &l, &tx, &ty, &fc);     // CT_CHANGELOC="loc,tileX,tileY,facing"
      fm->next.kind = NEXT_ROOM; fm->next.dest = l; fm->next.x = tx * 16 + 8; fm->next.y = (ty * 256 + 0xFF) / 16.0; fm->next.tileX = tx; fm->next.tileY = ty; fm->next.facing = fc;
      fm->next.hasFlags = 1; CtSceneGetFlags(fm->f.vm, fm->next.flags); fm->fade.phase = FADE_OUT;
      if (fm->args.selftest) printf("CT_CHANGELOC: -> loc %d tile(%d,%d) fac%d\n", l, tx, ty, fc);
      { uint8_t* dw = CtWramSys(fieldWram()); if (dw) dw[MR_FIELD_LEAD_FACING] = (uint8_t)((dw[MR_FIELD_LEAD_FACING] & ~3) | (fc & 3)); }   // (as --reentertest's)
    } }
  if (fm->f.vm && dbg.catTrace) {                          // debug: trace obj vs player each frame
    int tobj = atoi(dbg.catTrace); int pl,sp,cx,cy,fa; CtSceneActor(fm->f.vm, tobj, &pl,&sp,&cx,&cy,&fa);
    int solid = fm->f.C.shp ? !fieldTileWalkable(&fm->f.C, cx>>4, cy>>4, 0) : -1;
    fprintf(stderr, "f%3d obj%d(%3d,%3d) t(%2d,%2d) onSolid=%d face=%d(%c)  player(%3d,%3d)\n",
            fm->frameNo, tobj, cx, cy, cx>>4, cy>>4, solid, fa, "UDLR?????"[fa&7], (int)fm->lead.px, (int)fm->lead.py);
  }
  if (fm->f.vm && dbg.storyDbg) {                          // debug: print storyline ($7F0000)/explore/obj-IP on change
    static int prevStory = -1, prevExp = -1, prevIp = -2, prev54 = -1; uint8_t gf[0x200]; CtSceneGetFlags(fm->f.vm, gf);
    int exp = CtSceneExplore(fm->f.vm), pr = 0, ip = -1;
    const char* io = dbg.storyObj; if (io) ip = CtSceneObjIp(fm->f.vm, atoi(io), &pr);
    if (gf[0] != prevStory || exp != prevExp || ip != prevIp || gf[0x54] != prev54) { prev54 = gf[0x54];
      fprintf(stderr, "f%-3d storyline=%d $54=%02X explore=%d%s", fm->frameNo, gf[0], gf[0x54], exp, io ? "" : "\n");
      if (io) fprintf(stderr, " obj%s ip=%04X prio=%d\n", io, ip & 0xFFFF, pr);
      prevStory = gf[0]; prevExp = exp; prevIp = ip;
    }
  }
  if (fm->f.vm && dbg.dumpAll && fm->frameNo % 20 == 0) {                // debug: all placed objects' positions
    int nn = CtSceneActorCount(fm->f.vm); fprintf(stderr, "f%-3d", fm->frameNo);
    for (int i = 0; i < nn && i < 24; i++) { int pl,sp,cx,cy,fa; CtSceneActor(fm->f.vm,i,&pl,&sp,&cx,&cy,&fa);
      if (pl) fprintf(stderr, " %d:(%d,%d)", i, cx, cy); }
    fprintf(stderr, "\n");
  }
}

// The pictures a test asked for.
void frameShots(FieldMain* fm) {
  // battle_entry_camera.md D.1 test surface (opt-in): CT_BATTLESHOT_FIELD=<path> [+ CT_BATTLESHOT_FIELD_AT=<frame>,
  // default: every armed frame, last write wins] dumps this composed frame (field bg at camx/camy, then the
  // combatants). Only an interactive entry reaches here: --battletest/--selftest resolve the fight synchronously
  // (CtBattleRun, battlePhase 0). Independent of the headless battleShotAtCb/CT_BATTLESHOT_AT hook.
  { const char* fp = getenv("CT_BATTLESHOT_FIELD");
    if (fp && fm->fight.phase) {
      const char* fat = getenv("CT_BATTLESHOT_FIELD_AT");
      if (!fat || atoi(fat) == fm->fight.host.frames) {
        FILE* of = fopen(fp, "wb");
        if (of) { uint32_t wh[2] = { (uint32_t)CAMW, (uint32_t)CAMH };
                  fwrite(wh, 4, 2, of); fwrite(fm->fb, (size_t)CAMW * CAMH * 3, 1, of); fclose(of); }
        uint32_t ffnv = 2166136261u;
        for (size_t i = 0; i < (size_t)CAMW * CAMH * 3; i++) ffnv = (ffnv ^ fm->fb[i]) * 16777619u;
        printf("battleshotfield: f%d fnv=%08X%s\n", fm->fight.host.frames, ffnv, g_bhudShotBand);
        // a specific target frame (CT_BATTLESHOT_FIELD_AT set) is the regression-check use: exit once fired
        // so a headless run terminates (there is no --frames cap outside --selftest, which this mode must not
        // set: selftest forces the synchronous battle path, defeating battlePhase).
        if (fat) fm->running = 0;
      }
    }
  }
  // ---- CT_FIELDSHOT=<path> [+ CT_FIELDSHOT_AT=<frameNo>]: dump the composed field frame (terrain +
  // sprites at the live render camera) at any field frameNo, pre-battle included (unlike
  // CT_BATTLESHOT_FIELD, which is battlePhase-only), e.g. the op-0xE7 pre-battle camera glide
  // (battle_entry_camera.md A.2). Exits once the AT frame fires.
  { const char* fsp = getenv("CT_FIELDSHOT");
    if (fsp) {
      const char* fsat = getenv("CT_FIELDSHOT_AT");
      if (!fsat || atoi(fsat) == fm->frameNo) {
        uint32_t sfnv = 2166136261u;
        for (size_t i = 0; i < (size_t)CAMW * CAMH * 3; i++) sfnv = (sfnv ^ fm->fb[i]) * 16777619u;
        FILE* of = fopen(fsp, "wb");
        if (of) { uint32_t wh[2] = { (uint32_t)CAMW, (uint32_t)CAMH };
                  fwrite(wh, 4, 2, of); fwrite(fm->fb, (size_t)CAMW * CAMH * 3, 1, of); fclose(of); }
        printf("fieldshot: f%d camx=%d camy=%d fnv=%08X\n", fm->frameNo, fm->view.camX, fm->text.lastCamY, sfnv);   /* the ROM camera, not camy+1 */
        if (fsat) fm->running = 0;
      }
    }
  }
  // ---- Post-victory return probe (battle_forest_return.md AD.5 step 6): CT_RETURN_PROBE_AT frames after an interactive
  // battle resolves (the field resumed, the follower regroup run), snapshot the return state -- control restored
  // (CtSceneExplore = $011F), enemies gone (placed actors counted) -- and exit. --battletest does not see this resume.
  { const char* rp = getenv("CT_RETURN_PROBE_AT");   // frames after the battle resolves (robust to fight length)
    if (rp && fm->probe.battleResolved && fm->frameNo - fm->probe.battleResolveFrame >= atoi(rp)) {
      int nn = CtSceneActorCount(fm->f.vm), placed = 0, placedEnemies = 0;
      for (int i = 0; i < nn; i++) {
        int pl, sp, ax, ay, fa; CtSceneActor(fm->f.vm, i, &pl, &sp, &ax, &ay, &fa);
        if (!pl) continue;
        placed++;
        int md = CtSceneActorMode(fm->f.vm, i);
        if (md >= 3 && md <= 6) placedEnemies++;   // a still-drawn battle enemy (Hetake) = not removed
      }
      uint32_t rfnv = 2166136261u;
      for (size_t i = 0; i < (size_t)CAMW * CAMH * 3; i++) rfnv = (rfnv ^ fm->fb[i]) * 16777619u;
      printf("returnprobe: f%d explore=%d placed=%d placed_enemies=%d fieldfnv=%08X\n",
             fm->frameNo, CtSceneExplore(fm->f.vm), placed, placedEnemies, rfnv);
      fm->running = 0;
    }
  }
  // ---- --battletest: CT_BATTLESHOT=<out.raw> dumps the composed battle-mode frame (CT_MENUSHOT's [u32 w][u32 h][RGB]
  // format) on the frame the battle resolves (the staged WRAM at $29BF/$2980/$5E2D+ is still valid after the module).
  // Phase from CT_BATTLEHUD_PHASE (default 0). Fires once; frame 0 is excluded (probe.battleFrame's "not yet" is 0).
  fieldBattleTestShot(fm);   // the --battletest shot on the frame the battle resolves.
}
