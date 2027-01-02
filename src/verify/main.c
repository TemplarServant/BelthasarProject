// main.c -- ct.exe, the oracle harness: the LakeSnes oracle (running the ROM) beside the C port, and the CLI
// modes that compare them. docs/DEBUG_SURFACE.md documents every mode and debug variable.
// With no mode flag it runs the M0 self-check: the oracle loads the ROM as HiROM, two oracles stay
// identical, the game boots far enough to render, the comparator catches one flipped byte, and the port
// copy-stub wiring is in place.
// Usage: ct[.exe] [rom-path] [--frames N] [--dump]
#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>
#include "rom_verify.h"
#include "ct_cpu_infra.h"
#include "dma.h"
#include "ct_lake_state.h"
#include "ct_shadow.h"
#include "harness_drive.h"
#include "harness_sweep_field.h"
#include "harness_sweep_battle.h"
#include "harness_util.h"
#include "harness_fieldcheck.h"
#include "harness_ow.h"
#include "harness_seq.h"
#include "harness_probe.h"
#include "harness_audio.h"
#include "harness_portrun.h"
#include "harness_serve.h"
#include "harness_assets.h"
#include "harness_dumps.h"
#include "harness_census.h"
#include "harness_vm.h"
#include "main_args.h"
#include "assets.h"
#include "statehandler.h"

// ---- Button-script cursor, shared by every drive mode: CtBtnScript / ctBtnNext, in harness_util.h ----

// (the asset directory and the VM's run, demo and lockstep diff (--assetinfo, --vm, --vmdemo, --vmdiff): harness_vm.c)

const char* DEFAULT_ROM = CT_ROM_FILE;   // (harness_util.h)

// (the oracle dumps and state modes: harness_dumps.c)

// (the location load's write census (--loadcensus) and the shadow check (--shadow): harness_census.c)

static void ctLogicalReport(void) {
  fprintf(stderr, "logical-frame: %ld hold(s), %ld cycles held, %ld valve release(s); %ld phase hold(s), %ld cycles\n",
          g_ctLogicalHolds, g_ctLogicalHeld, g_ctLogicalValves, g_ctLogicalPhaseHolds, g_ctLogicalPhaseHeld);
}
// The oracle-only build (ct_oracle.exe, CMakeLists.txt): this main() dispatching only the cartridge's own modes
// (--peek, --monitor, --hdma, --fb). Every other mode answers 97 and the marker below, so the linker decides which
// sources the oracle needs. The suite's oracle cache (tools/ctlib/oracle_cache.py) runs this binary for those
// modes and keys on its bytes, so a port edit leaves the cartridge side cached; on the marker it falls back to
// build/ct.exe.
#ifdef CT_ORACLE_ONLY
static int ctOracleOnlyRefuse(void) {
  fprintf(stderr, "ct_oracle: not an oracle mode -- run build/ct.exe\n");
  return 97;
}
#define CT_NOT_ORACLE(call) ctOracleOnlyRefuse()
#else
#define CT_NOT_ORACLE(call) (call)
#endif

// (MainArgs and its parser mainParseArgs: main_args.h / main_args.c)

int main(int argc, char** argv) {
#ifndef CT_ORACLE_ONLY   // the translated stages and the native sequences: not the cartridge's modes
  // --datastamp <ct_assets.dat>: was this container made by the extractor this build goes with (assets.h
  // CtAssetsFileCurrent, the test the launcher makes before it starts the game)?
  if (argc == 3 && !strcmp(argv[1], "--datastamp")) {
    int cur = CtAssetsFileCurrent(argv[2]);
    printf("datastamp: %s\n", cur ? "current" : "NOT current (another extractor's, or from before the stamp)");
    return cur ? 0 : 1;
  }
  if (argc == 3 && !strcmp(argv[1], "--mixreplay")) return runMixReplay(argc, argv);
  if ((argc == 3 || argc == 4) && !strcmp(argv[1], "--mixfuzz")) return runMixFuzz(argc, argv);
  if (argc == 4 && (!strcmp(argv[1], "--hdmabuild") || !strcmp(argv[1], "--hdmabuildxlat"))) return runHdmaBuild(argc, argv);
  if (argc == 4 && !strcmp(argv[1], "--hdmabuildcmp")) return runHdmaBuildCmp(argc, argv);
  if ((argc == 3 || argc == 4) && !strcmp(argv[1], "--snddrvfuzz")) return runSndDrvFuzz(argc, argv);
  if (argc >= 3 && !strcmp(argv[1], "--keepmusic")) return runKeepMusic(argc, argv);
  if (argc >= 4 && !strcmp(argv[1], "--snddrvsongs")) return runSndDrvSongs(argc, argv);
  if ((argc >= 3 && argc <= 5) && !strcmp(argv[1], "--hdmafuzz")) return runHdmaFuzz(argc, argv);
  if ((argc == 3 || argc == 4) && !strcmp(argv[1], "--racestep")) return runRaceStep(argc, argv);
  if (argc == 7 && !strcmp(argv[1], "--racestage")) return runRaceStage(argc, argv);
  if ((argc == 7 || argc == 8) && !strcmp(argv[1], "--seqstage")) return runSeqStage(argc, argv);
  if (argc == 2 && !strcmp(argv[1], "--seqbetweenfix")) return runSeqBetweenFix();
#endif
  // CT_ORACLE_VIRTUAL_BEAM (on by default under CT_ORACLE_LOGICAL; 0 turns it off): C3/02DD reads the virtual beam
  // (snes.c g_ctVirtualBeam = 2), the oracle side of every field-wipe / world-window comparison (CLAUDE.md, zelda3 model).
  { const char* vb = getenv("CT_ORACLE_VIRTUAL_BEAM"), *lg = getenv("CT_ORACLE_LOGICAL");   // the rule's oracle = the
    if (vb ? *vb != '0' : (lg && *lg)) g_ctVirtualBeam = 2; }                             //   logical mode + this
  // CT_ORACLE_LOGICAL=1: run by logical frames (snes.c snes_setLogicalFrames; CLAUDE.md, zelda3 model): vblank waits
  // for the CPU to reach a wait loop, so no main-loop iteration spills into the next frame (zelda3's
  // RunOrigAsmCodeOneLoop). CT_ORACLE_LOGICAL_TRACE=1 prints every hold. The run's totals print at exit.
  if (getenv("CT_ORACLE_LOGICAL")) { snes_setLogicalFrames(1); atexit(ctLogicalReport); }
  // ...and NMI-off work starts at phase 0 (snes.c g_ctLogicalLoads; see docs/DECISIONS.md, "NMI-off loads start
  // at phase 0"). CT_ORACLE_LOGICAL_LOADS=0 turns it off, for measurement.
  if (getenv("CT_ORACLE_LOGICAL")) {
    const char* ll = getenv("CT_ORACLE_LOGICAL_LOADS");
    g_ctLogicalLoads = !(ll && ll[0] == '0');
  }
  if (argc >= 2 && !strcmp(argv[1], "--shadow")) return CT_NOT_ORACLE(runShadow(argc, argv));
  static MainArgs m; mainArgsInit(&m);
  { int rc = mainParseArgs(&m, argc, argv); if (rc != MAIN_ARGS_GO) return rc; }
  CtRomSetPath(m.romPath);                      // the game's own tables are read from this ROM (rom_verify.h)

  if (m.loadCostLoc >= 0) return CT_NOT_ORACLE(runLoadCost(m.romPath, m.navFromState, m.loadCostLoc));
  if (m.doPortcheck) return CT_NOT_ORACLE(runPortCheck(m.romPath));
  if (m.doBootcheck) return CT_NOT_ORACLE(runBootCheck(m.romPath));
  if (m.callRomAddr) {
    if (m.callSetup.dp == CT_CALL_KEEP && !m.navFromState) m.callSetup.dp = 0x0100;  // scheduler DP
    return CT_NOT_ORACLE(runCallRom(m.romPath, m.navFromState, m.callRomAddr, &m.callSetup, m.settleN, m.callRomWrites, m.jsonOut, m.pokeSpec));
  }
  if (m.readSpec) return CT_NOT_ORACLE(runRead(m.romPath, m.navFromState, m.readSpec, m.settleN, m.jsonOut));
  if (m.doBattleOamRom) return CT_NOT_ORACLE(runBattleOamRom(m.romPath, m.navFromState,
      m.inputScript ? m.inputScript : m.peekScript, m.frames));
  if (m.doLifeTrace) return CT_NOT_ORACLE(runLifeTrace(m.romPath, m.navFromState, m.lifeW, m.lifePc,
      m.inputScript ? m.inputScript : m.peekScript, m.frames, m.settleN));
  if (m.censusState) return CT_NOT_ORACLE(runLoadCensus(m.romPath, m.censusState,
      m.inputScript ? m.inputScript : m.peekScript, m.censusTeleS, m.censusTeleX, m.censusTeleY, m.censusTeleF,
      m.censusPre, m.censusPost, m.censusAt, m.censusAtOn, m.censusSpans, m.censusNull, m.censusOut));
  if (m.monitorAddrs) return runMonitor(m.romPath, m.navFromState, m.monitorAddrs,
      m.inputScript ? m.inputScript : m.peekScript, m.frames, m.settleN, m.diffOnly, m.writerMode, m.jsonOut);
  if (m.doFollowScene) return CT_NOT_ORACLE(runFollowScene(m.romPath, m.navFromState,
      m.inputScript ? m.inputScript : m.peekScript, m.frames, m.settleN, m.jsonOut));
  if (m.doFollowVm) return CT_NOT_ORACLE(runFollowVm(m.romPath, m.navFromState, m.followObj,
      m.inputScript ? m.inputScript : m.peekScript, m.frames, m.settleN, m.jsonOut));
  if (m.doFollowTest) return CT_NOT_ORACLE(runFollowTest(m.romPath, m.navFromState, m.vmDiffDat, m.inputScript));
  if (m.teleOn) return CT_NOT_ORACLE(runTeleport(m.romPath, m.navFromState, m.teleScene, m.teleX, m.teleY, m.teleFace,
      m.teleMethod, m.frames, m.sceneOut));
  if (m.lzOffset >= 0) return CT_NOT_ORACLE(runLzTest(m.romPath, m.lzOffset));
  if (m.doSheetCheck) return CT_NOT_ORACLE(runSheetCheck(m.romPath));
  if (m.songLoadSpec) return CT_NOT_ORACLE(runSongLoad(m.romPath, m.songLoadSpec, m.navFromState));
  if (m.doSongDirs) return CT_NOT_ORACLE(runSongDirs(m.romPath, m.navFromState));
  if (m.doAudioTest) return CT_NOT_ORACLE(runAudioTest(m.romPath, m.framesSet ? m.frames : 25));
  if (m.doAram) return CT_NOT_ORACLE(runAramDump(m.romPath, m.navFromState, m.frames, m.sceneOut, m.aramAt));
  if (m.cgramOut) return CT_NOT_ORACLE(runDumpCgram(m.romPath, m.frames, m.cgramOut));
  if (m.fbOut) return runDumpFb(m.romPath, m.frames, m.scriptFlag, m.fbOut);
  if (m.vramOut) return CT_NOT_ORACLE(runDumpVram(m.romPath, m.frames, m.vramOut));
  if (m.serveState) return runServe(m.romPath, m.serveState);
  if (m.peekState) return runPeek(m.romPath, m.peekState, m.frames, m.peekBtn, m.peekFrames2, m.peekBtn2, m.peekScript, m.peekOut);
  if (m.owWatchState) return CT_NOT_ORACLE(runOwWatch(m.romPath, m.owWatchState));
  if (m.textWatchState) return CT_NOT_ORACLE(runTextWatch(m.romPath, m.textWatchState));
  if (m.owCamState) return CT_NOT_ORACLE(runCheckOwCam(m.romPath, m.owCamState));
  if (m.owMoveState) return CT_NOT_ORACLE(runCheckOwMove(m.romPath, m.owMoveState));
  if (m.owStreamState) return CT_NOT_ORACLE(runOwStreamWatch(m.romPath, m.owStreamState));
  if (m.owCkStreamState) return CT_NOT_ORACLE(runCheckOwStream(m.romPath, m.owCkStreamState));
  if (m.owEntryState) return CT_NOT_ORACLE(runCheckOwEntry(m.romPath, m.owEntryState));
  if (m.owReturnState) return CT_NOT_ORACLE(runCheckOwReturn(m.romPath, m.owReturnState));
  if (m.fieldCamState) return CT_NOT_ORACLE(runCheckFieldCam(m.romPath, m.fieldCamState));
  if (m.owForceState) return CT_NOT_ORACLE(runOwForce(m.romPath, m.owForceState, m.owForceWorld, m.owForceOut));
  if (m.owSprState) return CT_NOT_ORACLE(runOwSprite(m.romPath, m.owSprState, m.owSprOut));
  if (m.owBirdState) return CT_NOT_ORACLE(runOwBirds(m.romPath, m.owBirdState, m.owBirdOut));
  if (m.owBalloonState) return CT_NOT_ORACLE(runOwBalloons(m.romPath, m.owBalloonState, m.owBalloonOut));
  if (m.owBoatState) return CT_NOT_ORACLE(runOwBoat(m.romPath, m.owBoatState, m.owBoatOut));
  if (m.owObjState) return CT_NOT_ORACLE(runCheckOwObj(m.romPath, m.owObjState));
  if (m.owSpawnState) return CT_NOT_ORACLE(runOwSpawnWatch(m.romPath, m.owSpawnState));
  if (m.owTrackState) return CT_NOT_ORACLE(runOwBirdTrack(m.romPath, m.owTrackState));
  if (m.ppuRegsState) return CT_NOT_ORACLE(runPpuRegs(m.romPath, m.ppuRegsState, m.peekScript));
  if (m.hdmaState) return runHdmaProbe(m.romPath, m.hdmaState, m.peekScript);
  if (m.owProbeState) return CT_NOT_ORACLE(runOwProbe(m.romPath, m.owProbeState, m.owProbePrefix));
  if (m.saveStateOut) return CT_NOT_ORACLE(runSaveState(m.romPath, m.frames, m.mashFlag, m.saveStateOut));
  if (m.loadStateIn) return CT_NOT_ORACLE(runLoadState(m.romPath, m.loadStateIn, m.flagsOut));
  if (m.stairState) return CT_NOT_ORACLE(runStairTest(m.romPath, m.stairState));
  if (m.flagsOut) return CT_NOT_ORACLE(runDumpFlags(m.romPath, m.frames, m.flagsOut));
  if (m.playFlagsOut) return CT_NOT_ORACLE(runPlayFlags(m.romPath, m.frames, m.playFlagsOut));
  if (m.oamOut) return CT_NOT_ORACLE(runDumpOam(m.romPath, m.frames, m.mashFlag, m.scriptFlag, m.oamOut));
  if (m.doFindOam) return CT_NOT_ORACLE(runFindOam(m.romPath, m.frames, m.mashFlag, m.scriptFlag, m.watchAddr, m.watchLen));
  if (m.doCheckS1) return CT_NOT_ORACLE(runCheckStage1(m.romPath));
  if (m.doCheckOAM) return CT_NOT_ORACLE(runCheckOAM(m.romPath));
  if (m.doCheckSort) return CT_NOT_ORACLE(runCheckSort(m.romPath));
  if (m.doCheckXform) return CT_NOT_ORACLE(runCheckXform(m.romPath));
  if (m.doMoveTest) return CT_NOT_ORACLE(runMoveTest(m.romPath));
  if (m.doCheckDecode) return CT_NOT_ORACLE(runCheckDecode(m.romPath));
  if (m.doCheckMove) return CT_NOT_ORACLE(runCheckMove(m.romPath));
  if (m.doCheckVel) return CT_NOT_ORACLE(runCheckVel(m.romPath));
  if (m.doCheckDir) return CT_NOT_ORACLE(runCheckDir(m.romPath));
  if (m.doCheckPrio) return CT_NOT_ORACLE(runCheckPrio(m.romPath));
  if (m.doVerifyFrame) return CT_NOT_ORACLE(runVerifyFrame(m.romPath));
  if (m.doCheckStep) return CT_NOT_ORACLE(runCheckStep(m.romPath));
  if (m.doPortTick) return CT_NOT_ORACLE(runPortTick(m.romPath));
  if (m.doPortRun) return CT_NOT_ORACLE(runPortRun(m.romPath));
  if (m.doCheckJoy) return CT_NOT_ORACLE(runCheckJoy(m.romPath));
  if (m.doFindPlayer) return CT_NOT_ORACLE(runFindPlayer(m.romPath));
  if (m.doWatchWrite) return CT_NOT_ORACLE(runWatchWrite(m.romPath));
  if (m.doWatchCollide) return CT_NOT_ORACLE(runWatchCollide(m.romPath));
  if (m.doCheckCollide) return CT_NOT_ORACLE(runCheckCollide(m.romPath));
  if (m.doSweepCollide) return CT_NOT_ORACLE(runSweepCollide(m.romPath));
  if (m.doSweepClamp) return CT_NOT_ORACLE(runSweepClamp(m.romPath));
  if (m.doCheckSolidAt) return CT_NOT_ORACLE(runCheckSolidAt(m.romPath));
  if (m.doCheckCommit) return CT_NOT_ORACLE(runCheckCommit(m.romPath));
  if (m.doCheckActor) return CT_NOT_ORACLE(runCheckActor(m.romPath));
  if (m.doCheckClamp) return CT_NOT_ORACLE(runCheckClamp(m.romPath));
  if (m.doTraceMove) return CT_NOT_ORACLE(runTraceMove(m.romPath));
  if (m.doCheckCtrl) return CT_NOT_ORACLE(runCheckCtrl(m.romPath));
  if (m.doSweepActor) return CT_NOT_ORACLE(runSweepActor(m.romPath));
  if (m.doSweepCb3a) return CT_NOT_ORACLE(runSweepCb3a(m.romPath));
  if (m.doSweepC98a) return CT_NOT_ORACLE(runSweepC98a(m.romPath));
  if (m.doSweepCad9) return CT_NOT_ORACLE(runSweepCad9(m.romPath));
  if (m.doSweepDrain) return CT_NOT_ORACLE(runSweepDrain(m.romPath));
#ifndef CT_ORACLE_ONLY   // (the oracle's program, and what its cache holds, stay the same)
  if (m.doSweepFxScatter) return CT_NOT_ORACLE(runSweepFxScatter(m.romPath));
#endif
  if (m.doSweepAiTarget) return CT_NOT_ORACLE(runSweepAiTarget(m.romPath));
  if (m.doSweepAiEval) return CT_NOT_ORACLE(runSweepAiEval(m.romPath));
  if (m.doSweepTechPass) return CT_NOT_ORACLE(runSweepTechPass(m.romPath));
  if (m.doSweepBand25A3) return CT_NOT_ORACLE(runSweepBand25A3(m.romPath));
  if (m.doSweepFxLineLate == 4) return CT_NOT_ORACLE(runSweepFxShape(m.romPath));
  if (m.doSweepFxLineLate == 5) return CT_NOT_ORACLE(runSweepFxQuad(m.romPath));
  if (m.doSweepFxLineLate == 6) return CT_NOT_ORACLE(runSweepFxOps(m.romPath));
  if (m.doSweepFxLineLate == 7) return CT_NOT_ORACLE(runSweepFx3d(m.romPath));
  if (m.doSweepFxLineLate == 8) return CT_NOT_ORACLE(runSweepFx80(m.romPath));
  if (m.doSweepFxLineLate == 9) return CT_NOT_ORACLE(runSweepFxMisc(m.romPath));
  if (m.doSweepFxLineLate == 3) return CT_NOT_ORACLE(runSweepBgAnim(m.romPath));
  if (m.doSweepFxLineLate == 2) return CT_NOT_ORACLE(runSweepShake(m.romPath));
  if (m.doSweepFxLineLate) return CT_NOT_ORACLE(runSweepFxLine(m.romPath));
  if (m.arenaState) return CT_NOT_ORACLE(runSweepArenaScroll(m.romPath, m.arenaState, m.fxcF0, m.fxcF1));
  if (m.fxcState) return CT_NOT_ORACLE(runSweepFxCompose(m.romPath, m.fxcState, m.fxcF0, m.fxcF1));
  if (m.seqPpuState) return CT_NOT_ORACLE(runSeqPpuCmp(m.romPath, m.seqPpuState, m.seqPpuFrames));
  if (m.seqPicState) return CT_NOT_ORACLE(runSeqPicCmp(m.romPath, m.seqPicState, m.seqPicFrames));
  if (m.gwcState) return CT_NOT_ORACLE(runGwarpCmp(m.romPath, m.gwcState, m.gwcFrames));
  if (m.rpcArgs[0]) return CT_NOT_ORACLE(runRacePicCmp(m.romPath, m.rpcArgs[0], m.rpcArgs[1], atoi(m.rpcArgs[2]), (int)strtol(m.rpcArgs[3], NULL, 16), atoi(m.rpcArgs[4])));
  if (m.cpuTraceState) return CT_NOT_ORACLE(runCpuTrace(m.romPath, m.cpuTraceState, m.cpuTraceFrames, m.cpuTraceOut));
  if (m.xlatCmpState) return CT_NOT_ORACLE(runXlatCmp(m.romPath, m.xlatCmpState, m.xlatCmpFrames));
  if (m.wipeAuditState) return CT_NOT_ORACLE(runWipeAudit(m.romPath, m.wipeAuditState, m.wipeAuditFrames));
  if (m.wipeDumpState) return CT_NOT_ORACLE(runWipeDump(m.romPath, m.wipeDumpState, m.wipeDumpK, m.wipeDumpIn, m.wipeDumpOut, m.wipeDumpMask, m.wipeDumpEntry, m.wipeDumpExit, m.wipeDumpMaskPc));
  if (m.xlatEnState) return CT_NOT_ORACLE(runXlatEntries(m.romPath, m.xlatEnState, m.xlatEnFrames));
  if (m.xlatPhState) return CT_NOT_ORACLE(runXlatPhase(m.romPath, m.xlatPhState, m.xlatPhPc, m.xlatPhExtra, m.xlatPhFrames));
  if (m.doSweepMoveClass) return CT_NOT_ORACLE(runSweepMoveClass(m.romPath));
  if (m.doSweepDeadFlag) return CT_NOT_ORACLE(runSweepDeadFlag(m.romPath));
  if (m.doSweepDeadFlagPc) return CT_NOT_ORACLE(runSweepDeadFlagPc(m.romPath));
  if (m.doSweepFxTri) return CT_NOT_ORACLE(runSweepFxTri(m.romPath));
  if (m.doSweepMulDiv) return CT_NOT_ORACLE(runSweepMulDiv(m.romPath));
  if (m.doSweepHitRoll) return CT_NOT_ORACLE(runSweepHitRoll(m.romPath));
  if (m.doSweepStatFetch) return CT_NOT_ORACLE(runSweepStatFetch(m.romPath));
  if (m.doSweepRedirect) return CT_NOT_ORACLE(runSweepRedirect(m.romPath));
  if (m.doSweepRng) return CT_NOT_ORACLE(runSweepRng(m.romPath));
  if (m.doSweepReval) return CT_NOT_ORACLE(runSweepRevalidate(m.romPath));
  if (m.doSweepDraw) return CT_NOT_ORACLE(runSweepDraw(m.romPath));
  if (m.doSweepStage2) return CT_NOT_ORACLE(runSweepStage2(m.romPath));
  if (m.doSweepLoader) return CT_NOT_ORACLE(runSweepLoader(m.romPath));
  if (m.doSweepSlot) return CT_NOT_ORACLE(runSweepSlot(m.romPath));
  if (m.doSweepScreen) return CT_NOT_ORACLE(runSweepScreen(m.romPath));
  if (m.doSweepList) return CT_NOT_ORACLE(runSweepList(m.romPath));
  if (m.doSweepInit) return CT_NOT_ORACLE(runSweepInit(m.romPath));
  if (m.doSweepVram) return CT_NOT_ORACLE(runSweepVram(m.romPath));
  if (m.doSweepAnim) return CT_NOT_ORACLE(runSweepAnim(m.romPath));
  if (m.doSweepIris) return CT_NOT_ORACLE(runSweepIris(m.romPath));
  if (m.doSweepPoly) return CT_NOT_ORACLE(runSweepPoly(m.romPath));
  if (m.doSweepOp02) return CT_NOT_ORACLE(runSweepOp02(m.romPath));
  if (m.doSweepA88d || m.doSweepStep) return CT_NOT_ORACLE((m.doSweepStep ? runSweepStep : runSweepA88d)(m.romPath));
  if (m.doSweepTouch) return CT_NOT_ORACLE(runSweepTouch(m.romPath));
  if (m.doSweepAct == 2) return CT_NOT_ORACLE(runSweepDoorList(m.romPath));
  if (m.doSweepAct) return CT_NOT_ORACLE(runSweepAct(m.romPath));
  if (m.doSweepSolid) return CT_NOT_ORACLE(runSweepSolid(m.romPath));
  if (m.doSweepOps) return CT_NOT_ORACLE(runSweepOps(m.romPath));
  if (m.doSweepBits) return CT_NOT_ORACLE(runSweepBits(m.romPath, m.assetsPath));
  if (m.doSweepAcfd) return CT_NOT_ORACLE(runSweepAcfd(m.romPath));
  if (m.doSweepAba2) return CT_NOT_ORACLE(runSweepAba2(m.romPath));
  if (m.doSweepSnap) return CT_NOT_ORACLE(runSweepSnap(m.romPath));
  if (m.doSweepOwRegion) return CT_NOT_ORACLE(runSweepOwRegion(m.romPath));
  if (m.doSweepOwMusic) return CT_NOT_ORACLE(runSweepOwMusic(m.romPath));
  if (m.doTraceNpc) return CT_NOT_ORACLE(runTraceNpc(m.romPath));
  if (m.doWatchNpcPos) return CT_NOT_ORACLE(runWatchNpcPos(m.romPath));
  if (m.doCheckMove2) return CT_NOT_ORACLE(runPlayerMove(m.romPath));
  if (m.doPlayerFrame) return CT_NOT_ORACLE(runPlayerFrame(m.romPath));
  if (m.cgramSeq) return CT_NOT_ORACLE(runDumpCgramSeq(m.romPath, m.frames, m.count, m.cgramSeq));
  if (m.assetInfo) return CT_NOT_ORACLE(runAssetInfo(m.assetInfo));
  if (m.datVerify) return CT_NOT_ORACLE(runDatVerify(m.romPath, m.datVerify));
  if (m.datField) return CT_NOT_ORACLE(runDatField(m.datField, m.sceneIdx >= 0 ? m.sceneIdx : 5));
  if (m.fieldDat) return CT_NOT_ORACLE(runField(m.fieldDat, m.sceneIdx >= 0 ? m.sceneIdx : 5, m.sceneOut));
  if (m.vmDat) return CT_NOT_ORACLE(runVm(m.vmDat, m.sceneIdx, m.frames));
  if (m.vmDemoDat) return CT_NOT_ORACLE(runVmDemo(m.vmDemoDat, m.sceneIdx >= 0 ? m.sceneIdx : 8));
  if (m.hookPc >= 0) return CT_NOT_ORACLE(runHookPc(m.romPath, m.navFromState,
                                    m.hookPc, m.hookWatch, m.peekScript, m.frames > 0 ? m.frames : 20));
  if (m.vmDiffState) return CT_NOT_ORACLE(runVmDiff(m.romPath, m.vmDiffState, m.vmDiffDat, m.frames > 0 ? m.frames : 300, m.vmDiffPos));
  if (m.textDump) return CT_NOT_ORACLE(runTextDump(m.textDump));
  if (m.datOnly && m.sceneIdx >= 0) return CT_NOT_ORACLE(runSceneFromDat(m.datOnly, m.sceneIdx, m.aframe, m.full, m.sceneOut));
  if (m.sceneIdx >= 0) return CT_NOT_ORACLE(runScene(m.romPath, m.sceneIdx, m.aframe, m.full, m.sceneOut, m.assetsPath));
#ifdef CT_ORACLE_ONLY
  return CT_NOT_ORACLE(0);                    // the M0 harness and --trace below
#endif

  // --trace N: emit the executed instruction stream from reset to stdout, one
  // line per opcode "KK PPPP M X E" (program bank, pc, M flag, X flag, emu).
  // A 65816 disassembler (tools/disasm65816.py) turns this into annotated asm.
  if (m.traceN > 0) {
    int len = 0;
    uint8_t* rom = CtReadFile(m.romPath, &len);
    if (!rom) { fprintf(stderr, "cannot read ROM '%s'\n", m.romPath); return 2; }
    int type = -1;
    Snes* s = CtOracleCreate(rom, len, &type);
    if (!s) { fprintf(stderr, "oracle load failed\n"); free(rom); return 3; }
    if (m.navFromState) {                            // trace from a savestate (e.g. standing on the overworld)
      int slen2 = 0, fmt2 = 0; uint8_t* sdata2 = NULL;
      if (CtLakeStateLoadPath(m.navFromState, &sdata2, &slen2, &fmt2) != 0) {
        fprintf(stderr, "cannot load state '%s'\n", m.navFromState); return 2;
      }
      StateHandler* sh2 = sh_init(false, sdata2, slen2);
      snes_handleState(s, sh2); sh_free(sh2); free(sdata2);
      for (int sf = 0; sf < 30; sf++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
    } else if (m.scriptFlag) {                       // drive to Crono's room, settle, then walk (hold Right) so
      if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }                            // the player's input-driven mover runs its full path
      for (int sf = 0; sf < 180; sf++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
    }
    static const uint16_t wdirs[4] = { 0x80, 0x20, 0x40, 0x10 };   // cycle Right/Down/Left/Up so the
    for (int i = 0; i < m.traceN; i++) {                              // player's mover runs for every heading
      if (m.scriptFlag || m.navFromState) s->input1->currentState = wdirs[(i / 100000) % 4];
      const Cpu* c = s->cpu;
      printf("%02X %04X %04X %d %d %d\n", c->k, c->pc, c->dp, c->mf ? 1 : 0, c->xf ? 1 : 0, c->e ? 1 : 0);
      CtOracleStep(s);
    }
    CtOracleDestroy(s);
    free(rom);
    return 0;
  }

  printf("=== Chrono Trigger C - M0 harness ===\n");
  printf("ROM: %s   frames: %d\n", m.romPath, m.frames);

  int len = 0;
  uint8_t* rom = CtReadFile(m.romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", m.romPath); return 2; }
  printf("ROM size: %d bytes (%d KB)\n\n", len, len / 1024);

  int pass = 1;
  const char* typeNames[4] = { "(none)", "LoROM", "HiROM", "ExHiROM" };

  // [1] Oracle A loads CT; assert HiROM.
  int typeA = -1;
  Snes* A = CtOracleCreate(rom, len, &typeA);
  if (!A) { printf("FAIL: oracle failed to load ROM\n"); free(rom); return 3; }
  printf("[1] Oracle loaded: cart type %d (%s), SRAM %u bytes\n",
         typeA, (typeA >= 0 && typeA < 4) ? typeNames[typeA] : "?", (unsigned)A->cart->ramSize);
  if (typeA == 2) printf("    PASS: HiROM confirmed\n");
  else { printf("    FAIL: expected HiROM (2)\n"); pass = 0; }

  // [2] Determinism: oracle B, same ROM, compare each frame.
  Snes* B = CtOracleCreate(rom, len, NULL);
  CtSnapshot* sa = (CtSnapshot*)malloc(sizeof(CtSnapshot));
  CtSnapshot* sb = (CtSnapshot*)malloc(sizeof(CtSnapshot));
  int detDiffs = 0, firstBad = -1;
  for (int f = 0; f < m.frames; f++) {
    CtOracleRunFrame(A);
    CtOracleRunFrame(B);
    CtSnapshotFromOracle(A, sa);
    CtSnapshotFromOracle(B, sb);
    int d = CtVerifyEq(sa, sb, "det", 4);
    if (d && firstBad < 0) firstBad = f;
    detDiffs += d;
  }
  printf("[2] Determinism over %d frames: %d diffs", m.frames, detDiffs);
  if (detDiffs == 0) printf("  PASS\n");
  else { printf("  FAIL (first bad frame %d)\n", firstBad); pass = 0; }

  // [3] Boot sanity: did the game render anything?
  int vramNonZero = 0, cgramNonZero = 0;
  for (int i = 0; i < CT_VRAM_SIZE; i++) if (sa->vram[i]) { vramNonZero = 1; break; }
  for (int i = 0; i < CT_CGRAM_SIZE; i++) if (sa->cgram[i]) { cgramNonZero = 1; break; }
  printf("[3] Boot sanity: VRAM %s, CGRAM %s, oracle frame count = %u\n",
         vramNonZero ? "populated" : "EMPTY", cgramNonZero ? "populated" : "EMPTY",
         (unsigned)A->frames);
  if (vramNonZero && cgramNonZero) printf("    PASS: CT booted to a rendered screen\n");
  else printf("    WARN: graphics not populated within %d frames\n", m.frames);

  // [4] Negative test: corrupt one byte and confirm exactly one diff is caught.
  CtSnapshot* sc = (CtSnapshot*)malloc(sizeof(CtSnapshot));
  memcpy(sc, sa, sizeof(CtSnapshot));
  sc->ram[0x12345] ^= 0xFF;
  int neg = CtVerifyEq(sa, sc, "neg", 2);
  printf("[4] Negative test (flip WRAM 0x12345): %d diff(s) detected", neg);
  if (neg == 1) printf("  PASS\n");
  else { printf("  FAIL: comparator not detecting changes\n"); pass = 0; }

  // [5] Port copy-stub wiring: g_ram must equal the oracle's WRAM.
  CtPortCopyWramFromOracle(A);
  int portMismatch = memcmp(g_ram, A->ram, CT_WRAM_SIZE) ? 1 : 0;
  printf("[5] Port copy-stub wiring: g_ram %s oracle WRAM", portMismatch ? "!=" : "==");
  if (!portMismatch) printf("  PASS\n");
  else { printf("  FAIL\n"); pass = 0; }

  if (m.doDump) { printf("[dump]\n"); dumpWram(A); }

  printf("\n=== M0 %s ===\n", pass ? "PASS" : "FAIL");

  free(sa); free(sb); free(sc);
  CtOracleDestroy(A); CtOracleDestroy(B);
  free(rom);
  return pass ? 0 : 1;
}
