// field_state.c - field.c's process state and small host helpers: the process-lifetime $7E image, the cart's SRAM,
// a scene's free, the title sequence's sound mailbox, the location song's lookup, the X-menu resume snapshot, the
// loader's menu host, the window wipe's per-line window 2 and the wide picture's assembly. Moved out of field.c
// unchanged (docs/ROADMAP.md D8).
#include "rom_verify.h"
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
#include "save_repair.h"
#include "lz.h"          // ct_lz_load_cost: the ROM's cost of a location load
#include "ct_vm.h"
#include "field_vm.h"     // ct_vm.c / scene.c calls kept out of the oracle's headers
#include "map_layers.h"  // the map's canvas
#include "ct_cpu_infra.h"    // the oracle, linked in for CT_FIELDLOCK
#include "ct_lake_state.h"
#include "battle.h"      // the battle module (the op 0xD8 handoff)
#include "objslot.h"     // FD/E292, FD/E39C: the location's colour animation records
#include "settings.h"    // player options (ct_settings.ini)
#include "overlay.h"     // the F1 options overlay (a stub without third_party/imgui)
#include "touchpad.h"    // on-screen gamepad (on by default on Android only)
#ifdef __ANDROID__
#include "android.h"     // the device's data paths
#endif
#include "launcher.h"    // data folder and ROM screen (Windows, Linux)
#include "present.h"     // window and render backend
#include "motion.h"      // internal scale and frames between (mods)
#include "fieldnative.h" // frames between, drawn from the map layers and sprites
#include "widext.h"      // widescreen margins from ct_wide.dat (a mod)
#include "tileanim.h"    // FD/DE98, FD/E022: animated BG tiles
#ifdef CT_DATAFREE
#include "datapack.h"    // data-free build: the tables below come from the pack
#endif
#include "tables/ow_gullmap.h" // ROM tile -> captured gull atlas slot
#include "oam.h"            // CtActorScreenCoords
#include "menu.h"
#include "menu_cost.h"         // the menu open's NMI-off stretch, priced
#include "field_cost.h"        // the reload after a menu close, priced (C0/01A5, C0/286C)
#include "title_intro.h"        // the X-button menu entry (C0/192F -> C2/8000 mode 1)
#include "audio.h"       // sound: driver upload, $2140-43 ports
#include "seq_xlat.h"    // $C3 stages translated from the ROM
#include "wipe.h"        // window wipe C3/01E4, C3/02DD; overworld window object C6/E241
#include "seq_gwarp.h"   // the gate warp (op 0xFF $80-$8F, bank $FD)
#include "seq_race.h"    // the race (entry 0, `FF 00` / `FF 09`): logic
#include "seq_pic.h"     // the race's picture (src/seq_racepic.c)
#include "seq_ending.h"   // the ending's $C3 stage (FF 2A/2B/2E/2F)
#include "seq_endingpic.h"   // its picture (entries 11, 14, 15)
#include "seq_entry3.h"   // entry 3 (FF 23, after the Blackbird)
#include "seq_entry4.h"   // entry 4 (FF 24, the Tyranno Lair: Lavos falls)
#include "debug_sections.h"
#include "seq_entry5pic.h"
#include "seq_entry5.h"   // entry 5 (C0/260E's A = 85: the vortex after Magus)
#include "seq_entry6.h"   // entry 6 (FF 26, the Epoch into Lavos's shell)
#include "seq_entry7.h"   // entry 7 (FF 07, the Day of Lavos after the lost final battle)
#include "host_text.h"
#include "field_host.h"
#include "host_world.h"
#include "field_canvas.h"  // the compositor's surface the other drawers plot through
#include "battle_draw.h"   // the battle's picture (src/battle_draw.c)
#include "scene_art.h"     // scene adjustments' art past a stage's edge (a mod)
#include "tables/ct_charbase.h" // $CC:0000 character base stats (new game)
#include "collision.h"   // CtCollisionShapeSolid (C0/9AD3)
#include "player.h"      // CtPlayerControl, input -> velocity (C0/881E)
#include "move.h"        // CtPlayerAnimSelect, the lead's facing/anim (C0/9E84)
#include "tables/ct_ng_pan.h"      // new-game pan: start camera and length
#include "world.h"       // the overworld engine
#include "ct_owobj.h"    // overworld object block layout (shared with world.c)
#include "tables/ow_era_placard.h"   // the era placard, captured per era from the oracle
#include "ct_owobj.h"        // (the placard is an overworld object)
#include "field_modes.h"
#include "field_treasure.h"
#include "field_window.h"
#include "field_sfx.h"
#include "field_caption.h"
#include "field_winrom.h"
#include "field_collide.h"
#include "field_wide.h"
#include "field_sprite.h"
#include "field_tilecopy.h"
#include "field_load.h"
#include "field_battle.h"
#include "field_pad.h"
#include "field_menubuf.h"
#include "field_lock.h"
#include "field_main.h"
#include "field_menu.h"
#include "field_setup.h"
#include "field_tests.h"
#include "field_menuloop.h"
#include "field_worldloop.h"
#include "world_ram.h"
#include "field_audioloop.h"
#include "field_bcompose.h"
#include "field_tall.h"
#include "field_frameloop.h"   // (the field_*.c files: field.c split up, docs/ROADMAP.md D8)
#include "crash_report.h"
#include "field_flow.h"
#include "field_sound.h"
#include "field_scene.h"
#include "field_state.h"
#include "field_ram.h"
#include "bank7f_ram.h"
#include "battle_ram.h"
#include "menu_ram.h"    // the battery's bytes by name

// ---- The process-lifetime $7E (disasm/notes/wram_lifetime.md, wram_load_census.md) ----
// In the ROM these 64 KB outlive every scene: a location change writes an enumerable set of spans into a surviving
// image and clears four windows, all by DMA (C0/2DF1). So there is one image, created once and handed to every scene
// (and to the overworld, which keeps the sound mailbox $1E00-$1E03 in it too).
static CtWram* g_wram = NULL;
CtWram* fieldWram(void) { if (!g_wram) g_wram = CtWramCreate(); return g_wram; }

// ---- The cart's SRAM: 8 KB at $30:6000-7FFF, where the save files live ----
// Image offset = addr - 0x6000: the slots $6000/$6A00/$7400, the signature/checksum tables $30:7FF8/$7FF0. A fresh cart
// reads $FF, and the checksum FF/FBE7 spans the whole $0A00 slot (the 0x1CC tail bytes too). It persists to a file as
// the battery does; CT_SRAM overrides the path. disasm/notes/save_write.md.
// (CT_SRAM_BYTES: field_menu.h)
static uint8_t g_sram[CT_SRAM_BYTES];
static int g_sramReady = 0;
static int g_sramUnread = 0;               // there is a file and it could not be read: it is not written over
static const char* fieldSramPath(void) {
  const char* p = getenv("CT_SRAM");
  return (p && *p) ? p : "ct_sram.srm";
}
int g_sramForceFresh = 0;                  // the attract vehicle (`--scene 433` from cold): a blank cart
uint8_t* fieldSram(void) {
  if (!g_sramReady) {
    memset(g_sram, 0xFF, sizeof g_sram);          // an erased cart
    // CT_SRAM_FRESH=1 boots from the erased cart and ignores any file on disk, so a save-write check is
    // idempotent (a second run would otherwise find the slot the first one wrote).
    if (!getenv("CT_SRAM_FRESH") && !g_sramForceFresh) {
      g_sramUnread = !CtSaveFileRead(fieldSramPath(), g_sram, sizeof g_sram);
      if (g_sramUnread) {
        printf("save-file: there is one, and it could not be read\n");
        hostNotice("The save file could not be read.\nNothing will be saved over it: close the game and look at the file.");
      }
    }
    g_sramReady = 1;
  }
  return g_sram;
}
// The event VM's one SRAM store (g_ctSramSink): op FF 9F's C2/8D65 `STA $30:7FE2`, the title's fourth-option flag. The
// cart keeps it on the battery at once, so the file is written as a save writes it.
void fieldSramSink(int off, int v) {
  if (off < 0 || off >= CT_SRAM_BYTES) return;
  fieldSram()[off] = (uint8_t)v;
  fieldSramStore();
}
// A save damaged by an earlier version (save_repair.h) is repaired in WRAM as it is loaded; the file changes when the game
// next writes it, and the file as it was is copied beside it first. An interactive run only: a headless one loads what the
// file holds, as the cartridge does (CT_SAVE_REPAIR=1 repairs there too, for the checks). Only a slot that holds a whole save,
// one the list erased as well (every version signed and summed what it wrote): the rest, which A with a direction loads too, is
// not the repair's.
static int g_sramKeepOriginal = 0;
enum { SLOT_SHEETS = BR_CHAR_SHEET - 0x2400 };       // (a slot begins with $7E:2400: FF/FAA3, FF/FAED)
static int saveRepairOn(void) {
  const char* e = getenv("CT_SAVE_REPAIR");
  return g_hostInteractive || (e && *e == '1');
}
static void saveRepairSay(unsigned did, char* text) {
  g_sramKeepOriginal = 1;
  hostNotice(text);
  for (char* p = text; *p; p++) if (*p == '\n') *p = ' ';
  printf("save-repair: %02X %s\n", did, text);
}
static int saveRepairSlot(int slot) {
  const uint8_t* sig = fieldSram() + SR_SLOT_SIGNATURE + slot * 2;
  return saveRepairOn() && CtMenuSaveSlotSums(fieldSram(), CT_SRAM_BYTES, slot) &&
         sig[1] == 0xE4 && (sig[0] == 0x1B || sig[0] == slot * 2);   // E41B, or what the list's erase leaves of it (C2/E8C6)
}
void fieldSaveRepair(int slot, uint8_t* wram) {
  if (!saveRepairSlot(slot)) return;
  const unsigned did = CtSaveRepair(wram);
  if (!did) return;
  char text[400]; CtSaveRepairText(did, text, sizeof text);
  saveRepairSay(did, text);
}
// The battery New Game + takes `slot` from: the cart's own, or a copy with that slot's sheets put right. The sheets alone: the
// story starts over and FF/FAED leaves the Masamune behind. Before the copy, since the new game's gear is worked out on them.
const uint8_t* fieldSaveRepairPlus(int slot) {
  static uint8_t cart[CT_SRAM_BYTES];
  if (!saveRepairSlot(slot)) return fieldSram();
  memcpy(cart, fieldSram(), sizeof cart);
  if (!CtSaveRepairSheets(cart + CtMenuSaveSlotBase(slot) + SLOT_SHEETS)) return fieldSram();
  char text[] = "An older version damaged this save.\nThe party's status is right in this new game.";
  saveRepairSay(CT_REPAIR_SHEETS, text);
  return cart;
}
static void notSaved(void) {
  char text[] = "NOT SAVED: the save file could not be written.\nMake sure the disk has room, that the file and its folder can be\n"
                "written and that no other program has it open, then save again.";
  char unread[] = "NOT SAVED: the save file could not be read when the game started.\nClose the game and look at the file.";
  char* t = g_sramUnread ? unread : text;
  hostNotice(t);
  for (char* p = t; *p; p++) if (*p == '\n') *p = ' ';
  printf("save-file: %s\n", t);
}
void fieldSramStore(void) {                // a save, and the VM's store above
  if (g_sramKeepOriginal && !g_sramUnread) {
    char copy[1200];
    const int kept = CtSaveRepairKeepOriginal(fieldSramPath(), copy, sizeof copy);
    // No copy: the player's progress is worth more than the damaged file, but that one goes only once the new one is whole.
    const int saved = kept || CtSaveRepairSwapIn(fieldSramPath(), g_sram, sizeof g_sram);
    printf("save-repair: %s\n", kept ? "the file as it was is kept beside it" : saved ? "saved, with no copy of the file as it was" : "NOT SAVED");
    if (!saved) { notSaved(); return; }
    g_sramKeepOriginal = 0;
    if (!kept) { hostNotice("Saved. The old save file could not be copied."); return; }
  }
  if (!g_sramUnread && CtSaveRepairSwapIn(fieldSramPath(), g_sram, sizeof g_sram)) return;
  notSaved();
}

// (CT_WRAMLIFE=1 / --wramlife, the $7E lifetime probe: field_load.c)
int g_wramLifeOn = 0;

void fieldFree(Field* f) {
  if (!f->sd) { free(f->base); free(f->prio); }       // (a scene's are the canvas's: fieldMapBake)
  if (f->vm) CtSceneFree(f->vm);
  if (f->sd) { CtMapCanvasForget(); CtFieldSceneClose(f->sd); }
  free(f->C.shp); free(f->C.zb); free(f->C.mv);
  f->C.shp = f->C.zb = f->C.mv = NULL;
  f->base = NULL; f->prio = NULL; f->vm = NULL; f->sd = NULL;
}
// ---- Title sequence mailbox ($7E:34AB / $7E:34C2, title_intro.md sec. 6.6) ----
// The overlay stages into the same $7E:1E00 mailbox the field and the battle use. $1E03 is persistent RAM
// (audio_commands.md sec. 10.4): $34AB writes only $1E01/$1E02 and $34D5 only $1E00, so whatever the previous command
// left in $1E03 goes out to $2143. Modelling the mailbox as the WRAM page keeps that.
uint8_t* g_titleMail = NULL;
void titleSoundMail(void* ctx, int off, uint8_t v) {
  (void)ctx;
  if (g_titleMail && off >= 0 && off < 4) g_titleMail[BR_SOUND_CMD + off] = v;
}
// $7E:5AAA: the setup's wait for the driver. It costs the ROM's CPU just over six frames, which the engine loses the
// same way the field VM loses a song upload's (song_load_freeze.md sec. 6).
int g_titleSpinFrames = 0;
long long g_titleWall = 0;          // the title opening's sound JSLs and spin: their master cycles (the hold's W)
void titleSoundWait(void* ctx) {
  int fr = 0;
  if (ctx) {
    int ok = CtAudioWaitReplyNibble((CtAudio*)ctx, &fr);
    g_titleWall += CtAudioLastPostRaster((CtAudio*)ctx, NULL, NULL, NULL);
    { static int mt = -1; if (mt < 0) { const char* e = getenv("CT_MAILTRACE"); mt = (e && *e) ? 1 : 0; }
      if (mt) fprintf(stderr, "mailtrace   TITLE $2143 wait -> %s after %d frame(s)\n",
                      ok ? "driver answered" : "GAVE UP", fr); }
  }
  g_titleSpinFrames = fr;
}
int g_titlePosts = 0;               // how many `JSL $C7:0004` the sequence has issued
int g_titlePostFrames = 0;          // the NMIs the last post's JSL crossed on the loader clock (the song's, at the open)
void titleSoundPost(void* ctx) {
  uint8_t* m = g_titleMail;
  if (!m) return;
  g_titlePosts++;
  { static int mt = -1; if (mt < 0) { const char* e = getenv("CT_MAILTRACE"); mt = (e && *e) ? 1 : 0; }
    if (mt) fprintf(stderr, "mailtrace   TITLE staged $1E00=%02X %02X %02X %02X\n",
                    m[BR_SOUND_CMD], m[BR_SOUND_CMD + 1], m[BR_SOUND_CMD + 2], m[BR_SOUND_CMD + 3]); }
  if (ctx) CtAudioService((CtAudio*)ctx, m);
  { static int mt = -1; if (mt < 0) { const char* e = getenv("CT_MAILTRACE"); mt = (e && *e) ? 1 : 0; }
    int fr = 0, el = 0; long long mc = ctx ? CtAudioLastPostRaster((CtAudio*)ctx, &fr, &el, NULL) : 0;
    g_titlePostFrames = fr; g_titleWall += mc;
    if (mt) fprintf(stderr, "mailtrace   TITLE posted -> $1E00=%02X (00 = the driver consumed it) priced %lld cycles, %d NMI(s)\n",
                    m[BR_SOUND_CMD], mc, fr); }
}
int fieldSoundVoices(void* ctx) { return CtAudioVoicesSounding((CtAudio*)ctx); }
uint8_t fieldSoundPort(void* ctx, int k) {
  uint8_t in[4], out[4];
  CtAudioPorts((CtAudio*)ctx, in, out);
  return out[k & 3];
}
int fieldLocationSong(int loc) {
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  long rec = 0x360000L + (long)loc * 14;              // HiROM: bank $F6 -> file (0xF6-0xC0)<<16
  if (!rom || rec >= rl) return -1;                   // no ROM -> same as "declined": leave $29AE alone
  uint8_t song = FR(rec);
  return (song & 0x80) ? -1 : song;                   // C0/1B7D BMI
}


// The show/hide timeline, so the draw-list gate is checked and not only its shown end (an idling drive draws a gated
// placard and an always-on one alike on the last frame).
int g_placardFlipN = 0, g_placardFirstShown = -1, g_placardPrevShown = -1;
// What the show is worth in the ROM's own number: $7E:1BF7 on the frame the placard comes back. The script's gate is
// `4C F7 1B 78 0A`, so it must be $78. (The frame count between step and show is 119 or 120, depending on the object's
// phase in its 2-frame op-38 cycle; the counter value is the constant.)
int g_placardShowAt = -1;
int g_placardFlipF[8]; uint8_t g_placardFlipTo[8];
int g_placardEra = -1, g_placardX, g_placardW, g_placardPx;   // the era placard this OW compose drew
                                                                     // (-1 = none: not on this frame's draw list)


// ---- X-menu resume snapshot (--menutest): everything the menu must not perturb ----
// menu_entry.md sec. 4: the field is frozen across the menu (the fades C0/193E and C0/2824 are synchronous EC60
// loops), so the state at the press must equal the state at the resume: player, camera, every actor's
// position/facing, every VM IP, party.
// (MtSnap: field_main.h)
void mtSnapshot(CtScene* vm, double px, double py, int pz, int pfac, MtSnap* o) {
  memset(o, 0, sizeof *o);
  o->px = px; o->py = py; o->pz = pz; o->pfac = pfac;
  if (!vm) return;
  CtSceneCameraPx(vm, &o->camX, NULL);              // the camera lives in mem.s -- read it (menu-frozen => pre==post)
  CtSceneGetParty(vm, &o->party[0], &o->party[1], &o->party[2]);
  o->n = CtSceneActorCount(vm); if (o->n > 64) o->n = 64;
  for (int i = 0; i < o->n; i++) {
    int pl, sp;
    CtSceneActor(vm, i, &pl, &sp, &o->ax[i], &o->ay[i], &o->afc[i]);
    o->ip[i] = CtSceneObjIp(vm, i, &o->pr[i]);
  }
}

// The CtMenuHost the load screen (menu mode 0 / screen $0E) renders through: the X-menu host's hooks (the chrome plane
// and the engine's menu font) plus the cart's 8 KB, so the slot rows read back through the ROM's own FF/F9C4 gate.
// See boot_loader.md.
void fieldLoaderHost(CtMenuHost* o) {
  memset(o, 0, sizeof *o);
  o->mem = CtWramSys(fieldWram()); o->glb = o->mem + 0x10000;
  o->drawGlyph = drawMenuGlyph; o->drawGlyphDim = drawMenuGlyphDim;
  o->drawGlyphDim2 = drawMenuGlyphDim2; o->drawGlyphYellow = drawMenuGlyphYellow; o->drawGlyphCyan = drawMenuGlyphCyan;
  o->drawGlyphSave = drawMenuGlyphSave;
  o->handCursor = nsHand; o->arrowTri = nsTri;
  { long rl = 0; o->rom = CtBattleRom(&rl); o->romLen = rl; }
  o->vwfWidth = mVwfWidth; o->vwfDraw = mVwfDraw;   // the dialogue VWF the slot rows use
  o->sram = fieldSram(); o->sramLen = CT_SRAM_BYTES;
}

// ---- the window wipe's per-line window 2 (field_window_wipe.md sec. 5) ----
// The edge HDMA channel 7 hands line `line` (1..224) while a wipe's shadows are armed: FD/C477's table `E4 <T> F0
// <T+64> 00` with T = $7F:17C8 or $7F:18A8, the data C3/01E4 wrote. Returns the window's [l, r] and 1, or 0 when
// nothing is masked: TMW ($7F:1522) clear, or no wipe ($0350 = 0).
int fieldWipeWindow(const uint8_t* wram, const uint8_t* tab, int setA, int line, int* l, int* r) {
  // The mask outlives the wipe: TMW ($7F:1522) decides whether the layers are windowed. The opening wipes clear it
  // (C0/406C, C0/40FE, C0/2307); the closing ones (94/95) leave TMW at $17 with the edge closed, so the screen stays
  // black. field_window_wipe.md.
  if (!wram || !(CtVmHdmaAhead(wram, FV_TMW_SHADOW - 0x10000) & 0x17)) return 0;   // (TMW as this picture's lines read it: ct_vm.c CtVmHdmaAhead)
  // ...and only window 2's. The wipe hands window 2 to every layer (C0/22D8: $0BD9/$0BDA/$0BDB = $88); the iris (C0/2214)
  // arms TMW = $17 too, but with W12SEL = $22 (window 1 on BG1/BG2) and tables of (left, right) pairs.
  if (!(wram[FR_W12SEL_SHADOW] & 0x88)) return 0;
  // Which table the channel reads this frame: read after this frame's C0/00C7, $0153 bit 0 set -> set A ($7F:11E1,
  // data $18A8), clear -> set B ($7F:1499, data $17C8); the calls write $17C8 on an odd $0351 and $18A8 on an even
  // one, so the channel shows each call's table one frame later. field_window_wipe.md.
  const uint8_t* t = tab + B7_IMAGE(B7_FIELD_HDMA_WINDOW) + (setA ? 0xE0 : 0);
  int i = line - 1; if (i < 0) i = 0; if (i > 211) i = 211;                          // E4 (100) + F0 (112) lines, then held
  int v = t[i];
  if (wram[FV_WIPE_EDGE] & 1) { *l = wram[FR_WH2_SHADOW]; *r = v; }                          // FD/C233 BIT #01 -> $2129 (WH3, right)
  else                  { *l = v; *r = wram[FR_WH3_SHADOW]; }                                //                 -> $2128 (WH2, left)
  return 1;
}
// What the frame after this one's NMI shows (the field's logic frame P is the cartridge's picture P+2): that NMI
// programs channel 7 with the set $0153 names now, and the data is the buffer after the next C0/22D8 call (C0/00B1,
// before the lines are drawn). The shadows the gates read are this frame's. field_window_wipe.md;
// gate_warp_fd_family.md sec. 10.
uint8_t g_wipeNext[0x20000];
// CT_CURTAINCHECK=1: the window's lines the picture is drawn from against the ones made from the curtain's intent.
static long cuField, cuWorld, cuBad, cuOther, cuTold;
static void curtainTotals(void) {
  printf("curtaincheck: %ld field frames, %ld overworld frames, %ld lines differ; %ld frames of other lines\n", cuField, cuWorld, cuBad, cuOther);
  fflush(stdout);
}
static int curtainCheckOn(void) {
  static int on = -1;
  if (on < 0) { on = getenv("CT_CURTAINCHECK") != NULL; if (on) atexit(curtainTotals); }
  return on;
}
static void curtainCheck(const CtFrameCurtain* c, int world, const int16_t* L, const int16_t* R) {
  if (!c->on) { cuOther++; return; }
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  uint8_t e[224];
  CtWipeEdges(rom, rl, c->mode, c->step, c->seed, e);
  if (world) cuWorld++; else cuField++;
  for (int y = 0; y < 224; y++) {
    const int v = e[y < c->lines ? y : c->lines - 1], l = c->right ? c->still : v, r = c->right ? v : c->still;
    if (L[y] == l && R[y] == r) continue;
    cuBad++;
    if (cuTold++ < 12) printf("curtaincheck: mode %d step %d line %d: rows %d..%d intent %d..%d\n", c->mode, c->step, y, L[y], R[y], l, r);
  }
}
static void curtainFrom(CtFrameCurtain* c, const CtWipeStory* st, int odd) {
  c->mode = st->mode; c->step = CtWipeStoryShown(st, odd); c->on = c->step > 0;
  memcpy(c->seed, st->seed, sizeof c->seed);
}
// The overworld's: channel 2's table names the half (`$7E:8A43`), the edge that moves is window 1's right one. A field circle or
// quad is not this picture's.
void owCurtainFill(CtFrameWindows* fw, const uint8_t* wram, const CtFrameLines* fl) {
  memset(&fw->curtain, 0, sizeof fw->curtain); memset(&fw->circle, 0, sizeof fw->circle); memset(&fw->quad, 0, sizeof fw->quad);
  uint8_t dm, bb; uint16_t tb;
  if (!wram || !(fl->hdmaen & 0x04) || !CtWorldHdmaGet(2, &dm, &bb, &tb) || bb != 0x27) return;
  const uint32_t p = wram[WR_HDMA_TABLE2 + 1] | wram[WR_HDMA_TABLE2 + 2] << 8, base = g_owWipeStory.at;
  if (CtWipeStoryStands(&g_owWipeStory, wram) && (p == base || p == base + 0xE0)) curtainFrom(&fw->curtain, &g_owWipeStory, p == base);
  fw->curtain.right = 1; fw->curtain.still = fl->wh0; fw->curtain.lines = 224;
  if (curtainCheckOn()) curtainCheck(&fw->curtain, 1, fl->win1L, fl->win1R);
}
// The wipe's window on each row (in the view's columns, before the clip) and its colour, into the frame's windows: the
// view draws it from there (fieldWipeDraw), the widescreen across the whole width (fieldWideAssemble), the extra lines
// from their nearest row (fieldTallRows).
void fieldWipeFill(CtFrameWindows* fw, const uint8_t* wram, const CtFramePalette* pal) {
  memset(fw->wipeOn, 0, sizeof fw->wipeOn);
  memset(&fw->curtain, 0, sizeof fw->curtain);
  static CtWipeStory story; story = g_fieldWipeStory;
  if (wram) CtWipeStoryStands(&story, wram);
  int l, r;
  const uint8_t* tab = wram;
  if (wram && wram[FR_WINDOW_FX_STATE] == 3 && wram[FV_WIPE_MODE]) {       // the next C0/22D8 steps C3/01E4 (22D8's first arm)
    long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
    memcpy(g_wipeNext, wram, sizeof g_wipeNext);
    if (CtWipePeek(rom, rl, g_wipeNext, CT_WIPE_FIELD_X, CT_WIPE_FIELD_DB) == 0) { tab = g_wipeNext; CtWipeStoryStep(&story, g_wipeNext); }
  }
  int setA = wram && !(wram[FR_HDMA_BUILD_FLAGS] & 1);
  { static int tr = -1; if (tr < 0) tr = getenv("CT_WIPETRACE") ? 1 : 0;      // why a frame is (not) masked
    if (tr && wram && (wram[FV_WIPE_MODE] || (wram[FV_TMW_SHADOW] & 0x17)))   // a wipe runs, or its window still stands
      { int on = fieldWipeWindow(wram, tab, setA, 1, &l, &r);
        printf("wipemask: $0350=%02X $0139=%02X $7F1522=%02X $013C=%02X $0119=%02X $0351=%02X $0153=%02X $0386=%02X "
               "17C8=%02X,%02X,%02X 18A8=%02X,%02X,%02X -> %s l=%d r=%d\n",
               wram[FV_WIPE_MODE], wram[FR_WINDOW_FX_STATE], wram[FV_TMW_SHADOW], wram[FV_WIPE_EDGE], wram[FR_INIDISP_SHADOW], wram[FV_WIPE_STEP], wram[FR_HDMA_BUILD_FLAGS], wram[FR_C3_SEED],
               wram[B7_IMAGE(B7_FIELD_HDMA_WINDOW)], wram[B7_IMAGE(B7_FIELD_HDMA_WINDOW) + 60], wram[B7_IMAGE(B7_FIELD_HDMA_WINDOW) + 120],
               wram[B7_IMAGE(B7_FIELD_HDMA_WINDOW) + 0xE0], wram[B7_IMAGE(B7_FIELD_HDMA_WINDOW) + 0xE0 + 60], wram[B7_IMAGE(B7_FIELD_HDMA_WINDOW) + 0xE0 + 120],
               on ? "masked" : "NOT masked", on ? l : -1, on ? r : -1); } }
  if (!fieldWipeWindow(wram, tab, setA, 1, &l, &r)) return;
  curtainFrom(&fw->curtain, &story, !setA);
  fw->curtain.right = wram[FV_WIPE_EDGE] & 1; fw->curtain.still = fw->curtain.right ? wram[FR_WH2_SHADOW] : wram[FR_WH3_SHADOW];
  fw->curtain.lines = 0x64 + 0x70;                                                   // channel 7: E4, F0
  if (curtainCheckOn()) {
    int16_t L[224], R[224];
    for (int y = 0; y < 224; y++) { int a = 0, b = 0; fieldWipeWindow(wram, tab, setA, y + 1, &a, &b); L[y] = (int16_t)a; R[y] = (int16_t)b; }
    curtainCheck(&fw->curtain, 0, L, R);
  }
  uint16_t c0 = pal->cgram[0];                                                       // CGRAM 0, the backdrop
  int cr = c0 & 0x1F, cg = (c0 >> 5) & 0x1F, cb = (c0 >> 10) & 0x1F;
  fw->wipeBd[0] = (uint8_t)((cr << 3) | (cr >> 2)); fw->wipeBd[1] = (uint8_t)((cg << 3) | (cg >> 2)); fw->wipeBd[2] = (uint8_t)((cb << 3) | (cb >> 2));
  for (int y = 0; y < CAMH; y++) {
    if (!fieldWipeWindow(wram, tab, setA, y + 1, &l, &r) || l > r) continue;
    fw->wipeOn[y] = 1; fw->wipeL[y] = (int16_t)l; fw->wipeR[y] = (int16_t)r;
  }
}
void fieldWipeDraw(const CtFrameWindows* fw, uint8_t* fb) {
  CtMotFrame* m = &g_motBuf[g_motIdx];
  for (int y = 0; y < CAMH; y++) {
    if (!fw->wipeOn[y]) continue;
    const int l = fw->wipeL[y], r = fw->wipeR[y] >= CAMW ? CAMW - 1 : fw->wipeR[y];
    if (m->w == CAMW) for (int x = l; x <= r; x++) m->own[y * CAMW + x] = CT_MOT_FIXED;   // (the curtain is screen-fixed;
    for (int x = l; x <= r; x++) memcpy(fb + ((size_t)y * CAMW + x) * 3, fw->wipeBd, 3);  //  a wide record: the assembly's)
  }
}

// The widescreen frame: the wide picture's sides under the frame's brightness (and its blank lines) around the finished
// 256-wide view. The wipe spans the whole width: its window's edges are the view's scaled to the picture (an edge at the
// view's column 0 at the picture's 0, at 255 at its last), so the curtain crosses the wide screen in the same frames; where
// the view's own mask no longer falls, the picture before the overlays shows (it was masked in the view).
int wideWipeEdge(int e, int w) { return e <= 0 ? (e < 0 ? -1 : 0) : e >= CAMW - 1 ? (e >= CAMW ? w : w - 1) : (e * (w - 1) + (CAMW - 1) / 2) / (CAMW - 1); }
// x0 = where the 256 view stands in the picture; xc = the picture's middle. When the camera stopped at a room's edge they
// differ: the view's screen-fixed pixels (what the overlays drew over the composed picture: the box, a menu's strip) go
// to the middle, as a screen's UI does, and the world (the composed picture) stays where the camera put it.
// The brightness and the blank lines are the frame's screen part (frame.h CtFrameScreen): motLevel, blankFrom.
void fieldWideAssemble(uint8_t* out, const uint8_t* wpic, const uint8_t* view, int w, int x0, int xc,
                              const CtFrameScreen* scr, CtMotFrame* m, const CtFrameWindows* fw) {
  const int bright = scr->motLevel, blankFrom = scr->blankFrom;
  for (int y = 0; y < CAMH; y++) {
    uint8_t* o = out + (size_t)y * w * 3; const uint8_t* s = wpic + (size_t)y * w * 3;
    if (bright <= 0 || y >= blankFrom) memset(o, 0, (size_t)w * 3);
    else if (bright >= 15) memcpy(o, s, (size_t)w * 3);
    else for (int i = 0; i < w * 3; i++) o[i] = (uint8_t)(s[i] * bright / 15);
    if (fw->wipeOn[y] && !(y >= blankFrom) && bright > 0) {
      int l = fw->wipeL[y], r = fw->wipeR[y], L = wideWipeEdge(l, w), R = wideWipeEdge(r, w);
      uint8_t bdd[3]; for (int c = 0; c < 3; c++) bdd[c] = (uint8_t)(bright >= 15 ? fw->wipeBd[c] : fw->wipeBd[c] * bright / 15);
      for (int x = 0; x < w; x++) {
        int masked = x >= L && x <= R, vx = x - x0;
        if (masked) { memcpy(o + x * 3, bdd, 3); if (m && m->w == w) { m->own[y * w + x] = CT_MOT_FIXED; m->world[y * w + x] = 0; } }
        else if (vx >= 0 && vx < CAMW && !(vx >= l && vx <= r)) memcpy(o + x * 3, view + ((size_t)y * CAMW + vx) * 3, 3);
        // (else: the picture's own pixel, already in o -- a side, or a view pixel the view had masked)
      }
      continue;
    }
    if (xc == x0) { memcpy(o + (size_t)x0 * 3, view + (size_t)y * CAMW * 3, (size_t)CAMW * 3); continue; }
    const uint8_t* v = view + (size_t)y * CAMW * 3; const uint8_t* p = wpic + ((size_t)y * w + x0) * 3;
    // A view pixel is screen-fixed when an overlay recorded it so (the box: drawCtWindow's CT_MOT_FIXED at the view's
    // place) or, for the overlays that record nothing, when it differs from the world's pixel there. (By colour alone,
    // a box pixel equal to the world under it would stay with the world.)
    uint8_t foRow[CAMW]; const uint8_t* fo = NULL;  // (a copy: the middle's marks are written into the same row below)
    if (m && m->w == w) { memcpy(foRow, m->own + (size_t)y * w + x0, CAMW); fo = foRow; }
    for (int vx = 0; vx < CAMW; vx++) {              // (the world's pixels at the camera's place first...)
      int same = !(fo && fo[vx] == CT_MOT_FIXED);
      for (int c = 0; c < 3 && same; c++) { int e = bright >= 15 ? p[vx * 3 + c] : bright <= 0 ? 0 : p[vx * 3 + c] * bright / 15;
                                            if (e != v[vx * 3 + c]) same = 0; }
      if (same) memcpy(o + ((size_t)x0 + vx) * 3, v + vx * 3, 3);
    }
    for (int vx = 0; vx < CAMW; vx++) {              // (...then the screen-fixed ones at the middle)
      int same = !(fo && fo[vx] == CT_MOT_FIXED);
      for (int c = 0; c < 3 && same; c++) { int e = bright >= 15 ? p[vx * 3 + c] : bright <= 0 ? 0 : p[vx * 3 + c] * bright / 15;
                                            if (e != v[vx * 3 + c]) same = 0; }
      if (!same) { memcpy(o + ((size_t)xc + vx) * 3, v + vx * 3, 3);
                   if (m && m->w == w) { m->own[y * w + xc + vx] = CT_MOT_FIXED; m->world[y * w + xc + vx] = 0; } }
    }
  }
}
