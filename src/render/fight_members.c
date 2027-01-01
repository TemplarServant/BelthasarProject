// fight_members.c - a party member as pieces of the list: the stance, the pose engine and the status icon.
#include <stdio.h>
#include <stdlib.h>
#include "battle_ram.h"
#include "tables/animeng_e4_pc.h"     // pose selections: idle cycle, attack ladder, foot origins
#include "fight_figures.h"
#include "battle_pieces_cmp.h"   // (the pieces check: the classes and the VRAM image it reads)
#include "fight_figures_priv.h"

static void ctAnimengPcBlit(CtFramePieces* fp, int charId, int idx, int footX, int footY, const uint16_t* palw);  // sec. B.3 (charId-keyed)
static void ctAnimengPcBlitOn(CtFramePieces* fp, int charId, int idx, int lay, int footX, int footY, const uint16_t* palw);   // (...its tiles, another record's offsets)

// ---- Status icon OBJ (battle_status_render.md sections 3/6) ----
// Drawn from the ROM's record table at the combatant's live foot + the record's (dx,dy): $A48E armed, $A4D0 the
// group, $A4DB the cursor the OAM builder advances every $A4C5 frames (battle.c battleIconBuildFrame).
// Not verified against an oracle frame (no pinned fight reaches a slept combatant).
void battleStatusIconRender(CtFramePieces* fp, const uint8_t* mem, const CtBattleHost* h,
                                   int cmb, int footX, int footY) {
  if (!fp || !mem || cmb < 0 || cmb > 10) return;
  if (mem[BR_ACTION_ACTIVE] || mem[BR_OUTCOME_STAGED]) return;           // CF/EDC0's gate: suppressed while an action runs
  int dx = 0, dy = 0, tile = 0, pal = 0;
  if (!CtBattleStatusIconLive(mem, cmb, &dx, &dy, &tile, &pal)) return;
  // ONE 16x16 OAM entry (CF/EE2C): the names n, n+1, n+16, n+17, at the blitter's 0, 1, 0x10, 0x11. (It was four
  // calls of the blitter, which draws a 16x16 block a call: the second one put the name n+16 again 16 px to the right
  // of the icon -- 19 px of the ring's lower left beside every ringed PC. MEASURED on the rule's cartridge, playthrough
  // leg 119, f6600: OAM 12 and 21 are the two icons, one large entry each, name 1A8, and nothing is beside them.)
  static uint8_t cell[0x12][32];
  for (int q = 0; q < 4; q++) {
    const uint8_t* src = CtBattleStatusIconTile(tile + (q & 1) + (q >> 1) * 16);
    if (!src) return;
    memcpy(cell[(q & 1) + (q >> 1) * 0x10], src, 32);
  }
  // The colours are the record's OBJ palette row of the CGRAM the battle's NMI uploaded (CF/E3C0; h->fxCgram), as
  // the bracket and the seats read theirs -- not a captured palette. A seed render (no live host) reads
  // the page $7E:2300 the upload ships.
  uint16_t palw[16];
  { const uint8_t* src = h ? h->fxCgram + (128 + (pal & 7) * 16) * 2 : mem + 0x2300 + (pal & 7) * 32;
    for (int k = 0; k < 16; k++) palw[k] = (uint16_t)(src[k * 2] | (src[k * 2 + 1] << 8)); }
  int keepPal = g_recPal; g_recPal = pal & 7;        // the record's own palette (the sprites' colour math)
  battleBlitCell(fp, cell, 0x12, 0, footX + dx, footY + dy, palw, 0, 0);   // the 16x16 entry, top-left origin
  g_recPal = keepPal;
}

// Song flinch (battle_gato_polish.md item 3): the gate only (rel 42-236, selector $9877 == 0x10, an enemy action).
// The live pose engine draws the flinch (CD/61F0[0x10] = CD/9EDA arms the victim's window); this returns -1 (the
// idle stance).
static int battleSongFlinchPose(const uint8_t* mem, const CtBattleHost* h, int who) {
  if (!mem || !h || !h->actActive || h->actAttacker < 3) return -1;   // an enemy action must be live
  if (mem[BR_ANIM_SELECTOR] != 0x10) return -1;                                 // the SONG tech selector only (C1/469A)
  int rel = h->frames - h->actStart;
  if (rel < 42 || rel > 236) return -1;                              // outside the effect window (co-timed with the spotlight)
  (void)who;
  return -1;
}
// Per-charId idle stance E3 assembly index, selected by the staged facing (battle_facing_engine.md sec. 3): the ROM
// idle window (ptrA[cid] + facing*stride + 0x0C), slot win[0] for Crono and win[1] for the others. ROM absent -> the
// baked instances; -1 = an un-baked PC (Robo/Ayla/Magus, in ROM-free runs only).
int pcStanceIdx(int charId, int facing) {
  uint8_t win[4];
  if (CtBattlePcIdleWin(charId, facing & 3, win, NULL))
    return win[(charId & 7) == 0 ? 0 : 1];
  switch (charId & 7) {                        // ROM-free fallback: the pinned-facing bakes
    case 0:  return CT_ANIMENG_CRONO_STANCE;   // 0xC6 (f0 win[0])
    case 1:  return CT_ANIMENG_MARLE_STANCE;   // 0xDA (f2 win[1])
    case 2:  return CT_ANIMENG_LUCCA_STANCE;   // 0x31 (f0 win[1]; sec. 1.4)
    case 4:  return CT_ANIMENG_FROG_STANCE;    // 0x3B (f3 win[1]; sec. 1.4)
    default: return -1;
  }
}
void battleStanceRender(CtFramePieces* fp, const uint8_t* mem, const CtBattleHost* h) {
  if (!mem) return;
  int gatoDead  = (mem[BR_ENEMY_ALIVE_ID + 3] == 0xFF);              // enemy slot3 alive-list (FF = removed on death)
  int combatLive = h && CtBattleRenderClock(h) >= CT_BATTLE_COMBAT_LIVE_F;
  int flashPal = h ? h->fxFlashPal : -1;   // the flashing combatant's own stance palette number (-1 = none)
  // The PC stances come from the pose engine (battle_anim_engine.md sec. B.3; battle_3pc_lucca_frog.md sec. 2/4), for
  // each present seat < 3, dispatched on charId: pal = 5 + seat (an OBJ palette slot whose live CGRAM row holds the
  // seat's own colours), foot = 16*rel + fine from $29B0+5*seat, the stance index per charId.
  // Not ported: Lucca's and Frog's attack, death and entrance poses (they fall through to this idle).
  for (int seat = 0; seat < 3; seat++) {
    if (BATTLE_ZSKIP(seat)) continue;                      // Z-sorted walk (a PC seat is its combatant)
    if (mem[BR_PARTY_CHAR_ID + seat] & 0x80) continue;               // absent seat (bit7 = empty party slot)
    int charId = mem[BR_PARTY_CHAR_ID + seat] & 7;
    int pal = 5 + seat;                                    // OBJ palette slot (flash/suppress gates key on it)
    // The pose-window ladder owns the seat whenever it has published (the victory celebration, or the one-shot fallen
    // pose): the ROM's machine, one per-charId window read out of E4:ptrA/ptrB.
    int ladderPose = CtBattlePcLadderPose(h, seat);
    // The celebration never blanks a seat: the victory stager C1/356D and its copier C1/35DD never write $9907,X, and
    // the first publish lands on the stepper's second call (C1/369A). -1 = the ladder is not the drawing owner: the seat
    // falls through to its idle stance (pcPub). A published ladder pose owns the seat. battle_pc_pose_ladder.md.
    const uint8_t* r = mem + 0x29B0 + seat * 5;            // staged foot = 16*rel + fine (the anchor identity)
    int footX = 16 * r[0] + r[2], footY = 16 * r[1] + r[3];
    // The live foot: the ROM's OAM for a PC is $1D0C/$1D23 + the E3 record's (dx,dy) and nothing else. The staged
    // record above is that foot until something moves it (the victim track's A9 recoil does); enemies draw at their
    // live foot too (battleEnemyLiveDelta).
    if (h && h->mvInited && seat >= 0 && seat < 3) { footX = BT_LIVEX(h, seat); footY = BT_LIVEY(h, seat); }
    // The colours are the seat slot's CGRAM row: CC/E6F8 gives seats 0/1/2 OBJ palettes 5/6/7 ($9888 = 0A/0C/0E). The
    // row is the OAM attribute's palette field, $993C as the compose read it (h->objPalShown); a seed render (no live
    // host) keeps the staged byte. battle_stance.md, Host drawing notes.
    uint16_t livePal[16];
    { int slot = (h ? (h->mvInited ? h->objPalShown[seat] : BT_OBJPALDEF(h, seat)) : (0x0A + 2 * seat)) >> 1 & 7;
      const uint8_t* src = h ? h->fxCgram + (128 + slot * 16) * 2 : mem + 0x2300 + slot * 32;
      for (int k = 0; k < 16; k++) livePal[k] = (uint16_t)(src[k * 2] | (src[k * 2 + 1] << 8));
      // CT_BATTLE_PCPALTRACE: the sixteen colours a seat is drawn with, printed when they change -- beside an
      // oracle --peek's CGRAM row (the .oam sidecar's tail) it grades the renderer's choice, not only the page.
      { static int pt = -1; if (pt < 0) { const char* t = getenv("CT_BATTLE_PCPALTRACE"); pt = (t && *t) ? 1 : 0; }
        if (pt && seat >= 0 && seat < 3) {
          static uint16_t last[3][16]; static int have[3];
          if (!have[seat] || memcmp(last[seat], livePal, sizeof livePal)) {
            memcpy(last[seat], livePal, sizeof livePal); have[seat] = 1;
            fprintf(stderr, "pcpal f%d seat%d cid%d slot%d", h ? h->frames : -1, seat, charId, slot);
            for (int k = 0; k < 16; k++) fprintf(stderr, " %04X", livePal[k]);
            fputc('\n', stderr);
          } } } }
    const uint16_t* palw = (h && (h->fxScriptFlashMask & (1 << seat))) ? battleFlashPalFor(h, seat)   // a script's op 69
                         : (flashPal == pal) ? battleFlashPalFor(h, -1) : livePal;   // P3 hurt-flash swap (op 69's 0)
    // The song's target PC's flinch (battleSongFlinchPose; the pose engine draws it), else the settled stance.
    int flinch = battleSongFlinchPose(mem, h, seat);
    // ---- Status -> pose + icon (disasm/notes/battle_status_render.md) ----
    // The ROM's per-combatant status scan C1/2F97 emits a pose class ($A440) that shifts the pose window by cls*4, and an
    // icon state ($A441,X). Class 3 (no status) is the normal case, window offset 0x0C, and stays on the pinned stance
    // path. Not derived: that path's idle cursor (CtBattlePcIdleWin's ptrB dwell decode).
    int stCls = 3, stIcon = -1;
    CtBattleStatusScan(mem, seat, &stCls, &stIcon);
    // Report the scan's two outputs when a seat's class or icon changes, so the mechanism is checkable, not only its
    // pixels.
    { static int lastCls[3] = { 3, 3, 3 }, lastIcon[3] = { -1, -1, -1 };
      if (seat >= 0 && seat < 3 && (stCls != lastCls[seat] || stIcon != lastIcon[seat])) {
        lastCls[seat] = stCls; lastIcon[seat] = stIcon;
        fprintf(stderr, "battle-status-render f%d seat%d +0x1E=%02X -> poseCls=%02X (win +0x%02X) icon=%d\n",
                h ? h->frames : -1, seat, mem[BR_COMBATANT_BLOCK + seat * 0x80 + 0x1E], stCls, stCls * 4, stIcon);
      } }
    int poseIdx;
    // ---- Victim flinch (disasm/notes/battle_enemy_anim_script.md sec. 7.2) ----
    // The pose engine's publish (ascPmPose[seat], bounded by ascOn) owns the seat when present: a victim's flinch until
    // the idle stepper re-publishes (C1/2E89), a PC tech's caster and co-actor poses alike.
    // (a pose the ladder published on its last pass is not in VRAM yet: battle_pc_pose.c CtBattlePcTileHeld; the cells stand
    // where the published record puts them, ctAnimengPcBlitOn)
    const int tileHeld = (h && h->mvInited && !(h->ascOn && h->ascPmPose[seat] >= 0) && flinch < 0) ? CtBattlePcTileHeld(seat) : -1;
    if (ladderPose >= 0) poseIdx = ladderPose;             // the ladder wins: it only publishes while
                                                           //   the seat is celebrating or fallen
    else if (h && h->ascOn && h->ascPmPose[seat] >= 0) poseIdx = h->ascPmPose[seat];
    else if (flinch >= 0) poseIdx = flinch;
    // The published pose, $9907,X (pcPub for the live host; the seed's byte for a synthetic render): what the ROM's OAM
    // stager reads every frame, whoever wrote it last (the boot's first publish C1/34A7, the entrance ladder C1/36F6,
    // the idle-tick walk battlePcWalk, a status window, the fallen one-shot). FF = never published (an empty seat).
    else if (h && h->mvInited ? (BT_PCPUB(h, seat) != 0xFF) : (mem[BR_PUBLISHED_POSE + seat] != 0xFF))
      poseIdx = (h && h->mvInited) ? BT_PCPUB(h, seat) : mem[BR_PUBLISHED_POSE + seat];
    else if (stCls != 3)  poseIdx = CtBattlePcWinPose(charId, stCls * 4, 0,
                                                      CtBattlePcFacing(mem, h, seat));
    else                  poseIdx = pcStanceIdx(charId, CtBattlePcFacing(mem, h, seat));
    if (poseIdx < 0) continue;                             // un-baked PC (Robo/Ayla/Magus) -> nothing
    const int gfxPose = tileHeld >= 0 ? tileHeld : poseIdx;   // (the tiles in VRAM; the offsets are poseIdx's)
    // The afterimage (CF/E92C, battle.c battleTrailCompose): on the frames its countdown lands, the compose puts this
    // combatant's current cells down again at its four recorded points (foot x + $A4A4, y + $A4AF as CF/ED18 kept them),
    // in OAM after the body (behind it), newest first; painted back to front, oldest first.
    const int bpClsKeep = g_bPieceCls; g_bPieceCls = CT_BPCLS_TRAIL;   // (the pieces check: the copies' class)
    g_bRunSlot = 3;                                      // (the oldest copy's run; each copy painted steps it down)
    if (g_bTrailMode != 2 && h && seat >= 0 && seat < 3 && h->trailShown[seat])
      for (int k = 3; k >= 0; k--) ctAnimengPcBlitOn(fp, charId, gfxPose, poseIdx, h->trailXShown[seat][k], h->trailYShown[seat][k], palw);
    g_bPieceCls = bpClsKeep; g_bRunSlot = 0;
    if (g_bTrailMode == 1) continue;                     // (the entry's trail pass: the copies alone)
    ctAnimengPcBlitOn(fp, charId, gfxPose, poseIdx, footX + battleHopX(h, seat), footY + battleHopY(h, seat), palw);   // CF/EAE3 / EAF8
    // CT_BATTLE_PCBLITTRACE: the four OAM cells this seat's pose puts on screen (foot + the E3 record's (dx,dy)),
    // printed when the pose or the foot changes -- comparable cell for cell with an oracle OAM peek.
    { static int pt = -1; if (pt < 0) { const char* t = getenv("CT_BATTLE_PCBLITTRACE"); pt = (t && *t) ? 1 : 0; }
      if (pt && h) {
        static int lastPose[3] = { -1, -1, -1 }, lastFx[3] = { -1, -1, -1 }, lastFy[3] = { -1, -1, -1 };
        if (seat >= 0 && seat < 3 && (poseIdx != lastPose[seat] || footX != lastFx[seat] || footY != lastFy[seat])) {
          uint16_t cw[16]; int8_t pos[8];
          lastPose[seat] = poseIdx; lastFx[seat] = footX; lastFy[seat] = footY;
          if (CtBattlePcE3Rec(charId, poseIdx, cw, pos))
            fprintf(stderr, "pcblit f%d seat%d cid%d pose=%02X foot=(%d,%d) cells=(%d,%d)(%d,%d)(%d,%d)(%d,%d)\n",
                    h->frames, seat, charId, poseIdx, footX, footY,
                    footX + pos[0], footY + pos[1], footX + pos[2], footY + pos[3],
                    footX + pos[4], footY + pos[5], footX + pos[6], footY + pos[7]);
          // which publisher the pose came from -- the hand-off arbiter's view, so a moved pin can be attributed
          fprintf(stderr, "pcowner f%d seat%d %s ladder=%d asc=%d flinch=%d pub=%02X\n", h->frames, seat,
                  ladderPose >= 0 ? "ladder" : (h->ascOn && h->ascPmPose[seat] >= 0) ? "asc" : flinch >= 0 ? "flinch"
                  : (h->mvInited ? BT_PCPUB(h, seat) != 0xFF : mem[BR_PUBLISHED_POSE + seat] != 0xFF) ? "pub" : "stance",
                  ladderPose, h->ascOn ? h->ascPmPose[seat] : -1, flinch, BT_PCPUB(h, seat) & 0xFF);
        } } }
    BPCLS_CALL(CT_BPCLS_ICON, battleStatusIconRender(fp, mem, h, seat, footX, footY));     // after the pose: lower OAM index = on top
  }
}

// Shared 16x16-OBJ compositor for the anim/end bakes: draw the sprite `tile` from the 8x8 tile sheet `tiles`
// (T,T+1,T+0x10,T+0x11) at screen (bx,by), palette `palw`, honouring h/v flip -- same rule as the stance
// (4bpp planar, CGRAM idx 0 transparent, fb row = OAM y + 8 already in the 256x224 buffer). ntile bounds the
// sheet (0xA0 for battle_anim, 0x40 for battle_end).
void battleBlitCell(CtFramePieces* fp, const uint8_t (*tiles)[32], int ntile, int tile,
                           int bx, int by, const uint16_t* palw, int hf, int vf) {
  bpBegin(fp, bx, by, 16, CT_PIECE_QUADS, hf, vf, palw);  // (one OAM entry)
  for (int cy = 0; cy < 2; cy++)
    for (int cx = 0; cx < 2; cx++) {
      int ti = tile + cx + 0x10 * cy;
      if (ti < 0 || ti >= ntile) continue;
      const uint8_t* t = tiles[ti];
      for (int yy = 0; yy < 8; yy++) {
        int p0 = t[yy*2], p1 = t[yy*2+1], p2 = t[16+yy*2], p3 = t[16+yy*2+1];
        for (int xx = 0; xx < 8; xx++) {
          int b = 7 - xx;
          int v = ((p0>>b)&1) | (((p1>>b)&1)<<1) | (((p2>>b)&1)<<2) | (((p3>>b)&1)<<3);
          if (v == 0) continue;                        // CGRAM index 0 = transparent
          int sx = cx*8+xx, sy = cy*8+yy;
          if (hf) sx = 15 - sx;
          if (vf) sy = 15 - sy;
          bpPix(bx + sx, by + sy, v);
        }
      }
    }
  bpEnd();
}
// ---- Anim engine, stage 3: the PC pose engine, parallel to GATO's above ----
// The same builder and compose (C1/1C4A); the tick source (C1/2E00) and the 4-cell record form differ. Records:
// animeng_e3_pc.h, tiles: animeng_sheet_pc.h, windows: animeng_e4_pc.h. Poses are foot-relative.
// battle_animeng_builder.md.
const CtAnimengPcRec* ctAnimengPcRec(const CtAnimengPcRec* t, int n, int idx) {
  for (int i = 0; i < n; i++) if (t[i].idx == idx) return &t[i];   // sparse idx -> record (~10 entries)
  return 0;
}
const uint8_t* ctAnimengPcSheet(const CtAnimengPcSheetTile* s, int n, int src) {
  for (int i = 0; i < n; i++) if (s[i].src == src) return s[i].px; // sparse src -> 8x8 sheet tile
  return 0;
}
// Gather a 4-cell PC record's 16 cell-words into a tile buffer indexed by absolute VRAM tile (Crono 0x08-
// 0x1F / Marle 0x20-0x37). raster: word i -> vt0 + (i%8) + 0x10*(i/8); bit-reverse (C0/FD00) on Hflip bit14.
void ctAnimengPcGather(const CtAnimengPcRec* r, const CtAnimengPcSheetTile* sheet, int nsheet,
                              int vt0, uint8_t win[0x40][32]) {
  memset(win, 0, 0x40 * 32);
  for (int i = 0; i < 16; i++) {
    uint16_t w = r->cw[i]; int src = w & 0x07FF, vt = vt0 + (i & 7) + 0x10 * (i >> 3);
    if (src == 0 || vt < 0 || vt >= 0x40) continue;      // word 0 = blank/skip
    const uint8_t* t = ctAnimengPcSheet(sheet, nsheet, src);
    if (!t) continue;
    if (w & 0x4000) for (int k = 0; k < 32; k++) win[vt][k] = ctAnimengRev8(t[k]);   // H-flip
    else            memcpy(win[vt], t, 32);
  }
}
int ctPcPoseBind(int charId, CtPcPoseBind* b) {
  switch (charId & 7) {
    case 0: *b=(CtPcPoseBind){ctAnimengE3Crono,CT_ANIMENG_E3_CRONO_N,ctAnimengSheetCrono,CT_ANIMENG_SHEET_CRONO_N,0x08}; return 1;
    case 1: *b=(CtPcPoseBind){ctAnimengE3Marle,CT_ANIMENG_E3_MARLE_N,ctAnimengSheetMarle,CT_ANIMENG_SHEET_MARLE_N,0x20}; return 1;
    case 2: *b=(CtPcPoseBind){ctAnimengE3Lucca,CT_ANIMENG_E3_LUCCA_N,ctAnimengSheetLucca,CT_ANIMENG_SHEET_LUCCA_N,0x08}; return 1;
    case 4: *b=(CtPcPoseBind){ctAnimengE3Frog, CT_ANIMENG_E3_FROG_N, ctAnimengSheetFrog, CT_ANIMENG_SHEET_FROG_N, 0x20}; return 1;
    default: return 0;   // Robo/Ayla/Magus (3/5/6): no baked E3 base/sheet (the ROM path serves them)
  }
}
// Blit a PC pose (4 cells) at the live foot. idx = an E3 assembly index; the cells' top-left tiles are vt0 +
// {0,2,4,6}. Record and tiles come from the sparse bakes first, then the ROM (battle_facing_engine.md sec. 3.1).
// `lay`: the record whose cell offsets the entries take when it is not the tiles' own -- the builder C1/1C4A stores
// the new dx,dy at once and its tiles reach VRAM later or not at all. battle_picture_lags.md.
static const CtAnimengPcRec* ctAnimengPcRecOf(const CtPcPoseBind* b, int charId, int idx, CtAnimengPcRec* romRec) {
  const CtAnimengPcRec* r = ctAnimengPcRec(b->e3, b->e3n, idx);
  if (r) return r;
  uint16_t cw[16]; int8_t pos[8];                        // ROM-direct record (E4:2300[cid] + idx*0x28)
  if (!CtBattlePcE3Rec(charId, idx, cw, pos)) return NULL;
  romRec->idx = (uint8_t)idx;
  for (int i = 0; i < 16; i++) romRec->cw[i] = cw[i];
  for (int c = 0; c < 4; c++) { romRec->pos[c].dx = pos[c * 2]; romRec->pos[c].dy = pos[c * 2 + 1]; }
  return romRec;
}
// A combatant's cell where the compose puts it (CF/EB31-EB7F; the afterimage's twin CF/EA27-EA75): the cell's 16-bit
// X (`$32` = `$9F47,Y` + the foot's `$2E`) and Y (`$38` = `$9F49,Y` + `$30`) store their LOW bytes in the mirror
// (`$0700,X` / `$0701,X`), and the entry's X bit 8 (`$0900[$902D,X] |= $8E2D,Y`) is set
//   - with Y's high byte not zero: when Y's low byte is under `$F0` (EB64-EB68) -- whatever X is;
//   - with Y's high byte zero: when X's high byte is not zero (EB6C-EB6E).
// So a cell 1-16 lines above the picture (Y = FFF0-FFFF) never takes the bit: left of the screen (X negative) it shows
// at the RIGHT edge, its X's low byte. MEASURED on the rule's cartridge, dual 47 (`battle_ab.py combos 47`), f1065:
// `$0760` = 04 E4 / F4 E4 / 04 F4 / F4 F4, `$0906` = AF -- bits 1,1,0,0 where X's sign alone gives 0,1,0,1.
// disasm/notes/battle_animeng_builder.md sec. 3.
void battleBlitCellEB60(CtFramePieces* fp, const uint8_t (*tiles)[32], int ntile, int tile, int X, int Y,
                               const uint16_t* palw) {
  const int xl = X & 0xFF, yl = Y & 0xFF;
  const int x8 = ((Y >> 8) & 0xFF) ? yl < 0xF0 : ((X >> 8) & 0xFF) != 0;
  g_bAt.on = 1; g_bAt.x = (int16_t)X; g_bAt.y = (int16_t)Y;
  battleBlitCell(fp, tiles, ntile, tile, x8 ? xl - 256 : xl, yl > 256 - 16 ? yl - 256 : yl, palw, 0, 0);   // (rows wrap at 256)
  g_bAt.on = 0;
}
static void ctAnimengPcBlitOn(CtFramePieces* fp, int charId, int idx, int lay, int footX, int footY, const uint16_t* palw) {
  static uint8_t win[0x40][32];
  CtPcPoseBind b;
  if (!ctPcPoseBind(charId, &b)) {
    // Robo/Ayla/Magus: no sparse bake -- ROM-only bind (vt0 0x08; self-contained gather buffer)
    b.e3 = NULL; b.e3n = 0; b.sheet = NULL; b.sheetn = 0; b.vt0 = 0x08;
  }
  CtAnimengPcRec romRec, layRec;
  const CtAnimengPcRec* r = ctAnimengPcRecOf(&b, charId, idx, &romRec);
  if (!r) return;
  const CtAnimengPcRec* rl = lay == idx ? r : ctAnimengPcRecOf(&b, charId, lay, &layRec);
  if (!rl) rl = r;
  memset(win, 0, sizeof win);
  for (int i = 0; i < 16; i++) {
    uint16_t w = r->cw[i]; int src = w & 0x07FF, vt = b.vt0 + (i & 7) + 0x10 * (i >> 3);
    if (src == 0 || vt < 0 || vt >= 0x40) continue;      // word 0 = blank/skip
    const uint8_t* t = ctAnimengPcSheet(b.sheet, b.sheetn, src);
    if (!t) t = CtBattlePcSheetTile(charId, src);        // ROM-direct raw sheet (E4:2000[cid] + src*0x20)
    if (!t) continue;
    if (w & 0x4000) for (int k = 0; k < 32; k++) win[vt][k] = ctAnimengRev8(t[k]);   // H-flip (C0/FD00)
    else            memcpy(win[vt], t, 32);
  }
  const uint16_t order[4] = { (uint16_t)b.vt0, (uint16_t)(b.vt0+2), (uint16_t)(b.vt0+4), (uint16_t)(b.vt0+6) };
  for (int j = 3; j >= 0; j--) {                         // high oidx first (SNES low index = on top)
    g_bRunAt = j;
    battleBlitCellEB60(fp, win, 0x40, order[j], footX + rl->pos[j].dx, footY + rl->pos[j].dy, palw);
    bpFigure(fp, charId, idx, j);
  }
  if (g_bPieceCls == CT_BPCLS_TRAIL) g_bRunSlot--;       // (the next copy is the newer one)
}
static void ctAnimengPcBlit(CtFramePieces* fp, int charId, int idx, int footX, int footY, const uint16_t* palw) {
  ctAnimengPcBlitOn(fp, charId, idx, idx, footX, footY, palw);
}
