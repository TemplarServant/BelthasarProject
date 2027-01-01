// The field's side of a fight (field_battle.h). Moved out of field.c unchanged (docs/ROADMAP.md D8).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "ct_vm.h"
#include "field_vm.h"
#include "move.h"
#include "battle.h"
#include "audio.h"
#include "field_host.h"
#include "field_collide.h"
#include "field_window.h"
#include "field_sprite.h"
#include "field_tilecopy.h"
#include "host_text.h"
#include "battle_draw.h"
#include "battle_pieces.h"
#include "oam.h"
#include "room_map.h"   // CtActorScreenCoords
#include "lz.h"
#include "rom_verify.h"
#include "treasure.h"
#include "field_winrom.h"
#include "field_load.h"
#include "field_battle.h"
#include "map_known.h"
#include "field_fight.h"
#include "field_ram.h"
#include "battle_ram.h"
#include "menu_ram.h"
#include "world_ram.h"
#include "bank7f_ram.h"
#include "fight_entry.h"
#include "fight_return.h"

// ---- CT_BATTLESHOT_AT=<frame> (battle_actionfx.md V2/V3) ----
// A --battletest fight runs inside one CtBattleRun call; this rides the host's h->frame callback to snapshot the
// combatant and action-feedback layers (no field BG) at a chosen liveHost.frames value, in CT_BATTLESHOT's format.
// Inert unless both CT_BATTLESHOT and CT_BATTLESHOT_AT (or _ON) are set.
typedef struct { CtScene* vm; CtBattleHost* h; int target, fired; const char* path;
                 const char* onEv; int onNth, onPlus, onSeen, onAt; } BattleShotAtCtx;
// CT_BATTLESHOT_ON=<event>[#N][+F]: the shot F frames after the Nth occurrence of a battleTrace event (default N=1,
// F=0), e.g. `strike+18`, `act-end#3`. battleTrace counts the occurrences itself (h->watchSeen): one frame may fire
// several events. battle_actionfx.md, "Source notes".
static int battleShotOnDue(BattleShotAtCtx* c) {
  if (!c->onEv) return 0;
  if (c->onAt < 0) {                                    // not yet armed: has the Nth occurrence fired?
    if (c->h->watchSeen >= c->onNth) c->onAt = c->h->watchFrame;
    else return 0;
  }
  return c->h->frames >= c->onAt + c->onPlus;
}
static int battleShotAtCb(void* ctx0) {
  BattleShotAtCtx* c = (BattleShotAtCtx*)ctx0;
  if (!c->fired && c->onEv && battleShotOnDue(c)) {
    fprintf(stderr, "battleshot: anchor '%s'#%d fired f%d, shooting f%d (+%d)\n",
            c->onEv, c->onNth, c->onAt, c->h->frames, c->onPlus);
    c->target = c->h->frames;                            // fall through to the shot below
  }
  // CT_BATTLESHOT_RANGE=<a>:<b>: the same composition's fnv for every frame in [a, b], one `battleshotrange:` line each
  // and no file (one run instead of a CT_BATTLESHOT_AT run per frame). Independent of the shot itself.
  static int rA = -2, rB = -1;
  if (rA == -2) { const char* r = getenv("CT_BATTLESHOT_RANGE"); rA = -1;
                  if (r && *r) { rA = atoi(r); const char* q = strchr(r, ':'); rB = q ? atoi(q + 1) : rA; } }
  int isShot = !c->fired && c->h->frames == c->target;
  int inRange = rA >= 0 && c->h->frames >= rA && c->h->frames <= rB;
  if (isShot || inRange) {
    if (isShot) c->fired = 1;
    uint8_t* buf = (uint8_t*)calloc((size_t)CAMW * CAMH * 3, 1);
    if (buf) {
      fieldFightPageFill(c->h, CtSceneMem7E(c->vm));
      const uint8_t* smem = g_fightPic.page; const CtBattleHost* const ph = &g_fightPic.host;
      static CtFramePieces pcs; CtFramePiecesClear(&pcs);             // (the painter records, battle_pieces.c draws)
      battleCombatantsRender(&pcs, smem, ph);       // the ROM's own OAM order (Y sort)
      battleFxCloudRender(&pcs, ph);                                // a program's sprite cloud (CD/2BFC), OAM 4-19
      battleBracketRender(&pcs, smem, ph);                          // active-PC selection bracket ($9609==0; ADD6)
      battleTargetCursorRender(&pcs, smem, ph);                     // target hand if $9609==1 (replaces bracket, P5/A6.4)
      CtFramePiecesDraw(&pcs, NULL, 0, pcs.n, buf);
      // CT_BATTLESHOT_HUD: also composite the HUD strip (as the main compose), for the per-PC command-box queue gating
      // (ADDENDUM 3 sec. C) and the target-select layout. Opt-in, so the combatant-only shots stay HUD-free.
      if (getenv("CT_BATTLESHOT_HUD")) CtBattleHudRender(buf, smem, CtBattleStripVram(ph));
      // CT_BATTLESHOT_RESULTS: also composite the victory results box, so a shot anchored on `victory+N` can check the
      // window's onset and per-line close (battle_results_box_timing.md). Opt-in.
      if (getenv("CT_BATTLESHOT_RESULTS")) {
        long rl2 = 0; const uint8_t* rr2 = CtBattleRom(&rl2);
        battleResultsRender(buf, ph, g_font, rr2, rl2);
      }
      FILE* of = isShot ? fopen(c->path, "wb") : NULL;
      if (of) { uint32_t wh[2] = { (uint32_t)CAMW, (uint32_t)CAMH };
                fwrite(wh, 4, 2, of); fwrite(buf, (size_t)CAMW * CAMH * 3, 1, of); fclose(of); }
      // fnv32 over the composed 256x224 frame, a regression signature like the battlehud:/atbselshot: lines, printed
      // whether or not the file opened.
      uint32_t shfnv = 2166136261u;
      for (size_t i = 0; i < (size_t)CAMW * CAMH * 3; i++) shfnv = (shfnv ^ buf[i]) * 16777619u;
      if (inRange) printf("battleshotrange: f%d fnv=%08X\n", c->h->frames, shfnv);
      if (!isShot) { free(buf); return 0; }
      printf("battleshot: f%d fnv=%08X\n", c->target, shfnv);
      // The line an anchored check pins: the moment's identity and its render, with no frame number in it, so a
      // re-time does not fail the check. The frame lines above are for humans; an anchor that never fires is reported
      // at the end of the run.
      if (c->onEv) printf("battleshot: on %s#%d+%d fnv=%08X\n", c->onEv, c->onNth, c->onPlus, shfnv);
      free(buf);
    }
  }
  return 0;   // never an end-request -- purely observational
}

// ============================================================================
void fieldBattleConsumer(CtScene* vm, int interactive, CtBattleHost* h,
                                int* battleRan, int* gameOver, int* entered) {
  if (!fightEntryStage(vm)) return;
  uint8_t* s = CtSceneMem7E(vm);
  uint8_t* g = CtSceneMemGlb(vm);
  // What the field's NMI last shipped to the PPU, which the boot's pictures keep (fieldFrameObjsFill's overrides)
  memcpy(g_bootOam, s + WR_OAM_SHADOW, sizeof g_bootOam); memcpy(g_bootVram, g_fieldVram, sizeof g_bootVram);
  CtVmBgKnownFightEnter(s);                               // (what the fight leaves of $7E:C800-$DFFF stays known: move.c)
  g_bootHave = 1; g_ringForeign = 1; fieldMapVouchForget();                      // (a fight's programs write VRAM the image does not follow)
  g_bootSheetDone = 0;                                    // (CC/E1B0's upload is this boot's: fieldBootObjSheet)
  fieldLowKnown(0x5800, 0x800, 0);                        // (the boot ships its font, $FF:8C60 x $1000, over the window's text
                                                          //  lines and the message box its strips after it: not followed)
  // MEASURED on the rule's cartridge, playthrough leg 117 (Kajar, the fight from f18437): the statue's OBJ palette 2,
  // which a field record was lifting (`$2344` 1042 -> 3146 -> 7FFF on f18436-f18440), shows lit on the boot's pictures;
  // drawn from the CGRAM the field's NMI shipped before the entry, the port's was the dim one (676 px a picture,
  // f18441-f18460).
  battleObjVramEnter();                                   // ...and the OBJ tiles the fight's enemies show until shipped
  // ---- JSL C1/0000 (C0/18A7): the battle module ----
  // The module starts from its own init on every fight, so the host (the port's half of that per-fight state) starts
  // fresh here too (battle_action_state_leak.md). (The main loop sets the frame's pad and the boot's post after this.)
  memset(h, 0, sizeof *h);
  h->mem = s; h->glb = g; h->frame = NULL; h->ctx = NULL;   // interactive: the host pumps events, not h->frame
  { const char* de = getenv("CT_BATTLE_DEBUGEND");          // env in both modes; unset -> -1 interactive / 4000 headless
    // 4000: a headless real-HP-kill fight (CT_BATTLE_MASHA, no explicit DEBUGEND) spans the $A013 action freeze
    // (battle_loop.md ADDENDUM sec. E-H: each action freezes the ATB for ~125f (PC) / ~157f (enemy)) and resolves in
    // ~1.5-2k module frames; this safety net needs headroom above that.
    h->debugEndAfter = de ? atoi(de) : (interactive ? -1 : 4000); }
  h->maxFrames = 0; h->frames = 0;
  if (interactive) {
    // per-frame mode: stage/boot now and hand the live host back. The main loop drives CtBattleTick
    // (field frozen) and calls fieldBattleFinish on the end frame, where the ack + dispatch happen.
    CtBattleBegin(h);
    if (entered) *entered = 1;
    return;
  }
  // headless: run to the debug end synchronously, then ack + C0/0283 dispatch.
  BattleShotAtCtx shotAtCtx = { vm, h, -1, 0, NULL, NULL, 1, 0, 0, -1 };
  static char onEvBuf[24];
  { const char* at = getenv("CT_BATTLESHOT_AT"), *sp = getenv("CT_BATTLESHOT");   // V2/V3 shot hook (see above)
    const char* on = getenv("CT_BATTLESHOT_ON");        // the event anchor (preferred; see battleShotOnDue)
    if (on && sp) {                                     // "<event>[#N][+F]"
      size_t k = 0; while (on[k] && on[k] != '#' && on[k] != '+' && k + 1 < sizeof onEvBuf) { onEvBuf[k] = on[k]; k++; }
      onEvBuf[k] = 0; shotAtCtx.onEv = onEvBuf;
      const char* q = strchr(on, '#'); if (q) shotAtCtx.onNth = atoi(q + 1);
      q = strchr(on, '+');             if (q) shotAtCtx.onPlus = atoi(q + 1);
      if (shotAtCtx.onNth < 1) shotAtCtx.onNth = 1;
      { size_t j = 0; while (j + 1 < sizeof h->watchEv && onEvBuf[j]) { h->watchEv[j] = onEvBuf[j]; j++; }
        h->watchEv[j] = 0; h->watchSeen = 0; h->watchFrame = -1; }   // battleTrace counts from here
      shotAtCtx.path = sp; h->frame = battleShotAtCb; h->ctx = &shotAtCtx;
    } else if (at && sp) { shotAtCtx.target = atoi(at); shotAtCtx.path = sp; h->frame = battleShotAtCb; h->ctx = &shotAtCtx; } }
  CtBattleRun(h);
  // A shot that never happened is reported, with what was asked and what was seen, so a check that misses its
  // expect line has a reason.
  if (!shotAtCtx.fired && shotAtCtx.onEv)
    fprintf(stderr, "battleshot: anchor '%s'#%d NEVER FIRED -- saw %d occurrence(s) in %d frames\n",
            shotAtCtx.onEv, shotAtCtx.onNth, h->watchSeen, h->frames);
  else if (!shotAtCtx.fired && shotAtCtx.target >= 0)
    fprintf(stderr, "battleshot: f%d NEVER REACHED -- the run ended at f%d\n", shotAtCtx.target, h->frames);
  h->frame = NULL; h->ctx = NULL;   // don't leave a dangling pointer to this stack-local ctx
  if (battleRan) *battleRan = 1;
  fieldBattleFinish(vm, h, gameOver);
  battleObjVramLeave();                                   // the fight's OBJ uploads stay in the field's VRAM
  fieldBattleResume(fieldWram(), vm, h->glb[B7_BATTLE_OUTCOME], -1, g_sndTraceFrame);                      // C0/0304-038C (no driver-mode sound chain on this path)
}

// (An interactive battle is driven per frame by the main loop: CtBattleTick + fieldBattleFinish, the field composed
// live each frame.)
