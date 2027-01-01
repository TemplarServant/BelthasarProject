// menu_sfx.c - the menus' sounds (menu_sfx.h).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "ct_vm.h"
#include "menu.h"
#include "menu_sfx.h"
#include "plain_post.h"
#include "battle_ram.h"
#include "menu_ram.h"
#include "field_vm.h"

// The new-game ATB battle-mode (Active/Wait) selector, before the naming step (the ROM's mode-3 screen 0x0D;
// battle_atbmode.md S1.1), drawn by the menu engine from the ROM (CtMenuDrawAtbSel). C2/EB03, the menu's
// sound-effect stager: $1E00 = $18, $1E01 = the id, and unless the throttle $0D76 is non-zero (C2/EB0B; C2/845E
// decrements it once a frame) $0D76 = 3, $1E02 = $80 and the post `JSL $C7:0004`. C2/EAC2 (id 0) is the generic cursor
// blip. g_menuSfxPosts / Moves: CT_MENUSFX_COUNT's tallies. disasm/notes/menu_sfx.md.
int g_menuSfxPosts = 0, g_menuSfxMoves = 0;

// Returns 1 when the JSL ran (C2/EB1A reached), 0 when C2/EB0E swallowed it.
int fieldMenuSfx(uint8_t* m, uint8_t id) {
  g_menuSfxMoves++;
  if (!m) return 0;
  m[BR_SOUND_CMD] = 0x18;                                   // EB03/EB05
  m[BR_SOUND_CMD + 1] = id;                                     // EB08
  if (m[MR_SFX_THROTTLE]) return 0;                            // EB0B/EB0E -- throttled: staged, not posted
  m[MR_SFX_THROTTLE] = 3;                                      // EB10/EB12
  m[BR_SOUND_CMD + 2] = 0x80;                                   // EB15/EB17
  CtPlainPost(m);                                 // EB1A
  g_menuSfxPosts++;
  if (getenv("CT_MENUSFX"))                           // probe: what the stager actually posted
    printf("menusfx: cmd=18 id=%02X pan=80 posted (throttle $0D76 -> 3)\n", id);
  return 1;
}

void fieldMenuSfxTick(uint8_t* m) {            // C2/845E-8463, once per menu frame
  if (m && m[MR_SFX_THROTTLE]) m[MR_SFX_THROTTLE]--;
}

// ---- The name-entry screen's sound (disasm/notes/naming_screen_sfx.md) ----
// Sub-state $68=1 of the same mode-3 screen $0D as the ATB selector (C2/8292 index $0D -> C2/E1E3), so the same stager
// and $0D76 throttle. Four events reach C2/EAC2 (id $00), one C2/EACC (id $01); the accept is silent. Own counters (the
// ATB checks pin `menusfx-count`); silent attempts are counted too.
int g_nameSfxPosts = 0, g_nameSfxEvents = 0, g_nameSfxSilent = 0, g_nameSfxSeen = 0;

void nameSfx(uint8_t* m, uint8_t id, const char* what) {
  g_nameSfxEvents++; g_nameSfxSeen = 1;
  int posted = fieldMenuSfx(m, id);
  if (posted) g_nameSfxPosts++;
  if (getenv("CT_MENUSFX"))
    printf("namesfx: %s -> cmd=18 id=%02X pan=80 %s\n", what, id, posted ? "posted" : "THROTTLED");
}

// An input the ROM reaches but does not sound (the branch jumps over C2/E30D). Counted
// so a silence can be graded as a silence and not as a dead code path.
void nameSfxSilent(const char* what) {
  g_nameSfxSilent++; g_nameSfxSeen = 1;
  if (getenv("CT_MENUSFX")) printf("namesfx: %s -> SILENT (no post)\n", what);
}

// ---- The in-game menu's sound (disasm/notes/menu_sfx.md) ----
// Screens $00-$06 of the same mode-3 shell as the naming screen ($0D), so the same stager (fieldMenuSfx = C2/EB03) and
// the same $0D76 throttle serve them. Own counters, because `menusfx-count:` is pinned by two ATB checks.
int g_mnSfxPosts = 0, g_mnSfxEvents = 0, g_mnSfxSilent = 0, g_mnSfxSeen = 0;
char g_mnFormLine[256] = "";   // CT_MENUSFX: the last Form layout line, so it prints on change

void menuSfx(uint8_t* m, uint8_t id, const char* what) {
  g_mnSfxEvents++; g_mnSfxSeen = 1;
  int posted = fieldMenuSfx(m, id);
  if (posted) g_mnSfxPosts++;
  if (getenv("CT_MENUSFX"))
    printf("menusfx-menu: %s -> cmd=18 id=%02X pan=80 %s\n", what, id, posted ? "posted" : "THROTTLED");
}
// The candidate list's slide keeps its offsets in the direct page: C2/A4AF (the climb) `$22 := 60FF, $24 := 402F, $26
// := 0004`, C2/A697 (the descent) `$22 := 611F, $24 := 404F, $26 := FFFC`, and each pass C2/A518 `$22 += $26`, `$24 +=
// $26`. They stay when the menu closes: `$27` is the battle's iteration counter (C1/8121 `INC $0027`).
// disasm/notes/menu2_equip_change.md.
void menuEqSlideDp(uint8_t* m, int init, int climb) {
  if (init) {
    unsigned a22 = climb ? 0x60FF : 0x611F, a24 = climb ? 0x402F : 0x404F, a26 = climb ? 0x0004 : 0xFFFC;
    m[0x22] = (uint8_t)a22; m[0x23] = (uint8_t)(a22 >> 8); m[0x24] = (uint8_t)a24; m[0x25] = (uint8_t)(a24 >> 8);
    m[0x26] = (uint8_t)a26; m[0x27] = (uint8_t)(a26 >> 8);       // C2/A4E8-A4F5 / C2/A6BE-A6CB
    return;
  }
  unsigned d = m[0x26] | (m[0x27] << 8);                        // C2/A518 `LDA $22 / CLC / ADC $26 / STA $22`
  unsigned a22 = ((m[0x22] | (m[0x23] << 8)) + d) & 0xFFFF, a24 = ((m[0x24] | (m[0x25] << 8)) + d) & 0xFFFF;   // C2/A530
  m[0x22] = (uint8_t)a22; m[0x23] = (uint8_t)(a22 >> 8); m[0x24] = (uint8_t)a24; m[0x25] = (uint8_t)(a24 >> 8);
}

// C2/A463 (C2/A45D's and C2/A41A's shared tail): the candidate list's window -- $0FC8 := 0, first cell 4, C2/EA81 with
// $4204 = 0x1500, 8 rows a page over $0FC6 -- and the scrollbar in quarter rows: $0D94 = range x 4 (C2/8BA6), $0D95 = 0.
void menuEqScrollbarSeed(uint8_t* m, int count) {
  m[MR_EQUIP_LIST_SCROLL] = 0;                                       // 2A478 STZ $0FC8
  m[MR_LIST_FIRST_CELL] = 4;                                       // 2A488 LDA #04 / STA $0DDB
  CtMenuListWindow(m, 8, count, 0x1500);               // 2A469 $4204 = 1500; 2A48D-2A494
  m[MR_SCROLLBAR_MAX] = (uint8_t)(m[MR_SCROLLBAR_MAX] * 4);                // 2A497 LDA $0D94 / JSR C2/8BA6 / STA $0D94
  m[MR_SCROLLBAR_POS] = 0;                                       // 2A4A0 STZ $0D95
}
// C2/A170 -- the member select's scrollbar, only when its list scrolls ($0FC4 != 0): $0D94 = 12 x $0FC4, $0D98 = 7400
// over it, X/Y 68/12, $0D95 = 12 x $0413, and the task spawned (C2/8B93).
void menuMemberScrollbar(uint8_t* m, int* sbTask) {
  int fc4 = m[MR_EQUIP_MEMBER_SCROLL_MAX];
  if (!fc4) return;                                    // 2A17C LDA $0FC4 / BEQ
  m[MR_SCROLLBAR_MAX] = (uint8_t)(12 * fc4);                     // 2A177 $4202 = 0C, $4203 = $0FC4 -> $4216
  unsigned q = m[MR_SCROLLBAR_MAX] ? 0x7400u / m[MR_SCROLLBAR_MAX] : 0xFFFFu;   // 2A184 $4204 = 7400, $4206 = $0D94
  m[MR_SCROLLBAR_STEP] = (uint8_t)q; m[MR_SCROLLBAR_STEP + 1] = (uint8_t)(q >> 8);
  *sbTask = 1; m[MR_SCROLLBAR_HIDE] = 0;                          // 2A193 JSR C2/8B93
  m[MR_SCROLLBAR_X] = 0x68; m[MR_SCROLLBAR_Y_BASE] = 0x12;                  // 2A1A2 LDX #1268 / STX $0D92
  m[MR_SCROLLBAR_POS] = (uint8_t)(12 * m[MR_EQUIP_MEMBER_SCROLL]);               // 2A19C $4203 = $0413 -> $4216
}
// C2/BA4F's tail -- the Tech member column's scrollbar: C2/EA81 over $85 (3 a page, first cell 0B, $4204 = 09AA),
// $0D95 = 12 x $041A, X/Y 78/12, $0D94 = 12 x the range.
void menuTechColumnSeeds(uint8_t* m) {
  m[MR_LIST_FIRST_CELL] = 0x0B;                                    // 2BAC4 LDA #0B / STA $0DDB
  CtMenuListWindow(m, 3, m[MR_MEMBER_LIST_COUNT], 0x09AA);           // 2BAB7 $4204 = 09AA, 2BAC0 $00 = 3, 2BAC9 LDY $85
  m[MR_SCROLLBAR_POS] = (uint8_t)(12 * m[MR_TECH_MEMBER_SCROLL]);               // 2BACE $4202 = 0C, $4203 = $041A
  m[MR_SCROLLBAR_X] = 0x78; m[MR_SCROLLBAR_Y_BASE] = 0x12;                  // 2BADB LDX #1278 / STX $0D92
  m[MR_SCROLLBAR_MAX] = (uint8_t)(12 * m[MR_SCROLLBAR_MAX]);               // 2BAE9 $4203 = $0D94
}
// An action the ROM reaches and does not sound. Counted, so a silence is graded as a silence and not as an arm that
// stopped running.
void menuSfxSilent(const char* what) {
  g_mnSfxSilent++; g_mnSfxSeen = 1;
  if (getenv("CT_MENUSFX")) printf("menusfx-menu: %s -> SILENT (no post)\n", what);
}

// C2/F2F3 (the item description), C2/BE16 (the Tech tab name) and C2/BE33 (the tech description) -- one tail: the line
// is redrawn only when the id differs from the last one ($0D77) or a redraw is forced ($0D78 bit 7); then C2/FA49
// clears it and starts the string task (C2/FAA5), which types $0DC9 characters a frame (g_strN). `kind` = the string
// table (0 = $CC:2EB1, 1 = $CC:3A09), `x` = the line's start ($0DC5). disasm/notes/menu_item_descriptions.md.
int g_strN = 0, g_strRun = 0, g_strKind = 0, g_strX = 24, g_strPer = 1;
int g_strWait = 0;   // slot $10's count $C1 above its 1: passes the scheduler (C2/81D6 `DEC $B1,X / BEQ`) skips it
                            // (C2/8249 spawns at 1; C2/B48B `INC $C1` is its one other writer on these screens)
// C2/F943, the Config bar's own string task: the setting's name (FF:D3FE[$0DCE], cached in $0D77) one character a frame,
// then, in the step that reads the name's terminator, the value ($0DCF, cached in $0D78) one a frame; a value change
// alone clears the value and types it again.
int g_cfgPhase = 0, g_cfgNameN = -1, g_cfgValN = -1;
// C2/8953's list in WRAM, as the ROM leaves it: the ids at $0F00,X (X from 0), their counts at $0F62,X, and C2/8998's
// `STZ $0F00,X` after the last; C2/899C's sort swaps both in place. The bytes past the terminator keep what an earlier
// build left -- C2/A447 reads one of them (`LDX #0025 / LDA $0F00,X`).
int menuEqCandidates(uint8_t* m, int gearSlot, int charId, uint8_t* cand, uint8_t* cnt) {
  int n = CtMenuEquipCandidates(m, gearSlot, charId, cand, cnt);
  for (int k = 0; k < n && k < 0x62; k++) { m[MR_EQUIP_CANDIDATE_ID + k] = cand[k]; m[MR_EQUIP_CANDIDATE_COUNT + k] = cnt[k]; }
  if (n < 0x62) m[MR_EQUIP_CANDIDATE_ID + n] = 0;
  return n;
}
void menuStrF2F3(uint8_t* m, int id, int kind, int x, int per) {
  if (!(m[MR_DESC_DRAWN_VALUE_ID] & 0x80) && id == m[MR_DESC_DRAWN_ID]) return;       // 2F2F8 / 2BE44 BIT $0D78 / BMI; CMP $0D77 / BEQ
  m[MR_DESC_DRAWN_ID] = (uint8_t)id; m[MR_DESC_DRAWN_VALUE_ID] = 0;                    // STA $0D77 / STZ $0D78
  g_strN = 0; g_strRun = 1; g_strWait = 0; g_strKind = kind; g_strX = x; g_strPer = per;   // $0DC5, $0DC9; JSR C2/FA49
}

// C2/EAF9 -- the other menu sound path. It posts command $19 (not $18) and STZs the throttle first,
// so a success chime can never be swallowed by a blip that shares its frame.
void fieldMenuSfxCmd19(uint8_t* m, uint8_t id, const char* what) {
  g_mnSfxEvents++; g_mnSfxSeen = 1;
  if (!m) return;
  m[MR_SFX_THROTTLE] = 0;                                      // EAF9 STZ $0D76
  m[BR_SOUND_CMD] = 0x19; m[BR_SOUND_CMD + 1] = id; m[BR_SOUND_CMD + 2] = 0x80;
  CtPlainPost(m);
  g_mnSfxPosts++;
  if (getenv("CT_MENUSFX"))
    printf("menusfx-menu: %s -> cmd=19 id=%02X pan=80 posted (C2/EAF9, throttle cleared)\n", what, id);
}

// C2/E694, on both of the load screen's exits (a slot, New Game): `LDA #F3 / STA $1E00 / LDA $2990 / AND #08 /
// STA $1E01 / JSL $C7:0004` -- the driver's stereo/mono from the (just loaded or wiped) config.
void fieldLoaderStereo(uint8_t* m) {
  if (!m) return;
  m[BR_SOUND_CMD] = 0xF3; m[BR_SOUND_CMD + 1] = (uint8_t)(m[BR_CONFIG_ATB] & 0x08);
  CtPlainPost(m);
  if (getenv("CT_MENUSFX")) printf("menusfx-loader: stereo -> cmd=F3 param=%02X (C2/E694)\n", m[BR_CONFIG_ATB] & 0x08);
}

// The mode-3 open prelude: C2/8096, the five mailbox commands the shell posts before any screen appears (C2/80AA $70,
// 80B6 $18 id $FF, 80C9 $19, 80D2 $82, 80E5 $83; the table below). None goes through C2/EB03, so none is throttled or
// arms $0D76. The naming screen opens through the same `JSL $C2:8000`. disasm/notes/menu_sfx.md.
void menuPreludePosts(uint8_t* m) {
  const struct { uint8_t cmd, id, pan; int wid, wpan; } P[5] = {
    { 0x70, 0x00, 0x00, 1, 0 },   // C2/80AA-80B2   (STZ $1E01; no pan write)
    { 0x18, 0xFF, 0x80, 1, 1 },   // C2/80B6-80C5
    { 0x19, 0xFF, 0x80, 0, 0 },   // C2/80C9-80CE   (operands carried from the post above)
    { 0x82, 0x01, 0xFF, 1, 1 },   // C2/80D2-80E1
    { 0x83, 0x01, 0xFF, 0, 0 },   // C2/80E5-80EA   (operands carried)
  };
  for (int i = 0; i < 5; i++) {
    m[BR_SOUND_CMD] = P[i].cmd;
    if (P[i].wid)  m[BR_SOUND_CMD + 1] = P[i].id;
    if (P[i].wpan) m[BR_SOUND_CMD + 2] = P[i].pan;
    CtPlainPost(m);
    g_mnSfxPosts++; g_mnSfxEvents++; g_mnSfxSeen = 1;
  }
}
