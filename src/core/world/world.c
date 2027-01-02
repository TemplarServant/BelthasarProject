// world.c -- the overworld engine (bank C2): camera, mover, streaming, entry, ambient-object VM.
// The map of routines is in world.h; dossiers are disasm/notes/ow_*.md and overworld*.md.
#include "rom_tables.h"
#include "world.h"
#include "ct_owobj.h"   // the ambient-object block ABI (offsets/class shared with the host)
#include "lz.h"       // C6/E028: the world scripts' far call into C3/0002 (ct_lz_decompress_bounded)
#include "romview.h"  // the ROM's tables from ct_assets.dat (CT_ASSET_TABLE): every read of g_owRom goes through it
#include "tables/ow_anim.h"  // ROM $C3:E000..EFFF: the anim sub-VM's pointer table + bytecode
#include <string.h>
#include <stddef.h>   // ptrdiff_t (the draw list maps a block pointer back to its index)
#include <stdio.h>      // CT_MAILTRACE only (env-gated debug trace in CtWorldSoundRequest)
#include <stdlib.h>
#include "world_epoch.h"
#include "world_dactyl.h"
#include "world_vehicle.h"
#include "world_ram.h"
#include "menu_ram.h"
#include "battle_ram.h"
#include "bank7f_ram.h"

// The anim sub-VM reads its bytecode through a (bank, pc) long pointer from the object's +0D/+0B. Op 0x30
// stamps bank $C3, whose reachable region is baked in ow_anim.h; other banks read the ROM (the world map's
// markers run scripts in bank $C2, C2:6A18 / 6A20). Anything outside those returns NULL.
// A byte of the ROM, through romview.h: the container's table when one covers it, else the image's.
// The 8-byte window a script reader decodes an op from. A table covering the op's first byte ends where the
// closure's program ends (assets/rom_closure.py world_scripts), so bytes past it are no operand and read 0
// (tools/rom_free_cmp.py compares the container with the ROM).
static void owRomWin(uint8_t* buf, long o) {
  int tab = CtRomViewHas(o);
  for (int k = 0; k < 8; k++) buf[k] = (!tab || CtRomViewHas(o + k)) ? owRB(o + k) : 0;
}
const uint8_t* ctWorldAnimRom(uint8_t bank, uint16_t pc) {
  if (bank != 0xC3) {
    static uint8_t win[4][8]; static int next;                // (a descriptor and its piece are read at once)
    long o = ((long)(bank & 0x3F) << 16) + pc;
    if (bank < 0xC0 || !g_owRom || o + 8 > g_owRomLen) return NULL;
    uint8_t* b = win[next++ & 3];
    owRomWin(b, o);
    return b;
  }
  if (pc < CT_OWANIM_BASE || (uint32_t)pc + 4u > CT_OWANIM_BASE + CT_OWANIM_SIZE) return NULL;
  return ctOwAnimC3 + (pc - CT_OWANIM_BASE);
}
// ...and from WRAM: C2/0E1D reads its script and C2/0D08 the descriptor through a long pointer whose bank is the block's +0D,
// and the place-name banner's are in bank $7E (C2/5656: +0B = $8600, +0D = $7E -- the frame C2/5775 copies there).
static const uint8_t* owAnimPtr(const uint8_t* ram, uint8_t bank, uint16_t pc) {
  if ((bank == 0x7E || bank == 0x7F) && ram) return pc <= 0xFFF8 ? ram + ((bank & 1) << 16) + pc : NULL;
  return ctWorldAnimRom(bank, pc);
}

CtWorldShow CtWorldShowOf(const uint8_t* ram, const CtWorldCam* c) {
  CtWorldShow s = { 0 };
  s.bg3hLineOn = c->bg3hLineOn; s.waveTop = c->waveTop;
  if (!ram) return s;
  s.bg1h = CtWorldScrollAt(ram, WR_BG1HOFS_SHADOW); s.bg1v = CtWorldScrollAt(ram, WR_BG1VOFS_SHADOW);
  s.bg2h = CtWorldScrollAt(ram, WR_BG2HOFS_SHADOW); s.bg2v = CtWorldScrollAt(ram, WR_BG2VOFS_SHADOW);
  s.bg3h = CtWorldScrollAt(ram, WR_BG3HOFS_SHADOW); s.bg3v = CtWorldScrollAt(ram, WR_BG3VOFS_SHADOW);
  return s;
}
void CtWorldCamSeed(CtWorldCam* c, const uint8_t* ram) {
  // A world seeded mid-flight carries its wave object's state in the block (+2 visited, +22 C2/7652's phase; C2/7759's phase is $7E:01E2).
  c->waveInit = 0; c->wavePhase = 0; c->bg3hLineOn = 0;
  // (The 64-word table's top `$7E:A916` is C2/7652's alone -- host_world.h owBg3HLine reads a set `waveTop` as "64 words from
  //  the top"; a C2/7759 world's table is 224 words, a word a line. Set for every world, a 7759 world seeded mid-flight
  //  repeated its first 64 lines down the screen: the dust of leg 132's rows 65 on.)
  c->waveTop = 0;
  for (int b = 0x0B30; b < 0x1B30; b += 0x40) {
    uint16_t cls = (uint16_t)(ram[b] | (ram[b + 1] << 8));
    if ((cls == 0x7759 || cls == 0x7652) && ram[b + 2]) {
      c->waveInit = 1;
      c->wavePhase = cls == 0x7759 ? (uint16_t)(ram[WR_BG3_WAVE_PHASE] | (ram[WR_BG3_WAVE_PHASE + 1] << 8))
                                   : (uint16_t)(ram[b + 0x22] | (ram[b + 0x23] << 8));
      if (cls == 0x7652) {
        c->waveTop = (uint16_t)(ram[WR_BG3_WAVE_TABLE_TOP] | (ram[WR_BG3_WAVE_TABLE_TOP + 1] << 8));
        if (c->waveTop < 0xA925 || c->waveTop >= 0xA9A5) c->waveTop = 0xA925;
      }
    }
  }
}

// One 1-px scroll step with the engine's wrap (inc path C2/0610: INC; CMP #limit; BCC; TDC --
// dec path C2/05C0: DEC; BPL; LDA #limit-1). The engine loops this |step| times.
uint16_t stepWrap(uint16_t v, int dir, uint16_t limit) {
  if (dir > 0) { v++; if (v >= limit) v = 0; }
  else { if (v == 0) v = (uint16_t)(limit - 1); else v--; }
  return v;
}

uint8_t CtWorldProp(const uint8_t* ram, int col8, int row8) {
  col8 = ((col8 % 192) + 192) % 192;              // map seam (engine path for col<0 unobserved; torus)
  row8 &= 0x7F;
  uint8_t blk = ram[WR_BG2_BLOCK_GRID + (row8 >> 1) * 96 + (col8 >> 1)];
  uint8_t b = ram[WR_BLOCK_PROPS + blk * 2 + (row8 & 1)];
  return (col8 & 1) ? (uint8_t)(b & 0x0F) : (uint8_t)(b >> 4);
}

// C2/62ED -- the per-cell region nibble: a 96x64 grid packed two cells per byte at $7E:7200, 48 bytes a row
// (even col = high nibble). `$1B9B,X` turns a region into a song (C2/2F25). disasm/notes/overworld_music.md sec. 1.
// Note: the ROM does not bound the row (past 63 it reads the entry records at $7E:7E00); not clamped here
// either, and every caller passes an in-range cell.
uint8_t CtWorldRegion(const uint8_t* ram, int col, int row) {
  uint8_t b = ram[WR_REGION_GRID + row * 48 + (col >> 1)];
  return (col & 1) ? (uint8_t)(b & 0x0F) : (uint8_t)(b >> 4);
}

// C2/2ED9 -- the shared sound-request commit and its phase gate: the bytes a caller staged in $1BE8-$1BEB (priority
// $1BED) go to the mailbox $1E00-$1E03 and one is marked pending ($1BEC; its priority $1BEE). Returns 1 for the ROM's
// CLC (accepted), 0 for SEC (refused). disasm/notes/overworld_music.md sec. 5.
int CtWorldSoundRequest(uint8_t* ram) {
  uint8_t pend = ram[WR_SOUND_REQ_PENDING];
  if (pend) {                                     // 2EDC: BEQ -> commit
    if (pend & 0x80) return 0;                    // 2EDE: BMI  -- mid-post, refuse
    if (ram[WR_SOUND_PENDING_PRIORITY] < ram[WR_SOUND_REQ_PRIORITY]) return 0;      // 2EE0-2EE6: LDA $1BEE / CMP $1BED / BCC
  }
  // CT_MAILTRACE (debug): who overwrites the $1E00 mailbox, and what was in it.
  { static int mt = -1; if (mt < 0) { const char* e = getenv("CT_MAILTRACE"); mt = (e && *e) ? 1 : 0; }
    if (mt) fprintf(stderr, "mailtrace   OW-REQUEST overwrites $1E00: was %02X %02X %02X -> now %02X %02X %02X\n",
                    ram[BR_SOUND_CMD], ram[BR_SOUND_CMD + 1], ram[BR_SOUND_CMD + 2], ram[WR_SOUND_REQ_CMD], ram[WR_SOUND_REQ_CMD + 1], ram[WR_SOUND_REQ_CMD + 2]); }
  ram[BR_SOUND_CMD] = ram[WR_SOUND_REQ_CMD];                      // 2EE8-2EFD -- the command first here (C2/2F3A
  ram[BR_SOUND_CMD + 1] = ram[WR_SOUND_REQ_CMD + 1];                      //   writes it last)
  ram[BR_SOUND_CMD + 2] = ram[WR_SOUND_REQ_CMD + 2];
  ram[BR_SOUND_CMD + 3] = ram[WR_SOUND_REQ_CMD + 3];
  ram[WR_SOUND_PENDING_PRIORITY] = ram[WR_SOUND_REQ_PRIORITY];                      // 2F00
  ram[WR_SOUND_REQ_PENDING] = 0x01;                             // 2F06
  return 1;                                       // 2F0B: CLC
}

// C2/18F1 -- the ambient script's play-song op (0x3D), gated on $7F01ED (the field-song hold C2/2FAE also
// uses). Callers: the sub-VM's case 0x3D and the host's new-game intro entry (see the note at that call).
// Op 0x4A's handler is C2/18F9, the same body without the gate (overworld 1F4's second visit, `4A 4A`,
// plays its song with the hold set by C6/E63D).
static void owPlaySong18F9(uint8_t* ram, uint8_t song);
void CtWorldScriptPlaySong(uint8_t* ram, uint8_t song) {
  if (ram[B7_IMAGE(B7_SONG_HELD)]) return;                         // 218F3 LDA $7F01ED / BNE -> straight to the RTS
  owPlaySong18F9(ram, song);
}
static void owPlaySong18F9(uint8_t* ram, uint8_t song) {
  ram[WR_SOUND_REQ_CMD] = 0x10;                              // 218FB LDA #10 -- cmd $10 = play song
  ram[WR_SOUND_REQ_CMD + 1] = song;                               // 21905 STA $1BE9
  ram[MR_WORLD_SONG_PLAYING] = song;                               // 21908 STA $02AE -- the shadow, written whether or
                                                    //   not the request is accepted (unlike owMusicPlayRegion)
  ram[WR_SOUND_REQ_CMD + 2] = 0xFF; ram[WR_SOUND_REQ_CMD + 3] = 0xFF;           // 2190B LDA #FF -> STA $1BEA / STA $1BEB
  ram[WR_SOUND_REQ_PRIORITY] = 0;                                  // 21913 STZ $1BED
  CtWorldSoundRequest(ram);                         // 21916 JSR C2/2ED9
}

// C2/3076 -- issue the region's song. $EB holds the region the compare last computed.
static void owMusicPlayRegion(uint8_t* ram) {
  ram[WR_SOUND_REQ_CMD + 1] = ram[WR_REGION_SONG + ram[WR_MUSIC_REGION]];        // 3077: LDA $EB / TAX / LDA $1B9B,X
  ram[WR_SOUND_REQ_CMD] = 0x10;                             // 3080: cmd $10 = play
  ram[WR_SOUND_REQ_CMD + 2] = 0xFF; ram[WR_SOUND_REQ_CMD + 3] = 0x80;
  ram[WR_SOUND_REQ_PRIORITY] = 0x00;                             // 308F: STZ $1BED -- priority 0, always accepted
  if (CtWorldSoundRequest(ram))                   // 3095: BCS -> skip
    ram[MR_WORLD_SONG_PLAYING] = ram[WR_SOUND_REQ_CMD + 1];                    // 3097: the shadow commits only on acceptance
}

// C2/2F94 -- the overworld music-zone object (the ambient block whose class word is $2F94). States at +2, table
// C2/2F9D: 2FA5 arm, 2FAE the player's region against $02AE, 303C wait 60 frames and play, 304F the stop/prepare.
// `b` = the block base ($4E in the ROM). Returns 1 = keep the object (CLC), 0 = kill (SEC). overworld_music.md sec. 5.
int CtWorldMusicObj(uint8_t* ram, int b) {
  int st = ram[b + 2];
  if (st == 0) { ram[b + 2] = 1; ram[WR_MUSIC_REGION] = 0xFF; st = 1; }   // 2FA5-2FAC, then falls through
  if (st == 1) {
    if (ram[B7_IMAGE(B7_SONG_HELD)]) {                           // 2FAE: LDA $7F01ED / BNE -- keep the field song
      ram[WR_SOUND_REQ_CMD + 1] = ram[MR_FIELD_SONG_ID];                  // 2FB4-2FC7
      ram[WR_SOUND_REQ_CMD] = 0x10; ram[WR_SOUND_REQ_CMD + 2] = 0xFF; ram[WR_SOUND_REQ_CMD + 3] = 0x80;
      ram[WR_SOUND_REQ_PRIORITY] = 0x00;
      if (CtWorldSoundRequest(ram)) ram[MR_WORLD_SONG_PLAYING] = ram[WR_SOUND_REQ_CMD + 1];   // 2FD0-2FD5
      return 1;
    }
    uint8_t mode = ram[MR_WORLD_LOOP_STATE];                   // 2FDA-2FE5: only these three transition modes
    if (!(mode == 0 || mode == 1 || mode == 7)) { ram[WR_MUSIC_REGION] = 0xFF; return 1; }   // -> 3036
    if (ram[WR_LEAD_MODULE]) { ram[WR_MUSIC_REGION] = 0xFF; return 1; }                              // 2FE7-2FEA
    int col = (ram[WR_PARTY_X] | (ram[WR_PARTY_X + 1] << 8)) >> 4;          // 2FEE-2FF5 (16-bit read, >>4)
    int row = ((ram[WR_PARTY_Y] | (ram[WR_PARTY_Y + 1] << 8)) >> 4) - 1;    // 2FF7-2FFF -- minus one; the entry
    uint8_t region = CtWorldRegion(ram, col, row);              //   path C2/2F15 does not subtract
    ram[WR_MUSIC_REGION] = region;                         // 3004: STA $EB
    if (ram[WR_REGION_SONG + region] == ram[MR_WORLD_SONG_PLAYING]) return 1;          // 300C-300F: unchanged -> nothing
    ram[b + 2] = (uint8_t)(ram[b + 2] + 1);       // 3013: INC $0002,X -> state 2
    ram[b + 3] = 0; ram[b + 4] = 0;               // 3016/3019: restart the frame counter
    ram[WR_SOUND_REQ_CMD] = 0x81; ram[WR_SOUND_REQ_CMD + 1] = 0x0C;       // 301C-3023: cmd $81 param $0C = fade out
    ram[WR_SOUND_REQ_CMD + 2] = 0x00; ram[WR_SOUND_REQ_CMD + 3] = 0xFF;
    ram[WR_SOUND_REQ_PRIORITY] = 0x00;
    CtWorldSoundRequest(ram);                     // 3031 -- the shadow is not committed here
    return 1;
  }
  if (st == 2) {
    if (ram[b + 3] >= 0x3C) {                     // 303E-3043: the LOW byte only, 60 frames
      ram[b + 2] = 3;                             // 3045
      owMusicPlayRegion(ram);                     // 304A: JSR C2/3076
    }
    return 1;
  }
  if (st == 3) {
    if (ram[WR_SOUND_REQ_PENDING] & 0x80) return 1;             // 3052: BMI -- still posting, hold
    ram[WR_SOUND_REQ_CMD] = 0x81; ram[WR_SOUND_REQ_CMD + 1] = 0x00;       // 3054-3064: the $81 (00,FF,FF) stop/prepare
    ram[WR_SOUND_REQ_CMD + 2] = 0xFF; ram[WR_SOUND_REQ_CMD + 3] = 0xFF;
    ram[WR_SOUND_REQ_PRIORITY] = 0x00;
    CtWorldSoundRequest(ram);
    ram[b + 2] = 1;                               // 306F: back to the compare state
  }
  return 1;
}

// C2/39D5: the properties of the 2x2 cells about a place, into the block's +22..+25. (Its direct-page scratch $08 / $0A is
// left out: nothing reads it, and later visits of the pass write it again.)
static void owLeadProps(const uint8_t* ram, uint8_t* B, unsigned px, unsigned py) {
  const int x = (int)(px >> 3), y = (int)(py >> 3);
  B[0x22] = CtWorldProp(ram, x - 1, y - 1); B[0x23] = CtWorldProp(ram, x, y - 1);
  B[0x24] = CtWorldProp(ram, x - 1, y);     B[0x25] = CtWorldProp(ram, x, y);
}
void CtWorldMoverFrame(uint8_t* ram, uint8_t* B,
                       int heldUp, int heldDown, int heldLeft, int heldRight,
                       int* dxOut, int* dyOut) {
  *dxOut = 0; *dyOut = 0;
  if (B[2] == 1) {                                // at an 8px boundary: read input (C2/3567)
    if (!(heldUp | heldDown | heldLeft | heldRight)) return;
    int vx = 0, vy = 0;                           // cardinal priority Up > Down > Left > Right
    if (heldUp) vy = -1; else if (heldDown) vy = 1; else if (heldLeft) vx = -1; else vx = 1;
    obPutW(B + OWOBJ_VELXI, (uint16_t)vx); obPutW(B + OWOBJ_VELYI, (uint16_t)vy);   // 3619 / 3639 / 3656 / 3673
    int px = obW(B + OWOBJ_XPOS) + vx * 8;        // probe = pos +- 8 (C2/3A56)
    int py = obW(B + OWOBJ_YPOS) + vy * 8;
    if (px < 0) px += 0x600; else if (px >= 0x600) px -= 0x600;    // torus wrap (C2/3A8F)
    obPutW(B + 0x2A, (uint16_t)px); obPutW(B + 0x2C, (uint16_t)(py & 0x3FF));
    owLeadProps(ram, B, obW(B + 0x2A), obW(B + 0x2C));   // 36AE JSR C2/39D5: the 2x2 corner cells
    if (obW(B + 0x22) & 0x0303) {                 // 36B1 verdict C2/39C3: AND #$0303 over the top pair
      owVelZero(B);                               // the blocked tail 36C0-36C9
      owLeadProps(ram, B, obW(B + OWOBJ_XPOS), obW(B + OWOBJ_YPOS));   // 36CC-36D6: the cell it stands on again
      return;
    }
    B[2] = 2;                                     // INC $0002,X (C2/36EA) -- integrate this frame
  }
  const int vx = (int16_t)obW(B + OWOBJ_VELXI), vy = (int16_t)obW(B + OWOBJ_VELYI);
  if (B[2] != 2 || (vx == 0 && vy == 0)) return;
  uint16_t x = (uint16_t)(obW(B + OWOBJ_XPOS) + vx), y = (uint16_t)(obW(B + OWOBJ_YPOS) + vy);
  obPutW(B + OWOBJ_XPOS, x); obPutW(B + OWOBJ_YPOS, y);   // integrator C2/0F38 (fractions stay 0 on foot)
  *dxOut = vx; *dyOut = vy;
  if (x == obW(B + 0x2A) && y == obW(B + 0x2C))
    B[2] = 1;                                     // arrival (C2/3757): back to boundary, vel kept
}

// The BG3 drift is an object's handler, and so is the consume of the camera deltas: classes $75C3 (world 0), $75FD
// (world 1), C2/7702 / C2/77F2 (worlds 2 and 4); worlds 3, 6 and 7 carry none. All skip the visit while `$0294 & 10`
// (C2/75C6 / C2/7600). disasm/notes/ow_bg3_animator.md secs. 2 and 6.
static int owBg3AnimatorBlock(const uint8_t* ram) {
  for (int b = OWOBJ_BASE; b < OWOBJ_END; b += OWOBJ_STRIDE) {
    uint16_t cls = (uint16_t)(ram[b] | (ram[b + 1] << 8));
    if (cls == 0x75C3 || cls == 0x75FD || cls == 0x7702 || cls == 0x77F2) return b;
  }
  return 0;
}
static const uint16_t* owBg3DriftVel(uint16_t cls) {
  static const uint16_t v7702[4] = { 0x8931, 0xFFFC, 0x0000, 0x0002 };   // C2/7715-7727
  static const uint16_t v77F2[4] = { 0xADF4, 0xFFEE, 0x0000, 0xFFF6 };   // C2/7805-7817
  return cls == 0x7702 ? v7702 : cls == 0x77F2 ? v77F2 : NULL;
}
// C2/225E: `AND #03FF / TAX / LDA $C0F900,X / AND #00FF / CPX #0200 / BCC / EOR #FFFF / INC` -- a byte of the sine
// table at C0/F900, negative in the table's upper half.
int owSine(int i) {
  i &= 0x3FF;
  int v = g_owRom ? owRB(0xF900 + i) : 0;
  return i >= 0x200 ? -v : v;
}
// The drift object's visit (C2/75C3 / C2/75FD / C2/7702 / C2/77F2): the drift, then `$24 += $1BF1` / `$2A += $1BF3` and
// both STZ. Returns 0 when `$0294 & 10` skips the whole visit (C2/75C6 / C2/7600 `BIT #10 / BNE` -> CLC, nothing
// consumed). `B` = the object's block: its counter, fractions and velocity are there. `c` = the wave's window.
int owBg3Drift(CtWorldCam* c, uint8_t* ram, uint16_t cls, uint8_t* B) {
  if (ram[WR_EPOCH_FLAGS] & 0x10) return 0;
  const int stepX = (int16_t)obW(ram + WR_CAM_STEP_X), stepY = (int16_t)obW(ram + WR_CAM_STEP_Y);
  obPutW(ram + WR_CAM_STEP_X, 0); obPutW(ram + WR_CAM_STEP_Y, 0);   // 7751-7754 / 75F5-75F8 STZ
  uint16_t h = CtWorldScrollAt(ram, WR_BG3HOFS_SHADOW), v = CtWorldScrollAt(ram, WR_BG3VOFS_SHADOW);
  const uint16_t* vel = owBg3DriftVel(cls);
  if (vel) {                                               // C2/7702 / C2/77F2
    if (B[2] == 0) {                                       // 770B-7727: the velocity armed on the first visit
      B[2] = 1;
      obPutW(B + OWOBJ_VELXF, vel[0]); obPutW(B + OWOBJ_VELXI, vel[1]);
      obPutW(B + OWOBJ_VELYF, vel[2]); obPutW(B + OWOBJ_VELYI, vel[3]);
    }
    // 772A-7734: `$24` / `$2A` are the place; the fractions are the block's own (a spawned block's are its parent's, C2/048A)
    uint32_t x = ((uint32_t)h << 16 | obW(B + OWOBJ_XFRAC)) + ((uint32_t)obW(B + OWOBJ_VELXI) << 16 | obW(B + OWOBJ_VELXF));   // C2/0F38
    uint32_t y = ((uint32_t)v << 16 | obW(B + OWOBJ_YFRAC)) + ((uint32_t)obW(B + OWOBJ_VELYI) << 16 | obW(B + OWOBJ_VELYF));
    obPutW(B + OWOBJ_XFRAC, (uint16_t)x); obPutW(B + OWOBJ_XPOS, (uint16_t)(x >> 16));
    obPutW(B + OWOBJ_YFRAC, (uint16_t)y); obPutW(B + OWOBJ_YPOS, (uint16_t)(y >> 16));
    obPutW(ram + WR_BG3HOFS_SHADOW, (uint16_t)((x >> 16) + stepX));   // 7737-7747: back into $24, + $1BF1
    obPutW(ram + WR_BG3VOFS_SHADOW, (uint16_t)((y >> 16) + stepY));   // 773C-774F: $2A, + $1BF3
    return 1;
  }
  // C2/75CE / C2/7608 `INC $0022,X`: the counter is the block's, and C2/048A's MVN hands a spawned block its parent's
  // +05..+3F, so the drift starts at whatever phase the bootstrap's own +22 had when it ran op $35.
  const unsigned k = (obW(B + 0x22) + 1) & 0xFFFF;
  obPutW(B + 0x22, (uint16_t)k);
  if (cls == 0x75FD) {
    if ((k & 3) == 0) { h--; v++; }   // C2/7611-7615
    // C2/7627-7646: `ASL $1BF3 / LDA $7EA916 / ADC $1BF3`, wrapped back into [A925, A9A5) by one 0x80 -- the wave
    // table's window follows the camera's vertical step, so a band of mist keeps its line offset as it scrolls
    // (disasm/notes/ow_bg3_animator.md, "The wave's window follows the camera").
    { uint16_t t = (uint16_t)(c->waveTop + 2 * stepY);
      if (t < 0xA925) t = (uint16_t)(t + 0x80);
      else if (t >= 0xA9A5) t = (uint16_t)(t - 0x80);
      c->waveTop = t; }
  } else {
    if ((k & 3) == 0) h--;                  // C2/75D7-75D9
    if ((k & 7) == 0) v++;                  // C2/75DB-75E3
  }
  obPutW(ram + WR_BG3HOFS_SHADOW, (uint16_t)(h + stepX));   // C2/75E5-75F3 / C2/7617-7625
  obPutW(ram + WR_BG3VOFS_SHADOW, (uint16_t)(v + stepY));
  return 1;
}
// The validators' one-call frame (CtWorldCamFrame), on their own WRAM: the world-0 order, drift block before the lead's, so the
// visit consumes the previous frame's store and this frame's (dx,dy) is what the lead leaves for the next one.
static void owBg3Tick(CtWorldCam* c, uint8_t* ram, int b, int dx, int dy) {
  owBg3Drift(c, ram, (uint16_t)(ram[b] | (ram[b + 1] << 8)), ram + b);
  if (dx || dy) { obPutW(ram + WR_CAM_STEP_X, (uint16_t)dx); obPutW(ram + WR_CAM_STEP_Y, (uint16_t)dy); }
}

// The per-line BG3 H scroll: HDMA channel 1 to $2111 (DMAP $42, indirect, bank $7E), rebuilt each frame by C2/7759
// (world 2, table `$7E:8A35`) or C2/7652 (world 1, table `$7E:A918`) after the drift has moved `$24`. C2/7759's phase
// is the WRAM word $7E:01E2 (77C7-77D0). `wr` = the host's $7E to store it in (the object pass); NULL = a read-only
// caller (the validators' one-call frame), which steps the camera's own copy. disasm/notes/ow_bg3_animator.md sec. 6.
void owBg3WaveTick(CtWorldCam* c, const uint8_t* ram, uint8_t* wr) {
  uint16_t cls = 0;
  for (int b = OWOBJ_BASE; b < OWOBJ_END && !cls; b += OWOBJ_STRIDE) {
    uint16_t k = (uint16_t)(ram[b] | (ram[b + 1] << 8));
    if (k == 0x7759 || k == 0x7652) cls = k;
  }
  if (!cls) { c->bg3hLineOn = 0; return; }
  if (ram[WR_FORCE_BLANK] & 0x80) { c->bg3hLineOn = 0; return; }   // 7759 / 7652: `LDA $1C / BPL` else `TRB $4A #02`
  if (ram[WR_EPOCH_FLAGS] & 0x10) return;                          // `$0294 & 10`: nothing
  if (!c->waveInit) {                                      // the first visit: `INC $0002,X` / `STZ $0022,X`
    c->waveInit = 1;
    c->wavePhase = cls == 0x7759 ? (uint16_t)(ram[WR_BG3_WAVE_PHASE] | (ram[WR_BG3_WAVE_PHASE + 1] << 8)) : 0;
    if (cls == 0x7652) c->waveTop = 0xA925;                // C2/7673-7678 `LDA #A925 / STA $7EA916`
  }
  const uint16_t h = CtWorldScrollAt(ram, WR_BG3HOFS_SHADOW);   // `$24`
  uint16_t p = c->wavePhase;
  if (cls == 0x7759) {
    if (wr) p = (uint16_t)(wr[WR_BG3_WAVE_PHASE] | (wr[WR_BG3_WAVE_PHASE + 1] << 8));                 // 77C7 `LDA $0022,X`, X = $01C0
    for (int k = 0; k < 112; k++) {
      c->bg3hLine[2 * k] = h;
      c->bg3hLine[2 * k + 1] = (uint16_t)(h + owSine(p + k));
    }
    for (int l = 224; l < 240; l++) c->bg3hLine[l] = h;
    c->wavePhase = (uint16_t)(p + 4);
    if (wr) { wr[WR_BG3_WAVE_PHASE] = (uint8_t)(p + 4); wr[WR_BG3_WAVE_PHASE + 1] = (uint8_t)((p + 4) >> 8); }   // 77CC-77D0 `STA $0022,X`
  } else {
    uint16_t w[64];
    for (int k = 0; k < 64; k++) {                         // 76C9-76F0
      int v = owSine(p + 16 * k);
      uint16_t u = (uint16_t)((uint16_t)v >> 2);           // LSR / LSR
      if (v < 0) u |= 0xC000;                              // 76DB BPL / 76DF ORA #C000
      w[k] = (uint16_t)(h + u);                      // 76E6 ADC $24
    }
    // Each 64-line block reads the table from $A916 on (C2/0300-0312's four pointers; the table is the 64 words twice,
    // C2/76F2's MVN, so the read never leaves it).
    int top = (c->waveTop - 0xA925) >> 1;
    for (int l = 0; l < 240; l++) c->bg3hLine[l] = w[(top + (l & 63)) & 63];
    c->wavePhase = (uint16_t)(p + 1);
  }
  c->bg3hLineOn = 1;
}

// The scroll word alone: C2/0568 (H) / C2/066C (V) with no map to stream.
void owScrollWord(uint8_t* ram, int bg, int vert, int step) {
  const int a = (vert ? WR_BG1VOFS_SHADOW : WR_BG1HOFS_SHADOW) + bg * 2;
  uint16_t w = CtWorldScrollAt(ram, a);
  for (int n = step < 0 ? -step : step; n > 0; n--) w = stepWrap(w, step, vert ? 0x400 : 0x600);
  obPutW(ram + a, w);
}
void CtWorldCamFrame(CtWorldCam* c, uint8_t* ram, int dx, int dy) {
  for (int bg = 0; bg < 2; bg++) { owScrollWord(ram, bg, 0, dx); owScrollWord(ram, bg, 1, dy); }
  { int b = owBg3AnimatorBlock(ram);               // the world's own animator object, or none
    if (b) owBg3Tick(c, ram, b, dx, dy); }
  owBg3WaveTick(c, ram, NULL);                     // ...then the per-line BG3 H table, from the moved $24
}

// ---------------------------------------------------------------------------
// Tilemap streaming (see world.h). Per-BG WRAM tables:
static const int OW_DEFS[2] = { 0x3000, 0x3800 };  // 256 block defs x 4 chip words [TL,TR,BL,BR]
static const int OW_GRID[2] = { 0x4000, 0x5800 };  // 96x64 block grid

void CtWorldStreamSeed(CtWorldStream* st, const uint8_t* ram, const uint16_t* vram) {
  memcpy(st->tilemap[0], vram + 0x6000, sizeof(st->tilemap[0]));
  memcpy(st->tilemap[1], vram + 0x6800, sizeof(st->tilemap[1]));
  memcpy(st->staging, ram + WR_VRAM_STAGING, sizeof(st->staging));   // the $E0 ring image (stale bytes)
  st->stageOff = 0;
}

static uint16_t owDefWord(const uint8_t* ram, int bg, int block, int off) {
  int a = OW_DEFS[bg] + block * 8 + off;
  return (uint16_t)(ram[a] | (ram[a + 1] << 8));
}

static void owTilemapBuildBg(CtWorldStream* st, uint8_t* ram, int bg);
static void owRebuildScratch(uint8_t* ram, int bg);
void CtWorldTilemapBuild(CtWorldStream* st, uint8_t* ram) {
  // The loader's first step, C2/23A8 JSR C2/26A8: all of VRAM cleared by one fixed DMA (source C2:26D4 = 00, 64 KB), so
  // the cells C2/09C5 does not write are 0000.
  memset(st->tilemap, 0, sizeof(st->tilemap));
  memset(st->staging, 0, sizeof(st->staging));
  st->stageOff = 0;
  for (int bg = 0; bg < 2; bg++) owTilemapBuildBg(st, ram, bg);
  st->nPend = 0;
  // C2/2C7D-2C88 (and 2CB3-2CBE): `LDA #01 / STA $00 / JSR C2/09C5 / LDA #02 / STA $00 / JSR C2/09C5` -- the two
  // rebuilds leave their direct-page words (owRebuildScratch), the second over the first.
  if (ram) { owRebuildScratch(ram, 0); owRebuildScratch(ram, 1); }
}
// The whole world: its block grids and the blocks' four chip words. Read-only on the RAM.
void CtWorldLandBlocks(const uint8_t* ram, const uint8_t* const ext[2], uint8_t (*block)[CT_WORLD_COLS / 2 * CT_WORLD_ROWS / 2], uint16_t (*def)[256][4]) {
  for (int bg = 0; bg < 2; bg++) {
    memcpy(block[bg], ram + OW_GRID[bg], 96 * 64);
    if (ext[bg]) for (int o = 0; o < 96 * 64; o++) if (!ram[OW_GRID[1] + o]) block[bg][o] = ext[bg][o];   // (past the map's patch: the extension's)
    for (int b = 0; b < 256; b++) for (int k = 0; k < 4; k++) def[bg][b][k] = owDefWord(ram, bg, b, k * 2);
  }
}
static void owTilemapBuildBg(CtWorldStream* st, uint8_t* ram, int bg) {
  {
    // C2/09C5's own extent: 18 blocks across (`LDA #0012 / STA $02`, C2/0A41) by 16 down (C2/0A6C `LDA #0010`), from the
    // block that holds the cell left of / above the cursor (`$0C` / `$0E`, C2/0A15-0A3F); the other columns keep what
    // VRAM held. disasm/notes/ow_objvm.md, "C2/09C5's extent".
    // The camera words come from the cursors (09DB `LDA $E3,X / ASL x3 / STA $20,X`, 09E2 `LDA $E7,X / ASL x3 / STA $26,X`).
    const uint16_t H = (uint16_t)(CtWorldScrollAt(ram, WR_VIEW_COL + bg * 2) << 3), V = (uint16_t)(CtWorldScrollAt(ram, WR_VIEW_ROW + bg * 2) << 3);
    obPutW(ram + WR_BG1HOFS_SHADOW + bg * 2, H); obPutW(ram + WR_BG1VOFS_SHADOW + bg * 2, V);
    int baseC = (H >> 3) - (((H >> 3) & 1) ? 1 : 2), baseR = (V >> 3) - (((V >> 3) & 1) ? 1 : 2);
    for (int i = 0; i < 36; i++) {
      int wcol = ((baseC + i) % 192 + 192) % 192;
      int tc = (baseC + i) & 0x3F;
      int adj = (tc & 0x1F) + ((tc & 0x20) << 5);
      for (int j = 0; j < 32; j++) {
        int wrow = ((baseR + j) % 128 + 128) % 128;
        int tr = (baseR + j) & 0x1F;
        int block = ram[OW_GRID[bg] + (wrow >> 1) * 96 + (wcol >> 1)];
        uint16_t wv = owDefWord(ram, bg, block, ((wrow & 1) * 2 + (wcol & 1)) * 2);
        st->tilemap[bg][adj + tr * 0x20] = wv;
        // C2/0AAE stages each block column through `STA ($E0),Y` -- the left tile column at Y = 2 * row, the right at
        // + $40 -- and C2/0ADC sends the two $40-byte halves itself (C2/0B08-0B4A), `$E0` unmoved: the ring keeps the
        // 18th block column's words, which a later row's whole-slot DMA carries into the columns it does not stage.
        if (i >= 34) {
          int so = (i - 34) * 0x40 + tr * 2;
          if (st->stageOff + so + 1 < (int)sizeof(st->staging)) {
            st->staging[st->stageOff + so] = (uint8_t)wv; st->staging[st->stageOff + so + 1] = (uint8_t)(wv >> 8); }
          if (ram) { unsigned e0 = (unsigned)(ram[0xE0] | (ram[0xE1] << 8));
                     if (e0 >= WR_VRAM_STAGING && e0 + so + 1 <= 0xFFFF) { ram[e0 + so] = (uint8_t)wv; ram[e0 + so + 1] = (uint8_t)(wv >> 8); } }
        }
      }
    }
  }
}

static void owStageWrite(CtWorldStream* st, int off, uint16_t w) {
  st->staging[st->stageOff + off] = (uint8_t)w;
  st->staging[st->stageOff + off + 1] = (uint8_t)(w >> 8);
}
// The streaming's RAM as the ROM leaves it: the steppers (C2/0568 / C2/066C), the writers (C2/0773 / 07C2 / 0843 /
// 088F with C2/0811 / 08DB) and the queues (C2/090D / 0961) stage words through ($06) = $E0 and append DMA records to
// the NMI queue at $60 + $5F (drained by C2/0405, CtWorldNmiVramQueue). Kept because C3/02DD (the seed) folds $0008
// into $0386 (disasm/notes/sequence_table.md 11.13).
static void owW16r(uint8_t* ram, int a, unsigned v) { ram[a] = (uint8_t)v; ram[a + 1] = (uint8_t)(v >> 8); }
static unsigned owR16r(const uint8_t* ram, int a) { return (unsigned)(ram[a] | (ram[a + 1] << 8)); }
static void owStageRam(uint8_t* ram, int y, uint16_t w) {           // `STA ($06),Y`, $06 = $E0, DB = $7E
  unsigned a = (owR16r(ram, 0x06) + (unsigned)y) & 0xFFFF;
  ram[a] = (uint8_t)w; ram[(a + 1) & 0xFFFF] = (uint8_t)(w >> 8);
}

// Column writer C2/0773 (left tile-col: chips +0/+4) / C2/07C2 (right: +2/+6) + queue C2/090D.
// 30 words into the 64-byte staging slot at offsets ((bgV-8)/8 + k)*2 mod 64; the DMA then
// uploads the whole slot to VRAM column (pixX/8 mod 64) rows 0-31 (VMAIN 0x81).
static void owStreamCol(CtWorldStream* st, uint8_t* ram, int bg, int mcol, int mrow,
                        int offTop, int offBot, uint16_t vshadow, uint16_t pixX) {
  int gridRow = mrow * 0x60;
  int gridCol = OW_GRID[bg] + mcol;
  int phase = (CtWorldScrollAt(ram, WR_VIEW_ROW + bg * 2) & 1) ? 0 : 1;            // C2/082D: sub-row alignment
  int so = ((vshadow - 8) & 0xF8) >> 2;
  // C2/0811: $19 = $0A << 6, $04 = $0A * 96, $02 = $13 + $08, $06 = $E0, $08 = the phase, $0A = the slot
  owW16r(ram, 0x19, (unsigned)(mrow << 6) & 0xFFFF); owW16r(ram, 0x04, (unsigned)gridRow);
  owW16r(ram, 0x02, (owR16r(ram, 0x13) + (unsigned)mcol) & 0xFFFF); owW16r(ram, 0x06, owR16r(ram, 0xE0));
  owW16r(ram, 0x08, (unsigned)phase); owW16r(ram, 0x0A, (unsigned)so);
  owW16r(ram, 0x19, 0x1E);                         // C2/077F / 07CE LDA #001E / STA $19
  for (int i = 0; i < 30; i++) {
    int block = ram[gridCol + gridRow];
    uint16_t w;
    if ((phase & 1) == 0) w = owDefWord(ram, bg, block, offTop);
    else { w = owDefWord(ram, bg, block, offBot); gridRow += 0x60; if (gridRow >= 0x1800) gridRow = 0; }
    owStageWrite(st, so, w);
    owStageRam(ram, so, w);                        // `STA ($06),Y`
    so = (so + 2) & 0x3F;
    phase++;
  }
  owW16r(ram, 0x04, (unsigned)gridRow); owW16r(ram, 0x0A, (unsigned)so);   // the loop's $04 / $0A / $08 / $19
  owW16r(ram, 0x08, (unsigned)phase); owW16r(ram, 0x19, 0);
  int col = (pixX >> 3) & 0x3F;
  int adj = col < 0x20 ? col : col + 0x3E0;        // second 32x32 screen at +0x400
  { // C2/090D: $08 = the VRAM word (+ $16), then one record at $60 + $5F: source $E0 (bank 7E), the word, $40 bytes, VMAIN $81
    unsigned vw = ((unsigned)adj + owR16r(ram, 0x16)) & 0xFFFF;
    owW16r(ram, 0x08, vw);
    uint8_t x = ram[0x5F];
    ram[(uint8_t)(0x62 + x)] = 0x7E; ram[(uint8_t)(0x67 + x)] = 0x81;
    unsigned e0 = owR16r(ram, 0xE0);
    ram[(uint8_t)(0x60 + x)] = (uint8_t)e0; ram[(uint8_t)(0x61 + x)] = (uint8_t)(e0 >> 8);
    ram[(uint8_t)(0x63 + x)] = (uint8_t)vw; ram[(uint8_t)(0x64 + x)] = (uint8_t)(vw >> 8);
    ram[(uint8_t)(0x65 + x)] = 0x40; ram[(uint8_t)(0x66 + x)] = 0x00;
    ram[0x5F] = (uint8_t)(x + 8); ram[0x5E] = 0;   // 094E / 0951 (the INC $5E at 0925 undone by the STZ)
    owW16r(ram, 0xE0, (e0 + 0x40) & 0xFFFF);        // 0956-095D
  }
  if (st->nPend < 8) {
    st->pend[st->nPend].bg = (uint8_t)bg; st->pend[st->nPend].isRow = 0;
    st->pend[st->nPend].addr = (uint16_t)adj; st->pend[st->nPend].stage = st->stageOff;
    st->nPend++;
  }
  st->stageOff += 0x40;
}

// Row writer C2/0843 (top tile-row: chips +0/+2) / C2/088F (bottom: +4/+6) + queue C2/0961.
// 34 words into the 128-byte slot at offsets ((bgH-8)/8 + k)*2 mod 128; the DMA uploads bytes
// 0-0x3F to the row in screen 0 and 0x40-0x7F to screen 1 (two entries, VMAIN 0x80).
static void owStreamRow(CtWorldStream* st, uint8_t* ram, int bg, int mcolStart, int mrow,
                        int offL, int offR, uint16_t hshadow, uint16_t pixY) {
  int g4 = mcolStart;
  int rowPtr = OW_GRID[bg] + mrow * 0x60;
  int phase = (CtWorldScrollAt(ram, WR_VIEW_COL + bg * 2) & 1) ? 0 : 1;            // C2/08F7: sub-col alignment
  int so = ((hshadow - 8) & 0x1F8) >> 2;
  // C2/08DB: $04 = $08, $19 = $0A << 6, $02 = $0A * 96 + $13, $06 = $E0, $08 = the phase, $0A = the slot
  owW16r(ram, 0x04, (unsigned)g4); owW16r(ram, 0x19, (unsigned)(mrow << 6) & 0xFFFF);
  owW16r(ram, 0x02, ((unsigned)(mrow * 96) + owR16r(ram, 0x13)) & 0xFFFF); owW16r(ram, 0x06, owR16r(ram, 0xE0));
  owW16r(ram, 0x08, (unsigned)phase); owW16r(ram, 0x0A, (unsigned)so);
  owW16r(ram, 0x19, 0x22);                         // C2/084F / 089B LDA #0022 / STA $19
  for (int i = 0; i < 34; i++) {
    int block = ram[rowPtr + g4];
    uint16_t w;
    if ((phase & 1) == 0) w = owDefWord(ram, bg, block, offL);
    else { w = owDefWord(ram, bg, block, offR); g4++; if (g4 >= 0x60) g4 = 0; }
    owStageWrite(st, so, w);
    owStageRam(ram, so, w);                        // `STA ($06),Y`
    so = (so + 2) & 0x7F;
    phase++;
  }
  owW16r(ram, 0x04, (unsigned)g4); owW16r(ram, 0x0A, (unsigned)so);
  owW16r(ram, 0x08, (unsigned)phase); owW16r(ram, 0x19, 0);
  int base = (pixY & 0xF8) << 2;                   // row*32 words (mod 32 rows)
  { // C2/0961: $08 = the word (+ $16), $0A = $08 + $400; two records (the two screens), VMAIN $80, $40 bytes each
    unsigned w0 = ((unsigned)base + owR16r(ram, 0x16)) & 0xFFFF, w1 = (w0 + 0x400) & 0xFFFF;
    owW16r(ram, 0x08, w0); owW16r(ram, 0x0A, w1);
    uint8_t x = ram[0x5F];
    unsigned e0 = owR16r(ram, 0xE0);
    ram[(uint8_t)(0x62 + x)] = 0x7E; ram[(uint8_t)(0x6A + x)] = 0x7E;
    ram[(uint8_t)(0x67 + x)] = 0x80; ram[(uint8_t)(0x6F + x)] = 0x80;
    ram[(uint8_t)(0x65 + x)] = 0x40; ram[(uint8_t)(0x66 + x)] = 0x00;
    ram[(uint8_t)(0x6D + x)] = 0x40; ram[(uint8_t)(0x6E + x)] = 0x00;
    ram[(uint8_t)(0x60 + x)] = (uint8_t)e0; ram[(uint8_t)(0x61 + x)] = (uint8_t)(e0 >> 8);
    ram[(uint8_t)(0x68 + x)] = (uint8_t)(e0 + 0x40); ram[(uint8_t)(0x69 + x)] = (uint8_t)((e0 + 0x40) >> 8);
    ram[(uint8_t)(0x63 + x)] = (uint8_t)w0; ram[(uint8_t)(0x64 + x)] = (uint8_t)(w0 >> 8);
    ram[(uint8_t)(0x6B + x)] = (uint8_t)w1; ram[(uint8_t)(0x6C + x)] = (uint8_t)(w1 >> 8);
    ram[0x5F] = (uint8_t)(x + 0x10); ram[0x5E] = 0;   // 09B2 / 09B5
    owW16r(ram, 0xE0, (e0 + 0x80) & 0xFFFF);          // 09BA-09C1
  }
  if (st->nPend < 8) {
    st->pend[st->nPend].bg = (uint8_t)bg; st->pend[st->nPend].isRow = 1;
    st->pend[st->nPend].addr = (uint16_t)base; st->pend[st->nPend].stage = st->stageOff;
    st->nPend++;
  }
  st->stageOff += 0x80;
}

// The dispatcher's entry, as its callers make it (C2/468A.. / C2/168A.. / C2/3702..: `STA $01` the step, `STA $00` the
// layer, then C2/0568 / C2/066C): $0E = (layer - 1) * 2 and the three table words, every call -- a zero step included.
void owDispatchScratch(uint8_t* ram, int bg, int step) {
  ram[0x00] = (uint8_t)(bg + 1); ram[0x01] = (uint8_t)step;
  int x = bg * 2;
  owW16r(ram, 0x0E, (unsigned)x);                                    // 0571-0573 DEC / ASL / STA $0E
  owW16r(ram, 0x10, owRomW(0x0556 + x)); owW16r(ram, 0x13, owRomW(0x055C + x)); owW16r(ram, 0x16, owRomW(0x0562 + x));
}
static void owCellPut(uint8_t* ram, int a, unsigned v) { ram[a] = (uint8_t)v; ram[a + 1] = (uint8_t)(v >> 8); }
// H scroll-step loop with streaming (C2/0607 inc / C2/059D dec).
void owStepH(CtWorldStream* st, uint8_t* ram, int bg, int step) {
  int n = step < 0 ? -step : step, x = bg * 2;
  uint16_t h = CtWorldScrollAt(ram, 0x20 + x); const uint16_t v = CtWorldScrollAt(ram, 0x26 + x);
  int col = CtWorldScrollAt(ram, WR_VIEW_COL + x); const int row = CtWorldScrollAt(ram, WR_VIEW_ROW + x);   // the cursors $E3,X / $E7,X
  if (n) owW16r(ram, 0x0C, (unsigned)n);           // 05A6 / 060C STA $0C
  for (int i = 0; i < n; i++) {
    if (step > 0) {
      uint16_t val = (uint16_t)(h + 1); if (val >= 0x600) val = 0;
      h = val; owCellPut(ram, 0x20 + x, val);     // 0619 STA $20,X
      if ((val & 7) == 0) {                        // C2/0625: cursor++ + stream the right-entering col
        if (++col >= 0xC0) col = 0;
        owCellPut(ram, WR_VIEW_COL + x, (unsigned)col);      // 062F STA $00E3,X
        int colpx8 = col + 0x20; if (colpx8 >= 0xC0) colpx8 -= 0xC0;
        int r = row - 1; if (r < 0) r = 0x7F;
        owW16r(ram, 0x08, (unsigned)(colpx8 >> 1)); owW16r(ram, 0x0A, (unsigned)(r >> 1));   // 0640 / 064C
        if ((val & 8) == 0) owStreamCol(st, ram, bg, colpx8 >> 1, r >> 1, 0, 4, v, (uint16_t)(val + 0x100));
        else                owStreamCol(st, ram, bg, colpx8 >> 1, r >> 1, 2, 6, v, (uint16_t)(val + 0x100));
      }
    } else {
      if ((h & 7) == 0) { if (--col < 0) col = 0xBF;
                           owCellPut(ram, WR_VIEW_COL + x, (unsigned)col); }            // 05BA STA $00E3,X
      int sval = (int)h - 1; if (sval < 0) sval = 0x5FF;
      uint16_t val = (uint16_t)sval;
      h = val; owCellPut(ram, 0x20 + x, val);     // 05C5 STA $20,X
      if ((val & 7) == 0) {                        // C2/05D1: stream the left-entering col
        int cc = col - 1; if (cc < 0) cc = 0xBF;
        int r = row - 1; if (r < 0) r = 0x7F;
        owW16r(ram, 0x08, (unsigned)(cc >> 1)); owW16r(ram, 0x0A, (unsigned)(r >> 1));        // 05DB / 05E7
        if ((val & 8) != 0) owStreamCol(st, ram, bg, cc >> 1, r >> 1, 0, 4, v, (uint16_t)(val - 8));
        else                owStreamCol(st, ram, bg, cc >> 1, r >> 1, 2, 6, v, (uint16_t)(val - 8));
      }
    }
    owW16r(ram, 0x0C, (unsigned)(n - 1 - i));      // 05CC / 0620 DEC $0C
  }
}

// V scroll-step loop with streaming (C2/070B inc / C2/06A1 dec).
void owStepV(CtWorldStream* st, uint8_t* ram, int bg, int step) {
  int n = step < 0 ? -step : step, x = bg * 2;
  uint16_t v = CtWorldScrollAt(ram, 0x26 + x); const uint16_t h = CtWorldScrollAt(ram, 0x20 + x);
  int row = CtWorldScrollAt(ram, WR_VIEW_ROW + x); const int col = CtWorldScrollAt(ram, WR_VIEW_COL + x);   // the cursors $E7,X / $E3,X
  if (n) owW16r(ram, 0x0C, (unsigned)n);           // 06AA / 0710 STA $0C
  for (int i = 0; i < n; i++) {
    if (step > 0) {
      uint16_t val = (uint16_t)(v + 1); if (val >= 0x400) val = 0;
      v = val; owCellPut(ram, 0x26 + x, val);     // 071D STA $26,X
      if ((val & 7) == 0) {                        // C2/0729: cursor++ + stream the bottom-entering row
        if (++row >= 0x80) row = 0;
        owCellPut(ram, WR_VIEW_ROW + x, (unsigned)row);      // 0733 STA $00E7,X
        int cc = col - 1; if (cc < 0) cc = 0xBF;
        int rr = row + 0x1C; if (rr >= 0x80) rr -= 0x80;
        owW16r(ram, 0x08, (unsigned)(cc >> 1)); owW16r(ram, 0x0A, (unsigned)(rr >> 1));       // 0740 / 0753
        if ((val & 8) == 0) owStreamRow(st, ram, bg, cc >> 1, rr >> 1, 0, 2, h, (uint16_t)(val + 0xE0));
        else                owStreamRow(st, ram, bg, cc >> 1, rr >> 1, 4, 6, h, (uint16_t)(val + 0xE0));
      }
    } else {
      if ((v & 7) == 0) { if (--row < 0) row = 0x7F;
                           owCellPut(ram, WR_VIEW_ROW + x, (unsigned)row); }            // 06BE STA $00E7,X
      int sval = (int)v - 1; if (sval < 0) sval = 0x3FF;
      uint16_t val = (uint16_t)sval;
      v = val; owCellPut(ram, 0x26 + x, val);     // 06C9 STA $26,X
      if ((val & 7) == 0) {                        // C2/06D5: stream the top-entering row (halves inverted)
        int cc = col - 1; if (cc < 0) cc = 0xBF;
        int rr = row - 1; if (rr < 0) rr = 0x7F;
        owW16r(ram, 0x08, (unsigned)(cc >> 1)); owW16r(ram, 0x0A, (unsigned)(rr >> 1));       // 06DF / 06EB
        if ((val & 8) == 0) owStreamRow(st, ram, bg, cc >> 1, rr >> 1, 4, 6, h, (uint16_t)(val - 8));
        else                owStreamRow(st, ram, bg, cc >> 1, rr >> 1, 0, 2, h, (uint16_t)(val - 8));
      }
    }
    owW16r(ram, 0x0C, (unsigned)(n - 1 - i));      // 06D0 / 0724 DEC $0C
  }
}

// ---------------------------------------------------------------------------
// The ambient-object script VM (see world.h). Helpers operate on an object block B (a pointer
// into ram at $0B30 + n*0x40) with the script blob mapped at ram[0x10000 + ptr] (bank $7F).

static void obAdd32(uint8_t* frac, uint8_t* px, uint16_t vfrac, uint16_t vint) {
  uint32_t f = obW(frac) + vfrac;
  obPutW(frac, (uint16_t)f);
  obPutW(px, (uint16_t)(obW(px) + vint + (f >> 16)));
}
void obWrapWorld(uint8_t* B) {               // C2/1CB8: x into [0,0x600), y &= 0x3FF
  uint16_t x = obW(B + OWOBJ_XPOS);
  if (x & 0x8000) x = (uint16_t)(x + 0x600);
  else if (x >= 0x600) x = (uint16_t)(x - 0x600);
  obPutW(B + OWOBJ_XPOS, x);
  obPutW(B + OWOBJ_YPOS, obW(B + OWOBJ_YPOS) & 0x3FF);
}
void obNeg32(uint8_t* frac, uint8_t* iw) {   // C2/1C84/1C9E: 32-bit negate
  uint32_t v = obW(frac) | ((uint32_t)obW(iw) << 16);
  v = 0u - v;
  obPutW(frac, (uint16_t)v); obPutW(iw, (uint16_t)(v >> 16));
}
void obIntegrate(uint8_t* B) {               // C2/0F38 both axes + world wrap
  obAdd32(B + OWOBJ_XFRAC, B + OWOBJ_XPOS, obW(B + OWOBJ_VELXF), obW(B + OWOBJ_VELXI));
  obAdd32(B + OWOBJ_YFRAC, B + OWOBJ_YPOS, obW(B + OWOBJ_VELYF), obW(B + OWOBJ_VELYI));
  obWrapWorld(B);
}
// C2/0E1D -- the anim sub-VM. $52/$54 = a long pointer from the object's +0B/+0C (script) and +0D (bank); each opcode
// dispatches through the 8-entry table at C2/0E4A and the handler returns the bytes to advance. A return of 0 parks
// the pointer on that opcode (how a frame is held). disasm/notes/ow_objvm.md has the table.

// ---- The per-frame draw list (C2/0C4D -> C2/0B53 -> C2/0CEA) ----
// Only anim op 4 puts an object on the frame's list (C2/0B53, sorted in by C2/0B98); C2/032B empties the list every
// frame and C2/0336 drains it into the OAM shadow. The port keeps the per-block result (g_owShown, the visibility
// gate) and the list itself in WRAM: its order is the OAM order. disasm/notes/ow_placard_draw_list.md.
#define OW_DRAWLIST_N  ((OWOBJ_END - OWOBJ_BASE) / OWOBJ_STRIDE)
static uint16_t g_owShownDesc[OW_DRAWLIST_N];   // the descriptor each block enqueued this frame
static uint8_t  g_owShown[OW_DRAWLIST_N];       // 1 = on the list this frame
// The list: 64 nodes of 16 bytes at $7E:B000 -- +00 prev, +02 next, +04 X, +06 Y, +08 attr (the block's +0F),
// +09 tile base (+10, a word), +0B descriptor (a word), +0D its bank. Head at $B500 (self-linked when empty),
// free list at $B504, and at $B400 the prev/next template the reset copies back.
#define OWL_HEAD WR_DRAW_LIST_HEAD
#define OWL_FREE WR_DRAW_FREE_HEAD
static uint16_t owlW(const uint8_t* ram, uint16_t a) { return (uint16_t)(ram[a] | (ram[a + 1] << 8)); }
static void owlPut(uint8_t* ram, uint16_t a, uint16_t v) { ram[a] = (uint8_t)v; ram[a + 1] = (uint8_t)(v >> 8); }
static void owRandomPlaceClear(void);
void CtWorldDrawListInit(uint8_t* ram) {        // C2/0BF6, the world load (C2:23AE): the template at $B400
  owRandomPlaceClear();
  if (!ram) return;
  owlPut(ram, WR_DRAW_LINKS_FREE, OWL_FREE);    // 0BFD: node 0's prev is the free-list head
  for (int i = 1; i < 64; i++) owlPut(ram, (uint16_t)(WR_DRAW_LINKS_FREE + i * 4), (uint16_t)(WR_DRAW_NODES + (i - 1) * 0x10));
  for (int i = 0; i < 63; i++) owlPut(ram, (uint16_t)(WR_DRAW_LINKS_FREE + 2 + i * 4), (uint16_t)(WR_DRAW_NODES + 0x10 + i * 0x10));
  owlPut(ram, (uint16_t)(WR_DRAW_LINKS_FREE + 2 + 63 * 4), OWL_FREE);   // 0C45: the last node's next is the free-list head
}
void CtWorldDrawListReset(uint8_t* ram) {       // C2/0C4D, at C2/032B
  memset(g_owShown, 0, sizeof g_owShown);
  memset(g_owShownDesc, 0, sizeof g_owShownDesc);
  if (!ram) return;
  owlPut(ram, OWL_HEAD, OWL_HEAD); owlPut(ram, OWL_HEAD + 2, OWL_HEAD);   // 0C54: the list, empty
  owlPut(ram, OWL_FREE, WR_DRAW_NODES + 63 * 0x10); owlPut(ram, OWL_FREE + 2, WR_DRAW_NODES);   // 0C5E: every node free
  for (int i = 0; i < 64; i++) {                // 0C6D: prev/next of all 64 nodes from the template
    owlPut(ram, (uint16_t)(WR_DRAW_NODES + i * 0x10), owlW(ram, (uint16_t)(WR_DRAW_LINKS_FREE + i * 4)));
    owlPut(ram, (uint16_t)(WR_DRAW_NODES + 2 + i * 0x10), owlW(ram, (uint16_t)(WR_DRAW_LINKS_FREE + 2 + i * 4)));
  }
  ram[0x08] = 0; ram[0x09] = 0;                 // 0C73 `LDA #0008 / STA $08` .. 0CE4 `DEC $08 / BNE`: eight rows, 0000 left
}
// (the widescreen's picture; the game reads none of it) the blocks whose place is a random one over the 256 columns
// (C2/7A0C, C2/7A31): 1999's rain of fire. A child started from one stands at its place, so it is one too.
static uint8_t g_owRandomPlace[64];
static int owBlockIndex(const uint8_t* ram, const uint8_t* B) {
  if (!ram || !B) return -1;
  ptrdiff_t off = B - (ram + OWOBJ_BASE);
  if (off < 0 || off >= (OWOBJ_END - OWOBJ_BASE) || (off % OWOBJ_STRIDE)) return -1;
  return (int)(off / OWOBJ_STRIDE);
}
static void owRandomPlaceClear(void) { memset(g_owRandomPlace, 0, sizeof g_owRandomPlace); }
void CtWorldRandomPlace(const uint8_t* ram, const uint8_t* B, int on) {
  const int i = owBlockIndex(ram, B);
  if (i >= 0) g_owRandomPlace[i] = (uint8_t)on;
}
static void owRandomPlaceToChild(const uint8_t* ram, const uint8_t* B, const uint8_t* child) {
  const int i = owBlockIndex(ram, B);
  CtWorldRandomPlace(ram, child, i >= 0 && g_owRandomPlace[i]);
}
// (the picture's record) what each list node was filled from: its block, and that block's class and place in the party then
// -- a script may end, and the block go to another object, before the list is drawn.
static struct { int16_t blk; uint16_t cls; uint8_t slot, randomPlace; } g_owNode[CT_WORLD_LIST_MAX];
static int g_owOamLost;
int CtWorldOamLost(void) { return g_owOamLost; }
static uint8_t owPartySlot(const uint8_t* B) {
  const uint16_t c = obW(B);
  return c == OWOBJ_CLASS_FOLLOWER || c == OWOBJ_CLASS_DACTYL_MATE || c == OWOBJ_CLASS_DACTYL_MATE_SHADE ? B[OWOBJ_SLOT] : 0;
}
static void owDrawListEnqueue(uint8_t* ram, const uint8_t* B, uint16_t desc) {   // C2/0B53
  int i = owBlockIndex(ram, B);
  if (i < 0) return;
  g_owShown[i] = 1; g_owShownDesc[i] = desc;
  // 0B5C: unlink the free list's first node
  uint16_t x = owlW(ram, OWL_FREE + 2);
  if (x == OWL_FREE) { g_owOamLost++; return; }            // all 64 nodes in use (the ROM does not check)
  if (x >= WR_DRAW_NODES && x < WR_DRAW_LINKS_FREE) {
    const int k = (x - WR_DRAW_NODES) >> 4;
    g_owNode[k].blk = (int16_t)i; g_owNode[k].cls = obW(B); g_owNode[k].slot = owPartySlot(B);
    g_owNode[k].randomPlace = g_owRandomPlace[i];
  }
  uint16_t y = owlW(ram, x);                               // 0B62 LDY $0000,X   (its prev)
  owlPut(ram, (uint16_t)(y + 2), owlW(ram, (uint16_t)(x + 2)));   // 0B65 prev.next = x.next
  y = owlW(ram, (uint16_t)(x + 2));
  owlPut(ram, y, owlW(ram, x));                            // 0B6C next.prev = x.prev
  // 0B72: the object's position, descriptor, tile base, bank and attr into the node
  owlPut(ram, (uint16_t)(x + 4), (uint16_t)(B[OWOBJ_XPOS] | (B[OWOBJ_XPOS + 1] << 8)));
  owlPut(ram, (uint16_t)(x + 6), (uint16_t)(B[OWOBJ_YPOS] | (B[OWOBJ_YPOS + 1] << 8)));
  owlPut(ram, (uint16_t)(x + 0x0B), desc);
  owlPut(ram, (uint16_t)(x + 0x09), (uint16_t)(B[0x10] | (B[0x11] << 8)));
  ram[x + 0x0D] = B[OWOBJ_ANIMBK];                         // 0B8D LDA $57 -- the anim bank C2/0EC9 staged
  ram[x + 0x08] = B[OWOBJ_ATTR];                           // 0B92
  // 0B98: where it goes. Attr bit 0 = a front node: after the other front nodes, before everything else.
  // Otherwise bit 7 of the tile base's high byte sends it to the tail; the rest are kept in descending Y
  // (the later of two equal Ys goes behind), skipping front nodes.
  // (The ROM's walks are unbounded; here they stop after the 64 nodes.)
  y = OWL_HEAD;
  if (ram[x + 0x08] & 0x01) {
    for (int g = 0; g < 64; g++) { y = owlW(ram, (uint16_t)(y + 2)); if (y == OWL_HEAD || !(owlW(ram, (uint16_t)(y + 8)) & 1)) break; }
  } else if (!(ram[x + 0x0A] & 0x80)) {
    for (int g = 0; g < 64; g++) {
      y = owlW(ram, (uint16_t)(y + 2));
      if (y == OWL_HEAD) break;
      if (owlW(ram, (uint16_t)(y + 8)) & 1) continue;
      uint16_t ny = owlW(ram, (uint16_t)(x + 6)), oy = owlW(ram, (uint16_t)(y + 6));
      if (ny == oy || ny < oy) continue;                 // 0BD5 BEQ / 0BD7 BCC
      break;
    }
  }
  // 0BD9: insert x before y
  uint16_t p = owlW(ram, y);
  owlPut(ram, (uint16_t)(x + 2), owlW(ram, (uint16_t)(p + 2)));
  owlPut(ram, (uint16_t)(p + 2), x);
  y = owlW(ram, (uint16_t)(x + 2));
  owlPut(ram, x, owlW(ram, y));
  owlPut(ram, y, x);
}

// ---- The OAM shadow (C2/034D, C2/0CEA -> C2/0D08) ----
// C2/034D parks every OAM entry; after the object pass C2/0CEA walks the list and C2/0D08 decodes each node's
// descriptor into entries at $7E:0700 + 4*$4D, which the next NMI DMAs to OAM (C2/0184). The decoder's direct-page
// words are written as the ROM writes them: C3/02DD (the seed) folds $0008 into $0386. ow_placard_draw_list.md.
static void owW16s(uint8_t* ram, int a, unsigned v) { ram[a] = (uint8_t)v; ram[a + 1] = (uint8_t)(v >> 8); }
static CtFrameWorldFigs g_owFigs;
const CtFrameWorldFigs* CtWorldOamFigs(void) { return &g_owFigs; }
static CtWorldPiece g_owWide[CT_OW_WIDE_MAX];
static int g_owWideN;
// The widescreen mod's ghosts (picture only, host_world.c owGhosts): each block the build drew, as it stood when drawn, and
// whether its script stood on op 0x31 (move + animate). A gull's flight is `31 01 / 34 A1 78 / 23 00 00 FB`: one step of
// its velocity and anim sub-VM a frame, until C2/78A1 finds it off the view and the script ends it.
static uint8_t g_owWideBlk[64][OWOBJ_STRIDE];
static uint8_t g_owWideFlies[64];
static const uint8_t* obScript(const uint8_t* ram, uint8_t bank, uint16_t pc, uint8_t* buf);
int CtWorldOamBlock(int blk, uint8_t* out) {
  if (blk < 0 || blk >= 64) return 0;
  memcpy(out, g_owWideBlk[blk], OWOBJ_STRIDE);
  return g_owWideFlies[blk];
}
int CtWorldOamWide(const CtWorldPiece** out) { *out = g_owWide; return g_owWideN; }
void CtWorldOamBuild(uint8_t* ram) {
  if (!ram) return;
  const uint16_t scrollH = CtWorldScrollAt(ram, WR_BG2HOFS_SHADOW), scrollV = CtWorldScrollAt(ram, WR_BG2VOFS_SHADOW);
  g_owFigs.n = 0; g_owWideN = 0;
  ram[0x4D] = 0;                                          // C2/032E STZ $4D (the high byte $4E is the object cursor)
  for (int i = 0; i < 128; i++) ram[WR_OAM_SHADOW + 1 + i * 4] = 0xE0;   // C2/034D
  memset(ram + BR_OAM_HIGH_TABLE, 0, 0x20);
  for (uint16_t n = owlW(ram, OWL_HEAD + 2), guard = 0; n != OWL_HEAD && guard < 64; n = owlW(ram, (uint16_t)(n + 2)), guard++) {
    uint16_t desc = owlW(ram, (uint16_t)(n + 0x0B));
    uint8_t bank = ram[n + 0x0D];
    owW16s(ram, 0x10, n);                                  // 0CFA STX $10
    owW16s(ram, 0x55, desc); ram[0x57] = bank;            // 0D08 LDY $000B,X / STY $55 ; 0D0D LDA $000D,X / STA $57
    const uint8_t* d = owAnimPtr(ram, bank, desc);
    if (!d) continue;
    int count = d[0];
    ram[0x00] = (uint8_t)count; ram[0x01] = 0;             // 0D12 LDA [$55] / STA $00 / STZ $01
    uint8_t size = (ram[n + 0x0A] & 0x40) ? 1 : 0;        // 0D1B LDA $000A,X / BIT #40 / INY -> $13
    owW16s(ram, 0x13, size);                               // 0D23 STY $13 (sixteen-bit Y)
    owW16s(ram, 0x55, (uint16_t)(desc + 1));               // 0D27 INC $55
    uint16_t palpri = (uint16_t)((ram[n + 0x08] << 8) & 0x3E00);   // 0D29 LDA $08,X / XBA / AND #3E00
    uint16_t base = (uint16_t)(owlW(ram, (uint16_t)(n + 0x09)) & 0x3FFF);
    owW16s(ram, 0x02, palpri); owW16s(ram, 0x06, base);    // 0D30 STA $02 ; 0D38 STA $06
    int16_t sx0 = (int16_t)owlW(ram, (uint16_t)(n + 4)), sy0 = (int16_t)owlW(ram, (uint16_t)(n + 6));
    uint16_t cx = (uint16_t)sx0, cy = (uint16_t)sy0;
    if (ram[n + 0x08] & 0x80) {                            // 0D44 BIT #0080: world coordinates
      uint16_t v = (uint16_t)(cx - scrollH);
      if (v & 0x8000) { if (v < 0xFD00) v = (uint16_t)(v + 0x600); }     // 0D51 BPL / CMP #FD00 / BCS / ADC #0600
      else if (v >= 0x0300) v = (uint16_t)(v - 0x600);                    // 0D5D CMP #0300 / BCC / SBC #0600
      cx = v;
      v = (uint16_t)(cy - scrollV);
      if (v & 0x8000) { if (v < 0xFE00) v = (uint16_t)(v + 0x400); }
      else if (v >= 0x0200) v = (uint16_t)(v - 0x400);
      cy = v;
    }
    owW16s(ram, 0x0C, cx); owW16s(ram, 0x0E, cy);          // 0D3D STA $0C / 0D42 STA $0E (0D65 / 0D80 when wrapped)
    int nodeIx = (n >= WR_DRAW_NODES && n < WR_DRAW_LINKS_FREE) ? (n - WR_DRAW_NODES) >> 4 : -1;
    int blk = nodeIx >= 0 ? g_owNode[nodeIx].blk : -1;
    if (blk >= 0 && blk < 64) {                            // (the picture's record: the block as drawn)
      const uint8_t* B = ram + OWOBJ_BASE + blk * OWOBJ_STRIDE; uint8_t ob[8];
      memcpy(g_owWideBlk[blk], B, OWOBJ_STRIDE);
      g_owWideFlies[blk] = obW(B) == OWOBJ_CLASS_VM && obScript(ram, B[0x09], obW(B + OWOBJ_PC), ob)[0] == 0x31;
    }
    CtFrameWorldFig* fig = &g_owFigs.e[g_owFigs.n];        // (the picture's record: no RAM; the walk above ends at 64)
    *fig = (CtFrameWorldFig){ .cls = nodeIx >= 0 ? g_owNode[nodeIx].cls : 0, .slot = nodeIx >= 0 ? g_owNode[nodeIx].slot : 0,
                              .descBank = bank, .desc = desc, .base = owlW(ram, (uint16_t)(n + 0x09)), .attr = ram[n + 0x08],
                              .x = (int16_t)cx, .y = (int16_t)cy, .key = blk >= 0 ? blk : 64 + (nodeIx & 63),
                              .first = (uint8_t)(ram[0x4D] & 0x7F), .randomPlace = nodeIx >= 0 && g_owNode[nodeIx].randomPlace };
    for (int k = 0; k < count; k++) {
      const uint8_t* q = owAnimPtr(ram, bank, (uint16_t)(desc + 1 + k * 4));
      if (!q) break;
      { int wx = (int16_t)(uint16_t)((int8_t)q[0] + cx), wy = (int16_t)(uint16_t)((int8_t)q[1] + cy);
        if (wx >= -15 - 200 && wx <= 255 + 200 && wy >= -15 && wy <= 223 && (g_owWideN < CT_OW_WIDE_MAX || (g_owOamLost++, 0))) {
          CtWorldPiece* P = &g_owWide[g_owWideN++]; fig->pieces++;
          P->x = (int16_t)wx; P->y = (int16_t)wy; P->size = size; P->fig = (uint8_t)g_owFigs.n;
          P->word = (uint16_t)(((q[2] | (q[3] << 8)) + base) | ((ram[n + 0x08] << 8) & 0x3E00));
        } }
      uint16_t sx = (uint16_t)((int8_t)q[0] + cx);          // 0D82: sign-extended dX + X -> $04/$08
      owW16s(ram, 0x08, sx); owW16s(ram, 0x04, sx);         // 0D92 STA $08 / 0D94 STA $04
      // 0DFB-0E03 on every piece, drawn or not: `LDA $55 / ADC #0004 / STA $55`, `DEC $00` (sixteen-bit here)
      #define OW_PIECE_TAIL() do { owW16s(ram, 0x55, (uint16_t)(desc + 1 + (k + 1) * 4)); \
                                   owW16s(ram, 0x00, (uint16_t)(count - 1 - k)); } while (0)
      if ((uint16_t)(sx + 0x0F) >= 0x010F) { OW_PIECE_TAIL(); continue; }   // 0D97 CMP #010F / BCS
      uint16_t sy = (uint16_t)((int8_t)q[1] + cy);           // 0DA2 -> $09
      owW16s(ram, 0x09, sy);                                 // 0DB2 STA $09 (over $08's high byte)
      if ((uint16_t)(sy + 0x0F) >= 0x00EF) { OW_PIECE_TAIL(); continue; }   // 0DB5 CMP #00EF / BCS
      uint16_t word = (uint16_t)(((q[2] | (q[3] << 8)) + base) | palpri);   // 0DBE ADC $06 / ORA $02
      int idx = ram[0x4D] & 0x7F;
      fig->count++;
      ram[WR_OAM_SHADOW + idx * 4] = (uint8_t)sx;                  // 0DD0 STA $0700,X ($08 low = X, $09 = Y)
      ram[WR_OAM_SHADOW + 1 + idx * 4] = (uint8_t)sy;
      ram[WR_OAM_SHADOW + 2 + idx * 4] = (uint8_t)word;                // 0DD4 STA $0702,X
      ram[WR_OAM_SHADOW + 3 + idx * 4] = (uint8_t)(word >> 8);
      int bits = (size << 1) | ((sx >> 8) & 1);             // 0DDD..0DE6: ROL the size, then the X's bit 8
      ram[0x16] = (uint8_t)(size >> 1);                      // 0DD9 LDA $13 / STA $16 ; 0DE1 LSR $16
      ram[0x05] = (uint8_t)(ram[0x05] >> 1);                 // 0DE4 LSR $05 (the X's high byte, from 0D94)
      ram[BR_OAM_HIGH_TABLE + (ram[0x4D] >> 2)] |= (uint8_t)(bits << ((ram[0x4D] & 3) * 2));   // 0DED LDA $C20E0D,X / ORA
      { uint16_t c4d = (uint16_t)((ram[0x4D] | (ram[0x4E] << 8)) + 1);   // 0DF9 INC $4D (a 16-bit INC)
        ram[0x4D] = (uint8_t)c4d; ram[0x4E] = (uint8_t)(c4d >> 8); }
      OW_PIECE_TAIL();
      #undef OW_PIECE_TAIL
    }
    g_owFigs.n++;
  }
  g_owFigs.list = g_owFigs.n;
}
// The build made again from its figures alone, for the comparison (CT_OWFIGCMP): each one's list of pieces, its place, its
// tile base and its attributes, cut as C2/0D97 and C2/0DB5 cut them.
enum { OW_OAM_HIGH = 128 * 4 };   // the table of the entries' fifth bytes, after the 128
int CtWorldOamFromFigs(const uint8_t* ram, const CtFrameWorldFigs* figs, uint8_t* oam) {
  int n = 0;
  memset(oam, 0, 0x220);
  for (int i = 0; i < figs->list; i++) {
    const CtFrameWorldFig* f = &figs->e[i];
    const uint8_t* d = owAnimPtr(ram, f->descBank, f->desc);
    const int count = d ? d[0] : 0;
    if (f->first != (n & 0x7F)) return -1;
    for (int k = 0; k < count; k++) {
      const uint8_t* q = owAnimPtr(ram, f->descBank, (uint16_t)(f->desc + 1 + k * 4));
      if (!q) break;
      const int x = f->x + (int8_t)q[0], y = f->y + (int8_t)q[1];
      if (x < -15 || x > 255 || y < -15 || y > 223) continue;
      const uint16_t word = (uint16_t)(((q[2] | (q[3] << 8)) + (f->base & 0x3FFF)) | ((f->attr & 0x3E) << 8));
      const int e = n++ & 0x7F, hi = (f->base & 0x4000 ? 2 : 0) | (x < 0);
      oam[e * 4] = (uint8_t)x; oam[e * 4 + 1] = (uint8_t)y; oam[e * 4 + 2] = (uint8_t)word; oam[e * 4 + 3] = (uint8_t)(word >> 8);
      oam[OW_OAM_HIGH + (e >> 2)] |= (uint8_t)(hi << ((e & 3) * 2));
    }
    if (f->count != (uint8_t)(n - f->first)) return -1;
  }
  return n;
}
// One frame of a ghost (a copy of a block the build lost while it flew, CtWorldOamBlock): op 0x31's step -- C2/0F38 and the
// anim sub-VM, with nothing written but the copy -- and the pieces C2/0D08 would draw for it at that scroll, uncut. Returns
// their count (0: the anim shows nothing this frame); the figure gets its place on the screen and what it shows.
static int obAnimRun(uint8_t* ram, uint8_t* B, int live);
int CtWorldGhostStep(uint8_t* B, uint16_t scrollH, uint16_t scrollV, CtWorldPiece* out, int max, CtFrameWorldFig* fig) {
  obIntegrate(B);
  int desc = obAnimRun(NULL, B, 0);
  uint16_t cx = obW(B + OWOBJ_XPOS), cy = obW(B + OWOBJ_YPOS);
  if (B[OWOBJ_ATTR] & 0x80) {                              // 0D44: world coordinates, wrapped as C2/0D08 does
    uint16_t v = (uint16_t)(cx - scrollH);
    if (v & 0x8000) { if (v < 0xFD00) v = (uint16_t)(v + 0x600); }
    else if (v >= 0x0300) v = (uint16_t)(v - 0x600);
    cx = v;
    v = (uint16_t)(cy - scrollV);
    if (v & 0x8000) { if (v < 0xFE00) v = (uint16_t)(v + 0x400); }
    else if (v >= 0x0200) v = (uint16_t)(v - 0x400);
    cy = v;
  }
  *fig = (CtFrameWorldFig){ .cls = obW(B), .descBank = B[OWOBJ_ANIMBK], .desc = (uint16_t)(desc >= 0 ? desc : 0), .base = obW(B + 0x10),
                            .attr = B[OWOBJ_ATTR], .x = (int16_t)cx, .y = (int16_t)cy };
  const uint8_t* d = desc >= 0 ? owAnimPtr(NULL, B[OWOBJ_ANIMBK], (uint16_t)desc) : NULL;
  if (!d) return 0;
  uint16_t base = (uint16_t)(obW(B + 0x10) & 0x3FFF), palpri = (uint16_t)((B[OWOBJ_ATTR] << 8) & 0x3E00);
  uint8_t size = (B[0x11] & 0x40) ? 1 : 0;
  int n = 0;
  for (int k = 0; k < d[0] && n < max; k++) {
    const uint8_t* q = owAnimPtr(NULL, B[OWOBJ_ANIMBK], (uint16_t)(desc + 1 + k * 4));
    if (!q) break;
    CtWorldPiece* P = &out[n++];
    P->x = (int16_t)((int8_t)q[0] + (int16_t)cx); P->y = (int16_t)((int8_t)q[1] + (int16_t)cy);
    P->size = size;
    P->word = (uint16_t)(((q[2] | (q[3] << 8)) + base) | palpri);
  }
  return n;
}
int CtWorldObjShown(int blockAddr) {
  int off = blockAddr - OWOBJ_BASE;
  if (off < 0 || off >= (OWOBJ_END - OWOBJ_BASE) || (off % OWOBJ_STRIDE)) return 0;
  return g_owShown[off / OWOBJ_STRIDE];
}
// One record on the NMI's upload queue at $60 + $5F, the body C2/0F00 (anim op 06) and C2/17D2 (op 33) share: [+1] bank ->
// $62, VMAIN $80 -> $67, [+2] source -> $60, [+4] VRAM word -> $63, [+6] bytes -> $65; `$5F += 8`. The index is 8-bit.
static void owQueueUpload(uint8_t* ram, const uint8_t* op) {
  uint8_t x = ram[0x5F];
  ram[(uint8_t)(0x62 + x)] = op[1];
  ram[(uint8_t)(0x67 + x)] = 0x80;
  ram[(uint8_t)(0x60 + x)] = op[2]; ram[(uint8_t)(0x61 + x)] = op[3];
  ram[(uint8_t)(0x63 + x)] = op[4]; ram[(uint8_t)(0x64 + x)] = op[5];
  ram[(uint8_t)(0x65 + x)] = op[6]; ram[(uint8_t)(0x66 + x)] = op[7];
  ram[0x5F] = (uint8_t)(x + 8);
  ram[0x5E] = 0;                                 // (the INC $5E at the head undone by the STZ)
}
// live 0 (the widescreen's ghosts, a block copy -- CtWorldGhostStep): the same steps with no RAM written, no draw list, no
// VRAM queue; returns the descriptor the frame shows (-1: none this frame).
static int obAnimRun(uint8_t* ram, uint8_t* B, int live) {   // C2/0E1D
  int shown = -1;
  B[OWOBJ_ANIMCTR]++;                                      // (kept: the captured-atlas frame picker reads it)
  uint16_t pc = obW(B + OWOBJ_ANIM);
  if (!pc || !B[OWOBJ_ANIMBK]) return -1;                  // no sequence installed (op 0x30 sets both)
  // The ROM loops until a handler returns 0; 64 is the port's guard. Only obRun's loop (C2/0F73) has a
  // derived budget, so this one is not raised on its account.
  for (int guard = 0; guard < 64; guard++) {
    const uint8_t* op = owAnimPtr(live ? ram : NULL, B[OWOBJ_ANIMBK], pc);
    if (!op) break;
    int adv;
    switch (op[0]) {
      case 0x00: B[op[1] & 0x3F] = 0; adv = 2; break;                       // C2/0E5A
      case 0x01: B[op[1] & 0x3F]++; adv = 2; break;                         // C2/0E6B
      case 0x02: B[op[1] & 0x3F]--; adv = 2; break;                         // C2/0E7E
      case 0x03: adv = (int8_t)op[1]; break;                                // C2/0E91 (signed jump)
      case 0x04:                                                            // C2/0EA3 show frame
        // Every path that parks (adv 0) reaches C2/0EC9 `JSR C2/0B53`, the enqueue; the DEC that reaches 0
        // returns 4 at C2/0EC2 without enqueuing.
        if (B[OWOBJ_ATTR] & 0x40) { adv = 0; }                              // 0EAA BIT #40 -> hold
        else if (B[OWOBJ_DWELL] == 0) { B[OWOBJ_DWELL] = op[3]; adv = 0; }  // 0EB3 load from +3
        else adv = (--B[OWOBJ_DWELL] == 0) ? 4 : 0;                         // 0EBD DEC / 0EC4 len 4
        if (adv == 0) { shown = op[1] | (op[2] << 8);
                        if (live) owDrawListEnqueue(ram, B, (uint16_t)shown); }   // 0ED6 JSR C2/0B53
        break;
      case 0x05:                                                            // C2/0EDC
        if (B[OWOBJ_DWELL] == 0) { B[OWOBJ_DWELL] = op[1]; adv = 0; break; }
        adv = (--B[OWOBJ_DWELL] == 0) ? 2 : 0;
        break;
      case 0x06: {                                                          // C2/0F00: queue a VRAM upload for the NMI
        // One record at $60 + $5F: [+1] bank -> $62, VMAIN $80 -> $67, [+2] source -> $60, [+4] VRAM word -> $63,
        // [+6] bytes -> $65; $5F += 8. C2/0405 (CtWorldNmiVramQueue) DMAs it at the next NMI. The attract 1F0's
        // Epoch starts its anim ($1E -> C3:E582) with it ($7E:C940 to VRAM word $1800).
        if (!live) { adv = 8; break; }
        owQueueUpload(ram, op);
        adv = 8; break;
      }
      default: adv = 0; break;                                              // op 7 (C2/0F35 `TDC / SEC`): unreached, park
    }
    if (adv == 0) break;                                   // 0E37 BEQ -> park on this opcode
    pc = (uint16_t)(pc + adv);                             // 0E39 CLC / ADC $52
  }
  obPutW(B + OWOBJ_ANIM, pc);                              // 0E42 STA $000B,X
  return shown;
}
void obAnimTick(uint8_t* ram, uint8_t* B) { obAnimRun(ram, B, 1); }
// The current frame of an object's anim sub-VM, decoded from the ROM descriptor its +0B parks on (C2/0D08's format:
// disasm/notes/ow_objvm.md). Returns the piece count (0 = not parked on op 4) and fills piece 0.
int CtWorldAnimDesc(const uint8_t* B) {
  const uint8_t* op = ctWorldAnimRom(B[OWOBJ_ANIMBK], obW(B + OWOBJ_ANIM));
  if (!op || op[0] != 0x04) return -1;
  return op[1] | (op[2] << 8);
}
// A descriptor by address (bank $C3), for a consumer that holds a pointer the block has already moved
// past -- the lead's draw is one OAM DMA behind the block (see CtWorldLeadAnimFrame).
int CtWorldAnimDescPiece(int desc, int piece, int* dx, int* dy, int* name, int* flip) {
  if (dx) *dx = 0; if (dy) *dy = 0; if (name) *name = 0; if (flip) *flip = 0;
  if (desc < 0) return 0;
  const uint8_t* d = ctWorldAnimRom(0xC3, (uint16_t)desc);
  if (!d) return 0;
  int n = d[0];
  if (n < 1 || piece < 0 || piece >= n) return n < 1 ? 0 : n;
  const uint8_t* q = ctWorldAnimRom(0xC3, (uint16_t)(desc + 1 + 4 * piece));
  if (!q) return n;
  uint16_t w2 = (uint16_t)(q[2] | (q[3] << 8));
  if (dx) *dx = (int8_t)q[0];
  if (dy) *dy = (int8_t)q[1];
  if (name) *name = w2 & 0x1FF;
  if (flip) *flip = (w2 >> 14) & 3;
  return n;
}

// ---- The lead block's animation (C2/3404 -> C2/1CDA -> C2/0E1D) ----
// The player's pose is the lead block's own +0B/+0C/+0D anim pointer, installed by C2/1CDA from five sites of the
// interactive lead path: C2/3549 (init), 35D7 (idle: stand), 35CD (the fidget), 3694 (a press: walk), 36DF (blocked:
// stand). Stand id = C2:39AA[facing], walk id = C2:397F[facing*2 + (+26 & 1)], both +$0C for Magus ($7E2980 = 6).
// disasm/notes/ow_player_sprite.md.
static unsigned leadStandId(unsigned facing) { return owRB(ROM_LEAD_STAND_POSES + (facing & 3)); }               // C2:39AA
unsigned leadWalkId(unsigned at) { return owRB(ROM_LEAD_WALK_POSES + (at & 7)); }                           // C2:397F, facing * 2 + the step
void leadInstall(uint8_t* B, unsigned id) {                     // C2/1CDA
  obPutW(B + OWOBJ_ANIM, CtWorldAnimPtrForId(id));                     // 1CE1 LDA $C3E000,X / STA $000B,X
  B[OWOBJ_ANIMBK] = 0xC3;                                              // 1CEB LDA #C3 / STA $000D,X
  B[OWOBJ_DWELL] = 0;                                                  // 1CF0 STZ $000E,X
}
// Is there a player object on this overworld? The player is class $3404, spawned by the world's bootstrap on
// its interactive branch only, so a cutscene entry has none (disasm/notes/sequence_table.md 9.14).
// Note: CtWorldLeadBlock falls back to $0D70 when none is tagged; use this to ask "is there a player".
int CtWorldHasObjClass(const uint8_t* ram, uint16_t cls) {
  for (int b = OWOBJ_BASE; b < OWOBJ_END; b += OWOBJ_STRIDE)
    if ((ram[b] | (ram[b + 1] << 8)) == cls) return 1;
  return 0;
}
int CtWorldHasLead(const uint8_t* ram) { return CtWorldHasObjClass(ram, 0x3404); }

int CtWorldLeadBlock(const uint8_t* ram) {
  // By handler word, not by $4E: $4E is only the object-pass cursor, and C2/3404 addresses the lead through it
  // only while it runs.
  for (int b = OWOBJ_BASE; b < OWOBJ_END; b += OWOBJ_STRIDE)
    if ((ram[b] | (ram[b + 1] << 8)) == 0x3404) return b;
  return OWOBJ_BASE + 9 * OWOBJ_STRIDE;   // world 0's block, and where the mover seed reads ($0D84/$0D88) when none is tagged
}
void CtWorldLeadAnimFrame(uint8_t* ram, int dir, int phaseBefore, int blocked) {
  uint8_t* B = ram + CtWorldLeadBlock(ram);
  int magus = (ram[BR_PARTY_CHAR_ID] == 6) ? 0x0C : 0;                           // C2/3971 / 399C: LDA $00 / CMP #06 / ... ADC #0C
  if (dir >= -1 && phaseBefore == 1) {                                 // phase 1 = C2/3567, the input frame
    if (dir < 0) {                                                     // C2/35B3, no button at all
      B[0x28] &= 0x7F;                                                 // 35B5-35BA
      uint8_t c = (uint8_t)(ram[WR_IDLE_COUNTER] + 1); ram[WR_IDLE_COUNTER] = c;         // 35BD INC $02B1
      if (c < 0xF0) leadInstall(B, leadStandId(B[0x28]) + magus); // 35C3 BCC ->35D7: the stand, every idle frame
      else { if (c != 0xFF) leadInstall(B, 0xA2); ram[WR_IDLE_COUNTER] = 0xFE; } // 35C7-35D5: the fidget once, then park at $FE
    } else {
      int cur = B[0x28];
      if (!((cur & 0x7F) == dir && (cur & 0x80))) {                    // 362A CMP #dir / BNE / 362E BMI ->3697
        B[0x28] = (uint8_t)(0x80 | dir);                               // 368B STA $0028,X
        leadInstall(B, leadWalkId(dir * 2 + (B[0x26] & 1)) + magus);  // 3694 JSR C2/3953
      }
      ram[WR_IDLE_COUNTER] = 0;                                                 // 3697 STZ $02B1
      if (blocked) {                                                   // C2/36B6 (C2/39C3 returned carry set:
        B[0x28] &= 0x7F;                                               //  the step was refused -- no STZ $1BF7)
        leadInstall(B, leadStandId(B[0x28]) + magus);             // 36DF JSR C2/3987
      } else {
        // 36B4 BCC ->36E7: only an issued step zeroes $1BF7, the counter the placard script ramps (op 0x11,
        // C2/12A1) and shows itself at $78. A refused press does not reset it, so walking into a cliff still
        // brings the placard up (disasm/notes/ow_placard_draw_list.md sec. 4).
        ram[WR_PLACARD_COUNTER] = 0;                                               // 36E7 STZ $1BF7
      }
    }
  }
  obAnimTick(ram, B);                                                  // 35E0 / 36E2 / 3731 JSR C2/0E1D
}
// C2/34F8 -- the lead's init (its phase 0): on the first frame of a world, and again when the party steps out of a vehicle
// (C2/34AD zeroes the phase), or an event hands the walk back: the pass's phase 0 (world_map.c, the lead's slot).
void CtWorldLeadStart(uint8_t* ram, uint8_t* B) {
  obPutW(B + OWOBJ_XPOS, obW(ram + WR_PARTY_X)); obPutW(B + OWOBJ_YPOS, obW(ram + WR_PARTY_Y));   // 3515-351E
  owVelZero(B);                                                        // 3521-352A
}
void leadInit(uint8_t* ram, uint8_t* B) {
  int magus = (ram[BR_PARTY_CHAR_ID] == 6) ? 0x0C : 0;
  {
    int loc = ram[MR_FIELD_LOCATION] | (ram[MR_FIELD_LOCATION + 1] << 8);
    B[OWOBJ_ATTR] = (loc == 0x01F5) ? 0xB8 : 0xA8;                     // 34FD LDY $0100 / CPY #01F5 / LDA #A8|#B8 / STA $000F,X
    B[0x10] = 0; B[0x11] = 0;                                          // 350B STZ $0010,X (tile base 0, 16x16)
    B[0x26] = 0;                                                       // 353A STZ $0026,X
    // 3533 LDA $0104 / AND #03 / STA $0028,X -- the arrival byte the location commit (C0/0CBC) copied from the exit's
    // $0116, not the host's facing.
    B[0x28] = (uint8_t)(ram[MR_FIELD_LEAD_FACING] & 3);
    // 353B STZ $1B5A / 3540 JSR C2/391C: the lead's trail ring (16 words of X at $1B5B, of Y at $1B7B, cursor $1B5A)
    // starts empty -- every entry the arrival point, `LDA $0283 / STA $1B5B,X / LDA $0285 / STA $1B7B,X` x 16. The init
    // put that point in the block first (3515-351E `LDA $0283 / STA $0014,X`), so the block's position is it.
    ram[WR_TRAIL_RING_CURSOR] = 0;
    for (int i = 0; i < 16; i++) {
      obPutW(ram + WR_TRAIL_RING_X + i * 2, obW(B + OWOBJ_XPOS));
      obPutW(ram + WR_TRAIL_RING_Y + i * 2, obW(B + OWOBJ_YPOS));
    }
    leadInstall(B, leadStandId(B[0x28]) + magus);                 // 3549 JSR C2/3987
  }
  // 3550-3564: the four properties about its cell (C2/39D5 into +22..+25) and C2/39AE -- both of the top pair carry bit 2 (an
  // entrance or an event's cell) -- `TSB $0282 #03`: the scanner (class $3264) looks at the cell it arrived on.
  owDactylProps(ram, B, obW(B + OWOBJ_XPOS), obW(B + OWOBJ_YPOS));
  if ((obW(B + 0x22) & 0x0404) == 0x0404) ram[WR_CELL_SCAN_FLAGS] |= 0x03;
}
// C2/3934 -- the lead's arrival push onto its trail ring, `JSR C2/3934` at C2/3757: once per completed 8-px step
// (the frame the lead's position equals its step target +2A/+2C, C2/3745-3755), before anything else in the pass reads it.
//   3934 LDA $1B5A / AND #00FF / TAY / LDA $0014,X / STA $1B5B,Y / LDA $0018,X / STA $1B7B,Y
//   3947 INY / INY / TYA / AND #001F / SEP #20 / STA $1B5A
void CtWorldLeadRingPush(uint8_t* ram) {
  const uint8_t* B = ram + CtWorldLeadBlock(ram);
  unsigned y = ram[WR_TRAIL_RING_CURSOR];
  obPutW(ram + WR_TRAIL_RING_X + y, obW(B + OWOBJ_XPOS));
  obPutW(ram + WR_TRAIL_RING_Y + y, obW(B + OWOBJ_YPOS));
  ram[WR_TRAIL_RING_CURSOR] = (uint8_t)((y + 2) & 0x1F);
}
// C2/375F-376D, right after the push: C2/39AE on the cell the step arrived on -- +22 / +23, the top pair C2/39D5 read for the
// step's target on its input frame (C2/36A4-36AE) -- both with bit 2 (an entrance or an event's cell): `TSB $0282 #03`, the
// scanner (class $3264) looks at the cell; else `TRB $0282 #02`, and the scanner forgets the name ($1B58 = 0).
void CtWorldLeadArrive(uint8_t* ram) {
  const uint8_t* B = ram + CtWorldLeadBlock(ram);
  if ((obW(B + 0x22) & 0x0404) == 0x0404) ram[WR_CELL_SCAN_FLAGS] |= 0x03;
  else ram[WR_CELL_SCAN_FLAGS] &= (uint8_t)~0x02;
}

// ---- The party followers (class $3AE2, C2/3AE2) ----
// Party members 2 and 3 are objects of their own (+24 = the party slot), walking the lead's trail ring (C2/3934
// above). Mode 0's phases, `JMP ($3B58,X)` at 3B44: 3BC2 init / 3C39 decide / 3CDA horizontal / 3D3B vertical. The
// anim ids are the lead's (C2/3987 stand, C2/3953 walk). disasm/notes/ow_party_followers.md.
void folStand(uint8_t* ram, uint8_t* B) {                       // C2/416C -> C2/3987
  B[0x28] &= 0x7F;                                                     // 416E LDA $0028,X / AND #7F / STA
  int mg = (ram[BR_PARTY_CHAR_ID + B[0x24]] == 6) ? 0x0C : 0;                    // 4177 LDA $7E2980,X / STA $00 (3998 CMP #06)
  leadInstall(B, leadStandId(B[0x28]) + mg);                      // 3992 LDA $C239AA,X ... JMP C2/1CDA
}
void folWalkArm(uint8_t* ram, uint8_t* B) {                     // C2/4184
  ram[WR_IDLE_COUNTER + B[0x24]] = 0;                                           // 418B STZ $02B1,X (X = the slot)
  if ((B[0x28] & 0x7F) == B[0x27] && (B[0x28] & 0x80)) return;         // 418F-419C: same way, already walking
  B[0x28] |= 0x80;                                                     // 41A1 ORA #80
  int mg = (ram[BR_PARTY_CHAR_ID + B[0x24]] == 6) ? 0x0C : 0;
  leadInstall(B, leadWalkId(((B[0x28] << 1) & 0xFF) + (B[0x26] & 1)) + mg);   // 41B1 JSR C2/3953 (3958 ASL A)
}
void folFaceFromVel(uint8_t* B) {                               // C2/40E4
  B[0x27] = B[0x28] & 0x7F;                                            // 40E6-40EB: the old facing
  B[0x28] &= 0x80;                                                     // 40EE-40F3
  uint16_t vx = obW(B + 0x1C), vy = obW(B + 0x20);
  int d;
  if (vx) d = (vx & 0x8000) ? 2 : 3;                                   // 40F8-4107: Left / Right
  else if (vy) d = (vy & 0x8000) ? 0 : 1;                              // 4109-4115: Up / Down
  else return;   // 4123 `BRA ->4123`: the ROM spins forever here; every caller set one velocity (4138 / 4152) first
  B[0x28] |= (uint8_t)d;                                               // 4118 ORA $0028,X / STA
}
void folVelX(uint8_t* B) {                                      // C2/4138: X axis, sign of +2E (0 -> +1)
  obPutW(B + 0x1C, (obW(B + 0x2E) & 0x8000) ? 0xFFFF : 0x0001);
  obPutW(B + 0x1A, 0); obPutW(B + 0x20, 0); obPutW(B + 0x1E, 0);
}
void folVelY(uint8_t* B) {                                      // C2/4152: Y axis, sign of +30 (0 -> +1)
  obPutW(B + 0x20, (obW(B + 0x30) & 0x8000) ? 0xFFFF : 0x0001);
  obPutW(B + 0x1E, 0); obPutW(B + 0x1C, 0); obPutW(B + 0x1A, 0);
}
void folDelta(uint8_t* B) {                                     // C2/3FA7
  obPutW(B + 0x2E, (uint16_t)(obW(B + 0x2A) - obW(B + OWOBJ_XPOS)));
  obPutW(B + 0x30, (uint16_t)(obW(B + 0x2C) - obW(B + OWOBJ_YPOS)));
}
static void folRingTarget(uint8_t* ram, uint8_t* B) {                  // C2/3F6D
  unsigned i = (unsigned)((B[0x24] & 1) ? ram[WR_TRAIL_RING_CURSOR] - 2 : ram[WR_TRAIL_RING_CURSOR] - 4) & 0x1F;   // 3F75 DEC x2 / 3F7F SBC #4
  obPutW(B + 0x2A, obW(ram + WR_TRAIL_RING_X + i));
  obPutW(B + 0x2C, obW(ram + WR_TRAIL_RING_Y + i));
}
// C2/3EE1 (slot 1, +-$10) and C2/3F27 (slot 2, +-$20): is the lead ($0283/$0285) inside the box [p - r, p + r + 1)
// around this follower on both axes? 16-bit unsigned compares, as the ROM's CMP / BCC / BCS.
static int folNearLead(const uint8_t* ram, const uint8_t* B, uint16_t r) {
  uint16_t y = obW(B + OWOBJ_YPOS), x = obW(B + OWOBJ_XPOS);
  uint16_t ly = obW(ram + WR_PARTY_Y), lx = obW(ram + WR_PARTY_X);
  return ly >= (uint16_t)(y - r) && ly < (uint16_t)(y + r + 1) && lx >= (uint16_t)(x - r) && lx < (uint16_t)(x + r + 1);
}
// C2/4205: a row scan -- every cell from $05 (exclusive) to $07 (inclusive) along row $06 - 1, its prop & 3 a block.
// 8-bit cell arithmetic, the direction from the sign of the 8-bit difference (4220 BMI). $05 ends on the last cell read.
static int folScanRow(const uint8_t* ram, uint8_t* x, uint8_t row, uint8_t to) {
  uint8_t r = (uint8_t)(row - 1);                                      // 4217 DEC $06
  uint8_t d = (uint8_t)(to - *x);                                      // 4219 SEC / LDA $07 / SBC $05
  if (d == 0) return 0;
  int step = (d & 0x80) ? -1 : 1;
  do {
    *x = (uint8_t)(*x + step);                                         // 4222 INC $05 / 423B DEC $05
    if (CtWorldProp(ram, *x, r) & 3) return 1;                         // 422C JSR C2/62AE / AND #03 / BNE -> SEC
  } while (*x != to);
  return 0;
}
// C2/425A: a column scan -- every row from $06 - 1 (exclusive) to $07 - 1 (inclusive), the cells at columns $05 - 1 and
// $05 (the first one's prop parked in +22, 4289 / 42B8). $06 ends one row below the last row read (42D5 INC $06).
static int folScanCol(const uint8_t* ram, uint8_t* B, uint8_t col, uint8_t* y, uint8_t to) {
  uint8_t r = (uint8_t)(*y - 1), end = (uint8_t)(to - 1);             // 426C DEC $06 / 426E DEC $07
  uint8_t d = (uint8_t)(end - r);
  int hit = 0;
  if (d != 0) {
    int step = (d & 0x80) ? -1 : 1;
    do {
      r = (uint8_t)(r + step);                                         // 4279 INC $06 / 42A8 DEC $06
      uint8_t p = CtWorldProp(ram, (uint8_t)(col - 1), r);             // 427B LDA $05 / DEC A / JSR C2/62AE
      B[0x22] = p;                                                     // 4289 STA $0022,X
      if ((p | CtWorldProp(ram, col, r)) & 3) { hit = 1; break; }      // 4294 JSR C2/62AE / ORA $0022,X / AND #03
    } while (r != end);
  }
  *y = (uint8_t)(r + 1);                                               // 42D5 / 42D9 INC $06
  return hit;
}
// C2/41B5 -- the two L-shaped paths from the follower's cell (x1, y1) to (x2, y2): bit 0 = the row-first path is
// blocked (row y1 from x1 to x2, then the column at x2 down to y2), bit 1 = the column-first one (column x1, then the
// row at y2). 3 = both.
static int folPaths(const uint8_t* ram, uint8_t* B, uint8_t x1, uint8_t x2, uint8_t y1, uint8_t y2) {
  int r = 0; uint8_t x = x1, y = y1;
  if (folScanRow(ram, &x, y, x2)) r |= 1;                              // 41C5 JSR C2/4205 / BCC / TSB $0E #1
  else if (folScanCol(ram, B, x, &y, y2)) r |= 1;                      // 41D4 JSR C2/425A ($05 left on x2)
  x = x1; y = y1;
  if (folScanCol(ram, B, x, &y, y2)) r |= 2;                           // 41E9 JSR C2/425A / TSB $0E #2
  else if (folScanRow(ram, &x, y, x2)) r |= 2;                         // 41F8 JSR C2/4205 ($06 left on y2)
  return r;
}
static void folChooseByDelta(uint8_t* B) {                             // C2/3FF0
  uint16_t dx = obW(B + 0x2E), dy = obW(B + 0x30), v;
  if (dx == 0) v = 0x21;                                               // 3FF7 BEQ -> #0021 (one leg, the column)
  else if (dy == 0) v = 0x11;                                          // 4004 BEQ -> #0011 (one leg, the row)
  else {
    uint16_t ax = (dx & 0x8000) ? (uint16_t)(0u - dx) : dx;            // 3FFB EOR #FFFF / INC A
    uint16_t ay = (dy & 0x8000) ? (uint16_t)(0u - dy) : dy;
    v = (ay >= ax) ? 0x22 : 0x12;                                      // 400C CMP $08 / BCS -> #0022 (column first)
  }
  B[0x29] = (uint8_t)v;                                                // 4046 STA $0029,X (8-bit)
}
static void folDispatchPath(uint8_t* B, int r) {                       // 3FE3 `ASL A / TAX / JMP ($3FE8,X)`
  if (r == 0) folChooseByDelta(B);                                     // 3FF0
  else if (r == 1) B[0x29] = 0x22;                                     // 404C LDA #22: the row path is blocked
  else B[0x29] = 0x12;                                                 // 4056 LDA #12: the column path is blocked
}
void folDecidePath(uint8_t* ram, uint8_t* B) {                  // C2/3FBC
  uint8_t x1 = (uint8_t)(obW(B + OWOBJ_XPOS) >> 3), x2 = (uint8_t)(obW(ram + WR_PARTY_X) >> 3);
  uint8_t y1 = (uint8_t)(obW(B + OWOBJ_YPOS) >> 3), y2 = (uint8_t)(obW(ram + WR_PARTY_Y) >> 3);
  int r = folPaths(ram, B, x1, x2, y1, y2);                            // to the lead's cell, not the trail target
  if (r != 3) { folDispatchPath(B, r); return; }
  // C2/4060, both blocked: walk the ring back from the newest-but-one entry for a point either path reaches.
  unsigned i = (unsigned)(ram[WR_TRAIL_RING_CURSOR] - 2) & 0x1F;                     // 4064 LDA $1B5A / DEC A x2 / AND #1F
  for (int k = 16; k; k--) {                                           // 4060 LDA #10 / STA $16 ... 40AB DEC $16
    uint16_t tx = obW(ram + WR_TRAIL_RING_X + i), ty = obW(ram + WR_TRAIL_RING_Y + i);
    r = folPaths(ram, B, (uint8_t)(obW(B + OWOBJ_XPOS) >> 3), (uint8_t)(tx >> 3),
                 (uint8_t)(obW(B + OWOBJ_YPOS) >> 3), (uint8_t)(ty >> 3));
    if (r != 3) {                                                      // 409C BNE -> 40BF
      obPutW(B + 0x2A, (uint16_t)(tx & 0xFFF8)); obPutW(B + 0x2C, (uint16_t)(ty & 0xFFF8));   // 40C7-40D6
      folDelta(B);                                                     // 40D9 JSR C2/3FA7
      folDispatchPath(B, r);                                           // 40DF LDA $1B / JMP C2/3FE3
      return;
    }
    i = (i - 2) & 0x1F;                                                // 40A0 DEC A x2 / AND #001F
  }
  folRingTarget(ram, B); folDelta(B);                                  // 40B3 JSR C2/3F6D / JSR C2/3FA7
  folChooseByDelta(B);                                                 // 40B9 TDC / JMP C2/3FE3 (index 0)
}
static void folIdle(uint8_t* ram, uint8_t* B) {                        // C2/3C8C
  int s2 = (B[0x24] == 2);                                             // 3C90 LDA $0024,Y / CMP #02
  uint16_t ctr = s2 ? WR_IDLE_COUNTER_MATE2 : WR_IDLE_COUNTER_MATE1;
  uint8_t c = (uint8_t)(ram[ctr] + 1); ram[ctr] = c;                   // 3C97 INC $02B2 / 3CB7 INC $02B3
  if (c < 0xF0) folStand(ram, B);                                      // 3C9F BCC -> 3CB1 JSR C2/416C
  else { if (c != 0xFF) leadInstall(B, s2 ? 0xA4 : 0xA3); ram[ctr] = 0xFE; }   // 3CA5 LDA #A3 / 3CC5 #A4; 3CAA #FE
}
void folDecide(uint8_t* ram, uint8_t* B) {                      // C2/3C39, phase 1
  if (obW(B + 3) < 8 ||                                                // 3C3D LDA $0003,X / CMP #0008 / BCC -> 3C8C
      folNearLead(ram, B, (B[0x24] & 1) ? 0x10 : 0x20)) {              // 3C4D JSR C2/3EE1 / 3C54 JSR C2/3F27 -> 3C87
    if (obW(B + 3) >= 8) obPutW(B + 3, 0);                             // 3C89 STZ $0003,X (the near arm only)
    folIdle(ram, B);
    obAnimTick(ram, B);                                                // 3CD5 JSR C2/0E1D
    return;
  }
  folRingTarget(ram, B);                                               // 3C59 JSR C2/3F6D
  folDelta(B);                                                         // 3C5C JSR C2/3FA7
  folDecidePath(ram, B);                                               // 3C5F JSR C2/3FBC
  if (B[0x29] & 0x20) folVelY(B); else folVelX(B);                     // 3C62 JSR C2/4125 (+29 bit 5: the column)
  folFaceFromVel(B);                                                   // 3C65 JSR C2/40E4
  folWalkArm(ram, B);                                                  // 3C68 JSR C2/4184
  obPutW(B + 3, 0);                                                    // 3C6B STZ $0003,X / STZ $0004,X
  B[2] = (B[0x29] & 0x10) ? 2 : 3;                                     // 3C71 BIT #10: 2 -> 3CDA, else 3 -> 3D3B
  folPhase(ram, B, B[2]);
}
// C2/3CDA (phase 2, the row: X against +2A) and C2/3D3B (phase 3, the column: Y against +2C), the same shape.
void folPhase(uint8_t* ram, uint8_t* B, int ph) {
  int row = (ph == 2);
  uint16_t pos = obW(B + (row ? OWOBJ_XPOS : OWOBJ_YPOS));
  if (obW(B + 3) >= 8 && (pos & 7) == 0) {                             // 3CDE / 3D3F: 8 frames on, on a cell edge
    B[2] = 1;                                                          // 3CF0 LDA #01 / STA $0002,X
    folDecide(ram, B);                                                 // 3CF7 JMP C2/3C39
    return;
  }
  if (pos != obW(B + (row ? 0x2A : 0x2C))) obIntegrate(B);             // 3D02 JSR C2/0F38 / JSR C2/1CB8
  else {
    uint8_t n = (uint8_t)((B[0x29] & 0x0F) - 1);                       // 3D0A AND #000F / DEC A
    if (n) {
      B[0x29] = n;                                                     // 3D15 STA $0029,X (the count alone)
      B[2] = row ? 3 : 2;                                              // 3D18 LDA #03 / 3D79 LDA #02
      if (row) folVelY(B); else folVelX(B);                            // 3D1F JSR C2/4152 / 3D80 JSR C2/4138
      folFaceFromVel(B);                                               // JSR C2/40E4
      folWalkArm(ram, B);                                              // JSR C2/4184
    } else {
      B[2] = 1;                                                        // 3D2C LDA #01 / STA $0002,X
      folStand(ram, B);                                                // 3D31 JSR C2/416C
    }
  }
  obAnimTick(ram, B);                                                  // 3D36 / 3D97 JSR C2/0E1D
}
// (boarding and leaving a vehicle ($027E 4 / 5): world_vehicle.c)

// ---- C2/1100: object-VM op $05, enter a location ----
// Operand byte 2 is read twice: 16-bit as the destination's high byte (masked to $01FF) and 8-bit, shifted right, as
// the arrival flags. $0107/$04FE take a 16-bit store and $0108/$04FF an 8-bit one right after; both stores are kept.
// The main loop's state 3 (C2/2470-24D2) makes the same stores over the entrance record `$7E:7E03,X`, without
// C2/115E's request. disasm/notes/sequence_table.md 9.1, ow_objvm.md.
void CtWorldLocationStores(uint8_t* ram, const uint8_t* op) {
  uint16_t cur = (uint16_t)(ram[MR_FIELD_LOCATION] | (ram[MR_FIELD_LOCATION + 1] << 8));
  ram[WR_RETURN_LOCATION] = (uint8_t)cur; ram[WR_RETURN_LOCATION + 1] = (uint8_t)(cur >> 8);       // the return location
  ram[WR_RETURN_LOCATION_COPY] = (uint8_t)cur; ram[WR_RETURN_LOCATION_COPY + 1] = (uint8_t)(cur >> 8);
  uint16_t col = (uint16_t)((ram[WR_VIEW_COL + 2] | (ram[WR_VIEW_COL + 3] << 8)) + 0x10);   // ...and the return position
  if (col >= 0xC0) col -= 0xC0;
  ram[WR_RETURN_TILE_X] = (uint8_t)col; ram[WR_RETURN_TILE_Y] = (uint8_t)(col >> 8);
  ram[WR_RETURN_CELL_COPY] = (uint8_t)col; ram[WR_RETURN_CELL_COPY + 1] = (uint8_t)(col >> 8);
  uint8_t row = (uint8_t)(((ram[WR_VIEW_ROW + 2] | (ram[WR_VIEW_ROW + 3] << 8)) + 0x10) & 0x7F);
  ram[WR_RETURN_TILE_Y] = row; ram[WR_RETURN_CELL_COPY + 1] = row;
  uint16_t dest = (uint16_t)((op[1] | (op[2] << 8)) & 0x01FF);
  ram[MR_FIELD_LOCATION] = (uint8_t)dest; ram[MR_FIELD_LOCATION + 1] = (uint8_t)(dest >> 8);
  ram[MR_FIELD_LEAD_FACING] = (uint8_t)(op[2] >> 1);                                 // the arrival flags
  ram[MR_FIELD_LEAD_TILE_X] = op[3];                                                 // the arrival tile
  ram[MR_FIELD_LEAD_TILE_Y] = op[4];
  static const uint8_t FACE[4] = { 0x01, 0x00, 0x03, 0x02 };           // C2/2509
  ram[WR_RETURN_FACING] = FACE[ram[MR_FIELD_LEAD_FACING] & 3];
}
void CtWorldObjOp05(uint8_t* ram, const uint8_t* op) {
  CtWorldLocationStores(ram, op);
  ram[MR_WORLD_LOOP_STATE] = 2;                                                     // C2/115E: the request
}

// Op 0x4E -- C2/181C: an indirect far call, `JSL $C21836` (`JML [$005B]`) on the three operand bytes, length 4. No
// target reports back to the script, so an unported target is reported and advanced over (sequence_table.md 9.17).
// The window object's two targets go through the host's hook (the host installs wipe.h CtOwWindowObject; a host
// without one reports the call and advances).
const uint8_t* g_owRom = NULL;   // the host's ROM image (CtWorldSetRom, below)
long g_owRomLen = 0;
static CtWorldOp4EHook g_owWinCall = NULL;
void CtWorldSetOp4EHook(CtWorldOp4EHook fn) { g_owWinCall = fn; }
// The picture loaders' body (see their cases in CtWorldObjOp4E): $0300-$0305 as the routine leaves them, then C3/0002.
// C3/0557 through the world's caller convention: the source from the table at $C6:<tbl> + x (3 bytes) into $0300-$0302,
// the destination $<bank>:<dst> into $0303-$0305, then the packet decompressed there.
void owFarLzTo(uint8_t* ram, uint8_t bank, uint16_t dst, uint16_t tbl, uint16_t x) {
  if (!g_owRom || g_owRomLen < ROM_BANK_C6 + tbl + x + 3) return;
  uint8_t p[3] = { owRB(ROM_BANK_C6 + tbl + x), owRB(ROM_BANK_C6 + tbl + x + 1), owRB(ROM_BANK_C6 + tbl + x + 2) };
  ram[WR_LZ_SRC_PTR] = p[0]; ram[WR_LZ_SRC_PTR + 1] = p[1]; ram[WR_LZ_SRC_PTR + 2] = p[2];
  ram[WR_LZ_DEST_PTR] = (uint8_t)dst; ram[WR_LZ_DEST_PTR + 1] = (uint8_t)(dst >> 8); ram[WR_LZ_DEST_PTR + 2] = bank;
  uint32_t a = (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16);
  uint8_t* out = ram + (bank == 0x7F ? 0x10000 : 0) + dst;
  if (!ct_lz_decompress_bounded(g_owRom, (size_t)g_owRomLen, out, 0x10000u - dst, ct_lz_hirom_offset(a)))
    fprintf(stderr, "owobj: the packet at $%06X did not decompress inside $%02X:%04X-$FFFF\n", a, bank, dst);
}
static void owFarLz(uint8_t* ram, uint16_t dst, uint16_t tbl, uint16_t x) { owFarLzTo(ram, 0x7F, dst, tbl, x); }
// C6/E368 (two = 0) and C6/E391 (two = 1) to C6/E3B8's RTL: the buffer of this frame and its pointers, C3/0008's circle
// around the LOW bytes of (+$14, +$18) with radius +$22, then every second line of each half drawn next to the centre and
// the lines this frees at the top and the bottom set to 0001 (left edge past the right one: no window).
static void owHalfCircle(uint8_t* ram, int two) {
  unsigned X = obW(ram + 0x4E);
  uint8_t* frame = ram + ((X + 0x24) & 0xFFFF);
  obPutW(frame, (uint16_t)(obW(frame) + 1));                        // INC $0024,X, and the bit of the NEW count
  unsigned buf = (frame[0] & 1) ? WR_HDMA_LINES1_B : WR_HDMA_LINES1_A;   // E36F-E37D / E398-E3A6
  if (two) buf += 0x620;
  obPutW(ram + (two ? WR_HDMA_TABLE2_PTRS : WR_HDMA1_PTR_A), (uint16_t)buf);
  obPutW(ram + (two ? WR_HDMA_TABLE2_PTRS + 2 : WR_HDMA1_PTR_B), (uint16_t)(buf + 0xE0));
  obPutW(ram + WR_CIRCLE_LINES_PTR, (uint16_t)buf);
  unsigned centre = obW(ram + ((X + 0x18) & 0xFFFF)), radius = obW(ram + ((X + 0x22) & 0xFFFF));
  ram[WR_CIRCLE_X] = ram[(X + 0x14) & 0xFFFF];                      // E3B8: 8-bit loads and stores
  ram[WR_CIRCLE_Y] = (uint8_t)centre;
  ram[WR_CIRCLE_RADIUS] = (uint8_t)radius;
  ram[WR_CIRCLE_LINES_PTR + 2] = 0x7E;
  if (g_owIrisCircle) g_owIrisCircle(ram, 0x00);                    // TDC / JSL C3/0008
  unsigned half = (radius >> 1) & 0xFFFF;
  unsigned mid = ((centre << 1) + buf + (centre >> 15)) & 0xFFFF;   // $19 (ASL / ADC, no CLC: the shifted-out bit)
  obPutW(ram + 0x19, (uint16_t)mid); obPutW(ram + 0x16, (uint16_t)(mid + 2));
  obPutW(ram + 0x13, (uint16_t)(mid - 2)); obPutW(ram + 0x10, (uint16_t)(mid - 4));
  obPutW(ram + 0x02, (uint16_t)half); obPutW(ram + 0x00, 0);
  for (int down = 0; down < 2; down++) {
    unsigned step = down ? 2 : 0xFFFE;
    unsigned src = down ? mid + 2 : mid - 4, dst = down ? mid : mid - 2, n = half;
    do {                                                            // (DEC / BNE: a count of 0 is 65536)
      dst &= 0xFFFF; src &= 0xFFFF;
      ram[dst] = ram[src]; ram[(dst + 1) & 0xFFFF] = ram[(src + 1) & 0xFFFF];
      src += 2 * step; dst += step; n = (n - 1) & 0xFFFF;
    } while (n);
    n = (half + 1) & 0xFFFF;
    do {
      dst &= 0xFFFF;
      ram[dst] = 0x01; ram[(dst + 1) & 0xFFFF] = 0x00;
      dst += step; n = (n - 1) & 0xFFFF;
    } while (n);
  }
}
void CtWorldObjOp4E(uint8_t* ram, const uint8_t* op) {
  uint32_t tgt = (uint32_t)op[1] | ((uint32_t)op[2] << 8) | ((uint32_t)op[3] << 16);
  switch (tgt) {
    // $C6:E2AF -- `TDC / STA $7F0062 / RTL` with M = 8 (C2/1823 SEP #20) and D = $0000 (the overworld keeps the
    // direct page at zero): the attract's step counter := 0, by the world scripts' "a button was pressed" arm
    // (`23 F0 00 rr` -> ... -> `4E AF E2 C6` -> `05 B1 01 ..`). Loc 1B1 then reads $7F0062 = 0 as "back to the title".
    case 0xC6E2AF:
      ram[B7_IMAGE(B7_ATTRACT_STEP)] = 0x00;
      break;
    // $C6:E241 (install + the first C3/01E4 call) and $C6:E27E (a call a frame): native (wipe.h CtOwWindowObject, through
    // the host's hook) over this WRAM; E241's HDMA channel 2 over $2127 (DMAP $40, table $7E:8A42) is the registers here.
    // disasm/notes/field_window_wipe.md. $C6:E595 / E5C5 (the wave over BG1) and $C6:E448 / E470 / E498 / E4BE (the
    // light's windows: $7E:8A35 / $8A42, DMAP 41 over $2126 / $2128): disasm/notes/ocean_palace_aftermath.md sec. 2.1.
    case 0xC6E000:                                                 // (C6/E000-E027: the same bytes; 1F3's Magic Cave)
    case 0xC6E318:                                                 // (C6/E318: the same bytes; 1F6's light, the Black Omen)
    case 0xC6E448:
      ram[WR_HDMA_TABLE1] = 0xF0; ram[WR_HDMA_TABLE1 + 3] = 0xF0; ram[WR_HDMA_TABLE1 + 6] = 0x00;  // E448-E453
      CtWorldHdmaSet(1, 0x41, 0x26, WR_HDMA_TABLE1); ram[WR_HDMAEN_SHADOW] |= 0x02;   // E457-E46D
      break;
    // $C6:E072 / E568 -- the dark sky's ramp over world 1F3 after the Black Tyrano. E072 installs HDMA channel 1 as DMAP
    // 40 over $2132 COLDATA (the indirect table $7E:8A35, `$8A21 = 8B56`, `$8A23 = 8BC6`) and fills $8B56-$8E05 with the
    // ramp; E568, a call a frame, moves both pointers down eight lines. disasm/notes/ow_objvm.md, "Source notes".
    case 0xC6E072: {
      ram[WR_HDMA_TABLE1] = 0xF0; ram[WR_HDMA_TABLE1 + 3] = 0xF0; ram[WR_HDMA_TABLE1 + 6] = 0x00;  // E074-E082
      CtWorldHdmaSet(1, 0x40, 0x32, WR_HDMA_TABLE1); ram[WR_HDMAEN_SHADOW] |= 0x02;   // E083-E099
      obPutW(ram + WR_HDMA1_PTR_A, WR_HDMA_LINES1_A); obPutW(ram + WR_HDMA1_PTR_B, WR_HDMA_LINES1_A + 0x70);  // E09D-E0A7
      memset(ram + WR_HDMA_LINES1_A, 0xFF, 0xE0);                  // E0AC-E0BC
      for (int k = 0; k < 30; k++) memset(ram + WR_HDMA_LINES1_A + 0xE0 + k * 8, 0xFE - k, 8);   // E0BF-E0EA
      memset(ram + WR_HDMA_LINES1_A + 0x1D0, 0xE0, 0xE0);          // E0EC-E0FC
      break;
    }
    case 0xC6E568:
      obPutW(ram + WR_HDMA1_PTR_A, (uint16_t)(obW(ram + WR_HDMA1_PTR_A) + 8)); obPutW(ram + WR_HDMA1_PTR_B, (uint16_t)(obW(ram + WR_HDMA1_PTR_B) + 8));
      break;
    // $C6:E694 -- a falling rock's random place over the world at Lavos's fall (playthrough leg 122): two bytes of the
    // C0/FE00 table at the 8-bit cursor $1B30 (E694-E6AB: SEP #30, the cursor stored back two on), `$08 = r0 & 7F`,
    // `$0A = r1 & 3F`; the object's +14 = `$E5` * 8 + $08 (the ADC takes the third ASL's carry) + 40, its +18 = 60 + $0A
    // (E6B4-E6CC, 16-bit).
    case 0xC6E694: {
      unsigned c = ram[WR_RNG_TABLE_CURSOR];
      unsigned r0 = owRB(ROM_FIELD_RNG_TBL + c);
      c = (c + 1) & 0xFF;
      unsigned r1 = owRB(ROM_FIELD_RNG_TBL + c);
      ram[WR_RNG_TABLE_CURSOR] = (uint8_t)(c + 1);
      ram[0x08] = (uint8_t)(r0 & 0x7F); ram[0x09] = 0; ram[0x0A] = (uint8_t)(r1 & 0x3F); ram[0x0B] = 0;
      unsigned X = obW(ram + 0x4E), e5 = obW(ram + WR_VIEW_COL + 2);
      unsigned v = ((e5 << 3) & 0xFFFF) + (r0 & 0x7F) + ((e5 >> 13) & 1);             // ASL x3 / ADC $08
      obPutW(ram + ((X + 0x14) & 0xFFFF), (uint16_t)(v + 0x40));                      // CLC / ADC #0040 / STA $14,X
      obPutW(ram + ((X + 0x18) & 0xFFFF), (uint16_t)(0x60 + (r1 & 0x3F)));            // E6C6-E6CC
      break;
    }
    // $C6:E101 -- a random place on a table: two bytes of C0/FE00 at the 8-bit cursor $1B30 (E103-E112); the first times
    // the object's +22, rounded (E125-E138), + 88 is +18, and +14 is a byte of the word at [$10] + (+18 - 8) * 2
    // (E145-E16F). disasm/notes/ow_objvm.md, "Source notes".
    case 0xC6E101: {
      unsigned c = ram[WR_RNG_TABLE_CURSOR];
      unsigned r0 = owRB(ROM_FIELD_RNG_TBL + c), r1 = owRB(ROM_FIELD_RNG_TBL + ((c + 1) & 0xFF));
      ram[0x00] = (uint8_t)r1; ram[WR_RNG_TABLE_CURSOR] = (uint8_t)(c + 2);
      unsigned X = obW(ram + 0x4E), b = ram[(X + 0x22) & 0xFFFF], p = r0 * b;
      unsigned a = (p & 0x80) ? ((p >> 8) + 1) & 0xFF : (p >> 8) & 0xFF;            // E125-E132
      if (a >= b) a = (a - 1) & 0xFF;                                                  // E133-E138
      unsigned y = ((a + 0x88) & 0xFFFF);
      obPutW(ram + ((X + 0x18) & 0xFFFF), (uint16_t)y);                                // E13B-E142
      unsigned off = (((y - 8) & 0xFFFF) << 1) & 0xFFFF;                              // E145-E14A
      ram[0x08] = (uint8_t)off; ram[0x09] = (uint8_t)(off >> 8);
      unsigned bank = ram[0x12], adr = (obW(ram + 0x10) + off) & 0xFFFF;
      uint8_t lo, hi;
      if (bank == 0x7E || bank == 0x7F) { const uint8_t* m = ram + (bank == 0x7F ? 0x10000 : 0);
        lo = m[adr]; hi = m[(adr + 1) & 0xFFFF]; }
      else { long o = ((long)(bank & 0x3F) << 16); lo = owRB(o | adr); hi = owRB(o | ((adr + 1) & 0xFFFF)); }
      obPutW(ram + ((X + 0x14) & 0xFFFF), (r1 & 0x80) ? hi : lo);                      // E150-E16C
      break;
    }
    // $C6:E2B5 -- a 32-bit step with the camera words (playthrough leg 114's world): (+12, $24) += (+1A, +1C) and
    // (+16, $2A) += (+1E, +20) (one CLC each, the carry into the direct-page word), then $24 += $1BF1, $2A += $1BF3 and
    // both cleared (E2DB-E2EE), then the velocities grow: (+1A, +1C) += 0DDB, (+1E, +20) += 0800 (E2F1-E314).
    case 0xC6E2B5: {
      unsigned X = obW(ram + 0x4E);
      #define OW_W(o) obW(ram + ((X + (o)) & 0xFFFF))
      #define OW_P(o, v) obPutW(ram + ((X + (o)) & 0xFFFF), (uint16_t)(v))
      uint32_t s = OW_W(0x12) + OW_W(0x1A); OW_P(0x12, s);
      uint32_t t = obW(ram + WR_BG3HOFS_SHADOW) + OW_W(0x1C) + (s >> 16); obPutW(ram + WR_BG3HOFS_SHADOW, (uint16_t)t);
      s = OW_W(0x16) + OW_W(0x1E); OW_P(0x16, s);
      t = obW(ram + WR_BG3VOFS_SHADOW) + OW_W(0x20) + (s >> 16); obPutW(ram + WR_BG3VOFS_SHADOW, (uint16_t)t);
      obPutW(ram + WR_BG3HOFS_SHADOW, (uint16_t)(obW(ram + WR_BG3HOFS_SHADOW) + obW(ram + WR_CAM_STEP_X)));
      obPutW(ram + WR_BG3VOFS_SHADOW, (uint16_t)(obW(ram + WR_BG3VOFS_SHADOW) + obW(ram + WR_CAM_STEP_Y)));
      obPutW(ram + WR_CAM_STEP_X, 0); obPutW(ram + WR_CAM_STEP_Y, 0);
      s = OW_W(0x1A) + 0x0DDB; OW_P(0x1A, s); OW_P(0x1C, OW_W(0x1C) + (s >> 16));
      s = OW_W(0x1E) + 0x0800; OW_P(0x1E, s); OW_P(0x20, OW_W(0x20) + (s >> 16));
      #undef OW_W
      #undef OW_P
      break;
    }
    // $C6:E77F -- `REP #20 / LDX $4E`, the object's 32-bit +1E/+20 += +22/+24 (CLC once, the carry through the high word).
    case 0xC6E77F: {
      unsigned X = obW(ram + 0x4E);
      uint32_t a = obW(ram + ((X + 0x1E) & 0xFFFF)) | ((uint32_t)obW(ram + ((X + 0x20) & 0xFFFF)) << 16);
      uint32_t d = obW(ram + ((X + 0x22) & 0xFFFF)) | ((uint32_t)obW(ram + ((X + 0x24) & 0xFFFF)) << 16);
      a += d;
      obPutW(ram + ((X + 0x1E) & 0xFFFF), (uint16_t)a); obPutW(ram + ((X + 0x20) & 0xFFFF), (uint16_t)(a >> 16));
      break;
    }
    case 0xC6E340:                                                 // (C6/E340: the same bytes)
    case 0xC6E470:
      ram[WR_HDMA_TABLE2] = 0xF0; ram[WR_HDMA_TABLE2 + 3] = 0xF0; ram[WR_HDMA_TABLE2 + 6] = 0x00;  // E470-E47B
      CtWorldHdmaSet(2, 0x41, 0x28, WR_HDMA_TABLE2); ram[WR_HDMAEN_SHADOW] |= 0x04;   // E47F-E495
      break;
    // $C6:E7FA, E90F, E9F5 -- world 0's map in perspective (world_map.c). disasm/notes/lavos_defeat_map.md.
    case 0xC6E7FA: CtWorldMapCellsWhole(ram); break;
    case 0xC6E90F: CtWorldMapTurnInit(ram); break;
    case 0xC6E9F5: CtWorldMapTurn(ram); break;
    // $C6:E368 / E391, a call a frame: a window circle squashed to half its height, into $8B56 / $8DF6 (channel 1) or $9176 /
    // $9416 (channel 2) by +$24 bit 0. disasm/notes/black_omen_after_zeal.md.
    case 0xC6E368: case 0xC6E391: owHalfCircle(ram, tgt == 0xC6E391); break;
    // $C6:E498 / E4BE, a call a frame: the window's table into $8B56 / $8DF6 (channel 1) or $9176 / $9416 (channel 2) by
    // +$26 bit 0, the pointers = it and it + $E0, +$26 up; then (E4E2) C3/0008's circle around (+$14, +$18) of radius +$22
    // (the host's C3/0077), stretched +$24 lines by E4FF: radius 0 -> one entry repeated down +$24 lines (E50F-E52B);
    // else the circle's top half moved +$24 lines down (E52E-E553) and the rows between filled with the centre's (E555-E563).
    case 0xC6E498: case 0xC6E4BE: {
      unsigned X = ram[0x4E] | (ram[0x4F] << 8);
      int two = tgt == 0xC6E4BE;
      unsigned par = ram[(X + 0x26) & 0xFFFF] & 1;
      unsigned buf = two ? (par ? WR_HDMA_LINES2_A + 0x2A0 : WR_HDMA_LINES2_A) : (par ? WR_HDMA_LINES1_B : WR_HDMA_LINES1_A);   // E49C-E4A7 / E4C2-E4CD
      obPutW(ram + (two ? WR_HDMA_TABLE2_PTRS : WR_HDMA1_PTR_A), (uint16_t)buf);   // E4AA / E4D0
      obPutW(ram + WR_CIRCLE_LINES_PTR, (uint16_t)buf);                         // E4AE / E4D4
      obPutW(ram + (two ? WR_HDMA_TABLE2_PTRS + 2 : WR_HDMA1_PTR_B), (uint16_t)(buf + 0xE0));   // E4B5 / E4DB
      { unsigned c = (ram[(X + 0x26) & 0xFFFF] | (ram[(X + 0x27) & 0xFFFF] << 8)) + 1;    // E4B9 / E4DF INC $0026,X
        ram[(X + 0x26) & 0xFFFF] = (uint8_t)c; ram[(X + 0x27) & 0xFFFF] = (uint8_t)(c >> 8); }
      #define OBW(o) ((unsigned)(ram[(X + (o)) & 0xFFFF] | (ram[(X + (o) + 1) & 0xFFFF] << 8)))
      obPutW(ram + WR_CIRCLE_X, (uint16_t)OBW(0x14)); obPutW(ram + WR_CIRCLE_Y, (uint16_t)OBW(0x18));   // E4E2-E4EB
      obPutW(ram + WR_CIRCLE_RADIUS, (uint16_t)OBW(0x22)); obPutW(ram + WR_CIRCLE_LINES_PTR + 2, 0x007E);                 // E4EE-E4F7
      if (g_owIrisCircle) g_owIrisCircle(ram, 0x00);                                   // E4FA TDC / E4FB JSL C3/0008
      unsigned b356 = ram[WR_CIRCLE_LINES_PTR] | (ram[WR_CIRCLE_LINES_PTR + 1] << 8);
      if (!OBW(0x22)) {                                            // E50A LDA $0022,X / BNE
        // (Every ADC of the stretch follows an ASL with no CLC: the carry is the shifted word's bit 15.)
        unsigned n8 = OBW(0x24), Y = ((OBW(0x18) << 1) + b356 + (OBW(0x18) >> 15)) & 0xFFFF;   // E50F-E51B ASL / ADC
        obPutW(ram + Y, (uint16_t)OBW(0x14));                      // E51C-E51F
        unsigned src = Y, dst = (Y + 1) & 0xFFFF, cnt = ((n8 << 1) - 2) & 0xFFFF;   // E522-E528
        for (unsigned k = 0; k <= cnt; k++) ram[(dst + k) & 0xFFFF] = ram[(src + k) & 0xFFFF];   // E529 MVN $7E,$7E
      } else {
        unsigned r352 = ram[WR_CIRCLE_Y] | (ram[WR_CIRCLE_Y + 1] << 8);
        // E52E-E536 `LDA $0352 / DEC A / ASL A / ADC $0356`: at centre line 0 the ASL of FFFF carries, so a8 = the buffer - 1.
        unsigned d352 = (r352 - 1) & 0xFFFF, a8 = ((d352 << 1) + b356 + (d352 >> 15)) & 0xFFFF;
        unsigned Y = a8, Xd = ((OBW(0x24) << 1) + a8 + (OBW(0x24) >> 15)) & 0xFFFF;   // E538-E541 ASL / ADC $08
        unsigned n = ram[WR_CIRCLE_RADIUS] | (ram[WR_CIRCLE_RADIUS + 1] << 8);             // E542-E545
        do {                                                       // E547-E553
          ram[Xd & 0xFFFF] = ram[Y & 0xFFFF]; ram[(Xd + 1) & 0xFFFF] = ram[(Y + 1) & 0xFFFF];
          Y = (Y - 2) & 0xFFFF; Xd = (Xd + 2) & 0xFFFF; n = (n - 1) & 0xFFFF;
        } while (n);
        unsigned cnt = ((OBW(0x24) << 1) + 0xFFFD + (OBW(0x24) >> 15)) & 0xFFFF, src = a8, dst = (a8 + 2) & 0xFFFF;   // E555-E562
        for (unsigned k = 0; k <= cnt; k++) ram[(dst + k) & 0xFFFF] = ram[(src + k) & 0xFFFF];   // E563 MVN $7E,$7E
      }
      #undef OBW
      break;
    }
    case 0xC6E595: {
      unsigned X = ram[0x4E] | (ram[0x4F] << 8);
      ram[WR_HDMA_TABLE3] = 0xF0; ram[WR_HDMA_TABLE3 + 3] = 0xF0; ram[WR_HDMA_TABLE3 + 6] = 0x00;  // E595-E5A3
      CtWorldHdmaSet(3, 0x42, 0x0E, WR_HDMA_TABLE3);               // E5A4-E5B5
      ram[WR_HDMAEN_SHADOW] |= 0x08;                               // E5B8 TSB $4A
      ram[(X + 0x22) & 0xFFFF] = 0; ram[(X + 0x23) & 0xFFFF] = 0;  // E5BC-E5C1
      break;
    }
    case 0xC6E5C5: {
      unsigned X = ram[0x4E] | (ram[0x4F] << 8);
      if (!g_owRom || g_owRomLen < 0xFD00) break;
      unsigned buf = (ram[(X + 0x24) & 0xFFFF] & 1) ? WR_HDMA_LINES3_A : WR_HDMA_LINES3_A + 0x2A0;   // E5CA-E5D9
      obPutW(ram + WR_HDMA_TABLE3_PTRS, (uint16_t)buf); obPutW(ram + WR_HDMA_TABLE3_PTRS + 2, (uint16_t)(buf + 0xE0));   // E5DC-E5E7
      { unsigned c = (ram[(X + 0x24) & 0xFFFF] | (ram[(X + 0x25) & 0xFFFF] << 8)) + 1;     // E5EB INC $0024,X (16-bit)
        ram[(X + 0x24) & 0xFFFF] = (uint8_t)c; ram[(X + 0x25) & 0xFFFF] = (uint8_t)(c >> 8); }
      unsigned ph = ram[(X + 0x22) & 0xFFFF] | (ram[(X + 0x23) & 0xFFFF] << 8), base = ram[WR_BG1VOFS_SHADOW] | (ram[WR_BG1VOFS_SHADOW + 1] << 8);
      for (int k = 0; k < 0xE0; k++, ph = (ph + 8) & 0xFFFF) {     // E5F3-E62E
        unsigned x = ph & 0x3FF, v = (unsigned)owRB(0xF900 + x) * 4, r;
        if (x >= 0x200) r = 0xFF00 | ((((~v) + 1) & 0xFFFF) >> 8);  // E604-E611
        else r = (v >> 8) & 0xFF;                                   // E613-E614
        r = (r + base) & 0xFFFF;                                    // E617 ADC $26
        ram[(buf + 2 * k) & 0xFFFF] = (uint8_t)r; ram[(buf + 2 * k + 1) & 0xFFFF] = (uint8_t)(r >> 8);
      }
      { unsigned p = (ram[(X + 0x22) & 0xFFFF] | (ram[(X + 0x23) & 0xFFFF] << 8)) + 8;     // E630-E639
        ram[(X + 0x22) & 0xFFFF] = (uint8_t)p; ram[(X + 0x23) & 0xFFFF] = (uint8_t)(p >> 8); }
      break;
    }
    // $C6:E170 / E1FF / E237 -- the fixed colour's ramp (1F4, the Blackbird's flight after Dalton). E170: channel 2 = DMAP
    // 40 to $2132 (table $7E:8A42, `$8A25 = 9176`, `$8A27 = 91E6`) and the 48 ramp bytes at $7E:91E6; E1FF: the same 48
    // bytes at $7E:9176 + the caller's +$22; E237: `$00 = ($1BA9 & 3C) >> 2`. ow_objvm.md, "The natives of 2026-11-18".
    case 0xC6E170: case 0xC6E1FF: {
      unsigned at = WR_HDMA_LINES2_A + 0x70;
      if (tgt == 0xC6E170) {
        ram[WR_HDMA_TABLE2] = 0xF0; ram[WR_HDMA_TABLE2 + 3] = 0xF0; ram[WR_HDMA_TABLE2 + 6] = 0x00;
        CtWorldHdmaSet(2, 0x40, 0x32, WR_HDMA_TABLE2); ram[WR_HDMAEN_SHADOW] |= 0x04;
        obPutW(ram + WR_HDMA_TABLE2_PTRS, WR_HDMA_LINES2_A); obPutW(ram + WR_HDMA_TABLE2_PTRS + 2, WR_HDMA_LINES2_A + 0x70);
        memset(ram + WR_HDMA_LINES2_A, 0xFF, 0x71); ram[WR_HDMA_LINES2_A + 1] = 0xFF;   // (the word's high byte 00 is the MVN's first target)
        memset(ram + WR_HDMA_LINES2_A + 0x70, 0xE0, 0x71);
      } else {
        unsigned X = ram[0x4E] | (ram[0x4F] << 8);
        at = ((unsigned)(ram[(X + 0x22) & 0xFFFF] | (ram[(X + 0x23) & 0xFFFF] << 8)) + WR_HDMA_LINES2_A) & 0xFFFF;
      }
      uint8_t a = 0xF0;
      for (int k = 0; k < 8; k++, a--) for (int j = 0; j < 2; j++) { ram[at] = a; at = (at + 1) & 0xFFFF; }
      for (int k = 0; k < 8; k++, a--) for (int j = 0; j < 4; j++) { ram[at] = a; at = (at + 1) & 0xFFFF; }
      break;
    }
    case 0xC6E237: ram[0x00] = (uint8_t)((ram[WR_STORY_FLAGS + 2] & 0x3C) >> 2); break;
    case 0xC6E241: case 0xC6E27E: {
      if (tgt == 0xC6E241) CtWorldHdmaSet(2, 0x40, 0x27, WR_HDMA_TABLE2);   // E241: channel 2 = window 1's right edge
      int r = g_owWinCall ? g_owWinCall(ram, tgt) : -1;
      if (r) { static int said = 0;
        if (!said) { said = 1; fprintf(stderr, "owobj: op 4E -> $%06X not run (%s, r=%d) -- the script advances, the window is not stepped\n",
                                        tgt, g_owWinCall ? "no ROM" : "no host hook", r); } }
      break;
    }
    // The picture loaders, four routines of one shape in bank C6: the packet named by the three-byte record at tbl + x,
    // decompressed by C3/0002 (= C3/0557; its $0308-$0316 workspace is not kept) to $7F:dst. Lavos's rising (1F4) runs
    // E028 (the picture) and E04D (its palettes, $7F:8C00/8C20/8C40). disasm/notes/ocean_palace_aftermath.md.
    case 0xC6E028: owFarLz(ram, B7_WORLD_UNPACK, 0xFDF0, 0x06); break;
    case 0xC6E04D: owFarLz(ram, B7_WORLD_COLOURS, 0xFEA0, 0x03); break;
    case 0xC6E64A: owFarLz(ram, B7_WORLD_UNPACK, 0xFDF0, 0x27); break;
    case 0xC6E66F: owFarLz(ram, B7_WORLD_COLOURS, 0xFEA0, 0x06); break;
    // The held song's flag: E63D `LDA #01 / STA $7F01ED / RTL`, E644 `TDC / STA $7F01ED / RTL` (M = 8, D = 0). While it is set
    // the loader's zoning arm C2/2F0F plays $7E:29AE instead of the cell's song (1F4's script stores 0D there just before,
    // `13 00 00 0D` / `34 D1 7B`).
    case 0xC6E63D: ram[B7_IMAGE(B7_SONG_HELD)] = 0x01; break;
    case 0xC6E644: ram[B7_IMAGE(B7_SONG_HELD)] = 0x00; break;
    // $C6:EE23 `REP #20 / LDX $4E / CLC / LDA $08 / ADC $0022,X / STA $0022,X / RTL`: the word $08 added to the object's +22.
    case 0xC6EE23: {
      unsigned X = ram[0x4E] | (ram[0x4F] << 8);
      unsigned v = (unsigned)(ram[0x08] | (ram[0x09] << 8)) + (ram[(X + 0x22) & 0xFFFF] | (ram[(X + 0x23) & 0xFFFF] << 8));
      ram[(X + 0x22) & 0xFFFF] = (uint8_t)v; ram[(X + 0x23) & 0xFFFF] = (uint8_t)(v >> 8);
      break;
    }
    // $C6:EE31 `LDA $00 / STA $7F00CD / RTL` (M = 8): the byte the script staged in $00 into $7F:00CD. The Epoch's trip
    // from the 2300 A.D. dome (world 1F2) stores 01 here as it hands over to loc 0F3 (cartridge, leg 109 f11617).
    case 0xC6EE31: ram[B7_IMAGE(B7_EPOCH_ARRIVAL)] = ram[0x00]; break;
    // $C6:EE38 `LDA $7F01F5 / AND #FE / STA $7F01F5 / RTL`.
    case 0xC6EE38: ram[B7_IMAGE(B7_WORLD_FLAGS_5)] &= (uint8_t)~0x01; break;
    default: {
      static unsigned said[32]; static int nsaid = 0;              // (named once per target)
      int seen = 0;
      for (int i = 0; i < nsaid; i++) if (said[i] == (unsigned)tgt) seen = 1;
      if (!seen && nsaid < 32) { said[nsaid++] = (unsigned)tgt;
        fprintf(stderr, "owobj: op 4E -> $%06X is an UNDERIVED far target -- advancing 4 per "
                        "C2/1832 without running it\n", tgt); }
      break;
    }
  }
}

// The script's bank: C2/0F63 loads `$5A = $0009,X` and reads `[$58]` long, so a VM object runs from whatever bank its
// +09 names (the world's scripts at $7F:0400; the fades $C2:2EC1 / $C2:2EC4, spawned by C2/04D9 with A = $C2). The ROM
// image is the host's (CtWorldSetRom); without one, and for any bank that is neither $7E nor a ROM bank, the read is
// from $7F. disasm/notes/ow_objvm.md.
void CtWorldSetRom(const uint8_t* rom, long len) { g_owRom = rom; g_owRomLen = len; }
// C3/0077's circle (JSL C3/0008), the host's (CtIrisCircleImage, the field's port over the same 128 KB image layout): the
// $C6:E498 / E4BE window objects call it. Without one the objects leave their table as it was.
void CtWorldSetIrisCircle(void (*fn)(uint8_t* wram128, uint8_t arg)) { g_owIrisCircle = fn; }
static const uint8_t* obScript(const uint8_t* ram, uint8_t bank, uint16_t pc, uint8_t* buf) {
  if (bank == 0x7E) return ram + pc;
  if (bank >= 0xC0 && g_owRom) {
    long o = ((long)(bank - 0xC0) << 16) | pc;
    owRomWin(buf, o);
    return buf;
  }
  return ram + 0x10000 + pc;
}

// C2/09C5's direct-page words: what the per-layer rebuild leaves in $00-$1B and the scroll shadows (the tilemap itself
// is CtWorldTilemapBuild's). C3/02DD (the seed) reads $0008 later in the same pass, so they are kept. The trace is in
// disasm/notes/overworld.md, "The tilemap rebuild's direct-page words (C2/09C5)".
static void owW16(uint8_t* ram, int a, unsigned v) { ram[a] = (uint8_t)v; ram[a + 1] = (uint8_t)(v >> 8); }
unsigned owRomW(unsigned bankC2off) {
  long o = ROM_BANK_C2 + (long)bankC2off;
  return (g_owRom && o + 1 < g_owRomLen) ? (unsigned)(owRB(o) | (owRB(o + 1) << 8)) : 0u;
}
static void owRebuildScratch(uint8_t* ram, int bg) {
  int x = bg * 2;
  unsigned e3 = ram[WR_VIEW_COL + x] | (ram[WR_VIEW_COL + 1 + x] << 8), e7 = ram[WR_VIEW_ROW + x] | (ram[WR_VIEW_ROW + 1 + x] << 8);
  unsigned s20 = (e3 << 3) & 0xFFFF, s26 = (e7 << 3) & 0xFFFF;
  owW16(ram, 0x20 + x, s20); owW16(ram, 0x26 + x, s26);
  unsigned w14 = owRomW(0x0556 + x), w16 = owRomW(0x055C + x), w10 = owRomW(0x0562 + x);
  unsigned w08 = (e3 & 1) ? (e3 >> 1) : (((e3 >> 1) - 1) & 0xFFFF);
  if (w08 & 0x8000) w08 = 0x5F;
  unsigned w0A = (e7 & 1) ? (e7 >> 1) : (((e7 >> 1) - 1) & 0xFFFF);
  if (w0A & 0x8000) w0A = 0x3F;
  unsigned w0C = ((s20 - ((s20 & 8) ? 8 : 16)) & 0x1FF), w0E = ((s26 - ((s26 & 8) ? 8 : 16)) & 0xFF);
  unsigned w00 = 0, w04 = 0, w06 = 0, w12 = 0, w18 = 0, w1A = 0;
  for (int row = 0; row < 18; row++) {
    w00 = 16; w18 = (w08 + w16) & 0xFFFF; w1A = (w0A << 6) & 0xFFFF; w04 = (w0A * 96) & 0xFFFF; w06 = (w0E & 0xF0) >> 2;
    for (int col = 0; col < 16; col++) {
      w04 = (w04 + 0x60) & 0xFFFF; if (w04 >= 0x1800) w04 = 0;
      w06 = (w06 + 4) & 0x3F; w00--;
    }
    unsigned t = w0C >> 3; if (t >= 0x20) t += 0x3E0; w12 = (t + w10) & 0xFFFF;
    w08 = (w08 + 1 >= 0x60) ? 0 : w08 + 1; w0C = (w0C + 0x10) & 0x1FF;
  }
  owW16(ram, 0x00, w00); owW16(ram, 0x02, 0); owW16(ram, 0x04, w04); owW16(ram, 0x06, w06); owW16(ram, 0x08, w08);
  owW16(ram, 0x0A, w0A); owW16(ram, 0x0C, w0C); owW16(ram, 0x0E, w0E); owW16(ram, 0x10, w10); owW16(ram, 0x12, w12);
  owW16(ram, 0x14, w14); owW16(ram, 0x16, w16); owW16(ram, 0x18, w18); owW16(ram, 0x1A, w1A);
}

// C2/04D9: `STA $01 / STX $0A / LDX #0F63 / JSR C2/048A`, then +07 = the pc, +09 = the bank, +0A = 0 -- a VM object started
// on a script by code outside the object pass (the main loop's state 3, the menu). C2/048A's MVN copies +05..+3F from the
// block $4E names, which outside the pass is the last one the previous pass visited (C2/053C `STX $4E`).
// C2/04D9 / C2/04FB's own stores, before C2/048A / C2/04CD: `STA $01` (the bank), `STX $0A` (the pc), `LDX #0F63` -> $08.
static void obSpawnScratch(uint8_t* ram, uint8_t bank, uint16_t pc) {
  ram[0x01] = bank; ram[0x0A] = (uint8_t)pc; ram[0x0B] = (uint8_t)(pc >> 8);
  ram[0x08] = 0x63; ram[0x09] = 0x0F;
}
void CtWorldSpawnVm(uint8_t* ram, uint8_t bank, uint16_t pc) {
  obSpawnScratch(ram, bank, pc);
  uint16_t par = (uint16_t)(ram[0x4E] | (ram[0x4F] << 8));
  for (int n = 0; n < 60; n++) {
    uint8_t* C = ram + OWOBJ_CHILD_BASE + n * OWOBJ_STRIDE;
    if (obW(C)) continue;
    obPutW(C, OWOBJ_CLASS_VM); C[2] = 0; C[3] = 0; C[4] = 0;
    if ((long)par + 0x40 <= 0x10000) memmove(C + OWOBJ_GOSUB, ram + par + OWOBJ_GOSUB, 0x3B);
    obPutW(C + OWOBJ_PC, pc); C[0x09] = bank; C[OWOBJ_WAIT] = 0;
    CtWorldRandomPlace(ram, C, 0);
    return;
  }
  // A full table: C2/048A falls out at 04A2 with X = $1B30 (past the last block) and writes nothing, and 04E3-04F7's
  // `TXA / SEC / SBC #0040` still stores the pc, the bank and the wait into the LAST block ($1AF0), restarting whatever
  // runs there (as op 09's, below).
  uint8_t* L = ram + OWOBJ_END - OWOBJ_STRIDE;
  obPutW(L + OWOBJ_PC, pc); L[0x09] = bank; L[OWOBJ_WAIT] = 0;
}

// C2/048A for a native class: the first free block from $0C30 (60 of them), the class word, +2 and the 16-bit +3/+4
// zeroed, then the MVN of the parent's +05..+3F. (Op $09's VM clone and C2/04D9 install a script pointer on top.)
void obAllocNative(uint8_t* ram, const uint8_t* B, uint16_t cls) {
  ram[0x08] = (uint8_t)cls; ram[0x09] = (uint8_t)(cls >> 8);   // 048A STX $08 -- before the search, full table or not
  for (int n = 0; n < 60; n++) {
    uint8_t* C = ram + OWOBJ_CHILD_BASE + n * OWOBJ_STRIDE;
    if (obW(C)) continue;
    obPutW(C, cls); C[2] = 0; C[3] = 0; C[4] = 0;
    memmove(C + OWOBJ_GOSUB, B + OWOBJ_GOSUB, 0x3B);
    owRandomPlaceToChild(ram, B, C);
    return;
  }
}

// One VM step pass for one object: run ops until a yield. Returns 0 if the object died.
static int g_obTrace = -1;                          // CT_OWOBJTRACE, see obRun's loop
int obRun(uint8_t* ram, uint8_t* B) {
  uint16_t pc = obW(B + OWOBJ_PC);
  uint8_t opbuf[8];
  // No op budget: the dispatcher (C2/0F73: `LDA [$58] / ASL A / TAX / JSR ($0F91,X) / BEQ ->0F8E / CLC /
  // ADC $58 / STA $58 / ... / BRA ->0F73`) runs opcodes until a handler returns zero. A bootstrap may run
  // many ops in one frame, and cutting it short shifts C2/048A's first-fit slots (sequence_table.md 9.10).
  // The counter is only a guard against a script that never yields (which would hang the ROM too).
  for (int guard = 0; guard < 65536; guard++) {
    // C2/0F80-0F86 `ADC $58 / STA $58 / LDX $4E / STA $0007,X`: the block's +07 is the running pc after every advance (a
    // jump's too -- it returns its distance in A), not only when the visit ends. It is what C2/048A's MVN hands a child:
    // the lead and the followers the bootstrap allocates with op $35 carry their own op's address there (the cartridge's
    // $0482 / $0488 / $048D on the 600 A.D. map).
    obPutW(B + OWOBJ_PC, pc);
    const uint8_t* op = obScript(ram, B[0x09], pc, opbuf);   // [$58] long, bank = +09 (C2/0F67)
    int adv = -1;                                   // -1 = yield (keep pc)
    // CT_OWOBJTRACE=1: one line per opcode executed, to compare the port with the cartridge op by op.
    if (g_obTrace < 0) g_obTrace = getenv("CT_OWOBJTRACE") ? 1 : 0;
    if (g_obTrace)
      printf("obrun: pc=%04X op=%02X %02X %02X %02X %02X\n", pc,
             op[0], op[1], op[2], op[3], op[4]);
    switch (op[0]) {
      case 0x00:                                    // reset state (keep +07/+09/+0A)
        // C2/1039-108A, sixteen-bit stores: `STZ $0005,X / $000B,X / $000D,X / $000E,X / $0010,X .. $003E,X` -- the
        // attribute +0F goes with +0E (the bootstrap object inherits block $0B30's, the field's `$0B3F`: 40 on 1F7's load of
        // playthrough leg 44, 00 in every child after this op).
        obPutW(B + OWOBJ_GOSUB, 0); obPutW(B + OWOBJ_ANIM, 0); obPutW(B + OWOBJ_ANIMBK, 0); obPutW(B + 0x0E, 0);
        for (int i = 0x10; i < OWOBJ_STRIDE; i += 2) obPutW(B + i, 0);
        adv = 1; break;
      case 0x01: B[OWOBJ_ATTR] = (uint8_t)((B[OWOBJ_ATTR] & 0xF1) | op[1]); adv = 2; break;
      case 0x02: B[OWOBJ_ATTR] = (uint8_t)((B[OWOBJ_ATTR] & 0x4F) | op[1]); adv = 2; break;
      // C2/10CD -- a palette row. The operands go into the script's own block (+35/+36 the source word, +37 its bank,
      // +32 the CGRAM row, +33 = 0, +34) and reach the child (class $1DD4, obPalRow) through C2/048A's MVN; the
      // dispatcher's +32 clear after the advance then zeroes the parent's copy. This is the world's palette animation:
      // a row cycled through frames of the $7E:C000 packet the loader decompresses (C2/2930). disasm/notes/ow_objvm.md.
      case 0x04:
        B[0x35] = op[1]; B[0x36] = op[2]; B[0x37] = op[3];
        B[0x32] = op[4]; B[0x33] = 0; B[0x34] = op[5];
        obAllocNative(ram, B, 0x1DD4);
        adv = 6; break;
      // C2/10BF -- a VRAM upload: the op only spawns class $1CF5 (obVramUp below) and steps over its nine operand bytes;
      // the child reads them through its copy of the parent's +07 (C2/0F86 stores the pc after every advance: the loop's
      // head), as in 0x28/0x29. disasm/notes/ocean_palace_aftermath.md sec. 1.
      case 0x03:
        obAllocNative(ram, B, 0x1CF5);
        adv = 10; break;
      case 0x05: CtWorldObjOp05(ram, op); adv = 5; break;   // C2/1100 -- enter a location
      // C2/1B2F -- copy a rectangle of the map: `4F sb sx sy db dx dy w h`. Each end is a map buffer of $7E -- $4000 when its
      // first operand is 01, else $5800 -- plus `y * $60` (`STA $4202 / LDA #60 / STA $4203`, the row stride) + x; $10-$12 /
      // $13-$15 hold the two long pointers. Then h rows ($01, `DEC $01 / BNE`) of w bytes ($00 -> $02 each row) through
      // WMADD ($2181 = $13 per row, $2183 = 7E, `LDA [$10],Y / STA $2180`), both pointers + $60 a row. 1BDC LDA #0009.
      case 0x4F: {
        uint16_t src = (uint16_t)((op[1] == 1 ? 0x4000 : 0x5800) + op[3] * 0x60 + op[2]);
        uint16_t dst = (uint16_t)((op[4] == 1 ? 0x4000 : 0x5800) + op[6] * 0x60 + op[5]);
        int w = op[7] ? op[7] : 256, h = op[8] ? op[8] : 256;   // `DEC $02 / BNE` and `DEC $01 / BNE` from a zero: 256
        for (int r = 0; r < h; r++) {
          for (int k = 0; k < w; k++) ram[(uint16_t)(dst + k)] = ram[(uint16_t)(src + k)];
          src = (uint16_t)(src + 0x60); dst = (uint16_t)(dst + 0x60);
        }
        ram[0x00] = op[7]; ram[0x01] = 0; ram[0x02] = 0;
        ram[0x10] = (uint8_t)src; ram[0x11] = (uint8_t)(src >> 8); ram[0x12] = 0x7E;
        ram[0x13] = (uint8_t)dst; ram[0x14] = (uint8_t)(dst >> 8); ram[0x15] = 0x7E;
        adv = 9; break;
      }
      case 0x07: {                                  // plot a tile byte into a map buffer
        static const uint16_t BASES[6] = { 0x4000, 0x5800, 0x7000, 0x6000, 0x6800, 0x7000 };
        int bi = op[1] ? op[1] - 1 : 0;
        ram[BASES[bi % 6] + op[2] + op[3] * 0x60] = op[4];
        adv = 5; break;
      }
      case 0x08: {                                  // register a sub-script ptr by area id
        uint16_t ptr = (uint16_t)(op[1] | (op[2] << 8));
        if (op[3] == 7) obPutW(ram + WR_EVENT_SPARE_SCRIPT, ptr);
        else if (op[3] == ram[BR_PARTY_CHAR_ID]) obPutW(ram + WR_EVENT_MEMBER_SCRIPT, ptr);
        else if (op[3] == ram[BR_PARTY_CHAR_ID + 1]) obPutW(ram + WR_EVENT_MEMBER_SCRIPT + 2, ptr);
        else if (op[3] == ram[BR_PARTY_CHAR_ID + 2]) obPutW(ram + WR_EVENT_MEMBER_SCRIPT + 4, ptr);
        adv = 4; break;
      }
      case 0x09: case 0x43: {                       // spawn a VM clone child
        obSpawnScratch(ram, op[3], (uint16_t)(op[1] | (op[2] << 8)));   // C2/11F6 / 1A2D -> C2/04D9 / 04FB
        int base = op[0] == 0x43 ? OWOBJ_BASE : OWOBJ_CHILD_BASE, count = op[0] == 0x43 ? 4 : 60;
        // C2/048A (C2/04CD for op 43: 4 blocks from $0B30) returns X = the block + $40, or the block past the searched
        // ones when every one is taken (04A2); C2/04E3-04F7 / 0507-051B store the pc, the bank and the wait at X - $40
        // either way, so a full table restarts its LAST block ($1AF0 for op 09, $0BF0 for op 43). C2/04AA's
        // `STZ $0003,X` is 16-bit: +3 and +4. disasm/notes/ow_objvm.md, "Source notes".
        uint8_t* C = NULL;
        for (int n = 0; n < count; n++) {
          uint8_t* K = ram + base + n * OWOBJ_STRIDE;
          if (obW(K)) continue;
          C = K;
          obPutW(C, OWOBJ_CLASS_VM); C[2] = C[3] = C[4] = 0;
          memcpy(C + OWOBJ_GOSUB, B + OWOBJ_GOSUB, 0x3B);
          owRandomPlaceToChild(ram, B, C);
          break;
        }
        if (!C) C = ram + base + (count - 1) * OWOBJ_STRIDE;
        obPutW(C + OWOBJ_PC, (uint16_t)(op[1] | (op[2] << 8)));
        C[0x09] = op[3]; C[OWOBJ_WAIT] = 0;
        adv = 4; break;
      }
      case 0x35: {                                  // C2/1839: allocate a native-class object
        // `LDY #01 / LDA [$58],Y / TAX / JSR $048A / LDA #0003` -- the operand is the class word, and unlike op $09
        // no script pointer is installed (e.g. world 5's bootstrap `35 49 78`, sequence_table.md 9.5).
        // C2/048A zeroes +2 and the 16-bit +3/+4, then copies the parent's +5..+3F.
        obAllocNative(ram, B, (uint16_t)(op[1] | (op[2] << 8)));
        adv = 3; break;
      }
      // C2/1947 -- `LDA [$58],Y / STA $00 / JSR $09C5`, length 2. C2/09C5 rebuilds one BG's whole tilemap (`$00 & 3`: 1 =
      // BG1, 2 = BG2) and re-derives its camera word from the cells (09D8-09E7) inside the object pass, so an object later
      // in the same pass scrolls from the new place. Not ported: `$00` = 0 (C2/0A6A) only advances. sequence_table.md.
      case 0x3E:
        if (g_obStream && (op[1] & 3) >= 1 && (op[1] & 3) <= 2) {
          int bg = (op[1] & 3) - 1;
          owTilemapBuildBg(g_obStream, ram, bg);
          owRebuildScratch(ram, bg);                   // C2/09C5 leaves its direct-page words (C3/02DD reads $0008)
          int k = 0;
          for (int q = 0; q < g_obStream->nPend; q++)
            if (g_obStream->pend[q].bg != bg) g_obStream->pend[k++] = g_obStream->pend[q];
          g_obStream->nPend = k;
        }
        adv = 2; break;
      case 0x0A: B[op[1]] = 0; adv = 2; break;
      case 0x0B: B[op[1]]++; adv = 2; break;        // C2/121D: B[operand]++ (the fair's release-3 sub 07FC
                                                    // interleaves 0B between its 3 spawns)
      case 0x0C: B[op[1]]--; adv = 2; break;        // C2/1230: `LDA ($4E),Y / DEC A / STA ($4E),Y`, Y = the operand
      case 0x0D: B[op[1]] = op[2]; adv = 3; break;  // C2/1243
      case 0x0E: B[op[1]] |= op[2]; adv = 3; break;
      case 0x0F: B[op[1]] &= (uint8_t)~op[2]; adv = 3; break;   // C2/126D (the op table C2/0F91)
      case 0x10: ram[op[1] | (op[2] << 8)] = 0; adv = 3; break;
      case 0x11: ram[op[1] | (op[2] << 8)]++; adv = 3; break;
      // C2/12A7 / C2/12B8 / C2/12CE -- the other three absolute-WRAM writers, same shape as 0x10/0x11:
      //   0x12 DEC abs (len 3) | 0x13 abs := imm (len 4, imm read at Y=3) | 0x14 abs |= imm (len 4).
      // 0x13 is how a world sets its colour math: $0046 is the CGADSUB shadow the NMI pushes to $2131 (C2/0296), and
      // each world's script stores it (world 0: 0x44 half-add on BG3; world 1: 0x04 full add). ow_colour_math_per_world.md.
      case 0x12: ram[op[1] | (op[2] << 8)]--; adv = 3; break;
      case 0x13: {
        int a = op[1] | (op[2] << 8);                       // (DB 00: $2000-$5FFF is the hardware, not the WRAM -- `13 01 21 63`,
        if (a < 0x2000 || a >= 0x6000) ram[a] = op[3];      //  OBSEL, which the mode-7 pictures take as OW_OBSEL_MAP)
        adv = 4; break;
      }
      case 0x14: ram[op[1] | (op[2] << 8)] |= op[3]; adv = 4; break;
      case 0x1A: pc = (uint16_t)((op[1] | (op[2] << 8)) + 1); obPutW(B + OWOBJ_OPSTATE, 0); continue;   // C2/136A (the op table C2/0F91)
      case 0x1B:   // C2/1375 (the op table C2/0F91)
        if (--B[op[1]] != 0) { pc = (uint16_t)(pc + (int8_t)op[2]); obPutW(B + OWOBJ_OPSTATE, 0); continue; }
        adv = 3; break;
      case 0x22: if (ram[op[1] | (op[2] << 8)] == 0) { pc = (uint16_t)(pc + (int8_t)op[3]); obPutW(B + OWOBJ_OPSTATE, 0); continue; } adv = 4; break;
      case 0x23: if (ram[op[1] | (op[2] << 8)] != 0) { pc = (uint16_t)(pc + (int8_t)op[3]); obPutW(B + OWOBJ_OPSTATE, 0); continue; } adv = 4; break;
      // C2/14AD -- op 0x25's opposite: `CMP $0000,X / BEQ ->14CC` steps 5 when the byte equals the operand, else returns the
      // sign-extended offset (`TDC / INY / LDA [$58],Y / BPL / ORA #FF00`) and the dispatcher jumps by it.
      case 0x24: if (ram[op[1] | (op[2] << 8)] != op[3]) { pc = (uint16_t)(pc + (int8_t)op[4]); obPutW(B + OWOBJ_OPSTATE, 0); continue; } adv = 5; break;
      // C2/1A52 (0x44) / C2/1AAC (0x45) -- set / clear bit 7 of a record: `JSR ($1A70,X)` on operand 1 (three real entries --
      // the table's later words are the code after it) points $10 at record operand 2 of one of three $7E arrays:
      //   1A76  $10 = $7E00 + n * 7  (the world's entrance records)   1A8A  $8300 + n * 3   1A9B  $8180 + n * 3
      // (each `STA $00` the 16-bit n first), then $12 = 7E and `LDA [$10] / ORA #80` (0x44) or `AND #7F` (0x45). Three bytes.
      case 0x44: case 0x45: {
        static const uint16_t BASE[3] = { 0x7E00, 0x8300, 0x8180 };
        static const uint8_t SIZE[3] = { 7, 3, 3 };
        if (op[1] > 2) { static int said = 0;
          if (!said) { said = 1; fprintf(stderr, "owobj: op %02X sub %02X is past C2:1A70's three entries -- not run\n", op[0], op[1]); }
          adv = 3; break; }
        uint16_t a = (uint16_t)(BASE[op[1]] + op[2] * SIZE[op[1]]);
        ram[0x00] = op[2]; ram[0x01] = 0;
        ram[0x10] = (uint8_t)a; ram[0x11] = (uint8_t)(a >> 8); ram[0x12] = 0x7E;
        if (op[0] == 0x44) ram[a] |= 0x80; else ram[a] &= 0x7F;
        adv = 3; break;
      }
      case 0x25: if (ram[op[1] | (op[2] << 8)] == op[3]) { pc = (uint16_t)(pc + (int8_t)op[4]); obPutW(B + OWOBJ_OPSTATE, 0); continue; } adv = 5; break;
      case 0x26: if ((ram[op[1] | (op[2] << 8)] & op[3]) != 0) { pc = (uint16_t)(pc + (int8_t)op[4]); obPutW(B + OWOBJ_OPSTATE, 0); continue; } adv = 5; break;   // C2/14F7 (the op table C2/0F91)
      case 0x27: if ((ram[op[1] | (op[2] << 8)] & op[3]) == 0) { pc = (uint16_t)(pc + (int8_t)op[4]); obPutW(B + OWOBJ_OPSTATE, 0); continue; } adv = 5; break;   // C2/151C (the op table C2/0F91)
      case 0x4C: if (ram[op[1] | (op[2] << 8)] < op[3]) { pc = (uint16_t)(pc + (int8_t)op[4]); obPutW(B + OWOBJ_OPSTATE, 0); continue; } adv = 5; break;   // C2/1541 (the op table C2/0F91)
      // C2/1566 -- op $4C's mirror: `CMP [$58],Y / BCC ->1585` falls through when the cell is below the
      // immediate, so the branch is >=. Sign-extended displacement on the taken arm (`BPL / ORA #FF00`),
      // `LDA #0005` on the other. World 0's bootstrap uses it (`4D A6 1B 51 09` at $7F:0503).
      case 0x4D: if (ram[op[1] | (op[2] << 8)] >= op[3]) { pc = (uint16_t)(pc + (int8_t)op[4]); obPutW(B + OWOBJ_OPSTATE, 0); continue; } adv = 5; break;
      // C2/158B (0x28) / C2/1599 (0x29): `LDX #20A2` / `LDX #2105`, `JSR C2/048A`, `LDA #0002` -- allocate the native
      // fade object: 0x28 fades out, 0x29 fades in (obFade below). The child finds its rate through C2/048A's copy of
      // the parent's +07, this op's address (C2/0F86 stores the pc after every advance: the loop's head), reading
      // `[+07],Y` with Y = 1.
      case 0x28: case 0x29: {
        obAllocNative(ram, B, op[0] == 0x28 ? 0x20A2 : 0x2105);
        adv = 2; break;
      }
      case 0x2A: case 0x2B: {                       // C2/15A7 / 15B5: the mosaic up (class $21F8) / down ($2194), 2 operands
        obAllocNative(ram, B, op[0] == 0x2A ? 0x21F8 : 0x2194);
        adv = 3; break;
      }
      // C2/15C3: the place, `STA $0014,X / STZ $0012,X` and `STA $0018,X / STZ $0016,X` -- the fractions cleared with it (the
      // 600 A.D. event's second arc lands a pixel lower with the last arc's fraction kept).
      case 0x2C: obPutW(B + OWOBJ_XPOS, (uint16_t)(op[1] | (op[2] << 8))); obPutW(B + OWOBJ_XFRAC, 0);
                 obPutW(B + OWOBJ_YPOS, (uint16_t)(op[3] | (op[4] << 8))); obPutW(B + OWOBJ_YFRAC, 0);
                 CtWorldRandomPlace(ram, B, 0); adv = 5; break;
      // C2/15E3 (op 2E) / C2/15F9 (op 2F): the velocity words
      case 0x2E: obPutW(B + OWOBJ_VELXF, (uint16_t)(op[1] | (op[2] << 8))); obPutW(B + OWOBJ_VELXI, (uint16_t)(op[3] | (op[4] << 8))); adv = 5; break;
      case 0x2F: obPutW(B + OWOBJ_VELYF, (uint16_t)(op[1] | (op[2] << 8))); obPutW(B + OWOBJ_VELYI, (uint16_t)(op[3] | (op[4] << 8))); adv = 5; break;
      case 0x30: obPutW(B + OWOBJ_ANIM, CtWorldAnimPtrForId(op[1])); B[OWOBJ_ANIMBK] = 0xC3; B[OWOBJ_DWELL] = 0; adv = 2; break;  // anim ptr (C2/1CDA)
      case 0x31:                                    // move + animate for n frames  /* C2/161D, the op table C2/0F91 */
        if (B[OWOBJ_WAIT] == 0) { B[OWOBJ_WAIT] = op[1]; }
        else if (--B[OWOBJ_WAIT] == 0) { adv = 2; break; }
        obIntegrate(B); obAnimTick(ram, B);
        adv = -1; break;
      case 0x32:                                    // C2/164B camera-pan-mover: timed normalize+integrate (no wrap/anim)
        if (B[OWOBJ_WAIT] == 0) {                          // first visit: load timer + zero the 4 accumulators
          B[OWOBJ_WAIT] = op[1];
          obPutW(B + OWOBJ_XFRAC, 0); obPutW(B + OWOBJ_XPOS, 0);  // X frac/int
          obPutW(B + OWOBJ_YFRAC, 0); obPutW(B + OWOBJ_YPOS, 0);  // Y frac/int
        } else if (--B[OWOBJ_WAIT] == 0) { adv = 2; break; }
        obSignNorm(B);                               // C2/1759 before integrate
        obAdd32(B + OWOBJ_XFRAC, B + OWOBJ_XPOS, obW(B + OWOBJ_VELXF), obW(B + OWOBJ_VELXI));   // C2/0F38 X  (no obWrapWorld, no obAnimTick)
        obAdd32(B + OWOBJ_YFRAC, B + OWOBJ_YPOS, obW(B + OWOBJ_VELYF), obW(B + OWOBJ_VELYI));   //           Y
        // The position words are only an accumulator here (zeroed on entry, normalised by C2/1759 every frame); the
        // whole pixels scroll the camera: 167F C2/1784 -> C2/0568 on BG1 and BG2, 1694 `$24 += $01` unless $1BA7 bit4 /
        // $1BAA bit5 / $1BAF bit1, 16BC the Y twin (C2/17AB -> C2/066C, `$2A += $01`). sequence_table.md (op 0x32).
        { int d;
          if (obWholeStep(B + OWOBJ_XFRAC, B + OWOBJ_XPOS, &d)) {
            obScroll(ram, 0, 0, d); obScroll(ram, 1, 0, d);
            if (!(ram[WR_STORY_FLAGS] & 0x10) && !(ram[WR_STORY_FLAGS + 3] & 0x20) && !(ram[WR_STORY_FLAGS + 8] & 0x02)) obPutW(ram + WR_BG3HOFS_SHADOW, (uint16_t)(obW(ram + WR_BG3HOFS_SHADOW) + d));
          }
          if (obWholeStep(B + OWOBJ_YFRAC, B + OWOBJ_YPOS, &d)) {
            obScroll(ram, 0, 1, d); obScroll(ram, 1, 1, d);
            if (!(ram[WR_STORY_FLAGS] & 0x10) && !(ram[WR_STORY_FLAGS + 3] & 0x20) && !(ram[WR_STORY_FLAGS + 8] & 0x02)) obPutW(ram + WR_BG3VOFS_SHADOW, (uint16_t)(obW(ram + WR_BG3VOFS_SHADOW) + d));
          }
        }
        adv = -1; break;
      // C2/16FA -- one layer's pan, op 0x32's twin for the layer the script names: `51 <layer> <frames>`. The timer is
      // operand 2 (+0A), the step is op 0x32's (1726 JSR C2/1759 / JSR C2/0F38) and the whole pixels go to that layer alone
      // (172E / 1743: C2/0568 / C2/066C with `$00` = operand 1) -- no BG3 arm, no gates. 1754 TDC / CLC / RTS: it yields.
      // disasm/notes/ocean_palace_aftermath.md.
      case 0x51: {
        if (B[OWOBJ_WAIT] == 0) {
          B[OWOBJ_WAIT] = op[2];
          obPutW(B + OWOBJ_XFRAC, 0); obPutW(B + OWOBJ_XPOS, 0);
          obPutW(B + OWOBJ_YFRAC, 0); obPutW(B + OWOBJ_YPOS, 0);
        } else if (--B[OWOBJ_WAIT] == 0) { adv = 3; break; }
        obSignNorm(B);
        obAdd32(B + OWOBJ_XFRAC, B + OWOBJ_XPOS, obW(B + OWOBJ_VELXF), obW(B + OWOBJ_VELXI));
        obAdd32(B + OWOBJ_YFRAC, B + OWOBJ_YPOS, obW(B + OWOBJ_VELYF), obW(B + OWOBJ_VELYI));
        int bg = (op[1] & 3) - 1, d;
        if (bg > 1) {                               // BG3 through C2/0568's third table row: not a layer obScroll steps
          static int said = 0;
          if (!said) { said = 1; fprintf(stderr, "owobj: op 51 on layer 3 -- the pan is not applied\n"); }
          bg = -1;
        }
        if (obWholeStep(B + OWOBJ_XFRAC, B + OWOBJ_XPOS, &d) && bg >= 0) obScroll(ram, bg, 0, d);
        if (obWholeStep(B + OWOBJ_YFRAC, B + OWOBJ_YPOS, &d) && bg >= 0) obScroll(ram, bg, 1, d);
        adv = -1; break;
      }
      // C2/1ACA / C2/1AE1 -- a block byte plus / minus an immediate: `46 off n` = block[off] += n, `47 off n` = block[off]
      // -= n (M = 8, `LDA [$58],Y / TAX` with B = 0 from the dispatcher's AND #00FF, `ADC ($4E),Y` / `SBC [$58],Y`, the carry
      // CLC / SEC first). Three bytes each.
      case 0x46: B[op[1]] = (uint8_t)(B[op[1]] + op[2]); adv = 3; break;
      case 0x47: B[op[1]] = (uint8_t)(B[op[1]] - op[2]); adv = 3; break;
      // C2/17D2 -- a VRAM upload queued for the NMI: the anim op 06's body (C2/0F00) read through [$58], `LDA #0008`.
      case 0x33: owQueueUpload(ram, op); adv = 8; break;
      // C2/1807 -> C2/1819 (op 34), C2/1848 (op 36), C2/185F (op 37)
      case 0x34: obNative(ram, B, (uint16_t)(op[1] | (op[2] << 8))); adv = 3; break;
      case 0x36: obPutW(B + OWOBJ_GOSUB, (uint16_t)(pc + 3)); pc = (uint16_t)(op[1] | (op[2] << 8)); obPutW(B + OWOBJ_OPSTATE, 0); continue;
      case 0x37: pc = obW(B + OWOBJ_GOSUB); obPutW(B + OWOBJ_OPSTATE, 0); continue;
      case 0x38:   // C2/186B (the op table C2/0F91)
        if (B[OWOBJ_WAIT] == 0) { B[OWOBJ_WAIT] = op[1]; adv = -1; break; }
        if (--B[OWOBJ_WAIT] != 0) { adv = -1; break; }
        adv = 2; break;
      case 0x39:   // C2/188E (the op table C2/0F91)
        if (B[OWOBJ_WAIT] == 0) { B[OWOBJ_WAIT] = op[1]; obAnimTick(ram, B); adv = -1; break; }
        if (--B[OWOBJ_WAIT] != 0) { obAnimTick(ram, B); adv = -1; break; }
        adv = 2; break;
      case 0x3F: case 0x40: {                       // fly to absolute X (3F) / Y (40)
        int isX = op[0] == 0x3F;
        uint8_t* posp = B + (isX ? OWOBJ_XPOS : OWOBJ_YPOS);
        uint8_t* fracp = B + (isX ? OWOBJ_VELXF : OWOBJ_VELYF);
        uint8_t* intp = B + (isX ? OWOBJ_VELXI : OWOBJ_VELYI);
        if (B[OWOBJ_OPSTATE] == 0) {
          B[OWOBJ_OPSTATE] = 1; obPutW(B + OWOBJ_FLYTGT, (uint16_t)(op[1] | (op[2] << 8)));
          int16_t vi = (int16_t)obW(intp);
          if (obW(B + OWOBJ_FLYTGT) < obW(posp)) { if (vi >= 0) obNeg32(fracp, intp); }
          else { if (vi < 0) obNeg32(fracp, intp); }
        }
        if (obW(posp) == obW(B + OWOBJ_FLYTGT)) { adv = 5; break; }
        if (isX) obAdd32(B + OWOBJ_XFRAC, B + OWOBJ_XPOS, obW(B + OWOBJ_VELXF), obW(B + OWOBJ_VELXI));
        else obAdd32(B + OWOBJ_YFRAC, B + OWOBJ_YPOS, obW(B + OWOBJ_VELYF), obW(B + OWOBJ_VELYI));
        obWrapWorld(B); obAnimTick(ram, B);
        adv = -1; break;
      }
      // ---- The sound ops (handler table C2/0F91[op*2]); `adv` is each handler's own `LDA #000n / RTS`. ----
      // C2/18C7 (cmd $18) and C2/18D0 (cmd $19) share a tail: stage $1BE8-$1BEA, commit via C2/2ED9.
      // $1BEB is not written: it keeps the previous request's byte, as the field mailbox's $1E03 does
      // (the 0xE8/0xEA family in ct_vm.c).
      case 0x3B: case 0x3C:
        ram[WR_SOUND_REQ_CMD] = (op[0] == 0x3B) ? 0x18 : 0x19;  // 218C9 LDA #18 / 218D2 LDA #19 -> STA $1BE8
        ram[WR_SOUND_REQ_CMD + 1] = op[1];                          // 218D7 LDY #0001 / LDA [$58],Y / STA $1BE9
        ram[WR_SOUND_REQ_CMD + 2] = op[2];                          // 218DF INY / LDA [$58],Y / STA $1BEA
        ram[WR_SOUND_REQ_PRIORITY] = 0;                              // 218E5 STZ $1BED -- priority 0 (always accepted)
        CtWorldSoundRequest(ram);                     // 218E8 JSR C2/2ED9
        adv = 3; break;                               // 218ED LDA #0003 / RTS
      // C2/18F1 -- play song, gated on $7F01ED (the field-song hold C2/2FAE also uses).
      case 0x3D:
        CtWorldScriptPlaySong(ram, op[1]);
        adv = 2; break;                               // 2191B LDA #0002 / RTS
      // C2/18F9 -- play song, ungated: op 0x3D's body after its gate (the dispatch word C2:0F91+4A*2 = 18F9).
      case 0x4A:
        owPlaySong18F9(ram, op[1]);
        adv = 2; break;                               // 2191B LDA #0002 / RTS
      // C2/191F -- the raw command: all four mailbox bytes come from the script.
      case 0x4B:
        ram[WR_SOUND_REQ_CMD] = op[1]; ram[WR_SOUND_REQ_CMD + 1] = op[2];     // 21923-2192C
        ram[WR_SOUND_REQ_CMD + 2] = op[3]; ram[WR_SOUND_REQ_CMD + 3] = op[4];     // 2192F-21938
        ram[WR_SOUND_REQ_PRIORITY] = 0;                              // 2193B STZ $1BED
        CtWorldSoundRequest(ram);                     // 2193E JSR C2/2ED9
        adv = 5; break;                               // 21943 LDA #0005 / RTS
      // C2/12E7 -- clear bits: `mem[addr] &= ~mask` (address = operand bytes 1-2, mask = byte 3), four bytes.
      // The attract's world-5 flyover ends with it: `15 A9 1B 80` clears the story-page bit that selected the
      // cutscene branch, and the next op (pc 0584) is `05`, the return to scene 433 (sequence_table.md 9.17).
      case 0x15: {
        int a = op[1] | (op[2] << 8);
        ram[a] = (uint8_t)(ram[a] & ~op[3]);
        adv = 4; break;
      }
      // C2/1AFB -- add: `mem[addr] += imm`, four bytes (`CLC / ADC $0000,X`). World 6 raises the fixed colour `$47` with it.
      case 0x48: {
        int a = op[1] | (op[2] << 8);
        ram[a] = (uint8_t)(ram[a] + op[3]);
        adv = 4; break;
      }
      // C2/1B15 -- subtract: `mem[addr] -= imm`, four bytes (`SEC / SBC [$58],Y`). Used by world 1F3 after Lavos's fall
      // (`FF 24`'s reboot, pc 0825).
      case 0x49: {
        int a = op[1] | (op[2] << 8);
        ram[a] = (uint8_t)(ram[a] - op[3]);
        adv = 4; break;
      }
      // The byte-copy family C2/1302-1369 (($4E) = this block): 16 = C2/1302, $7E:hilo := block[off]; 17 = C2/131C,
      // block[off] := $7E:hilo; 18 = C2/1336, block[dst] := block[src]; 19 = C2/1350, $7E:dst := $7E:src.
      // disasm/notes/ow_objvm.md, "Source notes".
      case 0x16: ram[op[2] | (op[3] << 8)] = B[op[1]]; adv = 4; break;
      case 0x17: B[op[1]] = ram[op[2] | (op[3] << 8)]; adv = 4; break;
      case 0x18: B[op[1]] = B[op[2]]; adv = 3; break;
      case 0x19: ram[op[1] | (op[2] << 8)] = ram[op[3] | (op[4] << 8)]; adv = 5; break;
      // ...and their block-byte branches C2/1398-141D, the $22/$23/$25 family's twins on the object's own block: 1C =
      // C2/1398 (block[off] == 0), 1D = C2/13B8 (!= 0), 1E = C2/13D8 (!= v), 1F = C2/13FC (== v). The taken arm returns the
      // sign-extended displacement (`BPL / ORA #FF00 / CLC`), the other the length.
      case 0x1C: if (B[op[1]] == 0) { pc = (uint16_t)(pc + (int8_t)op[2]); obPutW(B + OWOBJ_OPSTATE, 0); continue; } adv = 3; break;
      case 0x1D: if (B[op[1]] != 0) { pc = (uint16_t)(pc + (int8_t)op[2]); obPutW(B + OWOBJ_OPSTATE, 0); continue; } adv = 3; break;
      case 0x1E: if (B[op[1]] != op[2]) { pc = (uint16_t)(pc + (int8_t)op[3]); obPutW(B + OWOBJ_OPSTATE, 0); continue; } adv = 4; break;
      case 0x1F: if (B[op[1]] == op[2]) { pc = (uint16_t)(pc + (int8_t)op[3]); obPutW(B + OWOBJ_OPSTATE, 0); continue; } adv = 4; break;
      // C2/1420 / C2/1444, the bit-test pair of the same family: `AND ($4E),Y` of the block byte op[1] with the mask op[2],
      // then 0x20 BEQ -> advance 4 (so it branches on any bit set) and 0x21 BNE -> advance 4 (it branches on none set).
      // The ferry's bootstrap uses it (`20 22 80 53` at $7F:0A3D, disasm/notes/ow_ferry.md).
      case 0x20: if (B[op[1]] & op[2]) { pc = (uint16_t)(pc + (int8_t)op[3]); obPutW(B + OWOBJ_OPSTATE, 0); continue; } adv = 4; break;
      case 0x21: if (!(B[op[1]] & op[2])) { pc = (uint16_t)(pc + (int8_t)op[3]); obPutW(B + OWOBJ_OPSTATE, 0); continue; } adv = 4; break;
      // C2/181C -> C2/1836 `JML [$005B]` -- indirect far call (C6/E2B5, leg 114's blizzard, steps `$24` / `$2A`).
      case 0x4E: CtWorldObjOp4E(ram, op); adv = 4; break;
      case 0x52: obPutW(B, 0); return 0;            // die: free the block
      // An op with no case parks the object (it re-reads the same byte every frame), so it is reported once
      // per opcode; the handler's address is the word at C2:0F91[op*2].
      default: {
        static uint8_t said[256];
        if (!said[op[0]]) { said[op[0]] = 1;
          fprintf(stderr, "owobj: op %02X has no case -- object PARKED at pc=%04X (handler is the "
                          "word at C2:0F91+%02X*2)\n", op[0], pc, op[0]); }
        adv = -1; break;
      }
    }
    if (adv < 0) break;
    pc = (uint16_t)(pc + adv);
    obPutW(B + OWOBJ_OPSTATE, 0);                            // the dispatcher zeroes +32 on every advance
    if (g_owSuspendNmis > 0) { obPutW(B + OWOBJ_PC, pc); return 2; }   // an inline JSL holds the pass (see obNative)
  }
  obPutW(B + OWOBJ_PC, pc);
  return 1;
}

// The mosaic objects, classes $21F8 (up: op 0x2A) and $2194 (down: 0x2B), on `$1F`, the MOSAIC shadow ($2106: the size
// in the high nybble, the layers in the low). Operands: +1 the layers OR-ed into `$1F`, +2 the frames a step (0: at
// once, up to F or down to 0). A step every +2 frames: up `$1F += 10` until the size is F, down `- 10` to 0.
// Returns 1 = SEC (the loop frees the block), 0 = CLC.
int obMosaic(uint8_t* ram, uint8_t* B, uint16_t cls) {
  uint8_t rb[8];
  const uint8_t* op = obScript(ram, B[0x09], obW(B + OWOBJ_PC), rb);   // `LDA $0007,X / STA $10 / LDA $0009,X / STA $12`
  int up = (cls == 0x21F8);
  if (B[2] == 0) {                                                     // C2/2209 / 21A7
    B[2]++;
    ram[0x1F] |= op[1];                                                // 221D / 21BB ORA [$10],Y (1)
    if (!op[2]) { if (up) ram[0x1F] |= 0xF0; else ram[0x1F] &= 0x0F; return 1; }   // 2228 / 21C6 BNE: at once, SEC
    B[OWOBJ_WAIT] = op[2]; B[3] = 0;                                   // 2232 / 21D0 STA $000A,X / STZ $0003,X
  }
  if (B[3] < B[OWOBJ_WAIT]) return 0;                                  // 223C / 21DA CMP $000A,X / BCS
  B[3] = 0;
  if (up) { ram[0x1F] = (uint8_t)(ram[0x1F] + 0x10); return (ram[0x1F] & 0xF0) == 0xF0; }   // 2249 ADC #10 / CMP #F0
  if (!(ram[0x1F] & 0xF0)) return 1;                                   // 21E7 AND #F0 / BEQ -> SEC
  ram[0x1F] = (uint8_t)(ram[0x1F] - 0x10);                             // 21ED SBC #10
  return 0;
}
// The two fade objects (classes $20A2 and $2105, ops 0x28/0x29) own the overworld's brightness $1D (the NMI writes
// `$1C | $1D` to INIDISP, C2/031F); $1BF6 is their mutex. The rate is the spawning op's operand (0 is a cut); a step
// waits until the block's one-byte +3 (C2/054E) reaches it. Returns 1 = SEC, 0 = CLC. ow_objvm.md, "The FADE objects".
int obFade(uint8_t* ram, uint8_t* B, uint16_t cls) {
  uint8_t rb[8];
  uint8_t rate0 = obScript(ram, B[0x09], (uint16_t)(obW(B + OWOBJ_PC) + 1), rb)[0];   // `LDY #0001 / LDA [$10],Y`, $12 = +09
  { static int ft = -1; if (ft < 0) { const char* e = getenv("CT_OWFADETRACE"); ft = (e && *e) ? 1 : 0; }
    if (ft && B[2] == 0) printf("owfade-obj: cls=%04X blk=%04X pc=%02X:%04X rate=%02X $1BF6=%02X $1C=%02X $1D=%02X\n", cls,
                                (unsigned)(B - ram), B[9], obW(B + OWOBJ_PC), rate0, ram[WR_FADE_MUTEX], ram[WR_FORCE_BLANK], ram[WR_BRIGHTNESS]); }
  if (cls == 0x20A2) {                                // fade out, C2/20A2 `JMP ($20AB,X)`: 20AF / 20DF
    if (B[2] == 0) {
      if (ram[WR_FADE_MUTEX] & 0x02) return 1;               // 20AF LDA $1BF6 / BIT #02 / BNE ->20D7 (SEC)
      ram[WR_FADE_MUTEX] |= 0x02;                            // 20B6 LDA #02 / TSB $1BF6
      B[2]++;                                         // 20BD INC $0002,X
      if (rate0 == 0) { ram[WR_FORCE_BLANK] = 0x80; ram[WR_BRIGHTNESS] = 0; return 1; }   // 20CF BNE / 20D1 $1C = 80 / STZ $1D / SEC
      B[OWOBJ_WAIT] = rate0; B[3] = 0;                // 20D9 STA $000A,X / 20DC STZ $0003,X -- and on into 20DF
    }
    if (B[3] < B[OWOBJ_WAIT]) return 0;               // 20E3 LDA $0003,X / CMP $000A,X / BCS / CLC
    B[3] = 0;                                         // 20ED STZ $0003,X
    if (ram[WR_BRIGHTNESS] != 0 && --ram[WR_BRIGHTNESS] != 0) return 0; // 20F0 LDA $1D / BEQ / DEC $1D / BEQ / CLC
    ram[WR_FORCE_BLANK] = 0x80;                       // 20FA LDA #80 / STA $1C
    ram[WR_FADE_MUTEX] &= (uint8_t)~0x02;                    // 20FE LDA #02 / TRB $1BF6
    return 1;                                         // 2103 SEC
  }
  switch (B[2]) {                                     // fade in, C2/2105 `JMP ($210E,X)`: 2116 / 2152 / 216F / 218D
    case 0:
      if (ram[WR_FADE_MUTEX] != 0) break;                    // 2116 LDA $1BF6 / BNE ->218D
      ram[WR_FADE_MUTEX] |= 0x01;                            // 211B LDA #01 / TSB $1BF6
      if (rate0 == 0) { ram[WR_FORCE_BLANK] = 0; ram[WR_BRIGHTNESS] = 0x0F; B[2] = 3; return 0; }   // 2131 BNE / 2133 STZ $1C / $1D = 0F / state 3
      B[OWOBJ_WAIT] = rate0; B[2]++;                  // 2140 STA $000A,X / INC $0002,X
      if (ram[WR_BRIGHTNESS] != 0) B[2]++;            // 2146 LDA $1D / BEQ / INC $0002,X
      B[3] = 0; return 0;                             // 214D STZ $0003,X / CLC
    case 1:
      if (ram[WR_FADE_MUTEX] & 0x02) break;                  // 2152 BIT #02 / BNE ->218D
      if (B[3] < B[OWOBJ_WAIT]) return 0;             // 215B CMP $000A,X / BCC ->216D
      B[2]++; B[3] = 0; ram[WR_FORCE_BLANK] = 0; ram[WR_BRIGHTNESS]++;   // 2163 INC $0002,X / STZ $0003,X / STZ $1C / INC $1D
      return 0;
    case 2:
      if (ram[WR_FADE_MUTEX] & 0x02) break;                  // 216F BIT #02 / BNE ->218D
      if (B[3] < B[OWOBJ_WAIT]) return 0;             // 217B BCC ->218B
      B[3] = 0;
      if (++ram[WR_BRIGHTNESS] != 0x0F) return 0;     // 2183 INC $1D / CMP #0F / BEQ ->218D
      break;
    default: break;                                   // state 3 = 218D
  }
  ram[WR_FADE_MUTEX] &= (uint8_t)~0x01;                      // 218D LDA #01 / TRB $1BF6
  return 1;                                           // 2192 SEC
}

// Class $1DD4, the palette row (op 0x04), two frames of life. State 0: a non-zero +34 hands the row to class $1E38 (the
// 32-step fade, obRowFade) and dies; otherwise INC $0B20 + row (the live objects on a row), copy 32 bytes from
// [+35..+37] through WMDATA into the CGRAM shadow $7E:0920 + row * 32, and `TSB $4C #02` (the NMI uploads it, C2/01A6).
// State 1 (1E2F): DEC $0B20 + row, SEC. disasm/notes/ow_objvm.md, "The PALETTE ROWS".
int obPalRow(uint8_t* ram, uint8_t* B) {
  if (B[2] != 0) { ram[WR_PAL_ROW_OBJECTS + B[0x32]]--; return 1; }                // 1E2F, X = the row (the TDC left B = 0)
  if (B[0x34] != 0) { obAllocNative(ram, B, 0x1E38); return 1; }      // 1DDF LDX #1E38 / JSR C2/048A / SEC
  B[2]++;                                                              // 1DE8
  ram[WR_PAL_ROW_OBJECTS + (B[0x32] | (B[0x33] << 8))]++;                          // 1DEB LDX $0032,Y (16-bit) / INC $0B20,X
  uint16_t dst = (uint16_t)(0x0920 + B[0x32] * 32);
  uint8_t sb[8];
  for (int k = 0; k < 32; k++) {
    uint16_t sa = (uint16_t)(B[0x35] | (B[0x36] << 8));
    ram[(uint16_t)(dst + k)] = obScript(ram, B[0x37], (uint16_t)(sa + k), sb)[0];   // `LDA [$10],Y`, $12 = +37
  }
  ram[0x4C] |= 0x02;                                                   // 1E29 LDA #02 / TSB $4C
  return 0;
}

// Class $1CF5, the VRAM upload (op 0x03), `JMP ($1D02,X)` on +02. 1D06 (once): from the op, +0D source bank, +0B source,
// +0E VRAM word, +12 tiles a frame (0 -> all), +14 tiles in all; then into 1D4C the same frame. 1D4C: one NMI queue entry
// of min(+12, +14) 32-byte tiles; +14 -= that, zero -> SEC (freed), else the source and VRAM word advance, CLC.
// disasm/notes/ocean_palace_aftermath.md sec. 1.
int obVramUp(uint8_t* ram, uint8_t* B) {
  if (B[2] == 0) {
    B[2]++;
    uint8_t ob[16];
    const uint8_t* op = obScript(ram, B[0x09], obW(B + OWOBJ_PC), ob);
    B[0x0D] = op[3];
    B[0x0B] = op[1]; B[0x0C] = op[2];
    B[0x0E] = op[4]; B[0x0F] = op[5];
    B[0x12] = op[6]; B[0x13] = op[7];
    B[0x14] = op[8]; B[0x15] = op[9];
    if (obW(B + 0x12) == 0) obPutW(B + 0x12, obW(B + 0x14));
  }
  uint16_t n = obW(B + 0x12), left = obW(B + 0x14);
  if (n >= left) n = left;                                             // 1D51 CMP $0014,X / BCC / LDA $0014,X
  uint16_t bytes = (uint16_t)(n << 5);
  uint8_t x = ram[0x5F];
  ram[(uint8_t)(0x62 + x)] = B[0x0D]; ram[(uint8_t)(0x67 + x)] = 0x80;
  ram[(uint8_t)(0x60 + x)] = B[0x0B]; ram[(uint8_t)(0x61 + x)] = B[0x0C];
  ram[(uint8_t)(0x63 + x)] = B[0x0E]; ram[(uint8_t)(0x64 + x)] = B[0x0F];
  ram[(uint8_t)(0x65 + x)] = (uint8_t)bytes; ram[(uint8_t)(0x66 + x)] = (uint8_t)(bytes >> 8);
  ram[0x0A] = (uint8_t)bytes; ram[0x0B] = (uint8_t)(bytes >> 8);       // 1D84 STA $0A
  ram[0x08] = (uint8_t)n; ram[0x09] = (uint8_t)(n >> 8);               // 1D59 STA $08
  ram[0x5F] = (uint8_t)(x + 8); ram[0x5E] = 0;
  left = (uint16_t)(left - n);
  if (left == 0) return 1;                                             // 1DB3 SEC
  obPutW(B + 0x14, left);
  obPutW(B + 0x0B, (uint16_t)(obW(B + 0x0B) + bytes));
  obPutW(B + 0x0E, (uint16_t)(obW(B + 0x0E) + (bytes >> 1)));
  return 0;
}

// Class $1E38, the row fade: the shadow row walks to the op's 16 target colours in 32 steps, one step every +09
// frames. `JMP ($1E41,X)`: 1E47 (set up; C2/1EC0/1F11's descriptors at +10/+20/+30 + k) / 1E86 (step, C2/1FCC over
// `$C2:2062`) / 1EB5 (DEC $0B20 + row, SEC). disasm/notes/ow_objvm.md, "The PALETTE ROWS".
static uint8_t obFadeDesc(int cur, int tgt) {                          // C2/1F11's three arms, one channel
  if (tgt == cur) return 0;                                            // BEQ -> TDC
  if (tgt > cur) return (uint8_t)(tgt - cur);                          // BCS
  return (uint8_t)(0x80 | ((cur - tgt) + 0x1F));                       // EOR #FF / INC A / CLC / ADC #1F / ORA #80
}
static int obFadeStep(uint8_t* d, const uint8_t* T) {                  // C2/1FCC, one channel: -1, 0 or +1
  int m = 0;
  if (*d == 0) return 0;
  if (!(*d & 0x80)) { if (T[*d]) m = 1; (*d)++; }
  else { if (T[*d & 0x3F]) m = -1; (*d)--; }
  return m;
}
int obRowFade(uint8_t* ram, uint8_t* B) {
  const uint8_t* T = (g_owRom && g_owRomLen >= ROM_ROW_FADE_STEPS + 0x40) ? CtRomPtr(g_owRom, g_owRomLen, ROM_ROW_FADE_STEPS, 0x40) : NULL;   // $C2:2062
  if (!T) {
    static int said = 0;
    if (!said) { said = 1; fprintf(stderr, "owobj: class $1E38 needs the ROM's $C2:2062 step table -- no ROM, not run\n"); }
    return 1;
  }
  switch (B[2]) {
    case 0: {
      B[2]++;                                                          // 1E49
      uint16_t row = obW(B + 0x32);                                    // 1E4C LDY $0032,X (16-bit)
      ram[(uint16_t)(WR_PAL_ROW_OBJECTS + row)]++;
      B[0x09] = B[0x34]; B[0x0D] = B[0x37];
      obPutW(B + 0x07, row); obPutW(B + 0x0B, obW(B + 0x35));
      obPutW(B + 0x03, 0); obPutW(B + 0x05, 0);
      obPutW(B + 0x0E, (uint16_t)(row * 32 + 0x0920));
      uint16_t dst = obW(B + 0x0E), src = obW(B + 0x0B);               // 1EC0
      uint8_t sb[8];
      for (int k = 0; k < 16; k++) {
        uint16_t cur = (uint16_t)(ram[dst] | (ram[(uint16_t)(dst + 1)] << 8));   // `LDA ($0E)`
        const uint8_t* s = obScript(ram, B[0x0D], src, sb);                         // `LDA [$19]`
        uint16_t tgt = (uint16_t)(s[0] | (s[1] << 8));
        B[0x10 + k] = obFadeDesc(cur & 0x1F, tgt & 0x1F);
        B[0x20 + k] = obFadeDesc((cur >> 5) & 0x1F, (tgt >> 5) & 0x1F);
        B[0x30 + k] = obFadeDesc((cur >> 10) & 0x1F, (tgt >> 10) & 0x1F);
        dst = (uint16_t)(dst + 2); src = (uint16_t)(src + 2);
      }
      return 0;
    }
    case 1: {
      if (ram[(uint16_t)(WR_PAL_ROW_OBJECTS + obW(B + 0x07))] != 1) break;   // 1E8E CMP #01 / BNE ->1EB5
      if (B[3] < B[0x09]) return 0;                                    // 1E95 BCC ->1EB3
      uint16_t dst = obW(B + 0x0E);                                    // 1F85
      for (int k = 0; k < 16; k++) {
        uint16_t c = (uint16_t)(ram[dst] | (ram[(uint16_t)(dst + 1)] << 8));
        uint8_t lo = (uint8_t)c, hi = (uint8_t)(c >> 8);
        lo = (uint8_t)(lo + obFadeStep(B + 0x10 + k, T));             // INC/DEC $08 (8-bit)
        c = (uint16_t)((hi << 8) | lo);
        c = (uint16_t)(c + 0x20 * obFadeStep(B + 0x20 + k, T));       // $08 +/- #0020 (16-bit)
        hi = (uint8_t)((c >> 8) + 4 * obFadeStep(B + 0x30 + k, T));   // $09 +/- #04 (8-bit)
        c = (uint16_t)((hi << 8) | (c & 0xFF));
        ram[dst] = (uint8_t)c; ram[(uint16_t)(dst + 1)] = (uint8_t)(c >> 8);
        dst = (uint16_t)(dst + 2);
      }
      B[3] = 0;                                                        // 1E9F STZ $0003,X (8-bit)
      ram[0x4C] |= 0x02;                                               // 1EA2
      if (++B[5] == 0x20) B[2]++;                                      // 1EA6 INC $0005,X / CMP #20 / BNE / INC $0002,X
      return 0;
    }
    default: break;
  }
  ram[WR_PAL_ROW_OBJECTS + B[0x07]]--;                                             // 1EB5 LDA $0007,X / TAX / DEC $0B20,X
  return 1;
}

// (the Epoch on the overworld map (classes $309E, $42DD, $495E, the lead's modules 2/4/5): world_epoch.c)

// (vehicle B, the Dactyls (loc 1F3): world_dactyl.c)

// (the world map ($027C = 6) and the time gauge ($027C = 8): world_map.c)
