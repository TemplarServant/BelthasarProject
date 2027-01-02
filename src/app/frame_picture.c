// frame_picture.c -- the room's picture phases: the screen's registers, the camera, the map, the figures, what stands over them.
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
#include "game_frame.h"
#include "wordpack.h"     // a pack's words, a mod
#include "menu_pic.h"

static uint8_t colObjPal[FIELD_WMAX * CAMH];
// Whose level a front pixel of the map stands at between two frames (motion.h). A sprite seen through it, mixed in as its
// sub pixel (g_objSub*, above), must stay in sight as it moves: the plain owner, behind every sprite. `bg3`: BG3's
// priority 1, over every sprite where nothing is mixed, and at the foreground's level where the sub screen's own
// foreground hides the sprite from the mix.
static int fieldFrontOwner(const CtFrameMap* map, size_t bo, size_t i, int bg3) {
  const int cov = map->motCov ? map->motCov[bo] : 1, math = g_objSubOn && g_objSubMask[i];
  if (!bg3) return CtMotMapOwner(cov, !(math && g_objSubBoth && g_objSubTop[i] <= 2));
  if (!math) return CT_MOT_BG3T;
  return CtMotMapOwner(4, g_objSubBoth ? g_objSubTop[i] == 3 : map->fgPrio && map->fgPrio[bo]);
}
// What the PPU draws over the sprites, and the colour window's math, on fm->fb. `cover` (NULL: not kept) takes
// what lies over a sprite there (hdraster.h).
static void fieldOverSprites(FieldMain* fm, const CtFrameMap* map, uint8_t* cover) {
    if (g_picUnseen) return;
    // (In a fight the pixel under a screen position is the map's at that row's scroll records -- arenaD, the shake: the
    //  map above is drawn through it, and the priority tiles are the same layers' on the same lines.
    //  battle_fx_streamer.md.)
    fm->probe.fgSkipped = 0;
    if (map->fgPrio && !dbg.noFg)
      for (int y = 0; y < map->ch; y++)
        for (int x = 0; x < map->cw; x++) {
          size_t bo = ctFrameMapAt(map, x, y);
          // (inside a window that leaves one of BG1 / BG2, bgWinPart: that layer's priority tiles, from its compose)
          const int part = bgWinPart(&g_frame.windows, x, y, map->W, map->H);
          CtMapPixel wp; if (part) bgWinPixel(&g_frame.windows, bo, &wp);
          if (!(part ? wp.fgPrio : map->fgPrio[bo])) continue;
          if (fm->front[(size_t)y * g_fw + x]) { fm->probe.fgSkipped++; continue; }  // a prio-3 sprite half is in front here
          if (bgWinAt(&g_frame.windows, x, y)) continue;                     // inside the iris -> BG1/BG2 windowed off
          if (g_objSubBoth && g_objSubDone[(size_t)y * g_fw + x]) continue;   // the sprite under it is its sub pixel: mixed
          if (cover) cover[(size_t)y * g_fw + x] = CT_HDC_FG;
          uint8_t* d = fm->fb + ((size_t)y * g_fw + x) * 3;
          if (fm->args.showPrio) { d[0] = 255; d[1] = 0; d[2] = 0; } else memcpy(d, part ? wp.rgb : map->rgb + bo * 3, 3);
          fm->mot->own[(size_t)y * g_fw + x] = (uint8_t)fieldFrontOwner(map, bo, (size_t)y * g_fw + x, 0);   // the map's foreground
          if (fieldColPassOn(&g_frame.windows)) colObjPal[(size_t)y * g_fw + x] = 0xFF;   // a BG pixel again (the colour math)
        }
    // BG3's priority-1 pixels are above EVERY sprite: the field's BGMODE is 09 on every frame (the NMI's C0/EA7D `LDA #09
    // / STA $2105`, the only BGMODE write in bank C0), so BG3.1 > OBJ3. They are re-drawn from the base over the sprites
    // -- but for a pixel a sprite was mixed into as its sub pixel (g_objSubDone): OBJ on both screens, or on the sub
    // screen alone (TM 04 / TS 13 / CGADSUB 44). field_bg3_wave_and_obj_under_bg.md.
    { const uint8_t* ml = map->mainLvl;
      if (map->cov && !dbg.noFg && map->covW == map->W && map->covH == map->H && ml)
        for (int y = 0; y < map->ch; y++)
          for (int x = 0; x < map->cw; x++) {
            size_t bo = ctFrameMapAt(map, x, y), i = (size_t)y * g_fw + x;
            if (ml[bo] != 4) continue;
            if (g_frame.windows.bg3On && bgWinIn(&g_frame.windows, x, y)) continue;   // (BG3 windowed off the main screen here: fieldBg3WindowRows)
            if (g_objSubOn && g_objSubDone[i]) continue;
            if (cover) cover[i] = (uint8_t)(CT_HDC_BG3 | (cover[i] ? CT_HDC_FG_UNDER : 0));
            memcpy(fm->fb + i * 3, map->rgb + bo * 3, 3);
            fm->mot->own[i] = (uint8_t)fieldFrontOwner(map, bo, i, 1);   // the map's foreground
            if (fieldColPassOn(&g_frame.windows)) colObjPal[i] = 0xFF;
          }
    }
    // (what a letter covers, kept: with OBJ on the sub screen the sprite there is the letter's sub pixel, below)
    const int capObj = g_frame.caption.on && fieldColPassOn(&g_frame.windows) && g_frame.windows.colAddSub && g_frame.windows.colObjSub;
    if (capObj) memcpy(g_capUnder, fm->fb, (size_t)g_fw * fm->view.ch * 3);
    if (g_frame.caption.on)                                 // the caption plane's priority-1 cells: the front layer
      fieldBg3PlaneDraw(fm, map, 1);
    if (g_frame.caption.on && fieldColPassOn(&g_frame.windows))  // ...a pixel of BG3 for the colour math, as the priority-0 ones
      for (size_t i = 0; i < (size_t)g_fw * fm->view.ch; i++)
        if (fm->mot->own[i] == CT_MOT_CAPF || (fm->mot->own[i] == CT_MOT_CAPB && colObjPal[i] == 0xFF))
          colObjPal[i] = capObj && colObjPal[i] != 0xFF ? FIELD_COL_CAPTION_OBJ : FIELD_COL_CAPTION;
    if (cover && g_frame.caption.on)
      for (int i = 0; i < g_fw * CAMH; i++) if (fm->mot->own[i] == CT_MOT_CAPF) cover[i] = CT_HDC_TOP;
    if (g_frame.windows.bare)   // (the backdrop alone: over every sprite)
      for (int y = 0; y < map->ch && y < CAMH; y++)
        for (int x = 0; x < map->cw && x < g_fw; x++) {
          if (!g_bg3WinM[(size_t)y * g_fw + x]) continue;
          CtMapPixel wp; bgWinPixel(&g_frame.windows, ctFrameMapWrap(map, map->camX + x, map->camY + y), &wp);
          if (wp.cov) continue;
          if (cover) cover[(size_t)y * g_fw + x] = CT_HDC_TOP;
          memcpy(fm->fb + ((size_t)y * g_fw + x) * 3, wp.rgb, 3);
          if (fieldColPassOn(&g_frame.windows)) colObjPal[(size_t)y * g_fw + x] = 0xFF;
        }
    if (fieldColPassOn(&g_frame.windows)) {
      if (map->cov && map->covW > 0 && map->covH > 0)
        fieldColWindowApply(&g_frame.windows, fm->fb, map->cw, map->ch, colObjPal, map, map->camX, map->camY, &g_frame.palette);
    }
}

// The replaced figures of this frame (hdraster.h, a mod), before a sprite is drawn: which they are, and the picture with no
// sprite, through the passes that come after them. What those mark in the frame's record is put back.
static void fieldHdFrame(FieldMain* fm, const CtFrameMap* map, CtHdFrame* hd, const CtFrameObjs* fo, int viewX) {
  // (not with a caption under the colour window's math: field_caption_plane.md sec. 7, the map's pixel covers it there)
  const int plain = fm->f.sd && fm->f.base && !fm->view.arenaShift && !(g_frame.caption.on && fieldColPassOn(&g_frame.windows));
  const uint8_t* kept[64];
  for (int o = 0; o < 64; o++) kept[o] = fieldWideObjRow(o);
  fieldHdDecide(hd, fo, fieldWideObjs(), g_tallLines, kept, &fm->assets, map, &g_frame.windows, viewX, fm->view.fillHold - 1, fm->figs.count, plain);
  if (!hd->on || hd->ref) return;
  const size_t n = (size_t)g_fw * CAMH;
  uint8_t* const fb = fm->fb, * const own = hd->plainOwn, * const world = hd->plainWorld;   // (free until CtHdWithout)
  memcpy(own, fm->mot->own, n); memcpy(world, fm->mot->world, n);
  memcpy(hd->under, fb, n * 3); memset(hd->cover, 0, n);
  fm->fb = hd->under;
  fieldOverSprites(fm, map, hd->cover);
  if (fm->view.w > CAMW) fieldWideSides(fm, map, &g_frame.windows, hd->cover);
  fm->fb = fb;
  memcpy(hd->own, fm->mot->own, n); memcpy(hd->world, fm->mot->world, n);
  memcpy(fm->mot->own, own, n); memcpy(fm->mot->world, world, n);
}

// The screen's registers as this frame's NMI ships them, and the map's layers for them.
void frameScreenSetup(FieldMain* fm) {
  g_frame.kind = CT_FRAME_ROOM;
  // ---- The BG animation, the ROM's machines in WRAM (field_bg_anim.md). Tiles: the field's IRQ (C0/ECCC), on a frame
  // the main loop left $0153 bit 0 set, calls FD/E022 (C0/ED08 `JSL FD/FFFD`), unless $010F bit 7. Colours: FD/E39C
  // wrote the live page $7E:2200 in the VM pass. Re-bake only on a change. CT_NOANIM stops the tiles (debug). ----
  // ---- BG2/BG3 own scroll (C0/9252/928E, the map header's md[1..3]): a layer that has moved away from BG1 is re-baked
  // sampled at its offset (e.g. the Blackbird's parallax clouds, loc 16E; Zeal's starfield, 0AD).
  fm->view.layerMoved = 0;
  // The shared indirect HDMA bytes this picture's lines read ($7F:1520-1523, $7F:14F0-14F3): the next pass, run on a
  // copy of this WRAM and scene (ct_vm_ahead.c CtSceneHdmaAheadFrame), on the field's frames whose main loop ran
  // (g_vmTickedFrame). The copy takes the NEXT frame's C0/2848 test (the ramp's 2860 `CMP #0F`). field_hdma_tables.md.
  if (fm->f.vm && fm->fade.inLoad && fm->fade.phase == FADE_IN && fm->fade.ramp) {
    const uint8_t* rwn = CtWramSys(fieldWram());
    int nextLF = !(CtSceneSequence(fm->f.vm) >= 0 || CtSceneGateWarp(fm->f.vm) >= 0 || fm->fade.rampSkip || (rwn && rwn[FR_INIDISP_SHADOW] >= 0x0F));
    CtSceneSetLoadFadeIn(fm->f.vm, nextLF);
  }
  CtSceneHdmaAheadFrame((fm->f.sd && fm->f.vm && !fm->fight.phase && !fm->world.on && (!fm->menu.phase || fm->turn.held) && g_vmTickedFrame) ? fm->f.vm : NULL);
  if (fm->f.vm) CtSceneSetLoadFadeIn(fm->f.vm, fm->fade.inLoad);  // (the live scene keeps this frame's until the next tick sets it)
  g_vmTickedFrame = 0;
  // (g_bDriftAdj: at file scope since the loop's blocks moved out of main(), D8)
  fieldFightLinesFill(fm);                               // (its first reader: a shake of one layer moves the drift below)
  if (fm->f.sd && fm->f.vm) {
    fieldBattleDriftFrame(fm);   // the field page's drift under a fight (moved out of main() unchanged, D8)
  }
  fm->view.bgDirty = fm->view.layerMoved;
  // The field's frames only: the battle's page is its own (battle.c draws its fades and flashes from it through its
  // own factors), and the menu and the overworld are other programs.
  // ...the resume after a menu included (C0/2824 runs under the field's own NMI and IRQ: its frames step the animated
  // tiles as the main loop's do, through C0/ECDB's `$0153` gate, which the loop's C0/00DE flips).
  fm->irq.nmi = fm->f.sd && fm->f.vm && !fm->fight.phase && !fm->world.on && (!fm->menu.phase || fm->turn.held);
  fm->irq.loadWas = fm->irq.loadPrev;   // (kept for this frame's IRQ below; the latch moves on every frame)
  // The commit's frame (C0/0C9A `LDX #06FF / TXS / BRL C0/0000`: the load, from this iteration): the fade machine at black
  // with its transition's kind set -- the drain's commit, or a change the VM committed in this frame's tick with the screen
  // already black, which the host learns from the poll after the machine ran.
  if (fm->fade.phase == FADE_OUT && fm->fade.level <= 0 && fm->next.kind) fm->irq.commit = 1;
  fm->irq.loadPrev = (fm->fade.phase == FADE_LOAD) || fm->irq.commit;
  // C0/712E, the NMI that ends this frame: the page goes to CGRAM (g_fieldCgram) unless a style tilemap takes that NMI
  // (CtFieldNmiTilemapArm on the $46 this frame left). The other programs' NMIs upload their page every frame.
  if (fm->f.vm) {
    const uint8_t* cw = CtSceneMem7E(fm->f.vm);
    static uint8_t cgBefore[sizeof g_fieldCgram];          // (what the NMI that ended the frame before shipped)
    memcpy(cgBefore, g_fieldCgram, sizeof cgBefore);
    if (!(fm->irq.nmi && CtFieldNmiTilemapArm(cw[FR_NMI_TILEMAP_JOB]))) memcpy(g_fieldCgram, cw + BR_CGRAM_LIVE, sizeof g_fieldCgram);
    else if (getenv("CT_XFERTRACE")) printf("nmi: f%d $46=%02X tilemap -- no CGRAM\n", fm->frameNo, cw[FR_NMI_TILEMAP_JOB]);
    fieldFramePaletteFill(&g_frame.palette, g_fieldCgram);   // (the frame's palette part: CGRAM as this NMI left it)
    // ...and the frames of a fight's entry before the module's own NMI is installed (battle_nmi.c battleFightNmiOn) end in
    // the field's NMI, C0/EA63 -> EB86 `JSR C0/712E`. The frame op D8 ran in takes this frame's page; the two after it
    // are drawn a frame nearer the cartridge's, so they take the page the NMI before this frame shipped.
    // battle_picture_lags.md.
    if (fm->fight.phase && !CtBattleFightNmiOn(&fm->fight.host)) memcpy(fm->fight.host.fxCgram, fm->fight.host.frames ? cgBefore : g_fieldCgram, sizeof fm->fight.host.fxCgram);
  }
  if (fm->irq.nmi) {
    fieldNmiFrame(fm);   // the field NMI's frame work (moved out of main() unchanged, D8)
  } else if (fm->fight.phase && fm->f.sd) {
    fieldBattleNmiFrame(fm);   // the fight's NMI-side frame work (moved out of main() unchanged, D8)
  }
  if (fm->irq.nmi && fm->f.sd) fm->view.bgDirty |= CtFieldSceneSetScreen(fm->f.sd, 0, 0, 0, 0, 0);   // the field's frames: the map header's
  if (fm->irq.nmi && fm->f.sd && fm->f.vm) { uint8_t fx3[3];               // ...math: $0BE0 as channel 6 ships it (fieldShippedMath)
    fm->view.bgDirty |= CtFieldSceneSetEffect(fm->f.sd, fieldShippedMath(CtSceneMem7E(fm->f.vm), fx3)); }
  // ...and screens: TM / TS as channel 4 ships them every frame, `$7F:1520` / `$7F:1521` -- FD/C1AD copies $0BD7 / $0BD8
  // there only inside FD/C124 (the load's C0/28A1), so a later write of the shadows alone is not on the screen.
  // field_hdma_tables.md.
  if (fm->irq.nmi && fm->f.sd && fm->f.vm)
    fm->view.bgDirty |= CtFieldSceneSetScreenLive(fm->f.sd, CtVmHdmaAhead(CtSceneMem7E(fm->f.vm), B7_FIELD_HDMA_TM), CtVmHdmaAhead(CtSceneMem7E(fm->f.vm), B7_FIELD_HDMA_TS));
  // The caption plane (fieldVramSink): op 0xE5's style 4 rebuilds BG3 from the map and this NMI uploads it to $1D80
  // (C0/EB2F `CMP #04` -> C0/7F62), so BG3's tilemap is the map's again; while the plane holds, the bake leaves BG3 out.
  if (fm->irq.nmi && fm->f.vm && CtSceneMem7E(fm->f.vm)[FR_NMI_TILEMAP_JOB] == 4) g_bg3Plane = 0;
  // ...and the caption's clears and lines the tick left in $46 (C0/EB46-EB77): the NMI that shows this picture uploads
  // them first. The flag stays for the tick's own NMI, which sends the same bytes again. field_caption_plane.md sec. 10.
  if (fm->irq.nmi && fm->f.vm) { uint8_t* nm = CtSceneMem7E(fm->f.vm); const uint8_t job = nm[FR_NMI_TILEMAP_JOB]; CtVmCaptionNmi(nm); nm[FR_NMI_TILEMAP_JOB] = job; }
  if (fm->f.sd) fm->view.bgDirty |= CtFieldSceneSetVramLayers(fm->f.sd, (g_bg3Plane && !fm->fight.phase) ? 0x04 : 0);
}

// The camera, and the part of the map the picture shows.
void frameView(FieldMain* fm) {
  // ---- compose: camera crop + Y-sorted live NPCs (animated) + the player ----
  // field_camera_unification.md part G.2: the render camera is a read of the one VM camera, every frame: camPx =
  // $1D0A*8 + ($1D93&7), camPy = $1D0E*8 + ($1D96&7) (CtSceneCameraTick, fed by CtSceneCameraInput). In a fight the
  // field VM is frozen and the camera holds at the D8 origin. The ROM camera never follows a scripted lead move.
  fm->view.camX = 0; fm->view.camY = 0;
  // In a fight the field's page is the copy C0/0918 made at $7F:2000 (the layer offsets above read it there too): the live
  // $1D0A-$1D10 are the battle's from the entry to C0/0905 -- $1D0C-$1D16 its feet X ($1D0E/$1D0F, the camera's Y word,
  // are combatants 2 and 3) -- and the arena's scroll is the field camera the fight began on.
  if (fm->f.vm) { const uint8_t* cp = CtSceneMem7E(fm->f.vm);
    if (fm->fight.phase && g_battleObjSaved && cp) CtSceneCameraPxOf(cp + FIELD_COPY(0), &fm->view.camX, &fm->view.camY);
    else CtSceneCameraPx(fm->f.vm, &fm->view.camX, &fm->view.camY); }
  fm->view.romCamX = fm->view.camX; fm->view.romCamY = fm->view.camY;        // (the ROM's camera, whole: the frames between's rate, CtMotEngine)
  // (No clamp to the canvas: the location record's scroll mask may run past the map -- loc 1B0's says 64 rows on a
  // 32-row map -- and fieldBaseAt wraps every canvas read below.)
  // The picture's scroll is the HDMA table's word, not the live camera: FD/C2C1's tail (C5A7 / C6F7) copies $1D87 /
  // $1D89 into the set it builds ($7F:1508 / 150A, set B +4; `$0153` bit 0 set after it = set B built last). A frame
  // whose main loop never reaches C0/00C7 keeps the last set on screen. field_hdma_tables.md.
  fm->view.sprDX = 0; fm->view.sprDY = 0;
  if (fm->f.vm && !fm->fight.phase) { const uint8_t* cp = CtSceneMem7E(fm->f.vm);
    if (cp && !(cp[FR_HDMA_BUILD_FLAGS] & 0x80)) {
      unsigned t = (cp[FR_HDMA_BUILD_FLAGS] & 0x01) ? 4 : 0;
      int hx = cp[B7_IMAGE(B7_FIELD_HDMA_BG1_SCROLL) + t] | (cp[B7_IMAGE(B7_FIELD_HDMA_BG1_SCROLL) + 1 + t] << 8), hy = cp[B7_IMAGE(B7_FIELD_HDMA_BG1_SCROLL_Y) + t] | (cp[B7_IMAGE(B7_FIELD_HDMA_BG1_SCROLL_Y) + 1 + t] << 8);
      int lx = ctWord(cp, BR_FIELD_SCROLL_COUNTERS), ly = ctWord(cp, BR_FIELD_SCROLL_COUNTERS + 2);
      fm->view.sprDX = (int16_t)(lx - hx); fm->view.sprDY = (int16_t)(ly - hy);
      fm->view.camX -= fm->view.sprDX; fm->view.camY -= fm->view.sprDY;
    } }
  fm->text.lastCamY = fm->view.camY;                                 // the ROM's raw $1D0E, for the speaker rule below
  // The SNES shows BG line `vScroll + 1` on the first visible scanline: the PPU fetches row `y + VOFS` for
  // scanline y counting from 1, so screen row 0 shows source row VOFS + 1. The map and the sprites share
  // this origin.
  fm->view.camY += 1;                                       // ...so the composite's vertical origin is camy + 1
  // The bottom lines drawn (a mod, settings.h fillBottomLines): at a room's bottom the picture's origin is held, so the
  // room's last row stays on the last line instead of the map row past it (the SNES's V-IRQ blanks 211-223) and the
  // objects move on the screen instead -- only when that row would be one of the mod's lines, never above the room's
  // top. A fight draws over its arena raised by the same lines and lowers it back (view.raise, below).
  fm->view.fillHold = 0;                                 // (the lines the picture's origin moved up)
  if (((g_hostInteractive && CtSettingsGet()->fillBottomLines) || fieldTallOn(fm) || fieldTallBattle(fm)) && fm->f.vm && !fm->gameOver) {
    int last = fm->f.my1 - 1 - fm->view.camY;                    // the screen line of the room's last row
    if (last >= 210 && last < CAMH - 1 && fm->view.camY - (CAMH - 1 - last) >= fm->f.my0) { fm->view.fillHold = CAMH - 1 - last; fm->view.camY -= fm->view.fillHold; }
  }
  fm->view.raise = fm->fight.phase ? fm->view.fillHold : 0;
  if (dbg.camInfo) {
    fprintf(stderr, "CAMINFO W=%d H=%d mask[%d,%d]x[%d,%d] camx=%d camy=%d\n",
                    fm->f.W, fm->f.H, fm->f.mx0, fm->f.mx1, fm->f.my0, fm->f.my1, fm->view.camX, fm->view.camY);
    const uint8_t* cs = fm->f.vm ? CtSceneMem7E(fm->f.vm) : NULL;   // the ROM's own camera words, in the oracle's --monitor units
    if (cs) fprintf(stderr, "CAMINFO f%d $1D0A=%04X $1D0E=%04X $1D93=%02X $1D96=%02X $1D87=%04X $1D89=%04X $1D8B=%04X $1D8D=%04X "
                            "$1D8F=%04X $1D91=%04X $1D35=%02X $1D36=%02X\n", fm->frameNo,
                    cs[FR_CAM_LEFT] | (cs[FR_CAM_LEFT + 1] << 8), cs[FR_CAM_TOP] | (cs[FR_CAM_TOP + 1] << 8), cs[FR_CAM_PHASE_X], cs[FR_CAM_PHASE_Y],
                    ctWord(cs, BR_FIELD_SCROLL_COUNTERS), ctWord(cs, BR_FIELD_SCROLL_COUNTERS + 2), cs[BR_FIELD_SCROLL_COUNTERS + 4] | (cs[BR_FIELD_SCROLL_COUNTERS + 5] << 8),
                    cs[BR_FIELD_SCROLL_COUNTERS + 6] | (cs[BR_FIELD_SCROLL_COUNTERS + 7] << 8), cs[BR_FIELD_SCROLL_COUNTERS + 8] | (cs[BR_FIELD_SCROLL_COUNTERS + 9] << 8), cs[BR_FIELD_SCROLL_COUNTERS + 0xA] | (cs[BR_FIELD_SCROLL_COUNTERS + 0xB] << 8),
                    cs[FR_LAYER_MAP_BUILT], cs[FR_LAYER_DETACHED]);
  }
  // The widescreen field (settings.h widescreen; g_fw): the same passes draw a wider picture with the camera wideX
  // pixels further left, so the 256 columns in its middle are the view as always; the view goes back to `fb` for the
  // box and the rest below. The battle's picture is its own (the arena's scroll, its layers): pillarboxed.
  fm->view.w = (!fm->fight.phase && !fm->args.battleTest) ? hostWideW() : CAMW; fm->view.x = (fm->view.w - CAMW) / 2;
  fm->view.midX = fm->view.x;                        // (the screen's middle: where the screen-fixed overlays go)
  if (fm->view.w > CAMW && fm->f.vm) fm->view.x = fieldWideViewX(&fm->f, fm->view.w, fm->view.camX);   // (the widescreen's camera)
}

// What a larger picture leaves out of the map, and the map drawn again if it changed.
void frameMapBake(FieldMain* fm) {
  // (the bake waits for the widescreen's camera: the still backdrop is held to the picture, fieldWideStill -- the field's,
  //  or in a fight the arena's, as wide as the host's)
  g_wideStill = 0; g_wideBg = 0;
  const uint8_t* pg = fm->f.sd && fm->f.vm ? CtSceneMem7E(fm->f.vm) : NULL;   // (the field's page; in a fight the one it saved)
  if (pg && fm->fight.phase && g_battleObjSaved) pg = pg + FIELD_COPY(0);
  if (pg && hostWideW() > CAMW) {
    g_wideBg = (pg[FR_LAYER_MAP_BUILT] | pg[FR_LAYER_DETACHED]) & 0x06;
    if (!fm->fight.phase) g_wideBg &= ~fieldHiddenBg(&fm->f, g_wideBg, fieldWideStillBits(pg));   // (one the room covers everywhere: no sky)
    int pw = hostWideW(), vx = fm->fight.phase ? fieldWideViewX(&fm->f, pw, fm->view.camX) : fm->view.x;
    g_wideStill = fieldWideStillBits(pg); g_wideStillVx = fm->view.camX; g_wideStillVw = fm->view.camX - vx + (pw - CAMW) / 2;
  }
  if (fm->f.sd && fm->view.w > CAMW && fieldWideSceneFront(fm->f.loc)) fm->view.bgDirty |= CtFieldSceneCutFront(fm->f.sd, fieldWideSceneFront(fm->f.loc));
  if (fm->f.sd) fm->view.bgDirty |= CtFieldSceneSetStill(fm->f.sd, g_wideStill, g_wideStillVx, g_wideStillVw);
  if (pg) {                                        // (the map's other rooms, left out of a larger picture: field_wide_rooms.h)
    const int more = hostWideW() > CAMW || fieldTallOn(fm) || fieldTallBattle(fm);
    const int lines = g_hostInteractive && CtSettingsGet()->fillBottomLines;
    fm->view.bgDirty |= fieldRoomsApply(&fm->f, pg, fm->view.romCamX, fm->view.romCamY, more ? ROOMS_PICTURE : lines ? ROOMS_LINES : ROOMS_ALL);
  }
  if (fm->f.sd) {                                  // (the glow's lowest row, the band's: a mod, fieldWideExtGlowEnd)
    fm->view.bgDirty |= CtFieldSceneSetGlowBand(fm->f.sd, !fm->fight.phase && hostWideW() > CAMW && fieldWideGlowBand(&fm->f));
  }
  // The tilemaps' own cells (scene.c RingOv): each layer's scroll is its counter ($1D87.. / $1D8B.. / $1D8F..) as the
  // picture shows it -- the camera's lag behind the HDMA set and the +1 line above, the same for the three -- and the
  // canvas pixel under the screen's first is the camera. The field's picture only; in the widescreen (a mod) its 256
  // columns, and the sides are the map's.
  if (fm->f.sd) {
    fieldPictureFrame(fm);   // the field picture's frame (moved out of main() unchanged, D8)
  }
  if (g_irqMapDirty) { fm->view.bgDirty = 1; g_irqMapDirty = 0; }       // (a door's block or a lid the IRQ wrote this frame)
  if (fm->f.sd && fm->view.bgDirty) fieldMapBake(&fm->f);
  g_bwW = 0;
  fm->view.fb = fm->fb;
  if (fm->view.w > CAMW) { fm->fb = g_wfb; fm->view.camX -= fm->view.x; }
  g_fw = fm->view.w; g_fx = fm->view.x;
  fm->view.cw = fm->view.w; fm->view.ch = CAMH;
}

// The picture's record for the frames between, its rows and the fight's scroll.
static void framePictureBegin(FieldMain* fm) {
  fm->mot = &g_motBuf[g_motIdx];           // the picture's owners, recorded as it is drawn (motion.h)
  CtMotBegin(fm->mot, fm->view.w); g_mot = fm->mot; g_motOwn = CT_MOT_FIXED; g_motViewX = fm->view.x;
  fm->mot->scene = CtWramSys(fieldWram())[MR_FIELD_LOCATION] | (CtWramSys(fieldWram())[MR_FIELD_LOCATION + 1] << 8);
  fm->mot->camX = fm->view.camX; fm->mot->camY = fm->view.camY;
  if (fm->f.vm && !fm->fight.phase) CtMotEngine(fm->mot, CtSceneMem7E(fm->f.vm), fm->view.romCamX, fm->view.romCamY);   // (the engine's fractions)
  memset(fm->fb, 0, (size_t)g_fw * CAMH * 3);
  memset(fm->front, 0, (size_t)g_fw * CAMH);
  CtArtPackTrim();
  CtHdFrame* const hd = fm->figs.hd = CtHdGet();              // (the replaced figures, a mod: NULL when off)
  if (hd) hd->on = 0;
  // In battle the arena's BG1/BG2 scroll is the battle HDMA's (channels 1/2, CtFrameFight.scroll): the shake and any
  // line wave move each row of the field picture by that row's (dx, dy). The field picture is one canvas of both layers,
  // so a row whose two layers move apart cannot be drawn from it: such a row keeps the staged view and is reported once.
  // (arenaD / arenaRow: the rows' scroll records, at file scope since the battle compose moved out of main(), D8)
  // (the bottom lines drawn, a mod: the screen-fixed boxes keep their place in the taller picture -- fillBoxBegin. Where
  //  the V-IRQ blank would have run: the field and the fights, $010F bit 7 clear.)
  { const uint8_t* ib = fm->f.vm ? CtSceneMem7E(fm->f.vm) : NULL;
    g_fillBoxOn = g_hostInteractive && CtSettingsGet()->fillBottomLines && !fm->world.on && !(ib && (ib[FR_IRQ_SERVICE_OFF] & 0x80));
    g_tallBoxOn = g_hostInteractive && fieldTallPresented(fm) && !tallNoBox();   // (the taller picture: the box at its own
    tallBoxReset();                                                            //  place there, fieldTallBoxPlace -- R5)
    if (g_tallBoxOn) g_fillBoxOn = 0; }
  fillBoxArenaRows(fm->f.vm && fm->fight.phase ? g_fightPic.page : NULL, fillArena);
  memcpy(gBattleFxArenaRows, fillArena, CAMH);
  // Only while the battle module runs (the interactive fight.phase): the scroll records and the channels are the battle
  // NMI's. The headless --battletest shot is composed after the synchronous run has ended, when they are not.
  fm->view.arenaShift = fm->f.vm && fm->fight.phase;
  fieldArenaScrollFrame(fm);   // the battle arena's scroll records.
  if (fm->view.raise) {                                    // (the picture held a line lower, a mod: its row y is the SNES's line
    memmove(arenaD + fm->view.raise * 4, arenaD, sizeof arenaD - sizeof arenaD[0] * 4 * (size_t)fm->view.raise);   //  y - view.raise, and
    memmove(arenaRow + fm->view.raise, arenaRow, (size_t)(CAMH - fm->view.raise));                                   //  takes its records)
    for (int y = 1; y < fm->view.raise; y++) { memcpy(arenaD + y * 4, arenaD, sizeof arenaD[0] * 4); arenaRow[y] = arenaRow[0]; }
  }
  // The frame's map part (frame.h CtFrameMap): the bake's planes and the crop, from here on what the passes below read.
  // (The last bake of the frame is above; the camera, the widescreen's shift and the line records are final.)
}

// The room: the map, the windows, the figures, in the screen's order.
static void frameRoomDraw(FieldMain* fm) {
  CtHdFrame* const hd = fm->figs.hd;
  const CtFrameMap* map = &g_frame.map;
  fieldFrameMapFill(&g_frame.map, fm);
  { static int lc = -1; if (lc < 0) lc = getenv("CT_LAYERCHECK") != NULL;   // (the map from its layers against the bake)
    if (lc && fm->f.sd) { CtMapLayers ml; if (CtFieldSceneMapLayers(fm->f.sd, &ml)) CtMapLayersCheck(fm->f.sd, &ml, map, fm->frameNo, fm->f.loc); } }
  if (CtTileIdCheckOn() && fm->f.sd) {               // (with the mods' sides -- a fight's camera is its view's -- and extra lines)
    const int bw = fm->fight.phase ? hostWideW() : 0, H = hostPicH(), x0 = bw > CAMW ? -fieldWideViewX(&fm->f, bw, fm->view.camX) : 0;
    const int y0 = H > CAMH ? -fieldTallViewYOf(fm, H) : 0, box[4] = { x0, bw > CAMW ? x0 + bw : map->cw, y0, H > CAMH ? y0 + H : map->ch };
    CtMapLayers ml; if (CtFieldSceneMapLayers(fm->f.sd, &ml)) CtTileIdCheck(&ml, map, fm->frameNo, fm->f.loc, map->wideX, box); }
  fm->mot->canvas = map->rgb; fm->mot->cW = map->W; fm->mot->cH = map->H;
  fm->mot->canvasX0 = map->camX; fm->mot->canvasY0 = map->camY;
  // (the offsets the canvas was baked at -- the picture's -- not the VM's of this moment: a self-scrolling layer moved since)
  if (fm->f.sd) { fm->mot->o2x = map->o2x; fm->mot->o2y = map->o2y; fm->mot->o3x = map->o3x; fm->mot->o3y = map->o3y; }
  else if (fm->f.vm) CtSceneLayerOffsets(fm->f.vm, &fm->mot->o2x, &fm->mot->o2y, &fm->mot->o3x, &fm->mot->o3y);
  // Everything else the picture is drawn from (field_fill.c). Below this line the passes draw what the frame's parts say:
  // they read no game state and change none (a fight's and a stage's own passes apart).
  fieldFrameFill(fm, map);
  fieldDrawPureBegin(fm);

  for (int y = 0; y < map->ch && !g_picUnseen; y++)
    for (int x = 0; x < map->cw; x++)
      memcpy(fm->fb + ((size_t)y * g_fw + x) * 3, map->rgb + ctFrameMapAt(map, x, y) * 3, 3);
  fieldArenaApartFrame(fm, map);   // the arena rows whose two layers move apart.
  { const int so = map->objSubOp, hf = map->objSubHalf, both = map->objSubBoth, be = map->objSubBlend;   // a sprite that is the
    const uint8_t* mainPre = map->objSubPre;                                                           //  sub pixel (g_objSubOn, drawSprite)
    const uint8_t* mcov = map->cov;
    const uint8_t* mlvl = map->mainLvl; const uint8_t* slvl = map->subLvl;   // OBJ on both screens: under the BG pixels that beat it
    if (mainPre && both && !mlvl) mainPre = NULL;
    g_objSubOn = mainPre && mcov && map->covW == map->W && map->covH == map->H;
    g_objSubBoth = (uint8_t)(g_objSubOn && both);
    g_objSubMixed = 0;
    if (g_objSubOn) {
      g_objSubSub = (uint8_t)so; g_objSubHalf = (uint8_t)hf;
      memset(g_objSubMask, 0, (size_t)g_fw * CAMH);
      memset(g_objSubTop, 0, (size_t)g_fw * CAMH);
      memset(g_objSubDone, 0, (size_t)g_fw * CAMH);
      for (int y = 0; y < map->ch; y++)
        for (int x = 0; x < map->cw; x++) {
          size_t bi = ctFrameMapAt(map, x, y), i = (size_t)y * g_fw + x;
          if (!(mcov[bi] & be)) continue;
          // (OBJ on both screens: the priority-1 pixels -- BG3's, above every OBJ, and BG1's / BG2's, above an OBJ of
          // priority 2 or less. A priority-0 pixel over an OBJ of priority 0 / 1 stays the stencil's, drawSprite -- on
          // the field. A fight's sprites are plot()'s, each with its cells' own priority (`$99B5 + cmb`), and every BG
          // pixel that beats one is in the mask. battle_sprite_zorder.md.)
          if (both) { if (mlvl[bi] < (fm->fight.phase ? 1 : 3)) continue; g_objSubMask[i] = mlvl[bi]; g_objSubTop[i] = slvl[bi]; }
          else g_objSubMask[i] = 4;
          memcpy(g_objSubRgb + i * 3, mainPre + bi * 3, 3);
        }
    } }
  for (int y = 0; y < map->ch && !g_picUnseen; y++)                    // the map, behind everything that follows: each pixel its layer
    for (int x = 0; x < map->cw; x++)                  // (at the camera alone: the fight's line records not taken)
      fm->mot->own[y * g_fw + x] = (uint8_t)CtMotMapOwner(map->motCov ? map->motCov[ctFrameMapWrap(map, map->camX + x, map->camY + y)] : 1, 0);
  // The caption plane (fieldVramSink, fieldBg3PlaneRow): BG3 from the VRAM image while its tilemap is the WRAM the NMI
  // uploaded, at the scroll the bake samples BG3 at (HOFS = camx + o3x). The field runs mode 1 with BG3's priority bit
  // ($2105 = 09): priority-0 cells are drawn here, priority-1 cells after the sprites below. field_caption_plane.md.
  fieldBg3PlaneDraw(fm, map, 0);

  g_bgWinLayOn = 0;
  fieldBgWindowFrame(fm, &g_frame.windows, map);   // the BG1/BG2 window's picture.
  fieldBg3WindowFrame(fm, &g_frame.windows, map);   // the BG3 window's picture.
  // (the colour window's math needs each pixel's main layer: while it is up the sprites stamp their OBJ palette, plot's
  //  g_bObjPalMask, and the foreground pass below unstamps what it paints back)
  fm->view.colKeepMask = g_bObjPalMask;
  if (fieldColPassOn(&g_frame.windows)) { memset(colObjPal, 0xFF, sizeof colObjPal); g_bObjPalMask = colObjPal; }

  CtStencilSrc oStenSrc = ctFrameMapStencil(map);
  if (map->cov && map->covW == map->W && map->covH == map->H && map->mainLvl)   // (the bake's own size: the level map is the base's)
    oStenSrc.lvl = (g_objSubOn && !g_objSubBoth) ? map->subLvl : map->mainLvl;
  const int oamOn = fm->f.vm && !fm->fight.compose && CtSceneFrameLegsOn(), viewX = fm->view.w > CAMW ? fm->view.x : 0;
  // The field's sprites, from the OAM mirror over the map (a location with no script, or a run with no ROM image, has no
  // OAM built: the map alone).
  const CtFrameObjs* const fo = &g_frame.objs;              // (the frame's sprite part: all the pass reads)
  if (oamOn && hd) fieldHdFrame(fm, map, hd, fo, viewX);
  fieldWideObjsDraw(fm, map, &g_frame.windows, &oStenSrc, hd, 0);
  if (oamOn) {
    fieldSpriteOwners(fm);
    fieldObjIdCheck(fo, &fm->assets, fm->frameNo, fm->scene);
    CtObjCensus cen = { CtSceneActorCount(fm->f.vm) > 1 ? fm->pObj : -1 };
    fieldOamDraw(fo, fm->fb, fm->front, viewX, fm->view.fillHold - 1, fm->view.winOn, &oStenSrc, fm->mot, &g_frame.windows, &cen, hd);
    fieldWideObjsDraw(fm, map, &g_frame.windows, &oStenSrc, hd, 1);
    fm->probe.occlCut = cen.cut; fm->probe.occlWin = cen.win; fm->probe.occlDrawn = cen.drawn;
    if (dbg.actDbg && cen.lead >= 0) fieldLeadPrioTrace(fm, CtSceneActorPrio(fm->f.vm, fm->pObj), cen.leadLow, cen.leadShown > 0);
  }

  // foreground: BG1/BG2 priority-1 tiles draw over the sprites (the player walks behind
  // counters, doorway arches, treetops...) -- re-draw those pixels from the base.
  // Except inside the open Telepod iris disc: the iris window clips BG1/BG2 there (W12SEL=0x22),
  // so the portal (its swirl OBJ + the BG3 contour) draws OVER the pod machine's foreground tiles.
  if (dbg.actDbg && g_frame.windows.bgOn && (fm->frameNo < 3 || fm->frameNo % 30 == 0)) {   // CT_ACTDBG: the iris window the host clips with
    int t = -1, b = -1, wl = 256, wr = -1;
    for (int y = 0; y < fm->view.ch; y++) if (g_frame.windows.bgL[y] <= g_frame.windows.bgR[y]) { if (t < 0) t = y; b = y;
      if (g_frame.windows.bgR[y] - g_frame.windows.bgL[y] > wr - wl) { wl = g_frame.windows.bgL[y]; wr = g_frame.windows.bgR[y]; } }
    fprintf(stderr, "[iris f%d] window rows %d..%d widest %d..%d $0139=%02X $013C=%02X occl cut=%d win=%d drawn=%d\n",
            fm->frameNo, t, b, wl, wr, CtSceneMem7E(fm->f.vm)[FR_WINDOW_FX_STATE], CtSceneMem7E(fm->f.vm)[FR_IRIS_RADIUS], fm->probe.occlCut, fm->probe.occlWin, fm->probe.occlDrawn);
  }
  fieldOverSprites(fm, map, NULL);
  g_bObjPalMask = fm->view.colKeepMask;
  // The widescreen's sides end at the room's scroll mask when the map holds more than the room (fieldWideMask).
  if (fm->view.w > CAMW) {
    fieldWideSides(fm, map, &g_frame.windows, NULL);   // the widescreen's sides (a mod) (moved out of main() unchanged, D8)
  }
  if (!fm->fight.compose || fm->fight.defeatHold) fieldMapHdFrame(fm, map, &g_frame.windows);   // (its map in an art pack's scenery, a mod)
}

// The room's picture done: kept for the frames between.
static void frameRoomDrawn(FieldMain* fm) {
  const CtFrameMap* const map = &g_frame.map;
  g_fw = CAMW; g_fx = 0;
  // The picture is composed: its owners are recorded. What draws from here on (the box, the wipe, the battle's own
  // layers) is screen-fixed -- CtMotSettle finds it by colour before the frame is shown.
  g_mot = NULL; g_motOwn = CT_MOT_FIXED;
  fm->mot->valid = fm->f.sd && fm->f.base && !fm->fight.compose && !fm->view.arenaShift;
  // the frames between natively (fieldnative.c): the map's layers, when nothing the native drawer leaves out is up --
  // the caption plane, the iris window, the colour window. It knows neither BG3's scroll a line at a time (the window
  // wave, g_bg3RowOn) nor a sprite mixed in as a BG pixel's sub pixel (g_objSubMixed): such a frame's in-betweens
  // are the reprojection's (CtMotRaster), from the frame's own picture.
  { static CtSceneLayers motLayers[2]; static CtFieldNativeFx motFx[2];
    if (fm->mot->valid && !g_bg3RowOn && !g_objSubMixed && !g_frame.windows.colFixMap && !map->ring &&
        hostBetween(fm->pr) &&
        map->layers) {
      motLayers[g_motIdx] = *map->layers;            // (its own copy: the host's fields below, and the last frame's kept)
      fm->mot->native = &motLayers[g_motIdx]; fm->mot->glow = !fm->fight.phase && fm->view.w > CAMW && fieldWideGlowBand(&fm->f);
      motLayers[g_motIdx].beyond = fm->view.w > CAMW ? map->edge.bgL | (map->edge.bgR << 8) : 0;
      fieldPastVoid(&map->edge, motLayers[g_motIdx].past);
      motLayers[g_motIdx].cut = fm->view.w > CAMW ? map->edge.cut : 0;
      motLayers[g_motIdx].cutL = map->edge.cutL; motLayers[g_motIdx].cutR = map->edge.cutR;
      motLayers[g_motIdx].still = fm->view.w > CAMW ? map->edge.still : 0; motLayers[g_motIdx].viewX = fm->view.x;
      if (g_frame.caption.on || g_frame.windows.bgOn || g_frame.windows.bg3On || g_frame.windows.colOn || g_frame.windows.colObjMath) {   // ...and what is composed over them: the iris, BG3's window, the colour window, the sprites' colour math, the captions
        CtFieldNativeFx* fx = &motFx[g_motIdx];
        fx->viewX = fm->view.x; fx->irisOn = g_frame.windows.bgOn; fx->irisOff = g_frame.windows.bgMask; fx->colOn = g_frame.windows.colOn; fx->colObjSub = g_frame.windows.colObjSub; fx->capOn = g_frame.caption.on;
        fx->bg3M = g_frame.windows.bg3On ? g_bg3WinM : NULL;
        if (g_frame.windows.bgOn) for (int y = 0; y < 224; y++) { fx->irisL[y] = g_frame.windows.bgL[y]; fx->irisR[y] = g_frame.windows.bgR[y]; }
        fx->circOn = g_frame.windows.circle.on; fx->circX = g_frame.windows.circle.cx; fx->circY = g_frame.windows.circle.cy; fx->circR = g_frame.windows.circle.r;
        fx->circBox = g_frame.windows.win1.boxTop << 8 | g_frame.windows.win1.boxLines;
        if (g_frame.windows.colOn) for (int y = 0; y < 224; y++) { fx->colL[y] = g_frame.windows.colL[y]; fx->colR[y] = g_frame.windows.colR[y]; }
        fx->colMath = g_frame.windows.colMath; fx->colHalf = g_frame.windows.colHalf; memcpy(fx->colFix, g_frame.windows.colFix, 3);
        fx->objMath = g_frame.windows.colObjMath; fx->objPrevent = g_frame.windows.colPrevent;
        fx->objSub = g_frame.windows.colAddSub; fx->objSelf = g_frame.windows.colAddSub && g_frame.windows.colObjOnSub;
        if (g_frame.caption.on) fieldCaptionPlaneImage(&g_frame.caption, &g_frame.palette, fx);
        fm->mot->nativeFx = fx;
      } } }
  if (fm->mot->valid) memcpy(g_motPic, fm->view.w > CAMW ? g_wfb : fm->fb, (size_t)fm->view.w * CAMH * 3);
}

// Over the room: the box, the wipe, the brightness, the fight's strip.
static void frameOverlays(FieldMain* fm) {
  const CtFrameMap* const map = &g_frame.map;
  // A closing decision box keeps its own page: the ROM keeps the page it was showing and lets the shrinking
  // window clip it. `text.choice` is 0 whenever text.active is 0, and text.active drops on the first frame of the close
  // ramp, so the latch text.wasChoice keeps a closing choice box out of the plain-text arm below (which draws from
  // `text.line`; a choice box pages with text.page instead).
  fieldTextBoxDraw(fm);   // the text box.

  // The "no PC loaded" check: non-black pixels counted on the composed field frame before the brightness fade,
  // once per scene load (the reboot re-enters the same scene 0). The oracle has none at location 0. The visit
  // number matters: the first scene-0 visit reads 0 either way.
  if (fm->args.selftest && fm->f.vm && !CtScenePlayerLoaded(fm->f.vm) && fm->probe.noPcShot != fm->scene) {
    fm->probe.noPcShot = fm->scene;
    long nb = 0;
    for (size_t k = 0; k < (size_t)CAMW * CAMH * 3; k += 3)
      if (fm->fb[k] | fm->fb[k + 1] | fm->fb[k + 2]) nb++;
    printf("nopc: visit %d scene %d ($0197 = 80 sentinel) draws no player, %ld non-black px\n",
           ++fm->probe.noPcVisit, fm->scene, nb);
  }

  // The window wipe's mask (field_window_wipe.md sec. 5): while C0/22D8 keeps the shadows armed, the field's HDMA
  // channel 7 (FD/C1EE: DMAP $40 = indirect, one byte a line, B-bus $2128 or $2129 by `$013C` bit 0) drives one edge of
  // WINDOW 2 from the table C3/01E4 wrote this frame, and W12SEL/W34SEL/WOBJSEL = $88 (C0/22E7) put every layer in
  // window 2 with TMW = TSW = $7F:1522/$1523 = $17 (C0/22DD): inside the window the main screen is the backdrop, CGRAM 0.
  fieldWipeDraw(&g_frame.windows, fm->fb);
  // The level (fieldLevelFill); the defeat wait's sprites come after it: applied below, on all.
  { const CtFrameScreen* scr = &g_frame.screen;
    if (scr->over == 1) {}
    else if (scr->level <= 0) memset(fm->fb, 0, (size_t)CAMW * CAMH * 3);
    else if (scr->level < 15)
      for (size_t i = 0; i < (size_t)CAMW * CAMH * 3; i++) fm->fb[i] = (uint8_t)(fm->fb[i] * scr->level / 15);
  }
  // ---- Battle combatant stance: the combatant OBJs over the frozen field BG, replacing the suppressed field sprite
  // layer (battle_stance.md part 2), drawn after the brightness fade; the HUD strip (below) draws over its bottom
  // region. It reads the fight's part (field_fight.h).
  if (fm->fight.compose) {
    fieldBattleCompose(fm, &g_frame.windows, &fm->f, map, fm->fb);   // the fight's picture (moved out of main() unchanged, D8)
  }

  // ---- Battle HUD strip overlay (interactive): drawn over the composed (frozen) field from the frame the strip's
  // iris arms (battle_hud_band_anim.md); CtBattleHudRender clips to the band $CA1E/$CA1F describe, which irises about
  // its centre. Phase 1 (command) is state-driven below; CT_BATTLEHUD_PHASE overrides. Never drawn outside fight.phase.
  fieldBattleHudFrame(fm);   // the battle HUD's strip and band.
  // ...and the defeat wait's fade (C0/02B5 `DEC $19`) dims the whole picture, the fight's last sprites with the field.
  if (g_frame.screen.over == 1) { const CtFrameScreen* scr = &g_frame.screen;
    if (scr->levelOver <= 0) memset(fm->fb, 0, (size_t)CAMW * CAMH * 3);
    else if (scr->levelOver < 15) for (size_t i = 0; i < (size_t)CAMW * CAMH * 3; i++) fm->fb[i] = (uint8_t)(fm->fb[i] * scr->levelOver / 15);
  }
  // The fight's level (fieldBlankFill), over everything it composes.
  if (g_frame.screen.over == 2) {
    const int br = g_frame.screen.levelOver;
    if (fm->mot->valid) g_frame.screen.motLevel = br;         // (the frames between dim what they redraw the same way)
    if (br <= 0) memset(fm->fb, 0, (size_t)CAMW * CAMH * 3);
    else if (br < 15) for (size_t i = 0; i < (size_t)CAMW * CAMH * 3; i++) fm->fb[i] = (uint8_t)(fm->fb[i] * br / 15);
    if (g_bwW) {                                     // (the widescreen's arena, the same)
      if (br <= 0) memset(g_bwFb, 0, (size_t)g_bwW * CAMH * 3);
      else if (br < 15) for (size_t i = 0; i < (size_t)g_bwW * CAMH * 3; i++) g_bwFb[i] = (uint8_t)(g_bwFb[i] * br / 15);
    }
  }
}


// The one door to the drawing: what g_frame holds becomes the picture in fm->fb. (A stage and the title, which take the whole
// screen with a video memory of their own, have theirs: frameStagePicture -> seq_pic.c, title_pic.c.)
void frameDraw(FieldMain* fm) {
  switch (g_frame.kind) {
    case CT_FRAME_WORLD: worldPictureDraw(fm); return;
    case CT_FRAME_MENU:  CtMenuPictureDraw(fm->fb, CtWordPackMenu(&g_frame.menu)); return;
  }
  framePictureBegin(fm);
  frameRoomDraw(fm);
  frameRoomDrawn(fm);
  frameOverlays(fm);
}

// The lines the V-IRQ blanks, and a stage's or a gate warp's picture in the room's place.
void frameStagePicture(FieldMain* fm) {
  if (g_frame.screen.blankFrom < CAMH) {                // the field's V-IRQ force blank (fieldBlankFill)
    memset(fm->fb + (size_t)g_frame.screen.blankFrom * CAMW * 3, 0, (size_t)(CAMH - g_frame.screen.blankFrom) * CAMW * 3);
    for (int y = g_frame.screen.blankFrom; y < CAMH; y++) CtMotFixRow(fm->mot, y);
    fieldMapHdBlank(fm, g_frame.screen.blankFrom);
  }
  if (g_frame.screen.halt)                                         // C0/2E1E: no layer on, `$2100` = 0F, `$4200` = 81 (no V-IRQ: 224 lines)
    for (size_t i = 0; i < (size_t)CAMW * CAMH * 3; i++) {
      const int v = g_frame.screen.halt >> (i % 3 * 5) & 31; fm->fb[i] = (uint8_t)(v << 3 | v >> 2); }
  if (fm->gate.native) {
    // The gate warp, native (the warp machine above opened it): one frame of its program -- vblank to vblank, as the
    // cartridge's under the rule -- then its picture. The frame it reaches `JML $C0:0000` inside the vblank draws nothing:
    // the screen keeps the last picture (g_gwPic). The SPC runs its frame with the field's (CtAudioFrame: it is not a
    // translated stage's bus).
    if (fm->gate.nativeState == 0) {
      stageWideBegin(0, 0, NULL);                    // (the widescreen's sides and the taller picture's lines: a mod)
      g_seqPicTunnel = CtGwarpTunnel(fm->gate.native);       // (the tunnel past the edge, and its disc in a frame between: mods)
      fm->gate.nativeState = CtGwarpFrame(fm->gate.native, g_gwWram, &g_stagePic);
      fieldDrawPureBegin(fm);                            // (the stage's step is done: from here on it is only drawn)
      if (fm->gate.nativeState == 0) CtSeqStagePicDraw(&g_stagePic, g_gwPic);
      stageWideEnd(); g_seqPicTunnel = NULL;
    }
    memcpy(fm->fb, g_gwPic, sizeof g_gwPic);
  }
  g_memmonStage = fm->gate.native ? g_gwWram : NULL;
  // ...but only once the sequence is open. Op 0xFF < $90 first runs its own fade inside the field's program (C0/3FBB-3FD1,
  // `DEC $19` a frame, then C0/0B4E's black on the jump's frame -- roomLeaveFadeStep) and only then jumps to C3:0000; until then
  // the picture is the field's, fading.
  if (fm->stage.id >= 0 && fm->stage.open != 0) {
    fieldSeqFrame(fm, &fm->f, fm->fb);   // the sequence stage's frame (moved out of main() unchanged, D8)
  }

  presentShot(fm->fb, CAMW, CAMH, fm->frameNo, (CtWramSys(fieldWram())[MR_FIELD_LOCATION] | (CtWramSys(fieldWram())[MR_FIELD_LOCATION + 1] << 8)), "field");
  if (stageHasPicture(fm)) fm->mot->valid = 0;   // a stage's own picture replaced the field's
}
