// More of field.c main()'s frame-loop blocks (field_frameloop.h).
#include "field_ops.h"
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
#include "touchpad.h"    // on-screen gamepad (on by default on Android only)
#ifdef __ANDROID__
#endif
#include "present.h"     // window and render backend
#ifdef CT_DATAFREE
#endif
#include "menu.h"
#include "field_cost.h"        // the reload after a menu close, priced (C0/01A5, C0/286C)
#include "title_intro.h"        // the X-button menu entry (C0/192F -> C2/8000 mode 1)
#include "title_pic.h"          // the title's drawer
#include "audio.h"       // sound: driver upload, $2140-43 ports
#include "seq_gwarp.h"   // the gate warp (op 0xFF $80-$8F, bank $FD)
#include "seq_race.h"    // the race (entry 0, `FF 00` / `FF 09`): logic
#include "seq_pic.h"     // the race's picture (src/core/stages/seq_racepic.c)
#include "seq_ending.h"   // the ending's $C3 stage (FF 2A/2B/2E/2F)
#include "seq_entry13.h"  // FF 2D's own opening and layers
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
#include "player.h"      // CtPlayerControl, input -> velocity (C0/881E)
#include "world.h"       // the overworld engine
#include "field_window.h"
#include "menu_sfx.h"
#include "door_chest.h"
#include "timing_rule.h"
#include "field_collide.h"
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
#define BTCHK(cond, ...) do { tot++; if (cond) ok++; else { printf("battletest: MISMATCH "); printf(__VA_ARGS__); printf("\n"); } } while (0)
#undef BTCHK
#include "field_menuloop.h"
#include "field_worldloop.h"
#include "field_audioloop.h"
#include "field_flow.h"
#include "field_wide.h"
#include "field_bcompose.h"
#include "field_worldloop.h"
#include "field_tall.h"
#include "field_frameloop.h"
#include "field_fill.h"
#include "field_ram.h"
#include "field_snapshot.h"   // F5 / F9
#include "battle_ram.h"
#include "menu_ram.h"
#include "bank7f_ram.h"
#include "game_frame.h"

// CT_POKEWRAM_LIST="N:ADDR=HH,...[;M:ADDR=HH,...]": WRAM bytes written on frame N, on the field and on the overworld
// (before the pass, as ct.exe's PEEK_POKE_AT writes them before the frame runs). docs/DEBUG_SURFACE.md.
void fieldPokeList(int frameNo) {
  static const char* pl; static int plRead;
  if (!plRead) { plRead = 1; pl = getenv("CT_POKEWRAM_LIST"); }
  for (const char* q = pl; q && *q; ) {
    char* e; long at = strtol(q, &e, 10); const char* seg = e;
    q = strchr(q, ';'); if (q) q++;
    if (*seg != ':' || at != frameNo) continue;
    uint8_t* pw = CtWramSys(fieldWram());
    for (seg++; *seg && *seg != ';'; ) {
      long adr = strtol(seg, &e, 16); if (e == seg) break;
      if (adr >= 0x7E0000 && adr <= 0x7FFFFF) adr -= 0x7E0000;
      if (*e == '=') { long v = strtol(e + 1, &e, 16); if (adr >= 0 && adr < 0x20000) pw[adr] = (uint8_t)v; }
      seg = e; if (*seg == ',') seg++;
    }
  }
}

static void fightSndPost(void* audio, uint8_t* bs, const char* site) { fieldBattleSndPost((CtAudio*)audio, bs, site, 0); }

// main()'s frame loop, the block under `if (fm->fight.phase)`: moved out unchanged (D8).
void fieldBattleFrame(FieldMain* fm) {
  // A battle frame: the field is frozen above, the compose still runs below. Advance the live host one module frame;
  // fight.endReq = F8 (C1/8357, controller 2's debug instant-end). The fight takes the pad as the auto-read register
  // holds it, and decodes it through the button map (battle.c battlePadLatch).
  { static int wsLead = -1; if (wsLead < 0) { const char* e = getenv("CT_WS_BATTLE_LEAD"); wsLead = (e && *e == '1'); }
    fm->fight.host.joyAutoRead = (wsLead && fm->args.walkScript) ? g_padNow : g_padAutoRead; }   // CF/E6E0 reads $4218/$4219 itself
  // CD/0900 in the battle's NMI, which runs before this frame's main loop: `LDA $CD02 / BEQ ->0922` -- with $CD02
  // set, `LDA $CD:3FFF` (a ROM zero) `BEQ ->0912 / LDA $BB00 / LSR A`; else `LDA $BB00` -- `STA $2100`.
  { const uint8_t* bm = CtSceneMem7E(fm->f.vm);
    fm->fight.inidisp = bm[BR_PAUSED] ? (uint8_t)(bm[BR_INIDISP] >> 1) : bm[BR_INIDISP]; }
  // The strip's image the NMI at this frame's head uploads is the one the last frame left (CF/E334-E3C0).
  if (fm->fight.host.frames <= 1) g_bStripOn = 0;          // (a new fight: nothing of it uploaded yet)
  if (CtBattleNmiUploads(&fm->fight.host)) { memcpy(g_bStripShown, fm->fight.host.stripVram, sizeof g_bStripShown); g_bStripOn = 1; }
  if (fm->fightEnd.tail > 0) {
    // The exit tail. CD/043E `JSL C0/000B` (C0/1BE6's chain, posted on the frame the module ended, below) and
    // CD/0444 run inside the battle: its main loop sits in the SPC handshake while its NMI keeps coming, C0/2C41
    // drifting the field's layers on the stash, and C0/18B9's ack and C0/0283's restore come after the last of it.
    CtBattleTailFrame(&fm->fight.host, fm->fightEnd.tail > 1);   // C7's uploads (DB = 0); the last, CD/0444's CD/044A wait (DB = $7E)
    if (--fm->fightEnd.tail == 0) {
      fieldBattleFinish(fm->f.vm, &fm->fight.host, &fm->gameOver);   // ack + C0/0283 dispatch AT THIS SITE (same frame),
      fm->fight.phase = 0;                                 //   so the parked op-0xD8 sees $0118 next tick
      { const uint8_t* lw = CtSceneMem7E(fm->f.vm); int lo = fm->pObj * 2;   // the lead's words C0/08A1 just stored
        if (lw && fm->pObj >= 0) { fm->lead.px = (lw[MR_FIELD_OBJ_X + lo] | (lw[FV_OBJ_TILE_X + lo] << 8)) / 16.0;
                               fm->lead.py = (lw[MR_FIELD_OBJ_Y + lo] | (lw[FV_OBJ_TILE_Y + lo] << 8)) / 16.0; } }
      { const uint8_t* bs = CtSceneMem7E(fm->f.vm);        // C0/08CB handed the lead the fight's last pose ($0F01,Y)
        if (bs) { fm->pose.shown = bs[FV_OBJ_FRAME + (bs[FV_PARTY_LEAD] & 0x7E)]; fm->pose.hold = 1; fm->pose.holdFrame = -1; fm->pose.play.delay = 0; } }   //   and C0/08FA STZ $1601,Y
      // C0/0304-038C: under the rule its legs run on the chain's waits (the hold below, battleReturnWait 1..4);
      // the ack's frame takes C0/A33B. The old clock runs the tail at once.
      battleObjVramLeave();                                // the fight's OBJ uploads stay in the field's VRAM
      fieldBattleResume(fieldWram(), fm->f.vm, fm->fight.host.glb[B7_BATTLE_OUTCOME], fieldRuleNmiOnHold() ? 0 : -1, g_sndTraceFrame);
      { CtFightReturnPrice price; const int ruleReturn = fightReturnStart(&fm->fightEnd, fm->f.vm, fm->fight.host.glb[B7_BATTLE_OUTCOME], fm->gameOver, &fm->irq.preFlip, &price);
        if ((fm->args.selftest || getenv("CT_LOADCOST") || getenv("CT_BATTLE_TRACE")) && ruleReturn)
          printf("battle-return: loc %03X -- acked at f%d after %ld of C0/1BE6's upload + 1 in the battle's tail; C0/0304's reload held, its five C0/00EB waits = the ack's frame + %d frame(s) held\n",
                 price.loc, fm->frameNo, g_battleSndFrames, fm->fightEnd.hold);
        else if (fm->args.selftest || getenv("CT_LOADCOST") || getenv("CT_BATTLE_TRACE"))
          printf("battle-return: loc %03X -- acked at f%d after %ld of C0/1BE6's upload + 1 in the battle's tail; %ld cycles of C0/0304's reload = %d frame(s) + 4 counted = %d frame(s) held\n",
                 price.loc, fm->frameNo, g_battleSndFrames, price.cycles, price.frames, fm->fightEnd.hold); }
      if (!fm->probe.battleResolved) fm->probe.battleResolveFrame = fm->frameNo;
      fm->probe.battleResolved = 1;                              // post-victory return probe marker (STEP 6 check)
    }
  } else if (fm->fightEnd.exitPoll ? (CtBattleTailFrame(&fm->fight.host, 0), CtBattleExitPoll(&fm->fight.host))   // CD/042B-0438 (DB = $7E)
                            : (CtBattleTick(&fm->fight.host, fm->fight.endReq) && (fm->fightEnd.exitPoll = 1) && 0)) {
    // The module's last frame (CD/0418-0428) hands over to CD/044A's waits: from the next frame D1/F4C0 is the NMI
    // (CtBattleTailFrame) and the poll runs after it; on the frame it lets go, CD/043E `JSL C0/000B` -- the chain.
    fm->fightEnd.exitPoll = 0;
    g_battleSndFrames = 0;
    { uint8_t* bs = CtSceneMem7E(fm->f.vm);
      // The tail's HDMA: D1/F4C0 clears HDMA (`STA $00420C`) and, after C0/0005, writes `$0128` with an absolute `STA
      // $420C` through the interrupted code's bank -- WRAM $7E:420C while the exit poll runs (DB = $7E), the register
      // while the CPU is inside C7 (DB = 0); the fight's V-IRQ D1/FE97 turns the channels off at line 211.
      // battle_ai_interp.md sec. 25.3.
      if (g_ruleAudio) CtAudioSetRuleHdma(fm->sound.spc, bs, 1, 0, 1, FIGHT_IRQ_LINE);
      const CtSoundSink sink = { fightSndPost, fm->sound.spc };
      fightSoundsBack(bs, &sink);
      if (g_ruleAudio) CtAudioSetRuleHdma(fm->sound.spc, NULL, 0, 0, 0, -1); }        // (the chain's end: back to the mean)
    // The upload is the battle's tail, not the field's hold: CD/043E `JSL C0/000B` = C0/1BE6's chain, whose JSL
    // C7:0004 uploads the field's sample set, then CD/0444's CD/044A (1); the field acks on the frame after (the
    // tail above).
    fm->fightEnd.tail = (int)g_battleSndFrames + 1;
  }
  if (fm->fight.host.resetReq) {
    // CF/E702 `JML C0:FF00` -> `JML FD:C000` (the hardware registers) -> `JML C0:000E`, the cold init the power-on
    // runs: C0/2DF1's three clears ($7E:0000 x $0500, $7E:0700 x $E900, $7F:5080 x $5080), `JSL C7:0000` (C0/0053),
    // the SRAM scan (C0/0057 `LDA #09 / JSL C2:8004`, $7F0061) and the location load from $0100, now 0 (C0/0066).
    // reset.md.
    fm->fight.phase = 0; fm->fight.host.resetReq = 0;
    fm->reset.cold = 1; fm->reset.why = "CF/E702 JML C0:FF00";
  }
}

// main()'s frame loop, the block under `if (fm->text.active && fm->f.vm && fm->text.str && fm->text.shown <= fm->text.limit && fm->turn.body)`: moved out unchanged (D8).
void fieldTextRevealFrame(FieldMain* fm) {
  uint8_t* tw = CtSceneMem7E(fm->f.vm);
  if (tw && tw[MR_FIELD_TEXTBOX_STATE] == 6 && !CtSceneTextboxResumeArmed(fm->f.vm)) {   // (a pause's end, 2096, types from the next frame)
    int pos = fm->text.choice ? fm->text.pageStart[fm->text.page] : fm->text.lineStart[fm->text.line], seen = 0;   // the source position of the
    int end = fm->text.choice ? fm->text.pageEnd : fm->text.winEnd;                            // next character to reveal
    while (pos < end && seen < fm->text.shown) {                            // TB_IND is the break
      if (fm->text.str[pos] != '\n' && !TB_PGBRK(fm->text.str[pos]) && fm->text.str[pos] != TB_IND) seen++;   // token's own
      pos++; }                                                        // indent -- not a character
    while (pos < end && (TB_PGBRK(fm->text.str[pos]) || fm->text.str[pos] == TB_IND)) pos++;
    // A pause (`03 n`) costs its own iteration, as a break does: C0/216D's render stops on the code and C0/2176 -> 21A8
    // takes the machine to state 7 for n * 15 frames. It is met where it stands in the text -- before a break that
    // follows it, after one that precedes it (then 2126's head steps the line in the same iteration, below).
    int tbPz = (fm->text.pauseNext < fm->text.pauses) ? fm->text.pausePos[fm->text.pauseNext] : 0x7FFFFFFF;
    if (tbPz <= pos) {
      CtSceneTextboxPause(fm->f.vm, fm->text.pauseArg[fm->text.pauseNext++]);
    } else if (fm->text.shown >= fm->text.limit && !fm->text.more && fm->text.autoEnd) {
      CtSceneTextboxPause(fm->f.vm, 0);                                  // `03 00`: 21AB -> 21D8, $0134 kept (2096 closes)
    } else if (fm->text.shown >= fm->text.limit) {
      // $0215 = the code the engine stopped on: non-zero while another page/line follows (C0/2024 reads exactly
      // this to keep a decision's cursor from arming on a page that is not the last one -- which is why a two-page
      // decision costs two presses). A window that ends on a page code says which one (0x0B waits for A; 0x0A,
      // TB_AUTOPG, turns itself); one that ends full on a line code is 05 met on line 3 (21CB).
      CtSceneTextboxRevealDone(fm->f.vm, !fm->text.more ? 0x00 : fm->text.choice ? 0x0B
                                    : fm->text.lineBreak[fm->text.last + 1] == 2 ? 0x0A : fm->text.lineBreak[fm->text.last + 1] ? 0x0B : 0x05);   // 21D8
    } else if (pos < end && fm->text.str[pos] == '\n' && fm->text.breakAt != pos) {
      fm->text.breakAt = pos; fm->text.lineStepDue = 1;                             // the break's own iteration: no character
      tw[FR_TEXTBOX_UPLOAD_REQ] = 1;                                                // 21CB -> 21A3
    } else {
      if (fm->text.lineStepDue) {                                           // 2126's head, 215B: step the line cursor
        CtSceneTextboxLineStep(fm->f.vm, 0x05);                          // (3 wraps to 0) and JSR C0/20B2 -- a fresh
        fm->text.bufPos = -1; fm->text.bufN = 0; fm->text.lineStepDue = 0;                // line buffer
      }
      int cp = pos;                                                  // the character this iteration types
      while (cp < end && (fm->text.str[cp] == '\n' || TB_PGBRK(fm->text.str[cp]) || fm->text.str[cp] == TB_IND)) cp++;   // (past a paid break)
      if (tbPz <= cp) {
        CtSceneTextboxPause(fm->f.vm, fm->text.pauseArg[fm->text.pauseNext++]);        // a pause right after the break: no character
      } else {
        int ls = cp, lo = fm->text.choice ? fm->text.pageStart[fm->text.page] : fm->text.lineStart[fm->text.line], nv = 0;   // the buffer = this line so far
        while (ls > lo && fm->text.str[ls - 1] != '\n' && !TB_PGBRK(fm->text.str[ls - 1])) ls--;
        for (int q = ls; q <= cp && q < fm->text.len; q++) if (fm->text.str[q] != TB_IND) nv++;
        fm->text.bufPos = ls; fm->text.bufN = nv;
        tw[FR_TEXTBOX_UPLOAD_REQ] = 1;                                              // 21A3
        fm->text.shown += 1;
      }
    }
  }
}

// A fight's shake moves the layers its mask names (D1/F725: $CCC0, one bit a layer and axis), so BG2 can move with BG1 at rest
// (`80 4n` with $CCC0 = 14: the enemies' tech 49). The map's canvas holds both layers in one picture: BG2 is drawn there at
// its own place instead, as when its counter drifts. `s_apart` = what every line of the arena moves BG2 by beyond BG1, (0, 0)
// when they do not agree (a line wave: fieldArenaApartFrame's). battle_fx_streamer.md.
static int s_apart[2];
static void fieldArenaShakeApart(const FieldMain* fm) {
  const CtFrameFight* F = &g_frame.fight;
  int n = 0;
  s_apart[0] = s_apart[1] = 0;
  if (!fm->fight.phase) return;
  for (int y = 0; y < CAMH; y++) {
    if (F->arena[y] != 3) continue;
    const int dx = F->scroll[y][2] - F->scroll[y][0], dy = F->scroll[y][3] - F->scroll[y][1];
    if (n++ && (dx != s_apart[0] || dy != s_apart[1])) { s_apart[0] = s_apart[1] = 0; return; }
    s_apart[0] = dx; s_apart[1] = dy;
  }
}
// The arena's line records less what the canvas has of them (above).
void fieldArenaLines(int16_t* d, uint8_t* row) {
  memcpy(d, g_frame.fight.scroll, sizeof g_frame.fight.scroll); memcpy(row, g_frame.fight.arena, sizeof g_frame.fight.arena);
  for (int y = 0; y < CAMH; y++) { d[y * 4 + 2] = (int16_t)(d[y * 4 + 2] - s_apart[0]); d[y * 4 + 3] = (int16_t)(d[y * 4 + 3] - s_apart[1]); }
}

// main()'s frame loop, the block under `if (fm->f.sd)`: moved out unchanged (D8).
void fieldPictureFrame(FieldMain* fm) {
  int ringOn = fm->f.vm && !fm->world.on && (!fm->menu.phase || fm->turn.held) && !fm->gameOver;
  // In the widescreen the 256 columns take the tilemap's cells too, as on the cartridge (the Epoch's launch, 0F3: BG2 driven on its
  // own, each row built from the camera's bottom one); its sides are the map's.
  const int wide = fm->view.w > CAMW;
  if (fm->world.on) { fieldRingForget(); g_ringForeign = 1; fieldMapVouchForget(); fieldCharsKnown(0); }   // (another program's VRAM; the field menu's is the image's
                                                         //  own: fieldRingMenuOpen, the menu block's FC4C mark)
  int rb[3] = { 0x6000, 0x6800, 0x7000 }, rs[6] = { 0, 0, 0, 0, 0, 0 };
  if (ringOn) {
    const uint8_t* pg = CtSceneMem7E(fm->f.vm);
    if (fm->fight.phase && g_battleObjSaved) pg = pg + FIELD_COPY(0);
    for (int L = 0; L < 3; L++) {
      rb[L] = pg[FR_TILEMAP_VRAM_ADDR + L * 2] | (pg[FR_TILEMAP_VRAM_ADDR + 1 + L * 2] << 8);
      rs[L * 2] = (int16_t)(pg[BR_FIELD_SCROLL_COUNTERS + L * 4] | (pg[BR_FIELD_SCROLL_COUNTERS + 1 + L * 4] << 8)) - fm->view.sprDX;
      rs[L * 2 + 1] = (int16_t)(pg[BR_FIELD_SCROLL_COUNTERS + 2 + L * 4] | (pg[BR_FIELD_SCROLL_COUNTERS + 3 + L * 4] << 8)) - fm->view.sprDY + 1 - fm->view.fillHold;
      // (BG2 / BG3 by their OWN shown words where the HDMA set is the picture: a layer that did not step has no lag)
      if (L && !fm->fight.phase) { int sw;
        if (CtSceneShownCounter(fm->f.vm, pg, L, 0, &sw)) rs[L * 2] = sw;
        if (CtSceneShownCounter(fm->f.vm, pg, L, 1, &sw)) rs[L * 2 + 1] = sw + 1 - fm->view.fillHold; }
      if (fm->fight.phase && L) { rs[L * 2] += g_bDriftAdj[(L - 1) * 2]; rs[L * 2 + 1] += g_bDriftAdj[(L - 1) * 2 + 1]; }   // (the
    }                                                                //   records' counters in a fight: above)
  }
  // ...and past the screen's edges as far as this frame's line records move a layer from its staged scroll (a fight's
  // wave or shake, CtFrameFight.scroll): those lines show the tilemap's cells there (scene.c RingOv mx / my).
  int ringMargin = fm->fight.phase ? 0 : -1;                    // (-1: no fight -- scene.c's ringPad ends)
  int ringL = 0, ringR = 0;                                  // (across, each side's own reach: x + d shows x)
  if (ringOn && fm->fight.phase) {
    static int16_t rd[CAMH * 4]; static uint8_t rr[CAMH];
    fieldArenaLines(rd, rr);
    for (int y = 0; y < CAMH; y++)
      for (int k = 0; k < 4; k++) {
        if (!rr[y]) continue;                                // (not the HUD band's lines: the port draws those itself)
        int a = rd[y * 4 + k] < 0 ? -rd[y * 4 + k] : rd[y * 4 + k];
        if (a > ringMargin) ringMargin = a;
        if (!(k & 1) && rd[y * 4 + k] > ringR) ringR = rd[y * 4 + k];
        if (!(k & 1) && -rd[y * 4 + k] > ringL) ringL = -rd[y * 4 + k];
      }
  }
  // The widescreen's fight (a mod): its sides draw the arena from the same canvas, so the margin past the view is kept
  // only on the side a line moves the view towards -- the other side's cells are not on the screen, and there the
  // tilemap holds columns it has not streamed for this camera (the bridge's far end at 087's shake, the Ice Sword's).
  const int ringSides = fm->fight.phase && hostWideW() > CAMW;
  if (getenv("CT_RINGDBG") && atoi(getenv("CT_RINGDBG")) >= 4) {   // (every frame: what the ring is handed)
    printf("ringin: f%d on %d battle %d scroll %d,%d %d,%d %d,%d cam %d,%d margin %d canvas %dx%d\n", fm->frameNo, ringOn,
           fm->fight.phase, rs[0], rs[1], rs[2], rs[3], rs[4], rs[5], fm->view.camX, fm->view.camY, ringMargin, fm->f.W, fm->f.H); fflush(stdout); }
  // The layers' tilemap sizes: a fight's are the BGnSC its HDMA channel 0 ships from `$BC85` (CD/0CA1-0CBF; `$2A21` bit 0
  // clears BG2SC's bit 0: a 32x32 BG2, the Lavos Core's) -- once its NMI has shipped them, as the screens above; the
  // field's are FD/C0D7's 64x32 (-1). battle_boot.md, field_bg_tilemap.md.
  int ringSize[3] = { -1, -1, -1 };
  if (fm->fight.phase && fm->fight.host.frames > 0) {
    const uint8_t* bm = CtSceneMem7E(fm->f.vm);
    for (int L = 0; L < 3; L++) ringSize[L] = bm[BR_BGSC_SHADOW + L] & 0x03;
  }
  if (fm->f.vm && !fm->world.on && (!fm->menu.phase || fm->turn.held)
      && CtFieldSceneBg3Chars(fm->f.sd, g_fieldVram, g_bg3CharKnown, g_ringKnown)) fm->view.bgDirty = 1;
  g_ctRingLowKnown = g_lowKnown;
  CtFieldSceneSetRingSize(fm->f.sd, ringSize);
  CtFieldSceneSetRingWide(fm->f.sd, wide);
  if (CtFieldSceneSetRing(fm->f.sd, g_fieldVram, g_ringKnown, rb, rs, fm->view.camX, fm->view.camY, ringOn, ringMargin,
                          ringSides ? ringL : -1, ringSides ? ringR : -1)) {
    fm->view.bgDirty = 1;
    if (getenv("CT_RINGDBG")) { int rn[3]; CtFieldSceneRingCells(fm->f.sd, rn);
      printf("ringov: f%d cells BG1 %d BG2 %d BG3 %d scroll %d,%d %d,%d %d,%d cam %d,%d\n", fm->frameNo, rn[0], rn[1], rn[2],
             rs[0], rs[1], rs[2], rs[3], rs[4], rs[5], fm->view.camX, fm->view.camY);
      if (atoi(getenv("CT_RINGDBG")) >= 2) {                     // ...and the first cells of each layer (3: all): col,row=word
        const int kmax = atoi(getenv("CT_RINGDBG")) >= 3 ? 64 * 32 : 8;
        for (int L = 0; L < 3; L++) { int c, r, wv;
          for (int k = 0; k < kmax && CtFieldSceneRingCell(fm->f.sd, L, k, &c, &r, &wv); k++)
            printf("%sBG%d %d,%d=%04X%s", k ? " " : "ringov:   ", L + 1, c, r, wv, (k == kmax - 1 || k == rn[L] - 1) ? "\n" : ""); } }
      fflush(stdout); }                                          // (a pipe's buffer: the host may end before it fills)
  }
}

// main()'s frame loop, the block under `if (fm->f.sd && fm->f.vm)`: moved out unchanged (D8).
void fieldBattleDriftFrame(FieldMain* fm) {
  // Under a battle the field's page is the copy C0/0918 left at $7F:2000, which C0/2C41 drifts every frame (the
  // arena's BG2 is the field's -- 0AD's starfield behind Flea); the live $0920-$1DFF is the battle's own.
  const uint8_t* pg = CtSceneMem7E(fm->f.vm);
  if (fm->fight.phase && g_battleObjSaved) pg = pg + FIELD_COPY(0);
  int o2x, o2y, o3x, o3y; CtSceneLayerOffsetsOf(fm->f.vm, pg, &o2x, &o2y, &o3x, &o3y);
  // ...and the picture's counters are the ones the fight's scroll records were filled from (CD/06B4), a step behind
  // the live ones: the drift runs after the fill in the same NMI (battle_effects.c CtBattleArenaFillWords).
  g_bDriftAdj[0] = g_bDriftAdj[1] = g_bDriftAdj[2] = g_bDriftAdj[3] = 0; s_apart[0] = s_apart[1] = 0;
  if (fm->fight.phase && g_battleObjSaved) {
    const uint8_t* m7 = CtSceneMem7E(fm->f.vm); const uint8_t* fw = CtBattleArenaFillWords(m7);
    if (fw) for (int k = 0; k < 4; k++)                              // BG2 x, y, BG3 x, y
      g_bDriftAdj[k] = (int16_t)((fw[4 + k * 2] | (fw[5 + k * 2] << 8)) - (m7[BR_BATTLE_SCROLL + 4 + k * 2] | (m7[BR_BATTLE_SCROLL + 5 + k * 2] << 8)));
    fieldArenaShakeApart(fm);
    g_bDriftAdj[0] += s_apart[0]; g_bDriftAdj[1] += s_apart[1];
    o2x += g_bDriftAdj[0]; o2y += g_bDriftAdj[1]; o3x += g_bDriftAdj[2]; o3y += g_bDriftAdj[3];
  }
  if (!fm->fight.phase) o2y += fieldWideBg2Dy();     // (the widescreen's sky offset, a mod: fieldWideBg2Dy)
  // BG3's scroll is HDMA channel 3's, a line at a time (FD/C1EE: DMAP 43 on $2111, the table $7F:1085 or $7F:133D by
  // $0153; FD/C2C1 builds it). A room with the window wave ($1DF9: loc 0F6, loc 1D0) gives each line its own scroll:
  // picture row r shows transfer r - 1, and an open text box's lines ($14FC / $1504) take no shift.
  // field_bg3_wave_and_obj_under_bg.md.
  g_bg3RowOn = 0;
  // Under a fight's boot the tables are still the field's: the fight's NMI and IRQ come on the module's third tick
  // (battle_nmi.c battleFightNmiOn; D1/F1B0), and until then the field's NMI C0/EA63 runs FD/C1EE on the set $0153 names.
  // The page ($1D87-$1D92) is C0/0918's copy. field_bg3_wave_and_obj_under_bg.md.
  const uint8_t* rw = CtSceneMem7E(fm->f.vm);
  if ((!fm->fight.phase || !CtBattleFightNmiOn(&fm->fight.host)) && (rw[FR_HDMAEN_SHADOW] & 0x08)) {
    static HdmaHeld ch3[CAMH];
    fieldHdmaWalk(rw + 0x10000, (rw[FR_HDMA_BUILD_FLAGS] & 0x0F) ? 0x133D : 0x1085, 4, ch3, CAMH);
    int h0 = ch3[0].b[0] | (ch3[0].b[1] << 8), v0 = ch3[0].b[2] | (ch3[0].b[3] << 8), wave = 0;
    for (int r = 0; r < CAMH; r++) {
      int rr = r ? r - 1 : 0;                          // picture row r shows the transfer before it (above)
      int hr = ch3[rr].b[0] | (ch3[rr].b[1] << 8), vr = ch3[rr].b[2] | (ch3[rr].b[3] << 8);
      g_bg3RowDx[r] = (int16_t)(vr == v0 ? hr - h0 : 0);
      if (vr == v0 && hr != h0) wave = 1;
    }
    if (wave) {
      // (the counters' offsets as the page has them: a fight's fill-word step, g_bDriftAdj, is not the camera's)
      int cxp = (int16_t)(pg[BR_FIELD_SCROLL_COUNTERS + 8] | (pg[BR_FIELD_SCROLL_COUNTERS + 9] << 8)) - (o3x - g_bDriftAdj[2]), cyp = (int16_t)(pg[BR_FIELD_SCROLL_COUNTERS + 0xA] | (pg[BR_FIELD_SCROLL_COUNTERS + 0xB] << 8)) - (o3y - g_bDriftAdj[3]);
      // ...that camera as the picture shows it: BG1's word in the set on screen ($7F:1508 / 150A, set B +4), as the
      // crop below takes it -- a main loop parked before C0/00C7 keeps the last set while the live camera stepped.
      // MEASURED on the rule's cartridge, playthrough leg 122 (f69967-f69986, `$0153` held 00): `$1D89` = 0011
      // live against `$7F:150A` = 0010 shown; the port's BG3 sat on the live camera, a line off the crop (12512 px).
      if (!(rw[FR_HDMA_BUILD_FLAGS] & 0x80)) {
        unsigned t = (rw[FR_HDMA_BUILD_FLAGS] & 0x01) ? 4 : 0;
        cxp -= (int16_t)(ctWord(pg, BR_FIELD_SCROLL_COUNTERS) - (rw[B7_IMAGE(B7_FIELD_HDMA_BG1_SCROLL) + t] | (rw[B7_IMAGE(B7_FIELD_HDMA_BG1_SCROLL) + 1 + t] << 8)));
        cyp -= (int16_t)(ctWord(pg, BR_FIELD_SCROLL_COUNTERS + 2) - (rw[B7_IMAGE(B7_FIELD_HDMA_BG1_SCROLL_Y) + t] | (rw[B7_IMAGE(B7_FIELD_HDMA_BG1_SCROLL_Y) + 1 + t] << 8)));
      }
      o3x = (int16_t)h0 - cxp; o3y = (int16_t)v0 - cyp;   // (the camera in the canvas's pixels, as the counters' offsets had it)
      g_bg3RowOn = 1; g_bg3RowY0 = cyp;
    }
  }
  fm->view.layerMoved = CtFieldSceneSetLayerOffsets(fm->f.sd, o2x, o2y, o3x, o3y, pg[FR_LAYER_MAP_BUILT]);
  // (the display's taller picture, a mod: its extra lines take the nearest line's scroll -- R4 -- so the table runs over
  //  them too, from the line above the view's first; the view's own lines are the same)
  { static int16_t tallDx[CT_TALL_HMAX]; const int H = hostPicH();
    if (g_bg3RowOn && fieldTallOn(fm) && H > CAMH && H <= CT_TALL_HMAX && !tallNoFx()) {
      const int vy = fieldTallViewY(&fm->f, H, fm->view.camY);
      for (int r = 0; r < H; r++) { int q = r - vy; tallDx[r] = g_bg3RowDx[q < 0 ? 0 : q >= CAMH ? CAMH - 1 : q]; }
      if (CtFieldSceneSetBg3Rows(fm->f.sd, tallDx, H, g_bg3RowY0 - vy)) fm->view.layerMoved = 1;
    } else if (CtFieldSceneSetBg3Rows(fm->f.sd, g_bg3RowOn ? g_bg3RowDx : NULL, g_bg3RowOn ? CAMH : 0, g_bg3RowY0)) fm->view.layerMoved = 1; }
  // BG2's scroll is HDMA channel 2's (FD/C1EE: DMAP 43 on $210F, the table $7F:102E or $7F:12E6 by `$0153`). With
  // `$1DFD` set (C0/21E1's entry 0C alone, C0/2675) FD/C2C1 gives it the window wave's runs and each line has its own
  // scroll (scene.c CtFieldSceneSetBg2Lines): picture row r shows the table's line r, the tilemap's line VOFS + 1 + r.
  // NOT DRAWN: the same table over a tilemap 64 rows tall (BG2SC bit 1), a limit of the drawer. field_hdma_tables.md.
  { static int16_t l2h[CAMH], l2v[CAMH]; int lines = 0;
    const int bg2sc = fm->fight.phase ? 0x01 : CtVmHdmaAhead(pg, B7_FIELD_HDMA_BG2SC);   // (ct_vm.c: BG2SC as this picture's lines read it; a fight's `pg` is its own page: no $7F there)
    if (!fm->fight.phase && (pg[FR_HDMAEN_SHADOW] & 0x04)) {
      static HdmaHeld ch2[CAMH];
      fieldHdmaWalk(pg + 0x10000, (pg[FR_HDMA_BUILD_FLAGS] & 0x0F) ? 0x12E6 : 0x102E, 4, ch2, CAMH);
      for (int r = 0; r < CAMH; r++) {
        l2h[r] = (int16_t)(ch2[r].b[0] | (ch2[r].b[1] << 8));
        l2v[r] = (int16_t)((ch2[r].b[2] | (ch2[r].b[3] << 8)) + 1);
        if (l2h[r] != l2h[0] || l2v[r] != l2v[0]) lines = 1;
      }
      if (lines && (bg2sc & 0x02)) {
        static int said = 0;
        if (!said) { said = 1; fprintf(stderr, "bg2lines: BG2SC=%02X with a per-line BG2 scroll -- a tilemap 64 rows tall, drawn with one scroll\n", bg2sc); }
        lines = 0;
      }
    }
    if (CtFieldSceneSetBg2Lines(fm->f.sd, lines ? l2h : NULL, lines ? l2v : NULL, (bg2sc & 0x03) == 0)) fm->view.layerMoved = 1;
  }
}

// ---- F5 and F9 (debug keys; docs/DEBUG_SURFACE.md) ----
// A snapshot holds a scene, not the host's side of a fight, a menu or a load, so F9 asks who has the frame first.
static const char kF9Loading[] = "loading";
static const char kF9LedOn[] = "F9: the room led on to another place. Nothing was loaded.";
// NULL: the field's main loop, the world's, or a scene F9 may leave. Else one word for the player.
static const char* fieldFrameOwner(const FieldMain* fm) {
  if (fm->fight.phase || fm->fightEnd.hold > 0 || fm->gameOver) return "fight";
  if (fm->menu.phase == MENU_PHASE_PAUSE) return "pause";
  if (fm->menu.phase)
    return fm->menu.shopOn ? "shop" : fm->menu.nameOn ? "naming" : fm->menu.exchOn ? "party exchange"
         : fm->menu.savePtOn || fm->menu.loaderOn ? "save list" : "menu";
  if (fm->gate.phase || (fm->f.vm && CtSceneGateWarp(fm->f.vm) >= 0)) return "gate";
  if (fm->fade.phase || fm->next.kind || fm->reset.hold || fm->fade.entryFrame || fm->fade.inLoad) return "transition";
  if (fm->world.on) {
    if (fm->world.run.gaugePh) return "time gauge";
    if (fm->world.run.mapPh) return "map";
    if (fm->world.run.exitWait || fm->world.run.exit3Pend) return "transition";
    if (fm->world.run.mainStall > 0 || fm->world.run.passHold > 0 || fm->world.run.passResume) return kF9Loading;   // (a post's JSL, the world's side)
    const int state = fm->world.data.wram ? fm->world.data.wram[MR_WORLD_LOOP_STATE] : 1;   // $027C: 1 free, 0 a scripted pan, 7 a vehicle's trip
    return state == 2 || state == 3 ? "transition" : state == 5 || state == 9 ? "menu" : state == 6 ? "map" : state == 8 ? "time gauge" : NULL;
  }
  if (!fm->f.vm) return kF9Loading;
  if (fm->stage.open) {                                         // a stage is open: the race and the endings are the player's...
    if (fm->stage.raceOn && !(fm->stage.id & 0x40)) return "race";    // (...`FF 60` is the demo's race: sequence_table.md)
    return fm->stage.endOn == 1 ? "ending" : NULL;
  }
  if (CtSceneOffMainLoop(fm->f.vm)) return "transition";     // an op left the main loop and its screen is not up yet
  if (CtSceneMainLoopParked(fm->f.vm) || CtSceneXferFrame(fm->f.vm) != CT_XF_NORMAL) return kF9Loading;
  return NULL;
}
// F5's question is narrower: only a room's own frame makes the snapshot F9 reads.
static const char* fieldNotARoom(const FieldMain* fm) {
  const char* who = fieldFrameOwner(fm);
  return who ? who : fm->world.on ? "world" : fm->stage.open ? (fm->stage.id == 2 ? "title" : "scene") : NULL;
}
static void fieldDebugSay(const char* text) { fprintf(stderr, "[debug] %s\n", text); hostNoticeBrief(text); }
static void fieldF5Say(int n, const char* who) {
  char t[160];
  snprintf(t, sizeof t, "F5: capture %03d saved (%s).\nF9 keeps the last one from a room.", n, who);
  fieldDebugSay(t);
}
static void fieldDebugKeysDown(const FieldMain* fm, int* f5, int* f9) {
  const Uint8* dks = SDL_GetKeyboardState(NULL);
  *f5 = dks[SDL_SCANCODE_F5]; *f9 = dks[SDL_SCANCODE_F9];
  for (const char* q = getenv("CT_DEBUG_KEYS"); q && *q; ) {        // (test) "f5@N,f9@M": the key held on frame N
    int key = 0, at = -1;
    if (sscanf(q, "f%d@%d", &key, &at) == 2 && at == fm->frameNo) { if (key == 5) *f5 = 1; else if (key == 9) *f9 = 1; }
    q = strchr(q, ','); if (q) q++; }
}
// F9 on its key edge: 1 = act on this frame. A loading frame (a song on its way to the sound processor) is waited out.
#define F9_WAIT_FRAMES 120
static int fieldF9Due(FieldMain* fm, int edge) {
  if (edge) fm->next.f9Until = fm->frameNo + F9_WAIT_FRAMES;
  if (fm->next.f9Until < 0) return 0;
  const char* who = fieldFrameOwner(fm);
  if (who == kF9Loading && fm->frameNo < fm->next.f9Until) return 0;
  const int waited = fm->frameNo - (fm->next.f9Until - F9_WAIT_FRAMES);
  fm->next.f9Until = -1;
  if (!who) { if (waited) fprintf(stderr, "[debug] F9: waited %d frame(s) for a song\n", waited); return 1; }
  char t[120]; snprintf(t, sizeof t, "F9: not now (%s). Nothing was loaded.", who);
  fieldDebugSay(t);
  return 0;
}
// Enter the snapshot's location through the door path -- at black, the destination's own spawn -- and restore at its end.
static void fieldF9Enter(FieldMain* fm, int kind, int loc) {
  fm->next.kind = kind; fm->next.dest = loc; fm->next.x = -1; fm->next.y = -1; fm->next.tileX = fm->next.tileY = -1; fm->next.facing = 0; fm->next.hasFlags = 0;
  fm->fade.phase = FADE_OUT; fm->fade.level = 0; g_arrivalFromSpawn = 1; fm->next.stateLoc = loc;
  fprintf(stderr, "[debug] F9: ct_debug.state is loc %03X (scene %d) -- entering it, then restoring\n", loc, loc);
}
static void fieldF9None(void) { fieldDebugSay("F9: no capture to load. Press F5 in a room first."); }

// main()'s frame loop, the block under `if (!fm->args.selftest && !fm->f.vm)`: moved out unchanged (D8).
void fieldDebugMenuKeys(FieldMain* fm) {
  int f5b, f9b; fieldDebugKeysDown(fm, &f5b, &f9b);
  if (fm->next.stateLoc >= 0 && fm->world.on && !fm->fade.phase && !fm->next.kind) { fm->next.stateLoc = -1; fieldDebugSay(kF9LedOn); }
  if (f5b && !fm->prevF5) {
    uint8_t* hs = CtWramSys(fieldWram());
    uint8_t* hg = CtWramGlb(fieldWram());
    int n = fieldDebugNextCapture();
    char nw[64], ns[64]; snprintf(nw, sizeof nw, "ct_debug_%03d.wram", n); snprintf(ns, sizeof ns, "ct_debug_%03d.srm", n);
    const char* wpaths[2] = { nw, "ct_debug.wram" };                // numbered, then the latest
    const char* spaths[2] = { ns, "ct_debug.srm" };
    for (int k = 0; k < 2; k++) {
      FILE* wf = fopen(wpaths[k], "wb");
      if (wf) { uint8_t* z = (uint8_t*)calloc(1, 0x10000);
        fwrite(hs, 1, 0x10000, wf);
        if (z) { memcpy(z, hg, 0x200); fwrite(z, 1, 0x10000, wf); free(z); }
        fclose(wf); }
      FILE* sf = fopen(spaths[k], "wb");
      if (sf) { fwrite(fieldSram(), 1, CT_SRAM_BYTES, sf); fclose(sf); }
    }
    const char* who = fieldNotARoom(fm);
    fieldDebugLogCapture(n, "world", fm->frameNo, hs, 0, 0, who); hostDebugPictures(n);
    fprintf(stderr, "[debug] F5: no scene (overworld/menu) -> wrote %s (128K) + %s (8K), and ct_debug.wram/.srm; "
                    "logged in ct_debug_log.txt; replay with --menutest %s\n", nw, ns, nw);
    fieldF5Say(n, who);
  }
  // F9 from the world: ct_debug.state is a scene's, so enter its location the way an overworld entry does (at once,
  // the destination's own spawn) and restore it when the entry ends -- the field's F9 above, next.stateLoc.
  if (fieldF9Due(fm, f9b && !fm->prevF9)) {
    int sl = CtSceneStateLoc("ct_debug.state", NULL);
    if (sl < 0) fieldF9None(); else fieldF9Enter(fm, 3, sl);
  }
  fm->prevF5 = f5b; fm->prevF9 = f9b;
}

// The op's request taken up: FD's program is due (its phase 1), $0100 is where its reboot lands.
void fieldGateWarpRequest(FieldMain* fm) {
  fm->gate.id = fm->f.vm ? CtSceneGateWarp(fm->f.vm) : -1;
  if (fm->gate.id >= 0 && !fm->gate.phase) {
    uint8_t* gw0 = CtWramSys(fieldWram());
    fm->gate.op = fm->gate.id; fm->gate.phase = 1; fm->gate.counter = 0;
    fm->gate.loop = (fm->gate.id == FOP_SCREEN_MODE_WARP_1) ? 0x00FF : (fm->gate.id == FOP_SCREEN_MODE_WARP_2) ? 0x009F : 0x02FF;
    printf("gatewarp: op-0xFF %02X -> FD/%s, $0119=%02X + %d setup + %d loop, then reboot into loc %03X\n",
           fm->gate.op, fm->gate.id == FOP_SCREEN_MODE_WARP_0 ? "DA00" : fm->gate.id == FOP_SCREEN_MODE_WARP_1 ? "DA5F" : fm->gate.id == FOP_SCREEN_MODE_WARP_2 ? "DABE" : "DB1D",
           gw0 ? gw0[FR_INIDISP_SHADOW] : 0, fm->gate.setup, fm->gate.loop,
           gw0 ? (gw0[MR_FIELD_LOCATION] | (gw0[MR_FIELD_LOCATION + 1] << 8)) : -1);
  }
}

// main()'s frame loop, the block under `if (fm->gate.phase && !fm->reset.reboot)`: moved out unchanged (D8).
void fieldGateWarpFrame(FieldMain* fm) {
  uint8_t* gw = CtWramSys(fieldWram());
  fm->fade.phase = FADE_NONE;                                   // the field's own transition machine is not running
  // C0/3FBB-3FD1, the op's own fade before the jump, is roomLeaveFadeStep: the warp starts on the frame after
  // the jump's, like a $C3 sequence.
  if (fm->gate.phase == 1) {
    if (fm->leaving.go) {
      fm->fade.level = 0;
      fm->gate.phase = 2; fm->gate.counter = 0;
      // The warp runs native (src/core/stages/seq_gwarp.c, gate_warp_fd_family.md sec. 11) from C0/3FD3's quiesce to the `JML
      // $C0:0000` that ends it, over a copy of the field's WRAM (its image is what the reboot gets), its picture
      // through g_stagePic. It never talks to the SPC. CT_GWARP_FLOWONLY=1 keeps the flow-only machine below.
      long xrl = 0; const uint8_t* xrb = CtBattleRom(&xrl);
      if (xrb && gw && !getenv("CT_GWARP_FLOWONLY")) {
        memcpy(g_gwWram, gw, sizeof g_gwWram);
        stagePicOpen();
        for (int ci = 0; ci < 0x100; ci++)
          g_stagePic.p.cgram[ci] = (uint16_t)(gw[BR_CGRAM_LIVE + 2 * ci] | (gw[BR_CGRAM_LIVE + 1 + 2 * ci] << 8));
        if (CtGwarpOpen(&g_gwarp, g_gwWram, (uint8_t)fm->gate.op, &g_stagePic, xrb, xrl) == 0) {
          fm->gate.native = &g_gwarp;
          printf("gatewarp: the native program takes over at f%d (JML $FD:%04X)\n", fm->frameNo,
                 fm->gate.op == FOP_SCREEN_MODE_WARP_0 ? 0xFFF1 : fm->gate.op == FOP_SCREEN_MODE_WARP_1 ? 0xFFEB : fm->gate.op == FOP_SCREEN_MODE_WARP_2 ? 0xFFE8 : 0xFFE5);
          fm->gate.phase = 3; fm->gate.nativeState = 0; fm->gate.openFrame = fm->frameNo;
        }
      }
      if (!fm->gate.native && gw) memcpy(gw + B7_IMAGE(B7_GW_STORY_SAVE), gw + B7_IMAGE(B7_STORYLINE), 0x200);   // FD/EAA6, inside DB97's setup
    }
  } else if (fm->gate.phase == 3) {                  // the native warp: its exit (`JML $C0:0000`) is taken in its own frame,
    fm->fade.level = 0;                              //   after the picture (below, with the native stages' END)
  } else {                                    // the setup, then the effect's own NMI loop
    fm->fade.level = 0;
    fm->gate.counter++;
    int c = fm->gate.counter - fm->gate.setup;                 // < 0 = still in FD/DB97; >= 0 = the counter $051B
    if (c >= 0 && gw) { gw[FR_GWARP_NMI_COUNT] = (uint8_t)c; gw[FR_GWARP_NMI_COUNT + 1] = (uint8_t)(c >> 8); }   // (flow only: black)
    if (c >= fm->gate.loop) {                        // FD/EAC8 blank, FD/EAB7 restore, JML $C0:0000
      if (gw) memcpy(gw + B7_IMAGE(B7_STORYLINE), gw + B7_IMAGE(B7_GW_STORY_SAVE), 0x200);
      CtSceneGateWarpDone(fm->f.vm); fm->gate.phase = 0; fm->reset.reboot = 1; fm->gate.leaves = 1;
      printf("gatewarp: op-0xFF %02X ran %d frames -> JML C0:0000\n", fm->gate.op, fm->gate.counter);
    }
  }
}

// main()'s frame loop, the block under `if (fm->args.playScript)`: moved out unchanged (D8).
void fieldPlayScriptFrame(FieldMain* fm) {
  static const char* pp = NULL;        // cursor into the script
  static int st = -1;                  // -1 = not started
  static int tgx = 0, tgy = 0, argn = 0, stepFrames = 0, stall = 0, bestD = 1 << 30, done = 0;
  static char op = 0;
  if (st < 0) { pp = fm->args.playScript; st = 0; }
  if (!done && st == 0) {                                   // ---- parse the next step
    while (*pp == ' ' || *pp == ';' || *pp == ',') pp++;
    if (!*pp) { done = 1; fprintf(stderr, "play: script complete at f%d\n", fm->frameNo); }
    else {
      op = *pp++;
      if (op == 'g') {                                      // goto:TX,TY
        while (*pp && *pp != ':') pp++; if (*pp == ':') pp++;
        tgx = (int)strtol(pp, (char**)&pp, 10); if (*pp == ',') pp++;
        tgy = (int)strtol(pp, (char**)&pp, 10);
      } else {
        while (*pp && *pp != ':' && *pp != ';' && *pp != ',') pp++;   // skip the rest of the word
        argn = (*pp == ':') ? (pp++, (int)strtol(pp, (char**)&pp, 10)) : 1;
      }
      stepFrames = 0; stall = 0; bestD = 1 << 30; st = 1;
      if (op == 'g') fprintf(stderr, "play: f%d goto (%d,%d) from (%d,%d)%s\n",
                             fm->frameNo, tgx, tgy, fm->walk.drvCx, fm->walk.drvCy, fm->world.on ? " [ow 8px cells]" : "");
    }
  }
  if (!done && st == 1) {                                   // ---- run the current step
    stepFrames++;
    if (op == 'g') {
      int cx = fm->walk.drvCx, cy = fm->walk.drvCy;
      int ddx = tgx - cx, ddy = tgy - cy, d = (ddx < 0 ? -ddx : ddx) + (ddy < 0 ? -ddy : ddy);
      if (d == 0) { fprintf(stderr, "play: f%d goto (%d,%d) OK in %df\n", fm->frameNo, tgx, tgy, stepFrames); st = 0; }
      else {
        if (d < bestD) { bestD = d; stall = 0; } else stall++;
        // dominant axis first, and swap when this axis has been refused for a while
        int useX = (ddx ? ((ddy == 0) || ((stall / 12) & 1) == 0) : 0);
        if (useX) fm->walk.dx = ddx > 0 ? 1 : -1; else if (ddy) fm->walk.dy = ddy > 0 ? 1 : -1; else fm->walk.dx = ddx > 0 ? 1 : -1;
        if (stall > 90) {
          fprintf(stderr, "play: f%d goto (%d,%d) FAILED -- stuck at (%d,%d), %d tiles away, %df with no "
                          "progress. Run with CT_DRIVEDBG=1 to see whether the move is refused by the "
                          "gate or by collision.\n", fm->frameNo, tgx, tgy, cx, cy, d, stall);
          done = 1;
        }
      }
    } else if (op == 'a') {
      if ((stepFrames % 8) == 1) fm->walk.a = 1;
      if (stepFrames >= argn * 8) { fprintf(stderr, "play: f%d a x%d done\n", fm->frameNo, argn); st = 0; }
    } else if (op == 'w') {
      if (stepFrames >= argn) { st = 0; }
    } else if (op == 'u' || op == 'd' || op == 'l' || op == 'r') {
      if (op == 'u') fm->walk.dy = -1; else if (op == 'd') fm->walk.dy = 1;
      else if (op == 'l') fm->walk.dx = -1; else fm->walk.dx = 1;
      if (stepFrames >= argn) st = 0;
    } else if (op == 'b' || op == 's' || op == 'm') {
      // b = B (backspace/cancel), s = Start (accept), m = X (open the menu). One press, on the step's first
      // frame; the step then burns its remaining frames, so `b:1; b:1; b:1` is three presses on three
      // consecutive frames, as a throttle test needs ('a' spaces its presses by 8).
      if (stepFrames == 1) { if (op == 'b') fm->walk.b = 1; else if (op == 's') fm->walk.start = 1; else fm->walk.x = 1; }
      if (stepFrames >= argn) st = 0;
    } else { fprintf(stderr, "play: f%d UNKNOWN step '%c' -- script stopped\n", fm->frameNo, op); done = 1; }
  }
}

// main()'s frame loop, the block under `if (!fm->args.selftest && fm->f.vm)`: moved out unchanged (D8).
void fieldDebugSaveKeys(FieldMain* fm) {
  int f5, f9; fieldDebugKeysDown(fm, &f5, &f9);
  if (f5 && !fm->prevF5) {
    double plr[4] = { fm->lead.px, fm->lead.py, (double)fm->lead.plane, (double)fm->lead.facing };
    int n = fieldDebugNextCapture();
    char np[64]; snprintf(np, sizeof np, "ct_debug_%03d.state", n);
    int ok = fieldStateSave(fm->f.vm, np, plr);
    const char* who = fieldNotARoom(fm);
    if (!who) fieldStateSave(fm->f.vm, "ct_debug.state", plr);        // the latest, for F9
    if (ok) { fieldDebugLogCapture(n, "scene", fm->frameNo, CtSceneMem7E(fm->f.vm), fm->lead.px, fm->lead.py, who); hostDebugPictures(n); }
    if (!who) remove("ct_debug.state.apu");                          // (never another moment's beside it)
    if (ok && g_fieldAudio) {                                       // ...and the SPC of the same moment (F9's music)
      char na[72]; snprintf(na, sizeof na, "%s.apu", np);
      CtAudioSaveState(g_fieldAudio, na); if (!who) CtAudioSaveState(g_fieldAudio, "ct_debug.state.apu"); }
    if (!ok) { char t[120]; snprintf(t, sizeof t, "F5: SAVE FAILED (%s)", np); fieldDebugSay(t); }
    else if (who) fieldF5Say(n, who);
    else fprintf(stderr, "[debug] F5: saved %s (+ _frame/_screen.ppm; and ct_debug.state); logged in ct_debug_log.txt\n", np);
  }
  // A snapshot from another scene: the restore is same-scene only (the VM's static scene data must be the one it was
  // taken over), so F9 first walks to the snapshot's location ($0100 of its image) through the door path -- at black,
  // the destination's own spawn -- and restores once that entry has finished, as if F9 were pressed there.
  // (From an open stage the entry is made even to its own location: the stage has the field's VRAM.)
  int f9Now = fieldF9Due(fm, f9 && !fm->prevF9);
  if (f9Now) {
    int sl = CtSceneStateLoc("ct_debug.state", NULL);
    if (sl >= 0 && (sl != fm->scene || fm->stage.open)) { f9Now = 0; fieldF9Enter(fm, 1, sl); }
  }
  if (fm->next.stateLoc >= 0 && !fm->fade.phase && !fm->next.kind) {
    const int met = fm->fight.phase || fm->menu.phase || fm->gate.phase || fm->stage.open;   // the room opened with one of its own
    if (fm->scene == fm->next.stateLoc && !met) f9Now = 1;
    else if (met) fieldDebugSay("F9: the room began with a fight, a menu or a scene. Nothing was loaded.");
    else {
      fprintf(stderr, "[debug] F9: the entry ended in scene %d, not loc %03X\n", fm->scene, fm->next.stateLoc);
      fieldDebugSay(kF9LedOn);
    }
    fm->next.stateLoc = -1;
  }
  if (f9Now) {
    double plr[4]; int r = fieldStateLoad(fm->f.vm, "ct_debug.state", plr);
    if (r) { fm->fade.level = 15;                              // (an entry an op FF cut short left the ramp's step here; $0119 is the snapshot's)
      fieldMapFromWram(&fm->f, CtSceneMem7E(fm->f.vm), "F9"); fieldWideReset(); fm->figs.objsRestored = 1; }
    // The sound processor goes back with the WRAM: the restored WRAM holds the CPU's side of the APU protocol (the
    // token it echoes, the song it believes is loaded), so against an SPC that kept running every later handshake
    // would be out of step. A snapshot without the .apu sidecar restores without it.
    if (r && g_fieldAudio && !CtAudioLoadState(g_fieldAudio, "ct_debug.state.apu"))
      fprintf(stderr, "[debug] F9: no ct_debug.state.apu -- the SPC keeps running as it was (the music may break)\n");
    if (r == 2) { fm->lead.px = plr[0]; fm->lead.py = plr[1]; fm->lead.plane = (int)plr[2]; fm->lead.facing = (int)plr[3];
      fprintf(stderr, "[debug] F9: loaded ct_debug.state -> (%.0f,%.0f)\n", fm->lead.px, fm->lead.py); }
    else if (r == 1) {                                    // old snapshot (VM only): resync + derive Z
      int pl, sp, ax, ay, fa;                                   // (the lead object, resolved here:
      CtSceneActor(fm->f.vm, CtScenePlayerObj(fm->f.vm), &pl, &sp, &ax, &ay, &fa);   //  this block runs
                                                                //  ahead of the field path's pObj)
      fm->lead.px = ax; fm->lead.py = ay; fm->lead.facing = fa;
      fm->lead.plane = CtSceneMem7E(fm->f.vm)[FR_LEAD_PLANE] & 3;               // the snapshot's own $0155, not the tile's `zb & 3`
      fprintf(stderr, "[debug] F9: loaded ct_debug.state (VM only) -> (%d,%d)\n", ax, ay);
    } else fieldF9None();
  }
  fm->prevF5 = f5; fm->prevF9 = f9;
}


// main()'s frame loop, the block under `if (fm->args.selftest && !fm->args.worldTest && fm->frameNo >= fm->args.selftestFrames)`: moved out unchanged (D8).
void fieldSelftestEnd(FieldMain* fm, const CtFrameWindows* fw) {
  if (getenv("CT_MENUSFX_COUNT")) {                  // one summary, at the end -- see the tallies' note
    printf("menusfx-count: %d post(s) from %d row change(s)\n", g_menuSfxPosts, g_menuSfxMoves);
    if (g_nameSfxSeen) {                             // the naming screen's own tally, on its own line:
      printf("namesfx-count: %d post(s) from %d event(s), %d silent\n",   // posts / sounding events /
             g_nameSfxPosts, g_nameSfxEvents, g_nameSfxSilent);           // deliberate ROM silences
      // A reject does not close the screen (C2/E231 BNE ->E22B RTS), so whether the modal is still
      // up at the last frame is the reject's other half, pinned with the sound.
      if (fm->nameId >= 0) {
        const uint8_t* nr = fm->s7 + BR_CHAR_NAME + (fm->nameId & 7) * 6;
        printf("namesfx-open: screen STILL OPEN at the last frame, record %02X%02X%02X%02X%02X%02X\n",
               nr[0], nr[1], nr[2], nr[3], nr[4], nr[5]);
      }
    }
    if (g_mnSfxSeen)                                   // a run that closed the menu ends here instead
      printf("menusfx-menu-count: %d post(s) from %d event(s), %d silent\n",
             g_mnSfxPosts, g_mnSfxEvents, g_mnSfxSilent);
  }
  uint32_t fnv = 2166136261u; for (size_t i = 0; i < (size_t)CAMW * CAMH * 3; i++) fnv = (fnv ^ fm->fb[i]) * 16777619u;
  { // The V-IRQ blank's own signature (field_irq_blank.md): lines 211..223 black, line 210 not, so a
    // check can pin the line, which a whole-frame hash cannot name.
    int blk = 1, nb210 = 0;
    for (size_t k = (size_t)211 * CAMW * 3; k < (size_t)CAMH * CAMW * 3; k++) if (fm->fb[k]) { blk = 0; break; }
    for (size_t k = (size_t)210 * CAMW * 3; k < (size_t)211 * CAMW * 3; k++) if (fm->fb[k]) { nb210 = 1; break; }
    printf("selftest: irqblank rows211-223=%s row210=%s\n", blk ? "black" : "DRAWN", nb210 ? "drawn" : "BLACK");
  }
  { const uint8_t* iw = fm->f.vm ? CtSceneMem7E(fm->f.vm) : NULL;   // the iris: its bytes and the window the host clips with
    int t = -1, b = -1, wl = 0, wr = -1;
    for (int y = 0; fw->bgOn && y < CAMH; y++) if (fw->bgL[y] <= fw->bgR[y]) { if (t < 0) t = y; b = y;
      if (fw->bgR[y] - fw->bgL[y] > wr - wl) { wl = fw->bgL[y]; wr = fw->bgR[y]; } }
    printf("selftest: iris on=%d state=%d $013A-$013D=%02X %02X %02X %02X rows %d..%d widest %d..%d\n", fw->bgOn,
           iw ? iw[FR_WINDOW_FX_STATE] : -1, iw ? iw[FR_IRIS_CENTER_X] : 0, iw ? iw[FR_IRIS_CENTER_Y] : 0, iw ? iw[FR_IRIS_RADIUS] : 0, iw ? iw[FR_IRIS_TARGET_RADIUS] : 0, t, b, wl, wr);
  }
  // `textbox=` reports what is on screen, so a dismissed box still parking the VM through its close
  // ramp (CtSceneAdvance) reads 0 here, the same adjustment the render path makes.
  int tbT = 0, tbI = 0, tb = fm->f.vm ? CtSceneTextbox(fm->f.vm, &tbT, &tbI) : 0;
  if (tb && CtSceneTextboxUnparking(fm->f.vm)) tb = 0;
  int tbc = fm->f.vm ? CtSceneTextboxChoice(fm->f.vm) : 0;
  if (fm->f.sd) CtMapCanvasNeedAll();
  int prc = 0; if (fm->f.prio) for (size_t i = 0; i < (size_t)fm->f.W * fm->f.H; i++) prc += fm->f.prio[i];
  // The lead's OAM priority as the player render draws it: its stored pair $0C00/$0C01 (the foot-tile rule is the
  // fallback without a scene).
  int tf0, bf0; footPrio(&fm->f.C, (int)fm->lead.px, (int)fm->lead.py, &tf0, &bf0);
  if (fm->f.vm && CtSceneActorCount(fm->f.vm) > 1) { const uint8_t* w7 = CtSceneMem7E(fm->f.vm);
    tf0 = (w7[FV_OBJ_PRIO + fm->pObj * 2] & 0x30) == 0x30; bf0 = (w7[FV_OBJ_PRIO_BOTTOM + fm->pObj * 2] & 0x30) == 0x30; }
  // CT_SOLIDLIVE: is the object-solid path still reached? --sweepsolid grades the decision;
  // this pins that the engine gets there at all (see the liveness note in ct_vm.c).
  if (fm->f.vm && getenv("CT_SOLIDLIVE")) { int g = 0, d = 0, n = CtSceneSolidLive(&g, &d);
    printf("solidlive: scene %d entered=%d gated=%d reached=%d deflected=%d\n", fm->scene, n, g, n - g, d); }
  int nmId = fm->f.vm ? CtSceneNaming(fm->f.vm) : -1;
  printf("selftest: scene %d naming=%d name='%s'%s, %d NPCs, player (%d,%d) cam(%d,%d) f%d topF=%d botF=%d, textbox=%d idx=%d choice=%d sel=%d page=%d/%d reveal=%d fgpx=%d fgskip=%d -> %dx%d fnv32=%08X\n",
         fm->scene, nmId, nmId >= 0 ? CtNameText(CtSceneMem7E(fm->f.vm) + BR_CHAR_NAME + (nmId & 7) * 6, (char[8]){0}) : "",
         fm->haveFlags ? " [flags]" : "", fm->figs.count - 1, (int)fm->lead.px, (int)fm->lead.py, fm->view.camX, fm->text.lastCamY, fm->lead.facing, tf0, bf0, tb, tbI, tbc, fm->text.choiceSel, fm->text.page, fm->text.pages, fm->text.shown, prc, fm->probe.fgSkipped, CAMW, CAMH, fnv);
  // The lead's anim state at capture: the tile-mode side-channel $1D34 that C0/9E84's first arm
  // reads (bit 2 = ladder, C0/9BDD), the $1680 mode it chose, and the assembly frame that reached
  // the compositor, so the ladder climb ($1D34=04 -> mode $1B -> frames 68-6B) is gradable headlessly.
  { int po_ = fm->f.vm ? CtScenePlayerObj(fm->f.vm) : -1; int f16 = (po_ >= 0) ? CtSceneMem7E(fm->f.vm)[FV_OBJ_FACING + po_ * 2] : -1;
    printf("selftest: playeranim $1D34=%02X mode=%02X af=%d lead$1600=%02X\n", g_collRam[FV_LEAD_SHAPE], fm->pose.mode, fm->pose.last, f16 & 0xFF); }
    // The party, read back: each follower's position/facing and the velocity ring's head + cursors
    // ($01AB/$01AC/$01AD), which a whole-frame hash names neither of (party_follower_ring.md; op 0xDA's
    // ring reset in ct_vm.c).
    if (fm->f.vm) { const uint8_t* pw = CtSceneMem7E(fm->f.vm);
      printf("selftest-party: ring=%02X/%02X/%02X", pw[FV_RING_HEAD], pw[MR_FIELD_FOLLOW_RING_CURSOR], pw[MR_FIELD_FOLLOW_RING_CURSOR + 1]);
      for (int o = 0; o < CtSceneActorCount(fm->f.vm); o++) {
        int md = CtSceneActorMode(fm->f.vm, o);
        if (md != 1 && md != 2) continue;
        int pl, sp, ax, ay, fa; CtSceneActor(fm->f.vm, o, &pl, &sp, &ax, &ay, &fa);
        printf(" fol%d=obj%d(%d,%d)f%d", md, o, ax, ay, fa);
      }
      printf("\n"); }
  // CT_BAGDUMP: the shared inventory + the purse ($7E:2400 ids, $7E:2500 counts, C1/D005; $7E:2C53 the 24-bit LE gold,
  // C1/D0A2): the output of the seven script opcodes that call $C1:8003 (0xC7/0xC9/0xCA/0xCB items, 0xCC/0xCD/0xCE
  // gold; vm_ops_vars.c CtVmItemFamily); famops counts the ops that ran.
  // CT_OBJDUMP=<n>: per object, $7E:1600,X (facing) and $7E:1801,X / $7E:1881,X (tile x/y), obj*2 strided: what the
  // face-toward ops 0xA8/0xA9 and the party-slot table $0197 produce.
  if (fm->f.vm && getenv("CT_OBJDUMP")) {
    const uint8_t* s7 = CtSceneMem7E(fm->f.vm);
    int nobj = atoi(getenv("CT_OBJDUMP")); if (nobj <= 0 || nobj > 64) nobj = 8;
    printf("objs:");
    for (int k = 0; k < nobj; k++)
      printf(" %d=f%d(%d,%d)", k, s7[FV_OBJ_FACING + k * 2], s7[FV_OBJ_TILE_X + k * 2], s7[FV_OBJ_TILE_Y + k * 2]);
    printf("  slots=%02X/%02X/%02X\n", s7[FV_PARTY_LEAD], s7[FV_PARTY_MEMBER2], s7[FV_PARTY_MEMBER3]);
  }
  costSig("end", fm->frameNo, 0);                    // (CT_COSTSIG: the run's last state, for a drive with no load)
  if (fm->f.vm && getenv("CT_BAGDUMP")) {
    extern int g_ctVmItemOps, g_ctVmPartyOps;  // src/core/room/ct_vm.c -- how many family ops actually ran
    const uint8_t* s7 = CtSceneMem7E(fm->f.vm);
    int nslot = atoi(getenv("CT_BAGDUMP")); if (nslot <= 0 || nslot > 32) nslot = 8;
    printf("bag:");
    for (int k = 0; k < nslot; k++) printf(" %02X:%02X", s7[BR_INVENTORY_ID + k], s7[BR_INVENTORY_COUNT + k]);
    printf("  gold=%ld famops=%d\n", (long)(s7[BR_GOLD] | (s7[BR_GOLD + 1] << 8) | ((long)s7[BR_GOLD + 2] << 16)),
           g_ctVmItemOps);
    // ...and the other family's stores: the active roster $7E:2980-82, the reserve roster $7E:2983-88,
    // and each active member's live HP/MP out of its $2600 sheet (+3/+0x3F = cur/max HP, +7/+9 = cur/max
    // MP, 0x50 stride): what ops 0xF8/0xF9/0xFA (heal), 0xD0/0xD1 (roster) and 0xCF (has-character)
    // move. partyops counts the ops that ran, as famops does for the bag.
    printf("party: %02X%02X%02X res=%02X%02X%02X%02X%02X%02X",
           s7[BR_PARTY_CHAR_ID], s7[BR_PARTY_CHAR_ID + 1], s7[BR_PARTY_CHAR_ID + 2],
           s7[MR_RESERVE_CHAR_ID], s7[MR_RESERVE_CHAR_ID + 1], s7[MR_RESERVE_CHAR_ID + 2], s7[MR_RESERVE_CHAR_ID + 3], s7[MR_RESERVE_CHAR_ID + 4], s7[MR_RESERVE_CHAR_ID + 5]);
    for (int q = 0; q < 3; q++) {
      int pid = s7[BR_PARTY_CHAR_ID + q]; if (pid & 0x80) continue;
      const uint8_t* sh = s7 + BR_CHAR_SHEET + (size_t)(pid & 7) * 0x50;
      printf(" %d:%d/%d,%d/%d", pid & 7, sh[3] | (sh[4] << 8), sh[0x3F] | (sh[0x40] << 8),
             sh[7] | (sh[8] << 8), sh[9] | (sh[10] << 8));
    }
    printf("  partyops=%d\n", g_ctVmPartyOps);
  }
  if (fm->args.shot) { FILE* fp = fopen(fm->args.shot, "wb"); if (fp) { uint32_t w = CAMW, h = CAMH; fwrite(&w, 4, 1, fp); fwrite(&h, 4, 1, fp); fwrite(fm->fb, (size_t)CAMW * CAMH * 3, 1, fp); fclose(fp); } }
  if (dbg.tbTrace)
    printf("tbtrace-sum: boxes=%d windows=%d reopen=%d\n", g_tbBoxes, g_tbWindows, g_tbReopen);
  fm->running = 0;
}

// main()'s frame loop, the block under `if (fm->stage.id >= 0 && fm->stage.open != 0)`: moved out unchanged (D8).
void fieldSeqFrame(FieldMain* fm, Field* fq, uint8_t* fb) {
  memset(fb, 0, (size_t)CAMW * CAMH * 3);
  // The title is an animation: sequence 2 runs the overlay's own machine (the mode-7 pendulum swing, the clock
  // spiralling out of its bob, the letters sliding out, the switch to mode 2, the TRIGGER logo scrolling in on an
  // offset-per-tile ripple and the copyright fading up: about 1990 frames; title_intro.md). Start skips out at any
  // point: $7F0060 on the next frame and the done flag $7E:0000 sixteen frames later (boot_loader.md sec. 3.2).
  int drewSwing = 0;
  if (fm->stage.id == 2) {
    if (fm->stage.hold > 0) {
      // still inside $7E:5978's own run: the tasks are installed but the NMI is not enabled,
      // so nothing ticks and the screen stays black (the fb was cleared just above).
      fm->stage.hold--;
      drewSwing = 1;
    } else {
      drewSwing = 1;
      // One NMI, in the ROM's order: the vblank hooks latch the shadows this frame renders with,
      // and only then do the tasks run (leaving the next frame's cells behind). So the tick comes
      // before the render, and the render draws the latch.
      seqNmiCount(CtWramSys(fieldWram()));                                   // C3/090F INC $08, inside the NMI
      CtTitleIntroTick(&titleIntro);
      fieldDrawPureBegin(fm);
      CtTitleIntroRender(&titleIntro.pic, fb, CAMW, CAMH);
      hostTitleDrew(&titleIntro.pic);
      { static int bt = -1, lastBri = -1; if (bt < 0) bt = getenv("CT_SEQBRITRACE") ? 1 : 0;   // (CT_SEQBRITRACE, the title's)
        if (bt && titleIntro.bri != lastBri) { lastBri = titleIntro.bri; printf("seqbri: f%d $038D=%02X\n", fm->frameNo, lastBri); } }
      if (fm->args.selftest && fm->probe.introShot != titleIntro.frame &&
          (titleIntro.frame == 0 || titleIntro.frame == 100 || titleIntro.frame == 400 ||
           titleIntro.frame == CtTitleIntroFrames() - 1)) {
        fm->probe.introShot = titleIntro.frame;
        uint32_t af = 2166136261u;
        for (size_t k = 0; k < (size_t)CAMW * CAMH * 3; k++) af = (af ^ fb[k]) * 16777619u;
        printf("title-intro: swing frame %d drawn %dx%d fnv32=%08X\n",
               titleIntro.frame, CAMW, CAMH, af); }
      // CT_INTROSHOT=<path> [+ CT_INTROSHOT_AT=<swing frame>]: dump the composed swing frame to diff it
      // against the oracle's framebuffer at the same frame of the swing (the mode-7 render,
      // title_intro.md sec. 3).
      { const char* ip = getenv("CT_INTROSHOT");
        if (ip) { const char* iat = getenv("CT_INTROSHOT_AT");
          if (!iat || atoi(iat) == titleIntro.frame) {
            FILE* io = fopen(ip, "wb");
            if (io) { uint32_t wh[2] = { (uint32_t)CAMW, (uint32_t)CAMH };
                      fwrite(wh, 4, 2, io); fwrite(fb, (size_t)CAMW * CAMH * 3, 1, io); fclose(io); }
            printf("introshot: swing frame %d -> %s\n", titleIntro.frame, ip);
            if (iat) fm->running = 0; } } }
    }
  } else if (fm->stage.open > 0 && fm->stage.raceOn) {
    // The race: one NMI of its stage (seq_race.c) with the frame's pad as C3/0A8E reads it ($4218: LakeSnes' serial
    // order turned into the register's word), then its picture as that NMI left the PPU (seq_racepic.c; black while
    // the opening holds).
    drewSwing = 1;
    stageWideBegin(0, 0, NULL);
    if (fm->stage.hold > 0) { if (--fm->stage.hold == 0) raceSndDeferredFlush(CtWramSys(fieldWram())); }   // still inside C3:0000's opening: no NMI
    else if (!fm->stage.raceEnded) {
      raceSndDeferredFlush(CtWramSys(fieldWram()));   // (an opening with no hold: before the first NMI)
      const uint16_t joy = CtJoypadPort(fm->pad.serial);
      CtRaceIo rio = raceIoFor(CtWramSys(fieldWram())); rio.pic = &g_stagePic;
      // A post this NMI makes meets the race's own HDMA on the beam (the win's fanfare crosses twenty frames of it).
      if (g_ruleAudio && g_fieldAudio) {
        uint8_t dm[8], bk[8]; uint16_t ad[8];
        for (int c = 0; c < 8; c++) { dm[c] = g_stagePic.ch[c].dmap; ad[c] = g_stagePic.ch[c].aAdr; bk[c] = g_stagePic.ch[c].aBank; }
        CtAudioSetRuleHdmaStage(g_fieldAudio, CtWramSys(fieldWram()), g_stagePic.hdmaen, dm, ad, bk);
      }
      int st = CtRaceStageFrame(CtWramSys(fieldWram()), joy, &rio);
      if (g_ruleAudio && g_fieldAudio) CtAudioSetRuleHdma(g_fieldAudio, NULL, 0, 0, 0, -1);   // (back to the mean)
      if (st) { fm->stage.raceEnded = st; fieldDrawPureBegin(fm); }
      else { CtSeqStagePicStep(&g_stagePic, CtWramSys(fieldWram())); fieldDrawPureBegin(fm); CtSeqStagePicDraw(&g_stagePic, fb); }
    }
    stageWideEnd();
  } else if (fm->stage.open > 0 && fm->stage.endOn) {
    // The ending: one NMI of its stage (seq_ending.c) with the frame's pad, and its picture (entry 10's: black).
    drewSwing = 1;
    // (The widescreen sides leave out each stage's one-screen layers: entry 3's BG1 (or the stage's art draws it);
    //  entry 7's BG1 planet and its sub-screen text sprites (the sides are space); entry 6's BG1 dashboard (the
    //  Steam cockpit walls with the margins); the endings' mode-4 planet (BG1) and credits (BG2). The world
    //  (mode 7) and the clouds (mode 1) go on. Entry 13's mode-1 "The End" (BG1) and names (BG3): its stars are sprites.)
    const int e13 = fm->stage.endOn == 1 && CtEntry13StageHas((uint8_t)fm->stage.id);
    stageWideBegin(fm->stage.endOn == 2 ? 1 : fm->stage.endOn == 4 ? 0x11 : e13 ? 0x05 : fm->stage.endOn == 1 ? 0x03 : 0,
                   e13 ? 1 << 1 : fm->stage.endOn == 1 ? 1 << 4 : 0,
                   fm->stage.endOn == 2 ? CtSceneArtEntry3 : fm->stage.endOn == 5 ? CtSceneArtEntry6 : NULL);
    if (fm->stage.hold > 0) { if (--fm->stage.hold == 0) raceSndDeferredFlush(CtWramSys(fieldWram()));    // still inside C3:0000's opening: no NMI
                       if (fm->stage.endOn == 6) memcpy(fb, g_e5Hold, sizeof g_e5Hold); }   // (entry 5's: the room stays on)
    else if (!fm->stage.endEnded) {
      raceSndDeferredFlush(CtWramSys(fieldWram()));   // (an opening with no hold: before the first NMI)
      const uint16_t joy = CtJoypadPort(fm->pad.serial);
      CtRaceIo rio = raceIoFor(CtWramSys(fieldWram()));
      int stagePic = (fm->stage.endOn >= 2 && fm->stage.endOn <= 6) || (fm->stage.endOn == 1 && CtEndingPicHas((uint8_t)fm->stage.id));
      if (stagePic) rio.pic = &g_stagePic;                      // entries 3, 4, 7, 6, 5 and the ending's 11 / 14 / 15
      int st = fm->stage.endOn == 2 ? CtEntry3StageFrame(CtWramSys(fieldWram()), joy, &rio)
             : fm->stage.endOn == 3 ? CtEntry4StageFrame(CtWramSys(fieldWram()), joy, &rio)
             : fm->stage.endOn == 4 ? CtEntry7StageFrame(CtWramSys(fieldWram()), joy, &rio)
             : fm->stage.endOn == 5 ? CtEntry6StageFrame(CtWramSys(fieldWram()), joy, &rio)
             : fm->stage.endOn == 6 ? CtEntry5StageFrame(CtWramSys(fieldWram()), joy, &rio)
                          : CtEndingStageFrame(CtWramSys(fieldWram()), joy, &rio);
      if (st) { fm->stage.endEnded = st; fieldDrawPureBegin(fm); }
      else if (stagePic) { CtSeqStagePicStep(&g_stagePic, CtWramSys(fieldWram()));
                           if (fm->stage.endOn == 6) CtEntry5PicIrq(&g_stagePic);   // (entry 5: the field's V-IRQ, line 211)
                           fieldDrawPureBegin(fm); CtSeqStagePicDraw(&g_stagePic, fb); }
      else g_seqWideW = g_seqTallW = 0;                 // (a stage without a picture: no sides, no extra lines)
      if (getenv("CT_STAGEPIC_TRACE")) { long sum = 0; for (int i = 0; i < CAMW * CAMH * 3; i++) sum += fb[i];
        fprintf(stderr, "stagepic: f%d end=%d st=%d INIDISP=%02X TM=%02X hdmaen=%02X sum=%ld cg1=%04X\n", fm->frameNo, fm->stage.endOn, st,
                g_stagePic.p.r[0], g_stagePic.p.r[0x2C], g_stagePic.hdmaen, sum, g_stagePic.p.cgram[1]); }
    }
    stageWideEnd();                                     // (entry 3's skip must not reach the gate warp's sides)
  } else if (fm->stage.open > 0) {
    // Any other ported table entry, on the same engine and in the same order: tick first (the
    // vblank hooks latch what this frame renders with), then draw the latch.
    drewSwing = 1;
    if (fm->stage.hold > 0) fm->stage.hold--;                         // still inside C3:0000's opening: no NMI, black (fb cleared above)
    else {
      seqNmiCount(CtWramSys(fieldWram()));                                   // C3/090F INC $08, inside the NMI
      CtTitleIntroTick(&titleIntro);
      fieldDrawPureBegin(fm);
      CtTitleIntroRender(&titleIntro.pic, fb, CAMW, CAMH);
      hostTitleDrew(&titleIntro.pic);
      // CT_SEQBRITRACE=1: `seqbri: f<N> $038D=<v>` on every change of the entry's brightness (the INIDISP it writes),
      // the like-for-like counterpart of the oracle's `--monitor 7E038D:1 --diff`.
      { static int bt = -1, lastBri = -1; if (bt < 0) bt = getenv("CT_SEQBRITRACE") ? 1 : 0;
        if (bt && titleIntro.bri != lastBri) { lastBri = titleIntro.bri; printf("seqbri: f%d $038D=%02X\n", fm->frameNo, lastBri); } }
    }
  }
  // Event-anchored signature, printed on the first settled frame this stage draws (not at a fixed
  // frame number, which would break when the boot's timing moves): the composed frame's own hash.
  // During the swing this stage draws a different picture every frame, so it is skipped there.
  if (!fm->probe.stageShot && !drewSwing) { fm->probe.stageShot = 1;
    uint32_t sf = 2166136261u;
    for (size_t k = 0; k < (size_t)CAMW * CAMH * 3; k++) sf = (sf ^ fb[k]) * 16777619u;
    printf("sequence: %d drawn %dx%d fnv32=%08X\n", fm->stage.id, CAMW, CAMH, sf); }
}
