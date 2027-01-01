// field_main.h - field.c main()'s state (FieldMain): the locals its setup and its frame loop share, in one struct so
// the loop's blocks can be functions over it and live in other files (docs/ROADMAP.md D8). Private to the Belthasar
// program; field.c and the field_*.c files it was split into include it after their other headers.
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
typedef struct Snes Snes;   // (the oracle beside the game, a check: field_lock.h)
#include "audio.h"   // CtAudio
#include <SDL.h>
#include "host_world.h"   // World
#include "assets.h"   // CtAssets
#include <stdint.h>
#include "world_run.h"
#include "menu_session.h"
#include "lead_step.h"
#include "room_loop.h"
#include "room_pause.h"
#include "timing_rule.h"   // CT_LOAD_FRAME_CYCLES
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

// field.c main()'s state: the locals its setup and its frame loop share, in one struct so that the loop's blocks
// can become functions over it (docs/ROADMAP.md D8). Each is assigned where main() declared it before.
#define CT_MSPRSEQ_N 45                            /* --menutest: menu frames of animator history kept */
typedef struct FieldMain {
  const char *datpath;
  const char *shot;
  const char *flagsPath;
  int sprTest;
  int descTest;
  int returnTest;
  const char *walkScript;
  int walkPipe;
  const char *playScript;
  int scene;
  int selftest;
  int talkObj;
  int gotoExit;
  int tframes;
  int targetPage;
  int chooseSel;
  int doSelect;
  int atX;
  int atY;
  int showPrio;
  int worldTest;
  char walkDir;
  int reenterDest;
  int newGame;
  int sceneSet;
  int bootNatural;
  const char *loadWramPath;
  const char *loadStatePath;
  int battleTest;
  int menuTest;
  CtDefeat defeat;                // a lost fight's way to the reset (room_loop.h)
  CtLeaving leaving;              // op 0xFF's fade before the program it jumps to
  CtLead lead;                    // the one the player walks: where, which way, this frame's step (lead_step.h)
  CtMenuSession menu;             // the menu that is open: where its hands stand, its tasks (menu_session.h)
  const char *btWramPath;
  uint8_t *btWram;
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
  World wd;
  uint32_t worldBlobLen;
  int haveWorld;
  int inWorld;
  int worldTick;
  int wtStage;
  uint8_t flagsBuf[0x200];
  int haveFlagsBuf;
  int audioOn;
  SDL_AudioDeviceID audioDev;
  int audioHz;
  int audioSamplesPerFrame;
  int16_t *audioBuf;
  CtAudio *audio;
  int wramSeeded;
  Snes *seedSpc;
  int ruleSpc;
  int ruleSeeded;
  int powerOn;
  uint8_t *sidx;
  uint8_t spal[48];
  uint8_t *front;
  AnimPlay animPlay[64];
  AnimPlay pPlay;
  int pIdleCtr;
  int pBlink;
  int pAnimMode;
  int pLastAf;
  int pLeadHold;
  int pLeadShown;
  int pLeadHoldAf;
  unsigned pRng;
  CtWorldRun ow;
  int running;
  int frameNo;
  int gameOver;
  int battlePhase;
  CtBattleHost liveHost;
  int battleReturnHold;
  int battleReturnWait;
  int battleReturnStall;
  int fieldIrqPreFlip;
  int fieldIrqLoadPrev;
  int fieldIrqCommit;
  int battleExitPoll;
  int battleBootPostAt;
  int battleTailLeft;
  int coldResetHold;
  int haltColour;                          // C0/2E1E's plain screen (CGRAM 0), the machine stopped; 0 = none
  long coldResetCyc;
  long coldResetWall;
  uint8_t battleInidisp;
  uint8_t *menuFrozen;
  int seqSeen;
  int noPcVisit;
  int noPcShot;
  int ldrShot;
  int introShot;
  int seqFadeAt;
  int seqBri0;
  int seqShot;
  int seqOpen;
  int seqOpenFrame;
  int raceOn;
  int raceEnded;
  int endOn;
  int endEnded;
  CtGwarp *gwN;
  int gwNState;
  int gwOpenF;
  int seqHold;
  int e5FieldWaits;
  int e5Seq;
  int e5TickFrame;
  int mtSprChar;
  uint8_t *menuFb;
  MtSnap mtPre;
  MtSnap mtPost;
  int mtNp;
  int mtDataOk;
  int mtResumeOk;
  uint32_t mtFnv;
  int mtItemOk;
  int mtStatusOk;
  int mtTechOk;
  int mtConfigOk;
  int mtFormOk;
  int mtSaveOk;
  int btBattleFrame;
  int battleResolved;
  int battleResolveFrame;
  int ngIntro;
  int ngIntroT;
  int ngIntroDone;
  int fade;
  int fadeBri;
  int gwPhase;
  int gwCtr;
  int gwOp;
  int gwLoop;
  int GW_SETUP;
  int loadFadeF0;
  int loadRamp;
  int loadRampSkip;
  int entrySweepPend;
  long loadPostTotal;
  CtLoadCost loadWalk;
  long loadWalkCyc;
  long load9dc3;
  long loadW;
  int loadW0;
  int loadHold;
  int pendKind;
  int pendWorld;
  int pendDest;
  int pendFac;
  int pendHasFlags;
  int pendStateLoc;
  int f9Until;                                     // F9 pressed on a loading frame: the frame it is given up on; -1 none
  double pendX;
  double pendY;
  int pendTileX;
  int pendTileY;
  int pendWX;
  int pendWY;
  uint8_t pendFlags[0x200];
  int selftestFrames;
  const char *tbStr;
  int tbStrLen;
  int tbPage;
  int tbReveal;
  int tbN;
  int tbLastIdx;
  int tbLastTbl;
  int tbPageStart[40];
  int tbNL;
  int tbLine;
  int tbTop;
  int tbAdv;
  int lastCamY;
  int tbAnim;
  int tbPageFollowed;
  int tbLineStepDue;
  int tbBreakAt;
  int tbPausePos[TB_MAXPAUSE];
  int tbPauseArg[TB_MAXPAUSE];
  int tbNPause;
  int tbPauseNext;
  int tbAutoEnd;
  int tbClose;
  int tbWasActive;
  int tbWasChoice;
  int tbLS[160];
  uint8_t tbLB[160];
  int choiceSel;
  int didSelect;
  int powerOnLoad;
  int coldResetReq;
  const char *coldResetWhy;
  int loadAtTop;
  int battleEndReq;
  int loadFadeEntry;
  int optionsReq;
  int romFade;
  int inLoadFade;
  int fieldResume;
  int fieldEntry;
  int fieldHeld;
  int fieldHeldPre;
  int wsDx;
  int wsDy;
  int wsA;
  int wsB;
  int wsX;
  int wsStart;
  uint16_t wsMask;
  uint16_t padTap;
  int drvCx;
  int drvCy;
  uint16_t padSerial;
  uint16_t padNew;
  uint16_t padHeld;
  uint8_t *glb;
  int pObj;
  int xferKind;
  int mlHead;
  int mlBody;
  int held881E;
  int pauseEnd;
  int tbTable;
  int tbIndex;
  int tbActive;
  int chestBox;
  int isChoice;
  int rebootReq;
  int rebootLoaded;
  int stageExit;
  int ldrArg;
  int gwId;
  int seqId;
  int atbGate;
  int tbPageEnd;
  int tbPageLen;
  int tbLast;
  int tbWinEnd;
  int tbLimit;
  int tbMore;
  int optFirst;
  int optLast;
  int nopt;
  const uint8_t *dbx;
  int decSt;
  int tbWaiting;
  int leadBusy;
  int ctlLocked;
  int e5Tick;
  int layerMoved;
  int bgDirty;
  int fieldNmi;
  int fieldIrqLoadWas;
  int camx;
  int camy;
  int romCamX;
  int romCamY;
  int sprDX;
  int sprDY;
  int fillHold;
  int bRaise;
  int wideW;
  int wideX;
  int wideXc;
  uint8_t *fbView;
  CtMotFrame *mot;
  int arenaShift;
  uint8_t *colKeepMask;
  int order[80];
  int lay[80];
  int sten[80];
  int nSten;
  int occlCut;
  int occlWin;
  int occlDrawn;
  int winOn;
  int defeatHold;
  int battleCompose;
  int fgSkipped;
  int nameId;
  Field f;
  CtPresentConfig pc;
  CtPresenter *pr;
  SDL_Window *win;
  uint8_t *fb;
  SDL_Event e;
  uint8_t *s7;
  const uint8_t *bx;
  int cw;
  int ch;
  int oy[80];
  int n;
  int nact;
  int tbBufPos;
  int tbBufN;
  int actorAf[64];
  // main()'s former locals and statics, read by the frame loop (D8):
  AnimPlay sidePlay[64];                      // the widescreen's side objects' own playback (picture only)
  AnimPlay tallPlay[64];                      // the extra lines' objects the ROM does not draw: their own playback (R3)
  uint8_t sideShown[64];                      // ...and which of them the sides drew last frame
  int objsFrame, objsHeld;                    // the last frame drawn with g_fieldObjs; its sprites are the frame before's
  int modObjsHeld, objsRestored;              // ...and what the mods place too, unless a snapshot was just restored
  struct CtHdFrame* hd;                       // the figures that take an art pack's pictures (hdraster.h), or NULL
  uint8_t mtSprSeq[CT_MSPRSEQ_N];             // --menutest: the animating member's pose, one per menu frame
  int mtHp[4];                                // Crono cur/max, Marle cur/max (for the verdict line)
  int tbSlotPos[4], tbSlotN[4];
} FieldMain;

// main()'s C0/011B save block (mSave) (field.c).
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
#define MENU_PHASE_PAUSE 6   // C0/18D9's Start pause (field_flow.c fieldPauseInput): the field held, no menu behind it
#define MENU_RIBBON() (!MENU_VIA_C8() && !fm->menu.exchOn)
#define FIGHT_IRQ_LINE 211
#define CT_TALL_HMAX 448                         // the display's picture's lines at most (hostDisplayPic: under 2 x 224)
#define CT_OW_LOAD_REST  3087224L   /* 8.90 load frames, measured on world 0 */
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
      fm->fadeBri = 0; \
      int rl = w[0x0100] | (w[0x0101] << 8), rtx = w[0x0102], rty = w[0x0103], rb = w[0x0104]; \
      if (fm->rebootLoaded >= 0) { fm->newGame = 0; fm->ngIntroDone = 1; } /* a loaded game is not */ \
      else if (fm->menu.ldrDone)      { fm->newGame = 1; } /* the new-game cinematic; a wiped one is */ \
      if (!((rl - 0x1F0) & 0x8000)) { /* C0/0069 `CPX #01F0 / BMI` -> the overworld */ \
        fm->haveWorld = worldInit(CtWramSys(fieldWram()), &fm->assets, &fm->wd, (rl & 0x1FF) - 0x1F0); /* C2/274D `AND #01FF` */ \
        if (!fm->haveWorld) { fm->pendKind = 0; fm->fade = 1; fm->coldResetHold = 1; } \
        if (fm->haveWorld) { fm->pendKind = 2; fm->pendWX = rtx * 8; fm->pendWY = rty * 8; fm->ngIntro = 0; \
                         memcpy(fm->flagsBuf, w + 0x10000, 0x200); fm->haveFlagsBuf = 1; fm->fade = 1; } \
      } else if (!((rl - 0x1FF) & 0x8000)) { /* C0/0072 `CPX #01FF / BMI`, else 0077 `LDX #7C00 / BRL 2E1E` */ \
        fm->pendKind = 0; fm->fade = 1; fm->coldResetHold = 1; fm->haltColour = 0x7C00; \
      } else { /* a field location: C0/42B8's arrival rule */ \
        fm->pendKind = 1; fm->pendDest = rl & 0x1FF; /* C0/092B: `LDA $01 / AND #01`, and $00 */ \
        fm->pendX = (rtx * 256 + ((rb & 0x04) ? 0x00 : 0x80)) / 16.0; \
        fm->pendY = (rty * 256 + ((rb & 0x08) ? 0x7F : 0xFF)) / 16.0; \
        fm->pendTileX = rtx; fm->pendTileY = rty; \
        fm->pendFac = rb & 3; \
        fm->pendHasFlags = 1; memcpy(fm->pendFlags, w + 0x10000, 0x200); \
        fm->fade = 1; \
      } \
      printf("reboot: JML C0:0000 -> loc %03X tile(%d,%d) bits%02X%s\n", rl, rtx, rty, rb, \
             fm->rebootLoaded >= 0 ? " [from a save]" : ""); \
    } while (0)

#endif
