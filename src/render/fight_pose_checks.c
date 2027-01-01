// fight_pose_checks.c - the pose engines against the cartridge's own cells (CT_ANIMENG_SELFCHECK,
// CT_ENEMY_STAGE_SELFCHECK).
#include <stdio.h>
#include <stdlib.h>
#include "tables/animeng_e4_pc.h"     // pose selections: idle cycle, attack ladder, foot origins
#include "fight_figures.h"
#include "rom_verify.h"
#include "fight_figures_priv.h"

#define CT_GATO_ID      0x92
#define CT_GATO_CMB     6        // the fair's formation stages GATO in enemy slot 3 ($5FAD + 3 * 0x80 = 92): combatant 6
#define CT_GATO_TYPE    2        // his staged record's +7 & 7 ($967C): 12 cells
static uint8_t g_gatoSheet[0x4000];
static int g_gatoSheetBytes = -1;   // -1 = not yet decompressed
static const uint8_t* ctGatoSheet(int* bytes) {
  if (g_gatoSheetBytes < 0) g_gatoSheetBytes = CtBattleDecompressEnemySheet(CT_GATO_ID, g_gatoSheet, (int)sizeof g_gatoSheet);
  *bytes = g_gatoSheetBytes > 0 ? g_gatoSheetBytes : 0;
  return g_gatoSheet;
}
// Gather (C1/1C4A): GATO's E3 record `idx` -> a 0xA0-entry 8x8 tile buffer indexed by VRAM tile (0x68-0x9F for
// combatant 6); a word's tile from the sheet, bit-reversed on bit 14 (C0/FD00); word 0 clears its tile (C1/1D01).
static void ctAnimengGather(int idx, uint8_t win[0xA0][32]) {
  memset(win, 0, 0xA0 * 32);
  int16_t vt[96]; uint16_t wd[96];
  int n = CtBattleEnemyGatherTiles(CT_GATO_CMB, CT_GATO_ID, idx, CT_GATO_TYPE, vt, wd, 96), bytes;
  const uint8_t* sheet = ctGatoSheet(&bytes);
  for (int i = 0; i < n; i++) {
    int src = wd[i] & 0x07FF;
    if (vt[i] < 0 || vt[i] >= 0xA0 || src == 0 || (src + 1) * 32 > bytes) continue;
    const uint8_t* s = sheet + src * 32;
    if (wd[i] & 0x4000) for (int k = 0; k < 32; k++) win[vt[i]][k] = ctAnimengRev8(s[k]);
    else                memcpy(win[vt[i]], s, 32);
  }
}
// CT_ANIMENG_SELFCHECK (battle_anim_engine.md sec. B.1): the pose gathers for the cartridge comparisons.
// tools/animeng_pose_cmp.py: CT_ANIMENG_POSEDUMP=<file> writes GATO's gather(0x00) and gather(0x05), 56 tiles each
// (0x68-0x9F, 32 bytes a tile), then the PCs' poses (below), then GATO's decompressed sheet (a uint32 byte count and
// the bytes), which the tool meets with the cartridge's $7F:8000.
int ctAnimengSelfcheck(void) {
  static uint8_t win[0xA0][32];
  if (!CtBattleRom(0)) {                                   // the selfcheck runs before the battle ROM load
    const char* rp = getenv("CT_ROM"); if (!rp) rp = CT_ROM_FILE;
    CtBattleLoadRom(rp);
  }
  const char* pd = getenv("CT_ANIMENG_POSEDUMP");
  FILE* pf = (pd && *pd) ? fopen(pd, "wb") : NULL;
  if (pf) { ctAnimengGather(0x00, win); fwrite(win[0x68], 32, 0xA0 - 0x68, pf);
            ctAnimengGather(0x05, win); fwrite(win[0x68], 32, 0xA0 - 0x68, pf); }
  // Stage 2: the gather reproduces the attack poses, graded against the cartridge's own VRAM by
  // tools/animeng_gather_cmp.py: CT_ANIMENG_GATHERDUMP=<file> writes gather(0x11), the up rear-up, and gather(0x15),
  // the front claw swipe's first pose -- 56 tiles each (0x68-0x9F, 32 bytes a tile).
  { const char* gd = getenv("CT_ANIMENG_GATHERDUMP");
    if (gd && *gd) { FILE* gf = fopen(gd, "wb");
      if (gf) { ctAnimengGather(0x11, win); fwrite(win[0x68], 32, 0xA0 - 0x68, gf);
                ctAnimengGather(0x15, win); fwrite(win[0x68], 32, 0xA0 - 0x68, gf);
                fclose(gf); printf("animengcheck-atk: gather idx11 and idx15 written to %s\n", gd); } } }
  // Stage 3, PCs: written to the CT_ANIMENG_POSEDUMP file after GATO's idle poses for tools/animeng_pose_cmp.py, which
  // grades them against the cartridge's own VRAM and OAM: Crono's strike pose (A4 = E3 idx 0x51) over his 16 tiles
  // (0x08-0x0F, 0x18-0x1F); his stance (E3 0xC6) over the same tiles and Marle's (0xDA) over hers (0x20-0x27,
  // 0x30-0x37); then each stance's 4 cells as (name, x, y) int16 triples: the E3 (dx,dy) from the staged foot.
  static uint8_t pcwin[0x40][32];
  const CtAnimengPcRec* rs = ctAnimengPcRec(ctAnimengE3Crono, CT_ANIMENG_E3_CRONO_N, ctAnimengCronoAtkByPose[3]);
  const CtAnimengPcRec* rc = ctAnimengPcRec(ctAnimengE3Crono, CT_ANIMENG_E3_CRONO_N, CT_ANIMENG_CRONO_STANCE);
  const CtAnimengPcRec* rm = ctAnimengPcRec(ctAnimengE3Marle, CT_ANIMENG_E3_MARLE_N, CT_ANIMENG_MARLE_STANCE);
  if (pf) {
    static const uint8_t zero[8][32];
    const CtAnimengPcRec* recs[3] = { rs, rc, rm };
    for (int k = 0; k < 3; k++) {
      int base = (k == 2) ? 0x20 : 0x08;
      memset(pcwin, 0, sizeof pcwin);
      if (recs[k]) {
        if (k == 2) ctAnimengPcGather(recs[k], ctAnimengSheetMarle, CT_ANIMENG_SHEET_MARLE_N, base, pcwin);
        else        ctAnimengPcGather(recs[k], ctAnimengSheetCrono, CT_ANIMENG_SHEET_CRONO_N, base, pcwin);
        fwrite(pcwin[base], 32, 8, pf); fwrite(pcwin[base + 0x10], 32, 8, pf);
      } else { fwrite(zero, 32, 8, pf); fwrite(zero, 32, 8, pf); }
    }
    for (int k = 1; k < 3; k++) {
      const CtAnimengPcRec* r = recs[k];
      int fx = (k == 1) ? CT_ANIMENG_CRONO_FOOT_X : CT_ANIMENG_MARLE_FOOT_X;
      int fy = (k == 1) ? CT_ANIMENG_CRONO_FOOT_Y : CT_ANIMENG_MARLE_FOOT_Y;
      for (int j = 0; j < 4; j++) {
        int16_t rec[3] = { (int16_t)((k == 1 ? 0x08 : 0x20) + 2 * j),
                           (int16_t)(r ? fx + r->pos[j].dx : -999), (int16_t)(r ? fy + r->pos[j].dy : -999) };
        fwrite(rec, sizeof rec, 1, pf);
      }
    }
    { int bytes; const uint8_t* sh = ctGatoSheet(&bytes); uint32_t nb = (uint32_t)bytes;
      fwrite(&nb, 4, 1, pf); fwrite(sh, 1, nb, pf); }
    fclose(pf); printf("animengcheck: idle, strike and stance poses and GATO's sheet written to %s\n", pd);
  }
  // Stage 3, Lucca and Frog (battle_3pc_lucca_frog.md sec. 1.1/1.4/1.5): the per-charId binding gathers each PC's idle
  // stance from its ROM sheet with every non-blank cell-word resolved (Lucca 0x31: 8, Frog 0x3B: 9; the sheets $D36B40 /
  // $D30000 are uncompressed in ROM), plus the baked Lucca attack ladder (sec. 1.5, $9907[1] windup -> strike ->
  // recover).
  CtPcPoseBind lb, fbnd;
  int lBound = ctPcPoseBind(2, &lb), fBound = ctPcPoseBind(4, &fbnd);
  const CtAnimengPcRec* rl = lBound ? ctAnimengPcRec(lb.e3, lb.e3n, CT_ANIMENG_LUCCA_STANCE) : 0;
  const CtAnimengPcRec* rf = fBound ? ctAnimengPcRec(fbnd.e3, fbnd.e3n, CT_ANIMENG_FROG_STANCE) : 0;
  int lRes = 0, lNb = 0, fRes = 0, fNb = 0;
  if (rl) for (int i = 0; i < 16; i++) { int src = rl->cw[i] & 0x07FF; if (!src) continue; lNb++;
             if (ctAnimengPcSheet(lb.sheet, lb.sheetn, src)) lRes++; }
  if (rf) for (int i = 0; i < 16; i++) { int src = rf->cw[i] & 0x07FF; if (!src) continue; fNb++;
             if (ctAnimengPcSheet(fbnd.sheet, fbnd.sheetn, src)) fRes++; }
  uint32_t ladder = 2166136261u;                           // (her attack's poses, by their FNV-1a: the poses are the game's)
  for (int i = 0; i < CT_ANIMENG_LUCCA_ATK_N; i++) ladder = (ladder ^ ctAnimengLuccaAtkLadder[i]) * 16777619u;
  int ladderOk = ladder == 0xD2753533u;
  int okPC2 = (lBound && fBound && rl && rf && lRes == lNb && lNb == 8 && fRes == fNb && fNb == 9 && ladderOk);
  printf("animengcheck-pc2: lucca-idle(0x31) gather=%d/%d  frog-idle(0x3B) gather=%d/%d  lucca-ladder=%s -> %s\n",
         lRes, lNb, fRes, fNb, ladderOk ? "OK" : "BAD", okPC2 ? "BYTE-EXACT" : "MISMATCH");
  // Marle's melee ladder (battle_facing_engine.md ADDENDUM-MARLE-MELEE): the five flat window offsets give the f0
  // instance {1C 2D 90 91 6F} and the f2 instance {24 35 94 95 75} (battle_polish3.md sec. 3.1), the per-facing law.
  {
    static const int MOF[5] = { 0x18, 0x2A, 0xC9, 0xCA, 0x38 };
    static const int MF0[5] = { 0x1C, 0x2D, 0x90, 0x91, 0x6F };
    static const int MF2[5] = { 0x24, 0x35, 0x94, 0x95, 0x75 };
    if (!CtBattleRom(0)) {                                 // selfcheck may run before the battle ROM load
      const char* rp = getenv("CT_ROM"); if (!rp) rp = CT_ROM_FILE;
      CtBattleLoadRom(rp);
    }
    int okM = 1; char l0[64], l2[64]; int p0 = 0, p2 = 0;
    for (int k = 0; k < 5; k++) {
      int v0 = CtBattlePcWinPose(1, MOF[k], 0, 0), v2 = CtBattlePcWinPose(1, MOF[k], 0, 2);
      okM &= (v0 == MF0[k]) && (v2 == MF2[k]);
      p0 += snprintf(l0 + p0, sizeof l0 - p0, "%02X ", v0 & 0xFF);
      p2 += snprintf(l2 + p2, sizeof l2 - p2, "%02X ", v2 & 0xFF);
    }
    printf("animengcheck-marlemelee: f0=[%s] f2=[%s] -> %s\n", l0, l2, okM ? "BYTE-EXACT" : "MISMATCH");
    okPC2 &= okM;
    // crossbow ladder (ADDENDUM-CROSSBOW-FACING): +0xC4/C5/C6 + idle[0]; f0 = the bat3marle_f0 live
    // capture {2F 88 89 D3}, f2 = the bake {37 8C 8D D9}.
    static const int XOF[4] = { 0xC4, 0xC5, 0xC6, 0x0C };
    static const int XF0[4] = { 0x2F, 0x88, 0x89, 0xD3 };
    static const int XF2[4] = { 0x37, 0x8C, 0x8D, 0xD9 };
    int okX = 1; p0 = 0; p2 = 0;
    for (int k = 0; k < 4; k++) {
      int v0 = CtBattlePcWinPose(1, XOF[k], 0, 0), v2 = CtBattlePcWinPose(1, XOF[k], 0, 2);
      okX &= (v0 == XF0[k]) && (v2 == XF2[k]);
      p0 += snprintf(l0 + p0, sizeof l0 - p0, "%02X ", v0 & 0xFF);
      p2 += snprintf(l2 + p2, sizeof l2 - p2, "%02X ", v2 & 0xFF);
    }
    printf("animengcheck-marlebow: f0=[%s] f2=[%s] -> %s\n", l0, l2, okX ? "BYTE-EXACT" : "MISMATCH");
    okPC2 &= okX;
  }
  return okPC2 ? 0 : 1;
}
// CT_ENEMY_STAGE_SELFCHECK: the ROM-driven staging resolver (CtBattleEnemyPoseStage, disasm/notes/battle_pose_staging.md)
// must reproduce the oracle's staging for GATO/Naga-ette/Hetake/Diablos; the idle rest index (CtBattleEnemyIdleRest)
// must match the oracle-staged $97D9[0] window, and the idle pose must gather fully from each enemy's ROM sheet
// (CtBattleEnemyIdleGather). Needs the ROM.
int ctEnemyStageSelfcheck(void) {
  const char* rp = getenv("CT_ROM"); if (!rp) rp = CT_ROM_FILE;
  if (!CtBattleRom(0)) CtBattleLoadRom(rp);
  if (!CtBattleRom(0)) { printf("enemystagecheck: NO ROM (set CT_ROM) -> SKIP\n"); return 0; }
  // Expected = the oracle's staging (dossier sec. 3): {animId, ptrA, ptrB, E3, sheet, stride}.
  struct { int id; unsigned animId; long ptrA, ptrB, e3, sheet; int stride; const char* nm; } E[] = {
    { 0x92, 0x57, 0xE472C0L, 0xE4BF09L, 0xE30000L, 0xDF0000L, 0x28, "gato" },
    { 0x1E, 0x2A, 0xE45F50L, 0xE4BA24L, 0xDD4628L, 0xD6C77EL, 0x24, "naga" },
    { 0x5E, 0x30, 0xE462F0L, 0xE4BB0CL, 0xDD8610L, 0xD72AD8L, 0x20, "hetake" },
    { 0x48, 0x26, 0xE45CE0L, 0xE4B988L, 0xDD7E68L, 0xD70D18L, 0x28, "diablos" },
  };
  int all = 1; char line[256]; int p = snprintf(line, sizeof line, "enemystagecheck:");
  for (int i = 0; i < 4; i++) {
    CtEnemyPoseStage st;
    int ok = CtBattleEnemyPoseStage(E[i].id, &st) && st.animId == E[i].animId &&
             st.ptrA == E[i].ptrA && st.ptrB == E[i].ptrB && st.e3base == E[i].e3 &&
             st.sheetSrc == E[i].sheet && st.stride == E[i].stride;
    all &= ok; p += snprintf(line + p, sizeof line - p, " %s=%s", E[i].nm, ok ? "OK" : "BAD");
  }
  printf("%s -> %s\n", line, all ? "BYTE-EXACT" : "MISMATCH");
  // Idle rest index (cursor 0), derived from the staged (mode,facing) as the tick computes it, vs the
  // oracle-staged $97D9[0]: GATO(m1,f1)->0x03 (gato_t3), Naga(m4,f0)->0x17 (bat8), Diablos(m1,f0)->0x00 (bat9).
  struct { int id, mode, facing, rest, ncell, gcov, gnb; const char* nm; } I[] = {
    { 0x92, 1, 1, 0x03, 12, -1, -1, "gato"    },   // GATO = type-2 (12-cell) -- rest only (sheet is the GATO fixture check)
    { 0x1E, 4, 0, 0x17,  4, 16, 16, "naga"    },   // Naga  = type-0 (4-cell); idle gathers 16/16 from her ROM sheet
    { 0x48, 1, 0, 0x00,  4, 10, 10, "diablos" },   // Diablos = type-0; idle gathers 10/10 from his ROM sheet (O6)
  };
  int iall = 1; char il[256]; p = snprintf(il, sizeof il, "enemystagecheck-idle:");
  for (int i = 0; i < 3; i++) {
    int r = CtBattleEnemyIdleRest(I[i].id, I[i].mode, I[i].facing);
    int ok = (r == I[i].rest);
    if (I[i].gcov >= 0) {   // enemies with a ROM sheet gather pin (Naga/Diablos)
      int nb = 0, cov = CtBattleEnemyIdleGather(I[i].id, I[i].mode, I[i].facing, I[i].ncell, &nb);
      ok = ok && (cov == I[i].gcov) && (nb == I[i].gnb);
      p += snprintf(il + p, sizeof il - p, " %s=0x%02X(%d/%d)", I[i].nm, r < 0 ? 0xFF : r, cov, nb);
    } else {
      p += snprintf(il + p, sizeof il - p, " %s=0x%02X", I[i].nm, r < 0 ? 0xFF : r);
    }
    iall &= ok;
  }
  printf("%s -> %s\n", il, iall ? "BYTE-EXACT" : "MISMATCH");
  return (all && iall) ? 0 : 1;
}
