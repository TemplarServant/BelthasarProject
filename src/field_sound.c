// field_sound.c - field.c's sound hooks: the location song's post (C0/1B53), the field's and a fight's sound posts and
// their SPC time, the cold init, the load's sound sink, the CT_LITTAPE / CT_CLKTAPE tapes, a stage's opening lead, the
// race's sound hooks and a native stage's opening priced whole. Moved out of field.c unchanged (docs/ROADMAP.md D8).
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
#include "lz.h"          // ct_lz_load_cost: the ROM's cost of a location load
#include "ct_vm.h"
#include "field_vm.h"     // ct_vm.c / scene.c calls kept out of the oracle's headers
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
#include "seq_entry13.h"  // FF 2D's own opening and layers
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
#include "draw_list.h"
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
#include "field_audioloop.h"
#include "field_bcompose.h"
#include "field_tall.h"
#include "field_frameloop.h"   // (the field_*.c files: field.c split up, docs/ROADMAP.md D8)
#include "crash_report.h"
#include "field_flow.h"
#include "field_sound.h"
#include "field_ram.h"
#include "battle_ram.h"
#include "menu_ram.h"

// ---- C0/1B53: the location song (disasm/notes/audio_commands.md sec. 7) ----
// The loader chain is C0/00F4 = 092B -> 1B53 (the song) -> 0960, so the song is committed before the scene script
// exists (an init's op 0xEA overrides it): it runs before CtSceneCreate and is handed over as a carry. It stages
// $1E00-$1E03 and stores $7E29AE with plain writes (C0/1B5F-1B86), APU or not. Returns the song id, or -1 when the
// record's bit 7 is set (C0/1B7D's BMI skips both the store and the play).
CtAudio* g_fieldAudio = NULL;
void menuPreludeSpc(int phase) {          // the menu open's SPC time (menuShellPrelude)
  if (!g_fieldAudio || !g_ruleAudio || hostSyncFree() || hostSoundInstant()) return;   // (not under the sync / upload mods)
  if (phase == 0) CtAudioAdvance(g_fieldAudio, MENU_PRELUDE_SPC_LEAD);
  else CtAudioFrame(g_fieldAudio);
}
// The VM's `JSL $C7:0004` and its two APU out-port polls ($ED waits on $2141, $EE on $2143), routed to the sound
// module; with no sink installed the polls read 0, so a headless run never waits on an absent APU.

// The fight's V-IRQ. Every fight NMI -- D1/E77C (IRQ vector D1/FE97, installed by D1/F1B0) and the exit tail's D1/F4C0
// (CD/0418) -- opens with `LDA #A1 / STA $4200` (D1/E792, D1/F4D6): the V-IRQ armed at the field's VTIME 211 (C0/0B47
// `LDA #00D3 / STA $4209`). D1/FE97 then waits for that line's H-blank (D1/FEB8 `LDA $4212 / AND #40 / BEQ`), beam time
// on both sides like the field's C0/ECEB: about 1,050 cycles a frame, the only beam time outside bank C7.
// A field script's JSL meets the field's V-IRQ (g_fieldIrqLine, set per frame in main()), a fight's JSL the fight's
// (FIGHT_IRQ_LINE); every other post of this host (menus, shops, the world) meets none (CtAudioSetRuleIrq -1, the default).
void fieldSoundPost(void* ctx, uint8_t* mem7E) {
  if (g_ruleAudio) CtAudioSetRuleIrq((CtAudio*)ctx, g_fieldIrqLine);
  CtAudioService((CtAudio*)ctx, mem7E);
  if (g_ruleAudio) CtAudioSetRuleIrq((CtAudio*)ctx, -1);
}
// The battle's JSL under the rule (the battle's sound port, sound_port.h; CtAudioRuleOn): it starts where the battle NMI's own waits
// left the beam (its last raster wait's line, else the pad latch's auto-read, else the vblank), and every NMI the JSL
// spans waits the same. Returns the vblanks it crossed.
int fieldSoundPostBattleRule(void* ctx, uint8_t* mem7E, int nmiLine, int padLatch) {
  CtAudio* a = (CtAudio*)ctx; int fr = 0;
  long at = nmiLine ? CtAudioRuleLineAt(nmiLine) : (padLatch ? CtAudioRulePadWait() : 0);
  CtAudioSetRulePost(a, at, at); CtAudioSetRuleIrq(a, FIGHT_IRQ_LINE);
  CtAudioService(a, mem7E);
  CtAudioLastPostRaster(a, &fr, NULL, NULL);
  CtAudioSetRulePost(a, CtAudioRulePadWait(), CtAudioRulePadWait());   // back to the field's own
  CtAudioSetRuleIrq(a, -1);
  return hostSoundInstant() ? 0 : fr;                // (instant uploads: the fight never stalls on its SPC)
}
void fieldSoundFrameSpc(void* ctx) { CtAudioFrame((CtAudio*)ctx); }   // a headless fight's frame of SPC (the rule)
// The event VM's sink: the same JSL, priced (the loader clock's frames crossed and return line), so the VM loses the
// frames a synchronous song upload costs the ROM (song_load_freeze.md section 6).
int g_sndTraceFrame = 0;   // CT_SNDTRACE: the field loop's frame, stamped on every post below
int g_loadSpcLead = 0;   // this iteration loads a location: its sound posts run before the SPC's slice (below)
int g_titleOpenSpc = 0;     // this iteration opens the title (`FF 02`): its sound posts come before the frame's slice
int g_dfRebootLoad = 0;     // op 0xDF / 0xE1 rebooted this iteration (C0/3B71's spin saw the vblank): the load follows
int g_stageRebootLoad = 0;  // an overlay machine's END rebooted this iteration (no $3177): the load follows on the next
uint32_t g_loadSpcBase = 0;     // a field load's SPC cycle at that vblank, and the iteration that loaded
int g_loadSpcBaseOn = 0, g_loadSpcBaseF = 0;
// LOAD_SPC_LEAD .. RESET_LOAD_SPC_LEAD (the loads' and the title's SPC leads): field_flow.h

// C0/000E, the cold init a running game jumps into (C0:FF00 -> FD:C000 -> C0:000E): C0/2DF1's three clears ($7E:0000 x
// $0500, $7E:0700 x $E900, $7F:5080 x $5080), `JSL C7:0000` (C0/0053) and the SRAM scan (C0/0057, $7F0061). Returns the
// WRAM; *cyc is the CPU time owed as the load's black frames, *wall the driver upload's. reset.md.
uint8_t* fieldColdInit(CtAudio* audio, const char* why, int frameNo, long* cyc, long* wall) {
  uint8_t* cw = CtWramSys(fieldWram());
  CtDrawListClear();                                       // ($0E00-$0EFF, the field's list page, goes with the clears below)
  memset(cw + 0x0000, 0, 0x0500); memset(cw + 0x0700, 0, 0xE900); memset(cw + 0x15080, 0, 0x5080);
  // The DMA's own time (dma.c dma_doDma: a transfer's 8-cycle overhead, 8 per channel, 8 per byte).
  *cyc = 8L * (0x0500 + 0xE900 + 0x5080) + 3L * 16 + RESET_SRAM_SCAN;
  if (audio) { long long um = 0; int uf = 0;
    if (CtAudioColdBoot(audio, &um, &uf)) *wall = (long)um;
    CtAudioSeedMailboxPage(audio, cw);
    printf("reset: C0/0053 JSL C7:0000 re-uploaded the driver on the running SPC: %lld master cycles, %d frame(s)\n", um, uf); }
  cw[0x10061] = (uint8_t)CtMenuSaveBootScan(fieldSram(), CT_SRAM_BYTES, cw, ctCharBase, (long)sizeof ctCharBase);
  printf("reset: %s -> C0/000E cold init at f%d%s: WRAM cleared, $7F0061=%d, reboot into loc %03X\n",
         why, frameNo, strcmp(why, "CF/E702 JML C0:FF00") ? "" : " ($BB00 reached 0)",
         cw[0x10061], cw[MR_FIELD_LOCATION] | (cw[MR_FIELD_LOCATION + 1] << 8));
  return cw;
}
// The wall cycles a load's sound JSLs took, from what the sink reports for them (CtSceneLoadSongPrice /
// CtSceneLoadPostsFlush: NMIs crossed << 10 | the end line, for a clock that began on line 12): the elapsed lines are the
// (end - 12) + 262k whose run from line 12 reaches line 225 exactly that many times; 1364 cycles a line.
long loadSinkWall(int sp) {
  int nmi = sp >> 10, el = sp & 1023;
  for (int k = 0; k < 400; k++) {
    long e = (long)el - 12 + 262L * k;
    if (e < 0) continue;
    int hits = (12 + e >= 225) ? (int)((12 + e - 225) / 262) + 1 : 0;
    if (hits == nmi) return e * 1364L;
  }
  return 0;
}
// CT_LITTAPE=<file> (tools/playthrough.py cmp --clock): the cartridge's lit frames, one decimal a line, ascending.
// CT_CLKTAPE=<file> (the same mode): the frames the play clock `$0400` ticks again after a pause of two frames or more
// -- where an NMI-off load ends (a room entered by op DE / DF / E1 lights itself from its script). field_load_cost.md.
int fieldTapeNext(const char* env, int frame) {
  static int* tt[2]; static int nn[2] = { -1, -1 };
  int w = env[3] == 'C';                                   // CT_CLKTAPE / CT_LITTAPE
  int* t = tt[w]; int n = nn[w];
  if (n < 0) {
    n = 0; const char* f = getenv(env); FILE* fp = (f && *f) ? fopen(f, "r") : NULL;
    if (fp) { int cap = 256, v; t = (int*)malloc(sizeof(int) * (size_t)cap);
              while (t && fscanf(fp, "%d", &v) == 1) { if (n == cap) { cap *= 2; t = (int*)realloc(t, sizeof(int) * (size_t)cap); if (!t) break; } t[n++] = v; }
              fclose(fp); if (!t) n = 0; }
    tt[w] = t; nn[w] = n;
  }
  for (int k = 0; k < n; k++) if (t[k] > frame) return t[k];
  return -1;
}
int fieldLitTapeNext(int frame) { return fieldTapeNext("CT_LITTAPE", frame); }
int fieldClkTapeNext(int frame) { return fieldTapeNext("CT_CLKTAPE", frame); }
// C7/0A39-0A51, what a song command leaves in the mailbox's third and fourth bytes (sound_port.h CtSoundPort.songBytes): only
// a command the dispatch takes to C7/01A1 ($10, $11, $14, $15 with the driver latch up) with a song id under the count.
int fieldSoundSongBytes(void* ctx, const uint8_t* mem7E, uint8_t out[2]) {
  CtAudio* a = (CtAudio*)ctx; int edl = 0, scalar = 0;
  if (!a || !mem7E || !(mem7E[FR_SOUND_DRIVER_READY] & 0x80)) return 0;
  uint8_t c = mem7E[BR_SOUND_CMD];
  if (c != 0x10 && c != 0x11 && c != 0x14 && c != 0x15) return 0;
  if (mem7E[BR_SOUND_CMD + 1] >= CtAudioSongCount(a) || !CtAudioSongRecord(a, mem7E[BR_SOUND_CMD + 1], &edl, &scalar)) return 0;
  out[0] = (uint8_t)scalar; out[1] = (uint8_t)edl;
  return 1;
}
int g_loadPostLine = -1;        // a load's queued JSL placed inside its frame: the line it begins on (else the caller's)
int fieldSoundPostVm(void* ctx, uint8_t* mem7E, int startLine) {
  if (g_loadPostLine >= 0) startLine = g_loadPostLine;
  CtAudio* a = (CtAudio*)ctx; int fr = 0, el = startLine;
  uint8_t c0 = mem7E ? mem7E[BR_SOUND_CMD] : 0, c1 = mem7E ? mem7E[BR_SOUND_CMD + 1] : 0;
  // The HDMA the JSL meets is the room's own: the field's mean is the six-channel program's, and a room with other
  // channels live (`$0128`, their tables) spends what its program costs over that one (audio.c CtAudioFieldHdmaOver) --
  // the Gate's warp, leg 84's `10 37`: 21,300 master a frame on the cartridge for the mean's 14,310.
  if (g_ruleAudio) { CtAudioSetRuleIrq(a, g_fieldIrqLine); CtAudioSetRuleHdmaOver(a, CtAudioFieldHdmaOver(a, mem7E)); }
  CtAudioSetPostLine(a, startLine); CtAudioService(a, mem7E); CtAudioLastPostRaster(a, &fr, &el, NULL);
  if (g_ruleAudio) { CtAudioSetRuleIrq(a, -1); CtAudioSetRuleHdmaOver(a, 0); }
  if (getenv("CT_SNDTRACE") && c0)
    fprintf(stderr, "[snd] vm f%d cmd=%02X p1=%02X from line %d: %d NMI(s) crossed, returns on line %d\n", g_sndTraceFrame, c0, c1, startLine, fr, el);
  return (hostSoundInstant() ? 0 : fr) * 1024 + el;  // (instant uploads: the upload parks nothing)
}
// The `JSL $C7:0004` a stager performs for itself (the field VM's sound ops, the scene-load staging and the overworld
// entry do it inline in the ROM). No audio -> inert; the mailbox stays staged, as when the driver latch is down.
void fieldSoundFlush(uint8_t* mem7E) { if (g_fieldAudio && mem7E) CtAudioService(g_fieldAudio, mem7E); }
// The race's sound (seq_race.h CtRaceIo, ctx = the host's WRAM): a script's `F6` and the bump's `19 98 80` post the
// mailbox $1E00-$1E03 the stage wrote, like every other `JSL $C7:0004`; the engine's pitch writes the SPC's input ports
// ($2141 = pitch, $2140 = $89: `$7E:4BD2` / `4BD7`).
// While the race opens (g_raceOpening) its posts are inside the setup's NMI-off stretch (song $2C's `JSR $375F` at
// $7E:3B51), so their SPC time (the C7 code's real cycles) is summed into that stretch.
int g_raceOpening = 0; long long g_raceOpenPostMaster = 0;
// A $C3 stage's opening is one NMI-off stretch from C3:0014, and its driver reset ($7E:3177, the first $7E:377E) comes
// TITLE_RESET_LEAD master cycles after it, itself TITLE_OPEN_AT past the vblank -- the same code for every entry. The
// port posts when it opens the stage, so the SPC first runs what is left of that lead (CtAudioAdvance): the song the
// field left plays on through the decompression. disasm/notes/field_load_cost.md.
#define STAGE_OPEN_RESET_LEAD (TITLE_OPEN_AT + TITLE_RESET_LEAD - LD_FRAME_MASTER)
void stageOpenSpcLead(CtAudio* audio, int seqId) {
  if (!audio || !g_ruleAudio || hostSyncFree() || hostSoundInstant()) return;
  // ($0384 bit 5 / bit 7: no driver reset in the init, 30BD / 30E9 -- and no post before the last NMI but entry 13's own:
  //  its setup opens on `F6 01`, $7E:8EA8-8EB2, where the others' reset stands)
  if ((seqId & 0xA0) && !CtEntry13StageHas((uint8_t)seqId)) return;
  CtAudioAdvance(audio, STAGE_OPEN_RESET_LEAD);
}
// ...but the posts of the setup's last NMI ($7E:3013 JSL C3/08D0, seq_race.h g_ctRaceOpenNmi) the cartridge sends at the
// stretch's end, after the black frames: kept here ($1E00-$1E03 as written) and posted as the hold runs out. (The
// attract's second race posts its curtain sound in that NMI; at the opening it would sound 45 frames early.)
uint8_t g_raceDeferred[8][4]; int g_raceDeferredN;
void raceSndPost(void* c) {
  if (g_ctRaceOpenNmi) { if (g_raceDeferredN < 8) memcpy(g_raceDeferred[g_raceDeferredN++], (uint8_t*)c + 0x1E00, 4);
                        ((uint8_t*)c)[0x1E00] = 0; return; }   // ($C7:0192's STZ $00, as the JSL's own exit: the host's catch-all must not send it)
  fieldSoundFlush((uint8_t*)c);
  if (g_raceOpening && g_fieldAudio) g_raceOpenPostMaster += CtAudioLastPostRaster(g_fieldAudio, NULL, NULL, NULL);
}
void raceSndSfx(void* c, uint8_t a, uint8_t b, uint8_t d) {
  (void)a; (void)b; (void)d;
  if (g_ctRaceOpenNmi) { if (g_raceDeferredN < 8) memcpy(g_raceDeferred[g_raceDeferredN++], (uint8_t*)c + 0x1E00, 4);
                        ((uint8_t*)c)[0x1E00] = 0; return; }   // ($C7:0192's STZ $00, as the JSL's own exit: the host's catch-all must not send it)
  fieldSoundFlush((uint8_t*)c);
}
void raceSndDeferredFlush(uint8_t* w) {          // (the hold's end: the setup's last NMI's posts, in order)
  if (!g_raceDeferredN || !w) return;
  uint8_t keep[4]; memcpy(keep, w + 0x1E00, 4);
  for (int i = 0; i < g_raceDeferredN; i++) { memcpy(w + 0x1E00, g_raceDeferred[i], 4); fieldSoundFlush(w); }
  memcpy(w + 0x1E00, keep, 4); g_raceDeferredN = 0;
}
void raceSndApu(void* c, uint8_t pitch) {
  (void)c;
  if (g_fieldAudio) { CtAudioPortWrite(g_fieldAudio, 1, pitch); CtAudioPortWrite(g_fieldAudio, 0, 0x89); }
}
// The frames the stage's last song post (C3/09A4's JSL C7/0004) kept the CPU in the driver's handshake: the NMIs it crossed
// on the host's own sound processor. `$0388` stays set through them (the race's win reads it: $7E:4677 / $7E:4755).
int raceSndPostFrames(void* c) {
  (void)c; int fr = 0;
  if (g_fieldAudio) CtAudioLastPostRaster(g_fieldAudio, &fr, NULL, NULL);
  return fr;
}
// A script's `F5` (C3/0C2A) reads the SPC's output port 2 -- the song's marker -- off the host's own sound processor.
uint8_t raceSndPort(void* c, int n) {
  (void)c; uint8_t in[4], out[4];
  if (!g_fieldAudio) return 0;
  CtAudioRunToCpu(g_fieldAudio);     // (read after the NMI's pad latch, line 228: sequence_table.md sec. 13)
  CtAudioPorts(g_fieldAudio, in, out); return out[n & 3];
}
// A native stage's opening, priced whole (disasm/notes/sequence_table.md sec. 15). The stretch is the rule's NMI-off one:
// C0/3FD3's JSR C0/0B4E turns the NMI off at C0/0B5D and the stretch starts there at phase 0, less the three vblank lines'
// refresh the hold does not return (122). C3:0000 runs 204 cycles after C0/0B5D; the overlay's work to $7E:3010 is
// C3:0000 -> C3/0557 (716), the decompression (`oc`, net of DRAM refresh, hence x 1364 / 1324), $7E:3000 -> the setup (the
// common init $3063, its DMAs and the $3043 dispatch: 54380), the setup (`os`) and $388B (4704). The stretch crosses
// floor(C / 357368) frame boundaries; `JSR $31B0` then waits for the next vblank, so the stage's first NMI is the frame
// after. The race prices its own song post on the host's SPC (sequence_table.md sec. 12).
int seqOpeningHold(long oc, long os) {
  long long c = (long long)oc * 1364 / 1324 + 716 + 54380 + os + 4704;
  return costBiased("stage", -1, (int)((c + 204 + 122) / 357368) + 1, 1);
}
