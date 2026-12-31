// field_flow.c - field.c main()'s frame-loop blocks for the field's flow: the X press that opens the menu, a text box's
// open, the wide latch, a resume's end, the door, the move, the transfer consumer, the fades, a $C3 sequence's steps and
// the menu phase. Moved out of field.c unchanged (docs/ROADMAP.md D8).
#include "seq_ram.h"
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
#include "draw_list.h"   // CtFieldDrawn, what the ROM draws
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
#include "field_hd.h"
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
#include "field_frames.h"
#include "field_wide_scenes.h"
#include "field_wide_rooms.h"
#include "field_sound.h"
#include "field_state.h"
#include "field_ram.h"
#include "field_nmi.h"
#include "battle_ram.h"
#include "menu_ram.h"
#include "world_ram.h"

// main()'s frame loop: the field's pause, the head of C0/18D9 (disasm/notes/start_pause.md). A new Start in the RAW
// byte ($00F0 bit 0: Start has no entry in the button map) with $0111 = 0 and $011F != 0 halves the brightness and parks the main loop:
//   18E8 $1A = $19, $19 >>= 1 / 18F1 $0407 = FF / 18F4 JSR EC60 / a new Start? 190F : $19 = $1A >> 1, JSL FD/C2C1, STZ $53, 18F4
//   190F $19 = $1A / STZ $0407, and on into 1916 (the Party poll) and 1920 (the Menu one)
// Nothing else of the loop runs: no script, no mover, no fade, no animation, no roll; the NMI (the pad, the pages) and
// the SPC (no command is posted) go on. The paused frames are the held ones the menus' fades use (fieldHeld).
void fieldPauseInput(FieldMain* fm) {
  const uint8_t start = (uint8_t)(CtJoypadRawNew(fm->s7, CtJoypadPort(fm->padSerial)) & 0x01);   // $F0 as this frame's latch makes it
  if (fm->menuPhase == MENU_PHASE_PAUSE) {
    if (start) {                                             // C0/190F: the same pass goes on into the loop's other legs
      fm->s7[FR_INIDISP_SHADOW] = fm->s7[FR_PAUSE_BRIGHT_SAVE];
      fm->menuPhase = 0; fm->fieldHeld = fm->fieldHeldPre = 0;
      fm->pauseEnd = 1;                                      // C0/1913 STZ $0407: after the clock's tick of this frame (field.c)
      CtSceneSkipPadLatch(fm->f.vm);                         // (C0/0097 ran before the pause)
    } else {
      fm->s7[FR_INIDISP_SHADOW] = (uint8_t)(fm->s7[FR_PAUSE_BRIGHT_SAVE] >> 1);   // C0/18FF
      CtHdmaTableBuild(fm->s7);                              // C0/1904 JSL FD/C2C1
      fm->s7[FR_HDMA_BUILD_FLAGS] = 0;                       // C0/1908 STZ $53
      fieldWaitEC60(fm->s7);
    }
    CtSceneSyncBright(fm->f.vm);
    return;
  }
  if (!start || fm->menuPhase || !fm->f.vm || fm->inWorld || fm->battlePhase || fm->gameOver) return;
  if (fm->s7[FR_PAUSE_REFUSED] || !CtSceneExplore(fm->f.vm)) return;   // C0/18E0 / 18E4
  // C0/00A1 is its only call: the main loop, on a pass that reaches its head.
  const int xk = CtSceneXferFrame(fm->f.vm);
  if (CtSceneOffMainLoop(fm->f.vm) || CtSceneMainLoopParked(fm->f.vm) || (xk != CT_XF_NORMAL && xk != CT_XF_ENTER)
      || fm->fade == 3 || fm->inLoadFade || fm->loadFadeEntry || fm->coldResetHold || fm->battleReturnHold > 0 || fm->fieldHeld) return;
  CtMenuClockTick(fm->s7);                                   // this frame's NMI came before the store below
  CtJoypadLatchNew(fm->s7, CtJoypadPort(fm->padSerial));     // C0/0097-009F, ahead of the poll at the same head
  fm->s7[FR_PAUSE_BRIGHT_SAVE] = fm->s7[FR_INIDISP_SHADOW];
  fm->s7[FR_INIDISP_SHADOW] >>= 1;
  fm->s7[FR_PLAY_CLOCK_PAUSE] = 0xFF;
  CtSceneSyncBright(fm->f.vm);
  fieldWaitEC60(fm->s7);                                     // C0/18F4
  fm->menuPhase = MENU_PHASE_PAUSE; fm->fieldHeld = 1;
}

// main()'s frame loop: the open of the X menu. On the field the press itself (C0/1920, the decoded new press $F6: X, or
// the button Config's map gives the menu); on the overworld `$027C` = 5, which the lead's input frame stores (C2/35F3,
// owLeadSlotVisit), or the Epoch's C2/45BD, or the pterodactyl's C2/4EBE: C2/23CF reads it after the pass.
void fieldMenuOpenInput(FieldMain* fm) {
  {
    // $F6 as this frame's latch makes it of the pad (it runs further down the frame).
    const uint16_t port = CtJoypadPort(fm->padSerial);
    int xEdge = (CtJoypadNewWord(fm->s7, port) & CT_PAD_MENU) != 0;
    if (fm->selftest && fm->menuTest && fm->frameNo == 0) xEdge = 1;   // --menutest: scripted X press at f0 - the seeded
                                                           // gato capture's script E3-locks explore on its
                                                           // first VM visit, and the ROM polls the buttons
                                                           // (C0/00A1) before the VM pass (C0/00BF), so f0
                                                           // is the oracle's own open window
    int xFire = !fm->inWorld && xEdge;                         // C0/1920
    int modGate = fm->inWorld
        ? (fm->s7[MR_WORLD_LOOP_STATE] == 5 && !fm->owMainBusy)             // C2/23DB, once a post's JSL is back
        : (fm->f.vm && CtSceneExplore(fm->f.vm)                    // C0/192F: $011F != 0
           && fm->s7[FR_DECISION_STATE] == 0                               // $0162 == 0
           && fm->s7[0x110] == 0                               // $0110 == 0
           && !CtSceneOffMainLoop(fm->f.vm));                  // C0/00A1 runs only inside C0/0097's loop
    if (xEdge && fm->menuPhase == 0 && getenv("CT_MENUGATE"))  // trace: every X press and the gate's inputs
      printf("menugate-x: f%d ow=%d offloop=%d (seq=%d shell=%d name=%d) explore=%d $0162=%02X $0110=%02X fade=%d"
             " battle=%d -> %s\n",
             fm->frameNo, fm->inWorld, fm->f.vm ? CtSceneOffMainLoop(fm->f.vm) : -1, fm->f.vm ? CtSceneSequence(fm->f.vm) : -1,
             fm->f.vm ? CtSceneLoader(fm->f.vm) : -1, fm->f.vm ? CtSceneNaming(fm->f.vm) : -1, fm->f.vm ? CtSceneExplore(fm->f.vm) : -1,
             fm->s7[FR_DECISION_STATE], fm->s7[0x110], fm->fade, fm->battlePhase,
             (!fm->battlePhase && (xFire || fm->inWorld) && !fm->gameOver && fm->menuFb && modGate && !fm->fade && !fm->pendKind) ? "OPEN" : "refused");
    if (fm->menuPhase == 0 && !fm->battlePhase && (xFire || fm->inWorld) && !fm->gameOver && fm->menuFb && modGate
        && !fm->fade && !fm->pendKind) {                           // engine transfer boundary (see above)
      fm->menuPhase = 1; fm->menuT = fm->inWorld ? 1 : fieldMenuFadeT0(fm->menuTest ? NULL : fm->f.vm, 0);
      if (fm->inWorld) CtWorldSpawnVm(fm->s7, 0xC2, 0x2EC1);   // C2/2522-2527, after the pass that stored the 5
      fm->menuSaveHoverPanel = -1;
      // C2/99D9 `LDA $0D88 / BNE`: the Config's cursor memory ($0D88, bit 5 of the packed $2990 as C2/9350 packs it;
      // C2/8133 unpacks it at C+15, but the ribbon's option already sets the builder's yields at the switch). Off,
      // $0411 / $0412 / $0413 / $041A are zeroed and the ribbon opens on Equip; on, they stand.
      int curMem = (fm->s7[BR_CONFIG_ATB] >> 5) & 1;
      if (!curMem) { fm->s7[MR_RIBBON_OPTION] = fm->s7[MR_EQUIP_MEMBER_ROW] = fm->s7[MR_EQUIP_MEMBER_SCROLL] = fm->s7[MR_TECH_MEMBER_SCROLL] = 0; }
      fm->menuOpt = fm->s7[MR_RIBBON_OPTION] < 6 ? fm->s7[MR_RIBBON_OPTION] : 0;           // ribbon opens on $0411 (Equip/Status unless remembered)
      { const char* mo = getenv("CT_MENUOPT"); if (mo) fm->menuOpt = atoi(mo); }   // test only: force the initial option
      fm->menuScreen = 0;                                      // ...on the ribbon (C2/8076: mode-1 $0067=0)
      fm->menuStatSlot = fm->menuStat0412 = fm->menuStatDimSlot = 0;   // (the member cursor: menuRibbonMembers, at S0)
      if (!fm->inWorld) {                                  // (the overworld never writes $0407: its play clock keeps
                                                           //  ticking across the whole menu)
        // The frame's own tick first: C2/85AE runs in the NMI at this frame's head (the field's call below stands for
        // it), and C0/1946 is the main loop's, after it, so the play clock ($0400) ticks once more before $0407 stops it.
        if (!fm->battlePhase && fm->f.vm && !fm->coldResetHold && fm->seqOpen <= 0 && fm->gwPhase != 3 && !fm->loadFadeEntry)
          CtMenuClockTick(fm->s7);   // (a stage's exit frame has no X press)
        fm->s7[FR_PLAY_CLOCK_PAUSE] = 0xFF;                                  // C0/1946: pause mailbox (halts the play clock)
        memcpy(fm->menuFb, fm->fb, (size_t)CAMW * CAMH * 3);       // freeze the field frame: the entry fade C0/193E
                                                           // is a synchronous EC60 loop (the field is halted).
                                                           // The overworld fade is not synchronous: its 17 frames
                                                           // (C2/252F `LDX #0011 / JSR C2/0454`) run the object array
                                                           // live, so that path keeps rendering the world.
        CtJoypadLatchNew(fm->s7, port);                    // C0/0097-009F, ahead of the poll at the same head
        if (fm->menuTest) mtSnapshot(fm->f.vm, fm->px, fm->py, fm->pz, fm->pfac, &fm->mtPre);
      }
    }
  }
}

// main()'s frame loop: a newly opened box: its string, layout and window position. Moved out unchanged (D8).
void fieldTextboxOpenFrame(FieldMain* fm) {
  if (fm->tbActive) {
    if (fm->tbIndex != fm->tbLastIdx || fm->tbTable != fm->tbLastTbl) {
      fm->tbStrLen = 0;
      fm->tbStr = (fm->tbTable >= 0) ? CtAssetString(&fm->assets, CT_ASSET_DIALOGUE, (uint32_t)fm->tbTable, fm->tbIndex, &fm->tbStrLen) : NULL;
      if (fm->chestBox) { fm->tbStr = g_chestMsg; fm->tbStrLen = g_chestMsgLen; }   // $DE:FF00 entry, already decoded
      static char tbConvBuf[4096];
      if (fm->tbStr) { fm->tbStrLen = tbConvert(fm->tbStr, fm->tbStrLen, tbConvBuf, sizeof tbConvBuf); fm->tbStr = tbConvBuf; }
      // Substitute the character-name variables before layout: the dialogue carries name
      // markers ('\x01'+code, see assets/text.py) for the control codes 0x13-0x20; expand
      // them to the records at $7E:2C23 (party codes 0x1B-0x1D read the active party), as the
      // ROM's text decoder does at render time.
      static char tbNameBuf[4096];
      if (fm->tbStr) { fm->tbStrLen = CtResolveNames(tbConvBuf, fm->tbStrLen, tbNameBuf, sizeof tbNameBuf, fm->f.vm); fm->tbStr = tbNameBuf; }
      fm->tbNPause = 0; fm->tbPauseNext = 0; fm->tbAutoEnd = 0;
      if (fm->tbStr) fm->tbStrLen = tbStripPauses(tbNameBuf, fm->tbStrLen, fm->tbPausePos, fm->tbPauseArg, &fm->tbNPause, &fm->tbAutoEnd);
      if (fm->tbStr && dbg.tbText) { fprintf(stderr, "[tbtext] '%.*s'\n", fm->tbStrLen, fm->tbStr); }  // probe: resolved box text
      // a decision box pages only at a page code (the prompt pages, then the options page with the
      // cursor); plain text lays out as lines, four to a window
      fm->tbNL = (fm->tbStr) ? layoutLines(fm->font, fm->tbStr, fm->tbStrLen, fm->tbLS, fm->tbLB, 160) : 1;  // always: the
      fm->tbLS[0] = 0; fm->tbLB[0] = 0;                     // choice may demote to plain text later
      fm->tbN = 1; fm->tbPageStart[0] = 0;            // page model: always seeded (plain text
                                              // reads tbPageStart[0] too)
      if (fm->isChoice && fm->tbStr && choiceOptions(fm->tbStr, 0, fm->tbStrLen) > 0) {
        for (int i = 0; i < fm->tbStrLen && fm->tbN < 40; i++) if (TB_PGBRK(fm->tbStr[i])) fm->tbPageStart[fm->tbN++] = i + 1;
      } else fm->isChoice = 0;
      // Every box ramps open, the first one included: $0127 is 0 after a location load and C0/1FF8 ramps
      // every box (headless runs too).
      fm->tbPage = 0; fm->tbLine = 0; fm->tbAdv = 0; fm->tbReveal = 0; fm->tbLineStepDue = 0; fm->tbBreakAt = -1;
      fm->tbPageFollowed = 0; fm->tbBufPos = -1; fm->tbBufN = 0;
      for (int k = 0; k < 4; k++) { fm->tbSlotPos[k] = -1; fm->tbSlotN[k] = 0; }   // the open ramp blanks all four (1FB4/1FC0)
      if (fm->f.vm && fm->tbStr) { const uint8_t* sx = CtSceneMem7E(fm->f.vm);
        if (sx && sx[0x0129] == 7) {                 // a seed taken while the box waits: its VRAM holds the whole window
          int pos = fm->isChoice ? fm->tbPageStart[0] : 0;
          for (int k = 0; k < 4 && pos <= fm->tbStrLen; k++) {
            int e = pos, nv = 0;
            while (e < fm->tbStrLen && fm->tbStr[e] != '\n' && !TB_PGBRK(fm->tbStr[e])) { if (fm->tbStr[e] != TB_IND) nv++; e++; }
            fm->tbSlotPos[k] = pos; fm->tbSlotN[k] = nv;
            if (e >= fm->tbStrLen || TB_PGBRK(fm->tbStr[e])) break;
            pos = e + 1;
          } } }
      // A box laid out while the machine is already in state 7 (a WRAM seed, an F5/F9 restore mid-box)
      // skipped the typewriter and so CtSceneTextboxRevealDone, the one writer of $0215 once the window
      // is open. A stale 00 there would arm a decision's cursor on page 0, so recompute it from the page
      // model as the reveal's end would: non-zero while a page still follows.
      if (fm->f.vm) { uint8_t* px = CtSceneMem7E(fm->f.vm);
                  if (px && px[MR_FIELD_TEXTBOX_STATE] == 7) px[BR_MSG_ENGINE_ANSWER] = (uint8_t)((fm->tbN > 1) ? 0x0B : 0x00); }
      fm->choiceSel = fm->selftest ? fm->chooseSel : 0; fm->tbLastIdx = fm->tbIndex; fm->tbLastTbl = fm->tbTable;
      int tbOp = fm->chestBox ? 0xBB : CtSceneTextboxOp(fm->f.vm);   // a treasure box is always auto
      // Auto (0xBB/0xC0) keys on the speaker's screen Y, threshold 128 (C0/1FCD: bit 7 of
      // $0A80,speaker; >= 128 means the speaker is in the bottom half -> box at the top).
      int spkObj = fm->chestBox ? -1 : CtSceneTextboxObj(fm->f.vm);  // ...keyed on the player's own screen half
      int spkSy = (int)fm->py - fm->lastCamY;              // fallback: the player
      if (spkObj >= 0) {
        int pl, sp, ax, ay, fa;
        CtSceneActor(fm->f.vm, spkObj, &pl, &sp, &ax, &ay, &fa);
        if (pl) spkSy = ay - fm->lastCamY;
      }
      fm->tbTop = (tbOp == 0xC1 || tbOp == 0xC3) ? TB_TOPY
            : (tbOp == 0xC2 || tbOp == 0xC4) ? TB_BOTY
            : (((spkSy & 0xFF) >= 128) ? TB_TOPY : TB_BOTY);
    } else if (fm->isChoice && !(fm->tbStr && choiceOptions(fm->tbStr, 0, fm->tbStrLen) > 0)) fm->isChoice = 0;  // length-3 op but plain text
  } else fm->tbLastIdx = -1;
}

// main()'s frame loop: the widescreen's off-view anim latch (C0/A902). Moved out unchanged (D8).
static CtFrameSheetObjs g_sideObjs;      // the objects the sides draw this frame
static CtFrameSheetObjs g_sideShown;     // ...and those the picture shows (fieldWideObjsPlace)
static uint64_t g_sideFront, g_sideFrontShown;   // ...bit o: object o is painted after the ROM's own sprites (sideObjFront)
// The colours of an object the mods draw past the ROM's window: its OBJ palette row ($0F81,X), which a script may have
// recoloured (op 0x88) and which holds what its sheet does not (C2/8358's weapon colours). The ROM frees the row as the
// latch falls (C0/734C: another object may take it, a fight or a menu write over it) and gives the object its own colours
// again as it rises (C0/7170), both past its picture's edge; here the object is still seen, so its picture keeps the row it
// last had (ROW) until it is out of all that the mods draw. It comes back in its sheet's colours, those the ROM will give it.
// Where a script gives out the rows itself (op 0x33: $0154 bit 7, and C0/7170 and C0/734C do nothing), an object's row is its own
// near and far.
// One whose script's own loop recolours it at every pass (fieldWideSceneTint) has that op's colours, near and far (TINTED).
enum { TINTED = 1, ROW };
static struct { int have, spr, wait, level;               // level: the one a TINTED `row` is made at
                int slot;                                 // the OBJ row the ROM last gave it + 1 (0: none since it was out of sight)
                int loop, ramp, rampRow; uint8_t row[32]; } g_objRow[64];   // loop: its picture has the loop's colours
static uint8_t g_objRowRecs[8 * 12];                      // op 0x88's records as the last frame left them
static void objRowsReset(void) { memset(g_objRow, 0, sizeof g_objRow); memset(g_objRowRecs, 0, sizeof g_objRowRecs); }
void fieldWideReset(void) { fieldWideScenesReset(); objRowsReset(); }
// The row the ROM would give object o if it latched now (C0/7170, by its class: a party place's own, C0/7199; else one of the
// five, C0/721C, or of 1-3 for the classes 5 and 6, C0/72B4, that it shares by its palette, or the first free one); -1: none.
static int objRowNext(const uint8_t* w, int o) {
  const int cls = w[FV_OBJ_STATE + o * 2], few = cls == 5 || cls == 6, lo = few ? 1 : 0, end = few ? 4 : 5;
  if (cls < 3) return 5 + cls;
  int first = -1;
  for (int r = end - 1; r >= lo; r--) if (w[FR_OBJPAL_SLOT_OWNER + r] & 0x80) first = r;
  for (int r = lo; r < end; r++) {
    const int own = w[FR_OBJPAL_SLOT_OWNER + r];
    if (!(own & 0x80) && !memcmp(w + FV_OBJ_PAL_OFFSET + own, w + FV_OBJ_PAL_OFFSET + o * 2, 2)) return r;
  }
  return first;
}
// The ramp a loop's op leaves on the object's row `slot` (operand 3's two ends differ): .ramp the level (0-FF) last written
// there, .rampRow the row + 1. The loop arms a record at every pass on the row the object has then (C0/4970, the first free of
// the first eight, C0/4B2C; the object keeps no reference to it: known by its operands), and the next one while the last still
// runs: the row has what the last one to tick wrote (FD/E82C, in the records' order), or its own colours, level 0, where a fall
// ran out (FD/E8AC).
static void objRowRamp(const uint8_t* w, int o, const uint8_t* op, int slot) {
  for (int k = 0; k < 8; k++) {
    const uint8_t *was = g_objRowRecs + k * 12, *r = w + BR_OBJSLOT_REC + k * 12;
    if (was[0] != (op[1] & 0xF0) || was[2] != (op[2] & 15) || was[5] != op[4] || was[6] != (op[1] & 15)) continue;
    if (r[7] == was[7] && r[0]) continue;                              // (not this frame)
    const int row = was[1] >> 4 & 7;
    if (row != slot && g_objRow[o].rampRow == slot + 1) continue;      // (one on the row it had before still runs)
    g_objRow[o].ramp = r[7] == was[7] ? 0 : r[7]; g_objRow[o].rampRow = row + 1;
  }
}
static int objRowTinted(FieldMain* fm, const uint8_t* op, int spr, int level, uint8_t* row) {
  static uint8_t page[BR_CGRAM_LIVE + 0x200], idx[CT_SPR_W * CT_SPR_H]; uint8_t pal[48]; uint32_t sl = 0;
  uint8_t *base = page + BR_CGRAM_BASE + 0x100, *live = page + BR_CGRAM_LIVE + 0x100;   // the OBJ row 0 of both pages
  const uint8_t* sb = spr >= 0 ? CtAssetGet(&fm->assets, CT_ASSET_SPRITE, (uint32_t)spr, &sl) : NULL;
  if (!sb || !CtComposeSprite(sb, sl, 0, idx, pal)) return 0;
  for (int k = 0; k < 16; k++) {
    const int c = (pal[k * 3] >> 3) | (pal[k * 3 + 1] >> 3) << 5 | (pal[k * 3 + 2] >> 3) << 10;
    base[k * 2] = live[k * 2] = (uint8_t)c; base[k * 2 + 1] = live[k * 2 + 1] = (uint8_t)(c >> 8);
  }
  const uint8_t rec[9] = { op[1] & 0xF0, 0x80 | op[2] >> 4, op[2] & 15, 8, 0, 1, op[1] & 15, (uint8_t)level, (uint8_t)level };
  memcpy(page + BR_OBJSLOT_REC, rec, sizeof rec);                          // the record C0/4970 arms, standing at the level
  CtObjSlotIo io = { page }; CtObjSlotService(&io);                      // FD/E39C
  memcpy(row, live, 32);
  return 1;
}
static void objRowsStep(FieldMain* fm) {
  const uint8_t* w = CtSceneMem7E(fm->f.vm);
  const int H = hostPicH(), up = H > CAMH ? fieldTallViewYOf(fm, H) : 0, down = H > CAMH ? H - CAMH - up : 0;   // (the extra lines)
  const int script = w[FR_SCRIPT_REQUEST_FLAGS] & 0x80;
  int put = 0;
  for (int o = 0; o < fm->nact && o < 64; o++) {
    int pl, sp, ax, ay, fa; CtSceneActor(fm->f.vm, o, &pl, &sp, &ax, &ay, &fa);
    if (sp != g_objRow[o].spr) { g_objRow[o].spr = sp; g_objRow[o].have = g_objRow[o].slot = 0; }   // (another sprite loaded into it)
    const int latched = w[FV_OBJ_ACTIVE + o * 2] >> 7, slot = (w[FV_OBJ_PALETTE + o * 2] >> 1) & 7;
    const int sx = ax - fm->camx, sy = ay - fm->camy;
    const int inView = sx > fm->wideX - 24 && sx < fm->wideX + CAMW + 24 && sy >= 0 && sy < CAMH + CT_SPR_H;
    const int gone = sx < -56 || sx >= fm->wideW + 56 || sy < -up - 24 || sy >= CAMH + (down ? down + CT_SPR_H : 64) + 8;
    const int seen = sx > -24 && sx < fm->wideW + 24 && sy >= -up && sy < CAMH + down + CT_SPR_H;   // (its sprite may reach the picture)
    if (gone && !fieldWideScenePic(o)) g_objRow[o].have = g_objRow[o].slot = 0;   // (past all that the sides, fieldWideLatchFrame, and the extra lines,
    const uint8_t* op = fieldWideSceneTint(fm->f.loc, o);       //  fieldTallObjsFill, draw)
    if (latched || script) g_objRow[o].slot = slot + 1;
    int level = 0, loop = 0;
    if (op && op[3] >> 4 == (op[3] & 15)) { level = (op[3] & 15) * 0x11; loop = 1; }
    else if (op) {
      // A ramp is the object's as it latches if it is on the row the ROM gives it: another one has the sheet's colours until the
      // op comes round (0BF's stone: a sparkle one row lower latches first). In sight, its picture goes from one to the other
      // where they are the same, at level 0 (once the ramp is known: not after a load, F9 or the option turned on).
      const int known = g_objRow[o].rampRow;
      objRowRamp(w, o, op, slot);
      level = g_objRow[o].ramp;
      loop = g_objRow[o].rampRow && g_objRow[o].rampRow == (latched ? slot : objRowNext(w, o)) + 1;
      if (!latched && seen && level && known) loop = g_objRow[o].loop;
    }
    g_objRow[o].loop = loop;
    if (!loop) { if (g_objRow[o].have == TINTED) g_objRow[o].have = 0; }
    else if ((g_objRow[o].have != TINTED || g_objRow[o].level != level) && objRowTinted(fm, op, sp, level, g_objRow[o].row)) {
      g_objRow[o].have = TINTED; g_objRow[o].level = level;
    }
    if (g_objRow[o].have == TINTED) {
      // As it latches the ROM's row has its own colours, until the loop comes round to the op or the record to its period. Still
      // past the view, its picture has the op's: the picture's CGRAM alone, its 12 colours (C0/71BC).
      uint8_t* live = g_fieldCgram + 0x100 + slot * 32 + 2; const uint8_t* tint = g_objRow[o].row + 2;
      if (!latched) g_objRow[o].wait = 1;
      else if (inView || !memcmp(live, tint, 24)) g_objRow[o].wait = 0;
      else if (g_objRow[o].wait) { memcpy(live, tint, 24); put = 1; }
    } else if (latched || script) {
      g_objRow[o].have = ROW; g_objRow[o].wait = 0;
      memcpy(g_objRow[o].row, w + BR_CGRAM_LIVE + 0x100 + slot * 32, 32);   // (the page the NMI ships)
    }
  }
  memcpy(g_objRowRecs, w + BR_OBJSLOT_REC, sizeof g_objRowRecs);
  if (put) fieldFramePaletteFill(&g_framePalette, g_fieldCgram);   // (the frame's palette part stays that image)
}
// The number of that row, 0-7: the one the object had, else the one it would get now; with none free, the one $0F81,X still says
// (C0/72B2 writes nothing). The PPU's colour math takes the sprites of rows 4-7 alone, and a sprite's pixel is never the map's
// (fieldColWindowApply).
static int sideObjPal(const FieldMain* fm, int o) {
  const uint8_t* w = CtSceneMem7E(fm->f.vm);
  const int r = g_objRow[o].slot ? g_objRow[o].slot - 1 : objRowNext(w, o);
  return r < 0 ? (w[FV_OBJ_PALETTE + o * 2] >> 1) & 7 : r;
}
// The colours of the objects the mods draw this frame, beside the view and in the extra lines (frame.h CtFrameObjTint).
static CtFrameObjTint g_objTint[64];
void fieldWideObjTintsFill(const FieldMain* fm) {
  for (int o = 0; o < 64; o++) {
    g_objTint[o].have = g_objRow[o].have != 0;
    if (g_objTint[o].have) memcpy(g_objTint[o].row, g_objRow[o].row, sizeof g_objTint[o].row);
  }
  const CtFrameSheetObjs* l[3] = { &g_sideShown, fieldTallObjs(0), fieldTallObjs(1) };
  for (int i = 0; i < 3; i++) for (int k = 0; k < l[i]->n; k++) g_objTint[l[i]->e[k].obj].pal = (uint8_t)sideObjPal(fm, l[i]->e[k].obj);
}
const uint8_t* fieldWideObjRow(int o) { return g_objTint[o].have ? g_objTint[o].row : NULL; }
int fieldWideObjPal(int o) { return g_objTint[o].pal; }
// Where an object past the view comes in the paint order: where the ROM's draw list would have it (field_draw_list_order.md).
// First the OAM priority group; then the band of four lines its foot is on ($0A80,X, eight bits: C0/A9D6); inside a band the
// one linked last is in front: by number, then the party's $0199 and $0197 -- C0/A846's tail, which the ROM passes by where the
// room's last object is a party member (C0/A870). The taller picture's lines go on past the eight bits.
int fieldWidePaintKey(const FieldMain* fm, int o, int ay) {
  const uint8_t* w = CtSceneMem7E(fm->f.vm);
  const int top = w[FR_CAM_TOP] * 8 + (w[FV_CAM_STEPS_Y] & 7);   // the camera as C0/AB45 takes it: in most rooms a line above camy
  const int sy = ay - fm->camy + (int8_t)(fm->camy - top), band = (hostPicH() > CAMH ? sy + 1024 : sy & 0xFF) >> 2;
  const int last = CtSceneActorCount(fm->f.vm) - 1, tail = last >= 0 && w[FV_OBJ_STATE + last * 2] >= 3;
  const int link = tail && o * 2 == w[FV_PARTY_LEAD] ? 65 : tail && o * 2 == w[FV_PARTY_MEMBER2] ? 64 : o;
  return (fieldPrioLayer(CtSceneActorPrio(fm->f.vm, o)) * 1024 + band) * 128 + link;
}
// The frame the mods show object `o` in where the ROM draws none of it. A class-3 sprite never reaches the anim drain: it
// keeps frame 0, staged as it loaded (C0/47DC -> C0/E12A), as in the view (fieldAnimTickFrame). The Dragon Tank's body has an
// empty frame 1 in its walk.
int fieldFarObjFrame(FieldMain* fm, AnimPlay* play, int o, int sp, int moving, int facing, int none) {
  if (o != fm->pObj && (CtSceneMem7E(fm->f.vm)[FV_OBJ_CLASS + o * 2] & 3) == 3) return 0;
  int mode, id, idle, loop, frame; const int gen = CtSceneActorAnim(fm->f.vm, o, &mode, &id, &idle, &loop, &frame);
  uint32_t len = 0; const uint8_t* anim = CtAssetGet(&fm->assets, CT_ASSET_SPRITEANIM, (uint32_t)sp, &len);
  return anim ? animTickActor(play, anim, len, mode, id, idle, loop, frame, gen, moving, 0, CtSceneActorMoveAnim(fm->f.vm, o), facing, NULL) : none;
}
// An object of the sides that stands before every one of the ROM's own near it, and past the 256 columns, which stay the ROM's.
// The ROM latches a figure made of several objects over some frames (the Dragon Tank: its body a frame before its wheel), and
// the part still the sides' would go behind the parts already the ROM's.
static int sideObjFront(FieldMain* fm, int spr, int frame, int ax, int ay, int key) {
  int near = 0;
  for (int r = 0; r < fm->nact && r < 64; r++) {
    if (!CtFieldDrawn(r)) continue;
    int pl, sp, rx, ry, fa; CtSceneActor(fm->f.vm, r, &pl, &sp, &rx, &ry, &fa);
    if (abs(rx - ax) >= 64 || abs(ry - ay) >= 64) continue;     // (figures of the usual sizes do not touch)
    if (fieldWidePaintKey(fm, r, ry) > key) return 0;
    near = 1;
  }
  uint32_t len = 0; const uint8_t* sheet = near && spr >= 0 ? CtAssetGet(&fm->assets, CT_ASSET_SPRITE, (uint32_t)spr, &len) : NULL;
  int box[4];                                                   // (its opaque pixels: x0, y0, x1, y1)
  if (!sheet || !CtComposeSpriteHalves(sheet, len, frame, fm->sidx, fm->spal, box, NULL)) return 0;
  const int left = ax - fm->camx - CT_SPR_OX;
  return left + box[2] < fm->wideX || left + box[0] >= fm->wideX + CAMW;
}
void fieldWideLatchFrame(FieldMain* fm) {
  if (fm->f.vm && !fm->battleCompose) CtDrawListAskCheck(fm->seqOpen > 0 ? NULL : CtSceneMem7E(fm->f.vm), fm->frameNo);   // (a sequence has the page for its own data)
  if (fm->menuPhase == MENU_PHASE_PAUSE) return;    // (the Start pause holds the loop: the sides' objects stand as they were)
  g_sideObjs.n = 0; g_sideFront = 0;
  static int mods;                                 // (an option was on: turned off, the rows are not followed. A fight only stops them)
  if (hostWideW() <= CAMW && hostPicH() <= CAMH) { if (mods) objRowsReset(); mods = 0; }
  else mods = 1;
  if ((fm->wideW > CAMW || hostPicH() > CAMH) && fm->f.vm && !fm->battleCompose) objRowsStep(fm);
  if (fm->wideW > CAMW && fm->f.vm && !fm->battleCompose) {
    // What the ROM draws is what its walk copied (C0/B2A5-B2C2, C0/B309): the draw list says it, the lead like the others. An
    // occluder's silhouette (`sten`) is left out, as before the list: object_list_above_oam.md sec. 10.
    int romList[64];
    for (int o = 0; o < 64; o++) romList[o] = CtFieldDrawn(o);
    for (int k = 0; k < fm->n; k++) if (fm->sten[k] && fm->order[k] >= 0 && fm->order[k] < 64) romList[fm->order[k]] = 0;
    const WideSceneView view = { fm->f.loc, fm->frameNo, fm->camx, fm->wideX, fm->wideW, fm->camy };
    fieldWideScenesStep(fm->f.vm, &view, romList);
    int key[64];                                   // (their paint order)
    for (int o = 0; o < fm->nact && o < 64; o++) {   // (the lead too: a scene walks it out of the window like any object --
      int pl, sp, ax, ay, fa; CtSceneActor(fm->f.vm, o, &pl, &sp, &ax, &ay, &fa);   //  Crono in 0BA's attract, gone in the left side)
      int shown = fm->sideShown[o]; fm->sideShown[o] = 0;
      const WideScenePic* own = fieldWideScenePic(o);        // (the scenes the mod adjusts: a picture that is not its state)
      if (own && own->out) continue;
      if (own) { ax = own->x; ay = own->y; fa = own->facing; }
      int sx = ax - fm->camx, sy = ay - fm->camy;
      int held = pl && shown && !romList[o] && (sx < fm->wideX || sx >= fm->wideX + CAMW);
      if (pl && !held && !own) { memset(&fm->sidePlay[o], 0, sizeof fm->sidePlay[o]); continue; }   // latched: the ROM's, in the list below
      if (!own && !CtSceneActorInRoom(fm->f.vm, o)) continue;   // (no place yet: it stands at the map's (0, 0))
      const uint8_t* w7 = CtSceneMem7E(fm->f.vm);
      int cls = w7[FV_OBJ_STATE + o * 2], vis = w7[0x1A81 + o * 2];
      if (!own && (cls == 7 || cls == 8 || (cls & 0x80) || !vis || (vis & 0x80))) continue;
      // The window's own band is the ROM's, by its latch (C0/B127 latches by tiles, a frame after the crossing): an
      // object the sides drew last frame stays theirs until the ROM latches it, and an unlatched one whose sprite cannot
      // reach the 256 view (24 px either side of its foot) is the sides' whatever the band says.
      if (sx > fm->wideX - 24 && sx < fm->wideX + CAMW + 24 && !shown && !own) continue;
      if (sx < -48 || sx >= fm->wideW + 48 || sy < -16 || sy >= CAMH + 64) continue;
      const int tp = (w7[FV_OBJ_PRIO + o * 2] >> 4) & 3, bp = (w7[FV_OBJ_PRIO + 1 + o * 2] >> 4) & 3;   // each half's OBJ priority
      const int romAf = own && own->whole && pl ? fm->actorAf[o] : -1;   // (in the ROM's place: the frame it has there)
      const int af = romAf >= 0 ? romAf : fieldFarObjFrame(fm, &fm->sidePlay[o], o, sp, own ? own->moving : CtSceneActorMoving(fm->f.vm, o), fa,
                                                          fm->actorAf[o] < 0 ? 0 : fm->actorAf[o]);
      int j = g_sideObjs.n++;
      const int k = fieldWidePaintKey(fm, o, ay);
      for (; j > 0 && key[j - 1] > k; j--) { g_sideObjs.e[j] = g_sideObjs.e[j - 1]; key[j] = key[j - 1]; }
      key[j] = k;
      if (sideObjFront(fm, sp, af, ax, ay, k)) g_sideFront |= 1ull << o;
      g_sideObjs.e[j] = (CtFrameSheetObj){ (int16_t)o, (int16_t)sp, (int16_t)af, (int16_t)ax, (int16_t)ay, (uint8_t)tp, (uint8_t)bp, -1 };
      fm->sideShown[o] = 1;
    }
  }
}
const CtFrameSheetObjs* fieldWideObjs(void) { return &g_sideShown; }
// The ROM's own sprites of an object whose picture stands elsewhere, in the view too (WideScenePic.whole): out of this picture.
static void sideObjsWhole(void) {
  for (int k = 0; k < g_sideShown.n; k++) {
    const int o = g_sideShown.e[k].obj; const WideScenePic* own = fieldWideScenePic(o);
    if (!own || !own->whole) continue;
    for (int e = 0; e < 128; e++) if (g_fieldObjs.e[e].owner == o) g_fieldObjs.e[e].y = CAMH;   // (where the emitters park one)
  }
}
// This picture's: the last one's where the ROM's own sprites are kept (fieldNmiObjs).
void fieldWideObjsPlace(const FieldMain* fm) {
  if (fm->modObjsHeld) return;
  g_sideShown.n = 0;
  for (int k = 0; k < g_sideObjs.n; k++)             // (none of a room the picture leaves out)
    if (!fieldRoomsAwayAt(g_sideObjs.e[k].x, g_sideObjs.e[k].y)) g_sideShown.e[g_sideShown.n++] = g_sideObjs.e[k];
  sideObjsWhole();
  g_sideFrontShown = g_sideFront;
}
// The animation frame the sides show object `o` in this frame, or -1: not theirs.
int fieldWideObjFrame(int o) {
  for (int k = 0; k < g_sideObjs.n; k++) if (g_sideObjs.e[k].obj == o) return g_sideObjs.e[k].af;
  return -1;
}
// ...and their drawing, behind the ROM's own sprites or (`front`: sideObjFront) over them, by the view's rules: each half at
// its OBJ priority, a half of priority 0 / 1 behind the map (`sten`, the view's) -- for an object standing in the room; past its edge there is no map.
// `hd`: the replaced figures (field_hd.h), or NULL; with them, all go behind (their order is fieldHdDecide's).
void fieldWideObjsDraw(FieldMain* fm, const CtFrameMap* map, const CtFrameWindows* fw, const CtStencilSrc* sten, CtHdFrame* hd, int front) {
  const CtFrameEdge* edge = &map->edge;
  if (front && (hd || !g_sideFrontShown)) return;
  for (int k = 0; k < g_sideShown.n; k++) {
    const CtFrameSheetObj* q = &g_sideShown.e[k];
    if (!hd && (int)(g_sideFrontShown >> q->obj & 1) != front) continue;
    g_motOwn = CtMotSprite(fm->mot, q->obj, q->x, q->y);
    const WideScenePic* own = fieldWideScenePic(q->obj);
    if (own && own->whole && g_motOwn >= CT_MOT_SPR) fm->mot->sprWx[g_motOwn - CT_MOT_SPR] = own->wx;   // (its picture's own pace)
    const CtStencilSrc* st = edge->wrapX || (q->x >= edge->x0 && q->x < edge->x1) ? sten : NULL;
    g_bObjPalCur = fieldWideObjPal(q->obj);
    if (!fieldHdSide(hd, k, fm->fb, fm->front, NULL, st, fw))
      drawSprite(&fm->assets, fm->fb, fm->sidx, fm->spal, q->spr, q->af, q->x - map->camX, q->y - map->camY, fm->front, q->topPrio, q->botPrio,
                 NULL, fieldWideObjRow(q->obj), st, fw);
    g_bObjPalCur = -1;
  }
}

// The exchange's visit is over. C2/8000 takes its mode in A from each caller (C0/19CC and C8 00's `LDA #05`; the overworld's
// C2/2545-2550, by `$027C`), so nothing of a mode-5 visit -- the song task's `$0F0F`, its waits, screen $07 -- reaches the next.
void fieldMenuExchDone(FieldMain* fm) {
  fm->menuExchOn = 0; fm->menuExchDrawn = 0; fm->menuExch68 = 0; fm->menuExchSong = 0; fm->menuExchHold = 0; fm->menuExchTail = 0;
  fm->menuExchWaveP = -1; fm->menuExchFig = 0; fm->menuScreen = 0;
}

// A menu's visit cut short by the machine's reset (C0/FF00, from any of its frames): the cold init has cleared the WRAM and the
// boot goes on from location 0, so nothing of the visit -- the block to put back, the parked op's screen, the bag hidden by
// C2/90FC -- may reach a later frame.
void fieldMenuAbandon(FieldMain* fm) {
  if (!fm->menuPhase) return;
  if (getenv("CT_MENUSHELL")) printf("menushell: f%d the reset ends the visit (phase %d, screen %d)\n", fm->frameNo, fm->menuPhase, fm->menuScreen);
  fm->menuPhase = 0; fm->menuT = 0; mbClose();
  fm->menuStashOw = -1; fm->menuOwStashT = -1; fm->menuBagHidden = 0;
  fm->menuShopOn = 0; fm->menuSavePtOn = 0; fm->menuNameOn = 0; fm->menuNameOut = 0; fm->menuLoaderOn = 0; fm->ldrRebootPend = -2;
  fm->ldrCur = -1; fm->ldrPendSlot = -1;                 // (the save list)
  fm->menuItemInfo = -1; fm->menuMemSlide = 0; fm->menuEqListFall = 0;   // (an item's panel, the short slides)
  fieldMenuExchDone(fm);
  mSave.valid = 0;
}

// ...and what else the machine's reset (C0/FF00 -> C0/000E) cuts short: a fight up to its return's last wait, op FF's fade, a
// gate warp, a stage of bank C3, a change of room this very frame's pass committed (the NMI jumped out before the main loop
// took it). The cold init cleared the WRAM they ran on and the boot goes on from location 0: nothing of them may reach a later
// frame. reset.md.
void fieldVisitsAbandon(FieldMain* fm) {
  fm->battlePhase = 0; fm->battleExitPoll = 0; fm->battleTailLeft = 0; fm->battleBootPostAt = -1;
  fm->battleReturnHold = 0; fm->battleReturnWait = -1; fm->battleReturnStall = 0;
  fm->ffPro = 0; fm->ffGo = 0;
  if (fm->seqOpen > 0) { fieldRingForget(); g_ringForeign = 1; fieldMapVouchForget(); }   // (a stage's VRAM is not the field's tilemaps)
  fm->gwN = NULL; fm->gwNState = 0; fm->gwPhase = 0; fm->gwId = -1;
  fm->seqOpen = 0; fm->seqHold = 0; fm->seqBri0 = 0; fm->seqId = -1; fm->e5FieldWaits = 0;
  fm->raceOn = 0; fm->raceEnded = 0; fm->endOn = 0; fm->endEnded = 0;
  fm->pendWorld = -1; fm->rebootReq = 0;
  fm->pendStateLoc = -1; fm->f9Until = -1;               // (the debug F9's entry, or its wait)
  if (!fm->f.vm) return;
  CtSceneSequenceDone(fm->f.vm); CtSceneGateWarpDone(fm->f.vm);
  CtScenePollLocChange(fm->f.vm, NULL, NULL, NULL, NULL, NULL);
}

// The options' "Restart the game" (F1): the console's RESET button, `$00:FF00`, which is where L+R+Select+Start ends too. The
// request waits for the first NMI that hears the combo (fieldPadFrame, the world's, the menus', a stage's own) and is taken there
// as the combo is. When none has heard within RESET_ASK_FRAMES the machine is reset all the same: the button of the console asks
// no program. The limit is the port's own, not the cartridge's: above the deaf stretches that end soon (measured: a race's opening
// 43 frames, a fight's 55, the title's first ones 111), so only a long one meets it -- a gate warp, `$0396` in the ending, a boot
// that stopped. A location's load is not cut: it always ends. Counted in the loop's frames, which go on when the game's
// logic stands. disasm/notes/reset.md.
enum { RESET_ASK_FRAMES = 120 };
static int resetAskLate(void) { return g_padResetAsk > RESET_ASK_FRAMES; }
void fieldResetAsk(void) { if (!g_padResetAsk) g_padResetAsk = 1; }        // (a second request changes nothing)
void fieldResetAskFrame(FieldMain* fm) {
  // CT_RESET_ASK_AT=<frame>[,<frame>...] (probe): asked as the window asks
  for (const char* q = getenv("CT_RESET_ASK_AT"); q && *q; q = strchr(q, ',') ? strchr(q, ',') + 1 : NULL)
    if (fm->frameNo == atoi(q)) { printf("reset: asked at f%d\n", fm->frameNo); fieldResetAsk(); }
  if (!g_padResetAsk) return;
  if (++g_padResetAsk == 3) hostNoticeBrief("The game restarts in a moment.");
  // a native stage of bank C3: its NMI's own test (C3/0A9E, shut by `$0396`), left by the exit its combo takes
  if (fm->seqOpen > 0 && fm->seqHold <= 0 && (fm->raceOn || fm->endOn) && !CtWramSys(fieldWram())[SR_SOFT_RESET_LOCK])
    *(fm->raceOn ? &fm->raceEnded : &fm->endEnded) = 2;
}

// C2/851B, from this frame's pad latch: L+R+Select+Start alone -> `JML C0:FF00`, in whatever module the NMI found (the field,
// the world, the menus' C2/8420, the fight's CD/091A). `nmiOff`: no NMI ran in this frame, so no latch looked. Returns 1 when
// the machine was reset.
int fieldSoftReset(FieldMain* fm, int nmiOff) {
  const int late = resetAskLate();
  if (!g_padSoftReset && !late) return 0;
  g_padSoftReset = 0;
  // (no latch while the NMI is off: the reset's own C0/000E and a location's load, to the load's last frame)
  if (fm->coldResetReq || fm->fade == 3 || fm->loadAtTop) return 0;
  if (!late && (nmiOff || fm->coldResetHold)) return 0;
  if (fm->coldResetHold && fm->pendKind) return 0;         // (the reset's own boot, about to load)
  fm->haltColour = 0;                                      // (a boot that stopped, C0/2E1E or C2/0021: left only by the options' request)
  fm->coldResetReq = 1;
  fm->coldResetWhy = g_padResetAsk ? "the options' Restart, 00:FF00"
                   : fm->seqOpen > 0 && !fm->e5FieldWaits ? "C3/0AB5 L+R+Select+Start JML 00:FF00" : "C2/851B L+R+Select+Start JML C0:FF00";
  fieldColdResetFrame(fm);
  return 1;
}

// The pad at this frame's head, read by the NMI that is installed. C2/84D2, the latch that fills `$00F0-$00FF` and resets the
// machine on L+R+Select+Start, is the field's (C0/EC15), the world's, the menus' and the fight's service's (CD/091A, CD/09C6).
// Deaf, the bytes stand and nothing resets: the fight's boot (`$7E` = 0: CD/09F1), its exit tail (D1/F4C0, installed at
// CD/0418) and the gate warp (FD/DE15). No NMI at all from op FF's jump (C0/3FD3 `JSR C0/0B4E`, `$4200` = 0) until its stage
// has opened. A stage of bank C3 reads the pad into `$02` alone and has its own test (C3/0A9E, shut by `$0396`): the native
// ones run it themselves (seq_stage.c), this runs the title's. Entry 5 opens from C0/260E with the field's NMI still on through
// two waits: that latch hears. reset.md.
void fieldPadFrame(FieldMain* fm) {
  const int seq = fm->f.vm ? CtSceneSequence(fm->f.vm) : -1;
  const int jumped = seq >= 0 && !fm->seqOpen && !CtEntry5StageHas((uint8_t)seq)
                     && (fm->ffPro == 2 || (!fm->ffPro && !CtSceneFfFading(fm->f.vm)));
  const int fightDeaf = fm->battlePhase && (fm->battleExitPoll || fm->battleTailLeft > 0 || CtBattleNmiDeaf(&fm->liveHost));
  // A change of room committed on the frame before (C0/0C9A) loads from this frame on: C0/0B86 has the NMI off.
  const int loadFirst = !fm->inWorld && fm->pendKind && fm->fade == 1 && fm->fadeBri <= 0;
  if (fm->seqOpen > 0) {
    const int stageHears = !fm->raceOn && !fm->endOn && fm->seqHold <= 0 && !titleIntro.resetLock;
    fieldPadNmiDeaf(fm->padSerial);
    if ((stageHears || fm->e5FieldWaits > 0) && (CtJoypadPort(fm->padSerial) == 0x3030 || g_padResetAsk)) g_padSoftReset = 1;
  } else if (jumped || fightDeaf || loadFirst || fm->gwPhase == 3) fieldPadNmiDeaf(fm->padSerial);
  else fieldPadNmi(fm->padSerial);
}

// main()'s frame loop: C0/2824's end of the field's return from the menu (C0/2842-2844). Moved out unchanged (D8).
void fieldResumeEnd(FieldMain* fm) {
  if (fm->fieldResume && fm->menuT >= 15) {
    uint8_t* s7r = CtSceneMem7E(fm->f.vm);
    fm->menuPhase = 0; mbClose();
    s7r[FR_PLAY_CLOCK_PAUSE] = 0;                                        // C0/2844 STZ $0407 (resume complete)
    if (fm->menuShopOn || fm->menuSavePtOn) {                      // C0/0D33-0D39: $0117 bit6 off, $0118 bit6 on -> the
      const char* what = fm->menuSavePtOn ? "savepoint" : "shop";
      fm->menuShopOn = 0; fm->menuSavePtOn = 0; fm->menuScreen = 0;    //   op's next visit steps over it (C0/3774)
      CtSceneShopDone(fm->f.vm);
      if (getenv("CT_SHOPTRACE")) printf("%s: f%d closed, script resumes\n", what, fm->frameNo);
    }
    if (fm->menuNameOn) {                                      // the same C0/0D33-0D39 handshake: the op's next visit
      fm->menuNameOn = 0; fm->menuScreen = 0;                      //   steps over it and the script goes on
      CtSceneNameDone(fm->f.vm);
      if (getenv("CT_NAMETRACE")) printf("naming: f%d closed, script resumes\n", fm->frameNo);
    }
    if (fm->menuExchOn) {                                      // C0/19EB-19F7 (the Y path's return, `C8 00`'s too): $0117
      if (fm->menuExchOn == 2) CtSceneShopDone(fm->f.vm);          //   bit6 -> $0118 bit6, so a parked `C8 00` steps over
      if (getenv("CT_SHOPTRACE")) printf("exchange: f%d closed, party %02X %02X %02X\n", fm->frameNo,
                                         s7r[BR_PARTY_CHAR_ID], s7r[BR_PARTY_CHAR_ID + 1], s7r[BR_PARTY_CHAR_ID + 2]);
      fieldMenuExchDone(fm);
    }
    if (fm->menuTest) {
      printf("menutest: %s (panels %d, hp %d/%d %d/%d, resume %s)\n",
             (fm->mtDataOk && fm->mtResumeOk && fm->mtItemOk && fm->mtStatusOk && fm->mtTechOk && fm->mtConfigOk && fm->mtFormOk && fm->mtSaveOk) ? "PASS" : "FAIL",
             fm->mtNp, fm->mtHp[0], fm->mtHp[1], fm->mtHp[2], fm->mtHp[3],
             fm->mtResumeOk ? "byte-identical" : "DIVERGED");
      fm->running = 0;
    }
  }
}

// main()'s frame loop: the door machine C0/0D3E ($0117 bit 4 / $015B). Moved out unchanged (D8).
void fieldDoorFrame(FieldMain* fm) {
  if (fm->f.vm && fm->f.sd && !fm->battlePhase && !fm->inWorld && fm->menuPhase == 0 && !fm->inLoadFade && CtSceneShop(fm->f.vm) < 0 &&
      fm->mlHead && !(CtSceneMem7E(fm->f.vm)[0x0117] & 0x80)) {
    int dirty = 0;
    // The door machine, C0/0D3E. The collision commit raises $0117 bit 4 with the tile index in $015B when the tile
    // has prop1 bit 4 (C0/9D35, collision.c). The consumer clears the bit and bumps the door's block (CtWramDoorOpen =
    // the five C0/0D78..1454 handlers); `dirty` only when the metatile was a door (the ROM's 16DC fall-through).
    if (g_collRam[FR_TRANSFER_REQ] & 0x10) {
      g_collRam[FR_TRANSFER_REQ] &= (uint8_t)~0x10;            // 0D45 LDA #10 / TRB $17
      int di = g_collRam[FR_DOOR_REQUEST_TILE] | (g_collRam[FR_DOOR_REQUEST_TILE + 1] << 8);
      // 0D49 JSR C0/28C0: the request's tile goes into the opened-door list at $7F:1CC8 -- for every request, before
      // the dispatch looks at the metatile -- which C0/28E1 walks after the next fresh map (the menu's or a battle's
      // reload) to open the door again. Then 0D4C: the handler bumps the map in WRAM, the $7E:3000 the ROM's own
      // readers see (C0/28E1 among them), and the render's copy takes the bumped cells from it.
      CtWramDoorListAppend(fieldWram(), di);
      if (getenv("CT_DOORLIST")) { printf("doorlist: f%d C0/28C0 tile %04X", fm->frameNo, di & 0xFFFF);
                                   fieldDoorListPrint(); printf("\n"); }
      // The handler reads the WRAM map (0D4C `LDX $5B / LDA $7E3000,X`), so the WRAM decides, and the render's copy takes
      // the bumped cells from it (rows r-2..r and columns c-1..c+1 cover all five handlers). This also covers a door a
      // script drew into the WRAM map (e.g. the Manoria cathedral's after the organ), which the render's copy lacks.
      int dv = CtSceneMem7E(fm->f.vm)[0x3000 + (di & 0xFFFF)];             // 0D4E LDA $7E3000,X: the kind
      int opened = CtWramDoorOpen(fieldWram(), di);                    // 0D4C LDX $5B
      // The block's words are the IRQ's to write (fieldIrqMapJobs): the handler leaves the kind in $0160 (0D90 `STZ $60`,
      // 0E8B / 1043 `LDA #01`, 1215 / 14A0 `LDA #02`) and asks -- `LDA #10 / TSB $5F`.
      if (opened) { uint8_t* dw = CtSceneMem7E(fm->f.vm);
        dw[FR_IRQ_DOOR_KIND] = (uint8_t)(dv == 0xE6 ? 0 : (dv == 0xEC || dv == 0xEE) ? 1 : 2);
        dw[FR_IRQ_MAP_JOBS] |= 0x10; g_irqDoorIdx = di; }
      // The door sound belongs to the handlers, not to the request: `JSR C0/1B90` sits inside each of the five
      // after the metatile bump (C0/0D92, 0E8F, 1040, 1212, 149D, its only callers in bank C0), so it fires when a
      // handler matched, which is what CtWramDoorOpen returns.
      if (opened) fieldSfxPost(CtSceneMem7E(fm->f.vm), 0x01FC, "door");
      if (dbg.trigDbg) fprintf(stderr, "[door] tile(%d,%d) opened=%d\n", di & 0xFF, (di >> 8) & 0xFF, opened ? 1 : 0);
    }
    // ...and the same routine's chest arm (C0/16DC gates on $0117 bit1, the treasure probe's own
    // request at C0/1E4C, with the tile in $015D). One metatile, id $FE->$FF or $E0->$E1.
    if (g_collRam[FR_TRANSFER_REQ] & 0x02) {
      g_collRam[FR_TRANSFER_REQ] &= (uint8_t)~0x02;            // 16E9 LDA #02 / TRB $17
      // The chest sound is unconditional, unlike the door's: `16EB JSR C0/1BA7` sits between the TRB and
      // `16EE LDX $5D`, before the $FE/$E0 metatile test, so it fires on the request whether or not the tile
      // is a chest lid.
      fieldSfxPost(CtSceneMem7E(fm->f.vm), 0x01FB, "chest");
      const uint8_t* cw7 = CtSceneMem7E(fm->f.vm);
      int ci = cw7 ? cw7[FR_CHEST_REQUEST_TILE] | (cw7[FR_CHEST_REQUEST_TILE + 1] << 8) : 0;
      int bumped = cw7 && fieldChestBump((uint8_t*)cw7, ci) >= 0;              // 16EE LDX $5D .. 1701: the WRAM cell
      if (bumped) {
        ((uint8_t*)cw7)[0x015F] |= 0x02; g_irqChestIdx = ci;                   // 176C LDA #02 / TSB $5F: the lid's words are
      }                                                                        //   the IRQ's (fieldIrqMapJobs, C0/EFD6)
      if (getenv("CT_CHESTDBG")) fprintf(stderr, "chest: tile(%d,%d) bumped=%d\n", ci & 0xFF, (ci >> 8) & 0xFF, bumped);
    }
    fm->c0d3eDirty = dirty;
  }
}

// main()'s frame loop: the player's movement chain (C0/881E's mover and its frozen / explore arms). Moved out unchanged (D8).
void fieldMoveFrame(FieldMain* fm) {
  fm->touchSeq0 = g_touchLatchSeq;          // (the touch latch: written below when this frame's C0/881E runs)
  if (!fm->battlePhase && !fm->ctlLocked && !(fm->tbActive && fm->isChoice) && fm->nameId < 0 && !fm->atbGate && !fm->gameOver && !fm->fieldHeld && fm->mlBody) {   // movement frozen while the naming
                                                  // screen / the ATB selector is up / after a game-over (input freeze)
    fm->dx = fm->cdx; fm->dy = fm->cdy; fm->prun = fm->crun;
    if (fm->worldTest && (fm->wtStage == 0 || fm->wtStage == 2)) { fm->dx = 0; fm->dy = 1; }   // scripted: step off the house's door / walk out the market's south exit
    // C0/881E -> C0/8A6D steps from the lead's own words $1800/$1880,X, so a script op that placed him since the last
    // step (8B / 8C / 8D, CtSceneLeadPlaceSeq) is where this step starts; (px, py) is their copy. (--at is the harness's
    // placement and keeps winning.) field_op8c_place_from_vars.md.
    { static int leadSeqSeen = 0; const int q = CtSceneLeadPlaceSeq();
      if (fm->f.vm && fm->pObj >= 0 && q != leadSeqSeen && fm->atX < 0) { const uint8_t* lw = CtSceneMem7E(fm->f.vm);
        fm->px = (lw[0x1800 + fm->pObj * 2] | (lw[0x1801 + fm->pObj * 2] << 8)) / 16.0;
        fm->py = (lw[0x1880 + fm->pObj * 2] | (lw[0x1881 + fm->pObj * 2] << 8)) / 16.0;
        fm->leadStartX = (int)fm->px; fm->leadStartY = (int)fm->py; fm->doorFromX = fm->px; fm->doorFromY = fm->py; }   // (the frame's start, as C0/99DE reads it)
      leadSeqSeen = q; }
    double stepFromX = fm->px, stepFromY = fm->py;           // where C0/A810 leaves him if the step's ticket is dropped
    fm->moved = fieldPlayerCollide(&fm->f.C, fm->f.vm, fm->pObj, &fm->pz, &fm->px, &fm->py, fm->dx, fm->dy, fm->prun, 1, &fm->camReqX, &fm->camReqY);   // engine 8-way feelers + 9923 actor collision
    // The five ROM bytes C0/9E3F reads, copied out of this host's collision scratch page into the
    // scene's WRAM at their real addresses: the post-collision velocity, the pre-adjust direction intent
    // ($1D2C/$1D2D -- what C0/9EFC's dispatch turns into a follower's facing) and the terrain-shape byte.
    // fieldPlayerCollide zeroes $1D2C/2D/32/33 itself on an idle frame, so these are never stale.
    if (fm->f.vm) { uint8_t* lw = CtSceneMem7E(fm->f.vm);
                lw[FV_LEAD_PREADJ_X] = g_collRam[FV_LEAD_PREADJ_X]; lw[FV_LEAD_PREADJ_X + 1] = g_collRam[FV_LEAD_PREADJ_X + 1];
                lw[FV_LEAD_VEL_X] = g_collRam[FV_LEAD_VEL_X]; lw[FV_LEAD_VEL_X + 1] = g_collRam[FV_LEAD_VEL_X + 1];
                lw[FV_LEAD_SHAPE] = g_collRam[FV_LEAD_SHAPE]; }
    // The lead's facing is C0/9E84's arm (CtPlayerAnimSelect, move.c): reached from his op B0 (C0/3040 -> C0/9E29) on the
    // intent pair $1D2C/$1D2D C0/881E just published, dispatched by `JSR ($9FF7,X)`. Only a visit of the lead's B0 runs
    // it: a lead whose script is elsewhere keeps his facing however the d-pad points. player_anim_9e84.md.
    int leadRan9E84 = 1;
    { long fRomLen = 0; const uint8_t* fRom = CtBattleRom(&fRomLen);
      if (fRom && fRomLen >= 0x10000) {
        // X = $0197 = 02, this host's player slot. The routine starts from the lead's own `$1600,X` (the diagonal arms
        // keep it when it is one of their two, C0/A108), which a script may have turned since the host last took it.
        // player_anim_9e84.md.
        if (fm->f.vm) fm->pfac = CtSceneMem7E(fm->f.vm)[0x1600 + fm->pObj * 2] & 3;
        g_collRam[FV_OBJ_FACING + 2] = (uint8_t)(fm->pfac & 3);
        // ...and its animation: the routine's tails (A171 walk, A18C run / head-shake, A1E9 idle and blink, A254 ladder)
        // set $1680,X and zero $1681,X / $1601,X on a change (A175). They are the VM's WRAM, seeded into this page and
        // copied back only on a visit that reaches 9E84 (op 0xB0's, C0/3002 -> 3040 -> 9E29). player_anim_9e84.md.
        uint8_t* ls = (fm->f.vm && CtSceneActorAtB0(fm->f.vm, fm->pObj)) ? CtSceneMem7E(fm->f.vm) : NULL;
        if (!ls && fm->f.vm) CtSceneLeadAnimPend(fm->f.vm);   // (his B0's visit runs 9E84 if he parks there this pass)
        if (ls) CtSceneLeadAnimRan(fm->f.vm);              // (this frame's one run: his B0's visit skips it)
        if (fm->f.vm) leadRan9E84 = ls != NULL;           // (a pending visit sets the facing itself: ct_vm.c's B0 arm)
        if (ls) { g_collRam[FV_OBJ_ANIM_MODE + 2] = ls[FV_OBJ_ANIM_MODE + fm->pObj * 2]; g_collRam[FV_OBJ_ANIM_PHASE + 2] = ls[FV_OBJ_ANIM_PHASE + fm->pObj * 2];
                  g_collRam[FV_OBJ_ANIM_TIMER + 2] = ls[FV_OBJ_ANIM_TIMER + fm->pObj * 2];
                  // ...and the two DP bytes 9E84's arms keep: the idle counter $0158/$0159 (A171 / A18C `STZ $58` on a
                  // step, A22A `TSB $58` #8000 at the blink's roll; C0/EC60 counts it) and the $FE00 cursor $01F8 the
                  // roll advances (A231 INC $F8) -- the scene's, which every other reader shares.
                  g_collRam[BR_FIELD_IDLE_COUNTER] = ls[BR_FIELD_IDLE_COUNTER]; g_collRam[BR_FIELD_IDLE_COUNTER + 1] = ls[BR_FIELD_IDLE_COUNTER + 1]; g_collRam[FR_RANDOM_CURSOR] = ls[FR_RANDOM_CURSOR];
                  g_collRam[FR_PLAYER_CONTROL] = ls[FR_PLAYER_CONTROL]; g_collRam[FR_DECISION_STATE] = ls[FR_DECISION_STATE]; }   // (A1E9's `LDA $62` / A1F7's `LDA $1F`)
        // ...and `$0197`: 9E84 runs with Y = the lead's own index and its tails test `CPY $97` (A19A the run's
        // head-shake, A1E9 the idle's decision pose), so on this page, where the lead is slot 2, `$97` is 02 for the call
        // (the page holds the scene's for C0/9923's collision). player_anim_9e84.md.
        { const uint8_t lead97 = g_collRam[FV_PARTY_LEAD]; g_collRam[FV_PARTY_LEAD] = 2;
          CtPlayerAnimSelect(g_collRam, fRom, (int)fRomLen, 2);   // C0/9E29's head: JSR C0/9E84
          g_collRam[FV_PARTY_LEAD] = lead97; }
        if (ls) { ls[FV_OBJ_ANIM_MODE + fm->pObj * 2] = g_collRam[FV_OBJ_ANIM_MODE + 2]; ls[FV_OBJ_ANIM_PHASE + fm->pObj * 2] = g_collRam[FV_OBJ_ANIM_PHASE + 2];
                  ls[FV_OBJ_ANIM_TIMER + fm->pObj * 2] = g_collRam[FV_OBJ_ANIM_TIMER + 2];
                  ls[BR_FIELD_IDLE_COUNTER] = g_collRam[BR_FIELD_IDLE_COUNTER]; ls[BR_FIELD_IDLE_COUNTER + 1] = g_collRam[BR_FIELD_IDLE_COUNTER + 1]; ls[FR_RANDOM_CURSOR] = g_collRam[FR_RANDOM_CURSOR]; }
        if (leadRan9E84) fm->pfac = g_collRam[FV_OBJ_FACING + 2] & 3;
      } else { static int once; if (!once++)
        fprintf(stderr, "[lead] no ROM image: C0/9E84's facing arm cannot run -- the lead's facing will hold\n"); } }
    if (fm->f.vm && (fm->dx || fm->dy) && leadRan9E84) CtSceneActorSetFacing(fm->f.vm, fm->pObj, fm->pfac);   // the lead's own facing (a follower's
                                                               // comes from the velocity it is handed, not
                                                               // from a history of the lead's facing)
    if (fm->f.vm && (fm->px != stepFromX || fm->py != stepFromY)) CtSceneLeadStepFrom(fm->f.vm, stepFromX, stepFromY);   // (ct_vm.c, the ticket)
    if (fm->f.vm) CtSceneSetActorPosF(fm->f.vm, fm->pObj, fm->px, fm->py);   // the lead PC tracks the player so a later
                                                               // script that drives Crono (the curtain
                                                               // activate -> raise-arms) doesn't snap
                                                               // him back to the bed-exit position
    // Touch: C0/9923's scan (inside fieldPlayerCollide, by CtPlayerControl) records the object in $01EB, which op 0xB0's
    // lead branch (C0/3054 -> C0/3154) consumes in the VM -- during an exit's fade too: the latch is the scan's alone
    // (0A1's exit object runs its `E8 FF` on the lead's last steps into the fade, playthrough leg 137j f677).
  }
  else if (!fm->battlePhase && fm->f.vm && CtSceneExplore(fm->f.vm) && !(fm->tbActive && fm->isChoice) && fm->nameId < 0 && !fm->atbGate && !fm->gameOver &&
           (fm->mlBody || fm->held881E)) {
    // Camera pan while the lead is script-locked (leadBusy): the request is computed without moving the lead; the VM
    // camera's 99DE deadzone decides. The step is computed on copies, with C0/881E's bytes ($1D2C-$1D34) published, and
    // handed to his B0 (C0/3040 -> 9E29; ct_vm.c CtSceneLeadDeferStep), which takes it or drops it.
    if (!fm->fieldHeld) {
      // ...and his animation: 3040's `JSR C0/9E29` opens with 9E84 on every B0 visit of the lead, so a function that
      // returns onto his B0 this pass runs the facing / anim arm there, d-pad or not. player_anim_9e84.md.
      CtSceneLeadAnimPend(fm->f.vm);
      double dpx = fm->px, dpy = fm->py; int dpz = fm->pz;
      fieldPlayerCollide(&fm->f.C, fm->f.vm, fm->pObj, &dpz, &dpx, &dpy, fm->cdx, fm->cdy, fm->crun, 1, &fm->camReqX, &fm->camReqY);
      { uint8_t* lw = CtSceneMem7E(fm->f.vm);
        lw[FV_LEAD_PREADJ_X] = g_collRam[FV_LEAD_PREADJ_X]; lw[FV_LEAD_PREADJ_X + 1] = g_collRam[FV_LEAD_PREADJ_X + 1];
        lw[FV_LEAD_VEL_X] = g_collRam[FV_LEAD_VEL_X]; lw[FV_LEAD_VEL_X + 1] = g_collRam[FV_LEAD_VEL_X + 1];
        lw[FV_LEAD_SHAPE] = g_collRam[FV_LEAD_SHAPE]; }
      fm->pz = dpz;                                            // the commit's $0155 (C0/9D54) stands either way
      if (dpx != fm->px || dpy != fm->py) CtSceneLeadDeferStep(fm->f.vm, dpx, dpy);
    } else
    fieldPlayerCollide(&fm->f.C, fm->f.vm, fm->pObj, &fm->pz, &fm->px, &fm->py, fm->cdx, fm->cdy, fm->crun, 0, &fm->camReqX, &fm->camReqY);
  }
  else if (!fm->battlePhase && fm->f.vm && !CtSceneExplore(fm->f.vm) && CtSceneMem7E(fm->f.vm)[0x0120] && !(fm->tbActive && fm->isChoice) &&
           fm->nameId < 0 && !fm->atbGate && !fm->gameOver && !fm->fieldHeld && fm->mlBody) {
    // C0/881E with explore off: 8833 skips only the d-pad (C0/88EE); `8840 LDA $0120 / BEQ ->884C / JSR C0/8A6D` runs the
    // collision, whose head C0/88E5 copies the momentum $1D2A/$1D2B into the scroll request $2E/$30. C0/8A6D works on the
    // lead's words $1800/$1880,X, which a placing op (8B, C0/5709's family) changes: read them back first.
    { const uint8_t* lw = CtSceneMem7E(fm->f.vm);
      fm->px = (lw[0x1800 + fm->pObj * 2] | (lw[0x1801 + fm->pObj * 2] << 8)) / 16.0;
      fm->py = (lw[0x1880 + fm->pObj * 2] | (lw[0x1881 + fm->pObj * 2] << 8)) / 16.0; }
    // The step stands on the ticket the lead's op B0 arms (C0/3040), which A810 integrates (AB06 `LDA $1A01,X / BEQ`). A
    // function another object installs on him (the blade's `CALLpc0 fn3` in 0A7: C0/6031-6034 `STZ $1A80,X / STZ
    // $1A01,X`, X = the lead) drops the ticket armed earlier in that pass -- the tick takes the step back
    // (CtSceneLeadStepFromLocked) -- and has his next visit run that function, not B0: no step that frame.
    int atB0 = CtSceneActorAtB0(fm->f.vm, fm->pObj) && !CtSceneLeadInstalled(fm->f.vm);
    double stepFromX = fm->px, stepFromY = fm->py;
    // A lead not on his B0 when the frame starts may return onto it within this pass (op 00's return C0/5F74 -> B0 ->
    // C0/3040 -> 9E29, whose 9E53/9E5D copy this frame's `$1D32/$1D33` into `$1900/$1980,X`), so the step is computed on
    // copies and handed to his B0 (CtSceneLeadDeferStep), as the explore-on busy branch does.
    double dpx = fm->px, dpy = fm->py;
    if (atB0) fieldPlayerCollide(&fm->f.C, fm->f.vm, fm->pObj, &fm->pz, &fm->px, &fm->py, 0, 0, 0, 1, &fm->camReqX, &fm->camReqY);
    else { fieldPlayerCollide(&fm->f.C, fm->f.vm, fm->pObj, &fm->pz, &dpx, &dpy, 0, 0, 0, 1, &fm->camReqX, &fm->camReqY);
           if (dpx != fm->px || dpy != fm->py) CtSceneLeadDeferStep(fm->f.vm, dpx, dpy); }
    // ...and C0/881E's bytes are the scene's here too: the momentum's velocity C0/9175 leaves in $1D32/$1D33 (with the
    // intent and shape bytes) is what the lead's B0 pushes into the ring and what the followers' gap test reads (A275
    // `LDA $1D32 / ORA $1D33`: 0x18 behind a moving lead, 0x10 behind a standing one). party_follower_ring.md.
    { uint8_t* lw = CtSceneMem7E(fm->f.vm);
      lw[FV_LEAD_PREADJ_X] = g_collRam[FV_LEAD_PREADJ_X]; lw[FV_LEAD_PREADJ_X + 1] = g_collRam[FV_LEAD_PREADJ_X + 1];
      lw[FV_LEAD_VEL_X] = g_collRam[FV_LEAD_VEL_X]; lw[FV_LEAD_VEL_X + 1] = g_collRam[FV_LEAD_VEL_X + 1];
      lw[FV_LEAD_SHAPE] = g_collRam[FV_LEAD_SHAPE]; }
    if (atB0) {
      if (fm->px != stepFromX || fm->py != stepFromY) CtSceneLeadStepFromLocked(fm->f.vm, stepFromX, stepFromY);
      CtSceneSetActorPosF(fm->f.vm, fm->pObj, fm->px, fm->py);
    }
  }
}

// main()'s frame loop: the $0117 transfer consumer (C0/1770-18D6). Moved out unchanged (D8).
void fieldTransferConsumer(FieldMain* fm) {
  if (fm->f.vm) {                                          // the $0117 transfer consumer (ROM C0/1770-18D6):
    int ran = 0;                                       // inert unless the event VM set $0117 (op 0xD8/0xE5)
    if (fm->battlePhase && fm->battleBootPostAt >= 0 && fm->frameNo >= fm->battleBootPostAt) {
      fm->battleBootPostAt = -1;                           // C0/18A7 `JSL C1:0000` -> C0/1BAB (see the entry)
      fm->liveHost.bootApuFrames = fieldBattleBootPost(fm->audio, fm->f.vm); fm->liveHost.bootPostPending = 0;
    }
    if (fm->battlePhase) {
      fieldBattleFrame(fm);   // the fight's frame (moved out of main() unchanged, D8)
    } else {
      int entered = 0;                                 // the detect+staging path; interactive -> enters battle mode
      fieldBattleConsumer(fm->f.vm, !fm->selftest, &fm->liveHost, &ran, &fm->gameOver, &entered);
      if (entered && getenv("CT_BATTLE_HOSTDUMP")) {   // debug: the host struct as each fight is entered (<path>.<n>)
        static int hdN; char hp[512]; snprintf(hp, sizeof hp, "%s.%d", getenv("CT_BATTLE_HOSTDUMP"), hdN++);
        FILE* hf = fopen(hp, "wb"); if (hf) { fwrite(&fm->liveHost, sizeof fm->liveHost, 1, hf); fclose(hf); }
        { char dp[600]; snprintf(dp, sizeof dp, "%s.data", hp); CtDebugDumpWritableSections(dp); }   // + the globals
        fprintf(stderr, "[hostdump] f%d %s (%u bytes)\n", fm->frameNo, hp, (unsigned)sizeof fm->liveHost);
      }
      if (entered) {                                   // that frame composes the freshly-staged field (no VM tick interposed)
        // Entry cut (battle_stance.md addendum 7, T3a): the field->battle position change is an instantaneous cut -- the
        // module rebuilds the OAM from the battle-formation staging (field arrays cleared at C1:CE04). Not ported: the
        // CD/0000 boot transition that masks it (battle_hud_render.md Q6).
        fm->battlePhase = 1;
        costSig("battle", fm->frameNo, 0);
        // One CGRAM: until the battle's first NMI (CD/08B4 -> CF/E3C0) uploads its page, the screen is drawn with
        // what the field's last NMI (C0/712E) left there, the PCs' rows 13-15 included, so the first battle compose
        // starts from the field's colours.
        memcpy(fm->liveHost.fxCgram, g_fieldCgram, sizeof fm->liveHost.fxCgram);
        if (getenv("CT_BATTLE_TRACE"))                 // module f0 <-> field frameNo anchor (debugging aid:
          fprintf(stderr, "battlephase: begins at field f%d\n", fm->frameNo);   // battletrace prints module frames)
        // The SPC driver mode (audio_driver_mode.md): C0/1BAB sets $1E10 and uploads the battle sample set; `$2A1F` bit 6
        // (C0/1BB7) takes C0/1BD5 instead, `70 01`, the SFX set with no battle song (C7/08E3). Under the rule the post is
        // C1/0000's, two frames on: C0/177D, C0/1790-1797 and C0/188C wait before C0/18A7 `JSL C1:0000`
        // (battleBootBandArm).
        if (fieldRuleNmiOnHold()) { fm->battleBootPostAt = fm->frameNo + 2; fm->liveHost.bootPostPending = 1; fm->liveHost.bootApuFrames = 0; }
        else fm->liveHost.bootApuFrames = fieldBattleBootPost(fm->audio, fm->f.vm);
        // The boot's first wait is that JSL (sequence_table.md 11.10): the cartridge's C1/0000 runs at `70`+2 and its
        // eighteen setup passes only after C7/0004 returns -- 13 frames for the demo's `70 01` sample set, ~55 for a song.
        fm->liveHost.bootSyncFree = hostSyncFree();      // (free: priced at none, not unpriced -- the boot's own frames stay)
      }
    }
    if (ran && !fm->btBattleFrame) fm->btBattleFrame = fm->frameNo ? fm->frameNo : 1;
  }
}

// The frame loop's location-change machine (D8): fade 1 = the 15 -> 0 ramp out, 3 = the load (black, nothing runs),
// 2 = the ramp in.
void fieldFadeFrame(FieldMain* fm) {
  if (fm->fade == 1) {                                    // fading out (15 -> 0)
    if (!fm->romFade) fm->fadeBri -= FADE_STEP;               // the host ramp only when the ROM is not driving
    if (fm->fadeBri <= 0) {                               // black -> perform the captured transition
      fm->fadeBri = 0;
      // Apply the ROM's pending location change: C0/0C76's head, on the frame whose `0C91 LDA $19 / BEQ ->0C9A` reads
      // $0119 = 0. It commits once, through the VM's C0/0C9A (CtSceneExitCommit), the frame's tick returns at once and
      // the load follows on the next frame. Guarded on the staged change not having landed ($0100 != $0112), and not when
      // leaving the overworld: the world exit C2/1100 writes $0100-$0108 itself, and the ROM never clears $0117.
      { uint8_t* rl2 = CtWramSys(fieldWram());
        if (rl2 && !fm->inWorld && fm->f.vm && (rl2[FR_TRANSFER_REQ] & 0x80) &&
            (rl2[MR_FIELD_LOCATION] != rl2[FR_DEST_LOCATION] || rl2[MR_FIELD_LOCATION + 1] != rl2[FR_DEST_LOCATION + 1]))
          CtSceneExitCommit(fm->f.vm); }
      if (fm->pendKind == 1 || fm->pendKind == 3) {          // -> a scene (a field door, or an overworld entry)
        // Not the story flags either: $7F:0000-01FF is WRAM too and the ROM writes none of it on a load
        // (wram_load_census.md 5). The scene is built in the host's image, which already holds them, so flags
        // written during the fade-out or an overworld visit stay (gm = NULL).
        const uint8_t* gm = NULL;
        (void)fm->pendHasFlags; (void)fm->pendFlags;
        if (fm->pendStateLoc >= 0) {                         // (the debug F9: what it leaves is closed first)
          if (fm->seqOpen) fieldStageDrop(fm);
          if (fm->inWorld) fieldWorldAbandon(fm);
        }
        // Nothing to carry across the door: the active party ($2980-82), the packed battle-mode config
        // byte ($2990 bit6) and the live char sheet ($2600) are plain $7E, and $7E outlives the scene.
        fieldFree(&fm->f);
        fm->coldResetHold = 0;                          // a location is being loaded: C0/0097 runs again after it
        g_ctLzSpriteCycles = 0;                     // ...and this load's object pass owns the sprite decompressions
        // the CPU work from the vblank to C0/1B73's JSL: C0/0B86 stands at line 229 h ~295 on every field-to-field load
        // traced (5,751 master: the pad latch's 4,224, then the NMI-off stretch's start), and C0/0B86 -> the JSL is
        // 3,018-3,102 (C0/00F4's head, C0/092B, C0/1B53's arm)
        g_loadSpcBaseOn = (g_loadSpcLead == 1 && fm->audio) ? 1 : 0;   // the vblank the stretch starts after (C0/0C9A's commit)
        if (g_loadSpcBaseOn) { g_loadSpcBase = CtAudioApuCycles(fm->audio); g_loadSpcBaseF = fm->frameNo; }
        if (g_loadSpcLead && fm->audio)
          CtAudioAdvance(fm->audio, g_loadSpcLead == 2 ? OW_EXIT_SPC_LEAD : g_loadSpcLead == 3 ? STAGE_END_SPC_LEAD :
                                g_loadSpcLead == 4 ? REBOOT_SPC_LEAD : g_loadSpcLead == 5 ? STAGE_TEARDOWN_SPC_LEAD :
                                g_loadSpcLead == 6 ? GATE_WARP_SPC_LEAD : LOAD_SPC_LEAD);
        else if (fm->coldResetCyc && fm->audio) CtAudioAdvance(fm->audio, RESET_LOAD_SPC_LEAD);   // a reset's load: the scan and C0/005D first
        g_loadSpcLead = 0;
        if (!fieldLoad(&fm->assets, &fm->f, fm->pendDest, gm)) {
          static char what[64]; snprintf(what, sizeof what, "the location %03X could not be loaded", fm->pendDest & 0xFFF);
          fieldStop(what);
        } else {
          fm->noPcShot = -1;              // a reload re-arms the no-PC check below: the New Game
                                      //   reboot re-enters the same scene 0, and the window the
                                      //   user sees is that one, not the one under the shell
          fm->scene = fm->pendDest; fm->px = (fm->pendX >= 0) ? fm->pendX : fm->f.spawnX;   // pendX/Y = -1 (--reentertest) -> the
          fm->py = (fm->pendY >= 0) ? fm->pendY : fm->f.spawnY; fm->pfac = fm->pendFac; fm->pz = 1;   // dest scene's own spawn (C0/0C4C's 01;
                                                                          //   C0/9DC3 below stores the arrival's)
          // The entry law reads the arrival tile, not the foot: C0/7553 `LDA $0103 / CMP $52` (and C0/7506 the
          // $0102 twin). py is a foot anchor, `(tile*256 + $FF + 1)/16` = (tile+1)*16 whenever arrival bit 3 is
          // clear (the ChangeLocation and reboot sites), so `py / 16` would put the camera 16 px low. Each staging
          // site carries the tile it staged; an entry that has none (a --reentertest spawn) keeps the foot's tile.
          // (the map header's BG2/BG3 scroll, C0/A385-A4FB, was decoded in fieldLoad before the init: CtWramLayerScrollDecode)
          if (fm->f.vm) CtSceneLoadCameraEntry(fm->f.vm, fm->pendTileX >= 0 ? fm->pendTileX : (int)fm->px / 16,
                                                  fm->pendTileY >= 0 ? fm->pendTileY : (int)fm->py / 16);
          // The load, priced as the ROM runs it (field_cost.c ct_field_load_cycles), on the WRAM the load left -- once the
          // map header's layer bytes are in (C0/A385-A4FB's $0BC9/$0BCA, which decide C0/286C's BG3 builder: 315,802
          // cycles on loc 002) and before the host's own halves of C0/286C below write their part of the pass into it
          // (the doors, the chests' cells, the tilemap): the walk takes those arms itself, on the bytes the pass starts from.
          { long rl = 0; const uint8_t* rimg = CtBattleRom(&rl);
            fm->loadWalkCyc = (rimg && fm->f.vm) ? ct_field_load_cycles(rimg, rl, CtWramSys(fieldWram()), fm->pendDest, &fm->loadWalk) : -1;
            const char* dw = getenv("CT_LOADWALK_DUMP");   // CT_LOADWALK_DUMP=<prefix>: the WRAM the walk read, per load
            if (dw && *dw) { char fn[512]; snprintf(fn, sizeof fn, "%s_%03X.wram", dw, fm->pendDest);
              FILE* fo = fopen(fn, "wb"); if (fo) { fwrite(CtWramSys(fieldWram()), 1, 0x20000, fo); fclose(fo); } } }
          if (fm->f.vm) fieldDoorListApply("load", fm->frameNo);   // C0/286C's first JSR (the list C0/28AA just emptied)
          fieldPaletteText(CtWramSys(fieldWram()));    // C0/2887 JSR C0/70E9: the text palette and the page copy
          fieldChestPrebumpWram(CtWramSys(fieldWram()), CtWramGlb(fieldWram()), fm->scene, fm->f.C.cw, fm->f.C.ch);   // 0A50 -> A712
          fieldEntryTilemapFill(&fm->f, fm->scene);            // C0/0A73-0AC0: the entry's tilemap build + DMA
          fieldPassObjSlots();                         // C0/2872 JSR C0/6F79
          // The ROM's C0/7506 entry law (cam = clamp((arrTile-8)*16, mask $1D1A-$1D1D), 16-aligned) runs on every
          // scene load: fieldLoad seeded the new mask, and CtSceneLoadCameraEntry above seeds the camera from the
          // arrival tile.
          memset(fm->animPlay, 0, sizeof fm->animPlay); memset(&fm->pPlay, 0, sizeof fm->pPlay); memset(fm->sidePlay, 0, sizeof fm->sidePlay); memset(fm->tallPlay, 0, sizeof fm->tallPlay); memset(fm->sideShown, 0, sizeof fm->sideShown);
          fieldWideReset();
          fm->pIdleCtr = 0; fm->pBlink = 0; fm->pAnimMode = 0;        // reset the field idle-blink timer on a scene change
          // C0/0103 / C0/01CC JSR C0/7F7E -> 7F87-7F95: the load clears the whole page $7E:1D00-1DFF by DMA (C0/2DF1), the
          // controller's momentum $1D2A/$1D2B with it; this host's controller page is that page (MEASURED, leg 134, loc 0F4 -> 0F5:
          // the wind's $1D2B = 10 reached the new room's first step, the lead one pixel down).
          memset(g_collRam + 0x1D00, 0, 0x100);
          const int arrZ = fieldArrivalTileMode(&fm->f.C, fm->px, fm->py, fm->f.vm);   // C0/9DC3: $1D34, $0155 and the PCs' pairs from the
                                                          //   arrival tile (else a ladder's climb flag walks through the door)
          fm->load9dc3 = ct_load_9dc3_cycles(g_collRam[FR_PROBE_CELL_PROP0], g_collRam[FR_PROBE_CELL_PLANE], g_collRam[FR_LEAD_VEL_REQ_Y]);   // ...and its arm's cost
          if (fm->f.vm) fm->pz = CtSceneMem7E(fm->f.vm)[0x0155] & 3;  // pz mirrors the byte C0/9DC3 just stored
          else if (arrZ >= 0) fm->pz = arrZ & 3;              // (no scene VM: the value C0/9DFE stores)
          // The lead starts where its fn0 last wrote $1800/$1880: C0/42B8's arrival, or a later `8B`/`8D` in the same fn0
          // (ct_vm_objload.c pcLeadInitArm, which leaves the arrival's write to the host). The plane and $1D34 above stay the
          // arrival tile's (C0/9DDE reads $0102/$0103).
          // With no object of the party's lead ($0197 bit 7) nobody takes it: the arrival is C0/42B8's, the lead's own op.
          if (fm->f.vm && !(CtSceneMem7E(fm->f.vm)[FV_PARTY_LEAD] & 0x80)) { int L = CtScenePlayerObj(fm->f.vm);
                      if (!CtSceneLeadScriptPlaced(fm->f.vm, L, &fm->px, &fm->py)) CtSceneSetActorPosF(fm->f.vm, L, fm->px, fm->py); }
          // ...and C0/2881 -> C0/B0E6, the entry's sweep: the objects in the window are latched ($0F00,X = 80, C0:B175)
          // before any script's first visit, so one that dies on its first visit gets C0/A910's falling edge and its box
          // is cancelled. It runs where C0/286C does, C0/2848's first JSR, on the first frame of the entry ramp.
          fm->entrySweepPend = fm->f.vm != NULL;
          fm->inWorld = 0;
          if (fm->worldTest && fm->pendKind == 3) { fm->wtStage = 2;
            printf("worldtest: ENTERED location %03X at tile (%d,%d)\n", fm->pendDest, (int)fm->pendX / 16, ((int)fm->pendY - 15) / 16); }
        }
      } else if (fm->pendKind == 2) {                    // scene -> overworld (wd was set up at the trigger)
        // The $7E image is the host's for the whole run, so scene 0 -> overworld -> loc 271 -> loc 2 keeps a
        // new-game choice (the ATB selector) through both hops with nothing captured here.
        fieldFree(&fm->f);
        if (fm->pendWorld >= 0) { fm->haveWorld = worldInit(&fm->assets, &fm->wd, fm->pendWorld); fm->pendWorld = -1; }   // a world's own exit
        worldEnterAt(&fm->wd, fm->pendWX, fm->pendWY);
        // C2/012F zero-fills $0000-$00EF (`STZ $00 / MVN $00,$00` over $EF bytes) and C2/0143 `LDA #80 / STA $1C`: the
        // world opens force-blanked at brightness 0, and only a fade object (op 0x29 in the world's own script) lights it.
        // Measured on the forest hop: `$1C = 80 00` written at C2:0147 on the $0100 frame.
        if (fm->wd.wram) { fm->wd.wram[0x1C] = 0x80; fm->wd.wram[0x1D] = 0x00; }
        { long rl = 0; const uint8_t* rimg = CtBattleRom(&rl); if (rimg) CtWorldSetRom(rimg, rl); CtWorldSetIrisCircle(CtIrisCircleImage); }   // bank-$C2 VM scripts
        if (fm->ngIntro) {                               // --newgame 496-pan only: swap the base (sparse,
          if (!owBootstrapObjects()) {               // (the snapshot path: the capture's objects and camera)
            worldOverlayIntroSeed(&fm->wd);
            // ...and the camera of the same instant (saves/field_re/start_scene.state f0: $20 = 0178, $26 = 014B, $E3 = 2F, $E7 = 29).
            // From here the pan is the cutscene's own object scripts -- C2/066C / C2/0568 scroll $20/$26 and keep
            // the cells $E3/$E7 (see the ngIntro frame below) -- so the cells must be the camera's, as the ROM's are.
            uint8_t* pr = fm->wd.wram;
            for (int b = 0; b < 4; b += 2) {             // (the bootstrap path's cells are worldEnterAt's)
              pr[WR_VIEW_COL + b] = (uint8_t)(NG_PAN_START_X >> 3); pr[WR_VIEW_COL + 1 + b] = (uint8_t)(NG_PAN_START_X >> 11);
              pr[WR_VIEW_ROW + b] = (uint8_t)(NG_PAN_START_Y >> 3); pr[WR_VIEW_ROW + 1 + b] = (uint8_t)(NG_PAN_START_Y >> 11);
            }
            CtWorldTilemapBuild(&fm->wd.stm, pr);
            for (int b = 0; b < 4; b += 2) {             // (the pan starts between two cells)
              pr[WR_BG1HOFS_SHADOW + b] = (uint8_t)NG_PAN_START_X; pr[WR_BG1HOFS_SHADOW + 1 + b] = (uint8_t)(NG_PAN_START_X >> 8);
              pr[WR_BG1VOFS_SHADOW + b] = (uint8_t)NG_PAN_START_Y; pr[WR_BG1VOFS_SHADOW + 1 + b] = (uint8_t)(NG_PAN_START_Y >> 8);
            }
          }
        }
        // interactive) object seed for the intro cutscene's flock+fair spawner-master seed (pc=06CD).
        // Interactive overworld entry (ngIntro==0) leaves the sparse base seed intact -> no fair, gulls->0.
        g_owNoMarker = fm->ngIntro ? 1 : 0;              // era-OBJ suppression tracks cutscene mode ($027C=0):
        // 1 = the intro pan + its post-pan fade-out (non-interactive); 0 = an interactive overworld entry
        // (a normal door/world-exit), where the "1000 A.D." placard is allowed once the player idles >=84.
        fm->inWorld = 1; fm->worldTick = 0; fieldRingForget(); g_ringForeign = 1; fieldMapVouchForget(); fieldCharsKnown(0);
        if (fm->worldTest) { fm->wtStage = (fm->wtStage == 2) ? 3 : 1;
          printf("worldtest: on the OVERWORLD at (%d,%d), stage %d\n", fm->pendWX, fm->pendWY, fm->wtStage); }
      }
      // Arrive only once a destination has been captured (the commit lands at black; the poll further down names it).
      // Arrived -> the load's own fade-in: this frame is C0/2848's entry frame (`JSR C0/286C`, brightness 0, no C0/00BF
      // in it), so it runs no VM tick (loadFadeEntry). The port loads at once and owes the load's frames back, priced
      // from the ROM's work (disasm/notes/field_load_cost.md; the overworld loader, sec. 10, ct_lz_world_load_cycles);
      // CT_OW_LOAD_REST is only the fallback for the rest of C2's window, measured on world 0.
      // No entry ramp of the host's own: the window runs from the commit to the world counter's first tick (the first
      // NMI, the first object pass). The world's own script lights it: every bootstrap spawns a fade-in object (op 0x29
      // -> C2/2105; `29 02` on an ordinary entry, `29 06` on world 0's cutscene arm, `29 00` = a cut on the attract's
      // flyover), which steps $1D itself.
      if (fm->pendKind) {
        fieldPendingFrame(fm);   // the pending transition's frame (moved out of main() unchanged, D8)
      }
    }
  } else if (fm->fade == 3) {                             // the load: black, and nothing runs
    // The cartridge's clock (a HARNESS mode, CT_LITTAPE; never the game's): the frames the cartridge's `$0119` left 00 on.
    // A load whose own count ends within three frames of one ends on it -- the NMI-off load clock is the timing class
    // the game does not reproduce (CLAUDE.md), and a leg graded on the cartridge's clock takes its loads' lengths too.
    { int L = fieldLitTapeNext(fm->frameNo);
      int lit = 0;
      if (L >= 0 && !fm->inWorld) { int want = L - fm->frameNo; if (want >= 1 && want - fm->loadHold <= 3 && fm->loadHold - want <= 3) { fm->loadHold = want; lit = 1; } }
      int R = lit ? -1 : fieldClkTapeNext(fm->frameNo);           // ...else the cartridge's clock resumes where its load ended
      if (R >= 0 && !fm->inWorld) { int want = R - fm->frameNo; if (want >= 1 && want - fm->loadHold <= 3 && fm->loadHold - want <= 3) fm->loadHold = want; } }
    if (--fm->loadHold <= 0) {
      if (fm->inWorld) { fm->fade = 0; fm->fadeBri = 15; }        // C2's first NMI: the world's own fade object takes the screen
      else { fm->fade = 2; fm->fadeBri = 0; fm->loadFadeEntry = 1; fm->loadRamp = 1; fm->loadFadeF0 = fm->frameNo; }
    }
  } else if (fm->fade == 2) {                             // fading in
    const int landed = fm->entrySweepPend && fm->f.vm;
    if (fm->entrySweepPend && fm->f.vm) { CtScenePalSweepEntry(fm->f.vm); CtSceneOamHideLow(fm->f.vm); fm->entrySweepPend = 0; }   // C0/2848 JSR C0/286C -> C0/B0E6, B262
    if (landed) fieldNmiObjsLoad(fm);                     // ...and C0/28A4's NMI
    // C0/2848, the load's own ramp, is a loop inside the loader (C0/0094 calls it once): `JSR C0/286C / BNE ->2866`
    // ($011E != 0 skips the ramp), then 284D `INC $19`, C0/881E with $1F = 0, C0/00BF, C0/EC60 while $0119 < $0F, and
    // 2866 `STZ $1E / STZ $0407`. The counter is $0119 itself; the main loop resumes on the frame after the $0F
    // iteration.
    // ...unless its scripts met op 0xFF < $90 (C0/3FAF), whose own fade loop runs inside the C0/00BF call: $0119 is the
    // op's from its frame on (see ffPro). load_ramp_gate.md.
    if (fm->loadRamp && !fm->inWorld && fm->f.vm && (CtSceneSequence(fm->f.vm) >= 0 || CtSceneGateWarp(fm->f.vm) >= 0)) {
      fm->loadRamp = 0; fm->fade = 0;
    } else if (fm->loadRamp && !fm->inWorld && fm->f.vm) {
      uint8_t* rwi = CtWramSys(fieldWram());
      int b = rwi ? rwi[FR_INIDISP_SHADOW] : fm->fadeBri;
      // 2848 `JSR C0/286C / BNE ->2866`: C0/286C ends `LDA $1E / RTS`, so a location entered by op 0xDE/0xDF
      // ($011E = 1) runs no ramp: $0119 stays what the load left (0, C0/0BA2) and the scene lights itself, by its
      // own `F0 F4` (C0:1F3F, loc 0AD) or by a wipe (`FF 93` with C0/22D8 holding `$19 = 0F`, loc 01C; ct_vm.c
      // ctWipeFrame).
      if (fm->loadRampSkip) {                             // 284B BNE ->2866 (latched at the load, above)
        if (rwi) rwi[MR_FIELD_LOAD_RAMP_SKIP] = 0;                     // 2866 STZ $1E
        rwi[FR_PLAY_CLOCK_PAUSE] = 0;                              // 2868 STZ $0407
        fm->fade = 0; fm->loadRamp = 0; fm->fadeBri = 15;         // the scene's own $0119 (sc->bright) is what shows
        CtSceneSyncBright(fm->f.vm);
        if (fm->selftest || getenv("CT_LOADCOST")) printf("loadfade: C0/2848 skipped ($011E) -- $0119=%02X vmb=%d, main loop resumes at f%d\n",
                             rwi[FR_INIDISP_SHADOW], CtSceneBright(fm->f.vm), fm->frameNo);
      }
      else if (b >= 0x0F) {                                // 2860: the $0F iteration has already run -> main loop
        if (rwi) rwi[MR_FIELD_LOAD_RAMP_SKIP] = 0;                     // 2866 STZ $1E
        fm->fade = 0; fm->loadRamp = 0; fm->fadeBri = 15;         // ($0119 is $0F here -- the screen is up)
        if (fm->selftest || getenv("CT_LOADCOST")) printf("loadfade: C0/2848 ramp done -- $0119 01->0F, main loop resumes at f%d"
                             " (entry f%d, %d frames)\n", fm->frameNo, fm->loadFadeF0, fm->frameNo - fm->loadFadeF0);
      }
      // The loop's C0/00BF can make a script's `JSL $C7:0004` whose handshake holds the CPU in C7's poll (C7/0A74-0A77)
      // for frames: the iteration has not come back round to 284D. And on the frame it returns C0/EC60 still waits (`INC
      // $0152`, the NMI clears it): 284D is the next frame's. Measured on route leg 00: load_ramp_gate.md.
      else if (CtSceneMainLoopParked(fm->f.vm)) { }       // (still inside that iteration's C0/00BF: no INC)
      else { b = (b + 1) & 0xFF;                      // 284D INC $19
             if (rwi) rwi[FR_INIDISP_SHADOW] = (uint8_t)b;
             CtSceneSyncBright(fm->f.vm);                 // one byte: an init `F0 00` is ramped up by this INC,
                                                      // so an armed `F0 F4` finds its target met (loc 2: C0:1F59
                                                      // clears $0118 on the first main-loop frame, f77)
             fm->fadeBri = (b > 15) ? 15 : b; }
    } else {                                          // the overworld's entry fade, and the naming
                                                      // screen's, are bank C2's -- not derived:
      fm->fadeBri += FADE_STEP;                           // the port's own ramp stands in for them.
      if (fm->fadeBri >= 15) { fm->fadeBri = 15; fm->fade = 0; }
    }
  }
}

// The frame loop's $C3 special sequence (D8): one frame of the stage op 0xFF < $80 asked for, once its own fade is over.
void fieldSequenceFrame(FieldMain* fm) {
  uint8_t* w = CtWramSys(fieldWram());
  // C0/3FD6 `LDX #06FF / TXS` throws away whatever the field was inside, C0/2848's ramp included: its tail `2866 STZ
  // $1E / STZ $0407` never runs, so a `DE` staged by the same scripts leaves $011E = 1 for the location the sequence
  // reboots into (disasm/notes/load_ramp_gate.md). The ramp stops itself on the frame after the op; this is the same
  // stop for a request that meets no ramp.
  if (fm->loadRamp) { fm->loadRamp = 0; fm->fade = 0; }
  // C3/0038 STA $0384, once, at the jump (entry 5's: after C0/260E's waits). The byte is the overlay's from there: the
  // endings' script clears it (`F1 84 03 00`, $7E:9307) so that C3/09AB lets its last song be posted.
  if (!fm->seqOpen && !CtEntry5StageHas((uint8_t)fm->seqId)) w[FR_SEQUENCE_ENTRY] = (uint8_t)fm->seqId;
  // $7E:3003 `AND #$1F / ASL A / TAX / JSR ($3043,X)`: the operand is masked to a table index, so `FF 61` is
  // entry 1 (the staff credits) and `FF 02` entry 2 (the title); sequence_table.md is the map.
  int seqEntry = fm->seqId & 0x1F;
  // Entry 2 is opened like every other, once per request: a second `FF 02` in a run (the attract aborted by a
  // button: its world script zeroes $7F0062 and 1B1 reads 0 as "title") plays the whole title again.
  if (fm->seqId == 2 && !fm->seqOpen) {
    CtTitleIntroReset(&titleIntro);                     // $7E:3000 -> `JSR ($3043,X)` = $7E:5978
    fm->seqOpen = seqEntry + 1;
    seqCommonInitWram(w, (uint8_t)fm->seqId);
    // (the reset's sends, the setup's JSL and its spin run with the NMI off: C3/0014 `STA $4200 = 01`, the NMI on
    // only at 7E:3019 `STA $4200 = A1` after them, so they keep the listing's clock, NMI-off work's own rule)
    if (fm->audio) CtAudioSetRuleNmiOff(fm->audio, 1);
    // ...on the quiet background: C3:0014 left no NMI and no HDMA
    if (fm->audio && g_ruleAudio) CtAudioSetEngineMode(fm->audio, 2);
    g_titleWall = 0;
    int titleTimed = fm->audio && g_titleOpenSpc;            // the iteration's slice waits (above): the posts are the stretch's
    if (titleTimed) CtAudioAdvance(fm->audio, TITLE_OPEN_AT + TITLE_RESET_LEAD);
    CtTitleIntroDriverReset(&titleIntro, (uint8_t)fm->seqId);   // 30E9 JSR $3177, before the entry's setup
    if (titleTimed) CtAudioAdvance(fm->audio, TITLE_SONG_LEAD);
    CtTitleIntroSetupSound(&titleIntro); fm->seqHold = CT_TITLE_SETUP_HOLD;
    if (fm->audio) CtAudioSetRuleNmiOff(fm->audio, 0);
    if (fm->audio && g_ruleAudio) CtAudioSetEngineMode(fm->audio, 0);
    if (titleTimed) CtAudioAdvance(fm->audio, TITLE_TAIL);
    g_titleOpenSpc = 0;
    // ...and the hold is the setup's own waits: $3775 `JSL $C7:0004` is synchronous (song_load_freeze.md) and $5AAA
    // then spins on $2143, both NMI off, so the animation starts U + S frames after the post (title_intro.md). The
    // loader clock prices them where the SPC's state at the post is the console's; an unpaced run keeps the power-on
    // figure.
    { static int ls = -1; if (ls < 0) ls = getenv("CT_AUDIO_LOCKSTEP") ? 1 : 0;
      if (fm->audio && hostSoundInstant()) fm->seqHold = 0;   // (instant uploads: the song lands at once, the picture with it)
      else if (titleTimed) {
        // the whole stretch at phase 0 past the vblank: its frames are the boundaries it crosses
        long long W = TITLE_OPEN_AT + TITLE_RESET_LEAD + TITLE_SONG_LEAD + TITLE_TAIL + g_titleWall;
        fm->seqHold = (int)(W / LD_FRAME_MASTER);
      }
      else if (fm->audio && (ls || g_sndPaced || g_ruleAudio)) fm->seqHold = g_titlePostFrames + g_titleSpinFrames; }
  }
  // CT_STAGE_HANDOFF_WRAM=<path>: the 128 KB a native stage opens on (before its C3:0000), to diff against the cartridge's
  // (ct.exe --xlatentries / --peek); `stage-handoff: frame F $0384=XX` names the frame (tools/stage_rule_cmp.py).
  int seqWasOpen = fm->seqOpen;
  if (fm->seqId != 2 && !fm->seqOpen) { const char* hp = getenv("CT_STAGE_HANDOFF_WRAM");
    if (hp) { FILE* hf = fopen(hp, "wb"); if (hf) { fwrite(w, 1, 0x20000, hf); fclose(hf); } }
    // CT_STAGE_HANDOFF_VRAM=<path>: the VRAM a stage opens on (the field's image, g_fieldVram) and the live CGRAM page
    // $7E:2200 -- 64 KB + 512 bytes, the cartridge --peek's .vram / .oam layout (tools/entry3_stage_cmp.py).
    const char* vp = getenv("CT_STAGE_HANDOFF_VRAM");
    if (vp && *vp) { FILE* vf = fopen(vp, "wb");
      if (vf) { fwrite(g_fieldVram, 2, 0x8000, vf); fwrite(w + 0x2200, 1, 0x200, vf); fclose(vf);
                printf("stage-handoff: vram+cgram of loc %03X -> %s\n", fm->scene, vp); } } }
  // The race: `FF 00` / `FF 09` (entries 0 and 9 are one routine, $7E:3B48) and the attract's `FF 60` ($0384 bit 6).
  // seq_race.c runs the whole stage over the host's WRAM and ends in the teardown's reboot into the staged location;
  // its opening is priced like the other entries' (CtRaceStageSetupCycles; sequence_table.md sec. 12).
  if (fm->seqId != 2 && !fm->seqOpen && (seqEntry == 0 || seqEntry == 9)) {
    CtRaceIo rio = raceIoFor(w);
    stagePicOpen(); rio.pic = &g_stagePic;
    g_raceOpening = 1; g_raceOpenPostMaster = 0; g_raceDeferredN = 0;
    stageOpenSpcLead(fm->audio, fm->seqId);
    int opened = CtRaceStageOpen(w, (uint8_t)fm->seqId, &rio) == 0;
    g_raceOpening = 0;
    if (opened) {
      fm->seqOpen = seqEntry + 1; fm->raceOn = 1; fm->raceEnded = 0;
      long orl = 0; const uint8_t* orb = CtBattleRom(&orl);
      if (orb && orl > 0x3E0005) {
        uint32_t osrc = 0xC30000u | CtRomByte(orb, orl, 0x3E0003) | ((uint32_t)CtRomByte(orb, orl, 0x3E0004) << 8);
        long oc = ct_lz_rom_cycles(orb, (size_t)orl, ct_lz_hirom_offset(osrc), 0);
        long od = 8L * (0x100 + 0x1500 + 0x200), os = CtRaceStageSetupCycles((uint8_t)fm->seqId);
        long sp = (long)g_raceOpenPostMaster;
        if (oc > 0) fm->seqHold = (int)((oc + od + os + sp) / CT_LOAD_FRAME_CYCLES);
        printf("sequence: entry %d (the race) opening at f%d -- %ld + %ld + %ld + the song's %ld cycles = %d black frame(s)\n",
               seqEntry, fm->frameNo, oc, od, os, sp, fm->seqHold);
      }
    } else printf("sequence: entry %d -- the native race declined (CtRaceStageOpen)\n", seqEntry);
  }
  // The ending (stage 1: its logic). Entries 10, 11, 14, 15 (`FF 2A` / `FF 2B`, `FF 2E` / `FF 2F`) are one setup,
  // $7E:8538: seq_ending.c runs the stage over the host's WRAM (bit 5: no driver reset); the opening is priced per
  // entry (CtEndingStageSetupCycles; sequence_table.md sec. 13). All four draw their picture (CtEndingPicHas;
  // ending-ff2a/ff2b/ff2e/ff2f-picture-native-vs-oracle).
  if (fm->seqId != 2 && !fm->seqOpen && CtEndingStageHas((uint8_t)fm->seqId)) {
    CtRaceIo rio = raceIoFor(w);
    if (CtEndingPicHas((uint8_t)fm->seqId)) { stagePicOpen(); rio.pic = &g_stagePic; }
    g_raceDeferredN = 0;                         // (its setup NMI's posts: raceSndPost)
    stageOpenSpcLead(fm->audio, fm->seqId);
    if (CtEndingStageOpen(w, (uint8_t)fm->seqId, &rio) == 0) {
      fm->seqOpen = seqEntry + 1; fm->endOn = 1; fm->endEnded = 0;
      long orl = 0; const uint8_t* orb = CtBattleRom(&orl);
      if (orb && orl > 0x3E0005) {
        uint32_t osrc = 0xC30000u | CtRomByte(orb, orl, 0x3E0003) | ((uint32_t)CtRomByte(orb, orl, 0x3E0004) << 8);
        long oc = ct_lz_rom_cycles(orb, (size_t)orl, ct_lz_hirom_offset(osrc), 0);
        long od = 8L * (0x100 + 0x1500 + 0x200), os = CtEndingStageSetupCycles((uint8_t)fm->seqId);
        if (oc > 0) fm->seqHold = seqOpeningHold(oc, os);
        printf("sequence: entry %d (the ending) opening at f%d -- %ld + %ld + %ld cycles = %d black frame(s)\n",
               seqEntry, fm->frameNo, oc, od, os, fm->seqHold);
      }
    } else printf("sequence: entry %d -- the native ending declined (CtEndingStageOpen)\n", seqEntry);
  }
  // Entry 3 from the story (stage 1: its logic): `FF 23` in scenes 102-107; the teardown reboots into the Epoch's
  // world 1F6. The attract's `FF 63` (bit 6) is the same stage on its other arm. Priced like the others
  // (sequence_table.md sec. 14).
  if (fm->seqId != 2 && !fm->seqOpen && CtEntry3StageHas((uint8_t)fm->seqId)) {
    CtRaceIo rio = raceIoFor(w);
    stagePicOpen(); rio.pic = &g_stagePic;                      // its picture (stage 2, seq_entry3pic.c)
    g_raceDeferredN = 0;                         // (its setup NMI's posts: raceSndPost)
    stageOpenSpcLead(fm->audio, fm->seqId);
    if (CtEntry3StageOpen(w, (uint8_t)fm->seqId, &rio) == 0) {
      fm->seqOpen = seqEntry + 1; fm->endOn = 2; fm->endEnded = 0;
      long orl = 0; const uint8_t* orb = CtBattleRom(&orl);
      if (orb && orl > 0x3E0005) {
        uint32_t osrc = 0xC30000u | CtRomByte(orb, orl, 0x3E0003) | ((uint32_t)CtRomByte(orb, orl, 0x3E0004) << 8);
        long oc = ct_lz_rom_cycles(orb, (size_t)orl, ct_lz_hirom_offset(osrc), 0);
        long od = 8L * (0x100 + 0x1500 + 0x200), os = CtEntry3StageSetupCycles((uint8_t)fm->seqId);
        if (oc > 0) fm->seqHold = seqOpeningHold(oc, os);
        printf("sequence: entry %d (the story's panorama) opening at f%d -- %ld + %ld + %ld cycles = %d black frame(s)\n",
               seqEntry, fm->frameNo, oc, od, os, fm->seqHold);
      }
    } else printf("sequence: entry %d -- the native entry 3 declined (CtEntry3StageOpen)\n", seqEntry);
  }
  // Entry 4 (stage 1: its logic). `FF 24` in scene 301 after the Black Tyranno (obj21 fn3, glb[236] bit 7 set):
  // Lavos falls through space onto the planet, the two scripts run to their end and the teardown reboots into 301, whose
  // obj0 fn1 now hides Azala and the Tyranno. Priced like the others: the overlay's C3/0557 cycles, the init's DMAs, the
  // setup's 1938002 (sequence_table.md sec. 15).
  if (fm->seqId != 2 && !fm->seqOpen && CtEntry4StageHas((uint8_t)fm->seqId)) {
    CtRaceIo rio = raceIoFor(w);
    stagePicOpen(); rio.pic = &g_stagePic;                      // its picture (stage 2, seq_entry4pic.c)
    g_raceDeferredN = 0;                         // (its setup NMI's posts: raceSndPost)
    stageOpenSpcLead(fm->audio, fm->seqId);
    if (CtEntry4StageOpen(w, (uint8_t)fm->seqId, &rio) == 0) {
      fm->seqOpen = seqEntry + 1; fm->endOn = 3; fm->endEnded = 0;
      long orl = 0; const uint8_t* orb = CtBattleRom(&orl);
      if (orb && orl > 0x3E0005) {
        uint32_t osrc = 0xC30000u | CtRomByte(orb, orl, 0x3E0003) | ((uint32_t)CtRomByte(orb, orl, 0x3E0004) << 8);
        long oc = ct_lz_rom_cycles(orb, (size_t)orl, ct_lz_hirom_offset(osrc), 0);
        long od = 8L * (0x100 + 0x1500 + 0x200), os = CtEntry4StageSetupCycles();
        if (oc > 0) fm->seqHold = seqOpeningHold(oc, os);
        printf("sequence: entry %d (Lavos falls) opening at f%d -- %ld + %ld + %ld cycles = %d black frame(s)\n",
               seqEntry, fm->frameNo, oc, od, os, fm->seqHold);
      }
    } else printf("sequence: entry %d -- the native entry 4 declined (CtEntry4StageOpen)\n", seqEntry);
  }
  // Entry 5 (stage 1: its logic). Not an `FF` op: `$0139 = 0B`, C0/21E1's entry 0B (C0/260E, ct_vm.c) requests A =
  // 85. Its opening is NOT the others' NMI-off load: C3:003B `BIT #80` turns the NMI back on before the overlay's
  // C3/0557, so the frames are the waits alone: C0/260E's two C0/EC60 and the `JSR $31B0`s (sequence_table.md sec.
  // 17).
  if (fm->seqId != 2 && !fm->seqOpen && CtEntry5StageHas((uint8_t)fm->seqId)) {
    CtRaceIo rio = raceIoFor(w);
    stagePicOpen(); stagePicFieldRegs(w); rio.pic = &g_stagePic;   // its picture (seq_entry5pic.c): the room's, kept
    memcpy(g_e5Hold, fm->fb, sizeof g_e5Hold);                     // (the opening's picture: the field's last)
    uint8_t e5List[13]; const int e5Enemies = fieldEnemyList0617(fm->f.vm, e5List);   // (C0/024C's, on the field's WRAM)
    g_raceDeferredN = 0;                         // (its setup NMI's posts: raceSndPost)
    stageOpenSpcLead(fm->audio, fm->seqId);
    const uint8_t e5Was0384 = w[FR_SEQUENCE_ENTRY];
    if (CtEntry5StageOpen(w, (uint8_t)fm->seqId, &rio) == 0) {
      w[FR_SEQUENCE_ENTRY] = e5Was0384;                    // (C3/0038's store comes after C0/260E's waits: e5FieldWaits)
      fm->seqOpen = seqEntry + 1; fm->endOn = 6; fm->endEnded = 0;
      long orl = 0; const uint8_t* orb = CtBattleRom(&orl);
      if (orb && orl > 0x3E0005) {
        uint32_t osrc = 0xC30000u | CtRomByte(orb, orl, 0x3E0003) | ((uint32_t)CtRomByte(orb, orl, 0x3E0004) << 8);
        long oc = ct_lz_rom_cycles(orb, (size_t)orl, ct_lz_hirom_offset(osrc), 0);
        long od = 8L * (0x100 + 0x1500 + 0x200), os = CtEntry5StageSetupCycles();
        // 260E's two EC60, then 710F and 3010 JSR $31B0 -- and between the two EC60, C0/2628 `JSR C0/024C`: with no
        // enemy (`$019D` = 80) 0253 `LDA $9D / BMI` takes C0/034B, the regroup, whose tail `BRL C0/00EB` waits a
        // frame (with one the call returns at once: 0257-027D). sequence_table.md sec. 17.
        fm->seqHold = 2 + (e5Enemies == 0 ? 1 : 0) + 2;
        fm->e5FieldWaits = 2 + (e5Enemies == 0 ? 1 : 0); fm->e5Seq = fm->seqId;   // (the open frame and the next: the field's NMI, the clock ticks)
        printf("sequence: entry %d (the vortex after Magus) opening at f%d -- %ld + %ld + %ld cycles = %d black frame(s)\n",
               seqEntry, fm->frameNo, oc, od, os, fm->seqHold);
      }
    } else printf("sequence: entry %d -- the native entry 5 declined (CtEntry5StageOpen)\n", seqEntry);
  }
  // Entry 7 (stage 1: its logic). `FF 07` in scene 476 (loc 1DC, the Day of Lavos after the lost final battle; obj1's
  // loop with glb[170] bit 5 set): the script runs to its endless yield, task $63D5 waits for a pad press, and 128 frames
  // after it $63F5 resets the console (`JML $00FF00` -> C0/FF00 -> FD/C000: the cold init, back to the title). Priced like
  // the others: the overlay's C3/0557 cycles, the init's DMAs, the setup's 2534972 (sequence_table.md sec. 16).
  if (fm->seqId != 2 && !fm->seqOpen && CtEntry7StageHas((uint8_t)fm->seqId)) {
    CtRaceIo rio = raceIoFor(w);
    stagePicOpen(); rio.pic = &g_stagePic;                      // its picture (stage 2, seq_entry7pic.c)
    g_raceDeferredN = 0;                         // (its setup NMI's posts: raceSndPost)
    stageOpenSpcLead(fm->audio, fm->seqId);
    if (CtEntry7StageOpen(w, (uint8_t)fm->seqId, &rio) == 0) {
      fm->seqOpen = seqEntry + 1; fm->endOn = 4; fm->endEnded = 0;
      long orl = 0; const uint8_t* orb = CtBattleRom(&orl);
      if (orb && orl > 0x3E0005) {
        uint32_t osrc = 0xC30000u | CtRomByte(orb, orl, 0x3E0003) | ((uint32_t)CtRomByte(orb, orl, 0x3E0004) << 8);
        long oc = ct_lz_rom_cycles(orb, (size_t)orl, ct_lz_hirom_offset(osrc), 0);
        long od = 8L * (0x100 + 0x1500 + 0x200), os = CtEntry7StageSetupCycles();
        if (oc > 0) fm->seqHold = seqOpeningHold(oc, os);
        printf("sequence: entry %d (the Day of Lavos) opening at f%d -- %ld + %ld + %ld cycles = %d black frame(s)\n",
               seqEntry, fm->frameNo, oc, od, os, fm->seqHold);
      }
    } else printf("sequence: entry %d -- the native entry 7 declined (CtEntry7StageOpen)\n", seqEntry);
  }
  // Entry 6 (stage 1: its logic). `FF 26` in scene 432 (loc 1B0, the Epoch's cockpit after the time gauge's 1999
  // A.D.; obj11 fn3 with glb[186] bit 7): the Epoch dives into Lavos's shell, the scripts run to their end ($34E3) and the
  // teardown reboots into loc 1DA, which obj11 staged (`CHANGELOC 1DA`). Priced like the others: the overlay's C3/0557
  // cycles, the init's DMAs, the setup's 5216178 (sequence_table.md sec. 17).
  if (fm->seqId != 2 && !fm->seqOpen && CtEntry6StageHas((uint8_t)fm->seqId)) {
    CtRaceIo rio = raceIoFor(w);
    stagePicOpen(); rio.pic = &g_stagePic;                      // its picture (stage 2, seq_entry6pic.c)
    g_raceDeferredN = 0;                         // (its setup NMI's posts: raceSndPost)
    stageOpenSpcLead(fm->audio, fm->seqId);
    if (CtEntry6StageOpen(w, (uint8_t)fm->seqId, &rio) == 0) {
      fm->seqOpen = seqEntry + 1; fm->endOn = 5; fm->endEnded = 0;
      long orl = 0; const uint8_t* orb = CtBattleRom(&orl);
      if (orb && orl > 0x3E0005) {
        uint32_t osrc = 0xC30000u | CtRomByte(orb, orl, 0x3E0003) | ((uint32_t)CtRomByte(orb, orl, 0x3E0004) << 8);
        long oc = ct_lz_rom_cycles(orb, (size_t)orl, ct_lz_hirom_offset(osrc), 0);
        long od = 8L * (0x100 + 0x1500 + 0x200), os = CtEntry6StageSetupCycles();
        if (oc > 0) fm->seqHold = seqOpeningHold(oc, os);
        printf("sequence: entry %d (the Epoch into Lavos) opening at f%d -- %ld + %ld + %ld cycles = %d black frame(s)\n",
               seqEntry, fm->frameNo, oc, od, os, fm->seqHold);
      }
    } else printf("sequence: entry %d -- the native entry 6 declined (CtEntry6StageOpen)\n", seqEntry);
  }
  if (fm->seqId != 2 && !fm->seqOpen) {
    fm->seqOpen = CtTitleIntroResetStage(&titleIntro, seqEntry) ? seqEntry + 1 : -1;
    if (fm->seqOpen > 0) { seqCommonInitWram(w, (uint8_t)fm->seqId);  // a native entry: the overlay's init is ours to make
                       CtTitleIntroDriverReset(&titleIntro, (uint8_t)fm->seqId); }   // (30E9: skipped for $0384 bit 5)
    // ...and its opening costs frames: C3/0014 (`LDA #01 / STA $4200`, no NMI), C3/0056-006F's overlay decompression
    // (JSL C3/0557), then the common init ($3063) and the entry's setup, all black. Priced: ct_lz_rom_cycles, the
    // setup's (CtTitleIntroStageSetupCycles) and the init's three DMAs at eight cycles a byte, over
    // CT_LOAD_FRAME_CYCLES.
    if (fm->seqOpen > 0) { long orl = 0; const uint8_t* orb = CtBattleRom(&orl);
      if (orb && orl > 0x3E0005) {
        uint32_t osrc = 0xC30000u | CtRomByte(orb, orl, 0x3E0003) | ((uint32_t)CtRomByte(orb, orl, 0x3E0004) << 8);       // C3/0056 LDA $FE0003
        long oc = ct_lz_rom_cycles(orb, (size_t)orl, ct_lz_hirom_offset(osrc), 0);      // dst $7E: the even arm
        long od = 8L * (0x100 + ((fm->seqId & 0x80) ? 0x14E0 : 0x1500) + 0x200);         // $3092 / $30BD / $3843 DMAs
        long os = CtTitleIntroStageSetupCycles(seqEntry);
        if (oc > 0) fm->seqHold = (int)((oc + od + os) / CT_LOAD_FRAME_CYCLES);
        printf("sequence: entry %d opening at f%d -- %ld cycles of C3/0557 + %ld DMA + %ld setup = %d black frame(s)\n",
               seqEntry, fm->frameNo, oc, od, os, fm->seqHold);
      } }
  }
  if (fm->seqOpen > 0 && !seqWasOpen && fm->seqId != 2) {
    fm->seqOpenFrame = fm->frameNo;
    if (getenv("CT_STAGE_HANDOFF_WRAM")) printf("stage-handoff: frame %d $0384=%02X -> %s\n", fm->frameNo, fm->seqId, getenv("CT_STAGE_HANDOFF_WRAM"));
  }
  if (fm->seqSeen != fm->scene) { fm->seqSeen = fm->scene;
    char seqMsg[96];
    snprintf(seqMsg, sizeof seqMsg, " = sequence-table entry %d, and the overlay's machine plays it.", seqEntry);
    printf("sequence: op-0xFF %02X -> JML $C3:0000 ($0384=%d)%s (at f%d)\n", fm->seqId, fm->seqId,
           fm->seqId == 2 ? " = the TITLE screen ($7E:5978), and the overlay's machine plays it."
         : fm->seqOpen > 0 ? seqMsg
                       : " -- overlay not ported: holding.", fm->frameNo);
    /* (the title's setup sound and hold happen at its open, above) */ }
  if (fm->seqId == 2) {
    // The exit is the overlay's: $7E:5B99 leaves on any button, latches so it fires once, installs $7E:34AB and
    // only then decides about $7F0060 (`BIT #$30`: holding L or R suppresses it, which drops the boot into the
    // attract demo). $34AB hands over to $34C2, which walks the brightness 15 -> 0 and sets $7E:0000 fifteen
    // frames later. The host hands the machine the pad and reads what it decided.
    if (!fm->seqBri0) fm->seqBri0 = titleIntro.bri;             // full brightness, before any fade
    CtTitleIntroInput(&titleIntro, CtJoypadPort(fm->padSerial));   // $4218 raw, as C3/0A8E puts it in $0002: any button
    if (titleIntro.exitFlag && !w[0x10000 + 0x60]) {    // 7E:5BB5 LDA #01 / STA $7F0060
      w[0x10000 + 0x60] = 1;
      printf("sequence: START -> $7F0060=1, reboot into loc %03X\n", w[MR_FIELD_LOCATION] | (w[MR_FIELD_LOCATION + 1] << 8));
    }
    // (The fade's end, $34C2 setting $7E:0000, is taken in its own frame, below with the native stages'.)
    if (!titleIntro.done && titleIntro.bri == fm->seqBri0) fm->seqFadeAt = titleIntro.frame;
  } else if (fm->seqOpen > 0 && (fm->raceOn || fm->endOn)) {
    // The native stages' end is taken in the frame of the NMI that ended (below, after the frame's picture), except the
    // Day of Lavos' console reset, whose cold init is this frame's (coldResetReq, below).
    if (fm->endOn == 4 && fm->endEnded) {
      CtRaceIo rio = raceIoFor(w);
      CtEntry7StageClose(w, &rio);
      CtSceneSequenceDone(fm->f.vm);
      fm->coldResetReq = 1; fm->coldResetWhy = "7E:63FA JML 00:FF00";   // $63F5's `JML $00FF00`: the console's reset (C0/FF00 ->
      printf("sequence: the Day of Lavos ended -> reset\n");    //   FD/C000) -- the cold init below, not $0100's reboot
      fm->seqOpen = 0; fm->endOn = 0; fm->endEnded = 0;
    }
  }   // (every other entry's end, the plain fade $7E:34E3, is taken in its own frame too: below)
}

// The frame loop's menu block (D8): one frame of the field menu, the shop, the naming, the save point, the exchange
// and the loader shell while menuPhase is up and the field is not held.
static void fieldMenuFrameEnd(FieldMain* fm);
void fieldMenuPhaseFrame(FieldMain* fm) {
    if (g_mbOn) mbDrain();                               // the menu NMI's C2/8663: the records the last frame queued
    mbDumpAt(fm->frameNo);                                   // CT_MENUBUF_DUMP (docs/DEBUG_SURFACE.md)
    // (Over the world map too: fieldFree ran at the hop, but the menu program is the same one, on the same s7 / glb.)
    if (fm->menuPhase == 2) {                                  // the shell's frame count (see menuShellF)
      fm->menuShellF++;
      if (fm->menuShellF == fm->menuShellS0 - 1 && !fm->inWorld) fm->s7[FR_PLAY_CLOCK_PAUSE] = 0;   // C2/8073 `STZ $0407` (the overworld never set it)
      // C2/C32E's FC4C ($6E00-$6FFF <- $7E:4E00, the menu's BG3 rows 48-63): the ribbon's panel for tab $0411 = 3
      // (C2/9B54 -> C2/C2FF, run by C2/9A13, the ribbon's build, and C2/9A70, a move onto it), screen 4 behind it. The
      // port keeps no $7E:4E00: those words are not known (fieldRingMenuOpen).
      if (!fm->inWorld && (fm->menuScreen == 4 || (fm->menuScreen == 0 && fm->menuOpt == 3))) fieldRingSpan(0x6E00, 0x6FFF, 0);
    }
    // The pad latch: the menu's NMI (C2/844D JSR C2/8473), or the field's under the entry fade and the resume.
    const int menuNmi = (fm->menuPhase == 2 && fm->menuShellF >= fm->menuShellS0) || fm->menuPhase == 4;
    // The init chain (C .. C+15) has the NMI off: no latch, and C2/807F-8083 leaves 1 in both repeat counters as it ends, so what
    // is held then repeats at the menu's first latch. (C2/940D's fill cleared $0D18 and $0D19.)
    if (menuNmi) fieldPadMenuNmi(fm->padSerial, fm->frameNo);
    else if (fm->menuPhase != 2) fieldPadNmi(fm->padSerial);
    else if (fm->menuShellF == fm->menuShellS0 - 1) {
      fm->s7[FR_PAD_REPEAT_RELOAD] = fm->s7[FR_PAD_REPEAT_COUNT] = 1;
      fm->s7[MR_FAST_SCROLL_REQ] = fm->s7[MR_PAD_REPEAT_RATE] = 0;
    }
    // C2/8473 polls the reset on every screen. The NMI is off through the init chain (C .. C+15) and the caller's reload (phase 5).
    if (fieldSoftReset(fm, (fm->menuPhase == 2 && fm->menuShellF < fm->menuShellS0) || fm->menuPhase == 5)) {
      memset(fm->fb, 0, (size_t)CAMW * CAMH * 3);
      fieldMenuFrameEnd(fm);
      return;
    }
    // $7E:0D00, C2/8ECC's RNG cursor: C2/842F increments it in the menu's NMI, so once per frame from the first menu
    // NMI (S0 = C+16) through the close's fade-out; C2/940D's WRAM fill zeroed it at the switch (after the RTL C0/0905
    // puts the field's byte back).
    if (menuNmi) {
      fm->menuRngCur = (fm->menuRngCur + 1) & 0xFF;
      fm->s7[0x0D00] = (uint8_t)fm->menuRngCur;
    }
    // The NMI-path clock (C2/85AE): paused by $0407 = FF through the X path's entry fade; no NMI at all through the
    // init chain (C..C+15) and through the field's reload (phase 5); live from S0 on and during the field fade-in.
    if (!(fm->menuPhase == 2 && fm->menuShellF < fm->menuShellS0) && fm->menuPhase != 5)
      CtMenuClockTick(fm->s7);
    // The bag hidden while the items are confiscated ($0D7E = FF, C2/9875): the Equip and Item screens' substates C2/A11A /
    // C2/ADD0 `JSR C2/90FC` -- `$2400-$25FF -> $7E:9B96` (MVN, $200 bytes), then the ids `$2400-$24FF` zeroed (STZ / MVN
    // $FD) -- and their exits C2/A101 / C2/ADC3 (C2/9B71's dispatch by $0411) `JSR C2/9121`, the $200 bytes back. Here a frame
    // after the screen's entry (the cartridge: $67 = 2 at f67421, the clear at f67422; leg 125) and at its exit.
    { int inBag = fm->menuPhase == 2 && (fm->menuScreen == 1 || fm->menuScreen == 2);
      if (inBag && !fm->menuBagHidden && fm->s7[MR_BAG_CONFISCATED]) {
        memcpy(fm->s7 + 0x9B96, fm->s7 + 0x2400, 0x200); memset(fm->s7 + 0x2400, 0, 0x100); fm->menuBagHidden = 1;
      } else if (!inBag && fm->menuBagHidden) { memcpy(fm->s7 + 0x2400, fm->s7 + 0x9B96, 0x200); fm->menuBagHidden = 0; } }
    // The exchange's BG3 wave task (C2/CECE -> FF/F716): every second frame from P, through the close's fade and its
    // `$2141` wait, until the `11` post's JSLs hold the CPU (no step on the frame the close posts `11`). The task is the
    // menu's: after C2/82B2's RTL nothing steps it, and `$0D0C` / `$0D0E` / `$0F10` / `$0F11` are the caller's again
    // (C0/0905's restore). Measured on playthrough leg 156: menu2_form_screen.md.
    if (fm->menuExchOn && (fm->menuPhase == 2 || fm->menuPhase == 4) && fm->menuExchWaveP >= 0 && fm->frameNo > fm->menuExchWaveP && !((fm->frameNo - fm->menuExchWaveP) & 1) &&
        fm->menuExchSong != 2 && !fm->menuExchHold &&
        !(fm->menuPhase == 4 && fm->menuBri <= 0 && fm->menuExchSong == 1 && !menuExchBusy())) {
      long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
      CtMenuExchWaveTick(fm->s7, rom, rl);
    }
    if (fm->menuPhase == 1) {                                  // entry fade: 15 frames, 1 step/frame (C0/1949)
      // menuT = k on the frame of the k-th `DEC $19` ($0119 = 15 - k): the X path's first DEC is the edge frame itself
      // (C0/193E), the shop's the next main-loop iteration (C0/0C76 -> C0/0CCE). The frame's picture is $0119 = 15 - k;
      // the switch C (C0/1958 force blank + `JSL $C2:8000`) is the frame after the 15th DEC, k = 16 (menu_shell_timing.md
      // sec. 4.1/4.2).
      fm->menuT++;
      // ...and the fade's own frame work: the X path's iteration is `DEC $19 / JSL FD/C2C1 / JSR C0/EC60` (C0/1949-1953,
      // $0153 flips), the shop's `DEC $19 / JSR C0/881E / JSL FD/FFF7 / JSR C0/EC60` (C0/0CD4-0CE5, the colour records
      // tick), and under both the field's IRQ steps the tiles. Only the switch's frame comes here on the field (the
      // fade's own frames, the edge's included, are fieldEntry's).
      if (fm->f.vm && fm->menuT >= 1 && fm->menuT <= 15) {
        if (!MENU_VIA_C8()) CtHdmaTableBuild(fm->s7);
        else fieldColourRecords(fm->s7);
        fieldIrqTiles(fm->f.sd, fm->s7, fm->frameNo);
        // ...ending in `JSR C0/EC60` (C0/1953 / C0/0CE5): the idle counter $0158 counts the fade's frames.
        if (!fm->inWorld) fieldWaitEC60(fm->s7);
      }
      int bri = 15 - fm->menuT; if (bri > 15) bri = 15; if (bri < 0) bri = 0;
      // ...and the byte itself: C0/1949 / C0/0CD4 / C0/19B2 `DEC $19`. The field is halted under the fade, so nothing
      // reads it before the resume's C0/2829 puts it back up.
      if (fm->f.vm && !fm->inWorld && fm->menuT >= 1) { fm->s7[FR_INIDISP_SHADOW] = (uint8_t)bri; CtSceneSyncBright(fm->f.vm); }
      g_frameScreen = (CtFrameScreen){ .level = bri, .levelOver = 15, .over = 0, .blankFrom = CAMH, .motLevel = bri };   // (the frame's screen part)
      for (size_t i = 0; i < (size_t)CAMW * CAMH * 3; i++) fm->fb[i] = (uint8_t)(fm->menuFb[i] * g_frameScreen.level / 15);
      if (fm->menuT >= 16) {
        fieldMenuOpenFrame(fm);   // the menu open after its 16 frames (moved out of main() unchanged, D8)
      }
    } else if (fm->menuPhase == 2 && fm->menuShellF <= fm->menuShellP) {
      fieldMenuFrame(fm);   // the menu's frame (phase 2) (moved out of main() unchanged, D8)
    } else if (fm->menuPhase == 2) {                           // the mode-1 main screen (module-owned frame)
      fieldMenuShellFrame(fm);
    } else if (fm->menuPhase == 4) {
      fieldMenuCloseFrame(fm);   // the menu's phase 4 (moved out of main() unchanged, D8)
    } else if (fm->menuPhase == 5) {                           // the reload: black, NMI off, no input, no clock
      memset(fm->fb, 0, (size_t)CAMW * CAMH * 3);
      // The cartridge's clock (the HARNESS mode, CT_LITTAPE; never the game's), as a location load's black takes it
      // (fade == 3, above): a reload whose own count ends within three frames of the cartridge's first lit frame ends on it.
      if (!fm->inWorld) { int L = fieldLitTapeNext(fm->frameNo);
        if (L >= 0) { int want = L - fm->frameNo, left = fm->menuReloadW - fm->menuReloadT;
          if (want >= 1 && want - left <= 3 && left - want <= 3) fm->menuReloadW = fm->menuReloadT + want; } }
      if (++fm->menuReloadT >= fm->menuReloadW || hostSyncFree()) {   // (free: no reload black)   // C0/2824's first INC is the next frame's
        fm->menuPhase = 3; fm->menuT = 0;
        // C0/286C's tail, `28A1 JSR C0/0B28 / 28A4 JSR C0/EC60`: C0/0B28's `JSL FD/C124 / JSL FD/C2C1 / JSL FD/C1EE`
        // builds the tables once more with $0119 still 00 (the wave's phase steps, the set bit flips; MEASURED, leg 55:
        // the cartridge's FD/C2C1 at f2983 line 24, $1DFB 00 -> 01) before its vblank wait, and the reload's last wait
        // counts one idle frame too. (FD/C124's records are fieldEntryTilemapFill's.)
        if (fm->f.vm && !fm->inWorld) { CtHdmaTableBuild(fm->s7); fieldWaitEC60(fm->s7); }
      }
    } else {                                               // resume fade-in (C0/2824: 15 frames, field
      fm->menuT++;                                             // still frozen - synchronous EC60 loop)
      if (fm->f.vm && fm->menuT >= 1 && fm->menuT <= 15) {              // C0/2829-2839: INC $19, C0/881E, C0/00DE = `JSL FD/C2C1 /
        CtHdmaTableBuild(fm->s7);                              //   JSL FD/FFF7`, then the NMI wait -- and the IRQ's tiles
        fieldColourRecords(fm->s7);
        fieldIrqTiles(fm->f.sd, fm->s7, fm->frameNo);
        if (!fm->inWorld) fieldWaitEC60(fm->s7);                   // C0/2839 JSR C0/EC60: the idle counter counts the resume too
      }
      int bri = fm->menuT; if (bri > 15) bri = 15;
      // C0/2829 INC $19 (01 .. 0F over the resume); the byte is the scene's brightness (as fieldResume's).
      if (fm->f.vm && !fm->inWorld) { fm->s7[FR_INIDISP_SHADOW] = (uint8_t)bri; CtSceneSyncBright(fm->f.vm); }
      g_frameScreen = (CtFrameScreen){ .level = bri, .levelOver = 15, .over = 0, .blankFrom = CAMH, .motLevel = bri };   // (the frame's screen part)
      for (size_t i = 0; i < (size_t)CAMW * CAMH * 3; i++) fm->fb[i] = (uint8_t)(fm->menuFb[i] * g_frameScreen.level / 15);
      if (fm->menuT >= 15) {
        fm->menuPhase = 0; mbClose();                          // (the menu buffers' model ends with the visit)
        fm->s7[FR_PLAY_CLOCK_PAUSE] = 0;                                     // C0/2844 STZ $0407 (resume complete)
        if (fm->menuShopOn || fm->menuSavePtOn) {                  // C0/0D33-0D39: $0117 bit6 off, $0118 bit6 on -> the
          const char* what = fm->menuSavePtOn ? "savepoint" : "shop";
          fm->menuShopOn = 0; fm->menuSavePtOn = 0; fm->menuScreen = 0;   //   op's next visit steps over it (C0/3774)
          if (fm->f.vm) CtSceneShopDone(fm->f.vm);
          if (getenv("CT_SHOPTRACE")) printf("%s: f%d closed, script resumes\n", what, fm->frameNo);
        }
        if (fm->menuNameOn) {                                  // the same C0/0D33-0D39 handshake: the op's next visit
          fm->menuNameOn = 0; fm->menuScreen = 0;                  //   steps over it and the script goes on
          if (fm->f.vm) CtSceneNameDone(fm->f.vm);
          if (getenv("CT_NAMETRACE")) printf("naming: f%d closed, script resumes\n", fm->frameNo);
        }
        if (fm->menuExchOn) {                                  // C0/19EB-19F7 (the Y path's return, `C8 00`'s too): $0117
          if (fm->menuExchOn == 2 && fm->f.vm) CtSceneShopDone(fm->f.vm);   //   bit6 -> $0118 bit6, so a parked `C8 00` steps over
          if (getenv("CT_SHOPTRACE")) printf("exchange: f%d closed, party %02X %02X %02X\n", fm->frameNo,
                                             fm->s7[BR_PARTY_CHAR_ID], fm->s7[BR_PARTY_CHAR_ID + 1], fm->s7[BR_PARTY_CHAR_ID + 2]);
          fieldMenuExchDone(fm);
        }
        if (fm->menuTest) {
          printf("menutest: %s (panels %d, hp %d/%d %d/%d, resume %s)\n",
                 (fm->mtDataOk && fm->mtResumeOk && fm->mtItemOk && fm->mtStatusOk && fm->mtTechOk && fm->mtConfigOk && fm->mtFormOk && fm->mtSaveOk) ? "PASS" : "FAIL",  // + Item/Status/Tech/Config/Form/Save
                 fm->mtNp, fm->mtHp[0], fm->mtHp[1], fm->mtHp[2], fm->mtHp[3],
                 fm->mtResumeOk ? "byte-identical" : "DIVERGED");
          fm->running = 0;
        }
      }
    }
    fieldMenuFrameEnd(fm);
}

// The end of a menu's frame: its picture out, the frame count on, the headless run's stop.
static void fieldMenuFrameEnd(FieldMain* fm) {
    presentShot(fm->fb, CAMW, CAMH, fm->frameNo, (CtWramSys(fieldWram())[0x100] | (CtWramSys(fieldWram())[0x101] << 8)), "menu");
    hostPresentMot(fm->pr, fm->fb, CAMW, 0);
    if (!fm->selftest && !g_noPace) hostPace();
    fieldByteWatch(fm->frameNo); fm->frameNo++; g_sndTraceFrame = g_ctAudioTraceFrame = fm->frameNo;
    if (fm->selftest && fm->frameNo >= fm->selftestFrames) {           // safety: a stuck menu must not spin forever
      if (fm->menuTest) printf("menutest: FAIL (timeout in menuPhase %d)\n", fm->menuPhase);
      // --selftest <out.raw>: the frame just presented, as the field path's end-of-run dump would write it (that
      // dump is below the `continue`). A drive that ends on a shell screen (e.g. the boot Load list, screen $0E)
      // lands here. (--menutest's <out.raw> is its own: the menu frame at menuT 20.)
      if (fm->shot && !fm->menuTest) { FILE* fp = fopen(fm->shot, "wb"); if (fp) { uint32_t w = CAMW, h = CAMH; fwrite(&w, 4, 1, fp); fwrite(&h, 4, 1, fp); fwrite(fm->fb, (size_t)CAMW * CAMH * 3, 1, fp); fclose(fp); } }
      if (fm->menuNameOn && getenv("CT_MENUSFX_COUNT")) {      // screen $0D's tallies (the field path's summary is not
        printf("menusfx-count: %d post(s) from %d row change(s)\n", g_menuSfxPosts, g_menuSfxMoves);   // reached)
        if (g_nameSfxSeen) {
          printf("namesfx-count: %d post(s) from %d event(s), %d silent\n",
                 g_nameSfxPosts, g_nameSfxEvents, g_nameSfxSilent);
          // a reject does not close the screen (C2/E231 BNE ->E22B RTS): its other half is the screen still up
          if (fm->menuPhase == 2) {
            const uint8_t* nr = fm->s7 + BR_CHAR_NAME + (fm->menuNameId & 7) * 6;
            printf("namesfx-open: screen STILL OPEN at the last frame, record %02X%02X%02X%02X%02X%02X\n",
                   nr[0], nr[1], nr[2], nr[3], nr[4], nr[5]);
          }
        }
      }
      // The menu block ends in `continue`, so the run's selftest summary is not reached while the menu is
      // up; this is where a headless run reports where the drive navigated to (for the menu-sound checks).
      if (getenv("CT_MENUSFX_COUNT")) {
        fieldMenuSfxCount(fm);   // the CT_MENUSFX_COUNT probe (moved out of main() unchanged, D8)
      }
      fm->running = 0;
    }
}
