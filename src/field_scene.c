// field_scene.c - field.c's scene state helpers: a $C3 stage's picture and its wide/tall begin and end, the field's VRAM
// image and its known words (the ring), the gate warp's buffers, the palette rows and text colours, the animated tiles'
// load, the door list, the pass's object slots, the menu panels' poses, the map header's stage, the entry's tilemap
// fill and a fight's sound posts. Moved out of field.c unchanged (docs/ROADMAP.md D8).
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
#include "field_audioloop.h"
#include "field_bcompose.h"
#include "field_tall.h"
#include "field_frameloop.h"   // (the field_*.c files: field.c split up, docs/ROADMAP.md D8)
#include "crash_report.h"
#include "field_flow.h"
#include "field_sound.h"
#include "field_scene.h"
#include "field_ram.h"
#include "battle_ram.h"
#include "menu_ram.h"
#include "bank7f_ram.h"

// A $C3 stage's picture: the stage's PPU state (the compositor's arrays and registers, the HDMA channels, the ports),
// filled by the stage's own code (seq_racepic.c, seq_entry3pic.c) and drawn after each NMI. Opened with the stage: the
// registers reset, VRAM the field's (g_fieldVram; entry 3 draws with the tiles and maps loc 06B left). Only stages whose
// picture is ported get it.
CtSeqStagePic g_stagePic;
// Entry 5's opening keeps the screen on (C0/260E's waits run the field's own NMI; C3:003B turns the NMI back on before the
// overlay's decompression, C3:0548 storing INIDISP 0F): the room as the field left it stays on the screen until the stage's
// first NMI. MEASURED on the rule's cartridge, playthrough leg 95: f83984-f83987, the room, unchanged.
uint8_t g_e5Hold[CAMW * CAMH * 3];
uint16_t g_fieldVram[0x8000];
// The three field tilemaps of that image ($6000-$77FF, 64x32 each) word by word: 1 = the word is one the field's own
// writers put there and this image saw (the entry's fill, the edge streamer: fieldVramSink) -- the cartridge's VRAM
// holds the same; 0 = not known (a seeded start, whatever a fight, a menu, the overworld or a stage left there).
// Only known words are drawn in place of the map's (fieldRingOverrides).
// The image outlives a room's load: a location's fill (C0/0A96-0AF3) writes each camera-built layer's first 32x32 half
// (C0/7F62) and C0/87F1's one column; the other half keeps what VRAM held. Only a program the image does not follow (a
// fight's boot, the overworld, a stage) makes the next fill forget it. disasm/notes/field_bg_tilemap.md.
int g_ringForeign;
// The bytes of the WRAM map's page ($7E:3000-$7FFF) the port vouches for (move.c g_ctMapVouch, which bgRec reads for a
// cell outside its layer's own map): none once another program has had the RAM.
extern uint8_t g_ctMapVouch[FV_MAP_CELLS_BYTES];
extern uint8_t* g_ctLzMapVouch;                          // (lz.c ct_lz_map_to_wram marks the cells it writes)
// ...and move.c's provenance of $7E:C800-$DFFF (the column tails, CtVmBgWramMark): the same writers the port does not
// follow -- a fight (the boot), a menu (the open), the overworld, a stage -- leave it not known; the load's packets and
// map image, and a seed, make it known again.
void CtVmBgWramMark(int lo, int hi, int known);
void CtVmBgKnownFightEnter(const uint8_t* r); void CtVmBgKnownFightLeave(const uint8_t* r);
extern void (*g_ctLzMapImageHook)(int lo, int hi);
void fieldLzImageKnown(int lo, int hi) { CtVmBgWramMark(lo, hi, 1); }
void fieldMapVouchForget(void) { memset(g_ctMapVouch, 0, sizeof g_ctMapVouch); CtVmBgWramMark(0xC800, 0xE000, 0); }
void fieldRingForget(void) { memset(g_ringKnown, 0, sizeof g_ringKnown); }
// The field menu's VRAM in the image ($6000-$77FF; C2/8000 -> C2/8096): C2/940D's clear (a fixed-source DMA from VMADD
// 0000: every word 0000), C2/968D's font ($7100-$77FF from tile 0x20), and the screens' queued records (C2/8385 /
// C2/838E, drained by C2/8663 from the menu's NMI), whose buffers the port does not keep: those words are not known
// after a menu. The census of records and callers: disasm/notes/field_bg_tilemap.md.
void fieldRingSpan(int lo, int hi, int known) {          // words [lo, hi]: 0000 known, or not known
  for (int a = lo; a <= hi; a++) { g_fieldVram[a] = 0; g_ringKnown[a - 0x6000] = (uint8_t)known; }
}
void fieldRingMenuOpen(int exch, int loader, int mb) {
  mbOpen(mb);
  // C2/94F4 clears the whole VRAM (DMA 0, a fixed zero from C2:9510) and C2/869C ships the menu's own characters over
  // $0000-$197F and $1E00-$1FBF ($7E:2E00.., FF:E55C): BG1/BG2's characters 0-255 are the menu's, which this image does
  // not follow. MEASURED on the rule's cartridge (a DMA probe over playthrough leg 93: four opens, each the same four DMAs).
  fieldCharsKnown(0);
  fieldRingSpan(0x6000, 0x77FF, 1);                             // C2/940D
  if (menuFontC2) {                                             // C2/968D's C2:FC77
    for (int k = 0; k < 0x700; k++) {
      g_fieldVram[0x7100 + k] = (uint16_t)(menuFontC2[0x200 + 2 * k] | (menuFontC2[0x201 + 2 * k] << 8));
      g_ringKnown[0x1100 + k] = 1;
    }
  } else fieldRingSpan(0x7100, 0x77FF, 0);
  fieldRingSpan(0x7000, 0x70FF, 0);                             // FC77's $4E00-$4FFF, then C2/D156's D198
  fieldRingSpan(0x6000, 0x63FF, 0);                             // FBF8 / FBFF / FC0D (the first half)
  fieldRingSpan(0x6800, 0x6B3F, 0);                             // FC1B / FC29 / C2/FB92
  if (!mb) fieldRingSpan(0x6400, 0x67FF, 0);                    // FBF8 / FC06 (the second half)
  if (!mb) fieldRingSpan(0x6F40, 0x6FFF, 0);                    // FC37 / FC3E / FC45
  // (In the model's mode the rest of the second halves keeps C2/940D's 0000 until a record lands there.)
  // ...but the last column of rows 26-28 ($6F5F / $6F7F / $6F9F) is known: FC45 / FC3E carry it from $7E:5CBE / 5CFE /
  // 5D3E, which C2/968D's tail zero-fills on every entry (C2/9819 -> C2/9512). field_bg_tilemap.md, "Source notes".
  for (int r = 26; r <= 28; r++) fieldRingSpan(0x6C1F + 32 * r, 0x6C1F + 32 * r, 1);
  if (exch || loader) fieldRingSpan(0x6800, 0x6FFF, 0);         // FC14
  if (loader) fieldRingSpan(0x7108, 0x7407, 0);                 // E88A
}
// C2/CE8A `LDX #CE96 / JSR C2/8385` right after C2/CE86's FF/F677: VRAM $7000-$72FF <- $7E:B000, $600 bytes.
void fieldRingMenuExchChars(const uint8_t* s7, int ok) {
  for (int k = 0; k < 0x300; k++) {
    g_fieldVram[0x7000 + k] = ok ? (uint16_t)(s7[MR_FORM_WAVE_CHR + 2 * k] | (s7[MR_FORM_WAVE_CHR + 1 + 2 * k] << 8)) : 0;
    g_ringKnown[0x1000 + k] = (uint8_t)(ok != 0);
  }
}
// A door / chest handler writes its block to VRAM itself (C0/0D78..1454, C0/1705), words the port's image does not
// take: BG1's cells of those metatiles are no longer known (the picture there is the map's). A chip stands at the
// tilemap's origin ($1D99 / $1D9A) plus its distance from the window's first ($1D0A / $1D0E), C0/7F9A.
// (fieldVramSink: field_caption.h)
// The chest handler's half, C0/16E5-1701: the lid's family into $0161 (0 = $FE, 1 = $E0) and the WRAM map's cell
// $7E:3000,X bumped (the edge streamer builds from it). Returns the family, -1 for a cell that is no lid (16FE BRA
// ->1770: no request). The four tilemap words (C0/1705-1767) and the IRQ arm C0/EFD6: field_treasure_chests.md.
int fieldChestBump(uint8_t* w7, int ci) {
  int v = w7[FR_MAP_BG1_CELLS + (ci & 0xFFFF)];
  w7[FR_IRQ_CHEST_FAMILY] = (uint8_t)(v != 0xFE);                               // 16E5 STZ $61 / 16F8 INC $61
  if (v != 0xFE && v != 0xE0) return -1;
  w7[FR_MAP_BG1_CELLS + (ci & 0xFFFF)] = (uint8_t)(v + 1);
  return v == 0xE0;
}
// The IRQ's half, C0/EFD6-F05D: the four words.
void fieldChestVram(uint8_t* w7, int ci, int fam) {
  int Y = ((ci & 0xFF) * 2 - w7[FR_CAM_LEFT] + w7[FR_TILEMAP_ORIGIN]) & 0x3F, X = (((ci >> 8) & 0xFF) * 2 - w7[FR_CAM_TOP] + w7[FR_TILEMAP_ORIGIN + 1]) & 0x1F;
  int base = w7[FR_TILEMAP_VRAM_ADDR] | (w7[FR_TILEMAP_VRAM_ADDR + 1] << 8), rec = fam ? 0xBF08 : 0xBFF8;
  g_ctVramMapDma = 1;
  for (int k = 0; k < 4; k++) {
    int y = (Y + (k & 1)) & 0x3F, x = (X + (k >> 1)) & 0x1F;
    fieldVramSink(base + x * 32 + (y < 0x20 ? y : y - 0x20 + 0x400), w7 + rec + k * 2, 2);
  }
  g_ctVramMapDma = 0;
}
void fieldRingForgetRect(const uint8_t* pg, int x0, int y0, int x1, int y1) {
  int base = pg[FR_TILEMAP_VRAM_ADDR] | (pg[FR_TILEMAP_VRAM_ADDR + 1] << 8);
  for (int y = y0; y <= y1; y++)
    for (int x = x0; x <= x1; x++)
      for (int k = 0; k < 4; k++) {
        int col = (pg[FR_TILEMAP_ORIGIN] + x * 2 + (k & 1) - pg[FR_CAM_LEFT]) & 63, row = (pg[FR_TILEMAP_ORIGIN + 1] + y * 2 + k / 2 - pg[FR_CAM_TOP]) & 31;
        int a = base + ((col & 32) ? 0x400 : 0) + row * 32 + (col & 31);
        if (a >= 0x6000 && a < 0x7800) g_ringKnown[a - 0x6000] = 0;
      }
}
void fieldRingDump(const char* pre, int frameNo) {
  char path[512]; snprintf(path, sizeof path, "%s_f%d.ring", pre, frameNo);
  FILE* rf = fopen(path, "wb");
  if (!rf) return;
  for (int i = 0; i < 0x1800; i++) { uint8_t b[2] = { (uint8_t)g_fieldVram[0x6000 + i], (uint8_t)(g_fieldVram[0x6000 + i] >> 8) }; fwrite(b, 1, 2, rf); }
  fwrite(g_ringKnown, 1, sizeof g_ringKnown, rf);
  fclose(rf);
}
void fieldVramShotDump(const char* pre, int frameNo) {   // CT_SHOTS_VRAM: the image (64 KB, words LE) and the WRAM
  char path[512]; snprintf(path, sizeof path, "%s_f%d.vram", pre, frameNo);
  FILE* vf = fopen(path, "wb");
  if (vf) { for (int i = 0; i < 0x8000; i++) { uint8_t b[2] = { (uint8_t)g_fieldVram[i], (uint8_t)(g_fieldVram[i] >> 8) }; fwrite(b, 1, 2, vf); } fclose(vf); }
  const uint8_t* wr = CtWramSys(fieldWram());
  snprintf(path, sizeof path, "%s_f%d.wram", pre, frameNo);
  FILE* wf = wr ? fopen(path, "wb") : NULL;
  if (wf) { fwrite(wr, 1, 0x20000, wf); fclose(wf); }
  snprintf(path, sizeof path, "%s_f%d.cgram", pre, frameNo);     // ...and the CGRAM image the field draws with
  FILE* cf = fopen(path, "wb");
  if (cf) { fwrite(g_fieldCgram, 1, sizeof g_fieldCgram, cf); fclose(cf); }
}
// The gate warp's own machine (seq_gwarp.c): its program's state, the WRAM it runs over (the field's, copied at the jump
// and handed back at its `JML $C0:0000`) and its last picture (the frame of the JML draws none).
CtGwarp g_gwarp;
uint8_t g_gwWram[0x20000];
uint8_t g_gwPic[CAMW * CAMH * 3];
void stagePicOpen(void) {
  fieldRingForget(); g_ringForeign = 1; fieldMapVouchForget();                  // (a stage writes VRAM of its own)
  fieldCharsKnown(0);                                             // (...until it hands its image back)
  memset(&g_stagePic, 0, sizeof g_stagePic); CtSeqPicReset(&g_stagePic.p);
  g_hostSeqMem = &g_stagePic.p;
  memcpy(g_stagePic.p.vram, g_fieldVram, sizeof g_stagePic.p.vram);
  if (getenv("CT_STAGEPIC_TRACE")) { long n = 0; for (int i = 0; i < 0x8000; i++) n += g_fieldVram[i] != 0;
    { const char* dp = getenv("CT_STAGEPIC_VRAMDUMP"); FILE* df = dp ? fopen(dp, "wb") : NULL; if (df) { fwrite(g_fieldVram, 2, 0x8000, df); fclose(df); } }
    fprintf(stderr, "stagepic: open, the field VRAM has %ld nonzero words (1000: %04X 6140: %04X 6800: %04X)\n", n, g_fieldVram[0x1000], g_fieldVram[0x6140], g_fieldVram[0x6800]); }
}
// The field's PPU as a stage entered with A's bit 7 finds it (entry 5, C0/260E's A = 85: C3:003B skips the common init's PPU
// reset, so the room's picture stands and the stage's setup changes only what it needs): FD/C0D7, the field's own init
// (`D = $2100`: BGMODE 09, BG12NBA 11, BG34NBA 05, OBSEL 00, SETINI 00), the map bases channel 0's records leave ($7F:14F0-14F3,
// FD/C129-C151: BG1SC .. BG4SC), and the fixed colour of the field's NMI (C0/EC3D-EC45: COLDATA E0, then $0121).
void stagePicFieldRegs(const uint8_t* w) {
  CtSeqPic* p = &g_stagePic.p;
  CtSeqPicWrite(p, 0x05, 0x09, 0); CtSeqPicWrite(p, 0x0B, 0x11, 0); CtSeqPicWrite(p, 0x0C, 0x05, 0);   // FD/C0E0-C0EA
  CtSeqPicWrite(p, 0x01, 0x00, 0); CtSeqPicWrite(p, 0x33, 0x00, 0);                                   // FD/C0F8-C0FC
  for (int k = 0; k < 4; k++) CtSeqPicWrite(p, (uint8_t)(0x07 + k), w[B7_IMAGE(B7_FIELD_HDMA_BGSC) + k], 0);               // channel 0's records
  CtSeqPicWrite(p, 0x32, 0xE0, 0); CtSeqPicWrite(p, 0x32, w[FR_COLDATA_SHADOW], 0);                            // C0/EC3D-EC45
}
// `$213F`'s bit 7, the PPU's field, as a stage's NMI reads it (`LDA $213E` 16-bit, the ending's $9E7B / $9A0C): it flips every
// frame. Its phase is a cold boot's -- the first frame odd (ppu.c ppu_handleFrameStart), the port's frame f the cartridge's f + 2;
// a run started from a WRAM image keeps that phase from its own first frame.
int fieldPpuField(void* c) { (void)c; return !(g_sndTraceFrame & 1); }
// The widescreen mod for a native stage's picture: seq_pic.c draws the sides into g_seqWide (seq_pic.h g_seqPicWideSide),
// black while the stage's opening holds, and the host shows them round the 256 (g_seqWideW). `art`: the stage's art past
// its edge (scene_art.h), from the Steam release (the Steam margins mod) or the scene adjustments mod (settings.h
// sceneAdjust), drawn in place of the layers `skip` leaves out.
// CT_TALL_NOSTAGE (measurement): a stage's taller picture with black bands, as before R6.
int tallNoStage(void) { static int v = -1; if (v < 0) v = getenv("CT_TALL_NOSTAGE") ? 1 : 0; return v; }
void stageWideBegin(int skip, int skipModes, CtSeqPicArtFn art) {
  int sw = hostWideW(); g_seqWideW = 0; g_seqPicWideSkip = skip; g_seqPicWideSkipModes = skipModes; g_seqPicArt = NULL;
  g_seqTallW = 0; g_seqPicTallOut = NULL; g_seqPicTallTop = g_seqPicTallBottom = 0;
  { const int H = hostPicH(), w = sw > CAMW && sw <= FIELD_WMAX ? sw : CAMW;   // (the taller picture: its lines past the
    if (H > CAMH && H - CAMH <= CAMH && !tallNoStage()) {                     //  screen's top and bottom, a mod -- R6)
      g_seqTallTop = (H - CAMH) / 2; g_seqTallBottom = H - CAMH - g_seqTallTop; g_seqTallW = w;
      g_seqPicTallTop = g_seqTallTop; g_seqPicTallBottom = g_seqTallBottom; g_seqPicTallOut = g_seqTall;
      memset(g_seqTall, 0, (size_t)w * (H - CAMH) * 3);                       // (black while the stage's opening holds)
    } }
  if (sw > CAMW && sw <= FIELD_WMAX) {
    g_seqPicWideSide = (sw - CAMW) / 2; g_seqPicWideOut = g_seqWide; memset(g_seqWide, 0, (size_t)sw * CAMH * 3);
    g_seqWideW = sw;
    const int steam = CtSettingsGet()->wideSteamMargins, own = CtSettingsGet()->sceneAdjust;
    if (art == CtSceneArtEntry3 && g_hostInteractive) {               // (entry 3: the Steam release's art, the adjustments')
      if (steam || own) { CtSceneArtEntry3Set(steam, own); g_seqPicArt = art; g_seqPicWideSkip = 0; }
    } else if (art == CtSceneArtEntry6 && g_hostInteractive) {        // (entry 6: no copy of its BG1; the Steam cockpit walls)
      CtSceneArtEntry6Set(steam); g_seqPicArt = art;
    }
  }
}
void stageWideEnd(void) { g_seqPicTallOut = NULL; g_seqPicTallTop = g_seqPicTallBottom = 0; g_seqPicWideSide = 0; g_seqPicWideSkip = 0; g_seqPicWideSkipModes = 0; g_seqPicWideOut = NULL; g_seqPicArt = NULL; }
CtRaceIo raceIoFor(uint8_t* w) {
  CtRaceIo io; memset(&io, 0, sizeof io);
  long rl = 0; const uint8_t* rb = CtBattleRom(&rl);
  io.ctx = w; io.post = raceSndPost; io.sfx = raceSndSfx; io.apu = raceSndApu; io.rom = rb; io.romLen = rl;
  io.field = fieldPpuField;
  if (g_fieldAudio) io.port = raceSndPort;                        // a script's `F5` waits on the song's marker
  if (g_fieldAudio) io.postFrames = raceSndPostFrames;            // a song's post holds `$0388` for its frames
  return io;
}
// The sound driver still busy on its port 1 ($2141 != 0) -- what screen $07's song task polls before each post (C2/CBC1,
// C2/CC28). Read only where the SPC keeps the console's clock (lockstep, paced, the rule's audio); elsewhere it never waits.
int menuExchBusy(void) {
  static int ls = -1; if (ls < 0) ls = getenv("CT_AUDIO_LOCKSTEP") ? 1 : 0;
  if (!g_fieldAudio || !(ls || g_sndPaced || g_ruleAudio) || hostSoundInstant()) return 0;
  uint8_t po[4] = { 0, 0, 0, 0 };
  CtAudioPorts(g_fieldAudio, NULL, po);
  return po[1] != 0;
}
// One `JSL $C7:0004` of the battle's two field-side sound routines, C0/1BAB (enter) and C0/1BE6 (exit); CT_SNDTRACE=1
// prints it like the VM's own posts.
// C0/A415-A456 (the map build): $0BD7 / $0BD8 from byte 4 of the map image at $7E:B500, `AND #13` when $01BB is set.
// The field's VRAM image: what C0/0960 / 6D2F / 6DCF upload and C0/09DD's assembly at $7E:B000, kept for the stages
// that inherit the PPU (entry 3). sequence_table.md 11.11 and "Source notes".
int g_fieldVramFillPending = 0;
// The CGRAM the field shows: what C0/712E last DMA'd from the live page $7E:2200 ($200 bytes, BG rows then OBJ rows).
// The field NMI runs it on every frame but one a style tilemap takes (ct_vm.c CtFieldNmiTilemapArm: `EAD1 LDA $46 /
// BNE` -> `BRL EC15`), so the picture reads this image, not the page: during C0/179A's hold FD/E39C keeps stepping the
// page (C0/00DE's FD:FFF7) while the screen keeps the colours of the frame before the first upload.
uint8_t g_fieldCgram[0x200];
// The palette pages: C0/7084 puts the location's BG palette (`$F6:24C0 + rec[3] * $D2`) at $7E:2022.., C0/70E9 the
// text palette `$FF:B210 + ($2991 & 7) * 16 + 2` at $2002, the fixed words $0C63 / $18C6 / $739C at $2012.., and
// copies the base page $2000 onto the live page $2200.
// C0/7084 and C0/70E9 are two steps with the location's scripts between them: C0/7084 is the load's C0/00F4 leg (0100
// JSR; the menu reload's 01C9), C0/70E9 is C0/286C's (2887 JSR), so what the scripts write into the base page reaches
// the screen through C0/70E9's copy (textbox.md, "Source notes").
// A byte of the location's ROM tables: the container's named table when one covers it (CT_ASSET_TABLE, romview.h),
// else the ROM's. (Each user has `rom` / `rl` from CtBattleRom.)
// (FR: field_scene.h)
void fieldPaletteRows(uint8_t* s, int loc) {
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!s || !rom || loc < 0 || loc > 511) return;
  const size_t REC = 0x360000u + (size_t)loc * 14;
  size_t src = 0x3624C0u + (size_t)FR(REC + 3) * 0xD2;                         // 7084-709E
  for (int r = 0; r < 7; r++, src += 0x1E) {                                   // (the scene palettes: CT_ASSET_TABLE)
    const uint8_t* p = CtRomPtr(rom, rl, (long)src, 0x1E);
    if (p) memcpy(s + BR_CGRAM_BASE + 0x22 + r * 0x20, p, 0x1E); }
}
void fieldPaletteText(uint8_t* s) {
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!s) return;
  { long t = 0x3FB210L + (long)(s[BR_CONFIG_CURSOR_MEMORY] & 7) * 16 + 2;                       // 70E9-7107
    const uint8_t* src = CtRomPtr(rom, rl, t, 0x1E);
    if (!src) return;
    memcpy(s + BR_CGRAM_BASE + 2, src, 0x1E); }
  fieldWindowFromRom(s);                                                       // (C0/6E5C / C0/29F7, same load)
  s[BR_CGRAM_BASE + 0x12] = 0x63; s[BR_CGRAM_BASE + 0x13] = 0x0C; s[BR_CGRAM_BASE + 0x14] = 0xC6; s[BR_CGRAM_BASE + 0x15] = 0x18; s[BR_CGRAM_BASE + 0x16] = 0x9C; s[BR_CGRAM_BASE + 0x17] = 0x73;   // 7108-7119
  memcpy(s + BR_CGRAM_LIVE, s + BR_CGRAM_BASE, 0x200);                         // 711D-712A: `LDA #01FF / MVN $7E,$7E`, the whole page (the OBJ rows carry C2/834D's weapon colours)
}
// C0/0112 / C0/0116, the location load's last two legs (C0/0100-0119, after C0/56D4 and before C0/008E's object init):
// FD/DE98 lays the animated tiles' records and tables, FD/E292 the colour animation's records 0-5. A load runs them
// (fieldLoad); the menu's reload does not, so the animations run on from the same values after a menu.
// disasm/notes/field_bg_anim.md.
void fieldBgAnimLoad(uint8_t* s, int loc) {
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!s || !rom) return;
  CtTileAnimLoad(s, rom, rl, loc);
  CtObjSlotLoad(s, rom, rl, loc);
  if (getenv("CT_TILEANIMTRACE")) {
    printf("tileanim load f%d loc %03X 051D=%02X 0153=%02X 05B0=", g_sndTraceFrame, loc, s[FR_TILEANIM_TICK], s[FR_HDMA_BUILD_FLAGS]);
    for (int k = 0; k < 15; k++) printf("%02X", s[FR_TILEANIM_REC + k]);
    printf(" 7F0400=");
    for (int k = 0; k < 16; k++) printf("%02X", s[B7_IMAGE(B7_TILEANIM_STEPS) + k]);
    printf("\n");
  }
}
// C0/28E1 at one of its sites: C0/286C's first JSR (a load's C0/2848; the menus' reload through C0/2824) and C0/18C4
// after a battle, each after a fresh map in WRAM. CT_DOORLIST=1 prints a line per call (field_door_list.md).
void fieldDoorListPrint(void) {
  const uint8_t* w = CtWramSys(fieldWram()) + B7_IMAGE(B7_OPENED_DOORS);   // $7F:1CC8 in the flat image
  printf(" list");
  if (w[1] & 0x80) printf(" -");
  for (int k = 0; k < 16 && !(w[k * 2 + 1] & 0x80); k++) printf(" %02X%02X", w[k * 2 + 1], w[k * 2]);
}
void fieldDoorListApply(const char* site, int frameNo) {
  int n = CtWramDoorListApply(fieldWram());
  if (getenv("CT_DOORLIST")) {
    printf("doorlist: f%d C0/28E1 %s", frameNo, site);
    fieldDoorListPrint();
    printf(" reopened %d\n", n);
  }
}
// C0/2872 `JSR C0/6F79`: C0/286C frees the 30 OBJ slots $0B88-$0BA5 again (0x80 through the $2180 port) after every
// script's fn0 has run. The location load did it once already (C0/56B3, before them); the PC loaders' `STX $0B89` /
// `$0B8A` / `$0B8B` (C0/42C4, 4339, 43EC) and the monster loaders' claims (C0/47AC) land in between.
void fieldPassObjSlots(void) {
  uint8_t* s = CtWramSys(fieldWram());
  if (s) memset(s + FV_OBJ_SLOT_OWNER, 0x80, 0x1E);         // 6F8D LDX #1E / 6F8F LDA #80 / STA $2180 / DEX / BNE
}
// C2/AFED's panel loop, `B02B LDA $0D5D / BEQ / LDA #12 / B032 STA $1811,Y` (Y = C2/F626's block of the member,
// C2/8820's `LDA $0D5F,X`): the weak pose 12 when C2/A1EF set $0D5D (`LDA $0D38,X / CMP $9A93 / BCC`), else 00. Run
// by the Item overlay's build and C2/B34F's rebuild. menu2_item_rest.md.
void menuItemPanelPoses(const uint8_t* s7) {
  for (int k = 0; k < 3; k++) {
    const uint8_t v = s7[MR_ROSTER_CHAR + k];
    if (v & 0x80) break;
    const int pid = v & 7;
    const int hp = s7[BR_CHAR_SHEET + 3 + pid * 0x50] | (s7[BR_CHAR_SHEET + 4 + pid * 0x50] << 8);
    const int sc = s7[MR_HP_BAR_SCALE + pid * 2] | (s7[MR_HP_BAR_SCALE + 1 + pid * 2] << 8);
    CtMenuSprRequest(pid, sc >= hp ? 0x12 : 0);
  }
}
// C2/BEDC's panel loop (the Tech screen's target overlay), `BF11 LDA $0D38,X / CMP $9A93 / SEP #20 / LDA #00 / STA
// $1818,Y / BCC / LDA #12 / BF22 STA $1811,Y`: as C2/AFED's, except that X is still BEFE's `LDA $71 / ASL A / TAX` --
// the PANEL's index, not the member's. menu2_item_rest.md, "Source notes".
void menuTechPanelPoses(const uint8_t* s7) {
  for (int k = 0; k < 3; k++) {
    const uint8_t v = s7[MR_ROSTER_CHAR + k];
    if (v & 0x80) break;
    const int pid = v & 7;
    const int hp = s7[BR_CHAR_SHEET + 3 + pid * 0x50] | (s7[BR_CHAR_SHEET + 4 + pid * 0x50] << 8);
    const int sc = s7[MR_HP_BAR_SCALE + k * 2] | (s7[MR_HP_BAR_SCALE + 1 + k * 2] << 8);
    CtMenuSprRequest(pid, sc >= hp ? 0x12 : 0);
  }
}
// (fieldExitPlaneWram, C0/A66B: field_load.c)
// C0/0960's six character packets in WRAM: C0/099E-09D5 call C0/6D2F for the tileset's list bytes 0-5 (`$F6:1C00` +
// 8 x the record's byte +1; FF = empty), each decompressed (`JSL C3/0002`, packet `$F6:2220` + 3 x the byte) to
// $7E:3000 over the one before. C0/A33B then writes the map's own cells only, so the cells past each layer's width
// keep the packets' bytes (move.c bgRec). field_bg_tilemap.md, "Source notes".
void fieldTilePacketsWram(const uint8_t* rimg, long rl, int loc, uint8_t* s) {
  int ts = CtRomByte(rimg, rl, 0x360000L + (long)loc * 14 + 1);
  if (ts == 0xFF) return;                                                      // C0/0966 `CMP #FF / BNE / RTS`
  for (int i = 0; i < 6; i++) {
    int idx = CtRomByte(rimg, rl, 0x361C00L + (long)ts * 8 + i);
    if (idx == 0xFF) continue;
    long pe = 0x362220L + (long)idx * 3;
    unsigned a = (unsigned)CtRomByte(rimg, rl, pe) | ((unsigned)CtRomByte(rimg, rl, pe + 1) << 8) | ((unsigned)CtRomByte(rimg, rl, pe + 2) << 16);
    size_t n = ct_lz_decompress_bounded(rimg, (size_t)rl, s + FR_TILE_PACKET, 0x10000 - FR_TILE_PACKET, ct_lz_hirom_offset(a));
    for (size_t k = 0; k < n && k < sizeof g_ctMapVouch; k++) g_ctMapVouch[k] = 1;
    CtVmBgWramMark(FR_TILE_PACKET, FR_TILE_PACKET + (int)n, 1);              // (and its bytes past $7E:C800, if any)
  }
}
// C0/A33B, the location's map into WRAM: `JSL C3/0002` lays the image at $7E:B500, C0/A36A-A4FD decodes its six header bytes
// from there, C0/7399 the masks and bounds, C0/A521 the cells and C0/A66B the exit plane. The location load (C0/0106), the
// menus' reload (C0/01CF) and a fight's return (C0/0316) each run all of it, so each writes over what the location's scripts
// put in the same cells: op F1's colour math ($0BE0), op 29's detached BG3 ($1D35 / $1D36). battle_forest_return.md.
// Its two halves, for the return that runs all at once (fieldBattleResume): `part` 1 the header's decode, with the masks and
// the bounds; 2 the image, the cells and the exit plane; 3 the routine.
void fieldMapBuildA33B(uint8_t* s, int loc) { fieldMapBuildPart(s, loc, 3); }
static void fieldMapHeaderA36A(uint8_t* s, int loc, const uint8_t* rimg, long rl, const uint8_t* h);
void fieldMapBuildPart(uint8_t* s, int loc, int part) {
  long rl = 0; const uint8_t* rimg = CtBattleRom(&rl);
  if (!s || !rimg) return;
  if (part & 2) {
    g_ctLzMapVouch = g_ctMapVouch; g_ctLzMapImageHook = fieldLzImageKnown;
    int ok = ct_lz_map_to_wram(rimg, (size_t)rl, loc, s);                       // the image, and C0/A521's cells
    g_ctLzMapVouch = NULL; g_ctLzMapImageHook = NULL;
    if (!ok) return;
    if (part & 1) fieldMapHeaderA36A(s, loc, rimg, rl, s + FR_MAP_IMAGE);
    fieldExitPlaneWram(s, loc);                                                // A503 JSR C0/A66B
  } else {
    uint8_t h[6];
    for (int i = 0; i < 6; i++) { int b = ct_lz_map_header_byte(rimg, (size_t)rl, loc, i); if (b < 0) return; h[i] = (uint8_t)b; }
    fieldMapHeaderA36A(s, loc, rimg, rl, h);
  }
}
static void fieldMapHeaderA36A(uint8_t* s, int loc, const uint8_t* rimg, long rl, const uint8_t* h) {
  s[FR_MAP_BG1_WIDTH + 1] = s[FR_MAP_BG1_HEIGHT + 1] = s[FR_MAP_BG2_WIDTH + 1] =
    s[FR_MAP_BG2_HEIGHT + 1] = s[FR_MAP_BG3_WIDTH + 1] = s[FR_MAP_BG3_HEIGHT + 1] = 0;   // A373-A382
  s[FR_MAP_BG3_WIDTH] = (uint8_t)(((h[1] & 0x03) + 1) << 4);                   // A3C1-A3CA
  s[FR_MAP_BG3_HEIGHT] = (uint8_t)(((h[1] & 0x0C) + 4) << 2);                  // A3CD-A3D6
  s[FR_MAP_BG1_WIDTH] = (uint8_t)(((h[0] & 0x03) + 1) << 4);                   // A3D9-A3E6
  s[FR_MAP_BG1_HEIGHT] = (uint8_t)(((h[0] & 0x0C) + 4) << 2);                  // A3E9-A3F2
  s[FR_MAP_BG2_WIDTH] = (uint8_t)((h[0] & 0x30) + 0x10);                       // A3F5-A3FC
  s[FR_MAP_BG2_HEIGHT] = (uint8_t)(((h[0] & 0xC0) >> 2) + 0x10);               // A3FF-A408
  s[FR_MAP_CGADSUB] = s[FR_CGADSUB_SHADOW] = h[5];                             // A40B-A412: the colour math (CGADSUB)
  uint8_t d7 = (uint8_t)((h[4] & 0x07) | ((h[4] & 0x08) << 1));                // A41B-A426
  uint8_t d8 = (uint8_t)(((h[4] & 0x70) >> 4) | ((h[4] & 0x80) >> 3));         // A436-A449
  if (s[FR_NO_BG3_TILESET]) { d7 &= 0x13; d8 &= 0x13; }                        // A429-A433 / A44C-A456
  s[FR_TM_SHADOW] = d7; s[FR_TS_SHADOW] = d8;
  CtWramLayerScrollDecode(s, h[1], h[2], h[3]);                                // A385-A3BF, A459-A4FB: $0BC9 / $0BCA, $1D35-$1D3A
  // C0/7399: each layer size's tile mask, $1D1E-$1D23, which C0/ACFD's cell (`AND $1D1E`), C0/9AA1 and C0/9D35 index the
  // property planes with...
  static const int size[6] = { FR_MAP_BG1_WIDTH, FR_MAP_BG1_HEIGHT, FR_MAP_BG2_WIDTH, FR_MAP_BG2_HEIGHT, FR_MAP_BG3_WIDTH, FR_MAP_BG3_HEIGHT };
  for (int k = 0; k < 6; k++) {
    int v = s[size[k]];
    s[FR_MAP_MASK_X + k] = (uint8_t)((v == 0x40 || v == 0x30) ? 0x3F : (v == 0x20) ? 0x1F : 0x0F);
  }
  // ...and its tail C0/7477-74A5: the scroll mask's bounds in 16-px tiles, the location record's bytes 10-13 as they are; bit
  // 7 of byte 10 selects the whole map (the camera law C0/7506 / 7553 and the edge tests C0/9175, C0/99DE read them).
  const long rec = 0x360000L + (long)loc * 14;
  uint8_t b10 = CtRomByte(rimg, rl, rec + 10);
  int whole = (b10 & 0x80) != 0;                                               // 747E BMI
  s[FR_SCROLL_BOUND_LEFT] = whole ? 0 : b10;
  s[FR_SCROLL_BOUND_TOP] = whole ? 0 : CtRomByte(rimg, rl, rec + 11);
  s[FR_SCROLL_BOUND_RIGHT] = whole ? (uint8_t)(s[FR_MAP_BG1_WIDTH] - 1) : CtRomByte(rimg, rl, rec + 12);
  s[FR_SCROLL_BOUND_BOTTOM] = whole ? (uint8_t)(s[FR_MAP_BG1_HEIGHT] - 1) : CtRomByte(rimg, rl, rec + 13);
}
void fieldMapHeaderStage(uint8_t* s, int loc) {
  long rl = 0; const uint8_t* rimg = CtBattleRom(&rl);
  fieldPaletteRows(s, loc);                                                    // C0/7084 (C0/70E9 is C0/286C's)
  if (rimg) {
    ct_lz_load_tiles(rimg, (size_t)rl, loc, (uint8_t*)g_fieldVram);          // C0/0960 / C0/6D2F / C0/6DCF -> C0/2DC8
    // C0/6DCF's FF arm: `LDX $FE / LDA $F60002,X / CMP #FF / BEQ 6E22` -> 6E22 `LDA #01 / STA $BB`: a location with no
    // BG3 tileset (record byte +2 = FF) sets $01BB, which C0/0BE8 cleared at the load's init (ct_vm.c memLoadInit0B86).
    // Readers: C0/A429 / A44C below (`AND #13` on $0BD7/$0BD8, copied to $2C66/$2C67 by C0/0691 for CD/0453's bit-2
    // test), C0/0A14 and the BG3 tilemap gate.
    if (s && CtRomByte(rimg, rl, 0x360000L + (long)loc * 14 + 2) == 0xFF) s[FR_NO_BG3_TILESET] = 1;   // (the record: romview.h)
    if (s) fieldTilePacketsWram(rimg, rl, loc, s);                             // C0/6D2F's scratch, $7E:3000
    if (s) ct_lz_load_anim_tiles(rimg, (size_t)rl, loc, s);                    // C0/6D65 / 6D97: packets 6-7 -> $7F:6000 / 7000
    if (s && ct_lz_load_bg3_chars(rimg, (size_t)rl, loc, s)) {                 // C0/6DCF -> $7F:5080 -> VRAM $5000, $1000 bytes:
      for (int k = 0; k < 0x800; k++)                                          //   past the file, what that WRAM held
        g_fieldVram[CT_VRAM_BG3_CHARS + k] = (uint16_t)(s[FV_BG3_CHARS_STAGE + 2 * k] | (s[FV_BG3_CHARS_STAGE + 1 + 2 * k] << 8));
      if (menuFont) {                                                          // C0/289E -> 6F5E: the hand's four, $FF:9260
        const uint8_t* hand = menuFont + 0x600;
        for (int k = 0; k < 0x20; k++) g_fieldVram[CT_VRAM_BG3_HAND + k] = (uint16_t)(hand[2 * k] | (hand[2 * k + 1] << 8));
      }
      fieldLowKnown(CT_VRAM_BG3_CHARS, 0x800, 1);
    }
    fieldMapBuildA33B(s, loc);                                                 // C0/A33B: the map at $7E:3000..30C0/7000 and its header
    if (s) ct_lz_load_assembly(rimg, (size_t)rl, loc, s + FR_BG12_METATILES);   // C0/09DD -> $7E:B000, kept when FF: after
    if (s) ct_lz_load_assembly3(rimg, (size_t)rl, loc, s + FR_BG3_METATILES);   // C0/0A14 -> $7E:C000 (the BG3 assembly)
                                                                                 //   the race 1B1's fill reads the credits'
                                                                                 //   text the race program left there
    g_fieldVramFillPending = 1;
  }
}
// The entry's tilemap fill, C0/0A50-0AC0 (after the object pass C0/5709-58AA and the camera entry C0/74A6): $1D7C /
// $1D7E / $1D80 = $6000 / $6800 / $7000, each layer's 32x32 tilemap built in $7E:C800 and DMA'd, before the main
// loop's first tick.
// FD/C124's tail, `STZ $27 / JSR FD/D52D` (D = $0100, B = $7F): the window's gradient records (CGADSUB, COLDATA) HDMA
// channel 6 reads; 90 records at $7F:1538..$15EB, then `MVN $7F,$7F` of $1538..$1637 onto $1600..$16FF. textbox.md.
void fieldWindowGradientD52D(uint8_t* w7) {
  uint8_t* dp = w7 + FV_DIRECT_PAGE;
  uint8_t* b7f = w7 + 0x10000;
  dp[0x27] = 0;                                                    // C1E7 STZ $27
  uint8_t q = 0x28 / 8, r = 0x28 % 8, x = 0, a;                    // D52D-D545: $4214 / $4216
  dp[0xDB] = dp[0xDD] = (uint8_t)(q << 1);                         // D54A-D551
  dp[0xDF] = (uint8_t)(r << 1);                                    // D553-D558
  a = 0xE8;                                                        // D55A
  for (;;) {
    dp[0xE1] = a;                                                  // D55C
    while (x != dp[0xDB]) { b7f[B7_FIELD_HDMA_GRADIENT + 1 + x] = dp[0xE1]; b7f[B7_FIELD_HDMA_GRADIENT + x] = 0x01; x += 2; }   // D55E-D56E
    dp[0xDB] = (uint8_t)(dp[0xDB] + dp[0xDD]);                     // D570-D575
    a = (uint8_t)(dp[0xE1] - 1);                                   // D577-D57E
    if (a == 0xE0) break;
  }
  dp[0xDB] = (uint8_t)(dp[0xDB] + dp[0xDF]);                       // D580-D585
  while (x != dp[0xDB]) { b7f[B7_FIELD_HDMA_GRADIENT + 1 + x] = 0xE0; b7f[B7_FIELD_HDMA_GRADIENT + x] = 0x81; x += 2; }         // D587-D597
  dp[0xE1] = 0xE0;                                                 // D599-D59D
  for (;;) {
    dp[0xDB] = (uint8_t)(dp[0xDB] + dp[0xDD]);                     // D5B3-D5B8
    a = dp[0xE1];                                                  // D5BA-D5C1
    if (a == 0xE9) break;
    dp[0xE1] = ++a;                                                // D59F
    while (x != dp[0xDB]) { b7f[B7_FIELD_HDMA_GRADIENT + 1 + x] = dp[0xE1]; b7f[B7_FIELD_HDMA_GRADIENT + x] = 0x81; x += 2; }   // D5A1-D5B1
  }
  for (int i = 0; i < 0x100; i++) b7f[B7_FIELD_HDMA_GRADIENT_B + i] = b7f[B7_FIELD_HDMA_GRADIENT + i];                         // D5C3-D5CE MVN
}
void fieldEntryTilemapFill(Field* f, int scene) {
  if (!g_fieldVramFillPending || !f->sd || !f->vm) return;
  { const uint8_t* s7 = CtSceneMem7E(f->vm);
    uint8_t* w7 = (uint8_t*)s7;
    // The tilemaps are built from the WRAM map as it stands, so the copies the load's obj0 slot 1 made (C0/56C8, C0/0206)
    // show at once and nothing the VRAM held before is held any more.
    fieldTileCopyDrain(f, s7, -1, 0);
    for (int L = 0; L < 3; L++) CtFieldScenePicRelease(f->sd, L, NULL, 0, 0);
    CtFieldSceneMapFromWram(f->sd, s7);
    // C0/0A73-0A93 (D = $1D00): the tilemaps' VRAM words and the BGnSC size bytes the HDMA records OR in (FD/C129-C147).
    w7[FR_TILEMAP_VRAM_ADDR] = 0x00; w7[FR_TILEMAP_VRAM_ADDR + 1] = 0x60;                  // 0A73 LDX #6000 / STX $1D7C   BG1
    w7[FR_TILEMAP_VRAM_ADDR + 2] = 0x00; w7[FR_TILEMAP_VRAM_ADDR + 3] = 0x68;                  // 0A79 LDX #6800 / STX $1D7E   BG2
    w7[FR_TILEMAP_VRAM_ADDR + 4] = 0x00; w7[FR_TILEMAP_VRAM_ADDR + 5] = 0x70;                  // 0A7F LDX #7000 / STX $1D80   BG3
    w7[FR_TILEMAP_VRAM_BACK] = 0x00; w7[FR_TILEMAP_VRAM_BACK + 1] = 0x78;                  // 0A85 LDX #7800 / STX $1D82   the back buffer (style 3)
    w7[FR_TILEMAP_SIZE_BITS] = w7[FR_TILEMAP_SIZE_BITS + 1] = w7[FR_TILEMAP_SIZE_BITS + 2] = 0x01;           // 0A8B-0A93 LDA #01: 64x32 each
    // C0/0A96-0AF3, the ROM's own fill from the WRAM map (move.c CtVmBgEntryFill): each layer's 32x32 window at the
    // camera (both halves for a layer built from the map) through fieldVramSink, then C0/87F1's right columns.
    // C0/74C7-74D1, the tail of C0/74A6: `STZ $99 / STZ $9B / STZ $9D / BRL 7F9A` -- each tilemap's origin back at 0, 0.
    w7[FR_TILEMAP_ORIGIN] = w7[FR_TILEMAP_ORIGIN + 1] = w7[FR_TILEMAP_ORIGIN + 2] = w7[FR_TILEMAP_ORIGIN + 3] = w7[FR_TILEMAP_ORIGIN + 4] = w7[FR_TILEMAP_ORIGIN + 5] = 0;
    if (g_ringForeign) fieldRingForget(); g_ringForeign = 0;   // (whatever ran since the last fill -- the overworld, a stage, a
    CtVmBgEntryFill(w7);                                   //  fight's effects -- left its own words past this fill's halves)
    CtVmBgEdgeNmi(w7);                                     // the first NMI after it: C0/87F1's right columns ($1D7A), the flags spent
    if ((s7[FR_MAP_HAS_BG3] & 1) && !s7[FR_NO_BG3_TILESET]) g_bg3Plane = 0;    // C0/0AD8-0AF0: BG3's tilemap is the map's again (7F62 rewrites
                                                            //   only $7000 when $1D35 bit 2 is clear; the plane is one flag)
    if (s7[FR_BG3_SIZE_REQUEST]) w7[FR_TILEMAP_SIZE_BITS + 2] = s7[FR_BG3_SIZE_REQUEST];                // 0AF6 LDA $0BE9 / BEQ / STA $1D86: op 0x29's 1 (64x32) or 2 (32x64)
    // C0/286C's tail (no script between): C0/28A1 JSR C0/0B28 -> JSL FD/C124, the HDMA tables' records. `$7F:14F2 =
    // $1D81 | $1D86` (BG3SC, FD/C13F-C147), `$7F:1520 / 1521 = $0BD7 / $0BD8` (TM / TS, FD/C1AD-C1B8), channel 4's window
    // blocks `$1524` = 05 00 00 00 and `$1528` = 01 00 00 00, and the tail FD/D52D (fieldWindowGradientD52D).
    // textbox.md, "Source notes".
    w7[B7_IMAGE(B7_FIELD_HDMA_BGSC)] = (uint8_t)(s7[FR_TILEMAP_VRAM_ADDR + 1] | s7[FR_TILEMAP_SIZE_BITS]);            // C129-C131 BG1SC
    w7[B7_IMAGE(B7_FIELD_HDMA_BGSC) + 1] = (uint8_t)(s7[FR_TILEMAP_VRAM_ADDR + 3] | s7[FR_TILEMAP_SIZE_BITS + 1]);            // C134-C13C BG2SC
    w7[B7_IMAGE(B7_FIELD_HDMA_BGSC) + 2] = (uint8_t)(s7[FR_TILEMAP_VRAM_ADDR + 5] | s7[FR_TILEMAP_SIZE_BITS + 2]);            // C13F-C147 BG3SC
    w7[B7_IMAGE(B7_FIELD_HDMA_BGSC) + 3] = 0x00; w7[B7_IMAGE(B7_FIELD_HDMA_BOX_BGSC)] = 0x1C;                      // C14A-C151
    w7[B7_IMAGE(B7_FIELD_HDMA_BOX_BGSC) + 1] = (uint8_t)(s7[FR_TILEMAP_VRAM_ADDR + 3] | 0x01); w7[B7_IMAGE(B7_FIELD_HDMA_BOX_BGSC) + 2] = 0x1C; w7[B7_IMAGE(B7_FIELD_HDMA_BOX_BGSC) + 3] = 0x00;   // C154-C164
    { static const uint16_t W16[][2] = { { 0x14F8, 0x0000 }, { 0x14FA, 0x0037 }, { 0x14FC, 0x0000 }, { 0x14FE, 0xFFF1 },
                                         { 0x1500, 0x0000 }, { 0x1502, 0xFFBC }, { 0x1504, 0x0000 }, { 0x1506, 0xFF76 },
                                         { 0x1534, 0xFF00 }, { 0x1536, 0xFF00 } };          // C168-C1A0 (REP #20)
      for (size_t k = 0; k < sizeof W16 / sizeof W16[0]; k++) {
        w7[B7_IMAGE(W16[k][0])] = (uint8_t)W16[k][1]; w7[B7_IMAGE(W16[k][0]) + 1] = (uint8_t)(W16[k][1] >> 8); } }
    w7[B7_IMAGE(B7_FIELD_HDMA_BOX_END_MATH) + 1] = 0xE0; w7[B7_IMAGE(B7_FIELD_HDMA_BOX_END_MATH) + 3] = 0xE0;                      // C1A5-C1AA
    w7[B7_IMAGE(B7_FIELD_HDMA_TM)] = s7[FR_TM_SHADOW]; w7[B7_IMAGE(B7_FIELD_HDMA_TM) + 1] = s7[FR_TS_SHADOW];          // C1AD-C1B8 TM / TS
    w7[B7_IMAGE(B7_FIELD_HDMA_TM) + 2] = w7[B7_IMAGE(B7_FIELD_HDMA_TM) + 3] = 0x00;                            // C1BB-C1C0 TMW / TSW
    w7[B7_IMAGE(B7_FIELD_HDMA_BOX_TM)] = 0x05; w7[B7_IMAGE(B7_FIELD_HDMA_BOX_TM) + 1] = w7[B7_IMAGE(B7_FIELD_HDMA_BOX_TM) + 2] = w7[B7_IMAGE(B7_FIELD_HDMA_BOX_TM) + 3] = 0x00;   // C1C3-C1D2 the text's lines
    w7[B7_IMAGE(B7_FIELD_HDMA_BOX_EDGE_TM)] = 0x01; w7[B7_IMAGE(B7_FIELD_HDMA_BOX_EDGE_TM) + 1] = w7[B7_IMAGE(B7_FIELD_HDMA_BOX_EDGE_TM) + 2] = w7[B7_IMAGE(B7_FIELD_HDMA_BOX_EDGE_TM) + 3] = 0x00;  // C1D5-C1E4 the band's edges
    fieldWindowGradientD52D(w7); }                               // C1E7-C1E9 `STZ $27 / JSR FD/D52D`
  g_fieldVramFillPending = 0;
  if (getenv("CT_LOCTRACE")) { const uint8_t* a = CtSceneMem7E(f->vm) + 0xB000;
    printf("vram-fill: loc %03X tilemaps filled TM %02X TS %02X asm %02X%02X %02X%02X %02X%02X %02X%02X\n", scene,
           CtSceneMem7E(f->vm)[B7_IMAGE(B7_FIELD_HDMA_TM)], CtSceneMem7E(f->vm)[B7_IMAGE(B7_FIELD_HDMA_TM) + 1],
           a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7]); }
}
// A seeded start (--loadwram / --loadstate) has the location's tiles in the VRAM image (fieldMapHeaderStage) but skips the
// entry fill: the seed's WRAM already holds what C0/0A73-0AC0 writes there. The three tilemaps are built here from the
// seed's map the way that fill builds them -- the VRAM image only -- so a stage that reads the field's VRAM (entry 3:
// BG1's rows from $6140, BG2's maps $6800 / $6A00) finds what the location load left on the console.
void fieldSeedVramTilemaps(Field* f) {
  if (!g_fieldVramFillPending || !f->sd || !f->vm) return;
  if (g_seedVramKnown) { g_fieldVramFillPending = 0; return; }   // (CT_SEED_VRAM_KNOWN: the console's own tilemaps stay)
  const uint8_t* s7 = CtSceneMem7E(f->vm);
  CtFieldSceneVramTilemaps(f->sd, g_fieldVram, s7 + FR_BG12_METATILES, s7 + FR_BG3_METATILES, s7[FR_LAYER_MAP_BUILT], (s7[FR_MAP_HAS_BG3] & 1) && !s7[FR_NO_BG3_TILESET]);
  fieldRingForget();                                     // (the seed carries no VRAM: what the tilemaps hold is not known)
  g_fieldVramFillPending = 0;
}
long g_battleSndFrames = 0;   // NMIs the chain's JSLs crossed, summed by the caller's bracket (the boot's / the return's price)
void fieldBattleSndPost(CtAudio* a, uint8_t* bs, const char* site, int entry) {
  int tr = getenv("CT_SNDTRACE") != NULL;
  if (tr)
    fprintf(stderr, "[snd] field f%d %s cmd=%02X p1=%02X p2=%02X p3=%02X sink=%d\n", g_sndTraceFrame, site, bs[BR_SOUND_CMD], bs[BR_SOUND_CMD + 1], bs[BR_SOUND_CMD + 2], bs[BR_SOUND_CMD + 3], a ? 1 : 0);
  if (!a) return;
  // CT_BATTLESND_LINE=<vPos> (debug): the raster line the JSL starts on, for pricing it against a line the
  // oracle measured (--hookpc on the JSL); without it the clock starts on its default line.
  { const char* e = getenv("CT_BATTLESND_LINE"); if (e && *e) CtAudioSetPostLine(a, atoi(e)); }
  // Under the rule (CtAudioRuleOn, the infinitely fast CPU): the entry's C0/1BAB runs from the field's main loop (C0/1770
  // -> C1/0000's prologue), right after the field NMI's pad latch; the exit's C0/1BE6 from the battle's exit tail
  // (CD/043E), after an NMI that latches nothing; and the NMIs such an upload spans wait for nothing (the boot's `$7E` = 0
  // service CD/09F1, the tail's D1/F4C0). Every frame it spans meets the fight's V-IRQ at line 211 (FIGHT_IRQ_LINE).
  if (g_ruleAudio) { CtAudioSetRulePost(a, entry ? CtAudioRulePadWait() : 0, 0); CtAudioSetRuleIrq(a, FIGHT_IRQ_LINE); }
  CtAudioService(a, bs);
  if (g_ruleAudio) { CtAudioSetRulePost(a, CtAudioRulePadWait(), CtAudioRulePadWait());   // back to the field's own
                     CtAudioSetRuleIrq(a, -1); }
  // The price is the driver's answer to this post, and the driver's state at the post is the console's only when the SPC
  // advances with the engine's frames: under CT_AUDIO_LOCKSTEP, on a paced real-time host (hostPace) or under the rule's
  // audio. An unpaced headless run off the rule's audio (CT_NOPACE, --selftest) also steps one SPC frame per engine
  // frame, but its driver is a cold one seeded from nothing, so the price stays uncharged there.
  { static int ls = -1; if (ls < 0) ls = getenv("CT_AUDIO_LOCKSTEP") ? 1 : 0;
    int fr = 0; CtAudioLastPostRaster(a, &fr, NULL, NULL);
    if ((ls || g_sndPaced || g_ruleAudio) && !hostSoundInstant()) g_battleSndFrames += fr; }   // (instant: the uploads cost nothing)
  if (tr) { int fr = 0, el = 0; long long mc = CtAudioLastPostRaster(a, &fr, &el, NULL);
            fprintf(stderr, "[snd] field %s priced: %lld master cycles, %d NMI(s) crossed, returns on line %d\n", site, mc, fr, el); }
}
// C0/1BAB's post, the battle's sample set or song (C0/1BCE `14` / C0/1BDF `70`) -- the boot's first wait; returns the NMIs
// its JSL crossed (bootApuFrames).
int fieldBattleBootPost(CtAudio* audio, CtScene* vm) {
  g_battleSndFrames = 0;
  // The line the boot's JSL starts on: C1/0000's prologue runs from the frame's start (the consumer C0/1770 is the main
  // loop's first leg, C0/18D9) to C0/1BAB's `JSL $C7:0004`, measured at vPos 142 on the cartridge's demo battles
  // (`--hookpc 1BAB`). The loader's price is counted from there.
  if (audio) CtAudioSetPostLine(audio, 142);
  // ...and its background is the battle's: C1/0000 has set the battle's NMI up before the JSL, so the frames the upload
  // spans carry the battle NMI, its DMA and the battle's eight HDMA channels, not the field's (LD_BG[1]).
  // CT_ORACLE_NMION_HOLD=0 (measurement only) leaves the engine mode alone (battle.c battleBootBandArm).
  { const char* e = getenv("CT_ORACLE_NMION_HOLD"); if (audio && !(e && *e == '0')) CtAudioSetEngineMode(audio, 1); }
  { uint8_t* bs = CtSceneMem7E(vm);
    if (!(bs[BR_BATTLE_FLAGS_2] & 0x40)) {                  // C0/1BB7 LDA $7E2A1F / BIT #40 / BNE
      bs[FR_SOUND_DRIVER_MODE] = 0xFF;                         // C0/1BBF -- the driver normalises FF -> 1
      bs[BR_SOUND_CMD + 1] = bs[FR_BATTLE_SONG_ID];                   //   at C7/04D0 (measured); $01FA = the battle
      bs[BR_SOUND_CMD] = 0x14;                         //   song id, seeded $45 by C0/0C58
      fieldBattleSndPost(audio, bs, "C0/1BCE", 1);      // C0/1BCE JSL $C7:0004
    } else {
      bs[BR_SOUND_CMD + 1] = 0x01; bs[BR_SOUND_CMD] = 0x70;      // C0/1BD5-1BDC
      fieldBattleSndPost(audio, bs, "C0/1BDF", 1);      // C0/1BDF JSL $C7:0004
    } }
  return (int)g_battleSndFrames;
}
