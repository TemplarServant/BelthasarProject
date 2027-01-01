// battle_oam.c - the fight's OAM mirror $0700-$091F as the ROM builds it each frame: the park CE/F066 and the compose
// CF/E83A with its callees (disasm/notes/battle_oam_build.md). It runs on the state the port kept at the compose
// (battle_nmi.c gOamCmpMem / gOamCmpHost) and writes nothing but the caller's image, so the game is unchanged: the picture
// reads it (the sprites' tiles and colours, field_bpieces_oam.c, sec. 8) and CT_BATTLE_OAMBUILD (battle.c) records it
// beside the oracle's shipped OAM (tools/battle_oam_cmp.py).
//
// Where the ROM's state is in the port's WRAM image it is read there. Where the port keeps it elsewhere, it is read
// from there, and each place says so: the OAM template $11B0 and the byte counts $1D73,X are rebuilt from the ROM and
// the bytes their boot writers read (the port does not run CC/ED87 / CC/E960 / CC/EA7E into its WRAM); the boot's
// tables $8E2D / $902D from the ROM (CC/E414-E464); the ground shadow's flag from h->ascShadow; the afterimage's
// verdict and points from h->trailCmp / trailXCmp (its countdown `$AB88` is stepped in WRAM, at the compose's place);
// the status icon's countdown as the port's battleIconBuildFrame left it. With h == NULL
// the builder reads the ROM's own bytes for all of those ($A5D8, $AB88, and it steps the two countdowns on a copy as
// CF/EE47 and CF/E92E do): the form ct.exe
// --battleoamrom runs on the cartridge's WRAM at CF/E83A, which grades this port of the routine by itself.
#include <stdint.h>
#include <string.h>
#include "rom_tables.h"
#include "battle_ram.h"
#include "romview.h"
#include "battle.h"
#include "battle_oam_check.h"
#include "fight_list.h"

#define OAM_BASE      0x0700                 // the mirror: $0700-$08FF (128 x X Y name attr) ...
#define OAM_HI        0x0200                 // ... and its high table $0900-$091F at image offset 0x200
#define OAM_END       0x0920
#define TEMPLATE      0x11B0                 // CC/ED8B `STA $11B0,Y`: 44 entries [00 00 name attribute]
#define TEMPLATE_LEN  0x0100                 // (CC/EDEB's groups run past the 0xB0 bytes: kept, as the ROM writes them)
#define ROM_TEMPLATE_SRC  ((long)ROM_BANK_CC + 0xFAF3)   // CC:FAF3, the template's name / attribute pairs (CC/ED93)
#define ROM_TEMPLATE_PTR  ((long)ROM_BANK_CC + 0xF84D)   // CC:F84D[obj * 2]: an object's template entry (CF/E8E3)
#define ROM_HI_MASK       (ROM_BANK_CC + 0xF4C4)   // CC:F4C4[k]: the X-bit-8 mask of entry k of a high-table byte (CC/E418)
#define ROM_CELL_BYTES    ((long)ROM_BANK_CC + 0xF505)   // CC:F505[layout]: an enemy's cell byte count (CC/EA7A)
#define ROM_CELL_COUNT    (ROM_BANK_CC + 0xF50A)   // CC:F50A[layout * 2]: the cells the compose lays (CF/EB2A)
#define ROM_ICON_REC      ((long)ROM_BANK_CC + 0xF6D4)   // CC:F6D4[i]: the status icon's (dx, dy, name, attribute) (CF/EE6E)
#define ROM_FX_FRAME_BASE ((long)ROM_BANK_CC + 0xF7C0)   // CC:F7C0[f * 2]: an effect frame's first cell in $4500 (CF/EF2E)
#define PC_CELL_BYTES     0x0F                // CC/E960 `LDA #0F / STA $1D7F,Y`: a PC's byte count

// What the builds laid, counted for the checks' coverage lines (debug only; nothing reads it back into the game).
static long gStat[CT_BOAM_STATS];
const long* CtBattleOamBuildStats(void) { return gStat; }
// ...and what laid each entry, for the pieces check (battle_pieces_cmp.h): set where an entry's Y is stored.
static uint8_t gTag[128];
const uint8_t* CtBattleOamBuildTags(void) { return gTag; }

typedef struct {
  const uint8_t* m;                          // the port's $7E plane at the compose
  const CtBattleHost* h;
  const uint8_t* rom; long rl;
  uint8_t* oam;                              // the image, $0700 at offset 0
  uint8_t tmpl[TEMPLATE_LEN];                // $11B0..: CC/ED87 + CC/EDEB as the boot left them
  uint8_t dp39[0x20];                        // $1D39,X: the front entry's state (CF/E858, CF/E85F, CF/E902)
  int c9;                                    // $1DC9: the OAM cursor (a byte offset from $0700)
  int c5, c7;                                // $1DC5 the object, $1DC7 its byte count
  uint8_t tag;                               // (the check's: what the stores below lay, CT_BOAMTAG_* | cmb << 4)
} OamB;

static uint8_t rb(const OamB* b, long o) { return b->rom ? CtRomByte(b->rom, b->rl, o) : 0; }
// A read of WRAM $0000-$FFFF as the compose sees it: the mirror from the image, the template from its rebuild, the rest
// from the port's plane.
static uint8_t rd(const OamB* b, int a) {
  a &= 0xFFFF;
  if (a >= OAM_BASE && a < OAM_END) return b->oam[a - OAM_BASE];
  if (a >= TEMPLATE && a < TEMPLATE + TEMPLATE_LEN) return b->tmpl[a - TEMPLATE];
  return b->m[a];
}
static void wr(OamB* b, int a, uint8_t v) {   // only the mirror is the builder's; a store past it is dropped
  a &= 0xFFFF;
  if (a >= OAM_BASE && a < OAM_END) b->oam[a - OAM_BASE] = v;
  if (a >= OAM_BASE && a < OAM_BASE + 0x200 && (a & 3) == 1) gTag[(a - OAM_BASE) >> 2] = b->tag;
}
// The boot's two tables, CC/E414-E464: $8E2D[c] = CC:F4C4[(c >> 2) & 3] and $902D[c] = c >> 4 for c < $200; the
// cursor runs past them only when a frame lays more than 124 entries -- then the ROM reads what follows in WRAM.
static uint8_t hiMask(const OamB* b, int c) { return c < 0x200 ? rb(b, ROM_HI_MASK + ((c >> 2) & 3)) : rd(b, 0x8E2D + c); }
static uint8_t hiByte(const OamB* b, int c) { return c < 0x200 ? (uint8_t)(c >> 4) : rd(b, 0x902D + c); }
static void hiSet(OamB* b, int c) {           // CF/EB70-EB7C: `$0900[$902D,X] |= $8E2D,Y` (X = Y = the cursor)
  int a = BR_OAM_HIGH_TABLE + hiByte(b, c);
  wr(b, a, (uint8_t)(rd(b, a) | hiMask(b, c)));
}

// CC/ED87 + CC/EDEB: the template. Every entry's name / attribute from CC:FAF3, then each present enemy slot's groups
// take `$988B,slot + 20` as their attribute, as many groups as its layout (CC/EE08 `LDA $967F,X`).
static void tmplBuild(OamB* b) {
  memset(b->tmpl, 0, sizeof b->tmpl);
  for (int e = 0; e < 44; e++) {                                   // CC/ED8A-EDA8
    b->tmpl[e * 4 + 2] = rb(b, ROM_TEMPLATE_SRC + e * 2);
    b->tmpl[e * 4 + 3] = rb(b, ROM_TEMPLATE_SRC + e * 2 + 1);
  }
  int x = 0, y = 0;
  #define GRP(yy) do { for (int q = 0; q < 4; q++) { int o = 0x33 + ((yy) & 0xFF) + 4 * q; if (o < TEMPLATE_LEN) b->tmpl[o] = a80; } } while (0)
  while (x < 8) {                                                   // CC/EDEC-EE89
    if (b->m[BR_PRESENT + 3 + x]) {                                 // CC/EDEC `LDA $96F8,X`
      uint8_t a80 = (uint8_t)(b->m[BR_ENEMY_TEMPLATE_PAL + x] + 0x20);   // CC/EDF4-EDFA
      GRP(y);
      int l = b->m[BR_CELL_LAYOUT + 3 + x];                         // CC/EE08 `LDA $967F,X`
      if (l) {
        y += 16; GRP(y); x++;
        if (--l) {
          y += 16; GRP(y); x++;
          if (--l) { y += 16; GRP(y); y += 16; GRP(y); y += 16; GRP(y); x += 3; }
        }
      }
    }
    y += 16; x++;                                                   // CC/EE7E-EE87
  }
  #undef GRP
}

// CF/EB94: the name and attribute of four entries per group, from the template entry `src` to the cursor, `$CD` groups
// (a 16-bit DEC: 0 runs all eight).
static void groupsCopy(OamB* b, int src, int groups) {
  int dst = OAM_BASE + b->c9;
  for (int g = 0; g < 8; g++) {
    for (int q = 0; q < 4; q++) {
      int o = g * 16 + q * 4 + 2;
      wr(b, dst + o, rd(b, src + o)); wr(b, dst + o + 1, rd(b, src + o + 1));
    }
    groups = (groups - 1) & 0xFFFF;
    if (!groups) return;
  }
}
// CF/EB31-EB91 (and its twin CF/EA27-EA87): `count` cells at the cursor, each X/Y = the cell's offset ($9F47 + cmb*16
// + 4i) + base, the attribute's palette and priority replaced (`AND #C1FF / ORA $36`), X bit 8 by CF/EB60's rule.
static void cellsLay(OamB* b, int cmb, int baseX, int baseY, int copy) {   // copy: the afterimage's, else 0
  uint8_t attr = (uint8_t)(b->m[BR_OBJ_PALETTE + cmb] | b->m[BR_OBJ_PRIORITY + cmb]);   // CF/EB1B-EB21 ($9930,X | $99A9,X)
  int n = rb(b, ROM_CELL_COUNT + b->m[BR_CELL_LAYOUT + cmb] * 2);   // CF/EB25-EB2F ($9670,X)
  int y42 = (cmb * 16) & 0xFF;                                      // CF/EACD-EAD5
  CtFightListLaid(cmb, b->tag & 15, copy, b->c9, n ? n : 0x100);
  do {
    int ox = rd(b, BR_CELL_OFFSET + y42) | (rd(b, BR_CELL_OFFSET + 1 + y42) << 8);
    int oy = rd(b, BR_CELL_OFFSET + 2 + y42) | (rd(b, BR_CELL_OFFSET + 3 + y42) << 8);
    int x = (ox + baseX) & 0xFFFF, y = (oy + baseY) & 0xFFFF;
    int e = OAM_BASE + b->c9;
    wr(b, e + 3, (uint8_t)((rd(b, e + 3) & 0xC1) | attr));         // CF/EB46-EB4E (the name byte: & FF | 00)
    wr(b, e, (uint8_t)x); wr(b, e + 1, (uint8_t)y);                 // CF/EB56-EB5D
    if ((y >> 8) ? ((y & 0xFF) < 0xF0) : ((x >> 8) != 0)) hiSet(b, b->c9);   // CF/EB60-EB7C
    b->c9 = (b->c9 + 4) & 0xFFFF; gStat[CT_BOAM_CELLS]++;
    y42 = (y42 + 4) & 0xFFFF;
    n = (n - 1) & 0xFF;                                             // CF/EB8F `DEC $34` (8-bit)
  } while (n);
}
static int sext8(uint8_t v) { return (v & 0x80) ? 0xFF00 | v : v; }

// CF/EEEB: effect object `$A3DF[X] & 7`'s frame at its point, cells forward.
static void fxObject(OamB* b, int mx) {
  const uint8_t* m = b->m;
  int o = m[BR_FX_OBJ_ORDER + mx] & 7;                              // CF/EEF0-EEF7
  uint8_t pr = m[BR_FX_OBJ_PRIORITY + o];                           // CF/EEF8 `$AB5F,X` -> $A1
  int px = ((m[BR_FX_OBJ_X + 2 * o] | (m[BR_FX_OBJ_X + 1 + 2 * o] << 8)) + (m[BR_FX_OBJ_FRAME_DX + 2 * o] | (m[BR_FX_OBJ_FRAME_DX + 1 + 2 * o] << 8))) & 0xFFFF;
  int py = ((m[BR_FX_OBJ_Y + 2 * o] | (m[BR_FX_OBJ_Y + 1 + 2 * o] << 8)) + (m[BR_FX_OBJ_FRAME_DY + 2 * o] | (m[BR_FX_OBJ_FRAME_DY + 1 + 2 * o] << 8))) & 0xFFFF;
  if (!m[BR_FX_OBJ_DWELL + o]) return;                              // CF/EF13-EF18
  int f = m[BR_FX_OBJ_FRAME + o] & 0x3F;                            // CF/EF1B-EF20
  int cnt4 = (m[BR_FX_FRAME_CELLS + f] * 4) & 0xFF;                 // CF/EF21-EF27 (8-bit ASL x2)
  int cell = rb(b, ROM_FX_FRAME_BASE + f * 2) | (rb(b, ROM_FX_FRAME_BASE + f * 2 + 1) << 8);   // CF/EF2B-EF33
  int n = cnt4 >> 2;                                                // CF/EF38-EF3D ($C8, DEC 8-bit)
  int c = b->c9;
  CtFightListLaid(mx % 11, CT_BOAMTAG_FX, mx / 11, c, n ? n : 0x100);
  do {
    int x = (rd(b, BR_FX_FRAME_TABLE + cell) + px) & 0xFFFF;       // CF/EF42-EF4D
    int y = (rd(b, BR_FX_FRAME_TABLE + 1 + cell) + py) & 0xFFFF;   // CF/EF51-EF5C
    wr(b, OAM_BASE + c, (uint8_t)x); wr(b, OAM_BASE + c + 1, (uint8_t)y);
    wr(b, OAM_BASE + c + 2, rd(b, BR_FX_FRAME_TABLE + 2 + cell));  // CF/EF60-EF63
    wr(b, OAM_BASE + c + 3, (uint8_t)((rd(b, BR_FX_FRAME_TABLE + 3 + cell) & 0xCF) | pr));   // CF/EF66-EF6D
    if ((y >> 8) ? ((y & 0xFF) < 0xF0) : ((x >> 8) != 0)) hiSet(b, c);   // CF/EF70-EF8A
    cell = (cell + 4) & 0xFFFF; c = (c + 4) & 0xFFFF;
    n = (n - 1) & 0xFF;
  } while (n);
  b->c9 = (b->c9 + cnt4) & 0xFFFF;                                  // CF/EF9D-EFA3 (PLA = the byte count)
}
// CF/EDCD-EDF6 (bit = 80, the objects in front of the cells) and CF/EE02-EE2B (bit = 40, behind them): matrix rows
// cmb + 11k, k = 0..7, gated on `$A1D8[v & 7F]` / `$A1D8[v & BF]`.
static void fxObjects(OamB* b, int cmb, int front) {
  for (int mx = cmb; mx < 0x58; mx += 11) {
    uint8_t v = b->m[BR_FX_OBJ_ORDER + mx];
    if (!v || ((v & 0x80) != 0) != front) continue;                 // CF/EDD7-EDD9 BEQ / BPL, CF/EE0C-EE0E BEQ / BMI
    if (!b->m[BR_FX_OBJ_SHOWN + (v & (front ? 0x7F : 0xBF))]) continue;   // CF/EDDC-EDE2, CF/EE11-EE17
    gStat[front ? CT_BOAM_FX_FRONT : CT_BOAM_FX_BEHIND]++;
    fxObject(b, mx);
  }
}
// CF/EE2C: the status icon, one entry: CC:F6D4[$A4DB * 4 + $A4D0] + the foot, attribute | $A5E3. The record cursor's
// countdown (CF/EE47-EE5D) is the port's battleIconBuildFrame's, run before its compose: read here as it left it.
static void statusIcon(OamB* b, int cmb) {
  const uint8_t* m = b->m;
  if (!m[BR_STATUS_ICON_ARMED + cmb]) return;                       // CF/EE38-EE3B
  int fr = m[BR_STATUS_ICON_FRAME + cmb];
  if (!b->h && (uint8_t)(m[BR_STATUS_ICON_TIMER + cmb] - 1) == 0) {  // CF/EE47-EE5D (the ROM's bytes: stepped on a copy)
    fr = (fr + 1) & 0xFF; if (fr == 4) fr = 0;
  }
  int i = (fr * 4 + m[BR_STATUS_ICON_GROUP + cmb]) & 0xFF;          // CF/EE60-EE69
  int c = b->c9;
  wr(b, OAM_BASE + c, (uint8_t)(rb(b, ROM_ICON_REC + i) + m[BR_FOOT_X + cmb]));
  wr(b, OAM_BASE + c + 1, (uint8_t)(rb(b, ROM_ICON_REC + 1 + i) + m[BR_FOOT_Y + cmb]));
  wr(b, OAM_BASE + c + 2, rb(b, ROM_ICON_REC + 2 + i));
  wr(b, OAM_BASE + c + 3, (uint8_t)(rb(b, ROM_ICON_REC + 3 + i) | m[BR_OBJ_PRIORITY_BASE]));
  CtFightListLaid(cmb, CT_BOAMTAG_ICON, 0, c, 1);
  b->c9 = (c + 4) & 0xFFFF; gStat[CT_BOAM_ICONS]++;
}
// CF/EE9F: a combatant's number row, four entries copied from $922D + 16 * cmb while `$A3D4,X` (CF/EEA5), and the whole
// high-table byte at the cursor's from $92DD (CF/EEAA-EEB3). The port lays the rows in WRAM as ShowDamage's second visit
// does (battle_popups.c battleShowRowPut, C1/5B49-5CBD; the rise is CF/E781's on $922E), so both modes read the same bytes.
static void numberRow(OamB* b, int cmb) {
  if (!b->m[BR_POPUP_ROW_ON + cmb]) return;
  wr(b, BR_OAM_HIGH_TABLE + hiByte(b, b->c9), b->m[BR_POPUP_OAM_HIGH + cmb]);
  for (int k = 0; k < 16; k++) wr(b, OAM_BASE + b->c9 + k, b->m[BR_POPUP_OAM + 16 * cmb + k]);
  CtFightListLaid(cmb, CT_BOAMTAG_NUMBER, 0, b->c9, 4);
  b->c9 = (b->c9 + 16) & 0xFFFF; gStat[CT_BOAM_NUMBERS]++;
}
// CF/EDB8: the entry's first OAM, one of three.
static void entryHead(OamB* b, int cmb) {
  const uint8_t* m = b->m;
  if (m[BR_SHOWDAMAGE_STATE]) { b->tag = (uint8_t)(CT_BOAMTAG_NUMBER | cmb << 4); numberRow(b, cmb); return; }       // CF/EDB8-EDBD
  if (!m[BR_ACTION_ACTIVE] && !m[BR_OUTCOME_STAGED]) { b->tag = (uint8_t)(CT_BOAMTAG_ICON | cmb << 4); statusIcon(b, cmb); return; }   // CF/EDC0-EDCA
  b->tag = (uint8_t)(CT_BOAMTAG_FX | cmb << 4);
  fxObjects(b, cmb, 1);                                             // CF/EDCD-EDF6
}
// CF/EA8A: the ground shadow, one entry and four slots. Its flag `$A5CC,X` is the port's h->ascShadow (ops D0 / D1).
static void groundShadow(OamB* b, int cmb) {
  const uint8_t* m = b->m;
  if (!(b->h ? b->h->ascShadow[cmb] : m[BR_SHADOW_ON + cmb]) || m[BR_HIDDEN + cmb]) return;   // CF/EA8A-EA92
  int c = b->c9;
  b->tag = (uint8_t)(CT_BOAMTAG_SHADOW | cmb << 4);
  wr(b, OAM_BASE + c, (uint8_t)(m[BR_FOOT_X + cmb] - 8));
  wr(b, OAM_BASE + c + 1, (uint8_t)(m[BR_FOOT_Y + cmb] - 4));
  wr(b, OAM_BASE + c + 2, 0x02);
  // `$A5E3 | $9F46` as the compose read them: the port keeps that read in h->shadowAttrCmp (battle.c, at the compose's
  // place; op C9's flip of `$9F46` reaches the entry a frame later, with E1's swapped rows). On the cartridge's WRAM
  // (no host) the bytes are the compose's own.
  wr(b, OAM_BASE + c + 3, b->h ? b->h->shadowAttrCmp : (uint8_t)(m[BR_OBJ_PRIORITY_BASE] | m[BR_OAM_PALETTE_BITS]));
  CtFightListLaid(cmb, CT_BOAMTAG_SHADOW, 0, c, 1);
  b->c9 = (c + 0x10) & 0xFFFF; gStat[CT_BOAM_SHADOWS]++;           // CF/EAB6-EABD
}
// CF/E92C: the afterimage, on the frames its countdown `$AB7C,X` lands: four more copies of the cells at the history
// points, newest first. The port steps that countdown in WRAM at the compose's place in its frame (battle_script.c
// battleTrailCompose, after the recorder and before the script) and keeps its verdict and the points it read in
// h->trailCmp / trailXCmp / trailYCmp; the compose's copy is taken after the script, whose `A4` / `A5` rewrite `$A192`,
// `$AB88` and the history, so with a host those are read (the gate CF/E909-E91C included: E909 below).
static void afterimage(OamB* b, int cmb) {
  const uint8_t* m = b->m;
  if (!(b->h ? b->h->trailCmp[cmb] : (uint8_t)(m[BR_TRAIL_DRAW_COUNT + cmb] - 1) == 0)) return;   // CF/E92E-E931
  gStat[CT_BOAM_TRAILS]++;
  b->tag = (uint8_t)(CT_BOAMTAG_TRAIL | cmb << 4);
  for (int k = 0; k < 4; k++) {                                     // CF/E939-E998
    int xl, xh, yl, yh;                                             // $32/$34, $33/$35
    if (b->h) { xl = b->h->trailXCmp[cmb][k] & 0xFF; xh = (b->h->trailXCmp[cmb][k] >> 8) & 0xFF;
                yl = b->h->trailYCmp[cmb][k] & 0xFF; yh = (b->h->trailYCmp[cmb][k] >> 8) & 0xFF; }
    else { xl = m[BR_TRAIL_X + 22 * k + cmb]; xh = m[BR_TRAIL_X_HI + 22 * k + cmb];
           yl = m[BR_TRAIL_Y + 22 * k + cmb]; yh = m[BR_TRAIL_Y_HI + 22 * k + cmb]; }
    int bx = xl + ((xh & 0x80) ? 0xFF00 : 0);                       // CF/E9D1-E9FD
    int by = yl + ((yh & 0x80) ? 0xFF00 : 0);
    int obj = cmb + 0x0C;
    int src = rb(b, ROM_TEMPLATE_PTR + obj * 2) | (rb(b, ROM_TEMPLATE_PTR + obj * 2 + 1) << 8);   // CF/E99C-E9B6
    groupsCopy(b, src, ((b->c7 + 1) >> 4) & 0xFFFF);
    if (m[BR_HIDDEN + cmb]) continue;                               // CF/E9CB-E9D0
    cellsLay(b, cmb, bx & 0xFFFF, by & 0xFFFF, k);
  }
}

void CtBattleOamBuild(const uint8_t* mem, const CtBattleHost* h, uint8_t* oam) {   // oam: 0x220 bytes, $0700-$091F
  if (!mem || !oam) return;
  OamB b; memset(&b, 0, sizeof b);
  b.m = mem; b.h = h; b.oam = oam;
  b.rom = CtBattleRom(&b.rl);
  // CD/098E `LDA $A028 / BNE` and CF/E764: neither runs. The port copies $CD29 into $A028 (CD/09B2) before its compose
  // point, so the byte the two gates read is h->composeHeld (battle.c: "$A028 as this frame's CF/E764 read it").
  if (h ? h->composeHeld : mem[BR_COMPOSE_HELD]) return;
  if (!mem[BR_FX_OAM_CLEAR_OFF]) {                                  // CE/F066, the park (CD/0989-0993)
    for (int e = 4; e < 128; e++) oam[e * 4 + 1] = 0xF0;
    for (int k = 1; k < 0x20; k++) oam[OAM_HI + k] = 0xAA;
  }
  CtFightListBegin();                                               // (the mirror's list, made new with it)
  tmplBuild(&b); gStat[CT_BOAM_BUILDS]++;
  // CF/E83F-E8A1: the list. Key = the foot Y, id = obj | 40; a front combatant ($A5C1,X) a second entry, key FE, id obj.
  uint8_t key[24], id[24]; int n = 0;
  for (int obj = 0x0C; obj < 0x17; obj++) {
    int cmb = obj - 0x0C;
    if (!mem[BR_PRESENT + cmb]) continue;
    key[n] = mem[BR_FOOT_Y + cmb]; id[n] = (uint8_t)(obj | 0x40); n++;
    b.dp39[obj] = mem[BR_FRONT_ENTRY + cmb];
    if (b.dp39[obj]) { b.dp39[obj] = 1; key[n] = 0xFE; id[n] = (uint8_t)obj; n++; gStat[CT_BOAM_FRONT]++; }
  }
  for (int y = 0; y + 1 < n; y++)                                   // CF/E873-E89F: swap on key[y] < key[x+1]
    for (int x = y; x + 1 < n; x++)
      if (key[y] < key[x + 1]) { uint8_t t = key[y]; key[y] = key[x + 1]; key[x + 1] = t; t = id[y]; id[y] = id[x + 1]; id[x + 1] = t; }
  b.c9 = 0x10;                                                      // CF/E8AF: entry 4
  for (int i = 0; i < n; i++) {                                     // CF/E8B4-E923
    int obj = id[i] & 0x1F, cmb = obj - 0x0C;
    b.c5 = obj;
    int shadowOnly = (b.dp39[obj] & 0x80) != 0;                     // CF/E8C2
    if (!shadowOnly) {
      int bytes = cmb < 3 ? PC_CELL_BYTES : rb(&b, ROM_CELL_BYTES + mem[BR_CELL_LAYOUT + cmb]);   // $73,X (see top)
      if (bytes) {                                                  // CF/E8CB
        b.c7 = bytes;
        entryHead(&b, cmb);                                         // CF/E8D4
        int src = rb(&b, ROM_TEMPLATE_PTR + obj * 2) | (rb(&b, ROM_TEMPLATE_PTR + obj * 2 + 1) << 8);
        groupsCopy(&b, src, ((b.c7 + 1) >> 4) & 0xFFFF);           // CF/E8D7-E8F1
        b.tag = (uint8_t)(CT_BOAMTAG_CELL | cmb << 4);
        if (!mem[BR_HIDDEN + cmb])                                  // CF/EAD7
          cellsLay(&b, cmb, (mem[BR_FOOT_X + cmb] + sext8(mem[BR_DRAW_OFFSET_X + cmb])) & 0xFFFF,
                   (mem[BR_FOOT_Y + cmb] + sext8(mem[BR_DRAW_OFFSET_Y + cmb])) & 0xFFFF, 0);   // CF/EADD-EB14
        if (mem[BR_ACTION_ACTIVE] && !mem[BR_SHOWDAMAGE_STATE]) { b.tag = (uint8_t)(CT_BOAMTAG_FX | cmb << 4); fxObjects(&b, cmb, 0); }   // CF/E8F7 -> CF/EDF7
        if (b.dp39[obj]) { b.dp39[obj] = 0x80; goto trail; }        // CF/E8FA-E904
      }
    }
    groundShadow(&b, cmb);                                          // CF/E906
  trail:
    if ((id[i] & 0x40) && (h || (mem[BR_ACTION_ACTIVE] && mem[BR_AFTERIMAGE_ON + cmb]))) afterimage(&b, cmb);   // CF/E909-E91E
  }
}
