// vram_image.c - the room's VRAM as the port holds it (vram_image.h).
#include "vram_image.h"
#include <string.h>
#include "field_ram.h"
#include "menu_ram.h"

uint8_t g_ringKnown[0x1800];

uint16_t g_fieldVram[0x8000];
// The three field tilemaps of that image ($6000-$77FF, 64x32 each) word by word: 1 = the word is one the field's own
// writers put there and this image saw (the entry's fill, the edge streamer: fieldVramSink) -- the cartridge's VRAM
// holds the same; 0 = not known (a seeded start, whatever a fight, a menu, the overworld or a stage left there).
// Only known words are drawn in place of the map's (fieldRingOverrides).
// The image outlives a room's load: a location's fill (C0/0A96-0AF3) writes each camera-built layer's first 32x32 half
// (C0/7F62) and C0/87F1's one column; the other half keeps what VRAM held. Only a program the image does not follow (a
// fight's boot, the overworld, a stage) makes the next fill forget it. disasm/notes/field_bg_tilemap.md.
int g_ringForeign;

void fieldRingForget(void) { memset(g_ringKnown, 0, sizeof g_ringKnown); }
// The field menu's VRAM in the image ($6000-$77FF; C2/8000 -> C2/8096): C2/940D's clear (a fixed-source DMA from VMADD
// 0000: every word 0000), C2/968D's font ($7100-$77FF from tile 0x20), and the screens' queued records (C2/8385 /
// C2/838E, drained by C2/8663 from the menu's NMI), whose buffers the port does not keep: those words are not known
// after a menu. The census of records and callers: disasm/notes/field_bg_tilemap.md.
void fieldRingSpan(int lo, int hi, int known) {          // words [lo, hi]: 0000 known, or not known
  for (int a = lo; a <= hi; a++) { g_fieldVram[a] = 0; g_ringKnown[RING_WORD(a)] = (uint8_t)known; }
}

// C2/CE8A `LDX #CE96 / JSR C2/8385` right after C2/CE86's FF/F677: VRAM $7000-$72FF <- $7E:B000, $600 bytes.
void fieldRingMenuExchChars(const uint8_t* s7, int ok) {
  for (int k = 0; k < 0x300; k++) {
    g_fieldVram[0x7000 + k] = ok ? (uint16_t)(s7[MR_FORM_WAVE_CHR + 2 * k] | (s7[MR_FORM_WAVE_CHR + 1 + 2 * k] << 8)) : 0;
    g_ringKnown[RING_WORD(0x7000) + k] = (uint8_t)(ok != 0);
  }
}

void fieldRingForgetRect(const uint8_t* pg, int x0, int y0, int x1, int y1) {
  int base = pg[FR_TILEMAP_VRAM_ADDR] | (pg[FR_TILEMAP_VRAM_ADDR + 1] << 8);
  for (int y = y0; y <= y1; y++)
    for (int x = x0; x <= x1; x++)
      for (int k = 0; k < 4; k++) {
        int col = (pg[FR_TILEMAP_ORIGIN] + x * 2 + (k & 1) - pg[FR_CAM_LEFT]) & 63, row = (pg[FR_TILEMAP_ORIGIN + 1] + y * 2 + k / 2 - pg[FR_CAM_TOP]) & 31;
        int a = base + ((col & 32) ? 0x400 : 0) + row * 32 + (col & 31);
        if (a >= 0x6000 && a < 0x7800) g_ringKnown[RING_WORD(a)] = 0;
      }
}

// One `JSL $C7:0004` of the battle's two field-side sound routines, C0/1BAB (enter) and C0/1BE6 (exit); CT_SNDTRACE=1
// prints it like the VM's own posts.
// C0/A415-A456 (the map build): $0BD7 / $0BD8 from byte 4 of the map image at $7E:B500, `AND #13` when $01BB is set.
// The field's VRAM image: what C0/0960 / 6D2F / 6DCF upload and C0/09DD's assembly at $7E:B000, kept for the stages
// that inherit the PPU (entry 3). sequence_table.md 11.11 and "Source notes".
int g_fieldVramFillPending = 0;
int g_seedVramKnown;                               // (CT_SEED_VRAM_KNOWN, below)
// ...but the OBJ tiles 180-1DF: the boot NMI's step machine (`$98CA`, CC/E000) ships the fight's common OBJ sheet in
// its step 3, CC/E1B0 -- `$7E:2D00` x $0C00 to VRAM word $1800 -- while the field's OAM still stands, and the words
// stay in the field's VRAM after the fight until the field's drain uploads its frame again (C0/CC78 -> C0/B1B2).
// disasm/notes/battle_boot.md.
// BG1 / BG2's characters 0-255 are VRAM $1000-$1FFF (FD/C0D7 `$210B` = 11): the OBJ's second name table, which the
// field's sprite uploads, a fight's sheets, the menu and the location's window write. g_lowKnown[a - $1000] = 1: the
// image holds the cartridge's word a; the ring draws a tilemap word naming one of these characters from the image only
// when the character's 16 words are known (scene.c ring_low_decode). disasm/notes/field_bg_tilemap.md.
uint8_t g_lowKnown[0x1000];

// BG3's characters, VRAM $5000-$5FFF, the same way: the load's $1000 bytes (C0/6E19), op 29's font, the window's text lines
// (C0/6ECB). A character past the end of the room's BG3 file is drawn only when its words are known (CtFieldSceneBg3Chars).
uint8_t g_bg3CharKnown[CT_BG3_CHAR_WORDS];
void fieldLowKnown(int lo, int n, int known) {          // words lo..lo+n-1 of the image: (not) known
  for (int i = 0; i < n; i++) { int a = (lo + i) & 0x7FFF; if (a >= 0x1000 && a < 0x2000) g_lowKnown[a - 0x1000] = (uint8_t)known;
                                if (a >= CT_VRAM_BG3_CHARS && a < CT_VRAM_BG3_CHARS + CT_BG3_CHAR_WORDS) g_bg3CharKnown[a - CT_VRAM_BG3_CHARS] = (uint8_t)known; }
}
void fieldCharsKnown(int known) { fieldLowKnown(0x1000, 0x1000, known); fieldLowKnown(0x5000, 0x1000, known); }
// ---- Caption plane (disasm/notes/field_caption_plane.md) ----
// The endings' staff roll writes BG3 through WRAM (ops 0x2A/0x2B: C0/274D, $7E:C800; op 0x32: C0/278F, $7E:D800,
// uploaded by C0/EC77 at $0BE5; op 0x29: the font at $5000). From the first such upload the bake leaves BG3 out and
// the compose draws it from this image (fieldBg3PlaneRow), until a build from the map replaces it.
int g_bg3Plane = 0;
