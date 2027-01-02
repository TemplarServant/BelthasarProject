// main()'s command line (D8): mainArgsInit and mainParseArgs, moved out of main.c unchanged. ct and ct_oracle.
#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>
#include "ct_cpu_infra.h"
#include "dma.h"
#include "ct_shadow.h"
#include "harness_sweep_field.h"
#include "harness_sweep_battle.h"
#include "harness_util.h"
#include "harness_fieldcheck.h"
#include "harness_ow.h"
#include "harness_seq.h"
#include "harness_probe.h"
#include "battle.h"   // --sweepaitarget: C1/B8BB's resolvers (CtBattleAiResolveList)
#include "statehandler.h"
#include "main_args.h"


void mainArgsInit(MainArgs* m) {
  memset(m, 0, sizeof *m);
  m->romPath = DEFAULT_ROM;
  m->frames = 300;
  m->lzOffset = -1;
  m->seqPpuFrames = 1;
  m->seqPicFrames = 1;
  m->cpuTraceFrames = 1;
  m->xlatCmpFrames = 1;
  m->wipeDumpK = 1;
  m->wipeDumpEntry = 0xC3000E;
  m->wipeDumpExit = 0xC022FE;
  m->wipeDumpMaskPc = 0xC000CB;
  m->xlatEnFrames = 1;
  m->xlatPhFrames = 1;
  m->watchAddr = 0x7E0700;
  m->watchLen = 0x220;
  m->vmDiffDat = "ct_assets.dat";
  m->hookPc = -1;
  m->hookWatch = -1;
  m->count = 60;
  m->sceneIdx = -1;
  m->callSetup = (CtCallSetup){ 0, 0, 0, 0, CT_CALL_KEEP, CT_CALL_KEEP, 1, 0, 0, 0, 200000 };
  m->censusTeleS = -1;
  m->censusPre = 40;
  m->censusPost = 200;
  m->censusSpans = 200;
  m->teleMethod = "jmp";
  m->followObj = -1;
  m->loadCostLoc = -1;
}

int mainParseArgs(MainArgs* m, int argc, char** argv) {
  for (int i = 1; i < argc; i++) {
    if (!strcmp(argv[i], "--aram")) { m->doAram = 1; continue; }
    if (!strcmp(argv[i], "--audiotest")) { m->doAudioTest = 1; continue; }
    if (!strcmp(argv[i], "--songdirs")) { m->doSongDirs = 1; continue; }
#ifndef CT_ORACLE_ONLY      // (the slim oracle links neither the assets nor the audio)
    if (!strcmp(argv[i], "--lzpack") && i + 2 < argc) return runLzPack(argc, argv, i);
    if (!strcmp(argv[i], "--animoplen") && i + 1 < argc) return runAnimOpLen(argc, argv, i);
    if (!strcmp(argv[i], "--lzassets") && i + 1 < argc) return runLzAssets(argc, argv, i);
    if (!strcmp(argv[i], "--tabassets") && i + 1 < argc) return runTabAssets(argc, argv, i);
    if (!strcmp(argv[i], "--sndassets") && i + 1 < argc) return runSndAssets(argc, argv, i);
    if (!strcmp(argv[i], "--sndtiming") && i + 1 < argc) return runSndTiming(argc, argv, i);
#endif
    if (!strcmp(argv[i], "--songload") && i + 1 < argc) { m->songLoadSpec = argv[++i]; continue; }
    if (!strcmp(argv[i], "--at") && i + 1 < argc) { m->aramAt = argv[++i]; continue; }
    if (!strcmp(argv[i], "--scene") && i + 1 < argc) { m->sceneIdx = atoi(argv[++i]); continue; }
    if (!strcmp(argv[i], "--out") && i + 1 < argc) { m->sceneOut = argv[++i]; continue; }
    if (!strcmp(argv[i], "--aframe") && i + 1 < argc) { m->aframe = atoi(argv[++i]); continue; }
    if (!strcmp(argv[i], "--assets") && i + 1 < argc) { m->assetsPath = argv[++i]; continue; }
    if (!strcmp(argv[i], "--assetinfo") && i + 1 < argc) { m->assetInfo = argv[++i]; continue; }
    if (!strcmp(argv[i], "--datonly") && i + 1 < argc) { m->datOnly = argv[++i]; continue; }
    if (!strcmp(argv[i], "--datverify") && i + 1 < argc) { m->datVerify = argv[++i]; continue; }
    if (!strcmp(argv[i], "--datfield") && i + 1 < argc) { m->datField = argv[++i]; continue; }
    if (!strcmp(argv[i], "--field") && i + 1 < argc) { m->fieldDat = argv[++i]; continue; }
    if (!strcmp(argv[i], "--vm") && i + 1 < argc) { m->vmDat = argv[++i]; continue; }
    if (!strcmp(argv[i], "--vmdemo") && i + 1 < argc) { m->vmDemoDat = argv[++i]; continue; }
    if (!strcmp(argv[i], "--vmdiff") && i + 1 < argc) { m->vmDiffState = argv[++i]; continue; }
    if (!strcmp(argv[i], "--datf") && i + 1 < argc) { m->vmDiffDat = argv[++i]; continue; }
    if (!strcmp(argv[i], "--withpos")) { m->vmDiffPos = 1; continue; }
    if (!strcmp(argv[i], "--hookpc") && i + 1 < argc) { m->hookPc = (int)strtol(argv[++i], NULL, 16); continue; }
    if (!strcmp(argv[i], "--hookwatch") && i + 1 < argc) { m->hookWatch = (int)strtol(argv[++i], NULL, 16); continue; }
    if (!strcmp(argv[i], "--textdump") && i + 1 < argc) { m->textDump = argv[++i]; continue; }
    if (!strcmp(argv[i], "--full")) { m->full = 1; continue; }
    if (!strcmp(argv[i], "--frames") && i + 1 < argc) { m->frames = atoi(argv[++i]); m->framesSet = 1; }
    else if (!strcmp(argv[i], "--trace") && i + 1 < argc) m->traceN = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--lz") && i + 1 < argc) m->lzOffset = strtol(argv[++i], NULL, 16);
    else if (!strcmp(argv[i], "--sheetcheck")) m->doSheetCheck = 1;
    else if (!strcmp(argv[i], "--cgram") && i + 1 < argc) m->cgramOut = argv[++i];
    else if (!strcmp(argv[i], "--fb") && i + 1 < argc) m->fbOut = argv[++i];
    else if (!strcmp(argv[i], "--vram") && i + 1 < argc) m->vramOut = argv[++i];
    else if (!strcmp(argv[i], "--dumpflags") && i + 1 < argc) m->flagsOut = argv[++i];
    else if (!strcmp(argv[i], "--playflags") && i + 1 < argc) m->playFlagsOut = argv[++i];
    else if (!strcmp(argv[i], "--dumpoam") && i + 1 < argc) m->oamOut = argv[++i];
    else if (!strcmp(argv[i], "--findoam")) m->doFindOam = 1;
    else if (!strcmp(argv[i], "--checkstage1")) m->doCheckS1 = 1;
    else if (!strcmp(argv[i], "--checkoam")) m->doCheckOAM = 1;
    else if (!strcmp(argv[i], "--checksort")) m->doCheckSort = 1;
    else if (!strcmp(argv[i], "--checkxform")) m->doCheckXform = 1;
    else if (!strcmp(argv[i], "--movetest")) m->doMoveTest = 1;
    else if (!strcmp(argv[i], "--checkdecode")) m->doCheckDecode = 1;
    else if (!strcmp(argv[i], "--checkmove")) m->doCheckMove = 1;
    else if (!strcmp(argv[i], "--checkvel")) m->doCheckVel = 1;
    else if (!strcmp(argv[i], "--checkdir")) m->doCheckDir = 1;
    else if (!strcmp(argv[i], "--checkprio")) m->doCheckPrio = 1;
    else if (!strcmp(argv[i], "--verifyframe")) m->doVerifyFrame = 1;
    else if (!strcmp(argv[i], "--checkstep")) m->doCheckStep = 1;
    else if (!strcmp(argv[i], "--porttick")) m->doPortTick = 1;
    else if (!strcmp(argv[i], "--portrun")) m->doPortRun = 1;
    else if (!strcmp(argv[i], "--checkjoy")) m->doCheckJoy = 1;
    else if (!strcmp(argv[i], "--findplayer")) m->doFindPlayer = 1;
    else if (!strcmp(argv[i], "--watchwrite")) m->doWatchWrite = 1;
    else if (!strcmp(argv[i], "--watchcollide")) m->doWatchCollide = 1;
    else if (!strcmp(argv[i], "--checkcollide")) m->doCheckCollide = 1;
    else if (!strcmp(argv[i], "--sweepcollide")) m->doSweepCollide = 1;
    else if (!strcmp(argv[i], "--sweepclamp")) m->doSweepClamp = 1;
    else if (!strcmp(argv[i], "--checksolidat")) m->doCheckSolidAt = 1;
    else if (!strcmp(argv[i], "--checkcommit")) m->doCheckCommit = 1;
    else if (!strcmp(argv[i], "--checkactor")) m->doCheckActor = 1;
    else if (!strcmp(argv[i], "--checkclamp")) m->doCheckClamp = 1;
    else if (!strcmp(argv[i], "--tracemove")) m->doTraceMove = 1;
    else if (!strcmp(argv[i], "--checkctrl")) m->doCheckCtrl = 1;
    else if (!strcmp(argv[i], "--sweepactor")) m->doSweepActor = 1;
    else if (!strcmp(argv[i], "--sweepcb3a")) m->doSweepCb3a = 1;
    else if (!strcmp(argv[i], "--sweepc98a")) m->doSweepC98a = 1;
    else if (!strcmp(argv[i], "--sweepcad9")) m->doSweepCad9 = 1;
    else if (!strcmp(argv[i], "--sweepdrain")) m->doSweepDrain = 1;
    else if (!strcmp(argv[i], "--sweepaitarget")) m->doSweepAiTarget = 1;
#ifndef CT_ORACLE_ONLY
    else if (!strcmp(argv[i], "--sweepfxscatter")) m->doSweepFxScatter = 1;
#endif
    else if (!strcmp(argv[i], "--sweepaieval")) m->doSweepAiEval = 1;
    else if (!strcmp(argv[i], "--sweeptechpass")) m->doSweepTechPass = 1;
    else if (!strcmp(argv[i], "--sweepband25a3")) m->doSweepBand25A3 = 1;
    else if (!strcmp(argv[i], "--sweepfxline")) m->doSweepFxLineLate = 1;
    else if (!strcmp(argv[i], "--sweepshake")) m->doSweepFxLineLate = 2;
    else if (!strcmp(argv[i], "--sweepbganim")) m->doSweepFxLineLate = 3;
    else if (!strcmp(argv[i], "--sweepfxshape")) m->doSweepFxLineLate = 4;
    else if (!strcmp(argv[i], "--sweepfxquad")) m->doSweepFxLineLate = 5;
    else if (!strcmp(argv[i], "--sweepfxops")) m->doSweepFxLineLate = 6;
    else if (!strcmp(argv[i], "--sweepfx3d")) m->doSweepFxLineLate = 7;
    else if (!strcmp(argv[i], "--sweepfx80")) m->doSweepFxLineLate = 8;
    else if (!strcmp(argv[i], "--sweepfxmisc")) m->doSweepFxLineLate = 9;
    else if (!strcmp(argv[i], "--sweepfxcompose") && i + 3 < argc) { m->fxcState = argv[++i]; m->fxcF0 = atoi(argv[++i]); m->fxcF1 = atoi(argv[++i]); }
    else if (!strcmp(argv[i], "--sweeparenascroll") && i + 3 < argc) { m->arenaState = argv[++i]; m->fxcF0 = atoi(argv[++i]); m->fxcF1 = atoi(argv[++i]); }
    else if (!strcmp(argv[i], "--seqppucmp") && i + 2 < argc) { m->seqPpuState = argv[++i]; m->seqPpuFrames = atoi(argv[++i]); }
    else if (!strcmp(argv[i], "--seqpiccmp") && i + 2 < argc) { m->seqPicState = argv[++i]; m->seqPicFrames = atoi(argv[++i]); }
    else if (!strcmp(argv[i], "--racepiccmp") && i + 5 < argc) { for (int k = 0; k < 5; k++) m->rpcArgs[k] = argv[++i]; }
    else if (!strcmp(argv[i], "--gwarpcmp") && i + 2 < argc) { m->gwcState = argv[++i]; m->gwcFrames = atoi(argv[++i]); }
    else if (!strcmp(argv[i], "--xlatphase") && i + 4 < argc) { m->xlatPhState = argv[++i]; m->xlatPhPc = (uint32_t)strtoul(argv[++i], NULL, 16); m->xlatPhExtra = atoi(argv[++i]); m->xlatPhFrames = atoi(argv[++i]); }
    else if (!strcmp(argv[i], "--xlatentries") && i + 2 < argc) { m->xlatEnState = argv[++i]; m->xlatEnFrames = atoi(argv[++i]); }
    else if (!strcmp(argv[i], "--xlatcmp") && i + 2 < argc) { m->xlatCmpState = argv[++i]; m->xlatCmpFrames = atoi(argv[++i]); }
    else if (!strcmp(argv[i], "--calldump") && i + 6 < argc) { m->wipeDumpState = argv[++i]; m->wipeDumpK = atoi(argv[++i]); m->wipeDumpEntry = (uint32_t)strtoul(argv[++i], NULL, 16); m->wipeDumpExit = (uint32_t)strtoul(argv[++i], NULL, 16); m->wipeDumpIn = argv[++i]; m->wipeDumpOut = argv[++i]; m->wipeDumpMaskPc = 0; }
    else if (!strcmp(argv[i], "--wipeaudit") && i + 2 < argc) { m->wipeAuditState = argv[++i]; m->wipeAuditFrames = atoi(argv[++i]); }
    else if (!strcmp(argv[i], "--wipedump") && i + 4 < argc) { m->wipeDumpState = argv[++i]; m->wipeDumpK = atoi(argv[++i]); m->wipeDumpIn = argv[++i]; m->wipeDumpOut = argv[++i];
                                                                     if (i + 1 < argc && argv[i + 1][0] != '-') m->wipeDumpMask = argv[++i]; }
    else if (!strcmp(argv[i], "--cputrace") && i + 3 < argc) { m->cpuTraceState = argv[++i]; m->cpuTraceFrames = atoi(argv[++i]); m->cpuTraceOut = argv[++i]; }
    else if (!strcmp(argv[i], "--sweepmoveclass")) m->doSweepMoveClass = 1;
    else if (!strcmp(argv[i], "--sweepdeadflag")) m->doSweepDeadFlag = 1;
    else if (!strcmp(argv[i], "--sweepdeadflagpc")) m->doSweepDeadFlagPc = 1;
    else if (!strcmp(argv[i], "--sweepfxtri")) m->doSweepFxTri = 1;
    else if (!strcmp(argv[i], "--sweepmuldiv")) m->doSweepMulDiv = 1;
    else if (!strcmp(argv[i], "--sweephitroll")) m->doSweepHitRoll = 1;
    else if (!strcmp(argv[i], "--sweepstatfetch")) m->doSweepStatFetch = 1;
    else if (!strcmp(argv[i], "--sweepredirect")) m->doSweepRedirect = 1;
    else if (!strcmp(argv[i], "--sweeprng")) m->doSweepRng = 1;
    else if (!strcmp(argv[i], "--sweeprevalidate")) m->doSweepReval = 1;
    else if (!strcmp(argv[i], "--sweepdraw")) m->doSweepDraw = 1;
    else if (!strcmp(argv[i], "--sweepstage2")) m->doSweepStage2 = 1;
    else if (!strcmp(argv[i], "--sweeploader")) m->doSweepLoader = 1;
    else if (!strcmp(argv[i], "--sweepslot")) m->doSweepSlot = 1;
    else if (!strcmp(argv[i], "--sweepscreen")) m->doSweepScreen = 1;
    else if (!strcmp(argv[i], "--sweeplist")) m->doSweepList = 1;
    else if (!strcmp(argv[i], "--sweepinit")) m->doSweepInit = 1;
    else if (!strcmp(argv[i], "--sweepvram")) m->doSweepVram = 1;
    else if (!strcmp(argv[i], "--sweepanim")) m->doSweepAnim = 1;
    else if (!strcmp(argv[i], "--sweepiris")) m->doSweepIris = 1;
    else if (!strcmp(argv[i], "--sweeppoly")) m->doSweepPoly = 1;
    else if (!strcmp(argv[i], "--sweepop02")) m->doSweepOp02 = 1;
    else if (!strcmp(argv[i], "--sweepa88d")) m->sweepRoom = CT_SWEEP_WINDOW;
#ifndef CT_ORACLE_ONLY   // (the cartridge's own program stays the one its kept states were made with)
    else if (!strcmp(argv[i], "--sweepstep")) m->sweepRoom = CT_SWEEP_STEP;
    else if (!strcmp(argv[i], "--sweepqueue")) m->sweepRoom = CT_SWEEP_QUEUE;
#endif
    else if (!strcmp(argv[i], "--sweeptouch")) m->doSweepTouch = 1;
    else if (!strcmp(argv[i], "--sweepact")) m->doSweepAct = 1;
    else if (!strcmp(argv[i], "--sweepdoorlist")) m->doSweepAct = 2;   // (the same flag, as --sweepbganim rides doSweepFxLineLate)
    else if (!strcmp(argv[i], "--sweepsolid")) m->doSweepSolid = 1;
    else if (!strcmp(argv[i], "--sweepops")) m->doSweepOps = 1;
    else if (!strcmp(argv[i], "--sweepbits")) m->doSweepBits = 1;
    else if (!strcmp(argv[i], "--sweepacfd")) m->doSweepAcfd = 1;
    else if (!strcmp(argv[i], "--sweepaba2")) m->doSweepAba2 = 1;
    else if (!strcmp(argv[i], "--sweepsnap")) m->doSweepSnap = 1;
    else if (!strcmp(argv[i], "--sweepowregion")) m->doSweepOwRegion = 1;
    else if (!strcmp(argv[i], "--sweepowmusic")) m->doSweepOwMusic = 1;
    else if (!strcmp(argv[i], "--tracenpc")) m->doTraceNpc = 1;
    else if (!strcmp(argv[i], "--watchnpcpos")) m->doWatchNpcPos = 1;
    else if (!strcmp(argv[i], "--playermove")) m->doCheckMove2 = 1;
    else if (!strcmp(argv[i], "--playerframe")) m->doPlayerFrame = 1;
    else if (!strcmp(argv[i], "--watch") && i + 1 < argc) { m->watchAddr = (uint32_t)strtoul(argv[++i], NULL, 16);
      if (i + 1 < argc && argv[i + 1][0] != '-') m->watchLen = (uint32_t)strtoul(argv[++i], NULL, 16); }
    else if (!strcmp(argv[i], "--savestate") && i + 1 < argc) m->saveStateOut = argv[++i];
    else if (!strcmp(argv[i], "--loadstate") && i + 1 < argc) m->loadStateIn = argv[++i];
    else if (!strcmp(argv[i], "--stairtest") && i + 1 < argc) m->stairState = argv[++i];
    else if (!strcmp(argv[i], "--mash")) m->mashFlag = 1;
    else if (!strcmp(argv[i], "--script")) m->scriptFlag = 1;
    else if (!strcmp(argv[i], "--from") && i + 1 < argc) m->navFromState = argv[++i];
    else if (!strcmp(argv[i], "--serve") && i + 1 < argc) m->serveState = argv[++i];
    else if (!strcmp(argv[i], "--peek") && i + 2 < argc) { m->peekState = argv[++i]; m->peekOut = argv[++i]; }
    else if (!strcmp(argv[i], "--btn") && i + 1 < argc) m->peekBtn = (uint16_t)strtol(argv[++i], NULL, 16);
    else if (!strcmp(argv[i], "--btn2") && i + 1 < argc) m->peekBtn2 = (uint16_t)strtol(argv[++i], NULL, 16);
    else if (!strcmp(argv[i], "--frames2") && i + 1 < argc) m->peekFrames2 = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--btnscript") && i + 1 < argc) m->peekScript = argv[++i];
    else if (!strcmp(argv[i], "--owwatch") && i + 1 < argc) m->owWatchState = argv[++i];
    else if (!strcmp(argv[i], "--textwatch") && i + 1 < argc) m->textWatchState = argv[++i];
    else if (!strcmp(argv[i], "--checkowcam") && i + 1 < argc) m->owCamState = argv[++i];
    else if (!strcmp(argv[i], "--checkowmove") && i + 1 < argc) m->owMoveState = argv[++i];
    else if (!strcmp(argv[i], "--owstreamwatch") && i + 1 < argc) m->owStreamState = argv[++i];
    else if (!strcmp(argv[i], "--checkowstream") && i + 1 < argc) m->owCkStreamState = argv[++i];
    else if (!strcmp(argv[i], "--checkowentry") && i + 1 < argc) m->owEntryState = argv[++i];
    else if (!strcmp(argv[i], "--checkowreturn") && i + 1 < argc) m->owReturnState = argv[++i];
    else if (!strcmp(argv[i], "--checkfieldcam") && i + 1 < argc) m->fieldCamState = argv[++i];
    else if (!strcmp(argv[i], "--owforce") && i + 3 < argc) { m->owForceState = argv[++i]; m->owForceWorld = atoi(argv[++i]); m->owForceOut = argv[++i]; }
    else if (!strcmp(argv[i], "--owsprite") && i + 2 < argc) { m->owSprState = argv[++i]; m->owSprOut = argv[++i]; }
    else if (!strcmp(argv[i], "--owbirds") && i + 2 < argc) { m->owBirdState = argv[++i]; m->owBirdOut = argv[++i]; }
    else if (!strcmp(argv[i], "--owballoons") && i + 2 < argc) { m->owBalloonState = argv[++i]; m->owBalloonOut = argv[++i]; }
    else if (!strcmp(argv[i], "--owboat") && i + 2 < argc) { m->owBoatState = argv[++i]; m->owBoatOut = argv[++i]; }
    else if (!strcmp(argv[i], "--checkowobj") && i + 1 < argc) m->owObjState = argv[++i];
    else if (!strcmp(argv[i], "--owspawnwatch") && i + 1 < argc) m->owSpawnState = argv[++i];
    else if (!strcmp(argv[i], "--owbirdtrack") && i + 1 < argc) m->owTrackState = argv[++i];
    else if (!strcmp(argv[i], "--ppuregs") && i + 1 < argc) m->ppuRegsState = argv[++i];
    else if (!strcmp(argv[i], "--hdma") && i + 1 < argc) m->hdmaState = argv[++i];
    else if (!strcmp(argv[i], "--owprobe") && i + 2 < argc) { m->owProbeState = argv[++i]; m->owProbePrefix = argv[++i]; }
    else if (!strcmp(argv[i], "--cgramseq") && i + 1 < argc) m->cgramSeq = argv[++i];
    else if (!strcmp(argv[i], "--count") && i + 1 < argc) m->count = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--dump")) m->doDump = 1;
    else if (!strcmp(argv[i], "--portcheck")) m->doPortcheck = 1;
    else if (!strcmp(argv[i], "--bootcheck")) m->doBootcheck = 1;
    else if (!strcmp(argv[i], "--callrom") && i + 1 < argc) m->callRomAddr = argv[++i];
    else if (!strcmp(argv[i], "--loadcost") && i + 1 < argc) { m->loadCostLoc = atoi(argv[++i]); continue; }
    else if (!strcmp(argv[i], "--pokewram") && i + 1 < argc) { m->pokeSpec = argv[++i]; continue; }
    else if (!strcmp(argv[i], "--rega") && i + 1 < argc) m->callSetup.a = (uint16_t)strtol(argv[++i], NULL, 16);
    else if (!strcmp(argv[i], "--regx") && i + 1 < argc) m->callSetup.x = (uint16_t)strtol(argv[++i], NULL, 16);
    else if (!strcmp(argv[i], "--regy") && i + 1 < argc) m->callSetup.y = (uint16_t)strtol(argv[++i], NULL, 16);
    else if (!strcmp(argv[i], "--regdp") && i + 1 < argc) m->callSetup.dp = (uint32_t)strtol(argv[++i], NULL, 16);
    else if (!strcmp(argv[i], "--regdb") && i + 1 < argc) m->callSetup.db = (uint32_t)strtol(argv[++i], NULL, 16);
    else if (!strcmp(argv[i], "--m8"))  m->callSetup.m8 = 1;
    else if (!strcmp(argv[i], "--m16")) m->callSetup.m8 = 0;
    else if (!strcmp(argv[i], "--x8"))  m->callSetup.x8 = 1;
    else if (!strcmp(argv[i], "--x16")) m->callSetup.x8 = 0;
    else if (!strcmp(argv[i], "--carryin")) m->callSetup.carryIn = 1;
    else if (!strcmp(argv[i], "--long")) m->callSetup.isLong = 1;
    else if (!strcmp(argv[i], "--maxops") && i + 1 < argc) m->callSetup.maxOps = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--writes")) m->callRomWrites = 1;
    else if (!strcmp(argv[i], "--read") && i + 1 < argc) m->readSpec = argv[++i];
    else if (!strcmp(argv[i], "--monitor") && i + 1 < argc) m->monitorAddrs = argv[++i];
    else if (!strcmp(argv[i], "--lifetrace")) m->doLifeTrace = 1;
    else if (!strcmp(argv[i], "--battleoamrom")) m->doBattleOamRom = 1;
    else if (!strcmp(argv[i], "--loadcensus") && i + 1 < argc) m->censusState = argv[++i];
    else if (!strcmp(argv[i], "--censustele") && i + 4 < argc) {
      m->censusTeleS = (int)strtol(argv[++i], NULL, 0); m->censusTeleX = atoi(argv[++i]);
      m->censusTeleY = atoi(argv[++i]);                 m->censusTeleF = atoi(argv[++i]);
    }
    else if (!strcmp(argv[i], "--censuspre") && i + 1 < argc) m->censusPre = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--censuspost") && i + 1 < argc) m->censusPost = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--censusspans") && i + 1 < argc) m->censusSpans = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--censusnull")) m->censusNull = 1;
    else if (!strcmp(argv[i], "--censusout") && i + 1 < argc) m->censusOut = argv[++i];
    else if (!strcmp(argv[i], "--censusat") && i + 1 < argc) {
      uint32_t a = ctParseAddr(argv[++i], NULL);
      int off = (a >> 16) == 0x7F ? (int)(0x10000 | (a & 0xFFFF))
              : (a >> 16) == 0x7E ? (int)(a & 0xFFFF) : (int)(a & 0x1FFFF);
      m->censusAt = (uint32_t)off; m->censusAtOn = 1;
    }
    else if (!strcmp(argv[i], "--wwatch") && i + 1 < argc) m->lifeW = argv[++i];
    else if (!strcmp(argv[i], "--pcwatch") && i + 1 < argc) m->lifePc = argv[++i];
    else if (!strcmp(argv[i], "--followscene")) m->doFollowScene = 1;
    else if (!strcmp(argv[i], "--followvm")) m->doFollowVm = 1;
    else if (!strcmp(argv[i], "--followtest")) m->doFollowTest = 1;
    else if (!strcmp(argv[i], "--obj") && i + 1 < argc) m->followObj = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--input") && i + 1 < argc) m->inputScript = argv[++i];
    else if (!strcmp(argv[i], "--method") && i + 1 < argc) m->teleMethod = argv[++i];
    else if (!strcmp(argv[i], "--settle") && i + 1 < argc) m->settleN = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--json")) m->jsonOut = 1;
    else if (!strcmp(argv[i], "--diff")) m->diffOnly = 1;
    else if (!strcmp(argv[i], "--writer")) m->writerMode = 1;
    else if (!strcmp(argv[i], "--teleport") && i + 4 < argc) {
      m->teleOn = 1; m->teleScene = (int)strtol(argv[++i], NULL, 0);
      m->teleX = atoi(argv[++i]); m->teleY = atoi(argv[++i]); m->teleFace = atoi(argv[++i]);
    }
    else if (argv[i][0] == '-') {
      /* Typo'd / incomplete mode flags used to fall through silently into M0 or a
         wrong ROM path. Reject hard so agents and scripts cannot mistake a no-op. */
      fprintf(stderr, "ct: unknown or incomplete flag '%s'\n", argv[i]);
      fprintf(stderr, "     (positional non-flag args are ROM paths; modes need their args, e.g. --vmdiff STATE)\n");
      return 2;
    } else {
      m->romPath = argv[i];
    }
  }
  return MAIN_ARGS_GO;
}
