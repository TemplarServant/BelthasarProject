// field_scene.c - field.c's scene state helpers: a $C3 stage's picture and its wide/tall begin and end, the field's VRAM
// image and its known words (the ring), the gate warp's buffers, the palette rows and text colours, the animated tiles'
// load, the door list, the pass's object slots, the menu panels' poses, the map header's stage, the entry's tilemap
// fill and a fight's sound posts. Moved out of field.c unchanged (docs/ROADMAP.md D8).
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
#endif
#include "scene.h"
#include "lz.h"          // ct_lz_load_cost: the ROM's cost of a location load
#include "ct_vm.h"
#include "field_vm.h"     // ct_vm.c / scene.c calls kept out of the oracle's headers
#include "battle.h"      // the battle module (the op 0xD8 handoff)
#include "objslot.h"     // FD/E292, FD/E39C: the location's colour animation records
#include "settings.h"    // player options (ct_settings.ini)
#include "touchpad.h"    // on-screen gamepad (on by default on Android only)
#ifdef __ANDROID__
#endif
#include "present.h"     // window and render backend
#include "tileanim.h"    // FD/DE98, FD/E022: animated BG tiles
#ifdef CT_DATAFREE
#endif
#include "tables/ow_gullmap.h" // ROM tile -> captured gull atlas slot
#include "oam.h"            // CtActorScreenCoords
#include "menu.h"
#include "menu_cost.h"         // the menu open's NMI-off stretch, priced
#include "field_cost.h"        // the reload after a menu close, priced (C0/01A5, C0/286C)
#include "title_intro.h"        // the X-button menu entry (C0/192F -> C2/8000 mode 1)
#include "audio.h"       // sound: driver upload, $2140-43 ports
#include "wipe.h"        // window wipe C3/01E4, C3/02DD; overworld window object C6/E241
#include "seq_gwarp.h"   // the gate warp (op 0xFF $80-$8F, bank $FD)
#include "seq_race.h"    // the race (entry 0, `FF 00` / `FF 09`): logic
#include "seq_pic.h"     // the race's picture (src/core/stages/seq_racepic.c)
#include "seq_ending.h"   // the ending's $C3 stage (FF 2A/2B/2E/2F)
#include "seq_endingpic.h"   // its picture (entries 11, 14, 15)
#include "seq_entry3.h"   // entry 3 (FF 23, after the Blackbird)
#include "seq_entry4.h"   // entry 4 (FF 24, the Tyranno Lair: Lavos falls)
#include "seq_entry5pic.h"
#include "seq_entry5.h"   // entry 5 (C0/260E's A = 85: the vortex after Magus)
#include "seq_entry6.h"   // entry 6 (FF 26, the Epoch into Lavos's shell)
#include "seq_entry7.h"   // entry 7 (FF 07, the Day of Lavos after the lost final battle)
#include "host_text.h"
#include "field_host.h"
#include "host_world.h"
#include "field_canvas.h"  // the compositor's surface the other drawers plot through
#include "battle_draw.h"   // the battle's picture (src/render/battle_draw.c)
#include "scene_art.h"     // scene adjustments' art past a stage's edge (a mod)
#include "tables/ct_charbase.h" // $CC:0000 character base stats (new game)
#include "move.h"        // CtPlayerAnimSelect, the lead's facing/anim (C0/9E84)
#include "tables/ct_ng_pan.h"      // new-game pan: start camera and length
#include "tables/ow_era_placard.h"   // the era placard, captured per era from the oracle
#include "field_window.h"
#include "field_caption.h"
#include "field_winrom.h"
#include "field_collide.h"
#include "field_wide.h"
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
#include "field_menuloop.h"
#include "field_worldloop.h"
#include "field_audioloop.h"
#include "field_bcompose.h"
#include "field_tall.h"
#include "field_frameloop.h"   // (the field_*.c files: field.c split up, docs/ROADMAP.md D8)
#include "field_flow.h"
#include "field_sound.h"
#include "field_scene.h"
#include "map_known.h"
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
// The CGRAM the field shows: what C0/712E last DMA'd from the live page $7E:2200 ($200 bytes, BG rows then OBJ rows).
// The field NMI runs it on every frame but one a style tilemap takes (ct_vm.c CtFieldNmiTilemapArm: `EAD1 LDA $46 /
// BNE` -> `BRL EC15`), so the picture reads this image, not the page: during C0/179A's hold FD/E39C keeps stepping the
// page (C0/00DE's FD:FFF7) while the screen keeps the colours of the frame before the first upload.
uint8_t g_fieldCgram[0x200];
void fieldEntryTilemapFill(Field* f, int scene) {
  if (!g_fieldVramFillPending || !f->sd || !f->vm) return;
  { const uint8_t* s7 = CtSceneMem7E(f->vm);
    uint8_t* w7 = (uint8_t*)s7;
    // The tilemaps are built from the WRAM map as it stands, so the copies the load's obj0 slot 1 made (C0/56C8, C0/0206)
    // show at once and nothing the VRAM held before is held any more.
    fieldTileCopyDrain(f, s7, -1, 0);
    for (int L = 0; L < 3; L++) CtFieldScenePicRelease(f->sd, L, NULL, 0, 0);
    CtFieldSceneMapFromWram(f->sd, s7);
    roomEntryFill(w7); }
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
