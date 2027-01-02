// battle_boot.c - a fight's boot, in the ROM's order.
#include "battle_ram.h"
#include "romview.h"
#include <stdlib.h>
#include <string.h>
#include "field_ram.h"
#include "menu_ram.h"
#include "battle_core_priv.h"

// The loaders' pointers, CC/E97A-EA30 (the PC seats) and CC/EAC4-EB62 (each present enemy slot), X = cmb*3: the sheet
// $1C57,X, the assembly records $1C78,X, the pose windows $1C99,X, the dwells $1CBA,X and the window stride $966E,cmb
// / $A2C8,cmb, from E4:2000 / 2300 / 2600 / 2800 (a PC by $2980; an enemy by its record $29C4-$29CA and E4:F601 /
// F603). Staged here so the live gather C1/1C4A reads them from WRAM. battle_pose_staging.md.
static void battleLoaderPointers(uint8_t* s) {
  if (!gRom || gRomLen < ROM_EXIT_PTRS) return;
  #define E4W(a) (CtRomByte(gRom, gRomLen, (long)(ROM_BANK_E4) + (long)((a) & 0xFFFF)) | (CtRomByte(gRom, gRomLen, (long)(ROM_BANK_E4) + (long)(((a) + 1) & 0xFFFF)) << 8))
  for (int y = 0; y < 3; y++) {                                   // CE97E-EA2E
    int c = s[BR_PARTY_CHAR_ID + y], a2 = (c << 1) & 0xFF, x = (a2 + c) & 0xFF, y3 = y * 3;
    for (int k = 0; k < 3; k++) { s[BR_SHEET_PTR + y3 + k] = CtRomByte(gRom, gRomLen, (long)(ROM_BANK_E4) + (long)(0x2000 + x + k)); s[BR_ASSEMBLY_PTR + y3 + k] = CtRomByte(gRom, gRomLen, (long)(ROM_BANK_E4) + (long)(0x2300 + x + k)); }
    int pa = E4W(0x2600 + a2), pb = E4W(0x2800 + a2);
    s[BR_POSE_WINDOW_PTR + y3] = (uint8_t)pa; s[BR_POSE_WINDOW_PTR + 1 + y3] = (uint8_t)(pa >> 8); s[BR_POSE_WINDOW_PTR + 2 + y3] = 0xE4;
    s[BR_POSE_DWELL_PTR + y3] = (uint8_t)pb; s[BR_POSE_DWELL_PTR + 1 + y3] = (uint8_t)(pb >> 8); s[BR_POSE_DWELL_PTR + 2 + y3] = 0xE4;
    int nx = (((a2 >> 1) + 1) << 1) & 0xFF;                        // CE9EA-E9EE TXA / LSR / INC / ASL
    int st = ((E4W(0x2600 + nx) - pa) & 0xFFFF) >> 2;              // CEA07-EA10
    s[BR_POSE_STRIDE_LO + y] = (uint8_t)st; s[BR_POSE_STRIDE_HI + y] = (uint8_t)(st >> 8);
  }
  for (int i = 0; i < 8; i++) {                                   // CEA5B-EC26
    const uint8_t* r = s + BR_ENEMY_STAGE_REC + CtRomByte(gRom, 0x400000L, (long)(ROM_ENEMY_SLOT_X12 + i));
    if (r[6] & 0x80) continue;                                    // CEA62 LDA $29C5,X / BPL
    int y3 = i * 3;
    s[BR_SHEET_PTR + 11 + y3] = r[11]; s[BR_SHEET_PTR + 9 + y3] = r[9]; s[BR_SHEET_PTR + 10 + y3] = r[10];   // CEAC4-EACF
    int t = ((r[5] | (r[6] << 8)) * 10) & 0xFFFF;                 // CEAD2-EADF
    int pidx = CtRomByte(gRom, gRomLen, (long)(ROM_BANK_E4) + (long)((0xF603 + t) & 0xFFFF)), ridx = CtRomByte(gRom, gRomLen, (long)(ROM_BANK_E4) + (long)((0xF601 + t) & 0xFFFF));
    int rx = (ridx * 3) & 0xFFFF;                                  // CEAE9-EAF6
    s[BR_ASSEMBLY_PTR + 9 + y3] = CtRomByte(gRom, gRomLen, (long)(ROM_BANK_E4) + (long)((0x2300 + rx) & 0xFFFF)); s[BR_ASSEMBLY_PTR + 10 + y3] = CtRomByte(gRom, gRomLen, (long)(ROM_BANK_E4) + (long)((0x2301 + rx) & 0xFFFF));
    s[BR_ASSEMBLY_PTR + 11 + y3] = CtRomByte(gRom, gRomLen, (long)(ROM_BANK_E4) + (long)((0x2302 + rx) & 0xFFFF));
    int pa = E4W(0x2600 + pidx * 2), pb = E4W(0x2800 + pidx * 2);  // CEB0A-EB2A
    s[BR_POSE_WINDOW_PTR + 9 + y3] = (uint8_t)pa; s[BR_POSE_WINDOW_PTR + 10 + y3] = (uint8_t)(pa >> 8); s[BR_POSE_WINDOW_PTR + 11 + y3] = 0xE4;
    s[BR_POSE_DWELL_PTR + 9 + y3] = (uint8_t)pb; s[BR_POSE_DWELL_PTR + 10 + y3] = (uint8_t)(pb >> 8); s[BR_POSE_DWELL_PTR + 11 + y3] = 0xE4;
    int st = ((E4W(0x2600 + (pidx + 1) * 2) - pa) & 0xFFFF) >> 2; // CEB2D-EB60
    s[BR_POSE_STRIDE_LO + 3 + i] = (uint8_t)st; s[BR_POSE_STRIDE_HI + 3 + i] = (uint8_t)(st >> 8);
  }
  if (getenv("CT_BATTLE_TRACE")) {                               // the staged pointers, one combatant per field
    fprintf(stderr, "loaderptrs");
    for (int c = 0; c < 11; c++) {
      if (c < 3 ? (s[BR_PARTY_CHAR_ID + c] & 0x80) : (s[BR_ENEMY_STAGE_REC + CtRomByte(gRom, 0x400000L, (long)(ROM_ENEMY_SLOT_X12 + c - 3)) + 6] & 0x80)) continue;
      int y = c * 3;
      fprintf(stderr, " c%d=%02X%02X%02X/%02X%02X%02X/%02X%02X%02X/%02X%02X%02X/%02X%02X", c,
              s[BR_SHEET_PTR + 2 + y], s[BR_SHEET_PTR + 1 + y], s[BR_SHEET_PTR + y], s[BR_ASSEMBLY_PTR + 2 + y], s[BR_ASSEMBLY_PTR + 1 + y], s[BR_ASSEMBLY_PTR + y],
              s[BR_POSE_WINDOW_PTR + 2 + y], s[BR_POSE_WINDOW_PTR + 1 + y], s[BR_POSE_WINDOW_PTR + y], s[BR_POSE_DWELL_PTR + 2 + y], s[BR_POSE_DWELL_PTR + 1 + y], s[BR_POSE_DWELL_PTR + y], s[BR_POSE_STRIDE_HI + c], s[BR_POSE_STRIDE_LO + c]);
    }
    fprintf(stderr, CT_BATTLE_NL);
  }
  #undef E4W
}
// The boot wipe, CF/FB92-FB9C: 16-bit `STZ $2D00,X` from X = 7FEB down (X odd: $2D01..$ACEC; $2D00 is never touched)
// and `STZ $80,X` from X = 6A down, the DP scratch $80..$EB (host state here). It runs before any loader, so before
// stageAll. CT_BATTLE_WIPEAUDIT prints what a pre-battle seed carried in the range, before the wipe.
static void battleBootWipe(CtBattleHost* h) {
  uint8_t* s = h->mem;
  static int au = -1; if (au < 0) { const char* t = getenv("CT_BATTLE_WIPEAUDIT"); au = (t && *t) ? 1 : 0; }
  if (au) {
    int n = 0, a = 0x2D01, end = 0xACEC;
    fprintf(stderr, "wipeaudit f%d nonzero in $2D01..$ACEC before the wipe:", h->frames);
    while (a <= end) {
      if (!s[a]) { a++; continue; }
      int b = a; while (b + 1 <= end && s[b + 1]) b++;
      int allSame = 1; for (int k = a; k <= b; k++) if (s[k] != s[a]) { allSame = 0; break; }
      if (allSame) fprintf(stderr, " %04X-%04X=%02X", a, b, s[a]); else fprintf(stderr, " %04X-%04X=*", a, b);
      n++; a = b + 1;
      if (n >= 200) { fprintf(stderr, " ..."); break; }
    }
    fprintf(stderr, " (%d ranges)" CT_BATTLE_NL, n);
  }
  memset(s + BR_FX_SHEET_BUFFER + 1, 0, 0x7FEC);                                   // $2D01..$ACEC, as CF/FB92
}
// CD/0CF6-0D27: the arena's persistent PPU-setting shadows, restaged from the $2C58.. pairs the field handed over -- run by
// the boot and by the effect teardown CD/0453 (battleFxTeardown), which puts back what an effect load (CD/0EFD-0F9C) and
// its programs (op 9D, op 90 ...) changed.
void battleShadowStage(uint8_t* m) {
  m[BR_BGSC_SHADOW + 2] = m[BR_FIELD_BGSC + 2];                                           // CD/0CF6-0CF9
  m[BR_PPU_STAGE_TM] = m[BR_FIELD_TM]; m[BR_PPU_STAGE_TM + 1] = m[BR_FIELD_TM + 1];                    // CD/0CFC-0CFF (TM/TS)
  m[BR_PPU_STAGE_TM + 2] = m[BR_FIELD_TM + 2]; m[BR_PPU_STAGE_TM + 3] = m[BR_FIELD_TM + 3]; m[BR_PPU_STAGE_CGWSEL] = m[BR_FIELD_CGWSEL]; m[BR_PPU_STAGE_CGWSEL + 1] = m[BR_FIELD_CGWSEL + 1];
  m[BR_BGMODE] = m[BR_FIELD_BGMODE]; m[BR_MOSAIC] = m[BR_FIELD_MOSAIC]; m[BR_PPU_STAGE_CGWSEL + 2] = m[BR_FIELD_CGWSEL + 2]; m[BR_PPU_STAGE_CGWSEL + 3] = m[BR_FIELD_CGWSEL + 3];
  m[BR_PPU_STAGE_CGWSEL + 2] = 0xE0; m[BR_COLDATA_REQ] = 0xE0; m[BR_INIDISP] = 0x0F;              // CD/0D1A-0D24
}
// The boot's palette writes, in ROM order: the stager's CC/E6B7-E753 (C1/0023 `JSL CC/E2E4`: rows from $FF:9C68 /
// $FF:9C70 / $FF:9E0A, then E6EC the whole base page $2000 onto the live page $2200) and CC/ED87's CC/EF07-EF33. The
// boot reaches them only after the song's upload (CF/FB8E `JSL CD/0000`); through it the pages are the field's. A PC's
// row is the seat's, not a per-character table. battle_boot.md.
void battleBootPalettes(CtBattleHost* h) {
  // CC/E2FD-E309, the stager's head: `TDC / LDX #00FF / STA $1D00,X / DEX / BPL`. The field's page $1D00-$1DFF goes, the window
  // wave's switches $1DF9 / $1DFD with it, so the exit's tail builds the field's tables with one scroll a layer; C0/0914's MVN
  // brings the page back at the return. Three stretches, not one: the port has seated the combatants' feet ($1D0C-$1D16,
  // $1D23-$1D2D) already, at the entry. battle_boot.md, "The field's page under the fight".
  memset(h->mem + MR_FIELD_WINDOW_PAGE, 0, BR_FOOT_X - MR_FIELD_WINDOW_PAGE);
  memset(h->mem + BR_FOOT_X + 11, 0, BR_FOOT_Y - (BR_FOOT_X + 11));
  memset(h->mem + BR_FOOT_Y + 11, 0, MR_FIELD_WINDOW_PAGE + 0x100 - (BR_FOOT_Y + 11));
  { uint8_t* s = h->mem;
    if (gRom) {
      for (int k = 0; k < 8; k++) if ((long)(ROM_UI_COLOURS + k) < gRomLen) s[BR_CGRAM_BASE + 16 + k] = CtRomByte(gRom, 0x400000L, (long)(ROM_UI_COLOURS + k));
      for (int k = 0; k < 8; k++) if ((long)(0x3F9C70 + k) < gRomLen) s[BR_CGRAM_BASE + 24 + k] = CtRomByte(gRom, 0x400000L, (long)(0x3F9C70 + k));
      for (int k = 0; k < 6; k++) if ((long)(ROM_BATTLE_OBJPAL1_TAIL + k) < gRomLen) s[BR_CGRAM_BASE + 314 + k] = CtRomByte(gRom, 0x400000L, (long)(ROM_BATTLE_OBJPAL1_TAIL + k));
    }
    for (int k = 0x1FF; k >= 0; k--) s[BR_CGRAM_LIVE + k] = s[BR_CGRAM_BASE + k]; }
  // CC/E710-E753: per seat, `LDA $1C48,Y` (Y = seat*5, the equipped weapon FD/AF04 staged) / `LDA $CD6CEC,X` /
  // x6 / `LDA $D14B00,X / STA $23BA,Y` (Y = seat*32) for six bytes -- colours 13..15 of OBJ palette 5+seat, live page only.
  if (gRom)
    for (int seat = 0; seat < 3; seat++) {
      uint8_t* s = h->mem;
      long wi = ROM_WEAPON_COLOUR_INDEX + s[BR_PC_WEAPON + seat * 5];
      if (wi >= gRomLen) continue;
      long src = ROM_WEAPON_COLOURS + (long)CtRomByte(gRom, 0x400000L, (long)(wi)) * 6;
      for (int k = 0; k < 6; k++) if (src + k < gRomLen) s[BR_CGRAM_LIVE + 442 + seat * 32 + k] = CtRomByte(gRom, 0x400000L, (long)(src + k));
    }
  // CC/EE8C-EECB (the same JSL CC/ED87, before its palettes): the fight's common OBJ sheet into the wiped mirror --
  // sixteen 2bpp tiles `$D1:4C80` at $7E:2F00-$30FF, then `$D1:3900` x $800 at $7E:3100-$38FF. The boot NMI's step 3
  // (CC/E1B0, `$98CA`) ships $7E:2D00 x $0C00 to VRAM word $1800 (field_sprite.c fieldBootObjSheet). battle_boot.md.
  if (gRom && gRomLen > ROM_FXPAL3_TBL) {
    uint8_t* s = h->mem;
    for (int t = 0; t < 16; t++) {
      for (int k = 0; k < 16; k++) s[BR_POPUP_GLYPH_TILES + t * 32 + k] = CtRomByte(gRom, 0x400000L, (long)(ROM_POPUP_GLYPHS + t * 16 + k));
      memset(s + BR_POPUP_GLYPH_TILES + t * 32 + 16, 0, 16);
    }
    for (int x = 0; x < 0x800; x++) s[FR_BATTLE_OBJ_SHEET_MIRROR + 1024 + x] = CtRomByte(gRom, 0x400000L, (long)(ROM_STATUS_ICON_SHEET + x));
  }
  // CC/EF07-EF33, in the boot's JSL CC/ED87 (C1/0023, after CC/E2E4 above): `LDA $D14D80,X / STA $999F,X` for 16 bytes --
  // the damage digits' two 4-colour palettes, which ShowDamage's first visit (C1/5B03-5B1D) copies into OBJ rows 0 and 4
  // -- then `$D138F2 -> $235A` and `$D138FA -> $237A`, six bytes each: colours 13-15 of OBJ palettes 2 and 3, live page
  // only (they remain after the battle).
  if (gRom && gRomLen > ROM_FLASH_COLOURS) {
    uint8_t* s = h->mem;
    for (int x = 0; x < 16; x++) s[BR_DIGIT_PALETTE_STAGE + x] = CtRomByte(gRom, 0x400000L, (long)(ROM_POPUP_DIGIT_COLOURS + x));   // CC/EF07-EF14
    for (int x = 0; x < 6; x++) s[BR_CGRAM_LIVE + 346 + x] = CtRomByte(gRom, 0x400000L, (long)(ROM_OBJPAL2_TAIL + x));    // CC/EF16-EF23
    for (int x = 0; x < 6; x++) s[BR_CGRAM_LIVE + 378 + x] = CtRomByte(gRom, 0x400000L, (long)(ROM_OBJPAL3_TAIL + x));    // CC/EF25-EF32
  }
}
// The module's HDMA / window init at the field-to-battle transition, D1/F1DF-F3FA (with the bootstrap's CF/FB7D-FB8C
// before it). battle_boot.md.
static void battleBootHdmaInit(CtBattleHost* h) {
  // D1/F210-F29E, the module's HDMA/window init at the field-to-battle transition: the bytes the system-message box
  // reads, cleared of the field's leftovers -- `STZ $CCEA / STZ $CCEB / STX $CCEC` (16-bit), `STX $CD02`, `STZ $CD05`,
  // `STX $CD1D`, `LDA #FF / STA $CD06 / STA $CE16 / STA $CE17`. Its band bytes ($CA25, $CE0C..$CE19) are the
  // HUD band's own staging, elsewhere.
  { uint8_t* m = h->mem;
    m[BR_FX_PROGRAM_ENDED] = 0; m[BR_MSG_DWELL_COUNT] = 0; m[BR_MSG_WINDOW_PRESET] = 0; m[BR_MSG_DWELL_ON] = 0; m[BR_PAUSED] = 0; m[BR_PAUSE_KEY_LATCH] = 0;
    m[BR_MSG_DRAW_STATE] = 0; m[BR_MSG_LAST_ID] = 0xFF; m[BR_NAME_BOX_UP] = 0; m[BR_NAME_BOX_UP + 1] = 0;
    m[BR_BATTLE_FLAGS_BOOT_COPY] = m[BR_BATTLE_FLAGS];           // D1/F27F LDA $2989 / STA $CD27: bit 5, the demo, refuses Y's side and Start
    m[BR_PAUSE_LOCK] = 0xFF; m[BR_NAME_BOX_ID] = 0xFF;                             // D1/F28A-F28D: the same `LDA #FF` -- $CE17 is the name
                                                                    //   box's shown id (CD/02A5's dedup, battleNameBoxPost)
    // D1/F290 `LDA #08 / STA $CA25`: the preset base of the V-IRQ's service (D1/FE5E `LDA $CA25 / ADC $CA22 / ADC
    // $CCEC / JSL CE:EE6E`), which runs whenever `$CA24` is not zero -- and the init leaves `$CA24` alone (D1/F1F7 is
    // `STZ $CA23`), so the field's leftover there is a request on the boot's first IRQ. battle_boot.md.
    m[BR_HDMA_PRESET_BASE] = 0x08;                                               // (THE BOOT'S PRESET BASE)
    m[BR_EFFECT_LOCK] = 0; m[BR_EFFECT_LOCK_LATCH] = 0;                                   // D1/F295 STZ $CFFF, D1/F277 STZ $CE12 (the effect lock)
    m[BR_FX_PROG_ACTIVE] = 0; m[BR_SCROLL_REFILL_MODE] = 0;                                   // D1/F2BB (program slot 0 idle), D1/F253
    m[BR_FX_PPU_MASK] = 0xFF;                                               // D1/F2A9 (the colour-math mask of program ops 93/9B/9D/A0)
    // D1/F2A4-F2B8: `LDA #FF / STA $CA1D / STA $CD46 / STZ $CA1E / STZ $CA20 / STZ $CA26 / STZ $5D9B`. $CA1E is the HUD
    // band animator's mode (CD/05B5): a seed taken after an earlier fight carries that fight's close, and without this
    // clear the animator would run close steps instead of the open arm (`$CA1E == 0`).
    m[BR_HDMAEN_VALUE] = 0xFF; m[BR_HUD_BAND_MODE] = 0; m[BR_FRAME_WAIT_FLAG] = 0; m[BR_VRAM_POST_REQ] = 0; m[BR_FX_PROGRAM_RUNNING] = 0; }
  // D1/F2C2-F37A, the same routine's HDMA data blocks -- the bytes the nine preset tables point channels 4/5/7 at: the
  // stores below, in ROM order (`$2A21` bit 0 gates `LDA #FD / STA $CD46`). D1/F2D5 `JSR D1/EA01` and D1/F2DD's
  // objslot pass: below. battle_boot.md.
  { uint8_t* m = h->mem;
    #define W16(a, v) do { m[(a)] = (uint8_t)(v); m[(a) + 1] = (uint8_t)((v) >> 8); } while (0)
    for (int k = 0; k < 4; k++) m[BR_BAND_MAP_BASES + k] = 0x78;
    m[BR_WINDOW_REG_STAGE + 2] = 0; m[BR_WINDOW_REG_STAGE + 3] = 0; m[BR_WINDOW_REG_STAGE + 4] = 0;
    #define REC_X(at, x) W16(BR_SCROLL_X(at, 0), x)
    #define REC_Y(at, y) W16(BR_SCROLL_Y(at, 0), y)
    REC_X(BR_BAND_TOP_BG1_SCROLL, 0); REC_X(BR_BAND_BOTTOM_BG1_SCROLL, 0); REC_X(BR_BAND_BG2_SCROLL, 0); REC_X(BR_BAND_TOP_TEXT_SCROLL_REC, 0);
    REC_X(BR_MSG_BELOW_BG1_SCROLL, 0); REC_X(BR_MSG_ABOVE_BG1_SCROLL, 0); REC_X(BR_MSG_BG2_SCROLL, 0); REC_X(BR_MSG_BELOW_TEXT_SCROLL, 0); REC_X(BR_MSG_ABOVE_TEXT_SCROLL, 0);
    for (int a = BR_WINDOW_TOP; a < BR_WINDOW_TOP + 4 * 4; a += 2) W16(a, 0xFF00);   // four window records, each closed
    m[BR_WINDOW_REG_STAGE] = 0; m[BR_WINDOW_REG_STAGE + 1] = 0;
    if (m[BR_BATTLE_FLAGS_3] & 1) m[BR_FX_PPU_MASK] = 0xFD;
    m[BR_BAND_BGMODE] = 0x09; m[BR_BAND_BGMODE + 1] = 0x00;
    REC_Y(BR_BAND_TOP_BG1_SCROLL, 0x0077); REC_Y(BR_BAND_BG2_SCROLL, 0x0077); REC_Y(BR_BAND_BOTTOM_BG1_SCROLL, 0xFFDF);
    REC_Y(BR_MSG_BELOW_BG1_SCROLL, 0xFF27); REC_Y(BR_MSG_ABOVE_BG1_SCROLL, 0x00D7); REC_Y(BR_MSG_BG2_SCROLL, 0x00D7);
    REC_Y(BR_MSG_BELOW_TEXT_SCROLL, 0x000D); REC_Y(BR_MSG_ABOVE_TEXT_SCROLL, 0x00BD);
    #undef REC_X
    #undef REC_Y
    for (int k = 0; k < 4; k++) m[BR_BAND_LAYERS + k] = 0x05;
    // The per-line scroll buffers HDMA channels 1-3 read: C0/06CE-0712 copies the six scroll counters $1D87..$1D91 to
    // $2C70..$2C7B (and to $2C5A-$2C65); CD/0CC2-0CF0 fills the arena lines' $BC89/$BC8B, $BD09/$BD0B, $BD89/$BD8B
    // from them; D1/F388-F3C2 the HUD band's BG3 lines ($BEAB/$BEAD, $BF6B/$BF6D). CD/0CA1-0CBF: channel 0's map bases
    // `$BC85 := $2C56`, `$BC86 := $2C57`, `$BC88 := $2C59` (`$2A21` bit 0 clears $BC86's bit 0). battle_boot.md.
    for (int k = 0; k < 12; k++) { m[BR_BATTLE_SCROLL + k] = m[BR_FIELD_SCROLL_COUNTERS + k]; m[BR_FIELD_SCROLL_ENTRY_COPY + k] = m[BR_FIELD_SCROLL_COUNTERS + k]; }
    m[BR_BGSC_SHADOW] = m[BR_FIELD_BGSC]; m[BR_BGSC_SHADOW + 1] = m[BR_FIELD_BGSC + 1]; m[BR_BGSC_SHADOW + 3] = m[BR_FIELD_BGSC + 3];
    if (m[BR_BATTLE_FLAGS_3] & 1) m[BR_BGSC_SHADOW + 1] &= 0xFE;
    for (int X = 0; X < 0x80; X += 4)
      for (int k = 0; k < 4; k++) { m[BR_ARENA_BG1_SCROLL_REC + X + k] = m[BR_BATTLE_SCROLL + k]; m[BR_ARENA_BG2_SCROLL_REC + X + k] = m[BR_BATTLE_SCROLL + 4 + k]; m[BR_ARENA_BG3_SCROLL_REC + X + k] = m[BR_BATTLE_SCROLL + 8 + k]; }
    memcpy(gArenaFillWords, m + BR_BATTLE_SCROLL, sizeof gArenaFillWords); gArenaFillMem = m;   // (the staging is the records' first fill)
    { int n53 = 0x13, v = 0xFFFC;
      for (int line = 0; line < 48; line++) {
        W16(BR_SCROLL_X(BR_BAND_TOP_TEXT_SCROLL_REC, line), 0); W16(BR_SCROLL_X(BR_BAND_BOTTOM_TEXT_SCROLL_REC, line), 0);
        W16(BR_SCROLL_Y(BR_BAND_TOP_TEXT_SCROLL_REC, line), v); W16(BR_SCROLL_Y(BR_BAND_BOTTOM_TEXT_SCROLL_REC, line), (v - 0x98) & 0xFFFF);
        if (--n53 == 0) { v = (v + 4) & 0xFFFF; n53 = 0x0C; }
      } }
    #undef W16
    memset(h->fxBg3Map, 0, sizeof h->fxBg3Map); memset(h->fxBg3Chr, 0, sizeof h->fxBg3Chr);
    memset(h->fxWinSel, 0, sizeof h->fxWinSel); h->fxWinTbl = BR_HDMA_WINDOW_TABLE_EVEN; gBattleTailHdma = 0; }
  // ...and the same routine's HDMA staging: D1/F1DF `$CCA1 / $CA21 / $CA22 := $EC & 01` (the band layout), D1/F1F1
  // `STZ $CA17`, D1/F3C4 both window buffers `$C161,X / $C4E1,X := 00FF` (X < $380), D1/F3D8 `STZ $BB05,X` (X < $180),
  // D1/F3E2 `$CCEE,X := $2030,X` (X < $10: CGRAM words 24-31), D1/F3F4 `LDA #08 / JSL CE:EE6E`, the boot preset.
  // battle_boot.md.
  { uint8_t* m = h->mem;
    // CF/FB7D-FB8C, the bootstrap right before its `JSL CD/0000`: `STZ $9E / $9F / $A0 / $98CA`, then `LDA $2989 / AND #02 /
    // LSR A / STA $EC` -- the band layout this staging copies below comes from the battle's flags byte ($2989 bit 1 puts
    // the strip at the bottom).
    m[BR_FRAME_WAIT_PENDING] = m[0x009F] = m[BR_STRIP_TEXT_POST_REQ] = 0; m[BR_BOOT_UPLOAD_STEP] = 0;
    m[BR_BAND_SIDE_REQ] = (uint8_t)((m[BR_BATTLE_FLAGS] & 0x02) >> 1);
    m[BR_HUD_SIDE_BOOT] = m[BR_HUD_SIDE_WANTED] = m[BR_HUD_SIDE_INSTALLED] = (uint8_t)(m[BR_BAND_SIDE_REQ] & 1);
    m[BR_FX_BLOCK_UPLOAD_REQ] = 0;
    // D1/F1EE-F244, the same run's effect-machine clears: the bytes zeroed below ($7C/$7D: the NMI counter CD/0AEE and
    // the window buffers' parity count from here). The band's and the NMI's own bytes of the run ($7E $7F $CA25
    // $CE0A..$CE19) are not taken: the port's band keeps its own staging. battle_boot.md.
    m[BR_FX_BLOCK_UPLOAD_QUADRANT] = 0; m[BR_HUD_SIDE_KEY_LATCH] = 0; m[BR_SFX_STAGED] = 0; m[BR_SHAKE_X_ON] = 0; m[BR_FX_FREEZE_REQ] = 0; m[BR_FX_OAM_CLEAR_OFF] = 0; m[BR_SHAKE_Y_ON] = 0; m[BR_SHAKE_LAYER_MASK] = 0;
    memset(m + BR_SHAKE_OFFSET, 0, 12);
    m[BR_FX_LINE_WAIT_OFF] = 0; m[BR_PAL_RECORD_COMMIT] = 0; m[BR_FX_TEARDOWN_SHORT] = 0; m[BR_ARENA_KIND] = m[BR_ARENA_CGRAM_FIRST] = 0; m[0xCD0A] = m[0xCD0B] = 0;
    memset(m + BR_BG1_EXTRA_SCROLL, 0, 4);
    m[BR_FX_SHEETS_LOADED] = 0; m[BR_SHEET_UPLOAD_BUSY] = 0; m[BR_NAME_BOX_UP] = m[BR_NAME_BOX_UP + 1] = 0; m[BR_BOOT_NMI_STEPS_ON] = 0; m[BR_SCROLL_REFILL_MODE] = 0; m[BR_NMI_FRAME_COUNT] = m[BR_NMI_FRAME_COUNT + 1] = 0;   // D1/F242-F256
                                                                   // ($CA92, D1/F250: CD/06B4's variant)
    m[BR_BG_SWAP_REQ] = m[BR_BG_SWAP_ID] = 0; m[BR_LASTFORM_BG2_STEP] = m[BR_LASTFORM_BG2_STILL] = 0; m[BR_FX_REC_TIMEOUT] = 0; m[BR_BG_SWAP_BUSY] = 0;
    m[BR_LASTFORM_FADE_ON] = m[BR_LASTFORM_STAGE_TARGET] = m[BR_LASTFORM_FADE_STEPS] = 0; m[BR_LASTFORM_STAGE_FORCE] = 0; m[BR_FX_OP_F6_RELEASE] = 0; m[BR_LASTFORM_STAGE] = 0x08;   // D1/F262-F271 (X = 0), D1/F27A-F27F `LDA #08 / STA $CE0C`
    { long rl2 = 0; const uint8_t* rom2 = CtBattleRom(&rl2); int y = 0;       // D1/F2D5 JSR D1/EA01: `$CDC9` = the first of
      if (rom2) { int w0 = CtRomByte(rom2, 0x400000L, ROM_LASTFORM_COLOURS) | (CtRomByte(rom2, 0x400000L, 0x10FBE3L) << 8);   // the 14
        for (y = 0; y < 14; y++) if ((m[BR_CGRAM_BASE + 162 + y * 2] | (m[BR_CGRAM_BASE + 163 + y * 2] << 8)) == w0) break;   // words at $20A2 equal to
        if (y == 14) y = 0; }                                                 // D0:FBE2's first, 0 with none
      m[BR_LASTFORM_ROW_PHASE] = (uint8_t)y; m[BR_LASTFORM_FRAME_MASK] = 0x07; }                             // D1/F2D8-F2DA
    // D1/F2DD-F2F6, the objslot pass: unless `$2A21` bit 1, each of the first eight palette-effect records whose range
    // starts in the OBJ palettes (`LDA $0521,X / BPL`) is switched off (`STZ $0520,X`); the BG records go on.
    // battle_boot.md.
    if (!(m[BR_BATTLE_FLAGS_3] & 0x02))
      for (int x = 0; x < 0x60; x += 0x0C) if (m[BR_OBJSLOT_REC + 1 + x] & 0x80) m[BR_OBJSLOT_REC + x] = 0;
    for (int x = 0; x < 0x380; x += 2) { m[BR_FX_LINE_BUFFER_A + x] = 0xFF; m[BR_FX_LINE_BUFFER_A + 1 + x] = 0x00; m[BR_FX_LINE_BUFFER_B + x] = 0xFF; m[BR_FX_LINE_BUFFER_B + 1 + x] = 0x00; }
    battleFxSidesForgetAll();
    memset(m + BR_COLRAMP_REC, 0, 0x180);
    memcpy(m + BR_CGRAM_24_31_SAVED, m + BR_CGRAM_BASE + 24 * 2, 0x10);
    battleHdmaPreset(m, 8);
    battleHudBandRamps(m); }                                       // D1/F3FA JSL D1/F83D
}

// CF/FBB8-FBE1: the feature gate `$A0A6` and what it stages.
static void battleBootFeatureGate(CtBattleHost* h) {
  // CF/FBB8-FBE1, between the wipe and the loaders' `JML C1/8000`: `$A0A6 := $7F00BA & 01` (the feature gate); when
  // set, `$A09B,seat := $7F00B4[$2980,seat & 07]` (no presence test: an empty seat reads Crono's) and `$A0A7 :=
  // ($7F00BA & 02) ^ 02`. Its readers and writers, and what is not located: battle_pc_pose_ladder.md.
  { const uint8_t* g7f = h->glb; uint8_t* s = h->mem;             // the $7F plane (hh.glb = w + 0x10000)
    s[BR_EQUIP_STOLEN_GATE] = g7f ? (g7f[0xBA] & 0x01) : 0;
    if (s[BR_EQUIP_STOLEN_GATE]) {
      for (int seat = 2; seat >= 0; seat--) s[BR_EQUIP_STOLEN + seat] = g7f[0xB4 + (s[BR_PARTY_CHAR_ID + seat] & 7)];
      s[BR_CMD_VETO_FLAGS] = (uint8_t)((g7f[0xBA] & 0x02) ^ 0x02);
    } }
}

// The CT_BATTLE_* test hooks on the staged blocks. Inert with none set.
static void battleBootTestHooks(CtBattleHost* h) {
  // Test hook CT_BATTLE_CRONOHP=<n>: Crono's staged battle curHP ($5E30) := n, to exercise the PC-death path
  // (battle_end.md T3) headless. Inert unset.
  { const char* e = getenv("CT_BATTLE_CRONOHP");
    if (e && *e) { int hp = atoi(e); h->mem[BR_CUR_HP] = (uint8_t)hp; h->mem[BR_CUR_HP + 1] = (uint8_t)(hp >> 8); } }
  // Test hook CT_BATTLE_PCHP=<n>: every present PC's staged curHP (block+0x03) := n (a party wipe for the C0/02A0
  // game-over path). Inert unset.
  { const char* e = getenv("CT_BATTLE_PCHP");
    if (e && *e) { int hp = atoi(e);
      for (int seat = 0; seat < 3; seat++) if (!(h->mem[BR_PARTY_CHAR_ID + seat] & 0x80)) {
        h->mem[kPcBlock[seat] + 3] = (uint8_t)hp; h->mem[kPcBlock[seat] + 4] = (uint8_t)(hp >> 8); } } }
  // Test hook CT_BATTLE_CRITRATE=<n>: every PC's crit rate (staged block+0x45) := n (battle_crit.md): 255 -> every PC
  // physical crits, 0 -> never (the crit stream is independent of the $26 damage stream). Inert unset.
  { const char* e = getenv("CT_BATTLE_CRITRATE");
    if (e && *e) { uint8_t r = (uint8_t)atoi(e);
      for (int seat = 0; seat < 3; seat++) if (!(h->mem[BR_PARTY_CHAR_ID + seat] & 0x80)) h->mem[kPcBlock[seat] + 0x45] = r; } }
  // Test hook CT_BATTLE_ENEMYEVADE=<n>: every alive enemy's evade (staged block+0x3B) := n, to exercise the physical
  // miss path (battle_miss_evade.md sec. 1, C1/DC64); applied after staging. Inert unset.
  { const char* e = getenv("CT_BATTLE_ENEMYEVADE");
    if (e && *e) { uint8_t ev = (uint8_t)atoi(e);
      for (int slot = 0; slot < 8; slot++) if (h->mem[BR_ENEMY_ALIVE_ID + slot] != 0xFF) h->mem[ENEMY_BLOCK(slot) + 0x3B] = ev; } }
  // Test hook CT_BATTLE_FORCELVL=1: every present PC's staged block := level 10, next-XP 5, so a normal fight forces a
  // level-up (battle_victory_rewards.md). Inert unset.
  { const char* e = getenv("CT_BATTLE_FORCELVL");
    if (e && *e) for (int seat = 0; seat < 3; seat++) if (!(h->mem[BR_PARTY_CHAR_ID + seat] & 0x80)) {
      uint16_t b = kPcBlock[seat]; h->mem[b + 0x12] = 10; h->mem[b + 0x2B] = 5; h->mem[b + 0x2C] = 0; } }
  // Test hook CT_BATTLE_FORCETECH=1: every present PC's staged block+0x2D (TP to next tech) := 2, so a normal fight
  // forces a tech learn (battle_tech_learn.md part 3). Inert unset.
  { const char* e = getenv("CT_BATTLE_FORCETECH");
    if (e && *e) for (int seat = 0; seat < 3; seat++) if (!(h->mem[BR_PARTY_CHAR_ID + seat] & 0x80)) {
      uint16_t b = kPcBlock[seat]; h->mem[b + 0x2D] = 2; h->mem[b + 0x2E] = 0; } }
}

// The host's per-battle state: counters, the action window, rewards, the schedule, the Tech submenu.
static void battleBootHostReset(CtBattleHost* h) {
  h->frames = 0; h->pcAttacks = 0; h->enemyAttacks = 0; h->pcMisses = 0; h->missReported = 0; h->missPopupSpawned = 0; h->endReason = 0;
  h->aiTurnMsg = 0; h->nameBoxT = -1;                           // no name box in flight (CD/0295)
  h->sysMsgOpenT = 0; h->fleeTriggered = 0; h->fleeHeldPrev = 0; h->fleeMaskPrev = 0; h->demoMaskPrev = 0; h->resetReq = 0; h->padF8Prev = 0;   // the run-away counter's host-side scratch (its bytes are WRAM)
  battleOamReset(h);                                             // (another fight: no mirror of it composed or shipped yet)
  h->fleeStage = 0; h->fleeT = 0; h->fleeExitT = 0; h->actEndByScript = 0; h->actEndRel = 0; h->actScriptEnd = 0; h->actEndHold = 0; h->actCloseWiped = 0; h->actOpenWiped = 0; h->exitDemo = 0; h->exitCd0c = 0;
  h->fxTeardownT = 0; h->fxTeardownLong = 0; h->fxTeardownRuns = 0;
  for (int k = 0; k < 16; k++) { h->palK[k] = -1; h->palKind[k] = 0; }   // the live CGRAM page = the base page
  h->iterPh = -1; h->iterHead = 0; h->navDir = 0; h->navRepeat = 0;   // no iteration yet; nav state
  h->mashaRelease = 0;                                                 // MASHA alternate press/release toggle
  h->holdBtnPrev = 0; h->menuPassHold = 0; h->pcThinkDelay = 0; h->dispOpenPend = 0;         // the pad latch's CT_HOLDBTN history; no action tail
  h->fxStageAct = -1; h->fxStageNext = 0;                                                    // no action's staging under way
  // Action feedback reset (battle_actionfx.md item 1): no window open, no live popups/flash/pose/knock.
  h->actActive = 0; h->actAttacker = -1; h->actTarget = -1; h->actValue = 0; h->actStart = 0; h->actApplied = 0;
  h->actTgtN = 1; h->actTgtList[0] = -1; h->actTgtVal[0] = 0;  // battle_multitarget.md: single-target until a dispatch expands it
  h->actSpan = 0; h->actIsTech = 0; h->popupSpawned = 0;      // per-attack span + late-popup one-shot (set at each dispatch)
  h->actCrit = 0;                                             // no crit
  h->actMiss = 0;                                             // battle_miss_evade.md: no miss pending at reset
  h->mem[BR_CRIT_RNG_INDEX] = h->mem[BR_RNG_CURSOR_KEPT];                             // crit RNG stream index: C1/800F `STA $B3E6`, the same
                                                               //   $29AD load as $26 -- see battleCombatStart
  h->rewXp = 0; h->rewGp = 0; h->rewTp = 0; h->rewDropN = 0;   // battle_results_window.md: no rewards accumulated yet
  h->dropPendN = 0; h->charmPendN = 0;                        // battle_drop_charm.md: no drop candidates pending
  for (int i = 0; i < 8; i++) h->charmTaken[i] = 0;          //   no enemy charmed yet (the $AE5A bit7/bit6 image)
  h->rewLevels[0] = h->rewLevels[1] = h->rewLevels[2] = 0;    // battle_victory_rewards.md: no level-ups yet
  h->resultN = 0; h->resultLine = -1; h->resultPhase = -1; h->resultPhaseT = 0;   // (no victory results sequence)
  h->schedN = 0;                                             // battle_confirm_queue.md sec. C.1: no committed-but-unanimated PC actions
  h->schedDispatchDelay = 0;                                 // the dispatch latency counter (CT_BATTLE_DISPATCH_LAT)
  for (int si = 0; si < 3; si++) { h->schedAtk[si] = -1; h->schedTgtSlot[si] = -1; h->schedTech[si] = 0;
                                   h->schedItem[si] = 0; h->schedItemTgt[si] = -1; h->schedVoid[si] = 0; }  // turn latch + the item FIFO
  // battle_tech_slice.md: no Tech submenu open, no tech list built, no pending/dispatching tech (reset per battle).
  h->techOpen = 0; h->techSel = 0; h->techListN = 0; h->pendTechId = 0; h->actTechId = 0;
  for (int ti = 0; ti < 8; ti++) h->techListId[ti] = 0;
}

// The menus' boot state: the item list `$1580`, the cursor-memory switches, the tech records, the top box.
static void battleBootMenuState(CtBattleHost* h) {
  // Stage the battle item list $1580 from the field inventory $2400/$2500 once at battle entry (FD/B01C;
  // battle_item_slice.md sec. 2.0), then reset the submenu state. It is a filtered copy: the field inventory stays
  // untouched all fight, and the consume DEC changes $1580 (sec. 2.5), so it is not rebuilt when the submenu opens.
  h->itemOpen = 0; h->pendItemId = 0; h->pendItemSlot = -1; h->actItemId = 0; h->actItemMp = 0; h->actItemMpAmt = 0;
  h->itemTgtSel = 0;
  battleItemBuildList(h);                                      // $1580 <- filter($2400/$2500)
  // CC/E39C-E3A9: the two cursor-memory switches of the Config ($2991): `$A0D4 := $2991 & 40` (the command row, read by
  // the X shortcut C1/118F, the L/R copy C1/1202 and the confirm C1/16B7) and `$A0D5 := $2991 & 80` (the Tech and Item
  // lists: the boot's CE8D2 loop below, the confirm's C1/163B and C1/169D).
  h->mem[BR_CMD_CURSOR_MEMORY] = h->mem[BR_CONFIG_CURSOR_MEMORY] & 0x40;
  h->mem[BR_LIST_CURSOR_MEMORY] = h->mem[BR_CONFIG_CURSOR_MEMORY] & 0x80;
  // C1/FB5D + CC/E755: every seat's tech records (singles, duals, the triple) and the display lists, once at the
  // boot, after stageAll's $AEFF / $B1BE / $B3BA (disasm/notes/battle_dual_triple_techs.md sec. 1-2).
  battleTechBootRecords(h);
  // The top box's boot bytes (battle_top_message_box.md sec. 2.1/2.3): `$A0DB := $2990 & 80` (CC/E3AC-E3B1, the
  // "Skill/Item Info." option), $9F34 = the seats wearing a SightScope (A4) or a Relic (B8) (CC/F034-F055, after FD/B0F8's
  // STZ), and $9F29,Y for an enemy = `(block +0x1A & 02) ^ 02` (FD/B0FB-B10C).
  { uint8_t* bm = h->mem;
    bm[BR_CONFIG_SKILL_INFO] = bm[BR_CONFIG_ATB] & 0x80;
    bm[BR_SCOPE_WEARERS] = 0;
    for (int seat = 0; seat < 3; seat++) { int a = bm[BR_COMBATANT_BLOCK + 42 + seat * 0x80]; if (a == 0xA4 || a == 0xB8) bm[BR_SCOPE_WEARERS]++; }
    for (int k = 0; k < 8; k++) bm[BR_ENEMY_HP_READABLE + k] = (uint8_t)((bm[battleBlock(3 + k) + 0x1A] & 0x02) ^ 0x02); }
}

// The schedulers' and the AI interpreter's boot state (FD/B78E, C1/80D8, FD/A989, FD/B7DB).
static void battleBootAiState(CtBattleHost* h) {
  h->mem[BR_ACTION_ACTIVE] = 0;                                          // clear the $A013 action freeze (per-battle reset)
  h->pcEntranceArmed = 0; h->pcBandPrev = 0;                    // the entrance ladder is a per-battle one-shot
  BT_SCHEDA4(h) = 0; h->schedWalk = 0; h->mem[BR_GROUP_UPLOAD_REQ] = 0;         // the $A4 group scheduler (per-battle)
  h->mem[BR_ANIM_SELECTOR] = 0; h->mem[BR_ACTION_ID] = 0;                     // the anim selector; $AE93 is driven by the AI
                                                               //   interpreter's own actions (T1.C)
  h->mem[BR_ENEMY_TURN_OP] = 0; h->mem[BR_ENEMY_TURN_P1] = 0; h->mem[BR_ENEMY_TURN_P2] = 0;  // AI-decoded action op/p1/p2 (T1.D cross-check)
  // FD/B78E-B799 `LDA #FF / STA $AECC,X / STA $AED8,X` for X < $0B: the resolved-target list and the eleven bytes after
  // it. `$AED8` is the literal path's replay (C1/AC24 `LDA $AED8 / STA $AECC`; its one writer in the fight is C1/AF13):
  // FF, no target, until a resolution has stored one. C1/80D8-80E2 `LDA #FF / STA $B242,X` for X < 8 closes the boot's
  // shuffles: every slot's re-eval mark.
  for (int x = 0; x < 0x0B; x++) { h->mem[BR_TARGET_LIST + x] = 0xFF; h->mem[BR_AI_COND_TARGET_SAVED + x] = 0xFF; }
  for (int x = 0; x < 8; x++) h->mem[BR_AI_REEVAL_MARK + x] = 0xFF;
  for (int ai = 0; ai < 8; ai++) {                             // bank-CC AI interpreter state (T1 + P2.A)
    // the action pointer (battleAiTurn): FD:A989 clears $B1D4/$B1E4/$B2B6 and FD:B7DB fills $B26B with FF (no
    // section chosen -- the boot eval's first choice is then always "another section"); $B16E is the boot
    // shuffle's taken-marker (C1/80BC), all FF once the shuffle has drawn the eight
    h->mem[BR_AI_TURN_ENTRY + 2 * ai] = 0; h->mem[BR_AI_TURN_ENTRY + 1 + 2 * ai] = 0;
    h->mem[BR_AI_COMMITTED_ENTRY + 2 * ai] = 0; h->mem[BR_AI_COMMITTED_ENTRY + 1 + 2 * ai] = 0;
    h->mem[BR_AI_EVALUATED + ai] = 0; h->mem[BR_AI_SECTION + ai] = 0xFF; h->mem[BR_AI_STORED_TARGET + ai] = 0xFF;
    h->enCounterDelay[ai] = 0;                                // battle_counter_gating.md: no reactive counter armed
    h->enCounterBy[ai] = 0; h->enCounterK[ai] = 0; h->enCounterWait[ai] = 0;
    h->ctrPendSlot = -1; h->actCounter = 0; h->ctrMsgHold = 0; h->ctrDecodeF = -1;
    h->enThinkDelay[ai] = 0;                                   // battle_pacing_v2.md fix B: no think handshake pending
    h->enMsgHold[ai] = 0;                                      // no turn held by its message box (CD/0295)
    h->enGoneHold[ai] = 0;
    for (int bi = 0; bi < 2; bi++) for (int se = 0; se < 4; se++) h->aiCursor[ai][bi][se] = 0;
  }
  h->aiTurnHdr = 0; h->mvPendHdr = 0; h->mvPendAee3 = 0; h->msgHoldEndF = -1;
}

// No attack window published, no route armed, nothing flashing or hopping.
static void battleBootAttackFxReset(CtBattleHost* h) {
  h->fxAtkPal = -1; h->fxAtkPose = -1; h->fxAtkDX = 0; h->fxAtkDY = 0; h->fxEnemyRearup = 0;
  h->fxAtkWin = -1; h->fxAtkEnt = 0;                           // battle_pc_attack_sequencing.md: no window published
  h->pcAtkAnchored = 0; h->pcAtkArrRel = -1; h->pcAtkRetEndRel = -1;   // no PC route armed (the arrival anchor)
  h->pcAtkRunCur = -1; h->pcAtkRunDwell = 0; h->pcAtkRetHold = 0; h->pcAtkSnapHold = 0;
  h->flashTarget = -1; h->fxFlashPal = -1; h->flashLeft = 0;
  h->ascOwnsFlash = 0;
  for (int k = 0; k < 11; k++) { h->ascHopY[k] = 0; h->ascShadow[k] = 0; }   // $A4AF / $A5D8: nothing hops or casts a shadow at boot
  gPcTileHeld[0] = gPcTileHeld[1] = gPcTileHeld[2] = -1;        // (every seat's tiles are its published pose's)
  gTypeStepDue = 0; gTdSkipStep = 0; gTdExtraStep = 0; gOpenStepF = -1;
}

// The combatants' OBJ palette bytes `$9888` / `$993C` and the enemies' cell-layout type `$967C` (CC/E6F8, CC/EA5B-EAAB).
static void battleBootObjPalettes(CtBattleHost* h) {
  // $9888/$993C boot fill (battle_hurt_flash_sync.md sec. 1.1, sec. A4). PCs: CC/E6F8 `LDA #0A / STA $9888 / STA $993C
  // / INC A / INC A / STA $9889 / ... / STA $988A` -- seat-indexed and unconditional: 0x0A/0x0C/0x0E whoever has the
  // seat. The boot's palettes around it (CC/E6B7-E753, CC/EF07-EF33) are battleBootPalettes, after the song's upload,
  // not here.
  for (int i = 0; i < 3; i++) { BT_OBJPALDEF(h, i) = (uint8_t)(0x0A + 2 * i); BT_OBJPAL(h, i) = BT_OBJPALDEF(h, i);
                                h->objPalCmp[i] = h->objPalShown[i] = BT_OBJPAL(h, i); }
  h->shadowAttrCmp = h->shadowAttrShown = (uint8_t)(h->mem[BR_OBJ_PRIORITY_BASE] | h->mem[BR_OAM_PALETTE_BITS]);
  // Enemies: CC/EA5B `LDX $80 / LDA $CCF939,X / TAX` (the block table = i*12 from $29BF, which is exactly
  // this port's ENEMY_BLOCK stride), CC/EA62 `LDA $29C5,X / BPL` (bit7 set => slot absent, CC/EC26),
  // CC/EA6A `LDA $80 / ADC #03 / TAY` (slot = i+3), CC/EAAB `LDA $29C7,X / ASL A / STA $9888,Y / STA $993C,Y`.
  { const uint8_t* bm = h->mem;
    for (int i = 0; i < 8; i++) {
      const uint8_t* r = bm + BR_ENEMY_STAGE_REC + i * 12;                    // the staged slot record (same table as :616)
      int absent = (r[6] & 0x80) != 0;                            // $29C5,X bit7 -> CC/EA66 BMI, slot skipped
      BT_OBJPALDEF(h, 3 + i) = absent ? 0xFF : (uint8_t)(r[8] << 1); // $29C7,X (= rec+8) ASL A
      BT_OBJPAL(h, 3 + i)    = absent ? 0x00 : BT_OBJPALDEF(h, 3 + i);  // $9888 FF / $993C 00 on an absent slot
      h->objPalCmp[3 + i] = h->objPalShown[3 + i] = BT_OBJPAL(h, 3 + i);
      // ...and CC/EA70 `LDA $29C6,X / AND #07 / STA $967C,Y`: the cell-layout type, published once here and kept,
      // because the end-of-battle survivor pass (C1/B3E3 `LDA $29C6,Y / AND #40 / ORA #40 / STA $29C6,Y`) leaves
      // `$29C6,X & 7` = 0. Absent slots are skipped (CC/EA66 `BMI ->CC/EC26`).
      if (!absent) h->mem[BR_CELL_LAYOUT + 3 + i] = (uint8_t)(r[7] & 7);
    } }
}

// No hurt pose, no end sequence, no demo pass, no timer handler's action, no ladder, no popup, no corpse.
static void battleBootOutcomeReset(CtBattleHost* h) {
  h->fxKnockTarget = -1;                                        // no combatant struck (idle)
  h->hurtPoseLeft = 0; h->hurtPoseTgt = -1; h->critAnim = 0;   // battle_anim_polish2.md items 1/4: no hurt pose / no crit anim
  h->victoryHold = 0; h->handoffLeft = 0; h->endTeardownDone = 0;   // victory timer + field-handoff (not entered)
  h->rewardsApplied = 0; h->moduleTailDone = 0; h->fbe5St = 0;    // the module's end tails not run yet
  h->defeatT = 0;                                                   // no defeat sequence
  h->demoPass = 0;                                                   // no demo pass (C1/8461 -> C1/B725) in flight
  h->demoOpenAt = h->demoDispatchAt = -1;                            // ...and no synchronous C1/B967 pending
  h->actStatusFx = 0; h->stActOpenAt = -1; h->stActHandler = -1; h->stResumeX = -1;   // no timer handler's action
  h->stSweepAtEnd = 0; h->stActKind = 0; h->stForcedAtk = h->stForcedTgt = -1; h->actForced = 0; h->actDropTech = 0; h->h12TailPc = 0; h->ctrLoopDue = 0;
  h->llSeat = -1; h->llCont = 0; h->llSlot = -1; h->llMsgT = -1; h->llMsgClose = -1;   // no C1/B223 suspended on a revive
  h->cmdMsgT = -1; h->cmdMsgClose = -1; h->cmdMsgAtk = -1; h->cmdMsgTook = 0;          // no command inside its message (C1/BC21)
  h->resultPhase = -1; h->resultPhaseT = 0;                          // CD/01B3 per-line phase (not opened)
  for (int seat = 0; seat < 3; seat++) {          // the pose-window ladder starts disarmed (CC/F06B's
    h->pcLadderWin[seat] = -1; h->pcLadderCur[seat] = -1;          //   own $5D80..$5E0C wipe covers
    h->pcLadderDwell[seat] = 0; h->pcLadderPose[seat] = -1;        //   $5DBD/$5DC1/$5DF1 in the ROM)
    h->pcLadderFacing[seat] = 0;
  }
  h->pcLadderTick = 0; h->pcLadderDefeat = 0;
  for (int fi = 0; fi < CT_BATTLE_FX_POOL; fi++) h->popups[fi].active = 0;
  for (int di = 0; di < 8; di++) { h->dissolveActive[di] = 0; h->dissolveStep[di] = 0; h->deadStanding[di] = 0; h->deadStandFrame[di] = 0; h->deadNoCmd[di] = 0; }
  for (int di = 0; di < 8; di++) h->deathSfxDue[di] = h->dissolveStepShown[di] = h->dissolvePkt[di] = h->deathFxAfter[di] = 0;
  gDissolveOwe = 0;
  memset(h->dissolvePktShown, 0, sizeof h->dissolvePktShown);
  h->deathFxSlot = -1; h->deathFxId = 0; h->deathFxT = 0; h->deathFxW = 0; h->deathFxTd = 0;
  h->headPend = 0; h->deathHeadF = -1;
  gEarlyScan = 0; gCtrStashed = 0; for (int k = 0; k < 8; k++) gEarlyDeath[k] = 0;   // (C1/B762's scan: none pending)
  gTailPend = 0; battleBgSwapReset();
  h->dissolveRunning = -1;                                     // no corpse animating yet (serial queue)  // battle_dissolve.md + D.2 latch
}

// The ATB reloads and timers (FD/B7EB-B8E9) and the turn order `$B163` (C1/808B).
static void battleBootAtbAndOrder(CtBattleHost* h) {
  // ATB init. Every present combatant gets a speed reload $B158 (FD/B807); absent slots keep the 105 default. Turn
  // order $B163 = present combatants sorted by speed (block+0x38) descending, ties by ascending index (C1/808B).
  uint8_t* s = h->mem; const uint8_t* rom = CtBattleRom(NULL);
  int bs = s[BR_CONFIG_ATB] & 7;                                        // battle-speed config ($2990 & 7 = 4 here)
  uint8_t order[11]; int no = 0;
  for (int i = 0; i < 11; i++) {
    // FD/B7F1 `LDA $AEFF,X / CMP #FF / BEQ`: the seats' loop takes the seated characters only -- one C1/FB06 left out
    // ($A09B) keeps the FF timer and a clear flag.
    if (battlePresent(s, i) && (i >= 3 || s[BR_ROSTER_ID + i] != 0xFF)) {
      int sp = s[battleBlock(i) + 0x38];                         // SPEED = block+0x38
      s[BR_ATB_RELOAD + i] = (uint8_t)battleReload(rom, sp, bs);
      s[BR_ATB_TIMER + i] = CT_BATTLE_TMR_INTRO;                       // intro hold: timer == max -> empty bar (see #define)
      if (i < 3) s[BR_ATB_BAR_MAX + i] = CT_BATTLE_TMR_INTRO;            //   the bar's max == timer during the intro
                                                                 //   ($9F22 is the PCs' three bytes -- FD:B935 mirrors
                                                                 //   PCs only; $9F25.. are the dual/triple flags)
      s[BR_ATB_FLAG + i] = 0x01;                                      // FD/B856-B858 (a seat) / FD/B8E7-B8E9 (an enemy): the ATB's
                                                                 //   flag, after FD/B0D5 zeroed all thirteen arrays' flags
      order[no++] = (uint8_t)i;
    } else if (i >= 3 && i - 3 < s[BR_ENEMY_SLOT_COUNT] && s[BR_ENEMY_ID + i - 3] != 0xFF) {
      // FD/B867-B8DD: the enemies' loop is gated on the staged id ($AF0D,X != FF), not on $AF02 -- a hidden slot (FD/B2B1:
      // $AF02 = FF) gets its reload too, `STA $B15B,X / STA $AFAE,X`, and the normaliser (FD/B8F8-B935, $AEFF != FF) never
      // touches it: it comes out with its raw reload. FD/B8E0-B8E9: the flag $B03D,X only when $AF02 != FF.
      int sp = s[battleBlock(i) + 0x38];
      s[BR_ATB_RELOAD + i] = s[BR_ATB_TIMER + i] = (uint8_t)battleReload(rom, sp, bs);
    } else { s[BR_ATB_RELOAD + i] = 0x69; s[BR_ATB_TIMER + i] = 0xFF; if (i < 3) s[BR_ATB_BAR_MAX + i] = 0xFF; }  // absent: 105 reload, FF timer
    // FD/B8AF-B8BD: an enemy whose block +0x0A has bit 0 gets `$AF15,X |= 40` (the slot no target select offers).
    if (i >= 3 && i - 3 < s[BR_ENEMY_SLOT_COUNT] && s[BR_ENEMY_ID + i - 3] != 0xFF && (s[battleBlock(i) + 0x0A] & 0x01)) s[BR_ENEMY_HIDDEN_FLAGS + i - 3] |= 0x40;
  }
  for (int a = 1; a < no; a++) {                                 // insertion sort: speed desc, index asc (stable)
    uint8_t v = order[a]; int sp = s[battleBlock(v) + 0x38]; int b = a - 1;
    while (b >= 0 && s[battleBlock(order[b]) + 0x38] < sp) { order[b + 1] = order[b]; b--; }
    order[b + 1] = v;
  }
  for (int i = 0; i < 11; i++) s[BR_TURN_ORDER + i] = (i < no) ? order[i] : 0xFF;
}

// The PC ready queue, the command rows, the ATB mode (CC/E387) and the strip's layout (CC/E391).
static void battleBootQueueAndConfig(CtBattleHost* h) {
  uint8_t* s = h->mem;
  // The pre-charge / stagger is not applied here: during the intro window the bars render empty, so all present timers
  // hold == $9F22. battleCombatStart() applies the reset (first actor pre-charged 0, other PCs 30, enemies $B158) at
  // the intro boundary.
  battleQueueClear(s);                                          // PC ready-queue empty (per-seat $A6D9=FF, cursor/count 0, S1)
  s[BR_CURRENT_CHOOSER] = 0xFF; s[BR_MENU_SUBMODE] = 0; s[BR_TARGET_SELECT_OPEN] = 0;               // no current actor (S2, sec. B)
  s[BR_CMD_CURSOR] = s[BR_CMD_CURSOR + 1] = s[BR_CMD_CURSOR + 2] = 0;                          // every seat's command row (CF/FB97's clear of $2D00..)
  s[BR_TARGET_CURSOR] = 0;   // the target cursor, an index into $99C0 (battle_target_nav_order.md sec. 5; T3): slot 0 is
                   // alive at battle start, so the first entry resolves to it. Not traced: the ROM's own $9614
                   // init path (C1/1F79's cursor builder vs a leftover value).
  // ATB mode (Active/Wait) unpack (CC/E387, battle_atbmode.md sec. 1.6): $99E1 = ($2990 & 0x40) ^ 0x40 (Active -> 0,
  // never freezes; Wait -> 0x40); $99E0, the live per-tick gate, starts cleared.
  // Test hook CT_BATTLE_WAITMODE: force Wait by clearing $2990 bit 6 as the new-game selector does (C2/E24C `TRB
  // $2990`, sec. 1.4). Inert unset.
  { static int wm = -1; if (wm < 0) { const char* e = getenv("CT_BATTLE_WAITMODE"); wm = (e && *e) ? 1 : 0; }
    if (wm) s[BR_CONFIG_ATB] &= (uint8_t)~0x40; }
  s[BR_ATB_MODE] = (uint8_t)((s[BR_CONFIG_ATB] & 0x40) ^ 0x40);
  s[BR_ATB_WAIT_FREEZE] = 0;
  // CC/E391-E399: the strip's layout `$9F20 := CC/FBC5[$2992]` (00 02 01 01 02 02 ..) -- the
  // party rows' columns, the HP/MP headers and whether the gauges are drawn (C1/0299, C1/05A7).
  { long rl = 0; const uint8_t* rr = CtBattleRom(&rl);
    if (rr && ROM_HUD_LAYOUT_TBL + s[BR_CONFIG_BATTLE_GAUGE] < rl) s[BR_HUD_LAYOUT] = CtRomByte(rr, 0x400000L, (long)(ROM_HUD_LAYOUT_TBL + s[BR_CONFIG_BATTLE_GAUGE])); }
}

// The boot tail's first publish, C1/34A7: every present combatant shows its staged assembly frame.
static void battleBootFirstPublish(CtBattleHost* h) {
  uint8_t* s = h->mem;
  // The boot tail's first publish, C1/34A7: for every present combatant $9907,X := $A4DC,X (`$967B = $A4DC,X / JSR
  // C1/1C55`), then $9689/A/B := 1/2/3. $A4DC is the loaders' copy of the staging record's byte +4 (CC/E965 for a PC,
  // CC/EA9E for an enemy): the object's live assembly frame `$0F01,X` (C0/0495), so the PCs show their field poses
  // until the ladder's first step. An absent seat's byte is never published ($96F5 = 0). battle_pc_pose_ladder.md.
  for (int seat = 0; seat < 3; seat++) {
    if (s[BR_PARTY_CHAR_ID + seat] & 0x80) continue;
    s[BR_BOOT_POSE + seat] = s[BR_PC_STAGE_REC + 4 + seat * 5];                        // CC/E965-E968 (through the $96A4 copy)
  }
  for (int slot = 0; slot < 8; slot++) {
    const uint8_t* r = s + BR_ENEMY_STAGE_REC + slot * 12;
    if (r[6] & 0x80) continue;
    s[BR_BOOT_POSE + 3 + slot] = r[4];                                    // CC/EA9E-EAA1
  }
  // C1/34A7-34CB: X = 0..10, each present one (`LDA $96F5,X / BEQ`) through `$967B = $A4DC,X / JSR C1/1C55` -- the
  // gather past its type test: `$9907,X`, the cells and the cell offsets `$9F47` (the cartridge's first C1/1F6E writes).
  for (int c = 0; c < 11; c++)
    if (s[BR_PRESENT + c]) CtBattleCellGather(s, c, s[BR_BOOT_POSE + c], 0);
}

void CtBattleBegin(CtBattleHost* h) {
  if (!h || !h->mem || !h->glb) return;
  battleBootHdmaInit(h);
  // CD/0CF6-0D27, the battle boot's own shadow staging (it enters at CD/0CF6): the persistent PPU-setting pairs
  // $2C66/$2C68/$2C6A/$2C6E/$2C6C -> $BE89/$BE8B/$BE91/$BE99/$BE93 and $2C58 -> $BC87 (then $BE93 := E0, $C866 := E0,
  // $BB00 := 0F). $BE99/$BE9A = BGMODE/MOSAIC is the pair HDMA channel 6 (CD/0A91: mode 1 indirect -> $2105, table
  // $7E:C975 -> $BE99) feeds the PPU from every frame -- the run-off program's op 90 writes $BE9A and the screen follows.
  battleShadowStage(h->mem);
  battleBootWipe(h);                                               // CF/FB92 -- before the loaders (stageAll)
  // (JSL FD/B223, the $AE6D identity, is C1/FDA5's: battleCombatStart, after FD/A982's clear in stageAll.)
  battleBootFeatureGate(h);
  stageAll(h);
  for (int c = 0; c < 11; c++) { h->mem[BR_STATUS_ICON_STATE + c] = 0xFF; h->mem[BR_STATUS_ICON_LATCH + c] = 0xFF; }   // CC/E360-E36D: LDA #FF, all eleven
  // $96F5,X -- the present flags the ROM tests everywhere (C1/34AF, C1/2E09, C1/308E, C1/35EB ...): the loader's
  // CC/E63D `INC $96F5,X` per staged combatant.
  for (int seat = 0; seat < 3; seat++) if (!(h->mem[BR_PARTY_CHAR_ID + seat] & 0x80)) h->mem[BR_PRESENT + seat] = 1;
  for (int slot = 0; slot < 8; slot++) if (!(h->mem[BR_ENEMY_STAGE_REC + slot * 12 + 6] & 0x80)) h->mem[BR_PRESENT + 3 + slot] = 1;
  // No dead-flag sweep here: the ROM's first C1/B223 is past C1/8030-8127 -- the shuffles, which still count a fallen
  // PC, then C1/80E8's AI eval, whose resolver C1/A452 sweeps (battleAiTargetSeat), then C1/8130 on the first iteration.
  // $A0B3 = 0 (battle_span_emergence.md sec. 1.3): the anim-track loader's variant selector (C1/4562: 0 -> mask word 1,
  // != 0 -> word 2). The ROM never stores it non-zero (it is only cleared, in the five word-2 loader tails) and the
  // battle work-RAM init zeroes it; this clear stands in for that init, which the raw-WRAM staging lacks.
  h->mem[BR_SCRIPT_MASK_WORD2] = 0;
  battleBootTestHooks(h);
  battleBootHostReset(h);
  battleBootMenuState(h);
  battleBootAiState(h);
  battleBootAttackFxReset(h);
  battleBootObjPalettes(h);
  battleLoaderPointers(h->mem);                                 // CC/E97A-EA30 + CC/EAC4-EB62: the gather's pointers
  battleBootOutcomeReset(h);
  // C1/FCFE-FD24, the staging tail, in its order: FD/B0D5 (the timer flags and counts), FD/B4E7 (the timer bases and
  // timers), FD/B7EB (the ATB reloads, below), ... and C1/B093 for the three seats (the low-HP bit). battleStatusTimerStage.
  battleStatusTimerStage(h->mem);
  battleBootB555(h->mem);                                        // C1/FD0A JSL FD/B555
  battleBootFD27(h->mem);                                        // C1/FD27-FD52: the max HPs kept, FD/B363 per seat
  battleBootAtbAndOrder(h);
  uint8_t* s = h->mem;
  battleBootQueueAndConfig(h);
  battleMoveInit(h);   // battle_enemy_move_target.md sec. A.2: stage the live positions ($1D0C/$1D23 = the staged
                       //   foot) + box extents; clear the mover (no walk pending). Render reads the live pos.
  memcpy(h->frontCmp, s + BR_FRONT_ENTRY, sizeof h->frontCmp);   // the draw list's flags as the loaders left them (CC/EB86's
                                                         //   airborne 80s), until the first compose snapshot
  memcpy(h->presCmp, s + BR_PRESENT, sizeof h->presCmp);     // (and the presence bytes, the same)
  battleBootFirstPublish(h);
  // The boot's FF stores the strip reads (CC/E30B-E376, A = FF): `$9920` (CC/E31E) and `$9919..$991F` (CC/E36F-E376) --
  // the item list's top and row last drawn, so its first open draws the arrows and the hand (C1/18B0).
  s[BR_ITEM_SCROLL_DRAWN] = 0xFF;
  for (int x = 0; x <= 6; x++) s[BR_ITEM_ROW_DRAWN - 6 + x] = 0xFF;
  s[BR_HUD_BLINK_COUNT] = 0x08;                                                 // CC/E378-E37A: the low-HP blink's first period (CF/E58A)
  s[BR_VRAM_POST_WIDE] = 0;                                                    // D1/F26E `STZ $CE0F` (CD/088D's gate on the strip upload)
  battleStripBoot(h);                                               // C1/0023-0027 + the boot NMI's CC/E0AF / CC/E1B0
  battleMirrorRefresh(h);                                           // C1/002A JSR C1/283D: the mirror and its box rows
}
int battleBootBandArm(const CtBattleHost* h) {
  if (h->bootPostPending) return 0x7FFF;                           // C1/0000 not reached yet: nothing armed
  int priced = h->bootApuFrames > 0 || h->bootSyncFree;          // (free: the upload cost none, the boot's own frames stay)
  if (battleRuleNmiOnHold()) return priced ? 2 + h->bootApuFrames + 3 + 1 : CT_BHUD_ARM_FRAME - 11;
  return priced ? 1 + h->bootApuFrames + 18 : CT_BHUD_ARM_FRAME;
}
// The frame the boot's main thread is back from the song's upload (CF/FB8E's `JSL CD/0000` returns) and runs on to its
// next wait: the WRAM clears, C1/8000, the stager C1/0023 `JSL CC/E2E4`, C1/0299, C1/283D, CC/ED87. Under the rule it
// is the frame after the upload's last, four before the band's arm (the NMI's step machine `$98CA` reads 1, 2, 3, 4 on
// the frames between). battle_boot.md.
int battleBootResumeFrame(const CtBattleHost* h) {
  return battleBootBandArm(h) - (battleRuleNmiOnHold() ? 4 : 18);
}
// ...for the picture: the frame the fight's NMI and its frame service begin on (`$7E` = 1, C1/0034's JSL CD/0003) -- the
// band's seed and the compose's first store of the OAM mirror (CF:EB60). Before it the screen keeps the field's OAM.
// The fight's NMI (D1/E77C, from C1/0000's CD/0000 on) while `$7E` = 0: CD/0C95 -> CD/09F1, no C2/8002 and no CD/0340. Asked
// before the frame's tick. pad_readers.md.
int CtBattlePaused(const CtBattleHost* h) { return h && h->mem && h->mem[BR_PAUSED]; }
int CtBattleNmiDeaf(const CtBattleHost* h) { return h && !h->bootPostPending && h->frames + 1 < battleBootBandArm(h); }
int CtBattleBootArmFrame(const CtBattleHost* h) { return h ? battleBootBandArm(h) : 0; }
// ...the fight's own NMI installed (D1/F1B0, the module's third tick): until then the field NMI C0/EA63 still runs.
int CtBattleFightNmiOn(const CtBattleHost* h) { return h && battleFightNmiOn(h); }
// ...the frame the boot NMI's step 3 (CC/E1B0: $7E:2D00 x $0C00 to VRAM word $1800) ships the fight's OBJ sheet: the
// step machine ($98CA 1 -> 4, CC/E000) runs one step an NMI from the resume (C1/002D's CC/ED87 spin).
int CtBattleBootSheetFrame(const CtBattleHost* h) { return h ? battleBootResumeFrame(h) + 3 : 0; }
