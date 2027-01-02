// field_fill.c - the field's frame parts (frame.h), filled in one place, after the frame's logic and before its first pixel:
// what the windows, the caption, the sprites, the text box and the screen's level are this frame. The game's own steps that
// the ROM runs in the same stretch (the animation tick, the draw list, the lead's pose, the return from the menu) are here
// too, in its order. The passes after fieldFrameFill (field.c main()) read the parts alone.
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
#include "ct_vm.h"
#include "field_vm.h"     // ct_vm.c / scene.c calls kept out of the oracle's headers
#include "battle.h"      // the battle module (the op 0xD8 handoff)
#include "settings.h"    // player options (ct_settings.ini)
#include "touchpad.h"    // on-screen gamepad (on by default on Android only)
#ifdef __ANDROID__
#endif
#include "present.h"     // window and render backend
#include "motion.h"      // internal scale and frames between (mods)
#include "fieldnative.h" // frames between, drawn from the map layers and sprites
#include "fightwords.h"  // a pack's words in a fight, a mod
#include "arttech.h"     // ...and its effects
#ifdef CT_DATAFREE
#endif
#include "tables/ow_gullmap.h" // ROM tile -> captured gull atlas slot
#include "menu.h"
#include "field_cost.h"        // the reload after a menu close, priced (C0/01A5, C0/286C)
#include "title_intro.h"        // the X-button menu entry (C0/192F -> C2/8000 mode 1)
#include "audio.h"       // sound: driver upload, $2140-43 ports
#include "seq_gwarp.h"   // the gate warp (op 0xFF $80-$8F, bank $FD)
#include "seq_pic.h"     // the race's picture (src/core/stages/seq_racepic.c)
#include "seq_entry7.h"   // entry 7 (FF 07, the Day of Lavos after the lost final battle)
#include "host_text.h"
#include "field_host.h"
#include "host_world.h"
#include "field_canvas.h"  // the compositor's surface the other drawers plot through
#include "battle_draw.h"   // the battle's picture (src/render/battle_draw.c)
#include "fight_figures.h"
#include "battle_pieces.h"
#include "battle_pieces_cmp.h"   // (the pieces check, CT_BATTLE_PIECESCMP)
#include "field_bpieces_oam.h"
#include "tables/ct_charbase.h" // $CC:0000 character base stats (new game)
#include "tables/ct_ng_pan.h"      // new-game pan: start camera and length
#include "world.h"       // the overworld engine
#include "tables/ow_era_placard.h"   // the era placard, captured per era from the oracle
#include "field_window.h"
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
#include "field_tests.h"
#include "field_menuloop.h"
#include "field_worldloop.h"
#include "field_audioloop.h"
#include "field_bcompose.h"
#include "field_tall.h"
#include "field_frameloop.h"   // (the field_*.c files: field.c split up, docs/ROADMAP.md D8)
#include "field_flow.h"
#include "field_sound.h"
#include "field_scene.h"
#include "field_state.h"
#include "field_nmi.h"
#include "field_frames.h"
#include "field_ram.h"
#include "bank7f_ram.h"
#include "field_fight.h"
#include "field_wide_scenes.h"
#include "draw_list.h"
#include "battle_ram.h"
#include "menu_ram.h"
#include "game_frame.h"

// The lines whose sprites are on neither screen (frame.h CtFrameWindows.objOffRow).
static void fieldObjOffFill(FieldMain* fm) {
  g_frame.windows.objOff = 0;
  if (fm->irq.nmi && !fm->fight.phase) {
    // (per line: TM / TS from channel 4 of the set the picture draws, CGADSUB from channel 6, read as the PPU's HDMA reads
    //  them while the picture is drawn -- as the next pass leaves them, CtVmHdmaAheadBank; an empty table or a channel
    //  off: the one value channel 4's $1520 / fieldShippedMath give the whole picture)
    const uint8_t* ow = CtSceneMem7E(fm->f.vm); uint8_t ofx[3];
    const uint8_t* a7f = CtVmHdmaAheadBank(ow);
    static HdmaHeld o4[CAMH], o6[CAMH];
    const int sb = (ow[FR_HDMA_BUILD_FLAGS] & 0x0F) != 0;                    // (the set: fieldHdmaTmRows / fieldShippedMath's test)
    const int on4 = (ow[FR_HDMAEN_SHADOW] & 0x10) != 0, on6 = (ow[FR_HDMAEN_SHADOW] & 0x40) != 0;
    if (on4) fieldHdmaWalk(a7f, sb ? 0x1394 : 0x10DC, 4, o4, CAMH);
    if (on6) fieldHdmaWalk(a7f, sb ? 0x1442 : 0x118A, 2, o6, CAMH);
    const uint8_t tm0 = (uint8_t)CtVmHdmaAhead(ow, B7_FIELD_HDMA_TM), ts0 = (uint8_t)CtVmHdmaAhead(ow, B7_FIELD_HDMA_TM + 1);
    const uint8_t cg0 = fieldShippedMath(ow, ofx);
    for (int y = 0; y < CAMH; y++) {
      const int u4 = on4 && o4[0].live, u6 = on6 && o6[0].live;
      const uint8_t tm = u4 ? o4[y].b[0] : tm0, ts = u4 ? o4[y].b[1] : ts0, cg = u6 ? o6[y].b[0] : cg0;
      g_frame.windows.objOffRow[y] = (uint8_t)(!(tm & 0x10) && !((ts & 0x10) && (ow[FR_CGWSEL_SHADOW] & 0x02) && (cg & 0x27)));
      g_frame.windows.objOff |= g_frame.windows.objOffRow[y];
    }
    // (The bottom lines drawn, a mod: a text box's lines are the ones channel 4 takes OBJ off, and a lowered box
    //  (fillBoxBegin) stands fillBoxDyOf lines lower than those. The rows move down with it; the lines it uncovers
    //  take the line above the box's, the picture's -- as fieldCh5Rows does for the window.)
    const int boxDy = g_fillBoxOn ? fillBoxDyOf(fm->text.top, TB_H) : 0;
    if (boxDy > 0 && fm->text.top > 0 && fm->text.top + boxDy < CAMH) {
      memmove(g_frame.windows.objOffRow + fm->text.top + boxDy, g_frame.windows.objOffRow + fm->text.top, (size_t)(CAMH - fm->text.top - boxDy));
      memset(g_frame.windows.objOffRow + fm->text.top, g_frame.windows.objOffRow[fm->text.top - 1], (size_t)boxDy);
    }
    // (...and in "the display's" taller picture, a mod (R5), the box leaves the view for its own place: every line of
    //  its band takes the picture's line next to it.)
    if (g_tallBoxOn && (fm->text.active || fm->text.close) && fm->text.top >= 0 && fm->text.top + TB_H <= CAMH) {
      const int nb = fm->text.top > 0 ? fm->text.top - 1 : fm->text.top + TB_H < CAMH ? fm->text.top + TB_H : -1;
      if (nb >= 0) memset(g_frame.windows.objOffRow + fm->text.top, g_frame.windows.objOffRow[nb], (size_t)TB_H);
    }
    // (The widescreen, a mod: channel 4 has whole lines and the box only the middle's 256 columns. Where the line next
    //  to the box's has sprites, the box's lines lose them in those columns alone: what stands beside it stays.)
    else if (g_fw > CAMW && (fm->text.active || fm->text.close) && fm->text.top >= 0) {
      const int end = fm->text.top + boxDy + TB_H < CAMH ? fm->text.top + boxDy + TB_H : CAMH;
      const int nb = fm->text.top > 0 ? fm->text.top - 1 : end;
      if (nb < CAMH && !g_frame.windows.objOffRow[nb])
        for (int y = fm->text.top; y < end; y++) if (g_frame.windows.objOffRow[y]) g_frame.windows.objOffRow[y] = CT_OBJ_OFF_BOX;
    }
  }
}

// Window 1 on the map's layers and as the colour math's, and the math the picture takes.
static void fieldWindowsFill(FieldMain* fm, const CtFrameMap* map) {
  // The iris window (fieldBgWindowRows): where window 1 takes BG1/BG2 off the screen the pixel is the scene composed
  // without them: the location's own BG3 (at its own scroll, C0/9252/928E) and the backdrop (disasm/notes/field_iris_window.md).
  fieldBgWindowRows(fm->f.vm ? CtWramSys(fieldWram()) : NULL);
  if (g_frame.windows.bgOn && !fm->fight.phase) fillWinRowsHold(g_frame.windows.bgL, g_frame.windows.bgR, fm->view.fillHold);   // (the mod's held origin: the rows move with the map)
  fieldHdmaTmRows((fm->f.vm && !fm->fight.phase) ? CtWramSys(fieldWram()) : NULL);   // the box text's BG3 lines (drawTbSlots)
  // ...and window 1 on BG3 (fieldBg3WindowRows): the masked pixels are the map without BG3, for the sprites'
  // passes as the partial iris's (bgWinPart), and their layer for the colour math.
  fieldBg3WindowRows((fm->f.vm && !fm->fight.phase) ? CtWramSys(fieldWram()) : NULL, fm->view.cw, fm->view.ch, fm->view.fillHold);
  fieldWindowMapFill(&g_frame.windows, map);
  // The colour window (fieldColWindowRows): the colour math's own rows and registers.
  fieldColWindowRows(fm->f.vm ? CtWramSys(fieldWram()) : NULL);
  if (g_frame.windows.colOn && !fm->fight.phase) fillWinRowsHold(g_frame.windows.colL, g_frame.windows.colR, fm->view.fillHold);
  if (fm->fight.phase) g_frame.windows.colObjMath = 0;                 // (a fight's sprites are the battle compositor's)
  g_frame.windows.bare = fm->f.vm ? fieldBg3WindowBare(&g_frame.windows, CtWramSys(fieldWram())) : 0;
}

// The actors: their animation, the order they are drawn in, the sides' own objects and the lead's pose.
static void fieldActorsFill(FieldMain* fm) {
  fm->figs.count = 0;    // lay = OAM priority-group draw layer
  fm->figs.occluders = 0;                                      // 0x8E prio-0/1 occluder sprites (sten[k])
  fm->probe.occlCut = 0; fm->probe.occlWin = 0; fm->probe.occlDrawn = 0;        // the occluder census (CT_ACTDBG's iris line):
  // pixels stencilled back to the map, pixels the iris window took BG1/BG2 away from, and the pixels
  // the occluder therefore put on screen. cut+win is its opaque area; drawn is what the window half paid.
  fm->figs.actors = fm->f.vm ? CtSceneActorCount(fm->f.vm) : 0;
  if (fm->figs.actors > 64) fm->figs.actors = 64;                           // keeps figs.play[64]/order[80] in bounds

  memset(fm->figs.pose, 0, sizeof fm->figs.pose);   // (a frame's actors: cleared every frame, as the loop-local it was)
  fieldAnimTickFrame(fm);   // the anim tick for all actors.
  fieldSpriteOrder(fm);   // the actors' OAM order pass (moved out of main() unchanged, D8)
  // The player (lead PC) is drawn unless a script hides him (op 0x91; CtSceneActorHidden, not placed: scene 1's sleeping
  // Crono is drawn at px/py while its VM proxy obj2 is unplaced). A scene with no PC loaded ($0197 = 0x80: the LOADMON
  // cutscene maps 92 and 240, scenes 0, 11, 82) draws no player. The gate carries no object-count term: scene 0, the
  // boot script, has a single object.
  if (fm->f.vm && !CtScenePlayerLoaded(fm->f.vm)) { /* $0197 == 0x80: none */ }
  else if (!(fm->f.vm && CtSceneActorCount(fm->f.vm) > 1 && CtSceneActorHidden(fm->f.vm, fm->pObj))) {
    fm->figs.order[fm->figs.count] = -1; fm->figs.y[fm->figs.count] = (int)fm->lead.py;                    // the player
    fm->figs.layer[fm->figs.count] = (fm->f.vm && CtSceneActorCount(fm->f.vm) > 1) ? fieldPrioLayer(CtSceneActorPrio(fm->f.vm, fm->pObj)) : 1; fm->figs.occluder[fm->figs.count] = 0; fm->figs.count++;
  }
  // The depth is the ROM's draw list, not a Y sort (field_draw_list_order.md): C0/B2A5-B2C0 walks the bucket heads
  // $0E00,Y from $7E down and each chain through $0E81,X; the first object walked is in front. The VM keeps the list
  // while the frame legs run (ct_vm.c, C0/A810's legs). A port-side guard, not the ROM: a malformed chain keeps the
  // frame on the Y sort (CT_DRAWLISTDBG names both).
  fieldFrameLegsFrame(fm);   // the frame legs' check.
  // Battle compose: the module wipes the field object arrays at boot (C1:CE04; battle_stance.md addendum (1)), so the
  // field sprite draw and the occluder stencil pass are skipped and the stance is drawn instead -- in fight.phase and on
  // the headless --battletest CT_BATTLESHOT frame. The defeat sequence C0/02A0 draws nothing of the field's either: the
  // OAM is the battle's last, less the four entries C0/18C1's C0/B262 hides, over the field C0/0905 restored.
  fm->fight.defeatHold = fm->gameOver && !fm->fight.phase && fm->f.vm;
  fm->fight.compose = fm->fight.phase || (fm->args.battleTest && fm->probe.battleFrame && fm->probe.battleFrame == fm->frameNo) || fm->fight.defeatHold;
  // primary key = OAM priority group (gC sprites draw over the default layer, e.g. the save
  // sparkle over the NPC on it); secondary = the draw list's walk (above), else Y. insertion sort, stable for ties.
  for (int i = 1; i < fm->figs.count; i++) { int ki = fm->figs.order[i], ky = fm->figs.y[i], kl = fm->figs.layer[i], ks = fm->figs.occluder[i], j = i - 1;
    for (; j >= 0 && (fm->figs.layer[j] > kl || (fm->figs.layer[j] == kl && fm->figs.y[j] > ky)); j--) { fm->figs.order[j + 1] = fm->figs.order[j]; fm->figs.y[j + 1] = fm->figs.y[j]; fm->figs.layer[j + 1] = fm->figs.layer[j]; fm->figs.occluder[j + 1] = fm->figs.occluder[j]; }
    fm->figs.order[j + 1] = ki; fm->figs.y[j + 1] = ky; fm->figs.layer[j + 1] = kl; fm->figs.occluder[j + 1] = ks; }
  // the iris window (fieldBgWindowRows) -- a priority-0/1 sprite shows only where it takes BG1/BG2 away.
  fm->view.winOn = g_frame.windows.bgOn;
  // The widescreen's own objects (a mod). The ROM latches an object ($0F00, C0/A88D) only inside the camera's window
  // plus two tiles each side. A live one ($1100 bit 7 clear, $1A81 shown: A88D's two gates) standing only in the extra
  // columns is drawn here, behind the ROM's own, in the colours it had there or its sheet's, animated by animTickActor on a play state
  // of its own. Picture only: nothing is written. Gated on the wide picture, not on the view's place in it.
  // An object the sides drew last frame stays theirs past the latch while the ROM's list does not draw it yet and its foot
  // is still outside the view: the latch writes $0F01,X = FF (C0/A902) and clears $1B00,X, so a latched object has no
  // frame until the anim drain commits one -- a frame later (Zombor's torso at 087), or many when the drain's deadline
  // defers it (his legs, 14 frames). Off the 256 view that gap is unseen; in the sides it blinked.
  fieldWideLatchFrame(fm);   // the widescreen's off-view anim latch (C0/A902).
  fieldLeadAnimFrame(fm);   // the lead's animation, once the list says whether he is drawn (the sides' copy above has read the
                            //   script's mode, which this resets on the frame control unlocks).
  // CT_WIDEPOP=1 (probe, the widescreen's census): an object the wide picture shows in its sides only (no part of it in
  // the 256 view) that appears there, vanishes there or jumps (more than 16 px in a frame) while the screen is at full
  // brightness two frames running in one location. One line each: `widepop: f<N> loc=<L> obj<o> appear|vanish|jump
  // L|R at (x,y) from (x,y) spr=<s> ip=<$1180> | ...` (its screen place, the view's, who draws it, $0F00 / $1A81 /
  // $1100); `2` adds a `side-only` line per such object every 60 frames. Picture only.
  { static int wp = -1, pv[64], pax[64], pay[64], pso[64], pLoc = -1, pFr = -100, pBr = 0;
    if (wp < 0) wp = getenv("CT_WIDEPOP") ? atoi(getenv("CT_WIDEPOP")) : 0;
    if (wp && fm->f.vm && fm->view.w > CAMW) {
      const uint8_t* w7 = CtSceneMem7E(fm->f.vm);
      int loc = w7[MR_FIELD_LOCATION] | (w7[MR_FIELD_LOCATION + 1] << 8), vb = CtSceneBright(fm->f.vm), br = vb < fm->fade.level ? vb : fm->fade.level;
      int live = !fm->fight.compose && br >= 15 && pBr >= 15 && loc == pLoc && fm->frameNo == pFr + 1, romDrawn[64] = {0};
      for (int o = 0; o < 64; o++) romDrawn[o] = CtFieldDrawn(o);
      for (int o = 0; o < fm->figs.actors && o < 64; o++) {
        int pl, sp, ax, ay, fa; CtSceneActor(fm->f.vm, o, &pl, &sp, &ax, &ay, &fa);
        const WideScenePic* own = fieldWideScenePic(o);
        if (own) { ax = own->x; ay = own->y; }   // (where its picture stands: field_wide_scenes.c)
        // (drawn: the ROM's list or the sides' own, which draw 48 px past the frame and 16 / 64 lines above / below it --
        //  one that crosses the frame's edge is drawn before it shows and is no pop; on the frame: its foot within 4 px
        //  of it across, and between the top line and 24 lines below the bottom, where its head still shows)
        int sx = ax - fm->view.camX, sy = ay - fm->view.camY, v = romDrawn[o] || fm->figs.sideShown[o];
        int onf = sx > -4 && sx < fm->view.w + 4 && sy > 4 && sy < CAMH + 24;
        int so = v && onf && !(sx + 12 > fm->view.x && sx - 12 < fm->view.x + CAMW), side = sx < fm->view.x ? 'L' : 'R';
        const char* ev = NULL;
        if (live && v && !pv[o] && so) ev = "appear";
        else if (live && !v && pv[o] && pso[o]) ev = "vanish";
        else if (live && v && pv[o] && (so || pso[o]) && abs(ax - pax[o]) + abs(ay - pay[o]) > 16) ev = "jump";
        if (ev) {
          if (!so) side = pax[o] - fm->view.camX < fm->view.x ? 'L' : 'R';
          printf("widepop: f%d loc=%03X obj%d %s %c at (%d,%d) from (%d,%d) spr=%02X ip=%04X | scr (%d,%d) view %d "
                 "rom %d side %d latch %02X $1A81 %02X $1100 %02X\n", fm->frameNo, loc, o, ev, side,
                 ax, ay, pax[o], pay[o], sp & 0xFF, CtSceneObjIp(fm->f.vm, o, NULL) & 0xFFFF, sx, sy, fm->view.x,
                 romDrawn[o], fm->figs.sideShown[o], w7[FV_OBJ_ACTIVE + o * 2], w7[FV_OBJ_VISIBLE + o * 2], w7[FV_OBJ_STATE + o * 2]);
        }
        if (wp == 2 && so && fm->frameNo % 60 == 0) printf("widepop: f%d loc=%03X obj%d side-only %c at (%d,%d) live=%d\n", fm->frameNo, loc, o, side, ax, ay, live);
        pv[o] = v; pso[o] = so; pax[o] = ax; pay[o] = ay;
      }
      pLoc = loc; pFr = fm->frameNo; pBr = br;
    } }
}

// The sprites of this picture, the ROM's and the mods'.
static void fieldSpritesFill(FieldMain* fm, const CtFrameMap* map) {
  fm->figs.objsHeld = fm->figs.modObjsHeld = 0;
  const int oamOn = fm->f.vm && !fm->fight.compose && CtSceneFrameLegsOn();
  if (oamOn) fieldNmiObjs(fm);
  fieldWideObjsPlace(fm);
  fieldTallObjsFill(fm, map, fm->view.w);                   // (the extra lines' objects, a mod)
  fieldWideObjTintsFill(fm);
  if (oamOn) fieldSpriteOwnersFill(fm);
}

// The text box.
static void fieldBoxFill(FieldMain* fm) {
  // ---- dialogue box overlay: decision box (cursor) or line-scrolled text (typewriter) ----
  // The band is this iteration's $0127: the window's HDMA tables are built by C0/00C7's `JSL FD/C2C1` (FD/CFCF or
  // FD/D27E, both `LDA $0127`) after C0/00A4's box machine stepped the ramp (C0/1FFF `INC $27`, C0/2036 `DEC $27`), so
  // text.anim is read again here (textbox.md, "Window geometry").
  if (fm->f.vm) fm->text.anim = CtSceneMem7E(fm->f.vm)[MR_FIELD_TEXTBOX_HEIGHT];
  // ...and the window's side is the machine's $0126 (1 = top, 2 = bottom), the byte C0/1FCD resolves and C0/1985 flips
  // on Y. The layout's own speaker rule above only places a window the machine has not created yet ($0126 = 0, while
  // $0127 is still 0 and nothing of it shows).
  if (fm->f.vm) { uint8_t sd = CtSceneMem7E(fm->f.vm)[MR_FIELD_TEXTBOX_SIDE];
              if (sd == 1) fm->text.top = TB_TOPY; else if (sd == 2) fm->text.top = TB_BOTY;
              static int sideDbg = -1, sidePrev = -1;                 // CT_TBSIDE: every change of the window's side
              if (sideDbg < 0) sideDbg = getenv("CT_TBSIDE") ? 1 : 0;
              if (sideDbg && sd != sidePrev) { printf("tbside: f%d $0126=%02X drawn top=%d\n", fm->frameNo, sd, fm->text.top); sidePrev = sd; } }
  fieldTextBoxFill(fm, &g_frame.textBox);
}

// The screen's level.
static void fieldLevelFill(FieldMain* fm) {
  g_frame.screen = (CtFrameScreen){ .level = 15, .levelOver = 15, .over = 0, .blankFrom = CAMH, .motLevel = 15 };   // (the frame's screen part)
  // Final brightness = min of the VM brightness (op 0xF0 / the destination scene's own startup fade)
  // and the transition fade (fade.level). Min, not multiply, so the two never compound: when a door fades
  // out the old scene is at vmBright 15 so min = fade.level; when fading in, the destination runs its own
  // startup fade (vmBright 0->15), which min tracks 1:1. SNES INIDISP model (0..15).
  {
    int vmb = fm->f.vm ? CtSceneBright(fm->f.vm) : 15;
    int br = vmb < fm->fade.level ? vmb : fm->fade.level;
    if (fm->turn.resume) br = fm->menu.t > 15 ? 15 : fm->menu.t;                          // C0/2824's $0119, this frame's own
    if (fm->turn.entry) br = 15 - fm->menu.t < 0 ? 0 : 15 - fm->menu.t;                   // C0/1949 / C0/0CD4's, as the menu block's
    // Ops DF / E1 (C0/3B71) and FF 96 (C0/4181) spin to the vblank that ends the frame of their visit and blank the
    // screen in it: 3B76 / 4186 `JSR C0/0B4E`, `LDA #80 / STA $2100`. A picture still lit is gone with that frame.
    if (fm->f.vm && (CtSceneReboot(fm->f.vm) || CtSceneColdReset(fm->f.vm))) br = 0;
    g_frame.screen.level = br; g_frame.screen.motLevel = br;   // (the frame's screen part: the level as drawn)
    if (fm->fight.defeatHold) { g_frame.screen.over = 1; g_frame.screen.levelOver = br; }   // (the defeat wait's sprites come after: applied below, on all)
  }
}

static void fieldBlankFill(FieldMain* fm) {
  // ...and so is the load screen (menu mode 0 / screen $0E): the shell blanks the field and runs its own program
  // (C2/8000 forces INIDISP $80 first). A parked $C3 sequence is a full-screen modal too (C0/3FBB, C0/3FD6).
  // ---- The field's V-IRQ force blank: scanlines 211..223 are black on hardware ----
  // C0/0B44 sets VTIME = 211 and every NMI re-arms the V-IRQ (C0/EA78); the handler C0/ECCC writes INIDISP := $80 in
  // that line's H-blank (ECF2-ECF4) unless $010F bit 7 is set (ECD5); the battle's IRQ D1/FE97 does the same. The
  // overworld and the C2 program's screens show all 224 lines. Applied after the composition and before the overlays
  // that replace the buffer; op 0xFF's ramp (C0/3FC1) is still under the blank. The mod fillBottomLines (interactive
  // runs only) draws those lines. field_irq_blank.md.
  if (!fm->world.on && (fm->stage.id < 0 || !fm->stage.open) && fm->menu.ldrCur < 0 && fm->nameId < 0 && !fm->turn.atbGate &&
      !(g_hostInteractive && CtSettingsGet()->fillBottomLines) && !fieldTallOn(fm) && !fieldTallBattle(fm)) {
    const uint8_t* ib = fm->f.vm ? CtSceneMem7E(fm->f.vm) : NULL;
    if (!(ib && (ib[FR_IRQ_SERVICE_OFF] & 0x80))) g_frame.screen.blankFrom = 211;
  }
  g_frame.screen.halt = fm->reset.stopColour;
  // The battle's screen brightness: $2100 as its NMI wrote it this frame (fight.inidisp, latched at the tick),
  // over everything the battle composes: the PPU scales the whole output (ppu.c: channel * brightness / 15; bit 7
  // blanks). $BB00 sits at $0F for a whole fight (CD:0D27 at entry, nothing else writes it on the attract's demo
  // battle); CF/E6F4's reset countdown is what walks it down.
  if (fm->fight.phase) { g_frame.screen.over = 2; g_frame.screen.levelOver = (fm->fight.inidisp & 0x80) ? 0 : (fm->fight.inidisp & 0x0F); }
}

FieldFightPic g_fightPic;
void fieldFightPageFill(const CtBattleHost* h, const uint8_t* m7) {
  FieldFightPic* const P = &g_fightPic;
  memcpy(P->page, m7, CtBattleTailHdma() ? 0x20000 : 0x10000);
  CtBattlePictureTables(h, P->page);
  P->host = *h; P->host.mem = P->page;
}
// The fight's boot shows the field's last OAM (fightFiguresFill): its entries as pieces, the last one first, as the PPU has them. Those
// off the picture stay out: the record holds CT_MOT_MAXSPR owners.
static void fightBootFigures(CtFightFigures* to) {
  CtFramePieces* const fp = &to->pieces; const CtFrameObjs* const fo = &to->objs;
  fp->n = to->owners = 0; to->hasObjs = 1;
  for (int e = 127; e >= 0; e--) {
    const CtFrameObj* q = &fo->e[e];
    const int y = q->y >= 224 ? q->y - 256 : q->y;
    if (q->x <= -q->size || y <= -q->size) continue;
    CtFramePiece* p = &fp->e[fp->n++];
    memset(p, 0, sizeof *p);
    p->size = (uint8_t)q->size; p->prio = (int8_t)q->prio; p->pal = (int8_t)q->pal;
    p->x = q->x; p->y = (int16_t)y;
    p->owner = q->owner >= 0 ? CtFightFiguresOwner(to, q->owner, q->ownerX, q->ownerY) : CtFightFiguresOwner(to, 0x10000 + e, q->x, q->y);
    p->sheet = q->sheet; p->frame = q->frame; p->unit = q->unit;
    p->src = CT_PIECE_SRC_OBJS; p->obj = (uint8_t)e;
  }
  to->under = fp->n;
}

// An art pack's effects, a mod: a program's cloud has no owner, and other art is shown on what has one alone. All of it is one
// that stands at one place, so that between two frames it stands still as it did. (The table full: it keeps the game's art.)
static void fightCloudOwner(CtFightFigures* F) {
  enum { CLOUD = 0x32000 };                                // (fight_figures.c's owners: 0x30000 the combatants', 0x31000 the numbers')
  const uint8_t* const cls = CtBattlePieceClasses(); int own = -1;
  if (!CtTechArtHas(0)) return;
  for (int i = F->under; i < F->pieces.n; i++) {
    if (cls[i] != CT_BPCLS_CLOUD) continue;
    if (own < 0) own = CtFightFiguresOwner(F, CLOUD, 0, 0);
    F->pieces.e[i].owner = own;
  }
}
// The fight's figures as a list. Their tiles and colours are taken from the OAM the NMI shipped: it is published beside the list (the
// entries, the OBJ VRAM image's names, the shipped CGRAM's OBJ rows) and each piece points at its entry there
// (field_bpieces_oam.c; battle_oam_build.md sec. 8). A check, CT_BATTLE_PIECESCMP (battle_pieces_cmp.h): the pieces as they were
// made against that OAM, and the pieces as they go to the painter.
static void fightFiguresFill(FieldMain* fm, int boot, int objOff) {
  FieldFightPic* const P = &g_fightPic; CtFightFigures* const F = &P->figs;
  if (boot) fightBootFigures(F);
  // (the combatants as the NMI uploaded them: the last compose's -- until a fight's first upload, the live ones. The rising numbers
  //  are OAM too, each in its combatant's entry: CF/E781 animates them in the frame service, ahead of the compose)
  else CtFightFiguresMake(F, &(CtFightFiguresFrom){ P->oam ? P->oamPage : P->page, P->oam ? &P->oamHost : &P->host, P->page, &P->host,
                                                    P->before ? P->page : NULL, fm->fight.defeatHold ? 0 : CT_FIG_MENU, fm->fight.defeatHold, 1 });
  if (fm->fight.phase && P->oam && !P->before) {
    static CtFramePieces made, given;
    const int cmp = CtBattlePiecesCmpOn();
    if (cmp) { made.n = F->pieces.n; memcpy(made.e, F->pieces.e, sizeof made.e[0] * (size_t)made.n); }
    int kept = 0;
    const int sw = CtBattlePiecesFromOam(&F->pieces, &F->objs, CtBattlePieceClasses(), &P->host, &P->ship, &P->oamHost, &kept);
    F->hasObjs = sw != 0;
    if (cmp) {
      given.n = F->pieces.n;
      for (int i = 0; i < given.n; i++) CtFramePieceResolve(&given.e[i], &F->pieces.e[i], F->hasObjs ? &F->objs : NULL);
      CtBattlePiecesCmp(&made, &given, sw, kept, &P->host, &P->ship, &P->oamHost);
    }
  }
  fieldPieceIdCheck(&F->pieces, F->hasObjs ? &F->objs : NULL, &fm->assets, fm->frameNo);
  if (!boot) fightCloudOwner(F);
  if (objOff) F->pieces.n = F->under = 0;
}
// The fight's part. Its page again: the one its lines were read from (fieldFightLinesFill) is older than the colours the
// frame's own work wrote since.
static void fieldFightFill(FieldMain* fm) {
  FieldFightPic* const P = &g_fightPic;
  const CtBattleHost* const h = &fm->fight.host;
  if (!fm->fight.compose) return;
  // (CC/E1B0's sheet is in VRAM from the NMI at the head of the frame before the arm, and a fight's picture is the
  //  cartridge's of the frame after: the boot's last two pictures)
  if (fm->fight.phase && g_bootHave && h->frames >= CtBattleBootSheetFrame(h) - 1) fieldBootObjSheet(CtSceneMem7E(fm->f.vm));
  fieldFightPageFill(h, CtSceneMem7E(fm->f.vm));
  // (after the ack the page is the field's: the composition reads the fight's last feet)
  if (!fm->fight.phase && g_battleEndFeetOn) memcpy(P->page + BR_FOOT_X, g_battleEndFeet, sizeof g_battleEndFeet);
  P->paused = fm->fight.phase && CtBattlePaused(h);
  P->strip = fm->fight.phase && g_bStripOn ? g_bStripShown : P->host.stripVram;
  const uint8_t* const words = CtFightWordsStrip(P->strip, P->page);
  P->words = words != NULL;
  if (words) P->strip = words;
  if (fm->fight.phase) CtFightWordsMessage(&P->host, CtBattleMsgItem());
  P->ship = CtBattleOamShipped(h);
  P->oam = fm->fight.phase && CtBattleOamShown(h, &P->oamHost, &P->oamPage);
  // (before the fight's first compose is uploaded, the field's OAM: battleFieldOamOrder. The compose shown is
  //  the one of the frame before the picture's; the first is the band's arm frame's.)
  P->before = fm->fight.phase && g_battleObjSaved && (P->oam ? P->oamHost.frames : h->frames) < CtBattleBootArmFrame(h);
  // (the field's last OAM and VRAM, which no NMI of the boot ships again -- but one CGRAM, the page every NMI ships:
  //  the field's C0/712E on ticks 1-2, the fight's CD/08B4 -> CF/E3C0 from tick 3, the arena's own colours)
  const int boot = P->before && g_bootHave && !g_picUnseen;
  if (boot) fieldFrameObjsFill(&P->figs.objs, fm->f.vm, g_bootOam, g_bootVram, h->fxCgram, 1);
  // (the sprites off the arena's lines: HDMA channel 4's record there is $BE8D, TM and TS -- no sprite shows on a frame with
  //  the OBJ bit off TM, unless the sub screen's reach the picture by the math. battle_sprite_zorder.md, "Off the screens".)
  const uint8_t* const m = P->page;
  const int objOff = fm->fight.phase && h->frames > 0 && !CtBattleTailHdma() && !(m[BR_PPU_HDMA_TM] & 0x10)
              && !((m[BR_PPU_HDMA_TM + 1] & 0x10) && (m[BR_PPU_HDMA_CGWSEL] & 0x02) && (m[BR_PPU_HDMA_CGWSEL + 1] & 0x27));
  if (!g_picUnseen) fightFiguresFill(fm, boot, objOff);
}

void fieldFrameFill(FieldMain* fm, const CtFrameMap* map) {
  fieldObjOffFill(fm);
  fieldBg3PlaneFill(fm);                                   // the BG3 caption plane (field_caption_plane.md)
  fieldWindowsFill(fm, map);
  fieldActorsFill(fm);
  fieldFightFill(fm);
  fieldSpritesFill(fm, map);
  fieldBoxFill(fm);
  fieldWipeFill(&g_frame.windows, CtWramSys(fieldWram()), &g_frame.palette);
  fieldLevelFill(fm);
  // ...and C0/2824's end on the frame $0119 reaches 0F: C0/2842 `STZ $1E`, C0/2844 `STZ $0407`, the RTS back into
  // the main loop -- the same completion the menu block runs for the overworld's return (its phase-3 branch).
  fieldResumeEnd(fm);   // C0/2824's end of the field's return from the menu (C0/2842-2844).

  fieldBlankFill(fm);
}

// CT_DRAWPURE=1 (the decoupling's guard): the game's 128 KB as the parts were filled (for a stage, as its step left them)
// against the same as the picture is presented. A byte that changed between is game logic inside the drawing. Counted apart for a room, a fight and a stage of
// bank C3 (the gate warp too), whose program runs in the middle of the frame.
static struct { int on; uint8_t* w; long frames[3], bad[3], told[3]; } s_pure = { -1, NULL, { 0 }, { 0 }, { 0 } };
static void drawPureTotals(void) {
  printf("drawpure: room %ld frames %ld changed, fight %ld frames %ld changed, stage %ld frames %ld changed\n", s_pure.frames[0],
         s_pure.bad[0], s_pure.frames[1], s_pure.bad[1], s_pure.frames[2], s_pure.bad[2]);
  fflush(stdout);
}
void fieldDrawPureBegin(const FieldMain* fm) {
  if (s_pure.on < 0) { s_pure.on = getenv("CT_DRAWPURE") != NULL; if (s_pure.on) { s_pure.w = (uint8_t*)malloc(0x20000); atexit(drawPureTotals); } }
  if (s_pure.on && s_pure.w && fm->f.vm) memcpy(s_pure.w, CtSceneMem7E(fm->f.vm), 0x20000);
}
void fieldDrawPureEnd(const FieldMain* fm) {
  if (s_pure.on <= 0 || !s_pure.w || !fm->f.vm) return;
  const uint8_t* now = CtSceneMem7E(fm->f.vm);
  const int k = stageHasPicture(fm) ? 2 : fm->fight.phase ? 1 : 0;
  s_pure.frames[k]++;
  if (!memcmp(s_pure.w, now, 0x20000)) return;
  s_pure.bad[k]++;
  if (s_pure.told[k]++ >= 8) return;
  printf("drawpure: f%d %s:", fm->frameNo, k == 2 ? "stage" : k ? "fight" : "room");
  for (int a = 0, n = 0; a < 0x20000 && n < 8; a++) if (s_pure.w[a] != now[a]) { printf(" %02X:%04X %02X->%02X", 0x7E + (a >> 16), a & 0xFFFF, s_pure.w[a], now[a]); n++; }
  printf("\n");
}
