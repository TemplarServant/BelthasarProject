// field_main.h - field.c main()'s state (FieldMain): the locals its setup and its frame loop share, in one struct so
// the loop's blocks can be functions over it and live in other files (docs/ROADMAP.md D8). Private to the Belthasar
// program; the host and the field_*.c files it was split into include it after their other headers.
#ifndef CT_FIELD_MAIN_H
#define CT_FIELD_MAIN_H
#include "present.h"   // CtPresentConfig
#include "field_collide.h"   // Field
#include "host_text.h"   // TB_MAXPAUSE
#include "field_cost.h"   // CtLoadCost
#include "seq_gwarp.h"   // CtGwarp
#include "menu.h"   // CtMenuLoaderPlus
#include "battle.h"   // CtBattleHost
#include "field_sprite.h"   // AnimPlay
#include "audio.h"   // CtAudio
#include <SDL.h>
#include "host_world.h"   // World
#include "assets.h"   // CtAssets
#include <stdint.h>
#include "world_run.h"
#include "menu_session.h"
#include "lead_step.h"
#include "load_clock.h"
#include "fight_end.h"
#include "room_loop.h"
#include "room_pause.h"
#include "timing_rule.h"   // CT_LOAD_FRAME_CYCLES
#include "state_word.h"   // ctWord
// Which bake the scene handle's last CtFieldSceneBake was (scene.c): a count every successful bake of every handle
// moves on (0 = none yet), so a borrowed pointer into the bake's planes (frame.h CtFrameMap) can say which bake it is
// from. Declared here, not in scene.h: scene.h is in the oracle's source closure (tools/playthrough.py), and a port-only
// name there re-keys every playthrough state.
uint32_t CtFieldSceneBakeGen(void* h);

// The X-menu resume snapshot (--menutest, menu_entry.md sec. 4): everything the menu must not perturb.
typedef struct {
  double px, py; int camX, pz, pfac, party[3], n;
  int ax[64], ay[64], afc[64], ip[64], pr[64];
} MtSnap;

#define CT_MSPRSEQ_N 45                            /* --menutest: menu frames of animator history kept */
// What the command line asked for (fieldParseArgs). A player's run has none of it but the data's path and --boot.
typedef struct {
  const char *data, *shot, *flagsPath;
  int sprTest, descTest, returnTest;
  const char *walkScript;
  int walkPipe;
  const char *playScript;
  int selftest, talkObj, gotoExit, frames, targetPage, chooseSel, doSelect, atX, atY, showPrio, worldTest;
  char walkDir;
  int reenterDest, sceneSet, boot;
  const char *loadWramPath, *loadStatePath;
  int battleTest, menuTest;
  const char *battleWramPath;
  int selftestFrames;
} RunArgs;

// What the test drives remember between frames, and the census they print.
typedef struct {
  int noPcVisit, noPcShot, loaderShot, introShot, stageShot, worldStage;
  uint8_t *battleWram;
  int battleFrame, battleResolved, battleResolveFrame, textAdvances, didSelect, fgSkipped, occlCut, occlWin;
  int occlDrawn, menuSprChar;
  MtSnap menuPre, menuPost;
  int menuParty, menuDataOk, menuResumeOk;
  uint32_t menuFnv;
  int menuItemOk, menuStatusOk, menuTechOk, menuConfigOk, menuFormOk, menuSaveOk;
  uint8_t menuSprSeq[CT_MSPRSEQ_N];   // --menutest: the animating member's pose, one per menu frame
  int menuHp[4];   // Crono cur/max, Marle cur/max (for the verdict line)
} RunProbe;

// The sound device and the sound processor behind it.
typedef struct {
  int on;
  SDL_AudioDeviceID dev;
  int hz, perFrame;
  int16_t *buf;
  CtAudio *spc;
  int seedSpc;   // the state the run was seeded from came with its sound processor
  int ruleSpc, ruleSeeded;
} RunSound;

// The overworld: its data, and its run while the player is on it.
typedef struct {
  World data;
  uint32_t blobLen;
  int have, on, tick;
  CtWorldRun run;
} RunWorld;

// The fight on screen.
typedef struct {
  int phase;
  CtBattleHost host;
  uint8_t inidisp;
  int endReq, compose, defeatHold;
} RunFight;

// The lead's animation on the field (C0/9E84).
typedef struct {
  AnimPlay play;
  int idle, blink, mode, last, hold, shown, holdFrame;
  unsigned rng;
} RunLeadPose;

// Who may act in this frame. `held` (a menu fading over the room, the Start pause), with `resume` and `entry`, is set first, in
// frameTransition and by the menu's requests; frameWhoRuns sets from it what of the main loop runs (`head`, `body`, `stepHeld`);
// frame_room.c adds the prompt's and the lead's own gates.
typedef struct {
  int head, body, stepHeld, atbGate, leadBusy, locked, held, heldPre, resume, entry;
} RunTurn;

// The field's interrupts of this frame: where the line-211 IRQ fell against the main loop, and whether the field's NMI ran.
typedef struct {
  int preFlip, loadPrev, commit, loadWas, nmi;
} RunIrq;

// The game's own resets: the cold one ($00:FF00), and the reboot at C0/0000 a loaded game and a stage's end go through.
typedef struct {
  int hold;
  int stopColour;   // C0/2E1E's plain screen (CGRAM 0), the machine stopped; 0 = none
  int cold;
  const char *why;
  int reboot, loadedSlot;
} RunReset;

// The new game's camera over the 1000 A.D. world.
typedef struct {
  int on, t, done;
} RunPan;

enum { FADE_NONE, FADE_OUT, FADE_IN, FADE_LOAD };   // (LOAD: black, the place being loaded)
// The picture's fade: a location change's, and the ramp a load ends with.
typedef struct {
  int phase;        // FADE_*
  int level;        // the brightness, 0 to 15
  int landedAt;     // the frame the place landed on (C0/2848's entry)
  int entryFrame;   // 1 on that frame: the room's own loop does not run in it
  int ramp, rampSkip;
  int byRom;        // the game's own fade moves the brightness, not the host's
  int inLoad;       // a room's load and the ramp that follows it, both: the main loop is still in C0/2824
  int loadAtTop, sweepDue;
} RunFade;

enum { NEXT_NONE, NEXT_ROOM, NEXT_WORLD, NEXT_ROOM_FROM_WORLD };
// The place the game is about to go to, kept from the fade out's start to the load (stateLoc longer: a restored snapshot's,
// until the arrival's fade is over).
typedef struct {
  int kind, world, dest, facing, hasFlags, stateLoc;
  int f9Until;   // F9 pressed on a loading frame: the frame it is given up on; -1 none
  double x, y;
  int tileX, tileY, worldX, worldY;
  uint8_t flags[0x200];
} RunNext;

// A $C3 sequence stage (op 0xFF below $80): which one, and what its native program is doing.
typedef struct {
  int id, open, openFrame, hold, seen, fadeAt, bri0, raceOn, raceEnded, endOn, endEnded, e5FieldWaits, e5Seq, e5TickFrame;
  int e5Tick;
} RunStage;

// The gate warp (op 0xFF $80-$8F, bank $FD).
typedef struct {
  CtGwarp *native;
  int nativeState, openFrame, phase, counter, op, loop, setup, id;
  int leaves;   // this frame's reboot is the warp's end
} RunGate;

// The text box: the line being shown, its pages, its pauses, the choice in it.
typedef struct {
  const char *str;
  int len, page, shown, pages, lastIndex, lastTable, pageStart[40], lines, line, top, lastCamY, anim, pageFollowed;
  int lineStepDue, breakAt, pausePos[TB_MAXPAUSE], pauseArg[TB_MAXPAUSE], pauses, pauseNext, autoEnd, close;
  int wasActive, wasChoice, lineStart[160];
  uint8_t lineBreak[160];
  int choiceSel, table, index, active, chest, choice, pageEnd, pageLen, last, winEnd, limit, more, optFirst, optLast;
  int options;
  const uint8_t *dbx;
  int decision, waiting, bufPos, bufN, slotPos[4], slotN[4];
} RunText;

// The controller, as this frame's main loop reads it.
typedef struct {
  uint16_t serial, pressed, held, tap;
} RunPad;

// A test's scripted pad (--walkscript, --walkpipe, --play).
typedef struct {
  int dx, dy, a, b, x, start;
  uint16_t mask;
  int drvCx, drvCy;
} RunWalk;

// The view this frame is drawn through: the camera, the picture's width and the view's place in it (the widescreen, a mod).
typedef struct {
  int camX, camY, romCamX, romCamY, sprDX, sprDY, fillHold, raise, w, x, midX;
  uint8_t *fb;
  int arenaShift;
  uint8_t *colKeepMask;
  int cw, ch, layerMoved, bgDirty, winOn;
} RunView;

// The figures of the frame: each actor's animation, the order and the layers they are drawn in.
typedef struct {
  AnimPlay play[64];
  int order[80], layer[80], occluder[80], occluders, y[80], count, actors, pose[64];
  AnimPlay sidePlay[64];   // the widescreen's side objects' own playback (picture only)
  AnimPlay tallPlay[64];   // the extra lines' objects the ROM does not draw: their own playback (R3)
  uint8_t sideShown[64];   // ...and which of them the sides drew last frame
  int objsFrame;   // the last frame drawn with g_frame.objs; its sprites are the frame before's
  int objsHeld;
  int modObjsHeld;   // ...and what the mods place too, unless a snapshot was just restored
  int objsRestored;
  struct CtHdFrame *hd;   // the figures that take an art pack's pictures (hdraster.h), or NULL
} RunFigures;

// The run's state: every phase of a frame is a function over it. A part with a rule of its own (the lead, the menu, a load's
// clock, a fight's end) is a struct of the core's; the rest is here by subject.
typedef struct FieldMain {
  RunArgs args;
  RunProbe probe;
  RunSound sound;
  RunWorld world;
  RunFight fight;
  RunLeadPose pose;
  RunTurn turn;
  RunIrq irq;
  RunReset reset;
  RunPan pan;
  RunFade fade;
  RunNext next;
  RunStage stage;
  RunGate gate;
  RunText text;
  RunPad pad;
  RunWalk walk;
  RunView view;
  RunFigures figs;
  int scene;
  int newGame;
  CtDefeat defeat;                // a lost fight's way to the reset (room_loop.h)
  CtLeaving leaving;              // op 0xFF's fade before the program it jumps to
  CtLoadClock load;               // the frames the load of a place takes (load_clock.h)
  CtFightEnd fightEnd;            // the waits a fight begins and ends with (fight_end.h)
  CtLead lead;                    // the one the player walks: where, which way, this frame's step (lead_step.h)
  CtMenuSession menu;             // the menu that is open: where its hands stand, its tasks (menu_session.h)
  int haveFlags;
  int vehicleFrameBase;
  CtAssets assets;
  uint32_t fontLen;
  const uint8_t *font;
  int pfacInit;
  int prevF5;
  int prevF9;
  int camSeeded;
  int stateRestored;
  uint8_t flagsBuf[0x200];
  int haveFlagsBuf;
  int wramSeeded;
  int powerOn;
  uint8_t *sidx;
  uint8_t spal[48];
  uint8_t *front;
  int running;
  int exitDue;                             // C0/0C76: the exit whose fade is over commits this frame, after the pause is asked
  int frameNo;
  int gameOver;
  uint8_t *menuFrozen;
  uint8_t *menuFb;
  int optionsReq;
  uint8_t *glb;
  int pObj;
  int xferKind;
  int pauseEnd;
  int ldrArg;
  CtMotFrame *mot;
  int nameId;
  Field f;
  CtPresentConfig pc;
  CtPresenter *pr;
  SDL_Window *win;
  uint8_t *fb;
  SDL_Event e;
  uint8_t *s7;
  const uint8_t *bx;
} FieldMain;

// The C0/011B save block (mSave, field.c).
typedef struct {                         // the C0/011B save block, mirrored on the live values:
  int valid;                     //   $0102-4 lead tile/facing (written into the $7E image),
  double px, py;                 //   the player's own position ($7F1D09/0F/15, the three slots' position words
  int pz, pfac;                  //   and $0C00 pairs, are kept in the WRAM image itself). The camera is not saved
  //                                  here: it lives in the VM mem.s ($1D0A/$1D0E/$1D93/$1D96), which the menu freeze
  //                                  holds untouched (field_camera_unification.md G.2).
  uint8_t party[3];              //   ...and $0194-0196, the party shadow C0/1A1B compares on the way out.
} FieldSaveBlock;
extern FieldSaveBlock mSave;

// main()'s macros its frame-loop blocks use (they were defined inside main() before the blocks moved out).
#define MENU_VIA_C8() (fm->menu.shopOn || fm->menu.nameOn || fm->menu.loaderOn || fm->menu.savePtOn || fm->menu.exchOn == 2)
#define MENU_RIBBON() (!MENU_VIA_C8() && !fm->menu.exchOn)
#define FIGHT_IRQ_LINE 211
#define CT_TALL_HMAX 448                         // the display's picture's lines at most (hostDisplayPic: under 2 x 224)
// The shared reboot's at-black pend from $0100-$0104 (C0/0000 -> C0/005D -> C0/0066 `LDX $0100`): main()'s reboots and
// a native stage's end frame. Needs `fm` in scope.
// C0/0069-007A compares by the sign: 0000-01EF and 81FF-FFFF are a location, 01F0-81EF the overworld, 81F0-81FE a stop on a plain
// colour (C0/2E1E). Only the low nine bits name the place (C0/092B, C2/274D). A word that names none of the eight worlds is where
// the cartridge loses itself, the screen off and the NMI with it (C2/0021): nothing is pended, so the load never ends and nothing
// runs. Only a slot no save was ever in holds such a word. boot_loader.md sec. 5.
#define FIELD_REBOOT_PEND(w) do { \
      /* The reboot is at forced blank and does not ramp: C2/832F (the menu shell's last step before */ \
      /* `JML $C0:0000`) is `LDA #80 / STA $2100`, and C0/005D's first call (C0/0B4E) writes INIDISP */ \
      /* $80 again, so nothing is on screen until the destination fades itself in. */ \
      fm->fade.level = 0; \
      int rl = ctWord(w, MR_FIELD_LOCATION), rtx = w[MR_FIELD_LEAD_TILE_X], rty = w[MR_FIELD_LEAD_TILE_Y], rb = w[MR_FIELD_LEAD_FACING]; \
      if (fm->reset.loadedSlot >= 0) { fm->newGame = 0; fm->pan.done = 1; } /* a loaded game is not */ \
      else if (fm->menu.ldrDone)      { fm->newGame = 1; } /* the new-game cinematic; a wiped one is */ \
      if (!((rl - 0x1F0) & 0x8000)) { /* C0/0069 `CPX #01F0 / BMI` -> the overworld */ \
        fm->world.have = worldInit(CtWramSys(fieldWram()), &fm->assets, &fm->world.data, (rl & 0x1FF) - 0x1F0); /* C2/274D `AND #01FF` */ \
        if (!fm->world.have) { fm->next.kind = NEXT_NONE; fm->fade.phase = FADE_OUT; fm->reset.hold = 1; } \
        if (fm->world.have) { fm->next.kind = NEXT_WORLD; fm->next.worldX = rtx * 8; fm->next.worldY = rty * 8; fm->pan.on = 0; \
                         memcpy(fm->flagsBuf, w + 0x10000, 0x200); fm->haveFlagsBuf = 1; fm->fade.phase = FADE_OUT; } \
      } else if (!((rl - 0x1FF) & 0x8000)) { /* C0/0072 `CPX #01FF / BMI`, else 0077 `LDX #7C00 / BRL 2E1E` */ \
        fm->next.kind = NEXT_NONE; fm->fade.phase = FADE_OUT; fm->reset.hold = 1; fm->reset.stopColour = 0x7C00; \
      } else { /* a field location: C0/42B8's arrival rule */ \
        fm->next.kind = NEXT_ROOM; fm->next.dest = rl & 0x1FF; /* C0/092B: `LDA $01 / AND #01`, and $00 */ \
        fm->next.x = (rtx * 256 + ((rb & 0x04) ? 0x00 : 0x80)) / 16.0; \
        fm->next.y = (rty * 256 + ((rb & 0x08) ? 0x7F : 0xFF)) / 16.0; \
        fm->next.tileX = rtx; fm->next.tileY = rty; \
        fm->next.facing = rb & 3; \
        fm->next.hasFlags = 1; memcpy(fm->next.flags, w + 0x10000, 0x200); \
        fm->fade.phase = FADE_OUT; \
      } \
      printf("reboot: JML C0:0000 -> loc %03X tile(%d,%d) bits%02X%s\n", rl, rtx, rty, rb, \
             fm->reset.loadedSlot >= 0 ? " [from a save]" : ""); \
    } while (0)

// ---- What the game is doing: asked here, not put together again at each place ----
enum { RUN_ROOM, RUN_MENU, RUN_FIGHT, RUN_WORLD };
static inline int runMode(const FieldMain* fm) {
  return fm->world.on ? RUN_WORLD : fm->fight.phase ? RUN_FIGHT : fm->menu.phase ? RUN_MENU : RUN_ROOM;
}
// The room has the whole frame: no menu over it, no fight in it, and not the overworld.
static inline int roomHasFrame(const FieldMain* fm) { return runMode(fm) == RUN_ROOM; }
// On the overworld only the menu screen itself takes the frame away from the world: its fades are `LDX #0011 / JSR C2/0454` at
// C2/252F (entry) and C2/257F (exit) = 17 frames with the NMI and the object array C2/0333 running, so the opening and the
// resume run the world live under a brightness ramp. The reload (C2/2E72's restore, C2/2C93's rebuild) is NMI-off work with the
// world stopped: the menu's own frame keeps it black and counts it.
static inline int worldHasFrame(const FieldMain* fm) {
  const int p = fm->menu.phase;
  return fm->world.on && p != MENU_PHASE_SHELL && p != MENU_PHASE_CLOSING && p != MENU_PHASE_RELOAD;
}
// The menu has the frame: on screen or fading, but not over a room held still, which is drawn by the room's own phases.
static inline int menuHasFrame(const FieldMain* fm) { return fm->menu.phase != MENU_PHASE_NONE && !fm->turn.held; }
// A sequence stage or the gate warp draws the picture in the room's place.
static inline int stageHasPicture(const FieldMain* fm) { return fm->gate.native || (fm->stage.id >= 0 && fm->stage.open != 0); }
// The stage is one with a machine of its own (the race, the ending and the other entries), not the title's.
static inline int stageIsNative(const FieldMain* fm) { return fm->stage.raceOn || fm->stage.endOn; }

#endif
