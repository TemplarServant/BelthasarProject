// field_nmi.c - the last of field.c main()'s frame-loop blocks: the sprites' order and gather, a location change, the
// event poll, the decision and walk pipe frames, and the fight's and the field's NMI frames. Moved out of field.c
// unchanged (docs/ROADMAP.md D8).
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
#include "field_nmi.h"
#include "field_ram.h"
#include "bank7f_ram.h"
#include "battle_ram.h"
#include "menu_ram.h"
#include "world_ram.h"

// main()'s frame loop, the block under `for (int i = 0; i < fm->nact && fm->n < 78; i++)`: moved out unchanged (D8).
void fieldSpriteOrder(FieldMain* fm) {
  for (int i = 0; i < fm->nact && fm->n < 78; i++) {
    if (dbg.noNpc) break;                              // probe: hide all NPC sprites
    if (dbg.hideObj && i == atoi(dbg.hideObj)) continue;  // probe: hide one obj
    if (i == fm->pObj) continue;                           // the lead PC = the host's player (drawn separately at
    if (fm->actorAf[i] < 0) continue;                      // the draw gate's SEC (above): not on the screen
    int pl, sp, ax, ay, fa;                            // px/py; drawing it here too would show it twice)
    CtSceneActor(fm->f.vm, i, &pl, &sp, &ax, &ay, &fa);
    int pv = CtSceneActorPrio(fm->f.vm, i);                // 0x8E fixed prio 0/1 on both halves:
    // An occluder is an ordinary OBJ that loses to the BG and keeps its place in the OAM order: a $0F80 prio-0/1 sprite
    // blanks a sprite pixel only where it is in front of it, so it cuts at its own turn in the draw list. The test reads
    // the stored pair $0C00,X / $0C01,X as the anim drain does (C0/CD47..), both below priority 2, and not class 3 (a
    // fixed 2, C0/E4D1). An object with only one such half is drawn below and drawSprite stencils that half's units.
    // field_obj_priority_pair.md.
    const uint8_t* w7o = CtSceneMem7E(fm->f.vm);
    uint32_t ol = 0; const uint8_t* ob = pl ? CtAssetGet(&fm->assets, CT_ASSET_SPRITE, (uint32_t)sp, &ol) : NULL;
    if (pl && ((w7o[FV_OBJ_PRIO + i * 2] >> 4) & 3) < 2 && ((w7o[FV_OBJ_PRIO + 1 + i * 2] >> 4) & 3) < 2
        && !(ob && ol > 0 && (ob[0] & 3) == 3)) {    // placed only -- a
      if (dbg.stenDbg) fprintf(stderr, "[sten] obj%d spr=%d at(%d,%d) prio=%02X layer=%d\n", i, sp, ax, ay, pv, fieldPrioLayer(pv));
      fm->order[fm->n] = i; fm->oy[fm->n] = ay; fm->lay[fm->n] = fieldPrioLayer(pv); fm->sten[fm->n] = 1; fm->n++; fm->nSten++;
      continue;                                        // a see-through-to-the-map stencil
    }                                                  // (the intro blanket over sleeping Crono)
    // `pl` is already the ROM's camera-window test: $0F00,X, the latch C0/A810 maintains through C0/A88D (C0/A947 for
    // class 7); the draw-list gate C0/B127 runs the same four compares ($C3 = $1D0A-4, $C4 = $1D0C+4, $C5 = $1D0E, $C6 =
    // $1D10+5, against the object's tile doubled). In pixels: camX-32..camX+CAMW+31 and camY-16..camY+CAMH+47.
    if (pl) { fm->order[fm->n] = i; fm->oy[fm->n] = ay; fm->lay[fm->n] = fieldPrioLayer(pv); fm->sten[fm->n] = 0; fm->n++; }
  }
}

// main()'s frame loop, the block under `if (CtScenePollLocChange(fm->f.vm, &lc, &lx, &ly, &lf, &lst))`: moved out unchanged (D8).
void fieldLocChangeFrame(FieldMain* fm, int lc, int lx, int ly, int lf, int lst) {
  costSig("loc", fm->frameNo, lc & 0x1FF);
  if (getenv("CT_EXITDBG")) { const uint8_t* cw = CtWramSys(fieldWram());   // the words C0/0C9A left (after the tick)
    fprintf(stderr, "exitcommit: f%d $0100=%02X%02X $0105=%02X%02X $0107=%02X $0108=%02X $0109=%02X\n", fm->frameNo,
            cw[MR_FIELD_LOCATION + 1], cw[MR_FIELD_LOCATION], cw[WR_RETURN_LOCATION + 1], cw[WR_RETURN_LOCATION], cw[WR_RETURN_TILE_X], cw[WR_RETURN_TILE_Y], cw[WR_RETURN_FACING]); }
  if (lc >= 0x1F0 && !(fm->newGame && dbg.ngSkip && !fm->ngIntroDone)) {   // op-0xE0 to loc >= 0x1F0 is an overworld
    int destWorld = lc - 0x1F0;                              // entry (world = loc - 0x1F0, so 496 = world 0),
    // Always reload, as the ROM's C2 loader runs on every overworld entry: worldInit unpacks the world into
    // the host $7E/$7F, including the tilemap at $7E:5800..6FFF, and the battle module runs on that same image
    // (stageAll writes the PC and enemy blocks at $5E2D..$63AC, inside the tilemap).
    owDirtyHook();                                            // CT_OWDIRTY test fixture
    fm->haveWorld = worldInit(&fm->assets, &fm->wd, destWorld);          // not a field ChangeLocation; applies to any
                                                              // caller (e.g. the scene-18 boat-ride pay
    if (fm->haveWorld) {                                         // `E0 F0 03 3F 28`)
      fm->pendKind = 2;
      if (fm->newGame && !fm->ngIntroDone) { fm->ngIntroDone = 1;              // the boot's one cinematic entry (see the decl)
        fm->pendWX = 568; fm->pendWY = 564; fm->ngIntro = 1; fm->ngIntroT = 0;     // new-game: the scripted 1000 AD
        // ...entered as every other world: at the op's tile (scene 0's `E0 F0 81 3F 38`), the cutscene's own
        // objects from the world's bootstrap (owBootstrapObjects). The (568,564) above is the snapshot path's.
        if (owBootstrapObjects()) { fm->pendWX = lx * 8; fm->pendWY = ly * 8; } }
      else { fm->pendWX = lx * 8; fm->pendWY = ly * 8; fm->ngIntro = 0; }   // intro pan (568,564). Else: the arrival tile
      if (fm->f.vm) { CtSceneGetFlags(fm->f.vm, fm->flagsBuf); fm->haveFlagsBuf = 1; }   // -> ow px. (A ferry pay is one of these:
                                                                          // the world's bootstrap plays the ride.)
      if (fm->selftest) printf("overworld entry: scene %d -> world %d at (%d,%d) ngIntro=%d f%d\n",   // (lx*8,ly*8)
                           fm->scene, destWorld, fm->pendWX, fm->pendWY, fm->ngIntro, fm->frameNo);
      fm->fade = 1;
    }
  } else {
    if (fm->newGame && lc >= 0x1F0) { fm->ngIntroDone = 1; lc = 2; lx = 8; ly = 8; lf = 1; }  // new-game shortcut: scene 0's op-0xE0
                                                    // (consumes the same one-shot; the skip replaces the pan)
                                                    // stages loc 496 (the 1000 A.D. overworld intro pan);
                                                    // skip that C2 cinematic (498->271 router) and drop the
                                                    // player into the bedroom (loc 2, tile 8,8), the
                                                    // post-cinematic playable state. Flags carry.
    fm->pendKind = 1;                                   // the committed field location: loaded at
    fm->pendDest = lc;                                  // black, as every committed change is.
    // Arrival placement = C0/42B8-430F, the lead PC's slot-0 arm of the location loader: the tile is the high byte of
    // $1801/$1881 and the low byte comes from $0104 (C0/42EA BIT #08 -> $1880 = $7F else $FF; C0/42FC BIT #04 ->
    // $1800 = $00 else $80). (px, py) = the words / 16. changeloc_arrival_subtile.md.
    { const uint8_t* w7e = CtWramSys(fieldWram()); int la = w7e[MR_FIELD_LEAD_FACING];
      fm->pendX = (lx * 256 + ((la & 0x04) ? 0x00 : 0x80)) / 16.0;
      fm->pendY = (ly * 256 + ((la & 0x08) ? 0x7F : 0xFF)) / 16.0;
      fm->pendTileX = lx; fm->pendTileY = ly; }
    fm->pendFac = lf;
    fm->pendHasFlags = 1; CtSceneGetFlags(fm->f.vm, fm->pendFlags);         // carry the story flags (storyline 10)
    if (fm->selftest) printf("changeloc: scene %d -> %d at f%d tile(%d,%d) fac%d style%d\n",
                         fm->scene, fm->pendDest, fm->frameNo, lx, ly, lf, lst);
    fm->fade = 1;
  }
}

// The lead is the object $0197 names: drawn with the graphics its own character's load put in its record (the sheet of
// $1101,X), not with Crono's.
static int fieldLeadSprite(const FieldMain* fm) {
  int leadSpr = 0;
  if (fm->f.vm && CtSceneActorCount(fm->f.vm) > 1 && fm->pObj >= 0) {
    int q0, q1 = -1, q2, q3, q4;
    CtSceneActor(fm->f.vm, fm->pObj, &q0, &q1, &q2, &q3, &q4);
    if (q1 >= 0) leadSpr = q1;
  }
  return leadSpr;
}

// The lead's animation this frame, on every frame he is drawn (his entry is in the draw order): the mode, the frame
// (fm->pLastAf), the end of a play-once and his $0F01,X. Game state, so apart from the sprites' drawing (fieldOamDraw)
// and before it.
void fieldLeadAnimFrame(FieldMain* fm) {
  int drawn = 0;
  for (int i = 0; i < fm->n; i++) if (fm->order[i] < 0) drawn = 1;
  if (!drawn || fm->battleCompose) return;
  // Scripted anims targeted at PC1 (party-call ops 0x05-07 -> obj 1) override idle/walk: the
  // raise-arms when opening the curtain etc. Facing follows the script while active.
  // Player field anim mode (the lead's $1680): the collision clamp C0/8A6D never touches the anim state, and the
  // phase advance C0/C98A cycles on the class $1100 + timer $1601. Modes: 0 idle, 1 walk (C0/5614; a walk into a wall
  // keeps the cycle), 6 run ($00F8 bit 1, moving), 0x17 the run-into-wall head-shake (C0/A246), 0x21 the idle blink
  // (C0/A1F7). Mode 1 below plays the chosen anim by index. player_anim_9e84.md.
  int am = 0, ai = 0, ail = 0, alp = 0, ast = 0, agen = 0, pfa = fm->pfac, pmv = (fm->dx != 0 || fm->dy != 0);
  // Use the script's anim for the lead PC whenever control is locked. The ROM's rule is $011F alone: the player
  // controller (C0/8833) drives the lead's $1680 only when control is active, so while locked the script's last-set
  // anim mode/frame holds, even between script beats; unlocking (E3 01) hands it back to the controller.
  if (fm->f.vm && fm->ctlLocked && CtSceneActorCount(fm->f.vm) > 1) {
    agen = CtSceneActorAnim(fm->f.vm, fm->pObj, &am, &ai, &ail, &alp, &ast);
    if (am != 0) { int pl, sp, ax, ay, fa; CtSceneActor(fm->f.vm, fm->pObj, &pl, &sp, &ax, &ay, &fa); pfa = fa; }
    if (CtSceneActorMoving(fm->f.vm, fm->pObj) && !CtSceneActorVecMove(fm->f.vm, fm->pObj)) pmv = 1;  // scripted walk
    // (a vector slide -- op 0x9C/0x9D, the bell-bob -- keeps the idle pose: no walk cycle)
  } else {                                          // free-roam player: pick the ROM anim mode
    // C0/9E84's first arm (9E88-9EA3), the tile-mode override (field_ladder_anim.md): `$1D34` is the tile
    // side-channel of the collision commit (C0/9D6A; C0/9BDD sets 4 for collision shape 30, the ladder; C0/9D8C ORs
    // in 08 for a conveyor). Ladder with vertical intent ($1D2D) -> A254, anim mode $1B; without, 9EA4 zeroes $1681,Y
    // / $1601,Y and leaves $1680. The conveyor arm (`INC $E5`, 9E91) is not reachable in this host: $1D34 never gets
    // bit 3 (an asset gap).
    int d34 = g_collRam[FV_LEAD_SHAPE];                    // 9E88 LDA $1D34 / 9E8B BEQ ->9EAF
    int pwant;
    if (d34 & 0x04) {                               // 9E8D BIT #04 / 9E8F BNE ->9E95
      if (g_collRam[FV_LEAD_PREADJ_X + 1] == 0) {                 // 9E95 LDA $1D2D / 9E98 BEQ ->9EA4
        pwant = fm->pAnimMode;                          // 9EA4: the mode is not written at all...
        fm->pPlay.frame = 0; fm->pPlay.delay = 0;           //   ...only $1681,Y / $1601,Y are zeroed
      } else pwant = 0x1B;                          // 9EA1 BRL ->A254, k = $1B (ladder climb)
    } else
    pwant = (fm->dx || fm->dy) ? (fm->prun ? (fm->moved ? 6 : 0x17) : 1)   // run: moving->run / blocked->headshake; walk->walk
                       : (fm->pBlink ? 0x21 : 0);               // idle -> blink after the random timer
    fm->pAnimMode = pwant;                              // the $1680 the 9EA4 arm holds on to
    am = 1; ai = pwant;                             // mode 1 = play anim `ai` directly (real frames+delays)
    // C0/5614: the controller stamps the lead's $1680 anim mode every free-roam frame, so a stale script
    // shape (op 0xAC) the lead still holds cannot resurface when control re-locks. Idle = 0 matches
    // C0/5667/569C ($1680 := 0).
    if (fm->f.vm && CtSceneActorCount(fm->f.vm) > 1) CtSceneSetActorAnim(fm->f.vm, fm->pObj, 0, 0);
  }
  // The sleeping player draws as his animated sprite (the toss anim AA 17); the blanket/headboard BG hides his body
  // through foreground priority (BG1/BG2 prio-1 tiles over OBJ-priority-2 sprites). No display override.
  const int leadSpr = fieldLeadSprite(fm);
  uint32_t al = 0; const uint8_t* an = CtAssetGet(&fm->assets, CT_ASSET_SPRITEANIM, (uint32_t)leadSpr, &al);
  int done = 0;
  int pma = (fm->f.vm && CtSceneActorCount(fm->f.vm) > 1) ? CtSceneActorMoveAnim(fm->f.vm, fm->pObj) : 0;
  int af = animTickActor(&fm->pPlay, an, al, am, ai, ail, alp, ast, agen, pmv, fm->prun, pma, pfa, &done);
  // The lead is drawn from $0F01,X, like every object: the drain's commit C0:CC17 writes the lead's $0F01,X as it
  // writes an NPC's. pPlay still runs: its `done` is the lead's anime-once completion. $FF = CAD9's "no frame yet".
  if (CtSceneFrameLegsOn() && fm->f.vm) {
    const uint8_t* m7 = CtSceneMem7E(fm->f.vm);
    if (m7[0x0F01 + fm->pObj * 2] != 0xFF) af = m7[0x0F01 + fm->pObj * 2];
  }
  // The lead's $0F01 after a battle. Only the drain changes $0F01,X afterwards (C0/CBDC commits a frame when the
  // lookup differs, C0/CC04 `CMP $0F01,X / BNE`), and the battle's epilogue writes it directly (C0/08CB, the
  // fight's last pose; seeded at the ack) with the anim timer zeroed (C0/08FA STZ $1601). So that pose stays until
  // the drain commits another frame, or the lead's own anim moves (the player-controlled walk, whose state pPlay owns).
  if (fm->pLeadHold) {
    int dr = fm->f.vm ? CtSceneMem7E(fm->f.vm)[0x0F01 + fm->pObj * 2] : fm->pLeadShown;
    if (fm->pLeadHoldAf < 0) fm->pLeadHoldAf = af;
    if (dr != fm->pLeadShown || af != fm->pLeadHoldAf) fm->pLeadHold = 0;
    else af = fm->pLeadShown;
  }
  fm->pLastAf = af;                                     // the selftest's player-anim signature
  if (done && fm->f.vm) CtSceneAnimFinished(fm->f.vm, fm->pObj);
  if (fm->f.vm && !fm->pLeadHold) CtSceneMem7E(fm->f.vm)[0x0F01 + fm->pObj * 2] = (uint8_t)af;   // the lead's $0F01,X mirror (see actor loop)
  if (dbg.pdbg)
    fprintf(stderr, "[p f%d] scr=%d am=%d ai=%d agen=%d pfa=%d af=%d ctlLocked=%d nSten=%d\n", fm->frameNo,
            fm->f.vm ? CtSceneActorScripted(fm->f.vm, fm->pObj) : -1, am, ai, agen, pfa, af, fm->ctlLocked, fm->nSten);
}

// The draw order's objects in the frame's motion record, before fieldOamDraw draws them from the OAM; and the order's own
// traces, CT_DRAWDBG and CT_PDBG. (An occluder -- $0F80's priority 0 / 1 -- shows only where a window is open.)
void fieldSpriteOwners(FieldMain* fm) {
  const uint8_t* w7 = CtSceneMem7E(fm->f.vm);
  for (int i = 0; i < fm->n; i++) {
    const int lead = fm->order[i] < 0, o = lead ? fm->pObj : fm->order[i];
    if (fm->sten[i] && !fm->winOn) continue;
    if (dbg.pdbg || dbg.drawDbg) {
      // The pair $0C00 / $0C01,X (top, bottom), as the object's template took it (move.c CtAnimShownPrio): a pair the mover
      // changed since is on the screen only from the next template. field_obj_priority_pair.md.
      uint8_t p0 = w7[FV_OBJ_PRIO + o * 2], p1 = w7[FV_OBJ_PRIO + 1 + o * 2];
      CtAnimShownPrio(o, &p0, &p1);
      const int tf = ((p0 >> 4) & 3) == 3, bf = ((p1 >> 4) & 3) == 3;
      if (lead) { if (dbg.pdbg) fprintf(stderr, "  player pos(%d,%d) footY=%d foottile=(%d,%d) tf=%d bf=%d\n",
                                        (int)fm->px, (int)fm->py, (int)fm->py, (int)fm->px / 16, (int)fm->py / 16, tf, bf); }
      else if (dbg.drawDbg) {
        int pl, sp, ax, ay, fa; CtSceneActor(fm->f.vm, o, &pl, &sp, &ax, &ay, &fa);
        const int pv = CtSceneActorPrio(fm->f.vm, o);
        int rstart = 0, rspan = 0, rphase = 0;               // op-0x88 palette rotation (the Telepod swirl)
        int rot = CtSceneActorPalRot(fm->f.vm, o, &rstart, &rspan, &rphase);
        int bstart = 0; uint16_t bbgr[16];                   // op-0x88 blob (the contour ring)
        int bn = CtSceneActorPalBlob(fm->f.vm, o, &bstart, bbgr);
        fprintf(stderr, "[draw f%d] obj%d spr=%d af=%d at(%d,%d) foot(%d,%d) prio=%02X mode=%02X topF=%d botF=%d layer=%d solid=%d rot=%d/%d/%d blob=%d@%d\n",
                fm->frameNo, o, sp, fm->actorAf[o], ax, ay, ax/16, ay/16, pv, CtSceneActorMode(fm->f.vm, o) & 0xFF, tf, bf, fieldPrioLayer(pv), CtSceneActorSolid(fm->f.vm, o), rstart, rspan, rphase, bn, bstart);
      }
    }
    if (fm->objsHeld) continue;                            // (the kept entries have theirs: fieldNmiObjs)
    if (lead) { g_motOwn = CtMotSprite(fm->mot, o, (int)fm->px, (int)fm->py); continue; }
    int pl, sp, ax, ay, fa; CtSceneActor(fm->f.vm, o, &pl, &sp, &ax, &ay, &fa);
    g_motOwn = CtMotSprite(fm->mot, o, ax, ay);
  }
}

// The sprites of this picture (g_fieldObjs): the field NMI that shows it ships the pass's OAM (C0/EB89 JSR C0/ECA3) and OBJ
// tiles (EB8C JSR C0/B1B2), except where a tilemap job takes that NMI ($46: C0/EAD1-EB6B end `BRL EC15`, past both, as past the
// CGRAM's C0/712E). That picture keeps the sprites the NMI before it shipped, and what the mods draw by the pass keeps its
// last place with them (objsHeld: fieldSpriteOwners; modObjsHeld: fieldWideObjsDraw, fieldTallObjsFill). After F9 the last places are
// another moment's, so the mods' are taken from the restored pass. field_caption_plane.md sec. 11.
void fieldNmiObjs(FieldMain* fm) {
  const uint8_t job = CtSceneMem7E(fm->f.vm)[FR_NMI_TILEMAP_JOB];
  const int kept = (unsigned)(fm->frameNo - fm->objsFrame) <= 1;   // (a fight, a menu: the frame before had no field picture)
  fm->objsHeld = fm->fieldNmi && kept && CtFieldNmiTilemapArm(job);
  fm->modObjsHeld = fm->objsHeld && !fm->objsRestored; fm->objsRestored = 0;
  fm->objsFrame = fm->frameNo;
  if (!fm->objsHeld) fieldObjsShip(fm->f.vm);
}
// The NMI that ends a location's load, C0/28A4 JSR C0/EC60: C0/0BE2 `STZ $46` left no job, so it ships the OAM and the tiles
// C0/B0E6 built and the page's colours, whatever the main loop's first pass asks for.
void fieldNmiObjsLoad(FieldMain* fm) {
  memcpy(g_fieldCgram, CtSceneMem7E(fm->f.vm) + 0x2200, sizeof g_fieldCgram);
  fieldFramePaletteFill(&g_framePalette, g_fieldCgram);
  fieldObjsShip(fm->f.vm);
  fm->objsFrame = fm->frameNo;
}

// CT_ACTDBG: the lead PC's own depth answer, printed only when it changes: his $0F80 byte, whether his priorities make him
// an occluder (0/1), whether a window is open, and whether he ended up on screen.
void fieldLeadPrioTrace(const FieldMain* fm, int pv, int occl, int vis) {
  static int lastPv = -1, lastOccl = -1, lastWin = -1, lastVis = -1;
  const int win = fm->winOn;
  if (pv == lastPv && occl == lastOccl && win == lastWin && vis == lastVis) return;
  fprintf(stderr, "[pcprio f%d] $0F80=%02X occl=%d win=%d vis=%d\n", fm->frameNo, pv & 0xFF, occl, win, vis);
  lastPv = pv; lastOccl = occl; lastWin = win; lastVis = vis;
}

// main()'s frame loop, the block under `while (SDL_PollEvent(&fm->e))`: moved out unchanged (D8).
void fieldPollEvents(FieldMain* fm) {
  while (SDL_PollEvent(&fm->e)) {
    hostCursorEvent(&fm->e);
    if (fm->e.type == SDL_QUIT) fm->running = 0;           // window X: quit only (never resolves a battle -- see battlePhase)
    else if (fm->e.type == SDL_CONTROLLERDEVICEADDED) fieldPadOpen();
    else if (fm->e.type == SDL_CONTROLLERDEVICEREMOVED) {
      if (g_pad && SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(g_pad)) == fm->e.cdevice.which) {
        SDL_GameControllerClose(g_pad); g_pad = NULL; g_padUsed = 0; fieldPadOpen(); } }
    else if (fm->e.type == SDL_CONTROLLERBUTTONDOWN) {
      if (!g_padUsed) { g_padUsed = 1; CtTouchPadReset(); }   // the controller in use: the touch pad hides
      if (fm->e.cbutton.button == CT_PAD_OPTIONS_BUTTON && CtOverlayAvailable()) { fm->optionsReq = 1; continue; }
      uint16_t pb = fieldPadButtonOf(fm->e.cbutton.button);   // the same edges a key gives (below)
      if (pb & PAD_A) { fm->talkPressed = 1; fm->nmType = 1; }
      if (pb & PAD_UP) fm->upPressed = 1;
      if (pb & PAD_DOWN) fm->downPressed = 1;
      if (pb & PAD_LEFT) fm->leftPressed = 1;
      if (pb & PAD_RIGHT) fm->rightPressed = 1;
      if (pb & PAD_ST) fm->nmOk = 1;
      if (pb & PAD_B) fm->nmDel = 1;
    }
    else if (fm->e.type == SDL_FINGERDOWN || fm->e.type == SDL_FINGERMOTION || fm->e.type == SDL_FINGERUP) {
      // the virtual gamepad's fingers (its buttons' edges are made below, like the stick's); its MENU button = F1.
      // A touch brings it back after a controller hid it.
      if (fm->e.type == SDL_FINGERDOWN && g_padUsed && g_hostInteractive && CtTouchPadEnabled(0)) { g_padUsed = 0; g_touchOn = 1; }
      if (g_touchOn && (CtTouchPadEvent(&fm->e) & CT_TOUCH_MENU) && CtOverlayAvailable()) fm->optionsReq = 1;
    }
  #ifdef __ANDROID__
    else if (fm->e.type == SDL_APP_WILLENTERBACKGROUND) CtTouchPadReset();   // the fingers' ups are not seen there
    else if (fm->e.type == SDL_APP_DIDENTERFOREGROUND) CtHostPaceReanchor();   // no catch-up after a pause
  #endif
    else if (fm->e.type == SDL_KEYDOWN && !fm->e.key.repeat) {   // !repeat: a held key auto-repeats SDL_KEYDOWN; these
      // are edge flags (talk/nav/name/F8), so only the fresh press counts (ROM $00F6 edge-detect). Held
      // movement reads SDL_GetKeyboardState (level), not these events.
      int k = fm->e.key.keysym.sym;
      if (k == SDLK_F1 && CtOverlayAvailable()) { fm->optionsReq = 1; continue; }
  #ifdef __ANDROID__
      if (k == SDLK_AC_BACK && CtOverlayAvailable()) { fm->optionsReq = 1; continue; }   // the Back button: the options
  #endif
      uint16_t pb = fieldKeyPadOf(fm->e.key.keysym.scancode);  // the pad buttons this key is bound to (settings.h)
      if (k == SDLK_ESCAPE) fm->running = 0;
      if (pb & PAD_A) fm->talkPressed = 1;
      if (pb & PAD_UP) fm->upPressed = 1;
      if (pb & PAD_DOWN) fm->downPressed = 1;
      if (pb & PAD_LEFT) fm->leftPressed = 1;
      if (pb & PAD_RIGHT) fm->rightPressed = 1;
      if (k == SDLK_F8) fm->battleEndReq = 1;                 // consumed only while battlePhase (below)
      if (pb & PAD_A) fm->nmType = 1;                         // A: type the highlighted key
      if (pb & PAD_ST) fm->nmOk = 1;                          // Start: confirm the name
      if (pb & PAD_B) fm->nmDel = 1;                          // B: backspace
    }
  }
}


// main()'s frame loop, the block under `if (fm->decSt == 2)`: moved out unchanged (D8).
void fieldDecisionFrame(FieldMain* fm) {
  // The cursor is live ($0162 == 2): CtSceneDecisionInput below takes this press as the confirm
  // (C0/1AF9 `LDA #03 / STA $62`) and state 7 closes on it (C0/20A0 -> 2058 -> 2081). Nothing else may
  // act on it: state 7 never reaches the $0134 reader at 20A5, and C0/1927 returns before the probes.
}

// main()'s frame loop, the block under `if (fm->walkPipe)`: moved out unchanged (D8).
void fieldWalkPipeFrame(FieldMain* fm) {
  // The harness's key for this frame, as one `H<mask>` token's frame: `first` is the token's first frame (the key
  // changed), which raises the edges a token start raises. Asked once per frame number; a frame number seen again
  // keeps its key and its `first`, as a token's frame does.
  static int wpLast = -1; static unsigned wpHm = 0; static int wpFirst = 0;
  if (fm->frameNo != wpLast) {
    char buf[64] = { 0 }; unsigned hm = 0; int fi = 0;
    printf("wk %d\n", fm->frameNo); fflush(stdout);
    // `P <addr> <hex bytes>` lines first: the harness writes the field's WRAM (a flat $7E/$7F address) before the key.
    // `S <path>`: the debug snapshot F5 writes (the scene + `<path>.apu`, the SPC), for `--loadstate`.
    while (fgets(buf, sizeof buf, stdin) && (buf[0] == 'P' || buf[0] == 'S')) {
      if (buf[0] == 'S') {
        char sp[48] = { 0 }; double plr[4] = { fm->px, fm->py, (double)fm->pz, (double)fm->pfac };
        if (sscanf(buf + 1, "%47s", sp) == 1 && fm->f.vm) {
          int ok = fieldStateSave(fm->f.vm, sp, plr);
          if (ok && g_fieldAudio) { char na[64]; snprintf(na, sizeof na, "%s.apu", sp); CtAudioSaveState(g_fieldAudio, na); }
          fprintf(stderr, "[walkpipe] f%d snapshot %s: %s\n", fm->frameNo, sp, ok ? "ok" : "FAIL");
        }
        buf[0] = 0; continue;
      }
      unsigned a = 0; char hx[48] = { 0 };
      if (sscanf(buf + 1, "%x %47s", &a, hx) == 2 && fm->f.vm) {
        uint8_t* w7 = CtWramSys(fieldWram());
        for (int k = 0; hx[2 * k] && hx[2 * k + 1] && a + (unsigned)k < 0x20000; k++) {
          unsigned v = 0; sscanf(hx + 2 * k, "%2x", &v); w7[a + (unsigned)k] = (uint8_t)v;
        }
      }
      buf[0] = 0;
    }
    if (buf[0] == 'E') { if (g_wsEndAt < 0) g_wsEndAt = fm->frameNo; }   // `E`: the keys are spent (CT_DUMPWRAM_AT=end)
    else if (buf[0]) sscanf(buf, "%x %d", &hm, &fi);
    wpLast = fm->frameNo; wpHm = hm; wpFirst = fi;
  }
  unsigned hm = wpHm; int first = wpFirst;
  if (hm) {
    fm->wsMask = (uint16_t)hm;
    if (hm & 0x080) fm->wsDx = 1; else if (hm & 0x040) fm->wsDx = -1;
    if (hm & 0x020) fm->wsDy = 1; else if (hm & 0x010) fm->wsDy = -1;
    if (first) { if (hm & 0x010) fm->upPressed = 1;   if (hm & 0x020) fm->downPressed = 1;
                 if (hm & 0x040) fm->leftPressed = 1; if (hm & 0x080) fm->rightPressed = 1; }
    if (hm & 0x100) { fm->wsAHeld = 1; if (first) fm->talkPressed = 1; }
    if (first && (hm & 0x001)) fm->wsB = 1;
    if (first && (hm & 0x008)) fm->wsStart = 1;
    if (first && (hm & 0x200)) fm->wsMenu = 1;
  }
}

// main()'s frame loop, the block under `} else if (fm->battlePhase && fm->f.sd)`: moved out unchanged (D8).
void fieldBattleNmiFrame(FieldMain* fm) {
  // The battle's frames: the arena is the field's BG drawn with the CGRAM the battle's NMI uploaded (CD/08B4 JSL
  // C1/0009 -> CF/E3C0, the whole live page: liveHost.fxCgram), the colours its sprites are drawn with. Every record
  // FD/E39C runs writes the page word by word (src/objslot.c), so a fade over CGRAM $10-$1F (CD/0E61's `50 10 10`
  // after the Frog Squash / the Ice Sword) lights only those colours from black, as on the cartridge.
  fm->bgDirty |= CtFieldSceneSetCgram(fm->f.sd, fm->liveHost.fxCgram);
  // ...and the characters and the tilemap a program's background swap ships (D1/ECF3, battle_effects.c battleBgSwapFrame).
  { int vw, bn; const uint8_t* bb;
    while (CtBattleBgDmaTake(&vw, &bb, &bn)) {
      for (int i = 0; i < bn / 2; i++) {
        int a = (vw + i) & 0x7FFF;
        g_fieldVram[a] = (uint16_t)(bb[2 * i] | (bb[2 * i + 1] << 8));
        if (a >= 0x6000 && a < 0x7800) g_ringKnown[a - 0x6000] = 1;
      }
      fieldLowKnown(vw, bn / 2, 1);
      if (vw >= 0x6000) fm->bgDirty = 1; else fm->bgDirty |= CtFieldSceneTileDma(fm->f.sd, vw, bb, bn);
      if (vw < 0x6000 && fm->liveHost.mem) CtFieldSceneTileEra(fm->f.sd, vw, bn, fm->liveHost.mem[BR_BG_SWAP_RUNNING_ID]);
    } }
  // ...with the field's tiles still animating: the battle's IRQ D1/FE97 runs FD/E022 on an odd $7C
  // (fieldBattleIrqTiles). Except on the module's tick 1 under the infinitely fast CPU: that frame is still the field's
  // (C0/1895-18A4; battle.c battleNmiTail), and C0:18A4's $0153 flip lands before line 211, so the field's IRQ steps
  // the tiles (C0/ECDB `LDA $0153 / AND #01 / BNE` -> C0/ED08 JSL FD/FFFD).
  if (!dbg.noAnim) {
    { static int tr = -1; if (tr < 0) tr = getenv("CT_TILEANIMTRACE") ? 1 : 0;
      if (tr && fm->liveHost.frames <= 3) printf("tileanim battle f%d tick %d $0153=%02X $7C=%02X ifast=%d\n", fm->frameNo, fm->liveHost.frames,
                                             CtSceneMem7E(fm->f.vm)[0x0153], CtSceneMem7E(fm->f.vm)[0x007C], fieldRuleIfast()); }
    // ...and the frame the fight is called in (the module's tick 0: op D8 ran in this frame's VM pass) is the field's
    // whole: its C0/00C7 flip, its NMI and its IRQ. The step's tiles are DMA'd on line 211 and are on the screen in the
    // next frame (battle_picture_lags.md): the DMAs of the frame before reach the scene now, this frame's are held
    // (fieldTileDmaHoldCb).
    fm->bgDirty |= fieldTileDmaFlush(fm->f.sd);
    g_bTileHold = 1;
    if (fm->liveHost.frames == 0 || (fieldRuleIfast() && fm->liveHost.frames == 1))
      fieldIrqTiles(fm->f.sd, CtSceneMem7E(fm->f.vm), fm->frameNo);
    else fieldBattleIrqTiles(fm->f.sd, CtSceneMem7E(fm->f.vm), fm->frameNo);
    g_bTileHold = 0;
  }
  // ...and with the battle's colour math, not the map header's: CGWSEL/CGADSUB from the shadow block the battle's NMI
  // ships ($BE95, D1/E7BB: HDMA channel 3), TM/TS from channel 4 ($BE8D, D1/E7AF's commit of $BE89) and BG3's tilemap
  // from channel 0 ($BC85) -- only once that NMI has shipped them. BG3 on an effect's tilemap ($7C00 on:
  // battleFxBg3PixelP's window) is the compositor's, so the bake leaves it out. battle_actionfx.md.
  if (fm->liveHost.frames > 0 && !CtBattleTailHdma()) { const uint8_t* bm = CtSceneMem7E(fm->f.vm);
    int fxBg3 = ((bm[BR_BGSC_SHADOW + 2] & 0xFC) << 8) >= 0x7C00;
    int tm = bm[BR_PPU_HDMA_TM] & (fxBg3 ? 0x13 : 0x17), ts = bm[BR_PPU_HDMA_TM + 1] & (fxBg3 ? 0x13 : 0x17);   // (OBJ, bit 4: CtFieldSceneMainScreen)
    fm->bgDirty |= CtFieldSceneSetScreen(fm->f.sd, 1, bm[BR_PPU_HDMA_CGWSEL], bm[BR_PPU_HDMA_CGWSEL + 1], tm, ts); }
  // ...and in the exit tail's HDMA frames from the FIELD's channels -- CGWSEL alone stays the fight's, no channel of theirs
  // writes it; on its frames without HDMA the registers hold (CtBattleTailFrame). battle_boot.md, "The tail's picture".
  else if (CtBattleTailHdma() == 1) { const uint8_t* bm = CtSceneMem7E(fm->f.vm); const uint8_t* b7 = bm + 0x10000; uint8_t fx[3];
    const int m3 = ((b7[B7_FIELD_HDMA_BGSC + 2] & 0xFC) << 8) >= 0x7C00 ? 0x13 : 0x17;   // (channel 0's BG3SC)
    const int math = (bm[FR_HDMAEN_SHADOW] & 0x40) ? fieldShippedMath(bm, fx) : bm[BR_PPU_HDMA_CGWSEL + 1];
    fm->bgDirty |= CtFieldSceneSetScreen(fm->f.sd, 1, bm[BR_PPU_HDMA_CGWSEL], math, b7[B7_FIELD_HDMA_TM] & m3, b7[B7_FIELD_HDMA_TM + 1] & m3); }
}

// main()'s frame loop, the block under `if (fm->fieldNmi)`: moved out unchanged (D8).
void fieldNmiFrame(FieldMain* fm) {
  uint8_t* bw = CtSceneMem7E(fm->f.vm);
  // (on a frame whose main thread flipped $0153 after line 211 -- the return chain's heavy segments -- the IRQ read the
  //  value before the flip: fieldIrqPreFlip, set at the battle's ack)
  if (fm->fieldIrqPreFlip) bw[FR_HDMA_BUILD_FLAGS] ^= 0x01;
  // The line-211 IRQ is the NMI's to arm (C0/EA70, on every field NMI) and a location load runs with both off
  // (C0/00F4): none fires on a frame of the load, the commit's included, nor on the first frame after it, whose vblank
  // has armed none yet. field_bg_anim.md.
  const int irqLoad = (fm->fade == 3) || fm->fieldIrqCommit;
  { static int tr = -1; if (tr < 0) tr = getenv("CT_TILEANIMTRACE") ? 1 : 0;
    if (tr && (irqLoad || fm->fieldIrqLoadWas))
      printf("tileanim irq off f%d (load %d, the frame before %d) $0153=%02X\n", fm->frameNo, irqLoad, fm->fieldIrqLoadWas, bw[FR_HDMA_BUILD_FLAGS]);
    if (tr && getenv("CT_TILEANIMTRACE")[0] == '2')
      printf("tileanim irq f%d fade %d bri %d pend %d $0100=%02X%02X $0112=%02X%02X $0117=%02X $010F=%02X $0153=%02X\n", fm->frameNo, fm->fade,
             (int)fm->fadeBri, fm->pendKind, bw[MR_FIELD_LOCATION + 1], bw[MR_FIELD_LOCATION], bw[FR_DEST_LOCATION + 1], bw[FR_DEST_LOCATION], bw[FR_TRANSFER_REQ], bw[FR_IRQ_SERVICE_OFF], bw[FR_HDMA_BUILD_FLAGS]); }
  // (Not while a $C3 program or the warp owns the machine: the field's C0/ECCC never runs there. C0/260E's waits before
  // entry 5's JML are the field's frames. The jump's own frame (ffPro 2: C0/3FD3's C0/0B4E and the JML land before line
  // 211) and a stage's reboot frame (`JML $C0:0000` -> C0/005D's C0/0B4E) have none either. field_bg_anim.md.)
  const int irqStage = (fm->seqOpen > 0 && fm->e5TickFrame != fm->frameNo) || fm->gwPhase == 3 || fm->ffPro == 2 || fm->stageExit;
  if (!dbg.noAnim && !irqLoad && !fm->fieldIrqLoadWas && !irqStage)
    fm->bgDirty |= fieldIrqTiles(fm->f.sd, bw, fm->frameNo);                  // C0/ECDB-ED08: the IRQ's `LDA $0153 / AND #01 / BNE`
  else if (dbg.noAnim && !irqLoad && !fm->fieldIrqLoadWas && !(bw[FR_IRQ_SERVICE_OFF] & 0x80) && !(bw[FR_HDMA_BUILD_FLAGS] & 0x01))
    fm->bgDirty |= fieldIrqMapJobs(fm->f.sd, bw);                         // (CT_NOANIM stills the tiles, not the doors)
  if (fm->fieldIrqPreFlip) bw[FR_HDMA_BUILD_FLAGS] ^= 0x01;
  fm->bgDirty |= CtFieldSceneSetCgram(fm->f.sd, g_fieldCgram);
  fm->bgDirty |= fieldTileDmaFlush(fm->f.sd);                           // (a fight's last step, if the fight ended on it)
}
