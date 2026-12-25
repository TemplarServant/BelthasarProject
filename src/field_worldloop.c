// field.c main()'s world branch (field_worldloop.h). Moved out of field.c unchanged (docs/ROADMAP.md D8).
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
#include "world_pic.h"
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
#include "field_sprite.h"
#include "field_tilecopy.h"
#include "field_load.h"
#include "field_battle.h"
#include "field_pad.h"
#include "field_menubuf.h"
#include "field_lock.h"
#include "field_main.h"
#include "field_frameloop.h"
#include "field_menu.h"
#include "tables/ct_charbase.h"
#include "field_setup.h"
#define BTCHK(cond, ...) do { tot++; if (cond) ok++; else { printf("battletest: MISMATCH "); printf(__VA_ARGS__); printf("\n"); } } while (0)
#undef BTCHK
#include "field_menuloop.h"
#include "field_flow.h"
#include "tables/ct_ng_pan.h"
#include "tables/ow_era_placard.h"
#include "field_worldloop.h"
#include "field_state.h"   // owCurtainFill
#include "world_ram.h"
#include "menu_ram.h"
#include "battle_ram.h"

// The frame loop's world branch (inWorld, no menu phase 2/4/5): moved out of main() unchanged (D8); main() goes on
// to the next frame after it, as the branch's own `continue` did.
// The overworld map stash (moved out of main() with the branch that uses it).
static uint8_t owMapStash[0xF0 + 0x1000];
// CT_OWLANDCMP=1: on every lit frame of the walkable world, the cells the 224 lines show as the ROM streams them against
// the whole world's (host_world.c owLandCompare); one line at the exit.
static struct { long lit, differ, cells; int edges, worlds, h, v, had; } owlc;
static void owLandCmpEnd(void) {
  int n = 0; for (int i = 0; i < 8; i++) n += owlc.worlds >> i & 1;
  printf("owland: %ld frames of %d world(s), %d edges crossed, %ld differ (%ld cells)\n", owlc.lit, n, owlc.edges, owlc.differ, owlc.cells);
}
static int owLandCmpOn(void) {
  static int on = -1;
  if (on < 0) { const char* e = getenv("CT_OWLANDCMP"); on = e && *e; if (on) atexit(owLandCmpEnd); }
  return on;
}
static void owLandCmpFrame(const FieldMain* fm, const CtFrameWorld* fr) {
  if (!owLandCmpOn()) return;
  if (fr->kind != CT_WORLD_LAND || fr->level <= 0) { owlc.had = 0; return; }
  const int h = fr->map.bg1h, v = fr->map.bg1v; const long bad = owLandCompare(fr);
  owlc.lit++; owlc.worlds |= 1 << (fm->wd.world & 7); owlc.cells += bad;
  // (an edge: the camera's step is small round the world and large on its numbers)
  if (owlc.had) owlc.edges += (abs(h - owlc.h) > 0x5E0) + (abs(v - owlc.v) > 0x3E0);
  owlc.h = h; owlc.v = v; owlc.had = 1;
  if (bad && owlc.differ++ < 8) printf("owland: f%d world %d camera %d,%d: %ld cells differ\n", fm->frameNo, fm->wd.world, h, v, bad);
}
// CT_OWFIGCMP=1: on every frame of the overworld, its OAM made again from the frame's figures against the one the picture
// shows (the entries past the figures' are the ones C2/034D parks); one line at the exit. =list: each figure the run shows,
// once -- its world, its class, its place in the party, its pose (C3:E000's id whose script opens with it) and its frame.
// (Black frames are counted apart: the way back from the gauge or the map puts the shadow stashed before it back, C2/2E23,
// and its first frame shows that OAM under no light, with no figures of it.)
static struct { long frames, figs, entries, differ, black; int most; } owfc;
static void owFigCmpEnd(void) {
  printf("owfigs: %ld frames, %ld figures (%d in a frame at most), %ld entries, %ld frames whose OAM is not its figures' (%ld more black), %d left out\n",
         owfc.frames, owfc.figs, owfc.most, owfc.entries, owfc.differ, owfc.black, CtWorldOamLost());
}
static void owFigList(const FieldMain* fm, const CtFrameWorldFigs* fg) {
  static uint32_t seen[2048]; static int n;
  for (int i = 0; i < fg->n; i++) {
    const CtFrameWorldFig* f = &fg->e[i];
    const uint32_t id = ((uint32_t)f->cls << 16 | f->desc) ^ (uint32_t)(f->slot << 29) ^ (uint32_t)(fm->wd.world << 26);
    int k = 0; while (k < n && seen[k] != id) k++;
    if (k < n || n == 2048) continue;
    seen[n++] = id;
    printf("owfig: world %d class $%04X slot %d pose %d frame %02X:%04X\n", fm->wd.world, f->cls, f->slot,
           f->descBank == 0xC3 ? CtWorldAnimIdForDesc(f->desc, 0, 0xA5) : -1, f->descBank, f->desc);
  }
}
static void owFigCmpFrame(const FieldMain* fm, const CtFrameWorldFigs* fg, int lit) {
  static int on = -1;
  if (on < 0) { const char* e = getenv("CT_OWFIGCMP"); on = e && *e ? 1 + !strcmp(e, "list") : 0; if (on) atexit(owFigCmpEnd); }
  if (!on) return;
  uint8_t oam[sizeof fm->wd.oamShow]; const uint8_t* show = fm->wd.oamShow;
  const int n = CtWorldOamFromFigs(fm->wd.wram, fg, oam);
  int bad = n < 0 || n > 128;
  for (int i = 0; i < 128 && !bad; i++)
    bad = i < n ? memcmp(oam + i * 4, show + i * 4, 4) != 0 : show[i * 4 + 1] != 0xE0;
  bad |= memcmp(oam + 128 * 4, show + 128 * 4, 32) != 0;   // (the entries' fifth bytes)
  owfc.frames++; owfc.figs += fg->list; owfc.entries += n > 0 ? n : 0;
  if (fg->list > owfc.most) owfc.most = fg->list;
  if (bad && !lit) owfc.black++;
  else if (bad && owfc.differ++ < 8) printf("owfigs: f%d world %d: %d figures, %d entries: not the OAM shown\n", fm->frameNo, fm->wd.world, fg->list, n);
  if (on == 2) owFigList(fm, fg);
}
void fieldWorldFrame(FieldMain* fm, uint8_t* fb, CtPresenter* pr, uint8_t* s7) {
  // The oracle runs here too, first, as on the field: its input comes from the same fieldLockInputBits and the
  // same parsed drive, so both machines get the same buttons on the same frame. Nothing here needs a scene: the
  // projections read the host's $7E, which worldInit adopts rather than replaces (`w->wram = keepWram`).
  if (g_lockOracle) {
    fieldLockFrame(fm->padSerial,
                   fm->frameNo, fm->tframes, 1, fm->wd.mv.posX, fm->wd.mv.posY);
    CtVmWmaskFramePreW(fieldWram());             // no injection on this side -- see the note below
  }
  // The world's frame is its NMI (C2/0318-0344): the pad latch (C2/031B), INIDISP = `$1C | $1D` (C2/031F), the draw
  // list and the object pass (C2/032B-0333), the OAM build (C2/0336). None of it runs while the loader's window is held
  // (fade 3, NMITIMEN = 0), nor while its pass stands in an inline JSL (world.c obNative, C2/2F0F: every NMI is
  // C2/0178's `INC $4B / RTI`); the frame the JSL returns runs the rest of that pass (owPassResume; the lead's visit
  // only if the pass had not reached its slot, owLeadSlotVisit).
  int owPassFrozen = 0;
  if (fm->owPassHold > 0) { fm->owPassHold--; owPassFrozen = 1; }
  // The gauge's two NMI-off stretches are frames without an NMI: no pad, no pass, the picture held (black: $1C = 80).
  int owGaugeBlack = 0;
  if (fm->owGaugePh == 2 || fm->owGaugePh == 5) {
    if (fm->owGaugeT > 0) { fm->owGaugeT--; owGaugeBlack = 1; }
    else if (fm->owGaugePh == 2) { fm->owGaugePh = 3; fm->owGaugeN = -fm->owGaugeEarly; }   // C2/6A91 NMI on: the gauge's first pass
    else if (fm->owGaugeTrip) {                                        // C2/2681 `TSB $4C` #03, NMI on: the trip goes on
      fm->wd.wram[0x4C] |= 0x03;
      fm->owGaugePh = 0; fm->owGaugeTrip = 0;
    } else {                                                       // C2/2671 / 2683: the world's fade-in, NMI on
      CtWorldSpawnVm(fm->wd.wram, 0xC2, 0x2EC4);
      fm->wd.wram[0x4C] |= 0x03;
      fm->owGaugePh = 6; fm->owGaugeT = 0x11 + fm->owGaugeEarly;
    }
  }
  // ...and the world map's (C2/631F's set-up, C2/2C93's rebuild): its NMI comes back on with the work done (C2/63B7 / 260C).
  if (fm->owMapPh == 2 || fm->owMapPh == 5) {
    if (fm->owMapT > 0) { fm->owMapT--; owGaugeBlack = 1; }
    else if (fm->owMapPh == 2) fm->owMapPh = 3;
    else { fm->owMapPh = 6; fm->owMapT = 0x29 + fm->owMapEarly; }
  }
  // The menu block C2/251E's own: its two waits are 17 NMIs each (C2/252F, C2/257F `LDX #0011 / JSR C2/0454`), menuT 1..17;
  // between them the NMI is off -- C2/2536 to the menu (the stash C2/2E23), and the rebuild up to C2/257C -- and no pass runs.
  // (a post after one of the waits, C2/0462's JSL, holds the count while the passes go on: owMainStall)
  const int owMenuBlack = (fm->menuPhase == 1 && fm->menuT > 0x11 && !fm->owMainStall) || (fm->menuPhase == 3 && fm->menuT == 0);
  if (fm->menuPhase == 3 && fm->menuT == 0) {
    CtWorldSpawnVm(fm->wd.wram, 0xC2, 0x2EC4);                                              // C2/2566-256B: the fade-in object
    if (fm->wd.wram[WR_PLACE_NAME_ID]) fm->wd.wram[WR_PLACE_NAME_REDRAW]++;                 // C2/256E-2573: the place's name again
    fm->wd.wram[0x4C] |= 0x03;                                                              // C2/2576 `LDA #03 / TSB $4C`
  }
  const int owLoading = (fm->fade == 3) || owPassFrozen || owGaugeBlack || owMenuBlack;
  CtWorldTraceFrame(fm->frameNo);
  { static int at = -2; if (at == -2) { const char* e = getenv("CT_OWDUMPWRAM_AT"); at = e ? atoi(e) : -1; }   // CT_OWDUMPWRAM(_AT):
    if (at >= 0 && fm->frameNo == at && fm->wd.wram) {                    //   the world's 128 KB at the START of that frame
      const char* pth = getenv("CT_OWDUMPWRAM"); FILE* df = fopen(pth ? pth : "ct_owdump.wram", "wb");
      if (df) { fwrite(fm->wd.wram, 1, 0x20000, df); fclose(df); printf("owdumpwram: f%d\n", fm->frameNo); } } }
  const int owResumeFrame = !owLoading && fm->owPassResume;
  const uint8_t owIni = fm->wd.wram ? (uint8_t)(fm->wd.wram[0x1C] | fm->wd.wram[0x1D]) : 0x0F;
  // The NMI's CGRAM half, in the same order: C2/0172 `LDA $4C / BIT #01` takes the full path, where C2/01A6 `BIT #02`
  // DMAs the shadow $7E:0920 to CGRAM (world.c obPalRow) and C2/01CC `STZ $4C`; C2/033B `LDA #01 / TSB $4C` closes the
  // pass below. Its scroll half comes first (C2/01DA-0211, the shadows from $20 on to $210D-$2112), so the picture's
  // camera is one pass behind the WRAM camera, like its brightness, its OAM and its palette (tools/attract_bg_cmp.py).
  if (!owLoading && fm->wd.wram) {
    fm->wd.camShow = fm->wd.cam; fm->wd.posShowX = fm->wd.mv.posX; fm->wd.posShowY = fm->wd.mv.posY; fm->wd.haveShow = 1;
    memcpy(g_owZpShow, fm->wd.wram, sizeof g_owZpShow); g_owZpHave = 1;   // (the shadows the NMI pushes: owZp)
  }
  if (!owLoading && fm->wd.wram && (fm->wd.wram[0x4C] & 0x01)) {
    if (fm->wd.wram[0x4C] & 0x02) {
      static int pt = -1; if (pt < 0) { const char* e = getenv("CT_OWPALTRACE"); pt = (e && *e) ? 1 : 0; }
      for (int r = 0; pt && r < 16; r++) {          // CT_OWPALTRACE: each CGRAM row the upload changes
        const uint8_t* S = fm->wd.wram + 0x0920 + r * 32;
        int ch = 0;
        for (int c = 0; c < 16; c++) ch |= fm->wd.cgw[r * 16 + c] != (uint16_t)(S[c * 2] | (S[c * 2 + 1] << 8));
        if (!ch) continue;
        printf("owpal: f%d row %X =", fm->frameNo, r);
        for (int c = 0; c < 16; c++) printf(" %02X%02X", S[c * 2 + 1], S[c * 2]);
        printf("\n");
      }
      for (int c = 0; c < 256; c++) fm->wd.cgw[c] = (uint16_t)(fm->wd.wram[WR_CGRAM_SHADOW + c * 2] | (fm->wd.wram[WR_CGRAM_SHADOW + 1 + c * 2] << 8));
      worldPalRefresh(&fm->wd, 0, 256);
    }
    fm->wd.wram[0x4C] = 0;
  }
  if (!owLoading) {
    fieldWorldPassFrame(fm, owLoading, owResumeFrame);
  }   // !owLoading
  // The picture (and, for the options, its owners and the widescreen's sides). The view is the ROM's, composed as
  // always into fb; the widescreen composes a wider picture first, from a picture-only tilemap around the camera,
  // and its middle is replaced by the view at the present.
  int owWideW = hostWideW(), owWideX = (owWideW - CAMW) / 2;
  // Which of the world's screens the frame is in, and the level it is shown at: the scene's own fade, under the world's
  // INIDISP as this frame's NMI took it ($1C force blank, $1D level). (The menu's two fades are the world's own objects:
  // C2/2EC1 -> class $20A2, C2/2EC4 -> class $2105, world.c obFade.)
  OwFrameAsk ask = { .W = owWideW, .H = fieldTallWorldOn(fm) ? hostPicH() : CAMH, .ext = CtSettingsGet()->sceneAdjust && fm->wd.extOn, .land = owLandCmpOn(),
                     .scripted = fm->owGaugePh == 0 && fm->owMapPh == 0, .level = (owIni & 0x80) ? 0 : (owIni & 0x0F) };
  if (fm->fadeBri < ask.level) ask.level = fm->fadeBri;
  ask.kind = fm->owGaugePh == 3 || fm->owGaugePh == 4 ? CT_WORLD_GAUGE : fm->owMapPh == 3 || fm->owMapPh == 4 ? CT_WORLD_MAP
           : fm->owGaugePh == 2 || fm->owGaugePh == 5 || fm->owMapPh == 2 || fm->owMapPh == 5 ? CT_WORLD_OFF : CT_WORLD_LAND;
  owFrameFill(&g_owFrame, &fm->wd, &g_frameWin, &ask);   // the overworld's frame (frame.h CtFrameWorld): after the pass, once
  const CtFrameWorld* fr = &g_owFrame;
  owLandCmpFrame(fm, fr);
  owFigCmpFrame(fm, &fr->figs, fr->level > 0);
  owWipeRowsFill(&g_frameWin, fr);
  owCurtainFill(&g_frameWin, fm->wd.wram, &fr->lines);
  owLeadPoseFrame(&fm->wd);
  CtMotFrame* owMot = &g_motBuf[g_motIdx];
  CtMotBegin(owMot, owWideW); g_motViewX = owWideX;
  { const CtWorldCam* cs = fm->wd.haveShow ? &fm->wd.camShow : &fm->wd.cam;
    owMot->scene = 0x10000 | CtWramSys(fieldWram())[0x100]; owMot->camX = cs->bg1h; owMot->camY = cs->bg1v;
    owMot->o2x = cs->bg2h - cs->bg1h; owMot->o2y = cs->bg2v - cs->bg1v;
    owMot->o3x = cs->bg3h - cs->bg1h; owMot->o3y = cs->bg3v - cs->bg1v; owMot->bg3X = cs->bg3h; owMot->bg3Y = cs->bg3v;
    OwNat* nat = &g_owNat[g_motIdx];                 // (what the native frames between draw this frame from)
    nat->n = 0; nat->world = fr; nat->view = fr->view[owWideW > CAMW ? CT_WORLD_VIEW_WIDE : CT_WORLD_VIEW_SNES];
    if (owWideW > CAMW) {
      g_mot = owMot; g_owNatRec = nat; worldComposeAt(g_wfb, fr, &nat->view); g_mot = NULL; g_owNatRec = NULL;
      memcpy(g_motPic, g_wfb, (size_t)owWideW * CAMH * 3);
    } }
  if (owWideW == CAMW) { g_mot = owMot; g_owNatRec = &g_owNat[g_motIdx]; }
  CtWorldTraceEnd(fm->wd.wram);                       // (CT_OWVEHTRACE: the frame as it ends, the main thread included)
  worldComposeAt(fb, fr, &fr->view[CT_WORLD_VIEW_SNES]);
  // A picture that is not the walkable world's: one screen wide, so the widescreen's sides are black (as the extra lines
  // are, fieldTallWorldOn), and no frames between -- what they would be drawn from is the world under it.
  const int owOwnPic = fr->kind != CT_WORLD_LAND;
  if (owOwnPic && owWideW > CAMW) memset(g_wfb, 0, (size_t)owWideW * CAMH * 3);
  if (fr->kind == CT_WORLD_GAUGE) worldComposeGauge(fb, fr);   // the time gauge's own picture (mode 7)
  else if (fr->kind == CT_WORLD_MAP) worldComposeMap(fb, fr);  // the world map's (mode 7)
  else if (fr->kind == CT_WORLD_OFF) {               // the NMI-off stretches: black ($1C = 80)
    static int said = 0;
    if (!said) { said = 1; printf("owgauge: the NMI-off stretches draw black\n"); }
    memset(fb, 0, (size_t)CAMW * CAMH * 3);
  }
  g_mot = NULL; g_owNatRec = NULL;
  if (owWideW == CAMW) memcpy(g_motPic, fb, (size_t)CAMW * CAMH * 3);
  owMot->valid = fm->wd.wram != NULL && !owLoading && !owOwnPic;
  if (owMot->valid && hostBetween(pr)) owMot->owNative = &g_owNat[g_motIdx];
  // ---- The era placard (disasm/notes/ow_era_placard.md) ----
  // An ordinary ambient-VM object (class $0F63, attr $31) at (8,192) in screen space whose per-world script does `op
  // 0x30 <era id>`; op 0x30 indexes $C3:E000, whose entry points at a one-op `04 <descriptor> 00` anim script, the
  // piece list. The port reads the id out of the object's anim pointer, through the ROM's table.
  {
    g_placardEra = -1; g_placardX = g_placardW = g_placardPx = 0;   // per frame, not sticky: the
                                   // placard is re-earned from the draw list on every single frame
    for (int b = OWOBJ_BASE; b < OWOBJ_END; b += OWOBJ_STRIDE) {
      const uint8_t* B = fm->wd.wram + b;
      if ((B[0] | (B[1] << 8)) != OWOBJ_CLASS_VM || B[OWOBJ_ATTR] != 0x31) continue;
      int ptr = B[OWOBJ_ANIM] | (B[OWOBJ_ANIM + 1] << 8);
      if (!ptr || B[OWOBJ_ANIMBK] != 0xC3) continue;
      int era = CtWorldAnimIdForPtr(ptr, 0x75, 0x7B);   // pointer -> era id through the ROM's own
                                                        // $C3:E000 table (world.c owns the blob)
      if (era < 0) continue;                         // some other animated object, not a placard
      int row = -1;
      for (int k = 0; k < CT_PLACARD_N; k++) if (ctPlacardEra[k][0] == era) { row = k; break; }
      if (row < 0) break;                            // id $77 (world 2's era): never observed, so there
                                                     // are no pixels for it, and nothing is drawn rather
                                                     // than invented (ow_era_placard.md, open).
      if (getenv("CT_PLACARDDBG")) fprintf(stderr, "[placard] f%d blk=$%04X ptr=$%04X era=$%02X row=%d x0=%d w=%d | $1BAD=%02X $1BF7=%02X $1BA6=%02X pc=$%04X shown=%d\n", fm->frameNo, b, ptr, era, row, ctPlacardEra[row][1], ctPlacardEra[row][2], fm->wd.wram[WR_STORY_FLAGS + 6], fm->wd.wram[WR_PLACARD_COUNTER], fm->wd.wram[WR_STORYLINE], B[OWOBJ_PC] | (B[OWOBJ_PC + 1] << 8), CtWorldObjShown(b));
      // The show gate is the placard script's counter, not the anim pointer: the script (world 0, $7F:0699; world 1's
      // at $06DF) takes its show arm (`39 01`, with the C2/0E1D tick) only once $1BF7 >= $78, its hide arm INCs $1BF7,
      // and C2/36E7 zeroes it on every player move. Only the show arm enqueues the object onto the draw list (C2/0B53).
      // ow_placard_draw_list.md.
      if (!CtWorldObjShown(b)) continue;
      // Geometry from the ROM: the span the descriptor's piece list covers, from the object's own X ($0008 = 8, screen
      // space); every shipped piece has dY = 0, and the left edge is clamped as the PPU clips it (a piece at dX -12
      // starts at screen -4). The baked row carries the same numbers and is checked against these below.
      int lo = 9999, hi = -9999, np = 0, pdx, pdy, pnm, pfl;
      for (int q2 = 0; q2 < 8; q2++) {
        int n = CtWorldAnimPiece(B, q2, &pdx, &pdy, &pnm, &pfl);
        if (n <= 0 || q2 >= n) { np = n > 0 ? n : 0; break; }
        if (pdx < lo) lo = pdx;
        if (pdx + 16 > hi) hi = pdx + 16;
      }
      if (np < 1 || lo > hi) break;
      int base = B[OWOBJ_XPOS] | (B[OWOBJ_XPOS + 1] << 8);   // the op-0x2C teleport target, screen space
      int px0 = base + lo, pw;
      if (px0 < 0) { pw = base + hi; px0 = 0; } else pw = hi - lo;
      if (px0 != ctPlacardEra[row][1] || pw != ctPlacardEra[row][2]) break;   // bake vs ROM disagree
      g_placardEra = era; g_placardX = px0; g_placardW = pw; g_placardPx = 0;
      // The placard is an OBJ like any other: worldCompose's OBJ layer draws it from the OAM C2/0CEA built, out of
      // the VRAM the world loader filled, inside the priority stack, for every era id ($77 included). The baked strip's
      // pixels are counted, not drawn, so the geometry check above covers it.
      for (int j = 0; j < CT_PLACARD_H; j++)
        for (int i = 0; i < pw; i++) {
          const unsigned char* q = ctPlacardPx[row] + (size_t)(j * CT_PLACARD_MAXW + i) * 4;
          if (q[3]) g_placardPx++;
        }
      break;
    }
    { int shown = g_placardEra >= 0;                 // the draw list's verdict for THIS frame
      uint8_t cur = fm->wd.wram ? fm->wd.wram[WR_PLACARD_COUNTER] : 0;   // the counter the placard's own script gates on
      if (g_placardFirstShown < 0) g_placardFirstShown = shown;
      else if (shown != g_placardPrevShown && g_placardFlipN < 8) {
        g_placardFlipF[g_placardFlipN] = fm->frameNo; g_placardFlipTo[g_placardFlipN++] = (uint8_t)shown;
        if (shown && g_placardShowAt < 0) g_placardShowAt = cur;   // must be the op-0x4C operand, $78
      }
      g_placardPrevShown = shown; }
    // The place name is the banner object's own (class $5628, world.c obNameBanner: $1B58's string from $C6:F400 through
    // vwf.c into $7E:8621, the NMI's queue to VRAM $1E00/$1F00, its frame on the draw list) -- an OBJ like the placard.
  }
  { const char* os = dbg.owIdleShot;             // headless idle-fidget capture (pre-fire + the fidget poses)
    if (os && fm->worldTest) {
      if (dbg.owDbg && fm->wd.wram) { int lb2 = CtWorldLeadBlock(fm->wd.wram);
        fprintf(stderr, "owidle f%d $02B1=%02X lead=%04X +0B=%02X%02X +0E=%02X +28=%02X\n", fm->worldTick, fm->wd.wram[WR_IDLE_COUNTER], lb2,
                fm->wd.wram[lb2 + 0x0C], fm->wd.wram[lb2 + 0x0B], fm->wd.wram[lb2 + 0x0E], fm->wd.wram[lb2 + 0x28]); }
      int marks[6] = { 200, 244, 252, 260, 268, 276 };
      for (int mi = 0; mi < 6; mi++) if (fm->worldTick == marks[mi]) {
        char bp[512]; snprintf(bp, sizeof bp, "%s.t%d.raw", os, fm->worldTick);
        FILE* fp = fopen(bp, "wb");
        if (fp) { uint32_t w2 = CAMW, h2 = CAMH; fwrite(&w2, 4, 1, fp); fwrite(&h2, 4, 1, fp); fwrite(fb, (size_t)CAMW * CAMH * 3, 1, fp); fclose(fp); }
      }
    } }
  if (fm->worldTest && fm->worldTick == 30 && fm->shot) {   // capture mid-walk (birds in view)
    char bp[512]; snprintf(bp, sizeof(bp), "%s.birds.raw", fm->shot);
    FILE* fp = fopen(bp, "wb");
    if (fp) { uint32_t w2 = CAMW, h2 = CAMH; fwrite(&w2, 4, 1, fp); fwrite(&h2, 4, 1, fp); fwrite(fb, (size_t)CAMW * CAMH * 3, 1, fp); fclose(fp); }
  }
  if (fm->worldTest && fm->worldTick == 100 && fm->shot) {  // capture the name banner while ON the door
    char bp[512]; snprintf(bp, sizeof(bp), "%s.banner.raw", fm->shot);
    FILE* fp = fopen(bp, "wb");
    if (fp) { uint32_t w2 = CAMW, h2 = CAMH; fwrite(&w2, 4, 1, fp); fwrite(&h2, 4, 1, fp); fwrite(fb, (size_t)CAMW * CAMH * 3, 1, fp); fclose(fp); }
  }
  // The frame's screen part (frame.h CtFrameScreen): the overworld's level as drawn, one stage, no blank lines.
  g_frameScreen = (CtFrameScreen){ .level = fr->level, .levelOver = 15, .over = 0, .blankFrom = CAMH, .motLevel = fr->level };
  const CtFrameScreen* scr = &g_frameScreen;
  if (scr->level < 15) {
    if (scr->level <= 0) memset(fb, 0, (size_t)CAMW * CAMH * 3);
    else for (size_t i = 0; i < (size_t)CAMW * CAMH * 3; i++) fb[i] = (uint8_t)(fb[i] * scr->level / 15);
  }
  presentShot(fb, CAMW, CAMH, fm->frameNo, (CtWramSys(fieldWram())[0x100] | (CtWramSys(fieldWram())[0x101] << 8)), "ow");
  // CT_OWDUMP=<path> + CT_OWDUMP_AT=<frame> (or <a>-<b>: every frame, each to <path>_f<frame>): the world's own state
  // at that presented frame -- 128 KB wram, 64 KB vram, both 64x32 streamed tilemaps and the eight scroll words ($20
  // $22 $26 $28 $24 $2A order) -- to set beside an oracle --peek. (CT_DUMPWRAM reads the field's view, where the world
  // tables are 0.)
  { static const char* od = (const char*)1; static int odAt, odTo;
    if (od == (const char*)1) { od = getenv("CT_OWDUMP"); const char* at = getenv("CT_OWDUMP_AT");
                                odAt = at ? atoi(at) : -1; odTo = odAt;
                                if (at && strchr(at, '-')) odTo = atoi(strchr(at, '-') + 1); }
    if (od && fm->frameNo >= odAt && fm->frameNo <= odTo && fm->wd.wram && fm->wd.vram) {
      char odPath[600];
      if (odTo != odAt) snprintf(odPath, sizeof odPath, "%s_f%d", od, fm->frameNo); else snprintf(odPath, sizeof odPath, "%s", od);
      FILE* df = fopen(odPath, "wb");
      if (df) { uint16_t cw[6] = { fm->wd.cam.bg1h, fm->wd.cam.bg2h, fm->wd.cam.bg1v, fm->wd.cam.bg2v, fm->wd.cam.bg3h, fm->wd.cam.bg3v };
                fwrite(fm->wd.wram, 1, 0x20000, df); fwrite(fm->wd.vram, 1, 0x10000, df);
                fwrite(fm->wd.stm.tilemap, sizeof(fm->wd.stm.tilemap[0][0]), sizeof(fm->wd.stm.tilemap) / sizeof(fm->wd.stm.tilemap[0][0]), df);
                fwrite(cw, sizeof cw[0], 6, df); fclose(df);
                printf("owdump: f%d -> %s (tilemap words %u)\n", fm->frameNo, odPath, (unsigned)(sizeof(fm->wd.stm.tilemap) / sizeof(fm->wd.stm.tilemap[0][0]))); } } }
  // CT_DUMPWRAM + CT_DUMPWRAM_AT on a world frame: the world's own 128 KB (the field's view has the world's
  // tables at 0 and a stale story/bag), the image tools/playthrough_triage.py grades a leg's end by.
  if (fm->wd.wram && getenv("CT_DUMPWRAM") && getenv("CT_DUMPWRAM_AT") && fm->frameNo == fieldDumpAt(fm->frameNo)) {
    FILE* wf = fopen(getenv("CT_DUMPWRAM"), "wb");
    if (wf) { fwrite(fm->wd.wram, 1, 0x20000, wf); fclose(wf); fprintf(stderr, "[dumpwram@f%d world] wrote\n", fm->frameNo); } }
  { const uint8_t* shown = fb; int shownW = CAMW;
    if (owWideW > CAMW) {                        // the widescreen's sides around the finished view
      fieldWideAssemble(g_wide, g_wfb, fb, owWideW, owWideX, owWideX, scr, owMot, &g_frameWin);
      shown = g_wide; shownW = owWideW;
    }
    if (owMot->valid) CtMotSettle(owMot, g_motPic, shown, scr->motLevel);
    if (shownW == hostWideW()) g_tallNext = fieldTallWorldRows(fr, shown);   // (R6)
    hostPresentMot(pr, shown, shownW, owMot->valid); }
  if (!fm->selftest && !g_noPace) hostPace();       // the host clock (top of file): frame k due at T0 + k/60 s
  if ((fm->menuPhase == 1 || fm->menuPhase == 3) && !fm->owMainStall) {   // the overworld's own menu clock: the NMIs of its two waits
    fm->menuT++;                                     // (C2/252F / C2/257F `LDX #0011`; 0 = the frame before the first)
    if (fm->menuT >= 17 && fm->menuPhase == 1 && fm->menuOwStashT != 0) {   // C2/2535 / C2/2E23: the stash's black frames
      if (fm->menuOwStashT < 0) {
        long cyc = 0; for (int k = 0; k < 6; k++) cyc += (long)kOwStash[k].len * 46;
        fm->menuOwStashT = (int)(cyc / CT_LOAD_FRAME_CYCLES) + 1;   // (+1: this frame, the fade's last)
      }
      fm->menuOwStashT--;
    }
    if (fm->menuT >= (fm->menuPhase == 3 ? 18 : 17) && !(fm->menuPhase == 1 && fm->menuOwStashT > 0)) {
      fm->menuOwStashT = -1;
      if (fm->menuPhase == 1) {                      // black -> the mode-3 shell comes up (C2/8000)
        fm->menuPhase = 2; fm->menuT = 0; fm->menuSprBuiltAtP = 0;
        fm->menuShellF = -1; fm->menuBri = 0; fm->menuRngCur = 0;  // the same shell (see menuShellF); -1: the
                                                 // menu block below advances it this frame (the field's switch
                                                 // runs after that increment), so C = this frame = 0 there too
        fm->menuShellS0 = 16;                                   // (the overworld's stretch is its own: not priced here)
        // (the exchange's build always yields twice, C2/CA2D and C2/CA33: the ribbon's tab is the X menu's own)
        fm->menuShellP = 16 + (!fm->menuExchOn && (fm->menuOpt == 2 || fm->menuOpt == 3) ? 1 : 2);
        mSave.valid = 0;                         // C0/011B is field-only: there are no PC objects to
                                                 // restore out here, and a stale save from an earlier
                                                 // field open must never be replayed on the way out.
        { size_t o = 0; for (int k = 0; k < 6; k++) {   // C2/2E23, before C2/2552 `JSL $C2:8000`
            memcpy(fm->menuStash + o, s7 + kOwStash[k].at, kOwStash[k].len); o += kOwStash[k].len; }
          fm->menuStashOw = 1; }
        // (C2/8133 / C2/8139 run inside the shell, at C+15 -- the shared menu block)
        menuShellPrelude(s7, "menu");            // C2/8068 JSR C2/8096 -- the same five-command
                                                 // prelude the field open posts (one C2/8000).
      } else {                                   // the fade-in is done (C2/2585 stored `$027C` = 1 above, after its pass)
        fm->menuPhase = 0; fm->menuT = 0;
        if (fm->menuExchOn) fieldMenuExchDone(fm);   // ($027C = 9's visit: the next X opens mode 1)
      }
    }
  }
  fieldSoftReset(fm, 0);                             // C2/031B's latch met C2/851B's combo this frame
  fieldLockGrade(fm->frameNo);                       // same close-the-window grading as the field path
  fieldByteWatch(fm->frameNo); fm->frameNo++; g_sndTraceFrame = g_ctAudioTraceFrame = fm->frameNo;
  if (fm->worldTest && fm->wtStage == 3) {               // returned to the overworld: the loop is closed
    // CtAnimDrawPass bails after 128 links rather than hang on a malformed $0E81 chain. Reporting how often it
    // did shows the guard is not hiding a broken draw list (the !inWorld gate keeps the overworld off $0E00).
    extern int gCtDrawRunaway;   // src/move.h -- field.c does not include it, so declare it here
    printf("worldtest: draw-pass runaway trips: %d (0 = the $0E00 draw list stayed well-formed)\n", gCtDrawRunaway);
    printf("worldtest: PASS -- house -> overworld -> Truce market -> overworld; player (%d,%d) cam (%d,%d)\n",
           fm->wd.mv.posX, fm->wd.mv.posY, fm->wd.cam.bg1h, fm->wd.cam.bg1v);
    if (fm->shot) { FILE* fp = fopen(fm->shot, "wb"); if (fp) { uint32_t w2 = CAMW, h2 = CAMH; fwrite(&w2, 4, 1, fp); fwrite(&h2, 4, 1, fp); fwrite(fb, (size_t)CAMW * CAMH * 3, 1, fp); fclose(fp); } }
    fm->running = 0;
  }
  if (fm->worldTest && fm->frameNo > 1200) { printf("worldtest: FAIL (timeout at stage %d)\n", fm->wtStage); fm->running = 0; }
  if (fm->ngIntro && fm->selftest && fm->shot && fm->worldTick == (dbg.panShot ? atoi(dbg.panShot) : 800)) {  // mid-pan verification shot (CT_PANSHOT=N)
    char mp[600]; snprintf(mp, sizeof mp, "%s.pan.raw", fm->shot);
    FILE* fp = fopen(mp, "wb"); if (fp) { uint32_t w2 = CAMW, h2 = CAMH; fwrite(&w2, 4, 1, fp); fwrite(&h2, 4, 1, fp); fwrite(fb, (size_t)CAMW * CAMH * 3, 1, fp); fclose(fp); }
    printf("ngintro: mid-pan render at worldTick %d, cam(%d,%d) bg3(%d,%d)\n", fm->worldTick, fm->wd.cam.bg1h, fm->wd.cam.bg1v, fm->wd.cam.bg3h, fm->wd.cam.bg3v);
  }
  if (fm->ngIntro && dbg.bg3Dbg && (fm->ngIntroT % 256) == 1)   // debug: confirm the cloud layer scrolls
    fprintf(stderr, "  pan f%d cam(%d,%d) bg3(%d,%d)\n", fm->ngIntroT, fm->wd.cam.bg1h, fm->wd.cam.bg1v, fm->wd.cam.bg3h, fm->wd.cam.bg3v);
  if (fm->selftest && !fm->worldTest && !fm->ngIntro && fm->frameNo >= fm->selftestFrames) {  // interactive overworld selftest: capture
    if (fm->shot) { FILE* fp = fopen(fm->shot, "wb"); if (fp) { uint32_t w = CAMW, h = CAMH; fwrite(&w, 4, 1, fp); fwrite(&h, 4, 1, fp); fwrite(fb, (size_t)CAMW * CAMH * 3, 1, fp); fclose(fp); } }
    // cgadsub + a whole-frame fnv: the world colour math is per-world state ($0046, blob fmt 5). menu/$027C: the byte
    // the menu poll gates on (C2/356A) and C2/2585 restores to 1 after the menu. Fields are appended, never inserted,
    // so the older `selftest-ow: world 0 ...` substring checks keep matching. The era placard is named, not hashed: the
    // era id, where the descriptor put it, how many pixels it plotted.
    printf("selftest-ow-placard: era=$%02X x=%d w=%d px=%d\n", g_placardEra & 0xFF, g_placardX, g_placardW, g_placardPx);
    // The gate itself: `start` is the placard state on the first composed frame and every `fN=` is
    // a transition, so a drive that walks and then stands still prints the whole mechanism: the
    // placard goes away on the step that zeroes $1BF7 (C2/36E7) and comes back once the script
    // leaves its `38 01` arm for `39 01` and the op-4 enqueue (C2/0B53) puts it back on the list.
    { printf("selftest-ow-placard-gate: start=%s flips:", g_placardFirstShown > 0 ? "show" : "hide");
      for (int k = 0; k < g_placardFlipN; k++) printf(" f%d=%s", g_placardFlipF[k], g_placardFlipTo[k] ? "show" : "hide");
      if (g_placardShowAt >= 0) printf(" showAt$1BF7=$%02X", g_placardShowAt);
      printf("%s\n", g_placardFlipN ? "" : " none"); }
    printf("selftest-ow: world %d cam(%d,%d) mover(%d,%d) f%d cgadsub=%02X fnv32=%08X menu=%d $027C=%02X\n",
           fm->wd.world, fm->wd.cam.bg1h, fm->wd.cam.bg1v, fm->wd.mv.posX, fm->wd.mv.posY, fm->frameNo,
           fm->wd.wram ? fm->wd.wram[WR_CGADSUB_SHADOW] : 0, ctFnv32(fb, (size_t)CAMW * CAMH * 3),
           fm->menuPhase, fm->wd.wram ? fm->wd.wram[MR_WORLD_LOOP_STATE] : 0);
    { printf("selftest-ow-anim: lead block %04X, visible pose flips:", fm->wd.wram ? CtWorldLeadBlock(fm->wd.wram) : -1);
      for (int k = 0; k < fm->wd.owFlipN; k++) printf(" f%d=%04X", fm->wd.owFlipF[k], fm->wd.owFlipD[k] & 0xFFFF);
      printf("\n"); }
    fm->running = 0;                                                          // + exit (as the field path does; else it loops forever)
  }
}

// fieldWorldFrame's pass while no load holds the overworld (`!owLoading`): moved out unchanged (D8).
// The world's own sub-programs cut short by the machine's reset (C0/FF00): the world map (C2/258D), the time gauge (C2/261D), the
// exit's fade (C2/2452), a post's JSL. The next world starts in its free roam, with none of their waits or stashes left.
void fieldWorldAbandon(FieldMain* fm) {
  fm->owMapPh = 0; fm->owMapT = 0; fm->owMapEarly = 0;
  fm->owGaugePh = 0; fm->owGaugeT = 0; fm->owGaugeN = 0; fm->owGaugeEarly = 0; fm->owGaugeTrip = 0;
  fm->owExitWait = 0; fm->owExitOff = 0; fm->owExit3Pend = 0;
  fm->owMainStall = 0; fm->owMainBusy = 0; fm->owPassHold = 0; fm->owPassResume = 0;
}

void fieldWorldPassFrame(FieldMain* fm, int owLoading, int owResumeFrame) {
if (!owResumeFrame) {
fieldPokeList(fm->frameNo);                        // (a test hook: CT_POKEWRAM_LIST)
fieldPadNmi(fm->padSerial);                        // C2/031B's pad latch: after the compare, before the world's tick
CtMenuClockTick(CtWramSys(fieldWram()));       // ...and its third routine, C2/85AE, the play clock (see the field's)
}
int wUp = 0, wDown = 0, wLeft = 0, wRight = 0;
// The pad is read by the lead's handler alone, and only in free roam: C2/3567 `LDA $027C / CMP #01 / BNE C2/35E0`
// (the tick only) guards both the d-pad and the A that enters a location (C2/35E5), and the handler is the
// class-$3404 block the bootstrap spawns on its interactive branch. A cutscene world (the ferry, the attract's
// flyover) has neither, so nothing reads the pad.
int owPad = fm->wd.wram && (owBootstrapObjects() ? CtWorldHasLead(fm->wd.wram) : 1) && fm->wd.wram[MR_WORLD_LOOP_STATE] == 1;
// (--worldtest's walk is timed from the first frame the pad is read -- the bootstrap spawns the lead and its `13 7C 02
//  01` opens free roam some frames after the entry, and a drive keyed on the entry pressed into nothing)
static int wtPad0 = -1;
if (fm->worldTick == 0) wtPad0 = -1;
if (owPad && wtPad0 < 0) wtPad0 = fm->worldTick;
int wtT = wtPad0 < 0 ? -1 : fm->worldTick - wtPad0;
if (fm->worldTest && dbg.owIdleShot) {
  // headless idle-fidget test: enter the OW then stand still; the $02B1 timer fires at 240.
} else if (fm->worldTest) {                          // scripted: spawn -> the Truce-market door, then enter
  if (wtT < 0) {}
  else if (wtT < 72) wLeft = 1;
  else if (wtT < 80) wDown = 1;
  else if (wtT < 88) wLeft = 1;
  if (wtT >= 110 && wtT < 118 && fm->wd.wram) fm->wd.wram[BR_JOYPAD_HELD_WORD] |= 0x80;   // A held, as the pad latch would leave it (C2/3572 reads the level)
} else if (fm->wd.wram) {                               // $F9, the latched directions (C2/3593-35AB)
  const uint8_t f9 = fm->wd.wram[BR_JOYPAD_HELD_WORD + 1];
  wUp = (f9 & 0x08) != 0; wDown = (f9 & 0x04) != 0; wLeft = (f9 & 0x02) != 0; wRight = (f9 & 0x01) != 0;
}
// The lead's visit (owLeadSlotVisit, called in its slot of the pass) takes the iteration's pad as latched and the
// host's states as they stand; a resumed pass keeps the pad its first half latched.
g_owLead.wd = &fm->wd; g_owLead.eventModule = &fm->owEventModule; g_owLead.vehicleModule = &fm->owVehicleModule;
if (!owResumeFrame) { g_owLead.up = wUp; g_owLead.down = wDown; g_owLead.left = wLeft; g_owLead.right = wRight; }
g_owLead.fade = fm->fade != 0; g_owLead.menuPhase = fm->menuPhase != 0; g_owLead.exitWait = fm->owExitWait != 0;
g_owLead.hostRan = 0; g_owLead.enterReq = 0; g_owLead.gate = 0; g_owLead.enterOk = (fm->owEnterCd == 0);
if (fm->fade || !owPad || fm->menuPhase || fm->owExitWait || fm->owExit3Pend) { wUp = wDown = wLeft = wRight = 0; }   // frozen during a scene-transition
                                            // fade, and under the menu's two fades: C2/356C
                                            // `$027C != 1 -> JSR C2/0E1D / CLC / RTS` = anim only, no input.
                                            // The ambient object VM, camera and streamer below keep running,
                                            // as in the 17-frame window.
// The era indicator hides while walking and re-surfaces after the player has been still ~84
// frames (oracle: walk then idle N -> the "1000 A.D." box returns at N~84). Reset on any input.
static int owIdle = 0;
owIdle = (wUp | wDown | wLeft | wRight) ? 0 : owIdle + 1;
// (the idle-fidget timer $02B1 and the fidget itself live where the ROM keeps them: the lead
//  block's anim sub-VM, installed and ticked by CtWorldLeadAnimFrame below)
// The NMI's VRAM queue (C2/0405): what the objects' anim op 6 queued last frame lands in VRAM before this one's pass.
if (owResumeFrame) { wUp = wDown = wLeft = wRight = 0; }   // the resumed pass reads no pad (see owPassResume)
CtWorldSetVram(fm->wd.vram);
if (!owResumeFrame) CtWorldNmiVramQueue(fm->wd.wram, fm->wd.vram);
// C2/032B `JSR C2/0C4D`: the draw list is emptied before the whole object pass -- the lead block's tick below
// is part of that pass and enqueues too. (A resumed pass keeps what its first half enqueued.)
if (!owResumeFrame) CtWorldDrawListReset(fm->wd.wram);
if (owResumeFrame) {
  // the rest of a suspended pass: the blocks before the suspension already ran in its first half
} else if (fm->ngIntro) {                           // new-game 1000 A.D. intro pan: no player mover, no input.
  g_owNoMarker = 1;
  // The cutscene's own scripts move the camera (the C2/066C / C2/0568 steppers, op 0x32, world.c obScroll) and ask
  // for loc $10F at the pan's frame 1533 (C2/1100: `$0100 = 010F` C2:1150, `$027C = 02` C2:1163), the frame
  // NG_PAN_END names. This branch does the NMI's part: CtWorldStreamFrame flushes the staged columns/rows and runs
  // the BG3 tick (C2/75C3).
  CtWorldStreamFrame(&fm->wd.stm, &fm->wd.cam, fm->wd.wram, 0, 0);
  if (++fm->ngIntroT >= NG_PAN_END && !fm->fade && !owBootstrapObjects()) {   // pan complete -> loc 271 (the snapshot path)
    fm->ngIntro = 0;                                 // (oracle: 496->271 auto @f1533). 271 plays the 3-page "Crono...
    // Note: g_owNoMarker stays 1 here. The ROM suppresses the era OBJ whenever the overworld is in cutscene mode
    // ($027C=0), which includes the post-pan fade-out to loc 271, not just the pan. It is cleared on the next
    // interactive overworld entry.
    fm->pendKind = 1; fm->pendDest = 271; fm->pendX = 31 * 16 + 8; fm->pendY = (31 * 256 + 0xFF) / 16.0; fm->pendTileX = fm->pendTileY = 31; fm->pendFac = 1;  // Crono! Good morning,
    // ^ lead PC parked off-screen (tile 31,31 = the direct --scene 271 default; cam stays 0,31) so 271
    //   renders black + textbox only -- the ROM's 271 has no visible PC (obj10 is sprite-less). (8,8 = on-screen.)
    fm->pendHasFlags = fm->haveFlagsBuf; if (fm->haveFlagsBuf) memcpy(fm->pendFlags, fm->flagsBuf, 0x200);   // Crono!" text (str 0x05,
    fm->fade = 1;                                    // gated storyline<3) over a black screen, then self-routes to
    if (fm->selftest) printf("ngintro: pan complete (%d f) -> loc 271 (wake-up intro)\n", NG_PAN_END);  // loc 2 (op-0xE0).
  }
} else if (fm->wd.wram && (fm->wd.wram[WR_EVENT_MODE] != 0 || fm->wd.wram[WR_EVENT_MODE_SEEN] != 0) && fm->wd.wram[WR_LEAD_MODULE] == 0
           && (owBootstrapObjects() ? CtWorldHasLead(fm->wd.wram) : 1)) {
  // An event cell's script ($0280 = 1, world.c obEntryScan): the lead walks its sub-script in its own slot of the pass
  // (C2:345D's second row), and the frame it ends, C2/34F8 there too. The host only flushes what the steppers staged.
  CtWorldStreamFrame(&fm->wd.stm, &fm->wd.cam, fm->wd.wram, 0, 0);
  fm->owEventModule = 1;
} else if (fm->wd.wram && fm->wd.wram[WR_LEAD_MODULE] != 0 && (owBootstrapObjects() ? CtWorldHasLead(fm->wd.wram) : 1)) {
  // A vehicle's module ($027E 2-5: boarding, riding, stepping out). The lead's handler is then the ROM's own and runs in
  // its slot of the object pass (world.c obLeadModule); so does the Epoch, which scrolls the camera itself (C2/4675).
  // What the host does here is the NMI's half: flush what the steppers staged.
  CtWorldStreamFrame(&fm->wd.stm, &fm->wd.cam, fm->wd.wram, 0, 0);
  fm->owVehicleModule = 1;
} else if (fm->wd.wram && CtWorldHasLead(fm->wd.wram)) {
  // Free roam with a lead block: its visit is the pass's, in its slot (owLeadSlotVisit) -- the mover, the camera
  // apply, the pose machine, the trail ring. Here, the NMI's half: flush what the steppers staged.
  CtWorldStreamNmi(&fm->wd.stm);
} else {
  int wdx = 0, wdy = 0;
  // (No lead block: a cutscene world, the frame before the bootstrap spawns the lead, or a replayed snapshot.)
  // Stepping out of a vehicle: the frame `$027E` comes back to 0 the lead's phase is 0 (C2/34AD, and C2/340E's
  // compare against `$027F`), so its handler runs the init C2/34F8 from the spot C2/34AD left in `$0283` / `$0285`;
  // the host's mover, that handler's module 0, restarts there at rest.
  if (fm->owEventModule && fm->wd.wram) {              // ...and after an event the mover restarts where its script left the lead
    fm->owEventModule = 0;
    fm->wd.mv.posX = fm->wd.mv.probeX = (uint16_t)(fm->wd.wram[WR_PARTY_X] | (fm->wd.wram[WR_PARTY_X + 1] << 8));
    fm->wd.mv.posY = fm->wd.mv.probeY = (uint16_t)(fm->wd.wram[WR_PARTY_Y] | (fm->wd.wram[WR_PARTY_Y + 1] << 8));
    fm->wd.mv.velX = fm->wd.mv.velY = 0; fm->wd.mv.phase = 1; fm->wd.mv.moving = 0;
  }
  if (fm->owVehicleModule && fm->wd.wram) {
    fm->owVehicleModule = 0;
    fm->wd.mv.posX = fm->wd.mv.probeX = (uint16_t)(fm->wd.wram[WR_PARTY_X] | (fm->wd.wram[WR_PARTY_X + 1] << 8));
    fm->wd.mv.posY = fm->wd.mv.probeY = (uint16_t)(fm->wd.wram[WR_PARTY_Y] | (fm->wd.wram[WR_PARTY_Y + 1] << 8));
    fm->wd.mv.velX = fm->wd.mv.velY = 0; fm->wd.mv.phase = 1; fm->wd.mv.moving = 0;
    if (owBootstrapObjects() ? CtWorldHasLead(fm->wd.wram) : 1) {
      uint8_t* LB = fm->wd.wram + CtWorldLeadBlock(fm->wd.wram);
      LB[OWOBJ_XPOS] = fm->wd.wram[WR_PARTY_X]; LB[OWOBJ_XPOS + 1] = fm->wd.wram[WR_PARTY_X + 1];
      LB[OWOBJ_YPOS] = fm->wd.wram[WR_PARTY_Y]; LB[OWOBJ_YPOS + 1] = fm->wd.wram[WR_PARTY_Y + 1];
      CtWorldLeadReinit(fm->wd.wram);
    }
  }
  uint8_t ph0 = fm->wd.mv.phase;
  // C2/3567's other arms (disasm/notes/menu2_overworld_entry.md sec. 2.3): on the input frame (phase 1) of free roam
  // the lead reads the held word $00F8: A (0x0080, unless `$1B32` is negative: C2/35E5) first, then X (0x0040 -> `$027C
  // = 5`, C2/35F3), Y (0x0001, storyline >= 0x49 -> `$027C = 9`, C2/3605-3614), Select (0x0004 -> `$027C = 6`, C2/35FC),
  // then the d-pad. The stores branch to the idle path C2/35B3: no step that frame.
  if (ph0 == 1 && fm->wd.wram[MR_WORLD_LOOP_STATE] == 1 && !fm->fade && !fm->menuPhase && !fm->owExitWait) {
    uint16_t f8 = (uint16_t)(fm->wd.wram[BR_JOYPAD_HELD_WORD] | (fm->wd.wram[BR_JOYPAD_HELD_WORD + 1] << 8));
    int aArm = (f8 & 0x0080) && !(fm->wd.entryLatch & 0x8000);     // 3577 BIT #0080 / 35E5 LDA $1B32 / BMI
    // C2/35EA-35F1 `LDA #03 / STA $027C`: the entrance is taken here, on the lead's input frame, with A held in $00F8
    // (the level, not a fresh press). Measured on playthrough leg 105: menu2_overworld_entry.md.
    if (aArm) fm->owEnterReq = 1;
    if (f8 && !aArm) {
      uint8_t to = (f8 & 0x0040) ? 0x05                                              // 357F / 35F3: X, the menu
                 : ((f8 & 0x0001) && CtWramGlb(fieldWram())[0x0000] >= 0x49) ? 0x09   // 3584 / 3607 CMP #49
                 : (f8 & 0x0004) ? 0x06 : 0;                                          // 358E BIT #0004
      if (to) { fm->wd.wram[MR_WORLD_LOOP_STATE] = to; wUp = wDown = wLeft = wRight = 0; }
    }
  }
  CtWorldMoverFrame(&fm->wd.mv, fm->wd.wram, wUp, wDown, wLeft, wRight, &wdx, &wdy);
  CtWorldStreamFrame(&fm->wd.stm, &fm->wd.cam, fm->wd.wram, wdx, wdy);
  // Mirror the camera back into $7E:00E3..$00EA. The ROM keeps the two BGs' tile scrolls there
  // (CtWorldStreamSeed reads them from those cells), and the overworld's object scripts read them too:
  // C2/09C5 takes `$E3,X`/`$E7,X` and scales them by eight, and op $05's return position is
  // `($E5 + $10) % $C0` / `(($E9 + $10) & $7F)` (C2/1100; sequence_table.md 9.12).
  for (int bg = 0; bg < 2; bg++) {
    uint16_t h = fm->wd.stm.e3[bg], v = fm->wd.stm.e7[bg];
    fm->wd.wram[0xE3 + bg * 2] = (uint8_t)h; fm->wd.wram[0xE4 + bg * 2] = (uint8_t)(h >> 8);
    fm->wd.wram[0xE7 + bg * 2] = (uint8_t)v; fm->wd.wram[0xE8 + bg * 2] = (uint8_t)(v >> 8);
  }
  // The lead's animation, in the handler's own order: the press installs the walk id, the blocked
  // press the stand id, an idle frame the stand id (or the fidget at $02B1 == $F0), and every path
  // ends in the C2/0E1D tick. `dir` is the ROM's d-pad priority Up > Down > Left > Right (C2/3593-35B0);
  // a fade / menu / ride is $027C != 1 and only ticks (C2/356A).
  { int dir = wUp ? 0 : wDown ? 1 : wLeft ? 2 : wRight ? 3 : -1;
    if (fm->fade || fm->menuPhase || fm->owExitWait) dir = -2;
    int blocked = (ph0 == 1 && dir >= 0 && fm->wd.mv.phase == 1 && fm->wd.mv.velX == 0 && fm->wd.mv.velY == 0);
    // The lead is an object (the handler C2/3404 of a block the world's bootstrap spawns on its interactive
    // branch), and a scene world spawns none (world.c CtWorldHasLead). With no $3404 block there is neither a
    // position to write nor a pose machine to run; running it anyway would fall back to $0D70, the scene's own
    // script object ($0F63), and tick that a second time a frame.
    if (fm->wd.wram && (owBootstrapObjects() ? CtWorldHasLead(fm->wd.wram) : 1)) {
      // The lead's position lives in its block (+14/+18: C2/0F38 moves them, and the mover seed reads $0D84/$0D88)
      // and that is what C2/0B53 copies into the draw list. This port moves it in CtWorldMover instead, so the
      // block is given the mover's pixel before the tick that enqueues it -- the ROM's C2/3731 order.
      uint8_t* LB = fm->wd.wram + CtWorldLeadBlock(fm->wd.wram);
      LB[OWOBJ_XPOS] = (uint8_t)fm->wd.mv.posX; LB[OWOBJ_XPOS + 1] = (uint8_t)(fm->wd.mv.posX >> 8);
      LB[OWOBJ_YPOS] = (uint8_t)fm->wd.mv.posY; LB[OWOBJ_YPOS + 1] = (uint8_t)(fm->wd.mv.posY >> 8);
      // ...and its phase byte +02 with them: the mover's phase is that byte (1 = the input frame C2/3567, 2 = the
      // step C2/36ED; C2/36EA's INC, C2/3757's return). A lead's block alone -- the fallback $0D70 is another
      // object's. Phase 0, the init, is the block's own in the pass (world.c, the lead's slot).
      if ((LB[0] | (LB[1] << 8)) == 0x3404) LB[2] = (uint8_t)fm->wd.mv.phase;
      g_owLead.hostRan = 1;
      CtWorldLeadAnimFrame(fm->wd.wram, dir, ph0, blocked, fm->wd.pfac);
      // C2/3745-3757: the frame the step arrives (the mover's phase 2 -> 1), the handler pushes the lead's
      // position onto its trail ring -- after its tick (3731), before the followers' blocks read it in the pass.
      if (ph0 == 2 && fm->wd.mv.phase == 1) { CtWorldLeadRingPush(fm->wd.wram); CtWorldLeadArrive(fm->wd.wram); }
      fm->wd.pfac = fm->wd.wram[CtWorldLeadBlock(fm->wd.wram) + 0x28] & 3; }   // the facing IS +28 & 3
  }
  fm->wd.prevPhase = fm->wd.mv.phase;
}
// ---- Feed the music-zone object (C2/2F94) the state it reads, then run the object array ----
// $0283/$0285 mirror the player's world position (they track $0D84/$0D88), written after the mover so the position is
// this frame's. $027C = 0 (C2/2C20, the world load) and 1 (the init script's op $13, C2/12C8) are both inside the
// handler's {0,1,7} gate.
{ uint8_t* wr = fm->wd.wram;
  if (!fm->owVehicleModule && !fm->owEventModule && !CtWorldHasLead(wr)) {   // (a lead block's handler writes them: its visit, a vehicle's module, an event)
  wr[WR_PARTY_X] = (uint8_t)fm->wd.mv.posX; wr[WR_PARTY_X + 1] = (uint8_t)(fm->wd.mv.posX >> 8);
  wr[WR_PARTY_Y] = (uint8_t)fm->wd.mv.posY; wr[WR_PARTY_Y + 1] = (uint8_t)(fm->wd.mv.posY >> 8);
  // ...and C2/3ACB, the other half of that mirror, which the save reads: the mover's five commit arms (C2/34F3, 352D,
  // 3742, 384F, 38EF) store $0283/$0285 and `JSR C2/3ACB`, which writes the position in 8-pixel cells (`LDA $0283 /
  // LSR x3 / STA $0102`, `LDA $0285 / LSR x3 / STA $0103`). $0102/$0103 are in the save record {$0100, bank 00, 16
  // bytes} (menu.c CT_SAVE_RECS); the load's overworld arm is the inverse (`pendWX = rtx * 8`).
  wr[MR_FIELD_LEAD_TILE_X] = (uint8_t)(fm->wd.mv.posX >> 3);
  wr[MR_FIELD_LEAD_TILE_Y] = (uint8_t)(fm->wd.mv.posY >> 3);
  }
  // ...but not $0104: walking writes none on the cartridge (its thirteen C2 writers are all transitions), and it is
  // the arrival byte C2/3533 reads at the lead's init.
  // $027C is the overworld module state (the menu's entry gate, C2/356A CMP #01). Under the bootstrap the world load
  // zeroes it (C2/2C1D) and the world's own script raises it with op $13 (`13 7C 02 01`, the store at C2/12C8); a
  // replayed snapshot would never raise it, so this writes the settled value: 1 = free roam, 0 = cutscene
  // (g_owNoMarker). Not while the menu owns the module (C2/35F3 set it to 5). Both values are inside the music
  // object's {0,1,7} gate (C2/2FDA). overworld.md.
  if (!fm->menuPhase && !owBootstrapObjects()) wr[MR_WORLD_LOOP_STATE] = (uint8_t)(g_owNoMarker ? 0 : 1);
  // The same bridge for the brightness: a replayed snapshot never runs the bootstrap's op 0x29, so nothing would
  // ever light $1C/$1D. It holds the value that fade object settles on (C2/2183: $1D = 0F, $1C = 0).
  if (!fm->menuPhase && !owBootstrapObjects()) { wr[WR_FORCE_BLANK] = 0x00; wr[WR_BRIGHTNESS] = 0x0F; }
  // ($027E is the lead's module -- C2/3404's table -- and the boarding manager $309E moves it: no pin.)
  // The mailbox is not cleared here: the ROM gates the overworld post on $1BEC (C2/0454), which makes a stale $1E00
  // harmless, while a clear would eat a command staged after this frame's service (worldEnterSong).
  { static uint8_t f1c = 0xFF, f1d = 0xFF, fb6 = 0xFF;   // CT_OWFADETRACE: the fade objects' three bytes, on change
    static int ft = -1; if (ft < 0) { const char* e = getenv("CT_OWFADETRACE"); ft = (e && *e) ? 1 : 0; }
    if (ft) { CtWorldAmbientFrame(fm->wd.wram, &fm->wd.cam, &fm->wd.stm);
              if (wr[0x1C] != f1c || wr[0x1D] != f1d || wr[WR_FADE_MUTEX] != fb6) {
                f1c = wr[0x1C]; f1d = wr[0x1D]; fb6 = wr[WR_FADE_MUTEX];
                printf("owfade: f%d $1C=%02X $1D=%02X $1BF6=%02X\n", fm->frameNo, f1c, f1d, fb6); } }
    else
  CtWorldAmbientFrame(fm->wd.wram, &fm->wd.cam, &fm->wd.stm); }      // birds & co: the ambient script VM
  // C2/0184 then C2/0336: this frame's NMI DMAs last frame's shadow to OAM, and only after the object pass is
  // the next one built -- so what is composed below is the copy taken here.
  // A pass its inline JSL suspended (world.c obNative) ends neither its OAM build nor its C2/033B here: they run on the
  // frame the JSL returns, after the rest of the pass -- and that frame takes no new OAM DMA (no NMI began on it).
  { int sn = CtWorldTakePassSuspend(), wasResume = owResumeFrame;
    fm->owPassResume = 0;
    if (sn > 0) { fm->owPassHold = sn - 1; fm->owPassResume = 1; }
    if (!wasResume) owLatchShow(&fm->wd);
    if (sn <= 0) {
  if (fm->owGaugePh == 3 || fm->owGaugePh == 4 || fm->owMapPh == 3 || fm->owMapPh == 4)   // (the gauge's and the map's OBJ: the shadows $22 / $28)
    CtWorldOamBuild(fm->wd.wram, (uint16_t)(wr[0x22] | (wr[0x23] << 8)), (uint16_t)(wr[0x28] | (wr[0x29] << 8)));
  else
  CtWorldOamBuild(fm->wd.wram, fm->wd.cam.bg2h, fm->wd.cam.bg2v);
  wr[0x4C] |= 0x01;                             // C2/033B: the pass is complete, the next NMI may upload
    } }
  // (The menu's fade-out object, C2/23DB -> C2/251E, 2522-2527, is spawned after this pass, at the open: fieldMenuOpenInput.)
  if (fm->menuPhase == 3 && fm->menuT == 0x11) wr[MR_WORLD_LOOP_STATE] = 0x01;             // C2/2585, after the 17th NMI of the way back
  // ...and for the time gauge.
  if (fm->owGaugePh == 0 && wr[MR_WORLD_LOOP_STATE] == 0x08) {                        // C2/261D: the fade object, then 18 NMIs
    CtWorldSpawnVm(wr, 0xC2, 0x2EC1);
    fm->owGaugePh = 1; fm->owGaugeT = 0x12;
  } else if (fm->owGaugePh == 1 && --fm->owGaugeT == 0) {
    // C2/2634-2658, NMI off: the song's stop (`$1E00 = 82`, JSL C7/0004), C2/2E23's stash, C2/6A34 up to its NMI on.
    // Priced as the ROM's (the rule's NMI-off stretch from phase 0): the stash's 0x60F8 bytes at 46 master cycles, then
    // C2/26A8 524,674 and C2/7389 2,248,948 (measured with `--callrom` from the gauge's own state, saves/epoch_re: f28,
    // refresh excluded): 3,915,526 cycles, 11 frames.
    wr[BR_SOUND_CMD] = 0x82; wr[BR_SOUND_CMD + 1] = 0x00; wr[BR_SOUND_CMD + 2] = 0xFF;
    fieldSoundFlush(wr);
    { size_t o = 0; for (int k = 0; k < 6; k++) { memcpy(fm->menuStash + o, wr + kOwStash[k].at, kOwStash[k].len); o += kOwStash[k].len; } }
    CtWorldGaugeEnter(wr, fm->wd.vram);
    long cyc = 0; for (int k = 0; k < 6; k++) cyc += (long)kOwStash[k].len * 46;
    cyc += 524674L + 2248948L;
    fm->owGaugePh = 2; fm->owGaugeT = owNmiOffFrames(cyc, &fm->owGaugeEarly);
    if (getenv("CT_OWGAUGETRACE")) printf("owgauge: f%d load, %ld cycles = %d frame(s)\n", fm->frameNo, cyc, fm->owGaugeT);
  } else if (fm->owGaugePh == 3) {
    // C2/6A96 `LDX #0012 / JSR C2/0454`, then C2/6A9C `JSR C2/046E / LDA $027C / CMP #08`: the first look is after the
    // 19th NMI; once `$027C` has moved, C2/6AA6's fade-out script and 18 NMIs.
    if (++fm->owGaugeN >= 19 && wr[MR_WORLD_LOOP_STATE] != 0x08) { CtWorldGaugeLeave(wr); fm->owGaugePh = 4; fm->owGaugeT = 0x12; }
  } else if (fm->owGaugePh == 4 && --fm->owGaugeT == 0) {
    // C2/6AB4 `$1E = 09`, NMI off; C2/2665 -> C2/2E72 (the six blocks back), C2/03EF; unless the trip set `$7F01F4 & 0A`
    // or `$7F01F5 & 02`, C2/2C93 rebuilds the world: the stash's bytes at 46 cycles, then owRebuildCycles.
    wr[0x1E] = 0x09;
    { size_t o = 0; for (int k = 0; k < 6; k++) { memcpy(wr + kOwStash[k].at, fm->menuStash + o, kOwStash[k].len); o += kOwStash[k].len; } }
    worldUploadQueueEmpty(wr);
    // C2/265E-266C: with `$7F01F4 & 0A` or `$7F01F5 & 02` (the Epoch's trip: $7F01F5 bit 1 is set by the time the gauge
    // returns on another era) the ROM branches to C2/2681 -- no C2/2C93, no C2:2EC4 fade-in, no 0x11 NMIs, no
    // `$027C = 1`: only `LDA #03 / TSB $4C` and the NMI back on, the trip's `$027C = 7` kept for the Epoch's state 6.
    fm->owGaugeTrip = (wr[0x101F4] & 0x0A) || (wr[0x101F5] & 0x02);
    if (fm->haveWorld && !fm->owGaugeTrip) { worldReloadMenuScratch(&fm->assets, &fm->wd); worldReloadVram(&fm->assets, &fm->wd); }
    long cyc = fm->owGaugeTrip ? 0 : (owRebuildCycles(fm->haveWorld ? fm->wd.world : 0) + owBlackOmenCyc(&fm->wd));
    for (int k = 0; k < 6; k++) cyc += (long)kOwStash[k].len * 46;
    fm->owGaugePh = 5; fm->owGaugeT = owNmiOffFrames(cyc, &fm->owGaugeEarly);
    if (getenv("CT_OWGAUGETRACE")) printf("owgauge: f%d return, %ld cycles = %d frame(s)\n", fm->frameNo, cyc, fm->owGaugeT);
  } else if (fm->owGaugePh == 6 && --fm->owGaugeT == 0) {
    wr[MR_WORLD_LOOP_STATE] = 0x01; fm->owGaugePh = 0;                               // C2/26A0 `LDA #01 / STA $027C`
  }
  // ...and for the world map (C2/258D).
  if (fm->owGaugePh == 0 && fm->owMapPh == 0 && wr[MR_WORLD_LOOP_STATE] == 0x06) {        // C2/2591: the mosaic and fade object, 34 NMIs
    CtWorldSpawnVm(wr, 0xC2, 0x2EC7);
    fm->owMapPh = 1; fm->owMapT = 0x22;
  } else if (fm->owMapPh == 1 && --fm->owMapT == 0) {
    // C2/25A4-25CF, NMI off: HDMA off (`$4A = 0`), $0000-00EF and the object array $0B30-1B2F stashed in $7F (MVN),
    // C2/631F up to its NMI on. Priced as the ROM's: the MVNs' 0x10F0 bytes at 46 master cycles, C2/27DE's seven
    // decompressions (owMapLzCycles) and the rest of C2/631F as measured (ow_world_map.md).
    #ifndef CT_OW_631F_REST
    #define CT_OW_631F_REST 20366238L
    #endif
    wr[0x4A] = 0;
    memcpy(owMapStash, wr, 0xF0); memcpy(owMapStash + 0xF0, wr + 0x0B30, 0x1000);
    CtWorldMapEnter(wr, fm->wd.vram);
    long rl0 = 0; const uint8_t* rom0 = CtBattleRom(&rl0);
    long cyc = (long)sizeof owMapStash * 46 + owMapLzCycles(rom0, (size_t)rl0, fm->haveWorld ? fm->wd.world : 0) + CT_OW_631F_REST;
    fm->owMapPh = 2; fm->owMapT = owNmiOffFrames(cyc, &fm->owMapEarly);
    if (getenv("CT_OWGAUGETRACE")) printf("owmap: f%d load, %ld cycles = %d frame(s)\n", fm->frameNo, cyc, fm->owMapT);
  } else if (fm->owMapPh == 3) {
    if (wr[MR_WORLD_LOOP_STATE] != 0x06) { fm->owMapPh = 4; fm->owMapT = 0x11; }          // C2/63BA-63C7: a look after every NMI, then 17
  } else if (fm->owMapPh == 4 && --fm->owMapT == 0) {
    // C2/63CA `$1E = 09`, `$2101 = 60`, NMI and HDMA off; C2/25D2-25F3: the two blocks back, C2/03EF, C2/2C93 (the world
    // rebuilt); C2:2ED0 the way back, `$1B58` -> `INC $1B59`, `TSB $4C #03`, the NMI on. Priced: the MVNs, owRebuildCycles.
    wr[0x1E] = 0x09; wr[0x4A] = 0;
    memcpy(wr, owMapStash, 0xF0); memcpy(wr + 0x0B30, owMapStash + 0xF0, 0x1000);
    worldUploadQueueEmpty(wr);
    if (fm->haveWorld) { worldReloadMenuScratch(&fm->assets, &fm->wd); worldReloadVram(&fm->assets, &fm->wd); }
    CtWorldSpawnVm(wr, 0xC2, 0x2ED0);
    if (wr[WR_PLACE_NAME_ID]) wr[WR_PLACE_NAME_REDRAW]++;
    wr[0x4C] |= 0x03;
    long cyc = (long)sizeof owMapStash * 46 + (owRebuildCycles(fm->haveWorld ? fm->wd.world : 0) + owBlackOmenCyc(&fm->wd));
    fm->owMapPh = 5; fm->owMapT = owNmiOffFrames(cyc, &fm->owMapEarly);
    if (getenv("CT_OWGAUGETRACE")) printf("owmap: f%d return, %ld cycles = %d frame(s)\n", fm->frameNo, cyc, fm->owMapT);
  } else if (fm->owMapPh == 6 && --fm->owMapT == 0) {
    wr[MR_WORLD_LOOP_STATE] = 0x01; fm->owMapPh = 0;                                 // C2/2615 `LDA #01 / STA $027C`
  }
  // (The ambient pass includes the spawner -- natives 754D/7598 + RNG -- and the music object.)
  // One of its opcodes can ask to leave: C2/1100 (object-VM op $05) writes the destination into $0100-$0104 and then
  // `LDA #02 / STA $027C` (how the attract advances; sequence_table.md 9). Polled below, right after the VM ran.
  // A script can also move the camera through $00E3/$00E7 (a plain `13 E3 00 60`, stored at C2/12C8): read back here,
  // on change only and only the tile part.
  if (owBootstrapObjects()) {
    uint16_t sh = (uint16_t)(fm->wd.wram[0xE3] | (fm->wd.wram[0xE4] << 8));
    uint16_t sv = (uint16_t)(fm->wd.wram[0xE7] | (fm->wd.wram[0xE8] << 8));
    if (sh != fm->wd.stm.e3[0] || sv != fm->wd.stm.e7[0]) {
      fm->wd.cam.bg1h = fm->wd.cam.bg2h = (uint16_t)(sh * 8);
      fm->wd.cam.bg1v = fm->wd.cam.bg2v = (uint16_t)(sv * 8);
      CtWorldTilemapBuild(&fm->wd.stm, fm->wd.wram, &fm->wd.cam);   // the whole map moved: rebuild
      printf("ow-script-cam: a script moved the camera to tile (%d,%d)\n", sh, sv);
    }
  }
  { static int ct = -1; if (ct < 0) { const char* e = getenv("CT_OWCAMTRACE"); ct = (e && *e) ? 1 : 0; }
    if (ct) printf("owcam t%d $24=%04X $2A=%04X $20=%04X $26=%04X $E3=%04X $E7=%04X ng=%d f%d loc%03X\n", fm->worldTick, fm->wd.cam.bg3h, fm->wd.cam.bg3v, fm->wd.cam.bg1h, fm->wd.cam.bg1v,
                   fm->wd.wram[0xE3] | (fm->wd.wram[0xE4] << 8), fm->wd.wram[0xE7] | (fm->wd.wram[0xE8] << 8), fm->ngIntroT, fm->frameNo,
                   fm->wd.wram[MR_FIELD_LOCATION] | (fm->wd.wram[MR_FIELD_LOCATION + 1] << 8));
    { static int bt = -2; if (bt == -2) { const char* e = getenv("CT_OWBLKTRACE"); bt = e && *e ? (int)strtol(e, NULL, 16) : -1; }
      if (bt >= 0 && fm->wd.wram) printf("owblk t%d ng=%d $%04X=%04X x=%04X y=%04X $22=%04X $28=%04X\n", fm->worldTick, fm->ngIntroT, bt,
                                      fm->wd.wram[bt] | (fm->wd.wram[bt + 1] << 8), fm->wd.wram[bt + 0x14] | (fm->wd.wram[bt + 0x15] << 8),
                                      fm->wd.wram[bt + 0x18] | (fm->wd.wram[bt + 0x19] << 8), fm->wd.cam.bg2h, fm->wd.cam.bg2v); }   // (probe) one block a frame
    if (ct && fm->wd.cam.bg3hLineOn) {                   // the per-line BG3 H table (world.c owBg3WaveTick): phase + lines 0-7
      printf("owbg3line t%d phase=%04X", fm->worldTick, fm->wd.cam.wavePhase);
      for (int l = 0; l < 8; l++) printf(" %04X", fm->wd.cam.bg3hLine[l]);
      unsigned hsum = 0; for (int l = 0; l < 224; l++) hsum = hsum * 31u + fm->wd.cam.bg3hLine[l];
      printf(" sum=%08X top=%04X\n", hsum, fm->wd.cam.waveTop); } }
  // State 3's eighteenth NMI has run: C2/246C-24D2 make the location change (op $05's stores, without its $027C
  // request) and fall into state 2's code -- the same transition the poll below takes for op $05.
  int owExitGo = 0;
  if (fm->owExitWait > 0 && --fm->owExitWait == 0) { CtWorldLocationStores(fm->wd.wram, fm->wd.wram + 0x7E00 + fm->owExitOff + 2); owExitGo = 1; }
  if ((fm->wd.wram[MR_WORLD_LOOP_STATE] == 2 || owExitGo) && !fm->fade) {
    int dl = fm->wd.wram[MR_FIELD_LOCATION] | (fm->wd.wram[MR_FIELD_LOCATION + 1] << 8);
    if (dl < 0x1F0) {
      // C2/24E0 JSR C2/26F0 (state 2, every exit into a location, op $05's and an entrance's alike): `LDX #1BA7 /
      // LDY #01F0 / LDA #000F / MVN $7F,$00`, the world's flag block back to the story page, the reverse of the
      // load's C2/26D6. The world's scripts write the block, not the page (the ferry's crossing clears its
      // direction bit at $1BA7, C2:12FC), and only this copy takes it to $7F:01F0.
      memcpy(fm->wd.wram + 0x101F0, fm->wd.wram + 0x1BA7, 16);
      // C2/24E3-2501, the same state 2: `LDA #82 / STA $1E00 / STZ $1E01 / LDA #FF / STA $1E02 / JSL C7/0004`, then the
      // same with $83 ($1E03 as it stands), before the JML.
      owExitSoundPosts(fm->wd.wram);
      fm->pendKind = 3; fm->pendDest = dl;
      // C0/42B8's arrival law, as at every other location change here: the location loader places the lead from
      // $0102-$0104 (bit 2 of $0104: $1800 = 00 else 80; bit 3: $1880 = 7F else FF).
      { int ra = fm->wd.wram[MR_FIELD_LEAD_FACING];
        fm->pendX = (fm->wd.wram[MR_FIELD_LEAD_TILE_X] * 256 + ((ra & 0x04) ? 0x00 : 0x80)) / 16.0;
        fm->pendY = (fm->wd.wram[MR_FIELD_LEAD_TILE_Y] * 256 + ((ra & 0x08) ? 0x7F : 0xFF)) / 16.0; }
      fm->pendTileX = fm->wd.wram[MR_FIELD_LEAD_TILE_X]; fm->pendTileY = fm->wd.wram[MR_FIELD_LEAD_TILE_Y];
      fm->pendFac = fm->wd.wram[MR_FIELD_LEAD_FACING] & 3;
      // No fade-out of the host's own. The main loop's state 2 (C2/24D5) is `SEI / NMITIMEN 0 / ... / JML $C0:0000` on its
      // next pass: whatever darkening there is, the script did before op $05 with its own op 0x28 (the attract's
      // `28 01 / 38 12 / 15 A9 1B 80 / 05`). So the transition runs at once, on the next frame.
      fm->fade = 1; fm->fadeBri = 0;
      printf(owExitGo ? "ow-entry: C2/2470 -> loc %03X tile(%d,%d) flags=%X ret=%03X/(%d,%d) $027C=%02X\n"
                      : "ow-op05: C2/1100 -> loc %03X tile(%d,%d) flags=%X ret=%03X/(%d,%d)\n",
             dl, fm->wd.wram[MR_FIELD_LEAD_TILE_X], fm->wd.wram[MR_FIELD_LEAD_TILE_Y], fm->wd.wram[MR_FIELD_LEAD_FACING],
             fm->wd.wram[WR_RETURN_LOCATION] | (fm->wd.wram[WR_RETURN_LOCATION + 1] << 8), fm->wd.wram[WR_RETURN_TILE_X], fm->wd.wram[WR_RETURN_TILE_Y], fm->wd.wram[MR_WORLD_LOOP_STATE]);
      printf("ow-op05-cam: $20=%04X $22=%04X $26=%04X $28=%04X\n",   // the scroll words the ROM holds at
             fm->wd.cam.bg1h, fm->wd.cam.bg2h, fm->wd.cam.bg1v, fm->wd.cam.bg2v);  // $0020/$0022/$0026/$0028
    } else {
      // ...and into another world. State 2 does not look at the destination (`SEI / NMITIMEN 0 / JSR C2/26F0 /
      // $1E00 = 82, 83 / JML $C0:0000`), and the reset's C0/006B `CPX #01F0 / BMI` sends a $0100 of $1F0 or more to
      // the overworld loader again. Lavos's rising is one: 1F4's script ends `05 F5 01 08 08` (C2/1100 -> 1F5,
      // Zeal's sky), and the cartridge goes 1F4 -> 1F5 -> 1EE -> 1F5.
      memcpy(fm->wd.wram + 0x101F0, fm->wd.wram + 0x1BA7, 16);            // C2/24E0 JSR C2/26F0
      owExitSoundPosts(fm->wd.wram);                                  // C2/24E3-2501: $82, $83
      memcpy(fm->flagsBuf, fm->wd.wram + 0x10000, 0x200); fm->haveFlagsBuf = 1;
      fm->pendKind = 2; fm->pendWorld = dl - 0x1F0; fm->ngIntro = 0;
      fm->pendWX = fm->wd.wram[MR_FIELD_LEAD_TILE_X] * 8; fm->pendWY = fm->wd.wram[MR_FIELD_LEAD_TILE_Y] * 8;
      fm->fade = 1; fm->fadeBri = 0;
      printf("ow-op05: C2/1100 -> world %03X tile(%d,%d) flags=%X ret=%03X\n", dl, fm->wd.wram[MR_FIELD_LEAD_TILE_X], fm->wd.wram[MR_FIELD_LEAD_TILE_Y],
             fm->wd.wram[MR_FIELD_LEAD_FACING], fm->wd.wram[WR_RETURN_LOCATION] | (fm->wd.wram[WR_RETURN_LOCATION + 1] << 8));
    }
  }
  if (wr[BR_SOUND_CMD] && getenv("CT_OWSONG"))
    printf("owsong: switch cmd=%02X p=%02X region=%02X shadow=%02X req=%02X %02X %02X %02X f%d\n",
           wr[BR_SOUND_CMD], wr[BR_SOUND_CMD + 1], wr[WR_MUSIC_REGION], wr[MR_WORLD_SONG_PLAYING], wr[WR_SOUND_REQ_CMD], wr[WR_SOUND_REQ_CMD + 1], wr[WR_SOUND_REQ_CMD + 2], wr[WR_SOUND_REQ_CMD + 3], fm->frameNo);
}
if (dbg.worldDbg && fm->worldTick % 30 == 0) {
  printf("t%d cam(%d,%d):", fm->worldTick, fm->wd.cam.bg1h, fm->wd.cam.bg1v);
  for (int bb = OWOBJ_BASE; bb < OWOBJ_END; bb += OWOBJ_STRIDE) {
    const uint8_t* B = fm->wd.wram + bb;
    if ((B[0] | (B[1] << 8)) != OWOBJ_CLASS_VM) continue;
    printf(" [%04X pc=%04X a=%02X pos=(%d,%d) v=(%04X,%04X)]", bb, B[OWOBJ_PC] | (B[OWOBJ_PC + 1] << 8), B[OWOBJ_ATTR],
           B[OWOBJ_XPOS] | (B[OWOBJ_XPOS + 1] << 8), B[OWOBJ_YPOS] | (B[OWOBJ_YPOS + 1] << 8),
           B[OWOBJ_VELXI] | (B[OWOBJ_VELXI + 1] << 8), B[OWOBJ_VELYI] | (B[OWOBJ_VELYI + 1] << 8));
  }
  printf("\n");
}
// $1B32 has one per-frame writer, the entrance scanner (class $3264, C2/3264: the cell of $0283/$0285 through
// C2/32CD, forced to $FFFF while $0282 bit 1 is clear), spawned on the interactive branch only. With no scanner the
// latch keeps the world load's value (C2/2C44 `LDX #FFFF / STX $1B32`; $1B58 likewise, C2/2C32 `STZ $1B58`, C2/3349
// -> C2/6263 its only writer); with one, C2/35E5 reads what it wrote. The scanner only looks when `$0282` bit 0 says
// the lead arrived (C2/3550, C2/375F: CtWorldLeadArrive). overworld.md.
if (!(fm->wd.wram && CtWorldHasObjClass(fm->wd.wram, OWOBJ_CLASS_ENTRYSCAN))) fm->wd.entryLatch = 0xFFFF;
else fm->wd.entryLatch = (uint16_t)(fm->wd.wram[WR_ENTRANCE_REC_OFFSET] | (fm->wd.wram[WR_ENTRANCE_REC_OFFSET + 1] << 8));
if (!fm->fade) fm->worldTick++;                        // the overworld is paused while a transition fades
// (The sea's colour cycle is the world script's own op 0x04 rows, uploaded by the NMI above, not the host's.)
if (fm->owEnterCd > 0) fm->owEnterCd--;
else if ((fm->owEnterReq || g_owLead.enterReq) && !fm->owVehicleModule && !fm->owEventModule && fm->wd.entryLatch != 0xFFFF && !fm->fade && !fm->owExitWait && !fm->owExit3Pend) {   // enter the location (C2/35E5)
  // The request is the lead's alone (C2/3577 -> C2/35E5, on his input frame, phase 1); C2/35EC is the only `LDA #03 /
  // STA $027C` of bank C2, and the step C2/36ED reads no pad. The main loop's state 3 is the whole exit (C2/2402):
  // C2/2452 a VM object on $C2:2EC1 (`28 01 52`, fade out), C2/245C eighteen NMIs (`LDX #0012 / JSR C2/0346`),
  // C2/246C-24D2 the return and the destination from the entrance record (C2/1100's body over `$7E:7E03,X`), then
  // state 2 (C2/24D5, JML $C0:0000). Measured on playthrough leg 107: playthrough_leg_ledger.md.
  CtWorldEntry en;
  if (CtWorldEntryDecode(fm->wd.wram, fm->wd.entryLatch, &en) && en.destLoc == OW_ENTRY_EVENT)
    CtWorldEntryEvent(fm->wd.wram, fm->wd.entryLatch);                      // C2/2412 CMP #01FF: no exit, a script of this world's
  else if (CtWorldEntryDecode(fm->wd.wram, fm->wd.entryLatch, &en) && en.destLoc < 0x1F0) {
    fm->wd.wram[MR_WORLD_LOOP_STATE] = 3;
    if (fm->owMainStall > 0) fm->owExit3Pend = fm->wd.entryLatch + 1;        // (the main loop is in a post's JSL: state 3 waits)
    else { CtWorldSpawnVm(fm->wd.wram, 0xC2, 0x2EC1); fm->owExitWait = 18; fm->owExitOff = fm->wd.entryLatch; }
  }
}
if (fm->owExit3Pend && fm->owMainStall == 0 && fm->wd.wram) {                // the JSL is back: state 3's body (C2/2452-245C)
  CtWorldSpawnVm(fm->wd.wram, 0xC2, 0x2EC1); fm->owExitWait = 18; fm->owExitOff = fm->owExit3Pend - 1; fm->owExit3Pend = 0;
}
}
