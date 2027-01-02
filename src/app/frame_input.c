// frame_input.c -- the frame's first phases: the window's events, the pad, the menus asked for, and who runs this frame.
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
#include "soundpack.h"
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
#ifdef __APPLE__
#include "macos.h"
#endif
#include "host_screen.h"

// ---- scene state (rebuilt on a door transition) ----
// (Field, the scene state: field_collide.h)

// The F1 overlay, modal: draws the paused picture and the options until the player closes them; 1 = leave the game.
static int fieldOptionsModal(CtPresenter* pr, SDL_AudioDeviceID dev) {
  if (dev) SDL_PauseAudioDevice(dev, 1);
  int open = 1, quit = 0;
  CtSettingsKept kept; CtSettingsKeepBegin(&kept);
  g_hostInOptions = 1; CtTouchPadReset();            // the overlay takes the fingers (no button stays held)
  SDL_ShowCursor(SDL_ENABLE);                        // the overlay is clicked
  while (open) {
    SDL_Event e;
    fieldPadTest(1);
    while (SDL_PollEvent(&e)) {
      if (e.type == SDL_QUIT) { quit = 1; open = 0; }
      // (Android: SDL stops this thread once the queue is empty, and an app swiped away never runs again: written here)
      else if (e.type == SDL_APP_WILLENTERBACKGROUND || e.type == SDL_APP_TERMINATING) CtSettingsKeep(&kept, SDL_GetTicks(), 1);
      else if (fieldPadEvent(&e)) continue;          // a controller came or went, or it is controller 2's button
      if (CtOverlayProcessEvent(&e)) continue;       // a binding being captured, a widget typing
      if (e.type == SDL_KEYDOWN && !e.key.repeat && (e.key.keysym.sym == SDLK_F1 || e.key.keysym.sym == SDLK_ESCAPE)) open = 0;
#ifdef __ANDROID__
      if (e.type == SDL_KEYDOWN && !e.key.repeat && e.key.keysym.sym == SDLK_AC_BACK) open = 0;   // the Back button
#endif
      if (e.type == SDL_CONTROLLERBUTTONDOWN && e.cbutton.button == CT_PAD_OPTIONS_BUTTON) open = 0;
    }
    CtSongSaid said;                                 // the songs' export under way, whatever tab is shown: some of it a frame
    for (const Uint32 from = SDL_GetTicks(); CtSongsExportGoing() && SDL_GetTicks() - from < 12; ) CtSongsExportStep(&said);
    int ch = CtOverlayFrame();
    CtSettingsKeep(&kept, SDL_GetTicks(), 0);
    hostObjLimits();
    if (ch & CT_OVL_VIDEO) hostApplyVideo(pr);
    if (ch & CT_OVL_CLOSE) open = 0;
    if (ch & CT_OVL_QUIT) { quit = 1; open = 0; }
    if (ch & CT_OVL_RESET) { fieldResetAsk(); open = 0; }
    hostDrawPicture(pr);
    CtOverlayRender();
    CtPresentSwap(pr);
    if (!CtSettingsGet()->vsync) SDL_Delay(16);
  }
#ifdef __APPLE__
  CtMacTakeSettingsRequest(); // Already-open Settings commands must not reopen it on close.
#endif
  CtSettingsSave();
  CtSongsExportStop();                               // (its steps are this loop's)
  g_hostInOptions = 0; CtTouchPadReset();
  g_hostCursorMoveMs = SDL_GetTicks();               // the cursor's idle time starts at the close
  g_hostT0 = -1.0; g_hostFrames = 0;                 // the pause is not a stall to catch up on
  if (dev) { SDL_ClearQueuedAudio(dev); SDL_PauseAudioDevice(dev, 0); }
  return quit;
}

// main()'s frame loop's own statics, at file scope so the loop's blocks can move into functions (D8).
static int wsEv = -1;

// ---- The frame, phase by phase ----

// The window's events, the options over the game, and what a harness asked of this frame.
void frameHostEvents(FieldMain* fm) {
  g_picUnseen = !fieldShotNear(fm->frameNo);
  fieldCrashContext(fm);
  fm->irq.preFlip = 0;                             // set by this frame's return-chain wait, if any (the battle's ack)
  fm->irq.commit = 0;
  // C0/000E, the cold init, reached from a running game this frame (the demo battle's CF/E702, the defeat's C0/02CA):
  // requested where the ROM jumps, performed once below the battle block.
  fm->reset.cold = 0; fm->reset.why = "";
  fm->fade.loadAtTop = (fm->fade.phase == FADE_LOAD);                     // the frame began inside a load (the NMI off: C2/851B's reset gate)
  fm->pad.tap = 0;                                  // the pad buttons this frame's events pressed (field_nmi.c)
  fm->world.run.enterReq = 0;                              // C2/3577 -> C2/35E5 this frame: the lead's input frame read A held
  fm->fight.endReq = 0;                            // F8 this frame = the C1/8357 controller-2 debug instant-end
  fm->fade.entryFrame = 0;                           // this frame is C0/2848's `JSR C0/286C` entry frame (a
                                                   // pipeline frame with no C0/00BF in it -> no VM tick)
  fm->optionsReq = 0;                              // F1 (or the controller's Guide): the options overlay, this pass
  g_touchOn = g_hostInteractive && CtTouchPadEnabled(g_padUsed);
  CtTouchPadNewFrame(); CtTouchPadTest(fm->frameNo);
  if (fm->frameNo == 0 && getenv("CT_NOTICE")) hostNotice(getenv("CT_NOTICE"));   // (harness: a notice of its own)
  hostMarginsNotice();
  fieldPollEvents(fm);   // the window's events (moved out of main() unchanged, D8)
  hostCursorUpdate(fm->pr);
  // The stick has no button event that says the controller is in use: a push of it does.
  { static uint16_t stickPrev = 0; uint16_t sp = fieldStickPad(), se = (uint16_t)(sp & ~stickPrev); stickPrev = sp;
    if (se && !g_padUsed) { g_padUsed = 1; CtTouchPadReset(); } }
  // The options overlay (F1): the game stands still -- no tick, no sound -- while the player edits settings.h's options
  // over the last picture; they are saved on close, and the host clock re-anchors so the pause costs no catch-up.
#ifdef __APPLE__
  if (CtMacTakeSettingsRequest() && CtOverlayAvailable()) fm->optionsReq = 1;
#endif
  if (fm->optionsReq && fieldOptionsModal(fm->pr, fm->sound.dev)) fm->running = 0;
  fieldResetAskFrame(fm);
  // CT_ART_EXPORT_AT=<frame>:<folder> (probe): the options' Export the scenery, as the game runs.
  { static const char* ex; static int asked; if (!asked) { asked = 1; ex = getenv("CT_ART_EXPORT_AT"); }
    const char* to = ex ? strchr(ex, ':') : NULL; int kept = 0;
    if (to && fm->frameNo == atoi(ex)) { const int n = CtMapArtExport(to + 1, 0, 0, 255, 0, -1, &kept); printf("art-export: f%d %d written, %d kept\n", fm->frameNo, n, kept); } }
  // CT_SETTINGS_AT=<frame>:<section>.<key>=<value>[,...] (probe): an option changed as the game runs, as the overlay does.
  { static const char* sa; static int asked; if (!asked) { asked = 1; sa = getenv("CT_SETTINGS_AT"); }
    for (const char* q = sa; q && *q; ) {
      char one[320] = ""; int at = -1;
      if (sscanf(q, "%d:%319[^,]", &at, one) == 2 && at == fm->frameNo) printf("settings: f%d %s%s\n", at, one, CtSettingsSet(one) ? "" : " NOT READ");
      q = strchr(q, ','); if (q) q++; } }
  // CT_OVERLAY_SHOT=<out.bmp>[@frame][:tab] (probe): at that frame (default 60) draw the overlay over the picture on
  // tab 0..3, save the window as a BMP and leave -- how the overlay is checked headless (SDL_VIDEODRIVER=dummy).
  { const char* os = getenv("CT_OVERLAY_SHOT");
    if (os && CtOverlayAvailable()) {
      char path[512]; snprintf(path, sizeof path, "%s", os);
      int at = 60, tab = 0; char* q = strrchr(path, ':'); if (q && q > path + 1) { tab = atoi(q + 1); *q = 0; }
      q = strrchr(path, '@'); if (q) { at = atoi(q + 1); *q = 0; }
      if (fm->frameNo == at) {
        if (g_lastShown) {                                 // (with its own record: hostFrameDone went on to the next one's)
          g_motIdx ^= 1; hostUploadPictureAt(fm->pr, g_lastShown, g_lastShownW, 256, 0); g_motIdx ^= 1;
        } else hostUploadPicture(fm->pr, fm->fb);
        if (tab == 9) hostDrawPicture(fm->pr);             // (:9 -- the picture alone, no overlay)
        else for (int i = 0; i < 3; i++) { CtOverlaySelectTab(tab); CtOverlayFrame(); hostDrawPicture(fm->pr); CtOverlayRender(); }
        int ow, oh; CtPresentOutputSize(fm->pr, &ow, &oh);
        CtPresentSaveBMP(fm->pr, path);
        printf("overlay-shot: f%d tab %d -> %s (%dx%d)\n", fm->frameNo, tab, path, ow, oh);
        fm->running = 0; } } }

  // (the title's own picture belongs to the frame that drew it: the probe above has had it; a frame that does not draw
  //  the title breaks the chain of latches the frames between interpolate along)
  g_hostTiChain = g_hostTi != NULL; g_hostTi = NULL;
  // ---- Sound: one frame of the SPC700, then hand the DSP's samples to SDL ----
  // The SPC700 runs on its own clock (32040*32 cycles/s): advance it one video frame's worth and drain what it
  // produced. Queue-depth gated like the LakeSnes reference loop, so a slow frame does not pile up latency.
  if (fm->sound.spc) {
    fieldAudioFrame(fm, &fm->f);   // the frame's sound (moved out of main() unchanged, D8)
  }

  // --reentertest N: at frame 3 drive a door transition (next.kind=1 -- the same at-black block + camera re-seed as
  // an overworld entry next.kind=3) into scene N, whose own spawn is the arrival (next.x/Y = -1 sentinel). The initial
  // scene is single-screen (camX pinned near 0); after the transition into a multi-screen scene the scroll camera
  // must re-centre (px-128).
  if (fm->args.reenterDest >= 0 && fm->frameNo == 3 && !fm->fade.phase && fm->next.kind == NEXT_NONE) {
    fm->next.kind = NEXT_ROOM; fm->next.dest = fm->args.reenterDest; fm->next.x = -1; fm->next.y = -1; fm->next.tileX = fm->next.tileY = -1; fm->next.facing = 0; fm->next.hasFlags = 0; fm->fade.phase = FADE_OUT; g_arrivalFromSpawn = 1;   // a debug re-entry: the dest's own spawn
    // The facing it asks for reaches the lead as a committed change's does: C0/0CBC copies the staged $0116 into
    // $0104, and the location loader's lead arm (C0/42B8) takes the facing from $0104's bits 0-1. The lead is drawn
    // from the VM, so $0104 must carry it.
    { uint8_t* dw = CtWramSys(fieldWram()); if (dw) dw[MR_FIELD_LEAD_FACING] = (uint8_t)((dw[MR_FIELD_LEAD_FACING] & ~3) | (fm->next.facing & 3)); }
  }
}

// The location change's fade and load, and what of the field stands under a menu's fade or a pause.
void frameTransition(FieldMain* fm) {
  // ---- Scene-transition fade machine (runs in both field and overworld modes) ----
  // A door/entry captures its destination (next.kind) and sets fade=1; the transition runs at black; fade.level is MIN'd with
  // the scene brightness at render; input is frozen while fade != 0. While a change is latched the host reads the ROM's
  // clock instead of its own: $0119, the INIDISP shadow (C0/EC55 `LDA $0119 / BNE +2 / LDA #$80 / STA $2100`), which the
  // pending-change drain (C0/0C91-0C9A, in CtSceneTick) fades one step a frame and commits at 0. Gated !world.on: the
  // latch is never cleared and CtSceneTick does not run on the overworld.
  fm->fade.byRom = 0;
  { uint8_t* rw = CtWramSys(fieldWram());
    // ...but not while a gate warp owns the screen: C0/3FAF ramps $0119 itself (3FBB) and leaves the field main
    // loop for good, so the drain never drives this fade or commits; the warp's own reboot delivers the location.
    if (rw && (rw[FR_TRANSFER_REQ] & 0x80) && !fm->world.on && fm->f.vm && !fm->gate.phase && fm->menu.phase != MENU_PHASE_PAUSE) { fm->fade.byRom = 1; fm->fade.phase = FADE_OUT; fm->fade.level = rw[FR_INIDISP_SHADOW]; } }
  // (the exit's commit, C0/0C91 on a black screen, comes after the Start poll of the same pass, C0/00A1: below)
  fm->exitDue = fm->fade.phase == FADE_OUT && fm->fade.level <= 0 && (fm->fade.byRom || fm->menu.phase == MENU_PHASE_PAUSE);
  if (fm->menu.phase != MENU_PHASE_PAUSE && !fm->exitDue) fieldFadeFrame(fm);   // the location change's fade out, load and fade in (D8: fieldFadeFrame)
  // This frame belongs to C0/2848, not to C0/0097: no joypad (C0/881E with $011F forced to 0), no box machine, no menu
  // check, no C0/0C76; the entry frame runs no C0/00BF either. The entry frame flips the table-set bit once: its `JSR
  // C0/286C` ends in C0/0B28 (`JSL FD/C124 / JSL FD/C2C1 / JSL FD/C1EE` and a vblank wait), and FD/C2C1 flips $0153 bit 0
  // (C2CE TSB / C2DA TRB); every later flip is the main loop's C0/00C7. field_window_wipe.md.
  if (fm->fade.entryFrame && !fm->world.on && fm->f.vm) { uint8_t* rw = CtWramSys(fieldWram()); if (rw) CtHdmaTableBuild(rw); }
  // The load's last JSLs (its init runner's and obj0's slot 1's sound commands, ct_vm.c gLoadPost) reach the SPC where
  // the cartridge's CPU reaches them: as many frames before the load's last one as the object pass's work after each
  // takes. On a walked field load each lands inside its frame, at the cycle the CPU reaches the JSL (LOAD_NMIOFF_AT, then
  // the walk's work before it), since the driver answers by the state it is in (field_load_cost.md sec. 17).
  fieldLoadPostsWalked(fm);   // the load's sound posts inside a walked load (field_load_cost.md sec. 17).
  fieldLoadPostsFrame(fm);   // the load's sound posts outside a walked load.
  fm->fade.inLoad = ((fm->fade.phase == FADE_LOAD || (fm->fade.phase == FADE_IN && fm->fade.ramp)) && !fm->world.on && fm->f.vm != NULL);
  // C0/2824, the field's fade-in after a menu, is drawn from the reloaded field (C0/01A5 the map, C0/7506/7553 the camera
  // from $0102/$0103, C0/286C the objects), not the frame the menu froze: each iteration is `INC $19 / JSR C0/881E / JSR
  // C0/00DE / JSR C0/EC60`, so these frames run the field's own frame with no scheduler, no C0/59D9, no movement and no
  // input, and the ramp as the brightness.
  fm->turn.resume = (fm->menu.phase == MENU_PHASE_RESUME && !fm->world.on && fm->f.vm != NULL);
  // ...and the entry fade into a menu the same way (C0/0CCE's `DEC $19 / JSR C0/881E / JSL FD/FFF7 / JSR C0/EC60` for op
  // C8; C0/1949's `DEC $19 / JSL FD/C2C1 / JSR C0/EC60` for X and Y): the main loop halts, but the field's NMI goes on
  // shipping the live page `$7E:2200` to CGRAM and its IRQ steps the tiles on `$0153`. The edge frame (menuT's first)
  // joins them after the arms below. Measured on playthrough legs 156 and 144: menu_shell_timing.md.
  fm->turn.entry = (fm->menu.phase == MENU_PHASE_OPENING && fm->menu.t < 15 && !fm->world.on && fm->f.vm != NULL);
  fm->turn.held = fm->turn.resume || fm->turn.entry || fm->menu.phase == MENU_PHASE_PAUSE;
  fm->pauseEnd = 0;
  fm->turn.heldPre = fm->turn.held;                    // ...before the edge frame joins: the loop's later iterations
  if (dbg.fadeTrace && (fm->fade.phase || fm->fade.level < 15))
    fprintf(stderr, "fade=%d bri=%2d inWorld=%d kind=%d f%d\n", fm->fade.phase, fm->fade.level, fm->world.on, fm->next.kind, fm->frameNo);
}

// The pad of a harness (--walkscript, --play), and the frame's pad word from it or from the player.
void frameScriptedPad(FieldMain* fm) {
  // ---- The headless drive, parsed before the mode split ----
  // One direction per frame feeds the field mover, the world mover and the oracle alike. It is parsed here because
  // the overworld path never reaches the field-only half of the loop (it ends in `continue`).
  fm->walk.dx = 0; fm->walk.dy = 0;
  // The buttons the drive holds down this frame: physical ones, joined to the keys' in pad.serial below.
  fm->walk.a = 0; fm->walk.b = 0; fm->walk.x = 0; fm->walk.start = 0;
  // 'H<hex>:N' = the raw pad for N frames, in the oracle's --btnscript order (B=1 Y=2 Sel=4 Start=8 Up=10 Down=20
  // Left=40 Right=80 A=100 X=200 L=400 R=800): the controller word holds exactly that mask, so a route written for the
  // cartridge (tools/playthrough.py) drives the port with the same bytes -- combinations, Y/L/R/Select included.
  fm->walk.mask = 0;
  // ---- --play: the goal-directed driver ----
  // --walkscript is a flat per-frame direction list that reports nothing. This runner takes goals and reports every
  // step; a step that cannot make progress fails by name instead of idling.
  //
  //   --play "goto:19,47; a; wait:30; a:3; goto:20,10"
  //     goto:TX,TY   walk to tile (TX,TY). Greedy: close the dominant axis, switch axis when a step
  //                  is refused. Gives up after `stall` frames without progress and prints FAIL.
  //     a[:N]        press A N times (default 1), one press per 8 frames so a textbox can advance
  //     wait:N       idle N frames
  //     u|d|l|r:N    hold a direction N frames (the --walkscript primitive, for when a goal is wrong)
  //   Steps run in order; the script ends silently when the last one completes.
  //   CT_DRIVEDBG=1 explains any refusal (the movement gate + the collision extent).
  // Where the driver thinks it is: the field measures in 16 px map tiles; the overworld player is an 8 px quantized
  // stepper (C2/3404; its place is $0283 / $0285), so `goto` counts 8 px cells there.
  fm->walk.drvCx = fm->world.on ? (CtWorldScrollAt(fm->world.data.wram, WR_PARTY_X) >> 3) : ((int)fm->lead.px / 16);
  fm->walk.drvCy = fm->world.on ? (CtWorldScrollAt(fm->world.data.wram, WR_PARTY_Y) >> 3) : ((int)fm->lead.py / 16);
  if (fm->args.playScript) {
    fieldPlayScriptFrame(fm);   // the --play script's frame (moved out of main() unchanged, D8)
  }
  // Scripted per-frame input (--walkscript): u/d/l/r walk, a = talk; not gated on --selftest. An event-anchored script
  // (tools/playthrough_events.py): `W<addr>=<val>` / `W<addr>!<val>` (hex; a $7F byte as 1xxxx) holds the script until
  // the byte reads (or no longer reads) the value, and the tokens after it run from that frame. A script with no `W`
  // keeps the absolute frames below.
  if (fm->args.walkScript && wsEv < 0) wsEv = strchr(fm->args.walkScript, 'W') != NULL;
  if (fm->args.walkScript && wsEv) {
    static const char* wp; static int wleft, wlast = -1; static char wc; static unsigned whm;
    if (!wp) wp = fm->args.walkScript;
    if (fm->frameNo != wlast) {
      wlast = fm->frameNo;
      for (int guard = 0; guard < 64 && wleft == 0 && *wp; guard++) {
        char c = *wp++;
        if (c == 'W') {
          const char* q = wp;
          unsigned a = (unsigned)strtoul(q, (char**)&q, 16); char op = *q++; unsigned v = (unsigned)strtoul(q, (char**)&q, 16);
          const uint8_t* m = fm->fight.phase && fm->fight.host.mem ? fm->fight.host.mem : (fm->f.vm ? CtSceneMem7E(fm->f.vm) : NULL);
          int ok = a == 0xFFFFF ? ((fm->fight.phase != 0) == (v != 0)) == (op == '=')       // FFFFF: in a fight
                 : m && a < (fm->fight.phase && fm->fight.host.mem ? 0x10000u : 0x20000u) && ((m[a] == (uint8_t)v) == (op == '='));
          { static int dbg = -1; if (dbg < 0) dbg = getenv("CT_WSDBG") ? 1 : 0;
            if (dbg && ok) printf("wsdbg f%d met W%05X%c%02X (fight %d)" CT_NL, fm->frameNo, a, op, v, fm->fight.phase); }
          if (!ok) { wp--; break; }                     // not yet: hold here, no keys this frame
          wp = q; if (*wp == ',') wp++;
          continue;
        }
        whm = 0;
        if (c == 'H') whm = (unsigned)strtoul(wp, (char**)&wp, 16);
        if (*wp == ':') wp++;
        wleft = (int)strtol(wp, (char**)&wp, 10); wc = c;
        if (*wp == ',') wp++;
      }
      if (!*wp && wleft == 0 && g_wsEndAt < 0) {          // the script is spent: CT_DUMPWRAM_AT=end dumps here
        g_wsEndAt = fm->frameNo; printf("walkscript-end f%d" CT_NL, fm->frameNo); }
      if (wleft > 0) {
        if (wc == 'H') {
          fm->walk.mask = (uint16_t)whm;
          if (whm & 0x080) fm->walk.dx = 1; else if (whm & 0x040) fm->walk.dx = -1;
          if (whm & 0x020) fm->walk.dy = 1; else if (whm & 0x010) fm->walk.dy = -1;
        }
        wleft--;
      }
    }
  } else
  if (fm->args.walkPipe) {
    fieldWalkPipeFrame(fm);   // the --walkpipe drive's frame (moved out of main() unchanged, D8)
  } else
  if (fm->args.walkScript) {
    fieldWalkScriptFrame(fm);   // the --walk script's frame (moved out of main() unchanged, D8)
  }
  // The frame's controller word, the physical buttons that are down -- the one the oracle is handed below, on either
  // side of the hop -- and the NMI's pad latch is made from it (fieldPadNmi: C2/84D2, one frame behind, as on the
  // console). Nothing past this line asks for a button: the game's readers take the latch's words, decoded through the
  // button map ($2993-$299A) or raw where the ROM reads them raw (pad_readers.md has the table).
  fm->pad.serial = (uint16_t)(fieldPadSerialBits(fm->args.walkScript || fm->args.playScript, fm->walk.dx, fm->walk.dy, fm->walk.a, fm->walk.b, fm->walk.start, fm->walk.x, fm->frameNo)
                                        | fm->walk.mask | fm->pad.tap);
}

// Start, the party exchange and the menu from the pad, then the menus a script asks for.
void frameMenuRequests(FieldMain* fm) {
  // ---- X-button menu entry: two polls, one menu program (`JSL $C2:8000` with A = 1; C2/808F[mode] picks the opening
  // screen) ----
  // Field (disasm/notes/menu_entry.md): C0/1920 `LDA $00F6 BIT #40`, the X edge -> C0/192F-193D's gates ($011F != 0,
  // $0162 == 0, $0110 == 0) -> C0/1946 $0407=FF -> C0/1949 fade; C0/00A1 is the only `JSR C0/18D9`, so the poll runs only
  // inside the main loop (CtSceneOffMainLoop).
  // Overworld (disasm/notes/menu2_overworld_entry.md): C2/3567, gated on `$027C == 1`, reads the held word $00F8 (`BIT
  // #$0040`) -> C2/35F3 `STA $027C` = 5 -> C2/251E's `JSL C2/8000`; held, so a held X re-opens the menu one frame after
  // the close.
  // The $7E image is the host's on both sides, so s7/glb below serve the overworld too (f.vm is NULL out there).
  fm->s7 = CtWramSys(fieldWram());
  fm->glb = CtWramGlb(fieldWram());
  fieldPauseInput(fm);                             // C0/18D9's own head: Start, ahead of the Party and Menu polls
  if (fm->exitDue && fm->menu.phase != MENU_PHASE_PAUSE) {   // ...and C0/0C76 after it: the exit held back above
    fm->fade.byRom = 1; fieldFadeFrame(fm); fieldLoadPostsWalked(fm); fieldLoadPostsFrame(fm);
    fm->fade.inLoad = fm->fade.phase == FADE_LOAD && !fm->world.on && fm->f.vm != NULL;
  }
  // ---- The Party button (Y): the party exchange (C0/18D9's C0/1916 `LDA $00F6 / BIT #01` -> C0/1985) ----
  // With a message window up C0/1985 only moves it to the other side; with none, C0/198E-19A5's gates (the storyline
  // $7F0000 >= 0x49, $011F != 0, $0162 == 0, $0110 == 0), the X path's own fade (C0/19A7-19BF), C0/0B4E, C0/011B and
  // C0/19C7-19CE `LDA #05 / JSL C2/8000`: mode 5, screen $07. On the overworld the lead's poll writes `$027C = 9`
  // (C2/3605-3614) and the dispatch C2/23DB sends 9 to C2/251E, whose C2/2545-2552 picks mode 5 for it: the overworld's
  // fade and stash, no C0/011B and no $0407 (menuExchOn 3). menu2_form_screen.md.
  if (fm->world.on && fm->s7[MR_WORLD_LOOP_STATE] == 9 && !fm->world.run.mainBusy && fm->menu.phase == MENU_PHASE_NONE && !fm->fight.phase && !fm->gameOver && fm->menuFb && !fm->fade.phase && !fm->next.kind) {
    fm->menu.phase = MENU_PHASE_OPENING; fm->menu.t = 1; fm->menu.screen = 0x07; fm->menu.exchOn = 3; fm->menu.exch68 = 0;   // (1: the pass before stored the 9)
    CtWorldSpawnVm(fm->s7, 0xC2, 0x2EC1);                    // C2/2522-2527, after that pass
    if (getenv("CT_SHOPTRACE")) printf("exchange: f%d overworld Y ($027C = 9) -> mode 5, screen $07\n", fm->frameNo);
  }
  {
    const int partyNew = CtJoypadNewWord(fm->s7, CtJoypadPort(fm->pad.serial)) & CT_PAD_PARTY;   // ($F6, as the latch below makes it)
    if (partyNew && roomHasFrame(fm) && !fm->gameOver && fm->menuFb && fm->f.vm && !fm->fade.phase && !fm->next.kind
        && fm->s7[MR_FIELD_TEXTBOX_SIDE] == 0                                 // C0/1985 `LDA $26 / BEQ ->198E` (else the flip)
        && fm->glb[B7_STORYLINE] >= 0x49                             // C0/198E-1995
        && CtSceneExplore(fm->f.vm) && fm->s7[FR_DECISION_STATE] == 0 && fm->s7[FR_MENU_REFUSED] == 0   // C0/1998-19A5
        && !CtSceneOffMainLoop(fm->f.vm)) {                    // C0/18D9 runs only inside C0/0097's loop
      fm->menu.phase = MENU_PHASE_OPENING; fm->menu.t = fieldMenuFadeT0(fm->args.menuTest ? NULL : fm->f.vm, fm->world.on); fm->menu.screen = 0x07; fm->menu.exchOn = 1; fm->menu.exch68 = 0;
      if (!fm->reset.hold && fm->stage.open <= 0 && fm->gate.phase != 3 && !fm->fade.entryFrame)
        CtMenuClockTick(fm->s7);                               // the frame's head tick first (the X path's note)
      fm->s7[FR_PLAY_CLOCK_PAUSE] = 0xFF;                                    // C0/19A7-19A9
      CtJoypadLatchNew(fm->s7, CtJoypadPort(fm->pad.serial));   // C0/0097-009F, ahead of the poll at the same head
      memcpy(fm->menuFb, fm->fb, (size_t)CAMW * CAMH * 3);         // the field is halted under the synchronous fade
      if (getenv("CT_SHOPTRACE")) printf("exchange: f%d Y -> mode 5, screen $07\n", fm->frameNo);
    }
  }
  fieldMenuOpenInput(fm);   // the Menu press (X), polled after the Party one (C0/1916 before C0/1920); C2/2522 on the overworld
  // ---- The shop (op 0xC8 $80-$BF, parked by the VM: C0/3757 armed $0117 bit 6) ----
  // The main loop's C0/0CC7 arm fades (C0/0CCE: DEC $19 per frame with only C0/881E ($1F = 0), FD/E39C and the NMI wait;
  // the field picture is frozen, as under the X menu's C0/193E), C0/0CEA saves the field state (C0/011B) and C0/0D18 `JSL
  // $C2:8000` with A = 2 (mode 2 -> screen $0C, C2/808F) and X = operand & $3F; no $0407 = FF write. Both C8 arms are
  // C0/0C76's (the main loop's C0/00A4), so an op parked inside a C0/2848 fade-in waits for its end.
  if (roomHasFrame(fm) && !fm->gameOver && fm->menuFb && fm->f.vm && CtSceneShop(fm->f.vm) >= 0
      && (CtSceneShop(fm->f.vm) & 0x80) && !fm->fade.inLoad) {
    // The fade's first DEC is this frame's: the op parks in the event pass of frame N (C0/00C4), this host sees it at
    // the head of N+1, and C0/0C76 -> C0/0CCE runs at that same head (C0/00A4): `DEC $19` on N+1. The same C0/0CCE
    // serves the C8 screens below.
    fm->menu.phase = MENU_PHASE_OPENING; fm->menu.t = fieldMenuFadeT0(fm->args.menuTest ? NULL : fm->f.vm, fm->world.on); fm->menu.opt = 0; fm->menu.screen = 0x0C; fm->menu.shopOn = 1;   // (C0/0CCE is the next frame's)
    memcpy(fm->menuFb, fm->fb, (size_t)CAMW * CAMH * 3);
    if (getenv("CT_SHOPTRACE")) printf("shop: f%d op C8 %02X -> shop %02X (mode 2, screen $0C)\n",
                                       fm->frameNo, CtSceneShop(fm->f.vm), CtSceneShop(fm->f.vm) & 0x3F);
  }
  // ---- The save point's save (op 0xC8, an even operand: C0/0CFC `LDA #06` -> mode 6 -> screen $0B, C2/808F) ----
  // The shop's launcher (C0/0CC7, 0CEA, 0D18, 0D1C, 0D33). Screen $0B (C2/D4F0) is the Save screen without the ribbon:
  // substate 0 C2/D4F8 (no C2/CEDC gate), substate 1 C2/D506 with B -> C2/82B2 (the menu closes) where screen 6's goes to
  // the ribbon (C2/9A98), substates 2/3 the Save screen's own C2/CF61 / C2/CF92. menu2_save_rest.md.
  if (roomHasFrame(fm) && !fm->gameOver && fm->menuFb && fm->f.vm && CtSceneSavePoint(fm->f.vm) >= 0
      && !fm->fade.inLoad) {
    fm->menu.phase = MENU_PHASE_OPENING; fm->menu.t = fieldMenuFadeT0(fm->args.menuTest ? NULL : fm->f.vm, fm->world.on); fm->menu.opt = 5; fm->menu.screen = 0x0B; fm->menu.savePtOn = 1;   // (C0/0CCE is the next frame's)
    fm->menu.saveCur = 0; fm->menu.savePrompt = 0; fm->menu.saveDoWrite = 0;                      // C2/D0E5: the cursor on slot 1
    memcpy(fm->menuFb, fm->fb, (size_t)CAMW * CAMH * 3);
    if (getenv("CT_SHOPTRACE")) printf("savepoint: f%d op C8 %02X -> mode 6, screen $0B\n", fm->frameNo, CtSceneSavePoint(fm->f.vm));
  }
  // ---- The party exchange from a script (op 0xC8 00): the shop's launcher (C0/0CC7's fade, C0/0CEA's save) to C0/0CF4
  // `BEQ ->0D04`, `LDA #05 / BRL C0/19C7` -- the Y path's own JSL and its return C0/19D2, whose `$0117 bit6 -> $0118
  // bit6` (C0/19EB-19F7) is the op's handshake. No `$0407 = FF` on this path (the Y path's is C0/19A7, before 19C7).
  if (roomHasFrame(fm) && !fm->gameOver && fm->menuFb && fm->f.vm && CtSceneExchange(fm->f.vm)
      && !fm->fade.inLoad) {
    fm->menu.phase = MENU_PHASE_OPENING; fm->menu.t = fieldMenuFadeT0(fm->args.menuTest ? NULL : fm->f.vm, fm->world.on); fm->menu.screen = 0x07; fm->menu.exchOn = 2; fm->menu.exch68 = 0;   // (C0/0CCE is the next frame's)
    memcpy(fm->menuFb, fm->fb, (size_t)CAMW * CAMH * 3);
    if (getenv("CT_SHOPTRACE")) printf("exchange: f%d op C8 00 -> mode 5, screen $07 (bright %d, $0119 %02X)\n", fm->frameNo,
                                       CtSceneBright(fm->f.vm), fm->s7[FR_INIDISP_SHADOW]);
  }
  // ---- The load shell (op 0xC8, operand odd): C0/0CF8 `BIT #01 / BNE` -> C0/0D00 `LDA #00` -> C0/0D18 `JSL C2:8000`
  // with A = 0: the same C0/0C76 -> C0/0CC7 fade and C0/0CEA save as the shop and the naming. (From power-on `C8 41`
  // parks inside loc 0's C0/2848 ramp, and its fade starts when the ramp ends.)
  if (roomHasFrame(fm) && !fm->gameOver && fm->menuFb && fm->f.vm && CtSceneLoader(fm->f.vm) >= 0
      && !fm->menu.ldrDone && fm->menu.ldrRebootPend == -2 && !fm->fade.inLoad) {
    fm->menu.phase = MENU_PHASE_OPENING; fm->menu.t = fieldMenuFadeT0(fm->args.menuTest ? NULL : fm->f.vm, fm->world.on); fm->menu.opt = 0; fm->menu.screen = 0x0E; fm->menu.loaderOn = 1; fm->probe.loaderShot = -1;   // (C0/0CCE: next frame)
    memcpy(fm->menuFb, fm->fb, (size_t)CAMW * CAMH * 3);
    if (getenv("CT_NAMETRACE")) printf("loader: f%d op C8 %02X -> mode 0, screen $0E\n", fm->frameNo, CtSceneLoader(fm->f.vm));
  }
  { static int parkSeen = 0;                            // CT_NAMETRACE: the op parked in the last frame's VM tick (seen
    int nm = fm->f.vm ? CtSceneNaming(fm->f.vm) : -1;           //   here, at this frame's head, before C0/0C76's arms)
    if (nm >= 0 && !parkSeen && getenv("CT_NAMETRACE")) printf("naming: f%d op C8 parked\n", fm->frameNo - 1);
    parkSeen = nm >= 0; }
  { static int ldrParkSeen = 0;
    int ld = fm->f.vm ? CtSceneLoader(fm->f.vm) : -1;
    if (ld >= 0 && !ldrParkSeen && getenv("CT_NAMETRACE")) printf("loader: f%d op C8 parked\n", fm->frameNo - 1);
    ldrParkSeen = ld >= 0; }
  // ---- The naming screen (op 0xC8 $C0-$FF): the shop's launcher (C0/0CC7's fade, C0/0CEA's save), C0/0D09 `X = operand
  // & $3F` and `A = (operand ROL x3) & 3` = 3 -> mode 3 -> screen $0D (C2/808F), C0/0D1C's reload and C0/0D33's
  // handshake on the way back. (CT_NAMEAS under --selftest is the harness's bypass, further down.)
  if (roomHasFrame(fm) && !fm->gameOver && fm->menuFb && fm->f.vm && CtSceneNaming(fm->f.vm) >= 0
      && !fm->fade.inLoad && !(fm->args.selftest && dbg.nameAs && *dbg.nameAs)) {
    fm->menu.phase = MENU_PHASE_OPENING; fm->menu.t = fieldMenuFadeT0(fm->args.menuTest ? NULL : fm->f.vm, fm->world.on); fm->menu.opt = 0; fm->menu.screen = 0x0D; fm->menu.nameOn = 1;   // (C0/0CCE is the next frame's)
    fm->menu.nameId = CtSceneNaming(fm->f.vm) & 0x3F; fm->menu.name68 = 0; fm->menu.nameOut = 0;
    memcpy(fm->menuFb, fm->fb, (size_t)CAMW * CAMH * 3);
    if (getenv("CT_NAMETRACE")) printf("naming: f%d op C8 %02X -> mode 3, screen $0D, $0A01 = %02X\n",
                                       fm->frameNo, 0xC0 | CtSceneNaming(fm->f.vm), fm->menu.nameId);
  }
  // ...and the arm's own frame is the fade's first iteration: C0/0C76 -> C0/0CCE (op C8) and C0/1946 -> C0/1949 (X, Y)
  // run their first `DEC $19` and FD/FFF7 / FD/C2C1 at this frame's head, and the field's NMI ships the live page
  // $7E:2200 at its end, so its picture is the field's own frame (turn.entry), not the frame the open froze. Measured on
  // playthrough leg 138: playthrough_leg_ledger.md.
  if (!fm->turn.held && fm->menu.phase == MENU_PHASE_OPENING && fm->menu.t < 15 && !fm->world.on && fm->f.vm != NULL) { fm->turn.entry = 1; fm->turn.held = 1; }
}

// F5 and F9.
void frameDebugKeys(FieldMain* fm) {
  // Debug save/load (F5 = snapshot the whole live scene, F9 = restore it). Edge-detected. Lets you
  // capture a settled moment (e.g. scene 439 once Marle has paced into bump range) and replay it.
  if (!fm->args.selftest && fm->f.vm) {
    fieldDebugSaveKeys(fm);   // the debug save/load keys (moved out of main() unchanged, D8)
  }
  // ...and the same keys with no scene (on the overworld `f.vm` is NULL, no CtScene to serialize): F5 writes the 128 KB
  // WRAM image in the format --menutest / --loadwram read, plus the 8 KB SRAM the save screen's slot rows are drawn from
  // (`--menutest ct_debug.wram` with CT_MENUSCREEN=6 and CT_SRAM=ct_debug.srm reproduces a captured save screen).
  if (!fm->args.selftest && !fm->f.vm) {
    fieldDebugMenuKeys(fm);   // the debug WRAM dump keys (moved out of main() unchanged, D8)
  }
}

// The field's iterations inside a menu's opening and closing fades.
void frameUnderMenu(FieldMain* fm) {
  fm->pObj = fm->f.vm ? CtScenePlayerObj(fm->f.vm) : 1;     // the lead-PC object = the player (varies per scene:
  { const char* po = dbg.playerObj; if (po) fm->pObj = atoi(po); }   // debug override
  if (fm->f.vm && dbg.saveStateAt && fm->frameNo == atoi(dbg.saveStateAt)) {                       // headless capture:
    const char* sp = dbg.saveState; if (!sp) sp = "ct_debug.state";                        // save the live scene at
    double plr[4] = { fm->lead.px, fm->lead.py, (double)fm->lead.plane, (double)fm->lead.facing };                                  // frame N (lets you settle
    fprintf(stderr, "[savestate] frame %d -> %s: %s\n", fm->frameNo, sp,                       // a scene then snapshot it)
            fieldStateSave(fm->f.vm, sp, plr) ? "ok" : "FAIL");
  }

  // CT_STATEROUNDTRIP=<frame>: save, poison the live image, load it back, and report whether the 128 KB came back,
  // all in one process. `poisoned=yes` asserts the poison changed the fnv, so `image=MATCH` means the load undid it
  // rather than nothing having happened.
  fieldStateRoundTrip(fm);   // the CT_STATEROUND save/load round trip.

  // ---- the menu phase machine (field frozen throughout - see the menuPhase state comment) ----
  // The load shell's exits are reboots: C2/832F (`$2100 = 80`, NMI off, `JML $C0:0000`) runs in the frame C2/8000 decides
  // (C on a blank cart: C2/803D / 8042 / 8048 .. 8061, after C0/0CCE's fifteenth DEC) or the frame after C2/83CA reached
  // 0 on the list (C2/8320; menu_shell_timing.md 3.1). The field path's consumer (ldrRebootPend) raises the reboot in
  // this same frame; nothing of the caller comes back.
  if (fm->menu.loaderOn && ((fm->menu.phase == MENU_PHASE_OPENING && fm->menu.t == 15 && !fm->glb[0x61]) || (fm->menu.phase == MENU_PHASE_CLOSING && fm->menu.bri <= 0))) {
    fm->menu.ldrRebootPend = fm->menu.phase == MENU_PHASE_OPENING ? -3 : fm->menu.ldrPendSlot;   // -3: C2/8000's short circuit, its RAM work still to do
    if (fm->menu.phase == MENU_PHASE_CLOSING && fm->args.selftest) printf("loader: fade-out %d frames (C2/83CA, -2 per frame) -> blank\n", fm->menu.ldrFadeF);
    fm->menu.ldrPendSlot = -1; fm->menu.stashOw = -1;
    fm->menu.phase = MENU_PHASE_NONE; fm->menu.loaderOn = 0; fm->menu.screen = 0; fm->menu.ldrCur = -1; mbClose();
  }
  if (fm->turn.resume) {                                       // C0/2824's iteration (see turn.resume): C0/2829
    fm->menu.t++;                                               // `INC $19`, and C0/00DE = `JSL FD/C2C1` ($0153 flips) /
    fm->s7[FR_INIDISP_SHADOW] = (uint8_t)(fm->menu.t > 15 ? 15 : fm->menu.t);      // (the byte: measured 01 .. 0F over the resume, C0:282B)
    // The byte is the scene's brightness from here (sc->bright, which the next menu's entry fade starts from:
    // fieldMenuFadeT0). Measured on playthrough leg 130: menu2_form_screen.md.
    CtSceneSyncBright(fm->f.vm);                               // (C0/2829's byte is the scene's brightness)
    if (fm->menu.t >= 1 && fm->menu.t <= 15) {                       // `JSL FD/FFF7` (the colour records); the IRQ's tiles
      // C0/2830 JSR C0/881E (with $1F = 0: no d-pad) before C0/00DE: its camera tail C0/99DE / 91AC / 93E1 runs every
      // iteration, and with it the layers' own drift ($1D37-$1D3A into $1D3D-$1D40 and the counters $1D8B-$1D92).
      // With no d-pad, 88EE + 8A6D make a zero request ($1D2E/$1D30): the camera stands and only the layers drift,
      // so the host's leftover request from the last walk is cleared.
      CtSceneCameraRequestClear(fm->f.vm);
      CtSceneCameraTick(fm->f.vm);
      CtHdmaTableBuild(fm->s7);                                // step in the field's own render below
      fieldColourRecords(fm->s7);
      fieldWaitEC60(fm->s7);                                   // C0/2839 JSR C0/EC60: the idle counter $0158 counts on
    }
  }
  if (fm->turn.entry) {                                        // the entry fade's iteration (see turn.entry), drawn below
    // menuT = k on the frame of the k-th `DEC $19` ($0119 = 15 - k; the menu block's phase-1 note). The X and Y paths'
    // iteration is `DEC $19 / JSL FD/C2C1 / JSR C0/EC60` (C0/1949-1953, $0153 flips); op C8's is `DEC $19 / JSR C0/881E
    // (with $1F = 0, as the resume's: the camera's tail, no d-pad) / JSL FD/FFF7 / JSR C0/EC60` (C0/0CD4-0CE5).
    fm->menu.t++;
    if (!MENU_VIA_C8()) CtHdmaTableBuild(fm->s7);
    else {
      CtSceneCameraRequestClear(fm->f.vm);
      CtSceneCameraTick(fm->f.vm);
      fieldColourRecords(fm->s7);
    }
    fieldWaitEC60(fm->s7);                                     // C0/1953 / C0/0CE5 JSR C0/EC60: $0158 counts the fade
    int bri = 15 - fm->menu.t; if (bri > 15) bri = 15; if (bri < 0) bri = 0;
    fm->s7[FR_INIDISP_SHADOW] = (uint8_t)bri; CtSceneSyncBright(fm->f.vm);    // C0/1949 / C0/0CD4 DEC $19
  }
}

// The pad as the NMI latches it, and which parts of the main loop this frame runs.
void frameWhoRuns(FieldMain* fm) {
  fm->pad.pressed = fm->pad.held = 0;                        // $F6 | $F7 << 8 and $F8 | $F9 << 8 as this frame's loop reads them
  fieldPadFrame(fm);                                   // the NMI's pad read: after the compare, before the field's tick
  if (fm->stage.open <= 0) {                              // (a $C3 stage reads none of them: C3/0A8E, `$02` alone)
    // C0/2848's ramp calls C0/881E alone (its d-pad gate shut: C0/284F `LDA $1F / PHA / STZ $1F`): no A handler, no box
    // flip, no decision reads the pad there.
    const uint8_t* pw = CtWramSys(fieldWram());
    if (pw && !fm->fade.inLoad) {
      fm->pad.pressed = (uint16_t)(pw[FR_PAD_DECODED_NEW] | (pw[FR_PAD_DECODED_NEW + 1] << 8));
      fm->pad.held = (uint16_t)(pw[BR_JOYPAD_HELD_WORD] | (pw[BR_JOYPAD_HELD_WORD + 1] << 8));
    }
  }
  // The $0117 bit-5 service (ct_vm.c, CtSceneXferFrame): while C0/1770 holds the main loop (ENTER, ALIGN, STYLE) the
  // legs C0/00A7-00B4 do not run: no player controller (881E), no A handler (1AAC), no box machine (1F87).
  // C0/0097-00A4 run on the dispatch's own frame but not on the one the branch returns into (RESUME). The ROM
  // dispatches $0117 at C0/00A4, ahead of 881E. field_tile_copy_e5.md.
  fm->xferKind = fm->f.vm ? CtSceneXferFrame(fm->f.vm) : CT_XF_NORMAL;
  fm->turn.head = (fm->xferKind == CT_XF_NORMAL || fm->xferKind == CT_XF_ENTER);
  fm->turn.body = (fm->xferKind == CT_XF_NORMAL || fm->xferKind == CT_XF_RESUME);
  // ...and while a script's sound upload holds it (ct_vm.c CtSceneMainLoopParked): the CPU is inside `JSL C7/0004` in
  // the VM's visit, so none of the loop's legs run: the lead stands, the d-pad and A are not read (otherwise the lead
  // would walk with a frozen animation while the tick and its drain, C0/CA76, stand still).
  if (fm->f.vm && CtSceneMainLoopParked(fm->f.vm)) { fm->turn.head = 0; fm->turn.body = 0; }
  // ...and on the frame a location loads (its black hold begins, fade 3): C0/000E's load is all the CPU does there, so
  // neither the player controller nor its door test runs in the new scene (leg 134: the pad's down step on 0F5's arrival
  // tile, its exit 0, sent the port straight back to 0F4).
  if (fm->fade.phase == FADE_LOAD) { fm->turn.head = 0; fm->turn.body = 0; }
  // ...and on the load's last frame, C0/2848's `JSR C0/286C` (fade.entryFrame, set by fieldFadeFrame above): C0/286C ends in
  // its own vblank wait (C0/28A4 JSR C0/EC60), and the ramp's first C0/881E is in the loop after it (C0/2854), on the
  // frame `INC $19` makes $0119 01. A lead arriving on a conveyor takes its first step there, not a frame before (leg
  // 137n, loc 0FA: the cartridge's `$1D32` and the lead's first pixel at f18459, $0119 = 01).
  if (fm->fade.entryFrame) { fm->turn.head = 0; fm->turn.body = 0; }
  // ...and on the waits of a battle's return (C0/0304's chain, battleReturnHold below): each is `JSR C0/00EB` --
  // C0/881E, C0/00DE, the NMI wait -- inside C0/0283, so none of the loop's legs C0/0097-00B4 runs and no event pass
  // either: the lead's B0 (C0/3040 -> 9E29 -> 9E84) waits for the iteration after the last. playthrough_leg_ledger.md.
  if (fm->fightEnd.hold > 0) { fm->turn.head = 0; fm->turn.body = 0; }
  // ...and on the frames a fade into or out of a menu holds the loop (turn.held: C0/0CCE for op C8's screens, C0/1949
  // for X and Y, C0/2824's resume): the box machine's typewriter (C0/1F87 state 6) types nothing. Of the body only
  // C0/881E is in two of the loops, with `$1F` zeroed (C0/0CDB, C0/2830): its head's `LDA #80 / STA $01EB` and its
  // momentum controller (held881E). The head C0/0097-00A4 ran once, on the iteration that entered the loop.
  // menu_shell_timing.md.
  fm->turn.stepHeld = fm->turn.resume || (fm->turn.entry && MENU_VIA_C8());
  if (fm->turn.held) fm->turn.body = 0;
  if (fm->turn.heldPre) fm->turn.head = 0;

  // ---- The defeat sequence, C0/02A0 (disasm/notes/battle_gameover_reboot.md) ----
  // (a) C0/02A0-02AD spins on any button edge ($00F6 / $00F0; not the d-pad), one game frame a pass (JSR C0/00EB); (b)
  // C0/02AF-02C1 steps the brightness $19 down a frame at a time, the controller still running; (c) C0/02C3-02CA:
  // C0/0B4E, `LDX #$06FF / TXS / BRL ->000E`, the cold init. It runs after the pad latch: (a) reads the bytes this
  // frame's NMI wrote.
  if (fm->gameOver) {
    if (roomDefeatStep(&fm->defeat, CtWramSys(fieldWram()), &fm->fade.level)) {
      printf("battle: GAME OVER -- screen faded (C0/02A0 (a)+(b)), C0/02C3 quiesce, BRL ->000E\n");
      fm->reset.cold = 1; fm->reset.why = "C0/02CA BRL ->000E";
    }
  }
}
