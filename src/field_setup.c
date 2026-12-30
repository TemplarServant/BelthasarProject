// field.c main()'s setup (field_setup.h). Moved out of field.c unchanged (docs/ROADMAP.md D8).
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
#include "field_menu.h"
#include "tables/ct_charbase.h"
#include "field_setup.h"   // (the field_*.c files: field.c split up, docs/ROADMAP.md D8)
#include "field_state.h"   // owCurtainFill
#include "field_ram.h"
#include "field_tests.h"
#include "battle_ram.h"
#include "menu_ram.h"
#include "world_ram.h"

// main()'s state before the first frame (D8): the frame loop's buffers, the animation, menu, textbox, battle, world
// and fade machines' starting values.
// The sound ports' posts (sound_port.h): each engine's JSL C7/0004, wired to this host's backend (field_sound.c,
// field_state.c, host_world.c) with the engine's own account of where the JSL begins.
static int portPostVm(void* ctx, uint8_t* mem7E, const CtSoundAt* at) { return fieldSoundPostVm(ctx, mem7E, at ? at->line : 0); }
static int portPostBattle(void* ctx, uint8_t* mem7E, const CtSoundAt* at) { (void)at; fieldSoundPost(ctx, mem7E); return -1; }   // (no clock)
static int portPostBattleRule(void* ctx, uint8_t* mem7E, const CtSoundAt* at) {
  return fieldSoundPostBattleRule(ctx, mem7E, at ? at->line : 0, at ? at->padLatch : 0);
}
static int portPostWorld(void* ctx, uint8_t* mem7E, const CtSoundAt* at) { (void)ctx; (void)at; return owSoundJsl(mem7E); }
static int portPostTitle(void* ctx, uint8_t* mem7E, const CtSoundAt* at) { (void)mem7E; (void)at; titleSoundPost(ctx); return -1; }
void fieldStateInit(FieldMain* fm) {
  fm->fb = (uint8_t*)calloc((size_t)CAMW * CAMH * 3, 1);   // zeroed: the pre-first-compose frame
                                                                // (the --menutest f0 menu freeze) is black,
                                                                // not malloc garbage - deterministic canary
  fm->sidx = (uint8_t*)malloc(CT_SPR_W * CT_SPR_H); 
  fm->front = (uint8_t*)malloc((size_t)FIELD_WMAX * CAMH);   // per-frame: pixels a prio-3 sprite half covers
   memset(fm->animPlay, 0, sizeof fm->animPlay);   // per-actor scripted playback
  memset(fm->sidePlay, 0, sizeof fm->sidePlay);   // (the widescreen's side objects' own, picture only)
  memset(fm->tallPlay, 0, sizeof fm->tallPlay);   // (the extra lines' own, picture only)
  memset(fm->sideShown, 0, sizeof fm->sideShown);   // ...and which of them the sides drew last frame
  fm->objsFrame = -2; fm->objsHeld = fm->modObjsHeld = fm->objsRestored = 0;   // (no picture yet)
   memset(&fm->pPlay, 0, sizeof fm->pPlay);                // the player (idle/walk/run + idle-blink/headshake)
  fm->pIdleCtr = 0; fm->pBlink = 0;     // field idle-anim timer (C0/A1FD $58, threshold 0x2FF) + the blink-armed flag
  fm->pAnimMode = 0;                // the lead's live $1680 anim mode -- what C0/9E84's 9EA4 arm holds
  fm->pLastAf = -1;                 // ...and the assembly frame it drew (the selftest anim signature)
  fm->pLeadHold = 0; fm->pLeadShown = -1; fm->pLeadHoldAf = -1;   // the battle epilogue's $0F01 for the lead, held for the drain
  fm->pRng = 0x2C9E3D1Bu;      // advanced each frame -> the random idle-blink trigger (ROM gates on $FE00[$F8])
  fm->owExitWait = 0; fm->owExitOff = 0;              // the overworld's state 3 (C2/2402): NMIs left before $0100, and the record
  // The world's main loop inside C2/0462's `JSL C7/0004`: the NMIs go on (the object pass, the lead), but `$1BEC` stands
  // at FF (C2/045D), so C2/2ED9 refuses every request (C2/2EDE BMI), and a `$027C` = 3 the pass sets (C2/35E5) is taken up
  // only when the JSL returns. Measured on playthrough leg 72: audio_commands.md.
  fm->owMainStall = 0; fm->owMainBusy = 0; fm->owExit3Pend = 0;
  fm->owEnterCd = 0; fm->running = 1; fm->frameNo = fm->vehicleFrameBase;   // the overworld entry debounce (an A press held across an
  fm->gameOver = 0;                // battle outcome-1 with $2A1F bit5 clear -> the C0/02A0 defeat sequence
  fm->goPhase = 0;                 //   0 = not in it; 1 = (a) awaiting a button edge, world still
                                   //   ticking; 2 = (b) the screen fade, world still ticking
  fm->goBri = 15;                  //   the $0119 analogue drained one step per frame during (b)
  // ---- Battle phase (op-0xD8 handoff -> JSL C1/0000) ----
  // While battlePhase != 0 the field's per-frame pipeline is skipped, but compose/present still runs: the ROM battle plays
  // on the live field map. One CtBattleTick a frame; on the end frame fieldBattleFinish runs (ack + C0/0283), so the
  // parked op 0xD8 sees $0118 with no VM tick in between. F8 = the ROM's controller-2 debug instant end (C1/8357).
  fm->battlePhase = 0;  memset(&fm->liveHost, 0, sizeof fm->liveHost);
  fm->battleReturnHold = 0;   // frames the field's return from a battle still owes (C0/0304's reload, after the ack)
  fm->battleReturnWait = -1;  // under the rule: which of the chain's five C0/00EB this frame ends in (0 = the ack's), else -1
  fm->battleReturnStall = 0;  // ...and frames the chain spends in C7's poll inside a segment (C0/0330's sound posts)
  fm->fieldIrqPreFlip = 0;    // this frame's line-211 IRQ came before its main thread's C0/00DE flip (see the return chain)
  fm->fieldIrqLoadPrev = 0;   // the last frame was inside a location load (fade == 3): no NMI has armed this frame's IRQ
  fm->fieldIrqCommit = 0;     // this frame's iteration committed a location change (C0/0C9A): the load starts in it
  fm->battleExitPoll = 0;     // the module is in CD/0428-0436's SPC poll (CtBattleExitPoll), before CD/043E's chain
  fm->battleBootPostAt = -1;  // the rule: the host frame C1/0000 posts C0/1BAB's JSL (the entry + 2)
  fm->battleTailLeft = 0;     // frames of the module's exit tail still to run before the ack (CD/043E's upload + CD/0444)
  // The reset (C0:FF00 -> FD:C000 -> C0/000E), taken by the attract's demo battle on a button (battle.c
  // battleDemoAbortFrame). coldResetHold: the field frame loop is
  // dead until that reboot's load (the CPU is in the reset, not in C0/0097); coldResetCyc: the reset's CPU time, owed
  // as black frames by the load; battleInidisp: $2100 as the battle's NMI wrote it this frame (CD/0900-0925).
  fm->coldResetHold = 0; fm->haltColour = 0; fm->coldResetCyc = 0; fm->coldResetWall = 0; fm->battleInidisp = 0x0F;
  // ---- X-button menu (C0/1920 X edge -> C0/192F gates -> JSL C2/8000 A=1 at C0/1960; exit C2/82B4 RTL -> resume
  // C0/1964-1984) ----
  // menuPhase: 0 off; 1 = entry fade (15 frames, C0/1949 DEC $19 1/frame); 2 = the menu screen (the module owns the
  // frame); 3 = resume fade-in (C0/2824, 15 frames). During phases 1 and 3 the field is frozen (both ROM fades are
  // synchronous EC60 loops). menu_entry.md.
  fm->menuPhase = 0; fm->menuT = 0;
  // The menu shell's clock (disasm/notes/menu_shell_timing.md). menuShellF counts the frames since the switch C (the `JSL
  // $C2:8000` of C0/1960 / C0/0D18 / C2/2552): C..C+15 the NMI-off init chain, S0 = C+16 the first scheduler scan, P =
  // where C2/83B2 spawns the fade-in ($0D10 climbs over P+2..P+9, C2/83D0); the close is phases 4 (C2/83CA's fade-out) and
  // 5 (the field's reload, C0/01A5 .. C0/286C). menuBri = $0D10; the level the picture takes is the frame's screen part
  // (frame.h CtFrameScreen, filled by the shell's and the close's frames).
  fm->menuShellF = 0; fm->menuShellP = 0; fm->menuBri = 15; fm->menuReloadW = 0; fm->menuReloadT = 0;
  fm->menuFadeLive = 0;   // C2/83B2's task (slot 0) is alive: spawned at P, it ends at 15 (or at 0)
  // S0, the scheduler's first scan, as menuShellF: the init chain's NMI-off stretch (C0/0B5D .. C2/8087) crosses
  // floor(cycles / CT_FRAME_CPU_CYCLES) frame boundaries (menu_cost.h, priced at C); 16 on the overworld's path
  fm->menuShellS0 = 16;
  fm->menuFrozen = (uint8_t*)malloc((size_t)CAMW * CAMH * 3);   // the image C2/82B6's task kill freezes
  // The caller's RAM, put aside for the menu and put back after it (the menu program owns WRAM while it runs): the field's
  // C0/011B `$7E:0920-1DFF -> $7F:2000` and C0/01A5 -> C0/0905 the reverse; the overworld's C2/2E23 six blocks (kOwStash)
  // and C2/2E72 the reverse. The copies live here, not at the ROM's $7F addresses: the port keeps the field's event script
  // at $7F:2000 live. menu_shell_timing.md, menu2_overworld_entry.md.
  fm->menuStash = (uint8_t*)malloc(0x60F8);        // the larger of the two: the overworld's six blocks, 0x60F8 bytes
  fm->menuStashOw = -1;                                   // -1 none, 0 the field's block, 1 the overworld's six
  // C2/2535 -> C2/2E23 -> C2/2552: after the overworld's fade object, NMI off and the six-block stash before `JSL
  // C2:8000`. The six MVNs move 0x60F8 bytes at 7 CPU cycles a byte (three FastROM fetches of the instruction at 6
  // master cycles, the WRAM read and write at 8, two internal at 6 = 46 master cycles): 1,141,904 cycles, 3.29 of a
  // load frame's CPU (CT_LOAD_FRAME_CYCLES), so three whole black frames, C2/8000 in the fourth.
  fm->menuOwStashT = -1;
  fm->menuOpt = 0; fm->prevLBtn = 0; fm->prevRBtn = 0;   // the ribbon: selected option 0..5
  fm->menuEnterPending = 0; fm->menuEnterFirst = 0;              // C2/9A77's screen (built next frame) / its first E984 call
  fm->menuOptShown = 0; fm->menuRibbonWait = 0;                  // the hover on screen while C2/9B54 builds the new tab
  // ...and what that hover was BUILT from: the screens' cursor cells $0412-$041A as they stood at the move, before
  // C2/9A4D-9A62's STZs ($0415 $0416 $0412 $0413 $0417 $0418 $0419 $041A), with the port's own mirrors of them (the Equip
  // hover's bright member, the Save hover's panel). The move rebuilds nothing of the old tab, so its picture stays as
  // built for the builder's yields: the Item list's top row, the Tech tab, the member windows.
  memset(fm->menuHoverCells, 0, sizeof fm->menuHoverCells); fm->menuHoverStat0412 = 0; fm->menuHoverSavePanel = -1;
  // 1 = this frame's handler reaches no C2/F28D (the clock into the tilemap, $7E:3390): the TIME cells on screen are the
  // last build's. Its four callers (C2/9A3A, A0B7, A238, D3AA) and the frames that skip them: menu_shell_timing.md.
  fm->menuClockKept = 0;
  fm->menuScreen = 0;                                         // $7E0067 screen id (0 ribbon; 1..6 sub)
  // (menuShop: at file scope since the menu frame moved out of main(), D8)
  fm->menuShopOn = 0;                                         // 1 = this menu open came from a parked op 0xC8 $80-$BF
  fm->menuSavePtOn = 0;                                       // 1 = from a parked op 0xC8 with an even operand: mode 6
  // Screen $07, the party exchange (menu mode 5, C2/C7A6; menu.c CtMenuExch*): menuExchOn 1 = the field's Y (C0/1985 ->
  // C0/19A7's fade, the X path's), 2 = a parked op `C8 00` (C0/0CC7's fade, the shop's). menuExch68 is its $68 (1 the
  // picker C2/C7E0, 2 the second pick C2/C6B9), menuExchSong C2/CB8B's $0F0F (song $3E was posted), menuExchOld its $0F0E.
  fm->menuExchOn = 0; fm->menuExch68 = 0; fm->menuExchSong = 0; fm->menuExchOld = 0; fm->menuExchHold = 0;
  fm->menuExchTail = 0;                                  // screen $07's close: C2/82B2's second C2/83CA wait (no song) done
  fm->menuBagHidden = 0;
  fm->menuExchWaveP = -1;   // the frame the exchange's BG3 wave task (C2/CECE -> FF/F716) first ran: P
  // Screen $0D (op 0xC8 $C0-$FF -> mode 3, C2/808F[3]): the ATB selector and the naming keyboard are one screen of the
  // shell, C2/E1E3's substates -- 0 the router C2/E1ED, 1 the keyboard C2/E21E, 2 the selector C2/E236, 3 the naming
  // build C2/E201, 4 the "Enter a name" prompt C2/E209. menuName68 is its $68, menuNameOut C2/83CA's fade-out running
  // (the selector's confirm, C2/E264), menuNameId the character ($0A01 -> $71, C2/806B).
  fm->menuNameOn = 0; fm->menuName68 = 0; fm->menuNameOut = 0; fm->menuNameId = 0;
  // Screen $0E, the load list (op 0xC8, operand odd -> C0/0D00 `LDA #00`: mode 0). Its exits are reboots, not the
  // shell's RTL: C2/8000's blank-cart short circuit (28061 JMP C2/832F) at C, and C2/8320 after the list's A.
  // ldrRebootPend is the reboot the shell hands the field path: -1 = the new game ($0100 = 0), >= 0 = a loaded
  // slot, -2 = none.
  fm->menuLoaderOn = 0; fm->ldrRebootPend = -2;
                                                               // + L/R/A edge state (edge-detected like B)
  // $0412 = the member cursor as C2/9D17 stores it after that frame's C2/9E76 (fm->menuStat0412); the dim a frame shows is
  // the $0412 C2/9E76 read, i.e. before the store (fm->menuStatDimSlot) -- the boxes follow the hand one frame late.
  fm->menuStat0412 = 0; fm->menuStatDimSlot = 0;
  fm->menuStatSub = 0; fm->menuStatSlot = 0; fm->menuStatChar = 0;    // screen 1 (Equip/Status): sub 0=char-select
  fm->menuEqListRise = -1;   // C2/A4AF's climb into the candidate list: 4 on the A frame (C2/A518 runs before the loop's
                             // first yield), +4 a frame, -1 when done
  // ...and the way back, C2/A64D -> C2/A697 (after B, or after a commit): 36 on the press frame, -4 a frame; 36/32 are
  // the settled list (the press frame and C2/A64D's one yield), 28..4 the column coming down, 0 = the gear panel
  fm->menuEqListFall = 0;
  fm->menuEqRowsHold = 0;    // the frame the descent ends: the gear panel's list is C2/A45D's, drawn the next frame
  fm->menuEqListFresh = 0;   // the climb's last frame: the list and its hand are up, the preview (C2/A5C3) is next frame's
  fm->menuEquipSlot = 0;     // screen 1 sub 1 = Equip: slot cursor 0..3
  fm->menuEqSlide = -1;      // the entry (C2/9C4C): 0 = the A frame (C2/A71E's setup), 1..24 = C2/A7B7's steps (the 24th
                             //   also C2/A321's build), 25 = C2/9C5E's tail (blip #2 + the list), -1 = the gear select
  fm->menuEqExit = -1;       // the way back (C2/9C98): 0 = the B frame, 1 = C2/A85C's build, 2 = its setup, 3..26 = C2/A970's
                             //   steps (the 24th also C2/A2CD's member select, still without its hand), -1 = none
  fm->menuEqKey = -1;        // $84, the gear select's dirty key = $0077 + $71 (FF forces a rebuild: C2/9C4C, C2/9CEF)
  fm->menuEqA45D = 0;        // C2/9EFD yielded: the next frame is C2/A45D's (the list rebuilt, the scrollbar spawned)
  fm->menuEqLRYield = 0;     // C2/A04C yielded (an L/R member switch): the next frame is C2/9ED6's, no input read
  fm->menuEqSlideStep = 0; fm->menuEqSlideO = 0;   // C2/9F90's one-row slide: the step on screen (1..3) and its $0DAB
  fm->menuEqPrevId = -1;     // the candidate C2/A5C3 last previewed (the slide's frames skip it)
  fm->menuItemSlideStep = 0; fm->menuItemSlideO = 0;   // the Item list's one-row slide (C2/ACC3's loop), as the Equip's
  fm->menuTechListIn = fm->menuPageBits = 0;
  fm->menuTechListRan = 0;   // the Tech list's handler has run since its A (C2/BDEB's "Skill Pts" block is that handler's)
  fm->menuMemSlide = 0; fm->menuMemDir = 0;            // C2/9DAF, the member select's scroll: steps done (1..11) and its way
  fm->menuSbTask = 0;        // task slot 4 = C2/8BB8, the scrollbar (spawned by C2/8B93, killed by C2/8255 masks with 0x10;
                             //   2 = held by the Tech target's C2/B466 STZ $00D0 until C2/B4BA INC $D0: not stepped, still drawn)
  fm->prevUBtn = 0; fm->prevDBtn = 0;                             // (hand on party $0054/$0412), 1=detail; +Up/Dn edge
  // Screen 1's candidate list (ROM substate 3, C2/9CA5; menuStatSub == 2 here, menuEqCand below): the ROM keeps it
  // in $7E:0F00 (ids) / $0F62 (counts), the count in $0FC6 and the scroll in $0FC8; the host holds it because the
  // menu module only renders over $7E. Screen 3's tab and list cursor (menuTech* below): $7E:0418 (0 Single /
  // 1 Double / 2 Triple, Left/Right with wrap, C2/B520), $0F48 (the list row) and $0F4A (its scroll).
  fm->menuSaveDoWrite = 0;                                    // a Yes on the prompt falls into the same
                                                              //   C2/CF37 arm an empty slot takes
  // C2/CF37 = the write, `JSR C2/821E` (a frame), C2/D19F, `JMP C2/821E` (another); then C2/CF21 queues the rows' BG2 /
  // BG3 uploads and C2/D32C redraws the summary panel. So the old rows show two more frames, the old panel three, and a
  // Yes keeps the prompt up through the two yields (C2/CF7B -> C2/CF37, then C2/D4D5).
  memset(fm->menuSaveShowSram, 0, sizeof fm->menuSaveShowSram);
  fm->menuSaveRowsHold = 0; fm->menuSavePanelHold = 0; fm->menuSavePromptHold = 0; fm->menuSavePromptShown = 0;
  fm->menuSavePrompt = 0;                                     // screen 6 sub-state 2: the overwrite prompt.
                                                              //   0 = down; 3 = Yes, 4 = No (the ROM's $0054
                                                              //   over the same $7E:9380 node graph).
  fm->menuTechTab = 0; fm->menuTechRow = 0; fm->menuTechScroll = 0;
  fm->menuTechSlide = 0;       // the Tech list's one-row slide (C2/B78D's loop): +-1..3 = its step and way, 0 = at rest
  fm->menuTechPageTop = -1;    // ...the yield after a page (C2/B705): the old $0F4A, whose rows are still in VRAM, -1 = none
  fm->menuTechColRow = -1;     // ...the row whose participants the column still shows meanwhile, -1 = the highlighted one
  fm->menuTechTgt = 0;          // the target overlay's cursor (ROM $0054 - $0DBB)
  fm->menuTechPre = 0;          // C2/B4F7 LDA #0A / JSR C2/822B: the cast's 10-frame sleep, then C2/8F55
  fm->menuTechOvBuild = 0;      // C2/BE79 yielded after its first half (C2/BA2F): its second (C2/BEDC) runs next frame
  fm->menuTechOvFirst = 0;      // ... and it is the overlay's FIRST build: nothing of it is on screen yet (the list is)
  fm->menuTechRet = 0;          // C2/9016 is dead: C2/8F55 returns on the next frame (the MP, C2/BE79)
  memset(fm->menuTechShown, 0, sizeof fm->menuTechShown);                      // the HP/MP C2/BEDC last drew into the party panels
  fm->menuTechShownMp = -1;                                  // ... and the caster panel's MP (C2/BA2F)
  fm->menuTechShownHp = -1;                                  // ... and its HP, the same draw's
  fm->menuTechPopCurve = -1; fm->menuTechPopPool = 0;            // C2/9016's FF/CEBA index and pool (1 HP / 2 MP)
                                    // C2/8E82's numbers per party slot (-1 = none)
  fm->menuRngCur = 0;      // $7E:0D00 -- +1 every menu frame, for the whole menu
            // the list rows C2/A569 last drew, while the bag has moved
  fm->menuEqShowCount = 0;
  fm->menuEqCount = 0; fm->menuEqCell = 0; fm->menuEqScroll = 0;
  memset(fm->menuEqCand, 0, sizeof fm->menuEqCand); memset(fm->menuEqCnt, 0, sizeof fm->menuEqCnt);
  fm->menuCfgCur = 0;                                         // screen 4 (Config): the cell id 0..20 ($0054)
  fm->menuCfgSub = 1;                                         //   and its substate ($0068): 1 grid, 2 button
                                                              //   editor, 3 the Battle-Gauge 3-option row
  fm->menuSaveCur = 0;                                        // screen 6 (Save, C2/CED4): slot cursor 0..2 ($0079)
  fm->menuSaveHoverPanel = -1;                                // the ribbon's Save preview = the screen left by B (C2/D0DB)
  fm->ldrCur = -1;                                            // load screen ($0E): row cursor $0054 (0..2 slots,
  fm->ldrPrevDir = 0; fm->ldrDone = 0;                            //   3 = New Game); -1 = the shell is not up yet
  fm->seqSeen = -1;                                           // scene a $C3 sequence (op 0xFF < $90)
  fm->ldrPendSlot = -1;                                       // the list's pick: a slot, or -1 = New Game
  fm->ldrFadeF = 0;                                           // C2/8320's C2/83CA: how many steps it took
  fm->noPcVisit = 0;                                          // ...and how many have been checked
  fm->noPcShot = -1;                                          // scene whose "no PC loaded" composition
                                                              //   was already checked (once per scene)
  fm->ldrShot = -1;                                           // load screen: the cursor row whose
                                                              //   composed frame has been hashed
  // The sequence machine carries the PPU's VRAM (64 KB), so it lives in static storage rather
  // than on this frame -- there is only ever one of it, and Reset re-seeds it on every entry.
  CtTitleIntroReset(&titleIntro);
  // ...and its exit's two sound commands ($7E:34AB / $34C2) reach the SPC through the same $7E:1E00
  // mailbox and the same `JSL $C7:0004` the field VM and the battle use. Attached even without an
  // SPC: the stores still land on the WRAM page, as they do on hardware with the driver's
  // latch down, and `post` is then inert.
  { static CtSoundPort tsink; tsink.ctx = fm->audio; tsink.mail = titleSoundMail;
    tsink.post = portPostTitle; tsink.wait = titleSoundWait;
    g_titleMail = fm->f.vm ? CtSceneMem7E(fm->f.vm) : NULL;
    CtTitleIntroSetSoundSink(&titleIntro, &tsink); }
  fm->introShot = -1;                                       // last swing frame checked
  fm->seqFadeAt = 0; fm->seqBri0 = 0;                           // where $7E:34C2's brightness ramp began
  fm->seqShot = 0;                                            // the parked sequence's frame signature
  fm->seqOpen = 0;                                            // a non-title table entry is running
  fm->seqOpenFrame = 0;                                       // ...the frame its C3:0000 ran on
  fm->raceOn = 0; fm->raceEnded = 0;                              // ...as the native race (seq_race.h): open / END met
  fm->endOn = 0; fm->endEnded = 0;                                // ...as the native ending (seq_ending.h: 1), entry 3 (seq_entry3.h: 2)
                                                              //    or entry 4 (seq_entry4.h: 3)
  fm->gwN = NULL;                                        // the gate warp ($FD), native (seq_gwarp.c)
  fm->gwNState = 0;
  fm->gwOpenF = -0x7FFFFFF;                      // the frame the native warp took over on (its head's NMI was still the field's)
  fm->seqHold = 0;                                            // frames of the setup still to run
  fm->e5FieldWaits = 0; fm->e5Seq = 0; fm->e5TickFrame = -0x7FFFFFF;                                       // entry 5: C0/260E's waits still on the field's NMI (the clock)
                                                              //   before the machine's first NMI
                                                              //   (>0 = its index + 1, -1 = not ported)
                                                              //   is printed once, on its first draw
                                                              //   was announced for (-1 = none yet)
  fm->menuFormSlot = 0; fm->menuFormPick = -1;
  memset(fm->mtSprSeq, 0, sizeof fm->mtSprSeq);            /* the animating member's pose, one per menu frame */
  fm->mtSprChar = -1;                   // screen 5 (Form, C2/C621): picker slot ($0054 /
                                                             // $0F0D) + first-picked slot (-1 = none, $0F00)
  fm->menuItemRow = 0; fm->menuItemScroll = 0;                   // screen 2 (Item, C2/AA34): list cursor row 0..9 +
  fm->menuItemLabel = -1; fm->menuItemPicked = -1; fm->menuItemTgt = -1;  // scroll ($0416); label cell (-1 list, 0 Use/Move,
                                                             // 1 Organize); picked abs slot ($0F00, -1 none);
                                                             // target-select member (-1 not in it, 0..2 = $54-0x0C)
  fm->menuItemInfo = -1;       // Item substate 5: the equipment info panel's item (C2/AE91), -1 = none
  fm->menuItemSub = 2; fm->menuItemSubSeen = 0xFF;               // the Item screen's $68 (1 labels, 2 list, 3 picked, 4
                                                             //   organize) and C2/E984's copy of it, $0D17
  fm->menuTechFresh = 0;                                     // the Tech build's frame (C2/B979): no list, no bar
  fm->menuWinColour = 0;                                     // the window colour in VRAM/CGRAM (C2/C511: open + cell 6)
  fm->menuWinDim = -1;                                       // the colour the last C2/A0E7 halved into CGRAM row 4
  fm->menuCfgFresh = 0;                                      // the Config build's frame (C2/C3B5): no bar, the ribbon's
                                                             //   colour window still up ($0D13 untouched until C2/BF47)
  fm->menuItemOrg = 0;                                       // C2/AB4A: 1 = the sort's frame (C2/AB62 + its yield),
                                                             //   2 = C2/AE43's (the rows rebuilt, $54 := 0A, $68 := 1)
  memset(fm->menuItemShowBag, 0, sizeof fm->menuItemShowBag);                     // the rows on screen until C2/AE43 + FBE3 redraw them
  fm->menuItemTgtBuild = 0;                                  // C2/AF42's frames: 1 = the A's (C2/AFB5), 2 = C2/AFED's
                                                             //   (the panels), 0 = the overlay up ($0D13 bit 2)
  memset(fm->menuItemShown, 0, sizeof fm->menuItemShown);                      // the HP/MP C2/AFED last drew into the overlay's panels
  fm->menuItemPopCurve = -1; fm->menuItemPopPool = 0; fm->menuItemPopBits = 0;   // C2/9016: FF/CEBA index, 1 HP / 2 MP, $0F5D
                                    // C2/8E82 / C2/8EAB's numbers per party slot
  fm->menuItemB31C = 0;                                      // the pop-up is over: C2/B31C next frame
  fm->menuItemTabX = 0;                                      // a Tab's `$0DBD` (C2/B200): C2/B2E0 runs before C2/B31C
  fm->menuItemAllTask = 0;                                   // task slot 6 = C2/8AFD, an all-party item's three hands
  fm->menuNavHandOk = 1;                                     // C2/E954: this frame's nav hand ($0D9B was 0)
  fm->menuItemPopPal = 0x3FCB9CL;                           // the pop-up's colours: C2/8F55 FF/CB9C, C2/B2A7 FF/CBAC
  fm->menuItemPinTask = 0;                                   // task slot 6 = C2/89F2, the picked row's blinking hand
  fm->menuFormPickTask = 0;                                  // task slot 6 = C2/8A45, the Form's picked panel's hand
  fm->menuFormAnimReq = 0;                                   // C2/C805 ran this frame: its C2/C840 JSR C2/C973;
                                                             //   -1 = C2/C6E7's STZ $1811 for all seven (all still)
  fm->menuSprBuiltAtP = 0;                                  // the exchange's build played the blocks at P (C2/F643)
  fm->menuExchMhOk = 0;      // the exchange's last host (its close's fade redraws with it)
  fm->menuExchFig = 0;       // the exchange prompt's figure on screen (from P, when the task C2/F657 uploads its tiles)
  fm->menuItemAAFF = 0;                                      // C2/AAFF yielded: the next frame redraws the rows, $68 := 2
  fm->menuFb = (uint8_t*)malloc((size_t)CAMW * CAMH * 3);
  fieldMSaveClear();
              // --menutest: press-instant vs resume-instant fidelity
  memset(&fm->mtPre, 0, sizeof fm->mtPre); memset(&fm->mtPost, 0, sizeof fm->mtPost);
  fm->mtNp = 0; fm->mtDataOk = 0; fm->mtResumeOk = 0; fm->mtFnv = 0;
  fm->mtItemOk = 0;                // scripted Right+A -> Item screen decodes "Pendant" + B returns
  fm->mtStatusOk = 0;              // scripted Left+A+A -> Status screen 1 detail decodes correctly
  fm->mtTechOk = 0;                // scripted RR+A+A -> Tech screen 3 lists Crono's learned singles
  fm->mtConfigOk = 0;              // scripted R+A -> Config screen 4 decodes the settings list
  fm->mtFormOk = 0;                // scripted R+A+pick0+Down+pick1 -> Form swap $2980 00,01->01,00
  fm->mtSaveOk = 0;                // scripted R+A -> Save screen 6 reads the 3 SRAM slots (all empty)
  memset(fm->mtHp, 0, sizeof fm->mtHp);         // Crono cur/max, Marle cur/max (for the verdict line)
  fm->btBattleFrame = 0;           // --battletest: the frame the battle module ran (0 = not yet)
  fm->battleResolved = 0; fm->battleResolveFrame = 0;  // set the frame an interactive battle hands back (battlePhase
                                   // 1->0), for the post-victory return probe (battle_forest_return.md AD.5 step 6)
  fm->ngIntro = 0; fm->ngIntroT = 0;   // new-game 1000 A.D. overworld intro: 1 = the scripted pan is running; ngIntroT = its frame
  // One-shot for the boot cinematic. `newGame` is a session flag that is never consumed, and every exit goes
  // through the one overworld-entry handler, so without this every overworld entry would replay the 1000 A.D. pan
  // and the flock/fair cutscene seed. The boot chain stages one overworld entry (loc 496); this consumes it.
  // Not derived: the ROM's own gate lives in the C2 cinematic's script (story state).
  fm->ngIntroDone = 0;
  // Scene-transition fade (the SNES INIDISP model, like op 0xF0): 0 = none, 1 = fading out, 2 = fading in, 3 = the load's
  // own black window (see loadHold); fadeBri 0..15 scales the final frame; FADE_STEP = brightness levels per frame. A
  // frame of the load hands the CPU 357368 - 10480 (DRAM refresh) master cycles (field_load_cost.md).
  fm->fade = 0; fm->fadeBri = 15;
  fm->gwPhase = 0; fm->gwCtr = 0; fm->gwOp = 0; fm->gwLoop = 0;   // op-0xFF $80-$8F gate warp (gate_warp_fd_family.md)
  fm->ffPro = 0;         // op-0xFF < $90's own fade C0/3FC1-3FD1, ahead of either target: 1 = DECing, 2 = the jump's
                         //   frame (3FD3), 3 = over (or never ran: $0119 was 0 at the op) -- see the block before the warp
  fm->GW_SETUP = 113;      // FD/DB97's cost with NMI off, measured: the frames between the $0119
                                 // ramp reaching 0 and the effect counter's first 0, on both oracle
                                 // states (scene8_gate_cutscene f2360->f2473, taban f2465->f2578)
  fm->loadFadeF0 = -1;   // the frame the location landed = C0/2848's entry frame; the ramp ends 15 later
  // Whose fade-in `fade == 2` is: C0/2848's ramp belongs to the location load and is clocked by the ROM's $0119; the
  // naming screen and the ATB selector fade the field back in through a different routine with no $0119 ramp behind it.
  // (The brightness is this frame's $0119: the NMI uploads INIDISP, OAM and CGRAM together. The wipe's first frame also
  // takes the window the next C0/22D8 call writes: fieldWipeFill.)
  fm->loadRamp = 0;
  // C0/2848 decides at its entry, not at its end. `2848 JSR C0/286C / 284B BNE ->2866` reads `$011E` (C0/286C ends
  // `LDA $1E / RTS`) on the frame the load finishes, and only the tail `2866 STZ $1E` clears it, after the ramp has
  // run or been skipped. The ramp's iterations tick the new location's scripts (C0/00BF), so a script that stages
  // the next location with op 0xDE/0xDF sets `$011E` again during them. Latched here, at the load.
  fm->loadRampSkip = 0;
  // A WRAM seed taken inside that ramp (the CPU in the loop C0/284D-2864, `$0119` between 01 and 0E): no byte of WRAM says
  // so, so the harness that made the seed does, CT_SEED_LOADFADE=1 (tools/playthrough.py). The ramp goes on from the
  // seed's `$0119`. playthrough_leg_ledger.md.
  { const char* sl = getenv("CT_SEED_LOADFADE");
    if (sl && *sl == '1' && fm->loadWramPath) { fm->fade = 2; fm->loadRamp = 1; fm->loadFadeF0 = 0; } }
  fm->owVehicleModule = 0;   // the last overworld frame ran a vehicle's lead module ($027E != 0; world.c obLeadModule)
  fm->owEventModule = 0;     // ...or an event cell's ($0280 / $0281 != 0: the lead's own row in the pass)
  // The time gauge's phases ($027C = 8, C2/261D -> C2/6A34, disasm/notes/ow_time_gauge.md): 1 the world fading out (C2:2EC1,
  // 18 NMIs), 2 the NMI-off load (C2/2E23 + C2/6A34's half), 3 the gauge live (its own 18 NMIs, then a check after each),
  // 4 its fade-out (C2:74B3, 18 NMIs), 5 the NMI-off return (C2/2E72 + C2/2C93), 6 the world fading in (C2:2EC4, 17 NMIs).
  fm->owGaugePh = 0; fm->owGaugeT = 0; fm->owGaugeN = 0; fm->owGaugeEarly = 0; fm->owGaugeTrip = 0;
  // The world map's phases ($027C = 6, C2/258D -> C2/631F, disasm/notes/ow_world_map.md), the same shape: 1 the world's mosaic
  // and fade (C2:2EC7, 34 NMIs), 2 the NMI-off load (the stash + C2/631F's half), 3 the map live (a check after each NMI),
  // 4 its last 17 NMIs, 5 the NMI-off return (the stash back, C2/03EF, C2/2C93), 6 the world coming back (C2:2ED0, 41 NMIs).
  fm->owMapPh = 0; fm->owMapT = 0; fm->owMapEarly = 0;
  fm->owEntryEarly = 0;                                 // the world loader's NMI taken at once (C2/23CC in a vblank)
  fm->owPassHold = 0;   // frames the overworld stands still inside its pass's inline JSL (world.c obNative)
  fm->owPassResume = 0;  // ...and the suspended pass resumes on the frame after them
  fm->entrySweepPend = 0;   // C0/286C's C0/B0E6 owed by a location change, made on the entry ramp's first frame (fade 2)
  fm->loadPostTotal = 0;  // the load's object-pass cycles (g_ctLzSpriteCycles) when its scripts' init was done: where its
                           //   queued sound JSLs stand from its end (CtSceneLoadPostCycles)
   fm->loadWalkCyc = -1;   // the location load walked (field_cost.c) on the WRAM fieldLoad left
  fm->load9dc3 = 1928;    // ...and C0/9DC3's arm on the arrival tile (ct_load_9dc3_cycles), the host's half
  fm->loadW = 0; fm->loadW0 = 0;   // a walked load's CPU + sound-driver work from the NMI-off, and the hold it gave
  memset(&fm->loadWalk, 0, sizeof fm->loadWalk);
  fm->loadHold = 0;      // frames still owed to the load itself (fade == 3): the ROM is inside
                         // C0/00F4 with the screen blank and nothing else running at all
  fm->pendKind = 0;   // transition captured at fade-out start: 0 none, 1 scene->scene door, 2 scene->overworld, 3 overworld->scene
  fm->pendWorld = -1; // pendKind 2 from the overworld itself: the world C0:0000 loads (worldInit at the commit)
  fm->pendDest = 0; fm->pendFac = 0; fm->pendHasFlags = 0;
  fm->f9Until = -1;
  fm->pendStateLoc = -1;   // debug F9 across scenes: the location being entered, whose ct_debug.state is restored at its end
  // pendX/pendY are the 16-bit ROM position scaled to pixels, so they carry the 4 fractional bits C0/42EE-430A puts
  // in the low byte ($FF = .9375, $7F = 7.9375); see the arrival-flag rule at the changeloc consumer below. -1 stays
  // the sentinel.
  fm->pendX = 0; fm->pendY = 0;
  fm->pendTileX = -1; fm->pendTileY = -1;   // the arrival tile the entry was staged with ($0102/$0103) -- what the
                                        //   camera entry law reads (C0/7506 / C0/755A); -1 = the dest's own spawn
  fm->pendWX = 0; fm->pendWY = 0;                                              // overworld destination pixels
  fm->selftestFrames = (fm->tframes > 0) ? fm->tframes : (fm->talkObj >= 0 ? 50 : 1);  // --frames honored; talk default 50
  // dialogue paging + typewriter state (per open box)
  fm->tbStr = NULL; fm->tbStrLen = 0; fm->tbPage = 0; fm->tbReveal = 0; fm->tbN = 1;
  fm->tbLastIdx = -1; fm->tbLastTbl = -2;
  // plain text uses the line model (smooth scroll); choices keep the page model
  fm->tbNL = 1; fm->tbLine = 0; fm->tbTop = 8; fm->tbAdv = 0; fm->lastCamY = 0;
  fm->tbAnim = 0;   // a view of the machine's $0127 (C0/1FFF, C0/2036), read where it is used; the host never counts it
  fm->tbPageFollowed = 0;  // the window already moved for the page the machine is ramping (8..C)
  // The window's four line slots, as VRAM holds them (drawTbSlots), and the line buffer $7E:F000 they are filled from:
  // tbBufPos/tbBufN = the line being typed and how many of its characters, cleared by C0/20B2 at every break (215B /
  // 2161) and page (1FB4). The field NMI (C0/EB79) copies the buffer into window line $0131 while $0136 != 0.
  for (int k = 0; k < 4; k++) { fm->tbSlotPos[k] = -1; fm->tbSlotN[k] = 0; } fm->tbBufPos = -1; fm->tbBufN = 0;
  fm->tbLineStepDue = 0; fm->tbBreakAt = -1;   // a break's iteration was spent (the next one steps $0131) / the break paid for
  fm->tbNPause = 0; fm->tbPauseNext = 0; fm->tbAutoEnd = 0;   // code 03 (TB_PAUSE)
  fm->tbClose = 0; fm->tbWasActive = 0; fm->tbWasChoice = 0;   // the close ramp (C0/2032) + the edge that arms it
  fm->choiceSel = 0; fm->didSelect = 0;                    // selected option in a decision box
  fm->nmLastId = -1; fm->nmRow = 0; fm->nmCol = 0; fm->nmPos = 0;  // name-entry screen state (nmPos = the edit index)
  // nmCt = the ROM's working buffer $0F00..$0F05 in its own encoding: prefilled by a 6-byte MVN of the character's name
  // record (C2/E489-E49A); a typed key stores the raw grid byte (C2/E33D), a backspace $FF (C2/E302). The commit's trim
  // and the duplicate validator read this (CT glyph codes against the $7E:2C23 records; $FF erased, $EF a typed space).
  memset(fm->nmCt, 0, sizeof fm->nmCt);
  fm->nmMsgShow = 0;                             // the "Enter a name" prompt is up (C2/E40E's $0D13 = 7F, until C2/E209)

  // the selector's cursor row ($54: 0 ACTIVE, 1 WAIT) and its description typewriter (drawn frames since C2/E5D3
  // restaged it; huge = settled) -- screen $0D's, run in the menu block
  fm->atbSelRow = 0;
  fm->atbTypeStep = 1 << 20;

  fm->powerOnLoad = 0;                               // the load below is the power-on's (its window begins on frame 0)
  fieldPowerOnAudio(fm);   // the power-on's sound start (the driver boot and the first posts).
  // ---- A world-map capture as the start: `--loadwram` of a state whose $0100 is a world (>= 0x1F0) ----
  // The world loads (worldInit), the loader's placement runs on the capture's position (worldEnterAt; party $0283/$0285,
  // camera $20 / $26 = the position less (128,112)) without the entry's song post, and the capture's WRAM goes back over
  // what the placement rebuilt. No fade: the capture's screen is lit. Harness only.
  fieldWorldCaptureStart(fm);   // a world-map capture as the start (--loadwram of a world state): the world loads and the loader's placement runs on the capture's position.
  // The capture's objects are its entry's only: every later world entry is the ROM's (C2/2C1D's clear and the bootstrap
  // script). Left set, the bridges would hold $1C/$1D lit under the exit's fade-out object, which then never reaches
  // C2/2103 (`STZ $1BF6`), and the next world's fade-in dies on the bit (C2/2116).
  g_owObjFromCapture = 0;
}

// the power-on's sound start (the driver boot and the first posts). Moved out of fieldStateInit unchanged (D8).
void fieldPowerOnAudio(FieldMain* fm) {
  if (fm->powerOn && fm->audio && CtAudioReady(fm->audio)) {
    uint8_t* cw = CtWramSys(fieldWram());
    // The frame grid: a slice runs vblank to vblank and frame k's posts follow the vblank that opens it. Power-on (c 0)
    // is line 0, inside the frame the first vblank (line 225, 37 lines before the next line 0) closes, so frame 0 has
    // no SPC at all. On the rule's cartridge (PEEK_APUTRACE) every END f<k> from f3 on is at APU k x 17,088 - 2,414.
    CtAudioFrameOrigin(fm->audio, LD_FRAME_MASTER + (262L - 225L) * 1364L);
    CtAudioAdvance(fm->audio, POWERON_TO_C7);            // FD:C000, C0/000E's clears: the SPC runs from its own power-on
    long long um = 0; int uf = 0;
    if (CtAudioColdBoot(fm->audio, &um, &uf)) fm->coldResetWall = POWERON_TO_C7 + (long)um;
    CtAudioSeedMailboxPage(fm->audio, cw);
    fm->coldResetCyc = RESET_SRAM_SCAN;
    printf("power-on: C0/0053 JSL C7:0000 uploaded the driver from the SPC's boot ROM: %lld master cycles, %d frame(s)\n", um, uf);
    fm->coldResetHold = 1; fm->fadeBri = 0; fm->powerOnLoad = 1;
    { int rl = cw[MR_FIELD_LOCATION] | (cw[MR_FIELD_LOCATION + 1] << 8), rtx = cw[MR_FIELD_LEAD_TILE_X], rty = cw[MR_FIELD_LEAD_TILE_Y], rb = cw[MR_FIELD_LEAD_FACING];
      fm->pendKind = 1; fm->pendDest = rl;
      fm->pendX = (rtx * 256 + ((rb & 0x04) ? 0x00 : 0x80)) / 16.0;
      fm->pendY = (rty * 256 + ((rb & 0x08) ? 0x7F : 0xFF)) / 16.0;
      fm->pendTileX = rtx; fm->pendTileY = rty; fm->pendFac = rb & 3;
      fm->pendHasFlags = 1; memcpy(fm->pendFlags, cw + 0x10000, 0x200);
      fm->fade = 1;
      printf("reboot: JML C0:0000 -> loc %03X tile(%d,%d) bits%02X\n", rl, rtx, rty, rb); }
  }
}

// a world-map capture as the start (--loadwram of a world state): the world loads and the loader's placement runs on the capture's position. Moved out of fieldStateInit unchanged (D8).
void fieldWorldCaptureStart(FieldMain* fm) {
  if (fm->loadWramPath && g_owObjFromCapture && fm->haveWorld && fm->f.vm) {
    uint8_t* hw = CtWramSys(fieldWram());
    int wl = (hw[MR_FIELD_LOCATION] | (hw[MR_FIELD_LOCATION + 1] << 8)) & 0x1FF;
    int wpx = hw[WR_PARTY_X] | (hw[WR_PARTY_X + 1] << 8), wpy = hw[WR_PARTY_Y] | (hw[WR_PARTY_Y + 1] << 8);
    static uint8_t keepCap[0x20000];
    memcpy(keepCap, hw, sizeof keepCap);
    fieldFree(&fm->f);
    fm->haveWorld = worldInit(&fm->assets, &fm->wd, wl - 0x1F0);
    if (fm->haveWorld) {
      g_owCaptureStart = 1; worldEnterAt(&fm->wd, wpx, wpy); g_owCaptureStart = 0;
      memcpy(hw, keepCap, sizeof keepCap);
      // ...and its colours: the capture's CGRAM is its shadow $0920 as the NMI last uploaded it (C2/01A6), which the
      // loader's writes past its own CGRAM DMA reach only that way (C2/2D91's OBJ palette 1 at $0A40).
      for (int c = 0; c < 256; c++) fm->wd.cgw[c] = (uint16_t)(hw[0x0920 + c * 2] | (hw[WR_CGRAM_SHADOW + 1 + c * 2] << 8));
      worldPalRefresh(&fm->wd, 0, 256);
      // (...and the rest of the camera is the capture's as well: BG3's scroll `$24` / `$2A`, the drift's fractions and
      //  the dust wave's phase, which the placement began afresh -- leg 132, seeded on 2300 A.D.'s world: `$24` F4DC on
      //  the cartridge's row f0 and FFFC in the port, the dust 3668-4003 px off on every picture)
      CtWorldCamSeed(&fm->wd.cam, hw);
      { uint8_t sc[12]; memcpy(sc, hw + WR_BG1HOFS_SHADOW, sizeof sc);        // (and the camera's: the rebuild puts it on a cell)
        CtWorldTilemapBuild(&fm->wd.stm, hw);
        memcpy(hw + WR_BG1HOFS_SHADOW, sc, sizeof sc); }
      { long rl = 0; const uint8_t* rimg = CtBattleRom(&rl); if (rimg) CtWorldSetRom(rimg, rl); CtWorldSetIrisCircle(CtIrisCircleImage); }
      g_owNoMarker = 0; fm->inWorld = 1; fm->worldTick = 0; fieldRingForget(); g_ringForeign = 1; fieldMapVouchForget(); fieldCharsKnown(0); fm->fade = 0; fm->fadeBri = 15; fm->pendKind = 0;
      fprintf(stderr, "[loadwram] a world capture: world %d entered at its own (%d,%d), camera (%d,%d)\n",
              wl - 0x1F0, wpx, wpy, CtWorldScrollAt(fm->wd.wram, WR_BG1HOFS_SHADOW), CtWorldScrollAt(fm->wd.wram, WR_BG1VOFS_SHADOW));
    }
  }
}

// --walktest <dir> (D8): walk through the engine's 8-way feeler collision until blocked.
int fieldModeWalkTest(FieldMain* fm) {
  int dx = fm->walkDir == 'r' ? 1 : fm->walkDir == 'l' ? -1 : 0, dy = fm->walkDir == 'd' ? 1 : fm->walkDir == 'u' ? -1 : 0;
  int run = getenv("CT_RUN") != NULL;                                   // headless run test: CT_RUN=1
  double sx0 = fm->px, sy0 = fm->py; int steps = 0;
  for (int s = 0; s < 900; s++) {
    if (!fieldPlayerCollide(&fm->f.C, fm->f.vm, fm->f.vm ? CtScenePlayerObj(fm->f.vm) : 1, &fm->pz, &fm->px, &fm->py, dx, dy, run, 1, NULL, NULL)) break;   // engine feelers + actor collision
    steps++;
  }
  printf("walktest: scene %d dir %c: (%.1f,%.1f) -> (%.1f,%.1f) subtile=(%d,%d)/256 %d steps %s\n",
         fm->scene, fm->walkDir, sx0, sy0, fm->px, fm->py, ((int)(fm->px * 16)) & 0xFF, ((int)((fm->py - 1) * 16)) & 0xFF,
         steps, steps < 899 ? "BLOCKED" : "open");
  fieldFree(&fm->f); CtAssetsClose(&fm->assets); return 0;
}

// main()'s audio bring-up (D8): the device (interactive or CT_AUDIO_FORCE) and/or the rule's headless SPC, the
// driver upload; any failure degrades to a silent run.
void fieldAudioOpen(FieldMain* fm) {
  if ((fm->audioOn && (!fm->selftest || getenv("CT_AUDIO_FORCE")) && !getenv("CT_NOAUDIO")) || fm->ruleSpc) {
    SDL_AudioSpec want, have;
    memset(&want, 0, sizeof want);
    want.freq = fm->audioHz; want.format = AUDIO_S16SYS; want.channels = 2; want.samples = 2048;
    if (fm->audioOn && (!fm->selftest || getenv("CT_AUDIO_FORCE")) && !getenv("CT_NOAUDIO"))
      fm->audioDev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
    if (fm->audioDev || fm->ruleSpc) {
      if (fm->audioDev) {
        fm->audioHz = have.freq;
        fm->audioSamplesPerFrame = fm->audioHz / 60;            // one NTSC frame's worth (snes/dsp.c's 534@32040*32)
        fm->audioBuf = (int16_t*)calloc((size_t)fm->audioSamplesPerFrame * 2, sizeof(int16_t));
      }
      // the same cached ROM the battle gfx use -- or, for a reference that runs the sound processor's ROM program
      // (CT_AUDIO_SPC=ref / lockstep, CT_AUDIO_FROM_ROM), the dump itself when the engine runs on the empty image
      const char* spcMode = getenv("CT_AUDIO_SPC");
      int audioRef = getenv("CT_AUDIO_FROM_ROM") || (spcMode && (!strcmp(spcMode, "ref") || !strcmp(spcMode, "lockstep")));
      long arl = 0; const uint8_t* arom = audioRef ? CtBattleDumpRom(&arl) : CtBattleRom(&arl);
      // the sound's data from the asset container (CT_ASSET_SND_*: the driver, songs, samples, effect sets) when it holds
      // them -- the ROM is then not read for the sound; CT_AUDIO_FROM_ROM=1 takes them from the ROM (the comparison)
      fm->audio = fm->powerOn ? CtAudioInitPowerOn(arom, arl, getenv("CT_AUDIO_FROM_ROM") ? NULL : &fm->assets)
                      : CtAudioInitWith(arom, arl, getenv("CT_AUDIO_FROM_ROM") ? NULL : &fm->assets);
      if (fm->audio && fm->ruleSeeded) CtAudioSeedFromApu(fm->audio, fm->seedSpc->apu);   // (the rule: the image's own SPC)
      if (fm->audio && CtAudioRuleOn() && !g_ruleAudio) CtAudioSetRuleOff(fm->audio, 1);   // (the rule: not this SPC)
      // --loadstate with the snapshot's SPC beside it (`<state>.apu`, written by F5): the restored WRAM already holds the
      // CPU's side of the APU protocol, so neither the mailbox seed nor the song re-stage below may write over it -- the
      // SPC goes back with it instead, as F9 does.
      char stateApu[1024] = "";
      if (fm->loadStatePath && fm->stateRestored && !fm->ruleSeeded) {
        snprintf(stateApu, sizeof stateApu, "%s.apu", fm->loadStatePath);
        FILE* af = fopen(stateApu, "rb");
        if (af) fclose(af);
        else { fprintf(stderr, "[loadstate] no %s -- the location's song starts from a cold driver\n", stateApu); stateApu[0] = 0; }
      }
      if (fm->audio && CtAudioReady(fm->audio) && fm->f.vm) {
        if (!fm->ruleSeeded && !stateApu[0]) CtAudioSeedMailboxPage(fm->audio, CtSceneMem7E(fm->f.vm));     // the $C7:00FF tail incl. the $1E05 latch
        g_fieldAudio = fm->audio;
        { static CtSoundPort wsink; wsink.ctx = fm->audio; wsink.post = portPostWorld; CtWorldSetSoundPort(&wsink); }                  // the overworld pass's inline JSL (C2/2F0F)
        { static CtSoundPort sink; sink.ctx = fm->audio; sink.post = portPostVm; sink.port = fieldSoundPort; sink.songBytes = fieldSoundSongBytes;
          CtSceneSetSoundSink(&sink); CtSceneLoadPostsMode(1); }   // the VM's six sound ops reach the SPC (a load's
                                                                    //   last ones in its last frame: CtSceneLoadPostsFlush)
        // ...and the battle module's anim-script SFX reach it through the same wire (battle.h's
        // sound port; disasm/notes/battle_sfx_ops_inputs.md sec. 6). Same `post`, because both sides
        // stage the same $7E:1E00 mailbox on the same WRAM image -- battle.c runs on CtSceneMem7E too.
        { static CtSoundPort bsink; bsink.ctx = fm->audio;
          bsink.post = g_ruleAudio ? portPostBattleRule : portPostBattle;   // the rule: priced, the main thread stalls
          bsink.voices = fieldSoundVoices;          // so a battle SFX can be checked on its output
          bsink.port = g_ruleAudio ? fieldSoundPort : NULL;   // CD/0432's `LDA $002141` (CtBattleExitPoll): only an SPC
                                                     //   that stands for the cartridge's answers it; else it reads 0
          bsink.frameSpc = g_ruleAudio ? fieldSoundFrameSpc : NULL;          // ...and a headless fight's SPC runs
          CtBattleSetSoundSink(&bsink); }
        // In the ROM the $C7 upload tail seeds $1E00-$1EFF at boot, before any location load. Here the first
        // scene loads before the SPC exists, and CtAudioSeedMailboxPage's memset wipes the command fieldLoad
        // staged, so the scene's song is re-staged once after the seed (the same $F6 record through the same
        // path). Later loads find the page live.
        if (!fm->ruleSeeded && !stateApu[0] && !fm->powerOn) { int song = fieldLocationSong(fm->scene);   // (a seeded SPC already plays the image's song; the power-on's is the reset's load's, below)
          uint8_t* mm = CtSceneMem7E(fm->f.vm);
          if (fm->ruleSpc) CtAudioSetEngineMode(fm->audio, 2);         // (the rule: a location load's JSLs run with the NMI off)
          mm[BR_SOUND_CMD + 1] = 0x00; mm[BR_SOUND_CMD + 2] = 0xFF; mm[BR_SOUND_CMD + 3] = 0xFF; mm[BR_SOUND_CMD] = 0x81;
          CtAudioService(fm->audio, mm);                            // C0/1B6E stop/prepare
          if (song >= 0) { mm[MR_FIELD_SONG_ID] = (uint8_t)song;
                           mm[BR_SOUND_CMD + 1] = (uint8_t)song; mm[BR_SOUND_CMD] = 0x10;
                           CtAudioService(fm->audio, mm); }         // C0/1B86 load + play
          if (fm->ruleSpc) CtAudioSetEngineMode(fm->audio, 0); }
        if (stateApu[0] && !CtAudioLoadState(fm->audio, stateApu))
          fprintf(stderr, "[loadstate] %s did not load -- the SPC stays cold (the music may break)\n", stateApu);
        if (fm->audioDev) SDL_PauseAudioDevice(fm->audioDev, 0);
        fprintf(stderr, "[audio] SPC700 up: driver in ARAM, %d Hz, %d samples/frame, the sound's data from %s\n",
                fm->audioHz, fm->audioSamplesPerFrame, CtAudioFromAssets(fm->audio) ? "the asset container" : "the ROM");
      } else {
        fprintf(stderr, "[audio] no ROM (CT_ROM) or upload incomplete -- silent\n");
        if (fm->audioDev) SDL_CloseAudioDevice(fm->audioDev);
        fm->audioDev = 0;
        free(fm->audioBuf); fm->audioBuf = NULL;
        CtAudioFree(fm->audio); fm->audio = NULL;
      }
    }
  }
}

// main()'s window (D8, present.h): the software renderer under the logical size for a headless run, the player's
// window, backend, driver and vsync for an interactive one, and the options overlay. 0 = no window.
int fieldWindowOpen(FieldMain* fm) {
  memset(&fm->pc, 0, sizeof fm->pc);
  fm->pc.title = "Belthasar"; fm->pc.w = CAMW * 2; fm->pc.h = CAMH * 2; fm->pc.picW = CAMW; fm->pc.picH = CAMH;
  fm->pc.software = !g_hostInteractive && (fm->selftest || g_noPace); fm->pc.logical = !g_hostInteractive; fm->pc.vsync = 1; fm->pc.sdlDriver = "";
  if (g_hostInteractive) {
    const CtSettings* st = CtSettingsGet();
    hostWindowSize(&fm->pc.w, &fm->pc.h);
    fm->pc.fullscreen = st->fullscreen; fm->pc.backend = st->backend; fm->pc.sdlDriver = st->renderDriver; fm->pc.vsync = st->vsync;
    fm->pc.hidden = getenv("CT_OVERLAY_SHOT") != NULL;     // (the probe: no window on the player's screen)
    { const char* sz = getenv("CT_OVERLAY_SHOT_SIZE"); int sw = 0, sh = 0;   // (the probe at a screen's size: the scale modes)
      if (fm->pc.hidden && sz && sscanf(sz, "%dx%d", &sw, &sh) == 2 && sw > 0 && sh > 0) { fm->pc.w = sw; fm->pc.h = sh; fm->pc.fullscreen = 0; } }
  }
  fm->pr = CtPresentCreate(&fm->pc);
  if (!fm->pr) { printf("FAIL: no window: %s\n", SDL_GetError()); return 0; }
  fm->win = CtPresentWindow(fm->pr);
  if (g_hostInteractive) {                             // the picture is placed by hostDstRect, the overlay on top
    hostApplyVideo(fm->pr);
    fprintf(stderr, "[video] %s\n", CtPresentName(fm->pr));
    if (CtOverlayInit(fm->pr)) fprintf(stderr, "[options] F1: options (%s)\n", CtSettingsPath());
#ifdef __APPLE__
    if (CtOverlayAvailable()) CtMacInstallSettingsMenu();
#endif
  }
  return 1;
}

// CT_OWBOAT_SHOT=<out.raw> (D8): the overworld next to the coastal boat, the ambient VM a few frames, the composed view.
int fieldModeOwBoatShot(FieldMain* fm) {
  // These two fixtures enter the world without a location change, which the ROM never does: C0/0066 dispatches
  // into bank C2 only after the loader has committed $0100/$0102/$0104, and worldEnterSong reads $0104 to pick
  // the loader arm (C2's $7F:040C dispatch; bit 7 = the cutscene loader). So stage the entry as an exit does and
  // commit it. Interactive entry = the cutscene bit clear (the oracle's forest exit: $0104 = 01).
  { uint8_t* r0 = CtWramSys(fieldWram());
    if (r0) { r0[FR_DEST_LOCATION] = 0xF0; r0[FR_DEST_LOCATION + 1] = 0x01;        // dest loc $01F0 = world 0
              r0[FR_DEST_TILE_X] = 0; r0[FR_DEST_TILE_Y] = 0; r0[FR_DEST_FACING] = 0;   // arrival cell + flags, no bit7
              CtWramCommitLocation(fieldWram(), 0); } }
  int bx = 496, by = 336;
  for (int b = OWOBJ_BASE; b < OWOBJ_END; b += OWOBJ_STRIDE) {
    const uint8_t* B = fm->wd.objSnap + (b - OWOBJ_BASE);
    if ((B[0] | (B[1] << 8)) == OWOBJ_CLASS_VM && B[OWOBJ_ATTR] == 0xB4) { bx = B[OWOBJ_XPOS] | (B[OWOBJ_XPOS + 1] << 8); by = B[OWOBJ_YPOS] | (B[OWOBJ_YPOS + 1] << 8); break; }
  }
  worldEnterAt(&fm->wd, bx + 48, by + 48);                  // camera centres on the player, boat up-left
  int nfr = atoi(getenv("CT_OWBOAT_FRAMES") ? getenv("CT_OWBOAT_FRAMES") : "40");
  uint8_t* sfb = malloc((size_t)CAMW * CAMH * 3);
  for (int f = 0; f < nfr; f++) { CtWorldDrawListReset(fm->wd.wram); CtWorldAmbientFrame(fm->wd.wram, &fm->wd.cam, &fm->wd.stm);
                                  owLatchShow(&fm->wd); CtWorldOamBuild(fm->wd.wram); }
  { const OwFrameAsk ask = { .kind = CT_WORLD_LAND, .level = 15, .W = CAMW, .H = CAMH };
    owFrameFill(&g_owFrame, &fm->wd, &g_frameWin, &ask); }   // (the world's frame, as the frame loop fills it)
  owWipeRowsFill(&g_frameWin, &g_owFrame);
  owCurtainFill(&g_frameWin, fm->wd.wram, &g_owFrame.lines);
  owLeadPoseFrame(&fm->wd);
  worldComposeAt(sfb, &g_owFrame, &g_owFrame.view[CT_WORLD_VIEW_SNES]);
  FILE* of = fopen(getenv("CT_OWBOAT_SHOT"), "wb");
  if (of) { uint16_t wh[2] = { CAMW, CAMH }; fwrite(wh, 2, 2, of); fwrite(sfb, (size_t)CAMW * CAMH * 3, 1, of); fclose(of); }
  { uint32_t fnv = 2166136261u;                        // render canary over the composed OW view
    for (size_t i = 0; i < (size_t)CAMW * CAMH * 3; i++) { fnv ^= sfb[i]; fnv *= 16777619u; }
    printf("owcompose: %dx%d fnv32=%08X\n", CAMW, CAMH, fnv); }
  // The frame each live ambient object shows, decoded from the ROM descriptor its anim sub-VM is parked on
  // (CtWorldAnimFrame): piece count, signed anchor and tile name, without pixels.
  { int shown = 0;
    for (int b = OWOBJ_BASE; b < OWOBJ_END && shown < 4; b += OWOBJ_STRIDE) {
      const uint8_t* B = fm->wd.wram + b;
      if ((B[0] | (B[1] << 8)) != OWOBJ_CLASS_VM || !B[OWOBJ_ATTR]) continue;
      int dx, dy, nm, fl, n = CtWorldAnimFrame(B, &dx, &dy, &nm, &fl);
      if (!n) continue;
      int slot = -1;                                   // the derived atlas slot, when the tile is mapped
      for (int m = 0; m < CT_OWGULLMAP_N; m++) if (ctOwGullMap[m].name == nm) { slot = ctOwGullMap[m].slot; break; }
      printf("owframe: blk %04X attr=%02X anim=C3:%04X -> pieces=%d dx=%+d dy=%+d name=%03X flip=%d slot=%d\n",
             b, B[OWOBJ_ATTR], (unsigned)(B[OWOBJ_ANIM] | (B[OWOBJ_ANIM + 1] << 8)), n, dx, dy, nm, fl, slot);
      shown++;
    } }
  printf("owboat-shot: boat at world(%d,%d), %d ambient frames -> %s\n",
         bx, by, nfr, getenv("CT_OWBOAT_SHOT"));
  free(sfb); return 0;
}

enum { OWE_W = 398, OWE_H = 280 };
// One frame of CT_OWEDGE_TEST: the 256 view beside the wide one and the bands, `m` pixels in from its edges; how many
// lines do not show the same.
static uint8_t oweSnes[CAMW * CAMH * 3], oweWide[OWE_W * CAMH * 3], oweBand[OWE_W * CAMH * 3];
static long owEdgeLines(int m) {
  const size_t len = (size_t)(CAMW - 2 * m) * 3; const int x0 = (OWE_W - CAMW) / 2 + m;
  long n = 0;
  worldComposeAt(oweSnes, &g_owFrame, &g_owFrame.view[CT_WORLD_VIEW_SNES]);
  worldComposeAt(oweWide, &g_owFrame, &g_owFrame.view[CT_WORLD_VIEW_WIDE]);
  for (int y = m; y < CAMH - m; y++) n += memcmp(oweSnes + (y * CAMW + m) * 3, oweWide + (y * OWE_W + x0) * 3, len) != 0;
  for (int side = 0; side < 2; side++) {
    const int shift = side ? (OWE_H - CAMH) / 2 : -(OWE_H - CAMH) / 2;
    worldComposeAt(oweBand, &g_owFrame, &g_owFrame.view[side ? CT_WORLD_VIEW_BOTTOM : CT_WORLD_VIEW_TOP]);
    for (int y = m; y < CAMH - m; y++)               // (the view's line y is the band's y - shift)
      if (y - shift >= 0 && y - shift < CAMH) n += memcmp(oweSnes + (y * CAMW + m) * 3, oweBand + ((y - shift) * OWE_W + x0) * 3, len) != 0;
  }
  return n;
}
// A wave on both layers, as an HDMA table writes one: the PPU keeps ten bits of each word, so near an edge a line's scroll
// is not the camera's own number any more. Down, the cells repeat every 256 lines and the world is ten bits high, so the
// words are written as the eight bits that say the same to the PPU. (Compared 8 pixels in: the ROM streams no cell past
// the 256 x 224.)
static void owEdgeWave(CtFrameLines* fl, const CtFrameWorldMap* mp) {
  fl->hdmaen |= 0x0A;
  for (int y = 0; y < CAMH; y++) {
    const int d = (y >> 2 & 15) - 7;
    fl->word[CT_OWLN_BG1H][y] = (uint16_t)((mp->bg1h + d) & 0x3FF); fl->word[CT_OWLN_BG2H][y] = (uint16_t)((mp->bg2h - d) & 0x3FF);
    fl->word[CT_OWLN_BG1V][y] = (uint16_t)((mp->bg1v + d) & 0xFF); fl->word[CT_OWLN_BG2V][y] = (uint16_t)((mp->bg2v - d) & 0xFF);
    fl->have[y] |= 1u << CT_OWLN_BG1H | 1u << CT_OWLN_BG2H | 1u << CT_OWLN_BG1V | 1u << CT_OWLN_BG2V;
  }
}
// The record's static (C2/7A56): every line of both layers at a place of its own among the 512. The widescreen's sides show
// the streamed cells there too, so its first and its last 256 columns are the 256 view with every line moved as far.
static long owEdgeStatic(void) {
  enum { SIDE = (OWE_W - CAMW) / 2 };
  static CtFrameWorld fr; static uint16_t place[2][CAMH];
  fr = g_owFrame; fr.objs.pieceN = 0; fr.lines.tm &= 3; fr.lines.ts &= 3; fr.lines.hdmaen = 0x06;
  for (int y = 0; y < CAMH; y++) {
    place[0][y] = (uint16_t)(y * 173 & 511); place[1][y] = (uint16_t)(y * 89 & 511);
    fr.lines.have[y] = 1u << CT_OWLN_BG1H | 1u << CT_OWLN_BG2H;
  }
  long n = 0;
  for (int pass = 0; pass < 3; pass++) {                       // (the wide view, then the 256 view at either end of it)
    const int dx = pass == 0 ? 0 : pass == 1 ? -SIDE : SIDE;
    for (int y = 0; y < CAMH; y++) {
      fr.lines.word[CT_OWLN_BG1H][y] = (uint16_t)(place[0][y] + dx) & 0x3FF;
      fr.lines.word[CT_OWLN_BG2H][y] = (uint16_t)(place[1][y] + dx) & 0x3FF;
    }
    if (!pass) { worldComposeAt(oweWide, &fr, &(CtFrameWorldView){ .land = &fr.land, .W = OWE_W, .X0 = SIDE }); continue; }
    worldComposeAt(oweSnes, &fr, &fr.view[CT_WORLD_VIEW_SNES]);
    for (int y = 0; y < CAMH; y++)                             // (a line that fell near the camera shows the whole world)
      if (CtWorldLineScrambled(&fr.land, 0, place[0][y]) && CtWorldLineScrambled(&fr.land, 1, place[1][y]))
        n += memcmp(oweSnes + y * CAMW * 3, oweWide + (y * OWE_W + SIDE + dx) * 3, CAMW * 3) != 0;
  }
  return n;
}
// CT_OWEDGE_TEST=1: the camera over the map's edges, in every world. The world is a torus (C2/0568 wraps the camera at
// $600 across, C2/066C at $400 down): a walk crosses each of its four edges and one corner, streaming as it goes, and
// every frame's picture is composed on the frame's views. The widescreen's middle and the lines the taller picture's two
// bands share with the view are drawn from the whole world (CtFrameWorldLand); they must be the 256 view's own, and so must
// the cells themselves (owLandCompare).
int fieldModeOwEdgeTest(FieldMain* fm) {
  enum { W = OWE_W, H = OWE_H, STEP = 2, N = 90 };
  static const int8_t kDir[5][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 }, { 1, 1 } };
  int frames = 0, over = 0, bad = 0; long px = 0, cells = 0, waves = 0, waveBad = 0, statics = 0, staticBad = 0; uint32_t fnv = 2166136261u;
  for (int id = 0; id < 8; id++) {
    int wf = 0, wo = 0; uint32_t wh = 2166136261u;
    for (int k = 0; k < 5; k++) {
      if (!worldInit(&fm->assets, &fm->wd, id)) { printf("owedge: world %d does not load\n", id); return 1; }
      worldEnterAt(&fm->wd, 768, 512);
      // (the world's own script sets the layers' registers in its first passes)
      for (int f = 0; f < 40; f++) { CtWorldDrawListReset(fm->wd.wram); CtWorldAmbientFrame(fm->wd.wram, &fm->wd.cam, &fm->wd.stm);
                                     owLatchShow(&fm->wd); CtWorldOamBuild(fm->wd.wram); }
      // (the camera stands N / 2 steps before the edge)
      const int dx = kDir[k][0] * STEP, dy = kDir[k][1] * STEP;
      uint8_t* wr = fm->wd.wram;
      const int at[2] = { dx ? (dx > 0 ? 0x600 - N : N) : CtWorldScrollAt(wr, WR_BG1HOFS_SHADOW),
                          dy ? (dy > 0 ? 0x400 - N : N) : CtWorldScrollAt(wr, WR_BG1VOFS_SHADOW) };
      static const int cur[2] = { WR_VIEW_COL, WR_VIEW_ROW }, scr[2] = { WR_BG1HOFS_SHADOW, WR_BG1VOFS_SHADOW };
      for (int k2 = 0; k2 < 4; k2++) { const int a = cur[k2 & 1] + (k2 & 2), v = at[k2 & 1] >> 3; wr[a] = (uint8_t)v; wr[a + 1] = (uint8_t)(v >> 8); }
      CtWorldTilemapBuild(&fm->wd.stm, wr);
      for (int k2 = 0; k2 < 4; k2++) { const int a = scr[k2 & 1] + (k2 & 2), v = at[k2 & 1]; wr[a] = (uint8_t)v; wr[a + 1] = (uint8_t)(v >> 8); }
      worldPalRefresh(&fm->wd, 0, 256);
      for (int f = 0; f < N; f++) {
        const int h0 = CtWorldScrollAt(wr, WR_BG1HOFS_SHADOW), v0 = CtWorldScrollAt(wr, WR_BG1VOFS_SHADOW);
        fm->wd.camShow = CtWorldShowOf(wr, &fm->wd.cam); fm->wd.haveShow = 1;
        CtWorldStreamNmi(&fm->wd.stm); worldUploadQueueEmpty(fm->wd.wram);
        const OwFrameAsk ask = { .kind = CT_WORLD_LAND, .level = 15, .W = W, .H = H };
        owFrameFill(&g_owFrame, &fm->wd, &g_frameWin, &ask);
        owWipeRowsFill(&g_frameWin, &g_owFrame);
        cells += owLandCompare(&g_owFrame);
        const long n = owEdgeLines(0);
        if (n) { if (bad < 8) printf("owedge: world %d walk %d frame %d cam (%d,%d): %ld lines differ\n", id, k, f, h0, v0, n); bad++; px += n; }
        wh = (wh ^ ctFnv32(oweSnes, sizeof oweSnes)) * 16777619u; wh = (wh ^ ctFnv32(oweWide, sizeof oweWide)) * 16777619u; wh = (wh ^ ctFnv32(oweBand, sizeof oweBand)) * 16777619u;
        if (f % 5 == 0) { owEdgeWave(&g_owFrame.lines, &g_owFrame.map); const long m = owEdgeLines(8); waves++; waveBad += m;
                          if (m && waveBad == m) printf("owedge: world %d walk %d frame %d cam (%d,%d): %ld lines differ under a wave\n", id, k, f, h0, v0, m); }
        if (f % 30 == 0) { statics++; staticBad += owEdgeStatic(); }
        wf++;
        CtWorldStreamApply(&fm->wd.stm, fm->wd.wram, dx, dy);
        wo += abs(CtWorldScrollAt(wr, WR_BG1HOFS_SHADOW) - h0) > 0x300 || abs(CtWorldScrollAt(wr, WR_BG1VOFS_SHADOW) - v0) > 0x200;
      }
    }
    printf("owedge: world %d: %d frames, %d edges crossed, pictures %08X\n", id, wf, wo, wh);
    frames += wf; over += wo; fnv = (fnv ^ wh) * 16777619u;
  }
  printf("owedge: %d frames, %d edges crossed, %d frames differ (%ld lines, %ld cells), pictures %08X\n", frames, over, bad, px, cells, fnv);
  printf("owedge: %ld frames again under a wave, %ld lines differ\n", waves, waveBad);
  printf("owedge: %ld frames of static, %ld lines differ\n", statics, staticBad);
  return bad || cells || waveBad || staticBad || over < 40;
}

// CT_OWRIDE_TEST=<wram> (D8): the boat-ride VM on an oracle overworld WRAM, its pc and position as they advance.
int fieldModeOwRideTest(FieldMain* fm) {
  static uint8_t owtmp[0x20000];
  FILE* wf = fopen(getenv("CT_OWRIDE_TEST"), "rb");
  size_t owgot = wf ? fread(owtmp, 1, 0x20000, wf) : 0;
  if (wf) fclose(wf);
  if (owgot != 0x20000) {                             // short read/open failure: comparing zeros/garbage
    fprintf(stderr, "owride: FAILED to read 128KB wram from %s (got %u bytes)\n",
            getenv("CT_OWRIDE_TEST"), (unsigned)owgot);   // below would be a false verdict -- bail
    return 1;
  }
  // Does the base $7F:0400 blob already contain the ride scripts? Compare $7F:0400..1A00.
  int d = -1; for (int i = 0x400; i < 0x1A00; i++) if (fm->wd.wram[0x10000 + i] != owtmp[0x10000 + i]) { d = i; break; }
  printf("owride: base $7F:0400-1A00 vs oracle: %s (firstDiff=$7F:%04X)\n", d < 0 ? "IDENTICAL" : "DIFFERS", d);
  // load objects only ($0B30-$1B30) keeping the base scripts, unless CT_OWRIDE_FULL=1
  if (getenv("CT_OWRIDE_FULL")) memcpy(fm->wd.wram, owtmp, 0x20000);
  else memcpy(fm->wd.wram + OWOBJ_BASE, owtmp + OWOBJ_BASE, 0x1000);
  CtWorldCamSeed(&fm->wd.cam, fm->wd.wram);
  int nfr = atoi(getenv("CT_OWRIDE_FRAMES") ? getenv("CT_OWRIDE_FRAMES") : "1200");
  uint16_t lastpc = 0xFFFF;
  for (int f = 0; f <= nfr; f++) {
    const uint8_t* B = fm->wd.wram + OWOBJ_CHILD_BASE;
    uint16_t pc = (uint16_t)(B[OWOBJ_PC] | (B[OWOBJ_PC + 1] << 8));
    int x = B[OWOBJ_XPOS] | (B[OWOBJ_XPOS + 1] << 8), y = B[OWOBJ_YPOS] | (B[OWOBJ_YPOS + 1] << 8);
    if (pc != lastpc) { printf("owride f%d boat pc%04X pos(%d,%d)\n", f, pc, x, y); lastpc = pc; }
    CtWorldDrawListReset(fm->wd.wram);
    CtWorldAmbientFrame(fm->wd.wram, &fm->wd.cam, &fm->wd.stm);
  }
  printf("owride: done %d frames\n", nfr); return 0;
}

// main()'s fresh scene entry (D8): the lead's C0/5709 placement, the C0/7506 camera, then C0/286C's door list, text
// palette, chests, tilemaps, object slots and palette sweep.
void fieldFreshEntry(FieldMain* fm) {
  // The ROM's order (objpal_allocator.md sec 8): the scene load C0/56B0 places every object through its script-init
  // runner C0/5709, and only then does the location entry C0/286C set the camera (0A50 -> 74A6 -> 7506/7553) and sweep
  // the palette slots (2881 -> C0/B0E6). The lead is placed here first, as C0/5709 does, unless its own fn0 placed it
  // (C0/42B8's arrival into $1800/$1880, or a later `8B`/`8D`: ct_vm_objload.c pcLeadInitArm); the camera still takes the arrival
  // tile (C0/7553 reads $0103).
  int arrTX = (int)fm->px / 16, arrTY = (int)fm->py / 16;
  { int L = CtScenePlayerObj(fm->f.vm);                    // (--at is the harness's own placement and wins)
    if (fm->atX >= 0 || !CtSceneLeadScriptPlaced(fm->f.vm, L, &fm->px, &fm->py))
      CtSceneSetActorPosF(fm->f.vm, L, fm->px, fm->py); }            // the ROM's C0/5709 lead placement
  if (!fm->stateRestored)                                  // a fresh load: the C0/7506 entry law alone (C0/A385-A4FB's BG2/BG3
    CtSceneLoadCameraEntry(fm->f.vm, arrTX, arrTY);        //   scroll was decoded in fieldLoad, before the init, with the map)
  else {                                               // a --loadstate snapshot: the $1D page re-cleared and re-decoded
    CtSceneCameraEntry(fm->f.vm, arrTX, arrTY);            //   over the restored one, as this entry always did for it
    uint8_t m1, m2, m3; CtFieldSceneMapHeader(fm->f.sd, &m1, &m2, &m3);
    CtSceneLayerScrollLoad(fm->f.vm, m1, m2, m3);
  }
  fieldDoorListApply("load", g_sndTraceFrame);         // C0/286C's first JSR (the list C0/28AA just emptied)
  fieldPaletteText(CtWramSys(fieldWram()));            // C0/2887 JSR C0/70E9: the text palette and the page copy
  fieldChestPrebumpWram(CtWramSys(fieldWram()), CtWramGlb(fieldWram()), fm->scene, fm->f.C.cw, fm->f.C.ch);   // ...then 0A50 -> A712
  fieldEntryTilemapFill(&fm->f, fm->scene);                    // C0/0A73-0AC0: the entry builds the tilemaps and DMAs them
                                                      //   clamp((arrTile-8)*16, mask), 16-aligned. The
                                                      //   arrival tile = the spawn tile (foot = tile*16+8/+16).
  fieldPassObjSlots();                                 // C0/2872 JSR C0/6F79
  // C0/2881 -> C0/B0E6, needs both of the above. Not over a restored F5 snapshot: the sweep is a location load's, and the
  // snapshot already holds what it wrote ($0F00, the slots, the animation timers) as the frame it was taken left them.
  if (!fm->stateRestored) CtScenePalSweepEntry(fm->f.vm);
}

// --loadwram (D8): seed the VM, the lead, the camera, the window and the BG from a lake state's WRAM block.
void fieldSeedFromLoadWram(FieldMain* fm) {
  if (fm->loadWramPath && fm->f.vm) {                           // --loadwram: seed the VM + player from a lake state's WRAM
    FILE* lf = fopen(fm->loadWramPath, "rb");
    uint8_t* fb = NULL; long sz = 0;
    if (lf) {
      fseek(lf, 0, SEEK_END); sz = ftell(lf); fseek(lf, 0, SEEK_SET);
      fb = (sz > 0) ? (uint8_t*)malloc((size_t)sz) : NULL;
      if (fb && fread(fb, 1, (size_t)sz, lf) != (size_t)sz) { free(fb); fb = NULL; }
      fclose(lf);
    }
    if (!fb) fprintf(stderr, "[loadwram] FAILED to read %s\n", fm->loadWramPath);
    else {
      long i = 0; while (i < sz && fb[i] != '\n') i++; i++;          // skip the header line
      uint8_t* wram = NULL;
      while (i + 11 <= sz) {
        if (fb[i + 3] != ':') break;
        int bsz = atoi((char*)(fb + i + 4));                          // "TAG:NNNNNN:<data>"
        if (memcmp(fb + i, "RAM", 3) == 0) {
          long n = bsz < 0x20000 ? bsz : 0x20000;                     // clamp to the block size AND the
          if (n > sz - i - 11) n = sz - i - 11;                       // file's actual remaining payload
          if (n < 0) n = 0;
          wram = (uint8_t*)calloc(1, 0x20000);
          if (wram) memcpy(wram, fb + i + 11, (size_t)n);
          break;
        }
        i += 11 + bsz;
      }
      if (wram) {
        CtSceneSeedFromWram(fm->f.vm, wram);
        // (Positions come from CtSceneSeedFromWram, which keeps the $1800/$1880 sub-pixel fraction; flooring
        //  them here would move the D9 staging walk, battle_ai_interp.md sec. 12.)
        int lead = wram[FV_PARTY_LEAD] / 2;                                   // $0197 = lead-PC X-offset = index*2
        int lx = wram[0x1800 + lead * 2] | (wram[0x1801 + lead * 2] << 8);
        int ly = wram[0x1880 + lead * 2] | (wram[0x1881 + lead * 2] << 8);
        if (lx || ly) {                                               // only override the spawn if the WRAM carries a
          fm->px = lx / 16.0; fm->py = ly / 16.0;                             // real lead position (oracle states do; a hand-
          fm->camSeeded = 1;                                              // built seed leaves $1800 zero -> keep the scene's
          // ...and the plane the lead stands on. $0155 is the player's z (collision.c's `plane`, written back
          // by C0/9C5C, defaulted to 1 by the location load at C0/0C4C LDA #01 / STA $55). `pz` is the host's
          // mirror, and field.c pushes it into $0155 before every collision call, so it must take the seed's value.
          fm->pz = wram[FR_LEAD_PLANE] & 3;
          // ...and the lead's facing. The A handler probes with the lead's own byte (C0/1ACA LDX $97 /
          // LDA $1600,X / ASL A / JSR C0/1CFC); `pfac` is the host's mirror of it.
          fm->pfac = wram[FV_OBJ_FACING + lead * 2] & 3;
        }
        // the camera comes from the WRAM seed ($1D page memcpy'd by CtSceneSeedFromWram) -- live + mid-phase
        fprintf(stderr, "[loadwram] seeded VM from %s, lead obj%d at (%.0f,%.0f)\n", fm->loadWramPath, lead, fm->px, fm->py);
        fieldWindowFromRom(CtSceneMem7E(fm->f.vm));          // the seed is a loaded location: its window is $2991's
        // ...and its BG: the maps as its WRAM holds them (an open door is a bumped cell there, C0/0D4C) and the frame each
        // animated record shows (the seed's VRAM is not in the image); the colours follow the live page every frame.
        fieldMapFromWram(&fm->f, CtSceneMem7E(fm->f.vm), "loadwram");
        memset(g_ctMapVouch, 1, sizeof g_ctMapVouch);   // (the seed is the cartridge's WRAM, every byte of it)
        CtVmBgWramMark(0xC800, 0xE000, 1);
        g_fieldVramReal = fieldSeedVramFromEnv("loadwram");   // (no VRAM with the seed: the OBJ words are not the cartridge's)
        free(wram);
      } else fprintf(stderr, "[loadwram] FAILED to find RAM block in %s\n", fm->loadWramPath);
      free(fb);
    }
  }
}

// --battletest / --menutest (D8): seed the VM and the lead from the raw 128KB WRAM capture, and the arena's BG.
void fieldSeedFromBattleWram(FieldMain* fm) {
  if (fm->btWram && fm->f.vm) {                                 // --battletest: seed the VM + player from the raw
    CtSceneSeedFromWram(fm->f.vm, fm->btWram);                  // 128KB WRAM image (reuses the --loadwram infra;
                                                        // the sidecar has no state-file framing)
    // (positions come from CtSceneSeedFromWram with their sub-pixel fraction, battle_ai_interp.md sec. 12.)
    int btLead = fm->btWram[0x197] / 2;                     // $0197 = lead-PC X-offset (idx*2)
    fm->px = (fm->btWram[0x1800 + btLead * 2] | (fm->btWram[0x1801 + btLead * 2] << 8)) / 16.0;
    fm->py = (fm->btWram[0x1880 + btLead * 2] | (fm->btWram[0x1881 + btLead * 2] << 8)) / 16.0;
    fm->camSeeded = 1;                                     // camera from the WRAM $1D page seed (mid-seek preserved)
    fprintf(stderr, "[battletest] seeded VM from %s, lead obj%d at (%.0f,%.0f)\n", fm->btWramPath, btLead, fm->px, fm->py);
    g_fieldVramReal = fieldSeedVramFromEnv("battletest");
    fieldWindowFromRom(CtSceneMem7E(fm->f.vm));              // the seed is a loaded location: its window is $2991's (the
                                                        //   load's own C0/7084 pass read the WRAM the seed replaced)
    // The arena is the field's BG as the IRQ last left it: a battle keeps the tile machine's records, its step tables and
    // the $7F:6000 characters, so what each animated record shows is read from them as for a --loadwram seed
    // (field_bg_anim.md). The map at $7E:3000 is not taken: nothing has checked it survives a battle.
    if (fm->f.sd && fieldTileAnimSeedShown(fm->f.sd, CtSceneMem7E(fm->f.vm))) fieldMapBake(&fm->f);
  }
}

// --loadstate (D8): restore a debug F5 snapshot at start-up (the scene is already loaded, the pointers match).
void fieldRestoreLoadState(FieldMain* fm) {
  if (fm->loadStatePath && fm->f.vm) {                           // --loadstate: restore a debug F5 snapshot at startup
    double plr[4]; int r = fieldStateLoad(fm->f.vm, fm->loadStatePath, plr);   // (scene already loaded, pointers match)
    fm->stateRestored = r > 0;
    if (r == 2) { fm->px = plr[0]; fm->py = plr[1]; fm->pz = (int)plr[2]; fm->pfac = (int)plr[3];   // full restore (incl. Z plane)
      fprintf(stderr, "[loadstate] restored %s, lead at (%.0f,%.0f)\n", fm->loadStatePath, fm->px, fm->py); }
    else if (r == 1) {                                   // older snapshot (VM only): resync from lead + derive Z
      int pl, sp, ax, ay, fa; CtSceneActor(fm->f.vm, CtScenePlayerObj(fm->f.vm), &pl, &sp, &ax, &ay, &fa);
      fm->px = ax; fm->py = ay; fm->pfac = fa;
      fm->pz = CtSceneMem7E(fm->f.vm)[0x0155] & 3;               // the snapshot's own $0155, not the tile's `zb & 3`
      fprintf(stderr, "[loadstate] restored %s (VM only), lead at (%d,%d)\n", fm->loadStatePath, ax, ay);
    } else fprintf(stderr, "[loadstate] FAILED (wrong scene? rebuild?) for %s\n", fm->loadStatePath);
    if (r) fieldMapFromWram(&fm->f, CtSceneMem7E(fm->f.vm), "loadstate");
  }
}

// main()'s reads of the naming screen's cursor and message box and the menu font (D8).
void fieldLoadNamingAssets(FieldMain* fm) {
  { uint32_t tl = 0; const uint8_t* tb = CtAssetGet(&fm->assets, CT_ASSET_NAMESPRITES, 1, &tl);  // cursor triangle
    if (tb && tl >= 2 + (uint32_t)tb[0] * tb[1] * 4) nsTri = tb; }
  { uint32_t gl = 0; const uint8_t* gb = CtAssetGet(&fm->assets, CT_ASSET_NAMEMSG, 0, &gl);       // "Enter a name" box
    if (gb && gl >= 8) nsMsg = gb; }
  { uint32_t ml = 0; const uint8_t* mb = CtAssetGet(&fm->assets, CT_ASSET_MENUFONT, 0, &ml);     // menu font
    if (mb && ml >= 256 * 16) {
      menuFont = mb;
      memcpy(menuFontC2Buf, mb, sizeof menuFontC2Buf);                                     // C2/968D: FF/8C60 ...
      memcpy(menuFontC2Buf + 0x30 * 16, CtMenuFontOverlayC9FC(), 0x100);                   //   + FF/C9FC at 0x30
      menuFontC2 = menuFontC2Buf; } }
}

// main()'s ROM set-up (D8): the battle module's ROM image, the ROM-free fallback, the container's tables and LZ
// streams, and the VM's hooks into them.
void fieldLoadRomTables(FieldMain* fm) {
  // The battle module's ROM tables (enemy stats CC/4700, names CC/6500, field enemy records E4/F600). Optional:
  // without them only a D8 battle stages zeroed enemy stats. The E4/F600 table is wired into the VM so a fresh
  // op-0x83 load writes the ROM's $1201,X byte (a WRAM-seeded scene already carries the oracle's value).
  { const char* rp = getenv("CT_ROM"); if (!rp) rp = CT_ROM_FILE;
    const char* noRom = getenv("CT_NO_ROM");                     // the ROM-free gate: run as if no dump were here
    int romOk = (noRom && *noRom) ? 0 : CtBattleLoadRom(rp);     // default = the ROM in the cwd
    if (!romOk && fm->datpath && !(noRom && *noRom)) {                                     // not in cwd -> try next to the assets file, so
      char alt[520];                                            // running from build/ (`--assets ../ct_assets.dat`)
      const char* s1 = strrchr(fm->datpath, '/'); const char* s2 = strrchr(fm->datpath, '\\');   // still finds the ROM.
      const char* sep = s1 > s2 ? s1 : s2;                       // (else the ROM-dependent char-init/item-names/
      if (sep && (size_t)(sep - fm->datpath) < sizeof alt - 40) {    //  battle silently do nothing: $2600 stays
        size_t n = (size_t)(sep - fm->datpath) + 1;                  //  zeroed and the menu shows Crono at level 0.)
        memcpy(alt, fm->datpath, n); memcpy(alt + n, CT_ROM_FILE, sizeof CT_ROM_FILE);
        romOk = CtBattleLoadRom(alt);
      }
    }
    // The ROM-free runtime (docs/ROM.md): a container made by the ROM-free setup holds every table and stream the
    // engine reads (CT_ASSET_TABLE / CT_ASSET_LZ), so no dump is needed. The engine still takes an image to index
    // through romview.h and src/lz.c: an empty one (zeros, never read; CT_ROM_CENSUS guards it like the dump).
    if (!romOk) {
      if (CtAssetsRomFree(&fm->assets) && CtBattleUseEmptyRom())
        { romOk = 1; fprintf(stderr, "[rom] no dump: running from %s alone (the ROM-free runtime)\n", fm->datpath ? fm->datpath : "ct_assets.dat"); }
      else
        fprintf(stderr, "[rom] note: ROM not found ('%s' + the assets dir), and the container is not a ROM-free one: "
                        "regenerate it (tools/setup.py) or name the dump with CT_ROM=<path>.\n", rp);
    }
    CtWorldSetOp4EHook(owWindowCallHook);                        // op 4E -> $C6:E241 / E27E through the translation
    // The ROM's small tables from the container (CT_ASSET_TABLE, src/romview.h); CT_TABLES_FROM_ROM=1 keeps the ROM.
    // (Before the handles below: the enemy records' pointer is the table's.)
    if (!getenv("CT_TABLES_FROM_ROM")) { CtRomViewUse(&fm->assets); CtRomViewPatch(CtRomApplyMemPatch); }
    if (romOk) { CtSceneSetEnemyRecTable(CtBattleFieldEnemyRecs(), 256 * 10);
      long rl = 0; const uint8_t* rb = CtBattleRom(&rl);          // + the full image for the load-op
      CtSceneSetRomImage(rb, rl); } }                             //   gfx/palette allocator mirrors
  // The LZ streams from the container (CT_ASSET_LZ, src/lz.h): a decompression of the ROM image's stream is served
  // from ct_assets.dat when it holds that stream (the bytes and both of C3/0557's costs); CT_LZ_FROM_ROM=1 keeps the ROM.
  { long rl = 0; const uint8_t* rb = CtBattleRom(&rl);
    if (rb && !getenv("CT_LZ_FROM_ROM")) { ct_lz_use_assets(&fm->assets, rb); ct_lz_add_rom_image(CtRomImage(NULL)); } }
  g_ctVramSink = fieldVramSink;                                   // the caption plane's DMAs (move.c) into this VRAM image
  g_ctSramSink = fieldSramSink;                                   // op FF 9F's store into the battery (move.c)
}

// CT_SPRITEPROBE=<sprite>,<frame> (moved out of main() unchanged, D8).
int fieldModeSpriteProbe(FieldMain* fm) {
  int sp = 0, af = 0;
  sscanf(getenv("CT_SPRITEPROBE"), "%d,%d", &sp, &af);
  static uint8_t idx[CT_SPR_W * CT_SPR_H]; uint8_t pal[48];   // 72 KB: not on the stack
  uint32_t sl = 0;
  const uint8_t* sb = CtAssetGet(&fm->assets, CT_ASSET_SPRITE, (uint32_t)sp, &sl);
  int ok = sb ? CtComposeSprite(sb, sl, af, idx, pal) : -1;
  printf("sprite %d frame %d: blob=%u ok=%d\n", sp, af, sl, ok);
  FILE* pf = fopen("build/sprprobe.raw", "wb");
  if (pf) { fwrite(pal, 48, 1, pf); fwrite(idx, sizeof idx, 1, pf); fclose(pf); }
  return 0;
}

// CT_DUMPMAP=<path> [CT_DUMPMAP_COPY] (moved out of main() unchanged, D8).
int fieldModeDumpMap(FieldMain* fm) {
  const char* cps = getenv("CT_DUMPMAP_COPY");       // optional "x1,y1,x2,y2,dx,dy,flags;..."
  if (cps && fm->f.sd) {
    int v[7], vi = 0, acc = 0, any = 0;
    for (const char* p = cps;; p++) {
      if (*p >= '0' && *p <= '9') { acc = acc * 16 + (*p - '0'); any = 1; }
      else if ((*p >= 'a' && *p <= 'f') || (*p >= 'A' && *p <= 'F')) { acc = acc * 16 + ((*p | 32) - 'a' + 10); any = 1; }
      else {
        if (any && vi < 7) v[vi++] = acc;
        acc = 0; any = 0;
        if (*p == ';' || !*p) {
          if (vi == 7) CtFieldSceneCopyTiles(fm->f.sd, v[0], v[1], v[2], v[3], v[4], v[5], v[6]);
          vi = 0;
          if (!*p) break;
        }
      }
    }
    fieldMapBake(&fm->f);
    CtFieldSceneDumpTiles(fm->f.sd, 23, 5, 27, 11);
  }
  if (fm->f.sd) CtMapCanvasNeedAll();
  FILE* mf = fopen(getenv("CT_DUMPMAP"), "wb");
  if (mf) { uint32_t dm[2] = {(uint32_t)fm->f.W, (uint32_t)fm->f.H};
            fwrite(dm, 8, 1, mf); fwrite(fm->f.base, (size_t)fm->f.W * fm->f.H * 3, 1, mf);
            if (fm->f.prio) fwrite(fm->f.prio, (size_t)fm->f.W * fm->f.H, 1, mf);   // + the FG prio mask
            fclose(mf); }
  printf("dumped %dx%d map\n", fm->f.W, fm->f.H);
  return 0;
}

// main()'s start-up choice (D8): the story flags $7F0000 the create-time prescan reads (--flags, the battletest
// capture, --loadwram, --loadstate, --newgame, the --boot SRAM scan) and the cold attract's power-on start.
void fieldStoryFlagsSetup(FieldMain* fm, uint8_t* gmem) {
  if (fm->flagsPath) { FILE* gf = fopen(fm->flagsPath, "rb"); if (gf) { fm->haveFlags = (fread(gmem, 1, 0x200, gf) == 0x200); fclose(gf); } }
  if (fm->btWram) { memcpy(gmem, fm->btWram + 0x10000, 0x200); fm->haveFlags = 1; }   // battletest: the capture's own
                                                     // $7F0000 story flags (storyline 8 gates scene 6's cast)
  // --loadwram: the seed's own story flags must reach the create-time prescan too. fieldLoad runs every object's
  // fn0 before CtSceneSeedFromWram overlays the WRAM, and a storyline branch there (op 0x18, C0/6442 `LDA $7F0000 /
  // CMP op1 / BCS`) tested against zero flags takes the wrong arm (scene 129 would kill its cutscene controller).
  if (fm->loadWramPath && !fm->haveFlags) {
    uint8_t* lw = fieldReadLakeWram(fm->loadWramPath);
    if (lw) { memcpy(gmem, lw + 0x10000, 0x200); fm->haveFlags = 1; free(lw); }
  }
  // Only a seed that is an overworld capture restores the captured object array (owBootstrapObjects). A field seed's later
  // world entry is an ordinary entry, and the ROM bootstraps it like any other -- the ferry's pay (scene 18 / 56, `E0 F0 03
  // 3F 28`) reaches its ride only through that bootstrap.
  if (fm->loadWramPath) {
    uint8_t* lw = fieldReadLakeWram(fm->loadWramPath);
    if (lw) { g_owObjFromCapture = (lw[MR_FIELD_LOCATION] | (lw[MR_FIELD_LOCATION + 1] << 8)) >= 0x1F0; free(lw); }
  }
  // --loadstate: the snapshot names its own scene ($0100 of the image it carries) and story page, so `--scene` is
  // optional. The restore below is same-scene only; a `--scene` that disagrees is reported, and the snapshot wins.
  if (fm->loadStatePath) {
    uint8_t sf[0x200]; int sl = CtSceneStateLoc(fm->loadStatePath, sf);
    if (sl >= 0) {
      if (fm->sceneSet && fm->scene != sl)
        fprintf(stderr, "[loadstate] %s was taken in loc %03X (scene %d), not scene %d -- loading its own\n",
                fm->loadStatePath, sl, sl, fm->scene);
      fm->scene = sl; fm->sceneSet = 1;
      if (!fm->haveFlags) { memcpy(gmem, sf, 0x200); fm->haveFlags = 1; }
    }
  }
  if (fm->newGame) {                       // new game: start at the title/naming scene 0 with the New-Game menu
    if (!fm->sceneSet) fm->scene = 0;          // flag glb[0x61]($7F0061)=1 set, so scene 0 runs the new-game setup
    gmem[0x61] = 1; fm->haveFlags = 1;     // (Crono naming + $54 bit7 + party init), not the attract demo (-> 433).
  }
  // ---- `--scene 433` from cold: the attract as the power-on reaches it ----
  // A cold `--scene` start into the attract (loc 1B1) plays the power-on that enters it (the reset C0/000E with its
  // driver upload, scene 0's boot script, 1B1's load with its sound posts C0/1B73 / C0/1B8B), on a blank cart. Frames
  // are numbered from the title's first tick; the 91 before it are -91..-1. boot_loader.md, "Source notes".
  fm->vehicleFrameBase = 0;
  if (fm->sceneSet && fm->scene == ATTRACT_LOC && !fm->loadWramPath && !fm->loadStatePath && !fm->newGame && !fm->bootNatural && fm->atX < 0 &&
      !fm->worldTest && !fm->battleTest && !fm->menuTest && fm->reenterDest < 0) {
    fm->bootNatural = 1; fm->scene = 0; fm->vehicleFrameBase = -ATTRACT_FRAME0; g_sramForceFresh = 1;
  }
  g_presentFrame0 = fm->vehicleFrameBase;
  // ---- --boot: the game's own cold entry (disasm/notes/boot_loader.md sec. 1) ----
  // The reset (C0/000E) runs C0/0057 `LDA #09 / JSL $C2:8004`, the SRAM scan C2/8D6A: a valid slot -> C2/95BB and
  // $7F0061 = 2, none -> C2/956E and $7F0061 = 0; scene 0's boot script routes on it. `--newgame` sets glb[0x61] = 1.
  if (fm->bootNatural) {
    if (!fm->sceneSet) fm->scene = 0;
    gmem[0x61] = (uint8_t)CtMenuSaveBootScan(fieldSram(), CT_SRAM_BYTES, CtWramSys(fieldWram()),
                                             ctCharBase, (long)sizeof ctCharBase);
    fm->haveFlags = 1;
    if (gmem[0x61] == 1) fm->newGame = 1;  // (never on the first pass -- the scan writes only 0 or 2)
    if (fm->selftest) printf("boot: SRAM scan (C2/8D6A) -> $7F0061=%d (%s)\n", gmem[0x61],
                         gmem[0x61] == 2 ? "cart holds a save" : "blank cart");
  }
}

// main()'s asset reads for the boxes, the naming screen and the menu's standing sprites (D8).
void fieldLoadUiAssets(FieldMain* fm) {
  fm->fontLen = 0; fm->font = CtAssetGet(&fm->assets, CT_ASSET_FONT, 0, &fm->fontLen);
  if (fm->font && fm->fontLen < FONT_GLYPHS + FONT_GLYPHS * 48u) fm->font = NULL;  // widths + 84 glyphs x 48B =
                                                     // cDrawGlyphP's reach; renderers null-check font
  g_font = fm->font;                                     // for the headless battle-shot compose (see g_font)
  { uint32_t wl = 0; const uint8_t* wb = CtAssetGet(&fm->assets, CT_ASSET_WINDOW, 0, &wl);
    if (wb && wl >= 1 + (uint32_t)wb[0] * 256 * 3) { tbWinH = wb[0]; tbWinPx = wb + 1; } }
  for (int c = 0; c < 8; c++) {                                                            // the naming's portraits
    uint32_t pl = 0; const uint8_t* pb = CtAssetGet(&fm->assets, CT_ASSET_PORTRAIT, c, &pl);
    if (pb && pl >= 2 + (uint32_t)pb[0] * pb[1] * 3) nsPortrait[c] = pb;
  }
  { uint32_t sl = 0; const uint8_t* sb = CtAssetGet(&fm->assets, CT_ASSET_NAMESPRITES, 0, &sl);  // hand
    if (sb && sl >= 2 + (uint32_t)sb[0] * sb[1] * 4) nsHand = sb; }
  // The seven menu standing sprites. sprite id == charId for the PCs (the VM's own op->charId map,
  // pcSprite() in ct_vm.c: ops 0x57/5C/62/68/6A/6C/6D -> 0..6), so CT_ASSET_SPRITE[c] is character c.
  for (int c = 0; c < 7; c++) {
    uint32_t sl2 = 0, al2 = 0;
    const uint8_t* sb2 = CtAssetGet(&fm->assets, CT_ASSET_SPRITE, (uint32_t)c, &sl2);
    const uint8_t* an2 = CtAssetGet(&fm->assets, CT_ASSET_SPRITEANIM, (uint32_t)c, &al2);
    if (!sb2 || !an2 || al2 < 5 || !an2[0]) continue;
    mnSprBlob[c] = sb2; mnSprBlobLen[c] = sl2;         // kept for the animator's compose-any-frame hook
    mnSprAnim[c] = an2; mnSprAnimLen[c] = al2;
    int af2 = an2[3];                                  // the standing frame (measured on all seven)
    uint8_t* sidx2 = (uint8_t*)malloc(CT_SPR_W * CT_SPR_H); uint8_t spal2[48];
    if (!sidx2) continue;
    if (CtComposeSprite(sb2, sl2, af2, sidx2, spal2)) {
      int x0 = CT_SPR_W, x1 = -1, y0 = CT_SPR_H, y1 = -1;
      for (int yy = 0; yy < CT_SPR_H; yy++)
        for (int xx = 0; xx < CT_SPR_W; xx++)
          if (sidx2[yy * CT_SPR_W + xx]) {
            if (xx < x0) x0 = xx; if (xx > x1) x1 = xx;
            if (yy < y0) y0 = yy; if (yy > y1) y1 = yy;
          }
      if (x1 >= x0 && y1 >= y0 && (x1 - x0 + 1) <= 255 && (y1 - y0 + 1) <= 255) {
        int bw = x1 - x0 + 1, bh = y1 - y0 + 1;
        uint8_t* blob = (uint8_t*)malloc(2 + (size_t)bw * bh * 4);
        if (blob) {
          blob[0] = (uint8_t)bw; blob[1] = (uint8_t)bh;
          for (int yy = 0; yy < bh; yy++)
            for (int xx = 0; xx < bw; xx++) {
              uint8_t v = sidx2[(y0 + yy) * CT_SPR_W + (x0 + xx)];
              uint8_t* d = blob + 2 + ((size_t)yy * bw + xx) * 4;
              d[0] = v ? spal2[v * 3] : 0; d[1] = v ? spal2[v * 3 + 1] : 0;
              d[2] = v ? spal2[v * 3 + 2] : 0; d[3] = v;   // alpha = the colour index (menu.c: F5ED/F628)
            }
          free(mnPartySprBuf[c]); mnPartySprBuf[c] = blob; mnPartySpr[c] = blob;
        }
      }
    }
    free(sidx2);
  }
}

// --desctest (moved out of main() unchanged, D8).
int fieldModeDescTest(FieldMain* fm) {
  (void)fm;
  // --desctest: the item/equip description line through the renderer path (CtMenuEquipDesc, the Equip screen's
  // bottom bar), which reads the ROM's table ($CC:2EB1 via C2/F2F3, baked by tools/_gen_menudesc.py). No other
  // check covers this text. The ids span a plain heal, three other line kinds, a tab (its ROM form carries
  // quotes), two stat bonuses, an id whose ROM string is empty, and the longest string in the table.
  static const int ids[] = { 0xBD, 0xC6, 0xC7, 0xC8, 0xCD, 0x95, 0x96, 0x98, 0xB6, 0xD6, 0x74 };
  int n = 0, empty = 0;
  for (int k = 0; k < (int)(sizeof ids / sizeof ids[0]); k++) {
    char d[40];
    int got = CtMenuEquipDesc(ids[k], d, sizeof d);
    // a raw CT code (the closing quote 0xE2; the opening one is ASCII '"') prints as {E2}, so the check sees it
    char pr[160]; int o = 0;
    for (const unsigned char* q = (const unsigned char*)(got > 0 ? d : ""); *q && o < (int)sizeof pr - 5; q++)
      o += (*q >= 0x80) ? snprintf(pr + o, sizeof pr - o, "{%02X}", *q) : snprintf(pr + o, sizeof pr - o, "%c", *q);
    pr[o] = 0;
    printf("desctest: %02X -> \"%s\"\n", ids[k], pr);
    if (got > 0) n++; else empty++;
  }
  { int tot = 0, cnt = CtMenuDescTable(&tot);
    printf("desctest: %d shown, %d empty; table %d entries, %d non-empty (CC/2EB1)\n",
           n, empty, cnt, tot); }
  return 0;
}

// --battletest / --menutest (D8): headless defaults and the 128KB oracle WRAM capture. 0 = the capture cannot be read.
int fieldBattleTestSetup(FieldMain* fm) {
  fm->btWram = NULL;                            // --battletest/--menutest: the raw 128KB oracle WRAM image
  if (fm->battleTest || fm->menuTest) {
    fm->selftest = 1;                                    // headless (SDL dummy driver + no frame governor)
    if (!fm->sceneSet) fm->scene = 6;                        // the capture is a scene-6 state (loc from its $0100)
    if (!fm->tframes) fm->tframes = fm->battleTest ? 3000 : 600; // frame cap (early exit on PASS/FAIL)
    if (fm->battleTest && !dbg.tbAutoAdv) dbg.tbAutoAdv = "1";   // auto-advance the script's textboxes (BB 04 victory line)
    // No automatic debug-end: --battletest runs the fight to the headless 4000-frame cap (fieldBattleConsumer) unless
    // CT_BATTLE_DEBUGEND is given. Note: do not arm it here with SDL_setenv; on Windows that is SetEnvironmentVariable,
    // which the CRT's getenv() never sees, so the platforms would differ.
    FILE* bf = fopen(fm->btWramPath, "rb");
    if (bf) {
      fm->btWram = (uint8_t*)calloc(1, 0x20000);
      if (fm->btWram && fread(fm->btWram, 1, 0x20000, bf) != 0x20000) { free(fm->btWram); fm->btWram = NULL; }
      fclose(bf);
    }
    if (!fm->btWram) { printf("%s: FAIL (cannot read 128KB wram '%s')\n", fm->battleTest ? "battletest" : "menutest", fm->btWramPath); return 0; }
  }
  return 1;
}

// main()'s option loop (D8): every `--option` sets FieldMain or runs a whole mode and returns its exit code;
// FIELD_ARGS_GO = carry on into the game.
int fieldParseArgs(FieldMain* fm, int argc, char** argv) {
  for (int i = 1; i < argc; i++) {
    if (!strcmp(argv[i], "--menucost") && i + 1 < argc) return fieldModeMenuCost(argc, argv, i);  // the menu open's priced slot scan for a battery (menu_cost.h),
    // --passcost <wram> <loc hex>: C0/286C's pass priced over a WRAM image taken AT the pass (an oracle dump, `ct.exe
    // --hookpc 286C` with CT_HOOK_DUMPWRAM) -- how field_cost.c is graded against the cartridge's traces
    // (tools/reload_cost_cmp.py). --reloadcost <wram> <loc hex> <x|c8>: the whole reload stretch over the WRAM the menu
    // leaves at its RTL.
    if ((!strcmp(argv[i], "--passcost") || !strcmp(argv[i], "--reloadcost")) && i + 2 < argc) {
      static uint8_t rom[0x400000], wr[0x20000];
      FILE* fr = fopen(CT_ROM_FILE, "rb"); FILE* fw = fopen(argv[i + 1], "rb");
      long rl = fr ? (long)fread(rom, 1, sizeof rom, fr) : 0;
      if (fw) { size_t n = fread(wr, 1, sizeof wr, fw); (void)n; }
      if (fr) fclose(fr); if (fw) fclose(fw);
      int loc = (int)strtol(argv[i + 2], NULL, 16);
      CtReloadCost rc; long v;
      if (!strcmp(argv[i], "--passcost")) v = ct_field_pass_cycles(rom, rl, wr, loc, &rc);
      else v = ct_field_reload_cycles(rom, rl, wr, loc, (i + 3 < argc && !strcmp(argv[i + 3], "c8"))
                                      ? CT_RELOAD_CALLER_C8 : CT_RELOAD_CALLER_X, &rc);
      printf("%s: loc %03X pre %ld pass %ld (slot-1 run %ld, %d drawn) total %ld%s%s\n", argv[i] + 2, loc, rc.pre,
             rc.pass, rc.vm, rc.objects, v, rc.why ? " -- NOT WALKED: " : "", rc.why ? rc.why : "");
      return 0;
    }
    if (!strcmp(argv[i], "--asccensus")) {                  // every PC anim script's opcodes (battle.c CtBattleAscCensus)
      if (!CtBattleLoadRom(CT_ROM_FILE)) { printf("asccensus: no ROM\n"); return 1; }
      CtBattleAscCensus(); return 0;
    }
    if (!strcmp(argv[i], "--walktest") && i + 1 < argc) { fm->walkDir = argv[++i][0]; continue; }  // headless sub-pixel walk
    if ((!strcmp(argv[i], "--assets") || !strcmp(argv[i], "--datonly")) && i + 1 < argc) fm->datpath = argv[++i];
    else if (!strcmp(argv[i], "--tables") && i + 1 < argc) i++;   // the table pack (a data-free build; read above)
    else if (!strcmp(argv[i], "--scene") && i + 1 < argc) { fm->scene = atoi(argv[++i]); fm->sceneSet = 1; }
    else if (!strcmp(argv[i], "--itemdemo")) g_itemDemo = 1;    // seed a wounded party + Tonic/items to test the item menu
    else if (!strcmp(argv[i], "--boot")) fm->bootNatural = 1;      // the game's own cold entry (boot_loader.md):
                                                              // C0/0057's SRAM scan decides $7F0061, scene 0's
                                                              // boot script then routes title / load / new game.
    else if (!strcmp(argv[i], "--newgame")) fm->newGame = 1;       // start a NEW GAME: scene 0 (naming + flag init,
                                                              // glb[0x61]=1) -> the overworld-pan changeloc is
                                                              // shortcut straight to the bedroom (loc 2), skipping
                                                              // the C2 1000 A.D. intro cinematic (498..271 chain).
    else if (!strcmp(argv[i], "--sramcheck") && i + 1 < argc) return fieldModeSramCheck(argc, argv, i);
    else if (!strcmp(argv[i], "--loadcheck") && i + 1 < argc) return fieldModeLoadCheck(argc, argv, i);
    else if (!strcmp(argv[i], "--saverepair") && i + 1 < argc) return fieldModeSaveRepair(argc, argv, i);
    else if (!strcmp(argv[i], "--loadflags") && i + 1 < argc) fm->flagsPath = argv[++i];
    else if (!strcmp(argv[i], "--walkscript") && i + 1 < argc) fm->walkScript = argv[++i];  // selftest: "u:30,r:10,a:1,." per-frame input
    else if (!strcmp(argv[i], "--walkpipe")) { fm->walkPipe = 1; fm->walkScript = ""; }   // a harness feeding the keys live
    else if (!strcmp(argv[i], "--walkfile") && i + 1 < argc) {   // the same, read from a file (a route past the command line's 32 K)
      FILE* wf = fopen(argv[++i], "rb"); long wn = 0; char* ws = NULL;
      if (wf) { fseek(wf, 0, SEEK_END); wn = ftell(wf); fseek(wf, 0, SEEK_SET); ws = (char*)malloc((size_t)wn + 1);
                if (ws) { wn = (long)fread(ws, 1, (size_t)wn, wf); ws[wn] = 0; } fclose(wf); }
      if (!ws) { fprintf(stderr, "--walkfile: cannot read %s\n", argv[i]); return 1; }
      fm->walkScript = ws;
    }
    else if (!strcmp(argv[i], "--play") && i + 1 < argc) fm->playScript = argv[++i];        // goal-directed drive (see the runner)
    else if (!strcmp(argv[i], "--talk") && i + 1 < argc) fm->talkObj = atoi(argv[++i]);
    else if ((!strcmp(argv[i], "--tframes") || !strcmp(argv[i], "--frames")) && i + 1 < argc) fm->tframes = atoi(argv[++i]);  // selftest: frames before capture
    else if (!strcmp(argv[i], "--page") && i + 1 < argc) fm->targetPage = atoi(argv[++i]);  // selftest: auto-advance to page N
    else if (!strcmp(argv[i], "--choose") && i + 1 < argc) fm->chooseSel = atoi(argv[++i]); // selftest: cursor on option N
    else if (!strcmp(argv[i], "--select")) fm->doSelect = 1;                                 // selftest: actually pick it
    else if (!strcmp(argv[i], "--at") && i + 2 < argc) { fm->atX = atoi(argv[i + 1]); fm->atY = atoi(argv[i + 2]); i += 2; }  // place the player (px py)
    else if (!strcmp(argv[i], "--loadwram") && i + 1 < argc) fm->loadWramPath = argv[++i];  // seed the VM from a lake state's WRAM (reproduce a savestate)
    else if (!strcmp(argv[i], "--statesize")) { printf("ctfs: sizeof(CtScene)=%u version=%u\n", CtSceneStateSize(), CtSceneStateVersion()); exit(0); }   // debug: the CTFS layout this build loads (tools/fixtures.py)
    else if (!strcmp(argv[i], "--loadstate") && i + 1 < argc) fm->loadStatePath = argv[++i];  // debug: restore an F5 snapshot at startup (same --scene)
    else if (!strcmp(argv[i], "--showprio")) fm->showPrio = 1;                              // debug: tint foreground tiles red
    else if (!strcmp(argv[i], "--gotoexit")) fm->gotoExit = 1;
    else if (!strcmp(argv[i], "--worldtest")) fm->worldTest = 1;   // headless: house -> overworld -> market -> overworld
    else if (!strcmp(argv[i], "--wramlife")) g_wramLifeOn = 1; // sentinel-probe the $7E lifetime per load
    else if (!strcmp(argv[i], "--reentertest") && i + 1 < argc) { fm->reenterDest = atoi(argv[++i]); fm->selftest = 1; }  // enter scene N via a transition
    else if (!strcmp(argv[i], "--battletest")) {               // headless: the GATO battle end-to-end (op 0xD8 ->
      fm->battleTest = 1;                                          // staging -> module -> debug-end -> Silver Points),
      if (i + 1 < argc && argv[i + 1][0] != '-') fm->btWramPath = argv[++i];   // checked against the pinned oracle bytes
    }
    else if (!strcmp(argv[i], "--menutest")) {                 // headless: X-menu open/close end-to-end (scripted X ->
      fm->menuTest = 1;                                            // fade -> save -> menu screen fnv32 + panel data ->
      if (i + 1 < argc && argv[i + 1][0] != '-') fm->btWramPath = argv[++i];   // B -> restore, resume byte-identical)
    }
    else if (!strcmp(argv[i], "--selftest")) { fm->selftest = 1; if (i + 1 < argc && argv[i + 1][0] != '-') fm->shot = argv[++i]; }
    else if (!strcmp(argv[i], "--titlefigs")) return fieldModeTitleFigs(argc, argv, i);
    else if (!strcmp(argv[i], "--seqstage")) return fieldModeSeqStage(argc, argv, i);
    else if (!strcmp(argv[i], "--owop05")) return fieldModeOwOp05(argc, argv, i);
    else if (!strcmp(argv[i], "--wipecall") && i + 2 < argc) return fieldModeWipeCall(argc, argv, i);
    else if (!strcmp(argv[i], "--owwincall") && i + 3 < argc) return fieldModeOwWinCall(argc, argv, i);
    else if (!strcmp(argv[i], "--owwinmask") && i + 4 < argc) return fieldModeOwWinMask(argc, argv, i);
    else if (!strcmp(argv[i], "--wipemask") && i + 1 < argc) return fieldModeWipeMask(argc, argv, i);
    else if (!strcmp(argv[i], "--seqtimeline")) return fieldModeSeqTimeline(argc, argv, i);
    else if (!strcmp(argv[i], "--sprtest")) fm->sprTest = 1;   // (printed after the assets load)
    else if (!strcmp(argv[i], "--desctest")) fm->descTest = 1;   // (printed after the assets load)
    else if (!strcmp(argv[i], "--wingradtest")) return fieldModeWinGradTest(argc, argv, i);
    else if (!strcmp(argv[i], "--techtest")) return fieldModeTechTest(argc, argv, i);
    else if (!strcmp(argv[i], "--mapbuildtest")) return fieldModeMapBuildTest();
    else if (!strcmp(argv[i], "--returntest")) fm->returnTest = 1;   // (run after the assets load)
    else if (!strcmp(argv[i], "--equiptest") && i + 1 < argc) return fieldModeEquipTest(argc, argv, i);
    else if (!strcmp(argv[i], "--itemtest") && i + 2 < argc) return fieldModeItemTest(argc, argv, i);   // headless item Use/Move/Organize logic check
  }
  return FIELD_ARGS_GO;
}
