// field.c -- the interactive field in C + SDL2 (the Belthasar host): the player walks a scene, NPC scripts run on
// the C VM, dialogue, doors, foreground priority, camera and collision. Reads ct_assets.dat only.
//
//   Arrow keys : walk    X (hold) : run (pad B, the Dash row, $00F8 bit 1)    Space / Z / Enter : talk / advance (A)
//   C : menu (the SNES X button; B = X key / Backspace closes it)    Esc : quit
// Usage: Belthasar[.exe] --assets ct_assets.dat [--scene N] [--loadflags <f>]
//        [--selftest [out.raw]] [--talk <obj>] [--gotoexit]      (the debug modes: docs/DEBUG_SURFACE.md)
//   --boot            the game's cold entry (disasm/notes/boot_loader.md): C0/0057's SRAM scan, then scene 0's
//                     boot script (title, then the load screen or a new game). Enter = START. The 8 KB battery
//                     is ct_sram.srm (CT_SRAM overrides it; CT_SRAM_FRESH=1 boots an erased cart).
//   --loadcheck <srm> run FF/FAA3 over an SRAM image and print each slot's unpacked fields.
//   --sramcheck <srm> run the ROM's FF/FBE7 checksum over an SRAM image, per slot.
#ifndef __ANDROID__                // Android: SDL's activity calls main as SDL_main (SDL_main.h renames it)
#define SDL_MAIN_HANDLED
#endif
#include "rom_tables.h"
#include "romview.h"     // the ROM's small tables in ct_assets.dat (CT_ASSET_TABLE)
#include "SDL.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <limits.h>
#include <time.h>
#include <math.h>
#ifdef __APPLE__
#include "macos.h"
#endif
#include "scene.h"
#include "assets.h"
#include "ct_vm.h"
#include "field_vm.h"     // ct_vm.c / scene.c calls kept out of the oracle's headers
#include "battle.h"      // the battle module (the op 0xD8 handoff)
#include "settings.h"    // player options (ct_settings.ini)
#include "overlay.h"     // the F1 options overlay (a stub without third_party/imgui)
#include "touchpad.h"    // on-screen gamepad (on by default on Android only)
#ifdef __ANDROID__
#include "android.h"     // the device's data paths
#endif
#ifdef __SWITCH__
#include "nx.h"          // the Switch's data folder on the SD card (docs/SWITCH.md)
#endif
#include "launcher.h"    // data folder and ROM screen (Windows, Linux)
#include "present.h"     // window and render backend
#include "motion.h"      // internal scale and frames between (mods)
#include "fieldnative.h" // frames between, drawn from the map layers and sprites
#include "widext.h"      // widescreen margins from ct_wide.dat (a mod)
#ifdef CT_DATAFREE
#include "datapack.h"    // data-free build: the tables below come from the pack
#endif
#include "tables/ow_gullmap.h" // ROM tile -> captured gull atlas slot
#include "menu.h"
#include "field_cost.h"        // the reload after a menu close, priced (C0/01A5, C0/286C)
#include "title_intro.h"        // the X-button menu entry (C0/192F -> C2/8000 mode 1)
#include "title_pic.h"          // the title's drawer
#include "audio.h"       // sound: driver upload, $2140-43 ports
#include "seq_gwarp.h"   // the gate warp (op 0xFF $80-$8F, bank $FD)
#include "seq_pic.h"     // the race's picture (src/core/stages/seq_racepic.c)
#include "obj_limits.h"  // the PPU's sprite limits of a line (a mod drops them)
#include "seq_entry7.h"   // entry 7 (FF 07, the Day of Lavos after the lost final battle)
#include "host_text.h"
#include "field_host.h"
#include "host_world.h"
#include "world_pic.h"
#include "field_canvas.h"  // the compositor's surface the other drawers plot through
#include "battle_draw.h"   // the battle's picture (src/render/battle_draw.c)
#include "scene_art.h"     // scene adjustments' art past a stage's edge (a mod)
#include "tables/ct_charbase.h" // $CC:0000 character base stats (new game)
#include "player.h"      // CtPlayerControl, input -> velocity (C0/881E)
#include "move.h"        // CtPlayerAnimSelect, the lead's facing/anim (C0/9E84)
#include "draw_list.h"   // CtDrawListClear, CtFieldDrawn
#include "tables/ct_ng_pan.h"      // new-game pan: start camera and length
#include "world.h"       // the overworld engine
#include "tables/ow_era_placard.h"   // the era placard, captured per era from the oracle
#include "artmap.h"
#include "artpack.h"        // CtArtData: the data the packs' export reads (a mod)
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
#include "field_frameloop.h"   // (the field_*.c files: field.c split up, docs/ROADMAP.md D8)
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
#include "field_snapshot.h"   // F5 / F9
#include "map_layers.h"
#include "tile_ids_check.h"
#include "crash_report.h"
#include "ct_need.h"
#include "exits.h"
#include "treasure.h"
#include "bank7f_ram.h"
#include "frame_phases.h"
#include "host_screen.h"

int g_vmTickedFrame;         // this frame ran the event VM's tick (CtSceneTick): the look-ahead follows it
int g_fieldIrqLine = -1;     // the field's V-IRQ line this frame (211, or -1): the line a field script's JSL meets

int g_itemDemo = 0;       // --itemdemo / CT_ITEMDEMO: seed a testable item-menu scenario at char-init

// The character sheet ($7E2600, 8 records x 0x50), seeded once per session. The ROM seeds it at new game (C2/956E) and
// it then lives in $2600 across scenes and battles (the battle writes HP/MP back at its end, C1/B442). The sheet is
// seeded on the first fieldLoad only and afterwards lives in $7E. A --loadwram or state load still overwrites $2600
// after fieldLoad. Mirrors g_carryParty/g_carryConfig2990 (ct_vm.c); gold, pendant and inventory keep their own seed.
int g_sheetSeeded = 0;    // the base sheets are seeded once; $2600 then lives in $7E

// (FieldMain, main()'s state: field_main.h)
static FieldMain g_fieldMain;

// main()'s C0/011B save block, at file scope so the frame loop's blocks
// (fieldWorldFrame) reach them; main() still clears mSave at its start, as before.
FieldSaveBlock mSave;                   // the C0/011B save block (FieldSaveBlock: field_main.h)
void fieldMSaveClear(void) { memset(&mSave, 0, sizeof mSave); }   // (main()'s clear at its start, from fieldStateInit)
const int FADE_STEP = 1;   // main(): brightness levels per frame of the fade (see fade.level there)
CtTitleIntro titleIntro;   // main(): the title's intro stage (file scope since the loop's blocks moved out, D8)
CtMenuShop menuShop;   // the shop (screen $0C), menu.c
void fieldMenuTestFrame(FieldMain* fm, CtMenuHost* mhp, int* closeReqp);

// The crash report's snapshot (crash_report.h): the live scene, written the way F5 writes ct_debug.state.
static int fieldCrashSave(void* ctx, const char* path) {
  FieldMain* fm = (FieldMain*)ctx;
  if (!fm->f.vm) return 0;
  double plr[4] = { fm->lead.px, fm->lead.py, (double)fm->lead.plane, (double)fm->lead.facing };
  return fieldStateSave(fm->f.vm, path, plr);
}

// Each frame: what the crash report says the game was doing (CT_CRASH_SELFTEST=<frame> faults on that frame, so the
// suite can check the report).
void fieldCrashContext(FieldMain* fm) {
  static int selftest = -2;
  if (selftest == -2) { const char* e = getenv("CT_CRASH_SELFTEST"); selftest = e ? atoi(e) : -1; }
  const uint8_t* w = fm->f.vm ? CtSceneMem7E(fm->f.vm) : NULL;
  CtCrashSetContext(fm->frameNo, w ? (w[MR_FIELD_LOCATION] | (w[MR_FIELD_LOCATION + 1] << 8)) : -1,
                    fm->world.on ? "world" : fm->fight.phase ? "battle" : fm->menu.phase ? "menu" : "field");
  if (selftest >= 0 && fm->frameNo == selftest) { volatile int* volatile nowhere = NULL; *nowhere = 0; }
}

// The game cannot go on (no memory left, a room that is not in the data): the report, a message, and out with an error
// code. No save is being written here -- the menu writes one whole, and asks for none of this memory while it does. The
// reserve gives back what the message itself needs.
enum { STOP_RESERVE = 1 << 20, STOP_EXIT = 5 };
static void* s_stopReserve;
void fieldStop(const char* what) {
  free(s_stopReserve); s_stopReserve = NULL;
  CtCrashStop(what);
  printf("FAIL: the game stopped: %s\n", what); fflush(stdout); fflush(stderr);
  // (g_hostInteractive's own test: this may come before the options are read)
  const char* vd = getenv("SDL_VIDEODRIVER");
  if (!g_fieldMain.args.selftest && !g_noPace && !getenv("CT_NOPACE") && !(vd && !strcmp(vd, "dummy"))) {
    static char msg[512];
    snprintf(msg, sizeof msg, "The game had to stop: %s.\n\nYour saved games were not touched. Close other programs before you "
             "start it again.\nThe details are in ct_crash.txt.", what);
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Belthasar", msg, NULL);
  }
  _Exit(STOP_EXIT);
}
static void fieldNoMemory(size_t bytes) {
  static char what[96];
  snprintf(what, sizeof what, "the system has no memory left (%lu bytes were refused)", (unsigned long)bytes);
  fieldStop(what);
}

// The frame's pace, its grade and its number.
static void frameEnd(FieldMain* fm) {
  if (!fm->args.selftest && !g_noPace) hostPace();         // the engine logic (VM delays, anim ticks, the validated px/frame
                                                  //   velocities) is all 60 Hz-based; the SPC is run by the same frames
  fieldLockGrade(fm->frameNo);                          // close the window and grade this frame
  fieldByteWatch(fm->frameNo); fm->frameNo++; g_sndTraceFrame = g_ctAudioTraceFrame = fm->frameNo;
  if (fm->args.selftest && !fm->args.worldTest && fm->frameNo >= fm->args.selftestFrames) {
    fieldSelftestEnd(fm, &g_frameWin);   // the self-test's end (moved out of main() unchanged, D8)
  }
}

// The start comes in three parts. Each returns FIELD_ARGS_GO to go on, or the program's exit code.

// The platform's side: its arguments and folders, the crash report, the threads.
static int startHost(int* argc, char*** argv) {
  g_ctPlainPost = fieldSoundFlush;
  g_ctWorldEntered = owWorldEntered;
#ifdef _OPENMP
  // Let the picture threads sleep between pictures (issue #6). The option pictures (frames between, the internal
  // resolution) use `omp parallel for`; MSVC's runtime keeps its workers spinning after each region, and at one region
  // per present they never stop. PASSIVE parks them instead. Android's libomp (-static-openmp) reads it too. A value
  // already in the environment wins.
  if (!getenv("OMP_WAIT_POLICY")) {
#ifdef _WIN32
    _putenv("OMP_WAIT_POLICY=PASSIVE");
#else
    setenv("OMP_WAIT_POLICY", "PASSIVE", 0);
#endif
  }
#endif
#ifdef __APPLE__
  int macStatus = CtMacConfigure(argc, argv);
  if (macStatus) return macStatus == 2 ? 0 : macStatus;
#endif
#ifdef __ANDROID__
  int androidStatus = CtAndroidConfigure(argc, argv);
  if (androidStatus) return androidStatus;
#endif
#ifdef __SWITCH__
  int nxStatus = CtSwitchConfigure(argc, argv);
  if (nxStatus) return nxStatus;
#endif
#if !defined(__APPLE__) && !defined(__ANDROID__) && !defined(__SWITCH__)
  // The player's start (launcher.h): with no arguments (or a dropped file) the game runs from the player's data
  // folder, and the ROM screen first makes that folder's data from their dump. Any '-' argument skips it.
  { int launcherStatus = CtLauncherConfigure(argc, argv);
    if (launcherStatus) return launcherStatus == 2 ? 0 : launcherStatus; }
#endif
  dbgInit();                                     // cache the debug env flags (hot loops read dbg.*)
  CtCrashInstall();                               // the player's crash report (ct_crash.txt): host only
  s_stopReserve = malloc(STOP_RESERVE); if (s_stopReserve) memset(s_stopReserve, 1, STOP_RESERVE);
  CtNeedOnFail(fieldNoMemory);
  CtMapVerifyStart();
  return FIELD_ARGS_GO;
}

// The game's side: the options, the player's data, the room it begins in or the state it takes up. The modes that only print end here.
static int startGame(FieldMain* fm, int argc, char** argv) {
  { const int art = fieldModeArt(argc, argv); if (art >= 0) return art; }   // (an art pack's files: they need no tables)
#ifdef CT_DATAFREE
  // A data-free build holds the generated tables as zeroed storage: fill them from the pack made from the player's
  // ROM before anything reads one (src/datapack.h, docs/ROM.md). A pack that does not match this build is refused.
  { char err[512];
    if (!CtDataPackLoadForArgs(argc, argv, err, sizeof err)) {
      printf("FAIL: tables: %s\n", err);
#ifdef __ANDROID__
      char msg[700];                             // (no console on a phone: say it, as android.c does for a missing file)
      snprintf(msg, sizeof msg, "The game's tables could not be read: %s.\n\nMake ct_assets.dat again with the "
               "Belthasar of this version (docs/ANDROID.md).", err);
      SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Belthasar", msg, NULL);
#endif
      return 2;
    } }
#endif
  if (getenv("CT_ANIMENG_SELFCHECK")) return ctAnimengSelfcheck();   // pose-engine gather vs the retired bake
  if (getenv("CT_ENEMY_STAGE_SELFCHECK")) return ctEnemyStageSelfcheck();   // ROM-driven pose staging vs oracle (O6)
  fm->args.data = NULL; fm->args.shot = NULL; fm->args.flagsPath = NULL;
  fm->args.sprTest = 0;   // --sprtest: dump every character's menu standing sprite + its placement
  fm->args.descTest = 0;  // --desctest: dump the ROM's stored item/equip DESCRIPTION for a set of ids
  fm->args.returnTest = 0;  // --returntest: a fight's return at once against its legs, on the 512 locations
  fm->args.walkScript = NULL;
  fm->args.walkPipe = 0;   // --walkpipe: each frame's key asked for on stdout (`wk <frame>`), read from stdin (`<hex mask> <first>`)
  fm->args.playScript = NULL;         // --play: the goal-directed driver (see the runner below)
  fm->scene = 1; fm->args.selftest = 0; fm->args.talkObj = -1; fm->args.gotoExit = 0; fm->args.frames = 0; fm->args.targetPage = 0;
  fm->args.chooseSel = 0; fm->args.doSelect = 0; fm->args.atX = -1; fm->args.atY = -1; fm->args.showPrio = 0; fm->args.worldTest = 0; fm->args.walkDir = 0;
  fm->args.reenterDest = -1;                                // --reentertest N: drive a real door transition into
                                                       // scene N (pins the scroll-camera re-seed on scene entry)
  fm->newGame = 0; fm->args.sceneSet = 0; fm->args.boot = 0; fm->args.loadWramPath = NULL; fm->args.loadStatePath = NULL;
  fm->args.battleTest = 0; fm->args.menuTest = 0; fm->args.battleWramPath = "saves/battle_re/gato_t0.raw.wram";
  { int rc = fieldParseArgs(fm, argc, argv); if (rc != FIELD_ARGS_GO) return rc; }   // the options (D8: fieldParseArgs)
  if (!fieldBattleTestSetup(fm)) return 2;      // --battletest/--menutest: the capture (D8: fieldBattleTestSetup)
  uint8_t gmem[0x200] = {0}; fm->haveFlags = 0;
  fieldStoryFlagsSetup(fm, gmem);                 // the story flags and the start (D8: fieldStoryFlagsSetup)
  if (!fm->args.data || !CtAssetsOpen(&fm->assets, fm->args.data)) { printf("FAIL: cannot open assets '%s'\n", fm->args.data ? fm->args.data : "(none)"); return 2; }
  CtArtData(fm->args.data);
  fieldLoadUiAssets(fm);                          // the font, windows, naming and menu sprites (D8: fieldLoadUiAssets)
  if (fm->args.sprTest) {
    return fieldModeSprTest(fm);   // the --sprtest headless mode (moved out of main() unchanged, D8)
  }
  if (fm->args.descTest) return fieldModeDescTest(fm);   // the --desctest headless mode (D8)
  if (fm->args.returnTest) return fieldModeReturnTest(&fm->assets);   // --returntest
  fieldLoadNamingAssets(fm);                      // the naming cursor, window, message box and menu font (D8)

  fieldLoadRomTables(fm);                         // the ROM (or the ROM-free container) and its tables (D8)

  // ---- CT_BATTLE_RENDERWRAM=<128KB wram>: render the three-PC battle surface (idle stances, active-PC bracket, HUD
  // strip) from a mid-battle WRAM seed through the interactive compose's own renderers, print a signature line and
  // dump the frame. Env: CT_BATTLEHUD_PHASE, CT_BATTLE_RENDER_SETACT=<seat>, CT_BATTLE_RENDEROUT=<raw>.
  // battle_3pc_lucca_frog.md sec. 7 and "Source notes".
  { const char* rw = getenv("CT_BATTLE_RENDERWRAM");
    if (rw) {
      return fieldModeRenderWram(fm, rw);   // the CT_BATTLE_RENDERWRAM headless mode (moved out of main() unchanged, D8)
    }
  }

  { const char* cp = getenv("CT_CARRYPARTY");          // test hook, not persistence: force the active party
    if (cp) { int a = 0, b = 0x80, c = 0x80; sscanf(cp, "%d,%d,%d", &a, &b, &c);   // straight into the host image,
      uint8_t* w = CtWramSys(fieldWram());                                          // where the party lives
      w[BR_PARTY_CHAR_ID] = (uint8_t)a; w[BR_PARTY_CHAR_ID + 1] = (uint8_t)b; w[BR_PARTY_CHAR_ID + 2] = (uint8_t)c; } }
  // A cold `--scene N` start has no previous location to have written the arrival bytes, and the lead's
  // load op runs the C0/42B8 arm on $0104 during the init pass below. Convention (shared with the --vm
  // resolver): the facing the loader tail leaves, 1 -- a real transition overwrites all five bytes at
  // its commit and the arm then reads the real ones (measured: an upward door arrives facing 0).
  { uint8_t* w0 = CtWramSys(fieldWram()); if (w0) w0[MR_FIELD_LEAD_FACING] = 1; g_arrivalFromSpawn = 1; }
  if (!fieldLoad(&fm->assets, &fm->f, fm->scene, fm->haveFlags ? gmem : NULL)) { printf("FAIL: render scene %d\n", fm->scene); return 3; }
  if (getenv("CT_DUMPWRAM") && fm->f.vm) {                 // probe: dump the live 128 KB WRAM image (--menutest/--loadwram
    const char* dp = getenv("CT_DUMPWRAM");            // seed format). The image is flat -- $7E at [0,0x10000), bank $7F
    FILE* wf = fopen(dp, "wb");                        // at [0x10000,0x20000), ct_wram_layout_assert -- so the whole of
    if (wf) {                                          // $7F goes out
      fwrite(CtSceneMem7E(fm->f.vm), 1, 0x20000, wf); fclose(wf);
      fprintf(stderr, "[dumpwram] wrote %s\n", dp); } }
  if (getenv("CT_SPRITEPROBE")) return fieldModeSpriteProbe(fm);   // probe: compose one sprite frame raw (D8)
  if (getenv("CT_DUMPMAP")) return fieldModeDumpMap(fm);   // probe: write the full baked map (D8)
  fm->pfacInit = 1;
  if (fm->f.vm && CtSceneActorCount(fm->f.vm) > 1) {           // PC1's scripted placement = the
    int pl, sp, ax, ay, fa;                            // spawn (scene 2: in bed, facing up)
    CtSceneActor(fm->f.vm, 1, &pl, &sp, &ax, &ay, &fa);
    if (pl) { fm->f.spawnX = ax; fm->f.spawnY = ay; fm->pfacInit = fa; }
  }
  fm->lead.px = fm->f.spawnX; fm->lead.py = fm->f.spawnY; fm->lead.plane = 1; fm->lead.facing = fm->pfacInit;   // (pz: the load's default, C0/0C4C `LDA #01 / STA $55`)
  // Seed $0100..$0104 for a debug entry: what the location-change commit C0/0C9D-0CBE (CtWramCommitLocation) would write,
  // the location asked for and the lead's spawn tile. A cold `--scene N` (or --battletest/--menutest) start skips the
  // commit, and these bytes are record 3 of a save (boot_loader.md S6).
  { uint8_t* w0 = CtWramSys(fieldWram());
    w0[MR_FIELD_LOCATION] = (uint8_t)(fm->scene & 0xFF); w0[MR_FIELD_LOCATION + 1] = (uint8_t)((fm->scene >> 8) & 0xFF);
    w0[MR_FIELD_LEAD_TILE_X] = (uint8_t)(((int)fm->lead.px / 16) & 0xFF);         // C0/0CB8's arrival tile pair, from the
    w0[MR_FIELD_LEAD_TILE_Y] = (uint8_t)(((int)fm->lead.py / 16) & 0xFF);         //   spawn this load actually used
    w0[MR_FIELD_LEAD_FACING] = (uint8_t)(fm->lead.facing & 3); }                     // C0/0CBC's arrival byte: bits 0-1 = facing
  fm->prevF5 = 0; fm->prevF9 = 0;                            // debug save/load (F5/F9) edge detection
  fm->camSeeded = 0;                                     // the camera lives in the VM ($1D0A/$1D0E coarse + $1D93/$1D96
                                                          //   phase, field_camera_unification.md); the render reads it
                                                          //   every frame (camPx = $1D0A*8 + phase&7). camSeeded=1
                                                          //   (WRAM/state): the seed carries the live camera; else
                                                          //   the C0/7506 entry law runs.
  if (fm->args.atX >= 0) { fm->lead.px = fm->args.atX; fm->lead.py = fm->args.atY; }                 // --at override (testing: stand behind a foreground tile; = the words / 16)
  memset(g_collRam + 0x1D00, 0, 0x100);                   // C0/7F7E -> C0/7F95: the load's DMA clear of $7E:1D00-1DFF
  { int z = fieldArrivalTileMode(&fm->f.C, fm->lead.px, fm->lead.py, fm->f.vm);     // C0/9DC3: the arrival tile's $1D34, $0155, the PCs' pairs
    // pz mirrors $0155 (disasm/notes/field_plane_0155.md): C0/9DC3 just stored the arrival tile's plane, or 1 for a
    // plane-0 tile. A scene with no VM has no $0155 to mirror: the value C0/9DFE would have stored, the same rule.
    if (fm->f.vm) fm->lead.plane = CtSceneMem7E(fm->f.vm)[0x0155] & 3;
    else if (z >= 0) fm->lead.plane = z & 3; }
  fieldSeedFromLoadWram(fm);                      // --loadwram: the VM + player from a lake state's WRAM (D8)
  fieldSeedFromBattleWram(fm);                    // --battletest: the VM + player from the raw capture (D8)
  fm->stateRestored = 0;                                 // (a restored snapshot already carries C0/B0E6's bytes)
  fieldRestoreLoadState(fm);                      // --loadstate: a debug F5 snapshot (D8)
  if (fm->camSeeded) fieldSeedVramTilemaps(&fm->f);             // the seed's tilemaps into the VRAM image (no fill ran)
  if (!fm->camSeeded && fm->f.vm) fieldFreshEntry(fm);   // fresh scene entry, no WRAM/state seed (D8: fieldFreshEntry)
  { const char* fl = getenv("CT_FIELDLOCK");            // the oracle lockstep, off unless asked
    if (fl && fm->f.vm) fieldLockInit(fl);
  }

  // CT_DUMPOBJROW: the object row for the oracle's fresh-load comparison, sampled after the location entry (the palette
  // slots are claimed at C0/2881, not by the scene load C0/56B0: objpal_allocator.md). CT_DUMPOBJROW_AT=<frame>: the row
  // at that field frame instead, for ops that run later (op 0x84, C0/4867 `STA $1B01,X`).
  if (getenv("CT_DUMPOBJROW") && fm->f.vm && !getenv("CT_DUMPOBJROW_AT")) fieldDumpObjRow(fm->f.vm, atoi(getenv("CT_DUMPOBJROW")), -1);

                                               // the overworld engine (cross-engine mode)
  CtWorldSetLeadSlot(owLeadSlotVisit, &g_owLead);       // the lead's visit, called in its slot of the object pass
  memset(&fm->world.data, 0, sizeof fm->world.data);
  // Note: the world is not loaded here. Its tables share the $7E the field and the battle use (a world load
  // overwrites $7E:3000-7E00 and the object array $0B30-1B30), so it loads only on a world entry. Availability is
  // a question about the asset.
  fm->world.blobLen = 0;
  fm->world.have = CtAssetGet(&fm->assets, CT_ASSET_WORLD, 0, &fm->world.blobLen) != NULL && fm->world.blobLen >= 6;
  // CT_OWBOAT_SHOT=<out.raw>: enter the overworld next to the coastal boat, run the ambient VM a couple of seconds and
  // write the composed 256x224 view. CT_OWBOOTSTRAP=<world>: run the entry's bootstrap (one object of class $0F63, script
  // $7F:0400, installed by C2/04F7; its op $09s spawn the rest) on the port's VM and compare what it builds with the
  // capture. sequence_table.md 9.4.
  if (getenv("CT_OWBOOTSTRAP") && fm->world.have) {
    return fieldModeOwBootstrap(fm);   // the CT_OWBOOTSTRAP headless mode (moved out of main() unchanged, D8)
  }
  if (getenv("CT_OWBOAT_SHOT") && fm->world.have && (g_owObjFromCapture = 1) && worldInit(CtWramSys(fieldWram()), &fm->assets, &fm->world.data, 0)) return fieldModeOwBoatShot(fm);   // (moved out of main() unchanged, D8)
  if (getenv("CT_OWEDGE_TEST") && fm->world.have) return fieldModeOwEdgeTest(fm);   // the camera over the map's edges, every world
  // headless check of the boat-ride VM: CT_OWRIDE_TEST=<wram> loads an oracle overworld WRAM
  // (e.g. the ferry .001 state) into the world engine and runs the ambient VM, printing the boat
  // object ($0C30) pc+pos whenever pc advances -- so its scripted sail path can be checked pc-for-pc
  // against the oracle's captured checkpoints. Pure VM test (no camera/render).
  if (getenv("CT_OWRIDE_TEST") && fm->world.have && worldInit(CtWramSys(fieldWram()), &fm->assets, &fm->world.data, 0)) return fieldModeOwRideTest(fm);   // (moved out of main() unchanged, D8)
  fm->world.on = 0; fm->world.tick = 0; fm->probe.worldStage = 0;
   fm->haveFlagsBuf = fm->haveFlags;
  if (fm->haveFlags) memcpy(fm->flagsBuf, gmem, 0x200);
  if (fm->args.worldTest) { fm->lead.px = 176; fm->lead.py = 216; }                // start on scene 1's world exit (the front door)

  // optional: drop the player on the first scene exit (headless door test)
  if (fm->args.gotoExit)
    for (int i = 0; i < fm->f.nexits; i++) {
      const uint8_t* p = fm->f.exits + 1 + (size_t)i * 16;
      if (!p[8]) continue;
      fm->lead.px = (p[0] | (p[1] << 8)) + ((p[4] | (p[5] << 8)) / 2);
      fm->lead.py = (p[2] | (p[3] << 8)) + ((p[6] | (p[7] << 8)) / 2);
      break;
    }

  // headless walk test: walk via the engine 8-way feeler collision (fieldPlayerCollide) until blocked
  if (fm->args.walkDir) return fieldModeWalkTest(fm);   // the headless walk test (moved out of main() unchanged, D8)
  return FIELD_ARGS_GO;
}

// The player's side: the settings, the controller, the sound, the window.
static int startScreen(FieldMain* fm) {
  if (fm->args.selftest) SDL_setenv("SDL_VIDEODRIVER", "dummy", 1);
  SDL_SetMainReady();
  // Audio is optional at every level: SDL_INIT_AUDIO may fail (headless CI runs with
  // SDL_VIDEODRIVER=dummy and often no audio device at all), the ROM may be absent, and the $C7
  // upload may not complete. Any of those degrades to a silent-but-correct run -- audio must never
  // be able to fail a regression check or block the engine.
  if (SDL_Init(SDL_INIT_VIDEO) != 0) { printf("FAIL: SDL_Init: %s\n", SDL_GetError()); return 4; }
  // The player's options (settings.h): read only by an interactive run -- a headless one (--selftest, CT_NOPACE, the
  // dummy video driver) keeps the defaults, so nothing a player saved can move a regression check.
  int noScreen;                                        // the dummy video driver: a test's run
  { const char* vd = SDL_GetCurrentVideoDriver();
    noScreen = vd && !strcmp(vd, "dummy");
    g_hostInteractive = !fm->args.selftest && !g_noPace && !noScreen;
    if (getenv("CT_OVERLAY_SHOT")) g_hostInteractive = 1; }   // (the probe below: the overlay without a visible window)
  CtSettingsLoad(g_hostInteractive);
  hostObjLimits();
#if defined(__ANDROID__) || defined(__SWITCH__)
  { CtSettings* st = CtSettingsGet(); st->fullscreen = 1; st->backend = CT_BACKEND_SDL; }   // the screen; OpenGL ES
#endif
  // The machine's controllers are the player's: a test's run leaves them alone even when CT_OVERLAY_SHOT makes it interactive
  // (a button held on one would reach the test's game).
  if (g_hostInteractive && !noScreen && SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) == 0) fieldPadOpen();
  if (getenv("CT_OVERLAY_SHOT")) printf("overlay-shot: the machine's controllers: %s\n", SDL_WasInit(SDL_INIT_GAMECONTROLLER) ? "open" : "left alone");
  fm->sound.on = (SDL_InitSubSystem(SDL_INIT_AUDIO) == 0);
  fm->sound.dev = 0;
  fm->sound.hz = 48000; fm->sound.perFrame = 0;
  fm->sound.buf = NULL;
  fm->sound.spc = NULL;
  // CT_AUDIO_FORCE=1 brings audio up even under --selftest (headless checks are silent by default). Under the rule
  // (CtAudioRuleOn) the SPC is part of the game's timing, so it runs headless too (`ruleSpc` below). A run that starts
  // from a WRAM image carries no SPC: it brings one up only when the lockstep oracle hands it the state's
  // (CtAudioSeedFromApu) or the harness names the state the image came from (CT_AUDIO_SEEDSTATE); otherwise it stays
  // silent. oracle_logical_frames.md.
  fm->wramSeeded = (fm->args.loadWramPath || fm->probe.battleWram || fm->args.loadStatePath) ? 1 : 0;
  fm->sound.seedSpc = fieldSeedState(fm->wramSeeded && CtAudioRuleOn() ? getenv("CT_AUDIO_SEEDSTATE") : NULL);
  // TEST SURFACE: a WRAM seed carries no VRAM, and the OAM pass draws its
  // sprites' tiles from it. The state the harness names for the SPC holds the PPU's: its VRAM into the field's image,
  // unless the harness gave one itself (CT_SEED_VRAM). No word is marked known (the BG's picture is unchanged).
  if (fm->sound.seedSpc && fm->wramSeeded && !getenv("CT_SEED_VRAM") && fieldSeedStateVram(g_fieldVram)) {
    fieldCharsKnown(1);
    fprintf(stderr, "[seedstate] VRAM from the state (the OAM renderer)\n");
  }
  fm->sound.ruleSpc = CtAudioRuleOn() && !getenv("CT_NOAUDIO") && (!fm->wramSeeded || fm->sound.seedSpc);
  fm->sound.ruleSeeded = fm->sound.ruleSpc && fm->wramSeeded && fm->sound.seedSpc;           // the SPC is the lockstep oracle's / the state's
  // The power-on (--boot from cold, under the rule): the machine starts at the reset, not at scene 0 lit. The SPC
  // powers on in its boot ROM and the reset's C0/0053 uploads the driver on the loader clock: the cartridge's 33 black
  // frames before loc 0's first NMI (below, before the frame loop).
  fm->powerOn = fm->args.boot && !fm->wramSeeded && fm->sound.ruleSpc;
  g_ruleAudio = CtAudioRuleOn() && (!fm->wramSeeded || fm->sound.seedSpc);    // ...and a WRAM run with a device keeps the non-rule clock
  CtSceneSetRuleIfast(g_ruleAudio);                             //   (the VM's tail rule with it)
  if (fm->f.vm) CtSceneLoadOpsPriced(1);   // the loads are walked (ct_field_load_cycles): their ops are CPU time, SPC or not
  fieldAudioOpen(fm);                             // the audio device and the SPC under the rule (D8: fieldAudioOpen)
  g_sndPaced = !fm->args.selftest && !g_noPace;                 // (the same test that picks the vsync'd renderer below)
  // The window and its backend (present.h). A headless run uses SDL's software renderer with the
  // picture under the logical size. An interactive one takes the player's window, backend, driver and vsync.
  if (!fieldWindowOpen(fm)) return 4;             // the window and its backend (D8: fieldWindowOpen)

  // The open's path, from the five flags above (the port keeps no C2/8040 `LDA $0A00` mode byte): MENU_VIA_C8 = a parked
  // op C8's screen (C0/0CC7's fade: the shop, the save point, the naming, the loader, `C8 00`'s exchange); MENU_RIBBON =
  // the X path's mode 1, the ribbon (neither that nor the Y path's exchange).
  fieldStateInit(fm);                             // the frame loop's state, before the first frame (D8: fieldStateInit)
  CtCrashSetSaver(fieldCrashSave, fm);
  return FIELD_ARGS_GO;
}

int main(int argc, char** argv) {
  FieldMain* const fm = &g_fieldMain;   // the run's state, every phase's argument
  int rc = startHost(&argc, &argv);
  if (rc == FIELD_ARGS_GO) rc = startGame(fm, argc, argv);
  if (rc == FIELD_ARGS_GO) rc = startScreen(fm);
  if (rc != FIELD_ARGS_GO) return rc;

  while (fm->running && !g_shotsExit) {
    frameHostEvents(fm);
    frameTransition(fm);
    frameScriptedPad(fm);
    frameMenuRequests(fm);
    frameDebugKeys(fm);
    // ---- Overworld mode: the M3 engine drives until a location entry ----
    // On the overworld only the menu screen itself (phase 2) takes the frame away from the world: its fades are `LDX #0011
    // / JSR C2/0454` at C2/252F (entry) and C2/257F (exit) = 17 frames with the NMI and the object array C2/0333 running,
    // so phases 1 and 3 run the world live under a brightness ramp. Phase 5 (C2/2E72's restore, C2/2C93's rebuild) is
    // NMI-off work with the world stopped: the menu block below keeps it black and counts it.
    if (fm->world.on && fm->menu.phase != 2 && fm->menu.phase != 4 && fm->menu.phase != 5) {
      fieldWorldFrame(fm, fm->fb, fm->pr, fm->s7);   // the world branch of the frame (D8: its body moved out of the loop, unchanged)
      continue;
    }
    frameUnderMenu(fm);
    if (fm->menu.phase && !fm->turn.held) { fieldMenuPhaseFrame(fm); continue; }   // no f.vm: on the overworld there is no scene (D8: fieldMenuPhaseFrame)
    frameTestActions(fm);
    frameWhoRuns(fm);
    frameTextBox(fm);
    frameScriptRequests(fm);
    frameTextLines(fm);
    frameLoopHead(fm);
    frameTextAdvance(fm);
    frameLead(fm);
    if (!fm->f.base) break;                                 // a door load failed -> stop safely
    frameTick(fm);
    frameDumps(fm);
    frameTransfers(fm);
    frameTraces(fm);
    frameTileCopies(fm);
    frameScreenSetup(fm);
    frameView(fm);
    frameMapBake(fm);
    framePictureBegin(fm);
    frameRoomDraw(fm);
    frameRoomDrawn(fm);
    frameOverlays(fm);
    frameShots(fm);
    frameStagePicture(fm);
    framePresent(fm);
    frameEnd(fm);
  }
  free(fm->fb); free(fm->sidx); free(fm->front); free(fm->probe.battleWram); free(fm->menuFb);
  fieldFree(&fm->f);
  if (fm->sound.dev) { SDL_PauseAudioDevice(fm->sound.dev, 1); SDL_CloseAudioDevice(fm->sound.dev); }
  CtAudioFree(fm->sound.spc); free(fm->sound.buf);
  CtOverlayShutdown(); CtPresentDestroy(fm->pr); (void)fm->win; SDL_Quit();
  // The run's effect-program coverage, so a check can grade "no opcode of the battles' programs was missing"
  // (CD/1680 kills a slot on an opcode this port has not derived; the count is cumulative over the process).
  if (getenv("CT_BATTLE_TRACE")) printf("fleeprog: run total stops=%d\n", CtBattleFxProgStops());
  CtAssetsClose(&fm->assets);
  return 0;
}
