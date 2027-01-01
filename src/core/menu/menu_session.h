// menu_session.h - the menu that is open: which screen, where its hands stand, what its tasks still have to do. The input
// (menu_input.c and the screens' menu_*_input.c) moves it, the drawing reads it.
#ifndef CT_MENU_SESSION_H
#define CT_MENU_SESSION_H
#include <stdint.h>
#include "menu.h"
#include "frame.h"

// Where the menu stands (CtMenuSession phase).
enum {
  MENU_PHASE_NONE,      // no menu
  MENU_PHASE_OPENING,   // asked for: the room or the world fades out behind it
  MENU_PHASE_SHELL,     // on the screen
  MENU_PHASE_RESUME,    // gone: the room fades back in, held still; the world fades in and runs
  MENU_PHASE_CLOSING,   // its own fade out
  MENU_PHASE_RELOAD,    // black: what it overwrote is loaded again
  MENU_PHASE_PAUSE,     // C0/18D9's Start pause: the room held, no menu behind it (field_flow.c fieldPauseInput)
};

typedef struct CtMenuSession {
  int phase;                       // MENU_PHASE_*
  int t;
  int shellF;
  int shellP;
  int bri;
  int reloadW;
  int reloadT;
  int fadeLive;
  int shellS0;
  uint8_t *stash;
  int stashOw;
  int owStashT;
  int opt;
  int prevL;
  int prevR;
  int enterPending;
  int enterFirst;
  int ribbonWait;
  int clockKept;
  int screen;
  int shopOn;
  int savePtOn;
  int exchOn;
  int exch68;
  int exchSong;
  int exchOld;
  int exchHold;
  int exchTail;
  int bagHidden;                    // C2/90FC hid the bag at $7E:9B96 (the items are confiscated); C2/9121 puts it back
  int exchWaveP;
  int nameOn;
  int name68;
  int nameOut;
  int nameId;
  int loaderOn;
  int ldrRebootPend;
  int statSub;
  int statSlot;
  int statChar;
  int eqListRise;
  int eqListFall;
  int eqRowsHold;
  int eqListFresh;
  int equipSlot;
  int eqSlide;
  int eqExit;
  int eqKey;
  int eqA45D;
  int eqLRYield;
  int eqSlideStep;
  int eqSlideO;
  int eqPrevId;
  int itemSlideStep;
  int itemSlideO;
  int techListRan;
  int techListIn;                         // the A that opens the list: its first C2/E984 call reads no button
  int pageBits;                           // $0D1D's page bits as the screen's input call gives them: 2 R, 1 L
  int memSlide;
  int memDir;
  int sbTask;
  int prevU;
  int prevD;
  int saveDoWrite;
  int saveRowsHold;
  int savePanelHold;
  int savePromptHold;
  int savePromptShown;
  int savePrompt;
  int techTab;
  int techRow;
  int techScroll;
  int techSlide;
  int techPageTop;
  int techColRow;
  int techTgt;
  int techPre;
  int techOvBuild;
  int techOvFirst;
  int techRet;
  int techShownMp;
  int techShownHp;
  int techPopCurve;
  int techPopPool;
  int techPopAmt[3][2];
  unsigned rngCur;
  uint8_t eqCand[0xF3];                // (the bag's 0xF2 and the end)
  uint8_t eqCnt[0xF3];
  uint8_t eqShowCand[0xF3];
  int eqShowCount;
  int eqCount;
  int eqCell;
  int eqScroll;
  int cfgCur;
  int cfgSub;
  int saveCur;
  int saveHoverPanel;
  int ldrCur;
  int ldrPrevDir;
  int ldrAsk;             // the load list's "Erase old save?" ($68 = 3): 4 on Yes, 5 on No, 0 not up
  int ldrHold, ldrHoldArm; // the one-controller option (settings.h eraseOnePad): the frames held, and both seen up on the list
  int ldrAskEnd;          // the frame after its Yes (C2/E906's yield), then the list settles off the empty row
  int ldrDone;
  int ldrPendSlot;
  CtMenuLoaderPlus ldrPlus;   /* New Game +: the question, and what the era's tiles hold */
  int ldrFadeF;
  int formSlot;
  int formPick;
  int itemRow;
  int itemScroll;
  int itemLabel;
  int itemPicked;
  int itemTgt;
  int itemInfo;
  int itemSub;
  int itemSubSeen;
  int techFresh;
  int winColour;
  int winDim;
  CtFrameMenuWeapons weapons;             // the party's weapon colours as the last C2/F5A7 left them
  int cfgFresh;
  int itemOrg;
  int itemTgtBuild;
  int itemPopCurve;
  int itemPopPool;
  int itemPopBits;
  int itemPopAmt[3][2];
  int itemB31C;
  int itemTabX;
  int itemAllTask;
  int navHandOk;
  long itemPopPal;
  int itemPinTask;
  int formPickTask;
  int formAnimReq;
  int sprBuiltAtP;
  int exchDrawn;                          // the exchange's screen has been drawn: its close's fade redraws it
  int exchFig;
  int itemAAFF;
  int nmLastId;
  int nmRow;
  int nmCol;
  int nmPos;
  int nmMsgShow;
  int atbSelRow;
  int atbTypeStep;
  uint8_t nmCt[6];
  CtMenuRibbonState hover;                // the ribbon as it stood at the last move, its picture until the new tab is built
  int stat0412, statDimSlot;
  uint8_t saveShowSram[0x2000];
  uint16_t techShown[3][2];               // the HP/MP C2/BEDC last drew into the party panels
  uint8_t itemShowBag[0x200];             // the rows on screen until C2/AE43 + FBE3 redraw them
  uint16_t itemShown[3][2];               // the HP/MP C2/AFED last drew into the overlay's panels
  int shellFirst, closeReq;   // the menu shell frame's first-frame flag and B-close request (per frame, D8)
} CtMenuSession;

#endif
