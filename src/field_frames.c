// field_frames.c - field.c main()'s small frame-loop blocks: the lockstep oracle's frame, a talk, the arena's apart and
// scroll, the animation tick, the frame legs, a stage's title, the state round trip, a cold reset, the BG windows and
// BG3 plane, the load's posts, the loader, the choice box, the fight's HUD, the battle test's shot and a stage end's
// reboot. Moved out of field.c unchanged (docs/ROADMAP.md D8).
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
#include "field_state.h"
#include "field_nmi.h"
#include "field_frames.h"
#include "field_ram.h"
#include "maphd.h"
#include "battle_ram.h"
#include "battle_fxwide.h"
#include "menu_ram.h"

// main()'s frame loop: the lockstep oracle's frame. Moved out unchanged (D8).
void fieldLockOracleFrame(FieldMain* fm) {
  if (g_lockOracle && fm->f.vm) {                       // one oracle frame per engine frame
    fieldLockFrame(fm->padSerial,
                   fm->frameNo, fm->tframes, 0, -1, -1);
    const uint8_t* w = g_lockOracle->ram;
    int L = CtScenePlayerObj(fm->f.vm);
    if (L >= 0) {                                   // lead sync at the ROM's own phase
      int lx = L * 2;
      int ox = g_lockPrevX, oy = g_lockPrevY;
      g_lockPrevX = w[0x1800 + lx] | (w[0x1801 + lx] << 8);
      g_lockPrevY = w[0x1880 + lx] | (w[0x1881 + lx] << 8);
      if (ox < 0) { ox = g_lockPrevX; oy = g_lockPrevY; }
      fm->px = ox / 16.0; fm->py = oy / 16.0;
      CtSceneSetActorPosF(fm->f.vm, L, fm->px, fm->py);
      CtVmWmaskExclude(0x7E1800 + (uint32_t)lx, 2);  // injected -> equal by construction
      CtVmWmaskExclude(0x7E1880 + (uint32_t)lx, 2);
    }
    { uint8_t* ms = CtSceneMem7E(fm->f.vm);              // the camera cells, same argument as --vmdiff
      if (ms) { ms[FR_CAM_LEFT] = w[FR_CAM_LEFT]; ms[FR_CAM_RIGHT] = w[FR_CAM_RIGHT];
                ms[FR_CAM_TOP] = w[FR_CAM_TOP]; ms[FR_CAM_BOTTOM] = w[FR_CAM_BOTTOM]; } }
    CtVmWmaskExclude(0x7E1D0A, 1); CtVmWmaskExclude(0x7E1D0C, 1);
    CtVmWmaskExclude(0x7E1D0E, 1); CtVmWmaskExclude(0x7E1D10, 1);
    CtVmWmaskFramePreW(fieldWram());                // after every injection
  }
}

// main()'s frame loop: the Confirm press's talk scan (C0/1AAC `LDA $F6 / BIT #80`). Moved out unchanged (D8).
void fieldTalkFrame(FieldMain* fm) {
  if ((fm->padNew & CT_PAD_CONFIRM) && fm->f.vm && fm->nameId < 0 && !fm->atbGate && !fm->gameOver && fm->mlBody) {  // (talk suppressed while naming / the ATB selector / game-over)
    // 1ABD `INX / STX $34`: spent, and not gated on $0162 (C0/1AAC is not the cursor arm's caller C0/1927). 1AB4 tests
    // $0134 alone, so a latch a box left at FFFF swallows the next A wherever it falls (1AC0 RTS) -- only from the
    // field's main loop: a fight runs bank CD and the latch stands. field_textbox_a_press.md.
    int pressSpent = !fm->battlePhase && fm->bx && fm->bx[FR_TEXTBOX_WAIT] == 0xFF && fm->bx[FR_TEXTBOX_WAIT + 1] == 0xFF;
    if (pressSpent) { uint8_t* wx = CtSceneMem7E(fm->f.vm); wx[FR_TEXTBOX_WAIT] = 0; wx[FR_TEXTBOX_WAIT + 1] = 0; }
    if (fm->decSt == 2) {
      fieldDecisionFrame(fm);   // the decision box's state 2 (moved out of main() unchanged, D8)
    } else if (fm->tbWaiting && fm->isChoice) {                        // a choice's prompt page
      if (fm->tbPage + 1 < fm->tbN) { fm->tbPage++; fm->tbReveal = 0; fm->choiceSel = 0; fm->tbLineStepDue = 0; fm->tbBreakAt = -1; fm->tbBufPos = -1; fm->tbBufN = 0;
                              CtSceneTextboxPage(fm->f.vm); }
      // C0/201C-2031: with $0162 = 1 and no code left ($0215 = 0) state 7 arms the cursor this frame and reads no press; a
      // press still held takes the option on the next one (C0/1AF2). textbox.md, "The press on the frame the text ends".
      else if (fm->decSt != 1 || fm->bx[BR_MSG_ENGINE_ANSWER] != 0) CtSceneAdvance(fm->f.vm);
    } else if (fm->tbWaiting) {                                    // plain text
      if (fm->tbMore) {
        CtSceneTextboxPage(fm->f.vm);                                      // 2086: state 8 -- the page ramp
        fm->tbLineStepDue = 0; fm->tbBreakAt = -1;
        fm->tbLine = fm->tbLast + 1; fm->tbReveal = 0; fm->tbPageFollowed = 1;         // 1FB4 JSR C0/20B2: the line buffer clears
        fm->tbBufPos = -1; fm->tbBufN = 0;
      } else if (fm->chestBox) {                                   // the host box: no script to advance, but
        CtSceneTextboxCloseArm(fm->f.vm);                          // the same machine: 2081 `LDA #0D / STA $29`, the
                                                               // ramp (tbMachineTick) from its next frame
      } else CtSceneAdvance(fm->f.vm);                             // $0129/$0126/$0154.5 at the end (204D)
    } else if (fm->bx && fm->bx[FR_PLAYER_CONTROL] != 0 && !pressSpent) {
      // C0/1AC1 `LDA $1F / BNE ->1AC6 / RTS`: with $011F == 0 (op 0xE3 00) the handler returns before the probes. With
      // $0134 == 0 it probes even with a box on screen; C0/5AC5's `LDA $1C00,X / CMP #02 / BCC ->5B1E` declines the
      // invoke. The action probe is C0/1CFC (CtSceneActionProbe): 28 px along the faced axis, 12 px to either side
      // (#01C0 / #00C0 in 12.4), first hit from the highest index down. field_textbox_a_press.md,
      // field_action_probe.md.
      int nact = CtSceneActorCount(fm->f.vm);
      int hit = CtSceneActionProbe(fm->f.vm, fm->pObj, fm->pfac);
      // The probe is geometry + the ROM's liveness gates ($0F00, $1100 bit 7, self). Whether the object has a
      // runnable fn1 is the invoke's business (C0/5AC5, CtSceneActivate declines), so an in-range object with
      // an empty fn1 absorbs the press, as on hardware.
      if (dbg.actDbg) {
        fprintf(stderr, "[act f%d] player(%d,%d) face=%d -> hit=%d. candidates:\n", fm->frameNo, (int)fm->px, (int)fm->py, fm->pfac, hit);
        for (int i = 0; i < nact; i++) {
          if (i == fm->pObj || !CtSceneActorActivatable(fm->f.vm, i)) continue;
          int pl, sp, ax, ay, fa; CtSceneActor(fm->f.vm, i, &pl, &sp, &ax, &ay, &fa);
          fprintf(stderr, "   obj%d at(%d,%d) spr=%d\n", i, ax, ay, sp);
        }
      }
      if (hit >= 0) {
        // Note: the NPC is not turned toward the player here. An NPC faces the player on talk only through
        // its script (op 0xA9/0xA8 in the activate response), in step with the animation it sets.
        CtSceneActorSetFacing(fm->f.vm, fm->pObj, fm->pfac);    // sync the player's facing so the activate's op
                                                 // 0x24 (GetPcFacing) reads it -- the bell minigame
                                                 // gates on facing==0 (north); stale facing = no start
        CtSceneActivate(fm->f.vm, hit);
      }
      // C0/1ADC BRL ->C0/1DF4, the treasure probe: the A handler's fall-through. The object probe's result
      // does not gate it (1AD3 BCC ->1ADC skips only the invoke), so it runs on every A press.
      fieldTreasureProbe(&fm->f, fm->scene, fm->px, fm->py, fm->pfac);
    }
  }
}

// The map part's edge (frame.h CtFrameEdge), from the room, the margins (a mod) and the frame's backgrounds.
static void fieldFrameEdgeFill(CtFrameEdge* e, const Field* f, int haveLayers) {
  int a, b; fieldWideMask(f, 0, &a, &b);
  e->x0 = f->mx0; e->x1 = f->mx1; e->y0 = f->my0; e->y1 = f->my1;
  e->wrapX = a < -(1 << 29); e->wrapY = f->my1 - f->my0 > f->H;
  e->ext = hostWideW() > CAMW ? fieldWideExtFrame(f) : NULL;
  e->bg = haveLayers ? fieldBeyondLayers() : 0;
  e->bgX = e->wrapX ? 0 : e->bg;
  const int cv = fieldSteamCovers(f->loc);
  e->bgL = !e->ext && (cv & 1) ? 0 : e->bgX; e->bgR = !e->ext && (cv & 2) ? 0 : e->bgX;
  e->cutL = -(1 << 30); e->cutR = 1 << 30;
  if (e->ext) {
    int lo, hi; fieldWideExtCols(e->ext, &lo, &hi);
    e->cut = cv & 3; if (cv & 1) e->cutL = lo; if (cv & 2) e->cutR = hi;
  }
}

// The canvas pixels this frame's passes read, composed before the first of them (map_layers.h CtMapCanvasNeed): the picture's
// -- its sides and extra lines, a fight's where the room's edge leaves its view, its raise --, as far as a line record
// moves a row, and 32 more all round: the frames between uncover the map at a camera up to 32 pixels away (motion.c), and the
// mosaic takes the line above.
static void fieldMapNeed(const CtFrameMap* m, const FieldMain* fm) {
  const int wide = fm->battlePhase && hostWideW() > m->cw ? hostWideW() - m->cw : 0, tall = hostPicH() > CAMH ? hostPicH() - CAMH : 0;
  const int left = wide ? fieldWideViewX(&fm->f, hostWideW(), fm->camx) : 0;   // (a fight's camera is its view's)
  const int fight = fm->battlePhase && tall, top = fight ? fieldTallViewYOf(fm, hostPicH()) : tall;
  int x0 = 0, x1 = 0, y0 = 0, y1 = 0;
  for (int y = 0; y < CAMH; y++)
    for (int k = 0; k < 4; k += 2) {
      const int dx = m->lineD[y][k], dy = m->lineD[y][k + 1];
      if (dx < x0) x0 = dx; if (dx > x1) x1 = dx; if (dy < y0) y0 = dy; if (dy > y1) y1 = dy;
    }
  CtMapCanvasNeed(m->camX - left + x0 - 32, m->camY - top + y0 - 32, m->cw + wide + x1 - x0 + 64, m->ch + (fight ? tall : 2 * tall) + m->bRaise + y1 - y0 + 64);
}

// The frame's map part (frame.h CtFrameMap): the bake's planes, borrowed from the scene handle, and the crop's state as
// main()'s compose has them -- once a frame, after the last bake (field.c's main site, after the tile copies' and the
// loads') and after the crop's inputs (the camera, the widescreen's shift, the fight's line records). A pure read: it
// writes nothing but the part.
void fieldFrameMapFill(CtFrameMap* m, const FieldMain* fm) {
  memset(m, 0, sizeof *m);
  void* sd = fm->f.sd;
  m->gen = CtFieldSceneBakeGen(sd);
  m->W = fm->f.W; m->H = fm->f.H; m->rgb = fm->f.base; m->fgPrio = fm->f.prio;
  if (sd) {
    const CtMapCanvas* cv = CtMapCanvasOf(sd);
    if (cv) {
      m->cov = cv->cov; m->covW = cv->W; m->covH = cv->H; m->motCov = cv->mot; m->mainLvl = cv->mainLvl; m->subLvl = cv->subLvl;
      m->mainPre = cv->pre;
      if (cv->m.s.subT) { m->subRgb = cv->sub; m->subCov = cv->subCov; m->bakeBlend = cv->m.s.blendEn; m->bakeSubOp = cv->m.s.subOp; m->bakeHalf = cv->m.s.half; }
      if (CtFieldSceneObjSub(sd, &m->objSubBlend, &m->objSubOp, &m->objSubHalf, &m->objSubBoth)) m->objSubPre = cv->pre;
    }
    CtFieldSceneLayerOffsetsBaked(sd, &m->o2x, &m->o2y, &m->o3x, &m->o3y);
    CtFieldSceneScreenLayers(sd, &m->mainT, &m->subT, &m->mathEn);
    m->mathByte = CtFieldSceneMathByte(sd);
    // The six layers apart are built on demand, after each bake: only when a mod's picture takes them -- the field's sides or
    // a fight's (whose wideW stays 256), the extra lines, the frames between.
    static CtSceneLayers layers;
    if (fm->wideW > CAMW || (fm->battlePhase && hostWideW() > CAMW) || hostPicH() > CAMH || hostBetween(fm->pr)) {
      if (CtFieldSceneLayers(sd, &layers)) { m->layers = &layers; CtMapHdRef(sd, &layers); }
      fieldFrameEdgeFill(&m->edge, &fm->f, m->layers != NULL);
      fieldFightDark(CtFieldScenePalette(sd), fm->battlePhase != 0, m->edge.dark);
    }
  }
  m->camX = fm->camx; m->camY = fm->camy; m->cw = fm->cw; m->ch = fm->ch;
  m->wideW = fm->wideW; m->wideX = fm->wideX; m->fillHold = fm->fillHold; m->bRaise = fm->bRaise;
  m->lineShift = fm->arenaShift;
  for (int y = 0; y < CAMH && y < 224; y++) {
    for (int k = 0; k < 4; k++) m->lineD[y][k] = arenaD[y * 4 + k];
    m->lineRow[y] = arenaRow[y];
  }
  if (sd) { fieldMapNeed(m, fm); CtMapVerify(sd, fm->frameNo, fm->f.loc); }
}

// The layers of the frame's map, for the passes that work a pixel out from them (map_layers.h); NULL when there is no
// bake or it is not the map's size. Built when first asked for after a bake.
const CtMapLayers* fieldMapLayers(const FieldMain* fm, const CtFrameMap* map) {
  static CtMapLayers ml;
  if (!fm->f.sd || !map->rgb || !CtFieldSceneMapLayers(fm->f.sd, &ml) || ml.W != map->W || ml.H != map->H) return NULL;
  return &ml;
}
// The map inside window 1 (frame.h CtFrameWindows.map), once the window's rows are known: BG1 / BG2's window, or BG3's.
void fieldWindowMapFill(CtFrameWindows* fw, const FieldMain* fm, const CtFrameMap* map) {
  fw->map = (fw->bgOn || fw->bg3On) ? fieldMapLayers(fm, map) : NULL;
  if (!fw->map) fw->bg3On = 0;
  fw->mapOff = !fw->map ? 0 : fw->bg3On ? 0x04 : fw->bgMask;
  fw->mapPart = fw->map && fw->mapOff != 0x03;
}

// The frame's screen level and palette parts (frame.h CtFrameScreen, CtFramePalette). The level is filled where main()'s
// compose and the overworld's frame compute it; the palette wherever the field's CGRAM image (g_fieldCgram) is written --
// the field NMI's upload C0/712E and a seed's page (fieldMapFromWram) -- so the part is that image, word for word.
CtFrameScreen g_frameScreen = { 15, 15, 0, 224, 15 };
CtFramePalette g_framePalette;
void fieldFramePaletteFill(CtFramePalette* p, const uint8_t* cgram) {
  for (int i = 0; i < 256; i++) ctFramePaletteSet(p, i, (uint16_t)(cgram[i * 2] | (cgram[i * 2 + 1] << 8)));
  p->valid = 1;
}

// main()'s frame loop: the arena rows whose two layers move apart. Moved out unchanged (D8). The map, its planes, the math
// the bake took and the rows' records are the frame's map part (frame.h CtFrameMap); BG2's own pixel is the
// map's without BG1 and BG3, or BG2 alone where only the sub screen has it (map_layers.h).
void fieldArenaApartFrame(FieldMain* fm, const CtFrameMap* map) {
  if (map->lineShift && arenaApartOk) {                  // the rows whose two layers moved apart (above): mixed from each
    int any = 0;
    for (int y = 0; y < map->ch && !any; y++)
      any = map->lineRow[y] >= 3 && (map->lineD[y][0] != map->lineD[y][2] || map->lineD[y][1] != map->lineD[y][3]);
    if (any) {
      const int be = map->mathEn, so = (map->mathByte & 0x80) != 0, hf = (map->mathByte & 0x40) != 0;
      const uint8_t* mainPre = map->mainPre;
      const uint8_t* mcov = map->cov;
      const int apartTm = map->mainT;
      const int apartBk = map->mathByte & 0x20;                            // CGADSUB bit 5: the backdrop's math
      const CtMapLayers* ml = fieldMapLayers(fm, map); CtMapLayers sub;
      const int apartOff = (apartTm & 0x02) ? 0x05 : 0;                    // BG2 alone: on the main screen,
      if (ml && !apartOff) { CtMapLayersAlone(ml, 0x02, &sub); ml = &sub; }   //   or the sub's only
      if (mainPre && mcov && ml && map->covW == map->W && map->covH == map->H)
        for (int y = 0; y < map->ch; y++) {
          const int16_t* ld = map->lineD[y];
          if (map->lineRow[y] < 3 || (ld[0] == ld[2] && ld[1] == ld[3])) continue;
          for (int x = 0; x < map->cw; x++) {
            size_t p1 = ctFrameMapWrap(map, map->camX + x + ld[0], map->camY + y + ld[1]);
            size_t p2 = ctFrameMapWrap(map, map->camX + x + ld[2], map->camY + y + ld[3]);
            uint8_t* d = fm->fb + ((size_t)y * g_fw + x) * 3;
            CtMapPixel bg2; CtMapPixelAt(ml, apartOff, (int)(p2 % (size_t)map->W), (int)(p2 / (size_t)map->W), &bg2);
            const uint8_t* c2 = bg2.rgb;
            const uint8_t* c1 = mainPre + p1 * 3;
            int mb = 0x01;                                                     // the main pixel's layer: BG1's
            if (!(mcov[p1] & 1)) {                                             // BG1 clear here: the main screen's
              if (apartTm & 0x02) { memcpy(d, c2, 3); continue; }              //   next layer, BG2 at its own place
              mb = 0x20;                                                       //   (no math on it), or the backdrop
            }
            if (!((be | apartBk) & mb)) { memcpy(d, c1, 3); continue; }        // no math on that layer
            for (int k = 0; k < 3; k++) {
              int m5 = c1[k] >> 3, s5 = c2[k] >> 3, o5 = so ? m5 - s5 : m5 + s5;
              if (hf) o5 >>= 1;
              o5 = o5 < 0 ? 0 : o5 > 31 ? 31 : o5;
              d[k] = (uint8_t)((o5 << 3) | (o5 >> 2));
            }
          }
        }
    }
  }
}

// main()'s frame loop: the anim tick for all actors. Moved out unchanged (D8).
void fieldAnimTickFrame(FieldMain* fm) {
  for (int i = 0; i < fm->nact; i++) {                     // anim tick for all actors (blocking
    int pl, sp, ax, ay, fa;                            // anime-once must finish even when the
    CtSceneActor(fm->f.vm, i, &pl, &sp, &ax, &ay, &fa);    // actor is culled off-screen)
    int mv = CtSceneActorMoving(fm->f.vm, i);
    if (dbg.posAll) { int _mp = 0; int _ip = CtSceneObjIp(fm->f.vm, i, &_mp);
      int _am=0,_ai=0,_il=0,_lp=0,_sf=0; CtSceneActorAnim(fm->f.vm, i, &_am, &_ai, &_il, &_lp, &_sf);
      fprintf(stderr, "POS f%d obj%d at(%d,%d) tile(%d,%d) mode=%02X moving=%d ip=%04X anim=%d/%d\n", fm->frameNo, i, ax, ay, ax/16, ay/16, CtSceneActorMode(fm->f.vm, i) & 0xFF, mv, _ip & 0xFFFF, _am, _ai); }
    // Render from $0F01,X: the anim drain (C0/CA76 -> C0/CAD9) writes each object's current OAM assembly frame there
    // every tick ($FF = "no frame yet"); the host ticker (animTickActor, a model of C0/C98A/CA0F) is the fallback without
    // the ROM image. Class 3 ($1201,X & 3 = 3) never goes through the drain: it shows frame 0, which C0/E12A staged when
    // op 0x83 loaded it (C0/47DC), also under the $FF the latch C0/A88D writes later (A902). anim_drain_cad9.md.
    if (CtSceneFrameLegsOn() && i != fm->pObj && (CtSceneMem7E(fm->f.vm)[0x1201 + i * 2] & 3) == 3) { fm->actorAf[i] = 0; continue; }
    // THE DRAW GATE: the draw pass draws an object on C0/B701's carry alone (C0/B309 `JSR C0/B701 / BCC -> draw / RTS`).
    // After the tick's draw pass (move.c CtAnimDrawPass) `$1B00,X` bit 7 is "on the screen": the latch C0/A88D zeroes the
    // counter (A8FD) and every drawing arm leaves bit 7 set. `$0F01,X` is the drain's own byte: the host writes nothing
    // there. anim_drain_cad9.md.
    if (CtSceneFrameLegsOn() && i != fm->pObj && !(CtSceneMem7E(fm->f.vm)[0x1B00 + i * 2] & 0x80)) { fm->actorAf[i] = -1; continue; }   // (THE DRAW GATE)
    if (CtSceneFrameLegsOn() && i != fm->pObj) {
      uint8_t f01 = CtSceneMem7E(fm->f.vm)[0x0F01 + i * 2];
      if (f01 == 0xFF && CtAnimShownFrame(i) != 0xFF) { fm->actorAf[i] = CtAnimShownFrame(i); continue; }   // the template on the screen
      if (f01 != 0xFF) {
        // A sprite staged over several drain visits shows its new frame when the LAST one writes the template and
        // queues the tiles, not at the commit: class 1 commits `$0F01,X` in pass 1 (C0/D28A, `$1B00,X` -> 1) and
        // finishes in pass 2 (C0/D30D); class 2 commits in p0 and finishes in p2 (`$1B00,X` 1, 2 on the way). Until
        // then the picture is the template's frame (move.c CtAnimShownFrame). `$1780,X` = 3 is class 1's one-visit arm.
        const uint8_t* am7 = CtSceneMem7E(fm->f.vm);
        int acls = am7[0x1201 + i * 2] & 3, apass = am7[0x1B00 + i * 2] & 0x7F;
        uint8_t ashown = CtAnimShownFrame(i);
        if (ashown != 0xFF && am7[0x1780 + i * 2] != 3 &&
            ((acls == 1 && apass == 1) || (acls == 2 && (apass == 1 || apass == 2)))) f01 = ashown;   // (THE TEMPLATE'S FRAME)
        fm->actorAf[i] = f01; continue;
      }
    }
    int am, ai, ail, alp, ast;
    int agen = CtSceneActorAnim(fm->f.vm, i, &am, &ai, &ail, &alp, &ast);
    uint32_t al = 0; const uint8_t* an = CtAssetGet(&fm->assets, CT_ASSET_SPRITEANIM, (uint32_t)sp, &al);
    int done = 0;
    fm->actorAf[i] = animTickActor(&fm->animPlay[i], an, al, am, ai, ail, alp, ast, agen, mv,
                               0, CtSceneActorMoveAnim(fm->f.vm, i), fa, &done);   // NPCs never run
    if (done) CtSceneAnimFinished(fm->f.vm, i);
    // $0F01,X mirror: the ROM's render pipeline writes each object's current OAM assembly frame
    // to $0F01,X every frame; the battle staging (C0/0557 +4 'prio') reads it. Maintain it in the
    // $7E image so the consumer reads the live pose as the ROM does.
    if (i != fm->pObj && !CtSceneFrameLegsOn()) CtSceneMem7E(fm->f.vm)[0x0F01 + i * 2] = (uint8_t)fm->actorAf[i];   // (NOT UNDER THE LEGS)
  }
}

// main()'s frame loop: the frame legs' check. Moved out unchanged (D8).
void fieldFrameLegsFrame(FieldMain* fm) {
  if (CtSceneFrameLegsOn() && fm->f.vm && fm->n > 1 && !(dbg.drawListOff && *dbg.drawListOff == '0')) {   // CT_DRAWLIST=0: the Y sort (A/B)
    const uint8_t* m7 = CtSceneMem7E(fm->f.vm);
    int dkey[64], ok = 1, pos = 0;
    for (int i = 0; i < 64; i++) dkey[i] = 1;          // 1 = not in the list (every list key is <= 0)
    for (int Y = 0x7E; Y >= 0 && ok; Y -= 2)           // B2A5 LDY #007E ... B2C0 DEY / DEY / BPL
      for (int o = m7[0x0E00 + Y], g = 0; !(o & 0x80); o = m7[0x0E81 + o]) {   // B2A8 / B2B4 LDA $0E81,X
        if ((o & 1) || o / 2 >= 64 || dkey[o / 2] != 1 || ++g > 64) { ok = 0; break; }
        dkey[o / 2] = -(pos++);                        // walked first = front = drawn last
      }
    // ...and what the list does not hold, the ROM does not draw: C0/B2A5 emits the walk and nothing else
    // (field_draw_list_order.md sec. 4), e.g. the host's lead with $0F00 clear (C0/A921 unlinked him) and class-7
    // triggers, whose latch C0/A947 stores without linking them (A86B; C0/B0E6 skips them, B0F8). The menu's reload
    // rebuilds the list as C0/286C does (CtSceneMenuReloadObjects).
    if (ok) {
      int w = 0;
      for (int k = 0; k < fm->n; k++) {
        int o = fm->order[k] < 0 ? fm->pObj : fm->order[k];
        if (o < 0 || o >= 64 || dkey[o] == 1) {
          if (dbg.drawListDbg)
            fprintf(stderr, "[drawlist] f%d loc=%03X obj%d (lead %d) is not in $0E00's list: not drawn ($0E01=%02X $0F00=%02X $1100=%02X)\n",
                    fm->frameNo, m7[MR_FIELD_LOCATION] | (m7[MR_FIELD_LOCATION + 1] << 8), o, fm->pObj, o >= 0 && o < 64 ? m7[0x0E01 + o * 2] : 0,
                    o >= 0 && o < 64 ? m7[0x0F00 + o * 2] : 0, o >= 0 && o < 64 ? m7[FV_OBJ_STATE + o * 2] : 0);
          if (fm->sten[k]) fm->nSten--;
          continue;
        }
        fm->order[w] = fm->order[k]; fm->oy[w] = dkey[o]; fm->lay[w] = fm->lay[k]; fm->sten[w] = fm->sten[k]; w++;
      }
      fm->n = w;
    }
    if (!ok && dbg.drawListDbg)
      fprintf(stderr, "[drawlist] f%d loc=%03X the Y sort: $0E00's chain is malformed\n", fm->frameNo, m7[MR_FIELD_LOCATION] | (m7[MR_FIELD_LOCATION + 1] << 8));
  }
}

// main()'s frame loop: a stage's title intro. Moved out unchanged (D8).
void fieldStageTitleFrame(FieldMain* fm) {
  if (fm->seqOpen > 0 && !fm->raceOn && !fm->endOn && titleIntro.done && fm->pendStateLoc < 0) {   // (titleIntro keeps the last machine's done flag)
    uint8_t* w = CtWramSys(fieldWram());
    CtTitleIntroDriverReset(&titleIntro, (uint8_t)fm->seqId);     // 302A's teardown `JSR $3177` (skipped for $0384 bit 5)
    CtSceneSequenceDone(fm->f.vm);
    if (fm->seqId == 2) {
      printf("sequence: $7E:34C2 fade done ($038D %02X->00, %d frames) -> $7E:0000=1, reboot\n",
             fm->seqBri0, titleIntro.frame - fm->seqFadeAt);
      // Three posts only: the setup's song ($7E:5AA5), the exit's fade ($34AB) and the stop
      // ($34D5). A fourth would mean C3/09A4's watcher had fired, i.e. $0389 was never latched.
      printf("title-sound: %d post(s), $2143 wait %d frame(s)\n", g_titlePosts, g_titleSpinFrames);
    } else
      printf("sequence: entry %d done ($7E:34E3 -> $7E:0000=1) after %d frames -> reboot\n",
             fm->seqOpen - 1, titleIntro.frame + 1);
    // ...and the load is that same frame's: the reboot's NMI-off stretch runs straight from the end, so its sound posts
    // start STAGE_END_SPC_LEAD past the vblank (the NMI's work to `7E:302A`, 302A -> 303B's `JML C0:0000` with $3177
    // skipped by $0384 bit 5, and C0:0000 -> C0/0B86 -> C0/1B73's JSL). The deferral above (the load's posts before
    // the frame's slice) takes it. A teardown that runs $3177 posts its five resets first, in this frame, and the
    // load's follow them by STAGE_TEARDOWN_SPC_LEAD.
    g_stageRebootLoad = (fm->seqId & 0x20) ? 1 : 2;
    fm->seqOpen = 0;
    FIELD_REBOOT_PEND(w);                                          // 7E:303B JML $C0:0000, $0100 unchanged
  }
}

// main()'s frame loop: the CT_STATEROUND save/load round trip. Moved out unchanged (D8).
void fieldStateRoundTrip(FieldMain* fm) {
  if (fm->f.vm && dbg.stateRound && fm->frameNo == atoi(dbg.stateRound)) {
    const char* sp = "ct_roundtrip.state";
    uint8_t* w7 = CtWramSys(fieldWram());
    double plr[4] = { fm->px, fm->py, (double)fm->pz, (double)fm->pfac }, plr2[4] = { 0, 0, 0, 0 };
    uint32_t f0 = ctFnv32(w7, 0x20000);
    int saved = fieldStateSave(fm->f.vm, sp, plr);
    for (int i = 0; i < 0x20000; i += 977) w7[i] ^= 0x5A;      // a coprime stride: every page poisoned
    uint32_t fp = ctFnv32(w7, 0x20000);
    int loaded = fieldStateLoad(fm->f.vm, sp, plr2);
    uint32_t f1 = ctFnv32(w7, 0x20000);
    printf("stateroundtrip: f%d save=%s poisoned=%s load=%d image=%s player=(%g,%g)\n",
           fm->frameNo, saved ? "ok" : "FAIL", fp != f0 ? "yes" : "NO", loaded,
           f1 == f0 ? "MATCH" : "DIFFER", plr2[0], plr2[1]);
    fflush(stdout);
    remove(sp);
    fm->running = 0;
  }
}

// main()'s frame loop: the cold reset (C0/000E). Moved out unchanged (D8).
void fieldColdResetFrame(FieldMain* fm) {
  if (fm->coldResetReq) {
    g_padResetAsk = 0;                                     // (whatever reset the machine, the player's request is met)
    uint8_t* cw = fieldColdInit(fm->audio, fm->coldResetWhy, fm->frameNo, &fm->coldResetCyc, &fm->coldResetWall);
    fm->coldResetHold = 1; fm->fadeBri = 0;
    fieldMenuAbandon(fm);                              // (the reset left a menu: its visit does not come back)
    fieldWorldAbandon(fm);                             // (...nor the world map's, the time gauge's, an exit's)
    fieldVisitsAbandon(fm);                            // (...nor a fight's, a stage's, a gate's, a room change's)
    // C0/0066 `LDX $0100` -- a field location, since the clear left it 0: the reboot handler's own field arm
    // (`if (rebootReq)`), taken here because that handler has already run this frame. The reset's CPU time is owed
    // as the load's black frames (coldResetCyc), so no host frame may sit between the JML and the load.
    { int rl = cw[MR_FIELD_LOCATION] | (cw[MR_FIELD_LOCATION + 1] << 8), rtx = cw[MR_FIELD_LEAD_TILE_X], rty = cw[MR_FIELD_LEAD_TILE_Y], rb = cw[MR_FIELD_LEAD_FACING];
      fm->pendKind = 1; fm->pendDest = rl;
      fm->pendX = (rtx * 256 + ((rb & 0x04) ? 0x00 : 0x80)) / 16.0;
      fm->pendY = (rty * 256 + ((rb & 0x08) ? 0x7F : 0xFF)) / 16.0;
      fm->pendTileX = rtx; fm->pendTileY = rty; fm->pendFac = rb & 3;
      fm->pendHasFlags = 1; memcpy(fm->pendFlags, cw + 0x10000, 0x200);
      fm->fade = 1;
      printf("reboot: JML C0:0000 -> loc %03X tile(%d,%d) bits%02X\n", rl, rtx, rty, rb); }
    fm->gameOver = 0; fm->goPhase = 0;
  }
}

// CT_FIGHT_LINES_DUMP=<file>: every picture's lines in ct --peek's PEEK_LINES format (tools/fight_lines_cmp.py).
static void fightLinesDump(const CtFrameFight* F, int frameNo) {
  static FILE* f = NULL; static int asked = 0;
  if (!asked) { asked = 1; const char* p = getenv("CT_FIGHT_LINES_DUMP"); f = p && *p ? fopen(p, "wb") : NULL; }
  if (!f || !F->on) return;
  uint16_t rec[CT_FIGHT_LINES][11]; const uint32_t n = (uint32_t)frameNo;
  for (int l = 0; l < CT_FIGHT_LINES; l++) {
    const CtFrameFightRegs* R = &F->regs[l]; uint16_t* r = rec[l];
    for (int k = 0; k < 4; k++) r[k] = (uint16_t)((F->words[k] + F->scroll[l][k]) & 0x3FF);
    r[4] = (uint16_t)F->mosSrc[l]; r[5] = (uint16_t)(R->fixR | (R->fixG << 5) | (R->fixB << 10));
    r[6] = (uint16_t)((R->cgwsel & 0xFF) | ((R->cgadsub & 0xFF) << 8)); r[7] = (uint16_t)((R->TM & 0x1F) | ((R->TS & 0x1F) << 8));
    r[8] = (uint16_t)(F->fx != 0); r[9] = (uint16_t)(R->hs3 & 0x3FF); r[10] = (uint16_t)(R->vs3 & 0x3FF);
  }
  fwrite(&n, 4, 1, f); fwrite(rec, sizeof rec, 1, f); fflush(f);
}
// The fight's lines (frame.h CtFrameFight), once a picture and before its first reader: from the tables the picture has -- a
// window the V-IRQ installed this frame is the next picture's (CtBattlePictureTables).
void fieldFightLinesFill(FieldMain* fm) {
  const int fight = fm->f.vm && (fm->battlePhase || (fm->battleTest && fm->btBattleFrame && fm->btBattleFrame == fm->frameNo));
  { const int w = hostWideW(), H = hostPicH(), wide = fight && fm->battlePhase && w > CAMW;   // (a mod: the picture its circles leave)
    const int left = wide ? fieldWideViewX(&fm->f, w, fm->camx) : 0, up = (wide && H > CAMH ? fieldTallViewYOf(fm, H) : 0) + fm->bRaise;
    CtBattleFxPicture(-left, -up, wide ? w - left : -left, H - up); }
  if (fight && fm->battlePhase) CtBattlePictureTables(&fm->liveHost, 1);
  CtBattleLinesFill(&g_frameFight, fight ? CtSceneMem7E(fm->f.vm) : NULL, &fm->liveHost);
  if (fight && fm->battlePhase) CtBattlePictureTables(&fm->liveHost, 0);
  fightLinesDump(&g_frameFight, fm->frameNo);
}

// main()'s frame loop: the battle arena's scroll records. Moved out unchanged (D8).
void fieldArenaScrollFrame(FieldMain* fm) {
  if (fm->arenaShift) {
    fieldArenaLines(arenaD, arenaRow);
    static int apartSaid = 0;
    // ...unless the room is BG1 over BG2 with BG1's math against a sub screen of BG2 alone (the one setup measured): then
    // a row is BG2's pixel at BG2's place and BG1's own pixel (the main screen before its math) at BG1's, mixed in the
    // base draw below. BG2 on the sub screen alone (TM 11) is the same mix: a layer is scrolled by its own line records
    // whichever screen it is on. battle_fx_streamer.md.
    { int mt = 0, st = 0, me = 0;
      arenaApartOk = 0;
      if (fm->f.sd && CtFieldSceneScreenLayers(fm->f.sd, &mt, &st, &me)
          && (mt & 0x01) && !(mt & 0x04) && (me & 0x07) == 0x01 && (st & 0x07) == 0x02 && !g_bMosOn)
        arenaApartOk = 1; }
    for (int y = 0; y < fm->ch; y++)
      if ((arenaRow[y] == 1 || arenaRow[y] == 2) && arenaApartOk   // one layer on the arena's records, the other on a program's table (the Core's
               && (arenaD[y * 4] != arenaD[y * 4 + 2] || arenaD[y * 4 + 1] != arenaD[y * 4 + 3])) arenaRow[y] = 4;   // waving halo: BG2's line records are the effect program's sines): apart too
      else if (arenaRow[y] != 3) arenaD[y * 4] = arenaD[y * 4 + 1] = 0;   // not the arena's records (the HUD band: drawn by the port itself)
      else if (arenaD[y * 4] != arenaD[y * 4 + 2] || arenaD[y * 4 + 1] != arenaD[y * 4 + 3]) {
        if (!apartSaid) { apartSaid = 1;
          fprintf(stderr, "arena: f%d row %d BG1 moves (%d,%d) and BG2 (%d,%d) -- the field canvas holds both layers in one picture; "
                          "rows like it keep the staged view\n", fm->frameNo, y, arenaD[y * 4], arenaD[y * 4 + 1], arenaD[y * 4 + 2], arenaD[y * 4 + 3]); }
        if (!arenaApartOk) arenaD[y * 4] = arenaD[y * 4 + 1] = 0;
      }
    for (int y = 0; y < fm->ch; y++) {                   // (the mod's lines: the nearest arena row's, towards the middle first)
      if (!fillArena[y] || arenaRow[y] == 3) continue;
      int dir = y < CAMH / 2 ? 1 : -1;
      for (int d = 1; d < CAMH; d++) {
        int a = y + dir * d, b = y - dir * d, s = (a >= 0 && a < CAMH && arenaRow[a] == 3) ? a
                                                  : (b >= 0 && b < CAMH && arenaRow[b] == 3) ? b : -1;
        if (s >= 0) { arenaD[y * 4] = arenaD[s * 4]; arenaD[y * 4 + 1] = arenaD[s * 4 + 1]; break; }
      }
    }
    if (getenv("CT_BATTLE_SHAKETRACE")) {               // the rows the battle scroll moves this frame
      int nz = 0, fy = -1;
      for (int y = 0; y < fm->ch; y++) if (arenaD[y * 4] | arenaD[y * 4 + 1]) { nz++; if (fy < 0) fy = y; }
      if (fm->frameNo % 60 == 0) { int mt = 0, st = 0, me = 0, ap = 0, r2 = 0, mn = 0, mx = 0;
        if (fm->f.sd) CtFieldSceneScreenLayers(fm->f.sd, &mt, &st, &me);
        for (int y = 0; y < fm->ch; y++) { ap += arenaRow[y] >= 3 && (arenaD[y * 4] != arenaD[y * 4 + 2] || arenaD[y * 4 + 1] != arenaD[y * 4 + 3]);
          r2 += arenaRow[y] == 2; if (arenaD[y * 4 + 2] < mn) mn = arenaD[y * 4 + 2]; if (arenaD[y * 4 + 2] > mx) mx = arenaD[y * 4 + 2]; }
        fprintf(stderr, "arenarow f%d row100=%d d=(%d,%d,%d,%d) ok=%d TM=%X TS=%X math=%X apart=%d rows2=%d bg2dx=%d..%d\n", fm->frameNo,
                arenaRow[100], arenaD[400], arenaD[401], arenaD[402], arenaD[403], arenaApartOk, mt, st, me, ap, r2, mn, mx);
        for (int y = 0; y < 5; y++)
          fprintf(stderr, "arenatop f%d row%d=%d d=(%d,%d,%d,%d)\n", fm->frameNo, y, arenaRow[y], arenaD[y * 4], arenaD[y * 4 + 1], arenaD[y * 4 + 2], arenaD[y * 4 + 3]); }
      if (nz) fprintf(stderr, "arenashift f%d rows=%d first=%d (%d,%d)\n", fm->frameNo, nz, fy, arenaD[fy * 4], arenaD[fy * 4 + 1]);
    }
  } else memset(arenaD, 0, sizeof arenaD);
}

// main()'s frame loop: the BG1/BG2 window's picture. Moved out unchanged (D8). The map without the layers the window takes
// off (CtFrameWindows.map), cropped as the frame's map is (frame.h CtFrameMap).
void fieldBgWindowFrame(FieldMain* fm, const CtFrameWindows* fw, const CtFrameMap* map) {
  if (!fw->bgOn || !fw->map) return;
  for (int y = 0; y < map->ch; y++)
    for (int x = fw->bgL[y] + g_fx; x <= fw->bgR[y] + g_fx && x < map->cw; x++) {
      if (x < 0) continue;
      CtMapPixel p; CtMapPixelAt(fw->map, fw->bgMask, map->camX + x, map->camY + y, &p);
      memcpy(fm->fb + ((size_t)y * g_fw + x) * 3, p.rgb, 3);
      if (y < CAMH && x < FIELD_WMAX) { g_bgWinLay[(size_t)y * g_fw + x] = p.cov; g_bgWinLayOn = 1; }
      CtMotTag(fm->mot, x, y, CT_MOT_BG3);   // (BG1 and BG2 windowed off: BG3 or the backdrop)
    }
}

// main()'s frame loop: the BG3 window's picture. Moved out unchanged (D8). The map without BG3, cropped as the frame's is.
void fieldBg3WindowFrame(FieldMain* fm, const CtFrameWindows* fw, const CtFrameMap* map) {
  if (!fw->bg3On || !fw->map) return;
  for (int y = 0; y < map->ch && y < CAMH; y++)
    for (int x = 0; x < map->cw && x < g_fw; x++) {
      if (!g_bg3WinM[(size_t)y * g_fw + x]) continue;
      CtMapPixel p; CtMapPixelAt(fw->map, 0x04, map->camX + x, map->camY + y, &p);
      memcpy(fm->fb + ((size_t)y * g_fw + x) * 3, p.rgb, 3);
      g_bgWinLay[(size_t)y * g_fw + x] = p.cov; g_bgWinLayOn = 1;
    }
}

// main()'s frame loop: the load's sound posts inside a walked load (field_load_cost.md sec. 17). Moved out unchanged (D8).
void fieldLoadPostsWalked(FieldMain* fm) {
  if (fm->f.vm && CtSceneLoadPostsPending() && fm->fade == 3 && fm->loadW > 0 && g_loadSpcBaseOn && fm->audio) {
    long tail = fm->loadWalk.party + fm->loadWalk.pass + fm->load9dc3;
    double fapu = 17088.0, apm = 32040.0 * 32.0 / (1364.0 * 262.0 * 60.0);   // APU cycles a frame / a master cycle
    uint32_t gridNext = g_loadSpcBase + (uint32_t)((fm->frameNo - g_loadSpcBaseF + 2) * fapu);   // where the next slices end
    while (CtSceneLoadPostsPending()) {
      long T = fm->loadW - (fm->loadPostTotal - CtSceneLoadPostCycles(0) + tail);   // the CPU work before this JSL
      uint32_t at = g_loadSpcBase + (uint32_t)(((double)LOAD_NMIOFF_AT + (double)T * 357368.0 / CT_LOAD_FRAME_CYCLES) * apm);
      if ((int32_t)(at - gridNext) >= 0) break;          // a later frame's
      CtAudioAdvanceTo(fm->audio, at);
      // The load runs with the NMI off (C0/0B5D) and the screen blank: no NMI, no V-IRQ and no HDMA run steals from C7
      // -- the loader's quiet background, as C0/1B8B's JSL at the load's head is priced -- and the JSL begins on the
      // line the walk's work reached.
      g_loadPostLine = (int)((225L + ((long)LOAD_NMIOFF_AT + (long)((double)T * 357368.0 / CT_LOAD_FRAME_CYCLES)) / 1364L) % 262L);
      if (g_ruleAudio) CtAudioSetEngineMode(fm->audio, 2);
      int sp = CtSceneLoadPostsFlush(fm->f.vm, 1);
      if (g_ruleAudio) CtAudioSetEngineMode(fm->audio, 0);
      g_loadPostLine = -1;
      if (sp >= 0) {
        // The JSL's own wall time: it began where the SPC was advanced to (`at`, the rule's clock), not on the nominal
        // line 12 loadSinkWall counts from -- the driver answers on its tick, so the end is the same line either way and
        // (end - 12) charged the lines before the JSL a second time (leg 78's `10 38`: lines 139-210, not 12-210).
        fm->loadW += (long)((double)CtAudioLastPostCode(fm->audio) * (double)CT_LOAD_FRAME_CYCLES / 357368.0);
        int h = ct_nmi_wait_frames(fm->loadW) - 1;
        fm->loadHold += h - fm->loadW0; fm->loadW0 = h;
      }
      if (getenv("CT_LOADCOST")) printf("loadpost: f%d 1 JSL at APU %u (W %ld), %d frame(s) before the load's end, %d crossed\n",
                                        fm->frameNo, at, T, fm->loadHold, sp >= 0 ? sp >> 10 : 0);
    }
  }
}

// main()'s frame loop: the load's sound posts outside a walked load. Moved out unchanged (D8).
void fieldLoadPostsFrame(FieldMain* fm) {
  if (fm->f.vm && CtSceneLoadPostsPending() && !(fm->fade == 3 && fm->loadW > 0 && g_loadSpcBaseOn && fm->audio)) {
    int np = CtSceneLoadPostsPending(), due = 0;
    if (fm->fade != 3) due = np;
    else {
      // ...and on a walked load, everything the ROM runs after the init runner: C0/9DC3's arm (C0/5926), slot 1 and C2/8004
      // (C0/56C8 / C0/56CF) and C0/2848's pass to C0/0B38 -- the frames the hold still counts after the object pass.
      long tail = fm->loadW > 0 ? fm->loadWalk.party + fm->loadWalk.pass + fm->load9dc3 : 0;
      while (due < np && (fm->loadPostTotal - CtSceneLoadPostCycles(due) + tail) / CT_LOAD_FRAME_CYCLES >= fm->loadHold) due++;
    }
    if (due) {
      const int quiet = fm->fade == 3 && g_ruleAudio && fm->audio;   // (inside the load's black: NMI off, as above)
      if (quiet) CtAudioSetEngineMode(fm->audio, 2);
      int sp = CtSceneLoadPostsFlush(fm->f.vm, due);
      if (quiet) CtAudioSetEngineMode(fm->audio, 0);
      // The frames those JSLs crossed are the load's too (an init script's song upload): the black holds for them, as
      // it holds for C0/1B8B's above, and the SPC time they ran ahead is what those frames stand still for (audio.c).
      // A walked load's W takes their time whole -- the fraction too: the hold is ct_nmi_wait_frames of the new W.
      if (sp >= 0 && fm->fade == 3 && fm->loadW > 0) {
        fm->loadW += (long)((double)loadSinkWall(sp) * (double)CT_LOAD_FRAME_CYCLES / 357368.0);
        int h = ct_nmi_wait_frames(fm->loadW) - 1;
        fm->loadHold += h - fm->loadW0; fm->loadW0 = h;
      }
      else if (sp >= 0 && fm->fade == 3) fm->loadHold += sp >> 10;
      if (getenv("CT_LOADCOST")) printf("loadpost: f%d %d JSL(s), %d frame(s) before the load's end, %d crossed\n", fm->frameNo,
                                        due, fm->fade == 3 ? fm->loadHold : 0, sp >= 0 ? sp >> 10 : 0);
    }
  }
}

// main()'s frame loop: the loader's C8 arm (reboot / load). Moved out unchanged (D8).
void fieldLoaderFrame(FieldMain* fm) {
  if (fm->ldrRebootPend != -2 && fm->ldrArg >= 0 && !fm->ldrDone) {
    if (fm->ldrRebootPend == -3) {
      // C2/8000 with A = 0 on a blank cart (the arm above): the wipe, $7F0061 = 1, $30:7FE2/7FE1 = 0, then
      // C2/832F; the shell never opens.
      uint8_t* w = CtWramSys(fieldWram());
      { int ly = w[FV_PARTY_LEAD] | (w[FV_PARTY_LEAD + 1] << 8);         // C0/0CED JSR C0/011B first, as on every C8 arm: the lead's
        if (ly & 0x80) { w[MR_FIELD_LEAD_TILE_X] = w[(0x1801 + ly) & 0xFFFF]; w[MR_FIELD_LEAD_TILE_Y] = w[(0x1881 + ly) & 0xFFFF];   // tile and
                         w[MR_FIELD_LEAD_FACING] = w[(0x1600 + ly) & 0xFFFF]; }                                     // facing,
        else { w[MR_FIELD_LEAD_TILE_X] = (uint8_t)((int)fm->px >> 4); w[MR_FIELD_LEAD_TILE_Y] = (uint8_t)((int)fm->py >> 4); w[MR_FIELD_LEAD_FACING] = (uint8_t)fm->pfac; } }
      CtMenuNewGameWipe(w, ctCharBase, (long)sizeof ctCharBase);
      w[0x10000 + 0x61] = 1;
      { uint8_t* sr = fieldSram(); sr[SR_GAME_FINISHED] = 0; sr[SR_NEXT_FILE_ID] = 0; }
      if (fm->selftest) printf("loader: blank cart -> C2/956E wipe, $7F0061=1, reboot (C2/832F)\n");
      fm->ldrRebootPend = -1;
    }
    fm->rebootReq = 1; fm->rebootLoaded = fm->ldrRebootPend; fm->ldrRebootPend = -2;
    fm->ldrDone = 1; fm->ldrCur = -1;
  } else if (fm->ldrArg < 0) fm->ldrDone = 0;                     // the shell closed -> re-arm for the next one
}

// main()'s frame loop: the BG3 caption plane (field_caption_plane.md). Moved out unchanged (D8).
void fieldBg3PlaneFrame(FieldMain* fm) {
  if (g_bg3Plane && fm->f.sd && fm->f.vm && !fm->battlePhase) {
    int mt = 0, st = 0, me = 0;
    CtFieldSceneScreenLayers(fm->f.sd, &mt, &st, &me);
    const uint8_t* s7p = CtSceneMem7E(fm->f.vm);
    mt = CtVmHdmaAhead(s7p, 0x1520); st = CtVmHdmaAhead(s7p, 0x1521);   // TM / TS as channel 4 ships them (FD/C1AD), not the map's flags
    if (mt & 0x04) {
      int o2x, o2y, o3x, o3y; CtSceneLayerOffsets(fm->f.vm, &o2x, &o2y, &o3x, &o3y);
      CtFrameCaption* cap = &g_frameCaption;
      cap->on = 1; cap->hofs = fm->camx + o3x; cap->vofs = fm->camy + o3y;            // (camy already carries the +1 line)
      cap->bg3sc = (uint8_t)CtVmHdmaAhead(s7p, 0x14F2);                                 // BG3SC as channel 0 ships it (FD/C13F)
      fm->mot->bg3X = cap->hofs; fm->mot->bg3Y = cap->vofs;
      if (getenv("CT_CAPTIONTRACE"))
        printf("caption: f%d plane BG3SC %02X TM %02X scroll (%d,%d) cam (%d,%d) word@7000+0E*32+0B %04X cgram13 %02X%02X\n",
               fm->frameNo, s7p[0x114F2], mt, cap->hofs, cap->vofs, fm->camx, fm->camy, g_fieldVram[0x7000 + 0x0E * 32 + 0x0B],
               g_framePalette.cgram[13] >> 8, g_framePalette.cgram[13] & 0xFF);
      static int mathSaid = 0;
      const uint8_t* wr = CtWramSys(fieldWram());                              // (under a colour window it is: fieldColWindowApply)
      const int win = (wr[FR_HDMAEN_SHADOW] & 0x20) && (wr[FR_WOBJSEL_SHADOW] & 0xF0);
      if (((st & 0x04) || ((me & 0x04) && !win)) && !mathSaid) { mathSaid = 1;
        fprintf(stderr, "caption plane: BG3 is on the sub screen or under colour math here (TS %X, math %X) -- drawn "
                        "as a plain main-screen layer, the math is not modelled\n", st, me); }
      const CtMapCanvas* cv = CtMapCanvasOf(fm->f.sd); const int cvW = cv ? cv->W : 0;
      for (int y = 0; y < fm->ch; y++) {
        const uint8_t* row = NULL;
        if (cv) row = cv->cov + (fieldBaseAt(&fm->f, 0, fm->camy + y) / (size_t)fm->f.W) * (size_t)fm->f.W;
        fieldBg3PlaneRow(fm->fb, y, 0, cap, &g_framePalette, row, cvW, fm->camx);
      }
    }
  }
}

// The frame's text box (frame.h CtFrameTextBox) from the box machine's state: the side, the open band, the window's four
// lines as VRAM holds them (the text shrinks away with the window on the close: its slots stay) and the decision's hand.
static void fieldTextBoxFill(const FieldMain* fm, CtFrameTextBox* tb) {
  tb->on = fm->tbActive || fm->tbClose;              // tbClose: the window survives the VM's flag for the ramp
  if (!tb->on) return;
  tb->top = fm->tbTop;
  tb->band = fm->tbAnim >= 40 ? CT_TB_OPEN : fm->tbAnim;
  tb->str = fm->tbStr; tb->len = fm->tbStrLen;
  for (int k = 0; k < 4; k++) { tb->linePos[k] = fm->tbSlotPos[k]; tb->lineN[k] = fm->tbSlotN[k]; }
  tb->pal = fm->f.vm ? &g_framePalette : NULL;
  // The hand is the one C0/F05E last put into BG3 from the field's IRQ (fieldIrqHand): at window line $0163 once
  // C0/2029-202F arm the cursor ($0163 = $0164, $0162 = 2, state 7's first tick), gone after C0/1AFE retires it. Only a
  // decision's last page has one (isChoice is 0 whenever tbActive is 0: a closing decision is tbWasChoice).
  const int choice = fm->tbActive ? fm->isChoice : fm->tbWasChoice;
  int oF = -1, oL = -1;
  tb->handLine = (choice && fm->f.vm && fm->tbPage == fm->tbN - 1 && CtSceneTextboxOptLines(fm->f.vm, &oF, &oL) && oF >= 0)
                 ? g_dlgHandRow : -1;
}

// main()'s frame loop: the text box, a dialogue's or a decision's.
void fieldTextBoxDraw(FieldMain* fm) {
  CtFrameTextBox* tb = &g_frameTextBox;
  fieldTextBoxFill(fm, tb);
  if (!tb->on) return;
  int fdy = fillBoxBegin(fm->fb, tb->top, TB_H);
  drawTextBox(fm->fb, fm->font, tb);
  fillBoxEnd(fm->fb, fdy);
}

// main()'s frame loop: the battle HUD's strip and band. Moved out unchanged (D8).
void fieldBattleHudFrame(FieldMain* fm) {
  if (fm->battlePhase) {
    // The strip is drawn from its VRAM image (what the battle NMI uploaded, CtBattleStripVram); the band from the
    // live HDMA tables.
    uint8_t* bs2 = CtSceneMem7E(fm->f.vm);
    // With a field shot armed, measure the iris band on this compose the same way the --renderwram
    // path does -- snapshot, draw, report which rows changed -- so the shot's line names the band and
    // therefore the arm frame, instead of hiding both inside a whole-frame hash.
    uint8_t* bpre = getenv("CT_BATTLESHOT_FIELD") ? (uint8_t*)malloc((size_t)CAMW * CAMH * 3) : NULL;
    if (bpre) memcpy(bpre, fm->fb, (size_t)CAMW * CAMH * 3);
    int fdy = fillBoxBegin(fm->fb, CT_BHUD_Y0 + (battleWindowsBottom(bs2) ? 0 : (CT_BHUD_Y0_TOP - CT_BHUD_Y0)), CT_BHUD_H);
    CtBattleHudRender(fm->fb, bs2, g_bStripOn ? g_bStripShown : CtBattleStripVram(&fm->liveHost));   // (the image the NMI uploaded)
    fillBoxEnd(fm->fb, fdy);
    if (bpre) {
      int bt = -1, bb2 = -1;
      for (int y = 0; y < CAMH; y++)
        if (memcmp(bpre + (size_t)y * CAMW * 3, fm->fb + (size_t)y * CAMW * 3, (size_t)CAMW * 3)) {
          if (bt < 0) bt = y;
          bb2 = y;
        }
      if (bt < 0) snprintf(g_bhudShotBand, sizeof g_bhudShotBand, " hudband=none");
      else        snprintf(g_bhudShotBand, sizeof g_bhudShotBand, " hudband=%d..%d(%d)", bt, bb2, bb2 - bt + 1);
      free(bpre);
    }
  }
}

// main()'s frame loop: the --battletest shot on the frame the battle resolves. Moved out unchanged (D8).
void fieldBattleTestShot(FieldMain* fm) {
  if (fm->battleTest && fm->btBattleFrame && fm->btBattleFrame == fm->frameNo) {
    const char* bsp = getenv("CT_BATTLESHOT");
    // CT_BATTLESHOT_AT or CT_BATTLESHOT_ON (fieldBattleConsumer/battleShotAtCb) already claimed this path for a
    // mid-fight frame; skip this post-resolve dump so it does not overwrite that capture.
    if (bsp && !getenv("CT_BATTLESHOT_AT") && !getenv("CT_BATTLESHOT_ON")) {
      // State-driven phase, keyed on $95D5 != 0xFF (battle_hud_render.md addendum 3 sec. D + addendum 4 sec. H: neither
      // gate references $A013), as the live-overlay site above: $95D5 = 0xFF (the DEBUGEND=60 resolve, a real HP-kill
      // victory) -> phase 0; a held no-input command leaves a PC there -> phase 1. CT_BATTLEHUD_PHASE overrides.
      uint8_t* bs3 = CtSceneMem7E(fm->f.vm);
      int bhPhase = (bs3[BR_CURRENT_CHOOSER] < 3) ? 1 : 0;
      { const char* bp = getenv("CT_BATTLEHUD_PHASE"); if (bp) bhPhase = atoi(bp); }
      // This post-resolve render is a test composition (the ROM draws no strip here): the strip as the battle's
      // last NMI upload left it in VRAM (CtBattleStripVram) -- C0/0905 has already put the field's object page,
      // $0B40 among it, back in WRAM (fieldBattleFinish), which VRAM does not see.
      CtBattleHudRender(fm->fb, bs3, CtBattleStripVram(&fm->liveHost));
      FILE* of = fopen(bsp, "wb");
      if (of) { uint32_t wh[2] = { (uint32_t)CAMW, (uint32_t)CAMH };
                fwrite(wh, 4, 2, of); fwrite(fm->fb, (size_t)CAMW * CAMH * 3, 1, of); fclose(of); }
      uint32_t bfnv = 2166136261u;
      for (size_t i = 0; i < (size_t)CAMW * CAMH * 3; i++) bfnv = (bfnv ^ fm->fb[i]) * 16777619u;
      printf("battlehud: fnv=%08X phase=%d\n", bfnv, bhPhase);
    }
  }
}

// A native stage's teardown: its own close, the op done, and what it left in the PPU.
static void fieldStageTeardown(FieldMain* fm, uint8_t* w) {
  CtRaceIo rio = raceIoFor(w);
  if (fm->raceOn) CtRaceStageClose(w, &rio);
  else if (fm->endOn == 2) CtEntry3StageClose(w, &rio); else if (fm->endOn == 3) CtEntry4StageClose(w, &rio);
  else if (fm->endOn == 4) CtEntry7StageClose(w, &rio);
  else if (fm->endOn == 5) CtEntry6StageClose(w, &rio);
  else if (fm->endOn == 6) CtEntry5StageClose(w, &rio);
  else CtEndingStageClose(w, &rio);
  CtSceneSequenceDone(fm->f.vm);
  // One VRAM: what the stage left in the PPU is what the field's next load finds (sequence_table.md 11.11: the credits'
  // text tilemap under 06B's second BG1 half), so a stage that drew takes its image back to the field's.
  if (fm->raceOn || (fm->endOn >= 2 && fm->endOn <= 6) || (fm->endOn == 1 && CtEndingPicHas((uint8_t)fm->seqId)))
    { memcpy(g_fieldVram, g_stagePic.p.vram, sizeof g_fieldVram); fieldCharsKnown(1); }
  fieldRingForget(); g_ringForeign = 1; fieldMapVouchForget();                          // (a stage's VRAM is not the field's tilemaps)
}

// F9 (a debug key; pendStateLoc) left a stage before its end, or on the frame of it: closed as its end closes it, without the reboot. An open stage stops the
// field's own frame (field.c, seqOpen), so the room F9 enters would stand still over it.
void fieldStageDrop(FieldMain* fm) {
  uint8_t* w = CtWramSys(fieldWram());
  if (fm->seqOpen > 0 && (fm->raceOn || fm->endOn)) fieldStageTeardown(fm, w);
  else {
    if (fm->seqOpen > 0) CtTitleIntroDriverReset(&titleIntro, (uint8_t)fm->seqId);
    CtSceneSequenceDone(fm->f.vm);
  }
  fm->seqOpen = 0; fm->seqHold = 0; fm->raceOn = 0; fm->raceEnded = 0; fm->endOn = 0; fm->endEnded = 0;
}

// main()'s frame loop: a stage that ended (race / ending): the reboot through C0/0066. Moved out unchanged (D8).
void fieldStageEndReboot(FieldMain* fm) {
  if (fm->seqOpen > 0 && fm->pendStateLoc < 0 && ((fm->raceOn && fm->raceEnded) || (fm->endOn && fm->endOn != 4 && fm->endEnded))) {
    uint8_t* w = CtWramSys(fieldWram());
    int st = fm->raceOn ? fm->raceEnded : fm->endEnded;
    if (st == 2) {                                                 // C3/0AAA-0AB5: `JML $00FF00` from the NMI, no teardown
      printf("sequence: a soft reset inside entry %d\n", fm->seqId & 0x1F);
      fm->seqOpen = 0; fm->raceOn = 0; fm->raceEnded = 0; fm->endOn = 0; fm->endEnded = 0;
      CtSceneSequenceDone(fm->f.vm);
      fm->coldResetReq = 1; fm->coldResetWhy = "C3/0AB5 L+R+Select+Start JML 00:FF00";
      fieldColdResetFrame(fm);
      return;
    }
    fieldStageTeardown(fm, w);
    printf("sequence: entry %d (native) ended after %d frames from C3:0000\n", fm->seqId & 0x1F, fm->frameNo - fm->seqOpenFrame + 1);
    printf("sequence: the %s ended (%s) -> reboot into loc %03X\n", fm->raceOn ? "race" : fm->endOn == 2 ? "panorama" : fm->endOn == 3 ? "fall"
           : fm->endOn == 5 ? "Epoch's dive" : "ending", st == 2 ? "soft reset" : "$7E:0000=1", w[MR_FIELD_LOCATION] | (w[MR_FIELD_LOCATION + 1] << 8));
    fm->seqOpen = 0; fm->raceOn = 0; fm->raceEnded = 0; fm->endOn = 0; fm->endEnded = 0;
    FIELD_REBOOT_PEND(w);                                          // 7E:303F JML $C0:0000
  }
}
